# Dev21 native rendering work

## Concrete correction

The inherited source-over path enabled destination blending in GMEM bypass.
Mesa 24.3.0's A3xx driver routes blended draws through GMEM. The current source
now provides a real bounded restore/render/resolve command sequence for the
existing fixed color and texture/modulate programs, and the old bypass entry
points reject blending. No feature capability flag was changed by this work.

Each 256×128 tile uses 128 KiB for one RGBA8 color attachment. Restore samples
existing target contents into GMEM, the original draw uses the full framebuffer
viewport plus tile offset/scissor, and resolve writes that tile back. Right and
bottom tiles use their actual dimensions. The source and destination cannot
alias in the application's texture draw. BGRX restore samples opaque alpha and
initializes all four GMEM lanes before the RGB-only scene write.

The GPU wrapper preflights every selected tile before the first submission,
serializes tile fences, retains mappings and uploads after uncertain completion,
and uses one timeout budget for the entire tiled draw. Its command staging
buffer resides in the pool-allocated GPU object. The 160-byte auxiliary vertex
upload and four exact fixed programs fit in the existing 8 KiB shader arena. The
first 4 KiB containing inherited compute programs are preserved. This needs no
new Windows allocation or public PM4 interface.

## Native dimensions

The arbitrary 992-pixel target width has been raised to 4096 with a 16384-byte
maximum pitch. A3xx BIN_WIDTH encodes an 8-bit count of 32-pixel units, and the
upstream sysmem path uses pitch/cpp. The actual limit is checked before encoding,
as are allocation bounds, stride, alignment, permissions and overlapping
ranges. Window-scissor coordinate encoding in the user wire remains a separate
UMD/core constraint; widening this builder does not widen that wire field.

## Executed verification

- Packet tests: 108 GMEM sequences, including both fixed scene programs,
  three color layouts, two source-over modes and all nine tiles of 513×259.
  They check all three draw phases, restored target address, GMEM read-enable,
  tiled MRT layout/base/pitch, blend factors, scissors, viewport, shader binding,
  resolve destination/swizzle and protected-mode restoration. Maximum 965 dwords.
- Vertex tests compare integer-only normalized edge construction over 3840
  widths. Invalid or short outputs stay unchanged.
- GPU submission model: nine-tile ring wrap, scissor tile selection, immutable
  storage, permission and alias failures, a fault in tile 2, missing completion
  fence, non-idle status and a shared operation deadline. This model executes
  the C submission code and parses packets; it does not execute the GPU ISA.
- Both host suites pass GCC AddressSanitizer and UndefinedBehaviorSanitizer.
- Full ARM Windows 8.1 miniport/integration DLL build and link pass with genuine
  Microsoft SDK/WDK headers and libraries, Clang 19 and `-mfpu=none`. WDDM backend
  and dispatch static analysis report zero findings. New functions' compiled
  stack frames are 304 bytes (`raster_submit`),344 bytes (`raster_gmem_submit`),
  280 bytes (`build_gmem`), excluding their callees; no 4 KiB packet array is placed
  on the kernel stack.

Reproduce host verification:

```sh
python3 project/render/raster/tools/test_native.py --out /tmp/j250-native
```

Reproduce real Windows ARM build:

```sh
python3 backend/tools/build_backend.py --miniport --wdk <Kits8.1> --clang <clang> --lld <lld-link> --out <build-output>
```

## Remaining code requirements

These changes do not create a general native VS/PS compiler. The native path
still uses two immutable shader pairs and a narrow CPU specialization stage.
Full native shader linkage, varying semantics, texture/mip/format coverage,
depth/stencil, other required draw/state operations and runtime feature-level
conformance remain incomplete. No GPU was executed in this environment. The
new GMEM sequencing, color swaps, blend precision, seam behavior and recovery
must be tested on the device. The width change likewise establishes validated
command encoding, not observed hardware rendering.

The Mesa 24.3.0 source archive was downloaded from its official source and its
SHA256 verified. It is available to continue compiler integration. The earlier
project-specific D3D9 frontend/export patch and Windows compiler integration
referenced by the inherited files are missing from the supplied source, so the
fixed-program provenance cannot by itself supply a general shader compiler.

## Primary sources consulted

- Official Mesa source archive: <https://archive.mesa3d.org/mesa-24.3.0.tar.xz>
- Official release/checksum: <https://docs.mesa3d.org/relnotes/24.3.0.html>
- Archive SHA-256: `97813fe65028ef21b4d4e54164563059e8408d8fee3489a2323468d198bf2efc`.
- In that verified source: `src/freedreno/registers/adreno/a3xx.xml`,
  `src/gallium/drivers/freedreno/a3xx/fd3_gmem.c`, `fd3_blend.c`,
  `src/gallium/drivers/freedreno/freedreno_draw.h`, `freedreno_autotune.c` and
  `freedreno_context.c`. Register facts and sequencing use these primary sources.

The MIT notices for this integration and the upstream code are retained in
`project/render/raster/LICENSE` and the generated register headers.
