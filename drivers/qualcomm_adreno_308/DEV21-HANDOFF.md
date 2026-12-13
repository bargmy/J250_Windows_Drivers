# Dev21: D3D11.1 integration and native GMEM blending

## Outcome and goal status

The requested goal is hardware-accelerated Start screen, desktop composition,
Explorer, window animation, Direct2D/DirectWrite and ordinary Store applications
on Samsung J250F under Windows RT 8.1 ARM32. **This revision does not complete
that goal.** It still reports zero complete 3D pipeline levels. Normal runtime
hardware-device creation remains blocked. Hardware testing alone will not fill
the remaining shader, format, query and WDDM implementation gaps.

Dev21 makes concrete code changes to prerequisites that Dev20 lacked, and it
removes the previous portable-only build-verification limit. The full miniport
and UMD now compile and link against the original Microsoft 8.1 headers and ARM
libraries. Native blending now has an actual bounded tile-memory command path.
None of the resulting binaries has been loaded into Windows or run on Adreno.

## D3D11.1 device and runtime integration

`umd11/j250umd11.c`, `j250_ddi11_1.inc`, `j250_device_common.inc`, and
`j250_dxgi_common.inc` now provide separately typed D3D11.0 and D3D11.1 tables.
The runtime's table pointers are not cast between incompatible interfaces.
Version enumeration exposes the final 11.1 interface and the existing 11.0
interface, handles undersized output arrays, and validates the 11.0 runtime
build version before device allocation/creation. The extended shader,
blend-state and rasterizer-state descriptors use their genuine 8.1 signatures.
This does not expand the accepted shader language or complete the requested
feature level.

Capability queries now validate each actual structure size for threading,
shader extensions, pipeline support, 11.1 options, architecture and minimum
precision. Optional support remains conservative. The pipeline mask is kept
at zero because required functionality is absent; there is no experimental
switch that silently claims a complete level.

Windows 8 introduced native 11.1 DDI pipeline identifiers for 9_1, 9_2 and 9_3.
The old blanket assertion that FL9 must use only a D3D9 UMD was incorrect.
See `docs/DEV21-DOWNLEVEL-AUDIT.md` for the actual Microsoft contracts and links.

### Implemented callback behavior

- Constant-buffer allocations in the 11.1 path can exceed 64 KiB, subject to
  the existing 16 MiB resource bound. Each binding presents a maximum 4096
  constants. Offset/count validation is atomic across the binding update;
  offsets use 16-byte constants, with 16-constant alignment. Out-of-resource
  windows return zero without constructing an invalid pointer. Default bindings
  expose at most the first 64 KiB. Both CPU execution and native specialization
  consume the same checked constant window.
- Partial constant-buffer updates and 11.1 no-overwrite maps work with the
  existing runtime-owned buffer storage. Copy flags are treated as optimization
  permissions; they do not skip required synchronization.
- Overlapping buffer copies use `memmove`. Overlapping copies within a texture
  allocation acquire one synchronized VidMm lock and move rows in the direction
  that preserves the source. Empty source boxes do nothing. This overlap path
  is CPU-based, not a claimed GPU copy accelerator. Blt1 returns an actual lock
  failure without changing pixels or permanently poisoning the device; a later
  valid copy can succeed. The void D3D copy callback reports the same failure
  through the runtime error callback.
- ClearView accepts the correct raw private-view pointer. It converts color
  values for the supported BGRA/RGBA/BGRX formats and emits bounded rectangle
  clears through the existing typed kernel transport. Rectangles are clipped
  to the view and empty rectangles are skipped. Unrelated row padding is kept.
- Resource/view hazard callbacks match the existing ordered submission and
  synchronized-lock design. Staging-busy checks use a real nonblocking lock
  callback and distinguish `WAS_STILL_DRAWING` from critical errors.
- DXGI 1.1/1.2 tables now include shared-layout resolution, rectangle Blt1, and
  Offer/Reclaim forwarding to the actual allocation callbacks. The driver keeps
  offered/discarded state and preserves it correctly after callback failure.
  Resources cannot be rendered or CPU-locked while offered. Direct-flip and
  hardware-overlay queries explicitly report unsupported. Video sub-object
  retrieval reports no interface. Discard retains backing/content, which is
  permitted; it does not falsely report eviction or completed GPU work.
  The negotiated overlay table's reserved filter-range member is NULL.

