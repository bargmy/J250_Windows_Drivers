from pathlib import Path
import subprocess,json,sys
root=Path(__file__).resolve().parents[1]
b=root/'build-arm'
r=json.loads((b/'report.json').read_text())
cmd=next(x['command'][:-4] for x in r['results'] if x['source'].endswith('j250_ir3_runtime.c'))
src=r"""
#include <windows.h>
#include "j250_ir3_runtime.h"
#include "sm4_texture.h"
static struct j250_ir3_binary output;
typedef int (*Compile)(const unsigned *,unsigned,struct j250_ir3_binary *);
typedef void (*Release)(struct j250_ir3_binary *);
static unsigned check(Compile compile,Release release,const unsigned *code,unsigned stage,const BYTE *expected,unsigned size){
 if(compile(code,code[1],&output))return 1;
 unsigned err=0;
 if(output.stage!=stage||output.chip_id!=0x03000620||output.bytes!=size||!output.words)err=2;
 else for(unsigned i=0;i<size;i++)if(((const BYTE*)output.words)[i]!=expected[i]){err=3;break;}
 release(&output);return err;
}
"""
for n in ['vs','ps','solidvs','solidps']:
 data=(b/(n+'.ir3')).read_bytes()
 src+='static const BYTE '+n+'[]={'+','.join(map(str,data))+'};\n'
src+=r"""
static HANDLE trace;
static unsigned loaded;
static void logword(unsigned v){DWORD wrote;WriteFile(trace,&v,4,&wrote,NULL);}
static LONG WINAPI diag(EXCEPTION_POINTERS *e){
 logword(e->ExceptionRecord->ExceptionCode);
 logword((unsigned)e->ExceptionRecord->ExceptionAddress-loaded);
 logword(e->ContextRecord->Lr-loaded);
 logword(e->ExceptionRecord->ExceptionInformation[1]);
 if(e->ExceptionRecord->ExceptionCode==0xc0000005)TerminateProcess(GetCurrentProcess(),72);
 return EXCEPTION_CONTINUE_SEARCH;
}
void mainCRTStartup(void){
 trace=CreateFileW(L"trace.bin",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);logword(1);
 AddVectoredExceptionHandler(1,diag);
 SetErrorMode(SEM_FAILCRITICALERRORS|SEM_NOGPFAULTERRORBOX|SEM_NOOPENFILEERRORBOX);
 HMODULE mod=LoadLibraryW(L".\\adreno308_compiler.dll");
 loaded=(unsigned)mod;logword(loaded);
 if(!mod)ExitProcess(20000+GetLastError());
 Compile compile=(Compile)GetProcAddress(mod,"j250_test_compile_sm4");
 Release release=(Release)GetProcAddress(mod,"j250_ir3_binary_free");
 if(!compile||!release)ExitProcess(30);
 logword(2);unsigned e=check(compile,release,sm4texvs,0,vs,sizeof(vs));if(e)ExitProcess(40+e);
 logword(3);e=check(compile,release,sm4texps,4,ps,sizeof(ps));if(e)ExitProcess(50+e);
 e=check(compile,release,sm4solidvs,0,solidvs,sizeof(solidvs));if(e)ExitProcess(60+e);
 e=check(compile,release,sm4solidps,4,solidps,sizeof(solidps));if(e)ExitProcess(70+e);
 logword(4);ExitProcess(0);
}
"""
(b/'phone_dx.c').write_text(src)
u=root.parent/'umd11'
subprocess.run(cmd+['-I',str(u),'-c',str(b/'phone_dx.c'),'-o',str(b/'phone_dx.obj')],check=True)
subprocess.run([sys.argv[1],'/machine:arm','/entry:mainCRTStartup','/nodefaultlib','/subsystem:console,6.03','/osversion:6.03',str(b/'phone_dx.obj'),'C:/Program Files (x86)/Windows Kits/8.1/Lib/winv6.3/um/arm/kernel32.lib','/out:'+str(b/'phone_dx.exe')],check=True)
