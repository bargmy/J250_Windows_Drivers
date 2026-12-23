# ARM32 Direct3D 9 user-mode resource driver

This directory implements the real WDK 8.1 `OpenAdapter` ABI and the resource
and transfer portion of a D3D9 user-mode driver for Windows RT 8.1 ARM32.
`umd9.dll` builds against unmodified WDK headers and the ARM `kernel32`
import library. **It is not an application-usable Direct3D implementation yet.**
`D3DDDICAPS_GETD3D9CAPS` returns `D3DDDIERR_NOTAVAILABLE`, and the display-only
driver's INF does not register this DLL as an accelerated rendering driver.

## Implemented behavior

- Adapter, device and kernel-context creation/destruction through actual runtime
  callbacks, with opaque-handle validation, device serialization and explicit
  rejection of recursive operations.
- Create/open/destroy buffers and selected linear 32-bit texture resources,
  including mip and cube-face layouts, bounded allocation sizes and shared
  kernel allocations. Resources remain retained when runtime cleanup fails.
- Synchronized `Lock`/`Unlock` with subresource offsets and padded pitches. The
  driver asks the runtime to synchronize accesses; it does not obtain a CPU
  pointer by treating a GPU virtual address as a physical address.
- `BufBlt`/`BufBlt1`, same-format rectangular `Blt`, `ColorFill` and complete
  selected mip-chain `TexBlt`/`TexBlt1`. Transfers involving runtime-owned system
  memory use the synchronized CPU path. GPU resources use the checked JRB2
  command transport shared with `../render-kmd/`.
- `Flush`/`Flush1` and explicit propagation of allocation, lock, command-buffer,
  submission and teardown failures. Successful submission is not represented as
  GPU completion.

Commands contain runtime allocation-list indices. They contain neither raw GPU
addresses nor application-controlled native GPU command streams. The kernel
bridge independently checks resource ownership, formats, offsets, rectangles,
access permissions and residency. The user-mode checks do not replace these
kernel checks.

Only the implemented offscreen format operations are returned by the format
queries. An optional compiler-enabled build adds the real shader-object DDIs
described below. General pipeline-state, draw, query and presentation DDIs, the
full required format set and a complete advertised feature level still need
integration. There is no D3D10/11 UMD in this directory.

## Optional shader objects and constants

The `J250_ENABLE_SHADER_COMPILER` build path implements the genuine WDK
Create/Set/Delete vertex-function and pixel-shader callbacks. Creation captures
the exact bounded bytecode, runs the D3D9 decoder, checks the requested stage,
and calls the actual `j250_ir3_compile_d3d9` export in `adreno308_compiler.dll`.
The result contains real A306A instructions and bounded compiler metadata.
The UMD retains its decoded IR and compiler-owned binary, and releases the
binary through `j250_ir3_binary_free` when the object is deleted or the device
is destroyed. Handles are unique across devices and object types and are never
reused after deletion. Failed decode, lowering, compilation, metadata validation
or allocation does not publish a successful object.

All six floating-point, integer and Boolean constant setters maintain separate
vertex and pixel state. Values preserve their raw bits. Prepared constants merge
shader-local DEF/DEFI/DEFB values without changing the device's global values;
switching shaders restores the proper global state. Boolean preparation uses
normalized replicated vectors. Float register limits are 256 for VS and 224 for
PS, with 16 integer and 16 Boolean registers per stage. Local shader version
restrictions remain the decoder/runtime's responsibility.

