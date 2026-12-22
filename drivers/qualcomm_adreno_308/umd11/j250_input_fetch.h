/* SPDX-License-Identifier: MIT
 * Input assembler helpers for float/normalized attributes. Offsets and steps
 * are checked before any byte is accessed. No external integer divide helper.
 */
#ifndef J250_INPUT_FETCH_H
#define J250_INPUT_FETCH_H
#include <stdint.h>
#include <string.h>
#define J250_IA_SLOTS 32u
#define J250_IA_REGS 16u
/* Use DXGI values directly so validation, clipping and VFD cannot disagree.
 * The portable tests do not depend on Windows headers. */
#define J250_IA_FLOAT2 16u
#define J250_IA_FLOAT3 6u
#define J250_IA_FLOAT4 2u
#define J250_IA_UNORM8 28u
#define J250_IA_UINT8 30u
#define J250_IA_SINT8 32u
#define J250_IA_SNORM8 31u
#define J250_IA_SINT16_2 38u
#define J250_IA_UINT16_2 36u
#define J250_IA_SINT16_4 14u
#define J250_IA_UINT16_4 12u
enum { IA_FLOAT,IA_UINT,IA_SINT,IA_UNORM,IA_SNORM };
typedef struct { uint8_t vfd,bytes,lanes,kind; } J250IaFormat;
static const J250IaFormat j250_ia[]={
    /* R32[G32[B32[A32]]] */
    [2]={3,16,4,IA_FLOAT},[3]={35,16,4,IA_UINT},[4]={39,16,4,IA_SINT},
    [6]={2,12,3,IA_FLOAT},[7]={34,12,3,IA_UINT},[8]={38,12,3,IA_SINT},
    [16]={1,8,2,IA_FLOAT},[17]={33,8,2,IA_UINT},[18]={37,8,2,IA_SINT},
    [41]={0,4,1,IA_FLOAT},[42]={32,4,1,IA_UINT},[43]={36,4,1,IA_SINT},
    /* R16[G16[B16A16]] */
    [10]={7,8,4,IA_FLOAT},[11]={31,8,4,IA_UNORM},[12]={23,8,4,IA_UINT},
    [13]={27,8,4,IA_SNORM},[14]={19,8,4,IA_SINT},
    [34]={5,4,2,IA_FLOAT},[35]={29,4,2,IA_UNORM},[36]={21,4,2,IA_UINT},
    [37]={25,4,2,IA_SNORM},[38]={17,4,2,IA_SINT},
    [54]={4,2,1,IA_FLOAT},[56]={28,2,1,IA_UNORM},[57]={20,2,1,IA_UINT},
    [58]={24,2,1,IA_SNORM},[59]={16,2,1,IA_SINT},
    /* R8[G8[B8A8]], packed 10:10:10:2 and BGRA */
    [28]={47,4,4,IA_UNORM},[30]={43,4,4,IA_UINT},[31]={55,4,4,IA_SNORM},[32]={51,4,4,IA_SINT},
    [49]={45,2,2,IA_UNORM},[50]={41,2,2,IA_UINT},[51]={53,2,2,IA_SNORM},[52]={49,2,2,IA_SINT},
    [61]={44,1,1,IA_UNORM},[62]={40,1,1,IA_UINT},[63]={52,1,1,IA_SNORM},[64]={48,1,1,IA_SINT},
    [24]={57,4,4,IA_UNORM},[25]={56,4,4,IA_UINT},[87]={47,4,4,IA_UNORM},
    [26]={2,4,3,IA_FLOAT} /* R11G11B10_FLOAT: expand to float3 before VFD */
};
typedef struct { uint32_t slot,offset,format,per_instance,step; } J250InputElement;
typedef struct { const unsigned char *data; uint32_t bytes,stride,offset; } J250InputBuffer;
static inline uint32_t j250_divu(uint32_t a,uint32_t b)
{
    if(!b)return 0;
    uint32_t q=0,bit=1;
    while(b<=a/2u){b<<=1;bit<<=1;}
    do{if(a>=b){a-=b;q|=bit;}b>>=1;bit>>=1;}while(bit);
    return q;
}
static inline uint32_t j250_input_size(uint32_t fmt)
{return fmt<sizeof(j250_ia)/sizeof(*j250_ia)?j250_ia[fmt].bytes:0u;}
static inline uint32_t j250_half_bits(uint32_t v)
{
    uint32_t sign=(v&32768u)<<16,m=v&1023u,e=(v>>10)&31u;
    if(e==31)return sign|0x7f800000u|(m<<13);
    if(!e){
        if(!m)return sign;
        e=113;
        while(!(m&1024u)){m<<=1;--e;}
        m&=1023u;
    }else e+=112;
    return sign|(e<<23)|(m<<13);
}
/* Number of readable vertices from a per-vertex attribute. Stride zero
 * repeats a single element; the caller still bounds index arithmetic. */
