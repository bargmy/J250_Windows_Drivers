# Qualcomm Adreno 308 for Samsung J250F

> [!WARNING]
> **Incomplete. This GPU driver does not work yet.** It cannot currently
> accelerate Start, desktop composition, or apps through Direct3D 11.
> Keep your working display driver installed.

## Hardware status for 0.2.38.60

**Do not install this experimental build on a working phone.** On the J250F
running Windows RT 8.1 ARM32 the kernel driver started, mapped the shared
primary surface, committed the display mode and accepted its GPU address.
Desktop Window Manager then exited repeatedly with 0x8898008D
(`MILERR_NO_HARDWARE_DEVICE`). The interactive session ended. The phone was
restored to display-only 0.2.38.45 at 960 x 540 landscape, 60 Hz. That version
uses WARP for composition and still slows down after switching to Desktop.

The experimental D3D11 build reports feature level 9_1 when built with
`--shell-trial-91`. The implementation is incomplete. The default build keeps
this claim disabled. The kernel accepts a limited set of shader programs.
The Mesa 24.3 compiler sources under `compiler-win` are for development with
trusted shader inputs. They are separate from the runtime DLL.

The next step is to trace adapter opening, capability negotiation and device
creation in the actual DWM session. A successful kernel mode set alone does
not establish that the runtime accepted the user-mode driver.

## Build the Windows ARM32 components

Use Python 3 with pefile, Clang, LLD, and the original Windows SDK/WDK 8.1 headers and ARM
libraries. The commands work with a combined kit root. The UMD builder also
accepts a separate `--sdk` root. Microsoft kit files are not bundled.

```powershell
python backend/tools/build_backend.py --miniport --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/kmd
python umd11/tools/build_umd11.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd11 --shell-trial-91
python umd/tools/build_umd.py --wdk C:/Kits/8.1 --clang clang --lld lld-link --out build/umd9
```

The legacy builder produces `j250umd9.dll`; the INF expects that binary under
`j250umd.dll`. This legacy transport has no complete D3D9 capability set.
The D3D11 DLL's old `OpenAdapter10` probe explicitly returns unsupported; its
implemented adapter entry point is `OpenAdapter10_2`.

Rebuild all components together: allocation/batch ABI is `0x00010002`,
user/adapter ABI is `0x00020002`, and row alignment remains 128 bytes. The
version change prevents mixing the previous KMD's native rendering behavior
with the new UMD. The development INF is version `0.2.38.60` and registers the
D3D11 DLL in the third `UserModeDriverName` slot.

The source tree excludes Microsoft kits, firmware, signing keys and installable
packages. The optional compiler build needs the Mesa tarball identified by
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
