#!/usr/bin/env python3
"""Build the ARM32 Native Wi-Fi driver against a separately installed WDK 8.1.

No WDK files or reference binaries are copied into the distribution. LLVM's
VFS gives case-sensitive hosts Windows header lookup semantics. A scratch-only
two-stage macro expansion fixes the old MSVC token-pasting extension in ndis.h;
no declarations, layouts, calling conventions or import libraries are invented.
"""
import argparse
import hashlib
import json
import pathlib
import shutil
import subprocess
import tempfile
import plistlib
from pe_audit import PE

ROOT = pathlib.Path(__file__).resolve().parents[1]
CORE = ROOT / "windows/drivers/qualcomm_wcnss"
FRONTEND = ROOT / "windows/ndis"
CORE_NAMES = "ctrl smd session hal cfg dxe link bss rx tx scan bss_cache dma_engine station prima security radio".split()


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def run(argv):
    subprocess.run([str(x) for x in argv], check=True)


def header_overlay(wdk, out):
    """Use originals through a VFS; change one preprocessor macro only."""
    source = wdk / "Include/km/ndis.h"
    old = b"#define NDIS_API_VERSION_AVAILABLE(major,minor) ((((0x ## major) << 8) + (0x ## minor)) >= NDIS_MIN_API)"
    replacement = (b"#define JW_NDIS_HEX_(value) 0x ## value\n"
                   b"#define JW_NDIS_HEX(value) JW_NDIS_HEX_(value)\n"
                   b"#define NDIS_API_VERSION_AVAILABLE(major,minor) (((JW_NDIS_HEX(major) << 8) + JW_NDIS_HEX(minor)) >= NDIS_MIN_API)")
    original = source.read_bytes()
    if original.count(old) != 1:
        raise ValueError("Expected the genuine WDK 8.1 NDIS macro exactly once")
    fixed = out / "ndis-clang.h"
    fixed.write_bytes(original.replace(old, replacement))

    def tree(directory):
        entries = []
        seen = set()
        for path in sorted(directory.iterdir()):
            if path.name.lower() in seen:
                continue
            seen.add(path.name.lower())
            if path.is_dir():
                entries.append({"type": "directory", "name": path.name, "contents": tree(path)})
            elif path.is_file():
                external = fixed if path.resolve() == source.resolve() else path.resolve()
                entries.append({"type": "file", "name": path.name, "external-contents": str(external)})
        return entries

    include = wdk / "Include"
    overlay = out / "wdk-vfs.json"
    overlay.write_text(json.dumps({"version": 0, "case-sensitive": False,
        "use-external-names": False,
        "roots": [{"type": "directory", "name": str(include), "contents": tree(include)}]}, indent=2) + "\n")
    return overlay, {"original_sha256": sha(source), "macro_overlay_sha256": sha(fixed),
                     "changes": "Two-stage NDIS_API_VERSION_AVAILABLE macro expansion only"}


def verify_imports(image, reference):
    files = {p.name.lower(): p for p in reference.rglob("*") if p.is_file()}
    verified = {}
    cache = {}

    def resolve(module, name, trail=()):
        if (module, name) in trail:
            raise ValueError("Circular import forwarder")
        if module not in files:
            raise ValueError("Missing actual RT 8.1 reference binary: " + module)
        if module not in cache:
            pe = PE(files[module].read_bytes())
            if pe.machine != 0x1C4:
                raise ValueError("Reference is not ARMNT: " + module)
            cache[module] = pe.exports()
        exports = cache[module]
        if name not in exports:
            raise ValueError(f"RT 8.1 target does not export {module}!{name}")
        forward = exports[name]
        if forward is not None:
            target, symbol = forward.rsplit(".", 1)
            candidates = [target.lower(), target.lower()+".dll", target.lower()+".sys", target.lower()+".exe"]
            target = next((p for p in candidates if p in files), None)
            if target is None:
                raise ValueError("Missing forwarder target: " + forward)
            resolve(target, symbol, trail+((module, name),))

    for module, names in image.imports().items():
        for name in names:
            resolve(module, name)
        verified[module] = {"sha256": sha(files[module]), "exports_verified": names}
    return verified


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--wdk", type=pathlib.Path, required=True, help="Windows Kits/8.1 root")
    parser.add_argument("--reference", type=pathlib.Path, required=True, help="Actual RT 8.1 ARM binary directory")
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--lld", default="lld-link")
    parser.add_argument("--analyze", action="store_true", help="Run Clang Static Analyzer on the native frontend")
    parser.add_argument("--out", type=pathlib.Path, default=ROOT / "build/native")
    args = parser.parse_args()
    wdk, out = args.wdk.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="wdk-private-", dir=out) as private:
        build(args, wdk, out, pathlib.Path(private))


