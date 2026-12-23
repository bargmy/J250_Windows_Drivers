#!/usr/bin/env python3
"""Build qcom_adreno308_display for Windows RT 8.1 using an installed genuine WDK 8.1.

No WDK headers, import libraries, or reference OS binaries are redistributed.
LLVM's VFS supplies Windows case-insensitive header lookup on Linux; the header
contents, structures, and function declarations remain unchanged.
"""
import argparse
import hashlib
import json
import pathlib
import plistlib
import re
import shutil
import subprocess
import tempfile

from pe_image import PE

ROOT = pathlib.Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(argv):
    subprocess.run([str(x) for x in argv], check=True)


def header_overlay(wdk, private):
    def tree(directory):
        entries, seen = [], set()
        for path in sorted(directory.iterdir()):
            if path.name.lower() in seen:
                continue
            seen.add(path.name.lower())
            if path.is_dir():
                entries.append({"type": "directory", "name": path.name,
                                "contents": tree(path)})
            elif path.is_file():
                entries.append({"type": "file", "name": path.name,
                                "external-contents": str(path.resolve())})
        return entries
    include = wdk / "Include"
    overlay = private / "wdk-vfs.json"
    overlay.write_text(json.dumps({"version": 0, "case-sensitive": False,
        "use-external-names": False, "roots": [{"type": "directory",
        "name": str(include), "contents": tree(include)}]}, indent=2) + "\n")
    return overlay


def verify_imports(image, reference):
    files, cache = {}, {}
    for path in sorted(reference.rglob("*")):
        if path.is_file() and path.suffix.lower() in (".sys", ".dll", ".exe"):
            previous = files.get(path.name.lower())
            if previous is not None and sha(previous) != sha(path):
                raise ValueError("Ambiguous reference module: " + path.name)
            files[path.name.lower()] = path

    def resolve(module, name, trail=()):
        if (module, name) in trail:
            raise ValueError("Circular PE export forwarder")
        if module not in files:
            raise ValueError("Missing actual RT 8.1 reference binary: " + module)
        if module not in cache:
            pe = PE(files[module].read_bytes())
            if pe.machine != 0x1C4:
                raise ValueError("Reference binary is not ARMNT: " + module)
            cache[module] = pe.exports()
        exports = cache[module]
        if name not in exports:
            raise ValueError(f"Reference does not export {module}!{name}")
        forward = exports[name]
        if forward is not None:
            target, symbol = forward.rsplit(".", 1)
            candidates = [target.lower()] + [target.lower()+ext
                         for ext in (".dll", ".sys", ".exe")]
            target = next((p for p in candidates if p in files), None)
            if target is None:
                raise ValueError("Missing PE forwarder target: " + forward)
            resolve(target, symbol, trail+((module, name),))

    verified = {}
    for module, names in image.imports().items():
        for name in names:
            resolve(module, name)
        verified[module] = {"sha256": sha(files[module]), "exports_verified": names}
    return verified


