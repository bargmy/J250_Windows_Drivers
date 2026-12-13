/* SPDX-License-Identifier: MIT
 * ARM DDI/object/constant tests with an EXPLICIT compiler ownership boundary
 * model. Real Mesa compilation and real compiler DLL linking are separate
 * evidence. The model never becomes part of the production UMD DLL.
 */
#ifndef J250_UMD_SHADER_TESTS
#error This compiler boundary model is only for explicit tests.
#endif
#include "test_umd_arm.c"
#include "j250_shader.h"

static UINT CompilerCalls,CompilerLive,CompilerFailure;
HRESULT J250UmdTestShaderBinding(HANDLE,UINT,UINT,UINT[4],UINT *);
int j250_ir3_compile_d3d9(const void *bytes,size_t size,struct j250_ir3_binary *out,
                        struct j250_d3d9_error *error)
{
    UINT version;
    ++CompilerCalls;memset(out,0,sizeof(*out));memset(error,0,sizeof(*error));
    if(!bytes||size<8u)return -1;
    memcpy(&version,bytes,4u);
    if(CompilerFailure==1u){error->status=J250_D3D9_UNSUPPORTED_FEATURE;return -1;}
    if(CompilerFailure==2u)return -1;
    out->words=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,64u);
    if(!out->words)return -1;
    ++CompilerLive;out->abi_version=J250_IR3_ABI_VERSION;out->structure_bytes=sizeof(*out);
    out->chip_id=CompilerFailure==3u?0u:J250_IR3_CHIP_ID;out->bytes=64u;
    out->stage=(version>>16)==0xfffeu?J250_IR3_STAGE_VERTEX:J250_IR3_STAGE_FRAGMENT;
    /* These bytes are deliberately not executable test shaders. They test
     * allocator/metadata ownership and never enter a kernel/GPU command. */
    return 0;
}
void j250_ir3_binary_free(struct j250_ir3_binary *out)
{
    if(out->words){(void)HeapFree(GetProcessHeap(),0u,out->words);--CompilerLive;}
    memset(out,0,sizeof(*out));
}
static const UINT VertexCode[]={
    0xfffe0200u,0x0200001fu,0x80000000u,0x900f0000u,0x0200001fu,0x8000000au,0x900f0001u,
    0x02000001u,0xc00f0000u,0x90e40000u,0x02000001u,0xd00f0000u,0x90e40001u,0x0000ffffu};
static const UINT PixelCode[]={
    0xffff0200u,0x0200001fu,0x80000000u,0x900f0000u,0x02000001u,0x800f0800u,0x90e40000u,0x0000ffffu};
static const UINT LocalPixel[]={
    0xffff0300u,0x05000051u,0xa00f0000u,0x3f800000u,0x80000000u,0x00000001u,0x7f7fffffu,
    0x02000001u,0x800f0800u,0xa0e40000u,0x0000ffffu};
static const UINT LocalFlow[]={
    0xffff0300u,0x05000030u,0xf00f0000u,2u,0u,0u,0u,0x0200002fu,0xe00f0800u,1u,
    0x02000001u,0x800f0000u,0xa0e40000u,0x01000028u,0xe0e40800u,0x01000026u,0xf0e40000u,
    0x03000002u,0x800f0000u,0x80e40000u,0xa0e40001u,0x00000027u,0x0000002bu,
    0x02000001u,0x800f0800u,0x80e40000u,0x0000001cu,0x0000ffffu};

