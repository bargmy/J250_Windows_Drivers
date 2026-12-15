# J250F Adreno 308 – Windows Phone 8.1 ARM32

The rendering port targets WDDM 1.3 and a native 540x960 BGRX display.
The `stockclock` kernel accepts the 200 and 400 MHz UEFI handoffs with
CX level 384 and a 400 MHz BIMC vote. Install it before switching firmware.
The `keeptile` kernel and `publishdraw` D3D11 driver ran on the phone at
200 MHz; 400 MHz still needs hardware validation. The stack needs native UI assets
and native touch coordinates. The renderer is experimental: Start and apps
render on hardware, but stalls and incomplete Direct3D support remain.

## Build

Run from `drivers/qualcomm_adreno_308` with Python, pefile, clang, lld-link,
the ARM Windows 8.1 WDK, and the 8.1 SDK including x64 fxc. Supply local
ARM32 ROM exports in `build/rom` (kernelbase.dll, ntdll.dll, msvcrt.dll,
ntoskrnl.exe, hal.dll, d3d11.dll and dxgi.dll). Prepare the Mesa sources
using `mesa-port/upstream-manifest.json` and the compiler-win tooling.

```powershell
python wp81/build.py --compiler --accelerated --wdk "$env:WDK81" --sdk "$env:SDK81" --lld (Get-Command lld-link.exe).Source --rom build/rom
python project/render/raster/tools/test_native.py
python umd11/tests/run_portable.py
```

`build/wp81/experimental` contains the rendering miniport `J250fRender.sys`,
`j250umd11.dll`, `j250umd.dll` and `j250compiler.dll`. The test phone uses
the J250fDisplay service with the rendering SYS installed as J250fDisplay.sys.
The separate display-only SYS does not provide shader rendering. Outputs
require signing and matching driver registration. ROM files, signing
credentials and deployment images are not part of this source tree.

## Hardware status

The GPU executes translated shaders and tiled blending. Compatible queued
draws share one GMEM restore and resolve; live scanout, depth, feedback and
incompatible draws remain separate. The native panel buffer is still copied.
One 280-interval trace measured 18.68 worker presentations/s, median 47.6 ms,
p95 92.6 ms. This is not a panel refresh measurement or a stability guarantee.

## JFP6 diagnostics

Put the matching UEFI checkout's `scripts` directory on `PYTHONPATH` for
`j250f_pyusb` and install PyUSB. With CPU1MON connected and the display awake,
run `python wp81/deep_profile.py 15` and then `python wp81/gpu_status.py --errsite`.
The profiler writes local HTML and CSV reports under `wp81/deep/`.
The 50 stages measure worker wall time, including preemption. `tile.rptr`
tracks time until observed command consumption, not shader execution time.
`sync.return` starts after the interrupt and DPC queue callbacks and ends
when DxgkCbSynchronizeExecution returns. It does not identify a preempting thread.
