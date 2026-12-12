/* SPDX-License-Identifier: GPL-3.0-only */
/* End-to-end software simulation: real SMD FIFO, real HAL, scan orchestration,
 * RX descriptor ownership and BSS cache. Only the peer and DMA are simulated. */
#include "wcnss_scan.h"
#include "wcnss_bss_cache.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define LOCAL 0x3100u
#define REMOTE (LOCAL+20u)
#define TX 0x4000u
#define RX 0x5000u
#define FIFO 4096u
struct fixture {
    uint8_t mem[WCNSS_SMEM_SIZE];
    struct wcnss_dxe_descriptor desc[2];
    uint8_t buffers[2][2048];
    struct wcnss_rx_ring ring;
    struct wcnss_bss_cache cache;
    struct wcnss_bss_entry entries[8];
    uint8_t config[2108];
    unsigned commands, started, scan_started, tuned, notifications, delays;
};
static struct fixture f;
static uint8_t scratch[WCNSS_SMD_MAX_PACKET];
static struct wcnss_hal_session mac;
static uint32_t get(void *c,uint32_t a)
{
    struct fixture *x=c;assert(!(a&3) && a+4<=sizeof(x->mem));
    uint8_t *p=x->mem+a;return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;
}
static void put(void *c,uint32_t a,uint32_t v)
{
    struct fixture *x=c;assert(!(a&3) && a+4<=sizeof(x->mem));
    for(unsigned i=0;i<4;++i)x->mem[a+i]=(uint8_t)(v>>(i*8));
}
static uint8_t read8(void *c,uint32_t a){struct fixture *x=c;assert(a<sizeof(x->mem));return x->mem[a];}
static void write8(void *c,uint32_t a,uint8_t v)
{
    struct fixture *x=c;assert((a>=LOCAL && a<LOCAL+20)||(a>=TX && a<TX+FIFO));x->mem[a]=v;
}
static void write32(void *c,uint32_t a,uint32_t v)
{
    assert(a==LOCAL || a==LOCAL+16 || a==REMOTE+12);put(c,a,v);
}
static void fence(void *c){(void)c;}
static void legacy(unsigned id,uint32_t o,uint32_t n)
{
    put(&f,0xd0+id*16,1);put(&f,0xd4+id*16,o);put(&f,0xd8+id*16,n);
}
static uint8_t fifo_get(struct fixture *x,uint32_t base,uint32_t pos){return x->mem[base+(pos%FIFO)];}
static void fifo_put(struct fixture *x,uint32_t base,uint32_t pos,uint8_t v){x->mem[base+(pos%FIFO)]=v;}
static unsigned fifo_u32(struct fixture *x,uint32_t base,uint32_t pos)
{
    unsigned v=0;for(unsigned i=0;i<4;++i)v|=(unsigned)fifo_get(x,base,pos+i)<<(i*8);return v;
}
static void reply(struct fixture *x,unsigned type,unsigned n)
{
    unsigned head=get(x,REMOTE+16),tail=get(x,REMOTE+12);
    assert((tail+FIFO-head-1)%FIFO>=20+n);
    for(unsigned i=0;i<20+n;++i)fifo_put(x,RX,head+i,0);
    fifo_put(x,RX,head,(uint8_t)n);fifo_put(x,RX,head+20,(uint8_t)type);fifo_put(x,RX,head+24,(uint8_t)n);
    put(x,REMOTE+16,(head+20+n)%FIFO);
}
static void notify(void *c)
{
    struct fixture *x=c;++x->notifications;
    if(get(c,LOCAL)==0){put(c,REMOTE,4);return;}
    unsigned h=get(c,LOCAL+16),t=get(c,LOCAL+12);
    if(h==t)return;
    unsigned n=fifo_u32(x,TX,t),type=fifo_u32(x,TX,t+20);
    assert(n>=8 && n==fifo_u32(x,TX,t+24) && (t+20+n)%FIFO==h);
    put(c,LOCAL+12,h);++x->commands;
    switch(type){
    case 0:
        assert(!x->started && n==2124 && fifo_u32(x,TX,t+32)==2108);
        for(unsigned i=0;i<2108;++i)assert(fifo_get(x,TX,t+36+i)==x->config[i]);
        x->started=1;reply(x,233,132);reply(x,1,144);break;
    case 4:assert(x->started && !x->scan_started && n==48);x->scan_started=1;reply(x,5,12);break;
    case 6:assert(x->scan_started && !x->tuned && n==9);x->tuned=fifo_get(x,TX,t+28);reply(x,7,21);break;
    case 8:assert(x->scan_started && x->tuned==fifo_get(x,TX,t+28));x->tuned=0;reply(x,9,12);break;
    case 10:assert(x->scan_started && !x->tuned && n==53 && !fifo_get(x,TX,t+32));x->scan_started=0;reply(x,11,12);break;
    case 2:assert(x->started && !x->scan_started && n==12);x->started=0;reply(x,3,12);break;
    default:assert(0);
    }
}
static int delay(void *c){++((struct fixture *)c)->delays;return 0;}
static int harvest(void *c,uint8_t channel)
{
    struct fixture *x=c;assert(x->tuned==channel);
    size_t i=x->ring.next;uint8_t *p=x->buffers[i];
    assert(x->desc[i].control&1);memset(p,0,2048);
    const uint8_t payload[]={0,0,0,0,0,0,0,0,100,0,0x31,0,0,3,'J','2','X',3,1,channel};
    p[12]=24;p[13]=76;p[14]=50;p[17]=24+sizeof(payload);p[76]=0x80;p[92]=2;p[93]=channel;
    memcpy(p+100,payload,sizeof(payload));x->desc[i].control&=~1u;
    return wcnss_bss_cache_drain(&x->cache,&x->ring,channel,2,fence,c);
}
int main(int argc,char **argv)
{
    assert(argc==2);FILE *file=fopen(argv[1],"rb");assert(file && fread(f.config,1,sizeof(f.config),file)==sizeof(f.config));fclose(file);
    put(&f,0xc0,1);legacy(13,0x3000,32);legacy(14,LOCAL,40);legacy(338,TX,FIFO*2);
    memcpy(f.mem+0x3000,"WLAN_CTRL",10);put(&f,0x3018,0x206);put(&f,0x301c,1);
    put(&f,LOCAL,2);put(&f,REMOTE,2);
    put(&f,LOCAL+12,4090);put(&f,LOCAL+16,4090);put(&f,REMOTE+12,4090);put(&f,REMOTE+16,4090);
    struct wcnss_io io={&f,read8,get,write8,write32,fence,notify,WCNSS_SMEM_BASE,WCNSS_SMEM_SIZE};
    struct wcnss_smd ch;assert(wcnss_smd_discover(&io,"WLAN_CTRL",&ch)==0);
    ch.owned=ch.opened=1;assert(wcnss_smd_poll_open(&ch)==0);
    assert(wcnss_hal_prepare_start(&mac,&ch,f.config,sizeof(f.config))==0);
    int rc=SMD_AGAIN;for(unsigned i=0;i<10 && rc==SMD_AGAIN;++i)rc=wcnss_hal_poll_start(&mac);
    assert(rc==0 && mac.phase==WCNSS_HAL_STARTED && f.started);
    assert(wcnss_rx_init(&f.ring,f.desc,0x90000000,f.buffers[0],0x90001000,2,2048,3,fence,&f)==0);
    assert(wcnss_bss_cache_init(&f.cache,f.entries,8)==0);
    const struct wcnss_scan_ops ops={&f,delay,harvest,4,3};
    const uint8_t channels[]={1,6,11};struct wcnss_scan_result result;
    assert(wcnss_scan_run(&ch,&ops,channels,3,scratch,sizeof(scratch),&result)==0);
    assert(result.completed_channels==3 && f.cache.count==3 && f.cache.frames==9 && !f.cache.malformed);
    for(unsigned i=0;i<3;++i)assert(f.entries[i].info.channel==channels[i] && f.entries[i].info.ssid[1]=='2');
    uint32_t status;assert(wcnss_mac_stop(&ch,&ops,scratch,sizeof(scratch),&status)==0 && !status);
    assert(wcnss_smd_close(&ch)==0 && get(&f,REMOTE)==4 && f.commands==10 && !f.started);
    puts("PASS end-to-end simulated stock MAC START, SMD FIFO wrap, scan, RX beacons, BSS cache, STOP and CLOSE");
}
