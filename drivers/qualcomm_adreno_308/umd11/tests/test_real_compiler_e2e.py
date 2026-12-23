#!/usr/bin/env python3
"""Genuine end-to-end compiler + UMD linkage + KMD + A3xx PM4 test.

No fabricated shader metadata: parses fxc-compiled DXBC shaders, lowers via
j250_program + j250_sm4_to_tgsi, compiles with the real ARM32 adreno308_compiler.dll
under Unicorn, and feeds the resulting j250_ir3_binary into KMD + A3xx PM4.
"""
import ctypes
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

if os.name != 'nt':
    _orig_cdll = ctypes.CDLL
    def _linux_cdll(name, *args, **kwargs):
        if name == 'ucrtbase.dll':
            return _orig_cdll('libc.so.6', *args, **kwargs)
        return _orig_cdll(name, *args, **kwargs)
    ctypes.CDLL = _linux_cdll

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'compiler-win/tools'))
from test_local import ArmCompilerMachine, ARM_RESULT_BYTES


def extract_dxbc_shdr(cso_bytes: bytes) -> bytes:
    assert cso_bytes[:4] == b'DXBC'
    chunk_count = struct.unpack_from('<I', cso_bytes, 28)[0]
    offsets = struct.unpack_from(f'<{chunk_count}I', cso_bytes, 32)
    for off in offsets:
        tag, size = struct.unpack_from('<4sI', cso_bytes, off)
        if tag in (b'SHDR', b'SHEX'):
            return cso_bytes[off + 8:off + 8 + size]
    raise RuntimeError('No SHDR/SHEX chunk in DXBC')


SM4_TO_TGSI_C = r'''
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include "j250_sm4_to_tgsi.h"

int main(int argc, char **argv) {
    if (argc != 4) return 1;
    uint32_t stage = (uint32_t)atoi(argv[1]);
    FILE *f = fopen(argv[2], "rb");
    if (!f) return 2;
    uint32_t words[4096];
    size_t n = fread(words, 4, 4096, f);
    fclose(f);
    J250Program p;
    if (!j250_program(&p, words, (uint32_t)n, stage)) {
        fprintf(stderr, "j250_program failed for stage %u\n", stage);
        return 3;
    }
    char tgsi[32768];
    size_t len = 0;
    if (!j250_sm4_to_tgsi(&p, tgsi, sizeof(tgsi), &len)) {
        fprintf(stderr, "j250_sm4_to_tgsi failed for stage %u\n", stage);
        return 4;
    }
    FILE *out = fopen(argv[3], "wb");
    if (!out) return 5;
    fwrite(tgsi, 1, len, out);
    fclose(out);
    return 0;
}
'''

