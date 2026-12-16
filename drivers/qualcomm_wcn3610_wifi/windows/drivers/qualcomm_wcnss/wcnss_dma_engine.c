/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_dma_engine.h"
#include <string.h>

enum {
    DXE=0x202000, CSR=0, ENABLE=4, CHANNEL_ENABLED=8, CHANNEL_ERROR=0x10,
    STOP=0x14, INTERRUPT_MASK=0x18, INTERRUPT_CLEAR=0x30,
    ED_CLEAR=0x34,DONE_CLEAR=0x38,ERROR_CLEAR=0x3c,
    CHANNEL_BASE=0x400,CHANNEL_STRIDE=0x40,
    CCU_RESET=0x204010,CCU_SELECT=0x2050dc,
    CHANNELS=0x1b,ALL_CHANNELS=0x7f
};
static const unsigned channels[4]={1,3,0,4};
static uint32_t reg_read(void *ctx,uint32_t o)
{
    struct wcnss_dma_engine *e=ctx;
    return e->ops.read(e->ops.context,DXE+o);
}
static void reg_write(void *ctx,uint32_t o,uint32_t v)
{
    struct wcnss_dma_engine *e=ctx;
    e->ops.write(e->ops.context,DXE+o,v);
}
static void barrier(void *ctx)
{
    struct wcnss_dma_engine *e=ctx;e->ops.barrier(e->ops.context);
}
static uint32_t channel_base(unsigned ch)
{
    return CHANNEL_BASE+ch*CHANNEL_STRIDE;
}
static uint32_t tx_control(unsigned high)
{
    unsigned ch=high?4:0,priority=high?6:4,threshold=high?7:5;
    /* Prima dxeChannelConfig: external descriptors, valid checking,
     * short descriptor, BD swap, LE host, PDU release. Interrupts disabled
     * for the serialized polling implementation. */
    return UINT32_C(0x80000000)|(1u<<26)|(ch<<22)|(3u<<20)|
           (priority<<13)|(threshold<<9)|(1u<<8)|(1u<<6)|8u|4u|1u;
}
static int inactive(struct wcnss_dma_engine *e,unsigned mask)
{
    uint32_t value=reg_read(e,CHANNEL_ENABLED);
    if(value==UINT32_MAX || (value&mask))return 0;
    for(unsigned ch=0;ch<7;++ch)if(mask&(1u<<ch)) {
        value=reg_read(e,channel_base(ch)+4);
        if(value==UINT32_MAX || (value&1u))return 0;
    }
    return 1;
}
int wcnss_dma_initialize(struct wcnss_dma_engine *e,const struct wcnss_dma_ops *ops,
                         void *cpu,uint64_t address,size_t bytes)
{
    size_t cursor=0;
    if(!e||!ops||!cpu||!ops->read||!ops->write||!ops->barrier||
       !ops->now_ms||!ops->delay_ms||!ops->receive||!ops->complete||
       ((uintptr_t)cpu&31u)||(address&31u)||!address||address>UINT32_MAX||
       bytes<WCNSS_DMA_BYTES||WCNSS_DMA_BYTES-1u>UINT32_MAX-address)return -1;
    memset(e,0,sizeof(*e));e->ops=*ops;e->quiescent=1;
    memset(cpu,0,WCNSS_DMA_BYTES);
    /* Descriptor arrays first; each starts at a 32-byte boundary. */
    for(unsigned i=0;i<4;++i) {
        unsigned count=i<2?WCNSS_DMA_SLOTS:WCNSS_DMA_SLOTS*2;
        e->descriptor_address[i]=(uint32_t)(address+cursor);
        if(i<2)e->rx[i].descriptors=(struct wcnss_dxe_descriptor *)((uint8_t *)cpu+cursor);
        else e->tx[i-2].descriptors=(struct wcnss_dxe_descriptor *)((uint8_t *)cpu+cursor);
        cursor+=count*sizeof(struct wcnss_dxe_descriptor);
    }
    for(unsigned i=0;i<2;++i) {
        struct wcnss_dxe_descriptor *d=(struct wcnss_dxe_descriptor *)(uintptr_t)e->rx[i].descriptors;
        if(wcnss_rx_init(&e->rx[i],d,e->descriptor_address[i],
            (uint8_t *)cpu+cursor,address+cursor,WCNSS_DMA_SLOTS,
            WCNSS_DMA_STRIDE,channels[i],barrier,e))return -1;
        cursor+=WCNSS_DMA_SLOTS*WCNSS_DMA_STRIDE;
    }
    for(unsigned i=0;i<2;++i) {
        struct wcnss_dxe_descriptor *d=(struct wcnss_dxe_descriptor *)(uintptr_t)e->tx[i].descriptors;
        e->tx_buffers[i]=(uint8_t *)cpu+cursor;
        e->tx_address[i]=(uint32_t)(address+cursor);
        if(wcnss_tx_init(&e->tx[i],d,WCNSS_DMA_SLOTS*2,e->descriptor_address[i+2],channels[i+2]))return -1;
        cursor+=WCNSS_DMA_SLOTS*WCNSS_DMA_STRIDE;
    }
    if(cursor!=WCNSS_DMA_BYTES)return -1;
    e->initialized=1;return 0;
}
static int reset_dxe(struct wcnss_dma_engine *e)
{
    uint32_t reset=e->ops.read(e->ops.context,CCU_RESET);
    if(reset==UINT32_MAX||(reset&4u))return -1;
    reg_write(e,INTERRUPT_MASK,0);
    barrier(e);
    e->ops.write(e->ops.context,CCU_RESET,reset|4u);
    barrier(e);
    e->ops.write(e->ops.context,CCU_RESET,reset&~4u);
    barrier(e);
    return 0;
}
int wcnss_dma_start(struct wcnss_dma_engine *e)
{
    if(!e||!e->initialized||e->owned||e->started||e->failed||!e->quiescent)return -1;
    /* Do not reset another owner or active firmware logging channel. */
    if(!inactive(e,ALL_CHANNELS)||reset_dxe(e))return -1;
    e->owned=1;e->quiescent=0;
    /* WLANDXE_CSR_DEFAULT_ENABLE (Pronto) in the pinned Prima source. */
    reg_write(e,CSR,0xa001u);
    barrier(e);
    if((reg_read(e,CSR)&0xa001u)!=0xa001u||reg_read(e,CSR)==UINT32_MAX)goto fail;
    reg_write(e,INTERRUPT_MASK,0); /* reassert after the CCU reset */
    e->ops.write(e->ops.context,CCU_SELECT,0x000a0011u);
    reg_write(e,INTERRUPT_CLEAR,CHANNELS);
    reg_write(e,ED_CLEAR,CHANNELS);
    reg_write(e,DONE_CLEAR,CHANNELS);
    reg_write(e,ERROR_CLEAR,CHANNELS);
    for(unsigned i=0;i<2;++i) {
        uint32_t base=channel_base(channels[i+2]);
        reg_write(e,base+28,e->descriptor_address[i+2]);
        reg_write(e,base+32,0);reg_write(e,base+20,6);reg_write(e,base+24,0);
        reg_write(e,base+16,0);
    }
    const struct wcnss_dxe_io io={e,reg_read,reg_write,barrier};
    for(unsigned i=0;i<2;++i) {
        uint32_t base=channel_base(channels[i]);
        reg_write(e,base+16,0);reg_write(e,base+24,0);reg_write(e,base+32,0);
        if(wcnss_rx_start(&io,&e->rx[i],channels[i],e->descriptor_address[i]))goto fail;
    }
    barrier(e);
    e->started=1;return 0;
fail:
    e->failed=1;return -1;
}
int wcnss_dma_send(struct wcnss_dma_engine *e,int high,const uint8_t bd[48],
                   const uint8_t *frame,size_t bytes,uintptr_t token)
{
    if(!e||!e->started||e->failed||!bd||!frame||bytes<10||
       bytes>WCNSS_DMA_STRIDE-48u||(high!=0&&high!=1))return -1;
    struct wcnss_tx_ring *r=&e->tx[high];
    if(r->pending==WCNSS_DMA_SLOTS)return 1;
    size_t slot=r->produce/2;
    if(e->occupied[high][slot])return -1;
    uint8_t *dst=e->tx_buffers[high]+slot*WCNSS_DMA_STRIDE;
    uint64_t address=e->tx_address[high]+slot*WCNSS_DMA_STRIDE;
    volatile uint8_t *dma = dst;
    for (size_t i = 0; i < 48; ++i)
        dma[i] = bd[i];
    for (size_t i = 0; i < bytes; ++i)
        dma[48 + i] = frame[i];
    e->token[high][slot]=token;e->occupied[high][slot]=1;
    int rc=wcnss_tx_queue(r,address,48,address+48,(uint32_t)bytes,barrier,e);
    if(rc) {e->occupied[high][slot]=0;return rc;}
    barrier(e);reg_write(e,channel_base(high?4:0),tx_control((unsigned)high));
    return 0;
}
int wcnss_dma_poll(struct wcnss_dma_engine *e)
{
    if(!e||!e->started||e->failed)return -1;
    uint32_t errors=reg_read(e,CHANNEL_ERROR);
    if (errors == UINT32_MAX || (errors & CHANNELS)) {
        e->error_mask = errors;
        goto fail;
    }
    for(unsigned i=0;i<4;++i) {
        uint32_t status=reg_read(e,channel_base(channels[i])+4);
        if (status == UINT32_MAX || (status & 0x4000u)) {
            e->error_channel = channels[i];
            e->error_status = status;
            goto fail;
        }
    }
    for(unsigned i=0;i<2;++i)for(unsigned n=0;n<WCNSS_DMA_SLOTS;++n) {
        size_t first;
        int rc=wcnss_tx_reclaim(&e->tx[i],&first,barrier,e);
        if(rc<0)goto fail;
        if(!rc)break;
        size_t slot=first/2;
        if(!e->occupied[i][slot])goto fail;
        uintptr_t token=e->token[i][slot];
        e->occupied[i][slot]=0;e->token[i][slot]=0;
        e->ops.complete(e->ops.context,token,0);
    }
    for(unsigned i=0;i<2;++i) {
        unsigned harvested=0;
        for(unsigned n=0;n<WCNSS_DMA_SLOTS;++n) {
            struct wcnss_dxe_mpdu mpdu;
            int rc=wcnss_rx_acquire(&e->rx[i],&mpdu,barrier,e);
            if(rc==-2)goto fail;
            if(!rc)break;
            ++harvested;
            if(rc>0)e->ops.receive(e->ops.context,
                e->rx[i].buffers+e->rx[i].next*e->rx[i].stride,e->rx[i].stride,&mpdu);
            else if(e->dropped_rx!=UINT32_MAX)++e->dropped_rx;
            if(wcnss_rx_release(&e->rx[i],barrier,e))goto fail;
        }
        if(harvested) {barrier(e);reg_write(e,ENABLE,1u<<channels[i]);}
    }
    return 0;
fail:
    e->failed=1;return -1;
}
int wcnss_dma_stop(struct wcnss_dma_engine *e,uint32_t timeout_ms)
{
    if(!e||!e->initialized)return -1;
    if(!e->owned)return e->quiescent?0:-1;
    if(!timeout_ms||timeout_ms>2000)timeout_ms=2000;
    e->started=0;
    e->stop_state=0;
    reg_write(e,INTERRUPT_MASK,0);reg_write(e,STOP,CHANNELS);barrier(e);
    uint64_t start=e->ops.now_ms(e->ops.context);
    /* Iteration cap also protects against a broken/nonadvancing clock. */
    for(unsigned n=0;n<=timeout_ms;++n) {
        if(inactive(e,CHANNELS)) {
            e->stop_state|=1u<<24;
            uint32_t csr=reg_read(e,CSR);
            if(csr==UINT32_MAX)break;
            reg_write(e,CSR,csr&~1u);barrier(e);
            csr=reg_read(e,CSR);
            if(csr==UINT32_MAX||(csr&1u)||!inactive(e,CHANNELS))break;
            barrier(e);e->quiescent=1;e->owned=0;e->failed=1;
            e->stop_state|=1u<<25;
            for(unsigned i=0;i<2;++i)for(unsigned s=0;s<WCNSS_DMA_SLOTS;++s)
                if(e->occupied[i][s]) {
                    uintptr_t token=e->token[i][s];
                    e->occupied[i][s]=0;e->token[i][s]=0;
                    e->ops.complete(e->ops.context,token,-1);
                }
            return 0;
        }
        /* Idle RX channels can remain enabled after the shared STOP.
         * Request STOP at each still-active owned channel as well. Never
         * release mappings until both status sources and CSR agree. */
        if(n==2){
            uint32_t enabled=reg_read(e,CHANNEL_ENABLED);
            if(enabled==UINT32_MAX)break;
            e->stop_state=enabled&CHANNELS;
            for(unsigned i=0;i<4;i++){
                unsigned ch=channels[i],base=channel_base(ch);
                uint32_t status=reg_read(e,base+4),ctrl=reg_read(e,base);
                if(status==UINT32_MAX||ctrl==UINT32_MAX)continue;
                if(status&1u)e->stop_state|=1u<<(8+ch);
                if((status&1u)||(enabled&(1u<<ch))){
                    reg_write(e,base,(ctrl&~1u)|(1u<<16));
                    e->stop_state|=1u<<(16+ch);
                }
            }
            barrier(e);
        }
        /* On Pronto, idle RX may ignore both STOP commands. Only reset
         * DXE with TX drained and every non-RX channel confirmed idle.
         * The next iteration still has to verify inactivity and CSR. */
        if(n==8&&!e->tx[0].pending&&!e->tx[1].pending&&
           inactive(e,ALL_CHANNELS&~0x0au)&&!reset_dxe(e)){
            e->stop_state|=1u<<26;
            reg_write(e,INTERRUPT_MASK,0);barrier(e);
        }
        uint64_t now=e->ops.now_ms(e->ops.context);
        if(now<start||now-start>=timeout_ms||e->ops.delay_ms(e->ops.context,1))break;
    }
    e->failed=1;e->quiescent=0;return -1;
}
void wcnss_dma_emergency_stop(struct wcnss_dma_engine *e)
{
    if(!e||!e->initialized||!e->owned)return;
    reg_write(e,INTERRUPT_MASK,0);
    reg_write(e,STOP,CHANNELS);
    barrier(e);
    /* A delayed RX-enable/TX-kick cannot re-enable the global engine. */
    uint32_t csr=reg_read(e,CSR);
    if(csr!=UINT32_MAX)reg_write(e,CSR,csr&~1u);
    barrier(e);
    /* No proof of completed writes or stopped bus mastering at HIGH_LEVEL. */
}
