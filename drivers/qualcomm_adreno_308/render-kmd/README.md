# Render resource, command and scheduler implementation

This directory contains implemented rendering-driver infrastructure. It is
separate from the uploaded, working display-only driver. **It is not a complete
WDDM rendering driver, Direct3D UMD, or installable driver package.** There is no
DriverEntry here and no render capability advertisement.

## Portable core

`include/j250_render_wire.h` defines the private, little-endian ABI. Every wire
field is 32 bits; there are no pointers or physical addresses. ABI version 1
supports buffer copy/fill and rectangular texture copy/clear. It does not claim
arbitrary draw commands or shader execution. Texture subresources are laid out
by the kernel-side code, with checked dimensions, mip counts, array counts,
pitch, alignment, and allocation arithmetic.

External command ABI version 2 uses the same fixed-size command shapes but
identifies resources by indices in the OS allocation list. It requires a zero
context field. The Windows bridge captures this stream, resolves trusted OS
device-specific opens, enforces write access, and converts references to the
private ABI-1 handles. User mode cannot select a kernel owner or GPU address.

`src/j250_render_core.c` implements:

- First-fit allocation over a caller-defined logical segment, with an opaque
  24-bit generation plus 8-bit slot handle. A slot is retired when generation
  space is exhausted, preventing stale handles from silently becoming valid.
- Device ownership, reference retention, and deferred destruction. A destroyed
  resource cannot be used by new jobs, while already retained jobs can finish.
- Captured command validation. Every command is copied into uncommitted private
  queue storage before validation. Failed validation retains no references and
  publishes no queue entry. Format, subresource, bind, range, overlap, reserved
  field, length, and overflow checks precede submission.
- A bounded FIFO queue, ordered nonzero wrapping fences, immutable retained
  commands, and explicit completion. Completing a different fence or an old
  reset epoch is rejected.
- Preemption at complete job boundaries. The request is acknowledged only
  after the active job completes, or immediately if no job has started.
- Fault and reset states. Faulted jobs keep their resource references. Reset
  cannot release those references until the caller has actually proved DMA
  quiescence. Aborted fences are reported as aborted, not completed. Reset
  advances the epoch, rejecting stale completion notifications.

The core performs no heap allocation, Windows call, MMIO, DMA, or rendering.
Its success codes describe resource/queue state, not GPU completion. Only the
hardware backend may report actual completed work through `j250_sched_complete`.
Before reset clears an active job, the caller must also stop/join any CPU worker
that is consuming the returned immutable job; hardware halt alone does not
serialize an independent CPU worker's accesses to that job storage.

### Serialization and address interpretation

The caller must serialize **all** operations on a manager and its scheduler.
Do not pass live user pointers; probe/capture user memory at the Windows DDI
boundary before accessing it. The code captures record values for validation,
but a portable C routine cannot catch invalid kernel virtual addresses.

`resource.segment_offset` belongs to the portable logical allocator. It is
not a physical address, and it is not a promise that VidMm will choose the
same aperture offset. A Windows backend must use the actual residency location
reported by VidMm. Resource owner/device ID and GPU context ID are separate
trusted arguments; neither is accepted as a user-provided authorization token.

Queue exhaustion must be dealt with before irrevocable scheduler submission.
Do not return arbitrary portable errors from `DxgkDdiSubmitCommand`: Windows
has a different failure contract for that callback.

## WDK 8.1 ARM object and paging bridge

`windows/j250_kmd_objects.c` is real WDK code implementing these DDIs:

- Create/destroy device and context, with guarded allocated objects and deferred
  context destruction when queued work still uses the context.
- Transactional create/destroy allocation, open/close allocation, and allocation
  description. Allocation creation supports raw buffers and the explicitly
  mapped color/depth formats and R16/R32 data formats; unsupported formats fail explicitly.
- Standard shadow, staging, and selected GDI texture/staging descriptions.
- QuerySegment and QuerySegment3 for the 128 MiB aperture, **only when a real
  configured backend reports readiness**.
- Synchronous MapApertureSegment and UnmapApertureSegment bridging to the VM
  implementation, including actual OS DummyPage replacement.
- Render, Patch, SubmitCommand, CancelCommand, QueryCurrentFence,
  PreemptCommand, ResetFromTimeout and RestartFromTimeout, with owned command
  capture, residency validation, bounded submission, completion notification,
  and retained references during faults or unsuccessful halt.

CreateAllocation has no device handle. It never accepts an owner ID from its
private input. Global allocation metadata uses an internal adapter identity.
OpenAllocation resolves the OS-provided allocation through
`DxgkCbGetHandleData(DeviceSpecific=0)`, checks membership in the adapter's
allocation list, and creates a distinct per-device open object. The pin helper
checks that an OS allocation-list open belongs to the calling context's device
and enforces read-only opens. Render translates OS allocation-list entries into
internal handles before validating commands. An outstanding packet retains its
open, allocation and context even if the OS closes or destroys the object.

