/* SPDX-License-Identifier: MIT */
#include "j250_kmd_objects.h"
#include "j250_panel_damage.h"
#ifdef J250_WP81_TIMING
#include "j250_profile.h"
#endif

#define ADAPTER_MAGIC 0x414b524au
#define DEVICE_MAGIC 0x444b524au
#define CONTEXT_MAGIC 0x434b524au
#define ALLOCATION_MAGIC 0x4c4b524au
#define OPEN_MAGIC 0x4f4b524au
#define OBJECT_TAG 'rK2J'
#define CORE_OWNER 1u
#define PRIVATE_DMA_BYTES 65536u
#define PRIVATE_DMA_METADATA 64u
#define RENDER_USER_PACKET_LIMIT 128u
/* At most 128 retained user packets can separate null-context barriers.
 * Adjacent queued barriers coalesce. Two additional entries cover the active
 * barrier and a just-completed barrier whose metadata is being retired. */
#define RENDER_SYSTEM_PACKET_LIMIT (RENDER_USER_PACKET_LIMIT+2u)
#define RENDER_PACKET_LIMIT (RENDER_USER_PACKET_LIMIT+RENDER_SYSTEM_PACKET_LIMIT)
#define RENDER_TOKEN_INDEX_MASK 511u
#define RENDER_TOKEN_SHIFT 9u
#define RENDER_TOKEN_GENERATION_MAX 0x7fffffu
#define RENDER_DMA_MAGIC 0x32444b4au
#define RENDER_PRIVATE_MAGIC 0x32504b4au
#define RENDER_PATCH_ID 0x32524b4au
#define RENDER_DMA_HEADER_BYTES 16u
#define RENDER_WIRE_MAX_BYTES (J250_RENDER_BATCH_HEADER_BYTES+J250_RENDER_MAX_COMMANDS*J250_RENDER_COMMAND_BYTES)

_Static_assert(sizeof(void *) == 4u && sizeof(SIZE_T) == 4u, "this bridge targets ARM32");

typedef struct J250_KMD_DEVICE J250_KMD_DEVICE;
typedef struct J250_KMD_ALLOCATION J250_KMD_ALLOCATION;
typedef struct J250_KMD_RENDER_PACKET J250_KMD_RENDER_PACKET;
enum { RENDER_DISABLED=0, RENDER_RUNNING=1, RENDER_FAULTED=2,
       RENDER_RESETTING=3, RENDER_STOPPED=4 };
enum { PACKET_PREPARED=1, PACKET_QUEUED=2, PACKET_ACTIVE=3, PACKET_PREEMPTED=4, PACKET_PATCHING=5 };

struct J250_RENDER_KMD_ADAPTER {
    ULONG Magic;
    KMUTEX Mutex;
    DXGKRNL_INTERFACE Dxgk;
    J250_KMD_PAGING_OPS Paging;
    struct j250_resource_manager *Manager;
    /* Create/Open are serialized by Mutex. Keep the 512-entry rollback
     * lists off the ARM kernel stack, including the single-surface case. */
    union {
        J250_KMD_ALLOCATION *created[J250_RENDER_MAX_ALLOCATION_BATCH];
        struct J250_KMD_OPEN *opened[J250_RENDER_MAX_ALLOCATION_BATCH];
    } batch;
#ifdef J250_WP81_RENDER
    volatile ULONG *Pressure,*Lifetime;
#endif
    struct j250_render_scheduler *Scheduler;
    LIST_ENTRY Devices, Contexts, Allocations;
    ULONG NextIdentifier;
    KSPIN_LOCK RenderLock;
    J250_KMD_RENDER_OPS RenderOps;
#ifdef J250_WP81_RENDER
    ULONG PresentFailure[12];
#endif
    ULONG RenderState, RenderEpoch, PacketCount, LastSubmitted, LastCompleted, LastIssued;
    /* LastReported is serialized by DxgkCbSynchronizeExecution. Adapter reset
     * changes it only after joining the worker under OS level-3 exclusion. */
    ULONG LastReported;
    ULONG PendingNotifies;
    BOOLEAN HaveSubmitted, HaveCompleted, HaveReported, HaveIssued, PreemptPending;
    ULONG PreemptionFence, PacketGeneration[RENDER_PACKET_LIMIT];
    J250_KMD_RENDER_PACKET *Packet[RENDER_PACKET_LIMIT], *ActivePacket,*Extra[J250_EXTRA_DRAWS];
    ULONG ExtraCount;
    J250_KMD_RENDER_PACKET *SystemPackets;
    LIST_ENTRY RenderQueue;
};
struct J250_KMD_DEVICE {
    ULONG Magic, Identifier, ContextCount, OpenCount;
    J250_RENDER_KMD_ADAPTER *Adapter;
    HANDLE RuntimeHandle;
    LIST_ENTRY Link, Opens;
};
typedef struct J250_KMD_CONTEXT {
    ULONG Magic, Identifier, PacketCount;
    BOOLEAN Gdi;
    J250_KMD_DEVICE *Device;
    HANDLE RuntimeHandle;
    LIST_ENTRY Link;
} J250_KMD_CONTEXT;
struct J250_KMD_ALLOCATION {
    ULONG Magic, OpenCount;
    uint32_t CoreHandle;
    BOOLEAN DestroyPending, Resident, Poisoned, Primary;
    BOOLEAN WriteCombined;
    D3DDDI_ROTATION PrimaryRotation;
    J250_RENDER_KMD_ADAPTER *Adapter;
    LIST_ENTRY Link;
    DXGK_ALLOCATIONUSAGEHINT Usage;
    ULONG ResidentStart, ResidentPageCount;
    ULONG Executing;
    uint32_t *PhysicalPages;
    struct j250_vm *AddressSpace;
};
typedef struct J250_KMD_OPEN {
    ULONG Magic;
    J250_KMD_DEVICE *Device;
    J250_KMD_ALLOCATION *Allocation;
    BOOLEAN ReadOnly, ClosePending;
    ULONG PacketReferences;
    LIST_ENTRY Link;
} J250_KMD_OPEN;

typedef struct J250_KMD_PACKET_BINDING {
    ULONG AllocationIndex, WriteAccess, GpuAddress;
    J250_KMD_OPEN *Open;
} J250_KMD_PACKET_BINDING;
typedef struct J250_KMD_RENDER_PAYLOAD {
    struct j250_render_job Job;
    J250_KMD_PACKET_BINDING Binding[J250_RENDER_MAX_ALLOCATION_LIST];
    DXGK_ALLOCATIONLIST CapturedAllocations[DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT];
    UCHAR Wire[RENDER_WIRE_MAX_BYTES];
} J250_KMD_RENDER_PAYLOAD;
struct J250_KMD_RENDER_PACKET {
    ULONG Token, Epoch, State, DmaBytes, PrivateBytes, BindingCount;
    ULONG Fence, PatchFence;
    BOOLEAN Patched, HasPatchFence, NullRendering, ContextSwitch, Present;
    J250_KMD_CONTEXT *Context;
    LIST_ENTRY QueueLink;
    J250_KMD_RENDER_PAYLOAD *Payload;
};
typedef struct J250_KMD_DMA_PRIVATE {
    ULONG Magic, Version, Token, Epoch, DmaBytes, PrivateBytes, BindingCount, ContextId;
    ULONG Reserved[8];
} J250_KMD_DMA_PRIVATE;
_Static_assert(sizeof(J250_KMD_DMA_PRIVATE)==PRIVATE_DMA_METADATA,"private DMA size");

static NTSTATUS status_of(int result)
{
    switch (result) {
    case J250_RENDER_OK: return STATUS_SUCCESS;
    case J250_RENDER_NO_MEMORY: return STATUS_INSUFFICIENT_RESOURCES;
    case J250_RENDER_ACCESS_DENIED: return STATUS_ACCESS_DENIED;
    case J250_RENDER_UNSUPPORTED: return STATUS_NOT_SUPPORTED;
    case J250_RENDER_BUSY: case J250_RENDER_QUEUE_FULL: return STATUS_DEVICE_BUSY;
    case J250_RENDER_EXHAUSTED: return STATUS_INTEGER_OVERFLOW;
    default: return STATUS_INVALID_PARAMETER;
    }
}
static BOOLEAN adapter_valid(const J250_RENDER_KMD_ADAPTER *a)
{
    return a && a->Magic == ADAPTER_MAGIC && a->Manager && a->Scheduler;
}
static VOID lock_adapter(J250_RENDER_KMD_ADAPTER *a)
{
    (void)KeWaitForSingleObject(&a->Mutex, Executive, KernelMode, FALSE, NULL);
}
#ifdef J250_WP81_RENDER
VOID J250RenderTrackPressure(J250_RENDER_KMD_ADAPTER *a,volatile ULONG *p,volatile ULONG *life)
{
    for(ULONG i=0;i<6;i++)p[i]=0;
    a->Pressure=p;
    for(ULONG i=0;i<64;i++)life[i]=0;
    life[0]=0x31464c4a; /* JLF1, after the immutable 256-byte JGPU record */
    a->Lifetime=life;
}
/* Capture the retained set on device creation, not on the draw hot path.
 * The last 12 bins group texture dimensions and flags; no pixel data. */
static void lifetime_locked(J250_RENDER_KMD_ADAPTER *a)
{
    volatile ULONG *v=a->Lifetime;
    if(!v)return;
    ++v[1];
    for(ULONG i=5;i<64;i++)if(i!=14&&i!=15)v[i]=0;
    for(PLIST_ENTRY e=a->Devices.Flink;e!=&a->Devices;e=e->Flink){
        J250_KMD_DEVICE *d=CONTAINING_RECORD(e,J250_KMD_DEVICE,Link);
        ++v[5];v[6]+=d->ContextCount;v[7]+=d->OpenCount;
    }
    for(PLIST_ENTRY e=a->Allocations.Flink;e!=&a->Allocations;e=e->Flink){
        J250_KMD_ALLOCATION *p=CONTAINING_RECORD(e,J250_KMD_ALLOCATION,Link);
        const struct j250_render_resource *r;
        ++v[8];v[9]+=p->Resident;v[10]+=p->DestroyPending;v[11]+=p->Poisoned;
        if(!p->OpenCount)++v[12];
        if(j250_rm_lookup_retained(a->Manager,p->CoreHandle,&r)!=J250_RENDER_OK)continue;
        if(r->desc.kind!=J250_RENDER_TEXTURE2D){++v[13];continue;}
        ULONG key=(r->desc.width<<16)|r->desc.height;
        ULONG flags=(r->desc.format<<24)|r->desc.bind_flags;
        for(ULONG i=16;i<64;i+=4){
            if(v[i]&&(v[i]!=key||v[i+1]!=flags))continue;
            v[i]=key;v[i+1]=flags;++v[i+2];v[i+3]+=r->allocation_bytes>>12;
            break;
        }
    }
    ++v[1];
}
#endif
static VOID unlock_adapter(J250_RENDER_KMD_ADAPTER *a)
{
#ifdef J250_WP81_RENDER
    volatile ULONG *p=a->Pressure;
    if(p){
        p[0]=a->Manager->live_count;p[1]=a->Manager->live_pages;
        if(p[0]>p[2]){
            p[2]=p[0];
            if(p[0]>=1024u && !(p[0]&255u))lifetime_locked(a);
        }
        if(p[1]>p[3])p[3]=p[1];
    }
#endif
    (void)KeReleaseMutex(&a->Mutex, FALSE);
}
static J250_KMD_ALLOCATION *find_allocation(J250_RENDER_KMD_ADAPTER *a, HANDLE handle)
{
    PLIST_ENTRY e;
    for (e = a->Allocations.Flink; e != &a->Allocations; e = e->Flink) {
        J250_KMD_ALLOCATION *p = CONTAINING_RECORD(e, J250_KMD_ALLOCATION, Link);
        if ((HANDLE)p == handle && p->Magic == ALLOCATION_MAGIC) return p;
    }
    return NULL;
}
static J250_KMD_OPEN *find_open(J250_KMD_DEVICE *d, HANDLE handle)
{
    PLIST_ENTRY e;
    for (e = d->Opens.Flink; e != &d->Opens; e = e->Flink) {
        J250_KMD_OPEN *p = CONTAINING_RECORD(e, J250_KMD_OPEN, Link);
        if ((HANDLE)p == handle && p->Magic == OPEN_MAGIC && !p->ClosePending) return p;
    }
    return NULL;
}
static J250_KMD_DEVICE *find_device(J250_RENDER_KMD_ADAPTER *a, HANDLE handle)
{
    PLIST_ENTRY e;
    for (e = a->Devices.Flink; e != &a->Devices; e = e->Flink) {
        J250_KMD_DEVICE *p = CONTAINING_RECORD(e, J250_KMD_DEVICE, Link);
        if ((HANDLE)p == handle && p->Magic == DEVICE_MAGIC) return p;
    }
    return NULL;
}
static J250_KMD_CONTEXT *find_context(J250_RENDER_KMD_ADAPTER *a, HANDLE handle)
{
    PLIST_ENTRY e;
    for(e=a->Contexts.Flink;e!=&a->Contexts;e=e->Flink){
        J250_KMD_CONTEXT *p=CONTAINING_RECORD(e,J250_KMD_CONTEXT,Link);
        if((HANDLE)p==handle&&p->Magic==CONTEXT_MAGIC)return p;
    }
    return NULL;
}
static D3DDDIFORMAT windows_format(ULONG format)
{
    switch (format) {
    case J250_RENDER_FORMAT_BGRA8: return D3DDDIFMT_A8R8G8B8;
    case J250_RENDER_FORMAT_BGRX8: return D3DDDIFMT_X8R8G8B8;
    case J250_RENDER_FORMAT_RGBA8: return D3DDDIFMT_A8B8G8R8;
    case J250_RENDER_FORMAT_RGBX8: return D3DDDIFMT_X8B8G8R8;
    case J250_RENDER_FORMAT_A8: return D3DDDIFMT_A8;
    case J250_RENDER_FORMAT_R8: return D3DDDIFMT_R8;
    case J250_RENDER_FORMAT_D24S8: return D3DDDIFMT_D24S8;
    default: return D3DDDIFMT_UNKNOWN;
    }
}
static ULONG private_format(D3DDDIFORMAT format)
{
    switch (format) {
    case D3DDDIFMT_A8R8G8B8: return J250_RENDER_FORMAT_BGRA8;
    case D3DDDIFMT_R8: return J250_RENDER_FORMAT_R8;
    case D3DDDIFMT_X8R8G8B8: return J250_RENDER_FORMAT_BGRX8;
    case D3DDDIFMT_A8B8G8R8: return J250_RENDER_FORMAT_RGBA8;
    case D3DDDIFMT_X8B8G8R8: return J250_RENDER_FORMAT_RGBX8;
    default: return J250_RENDER_FORMAT_RAW;
    }
}
static VOID collect_locked(J250_RENDER_KMD_ADAPTER *a)
{
    PLIST_ENTRY de;
    PLIST_ENTRY e = a->Allocations.Flink;
    for(de=a->Devices.Flink;de!=&a->Devices;de=de->Flink){
        J250_KMD_DEVICE *d=CONTAINING_RECORD(de,J250_KMD_DEVICE,Link);
        PLIST_ENTRY oe=d->Opens.Flink;
        while(oe!=&d->Opens){
            J250_KMD_OPEN *opened=CONTAINING_RECORD(oe,J250_KMD_OPEN,Link);oe=oe->Flink;
            if(!opened->ClosePending||opened->PacketReferences)continue;
            RemoveEntryList(&opened->Link);--d->OpenCount;--opened->Allocation->OpenCount;
            (void)j250_rm_release(a->Manager,opened->Allocation->CoreHandle);
            opened->Magic=0u;ExFreePoolWithTag(opened,OBJECT_TAG);
        }
    }
    while (e != &a->Allocations) {
        J250_KMD_ALLOCATION *p = CONTAINING_RECORD(e, J250_KMD_ALLOCATION, Link);
        const struct j250_render_resource *r;
        e = e->Flink;
        if (!p->DestroyPending || p->OpenCount || p->Resident || p->Poisoned) continue;
        if (j250_rm_lookup_retained(a->Manager, p->CoreHandle, &r) == J250_RENDER_OK) continue;
        RemoveEntryList(&p->Link); p->Magic = 0;
        ExFreePoolWithTag(p, OBJECT_TAG);
    }
}
VOID J250RenderKmdCollect(J250_RENDER_KMD_ADAPTER *a)
{
    if (!adapter_valid(a)) return;
    lock_adapter(a); collect_locked(a); unlock_adapter(a);
}

NTSTATUS J250RenderKmdCreateAdapter(const DXGKRNL_INTERFACE *dxgk,
    const J250_KMD_PAGING_OPS *paging, J250_RENDER_KMD_ADAPTER **out)
{
    J250_RENDER_KMD_ADAPTER *a;
    if (out) *out = NULL;
    if (!dxgk || !out || !dxgk->DxgkCbGetHandleData) return STATUS_INVALID_PARAMETER;
    a = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a), OBJECT_TAG);
    if (!a) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(a, sizeof(*a));
    a->Manager = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a->Manager), OBJECT_TAG);
    a->Scheduler = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a->Scheduler), OBJECT_TAG);
    if (!a->Manager || !a->Scheduler) {
        if (a->Manager) ExFreePoolWithTag(a->Manager, OBJECT_TAG);
        if (a->Scheduler) ExFreePoolWithTag(a->Scheduler, OBJECT_TAG);
        ExFreePoolWithTag(a, OBJECT_TAG); return STATUS_INSUFFICIENT_RESOURCES;
    }
    (void)j250_rm_init(a->Manager, J250_VM_BYTES, 4096u);
#ifdef J250_WP81_RENDER
    a->Manager->external_placement=1;
