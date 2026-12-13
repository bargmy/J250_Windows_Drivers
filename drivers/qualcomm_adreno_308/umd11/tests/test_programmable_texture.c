/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include "../j250_sw_raster.h"
typedef uint32_t UINT;
#include "../texture_programs.h"
int main(void)
{
    J250Program vs,ps;
    assert(j250_program(&vs,texvs,sizeof(texvs)/4,1));
    assert(j250_program(&ps,texps,sizeof(texps)/4,2));
    assert(vs.inputs[2]==3&&vs.outputs[2]==3&&ps.sampled&&ps.inputs[2]==3);
    float in[3][4]={{0,0,.5f,1},{.5f,1,.25f,1},{.75f,.25f,0,0}},out[3][4];
    assert(j250_execute_full(&vs,in,0,out,0,0)==J250_VM_OK);
    assert(out[2][0]==.75f&&out[2][1]==.25f);
    unsigned char texels[16]={0,0,0,255,128,255,0,255,0,0,255,255,255,255,255,255};
    J250SwTexture tex={texels,2,2,8,0,0};
    assert(j250_execute_full(&ps,in,0,out,j250_vm_sample,&tex)==J250_VM_OK);
    assert(j250_abs(out[0][0]-64.f/255.f)<.00001f&&out[0][1]==1&&out[0][2]==0&&out[0][3]==1);
    assert(j250_execute_full(&ps,in,0,out,0,0)==J250_VM_FAULT);
    /* Alter the sample resource swizzle and subsequent ALU: not the exact
     * bytecode pattern recognized by the fixed hardware path. */
    uint32_t code[sizeof(texps)/4];memcpy(code,texps,sizeof(code));
    for(unsigned i=0;i<sizeof(code)/4;i++)if(code[i]==0x107e46u)code[i]=0x107006u;
    assert(j250_program(&ps,code,sizeof(code)/4,2));
    assert(j250_execute_full(&ps,in,0,out,j250_vm_sample,&tex)==J250_VM_OK);
    assert(j250_abs(out[0][1]-128.f/255.f)<.00001f);
    /* Verify the reference raster pipeline, not merely the VM callback. */
    assert(j250_program(&ps,texps,sizeof(texps)/4,2));
    unsigned char pixels[4*4*4]={0};int fault=0;
    J250SwTarget t={0};t.pixels=pixels;t.width=t.height=4;t.pitch=16;t.right=t.bottom=4;t.w=t.h=4;t.max_depth=1;t.cull=4;t.ps=&ps;t.texture=&tex;t.execution_fault=&fault;
    J250SwVertex tri[3]={{{-1,1,.5f,1},{.5f,1,.25f,1},{.75f,.25f}},{{1,1,.5f,1},{.5f,1,.25f,1},{.75f,.25f}},{{-1,-1,.5f,1},{.5f,1,.25f,1},{.75f,.25f}}};
    j250_sw_triangle(&t,tri);
    assert(!fault&&pixels[0]==64&&pixels[1]==255&&pixels[2]==0&&pixels[3]==255);
    /* Remap t127/s15, preserving the sampled value. */
    memcpy(code,texps,sizeof(code));
    for(unsigned i=0;i+1<sizeof(code)/4;i++){
        if(code[i]==0x107000u||code[i]==0x107e46u)code[i+1]=127;
        if(code[i]==0x106000u)code[i+1]=15;
    }
    assert(j250_program(&ps,code,sizeof(code)/4,2)&&ps.resource_slot==127&&ps.sampler_slot==15);
    assert(j250_execute_full(&ps,in,0,out,j250_vm_sample,&tex)==J250_VM_OK);
    assert(j250_abs(out[0][0]-64.f/255.f)<.00001f&&out[0][1]==1);
    for(unsigned i=0;i+1<sizeof(code)/4;i++)if(code[i]==0x106000u)code[i+1]=16;
    assert(!j250_program(&ps,code,sizeof(code)/4,2));
    /* Reject unexpected slot, resource type, extended opcode or missing sampler. */
    memcpy(code,texps,sizeof(code));for(unsigned i=0;i+1<sizeof(code)/4;i++)if(code[i]==0x107e46u)code[i+1]=1;
    assert(!j250_program(&ps,code,sizeof(code)/4,2));
    memcpy(code,texps,sizeof(code));for(unsigned i=0;i<sizeof(code)/4;i++)if(code[i]==0x155543u)code[i]^=1u;
    assert(!j250_program(&ps,code,sizeof(code)/4,2));
    memcpy(code,texps,sizeof(code));for(unsigned i=0;i<sizeof(code)/4;i++)if(code[i]==0x5555u)code[i]=0x4444u;
    assert(!j250_program(&ps,code,sizeof(code)/4,2));
    puts("PASS: VS UV register, SM5 programmable SAMPLE, resource swizzle, raster integration and invalid resource/extension rejection");
    return 0;
}
