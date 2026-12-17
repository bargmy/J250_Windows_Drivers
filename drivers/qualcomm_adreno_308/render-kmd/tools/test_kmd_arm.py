#!/usr/bin/env python3
"""Run compiled ARMNT KMD object, paging and rendering DDIs with modeled NT boundaries."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

from compile_wdk import ROOT, executable_path, flags, overlay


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
    sources = [ROOT/'src/j250_render_core.c',ROOT/'tests/pair_fixture.c',
               ROOT.parent/'vm/src/j250_vm.c',ROOT/'tests/test_kmd_arm.c']
    binary = out/'kmd-test-arm.dll'
    symbols = out/'kmd-test-arm.map'
    with tempfile.TemporaryDirectory(prefix='wdk-',dir=out) as temp:
        opts = flags(args.clang,args.wdk,overlay(args.wdk,Path(temp)))
        opts = [*opts,'-DJ250_PAIR_FIXTURE=1']
        if args.direct:
            opts.append('-DJ250_TEST_DIRECT_BLEND=1')
        objects = []
        for source in sources:
            obj = out/(source.stem+'.obj')
            subprocess.run([str(args.clang),*opts,'-c',str(source),'-o',str(obj)],check=True)
            objects.append(obj)
        libraries = args.wdk/'Lib/winv6.3/km/arm'
        subprocess.run([str(args.lld),'/machine:arm','/dll','/noentry','/nodefaultlib',
            '/subsystem:native,6.3','/osversion:6.3','/dynamicbase','/nxcompat','/Brepro',
            '/out:'+str(binary),'/map:'+str(symbols),
            *['/export:'+n for n in ['J250KmdTestObjects','J250KmdTestAllocationRollback',
                'J250KmdTestAdapterFailure','J250KmdTestDescriptors','J250KmdTestPaging',
                'J250KmdTestRendering','J250KmdTestAssertions']],
            *map(str,objects),str(libraries/'ntoskrnl.lib'),str(libraries/'hal.lib'),str(libraries/'libcntpr.lib'),
            str(libraries/'bufferoverflowfastfailk.lib')],check=True)
    syms = {name:int(addr,16) for name,addr in re.findall(
        r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s',symbols.read_text(),re.M)}
    return binary,syms,sources


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wdk',type=Path,required=True)
    p.add_argument('--clang',required=True)
    p.add_argument('--lld',required=True)
    p.add_argument('--python-path',type=Path)
    p.add_argument('--direct',action='store_true',help='Exercise ordered color/depth grouping')
    p.add_argument('--out',type=Path,default=ROOT/'verification/arm')
    args = p.parse_args()
    for name in ('wdk','out'):
        setattr(args,name,getattr(args,name).resolve())
    # lld selects its frontend from argv[0]; preserve the lld-link symlink name.
    for name in ('clang','lld'):
        setattr(args,name,executable_path(getattr(args,name)))
    if args.python_path:
        sys.path.insert(0,str(args.python_path.resolve()))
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
                 'spins':set(),'irql':0,'error':None}

        def callback(cpu,address,_,__):
            try:
                r = [cpu.reg_read(n) for n in regs]
                symbol = services[address]
                value = 0
                if symbol == 'ExAllocatePoolWithTag':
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
        assert result == 0,f'{name}: C assertion failed at source line {result}'
        assertions = call('J250KmdTestAssertions')
        assert not state['mutexes'],'Unbalanced modeled kernel mutex'
        assert not state['spins'] and state['irql']==0,'Unbalanced spin lock / IRQL'
        if retained:assert state['allocations'],'Poisoned mappings must retain backing'
        else:assert not state['allocations'],state['allocations']
        item = {'case':name,'status':'PASS','assertions':assertions,
                'retained_pool_allocations':len(state['allocations'])}
        results.append(item)
        print(json.dumps(item),flush=True)

    execute('device/context/shared-open/lifetime/read-only','J250KmdTestObjects')
    execute('standard descriptors and unavailable-aperture gate','J250KmdTestDescriptors')
    for n in (1,2,3):execute(f'adapter pool failure {n}','J250KmdTestAdapterFailure',fail_at=n)
    execute('allocation transaction pool rollback','J250KmdTestAllocationRollback',fail_at=5)
    execute('OS MDL aperture mapping/dummy replacement','J250KmdTestPaging')
    execute('poisoned VM retains allocations','J250KmdTestPaging',arg=1,retained=True)
    execute('hardware publisher leave failure retains mappings','J250KmdTestPaging',arg=2,retained=True)
    execute('render prepatch/patch/submit/fences/preemption/cancel','J250KmdTestRendering')
    execute('render fault/halt failure/TDR retention and restart','J250KmdTestRendering',arg=1)
    execute('render retains closed opens and destroyed allocations','J250KmdTestRendering',arg=2)
    execute('128 user jobs plus 130 reserved context barriers','J250KmdTestRendering',arg=3)
    execute('ordered context barriers/coalescing/preemption/faults','J250KmdTestRendering',arg=4)
    execute('missed completion notification recovered by fence query','J250KmdTestRendering',arg=5)
    execute('NullRendering/fence wrap/replay/private metadata rejection','J250KmdTestRendering',arg=6)
    execute('adapter reset retires the last OS submit after preemption','J250KmdTestRendering',arg=7)
    report = {'status':'PASS','cases':results,'assertions':sum(x['assertions'] for x in results),
              'emulator':'Unicorn '+unicorn_version,'target':'ARMNT / genuine WDK 8.1',
              'nt_services_modeled':sorted({x[1] for x in imports}),
              'binary_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),
              'source_sha256':{str(x.relative_to(ROOT.parent)):hashlib.sha256(x.read_bytes()).hexdigest() for x in sources},
              'windows_or_gpu_hardware_executed':False,
              'limitations':'Actual compiled bridge, core and VM instructions; NT pool/mutex/IRQL/spin locks, protected command capture, worker execution and hardware publish callbacks are explicit models. No live Windows scheduler, MMU or GPU was executed.'}
    (args.out/'kmd-arm-tests.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({'status':report['status'],'cases':len(results),'assertions':report['assertions']},indent=2))


if __name__ == '__main__':
    main()