#endif
    (void)j250_sched_init(a->Scheduler, a->Manager);
    KeInitializeMutex(&a->Mutex, 0u);
    KeInitializeSpinLock(&a->RenderLock);InitializeListHead(&a->RenderQueue);
    a->RenderEpoch=1u;
    InitializeListHead(&a->Devices); InitializeListHead(&a->Contexts);
    InitializeListHead(&a->Allocations);
    a->Dxgk = *dxgk;
    if (paging) a->Paging = *paging;
    a->NextIdentifier = 2u; a->Magic = ADAPTER_MAGIC;
    *out = a; return STATUS_SUCCESS;
}

NTSTATUS J250RenderKmdDestroyAdapter(J250_RENDER_KMD_ADAPTER *a)
{
    if (!adapter_valid(a)) return STATUS_INVALID_PARAMETER;
    lock_adapter(a); collect_locked(a);
    if (!IsListEmpty(&a->Devices) || !IsListEmpty(&a->Contexts) ||
        !IsListEmpty(&a->Allocations) || a->Manager->live_count || a->Scheduler->count || a->PacketCount) {
        unlock_adapter(a); return STATUS_DEVICE_BUSY;
    }
    a->Magic = 0; unlock_adapter(a);
    if(a->SystemPackets)ExFreePoolWithTag(a->SystemPackets,OBJECT_TAG);
    ExFreePoolWithTag(a->Manager, OBJECT_TAG);
    ExFreePoolWithTag(a->Scheduler, OBJECT_TAG);
    ExFreePoolWithTag(a, OBJECT_TAG);
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderCreateDevice(CONST HANDLE handle, DXGKARG_CREATEDEVICE *args)
{
    J250_RENDER_KMD_ADAPTER *a = handle;
    J250_KMD_DEVICE *d;
    if (!adapter_valid(a) || !args || (args->Flags.Value & 0x7ffffffcu))
        return STATUS_INVALID_PARAMETER;
    d = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*d), OBJECT_TAG);
    if (!d) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(d, sizeof(*d));
    lock_adapter(a);
    if (!a->NextIdentifier || a->NextIdentifier == UINT32_MAX) {
        unlock_adapter(a); ExFreePoolWithTag(d, OBJECT_TAG); return STATUS_INTEGER_OVERFLOW;
    }
    d->Magic = DEVICE_MAGIC; d->Adapter = a; d->RuntimeHandle = args->hDevice;
    d->Identifier = a->NextIdentifier++; InitializeListHead(&d->Opens);
    InsertTailList(&a->Devices, &d->Link); args->hDevice = d;
#ifdef J250_WP81_RENDER
    lifetime_locked(a);
#endif
    unlock_adapter(a); return STATUS_SUCCESS;
}
NTSTATUS APIENTRY J250RenderDestroyDevice(CONST HANDLE handle)
{
    J250_KMD_DEVICE *d = handle;
    J250_RENDER_KMD_ADAPTER *a;
    if (!d || d->Magic != DEVICE_MAGIC || !adapter_valid(d->Adapter)) return STATUS_INVALID_PARAMETER;
    a = d->Adapter; lock_adapter(a);
    if (find_device(a, d) != d) { unlock_adapter(a); return STATUS_INVALID_PARAMETER; }
    if (d->ContextCount || d->OpenCount || !IsListEmpty(&d->Opens)) {
#ifdef J250_WP81_RENDER
        if(a->Lifetime)++a->Lifetime[3];
#endif
        unlock_adapter(a); return STATUS_DEVICE_BUSY;
    }
#ifdef J250_WP81_RENDER
    if(a->Lifetime)++a->Lifetime[2];
#endif
    RemoveEntryList(&d->Link); d->Magic = 0; unlock_adapter(a);
    ExFreePoolWithTag(d, OBJECT_TAG); return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderCreateContext(CONST HANDLE handle, DXGKARG_CREATECONTEXT *args)
{
    J250_KMD_DEVICE *d = handle;
    J250_RENDER_KMD_ADAPTER *a;
    J250_KMD_CONTEXT *c;
    if (!d || d->Magic != DEVICE_MAGIC || !adapter_valid(d->Adapter) || !args ||
        args->NodeOrdinal != 0u || (args->EngineAffinity & ~1u) != 0u ||
        (args->Flags.Value & ~3u) || args->PrivateDriverDataSize) return STATUS_INVALID_PARAMETER;
    a = d->Adapter;
    c = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*c), OBJECT_TAG);
    if (!c) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(c, sizeof(*c)); lock_adapter(a);
    if (find_device(a, d) != d || !a->NextIdentifier || a->NextIdentifier == UINT32_MAX) {
        unlock_adapter(a); ExFreePoolWithTag(c, OBJECT_TAG); return STATUS_INVALID_PARAMETER;
    }
    c->Gdi = args->Flags.GdiContext; c->Magic = CONTEXT_MAGIC; c->Device = d; c->RuntimeHandle = args->hContext;
    c->Identifier = a->NextIdentifier++;
    InsertTailList(&a->Contexts, &c->Link); ++d->ContextCount;
    RtlZeroMemory(&args->ContextInfo, sizeof(args->ContextInfo));
    args->ContextInfo.DmaBufferSize = PRIVATE_DMA_BYTES;
    args->ContextInfo.DmaBufferSegmentSet = 0u; /* CPU-consumed system-memory command stream */
    args->ContextInfo.DmaBufferPrivateDataSize = PRIVATE_DMA_METADATA;
    args->ContextInfo.AllocationListSize = args->Flags.GdiContext ? DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT : 128u;
    args->ContextInfo.PatchLocationListSize = 128u;
    args->hContext = c;
    unlock_adapter(a); return STATUS_SUCCESS;
}
NTSTATUS APIENTRY J250RenderDestroyContext(CONST HANDLE handle)
{
    J250_KMD_CONTEXT *c = handle;
    J250_RENDER_KMD_ADAPTER *a;
    ULONG i;
    if (!c || c->Magic != CONTEXT_MAGIC || !c->Device ||
        c->Device->Magic != DEVICE_MAGIC || !adapter_valid(c->Device->Adapter)) return STATUS_INVALID_PARAMETER;
    a = c->Device->Adapter; lock_adapter(a);
    if(find_context(a,c)!=c){unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
    if(c->PacketCount){unlock_adapter(a);return STATUS_DEVICE_BUSY;}
    for (i = 0; i < a->Scheduler->count; ++i) {
        const struct j250_render_job *job = &a->Scheduler->queue[(a->Scheduler->head+i)%J250_RENDER_QUEUE_DEPTH];
        if (job->context_id == c->Identifier) { unlock_adapter(a); return STATUS_DEVICE_BUSY; }
    }
    RemoveEntryList(&c->Link); --c->Device->ContextCount; c->Magic = 0;
    unlock_adapter(a); ExFreePoolWithTag(c, OBJECT_TAG); return STATUS_SUCCESS;
}

NTSTATUS J250RenderKmdPinAllocation(HANDLE handle,HANDLE openHandle,BOOLEAN write,uint32_t *token)
{
    J250_KMD_CONTEXT *c=handle;
    J250_RENDER_KMD_ADAPTER *a;
    J250_KMD_OPEN *opened;
    NTSTATUS status;
    if(token)*token=0u;
    if(!token||!c||c->Magic!=CONTEXT_MAGIC||!c->Device||
       c->Device->Magic!=DEVICE_MAGIC||!adapter_valid(c->Device->Adapter))return STATUS_INVALID_PARAMETER;
    a=c->Device->Adapter;lock_adapter(a);
    if(find_context(a,c)!=c){unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
    opened=find_open(c->Device,openHandle);
    if(!opened||opened->Allocation->DestroyPending||opened->Allocation->Poisoned){
        unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    if(write&&opened->ReadOnly){unlock_adapter(a);return STATUS_ACCESS_DENIED;}
    status=status_of(j250_rm_acquire(a->Manager,CORE_OWNER,opened->Allocation->CoreHandle));
    if(NT_SUCCESS(status))*token=opened->Allocation->CoreHandle;
    unlock_adapter(a);return status;
}
NTSTATUS J250RenderKmdReleaseAllocation(J250_RENDER_KMD_ADAPTER *a,uint32_t token)
{
    NTSTATUS status;
    if(!adapter_valid(a))return STATUS_INVALID_PARAMETER;
    lock_adapter(a);status=status_of(j250_rm_release(a->Manager,token));
    if(NT_SUCCESS(status))collect_locked(a);
    unlock_adapter(a);return status;
}

static BOOLEAN PrimarySize(ULONG w,ULONG h)
{ return j250_primary_size(w,h); }

NTSTATUS J250RenderSelectPrimary(J250_RENDER_KMD_ADAPTER *a,CONST DXGKARG_SETVIDPNSOURCEADDRESS *q,
                                 J250_PRIMARY_BIND bind,PVOID context)
{
    J250_KMD_ALLOCATION *p;
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    if(!adapter_valid(a)||!q||!bind||q->VidPnSourceId)return STATUS_INVALID_PARAMETER;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL || (q->Flags.Value&~0x23U))return STATUS_NOT_SUPPORTED;
    lock_adapter(a);
    if(!q->hAllocation){
        if(!q->PrimarySegment&&!q->PrimaryAddress.QuadPart)status=bind(context,0,0,0,0);
    }else{
        p=find_allocation(a,q->hAllocation);
        if(p&&p->Primary&&p->Resident&&!p->Poisoned&&!p->DestroyPending&&
           q->PrimarySegment==1&&
           (q->PrimaryAddress.QuadPart==(LONGLONG)p->ResidentStart*PAGE_SIZE ||
            q->PrimaryAddress.QuadPart==J250_VM_BASE+(LONGLONG)p->ResidentStart*PAGE_SIZE))
            status=bind(context,p->CoreHandle,p->Usage.v1.Width,p->Usage.v1.Height,p->Usage.v1.Pitch);
    }
    unlock_adapter(a);
    return status;
}

NTSTATUS APIENTRY J250RenderCreateAllocation(CONST HANDLE handle, DXGKARG_CREATEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a = handle;
    J250_KMD_ALLOCATION **made;
    ULONG i, count = 0u;
    NTSTATUS status = STATUS_SUCCESS;
    if (!adapter_valid(a) || !args || !args->NumAllocations ||
        args->NumAllocations > J250_RENDER_MAX_ALLOCATION_BATCH || !args->pAllocationInfo ||
        (args->Flags.Value & ~1u) || args->hResource || args->PrivateDriverDataSize)
        return STATUS_INVALID_PARAMETER;
    lock_adapter(a);
    made=a->batch.created;
    for (i = 0; i < args->NumAllocations; ++i) {
        DXGK_ALLOCATIONINFO *info = &args->pAllocationInfo[i];
        J250_KMD_ALLOCATION *p;
        const struct j250_render_resource *r;
        int result;
        BOOLEAN primary=info->PrivateDriverDataSize==sizeof(J250_PRIMARY_DESC);
        if (!info->pPrivateDriverData || (!primary && info->PrivateDriverDataSize != J250_RENDER_RESOURCE_DESC_BYTES)) {
            status = STATUS_INVALID_PARAMETER; goto fail;
        }
        p = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*p), OBJECT_TAG);
        if (!p) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
        RtlZeroMemory(p, sizeof(*p));
        if(primary){
            J250_PRIMARY_DESC local;
            RtlCopyMemory(&local,info->pPrivateDriverData,sizeof(local));
            if(local.Tag!=PRIMARY_TAG||local.Rotation>D3DDDI_ROTATION_270||local.Desc.kind!=J250_RENDER_TEXTURE2D||
               !PrimarySize(local.Desc.width,local.Desc.height)||local.Desc.levels!=1||
               local.Desc.array_size!=1||!(local.Desc.bind_flags&J250_RENDER_BIND_COPY_DESTINATION)||
               (local.Desc.format!=J250_RENDER_FORMAT_BGRA8&&local.Desc.format!=J250_RENDER_FORMAT_BGRX8)){
                ExFreePoolWithTag(p,OBJECT_TAG);status=STATUS_INVALID_PARAMETER;goto fail;
            }
            p->Primary=TRUE;
            p->PrimaryRotation=(D3DDDI_ROTATION)local.Rotation;
            result=j250_rm_create(a->Manager,CORE_OWNER,&local.Desc,sizeof(local.Desc),&p->CoreHandle);
        }else result = j250_rm_create(a->Manager, CORE_OWNER, info->pPrivateDriverData,
                                info->PrivateDriverDataSize, &p->CoreHandle);
        if (result != J250_RENDER_OK) { ExFreePoolWithTag(p, OBJECT_TAG); status=status_of(result); goto fail; }
        (void)j250_rm_lookup(a->Manager, CORE_OWNER, p->CoreHandle, &r);
        if (r->desc.kind == J250_RENDER_TEXTURE2D && windows_format(r->desc.format) == D3DDDIFMT_UNKNOWN) {
            (void)j250_rm_destroy(a->Manager, CORE_OWNER, p->CoreHandle);
            ExFreePoolWithTag(p, OBJECT_TAG); status=STATUS_NOT_SUPPORTED; goto fail;
        }
        p->Magic=ALLOCATION_MAGIC; p->Adapter=a; made[count++]=p;
        p->Usage.Version=1u; p->Usage.v1.Format=windows_format(r->desc.format);
        p->Usage.v1.Width=r->desc.kind==J250_RENDER_BUFFER?r->desc.byte_length:r->desc.width;
        p->Usage.v1.Height=r->desc.kind==J250_RENDER_BUFFER?1u:r->desc.height;
        p->Usage.v1.Pitch=r->sub[0].row_pitch;
        p->Usage.v1.Flags.MipMap=r->desc.levels>1u;
        p->Usage.v1.Flags.Vertex=(r->desc.bind_flags&J250_RENDER_BIND_VERTEX_BUFFER)!=0u;
        p->Usage.v1.Flags.Index=(r->desc.bind_flags&J250_RENDER_BIND_INDEX_BUFFER)!=0u;
    }
    for (i=0; i<count; ++i) {
        DXGK_ALLOCATIONINFO *info=&args->pAllocationInfo[i];
        const struct j250_render_resource *r;
        (void)j250_rm_lookup(a->Manager,CORE_OWNER,made[i]->CoreHandle,&r);
        info->Alignment=J250_RENDER_PAGE_BYTES; info->Size=r->allocation_bytes;
        info->PitchAlignedSize=0u; info->HintedBank.Value=0u; info->PreferredSegment.Value=0u;
        info->PreferredSegment.SegmentId0=1u;
        info->SupportedReadSegmentSet=1u; info->SupportedWriteSegmentSet=1u;
        info->EvictionSegmentSet=0u; info->MaximumRenamingListLength=0u;
        /* Preserve all OS-reserved flag fields; CPU cache policy matches the
         * NC aperture implementation, and synchronous paging is required. */
        info->Flags.Value &= 0xffff8000u;
        info->Flags.CpuVisible=1u; info->Flags.SynchronousPaging=1u;
        /* VidMm owns the backing store. Existing mappings cannot inherit
         * the default write-combined policy from our output flags. */
        made[i]->WriteCombined=!(info->Flags.Cached||info->Flags.ExistingSysMem||
                                 info->Flags.ExistingKernelSysMem);
        info->AllocationPriority=D3DDDI_ALLOCATIONPRIORITY_NORMAL;
        info->hAllocation=made[i]; info->pAllocationUsageHint=&made[i]->Usage;
        InsertTailList(&a->Allocations,&made[i]->Link);
    }
    args->hResource=NULL; unlock_adapter(a); return STATUS_SUCCESS;
fail:
#ifdef J250_WP81_RENDER
    if(a->Pressure&&status==STATUS_INSUFFICIENT_RESOURCES){
        a->Pressure[4]++;
        a->Pressure[5]=a->Manager->live_count;
    }
#endif
    for(i=0;i<count;++i) {
        (void)j250_rm_destroy(a->Manager,CORE_OWNER,made[i]->CoreHandle);
        ExFreePoolWithTag(made[i],OBJECT_TAG);
    }
    unlock_adapter(a); return status;
}

