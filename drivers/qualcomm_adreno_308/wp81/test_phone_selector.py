"""Run the build-specific ARM WP8.1 D3D11 version selector with modeled OS state."""
import hashlib,struct
from pathlib import Path
import pefile,unicorn as uc
from unicorn.arm_const import UC_ARM_REG_LR,UC_ARM_REG_PC
from test_callbacks import Fixture,root

path=root/'build/rom/d3d11.dll'
assert hashlib.sha256(path.read_bytes()).hexdigest()=='933956ae2bfa463b3b5499a52814663bf318d77a652d6367f6fd99570c9e1250'
pe=pefile.PE(str(path))
base=pe.OPTIONAL_HEADER.ImageBase
m=Fixture()
data=pe.get_memory_mapped_image()
m.u.mem_map(base,(len(data)+4095)&~4095)
m.u.mem_write(base,data)

def boundary(cpu,address,size,_):
    # No D3D10Level9, WARP or reference-module identity on the hardware path.
    m.setreg(0,0)
    cpu.reg_write(UC_ARM_REG_PC,cpu.reg_read(UC_ARM_REG_LR))

for rva in (0x42798,0x408c0,0x62dd4):
    m.u.hook_add(uc.UC_HOOK_CODE,boundary,begin=base+rva,end=base+rva)

def vector(addr,values):
    buf=m.allocate(256)
    for i,v in enumerate(values):
        m.u.mem_write(buf+8*i,struct.pack('<Q',v))
    m.u.mem_write(addr,struct.pack('<4I',0,buf,buf+len(values)*8,buf+256))
    return buf

def select(level,versions,flags=0,mode=0,caps=0x70):
    state=m.allocate(256)
    m.put(state+12,2)
    adapter=state+56
    m.put(adapter,1)
    m.put(adapter+8,m.allocate(512))
    m.put(adapter+16,caps)
    vector(adapter+24,versions)
    # No secondary D3D10Level9 module.
    m.put(state+16+4,0x887a0004)
    result=m.allocate(16)
    candidates=m.allocate(16)
    start=vector(candidates,[])
    hr=m.invoke_address(base+0x61a6c,[state,candidates,level,1,flags,mode,result,result+8])
    end=m.word(candidates+8)
    choices=[struct.unpack('<Q',m.u.mem_read(a,8))[0] for a in range(start,end,8)]
    return hex(hr),[hex(v) for v in choices],hex(m.word(result+12))

if __name__=='__main__':
    old=[0xb000f00000000,0xb000a00020000]
    for level in (0x9300,0x9200,0x9100):
        assert select(level,old,mode=1)[0]=='0x887a0004'
        result=select(level,[0xb001000010000,*old],mode=1)
        assert result[0]=='0x0' and result[-1]=='0xb0010',result
        print(hex(level),'WDDM 1.3 selector:',result)
        print('alternate selector:',select(level,[0xb001000010000,*old],mode=0))
