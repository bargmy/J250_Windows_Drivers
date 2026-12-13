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
    uint64_t now,tile_time;
};
static struct model m;

static uint32_t read32(void *context,uint32_t offset)
{
    struct model *p=context;uint32_t reg=offset/4u;
    assert(!(offset&3u) && reg<0x8000);
    if(reg==0x1c4)return p->read_pointer;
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
    uint32_t at=p->read_pointer;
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
            if(op==0x22){
                assert(n==3);++p->draws;
                uint32_t mode=p->regs[0x20c0],control=p->regs[0x20c1];
                uint32_t blend=p->regs[0x20c4]&0x38u;
                if((mode&0x80u) && blend)++p->bypass_blends;
                if((p->ring[at+1]&63u)==8u){
                    if((mode>>8&7u)==2u)++p->resolves;
                    else {assert(!(control&0x2000u));++p->restores;}
                }
            }else if(op==0x46 && n==3){
                assert(p->ring[at]==4 && p->ring[at+1]==p->gpu.config.fence_gpu);
                if(!p->lose_fence_after || p->submissions<p->lose_fence_after)
                    p->fence=p->ring[at+2];
            }else if(op==0x10){
                for(uint32_t i=0;i<n;i++)assert(!p->ring[at+i]);
            }
        }
        at+=n;if(at==J250_GPU_RING_DWORDS)at=0;
    }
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
    assert(j250_gpu_raster_triangle(&m.gpu,&r,10000)==J250_GPU_OK);
    assert(m.submissions==9 && m.draws==27 && m.restores==9 && m.resolves==9);
    assert(!m.bypass_blends && !m.gpu.submitted && m.gpu.state==J250_GPU_READY);
    assert(m.gpu.completed_fence==9 && m.fence==9);
    /* Nine tiles force ring wrap; compute shaders in the first4KiB survive. */
    assert(m.gpu.write_pointer<2000);
    for(unsigned i=0;i<1024;i++)assert(m.shader[i]==0xa5a5a5a5);

    r=reset_model();r.blend=2;r.color_layout=2;r.clip=1;
    r.left=257;r.right=511;r.top=128;r.bottom=255;
    struct j250_gpu_texture tex={0};
    tex.address=0x21000000;tex.bytes=4096;tex.width=16;tex.height=32;tex.pitch=128;
    assert(j250_gpu_raster_texture(&m.gpu,&r,&tex,10000)==J250_GPU_OK);
    assert(m.submissions==1 && m.restores==1 && m.resolves==1 && !m.bypass_blends);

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
    r=reset_model();r.blend=3;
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
    puts("PASS: native GMEM submission model, nine-tile ring wrap, clipping, immutable upload lifetime, preflight rejection, fault/fence/idle stop and shared deadline. No GPU execution.");
    return 0;
}