NTSTATUS APIENTRY J250RenderDestroyAllocation(CONST HANDLE handle, CONST DXGKARG_DESTROYALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    ULONG i,j;
    if(!adapter_valid(a)||!args||args->NumAllocations>J250_RENDER_MAX_RESOURCES||
       (args->NumAllocations&&!args->pAllocationList)||args->hResource||(args->Flags.Value&~1u))
        return STATUS_INVALID_PARAMETER;
    lock_adapter(a);
    for(i=0;i<args->NumAllocations;++i) {
        J250_KMD_ALLOCATION *p=find_allocation(a,args->pAllocationList[i]);
        if(!p||p->DestroyPending) {unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
        if(p->Resident||p->Poisoned) {
#ifdef J250_WP81_RENDER
            if(a->Lifetime)++a->Lifetime[4];
#endif
            unlock_adapter(a);return STATUS_DEVICE_BUSY;
        }
        for(j=0;j<i;++j) if(args->pAllocationList[i]==args->pAllocationList[j]) {
            unlock_adapter(a);return STATUS_INVALID_PARAMETER;
        }
    }
    for(i=0;i<args->NumAllocations;++i) {
        J250_KMD_ALLOCATION *p=find_allocation(a,args->pAllocationList[i]);
        (void)j250_rm_destroy(a->Manager,CORE_OWNER,p->CoreHandle);p->DestroyPending=TRUE;
    }
    collect_locked(a);unlock_adapter(a);return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderOpenAllocation(CONST HANDLE handle, CONST DXGKARG_OPENALLOCATION *args)
{
    J250_KMD_DEVICE *d=handle;
    J250_RENDER_KMD_ADAPTER *a;
    J250_KMD_OPEN **made;
    ULONG i,count=0u;
    NTSTATUS status=STATUS_SUCCESS;
    if(!d||d->Magic!=DEVICE_MAGIC||!adapter_valid(d->Adapter)||!args||
       !args->NumAllocations||args->NumAllocations>J250_RENDER_MAX_ALLOCATION_BATCH||
       !args->pOpenAllocation||(args->Flags.Value&~3u)||args->PrivateDriverSize)
        return STATUS_INVALID_PARAMETER;
    a=d->Adapter;lock_adapter(a);
    made=a->batch.opened;
    for(i=0;i<args->NumAllocations;++i) {
        DXGKARGCB_GETHANDLEDATA query;
        J250_KMD_ALLOCATION *allocation;
        J250_KMD_OPEN *opened;
        const struct j250_render_resource *r;
        RtlZeroMemory(&query,sizeof(query));query.hObject=args->pOpenAllocation[i].hAllocation;
        query.Type=DXGK_HANDLE_ALLOCATION;query.Flags.DeviceSpecific=0u;
        allocation=find_allocation(a,a->Dxgk.DxgkCbGetHandleData(&query));
        if(!allocation||allocation->DestroyPending||allocation->Poisoned||
           j250_rm_lookup(a->Manager,CORE_OWNER,allocation->CoreHandle,&r)!=J250_RENDER_OK||
           args->SubresourceIndex>=r->subresource_count) {status=STATUS_INVALID_PARAMETER;goto fail;}
        opened=ExAllocatePoolWithTag(NonPagedPoolNx,sizeof(*opened),OBJECT_TAG);
        if(!opened){status=STATUS_INSUFFICIENT_RESOURCES;goto fail;}
        RtlZeroMemory(opened,sizeof(*opened));
        status=status_of(j250_rm_acquire(a->Manager,CORE_OWNER,allocation->CoreHandle));
        if(!NT_SUCCESS(status)){ExFreePoolWithTag(opened,OBJECT_TAG);goto fail;}
        opened->Magic=OPEN_MAGIC;opened->Device=d;opened->Allocation=allocation;
        opened->ReadOnly=args->Flags.ReadOnly;made[count++]=opened;
    }
    for(i=0;i<count;++i) {
        InsertTailList(&d->Opens,&made[i]->Link);++d->OpenCount;++made[i]->Allocation->OpenCount;
        args->pOpenAllocation[i].hDeviceSpecificAllocation=made[i];
    }
    if(count==1u){
        const struct j250_render_resource *r;
        (void)j250_rm_lookup(a->Manager,CORE_OWNER,made[0]->Allocation->CoreHandle,&r);
        /* WDK8.1 declares this argument const while documenting these fields
         * as outputs. Write only those documented output fields. */
        ((DXGKARG_OPENALLOCATION *)args)->SubresourceOffset=r->sub[args->SubresourceIndex].offset;
        ((DXGKARG_OPENALLOCATION *)args)->Pitch=r->sub[args->SubresourceIndex].row_pitch;
    }
    unlock_adapter(a);return STATUS_SUCCESS;
fail:
    for(i=0;i<count;++i) {
        (void)j250_rm_release(a->Manager,made[i]->Allocation->CoreHandle);
        ExFreePoolWithTag(made[i],OBJECT_TAG);
    }
    unlock_adapter(a);return status;
}

NTSTATUS APIENTRY J250RenderCloseAllocation(CONST HANDLE handle, CONST DXGKARG_CLOSEALLOCATION *args)
{
    J250_KMD_DEVICE *d=handle;
    J250_RENDER_KMD_ADAPTER *a;
    ULONG i,j;
    if(!d||d->Magic!=DEVICE_MAGIC||!adapter_valid(d->Adapter)||!args||
       args->NumAllocations>J250_RENDER_MAX_RESOURCES||
       (args->NumAllocations&&!args->pOpenHandleList))return STATUS_INVALID_PARAMETER;
    a=d->Adapter;lock_adapter(a);
    for(i=0;i<args->NumAllocations;++i) {
        if(!find_open(d,args->pOpenHandleList[i])){unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
        for(j=0;j<i;++j)if(args->pOpenHandleList[j]==args->pOpenHandleList[i]){
            unlock_adapter(a);return STATUS_INVALID_PARAMETER;
        }
    }
    for(i=0;i<args->NumAllocations;++i) {
        J250_KMD_OPEN *opened=find_open(d,args->pOpenHandleList[i]);
        opened->ClosePending=TRUE;
    }
    collect_locked(a);unlock_adapter(a);return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderDescribeAllocation(CONST HANDLE handle, DXGKARG_DESCRIBEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    J250_KMD_ALLOCATION *p;
    const struct j250_render_resource *r;
    if(!adapter_valid(a)||!args||(args->Flags.Value&~1u))return STATUS_INVALID_PARAMETER;
    lock_adapter(a);p=find_allocation(a,args->hAllocation);
    if(!p||p->DestroyPending||j250_rm_lookup(a->Manager,CORE_OWNER,p->CoreHandle,&r)!=J250_RENDER_OK){
        unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    args->Width=p->Usage.v1.Width;args->Height=p->Usage.v1.Height;args->Format=p->Usage.v1.Format;
    args->MultisampleMethod.NumSamples=1u;args->MultisampleMethod.NumQualityLevels=0u;
    args->RefreshRate.Numerator=p->Primary?60u:0u;args->RefreshRate.Denominator=1u;
    args->PrivateDriverFormatAttribute=0u;
    args->Rotation=p->PrimaryRotation?p->PrimaryRotation:D3DDDI_ROTATION_IDENTITY;
    unlock_adapter(a);return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderStandardAllocation(CONST HANDLE handle, DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    struct j250_render_resource_desc desc;
    ULONG width,height,pitch,format,capacity;
    if(!adapter_valid(a)||!args)return STATUS_INVALID_PARAMETER;
    switch(args->StandardAllocationType) {
    case D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE:{
        const D3DKMDT_SHAREDPRIMARYSURFACEDATA *m=args->pCreateSharedPrimarySurfaceData;
        if(!m||m->VidPnSourceId)return STATUS_INVALID_PARAMETER;
        width=m->Width;height=m->Height;format=private_format(m->Format);
        if(!PrimarySize(width,height)||(format!=J250_RENDER_FORMAT_BGRA8&&format!=J250_RENDER_FORMAT_BGRX8)||
           (m->RefreshRate.Numerator &&
            !(m->RefreshRate.Numerator==D3DKMDT_FREQUENCY_NOTSPECIFIED &&
              m->RefreshRate.Denominator==D3DKMDT_FREQUENCY_NOTSPECIFIED) &&
            m->RefreshRate.Numerator!=60ULL*m->RefreshRate.Denominator))
            return STATUS_NOT_SUPPORTED;
        break;
    }
    case D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE:
        if(!args->pCreateShadowSurfaceData)return STATUS_INVALID_PARAMETER;
        width=args->pCreateShadowSurfaceData->Width;height=args->pCreateShadowSurfaceData->Height;
        format=private_format(args->pCreateShadowSurfaceData->Format);break;
    case D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE:
        if(!args->pCreateStagingSurfaceData)return STATUS_INVALID_PARAMETER;
        width=args->pCreateStagingSurfaceData->Width;height=args->pCreateStagingSurfaceData->Height;
        format=J250_RENDER_FORMAT_BGRX8;break;
    case D3DKMDT_STANDARDALLOCATION_GDISURFACE:
        if(!args->pCreateGdiSurfaceData||args->pCreateGdiSurfaceData->Flags.Value)return STATUS_INVALID_PARAMETER;
        if(args->pCreateGdiSurfaceData->Type!=D3DKMDT_GDISURFACE_TEXTURE&&
           args->pCreateGdiSurfaceData->Type!=D3DKMDT_GDISURFACE_STAGING_CPUVISIBLE&&
           args->pCreateGdiSurfaceData->Type!=D3DKMDT_GDISURFACE_STAGING&&
           args->pCreateGdiSurfaceData->Type!=D3DKMDT_GDISURFACE_TEXTURE_CPUVISIBLE)return STATUS_NOT_SUPPORTED;
        width=args->pCreateGdiSurfaceData->Width;height=args->pCreateGdiSurfaceData->Height;
        format=private_format(args->pCreateGdiSurfaceData->Format);break;
    default:return STATUS_NOT_SUPPORTED;
    }
    if(!width||!height||width>4096u||height>4096u||!format)return STATUS_INVALID_PARAMETER;
    pitch=(width*4u+J250_RENDER_ROW_ALIGNMENT-1u)&~(J250_RENDER_ROW_ALIGNMENT-1u);
    capacity=args->AllocationPrivateDriverDataSize;
    args->AllocationPrivateDriverDataSize=args->StandardAllocationType==D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE?sizeof(J250_PRIMARY_DESC):sizeof(desc);args->ResourcePrivateDriverDataSize=0u;
    if(args->pAllocationPrivateDriverData&&capacity<args->AllocationPrivateDriverDataSize)return STATUS_BUFFER_TOO_SMALL;
    RtlZeroMemory(&desc,sizeof(desc));desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
    desc.kind=J250_RENDER_TEXTURE2D;desc.format=format;desc.width=width;desc.height=height;
    desc.levels=1u;desc.array_size=1u;
    desc.bind_flags=J250_RENDER_BIND_COPY_SOURCE|J250_RENDER_BIND_COPY_DESTINATION|J250_RENDER_BIND_SHADER_RESOURCE;
    if(args->StandardAllocationType==D3DKMDT_STANDARDALLOCATION_SHAREDPRIMARYSURFACE){
        J250_PRIMARY_DESC primary={0};
        desc.bind_flags|=J250_RENDER_BIND_RENDER_TARGET;
        primary.Desc=desc;primary.Tag=PRIMARY_TAG;
        if(args->pAllocationPrivateDriverData)RtlCopyMemory(args->pAllocationPrivateDriverData,&primary,sizeof(primary));
    }else if(args->pAllocationPrivateDriverData)RtlCopyMemory(args->pAllocationPrivateDriverData,&desc,sizeof(desc));
    if(args->StandardAllocationType==D3DKMDT_STANDARDALLOCATION_SHADOWSURFACE)args->pCreateShadowSurfaceData->Pitch=pitch;
    if(args->StandardAllocationType==D3DKMDT_STANDARDALLOCATION_STAGINGSURFACE)args->pCreateStagingSurfaceData->Pitch=pitch;
    if(args->StandardAllocationType==D3DKMDT_STANDARDALLOCATION_GDISURFACE)args->pCreateGdiSurfaceData->Pitch=pitch;
    return STATUS_SUCCESS;
}

static BOOLEAN paging_ready(J250_RENDER_KMD_ADAPTER *a)
{
    return a->Paging.Ready&&a->Paging.Enter&&a->Paging.Leave&&a->Paging.Ready(a->Paging.Context);
}
NTSTATUS APIENTRY J250RenderQuerySegments(CONST HANDLE handle, CONST DXGKARG_QUERYADAPTERINFO *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    if(!adapter_valid(a)||!args||!args->pOutputData)return STATUS_INVALID_PARAMETER;
    if(args->Type==DXGKQAITYPE_UMDRIVERPRIVATE){
#ifdef J250_WP81_RENDER
        if(!args->InputDataSize&&args->OutputDataSize==sizeof(a->PresentFailure)){
            lock_adapter(a);
            RtlCopyMemory(args->pOutputData,a->PresentFailure,sizeof(a->PresentFailure));
            unlock_adapter(a);
            return STATUS_SUCCESS;
        }
#endif
        struct j250_render_adapter_info *out=args->pOutputData;
        if(args->InputDataSize||args->OutputDataSize!=sizeof(*out))return STATUS_INVALID_PARAMETER;
        if(a->RenderState!=RENDER_RUNNING||!a->RenderOps.Ready||
           !a->RenderOps.Ready(a->RenderOps.Context))return STATUS_DEVICE_NOT_READY;
        RtlZeroMemory(out,sizeof(*out));out->size=sizeof(*out);
        out->version=J250_RENDER_USER_ABI_VERSION;out->magic=J250_RENDER_ADAPTER_MAGIC;
        out->command_mask=J250_RENDER_USER_COMMAND_MASK;
        out->max_commands=J250_RENDER_MAX_COMMANDS;out->max_allocations=J250_RENDER_MAX_ALLOCATION_LIST;
        return STATUS_SUCCESS;
    }
    if(args->Type!=DXGKQAITYPE_QUERYSEGMENT&&args->Type!=DXGKQAITYPE_QUERYSEGMENT3)return STATUS_NOT_SUPPORTED;
    if(!paging_ready(a))return STATUS_DEVICE_NOT_READY;
    if(args->Type==DXGKQAITYPE_QUERYSEGMENT) {
        DXGK_QUERYSEGMENTOUT *out=args->pOutputData;
        if(args->OutputDataSize<sizeof(*out))return STATUS_BUFFER_TOO_SMALL;
        out->NbSegment=1u;out->PagingBufferSegmentId=0u;out->PagingBufferSize=PAGE_SIZE;
        out->PagingBufferPrivateDataSize=0u;
        if(out->pSegmentDescriptor){
            DXGK_SEGMENTDESCRIPTOR *s=out->pSegmentDescriptor;RtlZeroMemory(s,sizeof(*s));
            s->BaseAddress.QuadPart=J250_VM_BASE;s->Size=J250_VM_BYTES;s->CommitLimit=J250_VM_BYTES;
            s->Flags.Aperture=1u;
#ifdef J250_WP81_RENDER
            s->Flags.DirectFlip=1u;
#endif
        }
    } else {
        DXGK_QUERYSEGMENTOUT3 *out=args->pOutputData;
        if(args->OutputDataSize<sizeof(*out))return STATUS_BUFFER_TOO_SMALL;
        out->NbSegment=1u;out->PagingBufferSegmentId=0u;out->PagingBufferSize=PAGE_SIZE;
        out->PagingBufferPrivateDataSize=0u;
        if(out->pSegmentDescriptor){
            DXGK_SEGMENTDESCRIPTOR3 *s=out->pSegmentDescriptor;RtlZeroMemory(s,sizeof(*s));
            s->BaseAddress.QuadPart=J250_VM_BASE;s->Size=J250_VM_BYTES;s->CommitLimit=J250_VM_BYTES;
            s->Flags.Aperture=1u;
#ifdef J250_WP81_RENDER
            s->Flags.DirectFlip=1u;
#endif
        }
    }
    return STATUS_SUCCESS;
}

static NTSTATUS capture_pages(PMDL mdl, ULONG offset, ULONG count, uint32_t **out)
{
    PFN_NUMBER *pfns;
    uint32_t *pages;
    ULONGLONG mdlPages;
    ULONG i;
    *out=NULL;
    if(!mdl||!count||count>J250_VM_PAGES||MmGetMdlByteOffset(mdl)||
       !(mdl->MdlFlags&(MDL_PAGES_LOCKED|MDL_SOURCE_IS_NONPAGED_POOL)))return STATUS_INVALID_PARAMETER;
    mdlPages=((ULONGLONG)MmGetMdlByteCount(mdl)+PAGE_SIZE-1u)/PAGE_SIZE;
    if((ULONGLONG)offset+count>mdlPages)return STATUS_INVALID_PARAMETER;
    pages=ExAllocatePoolWithTag(NonPagedPoolNx,(SIZE_T)count*sizeof(*pages),OBJECT_TAG);
    if(!pages)return STATUS_INSUFFICIENT_RESOURCES;
    pfns=MmGetMdlPfnArray(mdl);
    for(i=0;i<count;++i){
        ULONGLONG pfn=pfns[offset+i];
        if(!pfn||pfn>0xfffffu){ExFreePoolWithTag(pages,OBJECT_TAG);return STATUS_INVALID_PARAMETER;}
        pages[i]=(uint32_t)(pfn*PAGE_SIZE);
    }
    *out=pages;return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderBuildPagingBuffer(CONST HANDLE handle, DXGKARG_BUILDPAGINGBUFFER *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    J250_KMD_ALLOCATION *allocation;
    J250_KMD_DEVICE *device=NULL;
    const struct j250_render_resource *resource;
    HANDLE allocationHandle,deviceHandle,runtimeDevice=NULL;
    ULONG offset,count,segment;
    struct j250_vm *vm=NULL;
    uint32_t *pages=NULL;
    PHYSICAL_ADDRESS dummy;
    NTSTATUS status;
    int result;
    BOOLEAN unmapping;
    if(!adapter_valid(a)||!args)return STATUS_INVALID_PARAMETER;
    if(!paging_ready(a))return STATUS_NOT_SUPPORTED;
    if(args->MultipassOffset)return STATUS_INVALID_PARAMETER;
    unmapping=args->Operation==DXGK_OPERATION_UNMAP_APERTURE_SEGMENT;
    dummy.QuadPart=0;
    if(args->Operation==DXGK_OPERATION_MAP_APERTURE_SEGMENT){
        allocationHandle=args->MapApertureSegment.hAllocation;deviceHandle=args->MapApertureSegment.hDevice;
        segment=args->MapApertureSegment.SegmentId;offset=(ULONG)args->MapApertureSegment.OffsetInPages;
        count=(ULONG)args->MapApertureSegment.NumberOfPages;
        if(args->MapApertureSegment.Flags.Value)return STATUS_NOT_SUPPORTED;
    }else if(unmapping){
        allocationHandle=args->UnmapApertureSegment.hAllocation;deviceHandle=args->UnmapApertureSegment.hDevice;
        segment=args->UnmapApertureSegment.SegmentId;offset=(ULONG)args->UnmapApertureSegment.OffsetInPages;
        count=(ULONG)args->UnmapApertureSegment.NumberOfPages;dummy=args->UnmapApertureSegment.DummyPage;
        if(dummy.QuadPart<=0||dummy.QuadPart>0xfffff000LL||(dummy.LowPart&(PAGE_SIZE-1u)))return STATUS_INVALID_PARAMETER;
    }else return STATUS_NOT_SUPPORTED;
    if(!allocationHandle)return STATUS_NOT_SUPPORTED; /* system-memory CPU command buffers do not map here */
    if(segment!=1u||!count||offset>=J250_VM_PAGES||count>J250_VM_PAGES-offset)return STATUS_INVALID_PARAMETER;
    lock_adapter(a);allocation=find_allocation(a,allocationHandle);
    if(!allocation||allocation->DestroyPending||allocation->Poisoned||allocation->Executing||
       j250_rm_lookup(a->Manager,CORE_OWNER,allocation->CoreHandle,&resource)!=J250_RENDER_OK||
       count!=resource->allocation_bytes/PAGE_SIZE){unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
    if(deviceHandle){
        device=find_device(a,deviceHandle);
        if(!device){unlock_adapter(a);return STATUS_INVALID_PARAMETER;}
        runtimeDevice=device->RuntimeHandle;
    }
    if(!unmapping){
        if(allocation->Resident){unlock_adapter(a);return STATUS_DEVICE_BUSY;}
        status=capture_pages(args->MapApertureSegment.pMdl,args->MapApertureSegment.MdlOffset,count,&pages);
        if(!NT_SUCCESS(status)){unlock_adapter(a);return status;}
        status=status_of(j250_rm_acquire(a->Manager,CORE_OWNER,allocation->CoreHandle));
        if(!NT_SUCCESS(status)){ExFreePoolWithTag(pages,OBJECT_TAG);unlock_adapter(a);return status;}
    }else if(!allocation->Resident||allocation->ResidentStart!=offset||allocation->ResidentPageCount!=count){
        unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    status=a->Paging.Enter(a->Paging.Context,runtimeDevice,allocation->CoreHandle,
        unmapping?NULL:args->MapApertureSegment.pMdl,
        unmapping?0u:args->MapApertureSegment.MdlOffset,unmapping?allocation->PhysicalPages:pages,
        count,unmapping,dummy,&vm);
    if(!NT_SUCCESS(status)||!vm){
        if(NT_SUCCESS(status))(void)a->Paging.Leave(a->Paging.Context,NULL,J250_VM_STATE);
        if(!unmapping){(void)j250_rm_release(a->Manager,allocation->CoreHandle);ExFreePoolWithTag(pages,OBJECT_TAG);}
        unlock_adapter(a);return NT_SUCCESS(status)?STATUS_DEVICE_CONFIGURATION_ERROR:status;
    }
    if(unmapping&&vm!=allocation->AddressSpace)result=J250_VM_STATE;
    else if(unmapping)result=j250_vm_unmap_to_dummy(vm,J250_VM_BASE+offset*PAGE_SIZE,count,allocation->CoreHandle,dummy.LowPart);
    else result=j250_vm_map(vm,J250_VM_BASE+offset*PAGE_SIZE,pages,count,allocation->CoreHandle,J250_VM_READ|J250_VM_WRITE);
    status=a->Paging.Leave(a->Paging.Context,vm,result);
    if(!NT_SUCCESS(status)){
        /* A failed publication/restart cannot authorize dropping page pins,
         * even when the software descriptor update itself succeeded. */
        vm->state=J250_VM_POISONED;allocation->Poisoned=TRUE;
        if(!unmapping){allocation->PhysicalPages=pages;allocation->AddressSpace=vm;
            allocation->ResidentStart=offset;allocation->ResidentPageCount=count;allocation->Resident=TRUE;}
        unlock_adapter(a);return status;
    }
    if(result==J250_VM_OK){
        if(unmapping){
            ExFreePoolWithTag(allocation->PhysicalPages,OBJECT_TAG);allocation->PhysicalPages=NULL;
            allocation->Resident=FALSE;allocation->ResidentPageCount=0u;allocation->ResidentStart=0u;
            allocation->AddressSpace=NULL;(void)j250_rm_release(a->Manager,allocation->CoreHandle);
        }else{
            allocation->Resident=TRUE;allocation->ResidentStart=offset;allocation->ResidentPageCount=count;
            allocation->PhysicalPages=pages;allocation->AddressSpace=vm;
        }
        status=STATUS_SUCCESS;
    }else if(vm->state==J250_VM_POISONED){
        allocation->Poisoned=TRUE;
        if(!unmapping){allocation->PhysicalPages=pages;allocation->AddressSpace=vm;
            allocation->ResidentStart=offset;allocation->ResidentPageCount=count;allocation->Resident=TRUE;}
        status=STATUS_DEVICE_HARDWARE_ERROR;
    }else{
        if(!unmapping){(void)j250_rm_release(a->Manager,allocation->CoreHandle);ExFreePoolWithTag(pages,OBJECT_TAG);}
        status=STATUS_DEVICE_CONFIGURATION_ERROR;
    }
    /* CPU page-table operation completed synchronously. No fictitious DMA
     * command bytes or fences are emitted; input DMA pointers stay unchanged. */
    unlock_adapter(a);return status;
}

/* Rendering DDIs. The passive object mutex owns resource/open lifetimes. The
 * independent spinlock owns only packet registry/queue state. Submit never
 * takes the mutex, allocates, captures user data, or executes GPU work. */
static J250_KMD_RENDER_PACKET *packet_lookup_locked(J250_RENDER_KMD_ADAPTER *a,ULONG token)
{
    ULONG index=token&RENDER_TOKEN_INDEX_MASK;
    J250_KMD_RENDER_PACKET *p;
    if(!token||!index||index>RENDER_PACKET_LIMIT)return NULL;
    p=a->Packet[index-1u];
    return p&&p->Token==token?p:NULL;
}
static VOID packet_release_passive(J250_RENDER_KMD_ADAPTER *a,J250_KMD_RENDER_PACKET *p)
{
    ULONG i;
    KIRQL old;
    /* Registry/queue ownership must already have been removed under spinlock. */
    if(p->ContextSwitch){
        /* A reserved entry becomes reusable only after its retiring consumer
         * has finished with it, not merely when its registry slot is cleared. */
        KeAcquireSpinLock(&a->RenderLock,&old);RtlZeroMemory(p,sizeof(*p));
        KeReleaseSpinLock(&a->RenderLock,old);return;
    }
    BOOLEAN collect=FALSE;
    for(i=0;i<p->BindingCount;++i){
        J250_KMD_OPEN *opened=p->Payload->Binding[i].Open;
        --opened->PacketReferences;
        if(opened->ClosePending||opened->Allocation->DestroyPending)collect=TRUE;
    }
    j250_release_job(a->Manager,&p->Payload->Job);
    --p->Context->PacketCount;
    ExFreePoolWithTag(p,OBJECT_TAG);
    if(collect)collect_locked(a);
}
static BOOLEAN packet_private_valid(const J250_KMD_DMA_PRIVATE *d,
                                    const J250_KMD_RENDER_PACKET *p)
{
    ULONG i;
    if(p->ContextSwitch||!p->Context||!p->Payload||
       d->Magic!=RENDER_PRIVATE_MAGIC||d->Version!=J250_RENDER_USER_ABI_VERSION||
       d->Token!=p->Token||d->Epoch!=p->Epoch||d->DmaBytes!=p->DmaBytes||
       d->PrivateBytes!=p->PrivateBytes||d->BindingCount!=p->BindingCount||
       d->ContextId!=p->Context->Identifier)return FALSE;
    for(i=0;i<RTL_NUMBER_OF(d->Reserved);++i)if(d->Reserved[i])return FALSE;
    return TRUE;
}
static const J250_KMD_DMA_PRIVATE *private_span(PVOID data,ULONG bytes,ULONG start,ULONG end)
{
    if(!data||start>end||end>bytes||end-start<sizeof(J250_KMD_DMA_PRIVATE)||
       ((ULONG_PTR)data+start)<(ULONG_PTR)data||((ULONG_PTR)data+start)&3u)return NULL;
    return (const J250_KMD_DMA_PRIVATE *)((const UCHAR *)data+start);
}
static NTSTATUS binding_address(J250_KMD_PACKET_BINDING *binding,
                               const DXGK_ALLOCATIONLIST *entry,BOOLEAN allowPagedOut)
{
    J250_KMD_ALLOCATION *allocation=binding->Open->Allocation;
    const struct j250_render_resource *resource;
    if(entry->hDeviceSpecificAllocation!=(HANDLE)binding->Open||entry->Reserved||
       (binding->WriteAccess&&!entry->WriteOperation)||allocation->Poisoned)
        return STATUS_INVALID_PARAMETER;
    if(!entry->SegmentId){
        if(!allowPagedOut||entry->PhysicalAddress.QuadPart)return STATUS_INVALID_PARAMETER;
        binding->GpuAddress=0u;return STATUS_SUCCESS;
    }
    ULONG offset=entry->PhysicalAddress.LowPart;
#ifdef J250_WP81_RENDER
    /* Accept a based GPU address as well as a segment-relative offset. */
    if(offset>=J250_VM_BASE)offset-=J250_VM_BASE;
#endif
    if(entry->SegmentId!=1u||entry->PhysicalAddress.HighPart||
       (offset&(PAGE_SIZE-1u))||offset>=J250_VM_BYTES||
       j250_rm_lookup_retained(allocation->Adapter->Manager,allocation->CoreHandle,&resource)!=J250_RENDER_OK||
       resource->allocation_bytes>J250_VM_BYTES-offset)
        return STATUS_INVALID_PARAMETER;
    if(!allowPagedOut&&(!allocation->Resident||!allocation->AddressSpace||
       offset!=allocation->ResidentStart*PAGE_SIZE))return STATUS_INVALID_PARAMETER;
    binding->GpuAddress=J250_VM_BASE+offset;
    return STATUS_SUCCESS;
}
static NTSTATUS translate_operand(J250_KMD_RENDER_PACKET *p,ULONG listCount,
                                  ULONG *operand,BOOLEAN write)
{
    ULONG index=*operand,i;
    J250_KMD_OPEN *opened;
    if(index>=listCount)return STATUS_INVALID_PARAMETER;
    opened=find_open(p->Context->Device,p->Payload->CapturedAllocations[index].hDeviceSpecificAllocation);
    if(!opened||opened->Allocation->DestroyPending||opened->Allocation->Poisoned)
        return STATUS_INVALID_HANDLE;
    if(write&&(opened->ReadOnly||!p->Payload->CapturedAllocations[index].WriteOperation))
        return STATUS_ACCESS_DENIED;
    for(i=0;i<p->BindingCount;++i)if(p->Payload->Binding[i].AllocationIndex==index)break;
    if(i==p->BindingCount){
        if(i==J250_RENDER_MAX_ALLOCATION_LIST)return STATUS_INVALID_PARAMETER;
        p->Payload->Binding[i].AllocationIndex=index;p->Payload->Binding[i].Open=opened;
        ++p->BindingCount;
    }
    if(write)p->Payload->Binding[i].WriteAccess=1u;
    *operand=opened->Allocation->CoreHandle;
    return STATUS_SUCCESS;
}
NTSTATUS J250RenderKmdConfigureRendering(J250_RENDER_KMD_ADAPTER *a,const J250_KMD_RENDER_OPS *ops)
{
    KIRQL old;
    J250_KMD_RENDER_PACKET *systemPackets;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!ops||!ops->Ready||
       !ops->KickWorker||!ops->StopAndHalt||!ops->Restart||
       !a->Dxgk.DxgkCbSynchronizeExecution||!a->Dxgk.DxgkCbNotifyInterrupt||
       !a->Dxgk.DxgkCbQueueDpc||!a->Dxgk.DxgkCbNotifyDpc)return STATUS_INVALID_PARAMETER;
    if(!ops->Ready(ops->Context))return STATUS_DEVICE_NOT_READY;
    systemPackets=ExAllocatePoolWithTag(NonPagedPoolNx,
        RENDER_SYSTEM_PACKET_LIMIT*sizeof(*systemPackets),OBJECT_TAG);
    if(!systemPackets)return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(systemPackets,RENDER_SYSTEM_PACKET_LIMIT*sizeof(*systemPackets));
    lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState!=RENDER_DISABLED||a->PacketCount){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);
        ExFreePoolWithTag(systemPackets,OBJECT_TAG);return STATUS_DEVICE_BUSY;
    }
    a->SystemPackets=systemPackets;a->RenderOps=*ops;a->RenderState=RENDER_RUNNING;
    KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_SUCCESS;
}

static NTSTATUS prepare_packet(CONST HANDLE handle,DXGKARG_RENDER *args,BOOLEAN present,BOOLEAN gdi)
{
    J250_KMD_CONTEXT *c=handle;
    J250_RENDER_KMD_ADAPTER *a;
    J250_KMD_RENDER_PACKET *p;
    struct j250_render_batch_header *h;
    J250_KMD_DMA_PRIVATE *privateData;
    ULONG i,slot,generation,*dma;
    NTSTATUS status;
    KIRQL old;
    BOOLEAN pinned=FALSE;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!c||c->Magic!=CONTEXT_MAGIC||
       !c->Device||!adapter_valid(c->Device->Adapter)||!args||!args->pCommand||
       args->CommandLength<J250_RENDER_BATCH_HEADER_BYTES||args->CommandLength>RENDER_WIRE_MAX_BYTES||
       args->MultipassOffset||args->PatchLocationListInSize||
       !args->pAllocationList||!args->AllocationListSize||
       args->AllocationListSize>(gdi?DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT:J250_RENDER_MAX_ALLOCATION_LIST)||args->DmaBufferSegmentId)
        return STATUS_INVALID_PARAMETER;
    if(!args->pDmaBuffer||!args->pDmaBufferPrivateData||!args->pPatchLocationListOut||
       args->DmaSize<RENDER_DMA_HEADER_BYTES+4u*J250_RENDER_MAX_ALLOCATION_LIST||
       args->DmaSize>PRIVATE_DMA_BYTES||args->DmaBufferPrivateDataSize<PRIVATE_DMA_METADATA||
       args->DmaBufferPrivateDataSize>PRIVATE_DMA_BYTES)
        return STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;
    if(((ULONG_PTR)args->pDmaBuffer|(ULONG_PTR)args->pDmaBufferPrivateData)&3u)
        return STATUS_INVALID_PARAMETER;
    a=c->Device->Adapter;
    p=ExAllocatePoolWithTag(NonPagedPoolNx,sizeof(*p)+sizeof(*p->Payload),OBJECT_TAG);
    if(!p)return STATUS_NO_MEMORY;
    RtlZeroMemory(p,sizeof(*p)+sizeof(*p->Payload));
    p->Payload=(J250_KMD_RENDER_PAYLOAD *)(p+1);p->Context=c;
    p->Present=present;
    if(present||gdi){
        RtlCopyMemory(p->Payload->Wire,args->pCommand,args->CommandLength);
        status=STATUS_SUCCESS;
    }else status=J250SafeCopyCommand(p->Payload->Wire,args->pCommand,args->CommandLength);
    if(!NT_SUCCESS(status)){ExFreePoolWithTag(p,OBJECT_TAG);return STATUS_INVALID_USER_BUFFER;}
    h=(struct j250_render_batch_header *)p->Payload->Wire;
#ifdef J250_WP81_TIMING
    ULONG drainTag=0,uploadBytes=0;
    if(!present&&!gdi&&h->magic==J250_RENDER_DIAG_MAGIC&&h->reserved[0]<JBR_COUNT){
        drainTag=h->reserved[0]+1u;
        uploadBytes=h->reserved[1];
        h->magic=J250_RENDER_USER_BATCH_MAGIC;
        h->reserved[0]=h->reserved[1]=0;
    }
#endif
    if(h->magic!=J250_RENDER_USER_BATCH_MAGIC||h->version!=J250_RENDER_USER_ABI_VERSION){
        ExFreePoolWithTag(p,OBJECT_TAG);return STATUS_GRAPHICS_DRIVER_MISMATCH;
    }
    if(h->total_bytes!=args->CommandLength||!h->command_count||
       h->command_count>J250_RENDER_MAX_COMMANDS||h->context_id||h->flags||
       h->reserved[0]||h->reserved[1]||
       h->total_bytes!=J250_RENDER_BATCH_HEADER_BYTES+h->command_count*J250_RENDER_COMMAND_BYTES){
        ExFreePoolWithTag(p,OBJECT_TAG);return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(p->Payload->CapturedAllocations,args->pAllocationList,
                  args->AllocationListSize*sizeof(DXGK_ALLOCATIONLIST));
    lock_adapter(a);
    if(find_context(a,c)!=c||a->RenderState!=RENDER_RUNNING){status=STATUS_DEVICE_NOT_READY;goto fail;}
    for(i=0;i<h->command_count;++i){
        ULONG *w=(ULONG *)(p->Payload->Wire+J250_RENDER_BATCH_HEADER_BYTES+i*J250_RENDER_COMMAND_BYTES);
        if(gdi&&w[0]==J250_RENDER_COPY_TEXTURE2D){
            ULONG k;
            for(k=0;k<2;k++){
                J250_KMD_OPEN *o;
                if(w[2+k]>=args->AllocationListSize){status=STATUS_INVALID_PARAMETER;goto fail;}
                o=find_open(c->Device,p->Payload->CapturedAllocations[w[2+k]].hDeviceSpecificAllocation);
                if(!o){status=STATUS_INVALID_HANDLE;goto fail;}
                if(w[12+k]&&w[12+k]!=o->Allocation->Usage.v1.Pitch){status=STATUS_NOT_SUPPORTED;goto fail;}
                w[12+k]=0;
            }
        }
        switch(w[0]){
#ifdef J250_WP81_RENDER
        case J250_KMD_FLIP:
            if(!present||h->command_count!=1||w[2]!=DXGK_PRESENT_SOURCE_INDEX){
                status=STATUS_ILLEGAL_INSTRUCTION;goto fail;
            }
            status=translate_operand(p,args->AllocationListSize,&w[2],FALSE);
            if(NT_SUCCESS(status)&&!p->Payload->Binding[0].Open->Allocation->Primary)
                status=STATUS_INVALID_PARAMETER;
            break;
#endif
        case J250_RENDER_COPY_BUFFER:case J250_RENDER_COPY_TEXTURE2D:
            status=translate_operand(p,args->AllocationListSize,&w[2],FALSE);
            if(NT_SUCCESS(status))status=translate_operand(p,args->AllocationListSize,&w[3],TRUE);
            break;
        case J250_RENDER_TEXTURE_VERTEX:
            status=translate_operand(p,args->AllocationListSize,&w[11],FALSE);
            if(NT_SUCCESS(status))status=translate_operand(p,args->AllocationListSize,&w[2],TRUE);
            break;
        case J250_RENDER_COLOR_VERTEX:
        case J250_RENDER_FILL_BUFFER:case J250_RENDER_CLEAR_TEXTURE2D:
            status=translate_operand(p,args->AllocationListSize,&w[2],TRUE);break;
        case J250_RENDER_CUSTOM_STATE:
            status=translate_operand(p,args->AllocationListSize,&w[2],TRUE);
            if(NT_SUCCESS(status)&&w[3])status=translate_operand(p,args->AllocationListSize,&w[3],TRUE);
            if(NT_SUCCESS(status))status=translate_operand(p,args->AllocationListSize,&w[4],FALSE);
            if(NT_SUCCESS(status))status=translate_operand(p,args->AllocationListSize,&w[5],FALSE);
            if(NT_SUCCESS(status)&&w[6])status=translate_operand(p,args->AllocationListSize,&w[6],FALSE);
            if(NT_SUCCESS(status)&&w[7])status=translate_operand(p,args->AllocationListSize,&w[7],FALSE);
            break;
        case J250_RENDER_CUSTOM_CONSTANTS:
            status=STATUS_SUCCESS;
            if(w[2])status=translate_operand(p,args->AllocationListSize,&w[2],FALSE);
            if(NT_SUCCESS(status)&&w[4])status=translate_operand(p,args->AllocationListSize,&w[4],FALSE);
            if(NT_SUCCESS(status)&&w[6])status=translate_operand(p,args->AllocationListSize,&w[6],FALSE);
            break;
        case J250_RENDER_CUSTOM_ATTR:
            status=translate_operand(p,args->AllocationListSize,&w[2],FALSE);
            break;
        case J250_RENDER_CUSTOM_TEXTURE:
            status=translate_operand(p,args->AllocationListSize,&w[3],FALSE);
            break;
        case J250_RENDER_CUSTOM_VARYINGS:
        case J250_RENDER_CUSTOM_BLEND:
        case J250_RENDER_CUSTOM_RASTER:
        case J250_RENDER_CUSTOM_DRAW:
            status=STATUS_SUCCESS;break;
        default:status=STATUS_ILLEGAL_INSTRUCTION;break;
        }
        if(!NT_SUCCESS(status))goto fail;
    }
    if(args->PatchLocationListOutSize<p->BindingCount){status=STATUS_GRAPHICS_INSUFFICIENT_DMA_BUFFER;goto fail;}
    p->Patched=TRUE;
    for(i=0;i<p->BindingCount;++i){
        J250_KMD_PACKET_BINDING *binding=&p->Payload->Binding[i];
        DXGK_ALLOCATIONLIST *entry=&p->Payload->CapturedAllocations[binding->AllocationIndex];
        status=binding_address(binding,entry,TRUE);
        if(!NT_SUCCESS(status))goto fail;
        if(present&&!binding->GpuAddress){
            /* Present has no output patch list. A redirected blit can omit
             * placement even for a mapped allocation. Resolve only from the
             * live mapping under the adapter lock, never from a cached VA. */
            J250_KMD_ALLOCATION *allocation=binding->Open->Allocation;
#ifdef J250_WP81_RENDER
            if(*(ULONG *)(h+1)==J250_KMD_FLIP){status=STATUS_DEVICE_NOT_READY;goto fail;}
#endif
            if(!allocation->Resident||!allocation->AddressSpace||!allocation->PhysicalPages||
               !allocation->ResidentPageCount||allocation->ResidentStart>=J250_VM_PAGES||
               allocation->ResidentPageCount>J250_VM_PAGES-allocation->ResidentStart){
                status=STATUS_DEVICE_NOT_READY;goto fail;
            }
            entry->SegmentId=1u;
            entry->PhysicalAddress.QuadPart=(LONGLONG)allocation->ResidentStart*PAGE_SIZE;
            status=binding_address(binding,entry,FALSE);
            if(!NT_SUCCESS(status))goto fail;
        }
        if(!binding->GpuAddress)p->Patched=FALSE;
        if(p->Payload->Binding[i].Open->PacketReferences==MAXULONG){status=STATUS_INTEGER_OVERFLOW;goto fail;}
    }
    h->magic=J250_RENDER_BATCH_MAGIC;h->version=J250_RENDER_ABI_VERSION;h->context_id=c->Identifier;
#ifdef J250_WP81_RENDER
    if(present&&*(ULONG *)(h+1)==J250_KMD_FLIP){
        struct j250_render_job *job=&p->Payload->Job;
        ULONG token=p->Payload->Binding[0].Open->Allocation->CoreHandle;
        status=status_of(j250_rm_acquire(a->Manager,CORE_OWNER,token));
        job->owner_id=CORE_OWNER;job->context_id=c->Identifier;
        job->reference_count=job->command_count=1;job->references[0]=token;
        job->command[0].word[0]=J250_KMD_FLIP;
    }else
#endif
    status=status_of(j250_prepare_job(a->Manager,CORE_OWNER,c->Identifier,p->Payload->Wire,args->CommandLength,&p->Payload->Job));
    if(!NT_SUCCESS(status))goto fail;
#ifdef J250_WP81_TIMING
    p->Payload->Job.drain_tag=drainTag;
    p->Payload->Job.upload_bytes=uploadBytes;
#endif
    pinned=TRUE;
    KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState!=RENDER_RUNNING){
        KeReleaseSpinLock(&a->RenderLock,old);status=STATUS_DEVICE_NOT_READY;goto fail;
    }
    for(slot=0;slot<RENDER_USER_PACKET_LIMIT;++slot)
        if(!a->Packet[slot]&&a->PacketGeneration[slot]<RENDER_TOKEN_GENERATION_MAX)break;
    if(slot==RENDER_USER_PACKET_LIMIT||c->PacketCount==MAXULONG){
        KeReleaseSpinLock(&a->RenderLock,old);status=STATUS_NO_MEMORY;goto fail;
    }
    generation=++a->PacketGeneration[slot];p->Token=(generation<<RENDER_TOKEN_SHIFT)|(slot+1u);
    p->Epoch=a->RenderEpoch;p->State=PACKET_PREPARED;
    p->DmaBytes=args->DmaSize;p->PrivateBytes=args->DmaBufferPrivateDataSize;
    a->Packet[slot]=p;++a->PacketCount;++c->PacketCount;
    for(i=0;i<p->BindingCount;++i)++p->Payload->Binding[i].Open->PacketReferences;
    KeReleaseSpinLock(&a->RenderLock,old);
    /* Own the entire supplied DMA span: one accepted user batch maps to one
     * immutable packet, so scheduler splitting cannot orphan a partial job. */
    RtlZeroMemory(args->pDmaBuffer,RENDER_DMA_HEADER_BYTES+p->BindingCount*4u);
    dma=args->pDmaBuffer;dma[0]=RENDER_DMA_MAGIC;dma[1]=p->Token;
    dma[2]=p->Epoch;dma[3]=p->BindingCount;
    for(i=0;i<p->BindingCount;++i){
        D3DDDI_PATCHLOCATIONLIST *patch=&args->pPatchLocationListOut[i];
        RtlZeroMemory(patch,sizeof(*patch));patch->AllocationIndex=p->Payload->Binding[i].AllocationIndex;
        patch->SlotId=i;patch->DriverId=RENDER_PATCH_ID;
        patch->PatchOffset=RENDER_DMA_HEADER_BYTES+i*4u;patch->SplitOffset=0u;
        dma[4u+i]=p->Payload->Binding[i].GpuAddress;
    }
    RtlZeroMemory(args->pDmaBufferPrivateData,sizeof(*privateData));
    privateData=args->pDmaBufferPrivateData;
    privateData->Magic=RENDER_PRIVATE_MAGIC;privateData->Version=J250_RENDER_USER_ABI_VERSION;
    privateData->Token=p->Token;privateData->Epoch=p->Epoch;privateData->DmaBytes=p->DmaBytes;
    privateData->PrivateBytes=p->PrivateBytes;privateData->BindingCount=p->BindingCount;
    privateData->ContextId=c->Identifier;
    args->pDmaBuffer=(UCHAR *)args->pDmaBuffer+p->DmaBytes;
    args->pDmaBufferPrivateData=(UCHAR *)args->pDmaBufferPrivateData+p->PrivateBytes;
    args->pPatchLocationListOut+=p->BindingCount;args->MultipassOffset=args->CommandLength;
    unlock_adapter(a);return STATUS_SUCCESS;
fail:
    if(pinned)j250_release_job(a->Manager,&p->Payload->Job);
    unlock_adapter(a);ExFreePoolWithTag(p,OBJECT_TAG);return status;
}

NTSTATUS APIENTRY J250RenderCommands(CONST HANDLE handle,DXGKARG_RENDER *args)
{
#ifdef J250_WD_TRACE
    extern void J250TraceRender(PVOID,ULONG);
    J250_KMD_CONTEXT *c=handle;
    PVOID backend=c&&c->Magic==CONTEXT_MAGIC?c->Device->Adapter->Paging.Context:NULL;
    if(backend)J250TraceRender(backend,1);
    NTSTATUS result=prepare_packet(handle,args,FALSE,FALSE);
    if(backend)J250TraceRender(backend,NT_SUCCESS(result)?2:3);
    return result;
#else
    return prepare_packet(handle,args,FALSE,FALSE);
#endif
}

/* Translate kernel-generated GDI operations into the same validated queue as
 * Render. No user command pointer can enter this path. Preserve the original
 * allocation indices for Patch, including the upper half of a GDI list. */
NTSTATUS APIENTRY J250RenderKm(CONST HANDLE handle,DXGKARG_RENDER *a)
{
    J250_KMD_CONTEXT *c=handle;
    struct j250_render_batch_header *h;
    ULONG off=0,n=0;
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!c||c->Magic!=CONTEXT_MAGIC||!c->Gdi||
       !a||!a->pCommand||!a->CommandLength||a->MultipassOffset||a->PatchLocationListInSize||
       ((ULONG_PTR)a->pCommand&3u)||a->AllocationListSize>DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT)
        return STATUS_INVALID_PARAMETER;
    h=ExAllocatePoolWithTag(NonPagedPoolNx,RENDER_WIRE_MAX_BYTES,OBJECT_TAG);
    if(!h)return STATUS_NO_MEMORY;
    RtlZeroMemory(h,RENDER_WIRE_MAX_BYTES);
    while(off<a->CommandLength){
        const DXGK_RENDERKM_COMMAND *cmd=(const void *)((const UCHAR *)a->pCommand+off);
        ULONG header=FIELD_OFFSET(DXGK_RENDERKM_COMMAND,Command),fixed,count,src=0,dst,i,color=0;
        RECT d,s={0};
        const RECT *clips;
        BOOLEAN copy;
        if(a->CommandLength-off<header||cmd->CommandSize<header||
           cmd->CommandSize>a->CommandLength-off||(cmd->CommandSize&3u))goto done;
        off+=cmd->CommandSize;
        if(cmd->OpCode==DXGK_GDIOP_ESCAPE)continue;
        copy=cmd->OpCode==DXGK_GDIOP_BITBLT;
        if(copy){
            const DXGK_GDIARG_BITBLT *b=&cmd->Command.BitBlt;
            fixed=header+sizeof(*b);
            if(cmd->CommandSize<fixed)goto done;
            if(b->Rop!=DXGK_GDIROP_SRCCOPY){status=STATUS_NOT_SUPPORTED;goto done;}
            d=b->DstRect;s=b->SrcRect;src=b->SrcAllocationIndex;dst=b->DstAllocationIndex;
            clips=b->pSubRects;count=b->NumSubRects;
            if(src>=a->AllocationListSize||src==dst||s.left<0||s.top<0||
               s.right<=s.left||s.bottom<=s.top)goto done;
        }else if(cmd->OpCode==DXGK_GDIOP_COLORFILL){
            const DXGK_GDIARG_COLORFILL *f=&cmd->Command.ColorFill;
            fixed=header+sizeof(*f);
            if(cmd->CommandSize<fixed)goto done;
            if(f->Rop!=DXGK_GDIROPCF_PATCOPY){status=STATUS_NOT_SUPPORTED;goto done;}
            d=f->DstRect;dst=f->DstAllocationIndex;color=f->Color;
            clips=f->pSubRects;count=f->NumSubRects;
        }else{status=STATUS_NOT_SUPPORTED;goto done;}
        if(dst>=a->AllocationListSize||d.left<0||d.top<0||d.right<=d.left||d.bottom<=d.top)goto done;
        if(copy&&(s.right-s.left!=d.right-d.left||s.bottom-s.top!=d.bottom-d.top)){
            status=STATUS_NOT_SUPPORTED;goto done;
        }
        if(count){
            ULONG_PTR base=(ULONG_PTR)cmd,ptr=(ULONG_PTR)clips;
            if(ptr<base||ptr-base<fixed||ptr-base>cmd->CommandSize||(ptr&3u)||
               count>(cmd->CommandSize-(ptr-base))/sizeof(RECT))goto done;
        }
        if(!count){clips=&d;count=1;}
        if(count>J250_RENDER_MAX_COMMANDS-n){status=STATUS_NOT_SUPPORTED;goto done;}
        for(i=0;i<count;i++){
            RECT r=clips[i];
            ULONG *w=(ULONG *)((UCHAR *)h+J250_RENDER_BATCH_HEADER_BYTES+n*J250_RENDER_COMMAND_BYTES);
            if(r.left<d.left||r.top<d.top||r.right>d.right||r.bottom>d.bottom||
               r.right<=r.left||r.bottom<=r.top)goto done;
            w[1]=J250_RENDER_COMMAND_BYTES;
            if(copy){
                w[0]=J250_RENDER_COPY_TEXTURE2D;w[2]=src;w[3]=dst;
                w[6]=s.left+(r.left-d.left);w[7]=s.top+(r.top-d.top);
                w[8]=r.left;w[9]=r.top;w[10]=r.right-r.left;w[11]=r.bottom-r.top;
                /* Temporary pitch hints consumed under the adapter lock. */
                w[12]=cmd->Command.BitBlt.SrcPitch;w[13]=cmd->Command.BitBlt.DstPitch;
            }else{
                w[0]=J250_RENDER_CLEAR_TEXTURE2D;w[2]=dst;
                w[4]=r.left;w[5]=r.top;w[6]=r.right-r.left;w[7]=r.bottom-r.top;w[8]=color;
            }
            ++n;
        }
    }
    if(!n){a->MultipassOffset=off;status=STATUS_SUCCESS;goto done;}
    h->magic=J250_RENDER_USER_BATCH_MAGIC;h->version=J250_RENDER_USER_ABI_VERSION;
    h->total_bytes=J250_RENDER_BATCH_HEADER_BYTES+n*J250_RENDER_COMMAND_BYTES;h->command_count=n;
    {
        DXGKARG_RENDER r={.pCommand=h,.CommandLength=h->total_bytes};
        r.pDmaBuffer=a->pDmaBuffer;r.DmaSize=a->DmaSize;
        r.pDmaBufferPrivateData=a->pDmaBufferPrivateData;
        r.DmaBufferPrivateDataSize=a->DmaBufferPrivateDataSize;
        r.DmaBufferSegmentId=a->DmaBufferSegmentId;
        r.pAllocationList=a->pAllocationList;r.AllocationListSize=a->AllocationListSize;
        r.pPatchLocationListOut=a->pPatchLocationListOut;r.PatchLocationListOutSize=a->PatchLocationListOutSize;
        status=prepare_packet(handle,&r,FALSE,TRUE);
        if(NT_SUCCESS(status)){
            a->pDmaBuffer=r.pDmaBuffer;a->pDmaBufferPrivateData=r.pDmaBufferPrivateData;
            a->pPatchLocationListOut=r.pPatchLocationListOut;a->MultipassOffset=off;
        }
    }
done:
    ExFreePoolWithTag(h,OBJECT_TAG);
    return status;
}

/* WDDM 1.2 Present has no output patch list. Only accept preplaced surfaces.
 * Construct the wire stream in kernel memory, then share Render's ownership,
 * range validation, cancellation, preemption, and fence retirement paths. */
#ifdef J250_WP81_RENDER
/* Render an unrotated logical desktop into the native primary. GPU vertices
 * use exact +/-1 and 0/1 bit patterns; no floating point in kernel mode.
 * The normal packet path checks ownership, residency, permissions and pitch. */
static NTSTATUS rotated_present(J250_KMD_CONTEXT *c,DXGKARG_PRESENT *a)
{
    static const UCHAR corners[6]={0,1,2,2,1,3};
    J250_KMD_RENDER_OPS *ops;
    RECT s=a->SrcRect,d=a->DstRect;
    if(!c||c->Magic!=CONTEXT_MAGIC||!c->Device)return STATUS_INVALID_PARAMETER;
    ops=&c->Device->Adapter->RenderOps;
    if(!ops->PathRotation)return STATUS_NOT_SUPPORTED;
    ULONG rot=ops->PathRotation(ops->Context);
    if(rot!=D3DKMDT_VPPR_ROTATE90&&rot!=D3DKMDT_VPPR_ROTATE270)
        return STATUS_NOT_SUPPORTED;
    if(s.left||s.top||d.left||d.top||s.right<=s.bottom||!PrimarySize(s.right,s.bottom)||
       !((d.right==s.bottom&&d.bottom==s.right)||(d.right==s.right&&d.bottom==s.bottom)))
        return STATUS_NOT_SUPPORTED;
    /* A full-screen presentation supplies the complete back buffer. Check
     * the two actual dimensions before allowing normalized sampling. */
    J250_RENDER_KMD_ADAPTER *adapter=c->Device->Adapter;
    lock_adapter(adapter);
    J250_KMD_OPEN *src=find_open(c->Device,a->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation);
    J250_KMD_OPEN *dst=find_open(c->Device,a->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX].hDeviceSpecificAllocation);
    BOOLEAN valid=src&&dst&&dst->Allocation->Primary&&
        src->Allocation->Usage.v1.Width==(ULONG)s.right&&src->Allocation->Usage.v1.Height==(ULONG)s.bottom&&
        dst->Allocation->Usage.v1.Width==(ULONG)s.bottom&&dst->Allocation->Usage.v1.Height==(ULONG)s.right;
    unlock_adapter(adapter);
    if(!valid)return STATUS_NOT_SUPPORTED;
    struct {struct j250_render_batch_header header;struct j250_render_command cmd[6];} quad={0};
    quad.header.magic=J250_RENDER_USER_BATCH_MAGIC;quad.header.version=J250_RENDER_USER_ABI_VERSION;
    quad.header.total_bytes=sizeof(quad);quad.header.command_count=6;
    for(ULONG i=0;i<6;i++){
        uint32_t *w=quad.cmd[i].word;
        ULONG x=corners[i]&1u,y=corners[i]>>1;
        ULONG u=rot==D3DKMDT_VPPR_ROTATE270?y:1-y;
        ULONG v=rot==D3DKMDT_VPPR_ROTATE270?1-x:x;
        w[0]=J250_RENDER_TEXTURE_VERTEX;w[1]=J250_RENDER_COMMAND_BYTES;
        w[2]=DXGK_PRESENT_DESTINATION_INDEX;
        w[3]=x?0x3f800000u:0xbf800000u;w[4]=y?0xbf800000u:0x3f800000u;
        for(ULONG j=6;j<=10;j++)w[j]=0x3f800000u;
        w[11]=DXGK_PRESENT_SOURCE_INDEX;w[12]=u?0x3f800000u:0;w[13]=v?0x3f800000u:0;
    }
    D3DDDI_PATCHLOCATIONLIST patches[2];
    DXGKARG_RENDER r={.pCommand=&quad,.CommandLength=sizeof(quad)};
    r.pDmaBuffer=a->pDmaBuffer;r.DmaSize=a->DmaSize;
    r.pDmaBufferPrivateData=a->pDmaBufferPrivateData;r.DmaBufferPrivateDataSize=a->DmaBufferPrivateDataSize;
    r.DmaBufferSegmentId=a->DmaBufferSegmentId;
    r.pAllocationList=a->pAllocationList;r.AllocationListSize=DXGK_PRESENT_MAX_INDEX+1;
    r.pPatchLocationListOut=patches;r.PatchLocationListOutSize=RTL_NUMBER_OF(patches);
    NTSTATUS status=prepare_packet(c,&r,TRUE,FALSE);
    if(NT_SUCCESS(status)){a->pDmaBuffer=r.pDmaBuffer;a->pDmaBufferPrivateData=r.pDmaBufferPrivateData;}
    return status;
}
#endif
static NTSTATUS render_present(CONST HANDLE handle,DXGKARG_PRESENT *a)
{
    struct j250_render_batch_header *h;
    D3DDDI_PATCHLOCATIONLIST patches[2];
    NTSTATUS status=STATUS_INVALID_PARAMETER;
    ULONG i,n,bytes;
    RECT d,s;
    BOOLEAN copy,physical=FALSE;
    ULONG damageRotation=0;
    RECT full={0};
#ifdef J250_WD_TRACE
    extern void J250TraceRender(PVOID,ULONG);
    J250_KMD_CONTEXT *c=handle;
    if(c&&c->Magic==CONTEXT_MAGIC&&a)
        J250TraceRender(c->Device->Adapter->Paging.Context,
            (1u<<26)|(a->Flags.Flip?1u<<27:0)|(a->pDmaBuffer?1u<<28:0)|
            (a->pAllocationList?1u<<29:0)|(a->Flags.Blt?1u<<30:0)|
            (a->Flags.Value&~15u?1u<<31:0));
#endif
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!a||!a->pAllocationList||a->MultipassOffset||
       (a->SubRectCnt&&!a->pDstSubRects))return STATUS_INVALID_PARAMETER;
#ifdef J250_WP81_RENDER
    if(a->Flags.Value==0x81u||a->Flags.Value==1u){
        J250_KMD_CONTEXT *ctx=handle;
        if(ctx&&ctx->Magic==CONTEXT_MAGIC&&ctx->Device){
            J250_RENDER_KMD_ADAPTER *adapter=ctx->Device->Adapter;
            J250_KMD_RENDER_OPS *ops=&adapter->RenderOps;
            ULONG rot=ops->PathRotation?ops->PathRotation(ops->Context):0;
            if(rot==D3DKMDT_VPPR_ROTATE90||rot==D3DKMDT_VPPR_ROTATE270){
                lock_adapter(adapter);
                J250_KMD_OPEN *src=find_open(ctx->Device,a->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation);
                J250_KMD_OPEN *dst=find_open(ctx->Device,a->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX].hDeviceSpecificAllocation);
                if(dst&&dst->Allocation->Primary){
                    full.right=dst->Allocation->Usage.v1.Width;
                    full.bottom=dst->Allocation->Usage.v1.Height;
                }
                BOOLEAN native=src&&full.right<full.bottom&&
                    src->Allocation->Usage.v1.Width==(ULONG)full.right&&
                    src->Allocation->Usage.v1.Height==(ULONG)full.bottom;
                unlock_adapter(adapter);
                /* DWM renders NONPREROTATED swap chains in panel coordinates.
                 * Logical landscape damage must not index portrait rows. */
                physical=native&&(a->Flags.Rotate||a->DstRect.right>full.right||a->SrcRect.right>full.right);
                /* Only the damaged pixels are current in a rotating back buffer.
                 * Both allocations are already in panel order. */
                if(physical&&a->SubRectCnt&&a->SubRectCnt<=J250_RENDER_MAX_COMMANDS&&
                   !a->DstRect.left&&!a->DstRect.top&&a->DstRect.right==full.bottom&&
                   a->DstRect.bottom==full.right)
                    damageRotation=rot;
                if(!native&&a->Flags.Rotate)return rotated_present(handle,a);
            }
        }
    }
    if(a->Flags.Value==4u||a->Flags.Value==12u){
        struct {struct j250_render_batch_header header;struct j250_render_command cmd;} flip={0};
        DXGKARG_RENDER r={.pCommand=&flip,.CommandLength=sizeof(flip)};
        flip.header.magic=J250_RENDER_USER_BATCH_MAGIC;flip.header.version=J250_RENDER_USER_ABI_VERSION;
        flip.header.total_bytes=sizeof(flip);flip.header.command_count=1;
        flip.cmd.word[0]=J250_KMD_FLIP;flip.cmd.word[1]=J250_RENDER_COMMAND_BYTES;
        flip.cmd.word[2]=DXGK_PRESENT_SOURCE_INDEX;
        r.pDmaBuffer=a->pDmaBuffer;r.DmaSize=a->DmaSize;
        r.pDmaBufferPrivateData=a->pDmaBufferPrivateData;
        r.DmaBufferPrivateDataSize=a->DmaBufferPrivateDataSize;
        r.DmaBufferSegmentId=a->DmaBufferSegmentId;
        r.pAllocationList=a->pAllocationList;r.AllocationListSize=DXGK_PRESENT_SOURCE_INDEX+1;
        r.pPatchLocationListOut=patches;r.PatchLocationListOutSize=RTL_NUMBER_OF(patches);
        status=prepare_packet(handle,&r,TRUE,FALSE);
        if(NT_SUCCESS(status)){
            a->pDmaBuffer=r.pDmaBuffer;a->pDmaBufferPrivateData=r.pDmaBufferPrivateData;
        }
        return status;
    }
#endif
    if(!physical&&a->Flags.Value!=1u&&a->Flags.Value!=2u)return STATUS_NOT_SUPPORTED;
    copy=a->Flags.Blt?TRUE:FALSE;
    d=physical?full:a->DstRect;
    if(d.left<0||d.top<0||d.right<=d.left||d.bottom<=d.top)return STATUS_INVALID_PARAMETER;
    if(copy){
        s=physical?d:a->SrcRect;
        if(s.left<0||s.top<0||s.right<=s.left||s.bottom<=s.top)return STATUS_INVALID_PARAMETER;
        if(s.right-s.left!=d.right-d.left||s.bottom-s.top!=d.bottom-d.top)return STATUS_NOT_SUPPORTED;
        if(a->pAllocationList[DXGK_PRESENT_SOURCE_INDEX].hDeviceSpecificAllocation==
           a->pAllocationList[DXGK_PRESENT_DESTINATION_INDEX].hDeviceSpecificAllocation)
            return STATUS_NOT_SUPPORTED;
    }else RtlZeroMemory(&s,sizeof(s));
    n=(!physical||damageRotation)&&a->SubRectCnt?a->SubRectCnt:1u;
    if(n>J250_RENDER_MAX_COMMANDS)return STATUS_NOT_SUPPORTED;
    bytes=J250_RENDER_BATCH_HEADER_BYTES+n*J250_RENDER_COMMAND_BYTES;
    h=ExAllocatePoolWithTag(NonPagedPoolNx,bytes,OBJECT_TAG);
    if(!h)return STATUS_NO_MEMORY;
    RtlZeroMemory(h,bytes);
    h->magic=J250_RENDER_USER_BATCH_MAGIC;h->version=J250_RENDER_USER_ABI_VERSION;
    h->total_bytes=bytes;h->command_count=n;
    for(i=0;i<n;i++){
        RECT r=(!physical||damageRotation)&&a->SubRectCnt?a->pDstSubRects[i]:d;
        if(damageRotation&&!panel_damage(&r,full,damageRotation))goto done;
        ULONG *w=(ULONG *)((UCHAR *)h+J250_RENDER_BATCH_HEADER_BYTES+i*J250_RENDER_COMMAND_BYTES);
        if(r.left<d.left||r.top<d.top||r.right>d.right||r.bottom>d.bottom||
           r.right<=r.left||r.bottom<=r.top)goto done;
        w[1]=J250_RENDER_COMMAND_BYTES;
        if(copy){
            w[0]=J250_RENDER_COPY_TEXTURE2D;w[2]=DXGK_PRESENT_SOURCE_INDEX;w[3]=DXGK_PRESENT_DESTINATION_INDEX;
            w[6]=s.left+(r.left-d.left);w[7]=s.top+(r.top-d.top);
            w[8]=r.left;w[9]=r.top;w[10]=r.right-r.left;w[11]=r.bottom-r.top;
        }else{
            w[0]=J250_RENDER_CLEAR_TEXTURE2D;w[2]=DXGK_PRESENT_DESTINATION_INDEX;
            w[4]=r.left;w[5]=r.top;w[6]=r.right-r.left;w[7]=r.bottom-r.top;w[8]=a->Color;
        }
    }
    {
        DXGKARG_RENDER r={.pCommand=h,.CommandLength=bytes};
        r.pDmaBuffer=a->pDmaBuffer;r.DmaSize=a->DmaSize;
        r.pDmaBufferPrivateData=a->pDmaBufferPrivateData;
        r.DmaBufferPrivateDataSize=a->DmaBufferPrivateDataSize;
        r.DmaBufferSegmentId=a->DmaBufferSegmentId;
        r.pAllocationList=a->pAllocationList;r.AllocationListSize=DXGK_PRESENT_MAX_INDEX+1u;
        r.pPatchLocationListOut=patches;r.PatchLocationListOutSize=RTL_NUMBER_OF(patches);
        status=prepare_packet(handle,&r,TRUE,FALSE);
        if(NT_SUCCESS(status)){
            a->pDmaBuffer=r.pDmaBuffer;
            a->pDmaBufferPrivateData=r.pDmaBufferPrivateData;
        }
    }
done:
    ExFreePoolWithTag(h,OBJECT_TAG);
    return status;
}

NTSTATUS APIENTRY J250RenderPresent(CONST HANDLE handle,DXGKARG_PRESENT *a)
{
    NTSTATUS status=render_present(handle,a);
#ifdef J250_WP81_RENDER
    J250_KMD_CONTEXT *c=handle;
    if(!NT_SUCCESS(status)&&a&&c&&c->Magic==CONTEXT_MAGIC&&c->Device&&KeGetCurrentIrql()==PASSIVE_LEVEL){
        J250_RENDER_KMD_ADAPTER *adapter=c->Device->Adapter;
        RECT r=a->SubRectCnt&&a->pDstSubRects?a->pDstSubRects[0]:a->DstRect;
        lock_adapter(adapter);
        ULONG *p=adapter->PresentFailure;
        p[0]++;p[1]=status;p[2]=a->Flags.Value;
        p[3]=a->SubRectCnt;p[4]=a->SrcRect.right;p[5]=a->SrcRect.bottom;
        p[6]=a->DstRect.right;p[7]=a->DstRect.bottom;p[8]=a->DmaSize;
        p[9]=r.right;p[10]=r.bottom;p[11]=a->MultipassOffset;
        unlock_adapter(adapter);
    }
#endif
    return status;
}

NTSTATUS APIENTRY J250RenderPatch(CONST HANDLE handle,CONST DXGKARG_PATCH *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    const J250_KMD_DMA_PRIVATE *privateData;
    J250_KMD_RENDER_PACKET *p;
    ULONG i,seen[4]={0},*dma;
    NTSTATUS status=STATUS_SUCCESS;
    KIRQL old;
#ifdef J250_WP81_RENDER
    /* Synchronous aperture updates leave no DMA or relocations to patch.
     * VidMm can still request an ordered fence for this empty buffer. */
    if(args&&args->Flags.Value==1u&&KeGetCurrentIrql()==PASSIVE_LEVEL&&adapter_valid(a)&&
       !args->EngineOrdinal&&!args->DmaBufferSegmentId&&!args->AllocationListSize&&
       !args->PatchLocationListSubmissionStart&&!args->PatchLocationListSubmissionLength&&
       !args->DmaBufferSubmissionStartOffset&&!args->DmaBufferSubmissionEndOffset&&
       !args->DmaBufferPrivateDataSubmissionStartOffset&&!args->DmaBufferPrivateDataSubmissionEndOffset)
        return STATUS_SUCCESS;
#endif
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!args||
       args->DmaBufferSegmentId||args->EngineOrdinal||
       (args->Flags.Value&~14u)||(args->Flags.RedirectedPresent&&!args->Flags.Present)||
       (!args->Flags.Present&&(!args->pAllocationList||!args->pPatchLocationList))||
       !args->pDmaBuffer||
       args->AllocationListSize>DXGK_ALLOCATION_LIST_SIZE_GDICONTEXT||
       args->DmaBufferSubmissionStartOffset||args->DmaBufferSubmissionEndOffset>args->DmaBufferSize||
       args->DmaBufferPrivateDataSubmissionStartOffset||
       args->PatchLocationListSubmissionStart>args->PatchLocationListSize||
       args->PatchLocationListSubmissionLength>args->PatchLocationListSize-args->PatchLocationListSubmissionStart)
        return STATUS_INVALID_PARAMETER;
    privateData=private_span(args->pDmaBufferPrivateData,args->DmaBufferPrivateDataSize,
        args->DmaBufferPrivateDataSubmissionStartOffset,args->DmaBufferPrivateDataSubmissionEndOffset);
    if(!privateData)return STATUS_INVALID_PARAMETER;
    lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    p=packet_lookup_locked(a,privateData->Token);
    if(!p||!packet_private_valid(privateData,p)||(HANDLE)p->Context!=args->hContext||
       (p->State!=PACKET_PREPARED&&p->State!=PACKET_PREEMPTED)||
       args->DmaBufferSubmissionEndOffset!=p->DmaBytes||
       args->DmaBufferPrivateDataSubmissionEndOffset!=p->PrivateBytes||
       p->Present!=args->Flags.Present||
       args->PatchLocationListSubmissionLength!=(p->Present?0u:p->BindingCount)){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    p->State=PACKET_PATCHING;p->Patched=FALSE;
    KeReleaseSpinLock(&a->RenderLock,old);
    dma=args->pDmaBuffer;
    if(((ULONG_PTR)dma&3u)||dma[0]!=RENDER_DMA_MAGIC||dma[1]!=p->Token||
       dma[2]!=p->Epoch||dma[3]!=p->BindingCount){status=STATUS_INVALID_PARAMETER;goto done;}
    for(i=0;i<p->BindingCount;++i){
        if(p->Present){
            J250_KMD_PACKET_BINDING *binding=&p->Payload->Binding[i];
            ULONG index=binding->AllocationIndex;
            const DXGK_ALLOCATIONLIST *entry=args->pAllocationList&&index<args->AllocationListSize?
                &args->pAllocationList[index]:&p->Payload->CapturedAllocations[index];
            status=binding_address(binding,entry,FALSE);
            if(!NT_SUCCESS(status))goto done;
            continue;
        }
        const D3DDDI_PATCHLOCATIONLIST *patch=&args->pPatchLocationList[args->PatchLocationListSubmissionStart+i];
        ULONG slot=patch->SlotId;
        if(slot>=p->BindingCount||patch->Reserved||patch->DriverId!=RENDER_PATCH_ID||
           patch->AllocationIndex!=p->Payload->Binding[slot].AllocationIndex||
           patch->AllocationIndex>=args->AllocationListSize||patch->AllocationOffset||patch->SplitOffset||
           patch->PatchOffset!=RENDER_DMA_HEADER_BYTES+slot*4u||
           (seen[slot/32u]&(1u<<(slot%32u)))){status=STATUS_INVALID_PARAMETER;goto done;}
        seen[slot/32u]|=1u<<(slot%32u);
        status=binding_address(&p->Payload->Binding[slot],&args->pAllocationList[patch->AllocationIndex],FALSE);
        if(!NT_SUCCESS(status))goto done;
    }
    for(i=0;i<p->BindingCount;++i)dma[4u+i]=p->Payload->Binding[i].GpuAddress;
    p->PatchFence=args->SubmissionFenceId;p->HasPatchFence=TRUE;p->Patched=TRUE;
    p->NullRendering=args->Flags.NullRendering?TRUE:FALSE;
done:
    KeAcquireSpinLock(&a->RenderLock,&old);p->State=PACKET_PREPARED;
    KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return status;
}

static BOOLEAN fence_after_last(J250_RENDER_KMD_ADAPTER *a,ULONG fence)
{
    ULONG difference=fence-a->LastSubmitted;
    return !a->HaveSubmitted||(difference&&difference<=0x7fffffffu);
}
/* The OS creates this zero-length request directly, without a Render call.
 * Reserve all metadata at ConfigureRendering. Adjacent queued barriers are
 * equivalent and their completion fences can be coalesced in submission order.
 * With 128 retained user packets, at most 129 queued barrier groups plus one
 * active/retiring barrier can exist. No allocation or wait occurs here. */
static NTSTATUS submit_context_switch(J250_RENDER_KMD_ADAPTER *a,
                                     CONST DXGKARG_SUBMITCOMMAND *args)
{
    J250_KMD_RENDER_PACKET *p=NULL;
    ULONG i,slot,generation;
    KIRQL old;
    if((args->Flags.Value&~0x49u)||
       args->DmaBufferSubmissionStartOffset!=args->DmaBufferSubmissionEndOffset||
       args->DmaBufferSubmissionEndOffset>args->DmaBufferSize||
       args->DmaBufferPrivateDataSubmissionStartOffset!=args->DmaBufferPrivateDataSubmissionEndOffset||
       args->DmaBufferPrivateDataSubmissionEndOffset>args->DmaBufferPrivateDataSize)
        return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);
    if(!a->SystemPackets||!fence_after_last(a,args->SubmissionFenceId)||
       (a->RenderState!=RENDER_RUNNING&&a->RenderState!=RENDER_FAULTED)){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_INVALID_PARAMETER;
    }
    if(!IsListEmpty(&a->RenderQueue)){
        p=CONTAINING_RECORD(a->RenderQueue.Blink,J250_KMD_RENDER_PACKET,QueueLink);
        if(!p->ContextSwitch)p=NULL;
    }
    if(!p){
        for(i=0;i<RENDER_SYSTEM_PACKET_LIMIT;++i){
            slot=RENDER_USER_PACKET_LIMIT+i;
            if(!a->Packet[slot]&&!a->SystemPackets[i].State&&
               a->PacketGeneration[slot]<RENDER_TOKEN_GENERATION_MAX)break;
        }
        if(i==RENDER_SYSTEM_PACKET_LIMIT){
            /* The queue proof above excludes capacity exhaustion. Retire a
             * token generation instead of allowing stale-token aliasing. */
            KeReleaseSpinLock(&a->RenderLock,old);return STATUS_INTEGER_OVERFLOW;
        }
        slot=RENDER_USER_PACKET_LIMIT+i;p=&a->SystemPackets[i];
        generation=++a->PacketGeneration[slot];
        p->Token=(generation<<RENDER_TOKEN_SHIFT)|(slot+1u);p->Epoch=a->RenderEpoch;
        p->State=PACKET_QUEUED;p->ContextSwitch=TRUE;
        a->Packet[slot]=p;++a->PacketCount;InsertTailList(&a->RenderQueue,&p->QueueLink);
    }
    p->Fence=args->SubmissionFenceId;
    a->LastSubmitted=a->LastIssued=p->Fence;a->HaveSubmitted=a->HaveIssued=TRUE;
    KeReleaseSpinLock(&a->RenderLock,old);a->RenderOps.KickWorker(a->RenderOps.Context);
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderSubmitCommand(CONST HANDLE handle,CONST DXGKARG_SUBMITCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    const J250_KMD_DMA_PRIVATE *privateData;
    J250_KMD_RENDER_PACKET *p;
    KIRQL old;
    if(KeGetCurrentIrql()!=DISPATCH_LEVEL||!adapter_valid(a)||!args||
       args->EngineOrdinal||args->NodeOrdinal)return STATUS_INVALID_PARAMETER;
    if(args->Flags.ContextSwitch)return submit_context_switch(a,args);
#ifdef J250_WP81_RENDER
    if(args->Flags.Value==1u&&!args->DmaBufferSegmentId&&
       !args->DmaBufferSubmissionStartOffset&&!args->DmaBufferPrivateDataSubmissionStartOffset)
        return submit_context_switch(a,args);
#endif
    if(args->DmaBufferSegmentId||
#ifdef J250_WP81_RENDER
       (args->Flags.Value&~62u)||(args->Flags.FlipWithNoWait&&!args->Flags.Flip)||
#else
       (args->Flags.Value&~14u)||
#endif
       (args->Flags.RedirectedPresent&&!args->Flags.Present)||args->DmaBufferSubmissionStartOffset||
       args->DmaBufferSubmissionEndOffset>args->DmaBufferSize||
       args->DmaBufferPrivateDataSubmissionStartOffset)return STATUS_INVALID_PARAMETER;
    privateData=private_span(args->pDmaBufferPrivateData,args->DmaBufferPrivateDataSize,
        args->DmaBufferPrivateDataSubmissionStartOffset,args->DmaBufferPrivateDataSubmissionEndOffset);
    if(!privateData)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);p=packet_lookup_locked(a,privateData->Token);
    if(!p||!packet_private_valid(privateData,p)||(HANDLE)p->Context!=args->hContext||
#ifdef J250_WP81_RENDER
       p->Present!=(args->Flags.Present||args->Flags.Flip)||
       (args->Flags.Flip&&p->Payload->Job.command[0].word[0]!=J250_KMD_FLIP)||
#else
       p->Present!=args->Flags.Present||
#endif
       (p->State!=PACKET_PREPARED&&p->State!=PACKET_PREEMPTED)||!p->Patched||
       args->DmaBufferSubmissionEndOffset!=p->DmaBytes||
       args->DmaBufferPrivateDataSubmissionEndOffset!=p->PrivateBytes||
       (p->HasPatchFence&&p->PatchFence!=args->SubmissionFenceId)||
       !fence_after_last(a,args->SubmissionFenceId)||
       (a->RenderState!=RENDER_RUNNING&&a->RenderState!=RENDER_FAULTED)){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_INVALID_PARAMETER;
    }
    p->Fence=args->SubmissionFenceId;p->Payload->Job.fence=p->Fence;p->Payload->Job.epoch=p->Epoch;
    p->NullRendering=args->Flags.NullRendering?TRUE:FALSE;
    p->State=PACKET_QUEUED;InsertTailList(&a->RenderQueue,&p->QueueLink);
    a->LastSubmitted=a->LastIssued=p->Fence;a->HaveSubmitted=a->HaveIssued=TRUE;
    KeReleaseSpinLock(&a->RenderLock,old);
    a->RenderOps.KickWorker(a->RenderOps.Context);
    return STATUS_SUCCESS;
}

