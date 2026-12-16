/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_radio.h"
#include "wcnss_dma_engine.h"
#include "wcnss_link.h"
#include "wcnss_station.h"
#include "wcnss_security.h"
#include "wcnss_expected_config.h"
#include <string.h>

/* A single PASSIVE worker owns both the command stream and all DMA rings.
 * HAL has no transaction ID. An indeterminate exchange permanently retires
 * this instance; an apparent STOP success cannot make it reusable. */
enum { REPORT_SLOT=208,REPORT_WORDS=32,REPORT_MAGIC=0x3332574a,
       REPORT_REVISION=1,CONFIG_BYTES=2108,COMMAND_TIMEOUT=2000 };
#define INTERNAL_TOKEN UINTPTR_MAX
struct wcnss_radio {
    struct wcnss_radio_services ops;
    struct wcnss_radio_memory memory;
    struct wcnss_dma_engine dma;
    struct wcnss_smd channel,control;
    volatile uint32_t *report;
    enum wcnss_prima_profile profile;
    struct wcnss_hal_start_response version;
    struct wcnss_prima_sta_result self;
    struct wcnss_prima_bss_result bss;
    struct wcnss_station station;
    struct wcnss_bss_cache cache;
    struct wcnss_bss_entry entries[WCNSS_RADIO_BSS_CAPACITY];
    struct wcnss_security security;
    uint8_t mac[6],config[CONFIG_BYTES];
    uint8_t command[WCNSS_SMD_MAX_PACKET],reply[WCNSS_SMD_MAX_PACKET];
    uint8_t receive_snapshot[WCNSS_DMA_STRIDE];
    uint8_t receive_frame[WCNSS_RADIO_MAX_FRAME];
    size_t reply_bytes;
    uint64_t deadline,last_clock,last_tx_ms,last_peer_ms;
    unsigned peer_beacons;
    uint32_t avoided_channels,commands,received,transmitted,dropped,budget_ticks;
    uint32_t last_request,last_reply,firmware_status,scan_mask,last_channel;
    int initialized,consumed,mac_started,self_created,self_configured,bss_created,associated;
    int poisoned,busy,ignore_cancel,stopping,disconnect_pending,link_prepared,clean_stop;
    uint16_t disconnect_reason;
    int last_error,first_set;
};
_Static_assert(WCNSS_RADIO_DMA_BYTES==WCNSS_DMA_BYTES,"DMA allocation size");
static uint16_t le16(const uint8_t *p){return (uint16_t)p[0]|(uint16_t)((uint16_t)p[1]<<8);}
static uint32_t le32(const uint8_t *p){return (uint32_t)le16(p)|((uint32_t)le16(p+2)<<16);}
static int mac_valid(const uint8_t *p)
{
    unsigned v=0;if(!p||(p[0]&1))return 0;
    for(unsigned i=0;i<6;++i)v|=p[i];
    return v!=0;
}
static void increment(uint32_t *v){if(*v!=UINT32_MAX)++*v;}
static void record(struct wcnss_radio *r,unsigned stage,int result)
{
    if(!r->consumed)return;
    volatile uint32_t *p=r->report+REPORT_SLOT;
    p[1]=REPORT_REVISION;p[2]=stage;p[3]=(uint32_t)result;
    p[4]=r->commands;p[5]=r->received;p[6]=r->transmitted;p[7]=r->dropped;
    p[8]=(uint32_t)r->cache.count;p[9]=(uint32_t)r->associated;
    p[10]=(uint32_t)r->poisoned;p[11]=(uint32_t)r->dma.quiescent;
    p[12]=(uint32_t)r->last_error;p[13]=r->avoided_channels;
    p[14]=r->bss_created?r->bss.bss_index:255;
    p[15]=r->self_created?r->self.station_index:255;
    p[16]=243;p[17]=r->last_request;p[18]=r->last_reply;p[19]=r->firmware_status;
    p[20]=r->last_channel;p[21]=r->scan_mask;p[22]=(uint32_t)r->dma.failed;
    p[23]=(uint32_t)r->dma.tx[0].pending;p[24]=(uint32_t)r->dma.tx[1].pending;
    r->report[244] = r->dma.error_mask;
    r->report[245] = r->dma.error_channel;
    r->report[246] = r->dma.error_status;
    r->ops.barrier(r->ops.context);
}
static uint64_t now(struct wcnss_radio *r);
/* Keep the first failure beyond the OID ring and miniport trace.
 * The connection OID rewrites words 240..243 on every retry. */