def build(args, wdk, out, private):
    overlay, patch = header_overlay(wdk, private)
    resource = pathlib.Path(subprocess.check_output([args.clang, "-print-resource-dir"], text=True).strip())
    flags = ["--target=armv7-pc-windows-msvc", "-std=c11", "-fms-extensions",
             "-fms-compatibility", "-fms-compatibility-version=18", "-ffreestanding",
             "-funwind-tables", "-fstack-protector-strong", "-fstack-usage", "-O2", "-Wall", "-Wextra", "-Werror",
             "-Wno-multichar", "-Wno-pragma-pack", "-D_ARM_", "-DNDIS_MINIPORT_DRIVER=1",
             "-DNDIS640_MINIPORT=1", "-DNTDDI_VERSION=0x06030000", "-D_WIN32_WINNT=0x0603",
             "-ivfsoverlay", str(overlay)]
    for directory in [resource / "include", wdk / "Include/km", wdk / "Include/shared", wdk / "Include/km/crt"]:
        flags += ["-isystem", str(directory)]
    sources = [FRONTEND / (name+".c") for name in ["miniport", "native_wifi", "oids", "connection"]]
    sources += [CORE / ("wcnss_"+name+".c") for name in CORE_NAMES]
    local_headers = [p for directory in [CORE, FRONTEND, ROOT / "include"]
                     if directory.is_dir() for p in sorted(directory.rglob("*.h"))]
    tracked = sources + local_headers + [FRONTEND / "J250fWifi.inf", pathlib.Path(__file__)]
    input_hashes = {p: sha(p) for p in tracked}
    objects = []
    for source in sources:
        obj = out / (source.stem+".obj")
        extra = ["-Os"] if source.stem in ("miniport", "oids", "wcnss_radio") else []
        run([args.clang, *flags, *extra, "-c", source, "-o", obj])
        objects.append(obj)
        print("Compiled", source.relative_to(ROOT), flush=True)
    analysis = {"performed": False}
    if args.analyze:
        analysis = {"performed": True, "tool": "Clang Static Analyzer", "files": 4, "diagnostics": 0}
        for source in sources[:4]:
            plist = out / (source.stem+".plist")
            run([args.clang, *flags, "--analyze", "-Xanalyzer", "-analyzer-output=plist", source, "-o", plist])
            diagnostics = plistlib.loads(plist.read_bytes()).get("diagnostics", [])
            analysis["diagnostics"] += len(diagnostics)
        if analysis["diagnostics"]:
            raise ValueError("Clang Static Analyzer reported frontend diagnostics")
    library_dir = wdk / "Lib/winv6.3/km/arm"
    libraries = [library_dir / name for name in ["ndis.lib", "ntoskrnl.lib", "hal.lib", "libcntpr.lib", "bufferoverflowfastfailk.lib"]]
    image_path = out / "J250fWifi.sys"
    run([args.lld, "/machine:arm", "/driver", "/subsystem:native,6.3", "/osversion:6.3",
         "/entry:GsDriverEntry", "/nodefaultlib", "/dynamicbase", "/nxcompat", "/opt:ref", "/opt:icf",
         "/incremental:no", "/release", "/Brepro", "/out:"+str(image_path), "/map:"+str(out / "J250fWifi.map"),
         *objects, *libraries])
    image = PE(image_path.read_bytes())
    if image.machine != 0x1C4 or image.os != (6,3) or image.subsystem_version != (6,3) or image.subsystem != 1:
        raise ValueError("Unexpected PE target")
    imports = verify_imports(image, args.reference.resolve())
    if image.directory(13) != (0,0):
        raise ValueError("Delay-loaded imports are not permitted")
    load_config, config_bytes = image.directory(10)
    if not load_config or config_bytes < 64 or not image.read_rva(load_config+60, "<I")[0]:
        raise ValueError("Missing /GS load configuration/security cookie")
    shutil.copyfile(FRONTEND / "J250fWifi.inf", out / "J250fWifi.inf")
    headers = [wdk / "Include/km" / n for n in ["ndis.h", "ntifs.h", "wdm.h", "acpiioct.h"]]
    headers += [wdk / "Include/shared" / n for n in ["windot11.h", "ntddndis.h"]]
    changed = [str(p) for p in tracked if sha(p) != input_hashes[p]]
    if changed:
        raise ValueError("Build inputs changed during compilation: " + ", ".join(changed))
    report = {"driver": {"pe": image.describe(), "sha256": sha(image_path),
                            "all_imports_resolved": True, "stack_protection": True,
                            "signed": False, "hardware_tested": False},
              "static_analysis": analysis,
              "reference_exports": imports, "wdk_header_adaptation": patch,
              "wdk_headers": {str(p.relative_to(wdk)): sha(p) for p in headers},
              "wdk_libraries": {p.name: sha(p) for p in libraries},
              "sources": {str(p.relative_to(ROOT)): sha(p) for p in sources},
              "local_headers": {str(p.relative_to(ROOT)): sha(p) for p in local_headers},
              "package_inf_sha256": sha(FRONTEND / "J250fWifi.inf"),
              "build_script_sha256": sha(pathlib.Path(__file__)),
              "compiler": subprocess.check_output([args.clang, "--version"], text=True).splitlines()[0],
              "compiler_flags": flags}
    (out / "NATIVE-BUILD-VERIFICATION.json").write_text(json.dumps(report, indent=2)+"\n")
    print(f"PASS: {image_path}; every import resolves against supplied RT 8.1 ARM binaries.")
    print("The output is unsigned and has not been tested on physical hardware.")


if __name__ == "__main__":
    main()