NTSTATUS APIENTRY J250RenderCancelCommand(CONST HANDLE handle,CONST DXGKARG_CANCELCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    const J250_KMD_DMA_PRIVATE *privateData;
    J250_KMD_RENDER_PACKET *p;
    KIRQL old;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!args)return STATUS_INVALID_PARAMETER;
    /* A never-submitted, zero-length OS context-switch request has no Render
     * metadata or retained resources. It is safe to cancel that empty request. */
    if(!args->DmaBufferSize&&!args->DmaBufferSubmissionStartOffset&&
       !args->DmaBufferSubmissionEndOffset&&!args->DmaBufferPrivateDataSize&&
       !args->DmaBufferPrivateDataSubmissionStartOffset&&
       !args->DmaBufferPrivateDataSubmissionEndOffset&&!args->AllocationListSize&&
       !args->PatchLocationListSize&&!args->PatchLocationListSubmissionStart&&
       !args->PatchLocationListSubmissionLength)return STATUS_SUCCESS;
    privateData=private_span(args->pDmaBufferPrivateData,args->DmaBufferPrivateDataSize,
        args->DmaBufferPrivateDataSubmissionStartOffset,args->DmaBufferPrivateDataSubmissionEndOffset);
    if(!privateData)return STATUS_INVALID_PARAMETER;
    lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    p=packet_lookup_locked(a,privateData->Token);
    /* Reset may already have retired this generation after proven DMA halt. */
    if(!p&&privateData->Magic==RENDER_PRIVATE_MAGIC&&privateData->Epoch<a->RenderEpoch){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_SUCCESS;
    }
    if(!p||!packet_private_valid(privateData,p)||(HANDLE)p->Context!=args->hContext||
       (p->State!=PACKET_PREPARED&&p->State!=PACKET_PREEMPTED)){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    a->Packet[(p->Token&RENDER_TOKEN_INDEX_MASK)-1u]=NULL;--a->PacketCount;
    KeReleaseSpinLock(&a->RenderLock,old);
    packet_release_passive(a,p);unlock_adapter(a);return STATUS_SUCCESS;
}