static void first_failure(struct wcnss_radio *r,unsigned expected,const uint8_t *p,size_t n,int status)
{
    if(r->first_set||!r->consumed)return;
    r->first_set=1;
    r->report[1017]=(p&&n>=2?le16(p):0xffffu)|(expected<<16);
    r->report[1018]=(uint32_t)n|((p&&n>=4?(uint32_t)le16(p+2):0xffffu)<<16);
    r->report[1019]=((uint32_t)(status&0xffff))|(r->last_request<<16);
    r->report[1020]=(uint32_t)now(r);
}
static int poison(struct wcnss_radio *r,int status)
{
    first_failure(r,0xffffu,0,0,status);
    r->poisoned=1;r->last_error=status;record(r,99,status);return status;
}
static uint64_t now(struct wcnss_radio *r){return r->ops.now_ms(r->ops.context);}
static int set_deadline(struct wcnss_radio *r,uint32_t duration)
{
    uint64_t t=now(r);
    if(t<r->last_clock||UINT64_MAX-t<duration)return poison(r,RADIO_IO);
    r->last_clock=t;r->deadline=t+duration;r->budget_ticks=(duration+4)/5;
    return RADIO_OK;
}
static int progress(struct wcnss_radio *r,int wait)
{
    uint64_t t=now(r);
    if(t<r->last_clock)return poison(r,RADIO_IO);
    r->last_clock=t;
    if(t>=r->deadline||!r->budget_ticks)return RADIO_TIMEOUT;
    if(!r->ignore_cancel&&r->ops.cancelled&&r->ops.cancelled(r->ops.context))return RADIO_CANCELLED;
    if(r->dma.started&&wcnss_dma_poll(&r->dma))return poison(r,RADIO_IO);
    if(wait) {
        --r->budget_ticks;
        if(r->ops.delay_ms(r->ops.context,5))return RADIO_IO;
    }
    return RADIO_OK;
}
static int envelope(const uint8_t *p,size_t n)
{
    return n>=8&&n<=WCNSS_SMD_MAX_PACKET&&le32(p+4)==n&&le16(p+2)<=1;
}
/* Return 1 only for a known, validated unsolicited message. */
static int indication(struct wcnss_radio *r,const uint8_t *p,size_t n)
{
    if(!envelope(p,n))return -1;
    switch(le16(p)) {
    case 233: { /* avoidance frequency ranges, MHz */
        if(n!=132||le32(p+8)>15)return -1;
        uint32_t mask=0;
        for(unsigned i=0;i<le32(p+8);++i) {
            uint32_t a=le32(p+12+8*i),b=le32(p+16+8*i);
            if(a>b)return -1;
            for(unsigned ch=1;ch<=11;++ch) {
                uint32_t frequency=2407+5*ch;
                if(frequency>=a&&frequency<=b)mask|=1u<<ch;
            }
        }
        r->avoided_channels=mask;
        if(r->station.phase!=STATION_IDLE&&r->station.profile.channel<=11&&
           (mask&(1u<<r->station.profile.channel))) {
            r->disconnect_pending=1;r->disconnect_reason=3;
        }
        return 1;
    }
    case 129:return n==28?1:-1; /* BT coexistence status */
    case 130:return n==16?1:-1; /* OTA TX status; DMA completion is separate */
    /* LOST_LINK_PARAMETERS_IND carries statistics, not a command reply.
       Actual link loss is signalled separately by missed beacon/delete STA. */
    case 312:
        if(n!=36)return -1;
        ++r->report[932];
        return 1;
    case 112:return (n==12||n==15)?1:-1; /* firmware RSSI threshold versions */
    case 50:
        if(n!=9)return -1;
        if(r->bss_created&&p[8]==r->bss.bss_index) {
            r->disconnect_pending=1;r->disconnect_reason=4;
        }
        return 1;
    case 67:
        if(n!=26)return -1;
        if(r->bss_created&&!memcmp(p+12,r->station.profile.bssid,6)) {
            r->disconnect_pending=1;r->disconnect_reason=le16(p+24);
        }
        return 1;
    case 53:return -1; /* fatal firmware error */
    default:return 0;
    }
}
static int preflight(struct wcnss_radio *r)
{
    for(unsigned i=0;i<32;++i) {
        int rc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
        if(rc==SMD_AGAIN)return RADIO_OK;
        if(rc!=SMD_OK||indication(r,r->reply,r->reply_bytes)!=1) {
            if(rc==SMD_OK && r->reply_bytes>=2)r->last_reply=le16(r->reply);
            if(rc==SMD_OK)first_failure(r,0xfffeu,r->reply,r->reply_bytes,RADIO_RESET_REQUIRED);
            return poison(r,RADIO_RESET_REQUIRED);
        }
    }
    return poison(r,RADIO_RESET_REQUIRED);
}
static int exchange(struct wcnss_radio *r,size_t bytes)
{
    int sent=0,rc;
    if(!bytes||bytes>sizeof(r->command)||r->poisoned)return RADIO_RESET_REQUIRED;
    unsigned expected=le16(r->command)+1u;
    r->last_request=expected-1;r->last_reply=UINT32_MAX;r->firmware_status=UINT32_MAX;
    rc=preflight(r);if(rc)return rc;
    uint64_t t=now(r),end=t+COMMAND_TIMEOUT;
    if(end<t)return poison(r,RADIO_IO);
    if(end>r->deadline)end=r->deadline;
    /* Each exchange is sent once. The loop bound covers a frozen clock. */
    for(unsigned n=0;n<800;++n) {
        rc=progress(r,0);
        if(rc||now(r)>=end) {
            if(!rc)rc=RADIO_TIMEOUT;
            return sent?poison(r,rc):rc;
        }
        if(!sent) {
            rc=wcnss_smd_send(&r->channel,r->command,bytes);
            if(rc==SMD_OK) {sent=1;increment(&r->commands);}
            else if(rc!=SMD_AGAIN)return poison(r,RADIO_IO);
        } else {
            rc=wcnss_smd_receive(&r->channel,r->reply,sizeof(r->reply),&r->reply_bytes);
            if(rc==SMD_OK) {
                if(!envelope(r->reply,r->reply_bytes))return poison(r,RADIO_IO);
                if(le16(r->reply)==expected) {
                    r->last_reply=expected;return RADIO_OK;
                }
                if(indication(r,r->reply,r->reply_bytes)!=1) {
                    r->last_reply=le16(r->reply);
                    first_failure(r,expected,r->reply,r->reply_bytes,RADIO_RESET_REQUIRED);
                    return poison(r,RADIO_RESET_REQUIRED);
                }
            } else if(rc!=SMD_AGAIN)return poison(r,RADIO_IO);
        }
        rc=progress(r,1);
        if(rc)return sent?poison(r,rc):rc;
    }
    return sent?poison(r,RADIO_TIMEOUT):RADIO_TIMEOUT;
}
static int prima(struct wcnss_radio *r,size_t bytes,struct wcnss_prima_response *response)
{
    if(!bytes)return RADIO_BAD;
    enum wcnss_prima_message request=(enum wcnss_prima_message)le16(r->command);
    int rc=exchange(r,bytes);
    if(rc)return rc;
    if(wcnss_prima_parse_response(r->reply,r->reply_bytes,request,response))
        return poison(r,RADIO_IO);
    r->firmware_status=response->status;
    return response->status?RADIO_REJECTED:RADIO_OK;
}
static int scan_command(struct wcnss_radio *r,enum wcnss_hal_scan_step step,uint8_t channel)
{
    uint32_t status;
    record(r,100u + (unsigned)step,RADIO_PENDING);
    int rc=exchange(r,wcnss_hal_scan_request(r->command,sizeof(r->command),step,channel));
    if(rc)return rc;
    record(r,200u + (unsigned)step,rc);
    if(wcnss_hal_scan_response(r->reply,r->reply_bytes,step,&status))return poison(r,RADIO_IO);
    r->firmware_status=status;
    return status?RADIO_REJECTED:RADIO_OK;
}
static uint32_t dma_read(void *c,uint32_t o){struct wcnss_radio *r=c;return r->ops.read_register(r->ops.context,o);}
static void dma_write(void *c,uint32_t o,uint32_t v){struct wcnss_radio *r=c;r->ops.write_register(r->ops.context,o,v);}
static void dma_barrier(void *c){struct wcnss_radio *r=c;r->ops.barrier(r->ops.context);}
static uint64_t dma_now(void *c){return now(c);}
static int dma_delay(void *c,uint32_t n){struct wcnss_radio *r=c;return r->ops.delay_ms(r->ops.context,n);}
static void dma_complete(void *c,uintptr_t token,int status)
{
    struct wcnss_radio *r=c;
    if (token == INTERNAL_TOKEN) {
        if (!status) r->report[248]++;
    } else {
        r->ops.transmit_complete(r->ops.context, token, status ? RADIO_IO : RADIO_OK);
    }
}
static int eapol(const uint8_t *p,size_t n,size_t header)
{
    static const uint8_t snap[8]={0xaa,0xaa,3,0,0,0,0x88,0x8e};
    return n>=header+8&&!memcmp(p+header,snap,sizeof(snap));
}
static void dma_receive(void *,const uint8_t *,size_t,const struct wcnss_dxe_mpdu *);
static int adopt(struct wcnss_radio *r,const char *name,uint32_t offset,struct wcnss_smd *ch)
{
    const struct wcnss_io *io=&r->ops.smem;
    if(wcnss_smd_discover(io,name,ch)!=SMD_OK||ch->local!=offset)return RADIO_NOT_READY;
    ch->owned=ch->opened=1;
    if(wcnss_smd_poll_open(ch)!=SMD_OK)return RADIO_NOT_READY;
    io->fence(io->ctx);
    for(unsigned i=0;i<2;++i) {
        uint32_t base=i?ch->remote:ch->local;
        uint32_t h=io->r32(io->ctx,base+16),t=io->r32(io->ctx,base+12);
        if(h>=ch->size||h!=t)return RADIO_NOT_READY;
    }
    return RADIO_OK;
}
size_t wcnss_radio_size(void){return sizeof(struct wcnss_radio);}
int wcnss_radio_initialize(struct wcnss_radio *r,size_t size,
    const struct wcnss_radio_services *ops,const struct wcnss_radio_memory *memory,
    volatile uint32_t *report,size_t report_bytes,const uint8_t mac[6])
{
    uint32_t words[8];
    if(!r||size<sizeof(*r)||!ops||!memory||!report||report_bytes<4096||
       ((uintptr_t)report&3)||!mac_valid(mac)||!ops->read_register||!ops->write_register||
       !ops->barrier||!ops->now_ms||!ops->delay_ms||!ops->receive||
       !ops->transmit_complete||!ops->disconnected||!ops->smem.r8||!ops->smem.r32||
       !ops->smem.w8||!ops->smem.w32||!ops->smem.fence||!ops->smem.notify||
       ops->smem.physical_base!=WCNSS_SMEM_BASE||ops->smem.size!=WCNSS_SMEM_SIZE)
        return RADIO_BAD;
    memset(r,0,sizeof(*r));r->ops=*ops;r->memory=*memory;r->report=report;memcpy(r->mac,mac,6);
    for(unsigned i=0;i<8;++i)words[i]=report[i];
    ops->barrier(ops->context);
    for(unsigned i=0;i<8;++i)if(words[i]!=report[i])return RADIO_NOT_READY;
    if(words[1]!=7||!wcnss_link_report_valid(words)||report[128]||report[137]||
       report[144]||report[REPORT_SLOT]||report[257]!=CONFIG_BYTES)return RADIO_NOT_READY;
    volatile const uint8_t *config=(volatile const uint8_t *)(report+258);
    for(unsigned i=0;i<CONFIG_BYTES;++i)r->config[i]=config[i];
    ops->barrier(ops->context);
    for(unsigned i=0;i<CONFIG_BYTES;++i)
        if(config[i]!=r->config[i]||r->config[i]!=expected_config[i])return RADIO_NOT_READY;
    /* Exact original TLV blob is required. Only CFG_STA_ID=0 (six-byte MAC)
     * is patched in our private copy, never in the UEFI handoff. */
    if(le16(r->config)!=0||le16(r->config+2)!=6||le32(r->config+4)!=2)return RADIO_BAD;
    memcpy(r->config+8,mac,6);
    if(adopt(r,"WCNSS_CTRL",words[7],&r->control)||
       adopt(r,"WLAN_CTRL",report[256],&r->channel))return RADIO_NOT_READY;
    const struct wcnss_dma_ops d={r,dma_read,dma_write,dma_barrier,dma_now,dma_delay,dma_receive,dma_complete};
    if(wcnss_dma_initialize(&r->dma,&d,memory->cpu,memory->device_address,memory->bytes))return RADIO_BAD;
    if(wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY))return RADIO_BAD;
    r->last_clock=now(r);r->initialized=1;return RADIO_OK;
}
static int start_mac_dma(struct wcnss_radio *r,int new_deadline)
{
    r->busy=1;int rc=new_deadline?set_deadline(r,6000):progress(r,0);record(r,1,rc);
    if(rc)goto done;
    rc=exchange(r,wcnss_hal_start_request(r->command,sizeof(r->command),r->config,sizeof(r->config)));
    if(rc)goto done;
    if(wcnss_hal_parse_start(r->reply,r->reply_bytes,&r->version)) {rc=poison(r,RADIO_IO);goto done;}
    r->firmware_status=r->version.status;
    if(r->version.status) {rc=RADIO_REJECTED;goto done;}
    r->mac_started=1;
    r->profile=wcnss_prima_select_profile(&r->version,0); /* WCN3610 has no VHT */
    if(r->profile==WCNSS_PRIMA_UNSUPPORTED||!r->version.max_stations||!r->version.max_bssids) {
        rc=poison(r,RADIO_UNSUPPORTED);goto done;
    }
    struct wcnss_prima_response reply;
    rc=prima(r,wcnss_prima_add_self(r->command,sizeof(r->command),r->profile,r->mac),&reply);
    if(rc)goto done;
    if(reply.station.station_index>=r->version.max_stations||reply.station.signature>7) {
        rc=poison(r,RADIO_IO);goto done;
    }
    r->self=reply.station;r->self_created=1;r->self_configured=0;record(r,2,0);
    if(wcnss_dma_start(&r->dma))rc=poison(r,RADIO_IO);
done:
    if(rc)r->last_error=rc;
    r->busy=0;record(r,3,rc);return rc;
}
int wcnss_radio_start(struct wcnss_radio *r)
{
    if(!r||!r->initialized||r->consumed||r->poisoned)return RADIO_NOT_READY;
    /* Recheck the single-owner handoff immediately before consuming it. */
    if(r->report[REPORT_SLOT]||r->report[128]||r->report[137]||r->report[144])return RADIO_NOT_READY;
    for(unsigned i=0;i<REPORT_WORDS;++i)r->report[REPORT_SLOT+i]=0;
    r->report[REPORT_SLOT]=REPORT_MAGIC;r->ops.barrier(r->ops.context);r->consumed=1;
    return start_mac_dma(r,1);
}
static int open_fresh(struct wcnss_radio *r,struct wcnss_smd *channel)
{
    int rc=SMD_BUSY;
    for(unsigned n=0;n<400;++n) {
        rc=wcnss_smd_begin_open(channel);
        if(rc==SMD_AGAIN)break;
        if(rc!=SMD_BUSY||progress(r,1))return RADIO_RESET_REQUIRED;
    }
    if(rc!=SMD_AGAIN)return RADIO_RESET_REQUIRED;
    for(unsigned n=0;n<400;++n) {
        rc=wcnss_smd_poll_open(channel);
        if(rc==SMD_OK) {
            const struct wcnss_io *io=channel->io;
            if(io->r32(io->ctx,channel->remote+12)!=io->r32(io->ctx,channel->remote+16))
                return RADIO_RESET_REQUIRED;
            return RADIO_OK;
        }
        if(rc!=SMD_AGAIN||progress(r,1))return RADIO_RESET_REQUIRED;
    }
    return RADIO_RESET_REQUIRED;
}
int wcnss_radio_restart(struct wcnss_radio *r)
{
    if(!r||!r->initialized||!r->consumed||!r->clean_stop||r->poisoned||
       !r->dma.quiescent||r->dma.owned||r->mac_started||r->busy)return RADIO_RESET_REQUIRED;
    r->clean_stop=0;r->stopping=0;r->ignore_cancel=0;r->busy=1;
    int rc=set_deadline(r,9000);
    if(!rc&&(r->control.owned||r->channel.owned)){
        if(wcnss_smd_poll_open(&r->control)!=SMD_OK||
           wcnss_smd_poll_open(&r->channel)!=SMD_OK)rc=RADIO_RESET_REQUIRED;
    }else if(!rc){
        rc=open_fresh(r,&r->control);
        if(!rc)rc=open_fresh(r,&r->channel);
    }
    if(!rc) {
        const struct wcnss_dma_ops d={r,dma_read,dma_write,dma_barrier,dma_now,dma_delay,dma_receive,dma_complete};
        if(wcnss_dma_initialize(&r->dma,&d,r->memory.cpu,r->memory.device_address,r->memory.bytes))rc=RADIO_IO;
    }
    r->busy=0;
    if(rc)return poison(r,rc);
    /* Still the same firmware power epoch. Fresh START validates its exact
     * API again. No stale handoff is adopted, no PAS image/NV is overwritten. */
    return start_mac_dma(r,0);
}
static int ready(struct wcnss_radio *r)
{
    return r&&r->initialized&&r->mac_started&&r->self_created&&r->dma.started&&!r->poisoned&&!r->stopping;
}
int wcnss_radio_scan(struct wcnss_radio *r,const struct wcnss_radio_scan *request)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(!request||!request->channels||!request->channel_count||request->channel_count>11||
       request->dwell_ms<20||request->dwell_ms>300||r->busy||r->bss_created)return RADIO_BAD;
    uint32_t mask=0;
    for(size_t i=0;i<request->channel_count;++i) {
        uint8_t ch=request->channels[i];
        if(ch<1||ch>11||(mask&(1u<<ch))||(r->avoided_channels&(1u<<ch)))return RADIO_UNSUPPORTED;
        mask|=1u<<ch;
    }
    uint32_t duration=request->timeout_ms;
    if(!duration||duration>14000)duration=14000;
    r->busy=1;r->scan_mask=0;int rc=set_deadline(r,duration),scan_started=0,channel_started=0;
    uint8_t channel=0;record(r,10,rc);
    if(rc)goto done;
    rc=scan_command(r,WCNSS_HAL_SCAN_INIT,0);if(rc)goto done;
    scan_started=1;
    for(size_t i=0;i<request->channel_count;++i) {
        channel=request->channels[i];
        r->last_channel=channel;
        if(r->avoided_channels&(1u<<channel)) {rc=RADIO_UNSUPPORTED;break;}
        rc=scan_command(r,WCNSS_HAL_SCAN_CHANNEL,channel);if(rc)break;
        channel_started=1;
        uint64_t end=now(r)+request->dwell_ms;
        for(unsigned n=0;n<61&&now(r)<end;++n) {
            rc=preflight(r);if(rc)break;
            if(r->avoided_channels&(1u<<channel)) {rc=RADIO_UNSUPPORTED;break;}
            rc=progress(r,1);if(rc)break;
        }
        if(rc)break;
        channel_started=0; /* END is attempted once, including rejection. */
        rc=scan_command(r,WCNSS_HAL_SCAN_END_CHANNEL,channel);
        if(rc)break;
        r->scan_mask|=1u<<channel;
    }
    /* Cleanup shares the original deadline. Do not retry an uncertain HAL
     * stream, and do not report a canceled scan as successful. */
    r->ignore_cancel=1;
    if(channel_started&&!r->poisoned) {
        int cleanup=scan_command(r,WCNSS_HAL_SCAN_END_CHANNEL,channel);
        if(cleanup&&!rc)rc=cleanup;
    }
    if(scan_started&&!r->poisoned) {
        int cleanup=scan_command(r,WCNSS_HAL_SCAN_FINISH,0);
        if(cleanup) {
            if(!rc)rc=cleanup;
            poison(r,cleanup); /* firmware scan mode has not been cleared */
        }
    }
    if((channel_started||scan_started)&&now(r)>=r->deadline)poison(r,RADIO_TIMEOUT);
