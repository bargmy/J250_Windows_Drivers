#!/usr/bin/env python3
"""Build/run the independent GPU VM host tests; no MMIO or device access."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default='cc')
    args = parser.parse_args()
    out = ROOT / 'build'
    out.mkdir(exist_ok=True)
    sources = [ROOT/'src/j250_vm.c', ROOT/'tests/test_vm.c']
    switch_sources = [ROOT/'src/j250_vm_switch.c', ROOT/'tests/test_switch.c']
    inputs = sources + switch_sources + sorted((ROOT/'include').glob('*.h')) + [Path(__file__), ROOT/'tests/table_memory.h']
    hashes = {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}
    cmd = [args.cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra', '-Werror',
           '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
           '-I', str(ROOT/'include'), *map(str, sources), '-o', str(out/'test_vm')]
    subprocess.run(cmd, check=True)
    switch_cmd = cmd[:cmd.index(str(sources[0]))] + list(map(str,switch_sources)) + ['-o',str(out/'test_switch')]
    subprocess.run(switch_cmd,check=True)
    env = os.environ.copy()
    env['ASAN_OPTIONS'] = 'detect_leaks=0:halt_on_error=1'
    env['UBSAN_OPTIONS'] = 'halt_on_error=1'
    result = subprocess.run([str(out/'test_vm')], env=env, text=True, capture_output=True)
    print(result.stdout, end='')
    if result.returncode:
        print(result.stderr)
        raise SystemExit(result.returncode)
    switch_result = subprocess.run([str(out/'test_switch')],env=env,text=True,capture_output=True)
    print(switch_result.stdout,end='')
    if switch_result.returncode:
        print(switch_result.stderr)
        raise SystemExit(switch_result.returncode)
    report = {'passed': True, 'stdout': result.stdout.strip(),
              'scope': 'Host execution; mocked page authorization, DMA halt and SMMU root publication',
              'root_switch_stdout':switch_result.stdout.strip(),
              'hardware_tested': False, 'windows_driver_integrated': False,
              'sanitizers': ['address', 'undefined'], 'leak_sanitizer': 'disabled: ptrace executor',
              'compiler': subprocess.check_output([args.cc, '--version'], text=True).splitlines()[0],
              'sources_sha256': hashes}
    (out/'verification.json').write_text(json.dumps(report, indent=2)+'\n')

if __name__ == '__main__':
    main()
