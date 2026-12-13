#include "wcnss_bss_cache.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void fence(void *c){++*(unsigned *)c;}
int main(void)
{
    struct wcnss_bss_cache c;
    static struct wcnss_bss_entry entries[2];
    uint8_t header[24]={0x80};
    uint8_t payload[]={0,0,0,0,0,0,0,0,100,0,0x31,0,0,3,'J','2','X',3,1,6};
    uint8_t hidden[]={0,0,0,0,0,0,0,0,100,0,0x31,0,0,0,3,1,6};
    struct wcnss_dxe_mpdu m={header,payload,24,sizeof(payload)};
    assert(wcnss_bss_cache_init(&c,entries,2)==0);
    header[16]=2;
    assert(wcnss_bss_cache_insert(&c,&m,6)==0 && c.count==1 && c.frames==1);
    assert(entries[0].info.ies==entries[0].ies && entries[0].ies[2]=='J');
    payload[14]='K'; assert(entries[0].ies[2]=='J');
    assert(wcnss_bss_cache_insert(&c,&m,6)==0 && c.count==1 && entries[0].ies[2]=='K');
    payload[sizeof(payload)-1]=5;
    assert(!wcnss_bss_cache_insert(&c,&m,5)&&c.count==1&&entries[0].info.channel==5);
    payload[sizeof(payload)-1]=6;
    m.payload=hidden;m.payload_size=sizeof(hidden);
    hidden[10]=0x11;hidden[0]=42;
    assert(wcnss_bss_cache_insert(&c,&m,6)==0 && entries[0].info.ssid_length==3);
    assert(entries[0].info.capability==0x11 && entries[0].info.timestamp==42);
    assert(entries[0].info.ssid[0]=='K' && entries[0].ies[0]==0 && entries[0].ies[1]==0);
    m.payload=payload;m.payload_size=sizeof(payload);header[17]=1;
    assert(wcnss_bss_cache_insert(&c,&m,6)==0 && c.count==2);
    header[17]=2;assert(wcnss_bss_cache_insert(&c,&m,6)==1 && c.dropped==1 && c.count==2);
    --m.payload_size;assert(wcnss_bss_cache_insert(&c,&m,6)==-1 && c.malformed==1);
    m.payload_size=SIZE_MAX;
    assert(wcnss_bss_cache_insert(&c,&m,6)==-1 && c.malformed==2);
    c.frames=UINT32_MAX;c.malformed=UINT32_MAX;
    assert(wcnss_bss_cache_insert(&c,&m,6)==-1 && c.frames==UINT32_MAX && c.malformed==UINT32_MAX);
    assert(wcnss_bss_cache_init(&c,entries,2)==0);
    struct wcnss_dxe_descriptor descriptors[2];
    static uint8_t buffers[2][2048];
    struct wcnss_rx_ring ring;unsigned barriers=0;
    assert(wcnss_rx_init(&ring,descriptors,0x90000000,buffers[0],0x90001000,2,2048,3,fence,&barriers)==0);
    ring.next=2;assert(wcnss_bss_cache_drain(&c,&ring,6,2,fence,&barriers)<0 && barriers==2);
    ring.next=0;ring.count=0;assert(wcnss_bss_cache_drain(&c,&ring,6,2,fence,&barriers)<0 && barriers==2);
    ring.count=2;c.capacity=0;assert(wcnss_bss_cache_drain(&c,&ring,6,2,fence,&barriers)<0 && barriers==2);
    c.capacity=2;
    uint8_t *b=buffers[0];b[12]=24;b[13]=76;b[14]=50;b[15]=0;b[17]=24+sizeof(payload);
    memcpy(b+76,header,24);memcpy(b+100,payload,sizeof(payload));
    descriptors[0].control&=~1u;descriptors[1].control&=~1u;
    assert(wcnss_bss_cache_drain(&c,&ring,6,2,fence,&barriers)==0);
    assert(c.count==1 && c.frames==2 && c.malformed==1 && ring.next==0 && !ring.held);
    memset(buffers,0,sizeof(buffers));assert(entries[0].ies[2]=='K');
    puts("PASS BSS cache deduplication, hidden SSID, capacity, borrowed RX lifetime, malformed completion");
}
