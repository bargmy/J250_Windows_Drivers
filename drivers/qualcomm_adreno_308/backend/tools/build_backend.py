#!/usr/bin/env python3
"""Link the genuine ARMNT rendering integration as a noninstallable test DLL."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
PROJECT = ROOT.parent/'project'
sys.path.insert(0, str(PROJECT/'windows/tools'))
from build_arm import header_overlay, verify_imports
from pe_image import PE


def executable(value):
    result = shutil.which(os.path.expanduser(str(value)))
    if not result:
        raise FileNotFoundError(str(value))
    return Path(result).absolute()


def options(args, vfs):
    builtin = Path(subprocess.check_output([str(args.clang), '-print-resource-dir'], text=True).strip())/'include'
    result = ['--target=armv7-pc-windows-msvc', '-mfpu=none', '-std=c11', '-ffreestanding',
              '-fms-extensions', '-fms-compatibility', '-fms-compatibility-version=18',
              '-funwind-tables', '-fstack-protector-strong', '-fstack-usage', '-O2',
              '-Wall', '-Wextra', '-Werror', '-Wno-multichar', '-Wno-pragma-pack',
              '-D_ARM_', '-DNTDDI_VERSION=0x06030000', '-D_WIN32_WINNT=0x0603',
              '-DJ250_ENABLE_RENDER_BACKEND=1', '-DDXGKDDI_INTERFACE_VERSION=0x300E', '-ivfsoverlay', str(vfs)]
    for path in [ROOT/'windows', ROOT.parent/'render-kmd/windows', ROOT.parent/'render-kmd/include',
                 ROOT.parent/'vm/include', PROJECT/'windows/driver/include', PROJECT/'gpu/include',
                 PROJECT/'platform/smmu/include', PROJECT/'platform', PROJECT/'render/raster/include']:
        result += ['-I', str(path)]
    for path in [builtin, args.wdk/'Include/km', args.wdk/'Include/shared', args.wdk/'Include/km/crt']:
        result += ['-isystem', str(path)]
    return result


def build(args, models=False):
    out = args.out
    out.mkdir(parents=True, exist_ok=True)
    if models:
        sources = [ROOT/'tests/test_backend_arm.c', PROJECT/'platform/smmu/src/j250_smmu.c', PROJECT/'windows/driver/src/j250_blit.c']
    else:
        sources = [ROOT/'windows/j250_wddm_dispatch.c', ROOT/'windows/j250_wddm_backend.c', ROOT.parent/'render-kmd/src/j250_render_core.c',
                   ROOT.parent/'render-kmd/windows/j250_kmd_objects.c']
        sources += sorted((PROJECT/'windows/driver/src').glob('*.c'))
        sources += sorted((PROJECT/'gpu/src').glob('*.c'))
        sources += sorted((PROJECT/'platform/smmu/src').glob('*.c'))
    sources += [ROOT.parent/'vm/src/j250_vm.c', ROOT.parent/'vm/src/j250_vm_switch.c']
    if not models:
        sources.append(PROJECT/'render/raster/src/j250_a3xx_raster.c')
    hashes = {str(p.relative_to(ROOT.parent)): hashlib.sha256(p.read_bytes()).hexdigest() for p in sources}
    objects, reports = [], []
    with tempfile.TemporaryDirectory(prefix='wdk-', dir=out) as temporary:
        flags = options(args, header_overlay(args.wdk, Path(temporary)))
        flags+=['-ffile-prefix-map='+str(ROOT.parent)+'=.','-DJ250_ENABLE_RASTER_SMOKE=1']
        if args.wp81_render:
            flags.append('-DJ250_WP81_RENDER=1')
            if getattr(args,'panel_table',None):
                if args.panel_table.name!='panel-local.h' or not args.panel_table.is_file():
                    raise ValueError('Generate panel-local.h using panel_table.py first')
                flags+=['-DJ250_EA8061S_LOCAL=1','-I'+str(args.panel_table.resolve().parent)]
            if getattr(args,'rt_pair_rows',False):
                flags.append('-DJ250_RT_PAIR_ROWS=1')
            if getattr(args,'rt_wc',False):
                flags.append('-DJ250_RT_WC=1')
            if getattr(args,'rt_mirror',False):
                if not (args.rt_pair_rows and args.rt_wc and args.rt_low_latency):
                    raise ValueError('Mirror requires paired rows, WC textures and low latency')
                flags.append('-DJ250_RT_MIRROR=1')
            if getattr(args,'rt_stream',False):
                if not args.test_direct_blend:
                    raise ValueError('RT stream needs direct blend')
                flags.append('-DJ250_RT_STREAM=1')
            if getattr(args, 'rt_low_latency', False):
                flags.append('-DJ250_RT_LOW_LATENCY=1')
            if getattr(args, 'test_contiguous_tiles', False):
                flags.append('-DJ250_TEST_CONTIGUOUS_TILES=1')
            if getattr(args, 'test_direct_blend', False):
                flags.append('-DJ250_TEST_DIRECT_BLEND=1')
            if getattr(args, 'test_direct_pipe', False):
                flags.append('-DJ250_TEST_DIRECT_PIPE=1')
            if args.wd_trace:flags.append('-DJ250_WD_TRACE=1')
            if (args.wd_trace or getattr(args,'frame_timing',False)) and not models:
                flags.append('-DJ250_WP81_TIMING=1')
                if getattr(args,'rt_sample',False):
                    flags.append('-DJ250_RT_SAMPLE=1')
        for source in sources:
            obj = out/(source.stem+'.obj')
            # Keep -O2 by default; the phone's in-place installer has a fixed SYS extent.
            size_flags=[]
            if getattr(args,'compact',False):
                size_flags=['-Os' if source.name=='j250_a3xx_raster.c' else '-Oz']
            subprocess.run([str(args.clang), *flags, *size_flags, '-c', str(source), '-o', str(obj)], check=True)
            objects.append(obj)
            if not models and source.name in ('j250_wddm_backend.c','j250_wddm_dispatch.c'):
                plist = out/(source.stem+'.plist')
                subprocess.run([str(args.clang), *flags, '--analyze', '-Xanalyzer', '-analyzer-output=plist',
                                str(source), '-o', str(plist)], check=True)
                findings = len(plistlib.loads(plist.read_bytes()).get('diagnostics', []))
                if findings:
                    raise RuntimeError(f'{source.name}: {findings} static analyzer findings')
                reports.append({'source': str(source.relative_to(ROOT.parent)), 'static_analyzer_findings': findings})
        if not models:
            source = PROJECT/'windows/driver/src/j250_safe_call_arm.S'
            obj = out/'j250_safe_call_arm.obj'
            environment = os.environ.copy(); environment['TMPDIR'] = str(out)
            subprocess.run([str(args.clang), '--target=thumbv7-pc-windows-msvc', '-mthumb',
                            '-c', str(source), '-o', str(obj)], env=environment, check=True)
            objects.append(obj)
            hashes[str(source.relative_to(ROOT.parent))] = hashlib.sha256(source.read_bytes()).hexdigest()
    names = ['J250BackendTestLifecycle', 'J250BackendTestPins', 'J250BackendTestTransfers',
             'J250BackendTestFailures', 'J250BackendTestAssertions'] if models else [
                 'J250WddmBackendCreate', 'J250WddmBackendDestroy', 'J250WddmBackendAdapter',
                 'J250RenderCreateDevice', 'J250RenderCreateContext', 'J250RenderCreateAllocation',
                 'J250RenderBuildPagingBuffer', 'J250RenderCommands', 'J250RenderPatch',
                 'J250RenderSubmitCommand', 'J250RenderQueryCurrentFence', 'J250RenderResetFromTimeout',
                 'J250RenderRestartFromTimeout', 'J250RenderPresent', 'J250RenderBindDdis', 'J250RenderKm', 'J250WddmAttach', 'J250WddmDetach', 'J250WddmBindDisplayDdis', 'J250WddmBeginDisplay', 'J250WddmEndDisplay', 'J250GpuPresent', 'J250DrawEscape']
    name = 'backend-model' if models else 'rendering-integration'
    dll, symbol_map = out/(name+'.dll'), out/(name+'.map')
    libraries = args.wdk/'Lib/winv6.3/km/arm'
    diagnostics=[]
    if '-DJ250_WD_TRACE=1' in flags:
        definition=out/'wdtrace.def'
        definition.write_text('LIBRARY watchdog.sys\nEXPORTS\nWdLogGetRecentEvents\n')
        diagnostics=[str(out/'wdtrace.lib')]
        subprocess.run([str(args.lld),'/lib','/machine:arm','/def:'+str(definition),'/out:'+diagnostics[0]],check=True)
    subprocess.run([str(args.lld), '/machine:arm','/merge:.text_cbstring=.rdata', '/dll', '/noentry', '/nodefaultlib',
                    '/subsystem:native,6.3', '/osversion:6.3', '/dynamicbase', '/nxcompat', '/opt:ref',
                    '/opt:icf', '/Brepro', '/out:'+str(dll), '/map:'+str(symbol_map),
                    *['/export:'+n for n in names], *map(str, objects),*diagnostics,
                    *[str(libraries/n) for n in ['displib.lib', 'ntoskrnl.lib', 'hal.lib',
                                                 'libcntpr.lib', 'bufferoverflowfastfailk.lib']]], check=True)
    if not models and getattr(args,'miniport',False):
        binary=out/'qcom_adreno308.sys'
        subprocess.run([str(args.lld),'/machine:arm','/merge:.text_cbstring=.rdata','/driver','/entry:GsDriverEntry',
            '/nodefaultlib','/subsystem:native,6.3','/osversion:6.3','/dynamicbase',
            '/nxcompat','/opt:ref','/opt:icf','/release','/Brepro','/out:'+str(binary),
            '/map:'+str(binary.with_suffix('.map')),*map(str,objects),*diagnostics,
            *[str(libraries/n) for n in ['displib.lib','ntoskrnl.lib','hal.lib',
                                        'libcntpr.lib','bufferoverflowfastfailk.lib']]],check=True)
        # ARM lld tags addresses in executable sections as Thumb functions.
        # displib stores its UTF-16 paths in .text_cbstring. Keep them in .rdata.
        import pefile, struct
        image_bytes=binary.read_bytes()
        linked=pefile.PE(data=image_bytes)
        for path in (r"\Device\DxgKrnl",r"\Registry\Machine\System\CurrentControlSet\Services\DXGKrnl"):
            offset=image_bytes.index((path+"\0").encode("utf-16-le"))
            va=linked.OPTIONAL_HEADER.ImageBase+linked.get_rva_from_offset(offset)
            if struct.pack("<I",va) not in image_bytes or struct.pack("<I",va|1) in image_bytes:
                raise ValueError("Mislinked displib string: "+path)
        pe=PE(image_bytes)
        if pe.machine!=0x1c4 or pe.subsystem!=1 or pe.os!=(6,3): raise ValueError('Unexpected target')
        symbols=binary.with_suffix('.map').read_text()
        for sym in ('DxgkInitialize','J250WddmAttach','J250RenderCommands','J250RenderPresent',
                    'J250RenderSubmitCommand','J250WddmBindDisplayDdis'):
            if sym not in symbols: raise ValueError('Missing '+sym)
        if 'DxgkInitializeDisplayOnlyDriver' in symbols: raise ValueError('display-only linkage')
        verified_sys=verify_imports(pe,args.reference) if args.reference else None
        (out/'miniport-build.json').write_text(json.dumps({
            'target':'ARMNT Windows RT 8.1', 'registration':'DxgkInitialize',
            'sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),
            'RT_8_1_import_verification':verified_sys,'source_sha256':hashes,
            'physical_GPU_or_Windows_kernel_executed':False},indent=2))
        print('Linked experimental full miniport',binary)
    image = PE(dll.read_bytes())
    verified = verify_imports(image, args.reference) if args.reference else None
    report = {'target': 'ARMNT Windows RT 8.1', 'noninstallable_test_DLL': True,
              'DLL_sha256': hashlib.sha256(dll.read_bytes()).hexdigest(), 'source_sha256': hashes,
              'exports': names, 'static_analysis': reports, 'RT_8_1_import_verification': verified,
              'physical_GPU_or_Windows_kernel_executed': False}
    (out/(name+'-build.json')).write_text(json.dumps(report, indent=2)+'\n')
    return dll, symbol_map, report


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk', type=Path, required=True)
    p.add_argument('--clang', required=True)
    p.add_argument('--lld', required=True)
    p.add_argument('--reference', type=Path)
    p.add_argument('--wp81-render',action='store_true')
    p.add_argument('--panel-table',type=Path)
    p.add_argument('--rt-stream',action='store_true')
    p.add_argument('--rt-pair-rows',action='store_true')
    p.add_argument('--rt-wc',action='store_true')
    p.add_argument('--rt-mirror',action='store_true')
    p.add_argument('--rt-sample',action='store_true',help='Export bounded worker timing samples with --frame-timing')
    p.add_argument('--rt-low-latency',action='store_true',help='Skip the extra portrait GPU scanline wait')
    p.add_argument('--test-contiguous-tiles',action='store_true')
    p.add_argument('--test-direct-blend',action='store_true')
    p.add_argument('--test-direct-pipe',action='store_true')
    p.add_argument('--wd-trace',action='store_true')
    p.add_argument('--frame-timing',action='store_true',help='Collect worker timings without importing watchdog.sys')
    p.add_argument('--compact',action='store_true',help='Optimize for fixed-size installations')
    p.add_argument('--out', type=Path, default=ROOT/'verification/integration')
    p.add_argument("--miniport",action="store_true",help="Link unsigned development miniport for offline validation")
    return p


def arguments(p):
    args = p.parse_args()
    args.wdk, args.out = args.wdk.resolve(), args.out.resolve()
    args.clang, args.lld = executable(args.clang), executable(args.lld)
    if args.reference:
        args.reference = args.reference.resolve()
    return args


if __name__ == '__main__':
    dll, _, report = build(arguments(parser()))
    print(json.dumps({'DLL': str(dll), 'sha256': report['DLL_sha256'],
                      'static_analysis': report['static_analysis'],
                      'imports_verified': report['RT_8_1_import_verification'] is not None}, indent=2))
