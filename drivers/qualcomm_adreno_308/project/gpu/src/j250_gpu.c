/* SPDX-License-Identifier: MIT
 * Original J250F fixed-compute command backend. Register/packet definitions are
 * hardware facts checked against the board kernel and Mesa XML. Compute setup
 * follows the MIT freedreno A3xx example, Copyright (c) 2012-2014 Rob Clark.
 * See ../SOURCES.md and ../LICENSE. No arbitrary user command submission.
 */
#include "j250_gpu.h"
#include "j250_gpu_shaders.h"
#if J250_ENABLE_RASTER_SMOKE
#include "j250_a3xx_raster.h"
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define MAX_COMMAND_DWORDS 384u
#define MAX_TIMEOUT_US 5000000u
#define ME_HALT 0x10000000u
#define VBIF_CLIENTS 7u
#define BUSY_MASK 0x7ffffffeu
#define ERROR_MASK 0x03210f7eu
/* Register indices are DWORDs; read/write callbacks receive byte offsets. */
enum {
    CLOCK_CTL=0x010, SP_HYST=0x012, SW_RESET=0x018, AHB_CTL0=0x020,
    AHB_CTL1=0x021, STATUS=0x030, WAIT_CLOCKS=0x033, HANG_CTL=0x050,
    INT_CLEAR=0x061, INT_MASK=0x063, INT_STATUS=0x064, PERF_CTL=0x080,
    BUSY_MASKED=0x088, RBBM_CTL=0x100, RB_BASE=0x1c0, RB_CNTL=0x1c1,
    RB_RPTR=0x1c4, RB_WPTR=0x1c5, PFP_ADDR=0x1c9, PFP_DATA=0x1ca,
    QUEUE_THRESHOLDS=0x1d5, ME_CNTL=0x1f6, ME_WADDR=0x1f8,
    ME_DATA=0x1fa, CP_DEBUG=0x1fc, PROTECT_CTRL=0x45e, PROTECT0=0x460,
    GLOBAL_SIZE=0xe22, GLOBAL_ADDR=0xe23, VFD_PERF=0xe44,
    UCHE_MODE=0xe82, UCHE_INVALID0=0xea0, UCHE_WAYS=0xea6,
    UNKNOWN_EE0=0xee0, UNKNOWN_F03=0xf03, RB_MODE=0x20c0,
    RB_RENDER=0x20c1, RB_MRT0=0x20c4, HLSQ_CONTROL0=0x2200,
    HLSQ_FS=0x2205, HLSQ_VS_RANGE=0x2206, HLSQ_FS_RANGE=0x2207,
    NDRANGE0=0x220a, CL_KERNEL=0x2214, WG_OFFSET=0x221a,
    SP_CONTROL=0x22c0, FS_CONTROL0=0x22e0, FS_OBJECT=0x22e2,
    FS_PRIVATE=0x22e4, FS_OUTPUT=0x22ec, FS_IMAGE0=0x22f4,
    FS_LENGTH=0x22ff, FS_TEX=0x2342, VBIF_READ_LIMIT=0x3034,
    VBIF_WRITE_LIMIT=0x3035, VBIF_ARB=0x3049,
    VBIF_HALT0=0x3080, VBIF_HALT1=0x3081
};
enum { P_NOP=0x10, P_RMW=0x21, P_IDLE=0x26, P_LOAD=0x30,
       P_COMPUTE=0x31, P_EVENT=0x46, P_INIT=0x48, P_PROTECTED=0x5f };

static uint32_t rd(struct j250_gpu *g, uint32_t reg)
{ return g->io.read32(g->io.context, reg * 4u); }
static void wr(struct j250_gpu *g, uint32_t reg, uint32_t value)
{ g->io.write32(g->io.context, reg * 4u, value); }
static void barrier(struct j250_gpu *g) { g->io.barrier(g->io.context); }
static uint32_t p3(uint32_t op, uint32_t n)
{ return 0xc0000000u | ((n-1u)<<16) | (op<<8); }
static uint32_t p0(uint32_t reg, uint32_t n)
{ return ((n-1u)<<16) | reg; }
static int good_time(uint32_t us) { return us && us<=MAX_TIMEOUT_US; }
static int good_ops(const struct j250_gpu_ops *o)
{ return o && o->read32 && o->write32 && o->barrier && o->now_us &&
         o->delay_us && o->platform_fault; }
static int fail(struct j250_gpu *g, int error)
{ g->direct_pipe=0; g->last_error=error; g->state=J250_GPU_FAULT; return error; }
static int has_fault(struct j250_gpu *g)
{
    g->irq_status=rd(g,INT_STATUS);
    g->platform_status=g->io.platform_fault(g->io.context);
    return (g->irq_status&ERROR_MASK)!=0 || g->platform_status!=0;
}
static int range_valid(uint32_t address, uint32_t bytes)
{ return bytes && (uint64_t)address+bytes<=UINT64_C(0x100000000); }
static int overlaps(uint32_t a, uint32_t an, uint32_t b, uint32_t bn)
{ return (uint64_t)a<(uint64_t)b+bn && (uint64_t)b<(uint64_t)a+an; }
static uint32_t le32(const unsigned char *p)
{ return (uint32_t)p[0] | ((uint32_t)p[1]<<8) |
         ((uint32_t)p[2]<<16) | ((uint32_t)p[3]<<24); }

/* SHA-256, implemented directly from the FIPS 180-4 operations. Fixed public
 * firmware digests ensure that a different same-size blob is not executed. */
