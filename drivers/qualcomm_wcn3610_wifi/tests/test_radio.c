/* SPDX-License-Identifier: GPL-3.0-only */
/* Integrated portable backend test. The actual SMD, HAL/Prima codecs, station,
 * cache, RX/TX rings, security and radio backend run unchanged. This peer models
 * firmware packets and DMA ownership, not firmware execution or a real radio. */
#include "wcnss_radio.h"
#include "wcnss_dxe.h"
#include "wcnss_expected_config.h"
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

enum { WLAN_LOCAL=0x3100, CTRL_LOCAL=0x3140, WLAN_TX=0x4000,
       CTRL_TX=0x6000, FIFO=4096, MMIO_BYTES=0x280000,
       DXE=0x202000, CHANNEL_BASE=0x202400, DMA_BASE=0x88000000,
       REPORT_SLOT=208 };
static const uint8_t own_mac[6]={2,0x4a,0x32,0x35,0x30,9};
static const uint8_t ap_mac[6]={2,0x17,0x18,0x19,0x20,6};
static const uint8_t supported_rates[16]={1,8,0x82,0x84,0x8b,0x96,12,18,24,36,
                                         50,4,48,72,96,108};
static const uint8_t rsn[22]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,
                             1,0,0,15,172,2,0,0};
struct machine {
    uint8_t smem[WCNSS_SMEM_SIZE];
    uint32_t registers[MMIO_BYTES/4],report[1024];
    uint8_t *common;
    struct wcnss_radio *radio;
    uint64_t now,cancel_at;
    uint32_t cursor[7];
    unsigned commands[256],writes,notifications,delays;
    unsigned tx_frames,tx_management,tx_data,rx_frames,rx_delivered;
    unsigned completed,aborted,disconnected;
    uintptr_t tokens[256];
    int completion_status[256];
    uint16_t disconnect_reason;
    int decrypted;
    uint8_t rx_copy[WCNSS_RADIO_MAX_FRAME],last_bd[48],last_frame[4096];
    size_t rx_bytes,last_frame_bytes;
    unsigned channel,scan_mode,started;
    unsigned self_configured,self_dpu,self_signature;
    int secure,hold_tx,stuck_dma,frozen_clock,cancelled;
    int drop_request,reject_request,malform_request,cancel_request;
    int lose_auth,lose_assoc,no_auth,no_assoc,association_rejection,peer_loss,close_stuck;
    int deauthenticate_request;
    int rx_signature,rx_station,avoid_during_auth,avoid_during_dwell;
    int post_bss_status;
    int initialized;
};
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return le16(p)|((uint32_t)le16(p+2)<<16);}
static uint32_t be32(const uint8_t *p)
{return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void put32(uint8_t *p,uint32_t v)
{for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>(i*8));}
static void put_be32(uint8_t *p,uint32_t v)
{for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(v>>((3-i)*8));}
static uint32_t smem_read32(void *c,uint32_t o)
{
    struct machine *m=c;assert(!(o&3u)&&o<=sizeof(m->smem)-4);
    return le32(m->smem+o);
}
static void peer_write32(struct machine *m,uint32_t o,uint32_t v)
{assert(!(o&3u)&&o<=sizeof(m->smem)-4);put32(m->smem+o,v);}
static uint8_t smem_read8(void *c,uint32_t o)
{struct machine *m=c;assert(o<sizeof(m->smem));return m->smem[o];}
static void smem_write8(void *c,uint32_t o,uint8_t v)
{
    struct machine *m=c;
    /* The host may write only its own state/flags and producer FIFO. */
    assert((o>=WLAN_LOCAL&&o<WLAN_LOCAL+20)||
           (o>=CTRL_LOCAL&&o<CTRL_LOCAL+20)||
           (o>=WLAN_TX&&o<WLAN_TX+FIFO)||(o>=CTRL_TX&&o<CTRL_TX+FIFO));
    m->smem[o]=v;
}
static void smem_write32(void *c,uint32_t o,uint32_t v)
{
    assert(o==WLAN_LOCAL||o==WLAN_LOCAL+16||o==WLAN_LOCAL+32||
           o==CTRL_LOCAL||o==CTRL_LOCAL+16||o==CTRL_LOCAL+32);
    peer_write32(c,o,v);
}
static void barrier(void *c){(void)c;}
static void legacy(struct machine *m,unsigned id,uint32_t o,uint32_t n)
{
    peer_write32(m,0xd0+id*16,1);peer_write32(m,0xd4+id*16,o);
    peer_write32(m,0xd8+id*16,n);
}
static uint8_t fifo_get(const struct machine *m,uint32_t base,uint32_t p)
{return m->smem[base+p%FIFO];}
static void fifo_put(struct machine *m,uint32_t base,uint32_t p,uint8_t v)
{m->smem[base+p%FIFO]=v;}
static unsigned fifo_u32(const struct machine *m,uint32_t base,uint32_t p)
{
    unsigned v=0;for(unsigned i=0;i<4;++i)v|=(unsigned)fifo_get(m,base,p+i)<<(i*8);
    return v;
}
static void reply_packet(struct machine *m,const uint8_t *p,size_t bytes)
{
    unsigned h=smem_read32(m,WLAN_LOCAL+36),t=smem_read32(m,WLAN_LOCAL+32);
    assert(bytes>=8&&bytes<=256&&(t+FIFO-h-1)%FIFO>=20+bytes);
    for(unsigned i=0;i<20;++i)fifo_put(m,WLAN_TX+FIFO,h+i,i<4?(uint8_t)(bytes>>(8*i)):0);
    for(size_t i=0;i<bytes;++i)fifo_put(m,WLAN_TX+FIFO,h+20+(unsigned)i,p[i]);
    peer_write32(m,WLAN_LOCAL+36,(h+20+(unsigned)bytes)%FIFO);
}
static void simple_reply(struct machine *m,unsigned type,size_t bytes)
{
    uint8_t p[256]={0};assert(bytes<=sizeof(p));
    put16(p,(uint16_t)type);put32(p+4,(uint32_t)bytes);reply_packet(m,p,bytes);
}
static void *dma_map(struct machine *m,uint32_t address,size_t bytes)
{
    assert(address>=DMA_BASE&&address-DMA_BASE<=WCNSS_RADIO_DMA_BYTES);
    assert(bytes<=WCNSS_RADIO_DMA_BYTES-(address-DMA_BASE));
    return m->common+address-DMA_BASE;
}
static void inject_rx(struct machine *m,unsigned ring,const uint8_t *frame,
                      size_t bytes,unsigned scan,unsigned channel,unsigned key,
                      uint64_t pn,unsigned no_encrypt,unsigned feedback)
{
    assert(ring==1||ring==3);assert(bytes>=24&&bytes+76<=4096);
    assert(m->registers[(CHANNEL_BASE+ring*0x40+4)/4]&1);
    struct wcnss_dxe_descriptor *d=dma_map(m,m->cursor[ring],sizeof(*d));
    assert(d->control&1);assert(d->source==(ring==1?11u:4u));
    uint8_t *p=dma_map(m,d->destination,4096);memset(p,0,4096);
    uint32_t flags=(scan?1u<<12:0)|(channel<<13)|(key<<4)|
                   (no_encrypt?8u:0)|((frame[4]&1u)<<7)|
                   ((m->rx_signature>=0?(unsigned)m->rx_signature:
                       ((frame[4]&1u)?4u:2u))<<21);
    put_be32(p,flags);put_be32(p+4,feedback);
    put_be32(p+12,(24u<<24)|(76u<<16)|(100u<<7));
    put_be32(p+16,(uint32_t)bytes<<16);
    put_be32(p+20,0x02000000u|((m->rx_station>=0?(unsigned)m->rx_station:1u)<<8));
    put_be32(p+28,60u<<24);
    put_be32(p+24,15u<<23); /* legacy PHY rate index 15 = 54 Mb/s */
    put_be32(p+56,(uint32_t)pn);put_be32(p+60,(uint32_t)(pn>>32)<<16);
    put_be32(p+68,1u<<24);
    memcpy(p+76,frame,bytes);d->control&=~1u;m->cursor[ring]=d->next;
    ++m->rx_frames;
}
static void addresses(uint8_t *p,uint8_t fc,uint8_t flags,const uint8_t *dest)
{
    memset(p,0,24);p[0]=fc;p[1]=flags;memcpy(p+4,dest,6);
    memcpy(p+10,ap_mac,6);memcpy(p+16,ap_mac,6);p[22]=0x30;p[23]=0x12;
}
static void beacon(struct machine *m,uint8_t channel)
{
    uint8_t p[128]={0},broadcast[6];memset(broadcast,255,6);
    addresses(p,0x80,0,broadcast);p[15]=channel;p[21]=channel;
    put16(p+32,100);put16(p+34,m->secure?0x431:0x421);
    size_t n=36;p[n++]=0;p[n++]=3;p[n++]='T';p[n++]='S';p[n++]='T';
    memcpy(p+n,supported_rates,sizeof(supported_rates));n+=sizeof(supported_rates);
    p[n++]=3;p[n++]=1;p[n++]=channel;
    p[n++]=5;p[n++]=4;p[n++]=0;p[n++]=2;p[n++]=0;p[n++]=0;
    if(m->secure){memcpy(p+n,rsn,sizeof(rsn));n+=sizeof(rsn);}
    inject_rx(m,3,p,n,1,channel,0,0,1,0);
}
static void management_reply(struct machine *m,const uint8_t *request,size_t bytes)
{
    uint8_t p[128]={0};assert(bytes>=24);
    assert(!memcmp(request+4,ap_mac,6)&&!memcmp(request+10,own_mac,6));
    if(request[0]==0xb0&&!m->no_auth) {
        if(m->lose_auth){--m->lose_auth;return;}
        assert(bytes==30&&le16(request+24)==0&&le16(request+26)==1);
        if(m->avoid_during_auth) {
            uint8_t avoid[132]={0};put16(avoid,233);put32(avoid+4,sizeof(avoid));
            put32(avoid+8,1);put32(avoid+12,2437);put32(avoid+16,2437);
            reply_packet(m,avoid,sizeof(avoid));m->avoid_during_auth=0;
        }
        addresses(p,0xb0,0,own_mac);put16(p+26,2);
        inject_rx(m,3,p,30,0,0,0,0,1,0);
    } else if(request[0]==0&&!m->no_assoc) {
        if(m->lose_assoc){--m->lose_assoc;return;}
        addresses(p,0x10,0,own_mac);put16(p+24,m->secure?0x431:0x421);
        put16(p+26,(uint16_t)m->association_rejection);put16(p+28,0xc001);
        memcpy(p+30,supported_rates,sizeof(supported_rates));
        inject_rx(m,3,p,30+sizeof(supported_rates),0,0,0,0,1,0);
    }
}
static void complete_hardware_tx(struct machine *m,unsigned channel)
{
    if(m->hold_tx||!(m->registers[DXE/4]&1))return;
    assert(channel==0||channel==4);
    if(!m->cursor[channel])return;
    for(unsigned i=0;i<64;++i) {
        struct wcnss_dxe_descriptor *a=dma_map(m,m->cursor[channel],sizeof(*a));
        if(!(a->control&1))break;
        struct wcnss_dxe_descriptor *b=dma_map(m,a->next,sizeof(*b));
        assert(b->control&1);assert(a->transfer_size==48&&b->transfer_size>=24);
        assert(a->destination==6&&b->destination==6);
        const uint8_t *bd=dma_map(m,a->source,48);
        const uint8_t *frame=dma_map(m,b->source,b->transfer_size);
        assert((be32(bd+16)>>16)==b->transfer_size);
        assert(be32(bd+12)==((24u<<24)|(48u<<16)|(72u<<7)));
        memcpy(m->last_bd,bd,48);memcpy(m->last_frame,frame,b->transfer_size);
        m->last_frame_bytes=b->transfer_size;++m->tx_frames;
        if(channel==4) {
            assert((be32(bd)>>24)==25&&((be32(bd+20)>>7)&15)==9);
            assert(((be32(bd+20)>>12)&3)==2&&(be32(bd)&8));
            assert((be32(bd+20)>>24)==m->self_dpu);
            assert(((be32(bd)>>21)&7)==m->self_signature);
            ++m->tx_management;management_reply(m,frame,b->transfer_size);
        } else {
            assert(((be32(bd+20)>>7)&15)==8);++m->tx_data;
        }
        a->control&=~1u;b->control&=~1u;m->cursor[channel]=b->next;
    }
    m->registers[(CHANNEL_BASE+channel*0x40+4)/4]=0;
    m->registers[(DXE+8)/4]&=~(1u<<channel);
}
static uint32_t reg_read(void *c,uint32_t o)
{
    struct machine *m=c;assert(!(o&3u)&&o<MMIO_BYTES);
    return m->registers[o/4];
}
static void reg_write(void *c,uint32_t o,uint32_t v)
{
    struct machine *m=c;assert(!(o&3u)&&o<MMIO_BYTES);++m->writes;
    m->registers[o/4]=v;
    if(o>=CHANNEL_BASE&&o<=CHANNEL_BASE+6*0x40+32) {
        unsigned ch=(o-CHANNEL_BASE)/0x40,member=(o-CHANNEL_BASE)%0x40;
        if(member==28)m->cursor[ch]=v;
        if(member==0&&(v&1)) {
            m->registers[(DXE+8)/4]|=1u<<ch;
            m->registers[(CHANNEL_BASE+ch*0x40+4)/4]=1;
            if(ch==0||ch==4)complete_hardware_tx(m,ch);
        }
    }
    if(o==DXE+0x14&&!m->stuck_dma)for(unsigned ch=0;ch<7;++ch)if(v&(1u<<ch)) {
        m->registers[(DXE+8)/4]&=~(1u<<ch);
        m->registers[(CHANNEL_BASE+ch*0x40+4)/4]=0;
    }
}
static void bss_response(uint8_t *p)
{
    p[4]=0;p[5]=2;p[6]=3;p[7]=3;p[8]=4;p[9]=4;p[10]=5;
    p[11]=1;p[12]=0;p[13]=2;memcpy(p+14,ap_mac,6);
}
static void process_command(struct machine *m,const uint8_t *p,size_t bytes)
{
    unsigned type=le16(p);assert(type<256&&bytes>=8&&le32(p+4)==bytes);
    unsigned old_started=m->started,old_scan=m->scan_mode,old_channel=m->channel;
    unsigned old_self=m->self_configured,old_dpu=m->self_dpu,old_sig=m->self_signature;
    ++m->commands[type];
    if((int)type==m->cancel_request)m->cancelled=1;
    if(m->peer_loss){peer_write32(m,WLAN_LOCAL+20,0);return;}
    if((int)type==m->drop_request)return;
    uint8_t q[256]={0};size_t n=12;
    switch(type) {
    case 0:
        assert(!m->started&&bytes==2124&&le32(p+12)==2108);
        for(unsigned i=0;i<2108;++i)
            assert(p[16+i]==(i>=8&&i<14?own_mac[i-8]:expected_config[i]));
        m->started=1;n=144;q[10]=32;q[11]=2;
        q[12]=2;q[13]=1;q[14]=5;q[15]=1;break;
    case 2:
        assert(m->started&&!m->scan_mode&&bytes==12);
        assert(!(m->registers[DXE/4]&1)&&!(m->registers[(DXE+8)/4]&0x1b));
        for(unsigned ch=0;ch<7;++ch)if((1u<<ch)&0x1b)
            assert(!(m->registers[(CHANNEL_BASE+ch*0x40+4)/4]&1));
        m->started=0;break;
    case 4:assert(m->started&&!m->scan_mode&&bytes==48);m->scan_mode=1;break;
    case 6:
        assert(m->scan_mode&&!m->channel&&bytes==9);
        m->channel=p[8];assert(m->channel>=1&&m->channel<=11);n=21;break;
    case 8:
        assert(m->scan_mode&&m->channel==p[8]&&bytes==9);m->channel=0;break;
    case 10:assert(m->scan_mode&&!m->channel&&bytes==53);m->scan_mode=0;break;
    case 14:
        assert(bytes==9&&p[8]==0&&m->self_configured);n=13;
        m->self_configured=m->self_dpu=m->self_signature=0;break;
    case 16:assert(p[362]==12&&p[363]==12);assert(bytes==470&&!memcmp(p+8,ap_mac,6));n=29;bss_response(q+8);
        if(p[77])put32(q+8,(uint32_t)m->post_bss_status);
        break;
    case 18:assert(bytes==9&&p[8]==0&&!m->self_configured);n=13;break;
    case 20:assert(bytes==31&&p[14]==6&&!memcmp(p+8,ap_mac,6)&&p[30]==0xbf);
        n=13;q[12]=12;break;
    case 12:
        assert(bytes==114&&p[41]==1&&!memcmp(p+18,own_mac,6));n=21;q[12]=0;q[13]=0;q[14]=1;
        q[15]=3;q[16]=4;q[17]=2;q[18]=4;q[19]=5;
        m->self_configured=1;m->self_dpu=1;m->self_signature=2;
        break;
    case 24:assert(bytes==243&&p[8]==0);break;
    case 26:assert(bytes==248&&le16(p+8)==1);break;
    case 28:assert(bytes==18&&p[8]==0);break;
    case 30:assert(bytes==16&&le16(p+8)==1);break;
    case 44:assert(bytes==24&&!memcmp(p+8,ap_mac,6));break;
    case 125:
        assert(bytes==22&&!memcmp(p+8,own_mac,6));n=15;q[12]=0;q[13]=1;q[14]=2;
        m->self_dpu=1;m->self_signature=2;break;
    case 127:
        assert(bytes==14&&!memcmp(p+8,own_mac,6)&&!m->self_configured);
        n=18;memcpy(q+12,own_mac,6);break;
    default:assert(0);
    }
    put16(q,(uint16_t)(type+1));put32(q+4,(uint32_t)n);
    if((int)type==m->reject_request) {
        put32(q+8,7);m->started=old_started;m->scan_mode=old_scan;m->channel=old_channel;
        m->self_configured=old_self;m->self_dpu=old_dpu;m->self_signature=old_sig;
    }
    if((int)type==m->malform_request)put32(q+4,(uint32_t)n+1);
    reply_packet(m,q,n);
    if(type==6&&(int)type!=m->reject_request)beacon(m,(uint8_t)m->channel);
    if((int)type==m->deauthenticate_request&&(type==12||(type==44&&le32(p+14)==2))) {
        uint8_t deauth[26];addresses(deauth,0xc0,0,own_mac);put16(deauth+24,4);
        inject_rx(m,3,deauth,sizeof(deauth),0,0,0,0,1,0);
    }
}
static void notify(void *c)
{
    struct machine *m=c;++m->notifications;
    const uint32_t local[2]={WLAN_LOCAL,CTRL_LOCAL};
    for(unsigned i=0;i<2;++i) {
        uint32_t state=smem_read32(m,local[i]);
        if(state==0) {
            if(!m->close_stuck)peer_write32(m,local[i]+20,0);
        } else if(state==1) {
            /* Peer owns the opposite halves of the reset/open handshake. */
            peer_write32(m,local[i]+12,0);peer_write32(m,local[i]+36,0);
            peer_write32(m,local[i]+20,2);
        }
    }
    if(smem_read32(m,WLAN_LOCAL)!=2)return;
    unsigned h=smem_read32(m,WLAN_LOCAL+16),t=smem_read32(m,WLAN_LOCAL+12);
    if(h==t)return;
    unsigned n=fifo_u32(m,WLAN_TX,t);uint8_t p[4096];
    assert(n>=8&&n<sizeof(p)&&(t+20+n)%FIFO==h);
    for(unsigned i=0;i<n;++i)p[i]=fifo_get(m,WLAN_TX,t+20+i);
    peer_write32(m,WLAN_LOCAL+12,h);process_command(m,p,n);
}
static uint64_t current_time(void *c){return ((struct machine *)c)->now;}
static int delay_ms(void *c,uint32_t n)
{
    struct machine *m=c;++m->delays;
    if(!m->frozen_clock)m->now+=n;
    if(m->avoid_during_dwell&&m->scan_mode&&m->channel==6&&
       smem_read32(m,WLAN_LOCAL+32)==smem_read32(m,WLAN_LOCAL+36)) {
        uint8_t avoid[132]={0};put16(avoid,233);put32(avoid+4,sizeof(avoid));
        put32(avoid+8,1);put32(avoid+12,2437);put32(avoid+16,2437);
        reply_packet(m,avoid,sizeof(avoid));m->avoid_during_dwell=0;
    }
    complete_hardware_tx(m,0);complete_hardware_tx(m,4);
    return 0;
}
static int cancelled(void *c)
{struct machine *m=c;return m->cancelled||m->now>=m->cancel_at;}
static void receive(void *c,const uint8_t *p,size_t n,uint8_t channel,int8_t rssi,
                    uint8_t rate_500kbps,int decrypted)
{
    struct machine *m=c;assert(n<=sizeof(m->rx_copy)&&channel==6&&rssi==-40);
    assert(rate_500kbps==108);
    ++m->rx_delivered;m->decrypted=decrypted;m->rx_bytes=n;memcpy(m->rx_copy,p,n);
}
static void completed(void *c,uintptr_t token,int status)
{
    struct machine *m=c;assert(m->completed<256);
    for(unsigned i=0;i<m->completed;++i)assert(m->tokens[i]!=token);
    m->tokens[m->completed]=token;m->completion_status[m->completed++]=status;
    if(status)++m->aborted;
}
static void disconnected(void *c,uint16_t reason)
{struct machine *m=c;++m->disconnected;m->disconnect_reason=reason;}
static struct machine *allocate_machine(int secure)
{
    struct machine *m=calloc(1,sizeof(*m));assert(m);
    m->common=aligned_alloc(32,WCNSS_RADIO_DMA_BYTES);assert(m->common);
    m->radio=calloc(1,wcnss_radio_size());assert(m->radio);
    m->secure=secure;m->now=100;m->cancel_at=UINT64_MAX;
    m->drop_request=m->reject_request=m->malform_request=m->cancel_request=-1;
    m->deauthenticate_request=-1;
    m->rx_signature=m->rx_station=-1;
    peer_write32(m,0xc0,1);legacy(m,13,0x3000,64);
    const uint32_t local[2]={WLAN_LOCAL,CTRL_LOCAL},tx[2]={WLAN_TX,CTRL_TX};
    const char *names[2]={"WLAN_CTRL","WCNSS_CTRL"};
    for(unsigned i=0;i<2;++i) {
        legacy(m,14+i,local[i],40);legacy(m,338+i,tx[i],2*FIFO);
        uint32_t table=0x3000+32*i;memcpy(m->smem+table,names[i],strlen(names[i])+1);
        peer_write32(m,table+20,i);peer_write32(m,table+24,0x206);peer_write32(m,table+28,1);
        peer_write32(m,local[i],2);peer_write32(m,local[i]+20,2);
        peer_write32(m,local[i]+12,4090);peer_write32(m,local[i]+16,4090);
        peer_write32(m,local[i]+32,4090);peer_write32(m,local[i]+36,4090);
    }
    const uint32_t report[8]={0x33574e4a,7,1,56,0x4556494c,0,0,CTRL_LOCAL};
    memcpy(m->report,report,sizeof(report));m->report[256]=WLAN_LOCAL;m->report[257]=2108;
    memcpy(m->report+258,expected_config,sizeof(expected_config));return m;
}
static int initialize(struct machine *m)
{
    const struct wcnss_io smem={m,smem_read8,smem_read32,smem_write8,smem_write32,
        barrier,notify,WCNSS_SMEM_BASE,WCNSS_SMEM_SIZE};
    const struct wcnss_radio_services ops={smem,m,reg_read,reg_write,barrier,current_time,
        delay_ms,cancelled,receive,completed,disconnected};
    const struct wcnss_radio_memory memory={m->common,DMA_BASE,WCNSS_RADIO_DMA_BYTES};
    int rc=wcnss_radio_initialize(m->radio,wcnss_radio_size(),&ops,&memory,m->report,
                                   sizeof(m->report),own_mac);
    m->initialized=!rc;return rc;
}
static struct machine *start(int secure)
{
    struct machine *m=allocate_machine(secure);assert(initialize(m)==RADIO_OK);
    assert(!m->writes&&wcnss_radio_dma_quiescent(m->radio));
    assert(wcnss_radio_start(m->radio)==RADIO_OK);
    assert(m->commands[0]==1&&m->commands[125]==1&&!wcnss_radio_dma_quiescent(m->radio));
    assert(!memcmp(m->report+258,expected_config,sizeof(expected_config)));return m;
}
static void destroy(struct machine *m)
{
    if(m->initialized)assert(wcnss_radio_dma_quiescent(m->radio));
    free(m->radio);release_aligned(m->common);free(m);
}
static void stop_and_destroy(struct machine *m)
{assert(wcnss_radio_stop(m->radio)==RADIO_OK);destroy(m);}
static int scan_channel(struct machine *m,unsigned timeout)
{
    const uint8_t channel=6;
    const struct wcnss_radio_scan request={&channel,1,30,timeout};
    return wcnss_radio_scan(m->radio,&request);
}
static const struct wcnss_bss_entry *find_ap(struct machine *m)
{
    const struct wcnss_bss_cache *cache=wcnss_radio_bss(m->radio);assert(cache);
    for(size_t i=0;i<cache->count;++i)
        if(!memcmp(cache->entries[i].info.bssid,ap_mac,6))return cache->entries+i;
    assert(0);return 0;
}
static int join_ap(struct machine *m,struct wcnss_radio_association *association)
{
    const struct wcnss_radio_join request={find_ap(m),m->secure?RADIO_AUTH_RSNA_PSK:RADIO_AUTH_OPEN,
                                          0,0,4000};
    return wcnss_radio_join(m->radio,&request,association);
}
static void connect_ap(struct machine *m)
{
    assert(scan_channel(m,2000)==RADIO_OK);
    const struct wcnss_bss_entry *bss=find_ap(m);
    assert(bss->signal_valid&&bss->rssi==-40&&bss->info.channel==6);
    struct wcnss_radio_association a;assert(join_ap(m,&a)==RADIO_OK);
    assert(a.status_code==0&&a.aid==1&&!memcmp(a.bssid,ap_mac,6));
    assert(a.request_length>28&&a.response_length==46);
    assert(m->commands[16]==2&&m->commands[12]==1&&!m->commands[22]&&m->commands[44]==2);
    assert(m->tx_management==2&&m->completed==0);
}
static size_t data_frame(uint8_t *p,int tx,int protected_frame,int group,int eapol)
{
    uint8_t dest[6];memcpy(dest,own_mac,6);if(group)memset(dest,255,6);
    addresses(p,8,(uint8_t)((tx?1:2)|(protected_frame?0x40:0)),dest);
    if(tx){memcpy(p+4,ap_mac,6);memcpy(p+10,own_mac,6);}
    static const uint8_t snap[8]={0xaa,0xaa,3,0,0,0,8,0};
    memcpy(p+24,snap,sizeof(snap));if(eapol){p[30]=0x88;p[31]=0x8e;}
    for(unsigned i=32;i<48;++i)p[i]=(uint8_t)i;
    return 48;
}
static void rx_data(struct machine *m,int protected_frame,int group,int is_eapol,
                     unsigned key,uint64_t pn,unsigned no_encrypt,unsigned feedback)
{
    uint8_t p[48];size_t n=data_frame(p,0,protected_frame,group,is_eapol);
    inject_rx(m,1,p,n,0,0,key,pn,no_encrypt,feedback);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK);
}
static struct wcnss_radio_key key_value(int pairwise,unsigned index,unsigned value,unsigned rsc)
{
    struct wcnss_radio_key k={0};k.pairwise=pairwise;k.index=(uint8_t)index;
    memcpy(k.peer,ap_mac,6);memset(k.key,(int)value,sizeof(k.key));k.receive_sequence[0]=(uint8_t)rsc;
    return k;
}
static void test_open_and_restart(void)
{
    struct machine *m=start(0);
    assert(wcnss_radio_start(m->radio)==RADIO_NOT_READY);
    const uint8_t channels[3]={1,6,11};
    const struct wcnss_radio_scan scan={channels,3,20,2000};
    assert(wcnss_radio_scan(m->radio,&scan)==RADIO_OK);
    assert(wcnss_radio_bss(m->radio)->count==3);
    assert(m->commands[6]==3&&m->commands[8]==3&&m->commands[10]==1);
    assert(wcnss_radio_flush_bss(m->radio)==RADIO_OK);
    connect_ap(m);
    assert(wcnss_radio_flush_bss(m->radio)==RADIO_OK);
    assert(wcnss_radio_bss(m->radio)->count==1&&find_ap(m)->info.ies==find_ap(m)->ies);
    uint8_t p[48];size_t n=data_frame(p,1,0,0,0);
    assert(wcnss_radio_send(m->radio,p,n,17,1)==RADIO_OK);
    assert(m->completed==0); /* accepted DMA work is reclaimed only by poll */
    memset(p,0,sizeof(p));assert(m->last_frame[24]==0xaa); /* send owns a copy */
    assert(wcnss_radio_poll(m->radio)==RADIO_OK);
    assert(m->completed==1&&m->tokens[0]==17&&!m->completion_status[0]);
    assert((be32(m->last_bd)>>24)==25&&(be32(m->last_bd)&8));
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->completed==1);
    rx_data(m,0,0,0,0,0,1,0);assert(m->rx_delivered==1&&!m->decrypted&&m->rx_bytes==48);
    rx_data(m,1,0,0,0,1,0,0);assert(m->rx_delivered==1);
    assert(wcnss_radio_disconnect(m->radio,3)==RADIO_OK);
    assert(!m->disconnected&&m->commands[14]==1&&m->commands[18]==1&&m->commands[44]==3);
    struct wcnss_radio_association a;
    assert(join_ap(m,&a)==RADIO_OK); /* auth TX now uses restored idle DPU 0/signature 0 */
    assert(wcnss_radio_disconnect(m->radio,3)==RADIO_OK);
    assert(m->commands[14]==2&&m->commands[18]==2);
    assert(wcnss_radio_stop(m->radio)==RADIO_OK);
    assert(m->commands[127]==1&&m->commands[2]==1&&wcnss_radio_dma_quiescent(m->radio));
    unsigned commands=m->commands[2],writes=m->writes;
    assert(wcnss_radio_stop(m->radio)==RADIO_OK&&m->commands[2]==commands&&m->writes==writes);
    assert(wcnss_radio_restart(m->radio)==RADIO_OK);
    assert(m->commands[0]==2&&m->commands[125]==2&&!wcnss_radio_dma_quiescent(m->radio));
    assert(scan_channel(m,2000)==RADIO_OK);stop_and_destroy(m);
}
static void test_soft_power(void)
{
    struct machine *m=start(0);
    connect_ap(m);
    for(unsigned i=0;i<3;i++){
        assert(wcnss_radio_suspend(m->radio)==RADIO_OK);
        assert(wcnss_radio_dma_quiescent(m->radio)&&m->commands[2]==i+1);
        assert(smem_read32(m,WLAN_LOCAL)==2&&smem_read32(m,CTRL_LOCAL)==2);
        m->now+=700000;
        assert(wcnss_radio_restart(m->radio)==RADIO_OK);
        assert(!wcnss_radio_bss(m->radio)->count);
        assert(scan_channel(m,2000)==RADIO_OK);
        struct wcnss_radio_association a;assert(join_ap(m,&a)==RADIO_OK);
    }
    assert(wcnss_radio_suspend(m->radio)==RADIO_OK);
    assert(wcnss_radio_stop(m->radio)==RADIO_OK);
    assert(!smem_read32(m,WLAN_LOCAL)&&!smem_read32(m,CTRL_LOCAL));
    destroy(m);
    m=start(0);
    assert(wcnss_radio_suspend(m->radio)==RADIO_OK);
    peer_write32(m,WLAN_LOCAL+20,0);
    assert(wcnss_radio_restart(m->radio)==RADIO_RESET_REQUIRED);
    assert(wcnss_radio_dma_quiescent(m->radio));
    stop_and_destroy(m);
}
static void test_ccmp_keys_and_replay(void)
{
    struct machine *m=start(1);connect_ap(m);
    uint8_t p[48];size_t n=data_frame(p,1,1,0,0);
    assert(wcnss_radio_send(m->radio,p,n,1,0)==RADIO_NOT_READY);
    n=data_frame(p,1,0,0,1);assert(wcnss_radio_send(m->radio,p,n,1,1)==RADIO_OK);
    assert((be32(m->last_bd)>>24)==5&&(be32(m->last_bd)&8));
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->completed==1);
    rx_data(m,0,0,1,0,0,1,0);assert(m->rx_delivered==1&&!m->decrypted);
    rx_data(m,0,0,0,0,0,1,0);assert(m->rx_delivered==1);
    rx_data(m,1,0,0,0,11,0,0);assert(m->rx_delivered==1); /* no PTK */
    struct wcnss_radio_key ptk=key_value(1,0,0x31,10),gtk=key_value(0,2,0x72,20);
    m->reject_request=26;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_REJECTED);
    rx_data(m,1,0,0,0,11,0,0);assert(m->rx_delivered==1); /* failed SET not committed */
    m->reject_request=-1;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK);
    assert(m->commands[26]==2);
    assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[26]==2);
    rx_data(m,1,0,0,0,10,0,0);assert(m->rx_delivered==1);
    rx_data(m,1,0,0,0,11,0,0);assert(m->rx_delivered==2&&m->decrypted);
    rx_data(m,1,0,0,0,11,0,0);assert(m->rx_delivered==2);
    rx_data(m,1,0,0,0,12,0,1);assert(m->rx_delivered==2);
    rx_data(m,1,0,0,0,12,1,0);assert(m->rx_delivered==2);
    rx_data(m,1,0,0,0,12,0,0x200);assert(m->rx_delivered==2);
    rx_data(m,1,0,0,0,12,0,0);assert(m->rx_delivered==3);
    ptk.receive_sequence[0]=15;
    assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[26]==2);
    rx_data(m,1,0,0,0,15,0,0);assert(m->rx_delivered==3);
    rx_data(m,1,0,0,0,16,0,0);assert(m->rx_delivered==4);
    ptk.receive_sequence[0]=0;
    assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[26]==2);
    rx_data(m,1,0,0,0,15,0,0);assert(m->rx_delivered==4);
    n=data_frame(p,1,1,0,0);assert(wcnss_radio_send(m->radio,p,n,2,0)==RADIO_OK);
    assert(!(be32(m->last_bd)&8)&&(be32(m->last_bd)>>24)==25);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->completed==2);
    assert(wcnss_radio_set_key(m->radio,&gtk)==RADIO_OK&&m->commands[24]==1);
    rx_data(m,1,1,0,2,20,0,0);assert(m->rx_delivered==4);
    rx_data(m,1,1,0,2,21,0,0);assert(m->rx_delivered==5&&m->decrypted);
    rx_data(m,1,1,0,2,21,0,0);assert(m->rx_delivered==5);
    rx_data(m,1,1,0,1,22,0,0);assert(m->rx_delivered==5);
    assert(wcnss_radio_set_key(m->radio,&gtk)==RADIO_OK&&m->commands[24]==1);
    ptk.remove=1;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[30]==1);
    assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[30]==1);
    rx_data(m,1,0,0,0,17,0,0);assert(m->rx_delivered==5);
    ptk.remove=0;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_BAD&&m->commands[26]==2);
    ptk.key[0]^=1;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK&&m->commands[26]==3);
    rx_data(m,1,0,0,0,1,0,0);assert(m->rx_delivered==6);
    ptk.key[0]^=1;assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_BAD&&m->commands[26]==3);
    struct wcnss_radio_key reused=gtk;reused.index=1;
    assert(wcnss_radio_set_key(m->radio,&reused)==RADIO_BAD&&m->commands[24]==1);
    stop_and_destroy(m);
}
static void test_tx_backpressure_and_stop(void)
{
    struct machine *m=start(0);connect_ap(m);m->hold_tx=1;
    uint8_t p[48];size_t n=data_frame(p,1,0,0,0);
    for(unsigned i=0;i<64;++i)assert(wcnss_radio_send(m->radio,p,n,100+i,1)==RADIO_OK);
    assert(wcnss_radio_send(m->radio,p,n,164,1)==RADIO_NO_SPACE&&m->completed==0);
    m->hold_tx=0;complete_hardware_tx(m,0);assert(wcnss_radio_poll(m->radio)==RADIO_OK);
    assert(m->completed==64&&!m->aborted);
    for(unsigned i=0;i<64;++i)assert(m->tokens[i]==100+i);
    assert(wcnss_radio_send(m->radio,p,n,164,1)==RADIO_OK);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->completed==65);
    stop_and_destroy(m);

    m=start(0);connect_ap(m);m->hold_tx=1;m->stuck_dma=1;
    assert(wcnss_radio_send(m->radio,p,n,17,1)==RADIO_OK);
    assert(wcnss_radio_stop(m->radio)==RADIO_IO);
    assert(!wcnss_radio_dma_quiescent(m->radio)&&m->completed==0&&!m->commands[2]);
    assert(wcnss_radio_restart(m->radio)==RADIO_RESET_REQUIRED);
    /* Caller retains the DMA buffer. Only a later proven stop can abort/free. */
    m->stuck_dma=0;assert(wcnss_radio_stop(m->radio)==RADIO_OK);
    assert(wcnss_radio_dma_quiescent(m->radio)&&m->completed==1&&m->aborted==1);
    assert(m->tokens[0]==17&&m->completion_status[0]==RADIO_IO);destroy(m);
}
static void test_receive_context_binding(void)
{
    struct machine *m=start(1);connect_ap(m);
    struct wcnss_radio_key ptk=key_value(1,0,0x43,0),gtk=key_value(0,1,0x74,0);
    assert(wcnss_radio_set_key(m->radio,&ptk)==RADIO_OK);
    assert(wcnss_radio_set_key(m->radio,&gtk)==RADIO_OK);
    for(unsigned group=0;group<2;++group) {
        m->rx_station=2;
        rx_data(m,1,(int)group,0,group,1,0,0);assert(m->rx_delivered==group);
        m->rx_station=-1;m->rx_signature=group?5:3;
        rx_data(m,1,(int)group,0,group,1,0,0);assert(m->rx_delivered==group);
        if(group) {
            m->rx_signature=2; /* a valid unicast signature cannot select GTK */
            rx_data(m,1,1,0,1,1,0,0);assert(m->rx_delivered==group);
        }
        m->rx_signature=-1;
        /* Wrong contexts did not move the key's replay window. */
        rx_data(m,1,(int)group,0,group,1,0,0);assert(m->rx_delivered==group+1);
    }
    stop_and_destroy(m);
    m=start(0);connect_ap(m);m->rx_station=2;
    rx_data(m,0,0,0,0,0,1,0);assert(!m->rx_delivered);
    m->rx_station=-1;m->rx_signature=3;
    rx_data(m,0,0,0,0,0,1,0);assert(!m->rx_delivered);
    m->rx_signature=-1;rx_data(m,0,0,0,0,0,1,0);assert(m->rx_delivered==1);
    stop_and_destroy(m);
}
static void test_cancellation_and_timeout(void)
{
    struct machine *m=start(0);m->cancelled=1;
    assert(scan_channel(m,2000)==RADIO_CANCELLED&&!m->commands[4]);
    assert(!m->report[REPORT_SLOT+10]);m->cancelled=0;
    assert(scan_channel(m,2000)==RADIO_OK);stop_and_destroy(m);

    m=start(0);m->cancel_at=m->now+20; /* after INIT and CHANNEL replies, in dwell */
    assert(scan_channel(m,2000)==RADIO_CANCELLED);
    assert(m->commands[4]==1&&m->commands[6]==1&&m->commands[8]==1&&m->commands[10]==1);
    assert(!m->scan_mode&&!m->report[REPORT_SLOT+10]);m->cancel_at=UINT64_MAX;
    assert(scan_channel(m,2000)==RADIO_OK);stop_and_destroy(m);

    m=start(0);m->cancel_request=6;
    assert(scan_channel(m,2000)==RADIO_CANCELLED);
    assert(m->commands[6]==1&&!m->commands[8]&&!m->commands[10]);
    assert(m->report[REPORT_SLOT+10]&&wcnss_radio_poll(m->radio)==RADIO_NOT_READY);
    assert(wcnss_radio_restart(m->radio)==RADIO_RESET_REQUIRED);stop_and_destroy(m);

    m=start(0);m->drop_request=6;uint64_t begin=m->now;
    assert(scan_channel(m,250)==RADIO_TIMEOUT);
    assert(m->now-begin==250&&m->commands[6]==1&&m->report[REPORT_SLOT+10]);
    simple_reply(m,7,21); /* a late reply never resurrects the retired stream */
    assert(scan_channel(m,1000)==RADIO_NOT_READY);stop_and_destroy(m);

    m=start(0);m->drop_request=6;m->frozen_clock=1;unsigned delays=m->delays;
    assert(scan_channel(m,100)==RADIO_TIMEOUT);
    assert(m->delays-delays<=20&&m->report[REPORT_SLOT+10]);
    m->frozen_clock=0;stop_and_destroy(m);

    m=start(0);begin=m->now;assert(scan_channel(m,20)==RADIO_TIMEOUT);
    assert(m->now-begin==20&&m->report[REPORT_SLOT+10]);stop_and_destroy(m);
}
static void test_stale_malformed_and_peer_loss(void)
{
    struct machine *m=start(0);simple_reply(m,312,36);
    assert(scan_channel(m,1000)==RADIO_OK&&!m->report[REPORT_SLOT+10]);
    stop_and_destroy(m);
    m=start(0);simple_reply(m,312,35);
    assert(scan_channel(m,1000)==RADIO_RESET_REQUIRED&&!m->commands[4]);
    stop_and_destroy(m);
    m=start(0);simple_reply(m,45,12);
    assert(scan_channel(m,1000)==RADIO_RESET_REQUIRED&&!m->commands[4]);
    assert(m->report[REPORT_SLOT+10]);stop_and_destroy(m);
    m=start(0);m->reject_request=4;
    assert(scan_channel(m,1000)==RADIO_REJECTED&&m->commands[4]==1);
    assert(!m->report[REPORT_SLOT+10]);m->reject_request=-1;
    assert(scan_channel(m,1000)==RADIO_OK);stop_and_destroy(m);
    m=start(0);m->malform_request=4;
    assert(scan_channel(m,1000)==RADIO_IO&&m->commands[4]==1);
    assert(m->report[REPORT_SLOT+10]);stop_and_destroy(m);
    m=start(0);m->peer_loss=1;
    assert(scan_channel(m,1000)==RADIO_IO&&m->commands[4]==1);
    assert(m->report[REPORT_SLOT+10]);stop_and_destroy(m);
    m=start(0);m->now-=10;
    assert(scan_channel(m,1000)==RADIO_IO&&!m->commands[4]);
    assert(m->report[REPORT_SLOT+10]);stop_and_destroy(m);
}
static void test_join_rejection_and_unsolicited_loss(void)
{
    struct machine *m=start(0);assert(scan_channel(m,1000)==RADIO_OK);
    m->association_rejection=17;struct wcnss_radio_association a;
    assert(join_ap(m,&a)==RADIO_REJECTED&&a.status_code==17);
    assert(m->tx_management==2);
    assert(!m->commands[12]&&m->commands[18]==1&&!m->report[REPORT_SLOT+10]);
    assert(!m->commands[14]); /* no configured self before CONFIG_STA */
    m->association_rejection=0;assert(join_ap(m,&a)==RADIO_OK);
    simple_reply(m,50,9);assert(wcnss_radio_poll(m->radio)==RADIO_OK);
    assert(m->disconnected==1&&m->disconnect_reason==4);
    assert(wcnss_radio_bss(m->radio)->count==0);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->disconnected==1);
    assert(scan_channel(m,2000)==RADIO_OK&&join_ap(m,&a)==RADIO_OK);
    stop_and_destroy(m);

    m=start(0);connect_ap(m);
    uint8_t avoidance[132]={0};put16(avoidance,233);put32(avoidance+4,132);
    put32(avoidance+8,1);put32(avoidance+12,2437);put32(avoidance+16,2437);
    reply_packet(m,avoidance,sizeof(avoidance));assert(wcnss_radio_poll(m->radio)==RADIO_OK);
    assert(m->disconnected==1&&m->disconnect_reason==3);
    unsigned scans=m->commands[4];assert(scan_channel(m,1000)==RADIO_UNSUPPORTED);
    assert(m->commands[4]==scans);stop_and_destroy(m);

    m=start(0);assert(scan_channel(m,1000)==RADIO_OK);m->post_bss_status=7;
    assert(join_ap(m,&a)==RADIO_REJECTED);
    assert(!m->commands[12]&&!m->commands[14]&&m->commands[18]==1&&!m->self_configured);
    assert(!m->report[REPORT_SLOT+10]);m->post_bss_status=0;
    m->reject_request=12;
    assert(join_ap(m,&a)==RADIO_REJECTED);
    assert(m->commands[18]==2&&!m->commands[14]&&!m->self_configured);
    m->reject_request=-1;
    assert(join_ap(m,&a)==RADIO_OK);stop_and_destroy(m);

    /* A deauthentication after the raw association response must still win
     * over delayed HAL CONFIG_STA / LINK_POSTASSOC acknowledgements. */
    const int during[2]={12,44};
    for(unsigned i=0;i<2;++i) {
        m=start(0);assert(scan_channel(m,1000)==RADIO_OK);
        m->deauthenticate_request=during[i];
        assert(join_ap(m,&a)==RADIO_REJECTED);
        assert(m->commands[18]==1&&!m->report[REPORT_SLOT+9]&&!m->report[REPORT_SLOT+10]);
        assert(!m->disconnected);stop_and_destroy(m);
    }
    m=start(1);assert(scan_channel(m,1000)==RADIO_OK);
    m->lose_auth=2;m->lose_assoc=1;
    assert(join_ap(m,&a)==RADIO_OK&&m->tx_management==5);
    assert(m->report[253]==3&&m->report[254]==2);
    stop_and_destroy(m);
    m=start(0);assert(scan_channel(m,1000)==RADIO_OK);m->no_auth=1;
    uint64_t begin=m->now;
    assert(join_ap(m,&a)==RADIO_TIMEOUT);
    assert(m->tx_management==3);
    assert(m->now-begin<=7000&&m->commands[16]==1&&!m->commands[22]);
    assert(m->commands[18]==1&&!m->report[REPORT_SLOT+10]);
    assert(a.auth_retry_safe && m->now-begin<3000 && !wcnss_radio_bss(m->radio)->count);
    m->no_auth=0;
    assert(scan_channel(m,1000)==RADIO_OK&&join_ap(m,&a)==RADIO_OK&&!a.auth_retry_safe);
    stop_and_destroy(m);

    /* Build 241 field failure: no authentication response, then no
     * DELETE_BSS response. A fresh join must not reuse the firmware state. */
    m=start(0);assert(scan_channel(m,1000)==RADIO_OK);
    m->no_auth=1;m->drop_request=18;
    assert(join_ap(m,&a)==RADIO_TIMEOUT&&!a.auth_retry_safe);
    assert(m->commands[18]==1&&m->report[REPORT_SLOT+10]);
    assert(scan_channel(m,1000)==RADIO_NOT_READY);
    stop_and_destroy(m);

    m=start(0);assert(scan_channel(m,1000)==RADIO_OK);m->avoid_during_auth=1;
    assert(join_ap(m,&a)==RADIO_REJECTED);
    assert(m->commands[18]==1&&!m->commands[22]&&!m->report[REPORT_SLOT+9]);
    assert(m->report[REPORT_SLOT+13]&(1u<<6));stop_and_destroy(m);

    m=start(0);m->avoid_during_dwell=1;
    assert(scan_channel(m,1000)==RADIO_UNSUPPORTED);
    assert(m->commands[8]==1&&m->commands[10]==1&&!m->scan_mode);
    assert(!m->report[REPORT_SLOT+10]);stop_and_destroy(m);
}
static void test_handoff_and_emergency_stop(void)
{
    const unsigned slots[]={0,1,3,4,5,7,128,137,144,208,256,257,260};
    for(size_t i=0;i<sizeof(slots)/sizeof(slots[0]);++i) {
        struct machine *m=allocate_machine(0);m->report[slots[i]]^=1;
        assert(initialize(m)==RADIO_NOT_READY&&!m->writes&&!m->notifications);
        destroy(m);
    }
    struct machine *m=allocate_machine(0);peer_write32(m,WLAN_LOCAL+36,1);
    assert(initialize(m)==RADIO_NOT_READY&&!m->writes&&!m->notifications);destroy(m);
    m=allocate_machine(0);assert(initialize(m)==RADIO_OK);m->report[128]=1;
    assert(wcnss_radio_start(m->radio)==RADIO_NOT_READY&&!m->writes&&!m->commands[0]);destroy(m);

    m=start(0);connect_ap(m);m->hold_tx=1;
    uint8_t p[48];size_t n=data_frame(p,1,0,0,0);
    assert(wcnss_radio_send(m->radio,p,n,19,1)==RADIO_OK);
    unsigned delays=m->delays,writes=m->writes;
    wcnss_radio_emergency_stop(m->radio);
    assert(m->delays==delays&&m->writes-writes<=3&&m->completed==0);
    assert(!wcnss_radio_dma_quiescent(m->radio));
    assert(!(m->registers[DXE/4]&1));
    assert(wcnss_radio_stop(m->radio)==RADIO_OK);
    assert(m->completed==1&&m->aborted==1);destroy(m);

    /* A safe DMA stop does not authorize restart after a failed HAL or SMD
     * close acknowledgement. Stop's return governs buffer ownership only. */
    m=start(0);m->reject_request=127;
    assert(wcnss_radio_stop(m->radio)==RADIO_OK&&wcnss_radio_dma_quiescent(m->radio));
    assert(!m->commands[2]&&wcnss_radio_restart(m->radio)==RADIO_RESET_REQUIRED);destroy(m);
    m=start(0);m->close_stuck=1;uint64_t begin=m->now;
    assert(wcnss_radio_stop(m->radio)==RADIO_OK&&wcnss_radio_dma_quiescent(m->radio));
    assert(m->now-begin<=2000&&wcnss_radio_restart(m->radio)==RADIO_RESET_REQUIRED);destroy(m);
}
static void test_ap_power_loss(void)
{
    struct machine *m=start(0);connect_ap(m);
    for(unsigned i=0;i<3;i++){
        m->now+=100;beacon(m,6);
        assert(wcnss_radio_poll(m->radio)==RADIO_OK&&!m->disconnected);
    }
    m->now+=5500;
    rx_data(m,0,0,0,0,0,1,0);
    m->now+=5500;beacon(m,11);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&!m->disconnected);
    m->now+=501;
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->disconnected==1&&m->disconnect_reason==4);
    assert(!wcnss_radio_bss(m->radio)->count);
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->disconnected==1);
    assert(scan_channel(m,2000)==RADIO_OK);
    struct wcnss_radio_association a;assert(join_ap(m,&a)==RADIO_OK);
    stop_and_destroy(m);
}
static void test_idle(void)
{
    struct machine *m=start(0);connect_ap(m);
    m->now+=19999;
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&!m->tx_data);
    ++m->now;
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&m->tx_data==1);
    assert(m->last_frame_bytes==24&&m->last_frame[0]==0x48&&m->last_frame[1]==1);
    assert(!memcmp(m->last_frame+4,ap_mac,6)&&!memcmp(m->last_frame+10,own_mac,6));
    assert(!memcmp(m->last_frame+16,ap_mac,6));
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&!m->completed&&m->tx_data==1);
    stop_and_destroy(m);
    m=start(1);connect_ap(m);m->now+=30000;
    assert(wcnss_radio_poll(m->radio)==RADIO_OK&&!m->tx_data);
    stop_and_destroy(m);
}
int main(void)
{
    test_idle();
    test_ap_power_loss();
    test_open_and_restart();
    test_soft_power();
    test_ccmp_keys_and_replay();
    test_receive_context_binding();
    test_tx_backpressure_and_stop();
    test_cancellation_and_timeout();
    test_stale_malformed_and_peer_loss();
    test_join_rejection_and_unsolicited_loss();
    test_handoff_and_emergency_stop();
    puts("radio integration: PASS (SMD peer + DMA emulation; no real firmware/radio execution)");
    return 0;
}
