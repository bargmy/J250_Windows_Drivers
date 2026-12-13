# Driver project source and binary notices

Per-file notices and SPDX identifiers govern this mixed-license driver source
tree. Component licenses are retained; this project does not relicense its
dependencies. Paths below are relative to this `project/` directory.

| Included source | Governing notice |
| --- | --- |
| Windows display frontend using Microsoft's KMDOD interface model | MS-PL for files marked accordingly; Microsoft/J250F notices remain in source and `licenses/MS-PL.txt` supplies the text. |
| Original Windows GPU binding, display helpers and other files marked BSD-2-Clause-Patent | Per-file notices and `licenses/BSD-2-Clause-Patent.txt`. |
| Bounded GPU command core and fixed compute shaders in `gpu/` | MIT; `gpu/LICENSE` retains J250F, Rob Clark and Ilia Mirkin attributions. |
| Original restricted SMMU code in `platform/smmu/` | BSD-2-Clause; `platform/smmu/LICENSE`. |
| Optional raster builder, generated native programs and register headers in `render/raster/` | MIT and retained upstream per-file notices; `render/raster/LICENSE` and `render/raster/PROVENANCE.md`. |

The generated raster programs come from the package's D3D9 fixtures through
Mesa's actual TGSI/NIR/IR3 compiler. They are not copied from a proprietary
graphics binary. The complete unmodified Mesa archive and explicit export
patch are in the sibling `mesa-port/` component; upstream files retain their
own licenses. Original standalone resource/KMD, VM and shader-frontend
components are in the sibling `render-kmd/`, `vm/` and `d3d/` directories,
each with its own license file.

The optional driver binary and separate, unchanged Qualcomm A300 microcode
are supplied at package-root `bin/arm-raster-smoke/`. The firmware retains
its original `LICENSE.qcom`, `QUALCOMM-LICENSE.txt` and `NOTICE.txt`; it is
not relicensed by this source tree. WDK headers/libraries and Windows reference
or Lumia/proprietary driver binaries are not redistributed as dependencies
or donor payloads. The SYS uses ordinary linked WDK support under the
applicable Microsoft terms.

This revision contains no additional UEFI or firmware source overlay. Its
optional raster test is separate from the default display-only path and does
not register a Direct3D UMD or full WDDM rendering driver. The package-root
`STATUS.md` and `NOTICE.md` contain the current implementation status and full
component inventory. Historical notices in the untouched input baseline are
not this project's current package manifest.
