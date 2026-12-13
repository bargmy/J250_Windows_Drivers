# Dev20: Windows RT desktop-focused rendering development

## Status

This is a source-only development revision of Dev19. The goal is native GPU
acceleration for the RT 8.1 shell, DWM, Explorer, window animation, Direct2D and
Direct3D-based Store applications. FL9_3 is the intended first compatibility
milestone, not FL11_0. This revision does **not** complete that goal. It does
not advertise a supported feature level, and ordinary runtime hardware device
creation is still blocked. Do not register it as a finished WDDM adapter.
The work below is code, not a claim of hardware verification.

## Implemented changes

- `umd11/j250_compositor.h`: conservative symbolic specialization of validated
  pixel shaders to a fixed color or sampled RGBA multiplied by affine color.
  Coordinates and modulation may be literals, constant-buffer values, or
  supported varying lanes. The planner tracks temporary definitions and rejects
  unsupported control flow, nonlinear expressions, reordered sample results,
  saturation, or multiple sampling instructions. No user machine code is
  forwarded to the kernel. `j250umd11.c` integrates the planner and executes
  supported vertex transforms on the CPU before native raster submission.
  This is hybrid GPU rasterization, **not** a general native VS/PS compiler.
- `umd11/j250_native_clip.h`: homogeneous clipping for triangles with uniform
  positive W, normalized to W=1, preserving affine color and UVs. Clipped
  polygons are fan-triangulated into bounded native submission batches. Every
  triangle/instance is preflighted before any native write so an unsupported
  suffix cannot replay a previously rendered prefix on the CPU. Nonuniform W,
  nonfinite inputs and unsupported color/UV ranges stay off the native path.
  Adjacent-edge precision and native raster rules require device testing.
- Single-slot, position-only and sparse declared input register support in the
  existing narrow shader interpreter and vertex fetch; constant-buffer VS
  transformations and checked limited VS-to-PS register linkage.
- Shared resource layout: 128-byte row pitch/alignment, replacing 64-byte
  alignment. This matches the existing native raster texture/target contract,
  including odd widths. Both UMDs, standard allocation path, and resource core
  use the same definition. ABI allocation/batch version is now 0x00010001;
  adapter/user ABI version is 0x00020001. Do not mix Dev20 KMD and earlier UMDs
  (or vice versa). Rebuild all components together. Old private allocation
  descriptors are rejected. The command opcode set itself is unchanged.
- BGRA8, RGBA8 and BGRX8 native color target and sampler metadata, through the
  validated resource core, kernel Windows bridge, GPU layer and PM4 builder.
  Native target color swap and texture swizzles are selected from trusted
  allocation metadata, not user-supplied register fields. BGRX sampling uses
  opaque alpha; its unused X component is not a defined alpha channel. The
  reference raster path also understands BGRX. These PM4 choices remain
  unvalidated on A306A hardware. Reference: Mesa Freedreno A3xx format mapping,
  https://gitlab.freedesktop.org/mesa/mesa/-/tree/main/src/gallium/drivers/freedreno/a3xx
- Restricted single-mip color texture initial uploads for default, immutable,
  staging, and dynamic resources; dynamic texture write-discard map/unmap
  uses synchronous allocation locks, not true allocation renaming. No claim
  of nonblocking discard or full dynamic texture behavior. Immutable update/
  copy restrictions retained; failed initial upload attempts cleanup and
  ambiguous unlock errors latch the device error.

## Verification (performed in this environment)

All logs for this revision are in `verification/`. Earlier handoffs and
subdirectory documentation are historical, not current device test evidence.

- Six portable UMD test suites with GCC ASan/UBSan: PASS. Includes 30,000 shader
  mutations, 10,000 UV mutations, 100,000 quotient comparisons, 3,333 streamed
  triangles, 10,000 compositor symbolic/interpreter comparisons and 10,000
  randomized affine clip triangles. Tests include short constant buffer rows,
  non-equivalent specialization rejection and BGRX reference alpha semantics.
