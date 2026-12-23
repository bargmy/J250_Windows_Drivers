/* SPDX-License-Identifier: MIT
 * Submission/lifetime model, not a GPU emulator or rendering correctness test.
 * It observes real emitted packets and supplies completion/fault callbacks. */
#include "j250_gpu.h"
#include "j250_a3xx_raster.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

struct model {
    struct j250_gpu gpu;
    uint32_t ring[J250_GPU_RING_DWORDS],shader[2048];
    uint32_t regs[0x8000],fence,read_pointer;
    uint32_t submissions,draws,restores,resolves,bypass_blends;
    uint32_t fault_after,lose_fence_after,busy_after;
    uint32_t stale_busy;
    uint32_t bank_words,bank_start,snapshot[64*J250_GPU_TILE_BATCH];
    uint64_t now,tile_time;
};
static struct model m;

static uint32_t read32(void *context,uint32_t offset)
{
    struct model *p=context;uint32_t reg=offset/4u;
    assert(!(offset&3u) && reg<0x8000);
    if(reg==0x1c4){
        /* submitted remains set until final idle. A retired bank can be
         * reused as soon as its timestamp leaves the in-flight FIFO. */
        if(p->gpu.inflight&&p->bank_words)
            assert(!memcmp(p->snapshot,p->shader+p->bank_start,p->bank_words*4u));
        return p->read_pointer;
    }
    if(reg==0x030 && p->stale_busy){
        p->stale_busy=0;p->now+=10001;return 2;
    }
    if(reg==0x030 && p->busy_after && p->submissions>=p->busy_after)return 2;
    return p->regs[reg];
}
static void write32(void *context,uint32_t offset,uint32_t value)
{
    struct model *p=context;uint32_t reg=offset/4u;
    assert(!(offset&3u) && reg<0x8000);
    p->regs[reg]=value;
    if(reg!=0x1c5)return;
    ++p->submissions;p->now+=p->tile_time;
    uint32_t at=p->read_pointer,drains=0,tiles=0,invalidates=0;
    while(at!=value){
        assert(at<J250_GPU_RING_DWORDS);
        uint32_t header=p->ring[at++],type=header>>30,n=((header>>16)&0x3fff)+1u;
        assert(n<=J250_GPU_RING_DWORDS-at);
        if(type==0){
            uint32_t r=header&0x7fff;assert(r+n<=0x8000);
            for(uint32_t i=0;i<n;i++)p->regs[r+i]=p->ring[at+i];
        }else{
            assert(type==3);
            uint32_t op=header>>8&255u;
            if(op==0x3b&&n==1&&p->ring[at]==0x7fffu)++invalidates;
            if(op==0x22){
                assert(n==3);++p->draws;
                uint32_t mode=p->regs[0x20c0],control=p->regs[0x20c1];
                uint32_t blend=p->regs[0x20c4]&0x38u;
                if((mode&0x80u) && blend)++p->bypass_blends;
                if((p->ring[at+1]&63u)==8u){
                    assert((mode>>8&7u)==2u);++p->resolves;++tiles;
                }else if((p->ring[at+1]&63u)==6u && p->ring[at+2]==4u){
                    uint32_t base=p->gpu.config.shader_gpu+0x1600u;
                    if(!tiles){
                        uint32_t addr=p->regs[0x2247];
                        assert(addr>=base&&addr<=base+256u*J250_GPU_TILE_BATCH);
                        p->bank_start=(addr-p->gpu.config.shader_gpu)/4u;
                    }
                    assert(p->regs[0x2247]==p->gpu.config.shader_gpu+p->bank_start*4u+tiles*256u);
                    assert(control&0x2000u);++p->restores;
                }
            }else if(op==0x46 && n==3){
                assert(p->ring[at]==4 && p->ring[at+1]==p->gpu.config.fence_gpu);
                if(tiles){
                    assert(++drains==tiles);
                    assert(p->ring[at+2]==(at+n==value?p->gpu.next_fence:0u));
                }
                if(!p->lose_fence_after || p->submissions<p->lose_fence_after)
                    p->fence=p->ring[at+2];
            }else if(op==0x10){
                for(uint32_t i=0;i<n;i++)assert(!p->ring[at+i]);
            }
        }
        at+=n;if(at==J250_GPU_RING_DWORDS)at=0;
    }
    assert(drains==tiles);
    if(tiles)assert(invalidates==1);
    p->bank_words=tiles*64u;
    assert(p->bank_words<=64u*J250_GPU_TILE_BATCH);
    if(tiles)memcpy(p->snapshot,p->shader+p->bank_start,p->bank_words*4u);
    p->read_pointer=value;
}
static void barrier(void *context){(void)context;}
static uint64_t now_us(void *context){return ++((struct model*)context)->now;}
static void delay_us(void *context,uint32_t us){((struct model*)context)->now+=us;}
static uint32_t platform_fault(void *context)
{
    struct model *p=context;
    return p->fault_after && p->submissions>=p->fault_after;
}
static struct j250_gpu_raster reset_model(void)
{
    memset(&m,0,sizeof(m));memset(m.shader,0xa5,sizeof(m.shader));
    struct j250_gpu *g=&m.gpu;
    g->io=(struct j250_gpu_ops){&m,read32,write32,barrier,now_us,delay_us,platform_fault};
    g->state=J250_GPU_READY;g->config.chip_id=0x03000620u;
    g->config.ring_cpu=m.ring;g->config.ring_gpu=0x11000000;
    g->config.ring_dwords=J250_GPU_RING_DWORDS;
    g->config.fence_cpu=&m.fence;g->config.fence_gpu=0x11010000;
    g->config.shader_cpu=m.shader;g->config.shader_gpu=0x11020000;
    g->config.shader_bytes=sizeof(m.shader);
    g->config.private_gpu=0x11030000;g->config.private_bytes=16384;
    g->config.regions[0]=(struct j250_gpu_region){0x20000000,0x100000,3};
    g->config.regions[1]=(struct j250_gpu_region){0x12000000,4096,1};
    g->config.regions[2]=(struct j250_gpu_region){0x21000000,4096,1};
    g->config.region_count=3;
    struct j250_gpu_raster r={0};
    r.destination_gpu=0x20000000;r.width=513;r.height=259;r.destination_pitch=2176;
    r.vertices_gpu=0x12000000;r.vertex_count=3;r.blend=1;
    return r;
}
int main(void)
{
    struct j250_gpu_raster r=reset_model();
#ifdef J250_RT_PAIR_ROWS
    {
        struct j250_gpu_copy op={0};
        op.source_gpu=0x20000000;op.destination_gpu=0x20400000;
        op.source_pitch=2176;op.destination_pitch=2160;
        op.width=540;op.height=960;op.destination_bpp=4;
        m.gpu.config.regions[0].bytes=0x400000+2160*960-1;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_INVALID&&!m.submissions);
        ++m.gpu.config.regions[0].bytes;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==135&&m.regs[0x220d]==480&&m.regs[0x22e3]==m.gpu.config.shader_gpu+3584);
