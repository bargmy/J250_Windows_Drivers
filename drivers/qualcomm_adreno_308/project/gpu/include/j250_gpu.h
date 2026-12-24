/* SPDX-License-Identifier: MIT
 * J250F A306A command processor / fixed compute transfer backend.
 * Register/packet facts are checked against the supplied kernel. Shader setup
 * follows Rob Clark's MIT-licensed freedreno A3xx compute example.
 */
#ifndef J250_GPU_H
#define J250_GPU_H
#include <stdint.h>
#include <stddef.h>
#define J250_GPU_CHIP_ID 0x03000620u
#define J250_GPU_RING_DWORDS 8192u
#define J250_GPU_SHADER_BYTES 4096u
#define J250_GPU_PRIVATE_BYTES 0x102000u
#define J250_GPU_MAX_REGIONS 8u
#ifndef J250_ENABLE_RENDER_BACKEND
#define J250_ENABLE_RENDER_BACKEND 0
#endif
#ifndef J250_ENABLE_RASTER_SMOKE
#define J250_ENABLE_RASTER_SMOKE 0
#endif
#ifdef J250_TEST_CONTIGUOUS_TILES
/* Two tiles per submission leaves room for two submissions in the ring at
 * once, so the CPU builds the next batch while the GPU drains the previous
 * one instead of rendezvousing with the command processor every batch. */
#define J250_GPU_TILE_BATCH 2u
#define J250_GPU_INFLIGHT 2u
/* Keep the worst-case stream below half a ring including fence and wrap. */
#define J250_GPU_RASTER_STAGING_DWORDS 4072u
#else
#define J250_GPU_TILE_BATCH 1u
#define J250_GPU_INFLIGHT 1u
/* One tile can contain up to three ordered scenes. This is separate
 * from the number of tiles queued per submission. */
#define J250_GPU_RASTER_STAGING_DWORDS 3840u
#endif
#ifdef J250_TEST_DIRECT_PIPE
/* Direct packets own their ring storage. GMEM still uses the tile bank limit. */
#define J250_DIRECT_SLOTS 6u
#else
#define J250_DIRECT_SLOTS J250_GPU_INFLIGHT
#endif
#if J250_ENABLE_RASTER_SMOKE
#include "j250_a3xx_raster.h"
#endif
enum j250_gpu_result {
    J250_GPU_OK = 0, J250_GPU_INVALID = -1, J250_GPU_NOT_READY = -2,
    J250_GPU_TIMEOUT = -3, J250_GPU_HW_FAULT = -4, J250_GPU_RING_FULL = -5,
    J250_GPU_RECOVERY_REQUIRED = -6, J250_GPU_UNSUPPORTED = -7
};
enum j250_gpu_state {
    J250_GPU_OFF = 0, J250_GPU_READY = 1, J250_GPU_BUSY = 2,
    J250_GPU_FAULT = 3, J250_GPU_QUIESCED = 4
};
enum j250_gpu_access { J250_GPU_READ = 1u, J250_GPU_WRITE = 2u };
struct j250_gpu_ops {
    void *context;
    /* Byte offsets from GPU CSR base0x01c00000; device mappings required. */
    uint32_t (*read32)(void *, uint32_t offset);
    void (*write32)(void *, uint32_t offset, uint32_t value);
    /* Full system DSB; ring/fence/shader mappings must be uncached. */
    void (*barrier)(void *);
    uint64_t (*now_us)(void *);
    void (*delay_us)(void *, uint32_t us);
    /* Nonzero for a platform/SMMU fault. Must not clear the fault. */
    uint32_t (*platform_fault)(void *);
};
struct j250_gpu_region { uint32_t gpu_address, bytes, access; };
struct j250_gpu_config {
    uint32_t chip_id;
    uint32_t *ring_cpu;
    uint32_t ring_gpu, ring_dwords;
    volatile uint32_t *fence_cpu;
    uint32_t fence_gpu;
    uint32_t *shader_cpu;
    uint32_t shader_gpu, shader_bytes;
    uint32_t private_gpu, private_bytes;
    const void *pm4_firmware, *pfp_firmware;
    size_t pm4_bytes, pfp_bytes;
    struct j250_gpu_region regions[J250_GPU_MAX_REGIONS];
    uint32_t region_count;
};
#include "j250_profile.h"
struct j250_gpu {
#ifdef J250_WP81_TIMING
    struct jp_state *profile;
#endif
    struct j250_gpu_ops io;
    struct j250_gpu_config config;
    enum j250_gpu_state state;
    uint32_t write_pointer, next_fence, completed_fence;
    uint32_t fixed_programs;
#ifdef J250_WP81_RENDER
    /* Verified contents, not caller addresses. The Windows core is pool-backed. */
    uint8_t verified_pm4[9220],verified_pfp[1156];
    uint32_t firmware_verified;
#endif
    /* READY+submitted0 means exact fence/RPTR/idle completion. dma_quiesced
     * specifically means hardware ME and all VBIF clients remain halted. */
    uint32_t submitted, dma_quiesced, irq_status, platform_status, rbbm_status;
    /* FIFO of the fences of up to J250_DIRECT_SLOTS submissions the command
     * processor may still be consuming. Empty means fully drained. */
    uint32_t inflight_fence[J250_DIRECT_SLOTS];
    uint32_t inflight;
    /* Direct draws may be queued without waiting for each completion.
     * Always drained before a transfer, quiesce or end of the work packet. */
    uint32_t direct_pipe;
    int last_error;
#if J250_ENABLE_RASTER_SMOKE
    /* Serialized kernel-owned PM4 staging. Keep tile packets out of the small
     * ARM kernel stack; the Windows owner allocates this object from pool. */
    uint32_t raster_staging[J250_GPU_RASTER_STAGING_DWORDS];
    /* Serialized with raster_staging; never put nested scenes on the kernel stack. */
    struct j250_a3xx_gmem_draw raster_tile;
#ifdef J250_WD_TRACE
    uint32_t tile_start_us;
#endif
#endif
};
struct j250_gpu_copy {
    uint32_t source_gpu, destination_gpu;
    uint32_t source_pitch, destination_pitch;
    uint32_t width, height;
    /* 4: BGRX with X forced0xff; 3: BGRX -> packedBGR conversion.
     * Addresses are rectangle top-left. For bpp3, width must be a multiple
     * of4 and both row starts/pitches DWORD aligned. Ranges cannot overlap. */
    uint32_t destination_bpp;
};
struct j250_gpu_fill {
    uint32_t destination_gpu, destination_pitch, width, height;
    uint32_t color_bgrx, destination_bpp;
};
/* Experimental kernel-only fixed VS/FS triangle-list path. No application
 * shader or PM4 pointer is accepted. Vertices are float4 clip position then
 * float4 RGBA, interleaved at stride32. Caller retains upload/target storage
 * until successful completion or proven quiescence after a failed submit.
 * A timeout/fault return alone does not make either resource safe to reuse. */
