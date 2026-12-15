/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../j250_sw_raster.h"
#define UINT uint32_t
#include "../programs.h"
static J250Program vs,ps;
static const uint32_t transform[]={
    0x10050,0,0x100086a,
    0x04000059,0x208e46,0,4, /* cb0[4], immediate indexing */
    0x0300005f,0x1010f2,0,0x0300005f,0x1010f2,1,
    0x04000067,0x1020f2,0,1,0x03000065,0x1020f2,1,
    0x08000011,0x102012,0,0x101e46,0,0x208e46,0,0,
    0x08000011,0x102022,0,0x101e46,0,0x208e46,0,1,
    0x08000011,0x102042,0,0x101e46,0,0x208e46,0,2,
    0x08000011,0x102082,0,0x101e46,0,0x208e46,0,3,
    0x05000036,0x1020f2,1,0x101e46,1,0x0100003e};
static const uint32_t color[]={
    0x50,0,0x100086a,0x03001062,0x1010f2,1,0x03000065,0x1020f2,0,
    0x0a002038,0x1020f2,0,0x101e46,1,0x4002,0x3f000000,0x3f800000,0x3f800000,0x3f800000,
    0x0100003e};
static unsigned random_word(unsigned *state){*state=*state*1664525u+1013904223u;return *state;}
static void alu(uint32_t op,uint32_t a,uint32_t b,uint32_t c,uint32_t expected)
{
    uint32_t code[24]={0x50,0,0x100086a,0x03001062,0x1010f2,1,0x03000065,0x1020f2,0};
    unsigned n=j250_sources(op),i=9;assert(n>=1&&n<=3);
    code[i++]=(3u+2u*n)<<24|op;code[i++]=0x1020f2;code[i++]=0;
    code[i++]=0x101e46;code[i++]=1;
    if(n>=2){code[i++]=0x4001;code[i++]=b;}
    if(n>=3){code[i++]=0x4001;code[i++]=c;}
    code[i++]=0x0100003e;code[1]=i;
    assert(j250_program(&ps,code,i,2));
    J250Constants cb[J250_VM_CB]={{0}};float in[2][4]={{0}},out[2][4];
    for(unsigned k=0;k<4;k++)in[1][k]=j250_float(a);
    j250_execute(&ps,in,cb,out);
    for(unsigned k=0;k<4;k++)assert(j250_bits(out[0][k])==expected);
    if(j250_mask_result(op)){code[9]|=0x2000u;assert(!j250_program(&ps,code,i,2));}
}
static void test_alu(void)
{
    alu(1,0x12345678,0x00ff00ff,0,0x00340078);
    alu(24,j250_bits(2.f),j250_bits(2.f),0,UINT32_MAX);
    alu(29,j250_bits(-2.f),j250_bits(2.f),0,0);
    alu(30,UINT32_MAX,1,0,0);
    alu(32,0x80000000u,0x80000000u,0,UINT32_MAX);
    alu(33,0x80000000u,1,0,0);
    alu(34,0x80000000u,1,0,UINT32_MAX);
    alu(35,0xffffffffu,2,3,1);
    alu(36,0x80000000u,1,0,1);
    alu(37,0x80000000u,1,0,0x80000000u);
    alu(39,1,2,0,UINT32_MAX);
    alu(40,0x80000000u,0,0,0x80000000u);
    alu(41,1,63,0,0x80000000u);
    alu(42,0x80000000u,4,0,0xf8000000u);
    alu(43,0xfffffffeu,0,0,j250_bits(-2.f));
    alu(49,j250_bits(1.f),j250_bits(2.f),0,UINT32_MAX);
    alu(55,UINT32_MAX,j250_bits(4.f),j250_bits(5.f),j250_bits(4.f));
    alu(55,0,j250_bits(4.f),j250_bits(5.f),j250_bits(5.f));
    alu(57,0x7fc00000u,j250_bits(2.f),0,UINT32_MAX);
    alu(59,0xf0f0f0f0u,0,0,0x0f0f0f0fu);
    alu(60,0xf0,0xf,0,0xff);
    alu(79,0xffffffffu,1,0,0);
    alu(80,0xffffffffu,1,0,UINT32_MAX);
    alu(82,0xffffffffu,2,3,1);
    alu(83,0xffffffffu,1,0,0xffffffffu);
    alu(84,0xffffffffu,1,0,1);
    alu(85,0x80000000u,4,0,0x08000000u);
    alu(86,42,0,0,j250_bits(42.f));
    alu(87,0xf0,0xa0,0,0x50);
}

