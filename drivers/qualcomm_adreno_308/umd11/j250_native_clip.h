/* SPDX-License-Identifier: MIT
 * Clip affine desktop quads/triangles before the fixed A3xx pipeline.
 * Only uniform, positive W is accepted: perspective interpolation with
 * varying W cannot be represented by the current JRB2 vertex contract.
 */
#ifndef J250_NATIVE_CLIP_H
#define J250_NATIVE_CLIP_H
#include "j250_sw_raster.h"
#define J250_NATIVE_MAX_CLIPPED 12u
static inline float j250_native_clamp(float v,float lo,float hi)
{return v<lo?lo:v>hi?hi:v;}
static inline int j250_native_clip(const J250SwVertex input[3],J250SwVertex out[J250_NATIVE_MAX_CLIPPED],uint32_t *count)
{
    J250SwVertex poly[2][J250_NATIVE_MAX_CLIPPED];uint32_t n=3,cur=0;
    float w=input[0].p[3];*count=0;
    if(!(w>0.f)||!j250_finite(w))return 0;
    for(uint32_t i=0;i<3;i++){
        if(input[i].p[3]!=w)return 0;
        poly[0][i]=input[i];
        for(uint32_t j=0;j<3;j++){
            float v=input[i].p[j]/w;
            if(!j250_finite(v)||j250_abs(v)>65536.f)return 0;
            poly[0][i].p[j]=v;
        }
        poly[0][i].p[3]=1.f;
        for(uint32_t j=0;j<4;j++)if(!(input[i].c[j]>=0.f&&input[i].c[j]<=1.f))return 0;
        for(uint32_t j=0;j<2;j++)if(!j250_finite(input[i].uv[j])||j250_abs(input[i].uv[j])>65536.f)return 0;
    }
    for(uint32_t plane=0;plane<6&&n;plane++){
        uint32_t next=cur^1u,m=0;
        for(uint32_t i=0;i<n;i++){
            const J250SwVertex *a=&poly[cur][i],*b=&poly[cur][i+1u==n?0u:i+1u];
            float da=j250_plane(a,(int)plane),db=j250_plane(b,(int)plane);
            if(da>=0.f){if(m==J250_NATIVE_MAX_CLIPPED)return 0;poly[next][m++]=*a;}
            /* On-plane endpoints are already emitted; do not duplicate them. */
            if((da>0.f&&db<0.f)||(da<0.f&&db>0.f)){
                if(m==J250_NATIVE_MAX_CLIPPED)return 0;
                float f=da/(da-db);J250SwVertex *v=&poly[next][m++];
                for(uint32_t j=0;j<4;j++){
                    v->p[j]=a->p[j]+f*(b->p[j]-a->p[j]);
                    v->c[j]=a->c[j]+f*(b->c[j]-a->c[j]);
                }
                for(uint32_t j=0;j<2;j++)v->uv[j]=a->uv[j]+f*(b->uv[j]-a->uv[j]);
                /* Make the computed intersection exact on this clip plane. */
                if(plane<4)v->p[plane>>1]=(plane&1u)?1.f:-1.f;
                else v->p[2]=plane==4?0.f:1.f;
                v->p[3]=1.f;
            }
        }
        cur=next;n=m;
    }
    if(n<3)return 1;
    for(uint32_t i=0;i<n;i++){
        J250SwVertex *v=&poly[cur][i];
        for(uint32_t j=0;j<3;j++)v->p[j]=j250_native_clamp(v->p[j],j==2?0.f:-1.f,1.f);
        for(uint32_t j=0;j<4;j++)v->c[j]=j250_native_clamp(v->c[j],0.f,1.f);
        for(uint32_t j=0;j<2;j++)v->uv[j]=j250_native_clamp(v->uv[j],-65536.f,65536.f);
        /* Canonicalize negative zero to satisfy the integer wire validator. */
        if(v->p[2]==0.f)v->p[2]=0.f;
        for(uint32_t j=0;j<4;j++)if(v->c[j]==0.f)v->c[j]=0.f;
        out[i]=*v;
    }
    *count=n;return 1;
}
#endif
