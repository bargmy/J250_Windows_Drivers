# Downlevel device creation audit

Audit target: the supplied Dev20 source, before Dev21 integration changes.
This document records the requirements and the original blockers. It is not a
claim that the implementation satisfies a feature level. Consult the current
handoff for changes subsequently made in this revision.

## The correct interface path

Windows 8 introduced native Direct3D 11.1 DDI pipeline identifiers for feature
levels 9_1, 9_2, and 9_3. A blanket statement that these levels can only be
implemented through a D3D9 UMD is incorrect. The legacy D3D9/10Level9 path also
exists, but it is a different entry point and shader contract.

Source: [Microsoft pipeline-level enumeration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ne-d3d10umddi-d3d11ddi_3dpipelinelevel).

In the original source, `versions()` enumerated only the 11.0 interface,
`deviceSize()` and `createDevice()` rejected every other interface, and
`createDevice()` filled only `D3D11DDI_DEVICEFUNCS`. The first necessary change
is a correctly typed `D3D11_1DDI_DEVICEFUNCS` path, with runtime build and selected
pipeline-level validation. Reinterpreting the old table pointer is not valid:
several callbacks have different signatures and descriptors.

The original Microsoft 8.1 WDK `d3d10umddi.h` restored for this revision defines
the final 11.1 interface as minor version 15, build 0. The release-candidate
interface is a separate minor 14/build 1. Use `D3D11_1_DDI_SUPPORTED`,
`D3D11_1_DDI_INTERFACE_VERSION`, and `D3D11_1_DDI_BUILD_VERSION` from the header,
not copied numeric literals. The runtime callback union still uses
`p11UMCallbacks`; there is no `p11_1UMCallbacks` member. Validate the high 16 bits
of `D3D10DDIARG_CREATEDEVICE.Version` as required by its documented contract.

Source: [Microsoft device creation structure](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d10ddiarg_createdevice).

The 11.1 differences include constant-buffer offsets/counts, copy/update flags,
a Boolean-returning flush callback, relocation, extended blend/rasterizer
descriptors, and extended shader signatures. ClearView, discard and direct-flip
support are separate callbacks. Each must have its actual signature and
semantics; a populated table alone is not support.

Source: [Microsoft 11.1 function table](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d11_1ddi_devicefuncs).

For both `ClearView` and `Discard`, the untyped `VOID *` argument is the private
object value, not a pointer to a `D3D10DDI_H*` wrapper. Microsoft's own DDI
implementation constructs the typed handle with `MAKE_D3D10DDI_HRENDERTARGETVIEW`
or `MAKE_D3D10DDI_HRESOURCE` directly from that value. A test passing the address
of its local handle wrapper would bless the wrong ABI.