Mapped resources retain a core reference. A poisoned VM retains the allocation
metadata and captured page vector. Closing a device or destroying an allocation
does not silently free mappings still available to GPU DMA.

### Paging backend contract

The `J250_KMD_PAGING_OPS` integration boundary is mandatory. `Enter` must
serialize rendering, prove the command processor and **every DMA client** are
halted, select the correct address space, authorize exactly the captured OS MDL
pages, and ensure their lifetime is pinned if a failed update requires retention.
It cannot derive that permission from a UMD-supplied address.

The bridge validates segment/page bounds, exact allocation size, MDL page
offset, page alignment, and 32-bit physical limits. It captures PFNs privately
and invokes `j250_vm_map`, or `j250_vm_unmap_to_dummy` with the exact OS-provided
dummy page. The VM implementation requires its own authorization and publishing
callbacks. `Enter` receives the exact MDL page offset. `Leave` returns NTSTATUS
and must keep hardware halted after an unsafe or poisoned update. A failed
publication/restart poisons the mapping and retains its references even when
the software page-table edit itself succeeded.
The backend owns an independent pin on the OS DummyPage after unmap succeeds.
That pin must outlive every remaining dummy alias and every root that can reach
it, even after this module's allocation/adapter metadata is destroyed. Blocking
a VM is not unmapping it: the blocked empty root still needs its table storage,
and reactivating an older root can expose previous aliases. Backend teardown
must clear aliases and detach every root before releasing those pins/tables.
`J250RenderKmdDestroyAdapter` frees only the metadata it owns; it does not perform
that hardware/address-space teardown.

VidMm's chosen offset is stored independently of the portable logical offset.
Only complete allocation mappings are supported by this revision. CPU-consumed
command buffers use system memory (`DmaBufferSegmentSet=0`), so a null-allocation
DMA aperture request is explicitly unsupported. Cache-coherent requests are
not accepted by the NC-only mapping profile.

### Rendering and scheduler contract

The passive object mutex owns resource lifetimes; a separate spinlock owns the
packet registry and scheduler queue. Render reserves all user-job metadata
before accepting a command buffer. Submit runs at DISPATCH_LEVEL and only
enqueues owned metadata and signals the worker: it never allocates, waits,
probes user memory, or touches the GPU. At most 128 user packets can be retained.

The platform supplies `J250SafeCopyCommand` with protected ARM user-memory
capture in the sibling `project/` source. The unit fixture explicitly models
that boundary; its ARM unwind/handler verification is documented separately.
Render prepatches nonzero segment entries because Windows can omit Patch;
Patch validates the current VidMm placement. Snapshot addresses use the actual
resident aperture offset, never the portable allocator's logical reservation.

The single PASSIVE worker dequeues immutable jobs and reports their actual
backend result. Only successful execution or an explicitly requested
NullRendering no-op emits a completion. Notifications run through
DxgkCbSynchronizeExecution at device IRQL, followed by QueueDpc. The synchronized
callback never takes the DISPATCH spinlock. QueryCurrentFence retries a missed
completion notification and suppresses duplicate/stale reports at device IRQL.

Windows 8 zero-length ContextSwitch requests use 130 small descriptors reserved
at configuration time. Adjacent queued barriers coalesce. With at most 128 user
jobs, 129 separate queued barriers plus one active/retiring barrier cover every
queue arrangement without DISPATCH allocation. The worker receives
`ContextSwitch=TRUE`, `Job=NULL`; it must prove a quiescent null context before
completion. This is an ordered hardware barrier, including when Paging or
NullRendering accompanies the OS request. Preemption discards unexecuted system
barrier metadata; the OS can resubmit the request. User packets remain retained
for repatching/resubmission. Packet tokens use a 23-bit generation and 9-bit
slot index; they are internal metadata, distinct from core resource handles.

Preemption occurs at complete DMA-job boundaries. Faulted jobs and executing
references survive until StopAndHalt joins every CPU consumer and proves all
DMA stopped. A successful adapter-wide TDR advances the scheduler fence to the
last submitted fence, as WDDM requires, without emitting DMA_COMPLETED for the
aborted work. That retirement convention does not assert that aborted commands
ran. Failed halt retains all affected jobs and leaves the fence unchanged.

### Remaining integration work

This bridge does not register a full driver. The following are still required:

- GDI RenderKm, Present, actual scanout/flip and display interrupt handling,
  per-engine recovery, and the final supported capability/query profile.
- Installed native-backend routing and PnP/power integration. The sibling
  `backend/` now implements independent pins, typed worker execution, cache
  maintenance, SMMU publication and halt/restart; it remains unregistered and
  requires target validation. Poisoned mappings retain storage.
- GPU address-space isolation before arbitrary shader execution. The native
  global aperture currently accepts only bounded typed copy/fill operations.
- Paging transfer/fill and other operation types required by the final memory
  model. They currently return unsupported, not fabricated success.
- Shared-primary allocation metadata and actual scanout source-address/vsync
  handling. The generic staging descriptors are not a primary display path.
