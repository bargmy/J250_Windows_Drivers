/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#define J250_TEST_RGB_ONLY 1
#include "../j250_compositor.h"
#include "../j250_native_clip.h"
typedef uint32_t UINT;
#include "../texture_programs.h"
static unsigned randword(unsigned *s){*s=*s*1664525u+1013904223u;return *s;}
static void sample(const void *ctx,const J250Instruction *ins,float u,float v,float w,float out[4])
{(void)ctx;(void)ins;(void)w;out[0]=u;out[1]=v;out[2]=.25f;out[3]=.875f;}
static void compare(const J250Program *p,const J250CompPlan *plan,const float in[3][4],const J250Constants *cb)
{
    float rgba[4],uv[2]={0},out[3][4],tex[4];
    assert(j250_comp_vertex(plan,in,cb,rgba,uv));
    if(plan->textured){sample(NULL,NULL,uv[0],uv[1],0,tex);for(unsigned j=0;j<(plan->rgb_only?3u:4u);j++)rgba[j]*=tex[j];}
    assert(j250_execute_full(p,in,cb,out,sample,NULL)==J250_VM_OK);
    for(unsigned j=0;j<4;j++)assert(j250_abs(rgba[j]-out[0][j])<1e-6f);
}
int main(void)
{
    J250Program p;J250CompPlan plan;unsigned rng=42;
    assert(j250_same_blocks(32,64,96,128,33,65,95,127));
    assert(!j250_same_blocks(32,64,96,128,31,65,95,127));
    assert(!j250_same_blocks(32,64,96,128,33,65,97,127));
    assert(!j250_same_blocks(32,64,96,128,33,65,95,129));
    assert(j250_join_bounds(0,0,540,960,32,64,540,960));
    assert(j250_join_bounds(64,64,320,320,96,96,352,352));
    assert(!j250_join_bounds(0,0,540,960,32,32,64,64));
    assert(!j250_join_bounds(0,0,128,128,128,0,256,128));
    assert(!j250_join_bounds(0,0,0,0,0,0,540,960));
    assert(j250_program(&p,texps,sizeof(texps)/4,2)&&j250_comp_plan(&p,&plan)&&plan.textured);
    assert(!j250_comp_opaque(&plan,1));
    for(unsigned i=0;i<10000;i++){
        float in[3][4]={{0}};
        for(unsigned r=1;r<3;r++)for(unsigned j=0;j<4;j++)in[r][j]=(float)(randword(&rng)>>24)/255.f;
        compare(&p,&plan,in,NULL);
    }
    /* RT Start atlas: sample(v1.xy).rgb * v2.rgb, v2.a. */
    p.inputs[1]=3;p.inputs[2]=15;
    p.ins[0].a[1].index=1;
    p.ins[1].a[0].mask=7;p.ins[1].a[2].index=2;
    p.ins[2]=(J250Instruction){.op=54,.sources=1,.a={
        {.type=2,.mask=8},{.type=1,.index=2,.swizzle=255}}};
    p.count=3;
    assert(j250_comp_plan(&p,&plan)&&plan.rgb_only);
    for(unsigned a=0;a<256;a++){
        float atlas[3][4]={{0},{.4f,.7f,0,0},{.6f,.2f,.9f,a/255.f}};
        compare(&p,&plan,atlas,NULL);
    }
    /* Plain sample with coordinates v1.xy (not the hardcoded v2 register). */
    uint32_t code[]={0x50,0,0x0300005a,0x106000,0,0x04001858,0x107000,0,0x5555,
        0x03001062,0x101032,1,0x03000065,0x1020f2,0,
        0x09000045,0x1020f2,0,0x101046,1,0x107e46,0,0x106000,0,0x0100003e};
    code[1]=sizeof(code)/4;assert(j250_program(&p,code,code[1],2)&&j250_comp_plan(&p,&plan));
    assert(j250_comp_opaque(&plan,1)&&!j250_comp_opaque(&plan,0));
    float in[3][4]={{0},{.2f,.8f,.1f,.5f},{0}},out[3][4];
    compare(&p,&plan,in,NULL);
    /* Constant color and swizzle. */
    uint32_t constant[]={0x50,0,0x04000059,0x208e46,0,1,0x03000065,0x1020f2,0,0x06000036,0x1020f2,0,0x2081b6,0,0,0x0100003e};
    constant[1]=sizeof(constant)/4;assert(j250_program(&p,constant,constant[1],2)&&j250_comp_plan(&p,&plan));
    float k[4]={.1f,.3f,.5f,.7f};J250Constants cb[J250_VM_CB]={{k,16}};compare(&p,&plan,in,cb);
    cb[0].bytes=4;compare(&p,&plan,in,cb);
    /* Affine opacity/color, including dynamic constant-buffer updates. */
    cb[0].bytes=16;p.inputs[1]=15;
    J250Instruction *op=&p.ins[0];
    op->a[2]=op->a[1];op->a[1]=(J250Operand){.type=1,.index=1,.swizzle=0xe4};
    op->a[3]=(J250Operand){.type=4,.literal={0x3d800000u}};
    for(unsigned i=0;i<3;i++){
        op->op=i==0?0:i==1?56:50;op->sources=i==2?3:2;
        assert(j250_comp_plan(&p,&plan));
        for(unsigned n=0;n<512;n++){
            k[1]=(float)(randword(&rng)>>24)/255.f;
            in[1][2]=(float)(randword(&rng)>>24)/255.f;
            compare(&p,&plan,in,cb);
        }
    }
    op->a[2]=op->a[1];assert(!j250_comp_plan(&p,&plan));
    /* A position-only VS with one input register is now accepted. */
    uint32_t position[]={0x10040,0,0x0300005f,0x1010f2,0,0x04000067,0x1020f2,0,1,0x05000036,0x1020f2,0,0x101e46,0,0x0100003e};
    position[1]=sizeof(position)/4;assert(j250_program(&p,position,position[1],1));
    in[0][3]=1.f;assert(j250_execute_full(&p,in,NULL,out,NULL,NULL)==J250_VM_OK&&out[0][3]==1.f);
    assert(!j250_comp_plan(&p,&plan));
    /* Reordered sample channels or nonlinear/sample-squared shaders may not
     * silently enter the fixed native path. */
    assert(j250_program(&p,texps,sizeof(texps)/4,2));
    p.ins[0].a[2].swizzle=0;assert(!j250_comp_plan(&p,&plan));
    assert(j250_program(&p,texps,sizeof(texps)/4,2));p.ins[1].a[2]=p.ins[1].a[1];assert(!j250_comp_plan(&p,&plan));
    assert(j250_program(&p,texps,sizeof(texps)/4,2));p.ins[1].sat=1;assert(!j250_comp_plan(&p,&plan));
    /* 2D clipped triangle, uniform W=2, linear texture/color attributes. */
    J250SwVertex tri[3]={{{-4,0,1,2},{0,0,0,1},{0,0}},{{0,2,1,2},{1,0,0,1},{1,0}},{{0,-2,1,2},{1,0,0,1},{1,1}}};
    J250SwVertex poly[J250_NATIVE_MAX_CLIPPED];uint32_t n;
    assert(j250_native_clip(tri,poly,&n)&&n==4);
    unsigned intersections=0;for(unsigned i=0;i<n;i++){
        assert(poly[i].p[3]==1&&poly[i].p[2]==.5f);
        if(poly[i].p[0]==-1.f){assert(poly[i].uv[0]==.5f&&poly[i].c[0]==.5f);intersections++;}
    }
    assert(intersections==2);tri[1].p[3]=1;assert(!j250_native_clip(tri,poly,&n));tri[1].p[3]=2;
    /* Fuzz affine triangles and verify every emitted lane fits the wire. */
    for(unsigned i=0;i<10000;i++){
        for(unsigned j=0;j<3;j++)for(unsigned k0=0;k0<3;k0++)tri[j].p[k0]=(float)((int)(randword(&rng)>>24)-128)/16.f;
        assert(j250_native_clip(tri,poly,&n)&&n<=J250_NATIVE_MAX_CLIPPED);
        for(unsigned j=0;j<n;j++){
            assert(poly[j].p[0]>=-1&&poly[j].p[0]<=1&&poly[j].p[1]>=-1&&poly[j].p[1]<=1&&poly[j].p[2]>=0&&poly[j].p[2]<=1&&poly[j].p[3]==1);
            for(unsigned k0=0;k0<4;k0++)assert(poly[j].c[k0]>=0&&poly[j].c[k0]<=1);
        }
    }
    /* BGRX reference sampler ignores X, target preserves it. */
    unsigned char px[]={64,128,255,7};J250SwTexture tex={px,1,1,4,2,0,0};float c[4];
    j250_sample(&tex,.5f,.5f,0,c);assert(c[0]==1.f&&c[3]==1.f&&j250_abs(c[2]-64.f/255.f)<1e-6f);
    J250SwTarget target={0};target.pixels=px;target.pitch=4;target.bgra=2;
    float red[4]={1,0,0,.2f};j250_store(&target,0,0,red);assert(px[0]==0&&px[1]==0&&px[2]==255&&px[3]==7);
    puts("PASS: compositor sample/color specialization, 10000 VM comparisons, uniform-W clipping, 10000 clipped triangles, BGRX alpha, rejection of non-equivalent shaders");
    return 0;
}