Source: [Microsoft D3D11On12 context implementation](https://github.com/microsoft/D3D11On12/blob/master/src/context.cpp), `DeviceBase::ClearView` and `DeviceBase::Discard`.

## Capability queries

Dispatch by query type and validate the corresponding structure size. The old
unconditional `DataSize == sizeof(UINT)` check rejects valid 11.1 queries.

| Query | Data structure | Appropriate optional-capability report for the original code |
| --- | --- | --- |
| Threading | `D3D11DDI_THREADING_CAPS` | No driver command-list or concurrent-resource support |
| Shader | `D3D11DDI_SHADER_CAPS` | No doubles or compute/raw/structured-buffer extension |
| Pipeline support | `D3D11DDI_3DPIPELINESUPPORT_CAPS` | Enable a level only after its full required implementation exists |
| 11.1 options | `D3D11_1DDI_D3D11_OPTIONS_DATA` | `OutputMergerLogicOp` and `AssignDebugBinarySupport` false |
| Architecture | `D3D11_1DDI_ARCHITECTURE_INFO_DATA` | Current immediate system-memory path does not batch tile rendering |
| Minimum precision | `D3D11_DDI_SHADER_MIN_PRECISION_SUPPORT_DATA` | Both stage fields zero: default precision only |

The DDI options structure contains two Boolean fields, unlike the larger public
`D3D11_FEATURE_DATA_D3D11_OPTIONS` API structure. The minimum-precision DDI
structure in the original 8.1 kit uses `PixelShaderMinPrecision` and
`AllOtherStagesMinPrecision`. The current Learn capability-enumeration page
links to a different D3D9-oriented structure with different field names; the
actual target kit's `d3d10umddi.h` is authoritative for this implementation.
WDDM 1.3 option/marker queries are separate from this 11.1 interface.

Sources: [capability query enumeration](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ne-d3d10umddi-d3d10_2ddicaps_type),
[11.1 options](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/ns-d3d10umddi-d3d11_1ddi_d3d11_options_data),
[minimum precision](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dumddi/ns-d3dumddi-d3dddicaps_shader_min_precision_support).

## Shader input contract

The 11.1 VS/PS creation callbacks receive a token stream beginning with a
version DWORD followed by a length DWORD. They do not receive an entire DXBC
container. That is the documented tokenized-program format used by the existing
SM4/SM5 parser. The legacy D3D9 callbacks instead receive D3D9 shader tokens
ending in an END token. Do not feed one representation into the other parser.
Actual `*_4_0_level_9_1` compiler fixtures and a runtime trace remain necessary
to verify the complete downlevel shader path on the target OS.

Sources: [11.1 vertex shader creation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_createvertexshader),
[legacy shader-code processing](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/processing-shader-codes).

An unsupported valid shader cannot be treated as a recoverable capability
query. Shader-creation errors other than out-of-memory or device removal are
critical to the runtime; returning `E_NOTIMPL` is not a request for WARP fallback.
Similarly, required state callbacks cannot routinely reject valid runtime calls.

Source: [11.1 pixel shader creation error contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3d10umddi/nc-d3d10umddi-pfnd3d11_1ddi_createpixelshader).

## Why starting at 9_1 is smaller than 9_3

The public feature-level requirements are substantially larger than the original
one-target, one-texture shader specialization. Starting at 9_1 avoids the 9_3
requirements for four simultaneous render targets, 4096-pixel texture dimensions,
expanded shader instruction capacity and gradient instructions. Even 9_1 needs
general required shader operations, perspective texturing, mipmaps/cube textures,
the required blend/depth/stencil behavior and event-query completion.

The original native path has a 992-pixel target-width ceiling and two fixed
shader pairs. Its partial CPU interpreter has only three input/output register
slots, one texture, fixed constant indexing and 128 instructions. Those are not
general downlevel shader implementations. Changing the reported level cannot
make these paths satisfy the required contract.

Source: [Microsoft minimum downlevel capabilities](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/required-direct3d-9-capabilities).

Examples of missing baseline format behavior include R8_UNORM sampling,
D16_UNORM depth, BC1/BC2/BC3 textures, sRGB semantics, mipmaps and cube/volume
resources. The original `checkFormat()` reports render-target/blendable flags
only for three 32-bit color formats and does not even report full sampling
support for those formats. Implement each required format through allocation,
view creation, uploads, copies, sampling and rendering before setting its bits.

Source: [Microsoft required DXGI formats](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/required-dxgi-formats).

Windows RT Store applications are expected to support 9_1, which makes it a
useful first compatibility target. It does not establish that a partially
implemented 9_1 device can run the shell.

Source: [Microsoft feature support on Windows RT](https://learn.microsoft.com/en-us/windows/win32/direct3d11/using-direct3d-optional-features-to-supplement-direct3d-feature-levels).

## Separate discovery and packaging blocker

The original `backend/windows/J250fRender.inf.in` contains just one
`UserModeDriverName` element, `j250umd11.dll`. Microsoft documents D3D11 discovery
through the third element of this REG_MULTI_SZ list, after the D3D9 and D3D10
entries. The original DLL exports only `OpenAdapter10_2`. Registration must be
consistent with the actual entry points in the binaries. Merely copying the DLL
into System32 or changing its pipeline bits does not repair discovery.

Source: [Microsoft enabling D3D11 DDI support](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/enabling-support-for-the-direct3d-version-11-ddi).

The archive's optional legacy compiler build also references absent
`d3d/src/j250_d3d9_shader.c` and `compiler-win/` content. Statements in historical
subdirectory READMEs about that compiler's prior tests are not reproducible from
this archive. No existing full shader compiler was found in the delivered code.

## Required validation boundary

The new runtime smoke program must use the installed system DXGI/D3D11 APIs,
an explicitly selected hardware adapter, and ordinary public shader bytecode.
Private DDI fixtures cannot establish runtime device creation. Check the adapter
LUID, returned feature level, BGRA draw/readback, event completion, shared-resource
visibility, presentation/resize, and Direct2D/DirectWrite rendering. Each failed
phase needs its real HRESULT and device-removal reason. Successful basic tests
would still not establish full feature-level conformance, cross-process DWM
correctness, suspend/resume, scheduler recovery or video-codec acceleration.
