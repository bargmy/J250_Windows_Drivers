/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "../j250_input_fetch.h"
int main(void)
{
    unsigned formats=0;
    for(unsigned fmt=0;fmt<256;fmt++){
        unsigned n=j250_input_size(fmt);
        if(!n)continue;
        unsigned char data[33]={0},packedData[32];
        J250InputBuffer b={data,1+2*n,n,1};
        J250InputElement e={0,0,fmt,0,0};
        float value[4];unsigned step=fmt==26?12:(n+3u)&~3u;
        assert(j250_input_capacity(&b,&e)==2);
        assert(j250_input_fetch(&b,&e,1,0,0,value));
        j250_repack(packedData,&b,&e,step,step*2);
        assert(!memcmp(packedData,data,step*2));
        b.bytes--;assert(!j250_input_fetch(&b,&e,1,0,0,value));
        formats++;
    }
    assert(formats==43&&!j250_input_size(UINT32_MAX));
    {
        uint32_t word=(15u<<6)|(16u<<17)|(17u<<27);
        J250InputBuffer b={(const unsigned char*)&word,4,0,0};
        J250InputElement e={0,0,26,0,0};float xyz[4];
        j250_repack((unsigned char*)xyz,&b,&e,12,12);
        assert(xyz[0]==1&&xyz[1]==2&&xyz[2]==4);
        e.format=24;word=1023u|(3u<<30);
        assert(j250_input_fetch(&b,&e,0,0,0,xyz)&&xyz[0]==1&&xyz[1]==0&&xyz[3]==1);
        e.format=87;word=0xff0000ffu;
        assert(j250_input_fetch(&b,&e,0,0,0,xyz)&&xyz[0]==0&&xyz[2]==1&&xyz[3]==1);
        assert(j250_half_bits(1)==0x33800000&&j250_half_bits(0xfc00)==0xff800000);
    }
    float vertices[4][3]={{1,2,3},{4,5,6},{7,8,9},{10,11,12}},out[4];
    unsigned char colors[5][4]={{0,127,255,255},{255,0,0,255},{0,255,0,255},{0,0,255,255},{64,128,192,255}};
    J250InputBuffer v={(const unsigned char*)vertices,sizeof(vertices),12,0};
    J250InputElement pos={0,0,J250_IA_FLOAT3,0,0};
    J250InputBuffer c={(const unsigned char*)colors,sizeof(colors),4,0};
    J250InputElement col={3,0,J250_IA_UNORM8,1,2};
    assert(j250_input_capacity(&v,&pos)==4);
    assert(j250_input_fetch(&v,&pos,2,0,0,out)&&out[0]==7&&out[2]==9&&out[3]==1);
    assert(!j250_input_fetch(&v,&pos,4,0,0,out));
    assert(j250_input_fetch(&c,&col,0,0,1,out)&&out[0]==1&&out[1]==0);
    assert(j250_input_fetch(&c,&col,999,1,1,out)&&out[0]==1&&out[1]==0);
    assert(j250_input_fetch(&c,&col,999,2,1,out)&&out[0]==0&&out[1]==1);
    assert(j250_input_fetch(&c,&col,999,5,1,out)&&out[2]==1);
    assert(!j250_input_fetch(&c,&col,999,8,1,out));
    assert(!j250_input_fetch(&c,&col,999,2,UINT32_MAX,out));
    col.step=0;assert(j250_input_fetch(&c,&col,999,UINT32_MAX,4,out)&&out[0]==64.f/255.f);
    col.format=J250_IA_SNORM8;assert(j250_input_fetch(&c,&col,0,0,4,out)&&out[1]==-1.f);
    col.format=J250_IA_UINT8;uint32_t bits[4];assert(j250_input_fetch(&c,&col,0,0,4,out));memcpy(bits,out,16);assert(bits[0]==64&&bits[3]==255);
    col.format=J250_IA_SINT8;assert(j250_input_fetch(&c,&col,0,0,4,out));memcpy(bits,out,16);assert(bits[1]==(uint32_t)-128&&bits[3]==UINT32_MAX);
    unsigned char packed[]={0,0,128,255,127,255,255,0,0};
    J250InputBuffer pairs={packed,sizeof(packed),4,1};
    J250InputElement xy={0,0,J250_IA_SINT16_2,0,0};
    assert(j250_input_capacity(&pairs,&xy)==2);
    assert(j250_input_fetch(&pairs,&xy,0,0,0,out));memcpy(bits,out,16);
    assert(bits[0]==0xffff8000u&&bits[1]==32767&&bits[2]==0&&bits[3]==1);
    assert(j250_input_fetch(&pairs,&xy,1,0,0,out));memcpy(bits,out,16);
    assert(bits[0]==UINT32_MAX&&bits[1]==0);
    xy.format=J250_IA_UINT16_2;
    assert(j250_input_fetch(&pairs,&xy,1,0,0,out));memcpy(bits,out,16);
    assert(bits[0]==65535&&bits[1]==0);
    pairs.bytes--;assert(!j250_input_fetch(&pairs,&xy,1,0,0,out));
    xy.format=J250_IA_SINT16_4;
    assert(!j250_input_fetch(&pairs,&xy,0,0,0,out));
    pairs.bytes++;assert(j250_input_capacity(&pairs,&xy)==1);
    assert(j250_input_fetch(&pairs,&xy,0,0,0,out));memcpy(bits,out,16);
    assert(bits[0]==0xffff8000u&&bits[1]==32767&&bits[2]==UINT32_MAX&&bits[3]==0);
    xy.format=J250_IA_UINT16_4;
    assert(j250_input_fetch(&pairs,&xy,0,0,0,out));memcpy(bits,out,16);
    assert(bits[0]==32768&&bits[1]==32767&&bits[2]==65535&&bits[3]==0);
    v.offset=12;assert(j250_input_capacity(&v,&pos)==3);v.stride=0;assert(j250_input_capacity(&v,&pos)==UINT32_MAX);
    assert(j250_input_fetch(&v,&pos,UINT32_MAX,0,0,out)&&out[0]==4);
    v.stride=UINT32_MAX;assert(!j250_input_fetch(&v,&pos,UINT32_MAX,0,0,out));
    pos.offset=UINT32_MAX;assert(!j250_input_fetch(&v,&pos,0,0,0,out));
    uint32_t args[]={99,6,7,8,0xfffffffdu,10};J250IndirectDraw draw;
    assert(j250_indirect_draw(args,sizeof(args),4,1,&draw)&&draw.count==6&&draw.instances==7&&draw.start==8&&draw.base==-3&&draw.first==10);
    assert(j250_indirect_draw(args,sizeof(args),4,0,&draw)&&draw.first==0xfffffffdu&&draw.base==0);
    assert(!j250_indirect_draw(args,sizeof(args),8,1,&draw));assert(!j250_indirect_draw(args,sizeof(args),1,0,&draw));
    assert(!j250_indirect_draw(args,sizeof(args),UINT32_MAX,0,&draw));
    uint32_t rng=1;for(unsigned i=0;i<50000;i++){
        rng=rng*1664525u+1013904223u;uint32_t a=rng;rng=rng*1664525u+1013904223u;uint32_t b=rng|1u;
        assert(j250_divu(a,b)==a/b);assert(j250_divu(a,b&255u)==a/(b&255u));
    }
    puts("PASS: multi-slot attribute fetch, instance step/start, stride zero, formats, range/overflow checks, direct/indexed indirect arguments, 100000 quotient comparisons");return 0;
}
