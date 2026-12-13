/* SPDX-License-Identifier: MIT
 * Bounded A306A hardware rasterization bring-up interface.
 * This accepts validated kernel-owned addresses, never an application PM4 stream.
 */
#ifndef J250_A3XX_RASTER_H
#define J250_A3XX_RASTER_H
#include <stdint.h>
#include <stddef.h>

/* Current color pipeline is 347 dwords. Bound growth without a 4KiB kernel
 * stack allocation; two-pass emission returns CAPACITY before any write. */
#define J250_A3XX_RASTER_WORDS 384u
#define J250_A3XX_TEXTURED_WORDS 416u
#define J250_A3XX_RASTER_MAX_WIDTH 4096u
#define J250_A3XX_RASTER_MAX_HEIGHT 4096u
#define J250_A3XX_RASTER_MAX_PITCH 16384u
#define J250_A3XX_RASTER_READ 1u
#define J250_A3XX_RASTER_WRITE 2u
#define J250_A3XX_RASTER_MAX_REGIONS 8u
enum j250_a3xx_raster_result {
    J250_A3XX_RASTER_OK=0,
    J250_A3XX_RASTER_INVALID=-1,
    J250_A3XX_RASTER_CAPACITY=-2,
    J250_A3XX_RASTER_ADDRESS=-3
};
struct j250_a3xx_raster_region { uint32_t address, bytes, access; };
enum j250_a3xx_color_layout { J250_A3XX_BGRA8=0, J250_A3XX_RGBA8=1, J250_A3XX_BGRX8=2 };
struct j250_a3xx_draw {
    uint32_t chip_id;
    /* Linear 32-bit UNORM target, layout selected below; depth disabled. */
    uint32_t target_address, target_bytes, width, height, pitch;
    /* Interleaved float4 clip position and float4 RGBA, stride 32 bytes.
     * The caller pins this immutable vertex upload until fence completion. */
    uint32_t vertex_address, vertex_bytes, vertex_count;
    /* GPU locations holding the exact generated pipeline bytes. */
    uint32_t vs_address, vs_bytes, fs_address, fs_bytes;
    uint32_t vs_private_address, fs_private_address, private_bytes;
    struct j250_a3xx_raster_region regions[J250_A3XX_RASTER_MAX_REGIONS];
    uint32_t region_count;
    /* 0 replace, 1 premultiplied source-over, 2 straight source-over. */
    uint32_t blend, cull, clip, left, top, right, bottom;
    uint32_t color_layout;
};
enum j250_a3xx_filter { J250_A3XX_POINT=0, J250_A3XX_LINEAR=1 };
enum j250_a3xx_address_mode { J250_A3XX_CLAMP=0, J250_A3XX_REPEAT=1, J250_A3XX_MIRROR=2 };
struct j250_a3xx_textured_draw {
    /* Uses the same target and mapping contract, but vertices have three
     * float4 attributes: clip position, RGBA multiplier, UV (xy), stride 48.
     * Programs must be the exact textured_*_program accessor bytes below. */
    struct j250_a3xx_draw draw;
    /* One linear BGRA8 UNORM texture, one level, normalized coordinates.
     * Address is 32-byte aligned; pitch is a 128-byte multiple. All texture
     * bytes must be authorized READ and disjoint from all writable resources.
     * Depth/stencil, sRGB conversion and mipmapping are unsupported.
     */
    uint32_t texture_address, texture_bytes, texture_width, texture_height, texture_pitch;
    uint32_t min_filter, mag_filter, address_u, address_v;
    uint32_t texture_layout;
};

/* A306A has 128 KiB GMEM. One 256x128 RGBA8 tile uses all of it.
 * No depth, MSAA or additional color attachment is placed in that storage. */
#define J250_A3XX_GMEM_TILE_WIDTH 256u
#define J250_A3XX_GMEM_TILE_HEIGHT 128u
#define J250_A3XX_GMEM_WORDS 1152u
#define J250_A3XX_GMEM_VERTEX_WORDS 40u
struct j250_a3xx_gmem_draw {
    struct j250_a3xx_textured_draw scene;
    uint32_t textured, tile_x, tile_y;
    /* Exact immutable accessor programs; disjoint authorized READ ranges. */
    uint32_t restore_vs_address, restore_fs_address;
    uint32_t resolve_vs_address, resolve_fs_address;
    /* Two textured restore vertices followed by two color resolve vertices.
     * Fill with build_gmem_vertices before submitting the matching tile. */
    uint32_t auxiliary_vertex_address;
};
/* One bounded restore -> scene -> resolve operation. It always restores the
 * destination, so destination-dependent blends run against initialized GMEM.
 * The caller serializes tiles and retains all allocations until completion.
 * Ordinary sysmem entry points reject blending; they never blend in bypass. */
int j250_a3xx_build_gmem_draw(const struct j250_a3xx_gmem_draw *,
                            uint32_t *, size_t capacity_dwords, size_t *written);
int j250_a3xx_build_gmem_vertices(const struct j250_a3xx_gmem_draw *,
                                uint32_t *, size_t capacity_dwords, size_t *written);

/* Writes no MMIO. Success emits an actual CP_DRAW_INDX raster draw with
 * compiler-generated vertex/fragment code and explicit pipeline state.
 * Host parsing does not establish GPU execution. Caller supplies ownership,
 * cache ordering, restricted SMMU mappings and the normal completion fence.
 * Inputs and output must not alias; command storage remains kernel-owned.
 */
int j250_a3xx_build_draw(const struct j250_a3xx_draw *,
                         uint32_t *, size_t capacity_dwords, size_t *written);
const uint32_t *j250_a3xx_vertex_program(size_t *bytes);
const uint32_t *j250_a3xx_fragment_program(size_t *bytes);
/* Separate typed entry point keeps the color smoke-test ABI and stack budget.
 * Descriptors and all shader/resource memory must remain immutable until
 * successful GPU completion or proven quiescence after any submission error.
 */
int j250_a3xx_build_textured_draw(const struct j250_a3xx_textured_draw *,
                                uint32_t *, size_t capacity_dwords, size_t *written);
const uint32_t *j250_a3xx_textured_vertex_program(size_t *bytes);
const uint32_t *j250_a3xx_textured_fragment_program(size_t *bytes);
#endif