These callbacks cover the resources the existing driver can create. They do not
imply support for array/mip/typeless resources, all formats or all shader stages.

## Native source-over blending

The inherited path set destination-blend bits while bypassing GMEM. Mesa 24.3.0's
A3xx implementation routes destination blending through GMEM. Dev21 implements
a bounded restore/render/resolve path instead of issuing that inherited sequence.
The ordinary system-memory packet builders reject blended draws.

Each tile is 256 by 128 pixels, using 128 KiB for one 32-bit color attachment.
The driver restores the existing target into GMEM, renders the original geometry
with its full-frame viewport and tile offset/scissor, and resolves the tile back
to the allocation. Edge tiles use their actual width/height. BGRA, RGBA and BGRX
preserve the appropriate channel mapping, and BGRX restore provides opaque alpha.
Premultiplied and straight source-over use the existing fixed native programs.

All selected tiles are validated before the first submission. Each tile's fence
must complete before its upload can be reused. One deadline bounds the entire
tiled draw. Faults, missing fences and a non-idle engine stop the operation without
pretending the mappings are safe to release. The command staging array resides
in the pool-allocated GPU object, not in a large kernel stack frame.

The former 992-pixel native target-width restriction is raised to 4096, with
checked pitch and allocation bounds. The existing user wire has ten bits for
scissor X: clipped ranges that cannot fit those bits use the CPU reference path,
so the wider target support does not truncate coordinates into another field.

This is a real code path for the fixed-program subset, not a general Adreno
shader compiler. Hardware validation is still required for restore/resolve,
color conversion, tile seams, precision, scheduling and recovery behavior.
`docs/DEV21-NATIVE-AUDIT.md` and the raster provenance file identify upstream
sources and the exact scope.

## Registration and matched binaries

The development INF now puts the D3D11 DLL in the documented third
`UserModeDriverName` element. Its first element references the legacy
`j250umd.dll` transport; its second references `j250umd11.dll`, whose old
`OpenAdapter10` entry point explicitly rejects that unsupported legacy probe.
Its working adapter entry point is `OpenAdapter10_2`. This registration correction
is not a claim of complete D3D9 or D3D10 support.

The INF version is `0.2.38.47`. All components must match:

| Contract | Dev21 value |
| --- | --- |
| Allocation / kernel-batch ABI | `0x00010002` |
| User-batch / adapter ABI | `0x00020002` |
| Texture row alignment | 128 bytes |

The revision rejects old allocation and batch versions to prevent mixing the
previous native-rendering behavior with the new UMD. Firmware and signing
material are not included. The compiled package is not a signed installation
package and does not include installation automation.

## Verification actually performed

Current evidence is in `verification/dev21`. Older verification and historical
phone measurements are not evidence that this revision ran on hardware.

| Verification | Result | What it establishes |
| --- | --- | --- |
| Active UMD, real SDK/WDK 8.1 ARM build and DLL link | PASS, Clang 19, warnings treated as errors | Original Microsoft callback signatures and a linkable ARMNT DLL |
| Legacy UMD build and static analysis | PASS; zero analyzer findings | Buildable legacy resource transport, not a full D3D9 pipeline |
| Full render miniport and integration DLL | PASS, original 8.1 ARM libraries, kernel FP disabled | Complete kernel binaries link; two WDDM integration modules have zero analyzer findings |
| ARM UMD-to-KMD/VM callback model | PASS, 9,622 assertions across three cases | Real compiled production C with modeled OS services and rendering; includes new 11.1 table calls, failed overlapping-copy recovery and reserved-table validation |
| Portable resource/scheduler core | PASS, 93,000 assertions, ten groups, 20,000 wire mutations and 12,000 allocator-oracle steps | Resource and typed-command invariants, including widths 17, 993 and 4096 and legacy-version rejection |
| Six portable UMD suites | PASS under ASan/UBSan | Bounded interpreter, reference rasterizer, fetch, primitive assembly and specialization behavior |
| Native PM4 packet suites | PASS under ASan/UBSan | 108 tile sequences, three layouts, two blend modes, partial edges; maximum 965 dwords |
| Native submission model | PASS under ASan/UBSan | Nine-tile ring wrap, scissor selection, immutable upload lifetime, preflight/fault/fence/idle/deadline handling |
| Real-runtime diagnostic build | PASS, ARMNT executable with actual SDK import libraries | The test program builds; it was not executed on Windows |
| Windows load, hardware device creation, Adreno rendering or accelerated DWM | NOT RUN / NOT ESTABLISHED | These cannot be inferred from host/model tests |

