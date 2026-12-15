/* SPDX-License-Identifier: MIT */
#ifndef J250_IR3_RUNTIME_H
#define J250_IR3_RUNTIME_H
#include <stddef.h>
#include <stdint.h>
#include "j250_d3d9_shader.h"
#define J250_IR3_ABI_VERSION 1u
#define J250_IR3_CHIP_ID 0x03000620u
#define J250_IR3_STAGE_VERTEX 0u
#define J250_IR3_STAGE_FRAGMENT 4u
#define J250_IR3_MAX_IO 34u
#define J250_IR3_MAX_PUSH_RANGES 32u
#define J250_IR3_MAX_IMMEDIATE_WORDS 2048u
#define J250_IR3_INVALID_REGID 252u
enum j250_ir3_input_flags {
    J250_IR3_IN_SYSVAL=1u, J250_IR3_IN_BARYCENTRIC=2u,
    J250_IR3_IN_RASTERFLAT=4u, J250_IR3_IN_HALF=8u, J250_IR3_IN_FLAT=16u
};
enum j250_ir3_variant_flags {
    J250_IR3_WRITES_POSITION=1u, J250_IR3_WRITES_SAMPLE_MASK=2u,
    J250_IR3_WRITES_POINT_SIZE=4u, J250_IR3_WRITES_VIEWPORT=8u,
    J250_IR3_WRITES_STENCIL=16u, J250_IR3_NEEDS_PIXEL_LOD=32u,
    J250_IR3_NEEDS_FULL_QUAD=64u, J250_IR3_NEEDS_DRIVER_PARAMS=128u,
    J250_IR3_NO_EARLY_Z=256u, J250_IR3_HAS_KILL=512u,
    J250_IR3_FRAGMENT_FACE=1024u, J250_IR3_COLOR0_MRT=2048u,
    J250_IR3_PRIVATE_PER_WAVE=4096u, J250_IR3_DOUBLE_THREADSIZE=8192u
};
/* Slot namespaces are the pinned Mesa24.3 shader_enums.h values: VS input
 * gl_vert_attrib, VS output/FS input gl_varying_slot, FS output gl_frag_result,
 * and gl_system_value when IN_SYSVAL is set. regid counts scalar lanes. */
struct j250_ir3_input {
    uint32_t slot, regid, component_mask, input_location, flags;
};
struct j250_ir3_output {
    uint32_t slot, regid, view, half;
};
/* All offsets and lengths here are BYTES, matching ir3_ubo_range. */
struct j250_ir3_push_range {
    uint32_t ubo_index, constant_offset, source_start, source_end;
};
struct j250_ir3_driver_ubo { int32_t index; uint32_t bytes; };
struct j250_ir3_binary {
    uint32_t abi_version, structure_bytes, chip_id;
    uint32_t *words;
    uint32_t bytes, stage, instruction_groups, full_registers, half_registers;
    uint32_t constants, samplers, varying_components, input_components; /* constants:vec4; input_components:sysvals */
    uint32_t instruction_dwords, instruction_count, flags;
    uint32_t branch_depth, loop_count, private_bytes, subgroup_size;
    uint32_t hardware_thread_quads; /* A3xx graphics convention: VS2, FS4. */
    uint32_t inputs_count, outputs_count, varying_count, fragcoord_component_mask;
    struct j250_ir3_input inputs[J250_IR3_MAX_IO];
    struct j250_ir3_output outputs[J250_IR3_MAX_IO];
    uint32_t position_regid, point_size_regid, color_regid[8], depth_regid;
    uint32_t barycentric_regid[7], fragcoord_regid, front_face_regid;
    uint32_t num_ubos, num_app_ubos, num_driver_params;
    uint32_t constant_data_offset, constant_data_bytes;
    uint32_t ubo_const_offset, driver_const_offset, immediate_const_offset; /* bytes */
    uint32_t primitive_map_const_offset, primitive_param_const_offset;
    uint32_t immediate_words; /* allocated words including upstream vec4 padding */
    uint32_t immediates[J250_IR3_MAX_IMMEDIATE_WORDS];
    uint32_t push_range_count, push_bytes;
    struct j250_ir3_push_range push_ranges[J250_IR3_MAX_PUSH_RANGES];
    struct j250_ir3_driver_ubo constants_ubo, driver_params_ubo;
    struct j250_ir3_driver_ubo primitive_map_ubo, primitive_params_ubo;
    /* Set only when copy_metadata validated that every exported field fits the
     * A3xx encodings consumed by the raster/link path and all unsupported
     * resource classes were rejected. Zero on failure or unsupported input. */
    uint32_t pipeline_ready;
};
/* Compilation is real TGSI -> NIR -> IR3, for A306A only. The Windows DLL
 * serializes compiler calls internally. The host verification library requires
 * caller serialization while Mesa's global initialization is shared.
 * Input text has an explicit byte bound and must have no interior NUL.
 * Output machine code is not a kernel authorization or D3D capability claim.
 */
int j250_ir3_compile_tgsi(const char *text,size_t bytes,struct j250_ir3_binary *out);
/* Real bounded D3D9 decoder/emitter followed by the same Mesa compiler.
 * The returned words are owned by this DLL, read-only to the consumer, and
 * released only with binary_free. All other result fields are inline values.
 * Failure zeros the result. Decode/lower failures populate frontend_error;
 * compiler failures leave its status OK and return a nonzero function status.
 * Callers may separately retain decoded IR for shader-local constant overrides.
 * Caller supplies a fresh/zeroed result: compilation does not free an old one.
 */
int j250_ir3_compile_d3d9(const void *bytes,size_t size,
    struct j250_ir3_binary *out,struct j250_d3d9_error *frontend_error);
void j250_ir3_binary_free(struct j250_ir3_binary *out);
#endif
