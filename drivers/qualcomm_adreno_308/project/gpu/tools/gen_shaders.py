#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generate fixed A3xx IR3 transfer and drawing programs, not a D3D compiler.

Encoding is from freedreno/includes/instr-a3xx.h and asm/ir-a3xx.c.
System global-ID inputs/setup are from fdre-a3xx/tests/compute-simple.c.
The shader programs and this bounded generator are original. No proprietary
compiler or shaders are used. See SOURCES.md for versions and MIT attribution.
"""
import json
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
OP={"sub":18,"add":16,"and":28,"or":29,"mul":50,"shl":54,"shr":55}

def build(packed,fill,triangle=False,vector=False,wide=False,mirror=False,dim=False):
    assert not vector or not (packed or triangle)
    out=[]
    def emit(lo,hi,asm):out.append({"lo":lo&0xffffffff,"hi":hi&0xffffffff,"asm":asm})
    def nop(sy=False):emit(0,(5<<8)|(int(sy)<<28),"(sy)nop.rpt5" if sy else "nop.rpt5")
    def mov(dst,src,constant=True,sy=False,ss=False):
        emit(src,dst|(3<<14)|(3<<18)|(int(constant)<<21)|(int(sy)<<28)|(int(ss)<<12)|(1<<29),f"mov.u32 r{dst}, {'c' if constant else 'r'}{src}")
    def alu(op,dst,a,b,ac=False,bc=False,bi=False):
        assert not(bc and bi)
        emit(a|(int(ac)<<12)|((b|(int(bc)<<12)|(int(bi)<<13))<<16),dst|(1<<20)|(OP[op]<<21)|(2<<29),f"{op} r{dst}, {'c' if ac else 'r'}{a}, {'#' if bi else 'c' if bc else 'r'}{b}")
    def load(dst,addr,count):emit(1|(addr<<14)|(1<<23)|(count<<24),dst|(3<<17)|(6<<29),f"ldg.u32 r{dst}, g[r{addr}], {count}")
    # STG uses bits 41..48 for the address register and 32..39 for the byte offset.
    def store(addr,src,count):emit((src<<1)|(1<<23)|(count<<24),(addr<<9)|(1<<8)|(3<<17)|(3<<22)|(1<<28)|(6<<29),f"(sy)stg.u32 g[r{addr}], r{src}, {count}")
    if wide:
        # Two adjacent rows per lane, with independent outstanding reads.
        # r0..r19 stay within the existing raw128 register footprint.
        nop(True)
        mov(4,20,sy=True,ss=True)
        if not mirror:mov(5,21)
        alu('add',0,9,0,ac=True)
        alu('add',1,10,1,ac=True)
        nop()
        alu('shl',0,0,4,bi=True)
        alu('shl',1,1,1,bi=True)
        nop()
        alu('mul',8,1,22,bc=True)
        alu('mul',9,1,23,bc=True)
        if mirror:alu('mul',10,1,25,bc=True)
        alu('add',4,4,0)
        alu('add',5,21 if mirror else 5,0,ac=mirror)
        if mirror:alu('add',2,0,24,bc=True)
        nop()
        alu('add',4,4,8)
        alu('add',5,5,9)
        if mirror:alu('add',2,2,10)
        nop()
        alu('add',6,4,22,bc=True)
        alu('add',7,5,23,bc=True)
        if mirror:alu('add',3,2,25,bc=True)
        load(12,4,4)
        nop()
        load(16,6,4)
        nop(True)
        store(5,12,4)
        store(7,16,4)
        if mirror:
            store(2,12,4)
            store(3,16,4)
        nop(True)
        emit(0,(6<<23)|(1<<28),"(sy)end")
        while len(out)%4:emit(0,0,"nop ; alignment padding")
        return out
    # r0.x/y are local IDs, c2.y/z are group base global IDs. Constants c5/6
    # are supplied by the bounded CPU builder and never overlap system slots.
    nop(True)
    mov(4,20,sy=True,ss=True)          # r1.x sourceGPU
    mov(5,21)                         # r1.y destinationGPU
    alu('add',0,9,0,ac=True)           # x
    alu('add',1,10,1,ac=True)          # y
    nop()
    alu('mul',8,1,22,bc=True)          # source row bytes
    alu('mul',9,1,23,bc=True)          # destination row bytes
    alu('shl',10,0,4 if packed or vector else 2,bi=True)
    alu('shl',11,0,3 if packed else 4 if vector else 2,bi=True)
    if packed:alu('shl',12,0,2,bi=True)
    nop()
    if packed:
        alu('add',11,11,12);nop()     # group*12 destination bytes
    alu('add',8,8,10)
    alu('add',9,9,11)
    nop()
    alu('add',4,4,8)
    alu('add',5,5,9)
    nop()
    if triangle:
        # Lower-left half-plane x+y < edge, evaluated entirely in IR3.
        # Unsigned underflow supplies the coverage bit for bounded coordinates.
        alu('add',12,0,1);nop()
        alu('sub',13,12,22,bc=True);nop()
        alu('shr',14,13,31,bi=True);nop()
        alu('sub',15,14,14);nop()
        alu('sub',15,15,14);nop()
        alu('and',16,15,24,bc=True);nop()
    elif fill:
        for r in range(16,20 if packed or vector else 17):mov(r,24)
        nop()
    else:
        load(16,4,4 if packed or vector else 1);nop(True)
    if dim:
        # Q8 gain in c24. Keep products within 16 bits, never scale the
        # primary itself. The panel ignores X.
        alu('and',12,16,255,bi=True)
        alu('shr',13,16,8,bi=True)
        alu('shr',14,16,16,bi=True)
        nop()
        for r in (13,14):alu('and',r,r,255,bi=True)
        nop()
        for r in (12,13,14):alu('mul',r,r,24,bc=True)
        nop()
        for r in (12,13,14):alu('shr',r,r,8,bi=True)
        nop()
        alu('shl',13,13,8,bi=True)
        alu('shl',14,14,16,bi=True)
        nop()
        alu('or',12,12,13);nop()
        alu('or',16,12,14);nop()
        store(5,16,1)
    elif packed:
        # Four 00RRGGBB input words -> three contiguous BGR output words.
        # All stores are naturally aligned u32; no byte-store assumption.
        alu('and',12,16,25,bc=True)
        alu('shl',13,17,24,bi=True)
        alu('shr',14,17,8,bi=True)
        alu('shl',15,18,16,bi=True)
        alu('shr',16,18,16,bi=True)
        alu('shl',17,19,8,bi=True)
        nop()
        alu('or',12,12,13)
        alu('and',14,14,27,bc=True)
        alu('and',16,16,255,bi=True)
        nop()
        alu('or',13,14,15)
        alu('or',14,16,17)
        nop()
        store(5,12,3)
    elif vector:
        store(5,16,4)
    else:
        alu('or',16,16,26,bc=True);nop()
        store(5,16,1)
    nop(True)
    emit(0,(6<<23)|(1<<28),"(sy)end")
    # CP_LOAD_STATE program units are4instructions/8dwords, includingpadding.
    while len(out)%4:emit(0,0,"nop ; alignment padding")
    assert len(out)<=128
    return out

def main():
    (ROOT/'tests').mkdir(exist_ok=True)
    programs={f"{'fill' if fill else 'copy'}{24 if packed else 32}":build(packed,fill)
              for fill in (False,True) for packed in (False,True)}
    programs['triangle32']=build(False,False,True)
    programs['raw128']=build(False,False,vector=True)
    programs['fill128']=build(False,True,vector=True)
    programs['pair128']=build(False,False,vector=True,wide=True)
    programs['mirror128']=build(False,False,vector=True,wide=True,mirror=True)
    programs['dim32']=build(False,False,dim=True)
    assert all(len(code)*8<=512 for code in programs.values())
    lines=['/* SPDX-License-Identifier: MIT */',
           '/* Generated by gpu/tools/gen_shaders.py. Do not edit by hand. */',
           '#ifndef J250_GPU_SHADERS_H','#define J250_GPU_SHADERS_H','#include <stdint.h>']
    for name,p in programs.items():
        lines.append('static const uint32_t j250_shader_'+name+'[] = {')
        for ins in p:lines.append(f'  0x{ins["lo"]:08x}u, 0x{ins["hi"]:08x}u, /* {ins["asm"]} */')
        lines.append('};')
    lines+=['#endif','']
    (ROOT/'include/j250_gpu_shaders.h').write_text('\n'.join(lines))
    (ROOT/'tests/shaders.json').write_text(json.dumps(programs,indent=2)+'\n')
    print({name:len(p) for name,p in programs.items()})
if __name__=='__main__':main()