- General shared-resource residency across address spaces, additional resource
  formats and allocation modes, and the complete shader/draw pipeline.

See `WDDM-REGISTRATION-AUDIT.md` for version-specific requirements and the
remaining full versus render-only registration gates.

These are substantive remaining tasks. The standalone callbacks are provided
for integration and review, not as a claim that a full graphics adapter can
already be installed or run Direct3D applications.

## Verification

Host test:

```text
python3 tools/test_core.py
```

The default host run uses AddressSanitizer and UndefinedBehaviorSanitizer. The
executor's ptrace prevents LeakSanitizer; the portable core allocates no heap.
It checks 20,000 mutated wire buffers and 12,000 randomized allocator operations
against an independent page-bitmap oracle, plus deterministic lifetime,
validation, ordering, preemption, fault and reset cases.

Compile against an installed genuine WDK 8.1:

```text
python3 tools/compile_wdk.py --wdk /path/to/WDK/8.1 --clang /path/to/clang
```

Execute the compiled ARM bridge and VM in Unicorn:

```text
python3 tools/test_kmd_arm.py --wdk /path/to/WDK/8.1 --clang /path/to/clang --lld /path/to/lld-link
```

The ARM tests use genuine WDK structures and execute the actual compiled KMD,
core, and VM code. NT pool/mutex/spin/IRQL services, protected copy, worker
execution and hardware halt/publish boundaries are explicitly modeled.
Cases cover shared opens/read-only access, lifetime
retention, allocation transaction rollback, pool failure injection, standard
allocation descriptors, backend readiness gating, MDL paging/dummy replacement,
and poisoned-mapping retention; prepatch/Patch/Submit/cancel; exact OS placement;
fault/TDR retention; all 128 user plus 130 system packet slots; coalesced ordered
context barriers; preemption and recreation; missed notification retry; null
rendering, wrapping fences, malformed private metadata and replay rejection.
No Windows runtime or physical GPU is executed.

Execute the production ARM UMD and KMD together through the runtime callback
model (requires the sibling `umd/` directory):

```text
python3 tools/test_integration_arm.py --wdk /path/to/WDK/8.1 --clang /path/to/clang --lld /path/to/lld-link
```

This links both original production implementations, the resource core and VM,
and reuses the UMD's resource/copy assertions. Allocate/open/map and teardown run
through the real KMD DDIs. Copy/fill commands pass through actual protected-copy
boundary, validation, prepatch/Patch, DISPATCH Submit, snapshots and completion.
Only the final hardware worker is replaced by a CPU reference implementation.
The UMD fixture's previous reference Render callback is bypassed, so it cannot
hide a failed KMD submission by independently writing the expected pixels.
The recorded run has 2 cases, 598 assertions and 8 validated copy/clear commands,
with no modeled heap, pool or lock leaks. It does not execute the Windows
graphics scheduler or establish a Direct3D feature level.

Execute the real KMD and native backend together, with the actual VM/SMMU
code and the explicit NT/GPU/cache model:

```text
python3 tools/test_backend_integration_arm.py --wdk /path/to/WDK/8.1 --clang /path/to/clang --lld /path/to/lld-link
```

The focused case has 8,262 assertions. It verifies nonzero OS MDL offsets,
retained independent pins after the OS MDL disappears, actual VidMm placement,
active-job eviction rejection, the KMD-to-worker lock order, exact copy/fill
bytes with separate CPU/device cache stores, a real ordered context barrier,
faulted-job retention, failed halt, reset retirement and teardown. It executes
the actual queue, snapshots, native worker and recovery callbacks together;
none of those functions is replaced by a success stub. The explicit boundaries
remain NT services, protected capture/probe, interrupt callback routing, GPU
DMA/halt and MMIO. All three independent pins are released and all three worker
handles are joined. This is one focused integration check, not scheduler
conformance or a new phone result.

The standalone KMD ARM run has 17 cases and 853 assertions. Its two intentional
poison cases retain backing as required; all other cases release all modeled
allocations. Clang's measured largest production bridge frame is 1,088 bytes in
adapter reset; Render and Submit use 72 and 40 bytes respectively. These are
individual compiled frames, not a proof of the entire kernel call-chain budget.

Reports reside in `verification/`. The test DLL is an emulator artifact, not a
display driver or a redistributable Microsoft runtime replacement. WDK headers
and libraries remain external dependencies.

## Primary interface references

- [CreateAllocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_createallocation)
- [OpenAllocation](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_openallocationinfo)
- [BuildPagingBuffer parameters](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgkarg_buildpagingbuffer)
- [Allocation flags and synchronous paging](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_allocationinfoflags)
- [SubmitCommand contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_submitcommand)
- [ContextSwitch and NullRendering flags](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/ns-d3dkmddi-_dxgk_submitcommandflags)
- [QueryCurrentFence notification contract](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_querycurrentfence)
- [TDR fence retirement semantics](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8)

Implementation is original MIT-licensed code. Microsoft interface facts and
unmodified genuine WDK declarations were used; no WDK source/header is copied
into this directory.
