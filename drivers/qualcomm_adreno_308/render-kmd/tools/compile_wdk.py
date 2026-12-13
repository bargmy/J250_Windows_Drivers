#!/usr/bin/env python3
"""Compile the standalone KMD object bridge using unmodified WDK 8.1 headers."""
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


def executable_path(value):
    """Accept PATH names or executable paths without resolving driver symlinks."""
    found = shutil.which(os.path.expanduser(str(value)))
    if found is None:
        raise FileNotFoundError('Build tool is not executable or is not on PATH: '+str(value))
    # lld chooses its frontend from argv[0]; lld-link must not become lld.
    return Path(found).absolute()


def overlay(wdk, out):
    def tree(directory):
        result, seen = [], set()
        for path in sorted(directory.iterdir()):
            if path.name.lower() in seen:
                continue
            seen.add(path.name.lower())
            if path.is_dir():
                result.append({'type':'directory', 'name':path.name, 'contents':tree(path)})
            elif path.is_file():
                result.append({'type':'file', 'name':path.name, 'external-contents':str(path.resolve())})
        return result
    path = out / 'wdk-vfs.json'
    inc = wdk / 'Include'
    path.write_text(json.dumps({'version':0,'case-sensitive':False,'use-external-names':False,
        'roots':[{'type':'directory','name':str(inc),'contents':tree(inc)}]}))
    return path


def flags(clang, wdk, vfs):
    resource = Path(subprocess.check_output([str(clang), '-print-resource-dir'], text=True).strip())
    args = ['--target=armv7-pc-windows-msvc','-mfpu=none','-std=c11','-ffreestanding',
            '-fms-extensions','-fms-compatibility','-fms-compatibility-version=18',
            '-D_ARM_','-DNTDDI_VERSION=0x06030000','-D_WIN32_WINNT=0x0603',
            '-O2','-Wall','-Wextra','-Werror','-Wno-multichar','-Wno-pragma-pack',
            '-fstack-usage','-ivfsoverlay',str(vfs)]
    for p in [ROOT/'include', ROOT/'windows', ROOT.parent/'vm/include']:
        args += ['-I', str(p)]
    for p in [resource/'include', wdk/'Include/km', wdk/'Include/shared', wdk/'Include/km/crt']:
        args += ['-isystem', str(p)]
    return args


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk',type=Path,required=True)
    p.add_argument('--clang',required=True)
    p.add_argument('--out',type=Path,default=ROOT/'verification/wdk')
    args = p.parse_args()
    wdk, clang, out = args.wdk.resolve(), executable_path(args.clang), args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    sources = [ROOT/'src/j250_render_core.c', ROOT/'windows/j250_kmd_objects.c']
    reports = []
    with tempfile.TemporaryDirectory(prefix='wdk-vfs-',dir=out) as temporary:
        opts = flags(clang,wdk,overlay(wdk,Path(temporary)))
        for source in sources:
            obj = out/(source.stem+'.obj')
            subprocess.run([str(clang),*opts,'-c',str(source),'-o',str(obj)],check=True)
            plist = out/(source.stem+'.plist')
            subprocess.run([str(clang),*opts,'--analyze','-Xanalyzer','-analyzer-output=plist',
                            str(source),'-o',str(plist)],check=True)
            diagnostics = len(plistlib.loads(plist.read_bytes()).get('diagnostics',[]))
            if diagnostics:
                raise RuntimeError(f'{source.name}: {diagnostics} analyzer findings')
            reports.append({'source':str(source.relative_to(ROOT)),
                'sha256':hashlib.sha256(source.read_bytes()).hexdigest(),
                'object_sha256':hashlib.sha256(obj.read_bytes()).hexdigest(),
                'static_analyzer_findings':diagnostics})
    report = {'target':'ARMNT / Windows RT 8.1', 'wdk_headers_modified':False,
              'compiled':reports, 'complete_driver_linked':False,
              'windows_or_hardware_executed':False}
    (out/'wdk-compile.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps(report,indent=2))


if __name__ == '__main__':
    main()