typedef struct J250_KMD_NOTIFICATION {
    J250_RENDER_KMD_ADAPTER *Adapter;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA Data;
#ifdef J250_WP81_TIMING
    struct jp_state *profile;
#endif
} J250_KMD_NOTIFICATION;
static BOOLEAN NTAPI notification_synchronized(PVOID context)
{
    J250_KMD_NOTIFICATION *n=context;
    J250_RENDER_KMD_ADAPTER *a=n->Adapter;
    ULONG fence,difference;
    /* No driver spinlock is acquired at DIRQL: the ISR could have interrupted
     * the CPU while that same lock was held at DISPATCH_LEVEL. */
    if(n->Data.InterruptType==DXGK_INTERRUPT_DMA_COMPLETED){
        fence=n->Data.DmaCompleted.SubmissionFenceId;difference=fence-a->LastReported;
        if(a->HaveReported&&(!difference||difference>0x7fffffffu))return TRUE;
        a->LastReported=fence;a->HaveReported=TRUE;
    }
#ifdef J250_WP81_TIMING
    JP_RUN(n->profile,JP_INTERRUPT,a->Dxgk.DxgkCbNotifyInterrupt(a->Dxgk.DeviceHandle,&n->Data));
    JP_RUN(n->profile,JP_DPC,(void)a->Dxgk.DxgkCbQueueDpc(a->Dxgk.DeviceHandle));
    /* Synchronous callback: switch the caller's scope to the return leg. */
    jp_stop(n->profile);
    jp_start(n->profile,JP_SYNC_RETURN);
#else
    a->Dxgk.DxgkCbNotifyInterrupt(a->Dxgk.DeviceHandle,&n->Data);
    (void)a->Dxgk.DxgkCbQueueDpc(a->Dxgk.DeviceHandle);
#endif
    return TRUE;
}
static NTSTATUS notify_source(BOOLEAN worker,J250_RENDER_KMD_ADAPTER *a,DXGK_INTERRUPT_TYPE type,
                                 ULONG fence,NTSTATUS fault,ULONG completed)
{
    J250_KMD_NOTIFICATION n;
    BOOLEAN called=FALSE;
    NTSTATUS status;
    KIRQL old;
    RtlZeroMemory(&n,sizeof(n));n.Adapter=a;n.Data.InterruptType=type;
#ifdef J250_WP81_TIMING
    if(worker)n.profile=a->RenderOps.Profile;
#else
    UNREFERENCED_PARAMETER(worker);
#endif
    if(type==DXGK_INTERRUPT_DMA_COMPLETED)n.Data.DmaCompleted.SubmissionFenceId=fence;
    else if(type==DXGK_INTERRUPT_DMA_PREEMPTED){
        n.Data.DmaPreempted.PreemptionFenceId=fence;
        n.Data.DmaPreempted.LastCompletedFenceId=completed;
    }else if(type==DXGK_INTERRUPT_DMA_FAULTED){
        n.Data.DmaFaulted.FaultedFenceId=fence;n.Data.DmaFaulted.Status=fault;
    }else return STATUS_INVALID_PARAMETER;
#ifdef J250_WP81_TIMING
    jp_start(n.profile,JP_SYNC_ENTER);
#endif
    status=a->Dxgk.DxgkCbSynchronizeExecution(a->Dxgk.DeviceHandle,
        notification_synchronized,&n,0u,&called);
#ifdef J250_WP81_TIMING
    jp_stop(n.profile);
#endif
    if(!NT_SUCCESS(status)||!called){
        KeAcquireSpinLock(&a->RenderLock,&old);
        if(a->RenderState!=RENDER_RESETTING&&a->RenderState!=RENDER_STOPPED)
            a->RenderState=RENDER_FAULTED;
        KeReleaseSpinLock(&a->RenderLock,old);
        return NT_SUCCESS(status)?STATUS_DEVICE_CONFIGURATION_ERROR:status;
    }
    return STATUS_SUCCESS;
}