int main(void)
{
    J250Constants cb[J250_VM_CB]={{0}};
    float in[2][4]={{1,2,3,1},{.8f,.4f,.2f,1}},out[2][4];
    assert(j250_program(&vs,vsCode,sizeof(vsCode)/4,1));
    assert(j250_program(&ps,psCode,sizeof(psCode)/4,2));
    j250_execute(&vs,in,cb,out);assert(!memcmp(in,out,sizeof(in)));
    j250_execute(&ps,in,cb,out);assert(!memcmp(in[1],out[0],16));
    uint32_t program[sizeof(transform)/4];memcpy(program,transform,sizeof(program));program[1]=sizeof(program)/4;
    program[3]|=0x800u;program[6]=0;
    assert(j250_program(&vs,program,program[1],1)&&vs.cb_rows[0]==4);
    program[6]=3;assert(!j250_program(&vs,program,program[1],1));
    program[6]=4;assert(j250_program(&vs,program,program[1],1));
    program[3]|=0x1000u;assert(!j250_program(&vs,program,program[1],1));
    program[3]=transform[3];
    assert(j250_program(&vs,program,program[1],1));
    float matrix[4][4]={{2,0,0,1},{0,3,0,0},{0,0,4,0},{0,0,0,1}};
    cb[0].data=matrix;cb[0].bytes=sizeof(matrix);
    j250_execute(&vs,in,cb,out);assert(out[0][0]==3&&out[0][1]==6&&out[0][2]==12&&out[0][3]==1);
    {
        uint16_t plan[J250_VM_INS];float attr[3][4]={{0}},pos[4];
        memcpy(attr,in,sizeof(in));
        vs.outputs[5]=vs.outputs[0];vs.outputs[0]=0;vs.position_reg=5;
        for(unsigned i=0;i<4;i++)vs.ins[i].a[0].index=5;
        vs.ins[4].op=51; /* unrelated varying */
        int n=j250_position_plan(&vs,plan);assert(n==4);
        j250_position(&vs,plan,n,attr,cb,pos);assert(!memcmp(pos,out[0],16));
        vs.ins[0].a[1].index=4;
        assert(!j250_position_plan(&vs,plan));
        assert(j250_program(&vs,program,program[1],1));
    }
    cb[0].bytes=16;j250_execute(&vs,in,cb,out);assert(out[0][0]==3&&out[0][1]==0&&out[0][2]==0&&out[0][3]==0);
    cb[0].bytes=sizeof(matrix);
    uint32_t pixel[sizeof(color)/4];memcpy(pixel,color,sizeof(pixel));pixel[1]=sizeof(pixel)/4;
    assert(j250_program(&ps,pixel,pixel[1],2));
    j250_execute(&ps,in,cb,out);assert(out[0][0]==.4f&&out[0][1]==.4f&&out[0][2]==.2f&&out[0][3]==1);
    /* Malformed code must fail without reading beyond the provided length. */
    for(unsigned n=2;n<sizeof(program)/4;n++){uint32_t saved=program[1];program[1]=n;assert(!j250_program(&vs,program,n,1));program[1]=saved;}
    assert(!j250_program(&vs,program,program[1],2));
    unsigned state=1,accepted=0;
    for(unsigned i=0;i<20000;i++){
        uint32_t mutation[sizeof(program)/4];memcpy(mutation,program,sizeof(mutation));
        unsigned k=2+random_word(&state)%(mutation[1]-2);mutation[k]^=1u<<(random_word(&state)%32);
        if(j250_program(&vs,mutation,mutation[1],1)){accepted++;j250_execute(&vs,in,cb,out);}
    }
    /* 8x8 render target, 12 pixels/row (padding guard), color shader + clipping. */
    unsigned char data[8*48];memset(data,0,sizeof(data));
    J250SwTarget t={0};t.pixels=data;t.width=t.height=8;t.pitch=48;t.w=t.h=8;t.right=t.bottom=8;t.ps=&ps;t.constants=cb;
    J250SwVertex tri[3]={{{-1,-1,.5f,1},{1,.5f,.25f,1},{0,0}},{{0,1,.5f,1},{1,.5f,.25f,1},{0,0}},{{1,-1,.5f,1},{1,.5f,.25f,1},{0,0}}};
    j250_sw_triangle(&t,tri);
    unsigned count=0;
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<12;x++){
        unsigned char *p=data+y*48+x*4;
        if(p[3]){assert(x<8&&p[0]==128&&p[1]==128&&p[2]==64&&p[3]==255);count++;}
        else assert(!p[0]&&!p[1]&&!p[2]);
    }
    assert(count==32);
    /* Full screen pair: alpha blend detects gaps and double-covered shared edge. */
    memset(data,0,sizeof(data));t.ps=NULL;t.swizzle=0xe4;t.bgra=1;t.blend=2;
    J250SwVertex a={{-1,-1,.5f,1},{1,0,0,.5f},{0,0}},b={{-1,1,.5f,1},{1,0,0,.5f},{0,0}},c={{1,1,.5f,1},{1,0,0,.5f},{0,0}},d={{1,-1,.5f,1},{1,0,0,.5f},{0,0}};
    J250SwVertex q[3]={a,b,c};j250_sw_triangle(&t,q);q[1]=c;q[2]=d;j250_sw_triangle(&t,q);
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++){unsigned char *p=data+y*48+x*4;assert(p[0]==0&&p[1]==0&&p[2]==128&&p[3]==128);}
    /* Scissor and homogeneous near-plane clipping. */
    memset(data,0,sizeof(data));t.blend=0;t.left=3;t.top=2;t.right=5;t.bottom=6;
    q[0]=a;q[1]=b;q[2]=c;q[0].p[0]=-1.5f;q[0].p[2]=-.1f;
    j250_sw_triangle(&t,q);count=0;
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)if(data[y*48+x*4+3]){assert(x>=3&&x<5&&y>=2&&y<6);count++;}
    assert(count>0);
    /* W varies: near-equal screen coordinates but perspective weights differ. */
    memset(data,0,sizeof(data));t.left=t.top=0;t.right=t.bottom=8;t.bgra=0;
    q[0]=(J250SwVertex){{-1,-1,.5f,1},{1,0,0,1},{0,0}};q[1]=(J250SwVertex){{-2,2,1,2},{0,1,0,1},{0,0}};q[2]=(J250SwVertex){{2,-2,1,2},{0,0,1,1},{0,0}};
    j250_sw_triangle(&t,q);assert(data[6*48+1*4]>data[6*48+1*4+1]&&data[6*48+1*4]>data[6*48+1*4+2]);
    /* Depth and stencil: front-face replace, depth failure increment, depth read-only. */
    uint32_t depth[64];for(unsigned i=0;i<64;i++)depth[i]=j250_depth_clear(0,1,3,1.f,0);
    J250DepthState ds={0};ds.depth_enable=ds.depth_write=ds.stencil_enable=1;ds.depth_func=2;
    ds.read_mask=ds.write_mask=255;ds.face[0]=ds.face[1]=(J250StencilFace){1,8,1,7,3};
    t.depth=depth;t.depth_pitch=8;t.depth24=1;t.ds=&ds;t.stencil_ref=4;t.min_depth=0;t.max_depth=1;
    memset(data,0,sizeof(data));q[0]=a;q[1]=b;q[2]=c;j250_sw_triangle(&t,q);
    assert((depth[1]>>24)==4&&(depth[1]&0xffffffu)==j250_depth24(.5f));
    for(unsigned i=0;i<3;i++)q[i].p[2]=.75f;
    j250_sw_triangle(&t,q);assert((depth[1]>>24)==5&&(depth[1]&0xffffffu)==j250_depth24(.5f));
    t.depth_flags=3;for(unsigned i=0;i<3;i++)q[i].p[2]=.25f;
    j250_sw_triangle(&t,q);assert((depth[1]>>24)==5&&(depth[1]&0xffffffu)==j250_depth24(.5f));
    assert(j250_depth_clear(0xff000000,1,1,0,0)==0xff000000);
    assert(j250_depth_clear(0xabcdef,1,2,1,17)==0x11abcdef);
    t.depth24=0;t.depth16=1;t.depth_flags=0;
    depth[1]=j250_depth16(1.f);
    assert(depth[1]==65535&&j250_depth16(-1.f)==0&&j250_depth16(2.f)==65535);
    assert(j250_depth_test(&t,1,0,1,.5f)&&depth[1]==32768);
    assert(!j250_depth_test(&t,1,0,1,.5f)&&depth[1]==32768);
    t.depth_flags=1;
    assert(j250_depth_test(&t,1,0,1,0.f)&&depth[1]==32768);
    t.depth16=0;
    /* General blend: independent RGB/alpha equation, mask and blend factor. */
    t.depth=NULL;t.ds=NULL;t.depth_flags=0;t.bgra=0;t.bs=NULL;
    unsigned char *px=data;px[0]=64;px[1]=128;px[2]=192;px[3]=128;
    const float rgba[4]={.8f,.2f,.4f,.5f};
    J250BlendState bs={1,2,2,2,2,2,4,5};t.bs=&bs;
    j250_store(&t,0,0,rgba);assert(px[0]==140&&px[1]==128&&px[2]==0&&px[3]==128);
    bs=(J250BlendState){1,14,15,1,2,2,5,15};
    for(unsigned i=0;i<4;i++)t.blend_factor[i]=.25f;
    px[0]=0;px[1]=0;px[2]=0;px[3]=255;
    j250_store(&t,0,0,rgba);assert(px[0]==51&&px[1]==13&&px[2]==26&&px[3]==255);
    bs.enable=0;bs.mask=2;j250_store(&t,0,0,rgba);assert(px[0]==51&&px[1]==51&&px[2]==26&&px[3]==255);
    assert(j250_blend_factor(11,3,rgba,rgba,rgba)==1.f);
    assert(j250_blend_factor(11,0,rgba,rgba,rgba)==.5f);
    assert(j250_blend_channel(3,.2f,.5f,1,1)>.29f);
    assert(j250_blend_channel(4,.2f,.5f,0,0)==.2f);
    assert(j250_blend_channel(5,.2f,.5f,0,0)==.5f);
    assert(!j250_blend_valid(16)&&!j250_blend_valid(13));
    /* Four BGRA texels with padding: sample centers, seams and negative UVs. */
    unsigned char texels[24]={0,0,255,255, 0,255,0,255, 99,99,99,99,
                              255,0,0,255, 255,255,255,255, 99,99,99,99};
    J250SwTexture tex={texels,2,2,12,1,0};float sample[4];
    j250_sample(&tex,.25f,.25f,0,sample);assert(sample[0]==1&&sample[1]==0&&sample[2]==0&&sample[3]==1);
    j250_sample(&tex,.5f,.5f,1,sample);assert(sample[0]==.5f&&sample[1]==.5f&&sample[2]==.5f&&sample[3]==1);
    j250_sample(&tex,-.25f,.25f,0,sample);assert(sample[0]==1);
    tex.bits=1u<<2;j250_sample(&tex,-.25f,.25f,0,sample);assert(sample[1]==1);
    j250_sample(&tex,0,.25f,1,sample);assert(sample[0]==.5f&&sample[1]==.5f);
    tex.bits=2u<<2;j250_sample(&tex,1.25f,.25f,0,sample);assert(sample[1]==1);
    j250_sample(&tex,-.25f,.25f,0,sample);assert(sample[0]==1);
    j250_sample(&tex,j250_float(0x7f800000),.25f,1,sample);assert(sample[0]==0&&sample[3]==0);
    /* Texture modulation through the clipped, perspective-correct rasterizer. */
    memset(data,0,sizeof(data));t.bs=NULL;t.blend=0;t.texture=&tex;tex.bits=3;
    q[0]=a;q[1]=b;q[2]=c;
    for(unsigned i=0;i<3;i++){q[i].uv[0]=.25f;q[i].uv[1]=.25f;q[i].c[0]=.5f;q[i].c[1]=1.f;q[i].c[2]=1.f;q[i].c[3]=1.f;}
    j250_sw_triangle(&t,q);count=0;
    for(unsigned y=0;y<8;y++)for(unsigned x=0;x<8;x++)if(data[y*48+x*4+3]){unsigned char *p=data+y*48+x*4;assert(p[0]==128&&p[1]==0&&p[2]==0&&p[3]==255);count++;}
    assert(count>0);
    /* Non-power-of-two freestanding modulo and mirrored addressing. */
    for(uint32_t period=1;period<=8192;period+=19){
        for(unsigned i=0;i<25;i++){uint32_t n=random_word(&state);assert(j250_umod(n,period)==n%period);}
    }
    assert(j250_texel_address(-4,3,1)==2&&j250_texel_address(4,3,2)==1);
    /* Fuzz bounded texture addresses without reading padding/out of bounds. */
    for(unsigned i=0;i<10000;i++){
        tex.bits=(random_word(&state)%3u)<<2;tex.bits|=(random_word(&state)%3u)<<4;
        float u=j250_float(random_word(&state)),v=j250_float(random_word(&state));
        j250_sample(&tex,u,v,i&1u,sample);
        for(unsigned j=0;j<4;j++)assert(sample[j]>=0.f&&sample[j]<=1.f);
    }
    test_alu();
    printf("PASS: SM4/SM5 evaluator, 20000 shader mutations (%u accepted), transforms, short constants, saturation, clipping, scissor, perspective, shared-edge blend, depth/stencil, general blend, texture sampling and 10000 UV mutations, 29 ALU cases\n",accepted);
    return 0;
}
