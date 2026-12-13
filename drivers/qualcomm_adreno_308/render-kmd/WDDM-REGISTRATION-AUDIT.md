# Rendering registration audit

The new bridge contains real rendering DDIs, but registering it as a complete
WDDM graphics adapter would still overstate the implemented feature set. The
uploaded project's `DriverEntry` currently uses `KMDDOD_INITIALIZATION_DATA`
and `DxgkInitializeDisplayOnlyDriver`; its adapter query reports display-only
capabilities. This audit separates implementation gaps from version choices.

## Version and ARM scope

The target is Windows RT 8.1, ARM32, using the original WDK 8.1 definitions.
An ARMNT binary and correct pointer sizes establish ABI compatibility only.
They do not establish that the graphics kernel accepts its capability set.

Microsoft's Windows 8 software requirements identify WDDM 1.2 and the relevant
D3D UMD interfaces as the baseline, including D3D9-capable hardware. The 2012
Microsoft certification document explicitly includes Windows RT in its WDDM
1.2 requirements and render-only interface requirements. It reserves WDDM
1.0/1.1 support for legacy systems. Consequently a WDDM 1.0 fallback on this ARM
target is not an established escape from the missing interfaces. These are
documented support/certification requirements, not a reverse-engineered proof
of every RT 8.1 loader check. [1][2]

This does **not** mean RT 8.1 forces every driver to advertise WDDM 1.3. Choosing
WDDM 1.2 avoids the additional 1.3 obligations, but leaves the 1.2 obligations.
A render-only design can omit scanout and direct flip; it still requires the
rendering interfaces, GDI command handling, paging, scheduling and recovery.
It does not replace the display adapter that drives the panel. [3]

## Current implementation versus registration requirements

| Area | Implemented in this snapshot | Remaining condition before exposure |
|---|---|---|
| Adapter/device/context lifetime | Guarded allocation, per-device opens, deferred lifetime retention | Integrate actual backend lifecycle with PnP/power/stop; worker and MMU ownership must survive or detach correctly |
| Create/open/describe allocation | Buffers and selected linear 32-bit textures, mip layouts, standard staging/shadow/GDI descriptors | Final primary/shared/display allocation policy and any additional resource formats required by advertised caps |
| VidMm aperture | QuerySegment/QuerySegment3, synchronous complete-allocation map/unmap, real OS placement and dummy replacement; native independent MDL pins, cache maintenance, SMMU publication and retained-pin teardown in `backend/` | Wire the native implementation into the installed adapter; validate accepted OS MDL/dummy-page kinds on RT; implement required fill/transfer/discard operations for the selected memory model |
| User Render | Captured JRB2 ABI, OS-open translation, access/range validation, allocation refs; protected ARM capture in the platform source and actual UMD-to-KMD callback integration tests | Installed runtime integration and all draw/shader commands required by the chosen feature level |
| Patch/Submit | Prepatch, generated patch list, actual resident offsets, owned immutable queue, allocation-free DISPATCH submit; native ordered worker for the four typed copy/fill operations | Installed native backend routing and OS scheduler validation of this one-batch/one-DMA-buffer policy |
| Context switch | Preallocated ordered null-context barriers, adjacent coalescing, paging/null-render handling; native worker halts DMA, publishes an empty root and restores the typed aperture before completion | Target validation of halt/readback and interrupt completion under the real scheduler |
| Completion/DPC | SynchronizeExecution -> NotifyInterrupt/QueueDpc, query retry, stale/duplicate suppression | Valid connected device interrupt and real callback routing on RT 8.1 |
| Preemption | Full DMA-job boundary, retained user jobs, resubmission, true last completed fence | Advertise DMA-buffer-boundary granularity only; do not claim mid-draw/mid-instruction preemption |
| Adapter TDR | Real stop/join/halt backend functions, fault retention, epoch change, reset-fence retirement and explicit restart; failed/positive noncompletion joins retain resources | Target execution of native GPU halt/restart and power/reset coordination. No successful reset may release GPU-accessible backing before DMA is stopped |
| Engine TDR | Not implemented by this module | QueryDependentEngineGroup, QueryEngineStatus and ResetEngine with real status/reset semantics; level-zero debug collection when that capability is exposed |
| Kernel GDI commands | RenderKm PATCOPY and SRCCOPY, bounded inline clips and 256 allocation slots | Additional raster operations, blends, stretch, text, multipass and live verification |
| Present | Scheduled preplaced fill and copy, model tested | Real primary placement, flip and multi-pass handling |
| Full graphics scanout | Existing inherited framebuffer/ownership and VidPn code | SetVidPnSourceAddress, actual flip/vsync handling, scanline/interrupt control, primary allocations and direct-flip behavior |
| Capabilities | No full-render caps advertised | Real scheduler/engine topology, aperture limit, allocation-list slots, presentation/GDI/preemption/TDR capabilities matching implemented behavior |
| UMD | Real OpenAdapter/device/resource/copy/fill callbacks in sibling `umd/`; optional compiler-backed shader-object work is documented there separately | Draw/state execution, complete resource/format support and honest feature-level caps; current GetD3D9Caps intentionally reports unavailable |
| Shader memory isolation | The native global aperture accepts only validated fixed typed operations; no user PM4/native shader/address is accepted | Before arbitrary shaders execute, introduce and validate per-context GPU address-space isolation or another proven isolation mechanism; object ownership checks alone are insufficient |

