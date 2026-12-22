/* SPDX-License-Identifier: MIT
 * Small reference rasterizer for programmable and fixed textured triangle draws.
 * Homogeneous clipping, perspective-correct interpolation and top-left coverage.
 */
#ifndef J250_SW_RASTER_H
#define J250_SW_RASTER_H
#include "j250_shader_vm.h"
typedef struct { float p[4], c[4], uv[4]; } J250SwVertex;
/* Blend values follow the D3D10/11 DDI enumerations. */
typedef struct { uint32_t enable,src,dst,op,src_alpha,dst_alpha,op_alpha,mask; } J250BlendState;
typedef struct { const unsigned char *pixels; uint32_t width,height,pitch,bgra,bits,depth; } J250SwTexture;
typedef struct { J250SwTexture textures[16]; uint32_t samplers[16]; } J250SwBindings;
enum { J250_SW_A8=3, J250_SW_R8=4 };
static inline uint32_t j250_sw_bpp(uint32_t layout)
{return layout==J250_SW_A8||layout==J250_SW_R8?1u:4u;}
static inline int j250_blend_valid(uint32_t f)
{return (f>=1u&&f<=11u)||(f>=14u&&f<=19u);}
static inline int j250_dual_source(const J250BlendState *b)
{return b&&b->enable&&(b->src>=16||b->dst>=16||b->src_alpha>=16||b->dst_alpha>=16);}
static inline float j250_blend_factor(uint32_t f,uint32_t channel,const float s[4],const float d[4],const float k[4])
{
    switch(f){case 1:return 0.f;case 2:return 1.f;case 3:return s[channel];case 4:return 1.f-s[channel];
    case 5:return s[3];case 6:return 1.f-s[3];case 7:return d[3];case 8:return 1.f-d[3];
    case 9:return d[channel];case 10:return 1.f-d[channel];case 11:return channel==3?1.f:(s[3]<1.f-d[3]?s[3]:1.f-d[3]);
    case 14:return j250_sat(k[channel]);case 15:return 1.f-j250_sat(k[channel]);default:return 0.f;}
}
static inline float j250_blend_channel(uint32_t op,float s,float d,float sf,float df)
{
    switch(op){case 1:return s*sf+d*df;case 2:return s*sf-d*df;case 3:return d*df-s*sf;
    case 4:return s<d?s:d;case 5:return s>d?s:d;default:return s;}
}
typedef struct { uint32_t enable,func,fail,depth_fail,pass; } J250StencilFace;
typedef struct { uint32_t depth_enable,depth_write,depth_func,stencil_enable,read_mask,write_mask; J250StencilFace face[2]; } J250DepthState;
/* Comparison and stencil op values correspond to the D3D10 DDI enums (1..8). */
static inline int j250_compare(uint32_t func,float a,float b)
{
    switch(func){case 1:return 0;case 2:return a<b;case 3:return a==b;case 4:return a<=b;
    case 5:return a>b;case 6:return a!=b;case 7:return a>=b;case 8:return 1;default:return 0;}
}
static inline uint32_t j250_stencil_op(uint32_t op,uint32_t old,uint32_t ref)
{
    switch(op){case 1:return old;case 2:return 0;case 3:return ref;case 4:return old==255?255:old+1;
    case 5:return old?old-1:0;case 6:return old^255u;case 7:return (old+1u)&255u;case 8:return (old-1u)&255u;default:return old;}
}
static inline uint32_t j250_depth16(float z)
{
    double scaled=(double)j250_sat(z)*65535.0;
    uint32_t q=(uint32_t)scaled;
    double fraction=scaled-(double)q;
    return q+(fraction>0.5||(fraction==0.5&&(q&1u)));
}
static inline uint32_t j250_depth24(float z)
{
    /* Use double to preserve the full 24-bit integer rounding range. */
    double f=(double)j250_sat(z)*16777215.0;uint32_t q=(uint32_t)f;double r=f-(double)q;
    return q+(r>0.5||(r==0.5&&(q&1u)));
}
static inline uint32_t j250_depth_clear(uint32_t old,uint32_t d24,uint32_t flags,float z,uint32_t stencil)
{
    if(flags&1u)old=d24?((old&0xff000000u)|j250_depth24(z)):j250_bits(j250_sat(z));
    if(d24&&(flags&2u))old=(old&0xffffffu)|((stencil&255u)<<24);
    return old;
}
typedef struct {
    unsigned char *pixels; uint32_t width,height,pitch,bgra,blend,cull;
    float x,y,w,h; int left,top,right,bottom;
    const J250Program *ps; const J250Constants *constants;
    uint32_t swizzle;
    uint32_t *depth;uint32_t depth_pitch,depth24,depth16,depth_flags,stencil_ref;
    float min_depth,max_depth;
    const J250DepthState *ds;
    const J250BlendState *bs;float blend_factor[4];
    const J250SwTexture *texture;
    const J250SwBindings *bindings;
    int *execution_fault;
} J250SwTarget;
static inline float j250_plane(const J250SwVertex *v,int plane)
{
    switch(plane){case 0:return v->p[3]+v->p[0];case 1:return v->p[3]-v->p[0];
    case 2:return v->p[3]+v->p[1];case 3:return v->p[3]-v->p[1];case 4:return v->p[2];
    default:return v->p[3]-v->p[2];}
}
static inline float j250_edge(const J250SwVertex *a,const J250SwVertex *b,float x,float y)
{return (b->p[0]-a->p[0])*(y-a->p[1])-(b->p[1]-a->p[1])*(x-a->p[0]);}
static inline int j250_top_left(const J250SwVertex *a,const J250SwVertex *b)
{return b->p[1]<a->p[1]||(b->p[1]==a->p[1]&&b->p[0]>a->p[0]);}
static inline uint32_t j250_quantize(float v)
{
    float f=j250_sat(v)*255.f;uint32_t u=(uint32_t)f;
    float r=f-(float)u;return u+(r>0.5f||(r==0.5f&&(u&1u)));
}
static inline float j250_factor2(uint32_t f,uint32_t i,const float s[4],const float d[4],const float k[4],const float second[4])
{
    if(f<16u)return j250_blend_factor(f,i,s,d,k);
    float v=j250_sat(second[f>=18u?3u:i]);
    return (f&1u)?1.f-v:v;
}
static inline void j250_store2(const J250SwTarget *t,int x,int y,const float c[4],const float second[4])
{
    unsigned char *p=t->pixels+(size_t)y*t->pitch+(size_t)x*j250_sw_bpp(t->bgra);
    if(t->bgra==J250_SW_A8){
        const J250BlendState *b=t->bs;
        if(b&&!(b->mask&8u))return;
        float src[4]={0,0,0,j250_sat(c[3])},dst[4]={0,0,0,(float)*p/255.f};
        float alpha=src[3];
        if(b&&b->enable)
            alpha=j250_blend_channel(b->op_alpha,src[3],dst[3],
                j250_factor2(b->src_alpha,3,src,dst,t->blend_factor,second),
                j250_factor2(b->dst_alpha,3,src,dst,t->blend_factor,second));
        else if(!b&&t->blend)alpha+=dst[3]*(1.f-alpha);
        *p=(unsigned char)j250_quantize(alpha);
        return;
    }
    if(t->bgra==J250_SW_R8)return; /* sample only */
    float src[4],dst[4];
    for(uint32_t i=0;i<4;i++){
        uint32_t index=t->bgra&&i!=3?2u-i:i;
        src[i]=j250_sat(c[i]);dst[i]=t->bgra==2u&&i==3u?1.f:(float)p[index]/255.f;
    }
    for(uint32_t i=0;i<4;i++){
        uint32_t index=t->bgra&&i!=3?2u-i:i;
        if(t->bgra==2u&&i==3u)continue;
        float r=src[i];
        if(t->bs){
            const J250BlendState *b=t->bs;
            if(!(b->mask&(1u<<i)))continue;
            if(b->enable){
                uint32_t sf=i==3?b->src_alpha:b->src,df=i==3?b->dst_alpha:b->dst,op=i==3?b->op_alpha:b->op;
                r=j250_blend_channel(op,src[i],dst[i],j250_factor2(sf,i,src,dst,t->blend_factor,second),j250_factor2(df,i,src,dst,t->blend_factor,second));
            }
        }else if(t->blend){if(t->blend==2&&i!=3)r*=src[3];r+=dst[i]*(1.f-src[3]);}
        p[index]=(unsigned char)j250_quantize(r);
    }
}
static inline void j250_store(const J250SwTarget *t,int x,int y,const float c[4])
{
    const float zero[4]={0};
    j250_store2(t,x,y,c,zero);
}
static inline int j250_floor(float v){int i=(int)v;return v<(float)i?i-1:i;}
/* Freestanding ARM32 build has no integer division CRT helper. */
static inline uint32_t j250_umod(uint32_t a,uint32_t n)
{
    if(!(n&(n-1u)))return a&(n-1u);
    uint32_t d=n;
    while(d<=a/2u)d<<=1;
    do{if(a>=d)a-=d;d>>=1;}while(d>=n);
    return a;
}
/* Address in integer texel space so bilinear filtering works at seams. */
static inline uint32_t j250_texel_address(int i,uint32_t size,uint32_t mode)
{
    int n=(int)size;
    if(mode==0u)return i<0?0u:i>=n?size-1u:(uint32_t)i;
    uint32_t period=mode==2u?2u*size:size;
    uint32_t r=j250_umod(i<0?0u-(uint32_t)i:(uint32_t)i,period);
    if(i<0&&r)r=period-r;
    return r>=size?period-1u-r:r;
}
static inline void j250_texel(const J250SwTexture *t,int x,int y,float rgba[4])
{
    uint32_t ix=j250_texel_address(x,t->width,(t->bits>>2)&3u),iy=j250_texel_address(y,t->height,(t->bits>>4)&3u);
    const unsigned char *p=t->pixels+(size_t)iy*t->pitch+(size_t)ix*j250_sw_bpp(t->bgra);
    if(j250_sw_bpp(t->bgra)==1u){
        rgba[0]=t->bgra==J250_SW_R8?(float)*p/255.f:0.f;
        rgba[1]=rgba[2]=0.f;
        rgba[3]=t->bgra==J250_SW_A8?(float)*p/255.f:1.f;
        return;
    }
    for(uint32_t i=0;i<4;i++)rgba[i]=t->bgra==2u&&i==3u?1.f:(float)p[t->bgra&&i!=3?2u-i:i]/255.f;
}
static inline void j250_sample(const J250SwTexture *t,float u,float v,int linear,float rgba[4])
{
    memset(rgba,0,16);
    if(!t||!t->pixels||!t->width||!t->height||t->width>4096u||t->height>4096u||t->pitch<t->width*j250_sw_bpp(t->bgra)||
       ((t->bits>>2)&3u)>2u||((t->bits>>4)&3u)>2u||!j250_finite(u)||!j250_finite(v)||j250_abs(u)>65536.f||j250_abs(v)>65536.f)return;
    float x=u*(float)t->width,y=v*(float)t->height;
    if(!linear){j250_texel(t,j250_floor(x),j250_floor(y),rgba);return;}
    x-=.5f;y-=.5f;int ix=j250_floor(x),iy=j250_floor(y);float fx=x-(float)ix,fy=y-(float)iy;
    float a[4],b[4],c[4],d[4];j250_texel(t,ix,iy,a);j250_texel(t,ix+1,iy,b);j250_texel(t,ix,iy+1,c);j250_texel(t,ix+1,iy+1,d);
    for(uint32_t i=0;i<4;i++)rgba[i]=(a[i]*(1.f-fx)+b[i]*fx)*(1.f-fy)+(c[i]*(1.f-fx)+d[i]*fx)*fy;
}
/* Evaluate perspective-correct UV at a neighboring sample for the single-level
 * minification/magnification decision. This is a reference approximation of
 * hardware quad derivatives, not a D3D conformance implementation. */
