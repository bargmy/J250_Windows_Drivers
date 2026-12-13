# Qualcomm Adreno 308 for Samsung J250F

> [!WARNING]
> **Incomplete. This GPU driver does not work yet.** It cannot currently
> accelerate Start, desktop composition, or apps through Direct3D 11.
> Keep your working display driver installed.

This is development source for Windows RT 8.1 ARM32. The driver exposes
no complete Direct3D feature level. The kernel miniport and user-mode DLL
build locally, but this pair has not been tested on the phone.

Changes since Dev21 include event queries, a D16_UNORM depth path in the
software rasterizer, and support for more affine color and texture-coordinate
expressions in the native draw path. Six host test programs and 9,672 assertions
in the ARM callback model passed. These tests do not verify physical GPU output.

The Dev18 through Dev21 notes are historical. Some refer to build reports,
archives and compiler sources omitted from this source snapshot.

## Build the Windows ARM32 components

Use Python 3, Clang, LLD, and the original Windows SDK/WDK 8.1 headers and ARM
libraries. The commands work with a combined kit root. The UMD builder also
accepts a separate `--sdk` root. Microsoft kit files are not bundled.

```powershell
python backend/tools/build_backend.py --miniport --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/kmd
python umd11/tools/build_umd11.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd11 --fixtures
python umd/tools/build_umd.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd9
```

The legacy builder produces `j250umd9.dll`; the INF expects that binary under
`j250umd.dll`. This legacy transport has no complete D3D9 capability set.
The D3D11 DLL's old `OpenAdapter10` probe explicitly returns unsupported; its
implemented adapter entry point is `OpenAdapter10_2`.

Rebuild all components together: allocation/batch ABI is `0x00010002`,
user/adapter ABI is `0x00020002`, and row alignment remains 128 bytes. The
version change prevents mixing the previous KMD's native rendering behavior
with the new UMD. The development INF is version `0.2.38.47` and registers the
D3D11 DLL in the third `UserModeDriverName` slot.

The source archive contains no Microsoft headers/libraries, proprietary GPU
firmware, signing keys or signed installable driver package. Separately supplied
ARM build outputs are unsigned development binaries, with build reports; they
are not a completed or hardware-validated display-driver release.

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
