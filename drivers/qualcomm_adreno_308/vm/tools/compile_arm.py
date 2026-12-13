#!/usr/bin/env python3
"""Compile/analyze the GPU VM units for ARMNT using genuine WDK 8.1 headers.

SPDX-License-Identifier: BSD-2-Clause
This produces standalone objects, not a linked or installed Windows driver.
"""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]


def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--wdk', type=Path, required=True)
    parser.add_argument('--clang', required=True)
    parser.add_argument('--out', type=Path, default=ROOT/'build/arm')
    args = parser.parse_args()
    wdk, out = args.wdk.resolve(), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    resource = Path(subprocess.check_output(
        [args.clang, '-print-resource-dir'], text=True).strip())
    flags = ['--target=armv7-pc-windows-msvc', '-mfpu=none', '-std=c11',
             '-fms-extensions', '-fms-compatibility',
             '-fms-compatibility-version=18', '-ffreestanding',
             '-D_ARM_', '-D_WIN32_WINNT=0x0603', '-DNTDDI_VERSION=0x06030000',
             '-O2', '-Wall', '-Wextra', '-Werror', '-fstack-usage',
             '-I', str(ROOT/'include')]
    for include in [resource/'include', wdk/'Include/km',
                    wdk/'Include/shared', wdk/'Include/km/crt']:
        if not include.is_dir():
            raise ValueError('Missing installed toolchain header directory: '+str(include))
        flags += ['-isystem', str(include)]
    inputs = sorted((ROOT/'src').glob('*.c')) + sorted((ROOT/'include').glob('*.h'))
    inputs.append(Path(__file__).resolve())
    before = {str(p.relative_to(ROOT)): sha(p) for p in inputs}
    units = []
    for source in sorted((ROOT/'src').glob('*.c')):
        obj, plist = out/(source.stem+'.obj'), out/(source.stem+'.plist')
        subprocess.run([args.clang, *flags, '-c', str(source), '-o', str(obj)], check=True)
        if struct.unpack_from('<H', obj.read_bytes())[0] != 0x1c4:
            raise ValueError('Unexpected COFF machine: '+obj.name)
        subprocess.run([args.clang, *flags, '--analyze', '-Xanalyzer',
                        '-analyzer-output=plist', str(source), '-o', str(plist)], check=True)
        findings = len(plistlib.loads(plist.read_bytes()).get('diagnostics', []))
        if findings:
            raise ValueError(f'{source.name}: {findings} analyzer findings need review')
        units.append({'source': str(source.relative_to(ROOT)),
                      'source_sha256': sha(source), 'object_sha256': sha(obj),
                      'machine': 'ARMNT', 'floating_point': 'disabled',
                      'static_analyzer_findings': findings})
    if before != {str(p.relative_to(ROOT)): sha(p) for p in inputs}:
        raise ValueError('Source changed during compilation')
    report = {'compiled': True, 'hardware_tested': False, 'linked_into_driver': False,
              'windows_runtime_executed': False, 'units': units,
              'inputs_sha256': before,
              'compiler': subprocess.check_output([args.clang, '--version'], text=True).splitlines()[0]}
    (out/'verification.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps(report, indent=2))


if __name__ == '__main__':
    main()