/* General shader coordinates may be computed by arbitrary ALU. Without
 * quad derivatives use the minification filter at the sole mip level. */
static inline void j250_vm_sample(const void *ctx,const J250Instruction *ins,float u,float v,float w,float rgba[4])
{
    (void)ins;
    const J250SwTexture *t=(const J250SwTexture*)ctx;
    int linear=!!(t->bits&1u);
    if(t->depth<=1){j250_sample(t,u,v,linear,rgba);return;}
    if(!t->pixels||t->depth>4096||!j250_finite(w)||j250_abs(w)>65536.f){memset(rgba,0,16);return;}
    float z=w*t->depth-(linear?.5f:0.f);
    int i=j250_floor(z);
    uint32_t mode=(t->bits>>6)&3u;
    J250SwTexture plane=*t;
    size_t stride=(size_t)t->pitch*t->height;
    plane.pixels=t->pixels+stride*j250_texel_address(i,t->depth,mode);
    j250_sample(&plane,u,v,linear,rgba);
    if(linear){
        float next[4];
        plane.pixels=t->pixels+stride*j250_texel_address(i+1,t->depth,mode);
        j250_sample(&plane,u,v,1,next);
        for(int k=0;k<4;k++)rgba[k]+=(next[k]-rgba[k])*(z-i);
    }
}
static inline void j250_vm_bound_sample(const void *ctx,const J250Instruction *ins,float u,float v,float w,float rgba[4])
{
    const J250SwBindings *b=ctx;
    if(ins->tex_slot>=16||ins->samp_slot>=16){memset(rgba,0,16);return;}
    J250SwTexture tex=b->textures[ins->tex_slot];
    tex.bits=b->samplers[ins->samp_slot];
    j250_vm_sample(&tex,ins,u,v,w,rgba);
}
static inline int j250_uv_at(const J250SwVertex v[3],float area,float x,float y,float uv[2])
{
    float w[3]={j250_edge(&v[1],&v[2],x,y)/area*v[0].p[3],j250_edge(&v[2],&v[0],x,y)/area*v[1].p[3],j250_edge(&v[0],&v[1],x,y)/area*v[2].p[3]};
    float sum=w[0]+w[1]+w[2];if(!j250_finite(sum)||sum==0.f)return 0;
    for(uint32_t i=0;i<2;i++)uv[i]=(w[0]*v[0].uv[i]+w[1]*v[1].uv[i]+w[2]*v[2].uv[i])/sum;
    return j250_finite(uv[0])&&j250_finite(uv[1]);
}
static inline int j250_depth_test(const J250SwTarget *t,int x,int y,int front,float z)
{
    if(!t->depth||!t->ds)return 1;
    const J250DepthState *s=t->ds;
    /* Private, non-mappable depth surfaces use one word per pixel. */
    if(t->depth16){
        uint32_t *pixel=t->depth+(size_t)y*t->depth_pitch+(size_t)x;
        uint32_t value=j250_depth16(z);
        if(!s->depth_enable)return 1;
        if(!j250_compare(s->depth_func,(float)value,(float)*pixel))return 0;
        if(s->depth_write&&!(t->depth_flags&1u))*pixel=value;
        return 1;
    }
    uint32_t *p=t->depth+(size_t)y*t->depth_pitch+(size_t)x,old=*p,st=old>>24;
    const J250StencilFace *face=&s->face[front?0:1];
    int stencil=t->depth24&&s->stencil_enable&&face->enable;
    int spass=!stencil||j250_compare(face->func,(float)(t->stencil_ref&s->read_mask),(float)(st&s->read_mask));
    uint32_t new_depth=t->depth24?j250_depth24(z):j250_bits(j250_sat(z));
    float a=t->depth24?(float)new_depth:j250_float(new_depth),b=t->depth24?(float)(old&0xffffffu):j250_float(old);
    int dpass=!s->depth_enable||j250_compare(s->depth_func,a,b);
    if(stencil&&!(t->depth_flags&2u)){
        uint32_t op=!spass?face->fail:!dpass?face->depth_fail:face->pass;
        uint32_t value=j250_stencil_op(op,st,t->stencil_ref&255u);
        st=(st&~s->write_mask)|(value&s->write_mask);
    }
    if(spass&&dpass&&s->depth_enable&&s->depth_write&&!(t->depth_flags&1u))old=t->depth24?(old&0xff000000u)|new_depth:new_depth;
    if(t->depth24)old=(old&0xffffffu)|(st<<24);
    *p=old;return spass&&dpass;
}
static inline void j250_raster_triangle(const J250SwTarget *t,J250SwVertex a,J250SwVertex b,J250SwVertex c)
{
    J250SwVertex v[3]={a,b,c};
    for(int i=0;i<3;i++){
        if(!(v[i].p[3]>0.f))return;
        float iw=1.f/v[i].p[3];
        if(!j250_finite(iw))return;
        v[i].p[0]=t->x+(v[i].p[0]*iw+1.f)*t->w*0.5f;
        v[i].p[1]=t->y+(1.f-v[i].p[1]*iw)*t->h*0.5f;
        v[i].p[2]=v[i].p[2]*iw;v[i].p[3]=iw;
        if(!j250_finite(v[i].p[0])||!j250_finite(v[i].p[1]))return;
    }
    float area=j250_edge(&v[0],&v[1],v[2].p[0],v[2].p[1]);
    if(area==0.f||!j250_finite(area))return;
    int front=(area>0.f)==!!(t->cull&4u);
    if(((t->cull&3u)==1u&&front)||((t->cull&3u)==2u&&!front))return;
    if(area<0.f){J250SwVertex tmp=v[1];v[1]=v[2];v[2]=tmp;area=-area;}
    float minx=v[0].p[0],maxx=minx,miny=v[0].p[1],maxy=miny;
    for(int i=1;i<3;i++){float x=v[i].p[0],y=v[i].p[1];if(x<minx)minx=x;if(x>maxx)maxx=x;if(y<miny)miny=y;if(y>maxy)maxy=y;}
    if(minx>=(float)t->right||miny>=(float)t->bottom||maxx<(float)t->left||maxy<(float)t->top)return;
    int left=minx<(float)t->left?t->left:(int)minx,top=miny<(float)t->top?t->top:(int)miny;
    int right=maxx>=(float)t->right?t->right:(int)maxx+1,bottom=maxy>=(float)t->bottom?t->bottom:(int)maxy+1;
    int tl[3]={j250_top_left(&v[1],&v[2]),j250_top_left(&v[2],&v[0]),j250_top_left(&v[0],&v[1])};
    for(int y=top;y<bottom;y++)for(int x=left;x<right;x++){
        float px=(float)x+0.5f,py=(float)y+0.5f;
        float e[3]={j250_edge(&v[1],&v[2],px,py),j250_edge(&v[2],&v[0],px,py),j250_edge(&v[0],&v[1],px,py)};
        int covered=1;for(int i=0;i<3;i++)if(e[i]<0.f||(e[i]==0.f&&!tl[i]))covered=0;
        if(!covered)continue;
        float z=(e[0]*v[0].p[2]+e[1]*v[1].p[2]+e[2]*v[2].p[2])/area;
        z=t->min_depth+j250_sat(z)*(t->max_depth-t->min_depth);
        float w[3];for(int i=0;i<3;i++)w[i]=e[i]/area*v[i].p[3];
        float sum=w[0]+w[1]+w[2];if(!(sum>0.f)||!j250_finite(sum))continue;
        float in[3][4]={{0}},out[3][4]={{0}};
        for(int i=0;i<4;i++)in[2][i]=(w[0]*v[0].uv[i]+w[1]*v[1].uv[i]+w[2]*v[2].uv[i])/sum;
        for(int i=0;i<4;i++)in[1][i]=(w[0]*v[0].c[i]+w[1]*v[1].c[i]+w[2]*v[2].c[i])/sum;
        if(t->ps){
            int status=t->bindings?j250_execute_full(t->ps,in,t->constants,out,j250_vm_bound_sample,t->bindings):
                j250_execute_full(t->ps,in,t->constants,out,t->texture?j250_vm_sample:0,t->texture);
            if(status==J250_VM_FAULT){if(t->execution_fault)*t->execution_fault=1;return;}
            if(status==J250_VM_DISCARD)continue;
        }
        else for(uint32_t i=0;i<4;i++)out[0][i]=in[1][(t->swizzle>>(2u*i))&3u];
        if(t->texture&&!t->ps){
            float uv[2],ux[2],uy[2],tex[4];
            for(uint32_t i=0;i<2;i++)uv[i]=(w[0]*v[0].uv[i]+w[1]*v[1].uv[i]+w[2]*v[2].uv[i])/sum;
            int linear=!!(t->texture->bits&1u);
            if((t->texture->bits&1u)!=((t->texture->bits>>1)&1u)&&
               j250_uv_at(v,area,px+1.f,py,ux)&&j250_uv_at(v,area,px,py+1.f,uy)){
                float dx=(ux[0]-uv[0])*(float)t->texture->width,dy=(ux[1]-uv[1])*(float)t->texture->height;
                float ex=(uy[0]-uv[0])*(float)t->texture->width,ey=(uy[1]-uv[1])*(float)t->texture->height;
                linear=dx*dx+dy*dy>1.f||ex*ex+ey*ey>1.f?!!(t->texture->bits&1u):!!(t->texture->bits&2u);
            }
            j250_sample(t->texture,uv[0],uv[1],linear,tex);
            for(uint32_t i=0;i<4;i++)out[0][i]*=tex[i];
        }
        if(j250_depth_test(t,x,y,front,z))j250_store2(t,x,y,out[0],out[1]);
    }
}
static inline void j250_sw_triangle(const J250SwTarget *t,const J250SwVertex input[3])
{
    if(!t||!t->pixels||!t->width||!t->height||t->width>4096||t->height>4096||t->pitch<t->width*j250_sw_bpp(t->bgra)||
       t->left<0||t->top<0||t->right>(int)t->width||t->bottom>(int)t->height||
       t->left>=t->right||t->top>=t->bottom||(t->depth&&t->depth_pitch<t->width)||!(t->w>0.f)||!(t->h>0.f))return;
    J250SwVertex poly[2][12];uint32_t n=3,cur=0;
    memcpy(poly[0],input,3*sizeof(*input));
    for(uint32_t i=0;i<3;i++)for(uint32_t k=0;k<4;k++)if(!j250_finite(input[i].p[k])||j250_abs(input[i].p[k])>1.e20f)return;
    for(int plane=0;plane<6&&n;plane++){
        uint32_t next=cur^1u,count=0;
        for(uint32_t i=0;i<n;i++){
            const J250SwVertex *a=&poly[cur][i],*b=&poly[cur][i+1u==n?0u:i+1u];
            float da=j250_plane(a,plane),db=j250_plane(b,plane);
            if(da>=0.f){if(count==12u)return;poly[next][count++]=*a;}
            if((da>=0.f)!=(db>=0.f)){
                if(count==12u)return;
                float f=da/(da-db);J250SwVertex *v=&poly[next][count++];
                for(int k=0;k<4;k++){v->p[k]=a->p[k]+f*(b->p[k]-a->p[k]);v->c[k]=a->c[k]+f*(b->c[k]-a->c[k]);}
                for(int k=0;k<4;k++)v->uv[k]=a->uv[k]+f*(b->uv[k]-a->uv[k]);
            }
        }
        cur=next;n=count;
    }
    for(uint32_t i=1;i+1<n;i++){if(t->execution_fault&&*t->execution_fault)return;j250_raster_triangle(t,poly[cur][0],poly[cur][i],poly[cur][i+1]);}
}
#endif
