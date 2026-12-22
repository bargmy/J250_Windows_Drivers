/* SPDX-License-Identifier: MIT */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../j250_sm4_to_tgsi.h"
#include "../j250_ir3_link.h"

static void test_vs_lowering(void)
{
    J250Program p = {0};
    char buf[2048];
    size_t len = 0;

    p.stage = 1u;
    p.inputs[0] = 15u;
    p.inputs[1] = 15u;
    p.outputs[0] = 15u;
    p.outputs[1] = 15u;
    p.cb_rows[0] = 4u;
    p.count = 3u;

    /* DP4 o0.x, v0, cb0[0] */
    p.ins[0].op = 17u;
    p.ins[0].sources = 2u;
    p.ins[0].a[0] = (J250Operand){2u, 0u, 0u, 0u, 1u, 0u, {0}};
    p.ins[0].a[1] = (J250Operand){1u, 0u, 0u, 0xe4u, 0u, 0u, {0}};
    p.ins[0].a[2] = (J250Operand){8u, 0u, 0u, 0xe4u, 0u, 0u, {0}};

    /* MOV o1, v1 */
    p.ins[1].op = 54u;
    p.ins[1].sources = 1u;
    p.ins[1].a[0] = (J250Operand){2u, 1u, 0u, 0u, 15u, 0u, {0}};
    p.ins[1].a[1] = (J250Operand){1u, 1u, 0u, 0xe4u, 0u, 0u, {0}};

    /* RET */
    p.ins[2].op = 62u;

    assert(j250_sm4_to_tgsi(&p, buf, sizeof(buf), &len) == 1);
    assert(len > 0 && strstr(buf, "VERT\n") == buf);
    assert(strstr(buf, "DCL OUT[0], POSITION\n") != NULL);
    assert(strstr(buf, "DCL OUT[1], GENERIC[1]\n") != NULL);
    assert(strstr(buf, "DCL CONST[0][0..3]\n") != NULL);
    assert(strstr(buf, "DP4 OUT[0].x, IN[0], CONST[0][0]") != NULL);
    assert(strstr(buf, "MOV OUT[1], IN[1]") != NULL);
    assert(strstr(buf, "END\n") != NULL);

    /* Overflow rejection */
    assert(j250_sm4_to_tgsi(&p, buf, 16u, &len) == 0);
    p.gather=1;
    p.outputs[5]=15;
    assert(j250_sm4_to_tgsi(&p,buf,sizeof(buf),&len));
    assert(strstr(buf,"DCL OUT[5], GENERIC[5]")&&strstr(buf,"MOV OUT[5], IN[5]"));
    assert(!strstr(buf,"CONST["));
    assert(!j250_sm4_to_tgsi(&p,buf,16,&len));
    p.gather=0;
    p.ins[0].op=30;
    p.ins[0].a[1].mod=4;
    assert(j250_sm4_to_tgsi(&p,buf,sizeof(buf),&len));
    assert(strstr(buf,"INEG TEMP[0], IN[0]")&&strstr(buf,"UADD OUT[0].x, TEMP[0]"));
}

