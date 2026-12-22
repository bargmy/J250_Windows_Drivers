#!/usr/bin/env python3
"""Build the real ARM32 D3D9 UMD DLL against unmodified WDK 8.1 headers."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def tool(value):
    found = shutil.which(os.path.expanduser(str(value)))
    if found is None:
        raise FileNotFoundError(str(value))
    # Preserve lld-link argv[0]; resolving its symlink chooses the wrong driver.
    return Path(found).absolute()


def overlay(wdk, directory):
    def tree(path):
        result, seen = [], set()
        for item in sorted(path.iterdir()):
            if item.name.lower() in seen:
                continue
            seen.add(item.name.lower())
            if item.is_dir():
                result.append({'type': 'directory', 'name': item.name, 'contents': tree(item)})
            elif item.is_file():
                result.append({'type': 'file', 'name': item.name, 'external-contents': str(item.resolve())})
        return result
    path = directory / 'wdk-vfs.json'
    inc = wdk / 'Include'
    path.write_text(json.dumps({'version': 0, 'case-sensitive': False, 'use-external-names': False,
        'roots': [{'type': 'directory', 'name': str(inc), 'contents': tree(inc)}]}))
    return path


def flags(clang, wdk, vfs):
    builtin = Path(subprocess.check_output([str(clang), '-print-resource-dir'], text=True).strip()) / 'include'
    result = ['--target=armv7-pc-windows-msvc', '-mfpu=none', '-std=c11', '-ffreestanding', '-fno-builtin',
              '-fms-extensions', '-fms-compatibility', '-fms-compatibility-version=18',
              '-D_ARM_', '-DNTDDI_VERSION=0x06030000', '-D_WIN32_WINNT=0x0603',
              '-O2', '-Wall', '-Wextra', '-Werror', '-Wno-pragma-pack', '-fstack-usage',
              '-ivfsoverlay', str(vfs), '-I', str(ROOT / 'include'),
              '-I', str(ROOT.parent / 'render-kmd/include')]
    for inc in [builtin, wdk/'Include/um', wdk/'Include/shared', Path('C:/Program Files (x86)/Windows Kits/8.1/Include/um'),Path('C:/Program Files (x86)/Windows Kits/8.1/Include/shared'),wdk/'Include/km/crt']:
        result += ['-isystem', str(inc)]
    return result


def library(wdk, name):
    matches = [p for p in (wdk/'Lib/winv6.3/um/arm' if (wdk/'Lib/winv6.3/um/arm').exists() else Path('C:/Program Files (x86)/Windows Kits/8.1/Lib/winv6.3/um/arm')).iterdir() if p.name.lower() == name.lower()]
    if len(matches) != 1:
        raise FileNotFoundError(name)
    return matches[0]


def build(args, tests=False, shader_model=False):
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    sources = [ROOT/'src/j250_umd.c', ROOT/'src/j250_memory.c']
    compiler = getattr(args, 'compiler_lib', None)
    shader_enabled = bool(compiler or shader_model)
    if compiler:
        compiler = compiler.resolve(strict=True)
    if shader_enabled:
        sources += [ROOT/'src/j250_shader.c', ROOT.parent/'d3d/src/j250_d3d9_shader.c']
    if tests:
        sources.append(ROOT/'tests'/('test_umd_shader_arm.c' if shader_model else
                                     'test_umd_shader_real_arm.c' if compiler else 'test_umd_arm.c'))
    exports = ['OpenAdapter']
    if tests:
        exports += ['J250UmdTestLifecycle', 'J250UmdTestResources', 'J250UmdTestCopies',
                    'J250UmdTestFailures', 'J250UmdTestAssertions']
        if shader_model:
            exports += ['J250UmdTestShaderObjects', 'J250UmdTestShaderConstants', 'J250UmdTestShaderFailures']
        elif compiler:
            exports += ['J250UmdTestShaderCompile']
    name = 'j250umd-test' if tests else 'j250umd9'
    if shader_enabled:
        name += '-shaders'
    dll, symbols = out/(name+'.dll'), out/(name+'.map')
    reports, objects = [], []
    with tempfile.TemporaryDirectory(prefix='wdk-', dir=out) as temp:
        opts = flags(args.clang, args.wdk, overlay(args.wdk, Path(temp)))
        if shader_enabled:
            opts += ['-DJ250_ENABLE_SHADER_COMPILER=1', '-I', str(ROOT.parent/'d3d/include'),
                     '-I', str(ROOT.parent/'compiler-win/src')]
        if shader_enabled and tests:
            opts += ['-DJ250_UMD_SHADER_TESTS=1']
        if shader_model:
            if not tests or compiler:
                raise ValueError('A compiler boundary model is permitted only for explicit shader tests without a compiler import library.')
        for source in sources:
            obj = out/(source.stem+'.obj')
            subprocess.run([str(args.clang), *opts, '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
            report = {'source': os.path.relpath(source, ROOT),
                      'sha256': hashlib.sha256(source.read_bytes()).hexdigest(),
                      'object_sha256': hashlib.sha256(obj.read_bytes()).hexdigest()}
            if not tests:
                plist = out/(source.stem+'.plist')
                subprocess.run([str(args.clang), *opts, '--analyze', '-Xanalyzer', '-analyzer-output=plist',
                                str(source), '-o', str(plist)], check=True)
                findings = len(plistlib.loads(plist.read_bytes()).get('diagnostics', []))
                report['static_analyzer_findings'] = findings
                if findings:
                    raise RuntimeError(f'{source.name}: {findings} static analyzer findings')
            reports.append(report)
        subprocess.run([str(args.lld), '/machine:arm', '/dll', '/noentry', '/nodefaultlib',
                        '/subsystem:windows,6.3', '/osversion:6.3', '/dynamicbase', '/nxcompat', '/Brepro',
                        '/out:'+str(dll), '/map:'+str(symbols), *['/export:'+n for n in exports],
                        *(['/base:0x18000000'] if compiler else []),
                        *map(str, objects), str(getattr(args, 'wp81_lib', None) or library(args.wdk, 'kernel32.lib')),
                        *([str(compiler)] if compiler else [])], check=True)
    report = {'target': 'Windows Phone 8.1 / ARMNT' if getattr(args, 'wp81_lib', None) else 'Windows RT 8.1 / ARMNT', 'real_WDK_headers_unmodified': True,
              'dll': dll.name, 'dll_sha256': hashlib.sha256(dll.read_bytes()).hexdigest(),
              'exports': exports, 'sources': reports, 'full_D3D_capabilities_advertised': False,
              'optional_shader_compiler': bool(compiler), 'explicit_test_compiler_model': shader_model,
              'compiler_import_library_sha256': hashlib.sha256(compiler.read_bytes()).hexdigest() if compiler else None,
              'windows_runtime_or_hardware_executed': False}
    (out/(name+'-build.json')).write_text(json.dumps(report, indent=2)+'\n')
    return dll, symbols, report


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk', type=Path, required=True)
    p.add_argument('--wp81-lib', type=Path, help='Phone KernelBase ARM import library')
    p.add_argument('--clang', required=True)
    p.add_argument('--lld', required=True)
    p.add_argument('--out', type=Path, default=ROOT/'verification/build')
    p.add_argument('--compiler-lib', type=Path,
                   help='Optional actual j250compiler.dll import library; enables shader DDIs without advertising Draw caps.')
    p.add_argument('--test-dll', action='store_true',
                   help='Build the noninstallable callback-test DLL; with --compiler-lib it exercises the real compiler import.')
    return p


def arguments(p):
    args = p.parse_args()
    args.wdk = args.wdk.resolve()
    args.clang, args.lld = tool(args.clang), tool(args.lld)
    return args


if __name__ == '__main__':
    args = arguments(parser())
    print(json.dumps(build(args, tests=args.test_dll)[2], indent=2))
