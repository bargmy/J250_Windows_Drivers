#!/usr/bin/env python3
"""Link the actual ARM compiler against the user's actual CRT export table.
The vendor DLL is read only and is never copied into the source deliverable.
SPDX-License-Identifier: MIT
"""
import argparse,hashlib,json,re,subprocess,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parent/'project/windows/tools'))
from pe_image import PE
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def run(command,log):
    result=subprocess.run([str(x) for x in command],capture_output=True,text=True)
    log.write_text(result.stdout+result.stderr)
    if result.returncode:raise SystemExit(result.stdout+result.stderr)
def main():
    p=argparse.ArgumentParser();p.add_argument('--lld-link',type=Path,required=True)
    p.add_argument('--wp81-libs',type=Path,help='Directory containing ARM KernelBase and ntdll import libraries')
    p.add_argument('--wdk',type=Path,required=True);p.add_argument('--crt-dll',type=Path,required=True)
    a=p.parse_args();build=ROOT/'build-arm';build.mkdir(exist_ok=True)
    report=json.loads((build/'dx.json').read_text())
    if report['failed']:raise SystemExit('Cross-compilation has failed units')
    crt=a.crt_dll.resolve();pe=PE(crt.read_bytes());exports=pe.exports()
    if pe.machine!=0x1c4:raise SystemExit('CRT is not ARMNT')
    names=sorted(n for n in exports if re.fullmatch(r'[A-Za-z_]\w*',n))
    # _HUGE is declared as a data object by the genuine CRT math.h.
    definition='LIBRARY '+crt.name+'\nEXPORTS\n'+''.join(
        '    '+n+(' DATA' if n in {'_HUGE','_iob'} else '')+'\n' for n in names)
    (build/'runtime-crt.def').write_text(definition)
    run([a.lld_link,'/lib','/machine:arm','/def:'+str(build/'runtime-crt.def'),
         '/out:'+str(build/'runtime-crt.lib')],build/'crt-import-link.log')
    output=build/'adreno308_compiler.dll'
    args=[str(a.lld_link),'/dll','/entry:J250CompilerDllMain','/include:_tls_used',
          '/machine:arm','/subsystem:windows,6.03',
          '/osversion:6.03','/opt:ref','/opt:icf','/nodefaultlib','/timestamp:0',
          '/def:'+str(build/'compiler.def'),'/out:'+str(output),
          '/implib:'+str(build/'adreno308_compiler.lib'),'/map:'+str(build/'adreno308_compiler.map'),
          *[r['object'] for r in report['results']],str(build/'runtime-crt.lib'),
          str(Path('C:/Program Files (x86)/Windows Kits/8.1/Lib/winv6.3/um/arm/')/'kernel32.Lib'),
          str(Path('C:/Program Files (x86)/Windows Kits/8.1/Lib/winv6.3/um/arm/')/'synchronization.lib'),
          str(a.wdk/'Lib/winv6.3/km/arm/libcntpr.lib')]
    import shutil
    if a.wp81_libs:
        args[-3:-1]=[str(a.wp81_libs/n) for n in ('kernelbase.lib','ntdll.lib')]
        # Build phone-specific variants without mutating pinned upstream files.
        for unit in ('os_misc.c','memstream.c','u_thread.c'):
            rec=next(r for r in report['results'] if r.get('source','').endswith('/'+unit)
                     or r.get('source','').endswith('\\'+unit))
            src=Path(rec['source'])
            text=src.read_text()
            if unit=='os_misc.c':
                # Windows Phone has debug output but no desktop console.
                start=text.index('   if(GetConsoleWindow()')
                text=text[:start]+'   if (fout != stderr) {'+text.split('   else if (fout != stderr) {',1)[1]
            elif unit=='u_thread.c':
                text=text.replace('m = SetThreadAffinityMask(thread.handle, m);','''GROUP_AFFINITY group, previous;
   if (!GetThreadGroupAffinity(thread.handle, &group))
      return false;
   group.Mask = m;
   if (!SetThreadGroupAffinity(thread.handle, &group, &previous))
      return false;
   m = previous.Mask;''')
            else:
                # Anonymous CRT streams avoid desktop ANSI temp-path imports.
                start=text.index('#ifdef _GAMING_XBOX')
                end=text.index('#else\n   FILE *const f = open_memstream',start)
                text=text[:start]+'''#ifdef _WIN32
   *bufp = NULL;
   *sizep = 0;
   mem->bufp = bufp;
   mem->sizep = sizep;
   return tmpfile_s(&mem->f) == 0;
'''+text[end:]
                text=text.replace('   remove(mem->temp);','')
            local=build/('wp81_'+unit)
            local.write_text(text)
            obj=local.with_suffix('.obj')
            run(rec['command'][:-4]+['-I',src.parent,'-c',local,'-o',obj],local.with_suffix('.log'))
            args[args.index(rec['object'])]=str(obj)
    resource=Path(subprocess.check_output([shutil.which('clang'),'-print-resource-dir'],text=True).strip())
    library=resource/'lib/windows/libclang_rt.builtins-arm.a'
    (build/'stack.obj').write_bytes(subprocess.check_output(['llvm-ar','p',str(library),'chkstk.S.obj']))
    args.insert(1,str(build/'stack.obj'))
    command=next(r['command'][:-4] for r in report['results'] if r.get('source','').endswith('crt_compat.c'))
    run(command+['-mfpu=neon-vfpv4','-c',ROOT/'src/desktop_math.c','-o',build/'desktop_math.obj'],build/'math.log')
    args.append(str(build/'desktop_math.obj'))
    dbg=next(r for r in report['results'] if r.get('source','').endswith('u_debug.c'))
    (build/'u_debug.c').write_text(''.join(line for line in Path(dbg['source']).read_text().splitlines(True) if '_set_abort_behavior(' not in line))
    run(dbg['command'][:-4]+['-c',build/'u_debug.c','-o',build/'u_debug.obj'],build/'dbg.log')
    args[args.index(dbg['object'])]=str(build/'u_debug.obj')
    (build/'link.rsp').write_text('\n'.join('"'+str(x).replace(chr(92),'/')+'"' for x in args[1:]))
    run([a.lld_link,'@'+str(build/'link.rsp')],build/'dll-link.log')
    linked=PE(output.read_bytes());imports=linked.imports()
    crt_imports=imports.get(crt.name.lower(),[])
    missing=[n for n in crt_imports if n not in exports]
    if missing:raise SystemExit('Unverified CRT imports: '+repr(missing))
    result={'dll_sha256':sha(output),'dll_bytes':output.stat().st_size,'crt_path':str(crt),
            'crt_sha256':sha(crt),'crt_machine':'ARMNT','crt_imports_verified':crt_imports,
            'crt_forwarders':{n:exports[n] for n in crt_imports if exports[n]},
            'crt_dependency_imports':pe.imports(),'compiler_imports':imports,
            'compiler_exports':sorted(n for n in linked.exports() if not n.startswith('#')),
            'link_command':args,'windows_execution_tested':False,
            'target_crt_dependency_resolution_tested':False,'hardware_execution_tested':False}
    (build/'link-report.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps({'linked':True,'bytes':result['dll_bytes'],'crt_imports':len(crt_imports),
                      'runtime_tested':False}))
if __name__=='__main__':main()