done:
    r->ignore_cancel=0;r->busy=0;record(r,11,rc);return rc;
}
const struct wcnss_bss_cache *wcnss_radio_bss(const struct wcnss_radio *r)
{
    return r&&r->initialized?&r->cache:0;
}
int wcnss_radio_flush_bss(struct wcnss_radio *r)
{
    if(!r||!r->initialized)return RADIO_NOT_READY;
    if(r->busy)return RADIO_NOT_READY;
    /* Native Wi-Fi flushes before a network switch, even when associated.
     * Keep only the current AP. Its IE pointer must follow the copied entry. */
    if(r->associated){
        for(size_t i=0;i<r->cache.count;i++){
            if(memcmp(r->entries[i].info.bssid,r->station.profile.bssid,6))continue;
            if(i)r->entries[0]=r->entries[i];
            r->entries[0].info.ies=r->entries[0].ies;
            r->cache.count=1;
            return RADIO_OK;
        }
    }
    return wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY)?RADIO_BAD:RADIO_OK;
}
static int send_management(void *context,const uint8_t *frame,size_t bytes)
{
    struct wcnss_radio *r=context;
    uint8_t bd[WCNSS_PRIMA_TX_BD_BYTES];
    if(!r->self_created||!r->dma.started||r->poisoned||bytes<24||bytes>2304)
        return RADIO_NOT_READY;
    if(r->station.profile.channel<=11&&
       (r->avoided_channels&(1u<<r->station.profile.channel)))return RADIO_UNSUPPORTED;
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=(uint16_t)bytes;fields.header_length=24;
    fields.station_index=r->self.station_index;fields.dpu_index=r->self.dpu_index;
    fields.dpu_signature=r->self.signature;fields.queue=(frame[4]&1)?10:9;
    fields.tid=7;fields.sequence_mode=1;fields.rate_mode=2;fields.no_encrypt=1;
    fields.no_ack=fields.multicast=(uint8_t)(frame[4]&1);fields.route=25;
    if(!wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields))return RADIO_BAD;
    int rc=wcnss_dma_send(&r->dma,1,bd,frame,bytes,INTERNAL_TOKEN);
    if (!rc) r->report[247]++;
    return rc==0?RADIO_OK:rc==1?RADIO_NO_SPACE:RADIO_IO;
}
static int valid_bss_result(struct wcnss_radio *r,const struct wcnss_prima_bss_result *b)
{
    return !b->status&&b->bss_index<r->version.max_bssids&&
        b->station_index<r->version.max_stations&&b->self_station_index<r->version.max_stations&&
        b->self_station_index==r->self.station_index&&
        b->station_index!=b->self_station_index&&
        b->signature<=7&&b->group_signature<=7&&b->mgmt_signature<=7;
}
static int valid_self_result(struct wcnss_radio *r,const struct wcnss_prima_sta_result *s)
{
    return !s->status&&r->self_created&&s->station_index==r->self.station_index&&
        s->station_index<r->version.max_stations&&s->bss_index==r->bss.bss_index&&
        s->bss_index<r->version.max_bssids&&s->signature<=7&&
        s->group_signature<=7&&s->mgmt_signature<=7;
}
/* No calls to the user/NDIS disconnected callback here: the operation owner
 * reports requested disconnects. Unsolicited losses are delivered by poll. */
