/* SPDX-License-Identifier: MIT
 * Input assembler helpers for float/normalized attributes. Offsets and steps
 * are checked before any byte is accessed. No external integer divide helper.
 */
#ifndef J250_INPUT_FETCH_H
#define J250_INPUT_FETCH_H
#include <stdint.h>
#include <string.h>
#define J250_IA_SLOTS 32u
#define J250_IA_REGS 8u
#define J250_IA_FLOAT1 1u
#define J250_IA_FLOAT2 2u
#define J250_IA_FLOAT3 3u
#define J250_IA_FLOAT4 4u
#define J250_IA_UNORM8 5u
#define J250_IA_UINT8 6u
#define J250_IA_SINT8 7u
#define J250_IA_SNORM8 8u
#define J250_IA_HALF2 9u
#define J250_IA_HALF4 10u
#define J250_IA_UNORM16_2 11u
#define J250_IA_SNORM16_2 12u
#define J250_IA_BGRA8_UNORM 13u
#define J250_IA_SINT16_2 14u
#define J250_IA_UINT16_2 15u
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
{return (fmt>=1u&&fmt<=4u)?fmt*4u:((fmt>=5u&&fmt<=9u)||(fmt>=11u&&fmt<=15u))?4u:fmt==10u?8u:0u;}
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
    out[0]=out[1]=out[2]=0.f;out[3]=1.f;
    if(e->format<=4u){memcpy(out,p,e->format*4u);return 1;}
    if(e->format==J250_IA_SINT16_2||e->format==J250_IA_UINT16_2){
        uint16_t pair[2];uint32_t lanes[4]={0,0,0,1};
        memcpy(pair,p,sizeof(pair));
        for(unsigned j=0;j<2;j++){
            lanes[j]=pair[j];
            if(e->format==J250_IA_SINT16_2&&(pair[j]&0x8000u))lanes[j]|=0xffff0000u;
        }
        memcpy(out,lanes,sizeof(lanes));return 1;
    }
    for(uint32_t j=0;j<4;j++){
        int v=p[j];if(e->format>=J250_IA_SINT8&&v>=128)v-=256;
        if(e->format==J250_IA_UNORM8)out[j]=(float)v/255.f;
        else if(e->format==J250_IA_SNORM8)out[j]=v<=-127?-1.f:(float)v/127.f;
        else {uint32_t bits=(uint32_t)v;memcpy(out+j,&bits,4);}
    }
    return 1;
}
#endif
