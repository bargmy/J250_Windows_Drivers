/* SPDX-License-Identifier: MIT
 * Production-path integration test:
 * SM4 -> TGSI -> IR3 linkage & constant packing -> JRB1 CUSTOM_STATE/CONSTANTS/ATTR/DRAW ->
 * KMD scheduler -> A3xx PM4 raster builder (direct + GMEM restore/render/resolve).
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../j250_sm4_to_tgsi.h"
#include "../j250_ir3_link.h"
#include "../../render-kmd/include/j250_render_core.h"
#include "../../render-kmd/src/j250_render_core.c"
#include "../../project/render/raster/src/j250_a3xx_raster.c"

uint16_t _mesa_float_to_half(float f)
{
    (void)f;
    return 0u;
}

static void put32_le(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 255u);
    p[1] = (uint8_t)((v >> 8) & 255u);
    p[2] = (uint8_t)((v >> 16) & 255u);
    p[3] = (uint8_t)((v >> 24) & 255u);
}

static void encode_words(uint8_t *dst, const uint32_t *src, size_t n)
{
    for (size_t i = 0; i < n; ++i) put32_le(dst + 4u * i, src[i]);
}

static int pm4_contains_reg_val(const uint32_t *pm4, size_t n, uint32_t reg_idx, uint32_t mask, uint32_t expected)
{
    for (size_t i = 0; i + 1u < n; ++i) {
        if (pm4[i] == reg_idx && (pm4[i + 1u] & mask) == expected) return 1;
    }
    return 0;
}

static int pm4_find_draw_indx(const uint32_t *pm4, size_t n, uint32_t *draw_word, uint32_t *bytes)
{
    for (size_t i = 0; i + 2u < n; ++i) {
        if ((pm4[i] & 0x0000ff00u) == (CP_DRAW_INDX << 8) &&
            (pm4[i] & 0xc0000000u) == 0xc0000000u) {
            if (i + 5u >= n || ((pm4[i] >> 16) & 0x3fffu) != 4u) return 0;
            *draw_word = pm4[i + 2u];
            *bytes = pm4[i + 5u];
            return 1;
        }
    }
    return 0;
}

static int pm4_contains_load_const(const uint32_t *pm4, size_t n, uint32_t block, uint32_t addr)
{
    uint32_t hdr = 0xc0000000u | ((2u - 1u) << 16) | (CP_LOAD_STATE << 8);
    for (size_t i = 0; i + 2u < n; ++i) {
        if (pm4[i] == hdr &&
            ((pm4[i + 1u] >> CP_LOAD_STATE_0_STATE_BLOCK__SHIFT) & 7u) == block &&
            pm4[i + 2u] == (addr | CP_LOAD_STATE_1_STATE_TYPE(ST_CONSTANTS))) {
            return 1;
        }
    }
    return 0;
}

int main(void)
{
    /* 1. Lower SM4 VS (with CB0) & PS (with IMM) to TGSI */
    J250Program vs = {0}, ps = {0};
    char vs_tgsi[2048], ps_tgsi[2048];
    vs.stage = 1u; vs.inputs[0] = 15u; vs.inputs[1] = 15u; vs.outputs[0] = 15u; vs.outputs[1] = 15u;
    vs.cb_rows[0] = 1u; vs.count = 3u;
    vs.ins[0] = (J250Instruction){0u, 0u, 2u, 0u, 0u, {{2u,0u,0u,0u,15u,0u,{0}}, {1u,0u,0u,0xe4u,0u,0u,{0}}, {8u,0u,0u,0xe4u,0u,0u,{0}}}, 0u, 0u, 0u};
    vs.ins[1] = (J250Instruction){54u, 0u, 1u, 0u, 0u, {{2u,1u,0u,0u,15u,0u,{0}}, {1u,1u,0u,0xe4u,0u,0u,{0}}}, 0u, 0u, 0u};
    vs.ins[2] = (J250Instruction){62u, 0u, 0u, 0u, 0u, {{0}}, 0u, 0u, 0u};
    assert(j250_sm4_to_tgsi(&vs, vs_tgsi, sizeof(vs_tgsi), NULL) == 1);
    assert(strstr(vs_tgsi, "CONST[0][0]") != NULL);

    ps.stage = 2u; ps.inputs[1] = 15u; ps.outputs[0] = 15u; ps.count = 2u;
    ps.ins[0] = (J250Instruction){56u, 1u, 2u, 0u, 0u, {{2u,0u,0u,0u,15u,0u,{0}}, {1u,1u,0u,0xe4u,0u,0u,{0}}, {4u,0u,0u,0xe4u,0u,0u,{0x3f800000u,0x3f800000u,0x3f800000u,0x3f800000u}}}, 0u, 0u, 0u};
    ps.ins[1] = (J250Instruction){62u, 0u, 0u, 0u, 0u, {{0}}, 0u, 0u, 0u};
    assert(j250_sm4_to_tgsi(&ps, ps_tgsi, sizeof(ps_tgsi), NULL) == 1);
    assert(strstr(ps_tgsi, "IMM[0]") != NULL);

    /* 2. Link IR3 metadata (including barycentric regid, varying slot->inloc match, constant packing) */
    struct j250_ir3_binary vs_bin = {0}, ps_bin = {0};
    struct j250_a3xx_shader_meta vm = {0}, fm = {0};
    vs_bin.abi_version = ps_bin.abi_version = J250_IR3_ABI_VERSION;
    vs_bin.chip_id = ps_bin.chip_id = J250_IR3_CHIP_ID;
    vs_bin.stage = J250_IR3_STAGE_VERTEX; vs_bin.instruction_groups = 2u; vs_bin.full_registers = 3u;
    vs_bin.half_registers = 3u;
    vs_bin.constants = 1u; vs_bin.varying_components = 8u; vs_bin.position_regid = 0u; vs_bin.point_size_regid = 252u;
    vs_bin.inputs_count = 2u;
    vs_bin.inputs[0] = (struct j250_ir3_input){0u, 0u, 15u, 0u, 0u};
    vs_bin.inputs[1] = (struct j250_ir3_input){1u, 4u, 15u, 0u, 0u};
    vs_bin.outputs_count = 2u;
    vs_bin.outputs[0] = (struct j250_ir3_output){0u, 0u, 0u, 0u};
    vs_bin.outputs[1] = (struct j250_ir3_output){32u, 8u, 0u, 0u}; /* VARYING_SLOT_VAR0 */
    vs_bin.push_range_count = 1u;
    vs_bin.push_ranges[0] = (struct j250_ir3_push_range){0u, 0u, 0u, 16u};

    ps_bin.stage = J250_IR3_STAGE_FRAGMENT; ps_bin.instruction_groups = 3u; ps_bin.full_registers = 2u;
    ps_bin.half_registers = 5u; ps_bin.flags = J250_IR3_NEEDS_PIXEL_LOD;
    ps_bin.constants = 1u; ps_bin.varying_components = 4u; ps_bin.input_components = 2u;
    ps_bin.barycentric_regid[0] = 4u;
    ps_bin.inputs_count = 1u;
    ps_bin.inputs[0] = (struct j250_ir3_input){32u, 8u, 15u, 4u, 0u}; /* packed inloc=4, VPC_DST=12 */
    ps_bin.color_regid[0] = 0u; ps_bin.depth_regid = 252u;
    ps_bin.immediate_words = 4u; ps_bin.immediate_const_offset = 0u;
    ps_bin.immediates[0] = ps_bin.immediates[1] = ps_bin.immediates[2] = ps_bin.immediates[3] = 0x3f800000u;

    assert(j250_ir3_to_raster_meta(&vs_bin, &vm) == 1);
    assert(j250_ir3_to_raster_meta(&ps_bin, &fm) == 1);
    j250_ir3_link_varyings(&vs_bin, &ps_bin, &vm);
    assert(vm.varying_count == 1u && vm.varying_regids[0] == 8u && vm.varying_locs[0] == 12u);
    assert(vm.varying_masks[0] == 15u);
    assert(!j250_ir3_needs_varying_command(&vm));
    assert(vm.half_registers == 3u && fm.half_registers == 5u);
    assert(fm.flags & J250_IR3_NEEDS_PIXEL_LOD);
    assert(fm.barycentric_regid == 4u);

    uint32_t app_cb[4] = {0x3f800000u, 0x40000000u, 0x40400000u, 0x40800000u};
    uint32_t packed_vs_cb[4] = {0}, packed_fs_cb[4] = {0};
    assert(j250_ir3_pack_constants(&vs_bin, app_cb, 1u, packed_vs_cb, 4u) == 1u);
    assert(packed_vs_cb[0] == 0x3f800000u && packed_vs_cb[3] == 0x40800000u);
    assert(j250_ir3_pack_constants(&ps_bin, NULL, 0u, packed_fs_cb, 4u) == 1u);
    assert(packed_fs_cb[0] == 0x3f800000u);

    /* Driver params live at the compiler-provided constant offset. */
    {
        struct j250_ir3_binary dp = {0};
        uint32_t dpout[12] = {0};
        dp.stage = J250_IR3_STAGE_VERTEX;
        dp.constants = 3u;
        dp.driver_const_offset = 16u;
        dp.flags = J250_IR3_NEEDS_DRIVER_PARAMS;
        j250_ir3_pack_driver_params(&dp, 1u, 3u, -2, 5u, dpout, 3u);
        assert(dpout[4] == 0u && dpout[5] == (uint32_t)-2 && dpout[6] == 5u);
        assert(dpout[7] == 0u && dpout[8] == 0xffffffffu);
        memset(dpout, 0, sizeof(dpout));
        j250_ir3_pack_driver_params(&dp, 0u, 7u, 0, 5u, dpout, 3u);
        assert(dpout[5] == 7u && dpout[8] == 0u);
        dp.stage = J250_IR3_STAGE_FRAGMENT;
        dp.constants = 1u;
        dp.driver_const_offset = 0u;
        dp.subgroup_size = 16u;
        memset(dpout, 0, sizeof(dpout));
        j250_ir3_pack_driver_params(&dp, 0u, 0u, 0, 0u, dpout, 1u);
        assert(dpout[0] == 16u);
    }

    /* 3. Create KMD resources and submit CUSTOM_STATE + CUSTOM_CONSTANTS + 2 CUSTOM_ATTR + CUSTOM_DRAW */
    static struct j250_resource_manager rm;
    static struct j250_render_scheduler sched;
    assert(j250_rm_init(&rm, 0x00400000u, 4096u) == J250_RENDER_OK);
    assert(j250_sched_init(&sched, &rm) == J250_RENDER_OK);

    uint32_t rt_h = 0, vs_h = 0, fs_h = 0, vb_h = 0, vcb_h = 0, fcb_h = 0, ib_h = 0;
    uint8_t desc_bytes[64];
    uint32_t rt_desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D, J250_RENDER_FORMAT_BGRA8,
                            540u, 960u, 1u, 1u, J250_RENDER_BIND_RENDER_TARGET | J250_RENDER_BIND_SHADER_RESOURCE, 0u};
    encode_words(desc_bytes, rt_desc, 16u);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &rt_h) == J250_RENDER_OK);

    uint32_t sh_desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW,
                            0u, 0u, 0u, 0u, J250_RENDER_BIND_SHADER_BINARY, 128u};
    encode_words(desc_bytes, sh_desc, 16u);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &vs_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &fs_h) == J250_RENDER_OK);

    uint32_t vb_desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW,
                            0u, 0u, 0u, 0u, J250_RENDER_BIND_VERTEX_BUFFER, 96u};
    encode_words(desc_bytes, vb_desc, 16u);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &vb_h) == J250_RENDER_OK);

    uint32_t cb_desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW,
                            0u, 0u, 0u, 0u, J250_RENDER_BIND_CONSTANT_BUFFER, 64u};
    encode_words(desc_bytes, cb_desc, 16u);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &vcb_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &fcb_h) == J250_RENDER_OK);

    uint32_t ib_desc[16] = {64u, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW,
                            0u, 0u, 0u, 0u, J250_RENDER_BIND_INDEX_BUFFER, 32u};
    encode_words(desc_bytes, ib_desc, 16u);
    assert(j250_rm_create(&rm, 1u, desc_bytes, 64u, &ib_h) == J250_RENDER_OK);

    uint8_t wire[32u + 5u * 64u];
    uint32_t hdr[8] = {J250_RENDER_BATCH_MAGIC, J250_RENDER_ABI_VERSION, sizeof(wire), 5u, 1u, 0u, 0u, 0u};
    uint32_t c0[16] = {
        J250_RENDER_CUSTOM_STATE, 64u, rt_h, 0u, vs_h, fs_h, 0u, 0u,
        64u, 128u,
        (vm.instruction_groups & 1023u) | ((vm.full_registers & 63u) << 10) | ((vm.constant_vec4s & 1023u) << 16) | ((vm.varying_count & 7u) << 26),
        (fm.instruction_groups & 1023u) | ((fm.full_registers & 63u) << 10) | ((fm.constant_vec4s & 1023u) << 16) | ((fm.sysval_components & 63u) << 26),
        (vm.position_regid & 255u) | ((fm.color_regid[0] & 255u) << 8) | ((fm.depth_regid & 255u) << 16),
        vm.varying_regids[0], vm.varying_locs[0], 6u << 2
    };
    uint32_t c1[16] = {
        J250_RENDER_CUSTOM_CONSTANTS, 64u, vcb_h, 1u, fcb_h, 1u, ib_h, 2u, 0u,
        (vm.total_input_components & 255u) | ((fm.total_input_components & 255u) << 8) |
        ((fm.barycentric_regid & 255u) << 16) | ((vm.point_size_regid & 255u) << 24),
        4u | (1u << 8)
    };
    uint32_t c2[16] = {
        J250_RENDER_CUSTOM_ATTR, 64u, vb_h, 0u, 20u,
        (64u) | (0u << 8) | (15u << 16) | (12u << 20) | (1u << 25), 0u
    };
    uint32_t c3[16] = {
        J250_RENDER_CUSTOM_ATTR, 64u, vb_h, 12u, 20u,
        (52u) | (4u << 8) | (3u << 16) | (8u << 20) | (1u << 25), 0u
    };
    uint32_t c4[16] = {J250_RENDER_CUSTOM_DRAW, 64u, 3u, 20u, 0u, 0u};
    encode_words(wire, hdr, 8u);
    encode_words(wire + 32u, c0, 16u);
    encode_words(wire + 96u, c1, 16u);
    encode_words(wire + 160u, c2, 16u);
    encode_words(wire + 224u, c3, 16u);
    encode_words(wire + 288u, c4, 16u);

    assert(j250_sched_submit(&sched, 1u, 1u, 1u, wire, sizeof(wire)) == J250_RENDER_OK);
    const struct j250_render_job *job = NULL;
    assert(j250_sched_begin(&sched, &job) == J250_RENDER_OK);
    assert(job && job->reference_count == 7u && job->command_count == 5u);
    assert(j250_sched_complete(&sched, 1u, 1u, J250_RENDER_OK) == J250_RENDER_OK);

    /* Two quads share bindings. Validate the second index range before
     * accepting either draw, and retain each allocation only once. */
    uint8_t grouped[32u + 7u * 64u];
    memcpy(grouped,wire,sizeof(wire));
    hdr[2]=sizeof(grouped);hdr[3]=7u;
    encode_words(grouped,hdr,8u);
    c4[2]=6u;
    encode_words(grouped+288u,c4,16u);
    c1[8]=24u;
    encode_words(grouped+352u,c1,16u);
    encode_words(grouped+416u,c4,16u);
    assert(j250_sched_submit(&sched,1u,1u,2u,grouped,sizeof(grouped))==J250_RENDER_INVALID);
    c1[8]=12u;
    encode_words(grouped+352u,c1,16u);
    assert(j250_sched_submit(&sched,1u,1u,2u,grouped,sizeof(grouped))==J250_RENDER_OK);
    assert(j250_sched_begin(&sched,&job)==J250_RENDER_OK);
    assert(job->reference_count==7u && job->command_count==7u);
    assert(job->command[1].word[8]==0u && job->command[5].word[8]==12u);
    assert(j250_sched_complete(&sched,1u,2u,J250_RENDER_OK)==J250_RENDER_OK);

    /* 4. Build real PM4 via j250_a3xx_build_draw and verify constants, VFD, indexed draw, varyings */
    struct j250_a3xx_draw dr = {0};
    dr.chip_id = 0x03000620u;
    dr.target_address = 0x20000000u;
    dr.width = 540u; dr.height = 960u; dr.pitch = 540u * 4u + 16u; /* 2176, 128-byte aligned */
    dr.target_bytes = dr.pitch * dr.height;
    dr.color_layout = J250_A3XX_BGRA8;
    dr.vs_address = 0x21000000u; dr.vs_bytes = 64u;
    dr.fs_address = 0x21001000u; dr.fs_bytes = 128u;
    dr.vs_private_address = 0x22000000u; dr.fs_private_address = 0x22002000u; dr.private_bytes = 8192u;
    dr.custom_shaders = 1u; dr.vs_meta = vm; dr.fs_meta = fm;
    dr.vs_const_address = 0x23000000u; dr.vs_const_vec4s = 1u;
    dr.fs_const_address = 0x23001000u; dr.fs_const_vec4s = 1u;
    dr.index_address = 0x24000000u; dr.index_bytes = 32u; dr.index_size = 2u;
    dr.index_min = 0u; dr.index_max = 2u; dr.index_bounds_valid = 1u;
    dr.base_vertex_offset = 5; dr.draw_start = 1u; dr.base_instance = 3u;
    dr.vertex_count = 3u; dr.prim_type = DI_PT_TRILIST; dr.instance_count = 4u;
    dr.vtx_attr_count = 2u;
    dr.vtx_attrs[0] = (struct j250_a3xx_vtx_attr){0x12000000u, 20u, VFMT_32_32_32_FLOAT, 0u, 15u, 12u, WZYX, 0u, 0u, 0u};
    dr.vtx_attrs[1] = (struct j250_a3xx_vtx_attr){0x1200000cu, 20u, VFMT_32_32_FLOAT, 4u, 3u, 8u, WZYX, 0u, 0u, 0u};
    dr.regions[0] = (struct j250_a3xx_raster_region){dr.target_address, dr.target_bytes, 2u};
    dr.regions[1] = (struct j250_a3xx_raster_region){0x12000000u, 4096u, 1u};
    dr.regions[2] = (struct j250_a3xx_raster_region){dr.vs_address, 8192u, 1u};
    dr.regions[3] = (struct j250_a3xx_raster_region){dr.vs_private_address, 16384u, 3u};
    dr.regions[4] = (struct j250_a3xx_raster_region){dr.vs_const_address, 8192u, 1u};
    dr.regions[5] = (struct j250_a3xx_raster_region){dr.index_address, 4096u, 1u};
    dr.region_count = 6u;

    uint32_t pm4[J250_A3XX_RASTER_WORDS] = {0};
    size_t written = 0;
    assert(j250_a3xx_build_draw(&dr, pm4, J250_A3XX_RASTER_WORDS, &written) == J250_A3XX_RASTER_OK);
    assert(pm4_contains_load_const(pm4, written, SB_VERT_SHADER, dr.vs_const_address));
    assert(pm4_contains_load_const(pm4, written, SB_FRAG_SHADER, dr.fs_const_address));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_HLSQ_CONTROL_3_REG, 0xffu, 4u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VPC_ATTR, 0xffu, 4u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VFD_FETCH_INSTR_1(1), 0xffffffffu, 0x1200000cu));

    /* Instanced, biased indexed draw: real bounds + start instance. */
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VFD_INDEX_MIN, 0xffffffffu, 5u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VFD_INDEX_MAX, 0xffffffffu, 7u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VFD_INSTANCEID_OFFSET, 0xffffffffu, 3u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_VFD_INDEX_OFFSET, 0xffffffffu, 5u));
    uint32_t draw_word = 0;
    uint32_t bytes = 0;
    assert(pm4_find_draw_indx(pm4, written, &draw_word, &bytes));
    assert(bytes == 6u); /* Three 16-bit indices, reused across four instances. */
    assert((draw_word & 0x3fu) == DI_PT_TRILIST);
    assert(((draw_word >> 6) & 3u) == DI_SRC_SEL_DMA);
    assert(draw_word & CP_DRAW_INDX_1_PRE_DRAW_INITIATOR_ENABLE);
    assert(((draw_word >> 24) & 0xffu) == 3u); /* instance_count-1 */

    /* A constant-color PS consumes no interpolants. The PC stride and VPC
     * input count are both zero; the VS must not export a dummy color. */
    {
        struct j250_a3xx_draw flat=dr;
        uint32_t stream[J250_A3XX_RASTER_WORDS];
        size_t used=0;
        flat.vs_meta.varying_count=0;
        flat.fs_meta.total_input_components=0;
        flat.fs_meta.barycentric_regid=252;
        flat.depth.format=1;
        flat.depth.pitch=flat.pitch;
        flat.depth.address=0x50000000u;
        flat.depth.bytes=flat.target_bytes;
        flat.depth.test_enable=0;
        flat.depth.write_enable=1;
        flat.depth.stencil_enable=1;
        flat.regions[flat.region_count++]=(struct j250_a3xx_raster_region){
            flat.depth.address,flat.depth.bytes,3u};
        assert(j250_a3xx_build_draw(&flat,stream,J250_A3XX_RASTER_WORDS,&used)==J250_A3XX_RASTER_OK);
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_SP_VS_PARAM_REG,
                                    A3XX_SP_VS_PARAM_REG_TOTALVSOUTVAR__MASK,0));
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_GRAS_CL_CLIP_CNTL,
                                    A3XX_GRAS_CL_CLIP_CNTL_IJ_PERSP_CENTER,0));
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_RB_DEPTH_CONTROL,
                                    A3XX_RB_DEPTH_CONTROL_Z_WRITE_ENABLE,0));
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_RB_STENCIL_CONTROL,
                                    A3XX_RB_STENCIL_CONTROL_STENCIL_ENABLE,1));
    }
    /* CompServer's two-component TEXCOORD must not become XYZW. */
    {
        struct j250_a3xx_draw uv=dr;
        struct j250_ir3_binary ps=ps_bin;
        uint32_t stream[J250_A3XX_RASTER_WORDS];
        size_t used=0;
        ps.inputs[0].component_mask=3u;
        ps.inputs[0].input_location=0u;
        ps.varying_components=2u;
        j250_ir3_link_varyings(&vs_bin,&ps,&uv.vs_meta);
        assert(j250_ir3_needs_varying_command(&uv.vs_meta));
        assert(j250_ir3_to_raster_meta(&ps,&uv.fs_meta));
        assert(j250_a3xx_build_draw(&uv,stream,J250_A3XX_RASTER_WORDS,&used)==J250_A3XX_RASTER_OK);
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_SP_VS_OUT_REG(0),0x1fffu,0x608u));
        assert(pm4_contains_reg_val(stream,used,REG_A3XX_VPC_ATTR,0xffu,2u));
    }

    /* fd3_program.c shader-state fields. */
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_VS_CTRL_REG0,
        A3XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT__MASK,
        A3XX_SP_VS_CTRL_REG0_HALFREGFOOTPRINT(3u)));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_FS_CTRL_REG0,
        A3XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT__MASK,
        A3XX_SP_FS_CTRL_REG0_HALFREGFOOTPRINT(5u)));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_FS_CTRL_REG0,
        A3XX_SP_FS_CTRL_REG0_PIXLODENABLE,
        A3XX_SP_FS_CTRL_REG0_PIXLODENABLE));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_FS_CTRL_REG1,
        A3XX_SP_FS_CTRL_REG1_CONSTFOOTPRINT__MASK, 0u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_SP_CTRL_REG,
        A3XX_SP_SP_CTRL_REG_CONSTMODE__MASK, 0u));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_FS_OBJ_OFFSET_REG,
        A3XX_SP_FS_OBJ_OFFSET_REG_CONSTOBJECTOFFSET__MASK,
        A3XX_SP_FS_OBJ_OFFSET_REG_CONSTOBJECTOFFSET(128u)));
    assert(pm4_contains_reg_val(pm4, written, REG_A3XX_SP_FS_OBJ_OFFSET_REG,
        A3XX_SP_FS_OBJ_OFFSET_REG_SHADEROBJOFFSET__MASK,
        A3XX_SP_FS_OBJ_OFFSET_REG_SHADEROBJOFFSET(125u)));

    /* 5. Verify GMEM restore pass sets ENABLE_GMEM */
    struct j250_a3xx_gmem_draw gd = {0};
    gd.scene.draw = dr;
    gd.scene.draw.blend = 1u;
    gd.scene.draw.regions[0].access = 3u;
    gd.restore_vs_address = 0x21000200u; gd.restore_fs_address = 0x21000400u;
    gd.resolve_vs_address = 0x21000600u; gd.resolve_fs_address = 0x21000800u;
    gd.auxiliary_vertex_address = 0x21000a00u;
    uint32_t gmem_pm4[J250_A3XX_GMEM_WORDS] = {0};
    size_t gmem_written = 0;
    assert(j250_a3xx_build_gmem_draw(&gd, gmem_pm4, J250_A3XX_GMEM_WORDS, &gmem_written) == J250_A3XX_RASTER_OK);
    assert(pm4_contains_reg_val(gmem_pm4, gmem_written, REG_A3XX_RB_RENDER_CONTROL,
                                A3XX_RB_RENDER_CONTROL_ENABLE_GMEM, A3XX_RB_RENDER_CONTROL_ENABLE_GMEM));

    puts("PASS: real SM4->TGSI->IR3 linkage/constants -> JRB1 -> KMD -> A3xx PM4 & GMEM restore");
    return 0;
}
