/* SPDX-License-Identifier: GPL-3.0-only */
/* Simulated peer using actual SMD and CTRL implementations. Not hardware. */
#include "wcnss_link.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
enum mode { NORMAL, NO_REPLY, WRONG_VERSION, MALFORMED_REPLY, BUSY, DIRTY, PEER_LOST, NO_CLOSE, DELAY_FAIL, BAD_HEADER, MISSING };
struct fake { uint8_t mem[WCNSS_SMEM_SIZE]; uint32_t local,remote,tx,rx; enum mode mode; unsigned writes,notifies,queries,delays; };
static struct fake f;
static uint8_t packet[WCNSS_SMD_MAX_PACKET];
static uint32_t get(struct fake *p,uint32_t a){assert(a%4==0&&a+4<=sizeof(p->mem));return (uint32_t)p->mem[a]|((uint32_t)p->mem[a+1]<<8)|((uint32_t)p->mem[a+2]<<16)|((uint32_t)p->mem[a+3]<<24);}
static void put(struct fake *p,uint32_t a,uint32_t v){assert(a%4==0&&a+4<=sizeof(p->mem));for(unsigned i=0;i<4;i++)p->mem[a+i]=(uint8_t)(v>>(i*8));}
static uint8_t r8(void *ctx,uint32_t a){struct fake *p=ctx;assert(a<sizeof(p->mem));return p->mem[a];}
static uint32_t r32(void *ctx,uint32_t a){return get(ctx,a);}
static void w8(void *ctx,uint32_t a,uint8_t v){struct fake *p=ctx;assert(a<sizeof(p->mem));assert((a>=p->local&&a<p->local+20)||(a>=p->tx&&a<p->tx+4096));p->writes++;p->mem[a]=v;}
static void w32(void *ctx,uint32_t a,uint32_t v){struct fake *p=ctx;assert(a==p->local||a==p->local+16||a==p->remote+12);p->writes++;put(p,a,v);}
static void fence(void *ctx){(void)ctx;}
static int delay(void *ctx){struct fake *p=ctx;p->delays++;return p->mode==DELAY_FAIL;}
static void notify(void *ctx){
    struct fake *p=ctx;p->notifies++;
    if(get(p,p->local)==1){
        put(p,p->remote,2);put(p,p->local+12,0);
        put(p,p->remote+16,p->mode==DIRTY?32:0);
    }else if(get(p,p->local)==0){
        if(p->mode!=NO_CLOSE)put(p,p->remote,4);
    }else if(get(p,p->local)==2&&get(p,p->local+16)==28&&get(p,p->local+12)==0){
        assert(get(p,p->tx)==8&&get(p,p->tx+20)==0x01000000u&&get(p,p->tx+24)==8);
        p->queries++;put(p,p->local+12,28);
        if(p->mode==PEER_LOST){put(p,p->remote,0);return;}
        if(p->mode==NO_REPLY||p->mode==DELAY_FAIL)return;
        put(p,p->rx,12);put(p,p->rx+20,0x01000001u);
        put(p,p->rx+24,p->mode==MALFORMED_REPLY?13:12);
        put(p,p->rx+28,p->mode==WRONG_VERSION?0x01020304u:J250F_EXPECTED_VERSION);
        put(p,p->remote+16,32);
    }
}
static void legacy_item(unsigned id,uint32_t off,uint32_t len){uint32_t e=0xd0+id*16;put(&f,e,1);put(&f,e+4,off);put(&f,e+8,len);}
static uint32_t part_item(uint32_t *off,unsigned id,uint32_t len){uint32_t e=*off;put(&f,e,0xa5a5u|(id<<16));put(&f,e+4,len);put(&f,e+8,1);*off=e+16+len;return e+16;}
static void setup(enum mode mode,int private_heap){
    uint32_t t;memset(&f,0,sizeof(f));f.mode=mode;
    if(private_heap){
        uint32_t toc=WCNSS_SMEM_SIZE-4096,part=0x10000,off=part+32;
        put(&f,toc,0x434f5424);put(&f,toc+4,1);put(&f,toc+8,1);
        put(&f,toc+32,part);put(&f,toc+36,0x10000);put(&f,toc+44,4u<<16);
        put(&f,part,0x54525024);put(&f,part+4,4u<<16);put(&f,part+8,0x10000);
        t=part_item(&off,13,32);f.local=part_item(&off,14,40);f.tx=part_item(&off,338,8192);
        put(&f,part+12,off-part);put(&f,part+16,0x10000);
    }else{
        t=0x3000;f.local=0x3100;f.tx=0x4000;
        put(&f,0xc0,1);legacy_item(13,t,32);legacy_item(14,f.local,40);legacy_item(338,f.tx,8192);
    }
    f.remote=f.local+20;f.rx=f.tx+4096;
    if(mode!=MISSING){memcpy(f.mem+t,"WCNSS_CTRL",11);put(&f,t+24,0x206);put(&f,t+28,1);}
    if(mode==BUSY){put(&f,f.local,2);put(&f,f.remote,2);}
    if(mode==BAD_HEADER)put(&f,f.local+16,4096);
}
static void test(enum mode mode,int priv,int expected,enum wcnss_link_stage stage){
    struct wcnss_io io={&f,r8,r32,w8,w32,fence,notify,WCNSS_SMEM_BASE,WCNSS_SMEM_SIZE};
    struct wcnss_link_result result;
    setup(mode,priv);
    assert(wcnss_link_probe(&io,delay,&f,4,packet,sizeof(packet),&result,0)==expected);
    assert(result.stage==stage);
    if(mode==BUSY||mode==BAD_HEADER||mode==MISSING){assert(f.writes==0&&f.notifies==0);}
    else{assert(get(&f,f.local)==0);assert(result.close_result==(mode==NO_CLOSE?J250F_LINK_TIMEOUT:SMD_OK));}
    if(mode==NORMAL){assert(result.version==J250F_EXPECTED_VERSION);assert(f.queries==1);}
    if(mode==DIRTY)assert(f.queries==0);
}
int main(void){
    uint32_t words[8]={J250F_REPORT_MAGIC,J250F_LIVE_REV,1,J250F_LIVE_STAGE,J250F_LIVE_VALUE,0,0,0x6c2c8};
    assert(wcnss_link_report_valid(words));
    for(unsigned i=0;i<8;i++){uint32_t old=words[i];words[i]^=i==2?0x100:0xffffffffu;assert(!wcnss_link_report_valid(words));words[i]=old;}
    words[1]=3;assert(!wcnss_link_report_valid(words));
    for(int p=0;p<2;p++){
        struct wcnss_io io={&f,r8,r32,w8,w32,fence,notify,WCNSS_SMEM_BASE,WCNSS_SMEM_SIZE};
        struct wcnss_link_result result;
        setup(NORMAL,p);
        put(&f,f.local,2);put(&f,f.remote,2);
        assert(wcnss_link_probe(&io,delay,&f,4,packet,sizeof(packet),&result,f.local+4)==SMD_BAD);
        assert(f.writes==0 && f.notifies==0);
        assert(wcnss_link_probe(&io,delay,&f,4,packet,sizeof(packet),&result,f.local)==SMD_OK);
        assert(f.queries==1 && f.notifies==3);
        test(NORMAL,p,SMD_OK,LINK_COMPLETE);
        test(NO_REPLY,p,J250F_LINK_TIMEOUT,LINK_REPLY);
        test(WRONG_VERSION,p,J250F_LINK_WRONG_VERSION,LINK_REPLY);
        test(MALFORMED_REPLY,p,SMD_BAD,LINK_REPLY);
        test(BUSY,p,SMD_BUSY,LINK_OPEN);
        test(DIRTY,p,J250F_LINK_DIRTY,LINK_OPEN);
        test(PEER_LOST,p,SMD_PEER_LOST,LINK_REPLY);
        test(NO_CLOSE,p,J250F_LINK_TIMEOUT,LINK_CLOSE);
        test(DELAY_FAIL,p,J250F_LINK_DELAY_FAILED,LINK_REPLY);
        test(BAD_HEADER,p,SMD_BAD,LINK_OPEN);
        test(MISSING,p,J250F_LINK_TIMEOUT,LINK_DISCOVER);
    }
    puts("PASS live handoff gate and 22 simulated SMD transactions (legacy and partition heaps)");
    return 0;
}