The WDDM 1.2 capability table marks GDI kernel command buffers, preemption and
TDR support as rendering requirements. Full graphics additionally requires
direct flip; that requirement is absent for render-only. Video features,
stereo, overlays and runtime power management should follow their own
capability conditions, rather than being represented by success-only callbacks.
[3][4]

The generic 1.2 capability table marks per-engine TDR mandatory; the historical
device requirement qualifies it for GPUs that support engine reset. The current
code implements adapter-wide recovery only. It must not set
`SupportPerEngineTDR` until all associated DDIs and their semantics exist.
Whether the exact single-engine RT 8.1 configuration has an accepted exception
requires target validation; inventing an exception is not justified. [2][5]

The Render-only required-DDI list also includes `Present`, `RenderKm` and
`ControlInterrupt`, even though it excludes display scanout. Thus merely
reporting zero VidPn sources/targets does not make the present bridge a complete
render-only adapter. [2]

## WDDM 1.3 additions

WDDM 1.3 introduces node metadata and further UMD requirements. In particular,
the documented D3D9 additions require BufBlt1, CreateResource2, TexBlt1 and
VolBlt1. A separate optional group is all-or-none. Selecting WDDM 1.2 removes
these particular 1.3 requirements; it does not implement missing D3D9 draws,
shader execution, kernel GDI or all paging operations. [6][7]

## Implementation and evidence boundary

The native backend now exists and links together with the KMD bridge, VM,
SMMU publisher, existing GPU core and protected ARM access helpers in an ARMNT
integration DLL. It is a build-validation artifact; it is not a registered
rendering miniport. The installed project's initialization still selects the
display-only driver path.

The focused `render-kmd/verification/backend-integration/` report executes the
actual KMD and backend together: OS placement and nonzero MDL offsets,
independent pins, active-allocation eviction exclusion, worker/queue lock order,
context barriers, completion, failed halt retention, reset and teardown. The
native backend unit report exercises more cache and failure cases. Both use
explicit NT services, MMIO and GPU execution models. Neither establishes new
phone behavior or WDDM conformance.

Successful pinning is conditional on the real OS mapping having supported MDL
semantics. In particular the backend refuses a dummy mapping that cannot be
independently locked as RAM. That is a safe failure path; support on the target
must be established before eviction can be called functional. Source files and
passing model tests do not remove the missing Draw, RenderKm, Present, display
flip or interrupt-routing requirements in the table.

## Contracts corrected during this implementation

Render captures user commands before parsing them and handles nonzero-segment
prepatching, because the OS can omit Patch. Submit accepts only already owned
metadata and OS-created zero-length context barriers at DISPATCH_LEVEL. No
allocation or blocking mutex is reachable from Submit. [8][9]

QueryCurrentFence retries a genuinely completed fence whose notification failed,
under synchronized interrupt execution. Adapter-wide TDR uses the documented
scheduler retirement convention: after successful halt, the reported fence
advances to the last submitted fence without generating DMA_COMPLETED for
aborted commands. Failed halt retains references and does not advance it. [5][10]

## Primary references

1. [Direct3D software requirements in Windows 8](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/software-requirements)
2. [Microsoft Windows Hardware Certification Requirements, Device, May 9 2012; original Microsoft document preserved by Texas Instruments](https://e2e.ti.com/cfs-file/__key/communityserver-discussions-components-files/247/5554.windows8_2D00_hardware_2D00_cert_2D00_requirements_2D00_device.pdf): WDDM12.Base pp.414–417; D3D11Level9WDDM12 pp.371–372; PreemptionGranularity pp.452–453; TDRResiliency pp.453–454; RenderOnly.Base pp.457–460. This historical certification source is not a current RT 8.1 kernel acceptance test.
3. [WDDM driver and feature caps](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/wddm-driver-and-feature-caps)
4. [WDDM 1.2 features](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/wddm-v1-2-features)
5. [TDR in Windows 8 and later](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/tdr-changes-in-windows-8)
6. [Windows 8.1 display-driver features](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/what-s-new-for-windows-8-1-display-drivers--wddm-1-3-)
7. [Direct3D rendering performance improvements](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/direct3d-rendering-performance-improvements)
8. [DxgkDdiRender](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_render)
9. [DxgkDdiSubmitCommand](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_submitcommand)
10. [DxgkDdiQueryCurrentFence](https://learn.microsoft.com/en-us/windows-hardware/drivers/ddi/d3dkmddi/nc-d3dkmddi-dxgkddi_querycurrentfence)
