# GPU source inputs

The fixed compute command core, shader generator and generated compute shader
header originate from the user-uploaded .38.17 source. The exact uploaded
bytes are preserved in the package's `baseline/gpu` directory; hashes are in
`verification/BASELINE-MANIFEST.json`. Their per-file SPDX/MIT notices and
Freedreno attribution remain unchanged.

The new opt-in typed raster wrapper in `src/j250_gpu.c` calls the original
private submission/completion path. It accepts only driver-owned immutable
programs and bounded resources. The actual raster builder and generated
hardware headers are in `../render/raster`, with their own LICENSE and
PROVENANCE.md. The full pinned upstream Mesa source archive, compiler patch,
original D3D9 fixtures and native shader metadata are included elsewhere in
the same package.

The firmware profile remains the uploaded A306A value `0x03000620`; it is not
a new measurement of the GPU ID. The display name Qualcomm Adreno 308 remains
the user's existing name. The two external A300 microcode files are validated
by their existing exact SHA-256 checks and remain separate licensed binaries.

The new default-off conditional compilation was checked against a rebuild of
the uploaded source: the resulting default SYS is byte-identical. The opt-in
raster binary is a development test, with no on-phone result claimed here.
