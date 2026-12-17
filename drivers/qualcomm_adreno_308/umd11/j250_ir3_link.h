/* SPDX-License-Identifier: MIT
 * Link compiled Freedreno IR3 binary metadata into A306A PM4 shader metadata.
 */
#ifndef J250_IR3_LINK_H
#define J250_IR3_LINK_H
#include "../compiler-win/src/j250_ir3_runtime.h"
#include "../project/render/raster/include/j250_a3xx_raster.h"

static inline int j250_ir3_to_raster_meta(const struct j250_ir3_binary *bin,
                                          struct j250_a3xx_shader_meta *meta)
{
    if (!bin || !meta) return 0;
    if (bin->abi_version != J250_IR3_ABI_VERSION || bin->chip_id != J250_IR3_CHIP_ID) return 0;
    if (!bin->instruction_groups || bin->instruction_groups > 512u ||
        bin->full_registers > 48u || bin->constants > 512u) return 0;

    meta->instruction_groups = bin->instruction_groups;
    meta->full_registers = bin->full_registers;
    meta->half_registers = bin->half_registers;
    meta->constant_vec4s = bin->constants;
    meta->sysval_components = bin->input_components;
    meta->total_input_components = bin->varying_components;
    meta->position_regid = bin->position_regid;
    meta->point_size_regid = bin->point_size_regid;
    meta->barycentric_regid = bin->barycentric_regid[0];
    for (uint32_t i = 0; i < 4u; ++i) {
        meta->color_regid[i] = bin->color_regid[i];
    }
    meta->depth_regid = bin->depth_regid;
    meta->varying_count = 0u;
    if (bin->stage == J250_IR3_STAGE_VERTEX) {
        uint32_t loc = 8u;
        for (uint32_t i = 0; i < bin->outputs_count && meta->varying_count < 16u; ++i) {
            if (bin->outputs[i].regid == bin->position_regid) continue;
            uint32_t idx = meta->varying_count++;
            meta->varying_regids[idx] = bin->outputs[i].regid;
            meta->varying_masks[idx] = 15u;
            meta->varying_locs[idx] = loc;
            meta->varying_interp[idx] = 0u;
            loc += 4u;
        }
    }
    meta->flags = bin->flags;
    return 1;
}

static inline void j250_ir3_link_varyings_interp(const struct j250_ir3_binary *vs,
                                                 const struct j250_ir3_binary *fs,
                                                 const uint8_t *ps_interp,
                                                 struct j250_a3xx_shader_meta *vs_meta)
{
    uint32_t idx = 0u;
    if (!vs || !fs || !vs_meta) return;
    vs_meta->varying_count = 0u;
    /* Mirror ir3_link_shaders(): walk the fragment inputs, take the packed
     * component mask and inloc from the consumer, and add the A3xx VPC_DST
     * bias of 8 (gl_Position + gl_PointSize). */
    for (uint32_t j = 0; j < fs->inputs_count && idx < 16u; ++j) {
        const struct j250_ir3_input *in = &fs->inputs[j];
        uint32_t k, interp = 0u, loc, inloc;
        if ((in->flags & J250_IR3_IN_SYSVAL) || !in->component_mask) continue;
        for (k = 0; k < vs->outputs_count; ++k)
            if (vs->outputs[k].slot == in->slot) break;
        if (k == vs->outputs_count) continue;
        inloc = in->input_location;
        loc = inloc + 8u;
        if (ps_interp) {
            /* SM4: 1=constant(flat), 2/3=linear(persp), 4/5=noperspective */
            /* Mesa VARYING_SLOT_VAR0 is 32. inloc is a packed component
             * offset, not the original SM4 input register. */
            uint32_t in_reg = in->slot - 32u;
            if (in_reg < 16u) {
                uint8_t m = ps_interp[in_reg];
                if (m == 1u) interp = 1u;
                else if (m == 4u || m == 5u) interp = 2u;
            }
        }
        vs_meta->varying_regids[idx] = vs->outputs[k].regid;
        vs_meta->varying_masks[idx] = in->component_mask & 15u;
        vs_meta->varying_locs[idx] = loc;
        vs_meta->varying_interp[idx] = interp;
        ++idx;
    }
    vs_meta->varying_count = idx;
}

