#!/usr/bin/env python3
"""Bounds-checked read-only PE32 import/export inspection."""
import argparse
import hashlib
import json
from pathlib import Path
import struct

ROOT = Path(__file__).resolve().parent
MAX_FILE = 32 * 1024 * 1024


class PE:
    def __init__(self, data):
        self.data = data
        if len(data) < 64 or data[:2] != b'MZ':
            raise ValueError('missing DOS signature')
        self.pe = self.u32(0x3c)
        if self.bytes(self.pe, 4) != b'PE\0\0':
            raise ValueError('missing PE signature')
        self.machine, nsec = self.unpack('<HH', self.pe + 4)
        optsize = self.u16(self.pe + 20)
        self.opt = self.pe + 24
        self.bytes(self.opt, optsize)
        if self.u16(self.opt) != 0x10b or optsize < 96:
            raise ValueError('not PE32')
        self.os = self.unpack('<HH', self.opt + 40)
        self.subsystem_version = self.unpack('<HH', self.opt + 48)
        self.subsystem = self.u16(self.opt + 68)
        self.headers = self.u32(self.opt + 60)
        self.ndirs = min(self.u32(self.opt + 92), (optsize - 96)//8)
        self.sections = []
        if not 0 < nsec <= 96:
            raise ValueError('invalid section count')
        for i in range(nsec):
            p = self.opt + optsize + 40*i
            self.bytes(p, 40)
            vs, va, rs, ro = self.unpack('<IIII', p + 8)
            if rs:
                self.bytes(ro, rs)
            self.sections.append((va, vs, ro, rs))

    def bytes(self, p, n):
        if p < 0 or n < 0 or p > len(self.data) or n > len(self.data)-p:
            raise ValueError('PE bounds exceeded')
        return self.data[p:p+n]

    def unpack(self, fmt, p):
        return struct.unpack(fmt, self.bytes(p, struct.calcsize(fmt)))

    def u16(self, p):
        return self.unpack('<H', p)[0]

    def u32(self, p):
        return self.unpack('<I', p)[0]

    def offset(self, rva, n=1):
        if rva < self.headers and rva+n <= self.headers:
            self.bytes(rva, n)
            return rva
        for va, vs, ro, rs in self.sections:
            if va <= rva and rva-va <= rs and n <= rs-(rva-va):
                return ro + rva-va
        raise ValueError(f'RVA 0x{rva:x} outside raw sections')

    def read_rva(self, rva, fmt):
        return self.unpack(fmt, self.offset(rva, struct.calcsize(fmt)))

    def cstring(self, rva):
        p = self.offset(rva)
        end = self.data.find(b'\0', p, min(p+4096, len(self.data)))
        if end < 0:
            raise ValueError('unterminated PE string')
        self.offset(rva, end-p+1)
        return self.data[p:end].decode('ascii', errors='strict')

    def directory(self, i):
        return self.unpack('<II', self.opt+96+8*i) if i < self.ndirs else (0, 0)

    def imports(self):
        rva, size = self.directory(1)
        if not rva or not size:
            return {}
        result = {}
        for index in range(min(size//20, 4096)):
            ilt, _, _, name, iat = self.read_rva(rva+20*index, '<IIIII')
            if not (ilt or name or iat):
                return result
            if not name or not (ilt or iat):
                raise ValueError('malformed import descriptor')
            mod = self.cstring(name).lower()
            names = result.setdefault(mod, [])
            for i in range(65536):
                value, = self.read_rva((ilt or iat)+4*i, '<I')
                if not value:
                    break
                names.append('#'+str(value&0xffff) if value&0x80000000 else self.cstring(value+2))
            else:
                raise ValueError('unterminated import table')
        raise ValueError('unterminated import descriptors')

    def exports(self):
        rva, size = self.directory(0)
        if not rva or size < 40:
            return {}
        _, _, _, _, _, base, nf, nn, funcs, names, ords = self.read_rva(rva, '<IIHHIIIIIII')
        if nf > 200000 or nn > 200000:
            raise ValueError('invalid export counts')
        result = {}
        for i in range(nf):
            addr, = self.read_rva(funcs+4*i, '<I')
            if addr:
                result['#'+str(base+i)] = self.cstring(addr) if rva <= addr < rva+size else None
        for i in range(nn):
            name, = self.read_rva(names+4*i, '<I')
            ordinal, = self.read_rva(ords+2*i, '<H')
            key = '#'+str(base+ordinal)
            if ordinal >= nf or key not in result:
                raise ValueError('invalid export ordinal')
            result[self.cstring(name)] = result[key]
        return result

    def describe(self):
        return {'machine': f'0x{self.machine:04x}', 'os': list(self.os),
                'subsystem_version': list(self.subsystem_version), 'subsystem': self.subsystem,
                'embedded_certificate_present': bool(self.directory(4)[0] and self.directory(4)[1]),
                'imports': self.imports(), 'delay_import_directory_present': bool(self.directory(13)[0])}
