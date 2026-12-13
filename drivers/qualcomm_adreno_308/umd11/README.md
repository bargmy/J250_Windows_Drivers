> **Dev21 note:** The following is historical Dev12 documentation. It is not current hardware evidence. See `../DEV21-HANDOFF.md` and `RUNTIME-SMOKE.md` for current changes, builds, tests and limitations.

# Adreno 308 development 12 for Windows RT 8.1

The installed J250F driver 0.2.38.36 is display-only. Windows still composes the
desktop using software rendering. Keep this experimental DLL out of system driver
registration. See render-kmd/WDDM-REGISTRATION-AUDIT.md for outstanding work.

## Phone test

The signed draw11.exe uses simulated runtime callbacks and the installed driver's
private escape for actual Adreno triangle draws. WARP handles staging and the
swap chain. The captures are normalized to RGBA after readback comparison.
All 12 images passed pixel verification, with 14 ordered GPU completions.
Run test11.exe and draw11.exe in a writable directory beside j250umd11.dll.
Run the latter from an interactive desktop. It overwrites the test captures.
The verifier can also check the supplied captures directly on a PC.

    python umd11/verify_draw.py

Drawing supports 64 by 64 RGBA8 and BGRA8 targets and a subset of SM5 MOV
instructions on position and color. Immutable 16-bit and 32-bit index buffers,
base vertices, strip restart and multiple draws are exercised. Each new draw
replays the target's triangles since clear, up to 192 expanded vertices.
This approach is limited to small tests. It does not implement general shaders,
scheduler submission, GPU desktop composition or a complete D3D feature level.

## Build

Use clang, lld-link, Python, Windows SDK and WDK 8.1. For the optional ARM
model test install Unicorn. Local rebuilds require separate signing.

    python project/windows/tools/build_arm.py --wdk C:/Kits/8.1 --raster-smoke --out build
    ./umd11/build.ps1 -Wdk C:/Kits/8.1 -Linker lld-link.exe
    python umd11/test_arm.py --wdk C:/Kits/8.1 --clang clang --lld lld-link.exe --out armtest

The ARM model passed 4428 clear and copy assertions using modeled kernel services.

## Existing desktop36.csv measurements

Samples 5 to 8 precede the Desktop switch. Samples 15 to 19 follow it.
Rows with intervals of 200 ms or more are excluded. Values are medians in ms.
The gap excludes the prior measured driver work. It may include scheduling,
application rendering and compositor work. This trace cannot isolate the cause.

    phase    count   entry interval    driver work    gap
    before     216            15.63           3.56   12.09
    after       96            32.46           3.85   28.42