UINT J250UmdTestShaderObjects(void)
{
    D3DDDIARG_CREATEVERTEXSHADERFUNC vs={sizeof(VertexCode),NULL};
    D3DDDIARG_CREATEPIXELSHADER ps={sizeof(PixelCode),NULL};
    D3DDDIARG_CREATEVERTEXSHADERDECL decl={2u,NULL};
    D3DDDIVERTEXELEMENT elements[2]={{0u,0u,D3DDECLTYPE_FLOAT4,0u,D3DDECLUSAGE_POSITION,0u},
                                   {0u,16u,D3DDECLTYPE_FLOAT4,0u,D3DDECLUSAGE_COLOR,0u}};
    HANDLE stale;UINT words[4],bytes;
    J250_UMD_SHADER_STATE *other;
    const struct J250_UMD_VERTEX_DECLARATION *description;
    T(adapter_open()==S_OK&&device_create()==S_OK);
    T(DeviceFunctions.pfnCreateVertexShaderFunc&&DeviceFunctions.pfnCreatePixelShader&&
      DeviceFunctions.pfnCreateVertexShaderDecl&&!DeviceFunctions.pfnDrawPrimitive);
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==S_OK&&vs.ShaderHandle);
    T(DeviceFunctions.pfnCreatePixelShader(Device,&ps,PixelCode)==S_OK&&ps.ShaderHandle&&ps.ShaderHandle!=vs.ShaderHandle);
    T(CompilerCalls==2u&&CompilerLive==2u&&!RenderCount);
    T(DeviceFunctions.pfnSetVertexShaderFunc(Device,ps.ShaderHandle)==E_INVALIDARG);
    T(DeviceFunctions.pfnSetPixelShader(Device,vs.ShaderHandle)==E_INVALIDARG);
    T(DeviceFunctions.pfnSetVertexShaderFunc(Device,vs.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetPixelShader(Device,ps.ShaderHandle)==S_OK);
    T(J250UmdTestShaderBinding(Device,0u,0u,words,&bytes)==S_OK&&bytes==64u);
    T(words[0]==0u&&words[1]==0u&&words[2]==0u&&words[3]==0u);
    T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,elements)==S_OK&&decl.ShaderHandle);
    T(DeviceFunctions.pfnSetVertexShaderDecl(Device,decl.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetVertexShaderDecl(Device,vs.ShaderHandle)==E_INVALIDARG);
    T(J250UmdShadersCreate(&other)==S_OK);
    T(J250UmdShaderBind(other,0u,vs.ShaderHandle)==E_INVALIDARG);
    T(J250UmdShaderDeclarationBind(other,decl.ShaderHandle)==E_INVALIDARG);
    T(J250UmdShaderDeclarationCreate(other,2u,elements,&stale)==S_OK);
    T(J250UmdShaderDeclarationBind(other,stale)==S_OK);
    description=J250UmdShaderDeclaration(other);
    T(description&&description->Count==2u&&description->Element[0].A3xxFormat==3u&&
      description->Element[1].Bytes==16u&&description->Element[1].Ddi.Offset==16u);
    J250UmdShadersDestroy(other);
    stale=vs.ShaderHandle;T(DeviceFunctions.pfnDeleteVertexShaderFunc(Device,stale)==S_OK);
    T(J250UmdTestShaderBinding(Device,0u,0u,words,&bytes)==D3DDDIERR_NOTAVAILABLE);
    T(DeviceFunctions.pfnSetVertexShaderFunc(Device,stale)==E_INVALIDARG);
    T(DeviceFunctions.pfnDeleteVertexShaderFunc(Device,stale)==E_INVALIDARG);
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==S_OK&&vs.ShaderHandle!=stale);
    T(DeviceFunctions.pfnDeleteVertexShaderDecl(Device,decl.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetVertexShaderDecl(Device,decl.ShaderHandle)==E_INVALIDARG);
    FailDestroyContext=TRUE;T(DeviceFunctions.pfnDestroyDevice(Device)==EXPECTED_FAILURE);
    T(J250UmdTestShaderBinding(Device,1u,0u,words,&bytes)==S_OK&&CompilerLive==2u);
    FailDestroyContext=FALSE;T(close_all()==S_OK&&CompilerLive==0u&&CallbackFailure==0u);
    return 0u;
}
UINT J250UmdTestShaderConstants(void)
{
    D3DDDIARG_CREATEVERTEXSHADERFUNC vs={sizeof(VertexCode),NULL};
    D3DDDIARG_CREATEPIXELSHADER ps={sizeof(LocalPixel),NULL},plain={sizeof(PixelCode),NULL},flow={sizeof(LocalFlow),NULL};
    D3DDDIARG_SETPIXELSHADERCONST floats={0u,1u};
    D3DDDIARG_SETPIXELSHADERCONSTI integers={0u,1u};
    D3DDDIARG_SETPIXELSHADERCONSTB booleans={0u,1u};
    D3DDDIARG_SETVERTEXSHADERCONST vertex={0u,1u};
    UINT raw[4]={0x7fc01234u,0x80000000u,0x00000001u,0x7f800000u},words[4],bytes;
    INT integer[4]={-7,0x12345678,0,-2147483647};BOOL boolean=-9;
    T(adapter_open()==S_OK&&device_create()==S_OK);
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==S_OK);
    T(DeviceFunctions.pfnCreatePixelShader(Device,&ps,LocalPixel)==S_OK);
    T(DeviceFunctions.pfnCreatePixelShader(Device,&plain,PixelCode)==S_OK);
    T(DeviceFunctions.pfnCreatePixelShader(Device,&flow,LocalFlow)==S_OK);
    T(DeviceFunctions.pfnSetVertexShaderFunc(Device,vs.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetPixelShader(Device,ps.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetVertexShaderConst(Device,&vertex,raw)==S_OK);
    T(DeviceFunctions.pfnSetPixelShaderConst(Device,&floats,(const FLOAT *)raw)==S_OK);
    T(DeviceFunctions.pfnSetPixelShaderConstI(Device,&integers,integer)==S_OK);
    T(DeviceFunctions.pfnSetPixelShaderConstB(Device,&booleans,&boolean)==S_OK);
    T(J250UmdTestShaderBinding(Device,0u,0u,words,&bytes)==S_OK);
    T(words[0]==raw[0]&&words[1]==raw[1]&&words[2]==raw[2]&&words[3]==raw[3]);
    T(J250UmdTestShaderBinding(Device,1u,0u,words,&bytes)==S_OK);
    T(words[0]==0x3f800000u&&words[1]==0x80000000u&&words[2]==1u&&words[3]==0x7f7fffffu);
    T(J250UmdTestShaderBinding(Device,1u,256u,words,&bytes)==S_OK&&words[0]==(UINT)-7&&words[1]==0x12345678u);
    T(J250UmdTestShaderBinding(Device,1u,272u,words,&bytes)==S_OK&&words[0]==1u&&words[1]==1u&&words[2]==1u&&words[3]==1u);
    T(DeviceFunctions.pfnSetPixelShader(Device,plain.ShaderHandle)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,0u,words,&bytes)==S_OK&&words[0]==raw[0]&&words[3]==raw[3]);
    T(DeviceFunctions.pfnSetPixelShader(Device,flow.ShaderHandle)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,256u,words,&bytes)==S_OK&&words[0]==2u&&words[1]==0u);
    boolean=0;T(DeviceFunctions.pfnSetPixelShaderConstB(Device,&booleans,&boolean)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,272u,words,&bytes)==S_OK&&words[0]==1u);
    T(DeviceFunctions.pfnSetPixelShader(Device,plain.ShaderHandle)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,272u,words,&bytes)==S_OK&&words[0]==0u);
    floats.Register=224u;T(DeviceFunctions.pfnSetPixelShaderConst(Device,&floats,(const FLOAT *)raw)==E_INVALIDARG);
    floats.Count=0u;T(DeviceFunctions.pfnSetPixelShaderConst(Device,&floats,NULL)==S_OK);
    floats.Register=0xffffffffu;T(DeviceFunctions.pfnSetPixelShaderConst(Device,&floats,NULL)==E_INVALIDARG);
    vertex.Register=255u;T(DeviceFunctions.pfnSetVertexShaderConst(Device,&vertex,raw)==S_OK);
    vertex.Count=2u;T(DeviceFunctions.pfnSetVertexShaderConst(Device,&vertex,raw)==E_INVALIDARG);
    integers.Register=16u;T(DeviceFunctions.pfnSetPixelShaderConstI(Device,&integers,integer)==E_INVALIDARG);
    booleans.Register=0u;booleans.Count=1u;T(DeviceFunctions.pfnSetPixelShaderConstB(Device,&booleans,NULL)==E_INVALIDARG);
    T(DeviceFunctions.pfnSetPixelShaderConst(Device,NULL,(const FLOAT *)raw)==E_INVALIDARG);
    T(DeviceFunctions.pfnSetPixelShader(Device,NULL)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,0u,words,&bytes)==D3DDDIERR_NOTAVAILABLE);
    T(!RenderCount&&close_all()==S_OK&&CompilerLive==0u&&CallbackFailure==0u);return 0u;
}
UINT J250UmdTestShaderFailures(void)
{
    D3DDDIARG_CREATEVERTEXSHADERFUNC vs={sizeof(VertexCode),NULL};
    D3DDDIARG_CREATEPIXELSHADER ps={sizeof(VertexCode),NULL};
    D3DDDIARG_CREATEVERTEXSHADERDECL decl={1u,NULL};
    D3DDDIVERTEXELEMENT element={0u,0u,D3DDECLTYPE_FLOAT4,0u,D3DDECLUSAGE_POSITION,0u};
    UINT bad[sizeof(VertexCode)/sizeof(UINT)],before;
    T(adapter_open()==S_OK&&device_create()==S_OK);
    before=CompilerCalls;T(DeviceFunctions.pfnCreatePixelShader(Device,&ps,VertexCode)==E_INVALIDARG&&!ps.ShaderHandle);
    T(CompilerCalls==before);
    vs.Size=sizeof(VertexCode)-4u;T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==E_INVALIDARG&&!vs.ShaderHandle);
    T(CompilerCalls==before);vs.Size=sizeof(VertexCode);
    memcpy(bad,VertexCode,sizeof(bad));bad[0]=0xfffe0101u;
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,bad)==D3DDDIERR_NOTAVAILABLE&&!vs.ShaderHandle);
    J250TestHeapFailNext=1u;T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==E_OUTOFMEMORY&&!vs.ShaderHandle);
    CompilerFailure=1u;T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==D3DDDIERR_NOTAVAILABLE&&!vs.ShaderHandle);
    CompilerFailure=2u;T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==E_FAIL&&!vs.ShaderHandle);
    CompilerFailure=3u;T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==E_FAIL&&!vs.ShaderHandle);
    T(CompilerLive==0u);CompilerFailure=0u;
    element.Type=D3DDECLTYPE_D3DCOLOR;T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,&element)==D3DDDIERR_NOTAVAILABLE&&!decl.ShaderHandle);
    element.Type=D3DDECLTYPE_UNUSED;T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,&element)==D3DDDIERR_NOTAVAILABLE&&!decl.ShaderHandle);
    element.Type=D3DDECLTYPE_FLOAT4;element.Stream=16u;
    T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,&element)==E_INVALIDARG&&!decl.ShaderHandle);
    element.Stream=0u;element.Offset=2u;
    T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,&element)==E_INVALIDARG&&!decl.ShaderHandle);
    element.Offset=0u;T(DeviceFunctions.pfnCreateVertexShaderDecl(Device,&decl,&element)==S_OK);
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,VertexCode)==S_OK);
    T(DeviceFunctions.pfnSetPixelShader(Device,vs.ShaderHandle)==E_INVALIDARG);
    T(DeviceFunctions.pfnDeletePixelShader(Device,vs.ShaderHandle)==E_INVALIDARG);
    T(close_all()==S_OK&&CompilerLive==0u&&CallbackFailure==0u);return 0u;
}
