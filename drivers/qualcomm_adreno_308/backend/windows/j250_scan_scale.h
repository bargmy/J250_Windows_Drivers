/* SPDX-License-Identifier: MIT */
#pragma once
/* Scale a pinned, completed primary to the fixed portrait panel. Use
 * pixel centres and sequential panel writes, including for quarter turns. */
static inline int j250_scan_scale(volatile uint32_t *panel,uint32_t panelPitch,size_t panelBytes,
    const uint32_t *src,uint32_t pitch,size_t bytes,uint32_t w,uint32_t h,unsigned rotation)
{
    if(!panel||!src||!j250_primary_size(w,h)||rotation>3||((w>h)!=(rotation&1u))||
       ((panelPitch|pitch)&3u)||pitch<w*4u||panelPitch<2160u||
       pitch>bytes/h||panelPitch>panelBytes/960u)return 0;
    uint32_t stride=pitch/4,cols=(rotation&1u)?h:w,rows=(rotation&1u)?w:h;
    for(unsigned y=0;y<960;y++){
        unsigned v=((2*y+1)*rows)/1920u;
        volatile uint32_t *out=panel+y*(panelPitch/4);
        const uint32_t *row=src+((rotation&1u)?(rotation==1?v:w-1-v):
                                   (rotation==0?v:h-1-v)*stride);
        for(unsigned x=0;x<540;x++){
            unsigned u=((2*x+1)*cols)/1080u;
            unsigned index=(rotation&1u)?(rotation==1?h-1-u:u)*stride:
                                         (rotation==0?u:w-1-u);
            out[x]=row[index];
        }
    }
    return 1;
}
