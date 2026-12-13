#!/usr/bin/env python3
"""Build and test the portable resource/scheduler core with host sanitizers."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cc', default='gcc')
    parser.add_argument('--out', type=Path, default=ROOT / 'verification')
    args = parser.parse_args()
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'test_render_core'
    sources = [ROOT / 'src/j250_render_core.c', ROOT / 'tests/test_render_core.c']
    flags = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-Wconversion', '-Wshadow',
             '-pedantic', '-O1', '-g', '-fsanitize=address,undefined',
             '-fno-omit-frame-pointer', '-I' + str(ROOT / 'include')]
    subprocess.run([args.cc, *flags, *map(str, sources), '-o', str(binary)], check=True)
    env = dict(os.environ)
    # The executor uses ptrace, where LeakSanitizer cannot run. The core itself
    # allocates no heap; ASan bounds/lifetime and UBSan checks remain enabled.
    env['ASAN_OPTIONS'] = 'abort_on_error=1:detect_leaks=0'
    env['UBSAN_OPTIONS'] = 'halt_on_error=1:print_stacktrace=1'
    result = subprocess.run([str(binary)], text=True, capture_output=True, env=env)
    if result.returncode:
        sys.stderr.write(result.stdout + result.stderr)
        result.check_returncode()
    data = json.loads(result.stdout)
    data['compiler'] = subprocess.check_output([args.cc, '--version'], text=True).splitlines()[0]
    data['flags'] = flags
    data['leak_sanitizer'] = 'disabled: executor ptrace; core performs no heap allocations'
    data['sources'] = {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                       for p in sorted([*sources, *list((ROOT / 'include').glob('*.h'))])}
    data['limitations'] = ['Portable C core only; no Windows DDIs or GPU hardware were executed.',
                          'No render-driver registration or Direct3D feature-level support is claimed.']
    (out / 'render-core-tests.json').write_text(json.dumps(data, indent=2) + '\n')
    print(json.dumps(data, indent=2))


if __name__ == '__main__':
    main()
