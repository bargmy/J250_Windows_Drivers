/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_station.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static const uint8_t mac[6]={2,0x4a,0x32,0x35,0x30,9};
static const uint8_t ap[6]={2,0x17,0x18,0x19,0x20,0x21};
static const uint8_t rsn[22]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
static const uint8_t rates[12]={0x82,0x84,0x8b,0x96,12,18,24,36,48,72,96,108};
struct transport {unsigned calls,accepted;int result;uint8_t bytes[1024];size_t length;};
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static void put16(uint8_t *p,uint16_t v){p[0]=(uint8_t)v;p[1]=(uint8_t)(v>>8);}
static void make_bss(struct wcnss_bss_entry *b,int secure)
{
    memset(b,0,sizeof(*b));memcpy(b->info.bssid,ap,6);memcpy(b->info.ssid,"TST",3);
    b->info.ssid_length=3;b->info.channel=6;b->info.beacon_interval=100;
    b->info.capability=(uint16_t)(0x421|(secure?16:0));b->info.ies=b->ies;
    uint8_t *p=b->ies;*p++=0;*p++=3;memcpy(p,"TST",3);p+=3;
    *p++=1;*p++=8;memcpy(p,rates,8);p+=8;
    *p++=50;*p++=4;memcpy(p,rates+8,4);p+=4;
    *p++=3;*p++=1;*p++=6;
    *p++=5;*p++=4;*p++=0;*p++=2;*p++=0;*p++=0;
    if(secure){memcpy(p,rsn,sizeof(rsn));p+=sizeof(rsn);}
    b->info.ie_length=(size_t)(p-b->ies);
}
static struct wcnss_radio_join join(struct wcnss_bss_entry *b,int secure)
{
    const struct wcnss_radio_join j={b,secure?RADIO_AUTH_RSNA_PSK:RADIO_AUTH_OPEN,0,0,9000};
    return j;
}
static int send(void *ctx,const uint8_t *p,size_t n)
{
    struct transport *t=ctx;assert(p&&n<=sizeof(t->bytes));++t->calls;
    if(t->result==RADIO_OK){memcpy(t->bytes,p,n);t->length=n;++t->accepted;}
    return t->result;
}
static size_t response(uint8_t *p,int assoc,uint16_t status,uint16_t aid,int secure)
{
    memset(p,0,1024);p[0]=assoc?0x10:0xb0;
    memcpy(p+4,mac,6);memcpy(p+10,ap,6);memcpy(p+16,ap,6);
    put16(p+22,0x1230);
    if(!assoc){put16(p+26,2);put16(p+28,status);return 30;}
    put16(p+24,(uint16_t)(0x421|(secure?16:0)));put16(p+26,status);put16(p+28,(uint16_t)(aid|0xc000));
    if(status)return 30;
    p[30]=1;p[31]=8;memcpy(p+32,rates,8);
    p[40]=50;p[41]=4;memcpy(p+42,rates+8,4);
    return 46;
}
static const uint8_t *element(const uint8_t *p,size_t n,unsigned type)
{
    while(n>=2&&p[1]<=n-2){if(p[0]==type)return p;size_t z=2u+p[1];p+=z;n-=z;}
    return 0;
}
static void ready_assoc(struct wcnss_station *s,struct wcnss_bss_entry *b,
                        struct transport *t,int secure)
{
    uint8_t packet[1024];struct wcnss_radio_join j=join(b,secure);
    memset(t,0,sizeof(*t));assert(wcnss_station_prepare(s,&j,mac,100)==RADIO_OK);
    assert(wcnss_station_poll(s,101,0,send,t)==RADIO_PENDING);
    size_t n=response(packet,0,0,0,secure);
    assert(wcnss_station_receive(s,packet,n,102)==RADIO_PENDING);
    assert(wcnss_station_poll(s,103,0,send,t)==RADIO_PENDING);
    assert(s->phase==STATION_WAIT_ASSOC&&t->accepted==2);
}
static void test_success(int secure)
{
    struct wcnss_bss_entry b;make_bss(&b,secure);
    struct wcnss_station s;struct transport t={0};uint8_t packet[1024];
    struct wcnss_radio_join j=join(&b,secure);
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(s.deadline_ms==9100&&s.profile.rate_count==12&&s.profile.dtim_period==2);
    struct wcnss_prima_bss pb;struct wcnss_prima_station ps;
    assert(wcnss_station_prima_bss(&s,0,255,255,0,&pb)==0);
    assert(pb.station.type==1&&pb.station.association_id==0&&pb.station.listen_interval==100);
    assert(!memcmp(pb.station.mac,ap,6)&&!pb.ht&&!pb.station.ht&&!pb.station.wmm);
    assert(wcnss_station_prima_self(&s,2,0,&ps)==RADIO_BAD);
    uint8_t command[576];assert(wcnss_prima_config_bss(command,sizeof(command),WCNSS_PRIMA_J250F_1_5_1_2,&pb)==470);
    size_t n=response(packet,1,0,7,secure);
    assert(wcnss_station_receive(&s,packet,n,100)==RADIO_PENDING&&s.phase==STATION_SEND_AUTH);
    n=response(packet,0,0,0,secure);
    assert(wcnss_station_receive(&s,packet,n,100)==RADIO_PENDING&&s.phase==STATION_SEND_AUTH);
    t.result=RADIO_NO_SPACE;assert(wcnss_station_poll(&s,101,0,send,&t)==RADIO_PENDING);
    assert(t.calls==1&&t.accepted==0&&s.phase==STATION_SEND_AUTH);
    t.result=0;assert(wcnss_station_poll(&s,102,0,send,&t)==RADIO_PENDING);
    assert(t.length==30&&t.bytes[0]==0xb0&&le16(t.bytes+26)==1&&s.auth_sent);
    assert(!memcmp(t.bytes+4,ap,6)&&!memcmp(t.bytes+10,mac,6)&&!memcmp(t.bytes+16,ap,6));
    assert(wcnss_station_poll(&s,103,0,send,&t)==RADIO_PENDING&&t.accepted==1);
    packet[10]^=2;assert(wcnss_station_receive(&s,packet,n,104)==RADIO_PENDING&&s.phase==STATION_WAIT_AUTH);
    packet[10]^=2;assert(wcnss_station_receive(&s,packet,n,105)==RADIO_PENDING&&s.authenticated);
    assert(s.phase==STATION_SEND_ASSOC);
    assert(wcnss_station_poll(&s,106,0,send,&t)==RADIO_PENDING&&t.accepted==2);
    assert(t.bytes[0]==0&&le16(t.bytes+24)==(secure?0x431:0x421)&&le16(t.bytes+26)==10);
    const uint8_t *r=element(t.bytes+28,t.length-28,48);
    assert(secure?(r&&r[1]==20&&!memcmp(r,rsn,22)):r==0);
    assert(!element(t.bytes+28,t.length-28,45)); /* no HT capability advertised */
    assert(wcnss_station_receive(&s,packet,n,107)==RADIO_PENDING&&s.phase==STATION_WAIT_ASSOC);
    n=response(packet,1,0,7,secure);assert(wcnss_station_receive(&s,packet,n,108)==RADIO_OK);
    assert(s.phase==STATION_ASSOCIATED&&s.association.aid==7&&s.association.status_code==0);
    struct wcnss_radio_association result;assert(wcnss_station_result(&s,&result)==0);
    assert(result.response_length==n&&!memcmp(result.response,packet,n)&&result.request_length==t.length);
    assert(wcnss_station_poll(&s,99999,0,send,&t)==0&&t.accepted==2);
    assert(wcnss_station_prima_bss(&s,1,3,0,0,&pb)==0);
    assert(wcnss_station_prima_self(&s,2,0,&ps)==0);
    assert(pb.station.association_id==1&&pb.station.type==1&&ps.type==0&&ps.association_id==7);
    assert(!memcmp(ps.mac,mac,6)&&ps.action==1&&pb.action==1);
    assert(ps.encryption==(secure?WCNSS_PRIMA_ENCRYPT_CCMP:WCNSS_PRIMA_ENCRYPT_NONE));
    assert(wcnss_prima_post_assoc(command,sizeof(command),WCNSS_PRIMA_J250F_1_5_1_2,&ps,&pb)==576);
    assert(wcnss_station_deauthenticate(&s,3,packet,25)==0);
    assert(wcnss_station_deauthenticate(&s,3,packet,sizeof(packet))==26&&packet[0]==0xc0&&le16(packet+24)==3);
    wcnss_station_clear(&s);assert(s.phase==STATION_IDLE);
    assert(wcnss_station_poll(&s,0,0,send,&t)==RADIO_NOT_READY);
}
static void test_policy(void)
{
    struct wcnss_bss_entry b;struct wcnss_station s;struct wcnss_radio_join j;
    make_bss(&b,0);j=join(&b,0);b.info.bssid[0]|=1;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_BAD);
    make_bss(&b,0);b.info.ies=rsn;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_BAD);
    make_bss(&b,0);b.info.capability|=16;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
    make_bss(&b,0);b.info.capability|=2;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
    make_bss(&b,0);b.ies[7]=0xff;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
    make_bss(&b,0);b.ies[2]='X';assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_BAD);
    make_bss(&b,0);memset(b.ies+2,0,3);assert(wcnss_station_prepare(&s,&j,mac,0)==0);
    make_bss(&b,0);b.info.ie_length--;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_BAD);
    make_bss(&b,0);assert(wcnss_station_prepare(&s,&j,mac,UINT64_MAX-100)==RADIO_BAD);
    j.timeout_ms=UINT32_MAX;assert(wcnss_station_prepare(&s,&j,mac,100)==0&&s.deadline_ms==9100);
    make_bss(&b,1);j=join(&b,1);
    uint8_t *r=(uint8_t *)(uintptr_t)element(b.ies,b.info.ie_length,48);assert(r);
    r[7]=2;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);r[7]=4;
    r[13]=2;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);r[13]=4;
    r[19]=8;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);r[19]=2;
    r[20]=64;assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
    r[20]=128;assert(wcnss_station_prepare(&s,&j,mac,0)==0); /* PMF capable but optional AP */
    uint8_t selected[22];memcpy(selected,rsn,22);selected[20]=128;
    j.association_ies=selected;j.association_ies_length=22;
    assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);selected[20]=0;
    assert(wcnss_station_prepare(&s,&j,mac,0)==0);
    const uint8_t wmm[]={221,4,0,80,242,2};j.association_ies=wmm;j.association_ies_length=sizeof(wmm);
    assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
    uint8_t big[968]={0};for(unsigned i=0;i<4;++i){big[i*242]=221;big[i*242+1]=240;}
    j.association_ies=big;j.association_ies_length=sizeof(big);
    assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_NO_SPACE);
    make_bss(&b,1);j=join(&b,1);b.info.ie_length-=22;
    assert(wcnss_station_prepare(&s,&j,mac,0)==RADIO_UNSUPPORTED);
}
static void test_failures(void)
{
    struct wcnss_bss_entry b;make_bss(&b,0);struct wcnss_station s;
    struct transport t={0};uint8_t p[1024];struct wcnss_radio_join j=join(&b,0);size_t n;
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(wcnss_station_poll(&s,100,1,send,&t)==RADIO_CANCELLED&&t.calls==0);
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(wcnss_station_poll(&s,9100,0,send,&t)==RADIO_TIMEOUT);
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(wcnss_station_poll(&s,99,0,send,&t)==RADIO_BAD);
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);t.result=RADIO_IO;
    assert(wcnss_station_poll(&s,100,0,send,&t)==RADIO_IO);
    t.result=0;assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(wcnss_station_poll(&s,101,0,send,&t)==RADIO_PENDING);
    n=response(p,0,13,0,0);assert(wcnss_station_receive(&s,p,n,102)==RADIO_REJECTED&&s.association.status_code==13);
    assert(wcnss_station_prepare(&s,&j,mac,100)==0);
    assert(wcnss_station_poll(&s,101,0,send,&t)==RADIO_PENDING);
    n=response(p,0,0,0,0);p[1]=0x40;assert(wcnss_station_receive(&s,p,n,102)==RADIO_BAD);
    ready_assoc(&s,&b,&t,0);n=response(p,1,17,0,0);
    assert(wcnss_station_receive(&s,p,n,104)==RADIO_REJECTED&&s.association.status_code==17&&!s.association.aid);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,2008,0);
    assert(wcnss_station_receive(&s,p,n,104)==RADIO_BAD);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);p[32]=0xff;
    assert(wcnss_station_receive(&s,p,n,104)==RADIO_UNSUPPORTED);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);p[1]=4;
    assert(wcnss_station_receive(&s,p,n,104)==RADIO_BAD);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);p[22]|=1;
    assert(wcnss_station_receive(&s,p,n,104)==RADIO_BAD);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);
    assert(wcnss_station_receive(&s,p,n-1,104)==RADIO_BAD);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);
    assert(wcnss_station_receive(&s,p,n,9100)==RADIO_TIMEOUT);
    ready_assoc(&s,&b,&t,0);n=response(p,1,0,7,0);
    assert(wcnss_station_receive(&s,p,n,104)==0);
    p[0]=0xc0;memset(p+4,255,6);put16(p+24,4);
    assert(wcnss_station_receive(&s,p,26,105)==RADIO_REJECTED&&s.disconnect_reason==4);
}
int main(void)
{
    test_success(0);test_success(1);test_policy();test_failures();
    puts("station: PASS (Open/RSNA association, policy, cancellation, timeout, malformed frames)");return 0;
}
