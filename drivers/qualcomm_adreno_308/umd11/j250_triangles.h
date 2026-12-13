/* SPDX-License-Identifier: MIT
 * Bounded, restart-aware triangle expansion. The software path streams
 * primitives rather than allocating an array proportional to draw size.
 */
#ifndef J250_TRIANGLES_H
#define J250_TRIANGLES_H
#include <stdint.h>
#include <string.h>
typedef struct {
    const unsigned char *indices;
    uint32_t index_size,index_count,available,start,count,strip;
    int32_t base;
    uint32_t cursor,run,prev,last;
} J250TriangleStream;
/* Returns 1 for a vertex, 2 for restart, 0 for invalid input.
 * The UMD checks the source index byte range before constructing this stream. */
static inline int j250_draw_vertex(const J250TriangleStream *s,uint32_t i,uint32_t *out)
{
    if(i>=s->count||i>UINT32_MAX-s->start)return 0;
    uint32_t v=s->start+i;
    if(s->indices){
        if((s->index_size!=2u&&s->index_size!=4u)||v>=s->index_count||(size_t)v>SIZE_MAX/s->index_size)return 0;
        uint32_t k=0;memcpy(&k,s->indices+(size_t)v*s->index_size,s->index_size);
        if(s->strip&&k==(s->index_size==2u?65535u:UINT32_MAX))return 2;
        int64_t adjusted=(int64_t)k+s->base;
        if(adjusted<0||adjusted>=s->available)return 0;
        v=(uint32_t)adjusted;
    }
    if(v>=s->available)return 0;
    *out=v;return 1;
}
static inline int j250_validate_draw(const J250TriangleStream *s)
{
    uint32_t n=s->strip?s->count:s->count-s->count%3u;
    if(!s->indices)return !n||(s->start<s->available&&n<=s->available-s->start);
    for(uint32_t i=0;i<n;i++){uint32_t v;if(!j250_draw_vertex(s,i,&v))return 0;}
    return 1;
}
/* No work for an incomplete final list primitive. Caller prevalidates the
 * complete draw so invalid indices never cause partial target modification. */
static inline int j250_next_triangle(J250TriangleStream *s,uint32_t out[3])
{
    if(!s->strip){
        if(s->cursor>s->count||s->count-s->cursor<3u)return 0;
        for(uint32_t i=0;i<3;i++)if(j250_draw_vertex(s,s->cursor++,out+i)!=1)return -1;
        return 1;
    }
    while(s->cursor<s->count){
        uint32_t v;int r=j250_draw_vertex(s,s->cursor++,&v);
        if(!r)return -1;
        if(r==2){s->run=0;continue;}
        uint32_t n=s->run++;
        if(n>=2u){out[0]=(n&1u)?s->last:s->prev;out[1]=(n&1u)?s->prev:s->last;out[2]=v;}
        s->prev=s->last;s->last=v;
        if(n>=2u)return 1;
    }
    return 0;
}
#endif
