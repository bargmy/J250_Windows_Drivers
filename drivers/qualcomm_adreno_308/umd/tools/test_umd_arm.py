#!/usr/bin/env python3
"""Execute real ARMNT UMD machine code with explicit Win32/runtime models."""
import hashlib
import json
from pathlib import Path
import re
import struct
import sys

from build_umd import ROOT, arguments, build, parser


class Image:
    def __init__(self, data):
        self.data = data
        if data[:2] != b'MZ':
            raise ValueError('not PE')
        pe = self.word(0x3c)
        assert data[pe:pe+4] == b'PE\0\0'
        assert self.unpack('<H', pe+4)[0] == 0x1c4
        count = self.unpack('<H', pe+6)[0]
        optsize = self.unpack('<H', pe+20)[0]
        self.opt = pe+24
        assert self.unpack('<H', self.opt)[0] == 0x10b
        self.base = self.word(self.opt+28)
        self.size = self.word(self.opt+56)
        self.headers = self.word(self.opt+60)
        self.sections = []
        for i in range(count):
            length, va, rawsize, raw = self.unpack('<IIII', self.opt+optsize+i*40+8)
            self.sections.append((va, length, raw, rawsize))

    def unpack(self, fmt, offset):
        size = struct.calcsize(fmt)
        assert 0 <= offset <= len(self.data)-size
        return struct.unpack_from(fmt, self.data, offset)

    def word(self, offset):
        return self.unpack('<I', offset)[0]

    def offset(self, rva, size=1):
        if 0 <= rva <= self.headers-size:
            return rva
        for va, _, raw, length in self.sections:
            if va <= rva and rva-va <= length-size:
                return raw+rva-va
        raise ValueError(f'RVA outside image: {rva:#x}')

    def read(self, rva, fmt):
        return self.unpack(fmt, self.offset(rva, struct.calcsize(fmt)))

    def string(self, rva):
        start = self.offset(rva)
        end = self.data.find(b'\0', start, min(start+1024, len(self.data)))
        assert end >= start
        self.offset(rva, end-start+1)
        return self.data[start:end].decode('ascii')

    def imports(self):
        rva, size = self.unpack('<II', self.opt+104)
        result = []
        for n in range(size//20):
            ilt, _, _, name, iat = self.read(rva+n*20, '<IIIII')
            if not (ilt or name or iat):
                break
            for i in range(4096):
                target = self.read((ilt or iat)+4*i, '<I')[0]
                if not target:
                    break
                assert not target & 0x80000000
                result.append((self.base+iat+4*i, self.string(name), self.string(target+2)))
        return result


def main():
    p = parser()
    p.description = __doc__
    p.set_defaults(out=ROOT/'verification/arm')
    p.add_argument('--python-path', type=Path)
    p.add_argument('--shader-model', action='store_true',
                   help='Exercise real shader DDIs/decoder/constant preparation with an explicit compiler ownership model.')
    args = arguments(p)
    if args.compiler_lib:
        raise ValueError('This Win32 model harness does not load the real compiler DLL. Use the compiler runtime verification separately.')
    if args.shader_model and args.out == ROOT/'verification/arm':
        args.out = ROOT/'verification/shader-arm'
    if args.python_path:
        sys.path.insert(0, str(args.python_path.resolve()))
    from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_HOOK_CODE, __version__ as unicorn_version
    from unicorn.arm_const import (UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                                   UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC)
    dll, symbols, build_report = build(args, tests=True, shader_model=args.shader_model)
    syms = {name: int(address, 16) for name, address in re.findall(
        r'^\s*[0-9a-fA-F]{4}:[0-9a-fA-F]{8}\s+(\S+)\s+([0-9a-fA-F]{16})\s', symbols.read_text(), re.M)}
    image = Image(dll.read_bytes())
    imports = image.imports()
    results = []
    regs = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]
    heap, stack, hook, stop = 0x20000000, 0x30000000, 0x40000000, 0x4000f000

    cases = ['J250UmdTestLifecycle', 'J250UmdTestResources', 'J250UmdTestCopies', 'J250UmdTestFailures']
    if args.shader_model:
        cases += ['J250UmdTestShaderObjects', 'J250UmdTestShaderConstants', 'J250UmdTestShaderFailures']
    for name in cases:
        u = Uc(UC_ARCH_ARM, UC_MODE_THUMB)
        u.mem_map(image.base, (image.size+4095) & ~4095)
        u.mem_write(image.base, image.data[:image.headers])
        for va, _, raw, size in image.sections:
            if size:
                u.mem_write(image.base+va, image.data[raw:raw+size])
        u.mem_map(heap, 0x02000000)
        u.mem_map(stack, 0x20000)
        u.mem_map(hook, 0x10000)
        services = {}
        for i, (iat, module, imp) in enumerate(imports):
            assert module.lower() == 'kernel32.dll', module
            address = hook+i*16
            services[address] = imp
            u.mem_write(address, b'\x70\x47')
            u.mem_write(iat, struct.pack('<I', address | 1))
        cursor, allocated, locks, critical, calls = heap, {}, {}, {}, {}
        max_live = 0
        reached_stop = False

        def service(machine, address, size, data):
            nonlocal cursor, max_live, reached_stop
            if address == stop:
                reached_stop = True
                machine.emu_stop()
                return
            if address not in services:
                return
            imp = services[address]
            calls[imp] = calls.get(imp, 0)+1
            a = [machine.reg_read(reg) for reg in regs]
            result = 0
            if imp == 'GetProcessHeap':
                result = 1
            elif imp == 'HeapAlloc':
                assert a[0] == 1 and 0 < a[2] <= 0x08000000
                fail = syms['J250TestHeapFailNext']
                if struct.unpack('<I', machine.mem_read(fail, 4))[0]:
                    machine.mem_write(fail, b'\0'*4)
                else:
                    size = (a[2]+15) & ~15
                    assert cursor+size < heap+0x02000000
                    result = cursor
                    cursor += size+16
                    allocated[result] = size
                    machine.mem_write(result, bytes([0 if a[1] & 8 else 0xcd])*size)
                    max_live = max(max_live, len(allocated))
            elif imp == 'HeapFree':
                assert a[0] == 1 and a[2] in allocated, (imp, a, allocated)
                size = allocated.pop(a[2])
                machine.mem_write(a[2], b'\xdd'*size)
                result = 1
            elif imp == 'AcquireSRWLockExclusive':
                assert not locks.get(a[0], False), 'registry lock held across callback'
                locks[a[0]] = True
            elif imp == 'ReleaseSRWLockExclusive':
                assert locks.get(a[0], False)
                locks[a[0]] = False
            elif imp == 'InitializeCriticalSectionEx':
                assert a[0] not in critical
                critical[a[0]] = 0
                result = 1
            elif imp == 'EnterCriticalSection':
                assert a[0] in critical
                critical[a[0]] += 1
            elif imp == 'LeaveCriticalSection':
                assert critical.get(a[0], 0) > 0
                critical[a[0]] -= 1
            elif imp == 'DeleteCriticalSection':
                assert critical.get(a[0], -1) == 0
                del critical[a[0]]
            else:
                raise RuntimeError('unmodeled import '+imp)
            machine.reg_write(UC_ARM_REG_R0, result)
            machine.reg_write(UC_ARM_REG_PC, machine.reg_read(UC_ARM_REG_LR))

        u.hook_add(UC_HOOK_CODE, service)

        def invoke(symbol):
            nonlocal reached_stop
            reached_stop = False
            u.reg_write(UC_ARM_REG_SP, stack+0x1fff0)
            u.reg_write(UC_ARM_REG_LR, stop | 1)
            u.reg_write(UC_ARM_REG_R0, 0)
            u.emu_start(syms[symbol] | 1, stop+2, count=20_000_000)
            if not reached_stop:
                raise RuntimeError(f'{symbol}: instruction budget exceeded at {u.reg_read(UC_ARM_REG_PC):#x}')
            return u.reg_read(UC_ARM_REG_R0)

        line = invoke(name)
        if line:
            source_name = 'test_umd_shader_arm.c' if 'Shader' in name else 'test_umd_arm.c'
            source = (ROOT/'tests'/source_name).read_text().splitlines()
            raise AssertionError(f'{name}: assertion failed at source line {line}: {source[line-1]}')
        count = invoke('J250UmdTestAssertions')
        assert not allocated, f'{name}: leaked modeled heap allocations: {allocated}'
        assert not critical and not any(locks.values()), f'{name}: leaked synchronization state'
        result = {'case': name, 'assertions': count, 'kernel32_model_calls': calls,
                  'peak_live_heap_allocations': max_live, 'leaked_heap_allocations': 0}
        results.append(result)
        print(f'{name}: {count} assertions, no heap or lock leaks')

    report = {'target': 'real production ARMNT UMD objects under Unicorn '+unicorn_version,
              'genuine_WDK_8_1_DDI_headers': True, 'cases': results,
              'total_assertions': sum(x['assertions'] for x in results),
              'imports': sorted({name for _, _, name in imports}),
              'production_sources': build_report['sources'],
              'harness_dll_sha256': hashlib.sha256(dll.read_bytes()).hexdigest(),
              'modeled': ['kernel32 heap/locks', 'D3D runtime callbacks', 'VidMm allocations',
                          'synchronous typed copy/fill execution']+
                         (['compiler DLL ownership and result metadata (no Mesa compilation in this harness)'] if args.shader_model else []),
              'shader_DDIs_and_frontend_executed': args.shader_model,
              'Mesa_compiler_executed_in_this_harness': False,
              'windows_runtime_or_physical_GPU_executed': False,
              'D3D_feature_level_or_conformance_claimed': False}
    (args.out/'umd-arm-tests.json').write_text(json.dumps(report, indent=2)+'\n')
    print(json.dumps({'cases': len(results), 'assertions': report['total_assertions']}, indent=2))


if __name__ == '__main__':
    main()
