/* SPDX-License-Identifier: MIT
 * Versioned, pointer-free private command ABI. All wire words are little-endian.
 * These records are NOT Adreno PM4 and never authorize physical addresses.
 */
#ifndef J250_RENDER_WIRE_H
#define J250_RENDER_WIRE_H
#include <stdint.h>

#define J250_RENDER_ABI_VERSION 0x00010002u
#define J250_RENDER_ROW_ALIGNMENT 128u
#define J250_SCALED_MODES {768u,1024u},{768u,1366u},{864u,1536u}
static inline int j250_primary_size(uint32_t w,uint32_t h)
{
    static const uint32_t modes[][2]={{540u,960u},J250_SCALED_MODES};
    for(unsigned i=0;i<sizeof(modes)/sizeof(modes[0]);i++)
        if((w==modes[i][0]&&h==modes[i][1])||(h==modes[i][0]&&w==modes[i][1]))return 1;
    return 0;
}
#define J250_RENDER_BATCH_MAGIC 0x3142524au /* JRB1 */
#define J250_RENDER_USER_ABI_VERSION 0x00020002u
#define J250_RENDER_USER_BATCH_MAGIC 0x3242524au /* JRB2 */
/* Negotiated diagnostic packets only. The two metadata words have no
 * effect on command validation, resource access or execution. */
#define J250_RENDER_DIAG_MAGIC 0x3244524au /* JRD2 */
enum j250_batch_reason {
    JBR_OTHER, JBR_CLEAR, JBR_MAP, JBR_TARGET, JBR_CONSTANT, JBR_VERTEX,
    JBR_INDEX, JBR_REPACK, JBR_CHAIN, JBR_COMMANDS, JBR_LIST, JBR_SHARED,
    JBR_FRONT, JBR_PRESENT, JBR_FLUSH, JBR_HAZARD, JBR_COUNT
};
#define J250_RENDER_ADAPTER_MAGIC 0x3241524au /* JRA2 */
#define J250_RENDER_ADAPTER_INFO_BYTES 32u
#define J250_RENDER_MAX_ALLOCATION_LIST 128u
#define J250_RENDER_USER_COMMAND_MASK 0x00007ffeu /* bit number equals opcode */
#define J250_RENDER_COMMAND_BYTES 64u
#define J250_RENDER_BATCH_HEADER_BYTES 32u
#define J250_RENDER_RESOURCE_DESC_BYTES 64u
#define J250_RENDER_MAX_COMMANDS 64u
/* Texture vertex word 14: sample RGB, take alpha only from vertex W. */
#define J250_TEXTURE_RGB_ONLY 0x40u
#define J250_RENDER_MAX_LEVELS 16u
#define J250_RENDER_MAX_ARRAY_SIZE 6u
#define J250_RENDER_MAX_SUBRESOURCES 96u

enum j250_render_resource_kind {
    J250_RENDER_BUFFER = 1, J250_RENDER_TEXTURE2D = 2
};
enum j250_render_format {
    J250_RENDER_FORMAT_RAW = 0,
    J250_RENDER_FORMAT_BGRA8 = 1,
    J250_RENDER_FORMAT_BGRX8 = 2,
    J250_RENDER_FORMAT_RGBA8 = 3,
    J250_RENDER_FORMAT_RGBX8 = 4,
    J250_RENDER_FORMAT_D24S8 = 5,
    J250_RENDER_FORMAT_R16 = 6,
    J250_RENDER_FORMAT_R32 = 7,
    J250_RENDER_FORMAT_A8 = 8,
    J250_RENDER_FORMAT_B5G6R5 = 9,
    J250_RENDER_FORMAT_B5G5R5A1 = 10,
    J250_RENDER_FORMAT_BGRA8_SRGB = 11,
    J250_RENDER_FORMAT_RGBA8_SRGB = 12,
    J250_RENDER_FORMAT_R16G16F = 13,
    J250_RENDER_FORMAT_R16G16B16A16F = 14,
    J250_RENDER_FORMAT_D16 = 15,
    J250_RENDER_FORMAT_BC1 = 16,
    J250_RENDER_FORMAT_BC2 = 17,
    J250_RENDER_FORMAT_BC3 = 18,
    J250_RENDER_FORMAT_R32F = 19,
    J250_RENDER_FORMAT_R32G32B32A32F = 20,
    J250_RENDER_FORMAT_R10G10B10A2 = 21,
    J250_RENDER_FORMAT_D32F = 22,
    J250_RENDER_FORMAT_R8 = 23
};
static inline int j250_render_color32(uint32_t format)
{
    return format==J250_RENDER_FORMAT_BGRA8 || format==J250_RENDER_FORMAT_BGRX8 ||
           format==J250_RENDER_FORMAT_RGBA8 || format==J250_RENDER_FORMAT_RGBX8 ||
           format==J250_RENDER_FORMAT_BGRA8_SRGB || format==J250_RENDER_FORMAT_RGBA8_SRGB ||
           format==J250_RENDER_FORMAT_R10G10B10A2;
}
static inline int j250_render_is_depth_format(uint32_t format)
{ return format==J250_RENDER_FORMAT_D24S8 || format==J250_RENDER_FORMAT_D16 || format==J250_RENDER_FORMAT_D32F; }
static inline int j250_render_is_bc_format(uint32_t format)
{ return format==J250_RENDER_FORMAT_BC1 || format==J250_RENDER_FORMAT_BC2 || format==J250_RENDER_FORMAT_BC3; }
enum j250_render_bind {
    J250_RENDER_BIND_COPY_SOURCE = 0x01u,
    J250_RENDER_BIND_COPY_DESTINATION = 0x02u,
    J250_RENDER_BIND_SHADER_RESOURCE = 0x04u,
    J250_RENDER_BIND_RENDER_TARGET = 0x08u,
    J250_RENDER_BIND_DEPTH_STENCIL = 0x10u,
    J250_RENDER_BIND_VERTEX_BUFFER = 0x20u,
    J250_RENDER_BIND_INDEX_BUFFER = 0x40u,
    J250_RENDER_BIND_CONSTANT_BUFFER = 0x80u,
    J250_RENDER_BIND_SHADER_BINARY = 0x100u
};

