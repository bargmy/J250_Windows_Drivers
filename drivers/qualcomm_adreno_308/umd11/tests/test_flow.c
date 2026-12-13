/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "../j250_sw_raster.h"
static J250Program p;
static const uint32_t header[]={0x50,0,0x03001062,0x1010f2,1,0x03000065,0x1020f2,0,0x02000068,2};
#define OP(n,op) (((uint32_t)(n)<<24)|(op))
#define IFNZ OP(3,31u|0x40000u)
#define IFZ OP(3,31u)
#define TMPDST 0x1000f2u
#define TMPSRC 0x100e46u
#define TMPX 0x10000au
#define INX 0x10100au
#define IMM 0x4001u
#define OUT 0x1020f2u
#define MOV OP(5,54u)
#define RET OP(1,62u)
static int compile(const uint32_t *body,size_t words)
{
    uint32_t code[1024];size_t n=sizeof(header)/4;
    assert(n+words<1024);memcpy(code,header,sizeof(header));memcpy(code+n,body,words*4);n+=words;code[1]=(uint32_t)n;
    return j250_program(&p,code,(uint32_t)n,2);
}
#define COMPILE(a) compile(a,sizeof(a)/4)
static int exec(float inx,float out[2][4])
{
    float in[2][4]={{0},{inx,0,0,0}};J250Constants cb[J250_VM_CB]={{0}};
    return j250_execute(&p,in,cb,out);
}
int main(void)
{
    float out[2][4];
    const uint32_t branch[]={IFNZ,INX,1,MOV,OUT,0,IMM,0x3f800000,
        OP(1,18),MOV,OUT,0,IMM,0x40000000,OP(1,21),RET};
    assert(COMPILE(branch));assert(exec(1,out)==1&&out[0][0]==1.f);assert(exec(0,out)==1&&out[0][3]==2.f);
    /* Loop increments r0, continues at 2, enters nested loop and exits it,
     * increments r1 for the remaining iterations, breaks outer at 5. */
    const uint32_t loop[]={MOV,TMPDST,0,IMM,0,MOV,TMPDST,1,IMM,0,
        OP(1,48),OP(7,30),TMPDST,0,TMPSRC,0,IMM,1,
        OP(7,32),TMPDST,1,TMPSRC,0,IMM,5,
        OP(3,3u|0x40000u),TMPX,1,
        OP(7,32),TMPDST,1,TMPSRC,0,IMM,2,
        OP(3,8u|0x40000u),TMPX,1,
        OP(1,48),IFZ,IMM,0,OP(1,2),OP(1,21),OP(1,22),
        OP(1,22),MOV,OUT,0,TMPSRC,0,RET};
    assert(COMPILE(loop));assert(exec(0,out)==1&&j250_bits(out[0][0])==5);
    const uint32_t retc[]={MOV,OUT,0,IMM,0x3f800000,OP(3,63u|0x40000u),INX,1,
        MOV,OUT,0,IMM,0x40000000,RET};
    assert(COMPILE(retc));assert(exec(1,out)==1&&out[0][0]==1.f);assert(exec(0,out)==1&&out[0][0]==2.f);
    const uint32_t early[]={MOV,OUT,0,IMM,0x3f800000,IFNZ,INX,1,RET,OP(1,21),MOV,OUT,0,IMM,0x40000000,RET};
    assert(COMPILE(early));assert(exec(1,out)==1&&out[0][0]==1.f);assert(exec(0,out)==1&&out[0][0]==2.f);
    const uint32_t discard[]={OP(3,13u|0x40000u),INX,1,MOV,OUT,0,IMM,0x3f800000,RET};
    assert(COMPILE(discard));assert(exec(1,out)==J250_VM_DISCARD);assert(exec(0,out)==J250_VM_OK);
    unsigned char pixels[4*4*4]={0};uint32_t depth[16];for(unsigned i=0;i<16;i++)depth[i]=j250_bits(1.f);
    J250DepthState ds={0};ds.depth_enable=ds.depth_write=1;ds.depth_func=2;
    J250Constants cb[J250_VM_CB]={{0}};int fault=0;
    J250SwTarget t={0};t.pixels=pixels;t.width=t.height=4;t.pitch=16;t.w=t.h=4;t.right=t.bottom=4;t.ps=&p;t.constants=cb;
    t.depth=depth;t.depth_pitch=4;t.ds=&ds;t.max_depth=1.f;t.execution_fault=&fault;
    J250SwVertex tri[3]={{{-1,-1,.5f,1},{1,1,1,1},{0,0}},{{-1,1,.5f,1},{1,1,1,1},{0,0}},{{1,1,.5f,1},{1,1,1,1},{0,0}}};
    j250_sw_triangle(&t,tri);for(unsigned i=0;i<16;i++){assert(depth[i]==j250_bits(1.f));assert(!pixels[i*4+3]);}assert(!fault);
    for(unsigned i=0;i<3;i++)tri[i].c[0]=0;
    j250_sw_triangle(&t,tri);unsigned written=0;for(unsigned i=0;i<16;i++)if(pixels[i*4+3]){written++;assert(depth[i]==j250_bits(.5f));}assert(written>0);
    const uint32_t infinite[]={OP(1,48),OP(1,58),OP(1,22),MOV,OUT,0,IMM,0,RET};
    assert(COMPILE(infinite));assert(exec(0,out)==J250_VM_FAULT);j250_sw_triangle(&t,tri);assert(fault);
    const uint32_t bad1[]={OP(1,2),MOV,OUT,0,IMM,0,RET};
    const uint32_t bad2[]={IFNZ,INX,1,MOV,OUT,0,IMM,0,RET};
    const uint32_t bad3[]={OP(1,18),MOV,OUT,0,IMM,0,RET};
    const uint32_t bad4[]={OP(1,48),OP(1,21),OP(1,22),MOV,OUT,0,IMM,0,RET};
    assert(!COMPILE(bad1));assert(!COMPILE(bad2));assert(!COMPILE(bad3));assert(!COMPILE(bad4));
    /* Mutations stress structured jump resolution and the instruction budget. */
    uint32_t rng=71,accepted=0;uint32_t mutation[sizeof(loop)/4];
    for(unsigned i=0;i<10000;i++){
        memcpy(mutation,loop,sizeof(loop));rng=rng*1664525u+1013904223u;unsigned j=rng%(sizeof(loop)/4);
        rng=rng*1664525u+1013904223u;mutation[j]^=1u<<(rng>>27);
        if(COMPILE(mutation)){int status=exec(1,out);assert(status>=-1&&status<=1);accepted++;}
    }
    printf("PASS: structured IF/ELSE, nested loops, break/continue, RET/RETC, discard before depth writes, budget fault, malformed nesting, 10000 mutations (%u accepted)\n",accepted);
    return 0;
}