#define notify_scheduler(...) notify_source(FALSE,__VA_ARGS__)
#if defined(J250_WP81_RENDER) || defined(J250_TEST_TILE_PAIR)
/* Only pair complete single-draw packets already owned by this queue.
 * Direct draws must share both color and depth targets and may not
 * sample either writable attachment. The backend checks live scanout
 * under its mutex; primary-capable back buffers are not necessarily live.
 * The direct path renders each scene as its own ordered submission, so it
 * does not require shared tiles, blend mode or overlapping rectangles. */
static const struct j250_render_job *tile_candidate(const J250_KMD_RENDER_PACKET *p)
{
    if(p->Present||p->NullRendering||p->ContextSwitch||!p->Payload)return NULL;
    const struct j250_render_job *j=&p->Payload->Job;
    const uint32_t *s=j->command[0].word;
    if(j->command_count<2||s[0]!=J250_RENDER_CUSTOM_STATE||s[7]==s[2]||
#ifdef J250_TEST_DIRECT_BLEND
       (s[3]&&s[7]==s[3])||
#else
       s[3]||!(s[15]&3u)||(s[15]&3u)==3u||
#endif
       j->command[j->command_count-1].word[0]!=J250_RENDER_CUSTOM_DRAW)return NULL;
    for(ULONG i=1;i+1<j->command_count;i++){
        const uint32_t *w=j->command[i].word;
        if(w[0]<J250_RENDER_CUSTOM_CONSTANTS||w[0]>J250_RENDER_CUSTOM_RASTER||
           (w[0]==J250_RENDER_CUSTOM_TEXTURE&&(w[3]==s[2]||(s[3]&&w[3]==s[3]))))return NULL;
    }
    return j;
}
#ifndef J250_TEST_DIRECT_BLEND
static BOOLEAN overlapping_draws(const struct j250_render_job *a,const struct j250_render_job *b)
{
    if(!(a->command[0].word[15]&32u)||!(b->command[0].word[15]&32u))return TRUE;
    const uint32_t *x=a->command[a->command_count-1].word,*y=b->command[b->command_count-1].word;
    return (x[4]&65535u)<(y[5]&65535u)&&(y[4]&65535u)<(x[5]&65535u)&&
           (x[4]>>16)<(y[5]>>16)&&(y[4]>>16)<(x[5]>>16);
}
#endif
#endif

