#!/usr/bin/env python3
"""Execute actual ARM UMD to KMD/VM callbacks with an explicit CPU worker model."""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'render-kmd/tools'))
from compile_wdk import ROOT, executable_path, flags as kernel_flags
sys.path.insert(0,str(Path(__file__).resolve().parent/'tools'))
from build_umd11 import flags as user_flags, overlay as kits_overlay, kit_file, validate_kits


class Image:
    def __init__(self, data):
        self.data = data
        assert data[:2] == b'MZ'
        pe = self.word(0x3c)
        assert data[pe:pe+4] == b'PE\0\0'
        assert self.unpack('<H',pe+4)[0] == 0x1c4
        count = self.unpack('<H',pe+6)[0]
        optsize = self.unpack('<H',pe+20)[0]
        self.opt = pe+24
        assert self.unpack('<H',self.opt)[0] == 0x10b
        self.base = self.word(self.opt+28)
        self.size = self.word(self.opt+56)
        self.headers = self.word(self.opt+60)
        self.sections = []
        for i in range(count):
            length,va,rawsize,raw = self.unpack('<IIII',self.opt+optsize+i*40+8)
            self.sections.append((va,length,raw,rawsize))

    def unpack(self, fmt, offset):
        n = struct.calcsize(fmt)
        assert 0 <= offset <= len(self.data)-n
        return struct.unpack_from(fmt,self.data,offset)

    def word(self, offset):
        return self.unpack('<I',offset)[0]

    def offset(self,rva,n=1):
        if 0 <= rva <= self.headers-n:
            return rva
        for va,_,raw,size in self.sections:
            if va <= rva and rva-va <= size-n:
                return raw+rva-va
        raise ValueError(f'RVA outside raw sections: {rva:#x}')

    def read(self,rva,fmt):
        return self.unpack(fmt,self.offset(rva,struct.calcsize(fmt)))

    def string(self,rva):
        p = self.offset(rva)
        e = self.data.find(b'\0',p,min(p+1024,len(self.data)))
        assert e >= p
        self.offset(rva,e-p+1)
        return self.data[p:e].decode('ascii')

    def imports(self):
        rva,size = self.unpack('<II',self.opt+104)
        result = []
        for n in range(size//20):
            ilt,_,_,name,iat = self.read(rva+n*20,'<IIIII')
            if not (ilt or name or iat):
                break
            for i in range(4096):
                target = self.read((ilt or iat)+4*i,'<I')[0]
                if not target:
                    break
                assert not target&0x80000000
                result.append((self.base+iat+4*i,self.string(target+2)))
        return result


def build(args,out):
    umd = ROOT.parent/'umd'
    validate_kits(args.wdk,args.sdk)
    km_sources = [ROOT/'src/j250_render_core.c',ROOT/'windows/j250_kmd_objects.c',
                  ROOT.parent/'vm/src/j250_vm.c',ROOT/'tests/test_integration_kmd.c']
    um_sources = [umd/'src/j250_memory.c',ROOT.parent/'umd11/test.c']
    binary = out/'umd-kmd-integration-arm.dll'
    symbols = out/'umd-kmd-integration-arm.map'
    with tempfile.TemporaryDirectory(prefix='wdk-',dir=out) as temp:
        vfs = kits_overlay(args.wdk,args.sdk,Path(temp))
        km_opts = kernel_flags(args.clang,args.wdk,vfs)
        um_opts = user_flags(args.clang,args.wdk,args.sdk,vfs)+['-Wno-unused-parameter']
        if args.batch_compositor:
            um_opts.extend(['-DJ250_RT_BATCH_COMPOSITOR=1','-DJ250_RT_BATCH_FIXED=1'])
        objects = []
        for source in km_sources+um_sources:
            obj = out/(source.stem+'.obj')
            opts = km_opts if source in km_sources else um_opts
            subprocess.run([str(args.clang),*opts,'-c',str(source),'-o',str(obj)],check=True)
            objects.append(obj)
        kernel_library = lambda name: kit_file(args.wdk,'Lib/winv6.3/km/arm/'+name)
        subprocess.run([str(args.lld),'/machine:arm','/dll','/noentry','/nodefaultlib',
            '/subsystem:native,6.3','/osversion:6.3','/dynamicbase','/nxcompat','/Brepro',
            '/out:'+str(binary),'/map:'+str(symbols),
            *['/export:'+n for n in ['J250IntegrationResources',
                'J250IntegrationAssertions','J250IntegrationError','J250IntegrationExecuted','J250Integration11_1']],
            *map(str,objects),str(kernel_library('ntoskrnl.lib')),str(kernel_library('hal.lib')),
            str(kernel_library('libcntpr.lib')),str(kernel_library('bufferoverflowfastfailk.lib')),
            str(kit_file(args.sdk,'Lib/winv6.3/um/arm/kernel32.lib'))],check=True)
    syms = {name:int(addr,16) for name,addr in re.findall(
        r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{8,16})\s',symbols.read_text(),re.M)}
    sources = km_sources+um_sources+sorted((ROOT.parent/'umd11').glob('j250_*.h'))+sorted((ROOT.parent/'umd11').glob('j250_*.inc'))+[ROOT/'tests/test_kmd_arm.c',ROOT.parent/'umd11/j250umd11.c',ROOT.parent/'umd11/private.h',
        ROOT.parent/'umd11/test_11_1.inc',ROOT.parent/'umd11/texture_programs.h',ROOT.parent/'umd11/programs.h',
        ROOT/'tests/integration_bridge.h',ROOT/'include/j250_render_wire.h',
        ROOT/'include/j250_render_core.h',ROOT/'windows/j250_kmd_objects.h']
    return binary,syms,sources


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk',type=Path,required=True)
    p.add_argument('--sdk',type=Path,help='SDK 8.1 root; defaults to --wdk for a combined kit')
    p.add_argument('--clang',required=True)
    p.add_argument('--lld',required=True)
    p.add_argument('--python-path',type=Path)
    p.add_argument('--batch-compositor',action='store_true')
    p.add_argument('--out',type=Path,default=ROOT/'verification/integration')
    args = p.parse_args()
    args.sdk=(args.sdk or args.wdk).resolve()
    for name in ('wdk','out'):
        setattr(args,name,getattr(args,name).resolve())
    # lld selects its frontend from argv[0]; preserve the lld-link symlink name.
    for name in ('clang','lld'):
        setattr(args,name,executable_path(getattr(args,name)))
    if args.python_path:
        sys.path.insert(0,str(args.python_path.resolve()))
    validate_kits(args.wdk,args.sdk)
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, __version__ as unicorn_version
    from unicorn.arm_const import UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC,UC_ARM_REG_C1_C0_2,UC_ARM_REG_FPEXC
    args.out.mkdir(parents=True,exist_ok=True)
    binary,syms,sources = build(args,args.out)
    image = Image(binary.read_bytes())
    imports = image.imports()
    results = []
    regs = [UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3]
    heap,stack,hook,stop = 0x20000000,0x30000000,0x40000000,0x4000f000

    def execute(name, entry, arg=0, fail_at=0, retained=False):
        u = Uc(UC_ARCH_ARM,UC_MODE_THUMB)
        # Genuine WDK ARM CRT memory routines include NEON fast paths.
        u.reg_write(UC_ARM_REG_C1_C0_2,0x00f00000)
        u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
        u.mem_map(image.base,(image.size+4095)&~4095)
        u.mem_write(image.base,image.data[:image.headers])
        for va,_,raw,size in image.sections:
            if size:u.mem_write(image.base+va,image.data[raw:raw+size])
        u.mem_map(heap,0x02000000);u.mem_map(stack,0x20000);u.mem_map(hook,0x10000)
        services = {}
        for i,(iat,imp) in enumerate(imports):
            address = hook+i*16
            services[address] = imp
            u.mem_write(iat,struct.pack('<I',address|1))
            u.mem_write(address,b'\x70\x47')
        state = {'next':heap,'allocations':{},'pool_calls':0,'mutexes':set(),
                 'spins':set(),'srw':set(),'critical':{},'irql':0,'error':None}

        def callback(cpu,address,_,__):
            try:
                r = [cpu.reg_read(n) for n in regs]
                symbol = services[address]
                value = 0
                if symbol == 'GetProcessHeap':
                    value=1
                elif symbol == 'GetEnvironmentVariableW':
                    key = 'J250_STRICT_HARDWARE\0'.encode('utf-16le')
                    assert cpu.mem_read(r[0],len(key)) == key
                    value=0  # default environment: no strict override
                elif symbol == 'HeapAlloc':
                    assert state['irql']==0 and r[0]==1 and r[2]>0
                    value=(state['next']+15)&~15;state['next']=value+((r[2]+15)&~15)+16
                    assert state['next']<heap+0x02000000
                    state['allocations'][value]=r[2]
                    cpu.mem_write(value,bytes([0 if r[1]&8 else 0xcd])*r[2])
                elif symbol == 'HeapFree':
                    assert state['irql']==0 and r[0]==1
                    size=state['allocations'].pop(r[2]);cpu.mem_write(r[2],b'\xdd'*size);value=1
                elif symbol == 'AcquireSRWLockExclusive':
                    assert state['irql']==0 and r[0] not in state['srw']
                    state['srw'].add(r[0])
                elif symbol == 'ReleaseSRWLockExclusive':
                    assert state['irql']==0
                    state['srw'].remove(r[0])
                elif symbol == 'InitializeCriticalSectionEx':
                    assert state['irql']==0 and r[0] not in state['critical']
                    state['critical'][r[0]]=0;value=1
                elif symbol == 'EnterCriticalSection':
                    assert state['irql']==0 and r[0] in state['critical']
                    state['critical'][r[0]]+=1
                elif symbol == 'LeaveCriticalSection':
                    assert state['irql']==0 and state['critical'].get(r[0],0)>0
                    state['critical'][r[0]]-=1
                elif symbol == 'DeleteCriticalSection':
                    assert state['irql']==0 and state['critical'].get(r[0],-1)==0
                    del state['critical'][r[0]]
                elif symbol == 'ExAllocatePoolWithTag':
                    assert state['irql']==0,'Allocation outside PASSIVE_LEVEL'
                    state['pool_calls'] += 1
                    if state['pool_calls'] != fail_at:
                        assert r[1] > 0
                        value = (state['next']+4095)&~4095
                        state['next'] = value+((r[1]+4095)&~4095)+4096
                        assert state['next'] < heap+0x02000000
                        state['allocations'][value] = r[1]
                        cpu.mem_write(value,b'\xa5'*r[1])
                elif symbol == 'ExFreePoolWithTag':
                    assert state['irql']==0,'Free outside PASSIVE_LEVEL'
                    size = state['allocations'].pop(r[0])
                    cpu.mem_write(r[0],b'\xdd'*size)
                elif symbol == 'KeInitializeMutex':
                    assert r[0] not in state['mutexes']
                elif symbol == 'KeWaitForSingleObject':
                    assert state['irql']==0,'Blocking wait outside PASSIVE_LEVEL'
                    assert r[0] not in state['mutexes']
                    state['mutexes'].add(r[0])
                elif symbol == 'KeReleaseMutex':
                    assert state['irql']==0,'Mutex release outside PASSIVE_LEVEL'
                    state['mutexes'].remove(r[0]);value=1
                elif symbol == 'KeGetCurrentIrql':
                    value=state['irql']
                elif symbol == 'KeInitializeSpinLock':
                    assert r[0] not in state['spins']
                    cpu.mem_write(r[0],b'\0'*4)
                elif symbol == 'KeAcquireSpinLockRaiseToDpc':
                    assert state['irql']<=2,'DPC spin acquired at DIRQL'
                    assert r[0] not in state['spins'],'Recursive spin acquisition'
                    value=state['irql'];state['irql']=2;state['spins'].add(r[0])
                elif symbol == 'KeReleaseSpinLock':
                    assert state['irql']==2 and r[0] in state['spins']
                    assert r[1]<=2
                    state['spins'].remove(r[0]);state['irql']=r[1]
                elif symbol == 'KfRaiseIrql':
                    assert r[0]>=state['irql'] and r[0]<=31
                    value=state['irql'];state['irql']=r[0]
                elif symbol in ('KfLowerIrql','KeLowerIrql'):
                    assert r[0]<=state['irql']
                    state['irql']=r[0]
                elif symbol in ('memcpy','memmove'):
                    cpu.mem_write(r[0],bytes(cpu.mem_read(r[1],r[2])));value=r[0]
                elif symbol == 'memset':
                    cpu.mem_write(r[0],bytes([r[1]&255])*r[2]);value=r[0]
                else:
                    raise AssertionError('Unexpected NT service: '+symbol)
                cpu.reg_write(UC_ARM_REG_R0,value)
                cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
            except BaseException as error:
                state['error']=repr(error);cpu.emu_stop()

        u.hook_add(UC_HOOK_CODE,callback,begin=hook,end=hook+16*len(imports)-1)

        def call(symbol,value=0):
            u.reg_write(UC_ARM_REG_SP,stack+0x1f000)
            u.reg_write(UC_ARM_REG_LR,stop|1)
            u.reg_write(UC_ARM_REG_R0,value)
            try:
                u.emu_start(syms[symbol]|1,stop,timeout=50_000_000,count=50_000_000)
            except Exception as error:
                pc=u.reg_read(UC_ARM_REG_PC)
                nearest=max(((address,label) for label,address in syms.items() if address<=pc),default=(0,'?'))
                raise RuntimeError(f'ARM execution fault at {pc:#x}, nearest {nearest}: {error}') from error
            assert state['error'] is None,state['error']
            assert u.reg_read(UC_ARM_REG_PC)==stop,'ARM instruction/time budget exhausted'
            return u.reg_read(UC_ARM_REG_R0)&0xffffffff

        result = call(entry,arg)
        kernel_error=call('J250IntegrationError')
        assert result==0 and kernel_error==0,f'{name}: UMD assertion line {result}, KMD fixture line {kernel_error}'
        assertions=call('J250IntegrationAssertions')
        commands=call('J250IntegrationExecuted')
        assert not state['mutexes'],'Unbalanced modeled kernel mutex'
        assert not state['srw'] and not state['critical'],'Leaked modeled user synchronization'
        assert not state['spins'] and state['irql']==0,'Unbalanced spin lock / IRQL'
        if retained:assert state['allocations'],'Poisoned mappings must retain backing'
        else:assert not state['allocations'],state['allocations']
        item = {'case':name,'status':'PASS','assertions':assertions,
                'retained_pool_allocations':len(state['allocations']),'validated_commands_executed_by_CPU_model':commands}
        results.append(item)
        print(json.dumps(item),flush=True)

    execute('D3D11 RGBA8 clear and copy','J250IntegrationResources')
    execute('D3D11 BGRA8 clear and copy','J250IntegrationResources',1)
    execute('D3D11.1 DDI table, constant windows and overlapping copies','J250Integration11_1')
    report = {'status':'PASS','cases':results,'assertions':sum(x['assertions'] for x in results),
              'emulator':'Unicorn '+unicorn_version,'target':'ARMNT / genuine WDK 8.1',
              'nt_and_win32_services_modeled':sorted({x[1] for x in imports}),
              'binary_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),
              'source_sha256':{str(x.relative_to(ROOT.parent)):hashlib.sha256(x.read_bytes()).hexdigest() for x in sources},
              'windows_or_gpu_hardware_executed':False,
              'limitations':'Compiled development UMD, KMD, resource core and VM instructions execute together through genuine WDK 8.1 callbacks. Win32 heap/locks, NT pool/mutex/IRQL/spin services, runtime/VidMm policy, protected capture and MMU publication are models. Final typed GPU work uses a CPU reference worker. No live Windows scheduler or physical GPU is executed, and no D3D feature-level conformance is claimed.'}
    (args.out/'umd-kmd-integration-arm-tests.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({'status':report['status'],'cases':len(results),'assertions':report['assertions']},indent=2))


if __name__ == '__main__':
    main()