static void test_ps_lowering(void)
{
    J250Program p = {0};
    char buf[2048];
    size_t len = 0;

    p.stage = 2u;
    p.inputs[1] = 15u;
    p.inputs[2] = 3u;
    p.outputs[0] = 15u;
    p.sampled = 1u;
    p.resource_slot = 0u;
    p.sampler_slot = 0u;
    p.count = 3u;

    /* SAMPLE r0, v2, t0, s0 */
    p.ins[0].op = 69u;
    p.ins[0].sources = 1u;
    p.ins[0].a[2].swizzle = 0xe4u;
    p.ins[0].a[0] = (J250Operand){0u, 0u, 0u, 0u, 15u, 0u, {0}};
    p.ins[0].a[1] = (J250Operand){1u, 2u, 0u, 0xe4u, 0u, 0u, {0}};

    /* MUL_SAT o0, r0, l(0.5, 0.25, 1.0, 1.0) */
    p.ins[1].op = 56u;
    p.ins[1].sat = 1u;
    p.ins[1].sources = 2u;
    p.ins[1].a[0] = (J250Operand){2u, 0u, 0u, 0u, 15u, 0u, {0}};
    p.ins[1].a[1] = (J250Operand){0u, 0u, 0u, 0xe4u, 0u, 0u, {0}};
    p.ins[1].a[2] = (J250Operand){4u, 0u, 0u, 0xe4u, 0u, 0u, {0x3f000000u, 0x3e800000u, 0x3f800000u, 0x3f800000u}};

    /* RET */
    p.ins[2].op = 62u;

    assert(j250_sm4_to_tgsi(&p, buf, sizeof(buf), &len) == 1);
    assert(strstr(buf, "FRAG\n") == buf);
    assert(strstr(buf, "DCL SAMP[0]\n") != NULL);
    assert(strstr(buf, "DCL SVIEW[0], 2D, FLOAT\n") != NULL);
    assert(strstr(buf, "IMM FLT32 { 0x1.000000p-1, 0x1.000000p-2, 0x1.000000p+0, 0x1.000000p+0 }\n") != NULL);
    assert(strstr(buf, "TEX TEMP[0], IN[2], SAMP[0], 2D") != NULL);
    assert(!strstr(buf, "  RET") && strstr(buf, "  END\n"));
    assert(strstr(buf, "MUL_SAT OUT[0], TEMP[0], IMM[0]") != NULL);
    /* Replicate an A8 glyph's alpha into red without clobbering yzw. */
    p.ins[0].a[2].swizzle = 0xffu;
    p.position_reg=1u;
    p.inputs[0]=3u;
    p.ins[0].a[0].mask = 1u;
    assert(j250_sm4_to_tgsi(&p,buf,sizeof(buf),&len));
    assert(strstr(buf,"TEX TEMP[2], IN[2], SAMP[0], 2D\n  MOV TEMP[0].x, TEMP[2].wwww\n"));
    assert(strstr(buf,"DCL IN[0], GENERIC[0], PERSPECTIVE\n"));
    assert(strstr(buf,"DCL IN[1], POSITION\n"));
    p.ins[0].op=72u;p.ins[0].sources=2u;p.ins[0].a[3]=p.ins[0].a[1];
    p.ins[0].a[2].swizzle=0u;
    assert(j250_sm4_to_tgsi(&p,buf,sizeof(buf),&len));
    assert(strstr(buf,"TXL TEMP[2], TEMP[1], SAMP[0], 2D\n  MOV TEMP[0].x, TEMP[2].xxxx\n"));
    assert(strcmp(j250_sm4_op_to_tgsi(36u), "IMAX") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(40u), "INEG") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(41u), "SHL") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(42u), "ISHR") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(51u), "MIN") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(52u), "MAX") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(24u), "FSEQ") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(29u), "FSGE") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(49u), "FSLT") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(57u), "FSNE") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(31u), "UIF") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(68u), "RSQ") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(75u), "SQRT") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(11u), "DDX") == 0);
    assert(strcmp(j250_sm4_op_to_tgsi(12u), "DDY") == 0);
}

static void test_ir3_linkage(void)
{
    struct j250_ir3_binary bin = {0};
    struct j250_a3xx_shader_meta meta = {0};

    bin.abi_version = J250_IR3_ABI_VERSION;
    bin.chip_id = J250_IR3_CHIP_ID;
    bin.stage = J250_IR3_STAGE_VERTEX;
    bin.instruction_groups = 6u;
    bin.full_registers = 4u;
    bin.half_registers = 2u;
    bin.constants = 3u;
    bin.input_components = 0u;
    bin.varying_components = 8u;
    bin.position_regid = 0u;
    bin.outputs_count = 3u;
    bin.outputs[0].regid = 0u;
    bin.outputs[1].regid = 4u;
    bin.outputs[2].regid = 8u;
    bin.color_regid[0] = 0u;
    bin.color_regid[1] = 4u;
    bin.color_regid[2] = 252u;
    bin.color_regid[3] = 252u;
    bin.depth_regid = 252u;

    assert(j250_ir3_to_raster_meta(&bin, &meta) == 1);
    assert(meta.instruction_groups == 6u && meta.full_registers == 4u);
    assert(meta.varying_count == 2u && meta.varying_regids[0] == 4u && meta.varying_locs[0] == 8u);
    assert(meta.varying_regids[1] == 8u && meta.varying_locs[1] == 12u);
    assert(meta.color_regid[1] == 4u && meta.depth_regid == 252u);
    struct j250_ir3_binary fs={0};
    uint8_t interp[16]={0};
    bin.outputs[2].slot=37;
    fs.inputs_count=1;
    fs.inputs[0].slot=37;
    fs.inputs[0].component_mask=3;
    fs.inputs[0].input_location=0;
    interp[5]=1;
    j250_ir3_link_varyings_interp(&bin,&fs,interp,&meta);
    assert(meta.varying_count==1 && meta.varying_regids[0]==8);
    assert(meta.varying_locs[0]==8 && meta.varying_interp[0]==1);

    bin.chip_id = 0xdeadbeefu;
    assert(j250_ir3_to_raster_meta(&bin, &meta) == 0);
}

int main(void)
{
    test_vs_lowering();
    test_ps_lowering();
    test_ir3_linkage();
    puts("PASS: SM4-to-TGSI VS/PS lowering and IR3-to-A3xx metadata linkage");
    return 0;
}
