#!/usr/bin/env python3
"""Read-only NT 6.3 donor audit. No drivers installed; never executes a PE."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import urllib.request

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


def file_bytes(path):
    if path.stat().st_size > MAX_FILE:
        raise ValueError('file exceeds size limit')
    return path.read_bytes()


def git_blob(data):
    return hashlib.sha1(f'blob {len(data)}\0'.encode()+data).hexdigest()


def validate(data, item):
    if len(data) != item['size'] or git_blob(data) != item['blob']:
        raise ValueError(f"donor hash/size mismatch: {item['path']}")


def obtain(manifest, directory, fetch):
    directory.mkdir(parents=True, exist_ok=True)
    results = []
    for item in manifest['files']:
        path = directory / Path(item['path']).name
        try:
            if not path.exists():
                if not fetch:
                    raise FileNotFoundError('missing; use --fetch on the PC or copy the pinned file')
                url = 'https://raw.githubusercontent.com/'+manifest['repo']+'/'+manifest['commit']+'/'+item['path']
                with urllib.request.urlopen(url, timeout=30) as f:
                    data = f.read(item['size']+1)
                validate(data, item)
                path.write_bytes(data)
            data = file_bytes(path)
            validate(data, item)
            row = {'file': path.name, 'git_blob_verified': True, 'sha256': hashlib.sha256(data).hexdigest()}
            if item['type'] == 'pe':
                row.update(PE(data).describe())
            results.append(row)
        except (OSError, ValueError, UnicodeError) as e:
            results.append({'file': path.name, 'error': str(e)})
    return results


class Target:
    def __init__(self, root):
        win = root/'Windows' if (root/'Windows').is_dir() else root
        system = win/'System32'
        self.files = {}
        self.cache = {}
        if not system.is_dir():
            raise ValueError('specify the mounted RT volume or its Windows directory')
        for folder in (system, system/'drivers'):
            if folder.is_dir():
                for path in folder.iterdir():
                    if path.is_file():
                        self.files.setdefault(path.name.lower(), path)

    def lookup(self, module):
        module = module.lower()
        if module not in self.files:
            for suffix in ('.sys', '.dll', '.exe'):
                if module+suffix in self.files:
                    module += suffix
                    break
        if module not in self.files:
            raise ValueError('target module absent: '+module)
        if module not in self.cache:
            pe = PE(file_bytes(self.files[module]))
            if pe.machine != 0x1c4:
                raise ValueError('not ARMNT: '+module)
            self.cache[module] = pe.exports()
        return module, self.cache[module]

    def resolve(self, module, name, seen=None):
        seen = set() if seen is None else seen
        module, exports = self.lookup(module)
        key = (module, name)
        if key in seen or len(seen) >= 16:
            raise ValueError('forwarder cycle or depth limit')
        seen.add(key)
        if name not in exports:
            raise ValueError('export absent: '+module+'!'+name)
        forwarder = exports[name]
        if forwarder is not None:
            next_module, sep, next_name = forwarder.rpartition('.')
            if not sep or not next_name:
                raise ValueError('malformed forwarder')
            self.resolve(next_module, next_name, seen)


def audit(rows, target):
    for row in rows:
        if 'imports' not in row:
            continue
        row['architecture_version_match'] = (row['machine']=='0x01c4' and row['os']==[6,3]
                                              and row['subsystem_version']==[6,3] and row['subsystem']==1)
        missing = []
        for module, names in row['imports'].items():
            for name in names:
                try:
                    target.resolve(module, name)
                except (OSError, ValueError, UnicodeError) as e:
                    missing.append({'module': module, 'name': name, 'reason': str(e)})
        row['missing_or_unresolved_imports'] = missing
        row['static_imports_match'] = not missing


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--donors', type=Path, default=ROOT/'donor-reference')
    p.add_argument('--fetch', action='store_true', help='fetch pinned public donor files, verify Git blob hashes; does not install')
    p.add_argument('--windows', type=Path, required=True, help='mounted Windows RT volume or Windows directory (read-only access)')
    p.add_argument('--report', type=Path, default=ROOT/'rt-donor-audit.json')
    args = p.parse_args()
    try:
        target = Target(args.windows)
        rows = obtain(json.loads((ROOT/'donors.json').read_text()), args.donors, args.fetch)
        audit(rows, target)
        result = {'warning':'Static imports only. No driver loading, signature verification, ACPI or hardware compatibility proof.', 'drivers':rows}
        args.report.write_text(json.dumps(result, indent=2)+'\n')
        for row in rows:
            if 'error' in row:
                print(row['file']+': '+row['error'])
            elif 'imports' in row:
                print(f"{row['file']}: ARM/6.3 match={row['architecture_version_match']}; unresolved imports={len(row['missing_or_unresolved_imports'])}")
            else:
                print(row['file']+': pinned blob verified (reference only)')
        print('Report:', args.report)
        return int(any('error' in r or ('imports' in r and (not r['architecture_version_match'] or not r['static_imports_match'])) for r in rows))
    except (OSError, ValueError) as e:
        p.exit(2, f'{e}\n')

if __name__ == '__main__':
    raise SystemExit(main())