/* Compact state implies XYZW with default interpolation. */
static inline int j250_ir3_needs_varying_command(const struct j250_a3xx_shader_meta *meta)
{
    if (meta->varying_count > 4u) return 1;
    for (uint32_t i = 0; i < meta->varying_count; ++i)
        if (meta->varying_masks[i] != 15u || meta->varying_interp[i]) return 1;
    return 0;
}

static inline void j250_ir3_link_varyings(const struct j250_ir3_binary *vs,
                                          const struct j250_ir3_binary *fs,
                                          struct j250_a3xx_shader_meta *vs_meta)
{
    j250_ir3_link_varyings_interp(vs, fs, NULL, vs_meta);
}

static inline uint32_t j250_ir3_pack_constants_multi(const struct j250_ir3_binary *bin,
                                                     const uint32_t * const *cb_dwords,
                                                     const uint32_t *cb_vec4s,
                                                     uint32_t num_cbs,
                                                     uint32_t *out_dwords,
                                                     uint32_t max_vec4s)
{
    uint32_t vec4s = bin ? bin->constants : 0u;
    if (!bin || !out_dwords || !vec4s || vec4s > max_vec4s) return 0u;
    for (uint32_t i = 0; i < vec4s * 4u; ++i) out_dwords[i] = 0u;
    if (cb_dwords && cb_vec4s && num_cbs) {
        for (uint32_t r = 0; r < bin->push_range_count; ++r) {
            const struct j250_ir3_push_range *pr = &bin->push_ranges[r];
            if (pr->ubo_index >= num_cbs) continue;
            const uint32_t *src = cb_dwords[pr->ubo_index];
            uint32_t app_vec4s = cb_vec4s[pr->ubo_index];
            if (!src || !app_vec4s) continue;
            uint32_t app_bytes = app_vec4s * 16u;
            uint32_t start = pr->source_start, end = pr->source_end;
            if (start >= app_bytes) continue;
            if (end > app_bytes) end = app_bytes;
            uint32_t dwords = (end - start) / 4u;
            uint32_t dst_dw = pr->constant_offset / 4u;
            uint32_t src_dw = start / 4u;
            for (uint32_t k = 0; k < dwords && dst_dw + k < vec4s * 4u; ++k) {
                out_dwords[dst_dw + k] = src[src_dw + k];
            }
        }
    }
    if (bin->immediate_words) {
        uint32_t imm_dw = bin->immediate_const_offset / 4u;
        for (uint32_t k = 0; k < bin->immediate_words && imm_dw + k < vec4s * 4u; ++k) {
            out_dwords[imm_dw + k] = bin->immediates[k];
        }
    }
    return vec4s;
}

/* Pack ir3_driver_params_vs/fs into the already-zeroed constant image at the
 * compiler-provided driver_param offset. Mirrors ir3_const.h's
 * ir3_build_driver_params_vs for direct (non-indirect) draws. */
static inline void j250_ir3_pack_driver_params(const struct j250_ir3_binary *bin,
                                               uint32_t indexed, uint32_t start,
                                               int32_t base, uint32_t first,
                                               uint32_t *out_dwords,
                                               uint32_t max_vec4s)
{
    uint32_t dwords, off;
    if (!bin || !out_dwords || !max_vec4s ||
        !(bin->flags & J250_IR3_NEEDS_DRIVER_PARAMS)) return;
    dwords = max_vec4s * 4u;
    off = bin->driver_const_offset / 4u;
    if (bin->stage == J250_IR3_STAGE_VERTEX) {
        if (off + 5u > dwords) return;
        out_dwords[off + 0u] = 0u; /* draw_id: not CP_DRAW_INDIRECT_MULTI */
        out_dwords[off + 1u] = indexed ? (uint32_t)base : start;
        out_dwords[off + 2u] = first;
        out_dwords[off + 3u] = 0u; /* vtxcnt_max: no transform feedback */
        out_dwords[off + 4u] = indexed ? 0xffffffffu : 0u;
    } else if (bin->stage == J250_IR3_STAGE_FRAGMENT) {
        if (off + 1u > dwords) return;
        out_dwords[off] = bin->subgroup_size;
    }
}

static inline uint32_t j250_ir3_pack_constants(const struct j250_ir3_binary *bin,
                                               const uint32_t *app_cb_dwords,
                                               uint32_t app_cb_vec4s,
                                               uint32_t *out_dwords,
                                               uint32_t max_vec4s)
{
    return j250_ir3_pack_constants_multi(bin, &app_cb_dwords, &app_cb_vec4s, 1u, out_dwords, max_vec4s);
}
#endif
