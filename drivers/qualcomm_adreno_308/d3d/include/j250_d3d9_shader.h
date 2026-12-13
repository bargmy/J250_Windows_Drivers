/* SPDX-License-Identifier: MIT
 * Bounded D3D9 SM2/SM3 token frontend. This is not a D3D UMD or GPU compiler.
 * Copyright (c) 2026 J250F contributors.
 */
#ifndef J250_D3D9_SHADER_H
#define J250_D3D9_SHADER_H
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define J250_D3D9_MAX_WORDS 65536u
#define J250_D3D9_MAX_INSTRUCTIONS 4096u
#define J250_D3D9_MAX_NESTING 64u
#define J250_D3D9_MAX_FUNCTIONS 64u
#define J250_D3D9_NO_TARGET UINT32_MAX
#define J250_D3D9_FLOAT_CONSTANTS 256u
#define J250_D3D9_INT_CONSTANTS 16u
#define J250_D3D9_BOOL_CONSTANTS 16u
#define J250_D3D9_CONSTANT_SLOTS 288u

enum j250_d3d9_status {
    J250_D3D9_OK = 0, J250_D3D9_INVALID_ARGUMENT,
    J250_D3D9_UNSUPPORTED_VERSION, J250_D3D9_TRUNCATED,
    J250_D3D9_INVALID_TOKEN, J250_D3D9_UNSUPPORTED_OPCODE,
    J250_D3D9_INVALID_OPERAND, J250_D3D9_INVALID_FLOW,
    J250_D3D9_LIMIT, J250_D3D9_OUTPUT_TOO_SMALL,
    J250_D3D9_UNSUPPORTED_FEATURE
};
enum j250_d3d9_stage { J250_D3D9_VERTEX = 0, J250_D3D9_PIXEL = 1 };
enum j250_d3d9_value_type {
    J250_D3D9_FLOAT4 = 0, J250_D3D9_INT4, J250_D3D9_BOOL,
    J250_D3D9_SAMPLER, J250_D3D9_LABEL
};
/* Values deliberately match the documented D3D9 register encoding. */
enum j250_d3d9_register_file {
    J250_D3D9_REG_TEMP=0, J250_D3D9_REG_INPUT=1, J250_D3D9_REG_CONST=2,
    J250_D3D9_REG_ADDR_TEXTURE=3, J250_D3D9_REG_RASTOUT=4,
    J250_D3D9_REG_ATTROUT=5, J250_D3D9_REG_OUTPUT=6,
    J250_D3D9_REG_INT=7, J250_D3D9_REG_COLOR=8, J250_D3D9_REG_DEPTH=9,
    J250_D3D9_REG_SAMPLER=10, J250_D3D9_REG_CONST2=11,
    J250_D3D9_REG_CONST3=12, J250_D3D9_REG_CONST4=13,
    J250_D3D9_REG_BOOL=14, J250_D3D9_REG_LOOP=15,
    J250_D3D9_REG_TEMP16=16, J250_D3D9_REG_MISC=17,
    J250_D3D9_REG_LABEL=18, J250_D3D9_REG_PREDICATE=19
};
enum j250_d3d9_feature {
    J250_D3D9_F_TEXTURE=1u, J250_D3D9_F_DERIVATIVE=2u,
    J250_D3D9_F_FLOW=4u, J250_D3D9_F_CALL=8u,
    J250_D3D9_F_RELATIVE=16u, J250_D3D9_F_PREDICATE=32u
};
struct j250_d3d9_operand {
    uint32_t token;
    uint32_t relative_token;
    uint16_t index;
    uint8_t file, value_type;
    uint8_t swizzle[4];
    uint8_t write_mask, modifier, relative, relative_file;
    uint8_t relative_component, reserved[3];
};
struct j250_d3d9_instruction {
    uint32_t token_offset, token_count;
    uint32_t target; /* resolved IF/ELSE/loop/break/call successor, else NO_TARGET */
    uint16_t opcode;
    uint8_t controls, has_destination, source_count, predicated;
    uint8_t declaration_usage, declaration_index, sampler_dimension, immediate_count;
    struct j250_d3d9_operand destination, predicate, source[4];
    uint32_t immediate[4]; /* raw IEEE754/int/bool words: no conversion loss */
};
struct j250_d3d9_program {
    struct j250_d3d9_instruction *instructions;
    uint32_t capacity;
    uint32_t count; /* zero on ANY failure; partially written storage is invalid */
    uint32_t features, consumed_words;
    uint16_t sampler_mask;
    uint8_t stage, major, minor, reserved;
};
struct j250_d3d9_error {
    enum j250_d3d9_status status;
    uint32_t token_offset;
    uint16_t opcode;
    uint16_t reserved;
};
/* Raw words preserve IEEE754 values and signed integer bits without host FP.
 * Boolean inputs may be any nonzero Win32 BOOL; preparation normalizes to 1.
 * The generated TGSI contract maps float constants to slots 0..255, int4 to
 * 256..271, and replicated bool vectors to 272..287. Shader-local DEF/DEFI/DEFB
 * override runtime values, including accesses through a0/aL relative indexing.
 */
struct j250_d3d9_runtime_constants {
    uint32_t floating[J250_D3D9_FLOAT_CONSTANTS][4];
    uint32_t integer[J250_D3D9_INT_CONSTANTS][4];
    uint32_t boolean[J250_D3D9_BOOL_CONSTANTS];
};
/* Output has exactly J250_D3D9_CONSTANT_SLOTS*4 words and must not overlap the
 * runtime or decoded instruction storage. Invalid input leaves output intact.
 * This CPU preparation helper allocates nothing and does not submit GPU work.
 */
enum j250_d3d9_status j250_d3d9_prepare_constants(
    const struct j250_d3d9_program *program,
    const struct j250_d3d9_runtime_constants *runtime,
    uint32_t output[J250_D3D9_CONSTANT_SLOTS][4],
    struct j250_d3d9_error *error);
/* Explicit byte bound, unaligned LE input supported; requires END at the exact
 * buffer end. Comments are bounded and skipped. Input/output must not overlap.
 * Caller owns storage and lifetime. No allocation, callbacks or GPU access.
 * Validates structural IR invariants, not the complete Microsoft shader
 * conformance rules. Runtime validation + backend capability checks remain
 * necessary. Success must NEVER be used to advertise a D3D feature level.
 */
enum j250_d3d9_status j250_d3d9_decode(const void *bytes, size_t size,
    struct j250_d3d9_program *program, struct j250_d3d9_error *error);
/* A backend must explicitly list opcodes AND features it really implements.
 * Empty masks reject every instruction. This does not validate GPU resources.
 */
enum j250_d3d9_status j250_d3d9_check_backend(
    const struct j250_d3d9_program *program, const uint32_t opcode_bits[4],
    uint32_t feature_bits, struct j250_d3d9_error *error);
const char *j250_d3d9_status_name(enum j250_d3d9_status status);
/* Deterministic, bounded TGSI lowering. Exact supported operations
 * and IO semantics are documented in README.md. Rejected forms yield no text.
 * required includes the terminating NUL; NULL,0 performs a sizing pass.
 * The result is compiler input, not a promise of D3D conformance or GPU safety.
 */
enum j250_d3d9_status j250_d3d9_emit_tgsi(
    const struct j250_d3d9_program *program, char *text, size_t capacity,
    size_t *required, struct j250_d3d9_error *error);
#ifdef __cplusplus
}
#endif
#endif
