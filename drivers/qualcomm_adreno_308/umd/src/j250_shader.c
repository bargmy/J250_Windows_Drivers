/* SPDX-License-Identifier: MIT
 * Genuine D3D9 shader objects backed by bounded decoder/TGSI/Mesa IR3 output.
 * No compiled application shader or PM4 crosses the current KMD boundary.
 */
#include "j250_shader.h"
#include <string.h>

#define MAX_SHADER_OBJECTS 128u
#define MAX_DECLARATIONS 128u
#define MAX_SHADER_BINARY_BYTES (1024u*1024u)
#define MAX_SHADER_OWNED_BYTES (32u*1024u*1024u)

typedef struct SHADER_OBJECT {
    struct SHADER_OBJECT *Next;
    HANDLE Handle;
    UINT Stage, OwnedBytes;
    struct j250_d3d9_program Program;
    struct j250_ir3_binary Binary;
    struct j250_d3d9_instruction Instructions[];
} SHADER_OBJECT;
typedef struct DECLARATION_OBJECT {
    struct DECLARATION_OBJECT *Next;
    HANDLE Handle;
    struct J250_UMD_VERTEX_DECLARATION Description;
} DECLARATION_OBJECT;
struct J250_UMD_SHADER_STATE {
    SHADER_OBJECT *Objects,*Bound[2];
    DECLARATION_OBJECT *Declarations,*Declaration;
    UINT ObjectCount,DeclarationCount,OwnedBytes;
    BOOL Dirty[2];
    struct j250_d3d9_runtime_constants Runtime[2];
    uint32_t Prepared[2][J250_D3D9_CONSTANT_SLOTS][4];
};
static SRWLOCK CompilerLock=SRWLOCK_INIT;
static UINT HandleSequence;

static void *shader_allocate(SIZE_T bytes)
{return HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,bytes);}
static void shader_release(void *pointer)
{if(pointer)(void)HeapFree(GetProcessHeap(),0u,pointer);}
static HRESULT frontend_status(enum j250_d3d9_status status)
{
    if(status==J250_D3D9_UNSUPPORTED_VERSION||status==J250_D3D9_UNSUPPORTED_OPCODE||
       status==J250_D3D9_UNSUPPORTED_FEATURE)return D3DDDIERR_NOTAVAILABLE;
    if(status==J250_D3D9_LIMIT||status==J250_D3D9_OUTPUT_TOO_SMALL)return E_OUTOFMEMORY;
    return status==J250_D3D9_OK?S_OK:E_INVALIDARG;
}
static HANDLE new_handle(void)
{
    HANDLE result=NULL;
    AcquireSRWLockExclusive(&CompilerLock);
    /* Globally unique, nonreused values for both object types and all devices.
     * Exhaustion fails instead of making an old handle valid after wrap. */
    if(HandleSequence<0x3fffffffu)result=(HANDLE)(ULONG_PTR)((++HandleSequence<<2u)|1u);
    ReleaseSRWLockExclusive(&CompilerLock);return result;
}
static SHADER_OBJECT *find_shader(J250_UMD_SHADER_STATE *s,UINT stage,HANDLE handle)
{
    SHADER_OBJECT *o;
    for(o=s->Objects;o;o=o->Next)if(o->Handle==handle&&o->Stage==stage)return o;
    return NULL;
}
static DECLARATION_OBJECT *find_declaration(J250_UMD_SHADER_STATE *s,HANDLE handle)
{
    DECLARATION_OBJECT *o;
    for(o=s->Declarations;o;o=o->Next)if(o->Handle==handle)return o;
    return NULL;
}
static void dispose_shader(SHADER_OBJECT *o)
{
    j250_ir3_binary_free(&o->Binary);
    shader_release(o);
}

