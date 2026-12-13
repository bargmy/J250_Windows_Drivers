# GPU address-space component

This is implemented page-table construction and mapping logic for a future
Windows VidMm bridge. **It is not connected to the uploaded working driver**
and does not register Windows rendering DDIs. The page-table core performs no
MMIO; `j250_vm_switch.c` implements a separate bounded SMMUv2 root publisher
using caller-provided register access and DMA-halt callbacks.
It must not replace the existing SMMU merely by changing an include or a flag.

The 128 MiB virtual aperture at `0x40000000` can represent noncontiguous pinned
pages supplied by an owning kernel allocation. A 2048x2048 RGBA texture and a
full 128 MiB aperture are covered by tests. Page permissions, per-allocation
ownership, exact fixed mappings, and table storage exclusion are enforced.
Every mapping and unmapping request is preflighted before a table is changed.
Inputs are kernel-captured metadata, never live user pointers.

For VidMm's UnmapApertureSegment contract, `unmap_to_dummy` replaces released
pages with the OS-provided, independently pinned DummyPage. It validates that
page through a separate callback and permits a later map to replace those
leaves. Plain `unmap` produces invalid leaves and is for driver-private use;
it must not be substituted for the required Windows dummy-page operation.

The table reservation is 384 KiB of physically contiguous, page-aligned storage
below 4 GiB. This exceeds the old firmware's 64 KiB table reservation; the new
component therefore needs a real kernel allocation and an explicit hardware
binding. It does not silently enlarge the old firmware descriptor or write
past that reservation. Mapping-owner metadata is separate kernel memory and
must never be exposed to application processes or authorized as a GPU resource.

`quiesced` must mean that the command processor and all bus clients are held
halted under the adapter lock. `authorize_page` must verify a pinned page against
its actual kernel allocation. `publish_root` must perform table cleaning,
ordering, TTBR publication, TLB invalidation/synchronization and verified
readbacks while halt remains held. A successful model callback is not evidence
that any of these operations occurred on hardware.

A publish failure, or loss of the required halt after table changes, poisons
the address space. Retain **all** page tables and allocations involved,
including a just-unmapped allocation, until publishing the permanently empty
root has genuinely succeeded under halt. Blocking alone does not unmap the
inactive original root: still-tracked resources remain pinned until explicitly
unmapped, and dummy pages remain pinned until their leaves are replaced or
`clear_dummies` succeeds. Otherwise a later activate could republish stale pages.
Table backing itself stays pinned while hardware points at either root,
including the empty root. Releasing that backing requires a verified switch
to a separately retained root or a proven permanent device reset/power-off.
An error does not authorize freeing or reusing pages. The scheduler's abort
fences are cancellations, not successful
render completions. Hardware integration must maintain these contracts across
both modules.

The descriptors follow the same ARMv7 LPAE stage-1 page format as the uploaded
SMMU source: 4 KiB pages, a 32-bit virtual address space, MAIR index 0 set to
Normal noncacheable, and separate RW/RO AP permissions. The current implementation
requires a little-endian host/target. `lookup` observes intended table state,
not live GPU/TLB translations. Fixed driver mappings still require command and
native-shader validation: page mappings alone do not make arbitrary PM4 safe.

## Run the software checks

```sh
python3 tools/test_vm.py
```

The tests use an independent raw-byte descriptor walker and check the entire
32-bit initial address space. They also cover large and scattered allocations,
permissions, denied pages, overflow, wrong-owner unmaps, transactional rejection,
loss of halt and failed publication. AddressSanitizer and UndefinedBehaviorSanitizer
are enabled. LeakSanitizer is disabled because this executor uses ptrace; this
is explicitly recorded in the result. All allocated test buffers are freed.

The root-switch tests model the SMMU registers and check exact writes,
break-before-make ordering through the permanent empty root, readback failures,
stalled TLB invalidation and frozen timers. The code only writes TTBR0 and CB0
TLB control registers; it keeps translation enabled and leaves routing and
format setup to the existing trusted preparation code. The observed `TCR2=0x60`
encoding from the working upload is retained. No switch was run on the phone.

These are host software/model checks. They do not establish a working Windows
VidMm bridge, a verified context switch, or a graphics-driver feature level.