static int disconnect_core(struct wcnss_radio *r,uint16_t reason,int send_deauth)
{
    struct wcnss_prima_response response;
    r->associated=0;
    if(r->poisoned)return RADIO_RESET_REQUIRED;
    if(send_deauth) {
        uint8_t frame[26];
        size_t n=wcnss_station_deauthenticate(&r->station,reason,frame,sizeof(frame));
        if(n)(void)send_management(r,frame,n);
    }
    /* A pending TX still refers to a firmware STA/DPU context. Do not delete
     * that context until every accepted descriptor pair is reclaimed. */
    uint64_t end=now(r)+500;
    for(unsigned n=0;n<100&&(r->dma.tx[0].pending||r->dma.tx[1].pending);++n) {
        int rc=progress(r,1);
        if(rc||now(r)>=end)return poison(r,rc?rc:RADIO_TIMEOUT);
    }
    if(r->dma.tx[0].pending||r->dma.tx[1].pending)return poison(r,RADIO_TIMEOUT);
    int rc=RADIO_OK;
    if(r->self_configured) {
        /* CONFIG_STA creates a BSS-bound self context.
         * Stock limDelSta deletes this before the peer BSS. DELETE_SELF is
         * a different operation and removes the persistent MAC registration. */
        rc=prima(r,wcnss_prima_delete_index(r->command,sizeof(r->command),r->profile,
                        WCNSS_PRIMA_DELETE_STA,r->self.station_index),&response);
        if(rc)return poison(r,rc);
        if(response.station.station_index!=r->self.station_index)return poison(r,RADIO_IO);
        /* WDI_ProcessDelSTARsp restores the registered self station to its
         * idle DPU context. The next authentication uses this context. */
        uint8_t index=r->self.station_index;
        memset(&r->self,0,sizeof(r->self));r->self.station_index=index;
        r->self.bss_index=WCNSS_PRIMA_INVALID_INDEX;r->self_configured=0;
    }
    if(r->bss_created) {
        rc=prima(r,wcnss_prima_delete_index(r->command,sizeof(r->command),r->profile,
                        WCNSS_PRIMA_DELETE_BSS,r->bss.bss_index),&response);
        if(rc)return poison(r,rc);
        if(response.bss.bss_index!=r->bss.bss_index)return poison(r,RADIO_IO);
        r->bss_created=0;
    }
    if(r->link_prepared) {
        rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
        r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_IDLE),&response);
        if(rc)return poison(r,rc);
        r->link_prepared=0;
    }
    wcnss_security_clear(&r->security);wcnss_station_clear(&r->station);
    r->disconnect_pending=0;return RADIO_OK;
}
int wcnss_radio_join(struct wcnss_radio *r,const struct wcnss_radio_join *request,
                     struct wcnss_radio_association *association)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(!request||!association||!request->bss||r->busy||r->bss_created)return RADIO_BAD;
    memset(association,0,sizeof(*association));
    uint8_t channel=request->bss->info.channel;
    if(channel<1||channel>11||(r->avoided_channels&(1u<<channel)))return RADIO_UNSUPPORTED;
    uint32_t duration=request->timeout_ms;
    if(!duration||duration>9000)duration=9000;
    int rc=set_deadline(r,duration);if(rc)return rc;
    rc=wcnss_station_prepare(&r->station,request,r->mac,now(r));if(rc)return rc;
    int unanswered=0;
    r->last_channel=channel;
    r->station.deadline_ms=r->deadline;
    r->report[250]=0;r->report[251]=r->report[252]=UINT32_MAX;
    r->busy=1;r->disconnect_pending=0;wcnss_security_clear(&r->security);record(r,20,0);
    struct wcnss_prima_response response;
    struct wcnss_prima_bss bss;
    struct wcnss_prima_station self;
    rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_PREASSOC),&response);
    if(rc)goto done;
    r->link_prepared=1;
    rc=prima(r,wcnss_prima_join(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,channel,0,-65),&response);
    if(rc)goto done;
    /* Match wcn36xx JOIN (0xbf). Carry the firmware-selected power
     * into both BSS configurations instead of forcing a zero ceiling.
     * Reject implausible values and never raise the firmware limit. */
    int8_t power=response.tx_mgmt_power;
    r->report[251]=(uint8_t)power;
    if(power < -30 || power > 30)power=0;
    if(wcnss_station_prima_bss(&r->station,0,255,255,power,&bss)) {rc=RADIO_BAD;goto done;}
    rc=prima(r,wcnss_prima_config_bss(r->command,sizeof(r->command),r->profile,&bss),&response);
    if(rc)goto done;
    if(!valid_bss_result(r,&response.bss)) {rc=poison(r,RADIO_IO);goto done;}
    r->report[252]=(uint8_t)response.bss.tx_mgmt_power;
    r->bss=response.bss;r->bss_created=1;record(r,21,0);
    uint64_t last_tx=0;
    unsigned attempts=0;
    r->report[253]=r->report[254]=0;
    for(unsigned n=0;n<1800;++n) {
        rc=progress(r,0);if(rc)break;
        rc=preflight(r);if(rc)break; /* no HAL reply is outstanding here */
        if(r->disconnect_pending) {rc=RADIO_REJECTED;break;}
        enum wcnss_station_phase before=r->station.phase;
        uint64_t tick=now(r);
        rc=wcnss_station_poll(&r->station,tick,0,send_management,r);
        if(rc!=RADIO_PENDING)break;
        /* Only retry a missing over-the-air response. Leave the receive
         * state armed for delayed replies, and never overlap DMA ownership.
         * The firmware assigns the sequence number for each fresh request. */
        int auth=r->station.phase==STATION_WAIT_AUTH;
        if(auth||r->station.phase==STATION_WAIT_ASSOC) {
            if(before!=r->station.phase) {
                last_tx=tick;attempts=1;
            } else if(attempts<3 && tick-last_tx>=500 && !r->dma.tx[1].pending) {
                rc=auth?send_management(r,r->station.authentication,sizeof(r->station.authentication)):
                        send_management(r,r->station.association.request,r->station.association.request_length);
                if(rc==RADIO_OK) {++attempts;last_tx=tick;}
                else if(rc!=RADIO_NO_SPACE)break;
            }
            r->report[auth?253:254]=attempts;
            /* Reserve time for a fresh scan instead of idling for the
             * remainder of the Windows connect deadline after TX drains. */
            if(auth && attempts==3 && tick-last_tx>=1000 && !r->dma.tx[1].pending) {
                unanswered=1;rc=RADIO_TIMEOUT;break;
            }
        }
        rc=progress(r,1);if(rc)break;
        rc=RADIO_PENDING;
    }
    if(rc==RADIO_PENDING)rc=RADIO_TIMEOUT;
    r->report[249] = (uint32_t)r->station.phase;
    (void)wcnss_station_result(&r->station,association);
    if(rc)goto done;
    if(wcnss_station_prima_bss(&r->station,1,r->bss.station_index,r->bss.bss_index,power,&bss)||
       wcnss_station_prima_self(&r->station,r->self.station_index,r->bss.bss_index,&self)) {
        rc=RADIO_BAD;goto done;
    }
    /* Build 238 reached association but got no POST_ASSOC reply. Update
     * the peer first, then bind the local station to the confirmed BSS.
     * Never retry an ambiguous firmware operation on the same channel. */
    r->report[250]=1;
    rc=prima(r,wcnss_prima_config_bss(r->command,sizeof(r->command),r->profile,&bss),&response);
    r->report[251]=r->firmware_status;
    if(rc)goto done;
    if(!valid_bss_result(r,&response.bss)||response.bss.bss_index!=r->bss.bss_index||
       response.bss.station_index!=r->bss.station_index) {rc=poison(r,RADIO_IO);goto done;}
    r->bss=response.bss;
    if(r->station.phase!=STATION_ASSOCIATED||r->disconnect_pending) {rc=RADIO_REJECTED;goto done;}
    r->report[250]=2;
    rc=prima(r,wcnss_prima_config_sta(r->command,sizeof(r->command),r->profile,&self),&response);
    r->report[252]=r->firmware_status;
    if(rc)goto done;
    if(!valid_self_result(r,&response.station)) {rc=poison(r,RADIO_IO);goto done;}
    r->self=response.station;r->self_configured=1;
    r->report[250]=3;
    if(r->station.phase!=STATION_ASSOCIATED||r->disconnect_pending) {rc=RADIO_REJECTED;goto done;}
    rc=prima(r,wcnss_prima_link_state(r->command,sizeof(r->command),r->profile,
            r->station.profile.bssid,r->mac,WCNSS_PRIMA_LINK_POSTASSOC),&response);
    if(!rc&&!r->disconnect_pending&&r->station.phase==STATION_ASSOCIATED&&
       !(r->avoided_channels&(1u<<channel))) {
        r->associated=1;
        r->last_peer_ms=r->last_tx_ms=now(r);
        r->peer_beacons=0;
    }
    else if(!rc)rc=RADIO_REJECTED;
