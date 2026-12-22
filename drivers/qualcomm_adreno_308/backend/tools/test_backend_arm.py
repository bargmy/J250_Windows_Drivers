#!/usr/bin/env python3
"""Execute ARM backend/VM/SMMU with explicit NT, KMD queue and DMA models."""
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from build_backend import ROOT, arguments, build, parser
sys.path.insert(0, str(ROOT.parent/'render-kmd/tools'))
from test_kmd_arm import Image

PROBE_STATUS, PROBE_FLAGS, MAP_FAIL, THREAD_FAIL, JOIN_STATUS, MDL_FAIL = range(6)
LOCKS, UNLOCKS, IO_MAPS, IO_UNMAPS, CACHE_CLEAN, CACHE_INVALIDATE = range(6,12)
MUTEX_DEPTH, POOL_COUNT, POOL_FREE, MDL_COUNT, MDL_FREE = range(12,17)
THREAD_COUNT, THREAD_CLOSE, STOP_AFTER_COMPLETE = range(17,20)


def main():
    p = parser()
    p.description = __doc__
    p.set_defaults(out=ROOT/'verification/arm')
    p.add_argument('--python-path', type=Path)
    args = arguments(p)
    if args.python_path:
        sys.path.insert(0, str(args.python_path.resolve()))
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, __version__ as unicorn_version
    from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3
    from unicorn.arm_const import UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_C1_C0_2, UC_ARM_REG_FPEXC
    binary, symbol_map, build_report = build(args, models=True)
    symbols = {name:int(address,16) for name,address in re.findall(
        r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s', symbol_map.read_text(), re.M)}
    image = Image(binary.read_bytes())
    imports = image.imports()
    regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
    heap, stack, hooks, stop = 0x20000000,0x30000000,0x50000000,0x5000f000
    results = []

    def execute(name, entry, argument=0, retained=False):
        table_bytes=(136 if args.wp81_render else 96)*4096
        u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.reg_write(UC_ARM_REG_C1_C0_2,0x00f00000)
        u.reg_write(UC_ARM_REG_FPEXC,0x40000000)
        u.mem_map(image.base,(image.size+4095)&~4095)
        u.mem_write(image.base,image.data[:image.headers])
        for va,_,raw,size in image.sections:
            if size:u.mem_write(image.base+va,image.data[raw:raw+size])
        u.mem_map(heap,0x04000000);u.mem_map(stack,0x20000);u.mem_map(hooks,0x10000)
        services = {}
        for i,(iat,symbol) in enumerate(imports):
            address=hooks+16*i;services[address]=symbol
            u.mem_write(iat,struct.pack('<I',address|1));u.mem_write(address,b'\x70\x47')
        services[symbols['ModelRegisterMemory']] = 'ModelRegisterMemory'
        services[symbols['ModelDma']] = 'ModelDma'
        state={'next':heap,'allocations':{},'mutexes':set(),'initialized_mutexes':set(),
               'events':{},'threads':{},'error':None,'mdl':{},'virtual':{},'device':{},
               'physical_cpu':{},'pins':{},'contiguous':{},'io':{},'ticks':0,
               'dma_calls':0,'dma_bytes':0,'cache_events':[],'joined':0,'terminated':0,
               'timer_resolution':0,'timer_requests':0}

        def word(address):return struct.unpack('<I',u.mem_read(address,4))[0]
        def put(address,value):u.mem_write(address,struct.pack('<I',value&0xffffffff))
        def ctl(index):return word(symbols['ModelControl']+4*index)
        def setctl(index,value):put(symbols['ModelControl']+4*index,value)
        def addctl(index):setctl(index,ctl(index)+1)
        def allocate(length,kind):
            assert 0<length<0x01000000
            address=(state['next']+4095)&~4095
            state['next']=address+((length+4095)&~4095)+4096
            assert state['next']<heap+0x04000000
            state['allocations'][address]=(length,kind)
            u.mem_write(address,b'\xa5'*length)
            return address
        def free(address,kind):
            length,actual=state['allocations'].pop(address)
            assert actual==kind,(kind,actual)
            u.mem_write(address,b'\xdd'*length)
        def mdl_info(address):
            assert address in state['mdl'],f'Unknown MDL {address:#x}'
            count=word(address+20);offset=word(address+24)
            assert not offset and count and not count&4095
            pages=count//4096
            return word(address+16),count,[word(address+28+4*i)*4096 for i in range(pages)]
        def register(cpu,pages):
            for i,physical in enumerate(pages):
                va=cpu+4096*i
                old=state['virtual'].get(va)
                assert old is None or old==physical
                state['virtual'][va]=physical
                state['physical_cpu'].setdefault(physical,va)
                state['device'].setdefault(physical,bytearray(u.mem_read(va,4096)))
        def pin_mdl(address,owned):
            cpu,count,_=mdl_info(address)
            for i in range(count//4096):
                physical=state['virtual'][cpu+4096*i]
                put(address+28+4*i,physical//4096)
                if owned:state['pins'][physical]=state['pins'].get(physical,0)+1

        def callback(cpu,address,_,__):
            if address not in services:return
            symbol=services[address]
            try:
                r=[cpu.reg_read(n) for n in regs]
                sp=cpu.reg_read(UC_ARM_REG_SP)
                value=0
                if symbol=='ExAllocatePoolWithTag':
                    assert r[0]==512,'Backend requires NonPagedPoolNx'
                    value=allocate(r[1],'pool');addctl(POOL_COUNT)
                elif symbol=='ExFreePoolWithTag':
                    free(r[0],'pool');addctl(POOL_FREE)
                elif symbol=='KeGetCurrentIrql':value=0
                elif symbol=='KeGetCurrentThread':value=0x70001000
                elif symbol=='KeSetPriorityThread':
                    assert r[0]==0x70001000 and r[1]==12
                    value=8
                elif symbol=='ExSetTimerResolution':
                    assert r[0] in (0,10000) and r[1] in (0,1)
                    if r[1]:
                        assert r[0]==10000 and state['timer_resolution']==0,'Missing or duplicated timer resolution request'
                    else:
                        assert r[0]==0 and state['timer_resolution']==10000,'Timer resolution restored outside backend teardown'
                    state['timer_resolution']=10000 if r[1] else 0
                    state['timer_requests']+=1
                elif symbol=='KeInitializeMutex':
                    assert r[0] not in state['initialized_mutexes'];state['initialized_mutexes'].add(r[0])
                elif symbol=='KeWaitForSingleObject':
                    if r[0] in state['initialized_mutexes']:
                        assert r[0] not in state['mutexes'],'Recursive GPU lock / reversed KMD lock ordering'
                        state['mutexes'].add(r[0]);setctl(MUTEX_DEPTH,len(state['mutexes']))
                    else:
                        assert state['events'].get(r[0]),'Unexpected blocking worker wait in single-work fixture'
                        state['events'][r[0]]=False
                elif symbol=='KeReleaseMutex':
                    state['mutexes'].remove(r[0]);setctl(MUTEX_DEPTH,len(state['mutexes']));value=1
                elif symbol=='KeInitializeEvent':
                    assert r[1]==1;state['events'][r[0]]=bool(r[2])
                elif symbol=='KeSetEvent':
                    assert r[0] in state['events'];state['events'][r[0]]=True;value=1
                elif symbol=='KeQueryInterruptTime':
                    state['ticks']+=10;value=state['ticks'];cpu.reg_write(UC_ARM_REG_R1,0)
                elif symbol=='MmAllocateContiguousMemorySpecifyCache':
                    # ARM ABI aligns each 64-bit PHYSICAL_ADDRESS to an even
                    # argument register pair; high/boundary/cache spill to SP.
                    assert r[0]==table_bytes and (r[2]|(r[3]<<32))==4096
                    assert word(sp)==0xffffffff and word(sp+4)==0
                    assert word(sp+8)==0 and word(sp+12)==0 and word(sp+16)==0
                    value=allocate(r[0],'contiguous')
                    state['contiguous'][value]=(r[0],0x90000000)
                elif symbol=='MmFreeContiguousMemorySpecifyCache':
                    assert r[1]==table_bytes and r[2]==0
                    assert word(symbols['ModelRegisters']+0x8020)==0xd8800000,'Freed a table while MMU root still reaches it'
                    state['contiguous'].pop(r[0]);free(r[0],'contiguous')
                elif symbol=='MmGetPhysicalAddress':
                    # This union return uses the genuine ARM hidden output
                    # pointer in r0; the explicit BaseAddress is in r1.
                    assert r[1] in state['contiguous'],f'Unexpected GetPhysicalAddress arguments {r}'
                    cpu.mem_write(r[0],struct.pack('<Q',state['contiguous'][r[1]][1]))
                elif symbol=='IoAllocateMdl':
                    addctl(MDL_COUNT)
                    if not ctl(MDL_FAIL):
                        assert r[0]&4095==0 and r[1]>0 and r[1]&4095==0
                        assert r[2]==0 and r[3]==0 and word(sp)==0
                        n=28+4*(r[1]//4096)
                        value=allocate(n,'mdl');state['mdl'][value]={'owned':False,'mapped':False}
                        cpu.mem_write(value,b'\0'*n)
                        cpu.mem_write(value+4,struct.pack('<HH',n&0xffff,0))
                        put(value+16,r[0]);put(value+20,r[1])
                elif symbol=='IoBuildPartialMdl':
                    src,dst,addr,length=r[:4]
                    offset=addr-word(src+16)
                    assert offset>=0 and length>0 and offset+length<=word(src+20)
                    assert not ((offset|length)&4095) and state['mdl'][src]['owned']
                    assert word(dst+16)==addr and word(dst+20)==length
                    cpu.mem_write(dst+28,bytes(cpu.mem_read(src+28+offset//1024,length//1024)))
                elif symbol=='IoFreeMdl':
                    assert not state['mdl'][r[0]]['owned'],'Freed independently locked MDL without unlock'
                    state['mdl'].pop(r[0]);free(r[0],'mdl');addctl(MDL_FREE)
                elif symbol=='MmProbeAndLockPages':
                    assert r[1]==0 and r[2]==2,'Probe must use KernelMode and IoModifyAccess'
                    assert not state['mdl'][r[0]]['owned']
                    flags=ctl(PROBE_FLAGS) or 2
                    owned=bool(flags&2 and not flags&(4|16))
                    pin_mdl(r[0],owned)
                    cpu.mem_write(r[0]+6,struct.pack('<H',flags))
                    state['mdl'][r[0]]['owned']=owned
                    if owned:addctl(LOCKS)
                elif symbol=='MmMapLockedPagesSpecifyCache':
                    assert r[1]==0 and r[2]==1 and r[3]==0 and word(sp)==0
                    assert state['mdl'][r[0]]['owned']
                    if not ctl(MAP_FAIL):
                        value=word(r[0]+16);put(r[0]+12,value)
                        flags=struct.unpack('<H',cpu.mem_read(r[0]+6,2))[0]|1
                        cpu.mem_write(r[0]+6,struct.pack('<H',flags));state['mdl'][r[0]]['mapped']=True
                elif symbol=='MmUnlockPages':
                    assert state['mdl'][r[0]]['owned'],'Tried unlocking failed-probe / borrowed / nonpaged / partial MDL'
                    _,_,pages=mdl_info(r[0])
                    for physical in pages:
                        assert state['pins'][physical]>0;state['pins'][physical]-=1
                    state['mdl'][r[0]]['owned']=False;addctl(UNLOCKS)
                    flags=struct.unpack('<H',cpu.mem_read(r[0]+6,2))[0]&~3
                    cpu.mem_write(r[0]+6,struct.pack('<H',flags))
                elif symbol=='MmMapIoSpace':
                    physical=r[0]|(r[1]<<32)
                    assert physical==0xa2000000 and r[2]==4096 and r[3]==1
                    value=allocate(4096,'io');state['io'][value]=physical
                    cpu.mem_write(value,b'\0'*4096);register(value,[physical]);addctl(IO_MAPS)
                elif symbol=='MmUnmapIoSpace':
                    assert r[1]==4096
                    physical=state['io'].pop(r[0]);assert state['pins'].get(physical,0)==0
                    state['virtual'].pop(r[0]);free(r[0],'io');addctl(IO_UNMAPS)
                elif symbol=='KeFlushIoBuffers':
                    assert r[1] in (0,1) and r[2]==1
                    va,length,pages=mdl_info(r[0])
                    assert state['mdl'][r[0]]['owned']
                    for i,physical in enumerate(pages):
                        assert state['pins'][physical]>0
                        if r[1]:cpu.mem_write(va+i*4096,bytes(state['device'][physical]))
                        else:state['device'][physical][:]=cpu.mem_read(va+i*4096,4096)
                    addctl(CACHE_INVALIDATE if r[1] else CACHE_CLEAN)
                    state['cache_events'].append('invalidate' if r[1] else 'clean')
                elif symbol=='PsCreateSystemThread':
                    assert r[3]==0 and word(r[2]+12)&0x200 and word(sp)==0
                    if ctl(THREAD_FAIL):value=0xc000009a
                    else:
                        addctl(THREAD_COUNT);handle=0x55500000+4*ctl(THREAD_COUNT)
                        state['threads'][handle]={'start':word(sp+4),'context':word(sp+8),'joined':False}
                        assert state['threads'][handle]['start'] and state['threads'][handle]['context']
                        put(r[0],handle)
                elif symbol=='ZwWaitForSingleObject':
                    assert r[0] in state['threads'] and r[1]==0
                    assert struct.unpack('<q',cpu.mem_read(r[2],8))[0]==-20000000
                    value=ctl(JOIN_STATUS)
                    if value==0:state['threads'][r[0]]['joined']=True;state['joined']+=1
                elif symbol=='ZwClose':
                    assert state['threads'][r[0]]['joined'],'Closed an unjoined backend worker'
                    state['threads'].pop(r[0]);addctl(THREAD_CLOSE)
                elif symbol=='PsTerminateSystemThread':
                    assert r[0]==0 and not state['mutexes'];state['terminated']+=1
                elif symbol=='ModelRegisterMemory':
                    pages=[word(r[1]+4*i) for i in range(r[2])];register(r[0],pages)
                elif symbol=='ModelDma':
                    source,destination,length,fill=r;color=word(sp)
                    assert 0<length<=4096 and length&3==0 and fill in (0,1)
                    dp=destination&~4095;do=destination&4095
                    assert do+length<=4096 and state['pins'].get(dp,0)>0
                    if fill:data=struct.pack('<I',color)*(length//4)
                    else:
                        spage=source&~4095;so=source&4095
                        assert so+length<=4096 and state['pins'].get(spage,0)>0
                        data=bytes(state['device'][spage][so:so+length])
                    state['device'][dp][do:do+length]=data
                    state['dma_calls']+=1;state['dma_bytes']+=length
                else:raise AssertionError('Unexpected boundary: '+symbol)
                cpu.reg_write(UC_ARM_REG_R0,value&0xffffffff)
                cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))
            except BaseException as error:
                state['error']=f'{symbol}: {error!r}';cpu.emu_stop()

        u.hook_add(UC_HOOK_CODE,callback,begin=hooks,end=hooks+16*len(imports)-1)
        for symbol in ('ModelRegisterMemory','ModelDma'):
            u.hook_add(UC_HOOK_CODE,callback,begin=symbols[symbol],end=symbols[symbol])

        def call(symbol,arg=0):
            u.reg_write(UC_ARM_REG_SP,stack+0x1f000);u.reg_write(UC_ARM_REG_LR,stop|1);u.reg_write(UC_ARM_REG_R0,arg)
            try:u.emu_start(symbols[symbol]|1,stop,timeout=50_000_000,count=50_000_000)
            except Exception as error:
                pc=u.reg_read(UC_ARM_REG_PC)
                nearest=max(((a,n) for n,a in symbols.items() if a<=pc),default=(0,'?'))
                raise RuntimeError(f'ARM fault PC={pc:#x} near {nearest}: {error}') from error
            assert state['error'] is None,state['error']
            assert u.reg_read(UC_ARM_REG_PC)==stop,'ARM budget exhausted'
            return u.reg_read(UC_ARM_REG_R0)&0xffffffff

        result=call(entry,argument)
        assert result==0,f'{name}: C assertion failed on line {result}'
        assertions=call('J250BackendTestAssertions')
        assert not state['mutexes'] and not state['threads'],'Unbalanced mutex or unjoined worker'
        assert state['timer_resolution']==(10000 if retained else 0),(
            'Retained backend lost its timer resolution request' if retained else 'Leaked backend timer resolution request')
        if retained:
            assert state['allocations'] and any(state['pins'].values()) and state['contiguous'] and state['io']
        else:
            assert not state['allocations'] and not state['mdl'] and not state['contiguous'] and not state['io']
            assert not any(state['pins'].values()),'Leaked independent physical page pin'
        item={'case':name,'status':'PASS','assertions':assertions,'modeled_DMA_bytes':state['dma_bytes'],
              'modeled_DMA_page_operations':state['dma_calls'],'independent_pin_locks':ctl(LOCKS),
              'independent_pin_unlocks':ctl(UNLOCKS),'cache_clean_calls':ctl(CACHE_CLEAN),
              'cache_invalidate_calls':ctl(CACHE_INVALIDATE),'retained_allocations':len(state['allocations']),
              'retained_physical_pages':sum(state['pins'].values()),'joined_workers':state['joined'],
              'timer_resolution_requests':state['timer_requests']}
        results.append(item);print(json.dumps(item),flush=True)

    execute('IRQ gate, real root switch, context barrier and worker restart','J250BackendTestLifecycle')
    execute('independent OS MDL pins, dummy reuse and transactional map collision','J250BackendTestPins')
    execute('typed buffer/texture transfers, exact alpha, R16 and cache ordering','J250BackendTestTransfers')
    cases=['probe failure/IO/nonpaged/partial/PFN/mapping rejection',
           'timeout and positive noncompletion wait retain live worker',
           'failed quiescence retains new independent pin and tables',
           'failed restart after published map retains pin and halt',
           'failed GPU DMA never falls through to CPU copy or completion',
           'poisoned original-root detach permanently retains dummy and tables',
           'busy KMD destruction retains lease and roots',
           'failed lease release keeps all storage until retry succeeds',
           'snapshot/PFN mismatch prevents any GPU or CPU writes']
    for mode,name in enumerate(cases):execute(name,'J250BackendTestFailures',mode,retained=mode==5)
    sources=dict(build_report['source_sha256'])
    for file in [ROOT/'windows/j250_wddm_backend.c',ROOT/'windows/j250_wddm_backend.h',Path(__file__)]:
        sources[str(file.relative_to(ROOT.parent))]=hashlib.sha256(file.read_bytes()).hexdigest()
    report={'status':'PASS','target':'ARMNT / genuine WDK 8.1','emulator':'Unicorn '+unicorn_version,
            'cases':results,'assertions':sum(x['assertions'] for x in results),
            'DLL_sha256':hashlib.sha256(binary.read_bytes()).hexdigest(),'source_sha256':sources,
            'modeled_NT_services':sorted(x[1] for x in imports),
            'actual_instructions':['hardware backend C','VM tables and ownership','SMMU root switch/publish/detach','worker dispatch path'],
            'explicit_models':['NT memory/MDL lifetime and cache services','thread create/join and mutex primitives',
                               'KMD queue/snapshots/notifications','GPU raw32 DMA and quiesce/restart',
                               'SMMU MMIO register readback'],
            'cache_model':'Separate CPU and device byte stores; only explicit clean/invalidate callbacks synchronize them.',
            'live_Windows_kernel_or_GPU_executed':False}
    (args.out/'backend-arm-tests.json').write_text(json.dumps(report,indent=2)+'\n')
    print(json.dumps({'status':report['status'],'cases':len(results),'assertions':report['assertions']},indent=2))


if __name__=='__main__':main()
