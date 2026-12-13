# Test the installed driver through the real Windows graphics runtime

`runtime_smoke.exe` is a standalone ARM32 diagnostic. It calls the system
DXGI/D3D11 interfaces and does not import `j250umd11.dll` directly, replace
runtime callbacks or use a private draw escape. It selects an enumerated
hardware adapter, rejects DXGI software adapters, and requests feature levels
9_3, 9_2, then 9_1. It never requests WARP. With an explicit adapter, the API's
required driver type is `D3D_DRIVER_TYPE_UNKNOWN`; that does not mean software
fallback.

Source: [Microsoft D3D11CreateDevice contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-d3d11createdevice).

This program is intended for a working, installed rendering-driver development
build. It does not install the driver or change registry settings. With a
display-only adapter or zero exposed feature levels, device creation is expected
to fail. That is a useful diagnosis, not a successful hardware test.

## Build

Use the original Windows 8.1 SDK/WDK headers and ARM import libraries, Python 3,
Clang with Windows ARM COFF support, and LLD. The SDK root must contain
`Include/um`, `Include/shared`, `Include/km/crt`, and `Lib/winv6.3/um/arm`.

```powershell
python umd11/tools/build_runtime_smoke.py --sdk C:/Kits/8.1 --clang clang --lld lld-link --fxc C:/Kits/8.1/bin/x64/fxc.exe --out build/runtime-smoke
```

The executable uses a tiny freestanding memory implementation. The Direct2D and
DirectWrite helper is C++ solely for the ordinary COM interface declarations;
it does not need a C++ runtime or a compiler DLL on the phone.

The triangle shaders must be compiled by the Microsoft SDK shader compiler.
They deliberately use `vs_4_0_level_9_1` and `ps_4_0_level_9_1`. If cross-compiling
the executable on Linux, omit `--fxc`, then compile the two fixtures on a Windows
development machine and place them beside the executable:

```powershell
fxc /nologo /T vs_4_0_level_9_1 /E SmokeVS /Fo runtime_smoke_vs.cso umd11/runtime_smoke.hlsl
fxc /nologo /T ps_4_0_level_9_1 /E SmokePS /Fo runtime_smoke_ps.cso umd11/runtime_smoke.hlsl
```

A missing or invalid shader file fails the triangle phase. It is never replaced
with a hard-coded driver-private shader token stream. The build report records
whether that invocation generated the shader fixtures and explicitly records
that a cross-build does not execute Windows or the GPU.

## Run on the target device

Copy the executable and both `.cso` files into a writable test directory. From
that directory:

```powershell
./runtime_smoke.exe --adapter 0
```

The program lists available adapters and records the selected adapter's vendor,
device identifier and LUID. Change the index to select the actual Adreno adapter
when multiple adapters exist. `--debug` explicitly requests the installed D3D11
debug layer; its absence is a failure, with no silent retry without debugging.
Do not use `--debug` unless that layer is available on the target.

Output goes to the console and `j250-runtime-smoke.log` in the working directory.
Successful readbacks also write `j250-runtime-draw.bmp` and
`j250-runtime-d2d.bmp`. The program reports a failure if a required phase cannot
run, rather than silently treating a skipped phase as passed.

| Phase | What it checks |
| --- | --- |
| Device creation | Real D3D11 runtime creation at a requested level; returned device adapter LUID matches the selected hardware adapter |
| BGRA clear | Every pixel of an odd-width 129×97 target survives clear/copy/staging-map readback with the expected color |
| Programmable draw | Genuine compiler-produced level-9 VS/PS and input-layout creation; triangle interior and background readback |
| Event query | A real event query following a clear returns completion, followed by a pixel check |
| Shared surface | A producer completes its write; a second real D3D11 device opens the same legacy shared allocation and reads the expected pixels |
| Presentation | A visible windowed BGRA swap chain accepts a present, after back-buffer readback |
| Resize | Old back-buffer references are released; ResizeBuffers, new-size readback and another present succeed |
| Direct2D/DirectWrite | A hardware-only DXGI-surface render target draws a rectangle and text; readback checks rectangle/background and nonempty glyph coverage |

Readback maps and query polling have a ten-second deadline for ordinary
`WAS_STILL_DRAWING`/`S_FALSE` results. A blocked or crashing driver call itself
cannot be recovered by an application-side polling timeout. An occluded
presentation is reported as unobserved and fails the presentation phase.

## Read the result correctly

Exit code zero means all basic smoke phases passed. A nonzero code is a bitmask:
device/adapter 1, clear 2, triangle 4, event 8, sharing 16, presentation 32,
resize 64, Direct2D/DirectWrite 128. Each failure records its phase and HRESULT;
API failures inside a phase also record the originating call. Pixel mismatches
include diagnostic expected/actual values where applicable.

The reported legacy DXGI UMD version is diagnostic information. On Windows 8.1
it does not prove the version of a separate D3D11 DLL. The final device-removal
reason is reported independently.

This is a smoke test, not a feature-level conformance suite, performance
measurement or proof that every driver operation ran on the GPU. In particular,
the sharing phase uses two devices in one process and does not establish
cross-process DWM behavior. A passing result does not validate shell startup,
flip-model presentation, all fonts/effects, suspend/resume, fault recovery,
all required formats or video-codec acceleration.