static inline uint32_t j250_input_capacity(const J250InputBuffer *b,const J250InputElement *e)
{
    uint32_t n=j250_input_size(e->format);
    if(!b->data||!n||b->offset>b->bytes||e->offset>b->bytes-b->offset||n>b->bytes-b->offset-e->offset)return 0;
    if(!b->stride)return UINT32_MAX;
    uint32_t q=j250_divu(b->bytes-b->offset-e->offset-n,b->stride);
    return q==UINT32_MAX?q:q+1u;
}
/* Indirect draw records use the D3D11 five-word indexed/four-word direct ABI.
 * Copy only after checking alignment and the complete range. */
typedef struct {uint32_t count,instances,start,first;int32_t base;} J250IndirectDraw;
static inline int j250_indirect_draw(const void *data,uint32_t bytes,uint32_t offset,int indexed,J250IndirectDraw *out)
{
    uint32_t w[5]={0,0,0,0,0},n=indexed?20u:16u;
    if(!data||!out||(offset&3u)||offset>bytes||n>bytes-offset)return 0;
    memcpy(w,(const unsigned char*)data+offset,n);
    out->count=w[0];out->instances=w[1];out->start=w[2];out->first=w[indexed?4u:3u];out->base=0;
    if(indexed)memcpy(&out->base,w+3,4);
    return 1;
}
static inline const unsigned char *j250_input_address(const J250InputBuffer *b,const J250InputElement *e,
                                                    uint32_t vertex,uint32_t instance,uint32_t first_instance)
{
    uint32_t n=j250_input_size(e->format);
    if(!b->data||!n||b->offset>b->bytes||e->offset>b->bytes-b->offset||n>b->bytes-b->offset-e->offset)return 0;
    uint32_t i=vertex;
    if(e->per_instance){
        uint32_t relative=j250_divu(instance,e->step);
        if(relative>UINT32_MAX-first_instance)return 0;
        i=first_instance+relative;
    }
    uint32_t base=b->offset+e->offset;
    uint64_t off=(uint64_t)i*b->stride;
    if(off>b->bytes-base-n)return 0;
    return b->data+base+(uint32_t)off;
}
static inline int j250_input_fetch(const J250InputBuffer *b,const J250InputElement *e,
                                   uint32_t vertex,uint32_t instance,uint32_t first_instance,float out[4])
{
    const unsigned char *p=j250_input_address(b,e,vertex,instance,first_instance);
    if(!p)return 0;
    const J250IaFormat *f=&j250_ia[e->format];
    uint32_t lanes[4]={0,0,0,0x3f800000u};
    if(f->kind==IA_UINT||f->kind==IA_SINT)lanes[3]=1;
    if(e->format==26){
        uint32_t v;memcpy(&v,p,4);
        lanes[0]=j250_half_bits((v&2047u)<<4);
        lanes[1]=j250_half_bits(((v>>11)&2047u)<<4);
        lanes[2]=j250_half_bits((v>>22)<<5);
    }else if(f->vfd<4||(f->vfd>=32&&f->vfd<40)){
        memcpy(lanes,p,f->bytes);
    }else for(uint32_t j=0;j<f->lanes;j++){
        uint32_t v,mask;
        if(f->vfd>=56){
            uint32_t packed;memcpy(&packed,p,4);
            mask=j==3?3u:1023u;v=(packed>>(10*j))&mask;
        }else if(f->vfd<32){
            uint16_t word;memcpy(&word,p+2*j,2);v=word;mask=65535;
        }else{
            v=p[e->format==87&&!(j&1)?2-j:j];mask=255;
        }
        if(f->kind==IA_FLOAT)v=j250_half_bits(v);
        if(f->kind==IA_SINT||f->kind==IA_SNORM){
            if(v>mask/2)v|=~mask;
        }
        if(f->kind==IA_UNORM||f->kind==IA_SNORM){
            int32_t n=(int32_t)v,max=(int32_t)(f->kind==IA_UNORM?mask:mask/2);
            float value=n < -max?-1.f:(float)n/(float)max;
            memcpy(&v,&value,4);
        }
        lanes[j]=v;
    }
    memcpy(out,lanes,sizeof(lanes));
    return 1;
}
/* Repack only when the original stride/offset cannot be used directly.
 * Preserve hardware instance stepping by packing source records in order. */
static inline void j250_repack(unsigned char *dst,const J250InputBuffer *src,
                               const J250InputElement *e,uint32_t step,uint32_t bytes)
{
    J250InputElement attr=*e;attr.per_instance=0;
    for(uint32_t off=0,i=0;off<bytes;off+=step,i++){
        if(e->format==26){
            float xyz[4];j250_input_fetch(src,&attr,i,0,0,xyz);
            memcpy(dst+off,xyz,12);
        }else{
            memset(dst+off,0,step);
            memcpy(dst+off,j250_input_address(src,&attr,i,0,0),j250_input_size(e->format));
        }
    }
}
#endif