#ifdef J250_RT_MIRROR
        m.gpu.config.regions[2]=(struct j250_gpu_region){0x21000000,2160*960-1,2};
        assert(j250_gpu_mirror(&m.gpu,&op,0x21000000,10000)==J250_GPU_INVALID);
        assert(j250_gpu_mirror(&m.gpu,&op,op.source_gpu,10000)==J250_GPU_INVALID);
        assert(j250_gpu_mirror(&m.gpu,&op,op.destination_gpu,10000)==J250_GPU_INVALID);
        ++m.gpu.config.regions[2].bytes;
        assert(j250_gpu_mirror(&m.gpu,&op,0x21000000,10000)==J250_GPU_OK);
        assert(m.regs[0x22e3]==m.gpu.config.shader_gpu+3840&&m.regs[0x220d]==480);
        op.height=480;
        assert(j250_gpu_mirror(&m.gpu,&op,0x21000000,10000)==J250_GPU_INVALID);
#endif
        op.height=952;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220d]==952&&m.regs[0x22e3]==m.gpu.config.shader_gpu+1536);
        /* Desktop damage strips: exact groups, even with no spare bytes
         * beyond the final pixel. */
        for(unsigned h=1;h<=17;h++){
            op.width=351;op.height=h;
            m.gpu.config.regions[0].bytes=0x400000+2160*(h-1)+351*4;
            assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
            unsigned ly=(m.regs[0x220a]>>12)&1023;
            unsigned lx=(m.regs[0x220a]>>2)&1023;
            assert(lx==13&&lx*m.regs[0x2215]==351&&ly*m.regs[0x2216]==h);
            if(h==3)assert(ly==3);
            assert(ly&&ly<=8&&m.regs[0x220d]==h&&h%ly==0);
            --m.gpu.config.regions[0].bytes;
            assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_INVALID);
        }
        r=reset_model();
    }
