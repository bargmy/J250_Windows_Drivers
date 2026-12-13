# A306A raster bring-up source provenance

The packet builder is original integration code under the MIT license. Register
names, field encodings, formats, and pipeline sequencing come from the upstream
Mesa 24.3.0 Freedreno A3xx driver, which carries Rob Clark's MIT notice. The three
generated XML headers retain upstream copyright/license notices.

- Upstream archive: <https://archive.mesa3d.org/mesa-24.3.0.tar.xz>
- Archive SHA-256: `97813fe65028ef21b4d4e54164563059e8408d8fee3489a2323468d198bf2efc`
- Official checksum: <https://docs.mesa3d.org/relnotes/24.3.0.html>
- Relevant upstream files: `src/gallium/drivers/freedreno/a3xx/fd3_emit.c`,
  `fd3_program.c`, `fd3_gmem.c`, `fd3_draw.c`, `fd3_format.c`, `fd3_texture.c`, `fd3_rasterizer.c`,
  `fd3_context.c`, and `src/freedreno/registers/adreno/{a3xx,adreno_common,adreno_pm4}.xml`.

The inherited native programs were compiled from the original D3D9 fixtures
`d3d/fixtures/passthrough-vs.d3d9`, `color-ps.d3d9`, `textured-vs.d3d9` and
`textured-ps.d3d9`, translated to TGSI by the
new token frontend, then compiled by Mesa's actual TGSI → NIR → IR3 pipeline
with `chip_id=0x03000620`. There are no extracted proprietary shaders. The
machine words, regids and instruction sizes in `j250_a3xx_programs.h` are
generated together from compiler output. `tools/generate_programs.py` checks
the exact restricted interface before regenerating that header.

The build/export patch is `mesa-port/ir3-export.patch`. It fixes the offline
CLI's TGSI stage, type-cache initialization and missing frontend lowering,
then invokes the normal shader/variant API instead of lowering the same
variant twice. These changes do not disable compiler assertions or insert
success markers. The full upstream source archive and patch must accompany
the package or be retrieved and hash-verified before a rebuild.

# Supported path and boundary

This builder emits actual raster commands for one linear B8G8R8A8 target,
unindexed triangle lists, interleaved float4 clip positions and float4 RGBA,
and fixed immutable vertex and fragment programs. It configures vertex fetch,
varying linkage, interpolation, viewport/scissor, color writeback and shader
state, and emits `CP_DRAW_INDX`. The original color-only entry point remains
347 dwords with its 384-dword limit, byte-for-byte equal to the earlier stream.

The separate `j250_a3xx_build_textured_draw` entry point adds an immutable
texture/modulate VS/FS pair, three float4 vertex attributes (position, RGBA,
UV), a normalized-coordinate single-level linear BGRA8 texture, independent
point/linear min/mag filters, and clamp/repeat/mirror address modes. It emits
actual sampler, texture descriptor, mip-address and constant LOAD_STATE packets;
the FS zero immediate and varying linkage are derived from compiler metadata.
Its 391-dword stream has a separate 416-dword bound. Texture addresses require
READ authorization and cannot overlap any target, private or shader storage.
The color smoke wrapper's ABI and 384-word command stack are unchanged.

Dev21 adds a bounded GMEM path for the existing premultiplied and straight
source-over blend modes. This corrects the earlier implementation, which set
blend bits while leaving GMEM_BYPASS enabled. The upstream A3xx path treats
blending as a GMEM reason: `freedreno_draw.h:fd_blend_tracking`,
`freedreno_autotune.c:fallback_use_bypass`, and
`a3xx/fd3_gmem.c:fd3_emit_tile_mem2gmem`, `fd3_emit_tile_renderprep`,
`fd3_emit_tile_gmem2mem`. These sources were re-read from the hash-verified
24.3.0 archive for this revision.

