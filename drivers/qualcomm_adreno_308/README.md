# Qualcomm Adreno 308 for Samsung J250F

> [!WARNING]
> Experimental Windows RT 8.1 ARM32 driver. Cold boot and long-term stability
> are unverified. Keep a working recovery path available.

## Hardware status for 0.2.38.101

On the SM-J250F, DWM loaded the D3D11 driver and USB framebuffer captures
confirmed accelerated desktop, Explorer and Start output. The portrait path
can write the primary surface and panel in a single GPU dispatch. The
`--wp81-render` option enables the shared Adreno rendering backend on RT.

Sustained 60 FPS remains unresolved. In an 18-second moving-window test
on the bare desktop, consecutive active presents had a 33.3 ms median and
50.0 ms 90th percentile. Start transitions reached a 16.7–16.9 ms median
but still stalled. D3D11 support is incomplete and feature-level conformance
has not been verified.

## Build the Windows ARM32 components

Use Python 3 with pefile, Clang, LLD, and the original Windows SDK/WDK 8.1 headers and ARM
libraries. The commands work with a combined kit root. The UMD builder also
accepts a separate `--sdk` root. Microsoft kit files are not bundled.

```powershell
python backend/tools/build_backend.py --miniport --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/kmd --wp81-render --test-contiguous-tiles --frame-timing --rt-low-latency --test-direct-blend --test-direct-pipe --rt-stream --rt-pair-rows --rt-wc --rt-mirror
python umd11/tools/build_umd11.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd11 --shell-trial-93 --rt-trial --batch-compositor --batch-fixed
python umd/tools/build_umd.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd9
```

The legacy builder produces `j250umd9.dll`; the INF expects that binary under
`j250umd.dll`. This legacy transport has no complete D3D9 capability set.
The D3D11 DLL's old `OpenAdapter10` probe explicitly returns unsupported; its
implemented adapter entry point is `OpenAdapter10_2`.

Build the kernel and user-mode drivers together. For the `.101` INF in
`backend/windows`, package `j250umd11.dll` as `j250umd11_rt101.dll` and
include the ARM32 `j250compiler.dll` built from `compiler-win`.

The source tree excludes Microsoft kits, firmware, signing keys and installable
packages. The compiler build needs the Mesa tarball identified by
`mesa-port/upstream-manifest.json`. Preserve the original bytes of generated
files and patches because the build checks their SHA-256 hashes.

## Validation

```sh
python umd11/tests/run_portable.py
python render-kmd/tools/test_core.py --out build/core-tests
python umd11/test_arm.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/arm-tests
python umd11/tools/audit_ddi.py --header C:/Kits/8.1/Include/um/d3d10umddi.h
```

The ARM callback harness models OS services. It is distinct from the real-runtime
smoke executable. A successful build, callback model or PM4 inspection does not
prove GPU draw correctness or that DWM can start on this adapter. The smoke
executable requires genuine `fxc`-compiled level-9 `.cso` fixtures for its triangle
phase; its documentation gives the exact build commands.