#endif
    {
        struct j250_gpu_copy op={0};
        op.destination_gpu=0x20000000;op.destination_pitch=2176;
        op.width=540;op.height=8;op.destination_bpp=4;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,1,0x40123456,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==135&&m.regs[0x22e3]==m.gpu.config.shader_gpu+2560);
        op.destination_gpu+=4;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,1,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==540&&m.regs[0x22e3]==m.gpu.config.shader_gpu+2048);
        op.width=539;op.destination_gpu-=4;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,1,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==539&&m.regs[0x22e3]==m.gpu.config.shader_gpu+2048);
        r=reset_model();
    }
    {
        struct j250_a3xx_textured_draw first={0};
        struct j250_a3xx_draw *d=&first.draw;
        d->custom_shaders=1;d->blend=1;
        d->width=513;d->height=259;d->pitch=2176;
        d->target_address=0x20000000;d->target_bytes=2176*259;
        d->vertex_address=0x12000000;d->vertex_bytes=96;d->vertex_count=3;
        d->vs_address=0x12000100;d->vs_bytes=64;
        d->fs_address=0x12000200;d->fs_bytes=96;
        d->regions[0]=(struct j250_a3xx_raster_region){0x20000000,2176*259,3};
        d->regions[1]=(struct j250_a3xx_raster_region){0x12000000,4096,1};
        d->region_count=2;
        d->vs_meta=(struct j250_a3xx_shader_meta){4u,4u,0u,2u,0u,8u,0u,{252u,252u,252u,252u},252u,252u,252u,1u,{4u,252u,252u,252u},{15u},{8u,8u,8u,8u},{0u},0u};
        d->fs_meta=(struct j250_a3xx_shader_meta){3u,2u,0u,1u,0u,4u,252u,{0u,252u,252u,252u},252u,4u,252u,0u,{0u},{0u},{0u},{0u},0u};
        struct j250_a3xx_gmem_draw next={0};
#if defined(J250_TEST_DIRECT_BLEND) && defined(J250_TEST_DIRECT_PIPE)
        j250_gpu_pipeline_begin(&m.gpu);
        for(unsigned i=0;i<32;i++){
            next.scene=first;next.scene.draw.blend=i%3;
            assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_OK);
            assert(m.gpu.inflight<=J250_DIRECT_SLOTS);
        }
        assert(m.gpu.inflight==J250_DIRECT_SLOTS&&m.submissions==64);
        assert(j250_gpu_pipeline_end(&m.gpu,10000)==J250_GPU_OK);
        assert(!m.gpu.inflight&&!m.gpu.submitted&&m.gpu.completed_fence==m.fence);
        puts("Direct mixed scenes, FIFO retirement and ring wrap passed");
        return 0;
