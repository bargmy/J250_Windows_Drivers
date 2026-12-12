#include "wcnss_bss.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void)
{
    uint8_t header[24] = {0x80};
    uint8_t payload[] = {0,0,0,0,0,0,0,0,100,0,0x31,0,0,3,'J','2','X',3,1,6};
    struct wcnss_dxe_mpdu mpdu = {header,payload,24,sizeof(payload)};
    struct wcnss_bss bss;
    header[16]=2;
    assert(wcnss_bss_parse(&mpdu,6,&bss)==0);
    assert(bss.ssid_length==3 && bss.ssid[1]=='2' && bss.channel==6);
    assert(bss.capability==0x31 && bss.beacon_interval==100);
    payload[0]=0x78;payload[1]=0x56;payload[7]=0x12;
    assert(wcnss_bss_parse(&mpdu,6,&bss)==0 && bss.timestamp==UINT64_C(0x1200000000005678));
    mpdu.payload_size--;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    assert(!bss.ies && !bss.ie_length && !bss.ssid_length);
    mpdu.payload_size++;
    header[22]=1;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    header[22]=0;
    header[1]=0x80;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    header[1]=0;header[16]=0;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    header[16]=0xff;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    header[16]=2;
    mpdu.payload_size=SIZE_MAX;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    mpdu.payload_size=sizeof(payload);
    payload[14]=payload[15]=payload[16]=0;
    assert(wcnss_bss_parse(&mpdu,6,&bss)==0 && !bss.ssid_length);
    payload[14]='J';payload[15]='2';payload[16]='X';
    uint8_t ht[sizeof(payload)+24];memcpy(ht,payload,sizeof(payload));
    memset(ht+sizeof(payload),0,24);ht[sizeof(payload)]=61;ht[sizeof(payload)+1]=22;ht[sizeof(payload)+2]=11;
    mpdu.payload=ht;mpdu.payload_size=sizeof(ht);
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0); /* conflicting DS and HT primary */
    ht[sizeof(payload)+2]=6;
    assert(wcnss_bss_parse(&mpdu,11,&bss)==0 && bss.channel==6);
    ht[sizeof(payload)+1]=21;mpdu.payload_size--;
    assert(wcnss_bss_parse(&mpdu,6,&bss)!=0);
    /* With no DS IE, use HT primary rather than the receive-channel guess. */
    memmove(ht+sizeof(payload)-3,ht+sizeof(payload),24);
    ht[sizeof(payload)-2]=22;ht[sizeof(payload)-1]=11;
    mpdu.payload_size=sizeof(ht)-3;
    assert(wcnss_bss_parse(&mpdu,6,&bss)==0 && bss.channel==11);
    puts("PASS beacon parsing and invalid frame bounds");
}