def build(args):
    wdk, out = args.wdk.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    includes = [wdk/"Include/km", wdk/"Include/shared", wdk/"Include/km/crt"]
    required = [wdk/"Include/km/dispmprt.h", wdk/"Include/shared/d3dkmddi.h",
                wdk/"Include/shared/d3dkmdt.h", wdk/"Include/km/ntddk.h"]
    if not all(p.is_file() for p in required):
        raise ValueError("Install the genuine WDK 8.1 kernel AND graphics headers")
    # The protected-access component is linked together with its native ARM
    # thunk by the rendering integration build. The display-only driver never
    # invokes it; do not accidentally pull half of that component into this SYS.
    sources = [p for p in sorted((ROOT/"driver/src").glob("*.c")) if p.name != "j250_safe_access.c"] + sorted((ROOT.parent/"gpu/src").glob("*.c")) + sorted((ROOT.parent/"platform/smmu/src").glob("*.c"))
    headers = sorted((ROOT/"driver/include").rglob("*.h")) + sorted((ROOT.parent/"gpu/include").rglob("*.h")) + sorted((ROOT.parent/"platform/smmu/include").rglob("*.h")) + [ROOT.parent/"platform/adreno308_gpu_handoff.h"]
    raster = ROOT.parent/"render/raster"
    if args.raster_smoke:
        if not (raster/"src/j250_a3xx_raster.c").is_file():
            raise ValueError("The complete source package's render/raster component is required")
        sources += sorted((raster/"src").glob("*.c"))
        headers += sorted((raster/"include").rglob("*.h"))
    if not sources:
        raise ValueError("No driver C sources found")
    inf = ROOT/"driver/qcom_adreno308_display.inf"
    tracked = sources + headers + [inf, pathlib.Path(__file__), ROOT/"tools/pe_image.py"]
    hashes = {p: sha(p) for p in tracked}
    resource = pathlib.Path(subprocess.check_output([args.clang, "-print-resource-dir"], text=True).strip())
    with tempfile.TemporaryDirectory(prefix="wdk-private-", dir=out) as private:
        overlay = header_overlay(wdk, pathlib.Path(private))
        flags = ["--target=armv7-pc-windows-msvc", "-mfpu=none", "-std=c11", "-fms-extensions",
                 "-fms-compatibility", "-fms-compatibility-version=18", "-ffreestanding",
                 "-funwind-tables", "-fstack-protector-strong", "-fstack-usage", "-O2",
                 "-Wall", "-Wextra", "-Werror", "-Wno-multichar", "-Wno-pragma-pack",
                 "-D_ARM_", "-DNTDDI_VERSION=0x06030000", "-D_WIN32_WINNT=0x0603",
                 "-ivfsoverlay", str(overlay), "-I", str(ROOT/"driver/include"),
                 "-I", str(ROOT.parent/"gpu/include"),
                 "-I", str(ROOT.parent/"platform/smmu/include"),
                 "-I", str(ROOT.parent/"platform")]
        if args.wp81:
            flags.append("-DJ250_WP81=1")
        if args.raster_smoke:
            flags += ["-DJ250_ENABLE_RASTER_SMOKE=1", "-I", str(raster/"include")]
        for directory in [resource/"include", *includes]:
            flags += ["-isystem", str(directory)]
        objects = []
        for source in sources:
            obj = out/(source.stem+".obj")
            run([args.clang, *flags, "-c", source, "-o", obj])
            objects.append(obj)
            print("Compiled", source.relative_to(ROOT.parent), flush=True)
        analysis = {"performed": False}
        if args.analyze:
            analysis = {"performed": True, "tool": "Clang Static Analyzer",
                        "files": len(sources), "diagnostics": 0}
            for source in sources:
                plist = out/(source.stem+".plist")
                run([args.clang, *flags, "--analyze", "-Xanalyzer",
                     "-analyzer-output=plist", source, "-o", plist])
                analysis["diagnostics"] += len(plistlib.loads(plist.read_bytes()).get("diagnostics", []))
            if analysis["diagnostics"]:
                raise ValueError("Static analyzer diagnostics require review")
        libdir = wdk/"Lib/winv6.3/km/arm"
        libraries = [libdir/name for name in ["displib.lib", "ntoskrnl.lib", "hal.lib",
                     "libcntpr.lib", "bufferoverflowfastfailk.lib"]]
        binary = out/"qcom_adreno308_display.sys"
        run([args.lld, "/machine:arm", "/merge:.text_cbstring=.rdata", "/driver", "/subsystem:native,6.3", "/osversion:6.3",
             "/entry:GsDriverEntry", "/nodefaultlib", "/dynamicbase", "/nxcompat", "/opt:ref",
             "/opt:icf", "/incremental:no", "/release", "/Brepro", "/out:"+str(binary),
             "/map:"+str(out/"qcom_adreno308_display.map"), *objects, *libraries])
        image = PE(binary.read_bytes())
        if image.machine != 0x1C4 or image.os != (6,3) or image.subsystem_version != (6,3) or image.subsystem != 1:
            raise ValueError("Unexpected PE target")
        if image.directory(13) != (0,0):
            raise ValueError("Unexpected delay imports")
        load_config, config_size = image.directory(10)
        if not load_config or config_size < 64 or not image.read_rva(load_config+60, "<I")[0]:
            raise ValueError("Missing security cookie load configuration")
        imports = verify_imports(image, args.reference.resolve()) if args.reference else None
        changed = [str(p) for p in tracked if sha(p) != hashes[p]]
        if changed:
            raise ValueError("Sources changed during compilation: " + ", ".join(changed))
        shutil.copyfile(inf, out/inf.name)
        if args.raster_smoke:
            built_inf = (out/inf.name).read_text()
            built_inf, changed_version = re.subn(r"(?m)^(DriverVer=[^,\r\n]+),[^\r\n]+$",
                r"\g<1>,0.2.38.36", built_inf)
            built_inf, changed_catalog = re.subn(r"(?m)^CatalogFile=[^\r\n]+$",
                "CatalogFile=qcom_adreno308_display-RasterSmoke.cat", built_inf)
            if changed_version != 1 or changed_catalog != 1:
                raise ValueError("Unexpected baseline INF layout")
            built_inf = "; Experimental raster scratch test; still a display-only driver.\n" + built_inf
            (out/inf.name).write_text(built_inf)
        # Record semantic flags; the transient VFS pathname is not a build input.
        recorded_flags = ["<temporary-case-insensitive-vfs>" if f == str(overlay) else f for f in flags]
        report = {"driver": {"pe": image.describe(), "sha256": sha(binary),
                  "bytes": binary.stat().st_size, "signed": False, "hardware_tested": False,
                  "all_imports_resolved": imports is not None, "stack_protection": True},
                  "static_analysis": analysis, "reference_exports": imports,
                  "wdk_headers_modified": False,
                  "wdk_headers": {str(p.relative_to(wdk)):sha(p) for p in required},
                  "wdk_libraries": {p.name:sha(p) for p in libraries},
                  "inputs": {str(p.relative_to(ROOT)) if p.is_relative_to(ROOT) else "../"+str(p.relative_to(ROOT.parent)): hashes[p] for p in tracked},
                  "compiler": subprocess.check_output([args.clang,"--version"],text=True).splitlines()[0],
                  "flags": recorded_flags,
                  "experimental_raster_smoke": args.raster_smoke,
                  "registration_model": "WDDM display-only",
                  "direct3d_umd_included": False,
                  "full_rendering_stack_complete": False,
                  "output_inf_sha256": sha(out/inf.name)}
        (out/"BUILD-VERIFICATION.json").write_text(json.dumps(report,indent=2)+"\n")
    print("Built", binary)
    print("Unsigned experimental driver; physical-device validation has not been performed.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wdk", type=pathlib.Path, required=True)
    parser.add_argument("--reference", type=pathlib.Path,
                        help="Actual RT 8.1 ARM binary directory; enables strict import checks")
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--lld", default="lld-link")
    parser.add_argument("--analyze", action="store_true")
    parser.add_argument("--wp81", action="store_true", help="Native J250F WP8.1 panel and Adreno full presents")
    parser.add_argument("--raster-smoke", action="store_true",
                        help="Opt-in scratch rasterization test; NOT a full WDDM/D3D driver")
    parser.add_argument("--out", type=pathlib.Path)
    args = parser.parse_args()
    if args.out is None:
        args.out = ROOT/("build/arm-raster-smoke" if args.raster_smoke else "build/arm")
    build(args)


if __name__ == "__main__":
    main()