New native functions' ARM stack frames are 304, 344 and 280 bytes, excluding
callees. Runtime imports were linked against the SDK/WDK libraries but have not
been compared against a live target OS image.

The ARM fixture's existing 64-byte-pitch and deleted-layout-field assumptions
were corrected. It now supports simultaneous source and destination locks and
tests the genuine 11.1 callback signatures. The build tools use explicit kit
paths and case-insensitive header lookup on cross-build hosts; Microsoft header
bytes were not edited and no fabricated DDI header was substituted.

## Test the actual Windows runtime

`umd11/runtime_smoke.c` and its Direct2D/DirectWrite helper provide a separate
ARM32 program that uses normal system DXGI/D3D11 APIs. It explicitly selects an
enumerated hardware adapter, verifies its LUID, and requests levels 9_3, 9_2,
then 9_1. It never selects WARP or directly imports the private UMD entry point.

The phases check device creation; an odd-width BGRA clear/readback; genuine
level-9 vertex/pixel shaders; event completion; shared-surface visibility on a
second device; windowed presentation and resize; and a hardware Direct2D target
with DirectWrite glyph coverage. Failures report their HRESULTs and phase bits.
It produces a log and successful BMP readbacks. A blocked driver call itself
cannot be rescued by its ordinary polling deadlines.

The executable is built. The two shader `.cso` fixtures still need the original
SDK's `fxc` on a Windows development host; they were not generated here. The test
fails its triangle phase explicitly if they are absent. Exact commands are in
`umd11/RUNTIME-SMOKE.md`. With this revision's zero pipeline mask, normal hardware
device creation is expected to fail, which is a failed test rather than a pass.

## Remaining implementation that blocks the goal

1. A general native VS/PS compilation and linkage path. The delivered tree still
   contains only two fixed native program pairs and a restricted CPU evaluator /
   specialization layer. The project-specific D3D9 frontend and Windows compiler
   integration referenced by old files are absent. The upstream Mesa archive was
   obtained and verified for research; it has not been integrated as a complete
   runtime compiler.
2. Complete baseline shader/resource/format behavior: required registers,
   operations, signatures, sampling, mip/cube/volume resources, required color and
   depth formats, sRGB and block-compressed textures, and required blend/depth/
   stencil behavior. The three 32-bit native color formats and one-texture path
   are insufficient even for a full 9_1 claim. 9_3 adds requirements such as
   multiple render targets; the current implementation has one.
3. Required queries and remaining WDDM scheduling, paging, sharing, presentation
   and recovery contracts. The new wrappers do not complete these. The inherited
   primary presentation path still copies to the framebuffer. Cross-process
   DWM behavior is not tested by the two-device smoke test.
4. Real Windows runtime validation and Adreno bring-up, followed by DWM and
   Direct2D/DirectWrite correctness/performance and suspend/resume/recovery tests.
   These are in addition to the missing code, not a substitute for it.

DXVA/media codec acceleration remains a separate unimplemented subsystem.
UAV, compute, geometry and tessellation are not the priority for the initial
shell compatibility goal; their absence does not explain away the baseline gaps.

## Build and reproduction

See the current root README for the matching UMD, legacy DLL and miniport builds.
Additional verification commands:

```sh
python umd11/tests/run_portable.py
python render-kmd/tools/test_core.py --out build/core-tests
python project/render/raster/tools/test_native.py --out build/native-tests
python umd11/test_arm.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/arm-tests
python umd11/tools/audit_ddi.py --header C:/Kits/8.1/Include/um/d3d10umddi.h
```

Dev21 is a tested development handoff for the implemented changes. It is not
completed hardware-accelerated Windows RT graphics.
