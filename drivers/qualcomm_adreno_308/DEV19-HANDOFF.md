# Dev19 handoff - Adreno 308 / Direct3D 11

## Status and scope

This is a source-only incremental development revision of the supplied Dev18.
**It is not a complete D3D11 implementation or a feature-level conformant driver.**
The full ARM32 WDK build and actual Windows RT/GPU execution have not been done.
No feature level is advertised. `caps()` still reports zero pipeline support.
The original native fixed-program pipeline and JRB2 command ABI are preserved.
Do not register this as a production display driver until validated.

## Hardware reference

The supplied kernel is https://github.com/bargmy/android_kernel_samsung_msm8917_forOneUI
(branch lineage-19.1 at inspection). The relevant public source files are
`drivers/gpu/msm/adreno-gpulist.h` and `drivers/gpu/msm/adreno_a3xx.c`.
Its A306A table entry matches the project's recorded profile 0x03000620
(core 3, major 0, minor 6, patch 0x20), with A300 firmware family and
128 KiB GMEM. See `project/gpu/SOURCES.md` and
`project/render/raster/PROVENANCE.md` for the existing hardware provenance.
This is a match to a documented profile, not a live read of the target phone.
The linked kernel has no general Direct3D shader compiler. It was inspected
as a reference; no GPL kernel source or firmware has been copied into Dev19.
The repository could not be cloned in the build container (network unavailable).
The existing A3xx command generator and kernel backend have not been rewritten.

## Changes from Dev18

- `umd11/j250_shader_vm.h`: bounded structured IF/ELSE, LOOP, BREAK/C,
  CONTINUE/C, RET/C, NOP and pixel DISCARD. Invalid nesting rejected.
  Maximum 128 decoded instructions, 32 nesting levels, 4096 execution steps,
  32 temp registers, fixed constant-buffer indices. Fault/discard are distinct.
  The reference interpreter supports a restricted third UV register and
  ordinary pixel `SAMPLE` with one 2D float resource t0 and sampler s0,
  source/result swizzles and subsequent ALU. Accepts the tested SM5 extended
  sample opcode pair or the ordinary form. Not all legal SM4/5 instructions,
  operands, register layouts or signatures are supported.
- `umd11/j250_sw_raster.h`: discard before depth/stencil writes; propagate
  shader faults; interpolate UV into programmable PS input. Programmable
  SAMPLE uses the existing single-level point/bilinear sampler, with the
  minification filter selected (no shader quad derivatives or computed LOD).
  The previous fixed textured path retains its existing min/mag approximation.
- `umd11/j250_input_fetch.h`: validated multi-slot vertex access, float1-4,
  RGBA8 UNORM/SNORM/UINT/SINT, per-instance stepping, first instance,
  stride-zero repeat, checked offsets, 64-bit byte-range arithmetic, and
  freestanding integer quotient. Decode aligned 4/5-word indirect arguments.
- `umd11/j250umd11.c`, `private.h`: up to 32 bound VB slots and the existing
  restricted three input registers; per-instance layout elements and
  DrawInstanced/DrawIndexedInstanced. DrawInstancedIndirect and
  DrawIndexedInstancedIndirect accept CPU-backed default indirect-argument
  buffers; no UAV/GPU-generated argument support. Validate expanded vertices
  before drawing. Large compatible fixed-program triangle draws stream
  192-vertex chunks through the existing native submitter (smaller JRB2
  batches as required); no ABI change. Legacy scratch fixture stays limited.
  The CPU reference path handles general supported shader/format/state cases.
  Native submission failures are latched. Shader and allocation lifetimes,
  exact DDI signatures, and synchronization still need the real WDK/runtime.
- `umd11/j250_triangles.h`: constant-time non-indexed range validation.
- New host tests: `test_flow.c`, `test_input_fetch.c`,
  `test_programmable_texture.c`. Test runner includes all five portable suites.
- `umd11/tools/audit_ddi.py`: enumerate assigned D3D11 device table members;
  optionally compare against the agent's actual WDK header. Assignment alone
  is not functionality; no dummy success callbacks have been added.

## Reproducible verification

Run from repository root:

```
python umd11/tests/run_portable.py
python render-kmd/tools/test_core.py --out /tmp/j250-core
python umd11/tools/audit_ddi.py
python umd11/tools/audit_ddi.py --header /path/to/d3d10umddi.h
```

Native stream generator host test (decodes commands, no GPU execution):

```
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie -Iproject/render/raster/include project/render/raster/src/j250_a3xx_raster.c project/render/raster/tests/test_raster.c -o /tmp/j250-raster
/tmp/j250-raster
```

ARM32 portable compile probe (assembly only; the shim supplies C library
prototypes, not WDK definitions):

```
clang --target=armv7-pc-windows-msvc -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -Iverification/arm32-probe -Iumd11 -S verification/arm32-probe/probe19.c -o /tmp/j250-probe.s
```

Results from this revision are in `verification/`: five ASan/UBSan portable
suites pass; 20,000 base shader mutations and 10,000 structured-flow mutations;
10,000 UV mutations; 100,000 quotient comparisons; 3,333 streamed triangles;
programmable texture shader and actual reference raster coverage. The existing
portable core passes 92,622 assertions including 20,000 wire mutations and
12,000 allocator oracle steps. Existing native PM4 stream tests pass, including
36 sampler combinations. ARMv7 compile-to-assembly probe passes. None of these
results demonstrate that Windows loads the UMD or that Dev19 renders on a GPU.

## Outstanding code work (not just testing)

1. Integrate a general DXBC-to-IR-to-A3xx native compiler (e.g. build a lawful
   Mesa IR3 integration with all dependencies, register allocation, scheduling,
   shader linking and verified machine-code generation). The kernel is not that
   compiler. Programmable shaders currently execute on CPU.
2. Redesign/extend the validated command ABI and A3xx backend for general shader
   and pipeline state; GPU virtual-address isolation, relocations, scheduling,
   lifetime tracking, and safe shader-controlled memory access.
3. Implement general vertex/signature/system-value semantics, primitive types,
   complete SM4/SM5 operand/opcode support, derivatives, dynamic indexing,
   texture loads, all resource/sampler bindings, multiple varyings, depth-only
   and multiple render targets. Validate raster precision, blending and depth.
4. Implement mip chains, arrays, cube/3D textures, typeless and additional
   formats, structured/raw buffers, MSAA, resolves, mip generation, UAVs and
   barriers. Current resource storage has deliberately narrow restrictions.
5. Implement GS, HS, DS, CS, stream output, tessellation, dispatch, atomics,
   shared memory, queries/predication, command lists/deferred contexts,
   and all other missing D3D11 DDI/DXGI operations. Determine actual hardware
   support; unsupported hardware stages require a correct fallback or honest
   lower feature level, not fabricated register programming.
6. Compile against Windows SDK/WDK 8.1 ARM32, resolve ABI issues and run actual
   integration tests, including DWM, presentation, WDDM scheduling, paging,
   reset, recovery and synchronization. Use the existing build scripts below.
7. Audit complete required DDI surface and run feature-level conformance before
   changing pipeline-support caps. API version 11 does not imply FL11_0.

```
python backend/tools/build_backend.py --miniport --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build
./umd11/build.ps1 -Wdk C:/Kits/8.1
```

The missing functionality above needs further implementation, not merely
hardware testing or bug fixing. Historical Dev17/18 notes remain in the tree.
