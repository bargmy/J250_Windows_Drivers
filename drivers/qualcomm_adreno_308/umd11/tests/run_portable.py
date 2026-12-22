#!/usr/bin/env python3
"""Host-only portable reference renderer and draw-stream tests."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--cc', default='gcc')
a = p.parse_args()
root = Path(__file__).resolve().parent
flags = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-O1', '-g',
         '-fsanitize=address,undefined', '-fno-omit-frame-pointer',
         '-I' + str(root.parent.parent / 'd3d' / 'include'),
         '-I' + str(root.parent.parent / 'render-kmd' / 'include'),
         '-I' + str(root.parent.parent / 'project' / 'render' / 'raster' / 'include')]
if os.name == 'posix':
    flags += ['-no-pie']
env = dict(os.environ, ASAN_OPTIONS='detect_leaks=0:abort_on_error=1',
           UBSAN_OPTIONS='halt_on_error=1:print_stacktrace=1')
with tempfile.TemporaryDirectory(prefix='j250-portable-') as tmp:
    for test in ('test_shader_vm', 'test_triangles', 'test_flow', 'test_input_fetch', 'test_programmable_texture', 'test_compositor', 'test_sm4_tgsi', 'test_custom_ir3_e2e'):
        binary = str(Path(tmp) / (test + ('.exe' if os.name == 'nt' else '')))
        subprocess.run([a.cc, *flags, str(root / (test + '.c')), '-o', binary], check=True)
        subprocess.run([binary], env=env, check=True)
