#!/usr/bin/env python3
"""Build the ARM32 UMD against an installed, unmodified Windows SDK/WDK 8.1.

This compiles the Windows DDI integration, not just the portable helpers.  A
successful build does not claim feature-level conformance or GPU execution.
The same entry point works on Windows and case-sensitive cross-build hosts.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT.parent


def executable(value):
    found = shutil.which(os.path.expanduser(str(value)))
    if found is None:
        raise FileNotFoundError('Build tool not found: ' + str(value))
    # Keep lld-link's argv[0]; resolving its symlink selects the wrong frontend.
    return Path(found).absolute()


def kit_file(kit, relative):
    """Resolve Windows spelling without modifying Microsoft headers/libraries."""
    current = Path(kit)
    for component in Path(relative).parts:
        matches = [p for p in current.iterdir() if p.name.lower() == component.lower()]
        if len(matches) != 1:
            raise FileNotFoundError(f'Expected one {relative} in {kit}; found {len(matches)} for {component}')
        current = matches[0]
    return current


def overlay(wdk, sdk, out):
    def tree(directory):
        entries = {}
        for child in sorted(directory.iterdir()):
            key = child.name.lower()
            if key in entries:
                raise ValueError('Case-colliding kit entries: ' + str(child))
            if child.is_dir():
                entries[key] = {'type': 'directory', 'name': child.name, 'contents': tree(child)}
            elif child.is_file():
                entries[key] = {'type': 'file', 'name': child.name,
                                'external-contents': str(child.resolve())}
        return list(entries.values())

    roots = []
    for kit in dict.fromkeys([Path(wdk).resolve(), Path(sdk).resolve()]):
        inc = kit_file(kit, 'Include')
        roots.append({'type': 'directory', 'name': str(inc), 'contents': tree(inc)})
    result = Path(out) / 'kits-vfs.json'
    result.write_text(json.dumps({'version': 0, 'case-sensitive': False,
                                 'use-external-names': False, 'roots': roots}))
    return result


def flags(clang, wdk, sdk, vfs):
    builtins = Path(subprocess.check_output([str(clang), '-print-resource-dir'], text=True).strip())
    result = ['--target=armv7-pc-windows-msvc', '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror',
              '-Wno-pragma-pack', '-Wno-multichar', '-ffreestanding', '-fno-builtin',
              '-fno-stack-protector', '-fms-extensions', '-fms-compatibility',
              '-fms-compatibility-version=18', '-D_ARM_', '-DWIN32',
              '-D_WIN32_WINNT=0x0603', '-DNTDDI_VERSION=0x06030000',
              '-ivfsoverlay', str(vfs), '-I', str(PROJECT / 'render-kmd/include'),
              '-I', str(PROJECT / 'd3d/include')]
    include = [builtins / 'include', kit_file(wdk, 'Include/um'),
               kit_file(wdk, 'Include/shared'), kit_file(sdk, 'Include/um'),
               kit_file(sdk, 'Include/shared'), kit_file(wdk, 'Include/km'),
               kit_file(wdk, 'Include/km/crt')]
    for directory in dict.fromkeys(include):
        result += ['-isystem', str(directory)]
    return result


def validate_kits(wdk, sdk):
    for kit, relative in [(wdk, 'Include/um/d3d10umddi.h'),
                          (wdk, 'Include/um/d3dumddi.h'),
                          (sdk, 'Include/um/windows.h'),
                          (sdk, 'Include/um/d3d11.h')]:
        kit_file(kit, relative)


def build(args):
    validate_kits(args.wdk, args.sdk)
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    products = []
    with tempfile.TemporaryDirectory(prefix='kit-vfs-', dir=out) as tmp:
        opts = flags(args.clang, args.wdk, args.sdk, overlay(args.wdk, args.sdk, tmp))

        def compile_source(source, name=None, defines=(), fixture=False):
            target = out / ((name or source.stem) + '.obj')
            subprocess.run([str(args.clang), *opts,
                            *(['-Wno-unused-parameter'] if fixture else []), *defines,
                            '-c', str(source), '-o', str(target)], check=True)
            return target

        def link(name, objects, libraries=(), options=()):
            target = out / name
            subprocess.run([str(args.lld), '/machine:arm', '/nodefaultlib',
                            '/subsystem:windows,6.3', '/osversion:6.3', '/dynamicbase',
                            '/nxcompat', '/Brepro', '/out:' + str(target), *options,
                            *map(str, objects), *map(str, libraries)], check=True)
            products.append({'file': target.name, 'size_bytes': target.stat().st_size,
                             'sha256': hashlib.sha256(target.read_bytes()).hexdigest()})
            return target

        memory = compile_source(PROJECT / 'umd/src/j250_memory.c')
        kernel32 = args.wp81_lib or kit_file(args.sdk, 'Lib/winv6.3/um/arm/kernel32.lib')
        if not args.vsync_only:
            # Freestanding ARM: emit VSQRT directly without a CRT errno path.
            umd_defines = ['-fno-math-errno']
            if args.rt_trial:
                umd_defines.append('-DJ250_RT_TRIAL=1')
                if args.batch_compositor:
                    umd_defines.append('-DJ250_RT_BATCH_COMPOSITOR=1')
                    if args.batch_fixed:
                        umd_defines.append('-DJ250_RT_BATCH_FIXED=1')
            if args.wp81_lib:
                umd_defines.extend(['-DJ250_WP81=1', '-Os'])
                if args.force_composition:
                    umd_defines.append('-DJ250_FORCE_COMPOSITION=1')
            if args.wp81_trace:
                umd_defines.append('-DJ250_WP81_TRACE=1')
                if args.trace_alloc:
                    umd_defines.append('-DJ250_TRACE_ALLOC=1')
                if args.trace_frame:
                    umd_defines.append('-DJ250_TRACE_FRAME=1')
                if args.wp81_probe:
                    umd_defines.append('-DJ250_WP81_PROBE=1')
            if args.shell_trial_93:
                umd_defines.append('-DJ250_SHELL_TRIAL_93=1')
            elif args.shell_trial_91:
                umd_defines.append('-DJ250_SHELL_TRIAL_91=1')
            driver = compile_source(ROOT / 'umd11.c', defines=umd_defines)
            link('umd11_rt119.dll' if args.rt_trial else 'umd11.dll', [memory, driver], [kernel32],
                 options=['/dll', '/noentry', '/export:OpenAdapter10_2', '/export:OpenAdapter10',
                          '/implib:' + str(out / 'umd11.lib')])

        if args.vsync_only:
            vsync = compile_source(ROOT / 'vsync.c', fixture=True)
            link('vsync.exe', [memory, vsync], [kernel32], ['/entry:mainCRTStartup'])

        if args.fixtures:
            if args.wp81_lib:
                probe = compile_source(PROJECT/'wp81/probe.c')
                link('probe.exe', [memory, probe],
                     [kernel32, kit_file(args.sdk, 'Lib/winv6.3/um/arm/d3d11.lib')],
                     ['/entry:mainCRTStartup'])
            phone = compile_source(ROOT / 'phone.c', fixture=True,
                                   defines=(['-DJ250_PHONE13=1'] if args.wp81_lib and not args.wp81_probe else [])+
                                           (['-DJ250_FORCE_COMPOSITION=1'] if args.force_composition else [])+
                                           (['-DJ250_WP81_TRACE=1'] if args.wp81_trace else []))
            link('test11.exe', [memory, phone], [out / 'umd11.lib', kernel32],
                 ['/entry:mainCRTStartup', '/subsystem:console,6.3'])

        if args.scratch_fixture:
            user32 = kit_file(args.sdk, 'Lib/winv6.3/um/arm/user32.lib')
            d3d11 = kit_file(args.sdk, 'Lib/winv6.3/um/arm/d3d11.lib')
            scratch = compile_source(ROOT / 'umd11.c', 'scratch', ['-DJ250_TEST_SCRATCH_DRAW=1'])
            link('scratch.dll', [memory, scratch], [kernel32],
                 options=['/dll', '/noentry', '/export:OpenAdapter10_2', '/export:OpenAdapter10',
                          '/implib:' + str(out / 'scratch.lib')])
            headless = compile_source(ROOT / 'headless.c', 'headless', fixture=True)
            link('headless.exe', [memory, headless], [out / 'scratch.lib', kernel32], ['/entry:mainCRTStartup'])
            draw = compile_source(ROOT / 'draw.c', fixture=True)
            present = compile_source(ROOT / 'present.c', fixture=True)
            link('draw11.exe', [memory, draw, present],
                 [out / 'scratch.lib', kernel32, user32, d3d11], ['/entry:mainCRTStartup'])

    source_files = [ROOT / 'umd11.c', ROOT / 'private.h', ROOT / 'texture_programs.h', ROOT / 'sm4_texture.h',
                    PROJECT / 'umd/src/j250_memory.c',
                    PROJECT / 'render-kmd/include/j250_render_wire.h',
                    PROJECT / 'project/windows/driver/include/j250_draw.h',
                    *sorted(ROOT.glob('j250_*.h')), *sorted(ROOT.glob('j250_*.inc'))]
    if args.fixtures:
        source_files += [ROOT / 'phone.c', ROOT / 'test.c']
    if args.scratch_fixture:
        source_files += [ROOT / 'headless.c', ROOT / 'draw.c', ROOT / 'draw_fixture.inc', ROOT / 'present.c', ROOT / 'programs.h']
    if args.vsync_only:
        source_files += [ROOT / 'vsync.c']
    report = {'status': 'PASS', 'target': 'ARMNT / Windows Phone 8.1' if args.wp81_lib else 'ARMNT / Windows RT 8.1',
              'compiler': subprocess.check_output([str(args.clang), '--version'], text=True).splitlines()[0],
              'sdk_wdk_header_bytes_modified': False, 'products': products,
              'source_sha256': {str(p.relative_to(PROJECT)): hashlib.sha256(p.read_bytes()).hexdigest()
                                for p in source_files},
              'windows_runtime_or_gpu_executed': False,
              'shell_trial_91':args.shell_trial_91,'shell_trial_93':args.shell_trial_93,'feature_level_conformance_verified': False}
    (out / 'umd11-build.json').write_text(json.dumps(report, indent=2) + '\n')
    return report


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk', type=Path, required=True, help='WDK 8.1 root containing Include and Lib')
    p.add_argument('--sdk', type=Path, help='SDK 8.1 root; defaults to --wdk for a combined kit')
    p.add_argument('--wp81-lib', type=Path, help='Phone KernelBase ARM import library')
    p.add_argument('--clang', default='clang')
    p.add_argument('--lld', default='lld-link')
    p.add_argument('--out', type=Path, default=ROOT / 'build')
    p.add_argument('--shell-trial-91', action='store_true', help='Experimental 9_1 shell trial only, incomplete support')
    p.add_argument('--shell-trial-93', action='store_true', help='Experimental 9_3 shell trial')
    p.add_argument('--wp81-trace',action='store_true')
    p.add_argument('--rt-trial',action='store_true',help='Experimental Windows RT composition and diagnostics')
    p.add_argument('--batch-compositor',action='store_true',help='Use native IR3 batches through shared-resource publication')
    p.add_argument('--batch-fixed',action='store_true')
    p.add_argument('--trace-alloc',action='store_true')
    p.add_argument('--trace-frame',action='store_true')
    p.add_argument('--force-composition',action='store_true',help='Decline DirectFlip promotion on WP8.1')
    p.add_argument('--wp81-probe',action='store_true')
    p.add_argument('--fixtures', action='store_true', help='Also build the standalone callback test executable')
    p.add_argument('--scratch-fixture', action='store_true',
                   help='Also build the historical private-escape scratch draw fixture; not a runtime test')
    p.add_argument('--vsync-only', action='store_true', help='Build only the standalone vsync diagnostic')
    args = p.parse_args()
    if args.vsync_only and (args.fixtures or args.scratch_fixture):
        p.error('--vsync-only cannot be combined with --fixtures or --scratch-fixture')
    args.wdk = args.wdk.resolve()
    args.sdk = (args.sdk or args.wdk).resolve()
    args.clang = executable(args.clang)
    args.lld = executable(args.lld)
    print(json.dumps(build(args), indent=2))


if __name__ == '__main__':
    main()
