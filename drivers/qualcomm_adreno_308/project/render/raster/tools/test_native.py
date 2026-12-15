#!/usr/bin/env python3
"""Build and run native packet/submission host tests; does not execute a GPU."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[4]
RASTER = ROOT / "project/render/raster"
GPU = ROOT / "project/gpu"


def run(out, cc):
    out.mkdir(parents=True, exist_ok=True)
    common = [cc, "-std=c11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
              "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
              "-I" + str(RASTER / "include"), "-I" + str(GPU / "include")]
    environment = os.environ.copy()
    # These tests allocate no heap. LeakSanitizer cannot run under ptrace in
    # the hosted executor; address and undefined-behavior checks remain on.
    environment["ASAN_OPTIONS"] = "detect_leaks=0"
    cases = [
        ("native-packets", [], [RASTER / "src/j250_a3xx_raster.c",
                              RASTER / "tests/test_raster.c"]),
        ("native-submission", ["-DJ250_ENABLE_RASTER_SMOKE=1", "-DJ250_ENABLE_RENDER_BACKEND=1"],
         [RASTER / "src/j250_a3xx_raster.c", GPU / "src/j250_gpu.c",
          RASTER / "tests/test_gpu_gmem.c"]),
    ]
    cases.append(("batched-submission", cases[1][1]+["-DJ250_TEST_CONTIGUOUS_TILES=1"], cases[1][2]))
    results = []
    for name, defines, sources in cases:
        binary = out / name
        subprocess.run([*common, *defines, *map(str, sources), "-o", str(binary)], check=True)
        result = subprocess.run([str(binary)], check=True, env=environment,
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (out / (name + ".txt")).write_text(result.stdout)
        results.append({"suite": name, "status": "pass", "output": result.stdout,
                        "source_sha256": {str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
                                          for p in sources}})
        print(result.stdout, end="")
    report = {"tests": results, "sanitizers": ["address", "undefined"],
              "leak_sanitizer": False, "physical_gpu_executed": False,
              "windows_kernel_executed": False}
    (out / "native-tests.json").write_text(json.dumps(report, indent=2) + "\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cc", default="cc")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    if args.out:
        run(args.out.resolve(), args.cc)
    else:
        with tempfile.TemporaryDirectory(prefix="j250-native-") as temporary:
            run(Path(temporary), args.cc)
