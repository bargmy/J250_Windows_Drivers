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
#define J250_A3XX_RASTER_WORDS 768u
#define J250_A3XX_TEXTURED_WORDS 1280u
#define J250_A3XX_RASTER_MAX_WIDTH 4096u
#define J250_A3XX_RASTER_MAX_HEIGHT 4096u
#define J250_A3XX_RASTER_MAX_PITCH 16384u
#define J250_A3XX_RASTER_READ 1u
#define J250_A3XX_RASTER_WRITE 2u
#define J250_A3XX_RASTER_MAX_REGIONS 40u
enum j250_a3xx_raster_result {
    J250_A3XX_RASTER_OK=0,
    J250_A3XX_RASTER_INVALID=-1,
    J250_A3XX_RASTER_CAPACITY=-2,
    J250_A3XX_RASTER_ADDRESS=-3
};
struct j250_a3xx_raster_region { uint32_t address, bytes, access; };
enum j250_a3xx_color_layout {
    J250_A3XX_BGRA8=0, J250_A3XX_RGBA8=1, J250_A3XX_BGRX8=2,
    J250_A3XX_RGBX8=3, J250_A3XX_BGRA8_SRGB=4, J250_A3XX_RGBA8_SRGB=5,
    J250_A3XX_A8=6, J250_A3XX_B5G6R5=7, J250_A3XX_B5G5R5A1=8,
    J250_A3XX_R16G16F=9, J250_A3XX_R16G16B16A16F=10,
    J250_A3XX_BC1=11, J250_A3XX_BC2=12, J250_A3XX_BC3=13, J250_A3XX_R8=14
};
struct j250_a3xx_blend_desc {
    uint32_t enable;
    uint32_t rgb_src, rgb_dst, rgb_op;
    uint32_t alpha_src, alpha_dst, alpha_op;
    uint32_t write_mask; /* 4-bit RGBA mask */
    uint32_t constant_rgba[4]; /* IEEE-754 float32 bits */
};
struct j250_a3xx_depth_desc {
    uint32_t address, bytes, pitch;
    uint32_t format; /* 0=none, 1=D24S8, 2=D16 */
    uint32_t test_enable, write_enable, func;
    uint32_t stencil_enable, stencil_ref, stencil_read_mask, stencil_write_mask;
    uint32_t stencil_func, stencil_fail, stencil_zfail, stencil_pass;
    uint32_t stencil_enable_bf, stencil_func_bf, stencil_fail_bf, stencil_zfail_bf, stencil_pass_bf;
};
struct j250_a3xx_mrt_desc {
    uint32_t address, bytes, pitch, color_layout, write_mask;
};
/* Mirrors J250_IR3_NEEDS_PIXEL_LOD in the compiler metadata ABI. */
#define J250_A3XX_META_NEEDS_PIXEL_LOD 32u
struct j250_a3xx_shader_meta {
    uint32_t instruction_groups, full_registers, half_registers;
    uint32_t constant_vec4s, sysval_components, total_input_components;
    uint32_t position_regid, color_regid[4], depth_regid;
    uint32_t barycentric_regid, point_size_regid;
    uint32_t varying_count, varying_regids[16], varying_masks[16], varying_locs[16], varying_interp[16];
    uint32_t flags;
};
#define J250_A3XX_MAX_VTX_ATTRS 16u
#define J250_A3XX_MAX_TEXTURES 16u
struct j250_a3xx_vtx_attr {
    uint32_t address, stride, vfmt, regid;
    uint32_t write_mask, shift_cnt, swap, is_int;
    uint32_t per_instance, step_rate;
};
struct j250_a3xx_draw {
    uint32_t chip_id;
    /* Linear target, layout selected below. */
    uint32_t target_address, target_bytes, width, height, pitch;
    /* Interleaved float4 attributes. Stride 0 defaults to 32 (color) or 48 (textured).
     * The caller pins this immutable vertex upload until fence completion. */
    uint32_t vertex_address, vertex_bytes, vertex_count, vertex_stride;
    /* GPU locations holding the exact generated pipeline bytes. */
    uint32_t vs_address, vs_bytes, fs_address, fs_bytes;
    uint32_t vs_private_address, fs_private_address, private_bytes;
    struct j250_a3xx_raster_region regions[J250_A3XX_RASTER_MAX_REGIONS];
    uint32_t region_count;
    /* 0 replace, 1 premultiplied source-over, 2 straight source-over, 3 general_blend. */
    uint32_t blend, cull, clip, left, top, right, bottom;
    uint32_t color_layout;
    struct j250_a3xx_blend_desc general_blend;
    struct j250_a3xx_depth_desc depth;
    uint32_t mrt_count; /* 0 or 1 uses target_* above; 1..4 uses mrt[0..mrt_count-1] */
    struct j250_a3xx_mrt_desc mrt[4];
    uint32_t custom_shaders;
    struct j250_a3xx_shader_meta vs_meta, fs_meta;
    uint32_t vs_const_address, vs_const_vec4s;
    uint32_t fs_const_address, fs_const_vec4s;
    uint32_t vtx_attr_count;
    struct j250_a3xx_vtx_attr vtx_attrs[J250_A3XX_MAX_VTX_ATTRS];
    uint32_t index_address, index_bytes, index_size; /* index_size: 0=none, 2=16b, 4=32b */
    /* VFD_INDEX_MIN/MAX are the draw's actual index bounds before the
     * indexed base bias is applied. bounds_valid=0 reproduces the Mesa
     * "unknown bounds" programming (min=0, max=0xffffffff). */
    uint32_t index_min, index_max, index_bounds_valid;
    uint32_t prim_type, instance_count; /* prim_type: 0=default trilist, else enum pc_di_primtype */
    uint32_t base_instance; /* VFD_INSTANCEID_OFFSET / start instance */
    uint32_t draw_start;    /* first index (indexed) or first vertex (non-indexed) */
    int32_t base_vertex_offset; /* indexed index bias, VFD_INDEX_OFFSET */
    uint32_t has_viewport, vp_x, vp_y, vp_w, vp_h, vp_zmin, vp_zmax;
    uint32_t poly_offset_scale, poly_offset_offset, depth_clip_disable;
};
static inline uint32_t j250_a3xx_target_access(const struct j250_a3xx_draw *d)
{
    return J250_A3XX_RASTER_WRITE |
        ((d->blend || (d->depth.format && d->depth.test_enable)) ? J250_A3XX_RASTER_READ : 0u);
}
enum j250_a3xx_filter { J250_A3XX_POINT=0, J250_A3XX_LINEAR=1 };
enum j250_a3xx_address_mode { J250_A3XX_CLAMP=0, J250_A3XX_REPEAT=1, J250_A3XX_MIRROR=2 };
struct j250_a3xx_tex_binding {
    uint32_t address, bytes, width, height, pitch, layout;
    uint32_t levels, first_mip, mip_offsets[16];
    uint32_t min_filter, mag_filter, mip_filter, address_u, address_v, address_w;
    uint32_t min_lod, max_lod, lod_bias;
};
struct j250_a3xx_textured_draw {
    /* Uses the same target and mapping contract, but vertices have three
     * float4 attributes: clip position, RGBA multiplier, UV (xy), stride 48.
     * Programs must be the exact textured_*_program accessor bytes below. */
    struct j250_a3xx_draw draw;
    /* Slot 0 legacy fields + optional multi-texture/mipmap bindings (tex_count 1..16). */
    uint32_t texture_address, texture_bytes, texture_width, texture_height, texture_pitch;
    uint32_t min_filter, mag_filter, address_u, address_v;
    uint32_t texture_layout;
    uint32_t tex_count;
    struct j250_a3xx_tex_binding textures[J250_A3XX_MAX_TEXTURES];
};

