/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include "j250_render_wire.h"
#include "j250_scan_scale.h"
static uint32_t src[1600*1600],dst[540*960];
int main(void)
{
    unsigned modes[][2]={J250_SCALED_MODES};
    for(unsigned m=0;m<sizeof(modes)/sizeof(modes[0]);m++)for(unsigned r=0;r<4;r++){
        unsigned w=modes[m][r&1],h=modes[m][1-(r&1)],p=(w+31)&~31u;
        for(unsigned i=0;i<p*h;i++)src[i]=i+1;
        assert(!j250_scan_scale(dst,2160,sizeof(dst)-1,src,p*4,p*h*4,w,h,r));
        assert(!j250_scan_scale(dst,2160,sizeof(dst),src,p*4,p*h*4-1,w,h,r));
        assert(j250_scan_scale(dst,2160,sizeof(dst),src,p*4,p*h*4,w,h,r));
        for(unsigned y=0;y<960;y++)for(unsigned x=0;x<540;x++){
            unsigned u=((2*x+1)*modes[m][0])/1080,v=((2*y+1)*modes[m][1])/1920;
            unsigned a=r==0?u:r==1?v:r==2?w-1-u:w-1-v,b=r==0?v:r==1?h-1-u:r==2?h-1-v:u;
            assert(dst[y*540+x]==src[b*p+a]);
        }
        assert(j250_scan_gain(dst,2160,sizeof(dst),src,p*4,p*h*4,w,h,r,144));
        for(unsigned y=0;y<960;y+=11)for(unsigned x=0;x<540;x+=7){
            unsigned u=((2*x+1)*modes[m][0])/1080,v=((2*y+1)*modes[m][1])/1920;
            unsigned a=r==0?u:r==1?v:r==2?w-1-u:w-1-v,b=r==0?v:r==1?h-1-u:r==2?h-1-v:u;
            for(unsigned shift=0;shift<24;shift+=8)
                assert(((dst[y*540+x]>>shift)&255)==(((src[b*p+a]>>shift)&255)*144/256));
        }
    }
    puts("Scaled rotations verified");
}
