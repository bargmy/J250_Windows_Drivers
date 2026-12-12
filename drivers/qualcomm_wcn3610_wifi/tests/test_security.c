/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_security.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void be32(uint8_t *p,uint32_t v)
{
    p[0]=(uint8_t)(v>>24);p[1]=(uint8_t)(v>>16);
    p[2]=(uint8_t)(v>>8);p[3]=(uint8_t)v;
}
static void buffer(uint8_t p[256])
{
    memset(p,0,256);
    be32(p,(5u<<21)|(6u<<13)|(1u<<12));
    be32(p+12,(24u<<24)|(76u<<16)|(100u<<7));
    be32(p+16,40u<<16);be32(p+20,0x08050607u);
    be32(p+28,60u<<24); /* -40 dBm per stock conversion. */
    be32(p+56,0x3456789au);be32(p+60,0x1234ffffu);
    be32(p+68,1u<<24);
    p[76]=0x08;p[77]=0x42; /* protected data FromDS */
    p[80]=2;
}
static void test_metadata(void)
{
    uint8_t p[256];buffer(p);
    struct wcnss_rx_metadata m,previous;
    struct wcnss_dxe_mpdu mpdu,before;
    memset(&m,0xa5,sizeof(m));previous=m;
    memset(&mpdu,0xa5,sizeof(mpdu));before=mpdu;
    for(size_t n=0;n<116;++n) {
        assert(wcnss_security_rx_metadata(p,n,&m,&mpdu)<0);
        assert(!memcmp(&m,&previous,sizeof(m))&&!memcmp(&mpdu,&before,sizeof(mpdu)));
    }
    assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu));
    assert(m.packet_number==UINT64_C(0x12343456789a));
    assert(m.channel==6&&m.scan==1&&m.rf_band==1);
    assert(m.dpu_signature==5&&m.dpu_index==8);
    assert(m.address1_index==5&&m.address2_index==6&&m.address3_index==7);
    assert(m.signal_valid&&m.rssi==-40&&!m.no_encrypt&&!m.key_id);
    assert(mpdu.header==p+76&&mpdu.header_size==24&&mpdu.payload_size==16);
    static const uint8_t rates[16]={2,4,11,22,2,4,11,22,12,18,24,36,48,72,96,108};
    for(unsigned i=0;i<16;++i) {
        be32(p+24,i<<23);
        assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu));
        assert(m.legacy_rate==rates[i]);
    }
    const unsigned unknown_rates[]={16,31,255,511};
    for(unsigned i=0;i<sizeof(unknown_rates)/sizeof(unknown_rates[0]);++i) {
        be32(p+24,unknown_rates[i]<<23);
        assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu)&&!m.legacy_rate);
    }
    /* Channel extension bit is raw word0bit11, independently of scan flag. */
    p[2]|=8;
    assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu)&&m.channel==22);
    const struct {unsigned offset;uint32_t flag;} unsupported[]={
        {0,1},{0,4},{0,1u<<10},{4,1u<<16},{16,1},{16,2},
        {16,1u<<6},{16,1u<<13},{16,1u<<14},{16,1u<<15},
        {64,1},{64,2},{64,1u<<28},{72,1u<<28},{72,1u<<31}
    };
    for(unsigned i=0;i<sizeof(unsupported)/sizeof(unsupported[0]);++i) {
        buffer(p);uint32_t value=unsupported[i].flag;
        unsigned off=unsupported[i].offset;
        p[off]|=(uint8_t)(value>>24);p[off+1]|=(uint8_t)(value>>16);
        p[off+2]|=(uint8_t)(value>>8);p[off+3]|=(uint8_t)value;
        assert(wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu)<0);
    }
    buffer(p);be32(p+4,0x0000fe0fu);
    assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu));
    assert(m.dpu_feedback==15&&m.adu_feedback==127);
    be32(p+28,255u<<24);
    assert(!wcnss_security_rx_metadata(p,sizeof(p),&m,&mpdu)&&!m.signal_valid);
}
static void frame(uint8_t f[40],int group,int qos,unsigned tid)
{
    memset(f,0,40);f[0]=qos?0x88:0x08;f[1]=0x42;
    f[4]=group?0xff:2;f[24]=(uint8_t)tid;
}
static void test_key_lifecycle_and_replay(void)
{
    struct wcnss_security s;
    uint8_t key[16]={1},other[16]={2},gtk2[16]={3},gtk1[16]={4},rsc[6]={10},f[40];
    struct wcnss_rx_metadata m={0};
    wcnss_security_clear(&s);frame(f,0,0,0);m.packet_number=11;
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_NO_KEY);
    assert(wcnss_security_key_prepare(&s,1,1,key)==WCNSS_SECURITY_BAD);
    assert(wcnss_security_key_prepare(&s,0,4,key)==WCNSS_SECURITY_BAD);
    assert(wcnss_security_key_prepare(&s,2,0,key)==WCNSS_SECURITY_BAD);
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_OK);
    assert(!wcnss_security_key_active(&s,1,0));
    assert(wcnss_security_key_commit(&s,1,0,key,rsc)==WCNSS_SECURITY_OK);
    assert(wcnss_security_key_active(&s,1,0));
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_OK);
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    m.packet_number=10;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    /* RX pre-key packets do not move counters; RSC and each TID are separate. */
    frame(f,0,1,3);m.tid=3;m.packet_number=11;
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_OK);
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    frame(f,0,1,4);m.tid=4;
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_OK);
    /* Repeated M3/key-install cannot lower replay counter or trigger HAL SET. */
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_SAME_KEY);
    assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_SAME_KEY);
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    rsc[0]=20;
    assert(wcnss_security_key_commit(&s,1,0,key,rsc)==WCNSS_SECURITY_SAME_KEY);
    m.packet_number=20;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    m.packet_number=21;assert(!wcnss_security_accept(&s,&m,f,40));
    wcnss_security_key_remove(&s,1,0);
    assert(!wcnss_security_key_active(&s,1,0));
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_RETIRED_KEY);
    assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_RETIRED_KEY);
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_NO_KEY);
    assert(!wcnss_security_key_commit(&s,1,0,other,NULL));
    /* A -> B -> A cannot reset the original hardware PN, even without delete. */
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_RETIRED_KEY);
    assert(wcnss_security_key_prepare(&s,0,2,key)==WCNSS_SECURITY_RETIRED_KEY);
    assert(wcnss_security_key_prepare(&s,0,2,other)==WCNSS_SECURITY_RETIRED_KEY);
    assert(s.history_count==2);
    m.packet_number=1;assert(!wcnss_security_accept(&s,&m,f,40));
    /* GTKs have independent sequence spaces and unicast cannot select them. */
    frame(f,1,0,0);m.multicast=1;m.key_id=2;m.packet_number=1;
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_NO_KEY);
    assert(!wcnss_security_key_commit(&s,0,2,gtk2,NULL));
    assert(!wcnss_security_accept(&s,&m,f,40));
    assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    m.key_id=1;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_NO_KEY);
    assert(wcnss_security_key_commit(&s,0,1,gtk2,NULL)==WCNSS_SECURITY_RETIRED_KEY);
    assert(!wcnss_security_key_commit(&s,0,1,gtk1,NULL));
    assert(!wcnss_security_accept(&s,&m,f,40));
    wcnss_security_clear(&s);
    const uint8_t *p=(const uint8_t *)&s;
    for(size_t i=0;i<sizeof(s);++i)assert(!p[i]);
}
static void test_key_history_bound(void)
{
    struct wcnss_security s;uint8_t key[16]={0};wcnss_security_clear(&s);
    for(unsigned i=0;i<WCNSS_SECURITY_MAX_KEY_EPOCHS;++i) {
        key[0]=(uint8_t)(i+1);key[1]=(uint8_t)((i+1)>>8);
        assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_OK);
        assert(s.history_count==i); /* prepare never commits an unacknowledged key */
        assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_OK);
    }
    assert(s.history_count==WCNSS_SECURITY_MAX_KEY_EPOCHS);
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_SAME_KEY);
    assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_SAME_KEY);
    struct wcnss_security before=s;
    key[0]=1;key[1]=1;
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_KEY_LIMIT);
    assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_KEY_LIMIT);
    assert(!memcmp(&s,&before,sizeof(s)));
    key[0]=1;key[1]=0;
    assert(wcnss_security_key_prepare(&s,1,0,key)==WCNSS_SECURITY_RETIRED_KEY);
    wcnss_security_clear(&s);
    assert(wcnss_security_key_commit(&s,1,0,key,NULL)==WCNSS_SECURITY_OK);
}
static void test_fail_closed(void)
{
    struct wcnss_security s;
    uint8_t key[16]={1},f[40];
    struct wcnss_rx_metadata m={0};
    wcnss_security_clear(&s);assert(!wcnss_security_key_commit(&s,1,0,key,NULL));
    m.packet_number=3;frame(f,0,0,0);
    struct wcnss_security before=s;
    for(unsigned n=0;n<24;++n)assert(wcnss_security_accept(&s,&m,f,n)<0);
    const unsigned badbits[]={0,1,2,4,5,6,8,9,10,15};
    for(unsigned i=0;i<sizeof(badbits)/sizeof(badbits[0]);++i) {
        frame(f,0,0,0);f[badbits[i]/8]^=(uint8_t)(1u<<(badbits[i]%8));
        assert(wcnss_security_accept(&s,&m,f,40)<0);
    }
    frame(f,0,0,0);f[1]&=~0x40;assert(wcnss_security_accept(&s,&m,f,40)<0);
    frame(f,0,0,0);f[22]=1;assert(wcnss_security_accept(&s,&m,f,40)<0);
    frame(f,0,1,3);m.tid=4;assert(wcnss_security_accept(&s,&m,f,40)<0);
    m.tid=3;f[24]|=0x80;assert(wcnss_security_accept(&s,&m,f,40)<0);
    frame(f,0,0,0);m.no_encrypt=1;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_DECRYPT);
    m.no_encrypt=0;m.dpu_feedback=15;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_DECRYPT);
    m.dpu_feedback=0;m.adu_feedback=1;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_DECRYPT);
    m.adu_feedback=0;m.multicast=1;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_DECRYPT);
    m.multicast=0;m.key_id=2;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_DECRYPT);
    m.key_id=0;m.packet_number=0;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    m.packet_number=UINT64_C(0x1000000000000);assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
    assert(!memcmp(&s,&before,sizeof(s)));
    m.packet_number=UINT64_C(0xffffffffffff);assert(!wcnss_security_accept(&s,&m,f,40));
    m.packet_number=1;assert(wcnss_security_accept(&s,&m,f,40)==WCNSS_SECURITY_REPLAY);
}
int main(void)
{
    test_metadata();test_key_lifecycle_and_replay();test_key_history_bound();test_fail_closed();
    puts("security: stock metadata/rates, RSC, per-key/TID replay, bounded key history and fail-closed PASS");
    return 0;
}