/* A306A has 128 KiB GMEM. One 256x128 RGBA8 tile uses all of it.
 * No depth, MSAA or additional color attachment is placed in that storage. */
#define J250_A3XX_GMEM_TILE_WIDTH 256u
#define J250_A3XX_GMEM_TILE_HEIGHT 128u
#define J250_A3XX_GMEM_WORDS 1280u
#define J250_A3XX_GMEM_VERTEX_WORDS 64u
struct j250_a3xx_gmem_draw {
    struct j250_a3xx_textured_draw scene;
    uint32_t textured, tile_x, tile_y;
    /* Exact immutable accessor programs; disjoint authorized READ ranges. */
    uint32_t restore_vs_address, restore_fs_address;
    uint32_t resolve_vs_address, resolve_fs_address;
    /* Four textured restore vertices followed by two color resolve vertices.
     * Fill with build_gmem_vertices before submitting the matching tile. */
    uint32_t auxiliary_vertex_address;
    /* Optional second validated draw sharing only this GMEM color target. */
    struct j250_a3xx_gmem_draw *second;
    uint32_t window_left,window_top,window_right,window_bottom;
    uint32_t measure_all;
    uint32_t same_submission;
    const struct j250_a3xx_gmem_draw *sole_window;
};
/* One bounded restore -> scene -> resolve operation. It always restores the
 * destination, so destination-dependent blends run against initialized GMEM.
 * The caller serializes tiles and retains all allocations until completion.
 * Ordinary sysmem entry points reject blending; they never blend in bypass. */
/* 192x160 uses 120 KiB and covers 540x960 in 18 tiles rather than 24. */
static inline uint32_t gmem_tile_w(const struct j250_a3xx_draw *d)
{
    if(d->depth.format)return 128u;
    return d->width>512u && d->width<=576u && d->height>=320u ? 192u : J250_A3XX_GMEM_TILE_WIDTH;
}
static inline uint32_t gmem_tile_h(const struct j250_a3xx_draw *d)
{ return gmem_tile_w(d)==192u ? 160u : J250_A3XX_GMEM_TILE_HEIGHT; }
/* Start at the first touched 32-pixel block. A small rectangle crossing
 * both old grid boundaries can then fit in one GMEM pass instead of four. */
static inline uint32_t gmem_origin(const struct j250_a3xx_draw *d,uint32_t lo)
{ return d->clip&&!d->depth.format ? lo&~31u : 0u; }
static inline int gmem_hits(const struct j250_a3xx_gmem_draw *pass,
                            uint32_t x,uint32_t y,uint32_t w,uint32_t h)
{
    return x<=pass->window_right&&y<=pass->window_bottom&&
           x+w>pass->window_left&&y+h>pass->window_top;
}
int j250_a3xx_measure_gmem_draw(const struct j250_a3xx_gmem_draw *,size_t *);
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
