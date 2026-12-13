# Windows RT execution and VidMm backing bridge

This component connects the JRB2 typed copy/fill KMD to the existing A306A GPU
execution code. It contains real Windows kernel calls, real VM table updates,
real MMU root publication and the worker that executes validated resource jobs.
The default display driver does **not** register this experimental rendering
stack. The linked integration DLL is a noninstallable build artifact.

## Implemented behavior

`J250WddmBackendCreate` requires an already initialized display GPU/SMMU, an
exclusive GPU lease, a translated interrupt resource and the actual Dxgk
synchronization/notification callbacks. It allocates a separate 384 KiB
contiguous noncached page-table region below 4 GiB and a 128 KiB owner vector.
It retains the existing firmware table allocation as the final teardown root.
The fixed mappings cover the GPU arena after its first 64 KiB and the validated
framebuffer. OS resources occupy the bounded 128 MiB VidMm aperture.

Paging creates a **new MDL and an independently owned page lock** for the
captured OS pages. It verifies the resulting PFNs against the KMD capture and
obtains its own system mapping. It never treats a borrowed MDL flag as ownership.
Unsupported I/O, partial or nonpaged-pool MDL results are rejected. The GPU mutex
and a proven DMA halt remain held throughout the page-table operation. Resource
pins are released only after successful unmap and restart. Failed publication
or restart retains the pins and disables new work.

Unmapping replaces leaves with the OS DummyPage. Its separate pin and temporary
mapping survive release of the resource metadata, including later reuse of the
same aperture range. Final release requires transferring the MMU to the
**original** empty root. Blocking the new VM alone cannot authorize freeing its
table storage or dummy aliases.

The passive worker captures immutable KMD allocation snapshots before acquiring
the GPU mutex. It checks every captured PFN against the independent pin and VM
walk, then executes the four validated commands:

| Command | Execution |
| --- | --- |
| Buffer copy | Exact aligned u32 GPU copies; byte-aligned cases use bounded CPU copies under a proven GPU halt. |
| Buffer fill | Exact u32 GPU fill, including the supplied alpha bits. |
| Texture rectangle copy | Checked subresource/row offsets with the same transfer rules; no format conversion or scaling. |
| Texture rectangle clear | Exact 32-bit GPU fill, or CPU fill for supported smaller elements such as R16. |

GPU chunks are exact multiples of 32 bytes, at most 65,504 bytes, reshaped into
eight compact rows to follow the working display path's eight-Y-lane geometry.
A remainder below 32 bytes uses the checked CPU path under a real halt; the
driver never pads beyond the requested byte range. A failed GPU submission
never falls through to a CPU copy. Cache clean/invalidate operations surround DMA and mixed CPU/GPU
commands. GPU and CPU byte counters remain separate. Completion reaches the
KMD only after execution returns successfully and after the GPU mutex is
released. NullRendering is an ordered skip. ContextSwitch establishes an actual
halt, blocked root and restored context before acknowledging the barrier.

Stop signals and joins the worker with a bounded two-second wait, then halts DMA
and blocks the VM. Every noncompletion wait result is a failure, including
positive NTSTATUS values. Restart republishes the active root and restarts the
GPU and worker. The KMD owns scheduler fence and TDR notification semantics.

## Caller and failure contracts

- Call lifecycle functions at PASSIVE_LEVEL while excluding display presentation
  and concurrent lifecycle calls. Preserve the display GPU, firmware tables,
  interrupt resources and MMIO mappings for the entire lease.
- Close or evict live OS allocations before adapter destruction. A busy KMD
  destroy leaves the backend, pins and tables retained; it does not force
  destruction of live handles.
- A failed create may return a non-NULL backend in `*out`. The caller must retain
  it and its display/device dependencies. Dropping that pointer does not make
  uncertain hardware ownership safe.
- A failed destroy retains the object. Failures before an irreversible MMU
  poison can be retried after the cause is resolved. A failed transfer to the
  original empty root leaves the original SMMU state poisoned; a second destroy
  cannot recover that state or release its backing. A genuine platform reset or
  power-off is required before any external cleanup policy can release it.
- The DummyPage path requires Windows to allow a new lock of that RAM page
  through its mapping. Its behavior on this physical RT device is untested. If
  Windows classifies it as I/O space, eviction fails while the old allocation
  remains pinned. There is no unsafe mapping-only fallback.

## Reproducible verification

From the distribution root, with genuine WDK 8.1 ARM headers/libraries and LLVM
19 available:

```sh
python3 backend/tools/build_backend.py --wdk /path/to/wdk/8.1 \
  --clang /path/to/clang --lld /path/to/lld-link \
  --reference /path/to/private/rt81-reference
python3 backend/tools/test_backend_arm.py --wdk /path/to/wdk/8.1 \
  --clang /path/to/clang --lld /path/to/lld-link \
  --python-path /path/to/unicorn-and-capstone
```

The build links actual backend, KMD, VM, SMMU, GPU, display-support and ARM SEH
objects. It checks imported NT/HAL names against the supplied private RT 8.1
binaries without copying those binaries into the output. The current integration
artifact has 46 verified NT/HAL imports, zero backend static-analyzer findings,
and a largest backend stack frame of 312 bytes. See
`verification/integration/rendering-integration-build.json` for source and
binary hashes.

`verification/arm/backend-arm-tests.json` records 12 passing cases and 70,664
assertions. Most assertions check copied/cleared bytes and preserved padding.
The tests execute the compiled ARM backend, VM, MMU switching and original SMMU
detach implementation. Explicit models provide NT allocation/MDL/cache/thread
services, the separately tested KMD queue, GPU DMA/quiesce/restart and MMIO
readback. CPU and device memory are separate byte stores; only modeled cache
operations synchronize them. The tests check independent lock ownership, dummy
reuse, failed map preflight, byte-exact transfers and alpha, mixed cache ordering,
real worker dispatch instructions, join failures, failed DMA, failed restart,
snapshot mismatch, and retained storage across poisoned detach retries.

These results demonstrate compiled integration and model-checked ownership
behavior. They do not demonstrate execution in a live Windows kernel, real
VidMm eviction, real cache coherency or physical GPU rendering. General draw,
application shader binding, D3D feature-level capabilities, presentation and
conformance remain separate incomplete work.