NTSTATUS J250RenderKmdDequeue(J250_RENDER_KMD_ADAPTER *a,J250_KMD_RENDER_WORK *work)
{
    J250_KMD_RENDER_PACKET *p;
    KIRQL old;
    ULONG i,preemption,completed;
    if(work)RtlZeroMemory(work,sizeof(*work));
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!work)return STATUS_INVALID_PARAMETER;
    lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState!=RENDER_RUNNING){
        NTSTATUS status=a->RenderState==RENDER_FAULTED?STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE:STATUS_NO_MORE_ENTRIES;
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return status;
    }
    if(a->ActivePacket){KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_DEVICE_BUSY;}
    if(a->PreemptPending){
        preemption=a->PreemptionFence;completed=a->LastCompleted;
        /* Preemption reports LastCompletedFenceId itself. */
        a->PendingNotifies=0u;
        while(!IsListEmpty(&a->RenderQueue)){
            p=CONTAINING_RECORD(RemoveHeadList(&a->RenderQueue),J250_KMD_RENDER_PACKET,QueueLink);
            if(p->ContextSwitch){
                /* No Render/private packet exists for an OS barrier. A
                 * preempted barrier is recreated if the OS resubmits it. */
                a->Packet[(p->Token&RENDER_TOKEN_INDEX_MASK)-1u]=NULL;--a->PacketCount;
                RtlZeroMemory(p,sizeof(*p));
            }else{p->State=PACKET_PREEMPTED;p->HasPatchFence=FALSE;}
        }
        a->PreemptPending=FALSE;a->LastSubmitted=a->LastCompleted;a->HaveSubmitted=a->HaveCompleted;
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);
        {
            NTSTATUS status=notify_scheduler(a,DXGK_INTERRUPT_DMA_PREEMPTED,preemption,STATUS_SUCCESS,completed);
            return NT_SUCCESS(status)?STATUS_NO_MORE_ENTRIES:status;
        }
    }
    if(IsListEmpty(&a->RenderQueue)){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_NO_MORE_ENTRIES;
    }
    p=CONTAINING_RECORD(RemoveHeadList(&a->RenderQueue),J250_KMD_RENDER_PACKET,QueueLink);
    p->State=PACKET_ACTIVE;a->ActivePacket=p;
    for(i=0;i<p->BindingCount;++i)++p->Payload->Binding[i].Open->Allocation->Executing;
    work->PacketToken=p->Token;work->Epoch=p->Epoch;work->SubmissionFenceId=p->Fence;
    work->ContextSwitch=p->ContextSwitch;work->NullRendering=p->NullRendering;
    if(!p->ContextSwitch){
        work->ContextId=p->Context->Identifier;work->RuntimeDevice=p->Context->Device->RuntimeHandle;
        work->Job=&p->Payload->Job;
#if defined(J250_WP81_RENDER) || defined(J250_TEST_TILE_PAIR)
        if(work->Job->command[0].word[0]==J250_RENDER_CUSTOM_STATE){
            work->TileFlags=1u;
            if(p->Payload->Binding[0].Open->Allocation->Primary)work->TileFlags|=2u;
            if(tile_candidate(p))work->TileFlags|=4u;
        }
        while(work->ExtraCount<J250_EXTRA_DRAWS&&!IsListEmpty(&a->RenderQueue)&&(work->TileFlags&4u)){
            work->TileFlags|=8u;
            J250_KMD_RENDER_PACKET *q=CONTAINING_RECORD(a->RenderQueue.Flink,J250_KMD_RENDER_PACKET,QueueLink);
            const struct j250_render_job *j=work->Job,*k=tile_candidate(q);
            if(k)work->TileFlags|=16u;
            if(k&&j->command[0].word[2]==k->command[0].word[2])work->TileFlags|=32u;
            if(k&&q->Context==p->Context&&q->Epoch==p->Epoch&&q->Fence==p->Fence+1u+work->ExtraCount&&
               j->command[0].word[2]==k->command[0].word[2]&&
               j->command[0].word[3]==k->command[0].word[3]
#ifndef J250_TEST_DIRECT_BLEND
               &&overlapping_draws(j,k)
#endif
               ){
                RemoveEntryList(&q->QueueLink);
                q->State=PACKET_ACTIVE;a->Extra[a->ExtraCount++]=q;
                for(i=0;i<q->BindingCount;++i)++q->Payload->Binding[i].Open->Allocation->Executing;
                work->ExtraToken[work->ExtraCount]=q->Token;work->ExtraJob[work->ExtraCount++]=k;
            }else break;
        }
#endif
    }
    KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_SUCCESS;
}