HRESULT J250UmdShadersCreate(J250_UMD_SHADER_STATE **out)
{
    if(!out)return E_INVALIDARG;
    *out=shader_allocate(sizeof(**out));return *out?S_OK:E_OUTOFMEMORY;
}
VOID J250UmdShadersDestroy(J250_UMD_SHADER_STATE *s)
{
    if(!s)return;
    while(s->Objects){SHADER_OBJECT *o=s->Objects;s->Objects=o->Next;dispose_shader(o);}
    while(s->Declarations){DECLARATION_OBJECT *o=s->Declarations;s->Declarations=o->Next;shader_release(o);}
    shader_release(s);
}
HRESULT J250UmdShaderCreate(J250_UMD_SHADER_STATE *s,UINT stage,const VOID *code,UINT bytes,HANDLE *out)
{
    SHADER_OBJECT *o;
    VOID *captured;
    struct j250_d3d9_error error;
    enum j250_d3d9_status decoded;
    SIZE_T storage;
    UINT capacity;
    HRESULT status;
    int compiled;
    if(out)*out=NULL;
    if(!s||stage>J250_D3D9_PIXEL||!out||!code||bytes<8u||(bytes&3u)||
       bytes>J250_D3D9_MAX_WORDS*4u||(UINT64)(ULONG_PTR)code+bytes>0x100000000ull)return E_INVALIDARG;
    if(s->ObjectCount>=MAX_SHADER_OBJECTS)return E_OUTOFMEMORY;
    capacity=bytes/4u;
    if(capacity>J250_D3D9_MAX_INSTRUCTIONS)capacity=J250_D3D9_MAX_INSTRUCTIONS;
    storage=sizeof(*o)+(SIZE_T)capacity*sizeof(*o->Instructions);
    if(storage>MAX_SHADER_OWNED_BYTES-s->OwnedBytes)return E_OUTOFMEMORY;
    o=shader_allocate(storage);captured=shader_allocate(bytes);
    if(!o||!captured){shader_release(o);shader_release(captured);return E_OUTOFMEMORY;}
    memcpy(captured,code,bytes);
    o->Program.instructions=o->Instructions;o->Program.capacity=capacity;
    decoded=j250_d3d9_decode(captured,bytes,&o->Program,&error);
    status=frontend_status(decoded);
    if(FAILED(status))goto failed;
    if(o->Program.stage!=stage){status=E_INVALIDARG;goto failed;}
    AcquireSRWLockExclusive(&CompilerLock);
    compiled=j250_ir3_compile_d3d9(captured,bytes,&o->Binary,&error);
    ReleaseSRWLockExclusive(&CompilerLock);
    if(compiled){status=error.status==J250_D3D9_OK?E_FAIL:frontend_status(error.status);goto failed;}
    if(o->Binary.abi_version!=J250_IR3_ABI_VERSION||o->Binary.structure_bytes!=sizeof(o->Binary)||
       o->Binary.chip_id!=J250_IR3_CHIP_ID||!o->Binary.words||!o->Binary.bytes||
       (o->Binary.bytes&3u)||o->Binary.bytes>MAX_SHADER_BINARY_BYTES||
       o->Binary.stage!=(stage==J250_D3D9_VERTEX?J250_IR3_STAGE_VERTEX:J250_IR3_STAGE_FRAGMENT)||
       o->Binary.inputs_count>J250_IR3_MAX_IO||o->Binary.outputs_count>J250_IR3_MAX_IO||
       o->Binary.push_range_count>J250_IR3_MAX_PUSH_RANGES||
       o->Binary.immediate_words>J250_IR3_MAX_IMMEDIATE_WORDS){status=E_FAIL;goto failed;}
    if(o->Binary.bytes>MAX_SHADER_OWNED_BYTES-s->OwnedBytes-storage){status=E_OUTOFMEMORY;goto failed;}
    o->Handle=new_handle();
    if(!o->Handle){status=E_OUTOFMEMORY;goto failed;}
    o->Stage=stage;o->OwnedBytes=(UINT)storage+o->Binary.bytes;
    o->Next=s->Objects;s->Objects=o;++s->ObjectCount;s->OwnedBytes+=o->OwnedBytes;
    *out=o->Handle;shader_release(captured);return S_OK;
failed:
    shader_release(captured);dispose_shader(o);return status;
}
HRESULT J250UmdShaderBind(J250_UMD_SHADER_STATE *s,UINT stage,HANDLE handle)
{
    SHADER_OBJECT *o=NULL;
    if(!s||stage>J250_D3D9_PIXEL)return E_INVALIDARG;
    if(handle&&!(o=find_shader(s,stage,handle)))return E_INVALIDARG;
    s->Bound[stage]=o;s->Dirty[stage]=TRUE;return S_OK;
}
HRESULT J250UmdShaderDelete(J250_UMD_SHADER_STATE *s,UINT stage,HANDLE handle)
{
    SHADER_OBJECT *o,**link;
    if(!s||stage>J250_D3D9_PIXEL||!handle||!(o=find_shader(s,stage,handle)))return E_INVALIDARG;
    if(s->Bound[stage]==o){s->Bound[stage]=NULL;s->Dirty[stage]=TRUE;}
    for(link=&s->Objects;*link!=o;link=&(*link)->Next){}
    *link=o->Next;--s->ObjectCount;s->OwnedBytes-=o->OwnedBytes;dispose_shader(o);return S_OK;
}
HRESULT J250UmdShaderConstants(J250_UMD_SHADER_STATE *s,UINT stage,UINT kind,UINT start,UINT count,const VOID *values)
{
    UINT limit,elementBytes;
    BYTE *target;
    if(!s||stage>J250_D3D9_PIXEL||kind>J250_UMD_BOOL_CONSTANT)return E_INVALIDARG;
    if(kind==J250_UMD_FLOAT_CONSTANT){
        limit=stage==J250_D3D9_VERTEX?256u:224u;elementBytes=16u;target=(BYTE *)s->Runtime[stage].floating;
    }else if(kind==J250_UMD_INT_CONSTANT){
        limit=16u;elementBytes=16u;target=(BYTE *)s->Runtime[stage].integer;
    }else{limit=16u;elementBytes=4u;target=(BYTE *)s->Runtime[stage].boolean;}
    if(start>limit||count>limit-start||(!values&&count)||
       (UINT64)(ULONG_PTR)values+(UINT64)count*elementBytes>0x100000000ull)return E_INVALIDARG;
    if(count){memcpy(target+start*elementBytes,values,(SIZE_T)count*elementBytes);s->Dirty[stage]=TRUE;}
    return S_OK;
}
HRESULT J250UmdShaderBinding(J250_UMD_SHADER_STATE *s,UINT stage,
    const struct j250_ir3_binary **binary,const uint32_t (**constants)[4])
{
    struct j250_d3d9_error error;
    enum j250_d3d9_status status;
    if(binary)*binary=NULL;if(constants)*constants=NULL;
    if(!s||stage>J250_D3D9_PIXEL||!binary||!constants)return E_INVALIDARG;
    if(!s->Bound[stage])return D3DDDIERR_NOTAVAILABLE;
    if(s->Dirty[stage]){
        status=j250_d3d9_prepare_constants(&s->Bound[stage]->Program,&s->Runtime[stage],s->Prepared[stage],&error);
        if(status!=J250_D3D9_OK)return frontend_status(status);
        s->Dirty[stage]=FALSE;
    }
    *binary=&s->Bound[stage]->Binary;*constants=s->Prepared[stage];return S_OK;
}
HRESULT J250UmdShaderDeclarationCreate(J250_UMD_SHADER_STATE *s,UINT count,const D3DDDIVERTEXELEMENT *elements,HANDLE *out)
{
    DECLARATION_OBJECT *o;
    UINT i,j;
    if(out)*out=NULL;
    if(!s||!out||!elements||!count||count>16u||
       (UINT64)(ULONG_PTR)elements+(UINT64)count*sizeof(*elements)>0x100000000ull)return E_INVALIDARG;
    if(s->DeclarationCount>=MAX_DECLARATIONS)return E_OUTOFMEMORY;
    o=shader_allocate(sizeof(*o));if(!o)return E_OUTOFMEMORY;
    o->Description.Count=count;
    for(i=0u;i<count;++i){
        struct J250_UMD_VERTEX_ELEMENT *e=&o->Description.Element[i];e->Ddi=elements[i];
        /* DDI declarations have an explicit count and NO D3DDECL_END token.
         * FLOAT1..4 map directly to a3xx.xml VFMT_32[_32...]_FLOAT 0..3. */
        if(e->Ddi.Type>D3DDECLTYPE_FLOAT4||e->Ddi.Method!=D3DDECLMETHOD_DEFAULT){
            shader_release(o);return D3DDDIERR_NOTAVAILABLE;
        }
        e->Components=(UINT)e->Ddi.Type+1u;e->Bytes=e->Components*4u;e->A3xxFormat=e->Ddi.Type;
        if(e->Ddi.Stream>=16u||(e->Ddi.Offset&3u)||e->Ddi.Offset>65536u-e->Bytes||
           e->Ddi.Usage>D3DDECLUSAGE_SAMPLE||e->Ddi.UsageIndex>=16u){shader_release(o);return E_INVALIDARG;}
        for(j=0u;j<i;++j)if(o->Description.Element[j].Ddi.Usage==e->Ddi.Usage&&
                            o->Description.Element[j].Ddi.UsageIndex==e->Ddi.UsageIndex){
            shader_release(o);return E_INVALIDARG;
        }
    }
    o->Handle=new_handle();if(!o->Handle){shader_release(o);return E_OUTOFMEMORY;}
    o->Next=s->Declarations;s->Declarations=o;++s->DeclarationCount;*out=o->Handle;return S_OK;
}
HRESULT J250UmdShaderDeclarationBind(J250_UMD_SHADER_STATE *s,HANDLE handle)
{
    DECLARATION_OBJECT *o=NULL;
    if(!s||(handle&&!(o=find_declaration(s,handle))))return E_INVALIDARG;
    s->Declaration=o;return S_OK;
}
HRESULT J250UmdShaderDeclarationDelete(J250_UMD_SHADER_STATE *s,HANDLE handle)
{
    DECLARATION_OBJECT *o,**link;
    if(!s||!handle||!(o=find_declaration(s,handle)))return E_INVALIDARG;
    if(s->Declaration==o)s->Declaration=NULL;
    for(link=&s->Declarations;*link!=o;link=&(*link)->Next){}
    *link=o->Next;--s->DeclarationCount;shader_release(o);return S_OK;
}
const struct J250_UMD_VERTEX_DECLARATION *J250UmdShaderDeclaration(J250_UMD_SHADER_STATE *s)
{return s&&s->Declaration?&s->Declaration->Description:NULL;}