The new entry point restores one 256x128 RGBA8 tile (128 KiB) from the original
target, renders the original geometry in that tile, and resolves the tile back
to system memory. The restore uses the existing immutable textured program;
the resolve uses the existing immutable color vertex program. Both rectangle
passes use the upstream RECTLIST/RASTER_MODE sequence. Tile geometry, program
addresses and PM4 are constructed only by the kernel integration. Destination
contents are restored even outside the primitive so uncovered pixels survive.
BGRX restore explicitly initializes logical alpha to one. Partial edge tiles
retain the 256-pixel GMEM pitch while their viewport and scissor use the actual
edge width/height. No arbitrary application shader or PM4 entry point is added.

The system-memory entry points now reject destination blending. Their validated
maximum target width is 4096, with a maximum 16384-byte pitch. The previous
992-pixel bound was not the register field limit: upstream `a3xx.xml` gives
BIN_WIDTH bits 4..11 in units of 32 pixels, and `fd3_emit_sysmem_prep` programs
it with the resource pitch divided by bytes per pixel. Shader and texture
limits, depth/stencil, sRGB, mipmapping and MSAA remain separate requirements.

It validates chip profile, dimensions, pitch/alignment, arithmetic bounds,
read/write authorization, non-overlap and output capacity before producing a
stream. Its viewport values are encoded using integer arithmetic; kernel CPU
floating-point instructions are not needed. It does not own MMIO, SMMU maps,
scanout, power, firmware, CPU1 arbitration or completion interrupts.

The optional Windows `J250_ENABLE_RASTER_SMOKE` integration accepts only a
kernel-created typed draw description and copies the immutable internal
programs into driver-owned shader storage. It calls the existing private
submission path for its exact fence/RPTR/idle completion checks. It exposes
neither arbitrary PM4 packets nor an application shader upload interface.

# Dev21 verification

`python project/render/raster/tools/test_native.py` builds two host test suites
with AddressSanitizer and UndefinedBehaviorSanitizer. They inspect real packets
and model submission completion; they do not execute Adreno instructions.

- Existing color 347/textured 391-dword streams, 36 sampler combinations and
  nine source/target layout combinations retain their tests.
- Wider native targets include 992, 993, 1024, 1920, 4095, 4096 pixels and the
  4096x4096 endpoint, with pitch, scissor and BIN_WIDTH encoding checks.
- 108 restore/draw/resolve combinations cover three formats, both source-over
  modes, both fixed scene programs, nine tiles and partial right/bottom edges.
  The maximum current tile packet is 965 dwords, below its 1152-dword bound.
- Auxiliary texture coordinates use integer-only correctly rounded float-bit
  construction, checked against host division over 3840 widths. Vertex and
  packet outputs remain untouched on validation/capacity failure.
- Submission tests cover nine-tile ring wrap, a one-tile scissor, preservation
  of the existing compute programs, permission and overlap failures, a fault
  in the second tile, missing fence, busy GPU state and one shared deadline.
  No later tile starts after an uncertain prior completion.

The full miniport and integration DLL also compile and link against unchanged
Microsoft Windows 8.1 SDK/WDK ARM headers/libraries with Clang 19, `-mfpu=none`,
`-Wall -Wextra -Werror`. The two WDDM integration modules pass Clang static
analysis. These checks do not establish Windows kernel loading, GPU execution,
DWM acceleration or display correctness. Live Windows RT import verification
against a device OS image has not been performed.

The optional hardware smoke test is still a bring-up test of the original
fixed triangle. It does not establish GMEM blend correctness. Device tests
must compare overlapping translucent rectangles against a reference at tile
seams and partial edges, verify preserved background pixels and all three
color layouts, and exercise faults/reset before relying on desktop rendering.

# Rebuild provenance limits

The inherited program header refers to the earlier `d3d/`, `mesa-port/` and
`compiler-win/` compiler work, which is not present in the supplied Dev20 source
archive. Its immutable program bytes are retained unchanged in Dev21. The
upstream Mesa archive was obtainable and hash-verified during this work, but
the missing project-specific D3D9 frontend/export patch and Windows compiler
integration have not been reconstructed. No general native shader compiler
or full D3D feature level is implied by these packet/submission tests.
