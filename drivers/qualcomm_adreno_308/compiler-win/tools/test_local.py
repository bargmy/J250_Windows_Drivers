#!/usr/bin/env python3
"""Execute the genuine ARM compiler with explicit single-thread CRT/Win32 models.
No compiler entry point is replaced. Native output must equal the host Mesa run.
This does not execute vendor CRT, Windows, Direct3D runtime, or GPU hardware.
SPDX-License-Identifier: MIT
"""
import argparse,ctypes,functools,hashlib,json,math,re,struct,sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT.parent/'project/windows/tools'))
from pe_image import PE
from metadata import ARM_RESULT_BYTES,PAYLOAD_WORDS,decode

class ArmCompilerMachine:
    def __init__(self,python_path=None):
        if python_path:sys.path.insert(0,str(python_path))
        from unicorn import Uc,UC_ARCH_ARM,UC_MODE_THUMB,UC_HOOK_CODE
        from unicorn import arm_const as A
        self.A=A;self.u=Uc(UC_ARCH_ARM,UC_MODE_THUMB)
        self.u.reg_write(A.UC_ARM_REG_C1_C0_2,0x00f00000)
        self.u.reg_write(A.UC_ARM_REG_FPEXC,0x40000000)
        self.heap=0x20000000;self.heap_end=0x28000000;self.cursor=self.heap
        self.stack=0x30000000;self.hooks=0x40000000;self.stop=self.hooks+0xfff0
        self.qsort_return=self.hooks+0xff00;self.once_return=self.hooks+0xff10
        self.u.mem_map(self.heap,self.heap_end-self.heap)
        self.u.mem_map(self.stack,0x100000);self.u.mem_map(self.hooks,0x10000)
        self.teb=0x50000000;self.u.mem_map(self.teb,0x10000);self.tls_index=0
        self.u.cpr_write(15,0,13,0,2,0,False,self.teb)
        self.u.cpr_write(15,0,13,0,3,0,False,self.teb)
        self.u.mem_write(self.teb+0x2c,struct.pack('<I',self.teb+0x100))
        self.services={};self.exports={};self.images={};self.allocations={};self.calls={}
        self.critical={};self.locks={};self.sorts=[];self.onces=[];self.reached_stop=False
        self.exit_callbacks=[];self.log=[];self.peak_allocations=0
        self.heap_allocations=set()
        self.controlfp=0;self.errno=self.allocate(4);self.iob=self.allocate(32*20)
        self.libc=ctypes.CDLL('ucrtbase.dll');self.libm=ctypes.CDLL('ucrtbase.dll')
        self.libc.strtod.argtypes=[ctypes.c_char_p,ctypes.POINTER(ctypes.c_void_p)]
        self.libc.strtod.restype=ctypes.c_double
        self.u.hook_add(UC_HOOK_CODE,self._service,begin=self.hooks,end=self.hooks+0xffff)
    def reg(self,n):return self.u.reg_read(getattr(self.A,'UC_ARM_REG_R'+str(n)))
    def setreg(self,n,value):self.u.reg_write(getattr(self.A,'UC_ARM_REG_R'+str(n)),value&0xffffffff)
    def word(self,address):return struct.unpack('<I',self.u.mem_read(address,4))[0]
    def put(self,address,value):self.u.mem_write(address,struct.pack('<I',value&0xffffffff))
    def cstring(self,address,maximum=4*1024*1024):
        if not address:return b''
        output=bytearray()
        while len(output)<maximum:
            chunk=bytes(self.u.mem_read(address+len(output),min(256,maximum-len(output))))
            end=chunk.find(b'\0')
            if end>=0:return bytes(output)+chunk[:end]
            output.extend(chunk)
        raise RuntimeError('unterminated modeled C string')
    def allocate(self,size,zero=True):
        size=max(size,1);assert size<32*1024*1024
        pointer=(self.cursor+15)&~15;self.cursor=pointer+((size+15)&~15)+16
        assert self.cursor<self.heap_end,'modeled heap exhausted'
        self.allocations[pointer]=size
        self.u.mem_write(pointer,bytes([0 if zero else 0xcd])*size)
        self.peak_allocations=max(self.peak_allocations,len(self.allocations))
        return pointer
    def free(self,pointer):
        if pointer:
            size=self.allocations.pop(pointer)
            self.u.mem_write(pointer,b'\xdd'*size)
    def import_address(self,module,name):
        key=(module.lower(),name)
        if key in self.exports:return self.exports[key]
        if name=='_iob':return self.iob
        for address,symbol in self.services.items():
            if symbol==key:return address|1
        address=self.hooks+len(self.services)*16
        assert address<self.hooks+0xf000
        self.services[address]=key;self.u.mem_write(address,b'\x70\x47')
        return address|1
    def load(self,path):
        path=Path(path);pe=PE(path.read_bytes());assert pe.machine==0x1c4
        base=pe.u32(pe.opt+28);size=pe.u32(pe.opt+56)
        self.u.mem_map(base,(size+4095)&~4095)
        self.u.mem_write(base,pe.data[:pe.headers])
        for va,vs,raw,rs in pe.sections:
            if rs:self.u.mem_write(base+va,pe.data[raw:raw+rs])
        tls,tls_size=pe.directory(9)
        if tls:
            start,end,index,callbacks,zero,flags=pe.read_rva(tls,'<IIIIII')
            storage=self.allocate(end-start+zero)
            if end>start:self.u.mem_write(storage,bytes(self.u.mem_read(start,end-start)))
            self.put(index,self.tls_index);self.put(self.teb+0x100+4*self.tls_index,storage)
            self.tls_index+=1
        rva,ds=pe.directory(0)
        nn=0
        if rva:
            _,_,_,_,_,ob,nf,nn,funcs,names,ords=pe.read_rva(rva,'<IIHHIIIIIII')
        for i in range(nn):
            name=pe.cstring(pe.read_rva(names+4*i,'<I')[0]);idx=pe.read_rva(ords+2*i,'<H')[0]
            target=pe.read_rva(funcs+4*idx,'<I')[0]
            assert not rva<=target<rva+ds
            self.exports[(path.name.lower(),name)]=base+target
        rva,ds=pe.directory(1)
        for i in range(ds//20):
            ilt,_,_,name,iat=pe.read_rva(rva+20*i,'<IIIII')
            if not (ilt or name or iat):break
            module=pe.cstring(name)
            for j in range(65536):
                target=pe.read_rva((ilt or iat)+4*j,'<I')[0]
                if not target:break
                assert not target&0x80000000
                imp=pe.cstring(target+2)
                self.put(base+iat+4*j,self.import_address(module,imp))
        self.images[path.name.lower()]=(pe,base)
        return self.exports
    def initialize(self,module):
        pe,base=self.images[module.lower()];entry=pe.u32(pe.opt+16)
        if entry:assert self.invoke_address(base+entry,[base,1,0])==1
    def detach(self,module):
        pe,base=self.images[module.lower()];entry=pe.u32(pe.opt+16)
        if entry:assert self.invoke_address(base+entry,[base,0,0])==1
    def invoke(self,module,symbol,args=(),budget=100_000_000):
        address=self.exports[(module.lower(),symbol)]
        return self.invoke_address(address,args,budget)
    def invoke_address(self,address,args=(),budget=100_000_000):
        self.reached_stop=False
        sp=self.stack+0xffff0;self.u.reg_write(self.A.UC_ARM_REG_SP,sp)
        self.u.reg_write(self.A.UC_ARM_REG_LR,self.stop|1)
        for i in range(4):self.setreg(i,args[i] if i<len(args) else 0)
        for i,value in enumerate(args[4:]):self.put(sp+4*i,value)
        self.u.emu_start(address|1,self.stop+2,count=budget)
        if not self.reached_stop:raise RuntimeError(f'instruction budget exceeded at {self.u.reg_read(self.A.UC_ARM_REG_PC):#x}')
        return self.reg(0)
    def _finish(self,value=0):
        self.setreg(0,value);self.u.reg_write(self.A.UC_ARM_REG_PC,self.u.reg_read(self.A.UC_ARM_REG_LR))
    def _qsort_next(self):
        q=self.sorts[-1]
        while q['i']<q['count']-1:
            if q['j']<q['count']:
                pointers=[q['base']+q['j']*q['size'],q['base']+q['minimum']*q['size']]
                args=([q['context']]+pointers) if q['secure'] else pointers
                for i,arg in enumerate(args):self.setreg(i,arg)
                self.u.reg_write(self.A.UC_ARM_REG_LR,self.qsort_return|1)
                self.u.reg_write(self.A.UC_ARM_REG_PC,q['callback']|1)
                return
            if q['minimum']!=q['i']:
                x=q['base']+q['i']*q['size'];y=q['base']+q['minimum']*q['size']
                saved=bytes(self.u.mem_read(x,q['size']))
                self.u.mem_write(x,bytes(self.u.mem_read(y,q['size'])));self.u.mem_write(y,saved)
            q['i']+=1;q['minimum']=q['i'];q['j']=q['i']+1
        self.sorts.pop();self.u.reg_write(self.A.UC_ARM_REG_LR,q['return']);self._finish()
    def _format(self,format_pointer,va):
        text=self.cstring(format_pointer).decode('latin1');index=0;result=[]
        def argument(bits=32):
            nonlocal va
            if bits==64:va=(va+7)&~7
            value=int.from_bytes(self.u.mem_read(va,bits//8),'little');va+=bits//8;return value
        pattern=re.compile(r'%([-+ #0]*)(\*|\d+)?(?:\.(\*|\d+))?(I64|ll|hh|h|l|z|t|j)?([diuoxXfFeEgGaAcsp%])')
        while index<len(text):
            if text[index]!='%':result.append(text[index]);index+=1;continue
            m=pattern.match(text,index)
            if not m:raise RuntimeError('Unsupported actual CRT format '+repr(text))
            flags,width,precision,length,kind=m.groups();index=m.end()
            if kind=='%':result.append('%');continue
            width=argument() if width=='*' else int(width or 0)
            precision=argument() if precision=='*' else (int(precision) if precision is not None else None)
            bits=64 if length in ('I64','ll','j') or kind in 'fFeEgGaA' else 32
            value=argument(bits)
            if kind=='s':piece=self.cstring(value).decode('latin1');piece=piece if precision is None else piece[:precision]
            elif kind=='c':piece=chr(value&255)
            elif kind=='p':piece=f'{value:08X}'
            elif kind in 'fFeEgGaA':
                number=struct.unpack('<d',struct.pack('<Q',value))[0]
                if kind in 'aA':piece=number.hex();piece=piece.upper() if kind=='A' else piece
                else:piece=format(number,'.'+str(6 if precision is None else precision)+kind)
            else:
                if kind in 'di' and value&(1<<(bits-1)):value-=1<<bits
                piece=str(value) if kind in 'diu' else format(value,{'o':'o','x':'x','X':'X'}[kind])
                if precision is not None:piece=piece.zfill(precision)
                if value>=0 and kind in 'di' and '+' in flags:piece='+'+piece
            if width:piece=piece.ljust(width) if '-' in flags else piece.rjust(width,'0' if '0' in flags else ' ')
            result.append(piece)
        return ''.join(result).encode('latin1')
    def _math(self,name):
        float_names={'ceilf','cosf','exp2f','fabsf','floorf','fmaf','fmaxf','fminf','log2f','powf','rintf','sinf','sqrtf','truncf','lrintf','llrintf','roundf','_copysignf'}
        isfloat=name in float_names;actual='copysignf' if name=='_copysignf' else name
        count=3 if name in ('fma','fmaf') else 2 if name in ('fmin','fmax','fminf','fmaxf','pow','powf','_copysignf') else 1
        ctype=ctypes.c_float if isfloat else ctypes.c_double;format='f' if isfloat else 'd'
        values=[]
        for i in range(count):
            bits=self.u.reg_read(getattr(self.A,('UC_ARM_REG_S' if isfloat else 'UC_ARM_REG_D')+str(i)))
            values.append(struct.unpack('<'+format,bits.to_bytes(4 if isfloat else 8,'little'))[0])
        function=getattr(self.libm,actual);function.argtypes=[ctype]*count
        function.restype=ctypes.c_longlong if name=='llrintf' else ctypes.c_long if name=='lrintf' else ctype
        value=function(*values)
        if name in ('lrintf','llrintf'):
            self.setreg(0,value)
            if name=='llrintf':self.setreg(1,value>>32)
        else:self.u.reg_write(self.A.UC_ARM_REG_S0 if isfloat else self.A.UC_ARM_REG_D0,int.from_bytes(struct.pack('<'+format,value),'little'))
        self.u.reg_write(self.A.UC_ARM_REG_PC,self.u.reg_read(self.A.UC_ARM_REG_LR))
    def _service(self,u,address,size,data):
        if address==self.stop:self.reached_stop=True;u.emu_stop();return
        if address==self.qsort_return:
            q=self.sorts[-1]
            if self.reg(0)&0x80000000:q['minimum']=q['j']
            q['j']+=1;self._qsort_next();return
        if address==self.once_return:
            q=self.onces.pop();ok=self.reg(0)
            if ok:self.put(q['once'],2)
            u.reg_write(self.A.UC_ARM_REG_LR,q['return']);self._finish(ok);return
        if address not in self.services:raise RuntimeError(f'Unknown hook address {address:#x}')
        module,name=self.services[address];self.calls[name]=self.calls.get(name,0)+1
        a=[self.reg(i) for i in range(4)];result=0;sp=u.reg_read(self.A.UC_ARM_REG_SP)
        if name in ('malloc','calloc','_aligned_malloc'):
            result=self.allocate(a[0]*a[1] if name=='calloc' else a[0],name=='calloc')
        elif name in ('free','_aligned_free'):self.free(a[0])
        elif name=='GetProcessHeap':result=1
        elif name=='HeapAlloc':
            assert a[0]==1
            result=self.allocate(a[2],bool(a[1]&8));self.heap_allocations.add(result)
        elif name=='HeapFree':
            assert a[0]==1 and a[2] in self.heap_allocations
            self.heap_allocations.remove(a[2]);self.free(a[2]);result=1
        elif name=='realloc':
            result=self.allocate(a[1],False)
            if a[0]:u.mem_write(result,bytes(u.mem_read(a[0],min(a[1],self.allocations[a[0]]))));self.free(a[0])
        elif name in ('memcpy','memmove'):
            if a[2]:u.mem_write(a[0],bytes(u.mem_read(a[1],a[2])))
            result=a[0]
        elif name=='memset':
            if a[2]:u.mem_write(a[0],bytes([a[1]&255])*a[2])
            result=a[0]
        elif name=='memcmp':
            x=bytes(u.mem_read(a[0],a[2]));y=bytes(u.mem_read(a[1],a[2]));result=(x>y)-(x<y)
        elif name=='memchr':
            p=bytes(u.mem_read(a[0],a[2])).find(bytes([a[1]&255]));result=a[0]+p if p>=0 else 0
        elif name=='strlen':result=len(self.cstring(a[0]))
        elif name in ('strcmp','strncmp','_stricmp'):
            x=self.cstring(a[0]);y=self.cstring(a[1])
            if name=='strncmp':x=x[:a[2]];y=y[:a[2]]
            if name=='_stricmp':x=x.lower();y=y.lower()
            result=(x>y)-(x<y)
        elif name=='_strdup':
            value=self.cstring(a[0])+b'\0';result=self.allocate(len(value));u.mem_write(result,value)
        elif name in ('strcpy','strncpy','strcat'):
            value=self.cstring(a[1])+b'\0';offset=len(self.cstring(a[0])) if name=='strcat' else 0
            if name=='strncpy':value=value[:a[2]].ljust(a[2],b'\0')
            u.mem_write(a[0]+offset,value);result=a[0]
        elif name in ('strchr','strstr','strcspn'):
            value=self.cstring(a[0]);needle=bytes([a[1]&255]) if name=='strchr' else self.cstring(a[1])
            if name=='strcspn':result=next((i for i,c in enumerate(value) if c in needle),len(value))
            else:
                pos=(value+b'\0').find(needle);result=a[0]+pos if pos>=0 else 0
        elif name in ('strtol','strtoul','_strtoi64','_strtoui64','atoi'):
            text=self.cstring(a[0]).decode('ascii');base=a[2] if name!='atoi' else 10
            m=re.match(r'\s*([+-]?)(0[xX][0-9a-fA-F]+|[0-9a-fA-F]+)',text)
            if not m:result=0;end=0
            else:
                digits=m[2];radix=base or (16 if digits.startswith(('0x','0X')) else 8 if digits.startswith('0') else 10)
                prefix=2 if radix==16 and digits.startswith(('0x','0X')) else 0
                valid='0123456789abcdefghijklmnopqrstuvwxyz'[:radix];length=prefix
                while length<len(digits) and digits[length].lower() in valid:length+=1
                result=int(digits[:length],radix) if length>prefix else 0
                if m[1]=='-':result=-result
                end=m.start(2)+length
            if name!='atoi' and a[1]:self.put(a[1],a[0]+end)
            if name in ('_strtoi64','_strtoui64'):self.setreg(1,result>>32)
        elif name=='_create_locale':
            assert self.cstring(a[1])==b'C';result=self.allocate(4)
        elif name=='_free_locale':self.free(a[0])
        elif name in ('strtod','_strtod_l'):
            if name=='_strtod_l':assert a[2] in self.allocations
            buffer=ctypes.create_string_buffer(self.cstring(a[0]));end=ctypes.c_void_p()
            value=self.libc.strtod(buffer,ctypes.byref(end))
            if a[1]:self.put(a[1],a[0]+end.value-ctypes.addressof(buffer))
            u.reg_write(self.A.UC_ARM_REG_D0,int.from_bytes(struct.pack('<d',value),'little'))
        elif name=='isalnum':result=int(chr(a[0]&255).isascii() and chr(a[0]&255).isalnum())
        elif name=='abs':result=abs(ctypes.c_int32(a[0]).value)
        elif name=='_abs64':
            result=abs(ctypes.c_int64(a[0]|a[1]<<32).value);self.setreg(1,result>>32)
        elif name in ('qsort','qsort_s'):
            self.sorts.append({'base':a[0],'count':a[1],'size':a[2],'callback':a[3],
                'context':self.word(sp) if name=='qsort_s' else 0,'secure':name=='qsort_s',
                'return':u.reg_read(self.A.UC_ARM_REG_LR),'i':0,'j':1,'minimum':0})
            self._qsort_next();return
        elif name in ('_vscprintf','_vsnprintf'):
            value=self._format(a[0],a[1]) if name=='_vscprintf' else self._format(a[2],a[3])
            result=len(value)
            if name=='_vsnprintf' and a[1]:
                output=(value+b'\0')[:a[1]];u.mem_write(a[0],output)
                if len(value)>=a[1]:result=-1
        elif name in ('fprintf','printf'):
            start=2 if name=='fprintf' else 1
            varargs=b''.join(struct.pack('<I',value) for value in a[start:])+bytes(u.mem_read(sp,256))
            temporary=self.allocate(len(varargs));u.mem_write(temporary,varargs)
            value=self._format(a[1] if name=='fprintf' else a[0],temporary)
            self.free(temporary);self.log.append(value.decode('latin1'));result=len(value)
        elif name in ('fputs','OutputDebugStringA'):
            value=self.cstring(a[0]);self.log.append(value.decode('latin1'));result=len(value)
        elif name=='fputc':self.log.append(chr(a[0]&255));result=a[0]&255
        elif name in ('getenv','GetEnvironmentVariableA','_isatty','GetConsoleWindow','IsDebuggerPresent','GetLastError','TlsGetValue'):result=0
        elif name=='_errno':result=self.errno
        elif name=='atexit':self.exit_callbacks.append(a[0]);result=0
        elif name=='_controlfp':
            self.controlfp=(self.controlfp&~a[1])|(a[0]&a[1]);result=self.controlfp
        elif name=='InitOnceExecuteOnce':
            if self.word(a[0])==2:result=1
            else:
                self.onces.append({'once':a[0],'return':u.reg_read(self.A.UC_ARM_REG_LR)})
                self.setreg(0,a[0]);self.setreg(1,a[2]);self.setreg(2,a[3])
                u.reg_write(self.A.UC_ARM_REG_LR,self.once_return|1);u.reg_write(self.A.UC_ARM_REG_PC,a[1]|1);return
        elif name=='AcquireSRWLockExclusive':assert not self.locks.get(a[0]);self.locks[a[0]]=True
        elif name=='ReleaseSRWLockExclusive':assert self.locks.get(a[0]);self.locks[a[0]]=False
        elif name in ('InitializeCriticalSection','InitializeCriticalSectionEx'):self.critical[a[0]]=0;result=1
        elif name=='EnterCriticalSection':self.critical[a[0]]+=1
        elif name=='LeaveCriticalSection':assert self.critical[a[0]]>0;self.critical[a[0]]-=1
        elif name=='DeleteCriticalSection':assert self.critical[a[0]]==0;del self.critical[a[0]]
        elif name=='GetCurrentProcessId':result=123
        elif name=='GetCurrentThreadId':result=456
        elif name in ('QueryPerformanceCounter','QueryPerformanceFrequency'):
            u.mem_write(a[0],struct.pack('<Q',123456789 if name.endswith('Counter') else 10000000));result=1
        elif name=='GetSystemTimeAsFileTime':u.mem_write(a[0],struct.pack('<Q',134000000000000000))
        elif name in ('WakeByAddressAll','WakeByAddressSingle','CloseHandle'):result=1
        elif name=='WaitOnAddress':raise RuntimeError('Unexpected blocking wait in the single-thread compiler model')
        elif name in ('_assert','abort','exit','RtlRaiseException'):
            raise RuntimeError(f'Native compiler failure {name}: {a}; '+(repr(self.cstring(a[0])) if name=='_assert' else '')+'; log: '+''.join(self.log))
        elif name in ('ceil','ceilf','cos','cosf','exp2f','fabs','fabsf','floor','floorf','fma','fmaf','fmax','fmaxf','fmin','fminf','llrintf','log10','log2f','lrintf','pow','powf','rint','rintf','sin','sinf','sqrt','sqrtf','trunc','truncf','roundf','_copysignf'):
            self._math(name);return
        else:raise RuntimeError('Unmodeled actually executed import '+module+'!'+name+': '+repr(a))
        self._finish(result)

def main():
    p=argparse.ArgumentParser();p.add_argument('--python-path',type=Path)
    p.add_argument('--dll',type=Path,default=ROOT/'build-arm/adreno308_compiler.dll')
    p.add_argument('--cases',nargs='+',default=['passthrough-vs','color-ps','texture-2d-tex','flow-loop-relative','local-constants','flow-nested-loop-relative'])
    p.add_argument('--all',action='store_true',help='Execute every exact D3D9 fixture')
    a=p.parse_args();out=ROOT/'verify-arm';out.mkdir(exist_ok=True);results=[]
    if a.all:a.cases=[p.stem for p in sorted((ROOT.parent/'d3d/fixtures').glob('*.d3d9'))]
    if not a.cases:raise SystemExit('No ARM compiler test inputs')
    for name in a.cases:
        fixture=ROOT.parent/'d3d/fixtures'/(name+'.d3d9')
        if not fixture.is_file():raise SystemExit('Missing fixture '+str(fixture))
        machine=ArmCompilerMachine(a.python_path);machine.load(a.dll);machine.initialize(a.dll.name)
        data=fixture.read_bytes();source=machine.allocate(len(data));machine.u.mem_write(source,data)
        result=machine.allocate(ARM_RESULT_BYTES);error=machine.allocate(12)
        status=machine.invoke(a.dll.name,'j250_ir3_compile_d3d9',[source,len(data),result,error])
        if status:raise RuntimeError(f'{name}: compilation status{status:#x}; frontend error '+repr(bytes(machine.u.mem_read(error,12)))+'; native log: '+''.join(machine.log))
        structure=bytes(machine.u.mem_read(result,ARM_RESULT_BYTES));version,cb,chip,pointer=struct.unpack_from('<IIII',structure)
        assert cb==ARM_RESULT_BYTES
        metadata=struct.pack('<II',version,chip)+structure[16:]
        parsed=decode(metadata);binary=bytes(machine.u.mem_read(pointer,parsed['bytes']))
        assert binary==(ROOT/'verify-host'/(name+'.bin')).read_bytes(),name+' native ISA differs'
        assert metadata==(ROOT/'verify-host'/(name+'.metadata')).read_bytes(),name+' metadata differs'
        machine.invoke(a.dll.name,'j250_ir3_binary_free',[result])
        assert bytes(machine.u.mem_read(result,ARM_RESULT_BYTES))==bytes(ARM_RESULT_BYTES)
        machine.detach(a.dll.name)
        assert 'atexit' not in machine.calls,'Compiler must retain cleanup callbacks inside its own DLL'
        (out/(name+'.bin')).write_bytes(binary);(out/(name+'.metadata')).write_bytes(metadata)
        results.append({'case':name,'binary_sha256':hashlib.sha256(binary).hexdigest(),
            'metadata_sha256':hashlib.sha256(metadata).hexdigest(),'same_as_real_host_compiler':True,
            'dll_attach_and_explicit_unload_executed':True,
            'modeled_import_calls':machine.calls,'peak_live_allocations':machine.peak_allocations})
        print(name+': genuine ARM compilation matches native code and metadata',flush=True)
    report={'arm_compiler_instructions_executed':True,'compiler_callback_mocked':False,
            'crt_and_win32_modeled':True,'windows_execution_tested':False,
            'hardware_execution_tested':False,'cases':results,'dll_sha256':hashlib.sha256(a.dll.read_bytes()).hexdigest()}
    (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
if __name__=='__main__':main()