/* Buffers: byte_length > 0; format RAW; width/height/levels/array_size=0.
 * Textures: byte_length=0; positive width/height/levels/array_size; layouts
 * are computed by KMD, not accepted from UMD. Reserved words MUST be zero.
 */
struct j250_render_resource_desc {
    uint32_t size, version, kind, format;
    uint32_t width, height, levels, array_size;
    uint32_t bind_flags, byte_length;
    uint32_t reserved[6];
};

/* Panel primary extends the ordinary descriptor without changing its ABI. */
typedef struct {
    struct j250_render_resource_desc Desc;
    uint32_t Tag;
    uint32_t Rotation; /* DXGI mode rotation, 0 means unspecified */
} J250_PRIMARY_DESC;
#define PRIMARY_TAG 0x314d5250U
/* context_id is an opaque KMD-assigned ID and must match the submitting
 * context. Flags and reserved words MUST be zero in ABI 1.
 */
struct j250_render_batch_header {
    uint32_t magic, version, total_bytes, command_count;
    uint32_t context_id, flags, reserved[2];
};

/* Windows UMD ABI2 uses the same header/command layout, with JRB2/version2,
 * context_id=0, and ZERO-BASED OS allocation-list indices in resource fields.
 * The KMD captures the user buffer and resolves OS-validated per-device opens
 * before translating to ABI1 private core handles. The UMD supplies no input
 * patch list. Resource-description version is ABI1.1 (128-byte rows).
 */
struct j250_render_adapter_info {
    uint32_t size, version, magic, command_mask;
    uint32_t max_commands, max_allocations, flags, reserved;
};

