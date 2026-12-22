/* SPDX-License-Identifier: MIT
 * WDK 8.1 ARM KMD object/allocation and aperture bridge. Compile separately;
 * this module intentionally has no DriverEntry or full-render registration.
 */
#ifndef J250_KMD_OBJECTS_H
#define J250_KMD_OBJECTS_H
#include <ntddk.h>
#include <dispmprt.h>
#include "j250_render_core.h"
#include "j250_vm.h"

typedef struct J250_RENDER_KMD_ADAPTER J250_RENDER_KMD_ADAPTER;

typedef NTSTATUS (*J250_PRIMARY_BIND)(PVOID,ULONG,ULONG,ULONG,ULONG);
NTSTATUS J250RenderSelectPrimary(J250_RENDER_KMD_ADAPTER *,CONST DXGKARG_SETVIDPNSOURCEADDRESS *,
                                 J250_PRIMARY_BIND,PVOID);
typedef struct J250_KMD_RENDER_OPS {
#ifdef J250_WP81_TIMING
    struct jp_state *Profile;
#endif
    PVOID Context;
    /* PASSIVE_LEVEL: actual execution backend is initialized and usable. */
    BOOLEAN (*Ready)(PVOID Context);
    /* <=DISPATCH_LEVEL, nonblocking, allocation-free; wake the retained worker. */
    VOID (*KickWorker)(PVOID Context);
    /* PASSIVE_LEVEL: prevent new hardware work, stop/join every CPU consumer,
     * prove all GPU DMA halted, and retain mappings on failure. No KMD lock is
     * held. Success authorizes abortion, never completion, of retained jobs. */
    NTSTATUS (*StopAndHalt)(PVOID Context);
    /* PASSIVE_LEVEL: real hardware reinitialization; no KMD lock is held. */
    NTSTATUS (*Restart)(PVOID Context);
#ifdef J250_WP81_RENDER
    ULONG (*PathRotation)(PVOID Context);
#endif
} J250_KMD_RENDER_OPS;

/* Private command generated only by DxgkDdiPresent. */
#define J250_KMD_FLIP 0x464c4950u
typedef struct J250_KMD_RENDER_WORK {
    ULONG PacketToken, Epoch, SubmissionFenceId, ContextId;
    BOOLEAN NullRendering, ContextSwitch;
    HANDLE RuntimeDevice;
    /* Immutable, retained until Complete or a successfully joined/halted TDR.
     * Commands contain private core handles, never unvalidated user PM4.
     * ContextSwitch work has Job == NULL, RuntimeDevice == NULL and ContextId
     * == 0. The backend must establish a genuinely quiescent null context before
     * completing this ordered barrier, including when NullRendering was set.
     * No previous resource may remain bound to an asynchronous GPU DMA client. */
    const struct j250_render_job *Job;
/* Consecutive direct draws run as one worker packet: bindings are validated
 * and cache-flushed once, and a single fence retires the whole group. */
#ifdef J250_TEST_DIRECT_BLEND
#define J250_EXTRA_DRAWS 6u
#else
#define J250_EXTRA_DRAWS 2u
#endif
    const struct j250_render_job *ExtraJob[J250_EXTRA_DRAWS];
    ULONG ExtraToken[J250_EXTRA_DRAWS],ExtraCount;
    ULONG TileFlags;
} J250_KMD_RENDER_WORK;

typedef struct J250_KMD_ALLOCATION_SNAPSHOT {
    ULONG CoreHandle, GpuAddress, ByteLength, ResidentPageCount, WriteAccess;
    ULONG WriteCombined;
    HANDLE RuntimeDevice;
    struct j250_vm *AddressSpace;
    const uint32_t *PhysicalPages;
    struct j250_render_resource_desc Description;
    ULONG SubresourceCount;
    struct j250_render_subresource Subresource[J250_RENDER_MAX_SUBRESOURCES];
} J250_KMD_ALLOCATION_SNAPSHOT;

typedef struct J250_KMD_PAGING_OPS {
    PVOID Context;
    /* Must report actual configured aperture/backend readiness. */
    BOOLEAN (*Ready)(PVOID Context);
    /* Serialize rendering, prove every GPU DMA client halted, select the
     * correct address space, and authorize exactly the supplied OS MDL pages.
     * The PFN array is a private immutable capture, NOT UMD data. Enter must
     * arrange lifetime pinning if a poisoned VM requires backing retention.
     * For unmapping, the backend owns an independent OS DummyPage pin until
     * EVERY dummy alias is cleared and every root that can reach it is detached.
     * That pin can outlive the KMD allocation and adapter metadata in this file.
     * A NULL runtimeDevice is the OS's adapter/system allocation case.
     */
    NTSTATUS (*Enter)(PVOID Context, HANDLE runtimeDevice, ULONG allocationToken,
                      PMDL osMdl, ULONG mdlOffsetPages,
                      const uint32_t *physicalPages, ULONG pageCount,
                      BOOLEAN unmapping, PHYSICAL_ADDRESS dummyPage,
                      struct j250_vm **addressSpace);
    /* Must preserve halt and retained backing on a poisoned/failed update.
     * Blocking a VM is not unmapping it: even the empty blocked root still
     * references table storage, and an old root can retain live/dummy aliases.
     * DestroyAdapter below does not detach roots or release backend page pins.
     * addressSpace can be NULL if Enter incorrectly returned success without
     * an address space; Leave must still release its synchronization in that
     * case. No backend callback may keep a temporary physicalPages pointer after
     * Leave; copy/retain any required state before returning. */
    NTSTATUS (*Leave)(PVOID Context, struct j250_vm *, int vmResult);
} J250_KMD_PAGING_OPS;