done:
    if(rc&&!r->poisoned) {
        r->ignore_cancel=1;
        /* The association deadline may already have expired. Give teardown
         * its own bounded budget while retaining pending DMA ownership. */
        int cleanup = set_deadline(r, 3000);
        if (!cleanup)
            cleanup = disconnect_core(r, 3, 0);
        r->ignore_cancel=0;
        if(cleanup)poison(r,cleanup);
        else if(unanswered) {
            association->auth_retry_safe=1;
            wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY);
        }
    }
    r->busy=0;record(r,22,rc);return rc;
}
int wcnss_radio_disconnect(struct wcnss_radio *r,uint16_t reason)
{
    if(!r||!r->initialized)return RADIO_NOT_READY;
    if(r->busy)return RADIO_NOT_READY;
    r->busy=1;r->ignore_cancel=1;
    int rc=set_deadline(r,3000);
    if(!rc)rc=disconnect_core(r,reason,1);
    r->ignore_cancel=0;r->busy=0;record(r,30,rc);return rc;
}
int wcnss_radio_set_key(struct wcnss_radio *r,const struct wcnss_radio_key *key)
{
    if(!ready(r)||!r->associated)return RADIO_NOT_READY;
    if(!key||r->busy||(key->pairwise!=0&&key->pairwise!=1)||
       (key->remove!=0&&key->remove!=1)||key->index>3||
       (key->pairwise&&(key->index||memcmp(key->peer,r->station.profile.bssid,6)))||
       r->station.profile.auth!=RADIO_AUTH_RSNA_PSK)return RADIO_BAD;
    if(!key->remove) {
        int action=wcnss_security_key_prepare(&r->security,key->pairwise,key->index,key->key);
        if(action==WCNSS_SECURITY_SAME_KEY) {
            return wcnss_security_key_commit(&r->security,key->pairwise,key->index,
                key->key,key->receive_sequence)>=WCNSS_SECURITY_OK?RADIO_OK:RADIO_BAD;
        }
        if(action!=WCNSS_SECURITY_OK)return RADIO_BAD;
    } else if(!wcnss_security_key_active(&r->security,key->pairwise,key->index))return RADIO_OK;
    r->busy=1;int rc=set_deadline(r,2500);
    if(rc)goto done;
    uint8_t index=key->pairwise?r->bss.station_index:r->bss.bss_index;
    size_t bytes;
    if(key->remove)bytes=wcnss_prima_remove_ccmp(r->command,sizeof(r->command),r->profile,
                                               key->pairwise,index,key->index);
    else {
        uint8_t rsc[16]={0};memcpy(rsc,key->receive_sequence,6);
        bytes=wcnss_prima_set_ccmp(r->command,sizeof(r->command),r->profile,
                                  key->pairwise,index,key->index,key->key,rsc);
        wcnss_prima_wipe(rsc,sizeof(rsc));
    }
    struct wcnss_prima_response response;
    rc=prima(r,bytes,&response);
    if(!rc) {
        if(key->remove)wcnss_security_key_remove(&r->security,key->pairwise,key->index);
        else if(wcnss_security_key_commit(&r->security,key->pairwise,key->index,
                    key->key,key->receive_sequence)!=WCNSS_SECURITY_OK)rc=poison(r,RADIO_IO);
    }
done:
    wcnss_prima_wipe(r->command,sizeof(r->command));
    wcnss_prima_wipe(r->reply,sizeof(r->reply));
    r->busy=0;record(r,40,rc);return rc;
}
/* Count only protocol classes on the worker; no addresses or payloads. */
static void traffic(struct wcnss_radio *r,const uint8_t *p,size_t n,unsigned base)
{
    unsigned kind=0;
    if(n>=32&&p[24]==0xaa&&p[25]==0xaa) {
        unsigned type=(unsigned)p[30]*256+p[31];
        if(type==0x888e)kind=1;
        else if(type==0x806)kind=2;
        else if(type==0x86dd)kind=3;
        else if(type==0x800) {
            kind=4;
            if(n>=60&&p[32]==0x45&&p[41]==17&&p[52]==0&&p[54]==0&&
               ((p[53]==67&&p[55]==68)||(p[53]==68&&p[55]==67)))kind=5;
        }
    }
    ++r->report[base+kind];
    /* DHCP message type only, after fixed BOOTP header and magic cookie. */
    if(kind==5&&base==906&&n>=303&&le32(p+296)==0x63538263u) {
        for(size_t i=300;i<n;) {
            unsigned tag=p[i++];
            if(tag==255||i==n)break;
            if(!tag)continue;
            unsigned len=p[i++];
            if(len>n-i)break;
            if(tag==53&&len==1&&p[i]<=8){++r->report[933+p[i]];if(p[i]==2)r->report[1023]=(uint32_t)now(r);else if(p[i]==5)r->report[1021]=(uint32_t)now(r);break;}
            i+=len;
        }
    }
}
int wcnss_radio_send(struct wcnss_radio *r,const uint8_t *frame,size_t bytes,
                     uintptr_t token,int no_encrypt)
{
    if(!ready(r)||!r->associated||r->disconnect_pending)return RADIO_NOT_READY;
    if(!frame||bytes<24||bytes>2346||token==INTERNAL_TOKEN||
       (no_encrypt!=0&&no_encrypt!=1))return RADIO_BAD;
    uint16_t fc=le16(frame);
    /* Legacy STA data, ToDS only, no fragmentation, no HT/QoS/4-address. */
    if((fc&0x03ffu)!=0x0108u||(fc&0x8400u)||(le16(frame+22)&15)||
       memcmp(frame+4,r->station.profile.bssid,6)||memcmp(frame+10,r->mac,6))return RADIO_UNSUPPORTED;
    int is_eapol=eapol(frame,bytes,24);
    int protected_frame=(fc&0x4000u)!=0;
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK) {
        if(no_encrypt&&!is_eapol)return RADIO_BAD;
        if(!no_encrypt&&!wcnss_security_key_active(&r->security,1,0))return RADIO_NOT_READY;
        if(protected_frame==no_encrypt)return RADIO_BAD;
    } else {
        if(protected_frame)return RADIO_BAD;
        no_encrypt=1;
    }
    uint8_t bd[WCNSS_PRIMA_TX_BD_BYTES];
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=(uint16_t)bytes;fields.header_length=24;
    /* Even multicast Ethernet traffic is a unicast 802.11 transfer to the
     * AP in STA mode. Address3 does not select the broadcast DPU context. */
    fields.station_index=r->bss.station_index;fields.dpu_index=r->bss.dpu_index;
    fields.dpu_signature=r->bss.signature;fields.queue=8;
    fields.sequence_mode=1;fields.no_encrypt=(uint8_t)no_encrypt;
    fields.route=is_eapol?5:25;
    if(!wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields))return RADIO_BAD;
    int rc=wcnss_dma_send(&r->dma,0,bd,frame,bytes,token);
    if(!rc){traffic(r,frame,bytes,900);increment(&r->transmitted);r->last_tx_ms=now(r);}
    return rc==0?RADIO_OK:rc==1?RADIO_NO_SPACE:RADIO_IO;
}
static void dma_receive(void *context,const uint8_t *buffer,size_t bytes,
                         const struct wcnss_dxe_mpdu *ignored)
{
    struct wcnss_radio *r=context;
    struct wcnss_rx_metadata metadata;
    struct wcnss_dxe_mpdu mpdu;
    (void)ignored;
    /* The ARM common buffer can require aligned accesses. Keep variable
     * offsets and library copies in ordinary nonpaged memory. */
    if (bytes > sizeof(r->receive_snapshot)) goto drop;
    const volatile uint8_t *dma = buffer;
    for (size_t i = 0; i < bytes; ++i)
        r->receive_snapshot[i] = dma[i];
    buffer = r->receive_snapshot;
    if(wcnss_security_rx_metadata(buffer,bytes,&metadata,&mpdu))goto drop;
    if(metadata.dpu_feedback||metadata.adu_feedback)goto drop;
    size_t length=mpdu.header_size+mpdu.payload_size;
    if(length<24||length>sizeof(r->receive_frame))goto drop;
    memcpy(r->receive_frame,mpdu.header,mpdu.header_size);
    memcpy(r->receive_frame+mpdu.header_size,mpdu.payload,mpdu.payload_size);
    uint8_t *frame=r->receive_frame;
    uint16_t fc=le16(frame);
    if(metadata.scan&&metadata.rf_band!=1)goto drop;
    uint8_t channel=metadata.scan?metadata.channel:0;
    if(channel<1||channel>11) {
        /* An ordinary associated receive has no scan channel annotation. */
        channel=r->bss_created?r->station.profile.channel:0;
    }
    if((fc&0x00fcu)==0x0080u||(fc&0x00fcu)==0x0050u) {
        /* No current-dwell fallback: a delayed beacon must carry a valid
         * channel annotation or an explicit DS/HT primary channel IE. */
        if(!channel&&mpdu.payload_size>=12) {
            const uint8_t *p=mpdu.payload+12;size_t left=mpdu.payload_size-12;
            while(left>=2) {
                size_t n=p[1];if(n>left-2)goto drop;
                if(((p[0]==3&&n==1)||(p[0]==61&&n>=1))&&p[2]>=1&&p[2]<=11)channel=p[2];
                left-=n+2;p+=n+2;
            }
            if(left)goto drop;
        }
        if(!channel||channel>11||wcnss_bss_cache_insert(&r->cache,&mpdu,channel))goto drop;
        if(r->associated&&(fc&0x00fcu)==0x0080u&&channel==r->station.profile.channel&&
           !memcmp(frame+10,r->station.profile.bssid,6)&&!memcmp(frame+16,r->station.profile.bssid,6)){
            r->last_peer_ms=now(r);
            if(r->peer_beacons<3)++r->peer_beacons;
        }
        for(size_t i=0;i<r->cache.count;++i) {
            struct wcnss_bss_entry *e=&r->entries[i];
            if(!memcmp(e->info.bssid,frame+16,6)) {
                e->rssi=metadata.rssi;e->signal_valid=metadata.signal_valid;e->host_timestamp_ms=now(r);
            }
        }
        increment(&r->received);return;
    }
    if((fc&0x000cu)==0) {
        if(r->bss_created) {
            int was_associated=r->station.phase==STATION_ASSOCIATED;
            int rc=wcnss_station_receive(&r->station,frame,length,now(r));
            if((r->associated||was_associated)&&rc<0) {
                r->disconnect_pending=1;
                r->disconnect_reason=r->station.disconnect_reason?r->station.disconnect_reason:3;
            }
        }
        return;
    }
    if(!r->associated||r->disconnect_pending||(fc&0x03ffu)!=0x0208u||
       (fc&0x8400u)||(le16(frame+22)&15)||
       memcmp(frame+10,r->station.profile.bssid,6)||
       (!(frame[4]&1)&&memcmp(frame+4,r->mac,6)))goto drop;
    /* Prima binds RX to the peer's addr2 index and to the POST_ASSOC
     * configSta response signatures. configBss signatures are TX contexts;
     * using them here could admit stale frames after a firmware STA reuse. */
    if(metadata.address2_index!=r->bss.station_index||
        metadata.dpu_signature!=((frame[4]&1)?r->self.group_signature:r->self.signature)){
        ++r->report[924];goto drop;
    }
    int decrypted=0;
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK) {
        if(fc&0x4000u) {
            int verdict=wcnss_security_accept(&r->security,&metadata,frame,length);
            if(verdict!=WCNSS_SECURITY_OK){
                if(verdict<0&&verdict>=-6)
                    ++r->report[912+6*(frame[4]&1)-verdict-1];
                if(metadata.no_encrypt)++r->report[926];
                if(!metadata.packet_number)++r->report[927];
                if(fc&0x0800u)++r->report[928];
                if(metadata.multicast!=(frame[4]&1))++r->report[929];
                ++r->report[925];goto drop;
            }
            decrypted=1;
        } else if(!eapol(frame,length,24))goto drop;
    } else if(fc&0x4000u)goto drop;
    increment(&r->received);
    r->last_peer_ms=now(r);
    traffic(r,frame,length,906);
    r->ops.receive(r->ops.context,frame,length,channel,metadata.rssi,metadata.legacy_rate,decrypted);return;