enum j250_render_opcode {
    J250_RENDER_COPY_BUFFER = 1,
    J250_RENDER_FILL_BUFFER = 2,
    J250_RENDER_COPY_TEXTURE2D = 3,
    J250_RENDER_CLEAR_TEXTURE2D = 4,
    /* Consecutive triples form one list. Each vertex carries only a target
     * index, float4 position and float4 color in words 3..10. Word 15
     * bits 0..1 select replace, premultiplied or straight source-over.
     * Bits 2..3 select no/front/back culling, bit 4 clockwise front.
     * Words 14 and 15 bits 8..29 pack min and inclusive max XY respectively
     * as X10 Y12. Bit 5 of word 15 enables scissoring. */
    J250_RENDER_COLOR_VERTEX = 5,
    /* As color, followed by texture index, UV and sampler bits.
     * bits 0/1 linear min/mag, 2..3 U and 4..5 V (clamp, wrap, mirror). */
    J250_RENDER_TEXTURE_VERTEX = 6,
    /* Custom IR3 pipeline state for subsequent CUSTOM_DRAW in the same batch.
     * w[2]=target, w[3]=depth(0=none), w[4]=vs_buf, w[5]=fs_buf, w[6]=vb_buf,
     * w[7]=texture(0=none), w[8]=vs_bytes, w[9]=fs_bytes,
     * w[10]=vs_meta (groups:10 | full_regs:6 | const_vec4s:10 | varying_count:3),
     * w[11]=fs_meta (groups:10 | full_regs:6 | const_vec4s:10 | sysval:6),
     * w[12]=vs_pos:8 | fs_color0:8 | fs_depth:8 | sampler_bits:8,
     * w[13]=varying_regids (4x8), w[14]=varying_locs (4x8),
     * w[15]=blend:2 | cull:3 | clip:1 | depth_test:1 | depth_write:1 | depth_func:3 |
     *       vs_half_regs:6 | fs_half_regs:6 | fs_needs_pixel_lod:1 */
    J250_RENDER_CUSTOM_STATE = 7,
    /* Execute custom IR3 draw bound by prior CUSTOM_STATE in this batch.
     * w[2]=vertex_count, w[3]=vertex_stride, w[4]=left|top<<16, w[5]=right|bottom<<16 */
    J250_RENDER_CUSTOM_DRAW = 8,
    /* Optional constant buffers, index buffer, and extra IR3 metadata after CUSTOM_STATE.
     * w[2]=vs_cb(0=none), w[3]=vs_const_vec4s, w[4]=fs_cb(0=none), w[5]=fs_const_vec4s,
     * w[6]=ib(0=none), w[7]=index_size(0,2,4), w[8]=index_offset,
     * w[9]=vs_total_in:8 | fs_total_in:8 | fs_bary_regid:8 | vs_psize_regid:8,
     * w[10]=prim_type:8 | instance_count:16,
     * w[11]=draw_start, w[12]=base_instance,
     * w[13]=index_min, w[14]=index_max, w[15]=index_bounds_valid(0/1) */
    J250_RENDER_CUSTOM_CONSTANTS = 9,
    /* Vertex attribute binding for CUSTOM_DRAW (up to 16 per draw).
     * w[2]=vb_buf, w[3]=offset, w[4]=stride,
     * w[5]=vfmt:8 | regid:8 | write_mask:4 | shift_cnt:5 | swap:3 | is_int:1 | per_inst:1,
     * w[6]=step_rate */
    J250_RENDER_CUSTOM_ATTR = 10,
    /* Extended varyings (4 per command, up to 16 varyings):
     * w[2]=start_idx, w[3]=count(1..4), w[4..7]=regids[0..3], w[8..11]=locs[0..3],
     * w[12]=masks (4x4b), w[13]=interp_modes (4x4b: 0=persp, 1=flat, 2=nopersp) */
    J250_RENDER_CUSTOM_VARYINGS = 11,
    /* Extended texture + sampler binding (slots 0..15):
     * w[2]=slot(0..15), w[3]=tex_alloc, w[4]=sampler_bits(min:1|mag:1|u:2|v:2|w:2|mip:1),
     * w[5]=first_mip, w[6]=mip_count, w[7]=min_lod, w[8]=max_lod, w[9]=lod_bias */
    J250_RENDER_CUSTOM_TEXTURE = 12,
    /* General blend + stencil state:
     * w[2]=enable:1|write_mask:4|rgb_src:5|rgb_dst:5|rgb_op:3|alpha_src:5|alpha_dst:5|alpha_op:3,
     * w[3..6]=constant_rgba[0..3],
     * w[7]=stencil_enable:1|func:3|fail:4|zfail:4|pass:4|ref:8|read_mask:8,
     * w[8]=write_mask:8|bf_enable:1|bf_func:3|bf_fail:4|bf_zfail:4|bf_pass:4 */
    J250_RENDER_CUSTOM_BLEND = 13,
    /* Viewport, depth bias, base vertex offset:
     * w[2]=vp_x, w[3]=vp_y, w[4]=vp_w, w[5]=vp_h, w[6]=vp_zmin_f32, w[7]=vp_zmax_f32,
     * w[8]=poly_offset_scale_f32, w[9]=poly_offset_offset_f32,
     * w[10]=(uint32_t)base_vertex_offset, w[11]=depth_clip_disable:1 | has_viewport:1 */
    J250_RENDER_CUSTOM_RASTER = 14
};

/* Each command has exactly 16 words. Words after the documented fields must
 * be zero. Texture subresources are array_index * levels + mip_level.
 * COPY_BUFFER:      opcode,size,src,dst,src_offset,dst_offset,byte_count
 * FILL_BUFFER:      opcode,size,dst,dst_offset,byte_count,value
 * COPY_TEXTURE2D:   opcode,size,src,dst,src_sub,dst_sub,src_x,src_y,dst_x,dst_y,w,h
 * CLEAR_TEXTURE2D:  opcode,size,dst,sub,x,y,w,h,value
 * COPY requires matching resource formats and forbids overlapping source
 * and destination rectangles/ranges in one subresource. FILL/CLEAR values
 * are raw little-endian pixels; 32-bit fill offsets and lengths are aligned.
 */
struct j250_render_command { uint32_t word[16]; };

#endif