static uint32_t ror(uint32_t x, unsigned n)
{ return (x>>n)|(x<<(32u-n)); }
static int firmware_hash(const void *blob, size_t bytes, const uint32_t expected[8])
{
    static const uint32_t k[64]={
        0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
        0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
        0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
        0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
        0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
        0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
        0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
        0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
    };
    uint32_t h[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,
                   0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    const unsigned char *p=(const unsigned char *)blob;
    size_t block, total=(bytes+9u+63u)&~(size_t)63u;
    for (block=0;block<total;block+=64u) {
        uint32_t w[64],v[8]; unsigned i;
        for(i=0;i<16u;i++) {
            unsigned j; uint32_t word=0;
            for(j=0;j<4u;j++) {
                size_t at=block+i*4u+j; unsigned char b=0;
                if(at<bytes) b=p[at];
                else if(at==bytes) b=0x80;
                else if(at>=total-8u)
                    b=(unsigned char)(((uint64_t)bytes*8u)>>((total-1u-at)*8u));
                word=(word<<8)|b;
            }
            w[i]=word;
        }
        for(i=16;i<64u;i++) {
            uint32_t a=w[i-15u],b=w[i-2u];
            w[i]=w[i-16u]+(ror(a,7)^ror(a,18)^(a>>3))+w[i-7u]+
                 (ror(b,17)^ror(b,19)^(b>>10));
        }
        for(i=0;i<8u;i++) v[i]=h[i];
        for(i=0;i<64u;i++) {
            uint32_t t=v[7]+(ror(v[4],6)^ror(v[4],11)^ror(v[4],25))+
                ((v[4]&v[5])^(~v[4]&v[6]))+k[i]+w[i];
            uint32_t u=(ror(v[0],2)^ror(v[0],13)^ror(v[0],22))+
                ((v[0]&v[1])^(v[0]&v[2])^(v[1]&v[2]));
            v[7]=v[6];v[6]=v[5];v[5]=v[4];v[4]=v[3]+t;
            v[3]=v[2];v[2]=v[1];v[1]=v[0];v[0]=t+u;
        }
        for(i=0;i<8u;i++) h[i]+=v[i];
    }
    { unsigned i; uint32_t difference=0;
      for(i=0;i<8u;i++) difference|=h[i]^expected[i];
      return difference==0; }
}

static int good_config(struct j250_gpu *g,const struct j250_gpu_config *c)
{
    uint32_t bases[4],sizes[4],i,j;
    static const uint32_t pm4_hash[8]={0xf78c57e8,0x79e96a2c,0x0ceeea31,0xdbd30f7f,
                                    0x1d4526f9,0xc876e804,0x81c654f0,0x8daaecd3};
    static const uint32_t pfp_hash[8]={0xb6e66400,0xd46d52dc,0x343d370b,0x94362d56,
                                    0x4a765994,0xbda47dc0,0x26961dd4,0x7a9ca7a9};
    if(!c || c->chip_id!=J250_GPU_CHIP_ID || !c->ring_cpu || !c->fence_cpu ||
       !c->shader_cpu || c->ring_dwords!=J250_GPU_RING_DWORDS ||
       c->shader_bytes<J250_GPU_SHADER_BYTES || c->private_bytes<J250_GPU_PRIVATE_BYTES ||
       (c->ring_gpu&0xfffu) || (c->fence_gpu&3u) || (c->shader_gpu&31u) ||
       (c->private_gpu&31u) || ((uintptr_t)c->ring_cpu&3u) ||
       ((uintptr_t)c->fence_cpu&3u) || ((uintptr_t)c->shader_cpu&3u) ||
       !c->region_count || c->region_count>J250_GPU_MAX_REGIONS ||
       !c->pm4_firmware || !c->pfp_firmware || c->pm4_bytes!=9220u || c->pfp_bytes!=1156u)
        return 0;
    bases[0]=c->ring_gpu; sizes[0]=c->ring_dwords*4u;
    bases[1]=c->fence_gpu&~0xfffu; sizes[1]=4096;
    bases[2]=c->shader_gpu; sizes[2]=c->shader_bytes;
    bases[3]=c->private_gpu; sizes[3]=c->private_bytes;
    for(i=0;i<4;i++) {
        if(!range_valid(bases[i],sizes[i])) return 0;
        for(j=0;j<i;j++) if(overlaps(bases[i],sizes[i],bases[j],sizes[j])) return 0;
    }
    for(i=0;i<c->region_count;i++) {
        const struct j250_gpu_region *r=&c->regions[i];
        if(!range_valid(r->gpu_address,r->bytes) || !r->access ||
           (r->access&~(J250_GPU_READ|J250_GPU_WRITE))) return 0;
        for(j=0;j<4;j++) if(overlaps(r->gpu_address,r->bytes,bases[j],sizes[j])) return 0;
        for(j=0;j<i;j++) if(overlaps(r->gpu_address,r->bytes,c->regions[j].gpu_address,
                                    c->regions[j].bytes)) return 0;
    }
#ifdef J250_WP81_RENDER
    if(g->firmware_verified){
        for(i=0;i<c->pm4_bytes;i++)
            if(g->verified_pm4[i]!=((const uint8_t *)c->pm4_firmware)[i])return 0;
        for(i=0;i<c->pfp_bytes;i++)
            if(g->verified_pfp[i]!=((const uint8_t *)c->pfp_firmware)[i])return 0;
        return 1;
    }
    for(i=0;i<c->pm4_bytes;i++)g->verified_pm4[i]=((const uint8_t *)c->pm4_firmware)[i];
    for(i=0;i<c->pfp_bytes;i++)g->verified_pfp[i]=((const uint8_t *)c->pfp_firmware)[i];
    g->firmware_verified=firmware_hash(g->verified_pm4,c->pm4_bytes,pm4_hash) &&
                         firmware_hash(g->verified_pfp,c->pfp_bytes,pfp_hash);
    return g->firmware_verified;
#else
    (void)g;
    return firmware_hash(c->pm4_firmware,c->pm4_bytes,pm4_hash) &&
           firmware_hash(c->pfp_firmware,c->pfp_bytes,pfp_hash);
#endif
}

int j250_gpu_quiesce(struct j250_gpu *g, uint32_t timeout_us)
{
    uint64_t start; uint32_t attempts,me_initial,halt_initial;
    if(!g || !good_ops(&g->io) || !good_time(timeout_us)) return J250_GPU_INVALID;
    g->dma_quiesced=0;
    me_initial=rd(g,ME_CNTL);halt_initial=rd(g,VBIF_HALT0);
    if(me_initial==UINT32_MAX || halt_initial==UINT32_MAX) return fail(g,J250_GPU_HW_FAULT);
    wr(g,ME_CNTL,me_initial|ME_HALT);
    barrier(g);
    wr(g,VBIF_HALT0,halt_initial|VBIF_CLIENTS);
    barrier(g);
    start=g->io.now_us(g->io.context);
    attempts=timeout_us/5u+64u; /* Bounds even a broken platform timer. */
    do {
        uint32_t ack=rd(g,VBIF_HALT1),me=rd(g,ME_CNTL);
        if(ack==UINT32_MAX || me==UINT32_MAX) return fail(g,J250_GPU_HW_FAULT);
        if((ack&VBIF_CLIENTS)==VBIF_CLIENTS && (me&ME_HALT)) {
            barrier(g);
            g->dma_quiesced=1; g->submitted=0; g->state=J250_GPU_QUIESCED;
            g->direct_pipe=0;
            g->inflight=0;
            g->last_error=J250_GPU_OK;
            return J250_GPU_OK;
        }
        if(g->io.now_us(g->io.context)-start>=timeout_us) break;
        g->io.delay_us(g->io.context,5);
    } while(--attempts);
    /* Never clear HALT0 on timeout: outstanding AXI requests remain unsafe. */
    return fail(g,J250_GPU_TIMEOUT);
}

struct stream { uint32_t *p; size_t n,capacity; int full; };
static void put(struct stream *s,uint32_t v)
{ if(s->n<s->capacity) s->p[s->n]=v; else s->full=1; ++s->n; }
static void reg1(struct stream *s,uint32_t reg,uint32_t value)
{ put(s,p0(reg,1));put(s,value); }
static void idle(struct stream *s) { put(s,p3(P_IDLE,1));put(s,0); }
static void protection(struct stream *s,uint32_t enabled)
{ put(s,p3(P_PROTECTED,1));put(s,enabled); }
static int permitted(const struct j250_gpu *g,uint32_t a,uint32_t n,uint32_t access)
{
    uint32_t i;
    if(!range_valid(a,n) || g->config.region_count>J250_GPU_MAX_REGIONS) return 0;
    for(i=0;i<g->config.region_count;i++) {
        const struct j250_gpu_region *r=&g->config.regions[i];
        if((r->access&access)==access && a>=r->gpu_address &&
           (uint64_t)a+n<=(uint64_t)r->gpu_address+r->bytes) return 1;
    }
    return 0;
}
static int image_span(uint32_t a,uint32_t pitch,uint32_t width,uint32_t height,
                      uint32_t bpp,uint32_t *span)
{
    uint64_t n;
    /* MUL.L uses the low16xlow16 product; constrain both multiplicands.
     * NDRANGE/global arithmetic and all transfers are also bounded here. */
    if(!width || !height || width>16383u || height>65535u || pitch>65535u ||
       (bpp!=3u && bpp!=4u) || (a&3u) || (pitch&3u) ||
       (bpp==3u && (width&3u)) || width*bpp>pitch) return 0;
    n=(uint64_t)(height-1u)*pitch+(uint64_t)width*bpp;
    if(n>UINT32_MAX || !range_valid(a,(uint32_t)n)) return 0;
    *span=(uint32_t)n;
    return 1;
}

static int build_job(const struct j250_gpu *g,const struct j250_gpu_copy *c,
                     int fill,uint32_t color,uint32_t alpha_or,uint32_t *words,size_t capacity,size_t *written,uint32_t panel)
{
    struct stream s; uint32_t source_span=0,destination_span,xgroups,local=1,local_y=1,units,i;
    const uint32_t *shader; size_t shader_words; uint32_t shader_offset;
    if(written) *written=0;
    if(!g || !c || !words || !written || !capacity ||
       !image_span(c->destination_gpu,c->destination_pitch,c->width,c->height,
                   c->destination_bpp,&destination_span) ||
       !permitted(g,c->destination_gpu,destination_span,J250_GPU_WRITE)) return J250_GPU_INVALID;
    if(!fill && (!image_span(c->source_gpu,c->source_pitch,c->width,c->height,4,&source_span) ||
       !permitted(g,c->source_gpu,source_span,J250_GPU_READ) ||
       overlaps(c->source_gpu,source_span,c->destination_gpu,destination_span))) return J250_GPU_INVALID;
    /* Each lane moves four complete pixels; bounds above remain in bytes.
     * Only use exact groups and preserve the scalar alpha-OR path. */
    /* A nonzero copy color is reserved for the private scanout entry point. */
    int dim=!fill&&!panel&&color!=0;
    int vector=!dim&&!alpha_or&&c->destination_bpp==4u&&(!(c->width&63u)||c->width==540u)&&
        !((c->destination_gpu|c->destination_pitch)&15u)&&
        (fill==1||(!fill&&!((c->source_gpu|c->source_pitch)&15u)));
    uint32_t rows=c->height;
#ifdef J250_RT_MIRROR
    if(panel){
        const uint32_t bytes=2160u*960u;
        if(!vector||fill||c->width!=540u||rows!=960u||(panel&15u)||
           !range_valid(panel,bytes)||!permitted(g,panel,bytes,J250_GPU_WRITE)||
           overlaps(panel,bytes,c->source_gpu,source_span)||
           overlaps(panel,bytes,c->destination_gpu,destination_span))return J250_GPU_INVALID;
        shader=j250_shader_mirror128;shader_words=COUNT(j250_shader_mirror128);shader_offset=3840;
        rows/=2u;
    }else
#endif
#ifdef J250_RT_PAIR_ROWS
    if(vector&&!fill&&!(rows&15u)){
        shader=j250_shader_pair128;shader_words=COUNT(j250_shader_pair128);shader_offset=3584;
        rows/=2u;
    }else
#endif
    if(vector&&fill){
        /* Four identical u32 stores per lane, preserving all alpha bits. */
        shader=j250_shader_fill128;shader_words=COUNT(j250_shader_fill128);shader_offset=2560;
    }else if(vector){
        shader=j250_shader_raw128;shader_words=COUNT(j250_shader_raw128);shader_offset=1536;
    }else if(dim){
        shader=j250_shader_dim32;shader_words=COUNT(j250_shader_dim32);shader_offset=192;
    }else if(fill==2) {
        shader=j250_shader_triangle32;shader_words=COUNT(j250_shader_triangle32);shader_offset=640;
    } else if(fill) {
        if(c->destination_bpp==3) {shader=j250_shader_fill24;shader_words=COUNT(j250_shader_fill24);shader_offset=3072;}
        else {shader=j250_shader_fill32;shader_words=COUNT(j250_shader_fill32);shader_offset=2048;}
    } else {
        if(c->destination_bpp==3) {shader=j250_shader_copy24;shader_words=COUNT(j250_shader_copy24);shader_offset=1024;}
        else {shader=j250_shader_copy32;shader_words=COUNT(j250_shader_copy32);shader_offset=0;}
    }
    units=(uint32_t)(shader_words/8u);
    xgroups=(c->destination_bpp==3||vector) ? c->width/4u:c->width;
    /* Nine groups of 15 vector lanes cover exactly 540 pixels. Stay
     * within the reference program's 16x8 workgroup envelope. Using Y lanes
     * is especially useful for packed24: 135 four-pixel groups has odd X. */
    while(local<16u && xgroups%(local*2u)==0) local*=2u;
    if(vector&&xgroups==135u)local=15u;
    while(local_y<8u && rows%(local_y*2u)==0) local_y*=2u;
#ifdef J250_RT_PAIR_ROWS
    /* Damage strips often have odd extents (e.g. 351x3). A power-of-two
     * search launches one group per pixel there. Use exact divisors so
     * no lane can reach padding or the next row. */
    for(uint32_t x=16u;x>local;--x)if(!(xgroups%x)){local=x;break;}
    for(uint32_t y=8u;y>local_y;--y)if(!(rows%y)){local_y=y;break;}
#endif
    s.p=words;s.n=0;s.capacity=capacity;s.full=0;
    protection(&s,0); /* Only this private, validated kernel stream is privileged. */
    idle(&s);
    put(&s,p0(UCHE_INVALID0,2));put(&s,0);put(&s,0x90000000);
    idle(&s);
    reg1(&s,UNKNOWN_EE0,0);reg1(&s,UNKNOWN_F03,2);idle(&s);
    /* Synchronize the CP shadow and live compute-mode bit at each boundary. */
    reg1(&s,HLSQ_CONTROL0,0x16000100);idle(&s);
    put(&s,p3(0x2d,2));put(&s,0x40200);put(&s,0x16000100);idle(&s);
    reg1(&s,RB_MODE,0x380);reg1(&s,RB_RENDER,0);
    put(&s,p0(NDRANGE0,9));
    put(&s,2u|(local<<2)|(local_y<<12)|(1u<<22));
    put(&s,xgroups);put(&s,0);put(&s,rows);put(&s,0);put(&s,1);put(&s,0);
    put(&s,0x1200c);put(&s,0xf000);
    put(&s,p0(CL_KERNEL,4));put(&s,0x3006);
    put(&s,xgroups/local);put(&s,rows/local_y);put(&s,1);
    reg1(&s,WG_OFFSET,9);
    for(i=0;i<4;i++) {
        put(&s,p0(RB_MRT0+4u*i,4));put(&s,0);put(&s,0x11);put(&s,0);put(&s,0);
        reg1(&s,FS_IMAGE0+i,0x11);
    }
    put(&s,p0(FS_PRIVATE,3));put(&s,0x10400010);put(&s,g->config.private_gpu);put(&s,0x102);
    idle(&s);put(&s,p0(FS_TEX,2));put(&s,0);put(&s,0);
    put(&s,p0(HLSQ_CONTROL0,2));put(&s,0x16000100);put(&s,0);
    reg1(&s,HLSQ_FS,7u|(units<<24));
    reg1(&s,HLSQ_VS_RANGE,0);reg1(&s,HLSQ_FS_RANGE,0);
    reg1(&s,SP_CONTROL,0x100000);reg1(&s,FS_LENGTH,units);
    put(&s,p0(FS_CONTROL0,2));put(&s,0x00801406u|(units<<24));put(&s,0x00301807);
    put(&s,p0(FS_OBJECT,2));put(&s,0);put(&s,g->config.shader_gpu+shader_offset);
    reg1(&s,FS_OUTPUT,0);
    put(&s,p3(P_LOAD,(uint32_t)shader_words+2u));put(&s,(6u<<19)|(units<<22));put(&s,0);
    for(i=0;i<shader_words;i++) put(&s,shader[i]);
    reg1(&s,VFD_PERF,0);
    put(&s,p0(UCHE_INVALID0,2));put(&s,0);put(&s,0x90000000);
    put(&s,p3(P_LOAD,10));put(&s,10u|(6u<<19)|(4u<<22));put(&s,1);
    put(&s,fill?0:c->source_gpu);put(&s,c->destination_gpu);
    put(&s,fill==1?0:c->source_pitch);put(&s,c->destination_pitch);
    put(&s,panel?panel:color);put(&s,panel?2160u:0x00ffffff);put(&s,alpha_or);put(&s,0x0000ffff);
    if(panel){reg1(&s,GLOBAL_ADDR,panel);reg1(&s,GLOBAL_SIZE,2160u*960u);}
    if(!fill) {reg1(&s,GLOBAL_ADDR,c->source_gpu);reg1(&s,GLOBAL_SIZE,source_span);}
    reg1(&s,GLOBAL_ADDR,c->destination_gpu);reg1(&s,GLOBAL_SIZE,destination_span);
    put(&s,p3(P_COMPUTE,1));put(&s,0);idle(&s);
    reg1(&s,0x2211,0);idle(&s);
    put(&s,p3(0x2d,2));put(&s,0x40200);put(&s,0x16000000);idle(&s);
    protection(&s,1);
    if(s.full) return J250_GPU_RING_FULL;
    *written=s.n;
    return J250_GPU_OK;
}

int j250_gpu_build_copy(const struct j250_gpu *g,const struct j250_gpu_copy *c,
                        uint32_t *words,size_t capacity,size_t *written)
{ return build_job(g,c,0,0,0xff000000u,words,capacity,written,0); }
int j250_gpu_build_fill(const struct j250_gpu *g,const struct j250_gpu_fill *f,
                        uint32_t *words,size_t capacity,size_t *written)
{
    struct j250_gpu_copy c;
    if(!f) {if(written)*written=0;return J250_GPU_INVALID;}
    c.source_gpu=0;c.source_pitch=0;c.destination_gpu=f->destination_gpu;
    c.destination_pitch=f->destination_pitch;c.width=f->width;c.height=f->height;
    c.destination_bpp=f->destination_bpp;
    return build_job(g,&c,1,f->color_bgrx,0xff000000u,words,capacity,written,0);
}

/* Fence-only completion. A timestamp written after the last draw of a
 * submission proves the command processor consumed everything before it, so
 * the CPU may safely rebuild vertices and ring space used by that submission
 * without waiting for the whole device to fall idle. */
static int wait_fence(struct j250_gpu *g,uint32_t fence,uint32_t timeout_us)
{
    uint64_t start=g->io.now_us(g->io.context); uint32_t attempts=timeout_us/5u+64u;
    if(!fence)return J250_GPU_OK;
    do {
        if(has_fault(g)) return fail(g,J250_GPU_HW_FAULT);
        uint32_t seen=*g->config.fence_cpu;
        if(seen&&(int32_t)(seen-fence)>=0){
            if((int32_t)(seen-g->completed_fence)>0)g->completed_fence=seen;
            return J250_GPU_OK;
        }
        if(g->io.now_us(g->io.context)-start>=timeout_us){
            if(attempts==1u)break;
            attempts=2u;
            continue;
        }
        g->io.delay_us(g->io.context,5);
    } while(--attempts);
    return fail(g,J250_GPU_TIMEOUT);
}

/* Retire the oldest in-flight submission so its ring space and vertex bank can
 * be reused. Returns without waiting when nothing is outstanding. */
static int drain_oldest(struct j250_gpu *g,uint32_t timeout_us)
{
    int result;
    if(!g->inflight)return J250_GPU_OK;
    result=wait_fence(g,g->inflight_fence[0],timeout_us);
    if(result)return result;
    for(uint32_t i=1;i<g->inflight;i++)g->inflight_fence[i-1]=g->inflight_fence[i];
    g->inflight_fence[g->inflight-1u]=0;
    --g->inflight;
    return J250_GPU_OK;
}

static int wait_complete(struct j250_gpu *g,uint32_t fence,uint32_t timeout_us)
{
    uint64_t start=g->io.now_us(g->io.context); uint32_t attempts=timeout_us/5u+64u;
#ifdef J250_WP81_TIMING
    /* Charge intervals between observations, not each poll. RPTR is command
     * consumption, not proof of shader completion. Keep all three checks. */
    struct jp_state *p=g->profile;
    unsigned parent=p&&p->depth&&p->depth<=12?p->stack[p->depth-1].id:JP_COUNT;
    unsigned base=parent==JP_WAIT_FLIP?JP_FLIP_RING:JP_TILE_RING,phase=0;
    if(parent!=JP_WAIT_FLIP&&parent!=JP_FENCE)p=NULL;
    JP_SCOPE(progress,p,base);
#endif
    do {
        uint32_t rptr;
        if(has_fault(g)) return fail(g,J250_GPU_HW_FAULT);
        rptr=rd(g,RB_RPTR);
        if(rptr>=g->config.ring_dwords) return fail(g,J250_GPU_HW_FAULT);
        barrier(g);
        g->rbbm_status=rd(g,STATUS);
        uint32_t seen=*g->config.fence_cpu;
        if(seen==fence && rptr==g->write_pointer && !(g->rbbm_status&BUSY_MASK)) {
            barrier(g);
            if(has_fault(g)) return fail(g,J250_GPU_HW_FAULT);
            g->completed_fence=fence;g->submitted=0;g->state=J250_GPU_READY;g->last_error=0;
            return J250_GPU_OK;
        }
#ifdef J250_WP81_TIMING
        unsigned observed=rptr!=g->write_pointer?0u:seen!=fence?1u:2u;
        if(p&&observed!=phase){jp_stop(p);phase=observed;jp_start(p,base+phase);}
#endif
        /* Preemption can make the register samples stale before the time
         * check. Recheck once without sleeping or resetting the deadline. */
        if(g->io.now_us(g->io.context)-start>=timeout_us){
            if(attempts==1u)break;
            attempts=2u;
            continue;
        }
        g->io.delay_us(g->io.context,5);
    } while(--attempts);
    return fail(g,J250_GPU_TIMEOUT);
}

static int kick(struct j250_gpu *g,const uint32_t *cmd,size_t count,uint32_t timeout_us)
{
    uint32_t rptr,at,i,fence; size_t needed=count+8u;
    uint32_t limit=g->direct_pipe?J250_DIRECT_SLOTS:J250_GPU_INFLIGHT;
    JP_SCOPE(ring,g->profile,JP_RING);
    if(needed>=g->config.ring_dwords-2u) return J250_GPU_RING_FULL;
    if(has_fault(g)) return fail(g,J250_GPU_HW_FAULT);
    rptr=rd(g,RB_RPTR);
    if(rptr>=g->config.ring_dwords) return fail(g,J250_GPU_HW_FAULT);
    if(g->inflight>=limit){
        int result;
        JP_RUN(g->profile,JP_FIFO_WAIT,result=drain_oldest(g,timeout_us));
        if(result)return result;
        rptr=rd(g,RB_RPTR);
        if(rptr>=g->config.ring_dwords) return fail(g,J250_GPU_HW_FAULT);
    }
    if(!g->inflight){
        if(rptr!=g->write_pointer) return fail(g,J250_GPU_HW_FAULT);
    }else{
        /* Space is only known from RPTR while older submissions are still in
         * the ring. Retire them oldest-first until this batch fits. */
        for(;;){
            size_t used=(size_t)((g->write_pointer+g->config.ring_dwords-rptr)&(g->config.ring_dwords-1u));
            /* A wrap consumes the entire NOP tail as well as the new packet.
             * Never overwrite the unread head while the GPU is behind. */
            size_t tail=g->config.ring_dwords-g->write_pointer;
            size_t space=needed+(needed+2u>tail?tail:0u);
            if(used+space<=g->config.ring_dwords-2u)break;
            if(!g->inflight)break;
            int result;
            JP_RUN(g->profile,JP_SPACE_WAIT,result=drain_oldest(g,timeout_us));
            if(result)return result;
            rptr=rd(g,RB_RPTR);
            if(rptr>=g->config.ring_dwords) return fail(g,J250_GPU_HW_FAULT);
            if(!g->inflight&&rptr!=g->write_pointer) return fail(g,J250_GPU_HW_FAULT);
        }
    }
    at=g->write_pointer;
    if((size_t)at+needed>g->config.ring_dwords-2u) {
        uint32_t tail=g->config.ring_dwords-at;
        if(tail<2u || needed>at) return J250_GPU_RING_FULL;
        g->config.ring_cpu[at]=p3(P_NOP,tail-1u);
        for(i=at+1u;i<g->config.ring_dwords;i++) g->config.ring_cpu[i]=0;
        at=0;
    }
#ifdef J250_WP81_TIMING
    if(g->profile)g->profile->ring_start=at;
#endif
    for(i=0;i<count;i++) g->config.ring_cpu[at++]=cmd[i];
    fence=g->next_fence+1u;if(!fence)fence=1;
    g->next_fence=fence;
    g->config.ring_cpu[at++]=p3(P_EVENT,1);g->config.ring_cpu[at++]=7; /* HLSQ_FLUSH */
    g->config.ring_cpu[at++]=p3(P_IDLE,1);g->config.ring_cpu[at++]=0;
    g->config.ring_cpu[at++]=p3(P_EVENT,3);g->config.ring_cpu[at++]=4; /* CACHE_FLUSH_TS, no IRQ */
    g->config.ring_cpu[at++]=g->config.fence_gpu;g->config.ring_cpu[at++]=fence;
    /* No trailing WAIT_FOR_IDLE: the timestamp event is ordered after the
     * packet, and CP_IDLE here only stopped the next queued packet from
     * starting its setup until this one fully drained. wait_complete() still
     * checks the timestamp and busy status before retiring a fence. */
    if(!g->inflight)*g->config.fence_cpu=0;
    /* Mark unsafe BEFORE the doorbell; an immediate hardware completion cannot
     * race our state transition. Zero fence also prevents stale/wrapped hits. */
    g->state=J250_GPU_BUSY;g->submitted=1;g->dma_quiesced=0;g->write_pointer=at;
    g->inflight_fence[g->inflight++]=fence;
    barrier(g);wr(g,RB_WPTR,at);barrier(g);
    return J250_GPU_OK;
}

static int retire(struct j250_gpu *g,uint32_t timeout_us)
{
    int result;
    JP_SCOPE(wait,g->profile,JP_FENCE);
    result=wait_complete(g,g->next_fence,timeout_us);
    if(!result)g->inflight=0;
    return result;
}

static int submit(struct j250_gpu *g,const uint32_t *cmd,size_t count,uint32_t timeout_us)
{
    int result=kick(g,cmd,count,timeout_us);
    return result?result:retire(g,timeout_us);
}

static void copy_program(uint32_t *to,const uint32_t *from,size_t words)
{ size_t i;for(i=0;i<words;i++)to[i]=from[i]; }

#if J250_ENABLE_RASTER_SMOKE
_Static_assert(J250_GPU_RASTER_STAGING_DWORDS>=3u*J250_A3XX_GMEM_WORDS,"three-scene tile staging capacity");

static int raster_tile_visible(const struct j250_a3xx_gmem_draw *tile)
{
    const struct j250_a3xx_draw *d=&tile->scene.draw;
    uint32_t tw=gmem_tile_w(d),th=gmem_tile_h(d);
    if(tile->second){
        for(const struct j250_a3xx_gmem_draw *p=tile;p;p=p->second)
            if(gmem_hits(p,tile->tile_x,tile->tile_y,tw,th))return 1;
        return 0;
    }
    if(!d->clip)return 1;
    return tile->tile_x<=d->right && tile->tile_y<=d->bottom &&
        tile->tile_x+tw>d->left &&
        tile->tile_y+th>d->top;
}

static uint32_t tile_wait(uint32_t remaining)
{
#ifdef J250_WP81_RENDER
    if(remaining>100000u)return 100000u;
#endif
    return remaining;
}
static void tile_position(struct j250_a3xx_gmem_draw *tile,struct j250_a3xx_gmem_draw *next,
                          uint32_t x,uint32_t y,uint32_t address)
{
    tile->tile_x=x;tile->tile_y=y;tile->auxiliary_vertex_address=address;
    tile->sole_window=NULL;
    if(next){
        uint32_t w=gmem_tile_w(&tile->scene.draw),h=gmem_tile_h(&tile->scene.draw);
        for(struct j250_a3xx_gmem_draw *p=tile;p;p=p->second){
            if(!gmem_hits(p,x,y,w,h))continue;
            if(tile->sole_window){tile->sole_window=NULL;break;}
            tile->sole_window=p;
        }
    }
    for(;next;next=next->second){
        next->tile_x=x;next->tile_y=y;next->auxiliary_vertex_address=address;
        next->restore_vs_address=tile->restore_vs_address;next->restore_fs_address=tile->restore_fs_address;
        next->resolve_vs_address=tile->resolve_vs_address;next->resolve_fs_address=tile->resolve_fs_address;
    }
}
static int raster_gmem_submit(struct j250_gpu *g,const struct j250_a3xx_textured_draw *scene,
                              uint32_t textured,uint32_t timeout_us,struct j250_a3xx_gmem_draw *next)
{
    struct j250_a3xx_gmem_draw *tile=&g->raster_tile;
    const uint32_t *program;
    size_t bytes,count;
    uint64_t start,elapsed;
    uint32_t x,y;
    uint32_t tw=gmem_tile_w(&scene->draw),th=gmem_tile_h(&scene->draw);
    uint32_t remaining=0,queued=0;
    size_t staged=0;
    const uint32_t aux=g->config.shader_gpu+0x1600u;
    _Static_assert(0x1600u+2u*J250_GPU_TILE_BATCH*J250_A3XX_GMEM_VERTEX_WORDS*4u<=8192u,"auxiliary storage");
    _Static_assert(J250_GPU_RASTER_STAGING_DWORDS+12u<J250_GPU_RING_DWORDS/2u,"ring wrap space");
    int result;
    if(scene!=&tile->scene)tile->scene=*scene;
    tile->textured=textured;
    const uint32_t x0=gmem_origin(&scene->draw,scene->draw.left);
    const uint32_t y0=gmem_origin(&scene->draw,scene->draw.top);
    tile->second=next;
    tile->same_submission=0;
    tile->restore_vs_address=g->config.shader_gpu+0x1200u;
    tile->restore_fs_address=g->config.shader_gpu+0x1300u;
    tile->resolve_vs_address=g->config.shader_gpu+0x1400u;
    tile->resolve_fs_address=g->config.shader_gpu+0x1500u;
    tile_position(tile,next,x0,y0,aux);
    /* Size for both scenes even if only one covers the first tile.
     * Later tiles can omit scenes, never add commands to this bound. */
    tile->measure_all=1;
    JP_RUN(g->profile,JP_PREFLIGHT,result=j250_a3xx_measure_gmem_draw(tile,&count));
    tile->measure_all=0;
    if(result!=J250_A3XX_RASTER_OK)return J250_GPU_INVALID;
    uint32_t batch=J250_GPU_TILE_BATCH;
    while(batch>1u&&batch*(count+10u)>J250_GPU_RASTER_STAGING_DWORDS+10u)--batch;
    if(count>J250_GPU_RASTER_STAGING_DWORDS)return J250_GPU_RING_FULL;
    for(y=y0;y<scene->draw.height;y+=th)
    for(x=x0;x<scene->draw.width;x+=tw){
        tile->tile_x=x;tile->tile_y=y;
        if(!raster_tile_visible(tile))continue;
        tile_position(tile,next,x,y,aux+(remaining%(2u*batch))*J250_A3XX_GMEM_VERTEX_WORDS*4u);
        ++remaining;
        if(remaining>1u&&remaining<=2u*batch)
            JP_RUN(g->profile,JP_PREFLIGHT,result=j250_a3xx_measure_gmem_draw(tile,&count));
        if(result!=J250_A3XX_RASTER_OK)return J250_GPU_INVALID;
        if(count+10u>=g->config.ring_dwords-2u)return J250_GPU_RING_FULL;
    }
    if(!remaining)return J250_GPU_OK;
    if(!g->fixed_programs){
    JP_SCOPE(programTime,g->profile,JP_PROGRAM);
    program=j250_a3xx_textured_vertex_program(&bytes);
    copy_program(g->config.shader_cpu+0x1200u/4u,program,bytes/4u);
    program=j250_a3xx_textured_fragment_program(&bytes);
    copy_program(g->config.shader_cpu+0x1300u/4u,program,bytes/4u);
    program=j250_a3xx_vertex_program(&bytes);
    copy_program(g->config.shader_cpu+0x1400u/4u,program,bytes/4u);
    program=j250_a3xx_fragment_program(&bytes);
    copy_program(g->config.shader_cpu+0x1500u/4u,program,bytes/4u);
    g->fixed_programs=1;
    }
    start=g->io.now_us(g->io.context);
    uint32_t bank=0;
    uint64_t deadline=0;
#ifdef J250_WP81_TIMING
    static const uint32_t ctr[]={0x92,0x94,0xea,0xec};
    uint32_t before[4]={0};
#endif
#if defined(J250_WP81_RENDER) && !defined(J250_TEST_CONTIGUOUS_TILES)
    /* A308 stalls at the second scene draw without a clean CP state. */
    unsigned completed_tiles=0;
#endif
    for(y=y0;y<scene->draw.height;y+=th)
    for(x=x0;x<scene->draw.width;x+=tw){
        tile->tile_x=x;tile->tile_y=y;
        if(!raster_tile_visible(tile))continue;
#if defined(J250_WP81_RENDER) && !defined(J250_TEST_CONTIGUOUS_TILES)
        if(completed_tiles++){
            elapsed=g->io.now_us(g->io.context)-start;
            if(elapsed>=timeout_us)return fail(g,J250_GPU_TIMEOUT);
#ifdef J250_WD_TRACE
            g->tile_start_us=(1u<<17)|(uint32_t)(elapsed/16u);
#endif
            result=j250_gpu_quiesce(g,tile_wait(timeout_us-(uint32_t)elapsed));
            if(result)return result;
            elapsed=g->io.now_us(g->io.context)-start;
            if(elapsed>=timeout_us)return fail(g,J250_GPU_TIMEOUT);
#ifdef J250_WD_TRACE
            g->tile_start_us=(2u<<17)|(uint32_t)(elapsed/16u);
#endif
            result=j250_gpu_restart(g,tile_wait(timeout_us-(uint32_t)elapsed));
            if(result)return result;
            wr(g,CLOCK_CTL,0);
        }
#endif
        /* A reused corner bank may still be fetched by the submission two
         * batches back. Retire that one submission, not the device. */
        if(!queued&&g->inflight>=J250_GPU_INFLIGHT){
            elapsed=g->io.now_us(g->io.context)-start;
            if(elapsed>=timeout_us)return fail(g,J250_GPU_TIMEOUT);
            result=drain_oldest(g,tile_wait(timeout_us-(uint32_t)elapsed));
            if(result)return result;
        }
        /* Separate immutable corner buffers until the entire batch retires. */
        uint32_t slot=(bank+queued)*J250_A3XX_GMEM_VERTEX_WORDS;
#ifdef J250_TEST_CONTIGUOUS_TILES
        /* Slots are immutable until the whole batch retires. The next
         * submission must invalidate again before fetching reused slots. */
        tile->same_submission=queued!=0;
#endif
        tile_position(tile,next,x,y,aux+slot*4u);
        JP_RUN(g->profile,JP_VERTICES,result=j250_a3xx_build_gmem_vertices(tile,g->config.shader_cpu+0x1600u/4u+slot,
                                           J250_A3XX_GMEM_VERTEX_WORDS,&count));
        if(result!=J250_A3XX_RASTER_OK)return fail(g,J250_GPU_INVALID);
        JP_RUN(g->profile,JP_GMEM,result=j250_a3xx_build_gmem_draw(tile,g->raster_staging+staged,
                                        J250_GPU_RASTER_STAGING_DWORDS-staged,&count));
        if(result!=J250_A3XX_RASTER_OK)return fail(g,J250_GPU_INVALID);
        staged+=count;
        --remaining;
        if(++queued<batch && remaining){
            /* Match the standalone tile's timestamped cache drain. Zero is
             * never a completion fence; only submit publishes the batch. */
            uint32_t *p=g->raster_staging+staged;
            p[0]=p3(P_EVENT,1);p[1]=7;
            p[2]=p3(P_IDLE,1);p[3]=0;
            p[4]=p3(P_EVENT,3);p[5]=4;
            p[6]=g->config.fence_gpu;p[7]=0;
            p[8]=p3(P_IDLE,1);p[9]=0;
            staged+=10;
            continue;
        }
        /* CPU staging overlaps GPU execution. Only the corner-bank reuse wait
         * above and the final retire rendezvous with the command processor. */
        for(;;){
            elapsed=g->io.now_us(g->io.context)-start;
#if defined(J250_TEST_CONTIGUOUS_TILES) && defined(J250_WP81_TIMING)
            if(g->profile)for(unsigned i=0;i<4;i++)
                g->profile->tile_cycles[i]+=rd(g,ctr[i])-before[i];
#endif
            if(elapsed>=timeout_us)return fail(g,J250_GPU_TIMEOUT);
            if(!staged)break;
            barrier(g);
#ifdef J250_WD_TRACE
            g->tile_start_us=(3u<<17)|(uint32_t)(elapsed/16u);
#endif
#ifdef J250_WP81_TIMING
            for(unsigned i=0;i<4;i++)before[i]=rd(g,ctr[i]);
#endif
            deadline=elapsed+tile_wait(timeout_us-(uint32_t)elapsed);
#ifdef J250_TEST_CONTIGUOUS_TILES
            result=kick(g,g->raster_staging,staged,deadline-elapsed);
#else
            /* A single-bank build must finish before reusing its vertices
             * or resetting the command processor for the next tile. */
            result=submit(g,g->raster_staging,staged,deadline-elapsed);
#endif
            if(result)return result;
            queued=0;staged=0;
#ifdef J250_TEST_CONTIGUOUS_TILES
            bank^=batch;
            if(remaining)break;
#endif
        }
    }
    /* Results are visible to the CPU only after the final submission retires;
     * earlier batches overlapped the CPU build of their successors. */
    if(g->inflight){
        elapsed=g->io.now_us(g->io.context)-start;
        if(elapsed>=timeout_us)return fail(g,J250_GPU_TIMEOUT);
        result=retire(g,tile_wait(timeout_us-(uint32_t)elapsed));
        if(result)return result;
    }
    return J250_GPU_OK;
}

static int raster_submit(struct j250_gpu *g,const struct j250_gpu_raster *r,
                              const struct j250_gpu_texture *tex,uint32_t timeout_us)
{
    struct j250_a3xx_textured_draw full={0};
    struct j250_a3xx_draw *d=&full.draw;
    uint32_t target_bytes,vertex_bytes;
    const uint32_t *vs,*fs;size_t vs_bytes,fs_bytes,count;int result;
    uint64_t size;
    if(!g || !r || !good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY || g->submitted || g->dma_quiesced)return J250_GPU_NOT_READY;
    if(g->config.shader_bytes<8192u || g->config.private_bytes<16384u ||
       (g->config.private_gpu&4095u))return J250_GPU_UNSUPPORTED;
    size=(uint64_t)r->height*r->destination_pitch;
    if(!size || size>0xffffffffu)return J250_GPU_INVALID;
    target_bytes=(uint32_t)size;
    size=(uint64_t)r->vertex_count*(tex?48u:32u);
    if(!size || size>0xffffffffu)return J250_GPU_INVALID;
    vertex_bytes=(uint32_t)size;
    if(!permitted(g,r->destination_gpu,target_bytes,r->blend?J250_GPU_READ|J250_GPU_WRITE:J250_GPU_WRITE) ||
       !permitted(g,r->vertices_gpu,vertex_bytes,J250_GPU_READ))return J250_GPU_INVALID;
    if(tex){
        if(!permitted(g,tex->address,tex->bytes,J250_GPU_READ)||tex->sampler>63u)return J250_GPU_INVALID;
        vs=j250_a3xx_textured_vertex_program(&vs_bytes);fs=j250_a3xx_textured_fragment_program(&fs_bytes);
        full.texture_address=tex->address;full.texture_bytes=tex->bytes;
        full.texture_layout=tex->color_layout;full.texture_width=tex->width;full.texture_height=tex->height;full.texture_pitch=tex->pitch;
        full.min_filter=tex->sampler&1;full.mag_filter=(tex->sampler>>1)&1;
        full.address_u=(tex->sampler>>2)&3;full.address_v=tex->sampler>>4;
    }else{
        vs=j250_a3xx_vertex_program(&vs_bytes);fs=j250_a3xx_fragment_program(&fs_bytes);
    }
    if(vs_bytes>256u || fs_bytes>256u)return J250_GPU_UNSUPPORTED;
    d->chip_id=g->config.chip_id;
    d->target_address=r->destination_gpu;d->target_bytes=target_bytes;
    d->color_layout=r->color_layout;d->width=r->width;d->height=r->height;d->pitch=r->destination_pitch;
    d->vertex_address=r->vertices_gpu;d->vertex_bytes=vertex_bytes;d->vertex_count=r->vertex_count;
    d->vs_address=g->config.shader_gpu+0x1000u;d->vs_bytes=(uint32_t)vs_bytes;
    d->fs_address=g->config.shader_gpu+0x1100u;d->fs_bytes=(uint32_t)fs_bytes;
    d->vs_private_address=g->config.private_gpu;
    d->fs_private_address=g->config.private_gpu+8192u;d->private_bytes=8192u;
    d->regions[0].address=r->destination_gpu;d->regions[0].bytes=target_bytes;
    d->cull=r->cull;d->clip=r->clip;d->left=r->left;d->right=r->right;
    d->top=r->top;d->bottom=r->bottom;
    d->blend=r->blend;d->regions[0].access=r->blend?3u:J250_A3XX_RASTER_WRITE;
    d->regions[1].address=r->vertices_gpu;d->regions[1].bytes=vertex_bytes;
    d->regions[1].access=J250_A3XX_RASTER_READ;
    d->regions[2].address=g->config.shader_gpu;d->regions[2].bytes=g->config.shader_bytes;
    d->regions[2].access=J250_A3XX_RASTER_READ;
    d->regions[3].address=g->config.private_gpu;d->regions[3].bytes=g->config.private_bytes;
    d->regions[3].access=J250_A3XX_RASTER_READ|J250_A3XX_RASTER_WRITE;
    d->region_count=4;
    if(tex){
        d->regions[4].address=tex->address;d->regions[4].bytes=tex->bytes;
        d->regions[4].access=J250_A3XX_RASTER_READ;d->region_count=5;
    }
#ifndef J250_RT_STREAM
    if(!r->blend)
#endif
    {
        if(tex)result=j250_a3xx_build_textured_draw(&full,g->raster_staging,
                                                  J250_GPU_RASTER_STAGING_DWORDS,&count);
        else result=j250_a3xx_build_draw(d,g->raster_staging,
                                         J250_GPU_RASTER_STAGING_DWORDS,&count);
        if(result!=J250_A3XX_RASTER_OK)return J250_GPU_INVALID;
    }    /* Only the generated internal programs enter shader storage. The caller
     * supplies vertex data, never shader words or command packets. */
    copy_program(g->config.shader_cpu+0x1000u/4u,vs,vs_bytes/4u);
    copy_program(g->config.shader_cpu+0x1100u/4u,fs,fs_bytes/4u);
    barrier(g);
#ifndef J250_RT_STREAM
    if(r->blend)return raster_gmem_submit(g,&full,tex!=NULL,timeout_us,NULL);
#endif
    return submit(g,g->raster_staging,count,timeout_us);
}
int j250_gpu_raster_triangle(struct j250_gpu *g,const struct j250_gpu_raster *r,uint32_t us)
{ return raster_submit(g,r,0,us); }
int j250_gpu_raster_texture(struct j250_gpu *g,const struct j250_gpu_raster *r,
                            const struct j250_gpu_texture *tex,uint32_t us)
{ return tex?raster_submit(g,r,tex,us):J250_GPU_INVALID; }

static int prepare_scene(struct j250_gpu *g,struct j250_a3xx_textured_draw *local)
{
    struct j250_a3xx_draw *d;
    uint32_t i;
    d=&local->draw;
    if(!d->custom_shaders || !d->region_count || d->region_count>J250_A3XX_RASTER_MAX_REGIONS)
        return J250_GPU_INVALID;
    d->chip_id=g->config.chip_id;
    d->vs_private_address=g->config.private_gpu;
    d->fs_private_address=g->config.private_gpu+8192u;
    d->private_bytes=8192u;
    /* Add kernel private scratch region and verify every caller region is
     * authorized within the active context's SMMU/aperture mappings. */
    for(i=0;i<d->region_count;i++){
        uint32_t acc=d->regions[i].access;
        if(!permitted(g,d->regions[i].address,d->regions[i].bytes,acc))return J250_GPU_INVALID;
    }
    if(d->region_count>=J250_A3XX_RASTER_MAX_REGIONS)return J250_GPU_INVALID;
    d->regions[d->region_count].address=g->config.private_gpu;
    d->regions[d->region_count].bytes=g->config.private_bytes;
    d->regions[d->region_count].access=J250_A3XX_RASTER_READ|J250_A3XX_RASTER_WRITE;
    ++d->region_count;
    if(d->blend){
        if(d->region_count>=J250_A3XX_RASTER_MAX_REGIONS)return J250_GPU_INVALID;
        d->regions[d->region_count++]=(struct j250_a3xx_raster_region){
            g->config.shader_gpu,g->config.shader_bytes,J250_A3XX_RASTER_READ};
    }
    return J250_GPU_OK;
}
static int save_window(struct j250_a3xx_gmem_draw *tile)
{
    const struct j250_a3xx_draw *d=&tile->scene.draw;
    tile->window_left=d->clip?d->left:0;
    tile->window_top=d->clip?d->top:0;
    tile->window_right=d->clip?d->right:d->width-1;
    tile->window_bottom=d->clip?d->bottom:d->height-1;
    return d->clip<=1&&tile->window_left<=tile->window_right&&tile->window_top<=tile->window_bottom&&
           tile->window_right<d->width&&tile->window_bottom<d->height;
}
#if defined(J250_TEST_DIRECT_BLEND) && defined(J250_WP81_RENDER)
/* One validated scene rendered straight to memory: a single submission for
 * the whole surface, no GMEM tile passes and no drain between tiles. */
static int direct_pipelined(struct j250_gpu *g,const uint32_t *cmd,size_t count,uint32_t timeout_us)
{
#ifdef J250_TEST_DIRECT_PIPE
    if(g->direct_pipe)return kick(g,cmd,count,timeout_us);
#endif
    return submit(g,cmd,count,timeout_us);
}
#ifdef J250_TEST_DIRECT_PIPE
void j250_gpu_pipeline_begin(struct j250_gpu *g)
{
    if(g&&g->state==J250_GPU_READY&&!g->submitted&&!g->inflight&&!g->dma_quiesced)
        g->direct_pipe=1;
}
int j250_gpu_pipeline_end(struct j250_gpu *g,uint32_t timeout_us)
{
    int result;
    if(!g)return J250_GPU_INVALID;
    if(!g->direct_pipe)return J250_GPU_OK;
    g->direct_pipe=0;
    if(!g->inflight)return J250_GPU_OK;
    JP_SCOPE(direct,g->profile,JP_DIRECT);
    result=retire(g,timeout_us);
    return result;
}
#endif
static int direct_scene(struct j250_gpu *g,struct j250_a3xx_textured_draw *scene,
                        int textured,uint32_t timeout_us)
{
    size_t count=0;int result;
    JP_SCOPE(direct,g->profile,JP_DIRECT);
    if(textured)result=j250_a3xx_build_textured_draw(scene,g->raster_staging,
                                                     J250_GPU_RASTER_STAGING_DWORDS,&count);
    else result=j250_a3xx_build_draw(&scene->draw,g->raster_staging,
                                     J250_GPU_RASTER_STAGING_DWORDS,&count);
    if(result!=J250_A3XX_RASTER_OK)return J250_GPU_INVALID;
    barrier(g);
    return direct_pipelined(g,g->raster_staging,count,timeout_us);
}
#endif
int j250_gpu_custom_pair(struct j250_gpu *g,const struct j250_a3xx_textured_draw *full,
                         int textured,struct j250_a3xx_gmem_draw *next,uint32_t timeout_us)
{
    size_t count=0;
    int result, piped=0;
    if(!g || !full || !good_time(timeout_us))return J250_GPU_INVALID;
#ifdef J250_TEST_DIRECT_PIPE
    piped=g->direct_pipe&&g->inflight&&g->state==J250_GPU_BUSY&&!g->dma_quiesced;
#endif
    if((g->state!=J250_GPU_READY || g->submitted) && !piped)return J250_GPU_NOT_READY;
    if(g->config.shader_bytes<8192u || g->config.private_bytes<16384u ||
       (g->config.private_gpu&4095u))return J250_GPU_UNSUPPORTED;
    struct j250_a3xx_textured_draw *local=&g->raster_tile.scene;
    *local=*full;
    struct j250_a3xx_draw *d=&local->draw;
    if(prepare_scene(g,local)!=J250_GPU_OK)return J250_GPU_INVALID;
    if(next){
        struct j250_a3xx_gmem_draw *a=&g->raster_tile;
#ifndef J250_TEST_DIRECT_BLEND
        if(!d->blend||(next->second&&next->second->second))return J250_GPU_INVALID;
#endif
        if(!save_window(a))return J250_GPU_INVALID;
        d->clip=1;d->left=a->window_left;d->right=a->window_right;
        d->top=a->window_top;d->bottom=a->window_bottom;
        for(struct j250_a3xx_gmem_draw *p=next;p;p=p->second){
#ifdef J250_TEST_DIRECT_BLEND
            if(p==a||prepare_scene(g,&p->scene)!=J250_GPU_OK||!save_window(p))
#else
            if(p==a||!p->scene.draw.blend||prepare_scene(g,&p->scene)!=J250_GPU_OK||!save_window(p))
#endif
                return J250_GPU_INVALID;
            if(p->window_left<d->left)d->left=p->window_left;
            if(p->window_top<d->top)d->top=p->window_top;
            if(p->window_right>d->right)d->right=p->window_right;
            if(p->window_bottom>d->bottom)d->bottom=p->window_bottom;
        }
        for(struct j250_a3xx_gmem_draw *p=next;p;p=p->second){
            struct j250_a3xx_draw *b=&p->scene.draw;
            b->clip=1;b->left=d->left;b->top=d->top;b->right=d->right;b->bottom=d->bottom;
        }
    }
#ifdef J250_TEST_DIRECT_BLEND
    /* Scenes that shared one GMEM pass now render as ordered direct draws on
     * the same target: each covers the whole surface in a single submission
     * instead of one pipeline drain per 192x160 tile. Each scene keeps its
     * own saved window (the union was only needed to share the tile grid). */
    if(next){
        struct j250_a3xx_gmem_draw *p;
        struct j250_a3xx_draw *sd;
        sd=&g->raster_tile.scene.draw;
        sd->clip=1;sd->left=g->raster_tile.window_left;sd->top=g->raster_tile.window_top;
        sd->right=g->raster_tile.window_right;sd->bottom=g->raster_tile.window_bottom;
        result=direct_scene(g,&g->raster_tile.scene,textured,timeout_us);
        if(result)return result;
        for(p=next;p;p=p->second){
            sd=&p->scene.draw;
            sd->clip=1;sd->left=p->window_left;sd->top=p->window_top;
            sd->right=p->window_right;sd->bottom=p->window_bottom;
            result=direct_scene(g,&p->scene,p->textured,timeout_us);
            if(result)return result;
        }
        return J250_GPU_OK;
    }
    if(!d->blend || !next){
#else
    if(!d->blend){
#endif
        JP_SCOPE(direct,g->profile,JP_DIRECT);
        if(textured)result=j250_a3xx_build_textured_draw(local,g->raster_staging,
                                                         J250_GPU_RASTER_STAGING_DWORDS,&count);
        else result=j250_a3xx_build_draw(d,g->raster_staging,
                                         J250_GPU_RASTER_STAGING_DWORDS,&count);
        if(result!=J250_A3XX_RASTER_OK)return J250_GPU_INVALID;
        barrier(g);
#ifdef J250_TEST_DIRECT_BLEND
        return direct_pipelined(g,g->raster_staging,count,timeout_us);
#else
        return submit(g,g->raster_staging,count,timeout_us);
#endif
    }
    return raster_gmem_submit(g,local,textured,timeout_us,next);
}
int j250_gpu_custom_draw(struct j250_gpu *g,const struct j250_a3xx_textured_draw *full,
                         int textured,uint32_t timeout_us)
{ return j250_gpu_custom_pair(g,full,textured,NULL,timeout_us); }

#endif

int j250_gpu_start(struct j250_gpu *g,const struct j250_gpu_ops *ops,
                   const struct j250_gpu_config *config,uint32_t timeout_us)
{
    uint32_t i,init[18]; int result;
    /* Hardware tables below are values, not a copied Linux initialization
     * function. The lifecycle, restricted resources, validation and polling
     * implementation are independent of Linux/KGSL. */
    static const uint32_t controls[][2]={
        {VBIF_ARB,3},{VBIF_READ_LIMIT,0x10},{VBIF_WRITE_LIMIT,0x10},
        {BUSY_MASKED,0xffffffff},{SP_HYST,0x10},{WAIT_CLOCKS,0x10},
#ifdef J250_WP81_TIMING
        {0x86,0},{0x87,22},
#endif
        {AHB_CTL0,1},{AHB_CTL1,0xa6ffffff},{RBBM_CTL,0x30000},
        {HANG_CTL,0x10fff},{UCHE_MODE,1},{UCHE_WAYS,7},
        {CLOCK_CTL,0xaaa9aaaa},{PERF_CTL,1},{CP_DEBUG,0x0a000000},
        {QUEUE_THRESHOLDS,0x000e0602}
    };
    static const uint32_t protected_ranges[]={0x63000040,0x62000080,0x600000cc,
        0x60000108,0x64000140,0x66000400,0x65000700,0x610007d8,0x620007e0,
        0x61001178,0x64001180,0x60003300,0x6b00c000,
        /* GPU register alias from qcom,protect=<0xa000 0x1000>, not the
         * CPU SMMU context-bank offset0x8000: log2(0x1000/4)=10. */
        0x6a00a000};
    static const uint32_t init_payload[17]={0x3f7,0,0,0,0x80,0x100,0x180,
        0x6600,0x150,0x14e,0x154,1,0,0,0x20000000,0,0};
    if(!g || !good_ops(ops) || !good_time(timeout_us) || !good_config(g,config)) return J250_GPU_INVALID;
    if(g->state!=J250_GPU_OFF && g->state!=J250_GPU_QUIESCED) return J250_GPU_NOT_READY;
    g->io=*ops;g->config=*config;
    JP_SCOPE(upload,g->profile,JP_UPLOAD);
    result=j250_gpu_quiesce(g,timeout_us);if(result)return result;
    /* The GPU may be left in any firmware/bootloader state. Reset it only
     * after the old bus masters drained, and re-prove the halt afterwards. */
    g->dma_quiesced=0;g->submitted=1;
    wr(g,SW_RESET,1);(void)rd(g,SW_RESET);wr(g,SW_RESET,0);barrier(g);
    result=j250_gpu_quiesce(g,timeout_us);if(result)return result;
    wr(g,INT_MASK,0);wr(g,INT_CLEAR,0xffffffff);
    for(i=0;i<COUNT(controls);i++)wr(g,controls[i][0],controls[i][1]);
    wr(g,PROTECT_CTRL,7);
    for(i=0;i<COUNT(protected_ranges);i++)wr(g,PROTECT0+i,protected_ranges[i]);
    wr(g,ME_WADDR,0);
    for(i=4;i<g->config.pm4_bytes;i+=4)
        wr(g,ME_DATA,le32((const unsigned char *)g->config.pm4_firmware+i));
    barrier(g);
    wr(g,PFP_ADDR,0);
    for(i=4;i<g->config.pfp_bytes;i+=4)
        wr(g,PFP_DATA,le32((const unsigned char *)g->config.pfp_firmware+i));
    barrier(g);
    for(i=0;i<g->config.ring_dwords;i++)g->config.ring_cpu[i]=0;
    g->fixed_programs=0;
    for(i=0;i<J250_GPU_SHADER_BYTES/4u;i++)g->config.shader_cpu[i]=0;
    copy_program(g->config.shader_cpu,j250_shader_copy32,COUNT(j250_shader_copy32));
    _Static_assert(sizeof(j250_shader_copy32)<=192 && 192+sizeof(j250_shader_dim32)<=640 &&
                   640+sizeof(j250_shader_triangle32)<=1024,"scanout shader layout");
    copy_program(g->config.shader_cpu+48,j250_shader_dim32,COUNT(j250_shader_dim32));
    copy_program(g->config.shader_cpu+160,j250_shader_triangle32,COUNT(j250_shader_triangle32));
    copy_program(g->config.shader_cpu+256,j250_shader_copy24,COUNT(j250_shader_copy24));
    copy_program(g->config.shader_cpu+384,j250_shader_raw128,COUNT(j250_shader_raw128));
    copy_program(g->config.shader_cpu+512,j250_shader_fill32,COUNT(j250_shader_fill32));
    copy_program(g->config.shader_cpu+640,j250_shader_fill128,COUNT(j250_shader_fill128));
    copy_program(g->config.shader_cpu+768,j250_shader_fill24,COUNT(j250_shader_fill24));
#ifdef J250_RT_PAIR_ROWS
    _Static_assert(3584+sizeof(j250_shader_pair128)<=3840,"paired copy shader");
    copy_program(g->config.shader_cpu+896,j250_shader_pair128,COUNT(j250_shader_pair128));
#ifdef J250_RT_MIRROR
    _Static_assert(3840+sizeof(j250_shader_mirror128)<=J250_GPU_SHADER_BYTES,"mirror shader");
    copy_program(g->config.shader_cpu+960,j250_shader_mirror128,COUNT(j250_shader_mirror128));
#endif
#endif
    *g->config.fence_cpu=0;g->write_pointer=0;g->next_fence=0;g->completed_fence=0;
    g->direct_pipe=0;
    g->inflight=0;
    wr(g,RB_CNTL,0x0800000c);wr(g,RB_BASE,g->config.ring_gpu);wr(g,RB_WPTR,0);
    barrier(g);
    /* A lost/ignored reset must be detected while all bus masters are still
     * halted. Otherwise an inherited nonzero RPTR/WPTR could fetch from the
     * new ring before submit() gets a chance to reject the stale pointers. */
    if(rd(g,RB_RPTR)!=0 || rd(g,RB_WPTR)!=0 ||
       rd(g,RB_BASE)!=g->config.ring_gpu || rd(g,RB_CNTL)!=0x0800000c)
        return fail(g,J250_GPU_HW_FAULT);
    if(has_fault(g))return fail(g,J250_GPU_HW_FAULT);
    g->dma_quiesced=0;g->submitted=1;g->state=J250_GPU_BUSY;
    wr(g,VBIF_HALT0,rd(g,VBIF_HALT0)&~VBIF_CLIENTS);barrier(g);
    wr(g,ME_CNTL,0);barrier(g);
    init[0]=p3(P_INIT,17);for(i=0;i<17;i++)init[i+1u]=init_payload[i];
    return submit(g,init,COUNT(init),timeout_us);
}

int j250_gpu_copy(struct j250_gpu *g,const struct j250_gpu_copy *c,uint32_t timeout_us)
{
    uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g || !good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY || g->submitted || g->dma_quiesced)return J250_GPU_NOT_READY;
    result=j250_gpu_build_copy(g,c,words,COUNT(words),&n);if(result)return result;
    return submit(g,words,n,timeout_us);
}
int j250_gpu_fill(struct j250_gpu *g,const struct j250_gpu_fill *f,uint32_t timeout_us)
{
    uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g || !good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY || g->submitted || g->dma_quiesced)return J250_GPU_NOT_READY;
    result=j250_gpu_build_fill(g,f,words,COUNT(words),&n);if(result)return result;
    return submit(g,words,n,timeout_us);
}
int j250_gpu_triangle(struct j250_gpu *g,const struct j250_gpu_fill *f,uint32_t edge,uint32_t timeout_us)
{
    struct j250_gpu_copy c={0};uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g || !f || !good_time(timeout_us) || f->destination_bpp!=4u ||
       edge>65535u || edge>f->width+f->height)return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY || g->submitted || g->dma_quiesced)return J250_GPU_NOT_READY;
    c.destination_gpu=f->destination_gpu;c.destination_pitch=f->destination_pitch;
    c.width=f->width;c.height=f->height;c.destination_bpp=4;
    c.source_pitch=edge; /* c5.z is free for a draw with no source surface. */
    result=build_job(g,&c,2,f->color_bgrx,0xff000000u,words,COUNT(words),&n,0);if(result)return result;
    return submit(g,words,n,timeout_us);
}
#if J250_ENABLE_RENDER_BACKEND
/* Raw resource data must retain every bit, including texture alpha. Existing
 * fixed shader c6.z is an OR mask; zero gives exact u32 copy/fill semantics.
 * No new native shader is accepted from an application. */
