"""Build and validate the J250F ARMNT port using the target ROM's exports."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import sys
import pefile

root = Path(__file__).resolve().parents[1]
out = root/'build/wp81'


def run(*cmd):
    log = out/(Path(cmd[0]).stem + '.log')
    with log.open('w') as stream:
        result = subprocess.run([sys.executable, *map(str, cmd)], cwd=root,
                                stdout=stream, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'{cmd[0]} failed: see {log}\n' + log.read_text(errors='replace')[:750])


def exports(path):
    pe = pefile.PE(str(path))
    assert pe.FILE_HEADER.Machine == 0x1c4, path
    return {e.name.decode() for e in pe.DIRECTORY_ENTRY_EXPORT.symbols if e.name}


def build(a):
    out.mkdir(exist_ok=True, parents=True)
    kit = ['--wdk', a.wdk, '--clang', a.clang, '--lld', a.lld]
    for lib in ('kernelbase','ntdll'):
        names = exports(a.rom/(lib+'.dll'))
        if lib == 'ntdll':
            assert 'RtlRaiseException' in names
            names = {'RtlRaiseException'}
        text = f'LIBRARY {lib}.dll\nEXPORTS\n'
        text += ''.join(f'    {name}\n' for name in sorted(names) if re.fullmatch(r'[a-zA-Z_]\w*', name))
        definition = out/(lib+'.def')
        definition.write_text(text)
        subprocess.run([a.lld, '/lib', '/machine:arm', '/def:'+str(definition),
                        '/out:'+str(out/(lib+'.lib'))], check=True)
    run('project/windows/tools/build_arm.py', *kit, '--reference', a.rom,
        '--wp81', '--analyze', '--out', out/'display')
    run('backend/tools/build_backend.py', *kit, '--reference', a.rom,
        '--miniport', '--wp81-render',
        *(['--wd-trace','--test-contiguous-tiles','--compact'] if a.accelerated else []), '--out', out/'render')
    user = [*kit, '--wp81-lib', out/'kernelbase.lib']
    run('umd/tools/build_umd.py', *user, '--out', out/'legacy')
    run('umd11/tools/build_umd11.py', *user, '--sdk', a.sdk, '--fixtures',
         *(['--shell-trial-91'] if a.shell_trial else []),
         *(['--shell-trial-93','--wp81-trace','--trace-frame'] if a.accelerated else []),
         '--out', out/'d3d11')
    if a.compiler:
        run('compiler-win/tools/build_local.py','--clang',a.clang,'--wdk',a.wdk,'--jobs',a.jobs)
        run('compiler-win/tools/dxbuild.py')
    run('compiler-win/tools/link_dx.py','--lld-link',a.lld,'--wdk',a.wdk,
        '--crt-dll',a.rom/'msvcrt.dll','--wp81-libs',out)
    package = root/'build/package'
    (package/'smoke').mkdir(parents=True, exist_ok=True)
    shutil.copyfile(root/'compiler-win/build-arm/j250compiler.dll',package/'j250compiler.dll')
    for stage in ('vs','ps'):
        subprocess.run([a.sdk/'bin/x64/fxc.exe','/nologo','/T',stage+'_4_0_level_9_1',
                        '/E','Smoke'+stage.upper(),'/Fo',package/f'smoke/runtime_smoke_{stage}.cso',
                        root/'umd11/runtime_smoke.hlsl'], check=True)
    # Keep the display-only path separate from the incomplete 3D stack.
    dest = out/'experimental'
    dest.mkdir(exist_ok=True)
    files = [out/'display/J250fDisplay.sys']
    for src, name in [(out/'render/J250fRender.sys','J250fRender.sys'),
                      (out/'legacy/j250umd9.dll','j250umd.dll'),
                      (out/'d3d11/j250umd11.dll','j250umd11.dll'),
                      (package/'j250compiler.dll','j250compiler.dll'),
                      (out/'d3d11/probe.exe','probe.exe'),
                      (out/'d3d11/test11.exe','test11.exe')]:
        files.append(Path(shutil.copyfile(src,dest/name)))
    modules = {p.name.lower():p for p in a.rom.glob('*') if p.is_file()}
    modules.update({p.name.lower():p for p in files})
    report = {}
    for p in files:
        pe = pefile.PE(str(p))
        assert pe.FILE_HEADER.Machine == 0x1c4 and not hasattr(pe,'DIRECTORY_ENTRY_DELAY_IMPORT')
        imports = {}
        for item in pe.DIRECTORY_ENTRY_IMPORT:
            lib = item.dll.decode().lower()
            symbols = exports(modules[lib])
            names = [i.name.decode() for i in item.imports]
            assert not set(names)-symbols, (p,lib,set(names)-symbols)
            imports[lib] = len(names)
        report[p.name] = {'sha256':hashlib.sha256(p.read_bytes()).hexdigest(),'imports':imports}
        print(p.name, imports)
    (out/'verified.json').write_text(json.dumps(report,indent=2))


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    mode=parser.add_mutually_exclusive_group()
    mode.add_argument('--shell-trial',action='store_true')
    mode.add_argument('--accelerated',action='store_true',help='Use the native WP8.1 hardware trial configuration')
    for key in ('wdk','sdk','rom','lld'):
        parser.add_argument('--'+key, type=Path, required=True)
    parser.add_argument('--clang',default=shutil.which('clang'))
    parser.add_argument('--jobs',default=4,type=int)
    parser.add_argument('--compiler',action='store_true',help='Rebuild Mesa objects (required on first build)')
    args = parser.parse_args()
    for key in ('wdk','sdk','rom','lld','clang'):
        setattr(args,key,Path(getattr(args,key)).absolute())
    build(args)