- Resource/scheduler core with ASan/UBSan: PASS, 92,739 assertions, ten groups,
  20,000 wire mutations, 12,000 allocator-oracle steps. New native command tests
  submit nine source/target format combinations at odd width and reject legacy
  batch versions and resource aliasing.
- Native PM4 generator with ASan/UBSan: PASS, 36 sampler combinations, nine
  format combinations, viewport/address validation. These are command stream
  inspections, not executed GPU draws.
- ARMv7 Windows freestanding compile-to-assembly: PASS for portable shader,
  raster, draw, specialization and clipping modules. Does not compile the WDK
  integration files or link the complete Windows binaries.
- DDI assignment inventory refreshed. Header comparison not performed (Windows
  SDK/WDK 8.1 unavailable). Assignment is not feature support.

## Remaining code blockers for the actual desktop goal

1. `umd11/j250umd11.c: caps()` still returns zero supported pipeline bits;
   `versions()` exposes the D3D11.0 DDI version only. Implement all required
   downlevel DDI/capability/format contracts, including legacy D3D9 requirements
   and RT-compatible D3D11.1 paths where applicable. Then audit and advertise
   the actual supported feature level, not before. Merely changing this flag
   cannot make a functioning DWM driver.
2. The current GPU path is still limited to fixed native programs. The CPU
   shader interpreter and specializer cannot handle all Direct2D, DWM, glyph,
   clipping, blending or application shaders. Implement general native A3xx
   compilation, shader linkage, varying and resource bindings; no arbitrary
   user PM4 or shader binaries should bypass kernel validation. General native
   execution requires safe GPU address-space isolation and scheduling.
3. Native rasterization is still restricted to triangle lists/strips, one
   color target, one texture and supported sampler/blend modes, affine clipping,
   992-pixel maximum target width, no general native depth/stencil or MSAA,
   and selected 32-bit formats. Larger and unsupported cases use a restricted
   reference path or fail. Primary scanout dimensions remain the existing
   540x960/960x540 contract. General mip/array/typeless/alpha-mask formats,
   arbitrary viewport and signature/system-value support are not complete.
4. WDDM registration and runtime integration: existing experimental scheduled
   copy/fill/draw, shared allocation/open, context/barrier and presentation
   infrastructure is retained, with allocation layout changes above; it is not
   a completed scheduler/flip/shared-surface/GDI/paging/recovery implementation.
   Complete the applicable requirements in `render-kmd/WDDM-REGISTRATION-AUDIT.md`.
   The primary is still copied to the framebuffer by the existing CPU path.
5. Verify a complete WDK ARM32 build, actual adapter registration, real hardware
   device creation at the target feature level (no WARP), cross-process shared
   resource opening and synchronization, draw correctness, D2D text and alpha
   rendering, DWM present/flip/resize/rotation, suspend/resume and fault recovery.
   The existing .45 display-only driver is not transformed into this render
   driver merely by dropping in the new UMD. Use a recoverable test installation.
6. DXVA/media codec acceleration is a separate goal and is not implemented.
   UAV, compute, geometry and tessellation are deliberately deprioritized for
   the first FL9_3 desktop milestone.

The missing items above include substantial implementation work independent
of hardware validation. This is a partial development handoff, not completed
Windows RT hardware acceleration.

## Reproduction/build

```
python umd11/tests/run_portable.py
python render-kmd/tools/test_core.py --out /tmp/j250-core
cc -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -Iproject/render/raster/include project/render/raster/src/j250_a3xx_raster.c project/render/raster/tests/test_raster.c -o /tmp/j250-raster
/tmp/j250-raster
clang --target=armv7-pc-windows-msvc -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin -fno-stack-protector -Iverification/arm32-probe -Iumd11 -S verification/arm32-probe/probe20.c -o /tmp/j250-probe.s
python umd11/tools/audit_ddi.py
```

Windows build commands (not run here; match all components' Dev20 ABI):

```
python backend/tools/build_backend.py --miniport --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build
./umd11/build.ps1 -Wdk C:/Kits/8.1
```