#endif
        next.scene=first;next.scene.draw.blend=2;
        next.scene.draw.vertex_address+=128;
        assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_OK);
        assert(m.restores==9&&m.resolves==9&&m.draws==36&&m.fence==m.gpu.completed_fence);
        /* Sharing a tile is independent of batching multiple tiles. A pair
         * of multi-texture draws exceeds a single scene's staging budget. */
        r=reset_model();
        struct j250_a3xx_textured_draw multi=first;
        multi.draw.vertex_bytes=144;
        multi.draw.regions[2]=(struct j250_a3xx_raster_region){0x21000000,4096,1};
        multi.draw.region_count=3;
        multi.tex_count=4;
        for(unsigned j=0;j<multi.tex_count;j++)
            multi.textures[j]=(struct j250_a3xx_tex_binding){.address=0x21000000+j*1024,
                .bytes=1024,.width=32,.height=8,.pitch=128,.levels=1};
        next.scene=multi;next.textured=1;next.scene.draw.vertex_address+=1024;
        assert(j250_gpu_custom_pair(&m.gpu,&multi,1,&next,10000)==J250_GPU_OK);
        assert(m.restores==9&&m.resolves==9&&m.draws==36&&m.fence==m.gpu.completed_fence);
        next.textured=0;
        r=reset_model();next.scene=first;
        struct j250_a3xx_gmem_draw third={0};
        third.scene=first;third.scene.draw.vertex_address+=768;next.second=&third;
        assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_OK);
        assert(m.restores==9&&m.resolves==9&&m.draws==45&&m.fence==m.gpu.completed_fence);
        r=reset_model();next.scene=first;third.scene=first;third.scene.draw.regions[1].address+=4096;
        assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_INVALID&&!m.submissions);
        next.second=NULL;
        /* Cross one row with one column: five live bins, one shared.
         * The first bin has only one scene, the middle needs both. */
        r=reset_model();next.scene=first;
        d->clip=1;d->top=128;d->bottom=255;d->right=512;
        next.scene.draw.clip=1;next.scene.draw.left=256;next.scene.draw.right=511;
        next.scene.draw.bottom=258;
        assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_OK);
        assert(m.restores==5&&m.resolves==5&&m.draws==16&&m.fence==m.gpu.completed_fence);
        r=reset_model();next.scene=first;next.scene.draw.regions[1].address+=4096;
        assert(j250_gpu_custom_pair(&m.gpu,&first,0,&next,10000)==J250_GPU_INVALID&&!m.submissions);
        r=reset_model();
    }
    {
        struct j250_gpu_copy op={0};
        op.source_gpu=0x20000000;op.destination_gpu=0x20010000;
        op.source_pitch=2176;op.destination_pitch=2160;
        op.width=512;op.height=8;op.destination_bpp=4;
        /* Preempted after sampling busy: recheck without a polling delay. */
        m.stale_busy=1;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
        assert(!m.stale_busy&&m.gpu.completed_fence==m.fence);
        assert(m.regs[0x220b]==128&&m.regs[0x22e3]==m.gpu.config.shader_gpu+1536);
        op.width=540;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==135&&m.regs[0x22e3]==m.gpu.config.shader_gpu+1536);
        assert(m.regs[0x220a]==(2u|(15u<<2)|(8u<<12)|(1u<<22)));
        op.source_gpu+=2048;op.destination_gpu+=2048;op.width=28;
        assert(j250_gpu_transfer_raw32(&m.gpu,&op,0,0,10000)==J250_GPU_OK);
        assert(m.regs[0x220b]==28&&m.regs[0x22e3]==m.gpu.config.shader_gpu);
        r=reset_model();
    }
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_OK);
    assert(m.submissions==(9+J250_GPU_TILE_BATCH-1)/J250_GPU_TILE_BATCH && m.draws==27 && m.restores==9 && m.resolves==9);
    assert(!m.bypass_blends && !m.gpu.submitted && m.gpu.state==J250_GPU_READY);
    assert(m.gpu.completed_fence==m.submissions && m.fence==m.submissions);
    /* Nine tiles force ring wrap; compute shaders in the first4KiB survive. */
    assert(m.gpu.write_pointer<2000*J250_GPU_TILE_BATCH);
    for(unsigned i=0;i<1024;i++)assert(m.shader[i]==0xa5a5a5a5);

    r=reset_model();r.blend=2;r.color_layout=2;r.clip=1;
    r.left=257;r.right=511;r.top=128;r.bottom=255;
    struct j250_gpu_texture tex={0};
    tex.address=0x21000000;tex.bytes=4096;tex.width=16;tex.height=32;tex.pitch=128;
    assert(j250_gpu_raster_texture(&m.gpu,&r,&tex,10000)==J250_GPU_OK);
    assert(m.submissions==1 && m.restores==1 && m.resolves==1 && !m.bypass_blends);

    r=reset_model();r.clip=1;r.left=241;r.right=289;r.top=116;r.bottom=152;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_OK);
    assert(m.restores==1&&m.resolves==1&&m.submissions==1);
    r=reset_model();r.clip=1;r.left=33;r.right=480;r.top=34;r.bottom=241;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_OK);
    assert(m.restores==4&&m.resolves==4);
    r=reset_model();r.blend=0;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_OK);
    assert(m.submissions==1 && m.draws==1 && !m.restores && !m.resolves);

    /* Invalid mappings/layouts produce no doorbell, even if the first tile
     * would fit. Validation covers the full image and every auxiliary range. */
    r=reset_model();m.gpu.config.regions[0].bytes=2176*128;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_INVALID && !m.submissions);
    r=reset_model();m.gpu.config.shader_bytes=4096;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_UNSUPPORTED && !m.submissions);
    r=reset_model();m.gpu.config.regions[0].access=2;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_INVALID && !m.submissions);
    r=reset_model();r.blend=4;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_INVALID && !m.submissions);
    r=reset_model();m.gpu.config.private_gpu=m.gpu.config.shader_gpu;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_INVALID && !m.submissions);
    r=reset_model();m.gpu.config.ring_dwords=512;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_RING_FULL && !m.submissions);

    /* Completion requires fence AND RPTR AND idle. A fault or missing fence
     * prevents reuse of scratch storage and stops all remaining tiles. */
    r=reset_model();m.fault_after=2;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_HW_FAULT);
    assert(m.submissions==2 && m.gpu.completed_fence==1 && m.gpu.submitted);
    assert(m.gpu.state==J250_GPU_FAULT && !m.gpu.dma_quiesced);
    r=reset_model();m.lose_fence_after=2;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,1000)==J250_GPU_TIMEOUT);
    assert(m.submissions==2 && m.gpu.completed_fence==1 && m.gpu.submitted);
    r=reset_model();m.busy_after=2;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,1000)==J250_GPU_TIMEOUT);
    assert(m.submissions==2 && m.gpu.completed_fence==1 && m.gpu.submitted);
    /* The deadline is shared by the complete tiled draw, not reset per tile. */
    r=reset_model();m.tile_time=600;
    assert(j250_gpu_raster_triangle(&m.gpu,&r,1000)==J250_GPU_TIMEOUT);
    assert(m.submissions==2 && m.gpu.completed_fence==2 && m.gpu.state==J250_GPU_FAULT);
    assert(!m.gpu.submitted && !m.gpu.dma_quiesced);
    /* Custom IR3 shader draw through j250_gpu_custom_draw + unauthorized VA rejection */
    {
        struct j250_a3xx_textured_draw full = {0};
        struct j250_a3xx_draw *dr = &full.draw;
        (void)reset_model();
        dr->target_address = 0x20000000u; dr->target_bytes = 256u * 1024u;
        dr->width = 256u; dr->height = 256u; dr->pitch = 1024u;
        dr->color_layout = J250_A3XX_BGRA8;
        dr->vertex_address = 0x12000000u; dr->vertex_bytes = 96u; dr->vertex_count = 3u; dr->vertex_stride = 32u;
        dr->vs_address = 0x21000000u; dr->vs_bytes = 64u;
        dr->fs_address = 0x21000400u; dr->fs_bytes = 128u;
        dr->custom_shaders = 1u;
        dr->vs_meta = (struct j250_a3xx_shader_meta){2u, 3u, 0u, 1u, 0u, 4u, 0u, {252u,252u,252u,252u}, 252u, 252u, 252u, 1u, {4u,252u,252u,252u}, {15u,0u,0u,0u}, {8u,8u,8u,8u}, {0u}, 0u};
        dr->fs_meta = (struct j250_a3xx_shader_meta){3u, 2u, 0u, 1u, 0u, 4u, 252u, {0u,252u,252u,252u}, 252u, 4u, 252u, 0u, {0u}, {0u}, {0u}, {0u}, 0u};
        dr->regions[0] = (struct j250_a3xx_raster_region){0x20000000u, 0x100000u, 2u};
        dr->regions[1] = (struct j250_a3xx_raster_region){0x12000000u, 4096u, 1u};
        dr->regions[2] = (struct j250_a3xx_raster_region){0x21000000u, 4096u, 1u};
        dr->region_count = 3u;
        assert(j250_gpu_custom_draw(&m.gpu, &full, 0, 10000) == J250_GPU_OK);
        assert(m.submissions == 1 && m.draws == 1);
        /* Unauthorized VA outside configured SMMU regions must fail with 0 submissions */
        dr->vs_address = 0x40000000u;
        dr->regions[3] = (struct j250_a3xx_raster_region){0x40000000u, 64u, 1u};
        dr->region_count = 4u;
        m.submissions = 0;
        assert(j250_gpu_custom_draw(&m.gpu, &full, 0, 10000) == J250_GPU_INVALID && m.submissions == 0);
    }

    puts("PASS: native GMEM submission model, nine-tile ring wrap, clipping, immutable upload lifetime, preflight rejection, fault/fence/idle stop and shared deadline. No GPU execution.");
    return 0;
}
