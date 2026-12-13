#!/usr/bin/env python3
"""Cross-compile the real Mesa TGSI/NIR/IR3 closure to Windows ARM objects.
Upstream code is extracted to this new directory; old caches remain read-only.
SPDX-License-Identifier: MIT
"""
import argparse,concurrent.futures,hashlib,json,os,re,shlex,shutil,subprocess,tarfile
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
ARCHIVE_SHA='97813fe65028ef21b4d4e54164563059e8408d8fee3489a2323468d198bf2efc'
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--mesa-build',type=Path,help='Legacy argument; the packaged manifest supplies all build inputs')
    parser.add_argument('--clang',type=Path,required=True);parser.add_argument('--wdk',type=Path,required=True)
    parser.add_argument('--only',default='');parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--source-dir',type=Path,help='Optional fresh Mesa extraction directory for reproducibility checks')
    parser.add_argument('--out',type=Path,default=ROOT/'build-arm')
    parser.add_argument('--verify-only',action='store_true',help='Verify all selected source hashes without compiling')
    args=parser.parse_args();wdk=args.wdk.resolve();clang=args.clang.resolve()
    source=args.source_dir.resolve() if args.source_dir else ROOT/'upstream/mesa-24.3.0'
    generated=ROOT/'generated';build=args.out.resolve();build.mkdir(parents=True,exist_ok=True)
    archive=ROOT.parent/'mesa-port/mesa-24.3.0.tar.xz'
    manifest=json.loads((ROOT/'source-manifest.json').read_text())
    patch=ROOT/'patches/mesa-windows-arm.patch'
    if sha(archive)!=manifest['archive_sha256'] or sha(patch)!=manifest['patch_sha256']:
        raise SystemExit('Pinned Mesa archive/port patch hash mismatch')
    fresh_extraction=not source.exists()
    if fresh_extraction:
        source.parent.mkdir(parents=True,exist_ok=True)
        with tarfile.open(archive) as package:
            for member in package:
                if not member.isfile() or not member.name.endswith(('.h','.c','.inc','.hpp','.inl','.def','.cpp')):continue
                relative=Path(member.name).relative_to('mesa-24.3.0')
                if '..' in relative.parts:raise SystemExit('Invalid archive path')
                member.name=str(relative)
                package.extract(member,source,filter='data')
        subprocess.run(['C:/Program Files/Git/usr/bin/patch.exe','--binary','--batch','-p1','-i',patch.as_posix()],cwd=source,check=True,capture_output=True)
    for name,digest in manifest['patched_files'].items():
        if sha(source/name)!=digest:raise SystemExit('Ported source hash mismatch: '+name)
    for name,digest in manifest['generated_files'].items():
        if sha(generated/name)!=digest:raise SystemExit('Generated source hash mismatch: '+name)
    # Mesa disk caching is disabled. The compiler does not require stat.
    (build/'sys').mkdir(exist_ok=True)
    (build/'sys/stat.h').write_text('struct stat;\n')
    sdk=Path('C:/Program Files (x86)/Windows Kits/8.1')
    shutil.copyfile(wdk/'Include/km/crt/float.h',build/'j250_mscrt_float.h')
    includes=['-I',str(build)]
    for path in [wdk/'Include/um',wdk/'Include/shared',sdk/'Include/um',sdk/'Include/shared',wdk/'Include/km/crt']:
        includes+=['-isystem',str(path)]
    resource=subprocess.check_output([str(clang),'-print-resource-dir'],text=True,errors='replace').strip()
    includes=['-isystem',str(Path(resource)/'include'),*includes]
    selected=manifest['units']
    def mapped(path):
        roots={'@MESA@':source,'@GENERATED@':generated,'@ROOT@':ROOT,'@PROJECT@':ROOT.parent}
        token,relative=path.split('/',1)
        if token not in roots or '..' in Path(relative).parts:raise ValueError('Invalid normalized path '+path)
        return roots[token]/relative
    common=['--target=armv7-pc-windows-msvc','-std=c11','-ffreestanding','-O2','-ffunction-sections','-fdata-sections',
            '-fms-extensions','-fms-compatibility','-fms-compatibility-version=19','-fno-math-errno','-fno-trapping-math',
            '-D_ARM_','-D_WIN32_WINNT=0x0603','-DNTDDI_VERSION=0x06030000','-DUSE_GCC_ATOMIC_BUILTINS',
            '-ffile-prefix-map='+str(source)+'=mesa-24.3.0',
            '-ffile-prefix-map='+str(ROOT.parent)+'=source',
            '-ferror-limit=0','-Wno-unknown-attributes','-Wno-ignored-attributes','-Wno-microsoft-anon-tag','-Wno-deprecated-declarations',
            '-I',str(ROOT/'compat'),'-I',str(ROOT/'src'),'-I',str(ROOT.parent/'d3d/include'),
            '-include',str(ROOT/'compat/windows_config.h'),*includes]
    if args.only:selected=[r for r in selected if args.only in r['source']]
    if not selected:raise SystemExit('No translation units selected')
    for record in selected:
        if sha(mapped(record['source']))!=record['source_sha256']:
            raise SystemExit('Translation unit hash mismatch: '+record['source'])
    for name,digest in manifest['support_files'].items():
        if sha(mapped(name))!=digest:raise SystemExit('Runtime/support header hash mismatch: '+name)
    input_validation={'manifest_sha256':sha(ROOT/'source-manifest.json'),
        'translation_units':len(selected),'support_headers':len(manifest['support_files']),
        'generated_files':len(manifest['generated_files']),'patched_files':len(manifest['patched_files'])}
    preparation={'fresh_archive_extraction_and_patch':fresh_extraction,
        'source_directory':str(source),'old_host_build_cache_used':False,
        'sdk_lookup':'native Windows paths'}
    if args.verify_only:
        print(json.dumps({'inputs_validated':input_validation,'source_preparation':preparation},indent=2));return 0
    def compile_one(record):
        output=build/record['output'];input=mapped(record['source'])
        flags=[];tokens=iter(record['flags'])
        for arg in tokens:
            flags.extend(['-I',str(mapped(next(tokens)))]) if arg=='-I' else flags.append(arg)
        if input.name=='os_file.c':
            text=input.read_text()
            start=text.index('#if DETECT_OS_WINDOWS\n   struct _stat64')
            input=build/'os_file.c'
            input.write_text(text[:start]+text[text.index('   char *buf = malloc(len);',start):])
            flags.extend(['-I',str(source/'src/util')])
        command=[str(clang),*common,*flags,'-c',str(input),'-o',str(output)]
        result=subprocess.run(command,capture_output=True,text=True,errors='replace')
        log=output.with_suffix('.log');log.write_text(result.stdout+result.stderr,encoding='utf-8')
        return {'source':str(input),'object':str(output),'exit_code':result.returncode,
                'source_sha256':sha(input),
                'command':command,'first_error':next((line for line in result.stderr.splitlines() if 'error:' in line),''),
                'object_sha256':sha(output) if not result.returncode else None}
    with concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs) as pool:results=list(pool.map(compile_one,selected))
    failures=[r for r in results if r['exit_code']]
    report={'target':'armv7-pc-windows-msvc','archive_sha256':ARCHIVE_SHA,'compiled':len(results)-len(failures),
            'failed':len(failures),'results':results,'windows_execution_tested':False,
            'input_validation':input_validation,'source_preparation':preparation}
    (build/('report-'+args.only.replace('/','_')+'.json' if args.only else 'report.json')).write_text(json.dumps(report,indent=2)+'\n')
    grouped={}
    for r in failures:
        key=r['first_error'].split('error:',1)[-1].strip();grouped[key]=grouped.get(key,0)+1
    print(json.dumps({'compiled':report['compiled'],'failed':report['failed'],'failure_categories':grouped},indent=2))
    return bool(failures)
if __name__=='__main__':raise SystemExit(main())
