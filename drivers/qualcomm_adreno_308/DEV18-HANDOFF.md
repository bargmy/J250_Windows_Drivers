# Dev18 handoff — Adreno 308 / D3D11

## Scope and architectural decision

Dev18 is a source-level development increment from the supplied Dev17 archive.
It is not the requested complete implementation of every D3D11 function.
No feature level is advertised, and no new shader-controlled GPU address or
native shader command is passed across the JRB2 kernel boundary. The existing
fixed GPU command path is retained. A portable CPU reference path is introduced
for functionality outside that path. This choice makes the missing pipeline
semantics easier to exercise without a phone or a WDK, but is not a replacement
for the Freedreno IR3 compiler or real GPU acceleration.

## Source changes

| Area | Implemented in source | Important limits |
|---|---|---|
| Shader VM | SM4, SM4.1 and SM5 token validation; bounded temps and instructions; immediate and constant-buffer reads, component masks, swizzles, float arithmetic, dot products, comparisons, MOVC, selected integer/unsigned arithmetic and bitwise ops, conversions to float | Fixed v0/v1 -> o0/o1 VS and v1 -> o0 PS layouts; no general flow control, dynamic indexing, arbitrary texture instructions, derivatives, or other shader stages; not a conformance interpreter |
| Input buffers | Default, immutable, dynamic and staging CPU-backed buffers; VB/IB/CB storage; read/write and discard/no-overwrite map modes where permitted; copy/update, VS/PS constant binding | One VB slot and restricted layout, max 16 MiB per buffer, no general structured/raw/UAV buffers, runtime lifetimes need testing |
| Triangle assembly | Streamed list and strip draws, 16/32-bit indices, restart, base-vertex adjustment, preflight bounds; software path no longer has the 192 expanded-vertex cap | Native fast path retains its batch size; no point/line, adjacency, patch, instancing or indirect semantics |
| Raster | Homogeneous clipping, perspective-correct color/UV interpolation, viewport, scissor, top-left coverage and face culling | Single sample, single color target, triangle-only; reference precision/coverage, not exact hardware raster rules |
| Depth/stencil | CPU-backed D32_FLOAT / D24_UNORM_S8_UINT, view create/destroy, clear, state binding, comparisons, stencil operations, masks, read-only view flags, full-resource copies | No depth MSAA, typeless aliasing, depth sampling, or native depth commands; currently requires a color target for draws |
| Blend | Single-output RGBA8/BGRA8 blend factors and all five blend ops, separate alpha equation, write mask and constant factor | No dual-source, independent MRT, alpha-to-coverage, logic ops or native general blend |
| Texture | CPU fallback for the existing exact texture shader pair; BGRA8/RGBA8, point/linear sampling, wrap/mirror/clamp, approximate min/mag selection, pitch handling | One texture and sampler, one mip, one array slice; no arbitrary shader sampling, border, comparison or anisotropic filtering |
| Kernel | Dev17 JRB2 and KMD retained; existing color and texture GPU fast path remains | General native shaders, GPU memory isolation, paging and hardware integration unchanged |

Changed source files: `umd11/j250umd11.c`, `umd11/private.h`, `umd11/draw.c`,
`umd11/test.c`. New portable modules and tests are under `umd11/`.
`SHA256SUMS.txt` is regenerated for the actual revised archive contents.

## Verification performed

- GCC host AddressSanitizer/UndefinedBehaviorSanitizer tests: PASS.
  - Shader validation and evaluation, 20,000 shader mutations, 29 targeted ALU
    cases, matrix transforms, short constants, clipping, perspective, scissor,
    shared edges, depth/stencil, blend factors and equations, texture addressing,
    sampling and 10,000 randomized UV cases.
  - Streamed assembly of 3,333 triangles, indexed-strip restarts, winding,
    negative base vertices, incomplete lists and invalid index rejection.
- Existing portable render-core suite: PASS, 92,622 assertions, 20,000 wire
  mutations and 12,000 allocator oracle steps.
- Existing A3xx command-generator test: PASS, color and texture PM4 streams,
  36 sampler combinations, viewport and address rejection. This decodes command
  streams rather than executing them on a GPU.
- Clang ARMv7 Windows freestanding compile-to-assembly probe for the portable
  shader, raster, and triangle modules: PASS. The texture addressing path no
  longer imports an integer-division runtime helper. This is NOT a full WDK
  compile or link of the UMD/KMD.
- Windows 8.1 ARM32 SDK/WDK build, actual DDI ABI, driver registration, actual
  hardware execution, DWM and D3D conformance: **not performed**. The SDK/WDK
  and target phone were unavailable. Do not interpret the host pass as proof
  that the complete DLL builds or works on Windows.

## Remaining work for the next agent

1. Build both the active and scratch UMD using the exact Windows 8.1 WDK.
   Resolve any DDI type/member/signature errors, warnings or unresolved external
   symbols before changing feature advertisement. Run the ARM callback-model
   suite (`umd11/test_arm.py`) with Unicorn and the required SDK libraries.
   Check allocation lock/unlock synchronization and row-pitch assumptions on
   the real device. Extend the Windows callback fixtures to exercise the new
   CPU fallback and resource lifetime code.
2. Implement the missing device function table entries against the actual
   WDK `D3D11DDI_DEVICEFUNCS` definition. In particular: instanced and indirect
   draws, DrawAuto, resource and state hazard handling, resolve/mipmap generation,
   complete resource formats/subresources, shader resource/sampler bindings for
   all stages, geometry/stream-output, hull/domain, compute dispatch, UAVs and
   atomics, queries/predication and synchronization, deferred contexts/command
   lists, and all required capability queries. Do not insert success-returning
   placeholders for unsupported operations. Current unassigned table fields are
   still zeroed and are an integration blocker for general runtime use.
3. Replace restricted shader recognition/evaluation with a full DXBC frontend,
   typed IR, signature/resource handling, and native A3xx IR3 lowering. Validate
   instruction and resource limits, hardware capabilities, and security boundaries.
   Keep the CPU reference renderer as a regression oracle.
4. Design a validated programmable kernel ABI and per-context memory isolation
   before permitting untrusted shader-controlled GPU memory access. Implement
   native depth, formats, texture states, pipeline state, and submission.
5. Complete the WDDM registration/paging/recovery/presentation requirements
   documented in `render-kmd/WDDM-REGISTRATION-AUDIT.md`. Test on the J250F with
   recovery available; keep the installed display-only driver as rollback.
6. Pass the target feature-level requirements and applicable runtime tests before
   setting a nonzero `D3D11DDICAPS_3DPIPELINESUPPORT` result. Feature level 9_1
   is a more realistic first target than advertising unverified 11_0.

## Reference

Opcode identifiers checked against Microsoft's public tokenized program format:
https://github.com/microsoft/DirectX-Headers/blob/main/include/directx/D3D12TokenizedProgramFormat.hpp
The evaluator is an independently written limited implementation, not a copy
of the Microsoft header or a complete Direct3D runtime.
