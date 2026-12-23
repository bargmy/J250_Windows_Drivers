from pathlib import Path
import json,subprocess,sys,shutil
root=Path(__file__).resolve().parents[1]
b=root/'build-arm'
u=root/'upstream/mesa-24.3.0/src'
g=u/'gallium'
f=g/'frontends/d3d10umd'
r=json.loads((b/'report.json').read_text())
def flags(s):return next(x['command'][:-4] for x in r['results'] if x['source'].endswith(s))
c=flags('tgsi_text.c')
for n in ['ShaderParse.h','ShaderDump.h','ShaderTGSI.c','ShaderParse.c']:
 shutil.copyfile(f/n,b/n)
(b/'DriverIncludes.h').write_text('#pragma once\n#include <windows.h>\n#include <d3d10TokenizedProgramFormat.hpp>\n#include "pipe/p_state.h"\n')
(b/'Debug.h').write_text("""#pragma once
#include "DriverIncludes.h"
#include "util/u_debug.h"
#define st_debug ST_DEBUG_OLD_TEX_OPS
#define ST_DEBUG_OLD_TEX_OPS 1
#define ST_DEBUG_TGSI 2
#define ST_DEBUG_DXBC 4
extern int j250_translation_failed;
#define ASSERT(expr) do{if(!(expr))j250_translation_failed=1;}while(0)
#define LOG_UNSUPPORTED(expr) do{if(expr)j250_translation_failed=1;}while(0)
""")
# Final RET falls through to ureg_END. TGSI-to-NIR does not handle RET.
t=b/'ShaderTGSI.c'
t.write_text(t.read_text().replace("case D3D10_SB_OPCODE_EXP:", "case D3D10_SB_OPCODE_RET: break;\n      case D3D10_SB_OPCODE_EXP:",1))
s=(u/'util/os_file.c').read_text()
i=s.index('#if DETECT_OS_WINDOWS\n   struct _stat64')
s=s[:i]+s[s.index('   char *buf = malloc(len);',i):]
(b/'os_file.c').write_text(s)
for src in [g/'auxiliary/util/u_bitmask.c',b/'ShaderParse.c',b/'ShaderTGSI.c',g/'auxiliary/tgsi/tgsi_ureg.c',b/'os_file.c']:
 cmd=flags('os_file.c') if src.name=='os_file.c' else c
 res=subprocess.run(cmd+['-I',str(u/'util'),'-DNDEBUG','-c',str(src),'-o',str(b/(src.stem+'.obj'))],capture_output=True,text=True)
 if res.returncode:raise RuntimeError(src.name, '\n'.join(x for x in res.stderr.splitlines() if 'error:' in x)[:850])

# Compile only prevalidated SM4 streams in the offline compiler harness.
runtime=(root/'src/j250_ir3_runtime.c').read_text()
runtime=runtime.replace('static int compile_tgsi(const char *text','static int compile_tgsi(const unsigned *dx,const char *text').replace('result=compile_tgsi(text','result=compile_tgsi(NULL,text')
runtime=runtime.replace('    if(!text ||',"""    if(dx){
        extern const struct tgsi_token *Shader_tgsi_translate(const unsigned *,unsigned *);
        extern int j250_translation_failed;
        j250_translation_failed=0;
        tokens=(struct tgsi_token *)Shader_tgsi_translate(dx,NULL);
        if(!tokens||j250_translation_failed)goto done;
    }else{
    if(!text ||""").replace('    if(!compiler)compiler=ir3_compiler_create','    }\n    if(!compiler)compiler=ir3_compiler_create')
runtime+="""
int j250_translation_failed;
void dx10_shader_dump_tokens(const unsigned *code){(void)code;j250_translation_failed=1;}
/* Isolated test target for known FXC fixtures. No runtime DDI entry. */
int j250_test_compile_sm4(const unsigned *dx,unsigned words,struct j250_ir3_binary *out)
{
    if(!dx||words<3||words>4096||dx[1]!=words||(dx[0]!=0x40&&dx[0]!=0x10040))return -1;
    if(dx[words-1]!=0x0100003e)return -1;
    for(unsigned i=2;i<words;){
        if((dx[i]&2047)==63||((dx[i]&2047)==62&&i!=words-1))return -1;
        unsigned n=(dx[i]>>24)&127;
        if(!n||n>words-i||(dx[i]&2047)>106||(dx[i]&2047)==53)return -1;
        i+=n;
    }
    unsigned saved;
    AcquireSRWLockExclusive(&compile_lock);
    saved=_controlfp(0,0);
    _controlfp(_RC_NEAR|_DN_SAVE,_MCW_RC|_MCW_DN);
    int result=compile_tgsi(dx,NULL,0,out);
    _controlfp(saved,_MCW_RC|_MCW_DN);
    ReleaseSRWLockExclusive(&compile_lock);
    return result;
}
"""
(b/'sm4.c').write_text(runtime)
subprocess.run(flags('j250_ir3_runtime.c')+['-c',str(b/'sm4.c'),'-o',str(b/'sm4.obj')],check=True)
(b/'compiler.def').write_text((root/'src/adreno308_compiler.def').read_text()+'\n    j250_test_compile_sm4\n')
r['results']=[x for x in r['results'] if not x['source'].endswith(('os_file.c','j250_ir3_runtime.c'))]
for n in ['u_bitmask','os_file','sm4','ShaderTGSI','ShaderParse','tgsi_ureg']:
 r['results'].append({'object':str(b/(n+'.obj'))})
assert not any(x.get('exit_code') for x in r['results'])
r['failed']=0
(b/'dx.json').write_text(json.dumps(r))