E2E_PM4_C = r'''
#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "j250_ir3_link.h"
#include "j250_render_core.h"
#include "j250_render_core.c"
#include "j250_a3xx_raster.c"

uint16_t _mesa_float_to_half(float f) { (void)f; return 0u; }

static void load_bin(const char *meta_path, const char *isa_path,
                     struct j250_ir3_binary *bin, uint8_t *isa_buf, size_t *isa_len) {
    /* ARM32 pointers occupy four bytes, even on a 64-bit test host. */
    const size_t payload = offsetof(struct j250_ir3_binary, bytes);
    uint8_t raw[16 + offsetof(struct j250_ir3_binary, pipeline_ready)
                + sizeof(bin->pipeline_ready) - offsetof(struct j250_ir3_binary, bytes)];
    FILE *fm = fopen(meta_path, "rb");
    assert(fm != NULL);
    size_t n = fread(raw, 1, sizeof(raw), fm);
    assert(n == sizeof(raw) && fgetc(fm) == EOF && !ferror(fm));
    fclose(fm);
    memset(bin, 0, sizeof(*bin));
    memcpy(bin, raw, 12u);
    assert(bin->structure_bytes == n);
    memcpy((uint8_t *)bin + payload, raw + 16u, n - 16u);
    FILE *fi = fopen(isa_path, "rb");
    assert(fi != NULL);
    *isa_len = fread(isa_buf, 1, 8192, fi);
    assert(*isa_len == bin->bytes && fgetc(fi) == EOF && !ferror(fi));
    fclose(fi);
    bin->words = (uint32_t *)isa_buf;
    assert(*isa_len > 0 && (*isa_len % 8u) == 0);
}

int main(int argc, char **argv) {
    assert(argc == 5);
    struct j250_ir3_binary vs_bin, ps_bin;
    _Alignas(uint32_t) uint8_t vs_isa[8192], ps_isa[8192];
    size_t vs_isa_len = 0, ps_isa_len = 0;
    load_bin(argv[1], argv[2], &vs_bin, vs_isa, &vs_isa_len);
    load_bin(argv[3], argv[4], &ps_bin, ps_isa, &ps_isa_len);
    assert(vs_bin.abi_version == J250_IR3_ABI_VERSION);
    assert(ps_bin.abi_version == J250_IR3_ABI_VERSION);
    /* Native-path selection requires the compiler to have validated metadata. */
    assert(vs_bin.pipeline_ready == 1u && ps_bin.pipeline_ready == 1u);

    struct j250_a3xx_shader_meta vm = {0}, fm = {0};
    assert(j250_ir3_to_raster_meta(&vs_bin, &vm) == 1);
    assert(j250_ir3_to_raster_meta(&ps_bin, &fm) == 1);
    j250_ir3_link_varyings_interp(&vs_bin, &ps_bin, NULL, &vm);
    assert(vm.varying_count >= 1u);

    const uint32_t app_cb[8] = {
        0x3f800000u, 0x3f800000u, 0u, 0u,
        0x3f800000u, 0u, 0u, 0x3f800000u
    };
    uint32_t packed_vs_cb[32] = {0}, packed_fs_cb[32] = {0};
    const uint32_t *vs_cbs[1] = { app_cb };
    const uint32_t vs_cb_cnt[1] = { 2u };
    uint32_t vs_cv = j250_ir3_pack_constants_multi(&vs_bin, vs_cbs, vs_cb_cnt, 1u, packed_vs_cb, 32u);
    uint32_t fs_cv = j250_ir3_pack_constants_multi(&ps_bin, NULL, NULL, 0u, packed_fs_cb, 32u);
    assert(vs_cv > 0u);

    struct j250_resource_manager rm;
    struct j250_render_scheduler sched;
    assert(j250_rm_init(&rm, 0x00400000u, 4096u) == J250_RENDER_OK);
    assert(j250_sched_init(&sched, &rm) == J250_RENDER_OK);

    uint32_t rt_h = 0, ds_h = 0, vs_h = 0, fs_h = 0, vb_h = 0, cb_h = 0;
    struct j250_render_resource_desc rt_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D, J250_RENDER_FORMAT_BGRA8, 128, 128, 1, 1, J250_RENDER_BIND_RENDER_TARGET, 0, {0}};
    struct j250_render_resource_desc ds_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_TEXTURE2D, J250_RENDER_FORMAT_D24S8, 128, 128, 1, 1, J250_RENDER_BIND_DEPTH_STENCIL, 0, {0}};
    struct j250_render_resource_desc vs_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW, 0, 0, 0, 0, J250_RENDER_BIND_SHADER_BINARY, (uint32_t)vs_isa_len, {0}};
    struct j250_render_resource_desc fs_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW, 0, 0, 0, 0, J250_RENDER_BIND_SHADER_BINARY, (uint32_t)ps_isa_len, {0}};
    struct j250_render_resource_desc vb_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW, 0, 0, 0, 0, J250_RENDER_BIND_VERTEX_BUFFER, 96u, {0}};
    struct j250_render_resource_desc cb_d = {64, J250_RENDER_ABI_VERSION, J250_RENDER_BUFFER, J250_RENDER_FORMAT_RAW, 0, 0, 0, 0, J250_RENDER_BIND_CONSTANT_BUFFER, vs_cv * 16u, {0}};
    assert(j250_rm_create(&rm, 1u, &rt_d, sizeof(rt_d), &rt_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, &ds_d, sizeof(ds_d), &ds_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, &vs_d, sizeof(vs_d), &vs_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, &fs_d, sizeof(fs_d), &fs_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, &vb_d, sizeof(vb_d), &vb_h) == J250_RENDER_OK);
    assert(j250_rm_create(&rm, 1u, &cb_d, sizeof(cb_d), &cb_h) == J250_RENDER_OK);

    struct {
        struct j250_render_batch_header header;
        struct j250_render_command command[6];
    } batch = {0};
    batch.header.magic = J250_RENDER_BATCH_MAGIC;
    batch.header.version = J250_RENDER_ABI_VERSION;
    batch.header.context_id = 1u;
    batch.header.command_count = 6u;
    batch.header.total_bytes = sizeof(batch);

    /* CUSTOM_STATE (blended + depth) */
    batch.command[0].word[0] = J250_RENDER_CUSTOM_STATE;
    batch.command[0].word[1] = 64u;
    batch.command[0].word[2] = rt_h;
    batch.command[0].word[3] = ds_h;
    batch.command[0].word[4] = vs_h;
    batch.command[0].word[5] = fs_h;
    batch.command[0].word[6] = vb_h;
    batch.command[0].word[8] = (uint32_t)vs_isa_len;
    batch.command[0].word[9] = (uint32_t)ps_isa_len;
    batch.command[0].word[10] = (vm.instruction_groups & 1023u) | ((vm.full_registers & 63u) << 10) | ((vm.constant_vec4s & 1023u) << 16) | ((vm.varying_count & 31u) << 26);
    batch.command[0].word[11] = (fm.instruction_groups & 1023u) | ((fm.full_registers & 63u) << 10) | ((fm.constant_vec4s & 1023u) << 16) | ((fm.sysval_components & 63u) << 26);
    batch.command[0].word[12] = (vm.position_regid & 255u) | ((fm.color_regid[0] & 255u) << 8) | ((fm.depth_regid & 255u) << 16);
    batch.command[0].word[13] = vm.varying_regids[0];
    batch.command[0].word[14] = vm.varying_locs[0];
    batch.command[0].word[15] = 2u | (6u << 2) | (1u << 6) | (1u << 7) | (1u << 8);

    batch.command[1].word[0] = J250_RENDER_CUSTOM_CONSTANTS;
    batch.command[1].word[1] = 64u;
    batch.command[1].word[2] = cb_h;
    batch.command[1].word[3] = vs_cv;
    batch.command[1].word[9] = (vm.total_input_components & 255u) | ((fm.total_input_components & 255u) << 8) | ((fm.barycentric_regid & 255u) << 16) | ((vm.point_size_regid & 255u) << 24);
    batch.command[1].word[10] = 4u | (1u << 8);

    batch.command[2].word[0] = J250_RENDER_CUSTOM_ATTR;
    batch.command[2].word[1] = 64u;
    batch.command[2].word[2] = vb_h;
    batch.command[2].word[4] = 32u;
    batch.command[2].word[5] = 71u | (vs_bin.inputs[0].regid << 8) | (15u << 16) | (16u << 20) | (1u << 25);

    batch.command[3].word[0] = J250_RENDER_CUSTOM_ATTR;
    batch.command[3].word[1] = 64u;
    batch.command[3].word[2] = vb_h;
    batch.command[3].word[3] = 16u;
    batch.command[3].word[4] = 32u;
    batch.command[3].word[5] = 71u | (vs_bin.inputs[1].regid << 8) | (15u << 16) | (16u << 20) | (1u << 25);

    batch.command[4].word[0] = J250_RENDER_CUSTOM_BLEND;
    batch.command[4].word[1] = 64u;
    batch.command[4].word[2] = 1u | (15u << 1) | (6u << 5) | (7u << 10) | (1u << 18) | (7u << 23);
    batch.command[4].word[7] = 1u | (7u << 1) | (2u << 12) | (1u << 16) | (0xffu << 24);
    batch.command[4].word[8] = 0xffu;

    batch.command[5].word[0] = J250_RENDER_CUSTOM_DRAW;
    batch.command[5].word[1] = 64u;
    batch.command[5].word[2] = 3u;
    batch.command[5].word[3] = 32u;

    const struct j250_render_job *job = NULL;
    assert(j250_sched_submit(&sched, 1u, 1u, 1u, &batch, sizeof(batch)) == J250_RENDER_OK);
    assert(j250_sched_begin(&sched, &job) == J250_RENDER_OK);
    assert(j250_sched_complete(&sched, 1u, 1u, J250_RENDER_OK) == J250_RENDER_OK);

    /* Build direct PM4 and GMEM color+depth PM4 from real compiler metadata */
    struct j250_a3xx_gmem_draw gd = {0};
    struct j250_a3xx_draw *d = &gd.scene.draw;
    d->chip_id = 0x03000620u;
    d->target_address = 0x40010000u; d->target_bytes = 128u * 128u * 4u;
    d->width = 128u; d->height = 128u; d->pitch = 512u;
    d->color_layout = J250_A3XX_BGRA8;
    d->vs_address = 0x40100000u; d->vs_bytes = (uint32_t)vs_isa_len;
    d->fs_address = 0x40110000u; d->fs_bytes = (uint32_t)ps_isa_len;
    d->vs_private_address = 0x40120000u; d->fs_private_address = 0x40130000u; d->private_bytes = 8192u;
    d->vs_const_address = 0x40140000u; d->vs_const_vec4s = vs_cv;
    if (fs_cv) { d->fs_const_address = 0x40150000u; d->fs_const_vec4s = fs_cv; }
    d->custom_shaders = 1u;
    d->vs_meta = vm; d->fs_meta = fm;
    d->vtx_attr_count = 2u;
    d->vtx_attrs[0] = (struct j250_a3xx_vtx_attr){0x40200000u, 32u, 71u, vs_bin.inputs[0].regid, 15u, 16u, 1u, 0u, 0u, 0u};
    d->vtx_attrs[1] = (struct j250_a3xx_vtx_attr){0x40200010u, 32u, 71u, vs_bin.inputs[1].regid, 15u, 16u, 1u, 0u, 0u, 0u};
    d->vertex_count = 3u; d->vertex_stride = 32u; d->prim_type = 4u; d->instance_count = 1u;
    d->depth.format = 1u; d->depth.address = 0x40300000u; d->depth.bytes = 128u * 128u * 4u; d->depth.pitch = 512u;
    d->depth.test_enable = 1u; d->depth.write_enable = 1u; d->depth.func = 1u;
    d->depth.stencil_enable = 1u; d->depth.stencil_func = 7u; d->depth.stencil_ref = 1u;
    d->depth.stencil_read_mask = 0xffu; d->depth.stencil_write_mask = 0xffu;

    uint32_t rc = 0;
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->target_address, d->target_bytes, 3u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){0x40200000u, 96u, 1u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->vs_address, d->vs_bytes, 1u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->fs_address, d->fs_bytes, 1u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->vs_private_address, d->private_bytes, 3u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->fs_private_address, d->private_bytes, 3u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->vs_const_address, vs_cv * 16u, 1u};
    if (fs_cv) d->regions[rc++] = (struct j250_a3xx_raster_region){d->fs_const_address, fs_cv * 16u, 1u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){d->depth.address, d->depth.bytes, 3u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){0x40400000u, 16384u, 1u};
    d->regions[rc++] = (struct j250_a3xx_raster_region){0x40410000u, 4096u, 1u};
    d->region_count = rc;

    uint32_t pm4[J250_A3XX_GMEM_WORDS];
    size_t written = 0;
    assert(j250_a3xx_build_draw(d, pm4, J250_A3XX_RASTER_WORDS, &written) == J250_A3XX_RASTER_OK);
    assert(written > 50u);

    gd.restore_vs_address = 0x40400000u; gd.restore_fs_address = 0x40401000u;
    gd.resolve_vs_address = 0x40402000u; gd.resolve_fs_address = 0x40403000u;
    gd.auxiliary_vertex_address = 0x40410000u;
    assert(j250_a3xx_build_gmem_draw(&gd, pm4, J250_A3XX_GMEM_WORDS, &written) == J250_A3XX_RASTER_OK);
    assert(written > 100u);

    printf("PASS: real fxc DXBC -> SM4 -> TGSI -> ARM32 adreno308_compiler.dll (VS %zuB/%u grp, PS %zuB/%u grp) -> KMD -> A3xx PM4 + GMEM color+depth (%zu dwords)\n",
           vs_isa_len, vm.instruction_groups, ps_isa_len, fm.instruction_groups, written);
    return 0;
}
'''