Create/Set/Delete vertex declarations retain bounded semantic/stream/offset
descriptors and convert FLOAT1 through FLOAT4 to their documented A3xx vertex
formats. Other types and processing methods return NOTAVAILABLE. The DDI takes
an explicit element count without an application-level end marker, as specified
in [Microsoft's shader-code processing contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/processing-shader-codes).

These objects and constants remain in user mode. The current KMD accepts only
typed copy/fill operations; it never accepts the application shader binary.
`pipeline_ready` remains zero, draw DDIs remain unavailable and GETD3D9CAPS still
returns NOTAVAILABLE. Successful shader compilation is not GPU execution or a
supported Direct3D feature level. The default DLL has no compiler dependency;
its rebuilt binary remains identical to the resource/transfer build.

## Build

Use Clang 19 with Windows ARM COFF support, `lld-link`, Python 3 and a separately
obtained original Windows 8.1 WDK. The WDK and Microsoft libraries are not
redistributed here. Run from the package root, substituting your tool paths:

```sh
python umd/tools/build_umd.py \
  --wdk /path/to/wdk/8.1 \
  --clang /path/to/clang-19 \
  --lld /path/to/lld-link-19 \
  --out /path/to/umd-output
```

The script creates the ARMNT DLL, linker map, stack reports and
`umd9-build.json`. It also runs Clang's static analyzer and fails if it
finds a diagnostic. On a case-sensitive host, a virtual filesystem overlay
provides Windows header case matching without changing WDK declarations.

The DLL imports only the heap and synchronization functions listed in the
verification report. Linking against the genuine SDK import library does not
prove that a particular RT installation loads the DLL; the supplied reference
files contain kernel modules, not `kernel32.dll`.

After building the actual compiler DLL/import library under `../compiler-win/`,
enable the optional path with:

```sh
python umd/tools/build_umd.py \
  --wdk /path/to/wdk/8.1 --clang /path/to/clang-19 --lld /path/to/lld-link-19 \
  --compiler-lib compiler-win/build-arm/adreno308_compiler.lib \
  --out /path/to/umd-with-compiler
```

This emits `umd9-shaders.dll`, with real imports of the compiler's D3D9
compile and binary-free functions. The compiler has its own documented private
ARM CRT dependency; that dependency is not redistributed here. Add `--test-dll`
to build the separate noninstallable actual-compiler callback test DLL, which
exports `J250UmdTestShaderCompile` and uses image base 0x18000000 so a model loader
can load it alongside the compiler at 0x10000000.

## Verification

```sh
python umd/tools/test_umd_arm.py \
  --wdk /path/to/wdk/8.1 \
  --clang /path/to/clang-19 \
  --lld /path/to/lld-link-19 \
  --python-path /path/to/python-packages \
  --out /path/to/umd-arm-tests

python render-kmd/tools/test_integration_arm.py \
  --wdk /path/to/wdk/8.1 \
  --clang /path/to/clang-19 \
  --lld /path/to/lld-link-19 \
  --python-path /path/to/python-packages \
  --out /path/to/integration-tests
```

`--python-path` is optional if Unicorn is installed in the active interpreter.
The component suite executes the actual production ARM objects: four cases,
507 assertions, and zero modeled heap or lock leaks. It exercises lifecycle,
layouts, byte-exact copies, mip transfers, sharing and failure recovery.

The combined suite executes the actual UMD, kernel bridge, resource core and VM
objects through genuine WDK structures: two cases, 598 assertions, eight
validated transfer commands, and zero modeled pool/heap/lock leaks.

Both suites explicitly model the Windows runtime and OS services. The combined
test's final transfer executor is a CPU oracle. Neither result means that
Windows loaded the driver, that a Direct3D application created a device, or
that an Adreno GPU executed these commands. The new native hardware backend is
separately implemented and verified under `../backend/`.

Reports: `verification/build/umd9-build.json`,
`verification/arm/umd-arm-tests.json` and
`../render-kmd/verification/integration/umd-kmd-integration-arm-tests.json`.

`test_umd_arm.py --shader-model` additionally executes the actual ARM shader
DDIs, decoder, declaration conversion, lifetime handling and constant preparation
with an **explicit compiler ownership/result model**. Its seven cases currently
pass 606 assertions with no modeled heap or synchronization leaks. This suite
checks wrong-stage/foreign/stale handles, failed compilation cleanup, local
constant overrides, retained objects after failed device cleanup and rejected
declarations. It does not execute Mesa. Its report is
`verification/shader-arm/umd-arm-tests.json`; actual compiler execution evidence
is recorded separately by `../compiler-win/`.

The actual ARM compiler integration is also executed, with no replacement
compiler callback. `../compiler-win/verification/umd-end-to-end.json` records 17
passing assertions: the compiled UMD calls its genuine DDI function table,
creates and binds a vertex shader and a pixel shader with local constants,
invokes the actual ARM Mesa compiler DLL, verifies nonempty native binaries and
prepared DEF values, and releases both shader objects and the device. The run
also executes DLL attach and explicit unload, leaving zero UMD heap allocations
or held locks. CRT, Win32 and D3D runtime
callbacks are explicit models; Windows and GPU execution remain untested.

```sh
python umd/tools/build_umd.py \
  --wdk /path/to/wdk/8.1 --clang /path/to/clang-19 --lld /path/to/lld-link-19 \
  --compiler-lib compiler-win/build-arm/adreno308_compiler.lib --test-dll \
  --out umd/verification/compiler-runtime
python compiler-win/tools/test_umd_compiler.py \
  --python-path /path/to/python-packages
```

## Primary interface references

- [Microsoft: User-mode display driver functions](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/user-mode-display-driver-functions)
- [Microsoft: OpenAdapter](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/nc-d3dumddi-pfnd3dddi_openadapter)
- [Microsoft: Required Direct3D 9 capabilities](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/required-direct3d-9-capabilities)
- The original WDK 8.1 `d3dumddi.h`, `d3d9types.h` and `d3dukmdt.h` define the
  structures and function-pointer signatures used by this implementation.