NTSTATUS J250RenderKmdGetAllocationSnapshot(J250_RENDER_KMD_ADAPTER *a,ULONG packetToken,
    ULONG coreHandle,J250_KMD_ALLOCATION_SNAPSHOT *out)
{
    J250_KMD_RENDER_PACKET *p;
    J250_KMD_ALLOCATION *allocation;
    const struct j250_render_resource *r;
    KIRQL old;
    ULONG i;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!out)return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(out,sizeof(*out));lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    p=packet_lookup_locked(a,packetToken);
    BOOLEAN owned=p==a->ActivePacket;
    for(ULONG n=0;n<a->ExtraCount;n++)if(p==a->Extra[n])owned=TRUE;
    if(!p||!owned||p->State!=PACKET_ACTIVE||a->RenderState!=RENDER_RUNNING){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_DEVICE_NOT_READY;
    }
    KeReleaseSpinLock(&a->RenderLock,old);
    for(i=0;i<p->BindingCount;++i)if(p->Payload->Binding[i].Open->Allocation->CoreHandle==coreHandle)break;
    if(i==p->BindingCount){unlock_adapter(a);return STATUS_INVALID_HANDLE;}
    allocation=p->Payload->Binding[i].Open->Allocation;
    if(!allocation->Resident||allocation->Poisoned||!allocation->AddressSpace||!allocation->PhysicalPages||
       p->Payload->Binding[i].GpuAddress!=J250_VM_BASE+allocation->ResidentStart*PAGE_SIZE||
       j250_rm_lookup_retained(a->Manager,coreHandle,&r)!=J250_RENDER_OK){
        unlock_adapter(a);return STATUS_DEVICE_NOT_READY;
    }
    out->CoreHandle=coreHandle;out->GpuAddress=p->Payload->Binding[i].GpuAddress;
    /* Different allocation-list entries can alias one core resource. */
    for(;i<p->BindingCount;++i)
        if(p->Payload->Binding[i].Open->Allocation==allocation)
            out->WriteAccess|=p->Payload->Binding[i].WriteAccess;
    out->ByteLength=r->allocation_bytes;out->ResidentPageCount=allocation->ResidentPageCount;
    out->WriteCombined=allocation->WriteCombined;
    out->RuntimeDevice=p->Context->Device->RuntimeHandle;out->AddressSpace=allocation->AddressSpace;
    out->PhysicalPages=allocation->PhysicalPages;out->Description=r->desc;
    out->SubresourceCount=r->subresource_count;
    RtlCopyMemory(out->Subresource,r->sub,r->subresource_count*sizeof(r->sub[0]));
    unlock_adapter(a);return STATUS_SUCCESS;
}

NTSTATUS J250RenderKmdComplete(J250_RENDER_KMD_ADAPTER *a,ULONG token,ULONG epoch,NTSTATUS backendResult)
{
    J250_KMD_RENDER_PACKET *p;
    BOOLEAN defer=FALSE;
    KIRQL old;
    ULONG i,fence;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a))return STATUS_INVALID_PARAMETER;
#ifdef J250_WP81_TIMING
    JP_RUN(a->RenderOps.Profile,JP_ADAPTER,lock_adapter(a));
#else
    lock_adapter(a);
#endif
    KeAcquireSpinLock(&a->RenderLock,&old);
    p=packet_lookup_locked(a,token);
    if(!p||p!=a->ActivePacket||p->State!=PACKET_ACTIVE||p->Epoch!=epoch){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_INVALID_PARAMETER;
    }
    if(a->RenderState==RENDER_RESETTING){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_CANCELLED;
    }
    if(a->RenderState!=RENDER_RUNNING){
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);return STATUS_DEVICE_NOT_READY;
    }
    fence=p->Fence;
    if(!NT_SUCCESS(backendResult)){
        BOOLEAN pending=a->PendingNotifies!=0u;
        a->PendingNotifies=0u;
        a->RenderState=RENDER_FAULTED;
        KeReleaseSpinLock(&a->RenderLock,old);unlock_adapter(a);
        if(pending)(void)notify_scheduler(a,DXGK_INTERRUPT_DMA_COMPLETED,a->LastCompleted,STATUS_SUCCESS,a->LastCompleted);
        (void)notify_scheduler(a,DXGK_INTERRUPT_DMA_FAULTED,fence,backendResult,a->LastCompleted);
        return backendResult;
    }
    /* This value is advanced only for an actual successful backend result.
     * Aborted/preempted/reset work never takes this path. */
    ULONG extras=a->ExtraCount;
    a->ExtraCount=0;
    for(ULONG n=0;n<extras;n++){
        J250_KMD_RENDER_PACKET *q=a->Extra[n];
        fence=q->Fence;
        a->Packet[(q->Token&RENDER_TOKEN_INDEX_MASK)-1u]=NULL;--a->PacketCount;
        for(i=0;i<q->BindingCount;++i)--q->Payload->Binding[i].Open->Allocation->Executing;
    }
    a->LastCompleted=fence;a->HaveCompleted=TRUE;a->ActivePacket=NULL;
    /* A cumulative DMA fence can cover two adjacent worker jobs, including
     * queued draw bursts. Never wait for
     * a future submission or defer a flip, barrier, null job or preemption. */
    if(a->PendingNotifies<7u&&!p->Present&&!p->NullRendering&&!p->ContextSwitch&&
       !a->PreemptPending&&!IsListEmpty(&a->RenderQueue)){
        J250_KMD_RENDER_PACKET *next=CONTAINING_RECORD(a->RenderQueue.Flink,J250_KMD_RENDER_PACKET,QueueLink);
        defer=next->Context==p->Context&&next->Epoch==p->Epoch&&next->Fence==fence+1u&&
             !next->Present&&!next->NullRendering&&!next->ContextSwitch;
    }
    a->PendingNotifies=defer?(a->PendingNotifies+1u):0u;
    a->Packet[(p->Token&RENDER_TOKEN_INDEX_MASK)-1u]=NULL;--a->PacketCount;
    for(i=0;i<p->BindingCount;++i)--p->Payload->Binding[i].Open->Allocation->Executing;
    KeReleaseSpinLock(&a->RenderLock,old);
    for(ULONG n=0;n<extras;n++)packet_release_passive(a,a->Extra[n]);
#ifdef J250_WP81_TIMING
    JP_RUN(a->RenderOps.Profile,JP_RELEASE,packet_release_passive(a,p));
    unlock_adapter(a);
#else
    packet_release_passive(a,p);unlock_adapter(a);
#endif
    if(defer)return STATUS_SUCCESS;
#ifdef J250_WP81_TIMING
    JP_SCOPE(notify,a->RenderOps.Profile,JP_NOTIFY);
#endif
    return notify_source(TRUE,a,DXGK_INTERRUPT_DMA_COMPLETED,fence,STATUS_SUCCESS,fence);
}

NTSTATUS APIENTRY J250RenderPreemptCommand(CONST HANDLE handle,CONST DXGKARG_PREEMPTCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    KIRQL old;
    if(KeGetCurrentIrql()!=DISPATCH_LEVEL||!adapter_valid(a)||!args||args->NodeOrdinal||
       args->EngineOrdinal||args->Flags.Value)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState!=RENDER_RUNNING&&a->RenderState!=RENDER_FAULTED){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_DEVICE_NOT_READY;
    }
    if(a->PreemptPending&&a->PreemptionFence!=args->PreemptionFenceId){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_INVALID_PARAMETER;
    }
    a->PreemptionFence=args->PreemptionFenceId;a->PreemptPending=TRUE;
    KeReleaseSpinLock(&a->RenderLock,old);a->RenderOps.KickWorker(a->RenderOps.Context);
    return STATUS_SUCCESS;
}
NTSTATUS APIENTRY J250RenderQueryCurrentFence(CONST HANDLE handle,DXGKARG_QUERYCURRENTFENCE *args)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    KIRQL old;
    BOOLEAN have;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a)||!args||args->NodeOrdinal||args->EngineOrdinal)
        return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);args->CurrentFence=a->LastCompleted;have=a->HaveCompleted;
    KeReleaseSpinLock(&a->RenderLock,old);
    /* QueryCurrentFence must report a hardware-completed fence that an earlier
     * notification missed. The synchronized callback suppresses duplicates and
     * a stale query racing a newer completion. Reset retirement is already
     * marked reported and therefore never becomes a DMA_COMPLETED event. */
    return have?notify_scheduler(a,DXGK_INTERRUPT_DMA_COMPLETED,args->CurrentFence,
                                 STATUS_SUCCESS,args->CurrentFence):STATUS_SUCCESS;
}
VOID J250RenderKmdDpc(J250_RENDER_KMD_ADAPTER *a)
{
    if(adapter_valid(a)&&KeGetCurrentIrql()==DISPATCH_LEVEL&&a->Dxgk.DxgkCbNotifyDpc)
        a->Dxgk.DxgkCbNotifyDpc(a->Dxgk.DeviceHandle);
}

NTSTATUS APIENTRY J250RenderResetFromTimeout(CONST HANDLE handle)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    J250_KMD_RENDER_PACKET *retired[RENDER_PACKET_LIMIT];
    ULONG count=0,i,j;
    KIRQL old;
    NTSTATUS status;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a))return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState==RENDER_STOPPED){KeReleaseSpinLock(&a->RenderLock,old);return STATUS_SUCCESS;}
    if(a->RenderState==RENDER_DISABLED||a->RenderState==RENDER_RESETTING){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_DEVICE_NOT_READY;
    }
    a->RenderState=RENDER_RESETTING;KeReleaseSpinLock(&a->RenderLock,old);
    status=a->RenderOps.StopAndHalt(a->RenderOps.Context);
    if(!NT_SUCCESS(status)){
        KeAcquireSpinLock(&a->RenderLock,&old);a->RenderState=RENDER_FAULTED;
        KeReleaseSpinLock(&a->RenderLock,old);return status;
    }
    lock_adapter(a);KeAcquireSpinLock(&a->RenderLock,&old);
    for(i=0;i<RENDER_PACKET_LIMIT;++i)if(a->Packet[i]){
        J250_KMD_RENDER_PACKET *p=a->Packet[i];
        if(p->State==PACKET_ACTIVE)
            for(j=0;j<p->BindingCount;++j)--p->Payload->Binding[j].Open->Allocation->Executing;
        retired[count++]=p;a->Packet[i]=NULL;
    }
    a->PacketCount=0u;a->ActivePacket=NULL;a->ExtraCount=0;InitializeListHead(&a->RenderQueue);
    /* WDDM adapter-wide TDR retires the last submitted fence even though its
     * commands were aborted. This is the documented reset fence convention,
     * not GPU execution: no DMA_COMPLETED interrupt is emitted for that work.
     * OS level-3 exclusion plus StopAndHalt's worker join protect LastReported. */
    /* Preemption rebases the queue's submission comparison so paging fence IDs
     * can be reused; LastIssued separately remembers the last actual OS Submit
     * call, including a packet preempted but not yet resubmitted. */
    if(a->HaveIssued){a->LastCompleted=a->LastIssued;a->HaveCompleted=TRUE;
        a->LastReported=a->LastCompleted;a->HaveReported=TRUE;}
    a->LastSubmitted=a->LastCompleted;a->HaveSubmitted=a->HaveCompleted;a->PreemptPending=FALSE;
    a->PendingNotifies=0u;
    if(a->RenderEpoch!=MAXULONG)++a->RenderEpoch;
    a->RenderState=RENDER_STOPPED;KeReleaseSpinLock(&a->RenderLock,old);
    for(i=0;i<count;++i)packet_release_passive(a,retired[i]);
    unlock_adapter(a);return STATUS_SUCCESS;
}
NTSTATUS APIENTRY J250RenderRestartFromTimeout(CONST HANDLE handle)
{
    J250_RENDER_KMD_ADAPTER *a=handle;
    KIRQL old;
    NTSTATUS status;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!adapter_valid(a))return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&a->RenderLock,&old);
    if(a->RenderState!=RENDER_STOPPED||a->PacketCount||a->RenderEpoch==MAXULONG){
        KeReleaseSpinLock(&a->RenderLock,old);return STATUS_DEVICE_NOT_READY;
    }
    a->RenderState=RENDER_RESETTING;KeReleaseSpinLock(&a->RenderLock,old);
    status=a->RenderOps.Restart(a->RenderOps.Context);
    if(NT_SUCCESS(status)&&!a->RenderOps.Ready(a->RenderOps.Context))status=STATUS_DEVICE_NOT_READY;
    KeAcquireSpinLock(&a->RenderLock,&old);
    a->RenderState=NT_SUCCESS(status)?RENDER_RUNNING:RENDER_FAULTED;
    KeReleaseSpinLock(&a->RenderLock,old);return status;
}

/* This table expects the render adapter as its miniport handle. Do not install
 * it over the display-only driver's J250_DEVICE dispatch table. PnP and
 * capability queries remain the responsibility of the parent adapter. */
static VOID APIENTRY render_dpc(CONST PVOID handle)
{
    J250RenderKmdDpc((J250_RENDER_KMD_ADAPTER *)handle);
}
VOID J250RenderBindDdis(DRIVER_INITIALIZATION_DATA *table)
{
    table->DxgkDdiDpcRoutine=render_dpc;
    table->DxgkDdiCreateDevice=J250RenderCreateDevice;
    table->DxgkDdiDestroyDevice=J250RenderDestroyDevice;
    table->DxgkDdiCreateAllocation=J250RenderCreateAllocation;
    table->DxgkDdiDestroyAllocation=J250RenderDestroyAllocation;
    table->DxgkDdiDescribeAllocation=J250RenderDescribeAllocation;
    table->DxgkDdiGetStandardAllocationDriverData=J250RenderStandardAllocation;
    table->DxgkDdiOpenAllocation=J250RenderOpenAllocation;
    table->DxgkDdiCloseAllocation=J250RenderCloseAllocation;
    table->DxgkDdiCreateContext=J250RenderCreateContext;
    table->DxgkDdiDestroyContext=J250RenderDestroyContext;
    table->DxgkDdiRender=J250RenderCommands;
    table->DxgkDdiPresent=J250RenderPresent;
    table->DxgkDdiRenderKm=J250RenderKm;
    table->DxgkDdiPatch=J250RenderPatch;
    table->DxgkDdiSubmitCommand=J250RenderSubmitCommand;
    table->DxgkDdiPreemptCommand=J250RenderPreemptCommand;
    table->DxgkDdiCancelCommand=J250RenderCancelCommand;
    table->DxgkDdiQueryCurrentFence=J250RenderQueryCurrentFence;
    table->DxgkDdiBuildPagingBuffer=J250RenderBuildPagingBuffer;
    table->DxgkDdiResetFromTimeout=J250RenderResetFromTimeout;
    table->DxgkDdiRestartFromTimeout=J250RenderRestartFromTimeout;
    table->DxgkDdiQueryAdapterInfo=J250RenderQuerySegments;
}