drop:
    increment(&r->dropped);
}
/* Keep an idle STA present at the AP. A legacy Null Data frame carries
 * no MSDU. PM stays clear, and DXE owns its copy until completion. */
static void idle_keepalive(struct wcnss_radio *r)
{
    uint64_t tick=now(r);
    if(tick<r->last_tx_ms||tick-r->last_tx_ms<20000||r->dma.tx[0].pending||
       r->dma.tx[1].pending||r->stopping||
       (r->ops.cancelled&&r->ops.cancelled(r->ops.context)))return;
    if(r->station.profile.auth==RADIO_AUTH_RSNA_PSK&&
       !wcnss_security_key_active(&r->security,1,0))return;
    uint8_t frame[24]={0x48,1},bd[WCNSS_PRIMA_TX_BD_BYTES];
    memcpy(frame+4,r->station.profile.bssid,6);
    memcpy(frame+10,r->mac,6);
    memcpy(frame+16,r->station.profile.bssid,6);
    struct wcnss_prima_tx_bd fields={0};
    fields.mpdu_length=sizeof(frame);fields.header_length=24;
    fields.station_index=r->bss.station_index;fields.dpu_index=r->bss.dpu_index;
    fields.dpu_signature=r->bss.signature;fields.queue=8;
    fields.sequence_mode=1;fields.no_encrypt=1;fields.route=25;
    r->last_tx_ms=tick;
    if(wcnss_prima_tx_bd(bd,sizeof(bd),r->profile,&fields)&&
       !wcnss_dma_send(&r->dma,0,bd,frame,sizeof(frame),INTERNAL_TOKEN))
        r->report[255]++;
}
int wcnss_radio_poll(struct wcnss_radio *r)
{
    if(!ready(r))return RADIO_NOT_READY;
    if(r->busy)return RADIO_BAD;
    if(wcnss_dma_poll(&r->dma))return poison(r,RADIO_IO);
    if(preflight(r))return RADIO_RESET_REQUIRED;
    /* Some firmware never reports a missed beacon after AP power loss.
     * Arm only after actual associated beacons (not scan results). Neither
     * local TX completion nor traffic from a neighbour proves reachability. */
    if(r->associated&&!r->disconnect_pending&&r->peer_beacons>=3){
        uint64_t tick=now(r);
        uint32_t limit=(uint32_t)r->station.profile.beacon_interval*12u;
        if(limit<6000u)limit=6000u;
        if(tick>=r->last_peer_ms&&tick-r->last_peer_ms>=limit){
            r->disconnect_pending=1;r->disconnect_reason=4;
            ++r->report[942];
        }
    }
    if(r->disconnect_pending) {
        uint16_t reason=r->disconnect_reason;
        int was_associated=r->associated;
        r->busy=1;r->ignore_cancel=1;
        int rc=set_deadline(r,3000);
        if(!rc)rc=disconnect_core(r,reason,0);
        r->busy=0;r->ignore_cancel=0;
        if(was_associated) {
            if(!rc)wcnss_radio_flush_bss(r);
            record(r,31,rc);
            r->ops.disconnected(r->ops.context,reason);
        }
        if(rc)return rc;
    } else if(r->associated)idle_keepalive(r);
    return RADIO_OK;
}
static int stop_radio(struct wcnss_radio *r,int suspend)
{
    if(!r||!r->initialized)return RADIO_BAD;
    if(!r->consumed)return r->dma.quiescent?RADIO_OK:RADIO_IO;
    if(r->stopping&&!r->dma.owned&&r->clean_stop&&
       (suspend||(!r->control.owned&&!r->channel.owned)))return RADIO_OK;
    r->stopping=1;r->ignore_cancel=1;r->busy=1;r->clean_stop=0;
    int rc=set_deadline(r,6000),control_result=rc;
    if(!rc&&!r->poisoned) {
        control_result=disconnect_core(r,3,0);
        if(!control_result&&r->self_created) {
            struct wcnss_prima_response response;
            control_result=prima(r,wcnss_prima_delete_self(r->command,sizeof(r->command),r->profile,r->mac),&response);
            if(!control_result&&memcmp(response.self_mac,r->mac,6))control_result=poison(r,RADIO_IO);
            if(!control_result)r->self_created=0;
        }
    }
    /* Stopping DMA is independent of firmware command success. Only its
     * verified result controls whether the OS may free the common buffer.
     * WDI_ProcessStopReq waits for WDTS_POWER_STATE_DOWN/DXE acknowledgement
     * before sending HAL STOP. Do not access DXE after firmware may stop its
     * clocks, and never tell firmware to stop while DMA ownership is unknown. */
    rc=wcnss_dma_stop(&r->dma,2000)?RADIO_IO:RADIO_OK;
    r->report[943]=r->dma.stop_state;
    if(!rc&&!control_result&&!r->poisoned&&r->mac_started) {
        static const uint8_t stop[12]={2,0,0,0,12};
        memcpy(r->command,stop,sizeof(stop));
        control_result=exchange(r,sizeof(stop));
        if(!control_result&&(r->reply_bytes!=12||le32(r->reply+8)))control_result=RADIO_REJECTED;
        if(!control_result)r->mac_started=0;
    }
    /* A software radio toggle does not restart the firmware. Keep the
     * adopted SMD channels open across an acknowledged MAC STOP. */
    if(suspend&&!rc&&!control_result&&!r->poisoned&&!r->mac_started&&
       r->control.owned&&r->channel.owned){
        wcnss_bss_cache_init(&r->cache,r->entries,WCNSS_RADIO_BSS_CAPACITY);
        r->scan_mask=0;
        goto stopped;
    }
    if(r->channel.owned&&wcnss_smd_close(&r->channel))control_result=RADIO_IO;
    if(r->control.owned&&wcnss_smd_close(&r->control))control_result=RADIO_IO;
    int closed=0;
    for(unsigned i=0;i<200;++i) {
        uint32_t a=r->ops.smem.r32(r->ops.smem.ctx,r->channel.remote);
        uint32_t b=r->ops.smem.r32(r->ops.smem.ctx,r->control.remote);
        if((a==0||a==1||a==4)&&(b==0||b==1||b==4)) {closed=1;break;}
        if(r->ops.delay_ms(r->ops.context,5))break;
    }
    if(!closed)control_result=RADIO_TIMEOUT;
stopped:
    r->clean_stop=!rc&&!control_result&&!r->poisoned&&!r->mac_started;
    wcnss_security_clear(&r->security);
    wcnss_prima_wipe(r->command,sizeof(r->command));wcnss_prima_wipe(r->reply,sizeof(r->reply));
    /* Preserve unacknowledged firmware ownership. A later successful DMA
     * retry alone must not make an unacknowledged MAC STOP restartable. */
    r->associated=0;r->busy=0;
    if(control_result&&!r->last_error)r->last_error=control_result;
    if(rc&&!r->last_error)r->last_error=rc;
    if(suspend&&!r->clean_stop&&!rc)rc=RADIO_RESET_REQUIRED;
    record(r,90,rc);return rc;
}
int wcnss_radio_stop(struct wcnss_radio *r){return stop_radio(r,0);}
int wcnss_radio_suspend(struct wcnss_radio *r){return stop_radio(r,1);}
int wcnss_radio_dma_quiescent(const struct wcnss_radio *r)
{
    return r&&r->initialized&&r->dma.quiescent;
}
void wcnss_radio_emergency_stop(struct wcnss_radio *r)
{
    if(r&&r->initialized)wcnss_dma_emergency_stop(&r->dma);
}
