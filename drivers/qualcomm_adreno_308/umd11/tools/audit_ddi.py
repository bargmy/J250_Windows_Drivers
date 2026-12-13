#!/usr/bin/env python3
"""Inventory separately typed UMD11.0 and UMD11.1 tables.
Assignments are not proof of conformance. Compile with the genuine WDK to
check callback signatures; --header compares declared member names only.
Raw headers can contain conditional, optional, or higher-feature members.
"""
import argparse
import json
from pathlib import Path
import re

def function_body(source, name):
    match = re.search(r'\b' + re.escape(name) + r'\([^;]*?\)\s*\{', source)
    if not match:
        raise ValueError('Initializer not found: ' + name)
    start, depth = match.end(), 1
    for index in range(start, len(source)):
        if source[index] == '{':
            depth += 1
        elif source[index] == '}':
            depth -= 1
            if depth == 0:
                return source[start:index]
    raise ValueError('Unclosed initializer: ' + name)


def expand_includes(body, directory):
    def include(match):
        path = directory / match[1]
        return expand_includes(path.read_text(), path.parent)
    return re.sub(r'^\s*#include\s+"([^"\n]+)"\s*$', include, body, flags=re.M)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--header', type=Path, help='WDK d3d10umddi.h or preprocessed equivalent')
    args = parser.parse_args()
    root = Path(__file__).resolve().parent.parent
    source = (root / 'j250umd11.c').read_text()
    header = None
    if args.header:
        header = args.header.read_text(encoding='utf-8-sig', errors='replace')
        header = re.sub(r'/\*.*?\*/|//[^\n]*', '', header, flags=re.S)
    result = {'warning': 'Assignment inventory only; not feature support or conformance.', 'tables': {}}
    for version, initializer, typename in (
        ('11.0', 'deviceFunctions11_0', 'D3D11DDI_DEVICEFUNCS'),
        ('11.1', 'deviceFunctions11_1', 'D3D11_1DDI_DEVICEFUNCS'),
    ):
        body = expand_includes(function_body(source, initializer), root)
        assigned = set(re.findall(r'\bf->(pfn\w+)\s*=', body))
        table = {'assigned_count': len(assigned), 'assigned': sorted(assigned)}
        if header is not None:
            match = re.search(r'\btypedef\s+struct\s+' + typename + r'\s*\{(.*?)\}\s*' + typename + r'\b', header, re.S)
            if not match:
                parser.error(typename + ' not found in supplied header')
            declared = set(re.findall(r'\b(pfn\w+)\s*;', match[1]))
            table.update(declared_count=len(declared), unassigned=sorted(declared-assigned),
                         assigned_not_in_header=sorted(assigned-declared))
        result['tables'][version] = table
    result['header_status'] = str(args.header) if args.header else 'Not compared; supply --header.'
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
