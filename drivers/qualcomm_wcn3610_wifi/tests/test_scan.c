#include "wcnss_scan.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned sent[64], nsent, current, recv_count, fail_step, fail_mode, retries, delayed, harvested, reject_channel;
static unsigned cancel_at, indication, inject_late;
static unsigned response_pending, queued_type;
static unsigned block_channel;
static int delay(void *ctx){(void)ctx; ++delayed; return cancel_at && delayed==cancel_at;}
static int harvest(void *ctx,uint8_t ch){(void)ctx; assert(ch==1 || ch==6 || ch==11);++harvested;return reject_channel==ch;}
int wcnss_smd_send(struct wcnss_smd *ch,const uint8_t *p,size_t n)
{
    assert(ch->opened && ch->owned && n==p[4]);
    if(p[0]==6 && p[8]==block_channel)return SMD_AGAIN;
    if(retries){--retries;return SMD_AGAIN;}
    assert(nsent<64);current=p[0]; sent[nsent++]=current;recv_count=0;response_pending=1;
    if(current==4)assert(n==48 && p[8]==2);
    if(current==6 || current==8)assert(n==9 && p[8]);
    if(current==10)assert(n==53 && p[8]==2 && !p[12]);
    if(current==2)assert(n==12);
    return SMD_OK;
}
int wcnss_smd_receive(struct wcnss_smd *ch,uint8_t *p,size_t cap,size_t *n)
{
    assert(ch->opened && cap>=144);
    memset(p,0,144);
    if(queued_type){p[0]=(uint8_t)queued_type;p[4]=12;*n=12;queued_type=0;return SMD_OK;}
    if(!response_pending)return SMD_AGAIN;
    ++recv_count;
    if(indication && recv_count==1){p[0]=233;p[4]=132;*n=132;return SMD_OK;}
    if(inject_late && current==8 && recv_count==1){p[0]=7;p[4]=21;*n=21;return SMD_OK;}
    if(current==fail_step && fail_mode==1)return SMD_AGAIN;
    if(current==fail_step && fail_mode==2)return SMD_PEER_LOST;
    *n=current==6?21:12;p[0]=(uint8_t)(current+1);p[4]=(uint8_t)*n;
    response_pending=0;
    if(current==fail_step && fail_mode==3)p[8]=42;
    if(current==fail_step && fail_mode==4)p[0]=99;
    if(current==fail_step && fail_mode==5)p[2]=9;
    return SMD_OK;
}
static void reset(void)
{
    nsent=current=recv_count=fail_step=fail_mode=retries=delayed=harvested=reject_channel=cancel_at=indication=inject_late=response_pending=queued_type=0;
    block_channel=0;
}
int main(void)
{
    struct wcnss_smd ch={.opened=1,.owned=1};
    struct wcnss_scan_ops ops={0,delay,harvest,4,3};
    struct wcnss_scan_result r;
    uint8_t p[4096],channels[]={1,6,11};uint32_t status;
    reset();indication=1;retries=2;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==0);
    const unsigned expected[]={4,6,8,6,8,6,8,10};
    assert(nsent==8 && !memcmp(sent,expected,sizeof(expected)));
    assert(r.completed_channels==3 && r.completed_mask==((1<<1)|(1<<6)|(1<<11)) && harvested==9);
    assert(r.finish_status==0 && r.end_status==0 && r.failed_status==UINT32_MAX);
    assert(wcnss_mac_stop(&ch,&ops,p,sizeof(p),&status)==0 && status==0 && sent[8]==2);
    reset();const uint8_t dup[]={6,6};assert(wcnss_scan_run(&ch,&ops,dup,2,p,sizeof(p),&r)==SMD_BAD && !nsent);
    const uint8_t invalid[]={36};assert(wcnss_scan_run(&ch,&ops,invalid,1,p,sizeof(p),&r)==SMD_BAD && !nsent);
    assert(wcnss_scan_run(&ch,&ops,channels,1,p,20,&r)==SMD_BAD && !nsent);
    reset();fail_step=4;fail_mode=1;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==WCNSS_SCAN_TIMEOUT);
    assert(nsent==2 && sent[1]==10 && r.failed_step==4 && r.finish_result==0);
    reset();fail_step=6;fail_mode=1;inject_late=1;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==WCNSS_SCAN_TIMEOUT);
    assert(nsent==4 && sent[2]==8 && sent[3]==10 && r.end_result==0 && r.finish_result==0 && !r.completed_channels);
    reset();fail_step=6;fail_mode=3;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==WCNSS_SCAN_REJECTED && r.failed_status==42);
    assert(nsent==4 && r.finish_result==0);
    reset();fail_step=8;fail_mode=2;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==SMD_PEER_LOST && r.failed_step==8);
    assert(nsent==3 && r.finish_result==SMD_PEER_LOST);
    reset();fail_step=10;fail_mode=4;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==SMD_BAD && r.failed_step==10 && r.finish_result==SMD_BAD);
    reset();fail_step=6;fail_mode=5;
    assert(wcnss_scan_run(&ch,&ops,channels,1,p,sizeof(p),&r)==SMD_BAD && r.failed_step==6);
    reset();cancel_at=1;
    assert(wcnss_scan_run(&ch,&ops,channels,1,p,sizeof(p),&r)==WCNSS_SCAN_CANCELLED && r.end_result==0 && r.finish_result==0);
    reset();reject_channel=6;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==WCNSS_SCAN_CANCELLED && r.completed_channels==1 && r.last_channel==6);
    reset();retries=5;
    assert(wcnss_scan_run(&ch,&ops,channels,1,p,sizeof(p),&r)==WCNSS_SCAN_TIMEOUT && !nsent && r.finish_result==WCNSS_SCAN_NOT_RUN);
    reset();fail_step=2;fail_mode=3;
    assert(wcnss_mac_stop(&ch,&ops,p,sizeof(p),&status)==WCNSS_SCAN_REJECTED && status==42);
    reset();fail_step=2;fail_mode=1;
    assert(wcnss_mac_stop(&ch,&ops,p,sizeof(p),&status)==WCNSS_SCAN_TIMEOUT && nsent==1 && status==UINT32_MAX);
    reset();queued_type=5;
    assert(wcnss_scan_run(&ch,&ops,channels,1,p,sizeof(p),&r)==WCNSS_SCAN_STALE_REPLY);
    assert(!nsent && r.failed_step==4 && r.failed_status==UINT32_MAX && r.finish_result==WCNSS_SCAN_NOT_RUN);
    reset();queued_type=3;
    assert(wcnss_mac_stop(&ch,&ops,p,sizeof(p),&status)==WCNSS_SCAN_STALE_REPLY && !nsent && status==UINT32_MAX);
    reset();block_channel=6;
    assert(wcnss_scan_run(&ch,&ops,channels,3,p,sizeof(p),&r)==WCNSS_SCAN_TIMEOUT);
    assert(r.completed_channels==1 && r.last_channel==6 && r.end_result==WCNSS_SCAN_NOT_RUN && r.end_status==UINT32_MAX);
    puts("PASS passive scan sequence, bounded retries, timeout, malformed reply, stale cleanup, cancellation, STOP rejection");
}