struct j250_gpu_raster {
    uint32_t destination_gpu, destination_pitch, width, height;
    uint32_t vertices_gpu, vertex_count, blend, cull, clip, left, top, right, bottom;
    uint32_t color_layout; /* 0 BGRA, 1 RGBA, 2 BGRX */
};
/* Caller serializes operations and first establishes power, clocks and SMMU.
 * Start accepts exactly A306A; it does not guess live ID registers. */
int j250_gpu_start(struct j250_gpu *, const struct j250_gpu_ops *,
                   const struct j250_gpu_config *, uint32_t timeout_us);
int j250_gpu_copy(struct j250_gpu *, const struct j250_gpu_copy *, uint32_t timeout_us);
/* Opaque right triangle on black. Pixel (x,y) is covered if x+y < edge. */
int j250_gpu_triangle(struct j250_gpu *, const struct j250_gpu_fill *, uint32_t edge, uint32_t timeout_us);
int j250_gpu_fill(struct j250_gpu *, const struct j250_gpu_fill *, uint32_t timeout_us);
#if J250_ENABLE_RASTER_SMOKE
struct j250_gpu_texture {
    uint32_t address, bytes, width, height, pitch, sampler;
    uint32_t color_layout;
};
struct j250_a3xx_textured_draw;
int j250_gpu_raster_texture(struct j250_gpu *,const struct j250_gpu_raster *,
                            const struct j250_gpu_texture *,uint32_t);
int j250_gpu_raster_triangle(struct j250_gpu *, const struct j250_gpu_raster *, uint32_t timeout_us);
int j250_gpu_custom_draw(struct j250_gpu *, const struct j250_a3xx_textured_draw *,
                         int textured, uint32_t timeout_us);
int j250_gpu_custom_pair(struct j250_gpu *,const struct j250_a3xx_textured_draw *,
                         int,struct j250_a3xx_gmem_draw *,uint32_t);
#ifdef J250_TEST_DIRECT_PIPE
void j250_gpu_pipeline_begin(struct j250_gpu *);
int j250_gpu_pipeline_end(struct j250_gpu *, uint32_t timeout_us);
#endif
#endif
/* Success requires ME halted and all A30x VBIF clients acknowledge halt.
 * Leaves VBIF halted. On failure dma_quiesced remains0: retain mappings,
 * ownership and buffers, and do not CPU-fallback or hand firmware the FB. */
int j250_gpu_quiesce(struct j250_gpu *, uint32_t timeout_us);
/* Restart only from a successfully quiesced state; reload firmware/state. */
int j250_gpu_restart(struct j250_gpu *, uint32_t timeout_us);
/* Pure bounded builder used by submission/tests. Execution APIs never accept
 * raw command buffers from an untrusted caller. */
int j250_gpu_build_copy(const struct j250_gpu *, const struct j250_gpu_copy *,
                        uint32_t *words, size_t capacity, size_t *written);
int j250_gpu_build_fill(const struct j250_gpu *, const struct j250_gpu_fill *,
                        uint32_t *words, size_t capacity, size_t *written);
#if J250_ENABLE_RENDER_BACKEND
/* Exact u32 copy/fill for typed VidMm resource operations; preserves alpha. */
int j250_gpu_build_raw32(const struct j250_gpu *,const struct j250_gpu_copy *,
    uint32_t fill,uint32_t color,uint32_t *,size_t,size_t *);
int j250_gpu_dim(struct j250_gpu *,const struct j250_gpu_copy *,uint32_t gain,uint32_t timeout_us);
int j250_gpu_transfer_raw32(struct j250_gpu *,const struct j250_gpu_copy *,
    uint32_t fill,uint32_t color,uint32_t timeout_us);
#ifdef J250_RT_MIRROR
int j250_gpu_mirror(struct j250_gpu *,const struct j250_gpu_copy *,uint32_t panel,uint32_t timeout_us);
#endif
#endif
#endif