/* Platform implementation must protect ProbeForRead and the complete copy with
 * genuine ARM Windows exception handling. No unchecked-C fallback is permitted.
 * This boundary exists because LLVM19's ARMNT backend does not lower __try. */
NTSTATUS J250SafeCopyCommand(PVOID destination, CONST VOID *userSource, SIZE_T bytes);

NTSTATUS J250RenderKmdCreateAdapter(const DXGKRNL_INTERFACE *, const J250_KMD_PAGING_OPS *,
                                   J250_RENDER_KMD_ADAPTER **);
NTSTATUS J250RenderKmdDestroyAdapter(J250_RENDER_KMD_ADAPTER *);
#ifdef J250_WP81_RENDER
VOID J250RenderTrackPressure(J250_RENDER_KMD_ADAPTER *,volatile ULONG *,volatile ULONG *);
#endif
VOID J250RenderKmdCollect(J250_RENDER_KMD_ADAPTER *);
/* Render/Patch code passes the OS allocation-list open handle here,
 * never a handle read from UMD private bytes. Success pins the allocation
 * until ReleaseAllocation, and enforces per-device open/read-only access. */
NTSTATUS J250RenderKmdPinAllocation(HANDLE context, HANDLE deviceSpecificAllocation,
                                  BOOLEAN forWrite, uint32_t *coreHandle);
NTSTATUS J250RenderKmdReleaseAllocation(J250_RENDER_KMD_ADAPTER *, uint32_t coreHandle);

/* Bind once before exposing the render DDIs. Requires real Dxgk notification,
 * synchronization and DPC callbacks. Does not register or advertise caps. */
NTSTATUS J250RenderKmdConfigureRendering(J250_RENDER_KMD_ADAPTER *, const J250_KMD_RENDER_OPS *);
/* One serialized PASSIVE worker loops Dequeue until STATUS_NO_MORE_ENTRIES.
 * Dequeue also delivers pending boundary-preemption notifications. Complete
 * accepts the genuine backend result; failure retains every affected reference.
 * OS completion notification occurs only after success via SynchronizeExecution.
 */
NTSTATUS J250RenderKmdDequeue(J250_RENDER_KMD_ADAPTER *, J250_KMD_RENDER_WORK *);
NTSTATUS J250RenderKmdComplete(J250_RENDER_KMD_ADAPTER *, ULONG packetToken,
                             ULONG epoch, NTSTATUS backendResult);
/* PASSIVE_LEVEL, only for the active retained work. GPU address uses the real
 * VidMm ResidentStart, never the logical allocator offset. Returned page/table
 * pointers are borrowed only until that work completes or TDR joins the worker.
 * The backend must serialize address-space mutation with hardware execution. */
NTSTATUS J250RenderKmdGetAllocationSnapshot(J250_RENDER_KMD_ADAPTER *, ULONG packetToken,
    ULONG coreHandle, J250_KMD_ALLOCATION_SNAPSHOT *);
VOID J250RenderKmdDpc(J250_RENDER_KMD_ADAPTER *);

DXGKDDI_CREATEDEVICE J250RenderCreateDevice;
DXGKDDI_DESTROYDEVICE J250RenderDestroyDevice;
DXGKDDI_CREATECONTEXT J250RenderCreateContext;
DXGKDDI_DESTROYCONTEXT J250RenderDestroyContext;
DXGKDDI_CREATEALLOCATION J250RenderCreateAllocation;
DXGKDDI_DESTROYALLOCATION J250RenderDestroyAllocation;
DXGKDDI_OPENALLOCATIONINFO J250RenderOpenAllocation;
DXGKDDI_CLOSEALLOCATION J250RenderCloseAllocation;
DXGKDDI_DESCRIBEALLOCATION J250RenderDescribeAllocation;
DXGKDDI_GETSTANDARDALLOCATIONDRIVERDATA J250RenderStandardAllocation;
DXGKDDI_QUERYADAPTERINFO J250RenderQuerySegments;
DXGKDDI_BUILDPAGINGBUFFER J250RenderBuildPagingBuffer;
DXGKDDI_RENDER J250RenderCommands;
DXGKDDI_RENDERKM J250RenderKm;
DXGKDDI_PRESENT J250RenderPresent;
VOID J250RenderBindDdis(DRIVER_INITIALIZATION_DATA *);
DXGKDDI_PATCH J250RenderPatch;
DXGKDDI_SUBMITCOMMAND J250RenderSubmitCommand;
DXGKDDI_CANCELCOMMAND J250RenderCancelCommand;
DXGKDDI_PREEMPTCOMMAND J250RenderPreemptCommand;
DXGKDDI_QUERYCURRENTFENCE J250RenderQueryCurrentFence;
DXGKDDI_RESETFROMTIMEOUT J250RenderResetFromTimeout;
DXGKDDI_RESTARTFROMTIMEOUT J250RenderRestartFromTimeout;

/* Allocation descriptions use j250_render_resource_desc. There is no owner
 * ID or kernel handle in the untrusted private-data ABI. OpenAllocation uses
 * DxgkCbGetHandleData to resolve OS-validated allocation handles. The
 * Render DDI resolves the OS allocation list and its device-specific
 * open handles before translating to internal generational core handles.
 */
#endif