int j250_gpu_build_raw32(const struct j250_gpu *g,const struct j250_gpu_copy *c,
    uint32_t fill,uint32_t color,uint32_t *words,size_t capacity,size_t *written)
{
    if(!c || c->destination_bpp!=4u || fill>1u) {
        if(written)*written=0;
        return J250_GPU_INVALID;
    }
    return build_job(g,c,(int)fill,fill?color:0,0u,words,capacity,written,0);
}
int j250_gpu_dim(struct j250_gpu *g,const struct j250_gpu_copy *c,uint32_t gain,uint32_t timeout_us)
{
    uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g||!c||c->destination_bpp!=4||!gain||gain>=256||!good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY||g->submitted||g->dma_quiesced)return J250_GPU_NOT_READY;
    result=build_job(g,c,0,gain,0,words,COUNT(words),&n,0);
    if(result)return result;
    return submit(g,words,n,timeout_us);
}
#ifdef J250_RT_MIRROR
int j250_gpu_mirror(struct j250_gpu *g,const struct j250_gpu_copy *c,uint32_t panel,uint32_t timeout_us)
{
    uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g||!panel||!good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY||g->submitted||g->dma_quiesced)return J250_GPU_NOT_READY;
    result=build_job(g,c,0,0,0,words,COUNT(words),&n,panel);
    if(result)return result;
    return submit(g,words,n,timeout_us);
}
#endif
int j250_gpu_transfer_raw32(struct j250_gpu *g,const struct j250_gpu_copy *c,
    uint32_t fill,uint32_t color,uint32_t timeout_us)
{
    uint32_t words[MAX_COMMAND_DWORDS];size_t n;int result;
    if(!g || !good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_READY || g->submitted || g->dma_quiesced)return J250_GPU_NOT_READY;
    result=j250_gpu_build_raw32(g,c,fill,color,words,COUNT(words),&n);
    if(result)return result;
    return submit(g,words,n,timeout_us);
}
#endif
int j250_gpu_restart(struct j250_gpu *g,uint32_t timeout_us)
{
    if(!g || !good_time(timeout_us))return J250_GPU_INVALID;
    if(g->state!=J250_GPU_QUIESCED || !g->dma_quiesced || g->submitted)
        return J250_GPU_RECOVERY_REQUIRED;
    return j250_gpu_start(g,&g->io,&g->config,timeout_us);
}
