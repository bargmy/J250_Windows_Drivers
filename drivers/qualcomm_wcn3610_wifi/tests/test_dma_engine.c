/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_dma_engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#ifdef _WIN32
#include <malloc.h>
#define aligned_alloc(alignment, size) _aligned_malloc(size, alignment)
#define release_aligned _aligned_free
#else
#define release_aligned free
#endif
#include <string.h>
struct machine {
    uint32_t registers[0x280000/4];
    uint64_t now;
    unsigned writes,received,completed,aborted;
    uintptr_t last;
    int stuck,csr_bad,missing;
};
static uint32_t rd(void *ctx,uint32_t o)
{
    struct machine *m=ctx;assert(!(o&3u)&&o<0x280000);
    if(m->missing)return UINT32_MAX;
    if(o==0x202000&&m->csr_bad)return 0;
    return m->registers[o/4];
}
static void wr(void *ctx,uint32_t o,uint32_t v)
{
    struct machine *m=ctx;assert(!(o&3u)&&o<0x280000);++m->writes;
    m->registers[o/4]=v;
    if(m->stuck==3&&o==0x204010&&(v&4u)){
        assert(m->registers[0x202008/4]==0xau);
        m->registers[0x202008/4]=0;
        m->registers[0x202444/4]=m->registers[0x2024c4/4]=0;
    }
    if(m->stuck==2&&o>=0x202400&&o<=0x202580&&((o-0x202400)%0x40)==0&&(v&0x10000u)){
        unsigned ch=(o-0x202400)/0x40;
        assert(!(v&1u)&&(ch==1||ch==3));
        m->registers[0x202008/4]&=~(1u<<ch);
        m->registers[(o+4)/4]=0;
    }
    if(o>=0x202400&&o<=0x202580&&((o-0x202400)%0x40)==0&&(v&1)) {
        unsigned ch=(o-0x202400)/0x40;
        m->registers[0x202008/4]|=1u<<ch;
        m->registers[(o+4)/4]=1;
    }
    if(o==0x202014&&!m->stuck)for(unsigned ch=0;ch<7;++ch)if(v&(1u<<ch)) {
        m->registers[0x202008/4]&=~(1u<<ch);
        m->registers[(0x202404+ch*0x40)/4]=0;
    }
}
static void fence(void *ctx){(void)ctx;}
static uint64_t now(void *ctx){return ((struct machine *)ctx)->now;}
static int delay(void *ctx,uint32_t n){((struct machine *)ctx)->now+=n;return 0;}
static void rx(void *ctx,const uint8_t *bd,size_t bytes,const struct wcnss_dxe_mpdu *p)
{
    struct machine *m=ctx;(void)bd;assert(bytes==4096);assert(p->header_size==24);
    assert(p->payload_size==8);++m->received;
}
static void tx(void *ctx,uintptr_t token,int status)
{
    struct machine *m=ctx;++m->completed;m->last=token;if(status)++m->aborted;
}
static void be(uint8_t *p,uint32_t v){p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;}
static void initialize(struct wcnss_dma_engine *e,struct machine *m,void *mem)
{
    memset(m,0,sizeof(*m));
    const struct wcnss_dma_ops ops={m,rd,wr,fence,now,delay,rx,tx};
    assert(wcnss_dma_initialize(e,&ops,mem,0x88000000,WCNSS_DMA_BYTES)==0);
    assert(e->quiescent&&m->writes==0);
}
int main(void)
{
    struct machine *m=calloc(1,sizeof(*m));
    struct wcnss_dma_engine *e=calloc(1,sizeof(*e));
    uint8_t *mem=aligned_alloc(32,WCNSS_DMA_BYTES);
    assert(m&&e&&mem);initialize(e,m,mem);
    struct wcnss_dma_ops ops=e->ops;
    assert(wcnss_dma_initialize(e,&ops,mem,UINT64_C(0xfffff000),WCNSS_DMA_BYTES)<0);
    assert(wcnss_dma_initialize(e,&ops,mem,0x88000001,WCNSS_DMA_BYTES)<0);
    assert(wcnss_dma_initialize(e,&ops,mem,0x88000000,WCNSS_DMA_BYTES-1)<0);
    initialize(e,m,mem);
    m->registers[0x202008/4]=1u<<2;
    assert(wcnss_dma_start(e)<0&&m->writes==0&&e->quiescent);
    initialize(e,m,mem);m->csr_bad=1;
    assert(wcnss_dma_start(e)<0&&!e->quiescent&&e->owned);
    assert(wcnss_dma_stop(e,10)==0&&e->quiescent);
    initialize(e,m,mem);assert(wcnss_dma_start(e)==0);
    assert(m->registers[0x202000/4]==0xa001);
    assert(m->registers[0x2050dc/4]==0xa0011);
    assert(m->registers[0x202018/4]==0);
    uint8_t bd[48]={0},frame[32]={0x08};
    for(unsigned i=0;i<64;++i)assert(wcnss_dma_send(e,0,bd,frame,sizeof(frame),i+1)==0);
    assert(wcnss_dma_send(e,0,bd,frame,sizeof(frame),65)==1);
    /* DMA owns both fragments; completing only the BD is not enough. */
    e->tx[0].descriptors[0].control&=~1u;
    assert(wcnss_dma_poll(e)==0&&m->completed==0);
    e->tx[0].descriptors[1].control&=~1u;
    assert(wcnss_dma_poll(e)==0&&m->completed==1&&m->last==1);
    assert(wcnss_dma_poll(e)==0&&m->completed==1);
    assert(wcnss_dma_send(e,0,bd,frame,sizeof(frame),65)==0);
    uint8_t *buffer=(uint8_t *)(uintptr_t)e->rx[0].buffers;
    be(buffer+12,(24u<<24)|(76u<<16)|(100u<<7));be(buffer+16,32u<<16);
    e->rx[0].descriptors[0].control&=~1u;
    assert(wcnss_dma_poll(e)==0&&m->received==1);
    assert(e->rx[0].next==1&&(e->rx[0].descriptors[0].control&1));
    /* Malformed complete buffer still returned to the ring. */
    e->rx[0].descriptors[1].control&=~1u;
    assert(wcnss_dma_poll(e)==0&&e->dropped_rx==1&&e->rx[0].next==2);
    m->stuck=1;assert(wcnss_dma_stop(e,3)<0&&!e->quiescent&&m->completed==1);
    m->stuck=0;assert(wcnss_dma_stop(e,3)==0&&e->quiescent);
    assert(m->completed==65&&m->aborted==64);
    assert(wcnss_dma_stop(e,3)==0&&m->completed==65);
    assert(wcnss_dma_start(e)<0); /* never reuse a stopped/failed engine */
    initialize(e,m,mem);assert(wcnss_dma_start(e)==0);
    m->registers[0x202010/4]=1;
    assert(wcnss_dma_poll(e)<0);assert(wcnss_dma_send(e,0,bd,frame,32,1)<0);
    m->missing=1;assert(wcnss_dma_stop(e,3)<0&&!e->quiescent);
    m->missing=0;assert(wcnss_dma_stop(e,3)==0);
    initialize(e,m,mem);assert(wcnss_dma_start(e)==0);
    m->stuck=2;
    assert(wcnss_dma_stop(e,10)==0&&e->quiescent&&!e->owned);
    assert((e->stop_state>>16)==0x30au);
    initialize(e,m,mem);assert(wcnss_dma_start(e)==0);
    m->stuck=3;
    m->registers[0x202008/4]|=4u;
    assert(wcnss_dma_stop(e,12)<0&&e->owned&&!e->quiescent);
    m->registers[0x202008/4]&=~4u;
    assert(wcnss_dma_stop(e,12)==0&&e->quiescent&&!e->owned);
    assert((e->stop_state>>24)==7u);
    release_aligned(mem);free(e);free(m);puts("dma engine: PASS");return 0;
}
