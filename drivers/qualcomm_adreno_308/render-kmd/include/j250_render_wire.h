/* SPDX-License-Identifier: MIT
 * Versioned, pointer-free private command ABI. All wire words are little-endian.
 * These records are NOT Adreno PM4 and never authorize physical addresses.
 */
#ifndef J250_RENDER_WIRE_H
#define J250_RENDER_WIRE_H
#include <stdint.h>

#define J250_RENDER_ABI_VERSION 0x00010002u
#define J250_RENDER_ROW_ALIGNMENT 128u
#define J250_RENDER_BATCH_MAGIC 0x3142524au /* JRB1 */
#define J250_RENDER_USER_ABI_VERSION 0x00020002u
#define J250_RENDER_USER_BATCH_MAGIC 0x3242524au /* JRB2 */
#define J250_RENDER_ADAPTER_MAGIC 0x3241524au /* JRA2 */
#define J250_RENDER_ADAPTER_INFO_BYTES 32u
#define J250_RENDER_MAX_ALLOCATION_LIST 128u
#define J250_RENDER_USER_COMMAND_MASK 0x0000007eu /* bit number equals opcode */
#define J250_RENDER_COMMAND_BYTES 64u
#define J250_RENDER_BATCH_HEADER_BYTES 32u
#define J250_RENDER_RESOURCE_DESC_BYTES 64u
#define J250_RENDER_MAX_COMMANDS 64u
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
    J250_RENDER_FORMAT_R32 = 7
};
static inline int j250_render_color32(uint32_t format)
{ return format==J250_RENDER_FORMAT_BGRA8 || format==J250_RENDER_FORMAT_BGRX8 || format==J250_RENDER_FORMAT_RGBA8; }
enum j250_render_bind {
    J250_RENDER_BIND_COPY_SOURCE = 0x01u,
    J250_RENDER_BIND_COPY_DESTINATION = 0x02u,
    J250_RENDER_BIND_SHADER_RESOURCE = 0x04u,
    J250_RENDER_BIND_RENDER_TARGET = 0x08u,
    J250_RENDER_BIND_DEPTH_STENCIL = 0x10u,
    J250_RENDER_BIND_VERTEX_BUFFER = 0x20u,
    J250_RENDER_BIND_INDEX_BUFFER = 0x40u,
    J250_RENDER_BIND_CONSTANT_BUFFER = 0x80u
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
    J250_RENDER_TEXTURE_VERTEX = 6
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