def compile_tgsi_arm(machine: ArmCompilerMachine, dll_name: str, tgsi_text: bytes, stage: int):
    src = machine.allocate(len(tgsi_text) + 1)
    machine.u.mem_write(src, tgsi_text + b'\x00')
    res = machine.allocate(ARM_RESULT_BYTES)
    status = machine.invoke(dll_name, 'j250_ir3_compile_tgsi', [src, len(tgsi_text), res])
    if status != 0:
        raise RuntimeError(f'j250_ir3_compile_tgsi(stage={stage}) failed: {status:#x}')
    struct_bytes = bytes(machine.u.mem_read(res, ARM_RESULT_BYTES))
    isa_ptr = struct.unpack_from('<I', struct_bytes, 12)[0]
    isa_bytes = struct.unpack_from('<I', struct_bytes, 16)[0]
    isa = bytes(machine.u.mem_read(isa_ptr, isa_bytes))
    machine.invoke(dll_name, 'j250_ir3_binary_free', [res])
    return struct_bytes, isa


def main():
    dll = ROOT / 'build/package/adreno308_compiler.dll'
    vs_cso = ROOT / 'build/package/smoke/runtime_smoke_vs.cso'
    ps_cso = ROOT / 'build/package/smoke/runtime_smoke_ps.cso'
    with tempfile.TemporaryDirectory(prefix='j250-real-e2e-') as tmpdir:
        tmp = Path(tmpdir)
        sm4_c = tmp / 'sm4_to_tgsi.c'
        sm4_bin = tmp / 'sm4_to_tgsi'
        sm4_c.write_text(SM4_TO_TGSI_C)
        subprocess.run([
            'gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-I', str(ROOT / 'umd11'), str(sm4_c), '-o', str(sm4_bin)
        ], check=True)

        vs_shdr = tmp / 'vs.shdr'
        ps_shdr = tmp / 'ps.shdr'
        vs_tgsi = tmp / 'vs.tgsi'
        ps_tgsi = tmp / 'ps.tgsi'
        vs_shdr.write_bytes(extract_dxbc_shdr(vs_cso.read_bytes()))
        ps_shdr.write_bytes(extract_dxbc_shdr(ps_cso.read_bytes()))
        subprocess.run([str(sm4_bin), '1', str(vs_shdr), str(vs_tgsi)], check=True)
        subprocess.run([str(sm4_bin), '2', str(ps_shdr), str(ps_tgsi)], check=True)

        machine = ArmCompilerMachine()
        machine.load(dll)
        machine.initialize(dll.name)
        vs_meta, vs_isa = compile_tgsi_arm(machine, dll.name, vs_tgsi.read_bytes(), 1)
        ps_meta, ps_isa = compile_tgsi_arm(machine, dll.name, ps_tgsi.read_bytes(), 2)
        machine.detach(dll.name)

        (tmp / 'vs.meta').write_bytes(vs_meta)
        (tmp / 'vs.isa').write_bytes(vs_isa)
        (tmp / 'ps.meta').write_bytes(ps_meta)
        (tmp / 'ps.isa').write_bytes(ps_isa)

        e2e_c = tmp / 'e2e_pm4.c'
        e2e_bin = tmp / 'e2e_pm4'
        e2e_c.write_text(E2E_PM4_C)
        subprocess.run([
            'gcc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
            '-I', str(ROOT / 'umd11'),
            '-I', str(ROOT / 'd3d/include'),
            '-I', str(ROOT / 'compiler-win/src'),
            '-I', str(ROOT / 'render-kmd/include'),
            '-I', str(ROOT / 'render-kmd/src'),
            '-I', str(ROOT / 'project/render/raster/include'),
            '-I', str(ROOT / 'project/render/raster/src'),
            str(e2e_c), '-o', str(e2e_bin)
        ], check=True)
        subprocess.run([
            str(e2e_bin),
            str(tmp / 'vs.meta'), str(tmp / 'vs.isa'),
            str(tmp / 'ps.meta'), str(tmp / 'ps.isa')
        ], check=True)


if __name__ == '__main__':
    main()
