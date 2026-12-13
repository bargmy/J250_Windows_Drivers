/* SPDX-License-Identifier: MIT
 * Windows RT execution and pinned VidMm backing for typed JRB2 commands.
 * One global aperture is used ONLY with checked fixed operations. No app PM4,
 * physical address, or native shader is accepted. Arbitrary shaders need a
 * further isolation and validation design before this policy can be expanded.
 */
#include <ntifs.h> /* genuine WDK declaration of ZwWaitForSingleObject */
#include "j250_wddm_backend.h"
#include "j250_gpu_lease.h"
#include "j250_safe_access.h"
#include "j250_vm_switch.h"
#define BACKEND_TAG 'bF2J'
#define GPU_WAIT_US 100000U
#define MAX_DUMMY_PINS 128U

typedef struct J250_PAGE_PIN {
    LIST_ENTRY Link;
    ULONG Token,Count,Dummy;
    PMDL Mdl;
    PVOID Cpu,TemporaryMap;
    BOOLEAN OwnLocked;
} J250_PAGE_PIN;
struct J250_WDDM_BACKEND {
    J250_DEVICE *Display;
    J250_GPU_LEASE Lease;
    J250_RENDER_KMD_ADAPTER *Adapter;
    KMUTEX Mutex;
    KEVENT Event;
    HANDLE Thread;
    volatile LONG Stopping,Ready;
    struct j250_vm Vm;
    struct j250_vm_switch Switch;
    PVOID Tables;
    uint32_t *Owners;
    LIST_ENTRY Pins;
    ULONG DummyCount;
    ULONG PrimaryToken,PrimaryWidth,PrimaryHeight,PrimaryPitch;
    J250_PAGE_PIN *Update;
    J250_PAGE_PIN *NewDummy;
    ULONG AuthorizationIndex;
    BOOLEAN Unmapping,InPaging,RootPublished,Configured;
    J250_KMD_ALLOCATION_SNAPSHOT *Bindings;
    ULONG BindingCount;
    ULONGLONG GpuBytes,CpuBytes;
};
static NTSTATUS GpuStatus(int result)
{
    if(result==J250_GPU_OK)return STATUS_SUCCESS;
    if(result==J250_GPU_TIMEOUT)return STATUS_IO_TIMEOUT;
    if(result==J250_GPU_INVALID)return STATUS_INVALID_PARAMETER;
    if(result==J250_GPU_NOT_READY)return STATUS_DEVICE_NOT_READY;
    return STATUS_DEVICE_HARDWARE_ERROR;
}
static VOID BackendLock(J250_WDDM_BACKEND *b)
{ (void)KeWaitForSingleObject(&b->Mutex,Executive,KernelMode,FALSE,NULL); }
static VOID BackendUnlock(J250_WDDM_BACKEND *b)
{ (void)KeReleaseMutex(&b->Mutex,FALSE); }
static BOOLEAN Ready(PVOID context)
{ J250_WDDM_BACKEND *b=context;return b&&b->Ready&&!b->Stopping; }
static int Quiesced(void *context)
{
    J250_WDDM_BACKEND *b=context;
    return b->Lease.Core&&b->Lease.Core->dma_quiesced&&!b->Lease.Core->submitted;
}
static uint32_t ReadMmu(void *context,uint32_t offset)
{
    J250_WDDM_BACKEND *b=context;struct j250_smmu_ops *io=&b->Lease.Smmu->io;
    return io->read32(io->context,offset);
}
static void WriteMmu(void *context,uint32_t offset,uint32_t value)
{
    J250_WDDM_BACKEND *b=context;struct j250_smmu_ops *io=&b->Lease.Smmu->io;
    io->write32(io->context,offset,value);
}
static void Barrier(void *context)
{ UNREFERENCED_PARAMETER(context);J250MemoryBarrier(); }
static uint64_t Now(void *context)
{ UNREFERENCED_PARAMETER(context);return KeQueryInterruptTime()/10ULL; }
static void Delay(void *context,uint32_t us)
{
    J250_WDDM_BACKEND *b=context;
    b->Lease.Core->io.delay_us(b->Lease.Core->io.context,us);
}
static int Route(void *context)
{ J250_WDDM_BACKEND *b=context;return j250_smmu_probe(b->Lease.Smmu)==J250_SMMU_OK; }
static void CleanTables(void *context,const void *address,size_t bytes)
{
    J250_WDDM_BACKEND *b=context;
    NT_ASSERT(address==b->Tables&&bytes==J250_VM_TABLE_BYTES);
    UNREFERENCED_PARAMETER(b);UNREFERENCED_PARAMETER(address);UNREFERENCED_PARAMETER(bytes);
    J250MemoryBarrier(); /* one genuine NC contiguous table allocation */
}
static int Publish(void *context,const void *tables,size_t bytes,uint32_t root)
{
    J250_WDDM_BACKEND *b=context;
    b->RootPublished=TRUE; /* failed publication still requires verified detach */
    return j250_vm_switch_publish(&b->Switch,tables,bytes,root);
}
static J250_PAGE_PIN *FindPin(J250_WDDM_BACKEND *b,ULONG token,ULONG dummy)
{
    LIST_ENTRY *e;
    for(e=b->Pins.Flink;e!=&b->Pins;e=e->Flink) {
        J250_PAGE_PIN *p=CONTAINING_RECORD(e,J250_PAGE_PIN,Link);
        if(p->Token==token&&p->Dummy==dummy)return p;
    }
    return NULL;
}
static void FreePin(J250_PAGE_PIN *p)
{
    if(!p)return;
    if(p->Mdl) {
        if(p->OwnLocked)MmUnlockPages(p->Mdl);
        IoFreeMdl(p->Mdl);
    }
    if(p->TemporaryMap)MmUnmapIoSpace(p->TemporaryMap,PAGE_SIZE);
    ExFreePoolWithTag(p,BACKEND_TAG);
}

static NTSTATUS PinAddress(PVOID address,ULONG count,const uint32_t *expected,
                           ULONG token,ULONG dummy,PVOID temporary,J250_PAGE_PIN **out)
{
    J250_PAGE_PIN *pin;
    PPFN_NUMBER pfns;
    ULONG i,bytes;
    NTSTATUS status;
    *out=NULL;
    if(!address||((ULONG_PTR)address&(PAGE_SIZE-1U))||!count||count>J250_VM_PAGES||
       !expected||(ULONGLONG)(ULONG_PTR)address+(ULONGLONG)count*PAGE_SIZE>0x100000000ULL)
        return STATUS_INVALID_PARAMETER;
    bytes=count*PAGE_SIZE;
    pin=ExAllocatePoolWithTag(NonPagedPoolNx,sizeof(*pin),BACKEND_TAG);
    if(!pin)return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(pin,sizeof(*pin));pin->Token=token;pin->Dummy=dummy;pin->Count=count;
    /* This is a new MDL and a new lock, not a borrowed lock bit or partial MDL
     * over the OS paging request. Its system mapping outlives that request. */
    pin->Mdl=IoAllocateMdl(address,bytes,FALSE,FALSE,NULL);
    if(!pin->Mdl){ExFreePoolWithTag(pin,BACKEND_TAG);return STATUS_INSUFFICIENT_RESOURCES;}
    status=J250SafeProbeAndLockPages(pin->Mdl);
    if(!NT_SUCCESS(status))goto fail;
    /* A successful probe owns a matching unlock even for an unsupported I/O
     * MDL. Never infer ownership from borrowed/nonpaged/partial MDL flags. */
    pin->OwnLocked=(pin->Mdl->MdlFlags&MDL_PAGES_LOCKED)&&
        !(pin->Mdl->MdlFlags&(MDL_SOURCE_IS_NONPAGED_POOL|MDL_PARTIAL));
    if(!(pin->Mdl->MdlFlags&MDL_PAGES_LOCKED)||
       (pin->Mdl->MdlFlags&(MDL_SOURCE_IS_NONPAGED_POOL|MDL_PARTIAL|MDL_IO_SPACE))||
       MmGetMdlByteOffset(pin->Mdl)||MmGetMdlByteCount(pin->Mdl)!=bytes){
        status=STATUS_NOT_SUPPORTED;goto fail;
    }
    pfns=MmGetMdlPfnArray(pin->Mdl);
    for(i=0;i<count;++i){
        if(!pfns[i]||pfns[i]>0xfffffU||expected[i]!=(ULONG)pfns[i]*PAGE_SIZE){
            status=STATUS_INVALID_PARAMETER;goto fail;
        }
    }
    pin->Cpu=MmGetSystemAddressForMdlSafe(pin->Mdl,NormalPagePriority);
    if(!pin->Cpu){status=STATUS_INSUFFICIENT_RESOURCES;goto fail;}
    if((ULONG_PTR)pin->Cpu&(PAGE_SIZE-1U)){status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;}
    pin->TemporaryMap=temporary;*out=pin;return STATUS_SUCCESS;
fail:
    /* TemporaryMap is adopted only on success; its caller still owns it. */
    FreePin(pin);return status;
}

static NTSTATUS PinAllocation(J250_WDDM_BACKEND *b,ULONG token,PMDL osMdl,
                              ULONG offset,const uint32_t *pages,ULONG count,
                              J250_PAGE_PIN **out)
{
    PVOID source;
    ULONGLONG end;
    *out=NULL;
    if(!osMdl||!pages||!token||token==J250_VM_DUMMY_OWNER||!count||count>J250_VM_PAGES||
       MmGetMdlByteOffset(osMdl)||(osMdl->MdlFlags&(MDL_IO_SPACE|MDL_PARTIAL))||
       !(osMdl->MdlFlags&(MDL_PAGES_LOCKED|MDL_SOURCE_IS_NONPAGED_POOL))||FindPin(b,token,0U))
        return STATUS_INVALID_PARAMETER;
    end=((ULONGLONG)offset+count)*PAGE_SIZE;
    if(end>MmGetMdlByteCount(osMdl))return STATUS_INVALID_PARAMETER;
    source=MmGetSystemAddressForMdlSafe(osMdl,NormalPagePriority);
    if(!source||(ULONGLONG)(ULONG_PTR)source+end>0x100000000ULL)
        return STATUS_INSUFFICIENT_RESOURCES;
    return PinAddress((UCHAR *)source+offset*PAGE_SIZE,count,pages,token,0U,NULL,out);
}

static NTSTATUS PinDummy(J250_WDDM_BACKEND *b,PHYSICAL_ADDRESS physical,J250_PAGE_PIN **out)
{
    PVOID mapping;
    uint32_t page;
    NTSTATUS status;
    *out=NULL;
    if(physical.QuadPart<=0||physical.QuadPart>0xfffff000LL||(physical.LowPart&(PAGE_SIZE-1U)))
        return STATUS_INVALID_PARAMETER;
    if(FindPin(b,0U,physical.LowPart))return STATUS_SUCCESS;
    if(b->DummyCount>=MAX_DUMMY_PINS)return STATUS_INSUFFICIENT_RESOURCES;
    /* OS DummyPage is regular RAM. If Windows classifies this mapping as I/O
     * space or cannot independently lock it, reject eviction and keep the old
     * resource pinned. A mere mapping is not lifetime ownership. */
    mapping=MmMapIoSpace(physical,PAGE_SIZE,MmCached);
    if(!mapping)return STATUS_INSUFFICIENT_RESOURCES;
    page=physical.LowPart;
    status=PinAddress(mapping,1U,&page,0U,page,mapping,out);
    if(!NT_SUCCESS(status))MmUnmapIoSpace(mapping,PAGE_SIZE);
    return status;
}

static int AuthorizePage(void *context,uint32_t token,uint32_t physical,uint32_t access)
{
    J250_WDDM_BACKEND *b=context;
    J250_PAGE_PIN *p=b->Update;
    PPFN_NUMBER pfns;
    /* VM map preflight visits the captured vector in order. Check each entry
     * against the independently pinned vector without quadratic PFN scans. */
    if(!b->InPaging||b->Unmapping||!p||p->Dummy||p->Token!=token||
       b->AuthorizationIndex>=p->Count||access!=(J250_VM_READ|J250_VM_WRITE))return 0;
    pfns=MmGetMdlPfnArray(p->Mdl);
    if(physical!=(ULONG)pfns[b->AuthorizationIndex]*PAGE_SIZE)return 0;
    ++b->AuthorizationIndex;return 1;
}

static int AuthorizeDummy(void *context,uint32_t physical)
{
    J250_WDDM_BACKEND *b=context;
    J250_PAGE_PIN *p=FindPin(b,0U,physical);
    return p&&p->Count==1U&&p->Mdl&&(p->Mdl->MdlFlags&MDL_PAGES_LOCKED)&&
        (ULONG)MmGetMdlPfnArray(p->Mdl)[0]*PAGE_SIZE==physical;
}

static VOID FaultBackend(J250_WDDM_BACKEND *b)
{
    InterlockedExchange(&b->Ready,FALSE);
    InterlockedExchange(&b->Stopping,TRUE);
    (void)KeSetEvent(&b->Event,IO_NO_INCREMENT,FALSE);
}

/* PresentMutex -> backend mutex. Never acquire a KMD lock while holding
 * the backend mutex. Worker, paging and reset use this same exclusion. */
NTSTATUS J250WddmBeginDisplay(J250_WDDM_BACKEND *b)
{
    if(!b||KeGetCurrentIrql()>APC_LEVEL)return STATUS_INVALID_PARAMETER;
    BackendLock(b);
    if(!Ready(b)||!b->Configured||!b->Lease.Core||b->Lease.Backend!=b||
       b->Display->SystemDisplay||b->Display->AdapterPower!=PowerDeviceD0||
       b->Display->MonitorPower!=PowerDeviceD0||b->InPaging||
       !b->RootPublished||b->Vm.state!=J250_VM_ACTIVE||
       b->Lease.Core->state!=J250_GPU_READY||b->Lease.Core->submitted||
       b->Lease.Core->dma_quiesced){
        BackendUnlock(b);return STATUS_DEVICE_NOT_READY;
    }
    return STATUS_SUCCESS;
}
VOID J250WddmEndDisplay(J250_WDDM_BACKEND *b)
{
    if(b->Lease.Core->state!=J250_GPU_READY||b->Lease.Core->submitted||
       b->Lease.Core->dma_quiesced)FaultBackend(b);
    BackendUnlock(b);
}

static NTSTATUS PagingEnter(PVOID context,HANDLE runtimeDevice,ULONG token,PMDL mdl,
    ULONG offset,const uint32_t *pages,ULONG count,BOOLEAN unmapping,
    PHYSICAL_ADDRESS dummy,struct j250_vm **addressSpace)
{
    J250_WDDM_BACKEND *b=context;
    J250_PAGE_PIN *pin=NULL,*newDummy=NULL;
    NTSTATUS status;
    ULONG i;
    UNREFERENCED_PARAMETER(runtimeDevice); /* ownership was checked by the KMD */
    if(addressSpace)*addressSpace=NULL;
    if(!b||!addressSpace||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    BackendLock(b);
    if(!Ready(b)||b->InPaging||b->Vm.state!=J250_VM_ACTIVE){BackendUnlock(b);return STATUS_DEVICE_NOT_READY;}
    if(unmapping){
        pin=FindPin(b,token,0U);
        if(!pin||pin->Count!=count||!pages){BackendUnlock(b);return STATUS_INVALID_PARAMETER;}
        for(i=0;i<count;++i)if(pages[i]!=(ULONG)MmGetMdlPfnArray(pin->Mdl)[i]*PAGE_SIZE){
            BackendUnlock(b);return STATUS_INVALID_PARAMETER;
        }
        status=PinDummy(b,dummy,&newDummy);
    }else status=PinAllocation(b,token,mdl,offset,pages,count,&pin);
    if(!NT_SUCCESS(status)){BackendUnlock(b);return status;}
    if(!unmapping)InsertTailList(&b->Pins,&pin->Link);
    if(newDummy){InsertTailList(&b->Pins,&newDummy->Link);++b->DummyCount;}
    status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
    if(!NT_SUCCESS(status)){
        /* All independently owned pages remain retained after uncertain DMA. */
        FaultBackend(b);BackendUnlock(b);return status;
    }
    b->Update=pin;b->NewDummy=newDummy;b->AuthorizationIndex=0U;
    b->Unmapping=unmapping;b->InPaging=TRUE;*addressSpace=&b->Vm;
    return STATUS_SUCCESS; /* mutex and hardware halt remain held through Leave */
}

static NTSTATUS PagingLeave(PVOID context,struct j250_vm *vm,int result)
{
    J250_WDDM_BACKEND *b=context;
    NTSTATUS status=STATUS_SUCCESS;
    J250_PAGE_PIN *drop=NULL,*dropDummy=NULL;
    if(!b||!b->InPaging)return STATUS_INVALID_PARAMETER;
    if(vm!=&b->Vm||b->Vm.state==J250_VM_POISONED||!Quiesced(b)){
        status=STATUS_DEVICE_HARDWARE_ERROR;FaultBackend(b);
    }else{
        status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
        if(!NT_SUCCESS(status))FaultBackend(b);
        else if((result==J250_VM_OK&&b->Unmapping)||(result!=J250_VM_OK&&!b->Unmapping))
            drop=b->Update;
        if(NT_SUCCESS(status)&&result!=J250_VM_OK)dropDummy=b->NewDummy;
    }
    /* Only a successful table update and restart release old allocation pins.
     * Dummy pins outlive allocation records and remain until root detachment. */
    if(drop&&drop->Token==b->PrimaryToken)b->PrimaryToken=0;
    if(drop){RemoveEntryList(&drop->Link);FreePin(drop);}
    if(dropDummy){RemoveEntryList(&dropDummy->Link);--b->DummyCount;FreePin(dropDummy);}
    b->Update=NULL;b->NewDummy=NULL;b->AuthorizationIndex=0U;b->InPaging=FALSE;
    BackendUnlock(b);return status;
}

/* Blit model. The aperture is GPU virtual memory, never a physical DSI
 * scanout address. Hold the same mutex as paging through the last pixel.
 * Tokens include a generation and unmap invalidates the selection. */
static NTSTATUS CopyPrimary(J250_WDDM_BACKEND *b,ULONG token,ULONG w,ULONG h,ULONG pitch)
{
    J250_DEVICE *d=b->Display;
    J250_PAGE_PIN *pin=FindPin(b,token,0);
    J250_RECT rect={0,0,(LONG)w,(LONG)h};
    ULONG rotation=J250_ROTATE_0;
    if(!pin||!pin->Cpu||!pin->Mdl||!w||!h||pitch<w*4U||
       (ULONGLONG)pitch*h>(ULONGLONG)pin->Count*PAGE_SIZE)
        return STATUS_INVALID_PARAMETER;
    if(!d->Owned||!d->Started||d->SystemDisplay||!d->Framebuffer||
       b->Lease.Core->submitted||b->Lease.Core->state!=J250_GPU_READY)return STATUS_DEVICE_NOT_READY;
    if(!d->Visible||!d->ModeActive||d->PathPoweredOff||
       d->AdapterPower!=PowerDeviceD0||d->MonitorPower!=PowerDeviceD0)return STATUS_SUCCESS;
    if(w==J250_HEIGHT&&h==J250_WIDTH){
        if(d->Rotation==D3DKMDT_VPPR_ROTATE270)rotation=J250_ROTATE_90;
        else if(d->Rotation==D3DKMDT_VPPR_ROTATE90)rotation=J250_ROTATE_270;
        else return STATUS_NOT_SUPPORTED;
    }else if(w!=J250_WIDTH||h!=J250_HEIGHT)return STATUS_NOT_SUPPORTED;
    else if(d->Rotation==D3DKMDT_VPPR_ROTATE180)rotation=J250_ROTATE_180;
    if(!rotation&&d->DirectWrites&&d->BytesPerPixel==4&&d->Snapshot.Pitch==w*4U&&
       d->FramebufferBytes>=h*d->Snapshot.Pitch){
        /* X byte is ignored by the panel. Skip alignment padding in the primary. */
        for(ULONG y=0;y<h;y++)
            RtlCopyMemory((UCHAR*)d->Framebuffer+y*d->Snapshot.Pitch,
                          (const UCHAR*)pin->Cpu+y*pitch,d->Snapshot.Pitch);
    }else if(!j250_blit_rect(d->Framebuffer,d->FramebufferBytes,d->Snapshot.Pitch,
        J250_WIDTH,J250_HEIGHT,d->BytesPerPixel,pin->Cpu,(SIZE_T)pin->Count*PAGE_SIZE,
        pitch,w,h,&rect,rotation))return STATUS_INVALID_PARAMETER;
    J250MemoryBarrier();
    ++d->Presents;
    return STATUS_SUCCESS;
}
/* Display state updates take PresentMutex first. The worker only takes
 * the backend mutex. Never wait on a worker or touch hardware at bugcheck. */
NTSTATUS J250WddmRefresh(J250_DEVICE *d,BOOLEAN blank)
{
    J250_WDDM_BACKEND *b=d->RenderBackend;
    NTSTATUS status=STATUS_SUCCESS;
    if(!b||!d->RenderOnline||KeGetCurrentIrql()>APC_LEVEL)return STATUS_DEVICE_NOT_READY;
    BackendLock(b);
    if(!d->Owned||!d->Started||!d->Framebuffer||d->SystemDisplay)status=STATUS_DEVICE_NOT_READY;
    else if(blank){
        j250_clear_surface(d->Framebuffer,d->Snapshot.Pitch,J250_WIDTH,J250_HEIGHT,d->BytesPerPixel);
        J250MemoryBarrier();
    }else if(b->PrimaryToken&&Ready(b))
        status=CopyPrimary(b,b->PrimaryToken,b->PrimaryWidth,b->PrimaryHeight,b->PrimaryPitch);
    BackendUnlock(b);
    return status;
}
static NTSTATUS BindPrimary(PVOID context,ULONG token,ULONG w,ULONG h,ULONG pitch)
{
    J250_WDDM_BACKEND *b=context;
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    BackendLock(b);
    if(Ready(b)){
        status=token?CopyPrimary(b,token,w,h,pitch):STATUS_SUCCESS;
        if(NT_SUCCESS(status)){
            b->PrimaryToken=token;b->PrimaryWidth=w;b->PrimaryHeight=h;b->PrimaryPitch=pitch;
        }
    }
    BackendUnlock(b);
    return status;
}
NTSTATUS APIENTRY J250WddmSetSource(CONST HANDLE handle,CONST DXGKARG_SETVIDPNSOURCEADDRESS *args)
{
    J250_DEVICE *d=handle;
    if(!d||!d->RenderOnline||!d->RenderBackend)return STATUS_DEVICE_NOT_READY;
    NTSTATUS result=J250RenderSelectPrimary(d->RenderBackend->Adapter,args,BindPrimary,d->RenderBackend);
    if(args && args->hAllocation && KeGetCurrentIrql()==PASSIVE_LEVEL){
        J250BootValue(L"SourceFlags60",args->Flags.Value);
        J250BootValue(L"SourceSegment60",args->PrimarySegment);
        J250BootValue(L"SourceOffset60",args->PrimaryAddress.LowPart);
        J250BootValue(L"SourceResult60",result);
    }
    return result;
}

static VOID KickWorker(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    if(b)(void)KeSetEvent(&b->Event,IO_NO_INCREMENT,FALSE);
}

static J250_KMD_ALLOCATION_SNAPSHOT *Binding(J250_WDDM_BACKEND *b,ULONG token)
{
    ULONG i;
    for(i=0;i<b->BindingCount;++i)if(b->Bindings[i].CoreHandle==token)return &b->Bindings[i];
    return NULL;
}

static NTSTATUS CaptureBindings(J250_WDDM_BACKEND *b,const J250_KMD_RENDER_WORK *work)
{
    ULONG i;
    NTSTATUS status;
    b->BindingCount=0U;
    if(!work->Job||!work->Job->command_count||work->Job->command_count>J250_RENDER_MAX_COMMANDS||
       !work->Job->reference_count||work->Job->reference_count>J250_RENDER_MAX_JOB_REFS)
        return STATUS_INVALID_PARAMETER;
    /* This runs before the GPU mutex: paging holds the KMD mutex while it
     * waits for the GPU mutex, so reversing that order would deadlock. */
    for(i=0;i<work->Job->reference_count;++i){
        status=J250RenderKmdGetAllocationSnapshot(b->Adapter,work->PacketToken,
            work->Job->references[i],&b->Bindings[i]);
        if(!NT_SUCCESS(status))return status;
        ++b->BindingCount;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS ValidateBindings(J250_WDDM_BACKEND *b)
{
    ULONG i,j;
    for(i=0;i<b->BindingCount;++i){
        J250_KMD_ALLOCATION_SNAPSHOT *s=&b->Bindings[i];
        J250_PAGE_PIN *p=FindPin(b,s->CoreHandle,0U);
        if(!p||s->AddressSpace!=&b->Vm||s->ResidentPageCount!=p->Count||!s->PhysicalPages||
           s->ByteLength!=p->Count*PAGE_SIZE||s->GpuAddress<J250_VM_BASE||s->GpuAddress>=J250_VM_BASE+J250_VM_BYTES||
           (s->GpuAddress&(PAGE_SIZE-1U))||s->ByteLength>J250_VM_BASE+J250_VM_BYTES-s->GpuAddress)
            return STATUS_INVALID_PARAMETER;
        for(j=0;j<p->Count;++j){
            uint32_t physical,access;
            if(s->PhysicalPages[j]!=(ULONG)MmGetMdlPfnArray(p->Mdl)[j]*PAGE_SIZE||
               j250_vm_lookup(&b->Vm,s->GpuAddress+j*PAGE_SIZE,&physical,&access)!=J250_VM_OK||
               physical!=s->PhysicalPages[j]||access!=(J250_VM_READ|J250_VM_WRITE))
                return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
    }
    return STATUS_SUCCESS;
}

static BOOLEAN ByteRange(const J250_KMD_ALLOCATION_SNAPSHOT *s,ULONG offset,ULONG bytes)
{
    return s&&bytes&&offset<=s->ByteLength&&bytes<=s->ByteLength-offset;
}

static NTSTATUS CpuTransfer(J250_WDDM_BACKEND *b,J250_KMD_ALLOCATION_SNAPSHOT *source,ULONG sourceOffset,
    J250_KMD_ALLOCATION_SNAPSHOT *destination,ULONG destinationOffset,ULONG bytes,
    ULONG fill,ULONG value,ULONG pixelBytes)
{
    J250_PAGE_PIN *src=source?FindPin(b,source->CoreHandle,0U):NULL;
    J250_PAGE_PIN *dst=FindPin(b,destination->CoreHandle,0U);
    NTSTATUS status;
    ULONG done=0U,i;
    if(!dst||(!fill&&!src)||!ByteRange(destination,destinationOffset,bytes)||
       (!fill&&!ByteRange(source,sourceOffset,bytes))||!pixelBytes||pixelBytes>4U||
       (fill&&bytes%pixelBytes))return STATUS_INVALID_PARAMETER;
    status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
    if(!NT_SUCCESS(status))return status;
    if(src)KeFlushIoBuffers(src->Mdl,TRUE,TRUE);
    KeFlushIoBuffers(dst->Mdl,TRUE,TRUE);
    J250MemoryBarrier();
    while(done<bytes){
        ULONG length=bytes-done;
        UCHAR *target=(UCHAR *)dst->Cpu+destinationOffset+done;
        if(b->Stopping)return STATUS_CANCELLED; /* halt remains held */
        if(length>65532U)length=65532U;
        if(fill){
            for(i=0;i<length;++i)target[i]=(UCHAR)(value>>(8U*((done+i)%pixelBytes)));
        }else RtlMoveMemory(target,(UCHAR *)src->Cpu+sourceOffset+done,length);
        done+=length;b->CpuBytes+=length;
    }
    /* Publish CPU writes before any following GPU command. Read-operation
     * invalidation alone is not a substitute for cleaning these dirty lines. */
    KeFlushIoBuffers(dst->Mdl,FALSE,TRUE);J250MemoryBarrier();
    return GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
}

static NTSTATUS Transfer(J250_WDDM_BACKEND *b,J250_KMD_ALLOCATION_SNAPSHOT *src,ULONG srcOffset,
    J250_KMD_ALLOCATION_SNAPSHOT *dst,ULONG dstOffset,ULONG bytes,ULONG fill,ULONG value,ULONG bpp)
{
    ULONG done=0U;
    if(!ByteRange(dst,dstOffset,bytes)||(!fill&&!ByteRange(src,srcOffset,bytes)))
        return STATUS_INVALID_PARAMETER;
    if((dstOffset&3U)||(!fill&&(srcOffset&3U))||(fill&&bpp!=4U))
        return CpuTransfer(b,src,srcOffset,dst,dstOffset,bytes,fill,value,bpp);
    while(bytes-done>=32U){
        struct j250_gpu_copy copy;
        ULONG length=(bytes-done)&~31U;
        NTSTATUS status;
        if(b->Stopping)return STATUS_CANCELLED;
        /* The physical-device history requires all eight Y lanes. Reshape
         * only exact contiguous 32-byte multiples into eight compact rows;
         * never pad a resource access to fill a workgroup. */
        if(length>65504U)length=65504U;
        RtlZeroMemory(&copy,sizeof(copy));
        copy.source_gpu=src?src->GpuAddress+srcOffset+done:0U;
        copy.destination_gpu=dst->GpuAddress+dstOffset+done;
        copy.width=length/32U;copy.height=8U;
        copy.source_pitch=copy.destination_pitch=copy.width*4U;copy.destination_bpp=4U;
        status=GpuStatus(j250_gpu_transfer_raw32(b->Lease.Core,&copy,fill,value,GPU_WAIT_US));
        if(!NT_SUCCESS(status))return status; /* never CPU-fallback after a failed GPU submission */
        done+=length;b->GpuBytes+=length;
    }
    if(done<bytes)
        return CpuTransfer(b,src,srcOffset+done,dst,dstOffset+done,bytes-done,fill,value,bpp);
    return STATUS_SUCCESS;
}

static ULONG PixelBytes(ULONG format)
{
    if(format>=J250_RENDER_FORMAT_BGRA8&&format<=J250_RENDER_FORMAT_D24S8)return 4U;
    if(format==J250_RENDER_FORMAT_R16)return 2U;
    if(format==J250_RENDER_FORMAT_R32)return 4U;
    return 0U;
}

static NTSTATUS ExecuteCommand(J250_WDDM_BACKEND *b,const struct j250_render_command *command)
{
    const uint32_t *c=command->word;
    J250_KMD_ALLOCATION_SNAPSHOT *src=NULL,*dst;
    const struct j250_render_subresource *ss=NULL,*ds;
    ULONG row,width,height,sx=0U,sy=0U,dx,dy,bpp,fill,value=0U;
    NTSTATUS status;
    if(c[1]!=J250_RENDER_COMMAND_BYTES)return STATUS_INVALID_PARAMETER;
    if(c[0]==J250_RENDER_COPY_BUFFER){
        src=Binding(b,c[2]);dst=Binding(b,c[3]);
        if(!src||!dst||src->Description.kind!=J250_RENDER_BUFFER||dst->Description.kind!=J250_RENDER_BUFFER||
           !c[6]||c[4]>src->Description.byte_length||c[6]>src->Description.byte_length-c[4]||
           c[5]>dst->Description.byte_length||c[6]>dst->Description.byte_length-c[5])return STATUS_INVALID_PARAMETER;
        return Transfer(b,src,c[4],dst,c[5],c[6],0U,0U,1U);
    }
    if(c[0]==J250_RENDER_FILL_BUFFER){
        dst=Binding(b,c[2]);
        if(!dst||dst->Description.kind!=J250_RENDER_BUFFER||((c[3]|c[4])&3U)||!c[4]||
           c[3]>dst->Description.byte_length||c[4]>dst->Description.byte_length-c[3])return STATUS_INVALID_PARAMETER;
        return Transfer(b,NULL,0U,dst,c[3],c[4],1U,c[5],4U);
    }
    if(c[0]==J250_RENDER_COPY_TEXTURE2D){
        src=Binding(b,c[2]);dst=Binding(b,c[3]);fill=0U;
        if(!src||!dst||src->Description.kind!=J250_RENDER_TEXTURE2D||
           src->Description.format!=dst->Description.format||c[4]>=src->SubresourceCount||c[5]>=dst->SubresourceCount)
            return STATUS_INVALID_PARAMETER;
        ss=&src->Subresource[c[4]];ds=&dst->Subresource[c[5]];
        sx=c[6];sy=c[7];dx=c[8];dy=c[9];width=c[10];height=c[11];
    }else if(c[0]==J250_RENDER_CLEAR_TEXTURE2D){
        dst=Binding(b,c[2]);fill=1U;value=c[8];
        if(!dst||c[3]>=dst->SubresourceCount)return STATUS_INVALID_PARAMETER;
        ds=&dst->Subresource[c[3]];dx=c[4];dy=c[5];width=c[6];height=c[7];
    }else return STATUS_NOT_SUPPORTED;
    bpp=PixelBytes(dst->Description.format);
    if(dst->Description.kind!=J250_RENDER_TEXTURE2D||!bpp||!width||!height||
       dx>ds->width||width>ds->width-dx||dy>ds->height||height>ds->height-dy||
       (!fill&&(sx>ss->width||width>ss->width-sx||sy>ss->height||height>ss->height-sy)))
        return STATUS_INVALID_PARAMETER;
    /* Issue rectangular raw32 operations for distinct surfaces. Preserve
     * complete eight-lane Y groups without extending either clip. Limit
     * work per submission for cancellation and the existing timeout. */
    row=0;
    if(bpp==4U&&width<=2047U&&ds->row_pitch<=65535U&&!(ds->row_pitch&3U)&&
       (fill||(src!=dst&&ss->row_pitch<=65535U&&!(ss->row_pitch&3U)))){
        while(height-row>=8U){
            struct j250_gpu_copy op;
            ULONG lines=(height-row)&~7U;
            ULONG to=ds->offset+(dy+row)*ds->row_pitch+dx*4U;
            ULONG from=fill?0U:ss->offset+(sy+row)*ss->row_pitch+sx*4U;
            if(lines>64U)lines=64U;
            if(b->Stopping)return STATUS_CANCELLED;
            if(!ByteRange(dst,to,(lines-1U)*ds->row_pitch+width*4U)||
               (!fill&&!ByteRange(src,from,(lines-1U)*ss->row_pitch+width*4U)))
                return STATUS_INVALID_PARAMETER;
            RtlZeroMemory(&op,sizeof(op));
            op.destination_gpu=dst->GpuAddress+to;op.destination_pitch=ds->row_pitch;
            op.source_gpu=fill?0U:src->GpuAddress+from;
            op.source_pitch=fill?ds->row_pitch:ss->row_pitch;
            op.width=width;op.height=lines;op.destination_bpp=4U;
            status=GpuStatus(j250_gpu_transfer_raw32(b->Lease.Core,&op,fill,value,GPU_WAIT_US));
            if(!NT_SUCCESS(status))return status;
            b->GpuBytes+=width*lines*4U;row+=lines;
        }
    }
    for(;row<height;++row){
        ULONG sourceOffset=fill?0U:ss->offset+(sy+row)*ss->row_pitch+sx*bpp;
        ULONG destinationOffset=ds->offset+(dy+row)*ds->row_pitch+dx*bpp;
        status=Transfer(b,src,sourceOffset,dst,destinationOffset,width*bpp,fill,value,bpp);
        if(!NT_SUCCESS(status))return status;
    }
    return STATUS_SUCCESS;
}

static NTSTATUS RunWork(J250_WDDM_BACKEND *b,const J250_KMD_RENDER_WORK *work)
{
    NTSTATUS status=STATUS_SUCCESS;
    ULONG i;
    if(!work->ContextSwitch&&!work->NullRendering){
        status=CaptureBindings(b,work);
        if(!NT_SUCCESS(status))return status;
    }
    BackendLock(b);
    if(!Ready(b)||b->Vm.state!=J250_VM_ACTIVE||b->Lease.Core->state!=J250_GPU_READY||
       b->Lease.Core->submitted){status=STATUS_DEVICE_NOT_READY;goto done;}
    if(work->ContextSwitch){
        /* Real scheduler barrier: halt every client, publish empty root, then
         * restore the typed global address space and CP state. No prior app
         * descriptor or resource pointer survives this boundary. */
        b->BindingCount=0U;
        status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
        if(NT_SUCCESS(status)&&j250_vm_block(&b->Vm)!=J250_VM_OK)status=STATUS_DEVICE_HARDWARE_ERROR;
        if(NT_SUCCESS(status)&&j250_vm_activate(&b->Vm)!=J250_VM_OK)status=STATUS_DEVICE_HARDWARE_ERROR;
        if(NT_SUCCESS(status))status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
        goto done;
    }
    if(work->NullRendering)goto done; /* explicit OS no-render request, in queue order */
    status=ValidateBindings(b);
    if(!NT_SUCCESS(status))goto done;
    for(i=0;i<b->BindingCount;++i)
        KeFlushIoBuffers(FindPin(b,b->Bindings[i].CoreHandle,0U)->Mdl,FALSE,TRUE);
    J250MemoryBarrier();
    for(i=0;i<work->Job->command_count;++i){
        const struct j250_render_command *c=&work->Job->command[i];
        if(c->word[0]==J250_RENDER_COLOR_VERTEX||c->word[0]==J250_RENDER_TEXTURE_VERTEX){
            ULONG n=1;
            while(i+n<work->Job->command_count&&c[n].word[0]==c->word[0]&&
                  c[n].word[15]==c->word[15]&&c[n].word[11]==c->word[11]&&c[n].word[14]==c->word[14]&&
                  c[n].word[2]==c->word[2])++n;
            status=J250ScheduledDraw(b->Display,Binding(b,c->word[2]),
                c->word[0]==J250_RENDER_TEXTURE_VERTEX?Binding(b,c->word[11]):NULL,c,n);
            i+=n-1;
        }else status=ExecuteCommand(b,c);
        if(!NT_SUCCESS(status))break;
    }
    if(NT_SUCCESS(status)){
        for(i=0;i<b->BindingCount;++i)
            KeFlushIoBuffers(FindPin(b,b->Bindings[i].CoreHandle,0U)->Mdl,TRUE,TRUE);
        J250MemoryBarrier();
        if(b->PrimaryToken){
            for(i=0;i<work->Job->command_count;i++){
                const uint32_t *c=work->Job->command[i].word;
                if((c[0]==J250_RENDER_COPY_TEXTURE2D&&c[3]==b->PrimaryToken)||
                   ((c[0]==J250_RENDER_CLEAR_TEXTURE2D||c[0]==J250_RENDER_COLOR_VERTEX||c[0]==J250_RENDER_TEXTURE_VERTEX)&&c[2]==b->PrimaryToken)){
                    status=CopyPrimary(b,b->PrimaryToken,b->PrimaryWidth,b->PrimaryHeight,b->PrimaryPitch);
                    break;
                }
            }
        }
    }
done:
    b->BindingCount=0U;
    if(!NT_SUCCESS(status))FaultBackend(b);
    BackendUnlock(b);return status;
}

static VOID NTAPI Worker(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    while(!b->Stopping){
        J250_KMD_RENDER_WORK work;
        NTSTATUS status=J250RenderKmdDequeue(b->Adapter,&work);
        if(status==STATUS_NO_MORE_ENTRIES){
            (void)KeWaitForSingleObject(&b->Event,Executive,KernelMode,FALSE,NULL);
            continue;
        }
        if(!NT_SUCCESS(status)){FaultBackend(b);break;}
        status=RunWork(b,&work);
        /* No GPU mutex is held while acquiring KMD ownership or notifying
         * the scheduler. Only actual completion reaches the success case. */
        status=J250RenderKmdComplete(b->Adapter,work.PacketToken,work.Epoch,status);
        if(!NT_SUCCESS(status)){FaultBackend(b);break;}
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS StartWorker(J250_WDDM_BACKEND *b)
{
    OBJECT_ATTRIBUTES attributes;
    HANDLE thread=NULL;
    NTSTATUS status;
    if(b->Thread)return STATUS_DEVICE_BUSY;
    InitializeObjectAttributes(&attributes,NULL,OBJ_KERNEL_HANDLE,NULL,NULL);
    InterlockedExchange(&b->Stopping,FALSE);
    status=PsCreateSystemThread(&thread,THREAD_ALL_ACCESS,&attributes,NULL,NULL,Worker,b);
    if(NT_SUCCESS(status))b->Thread=thread;
    if(!NT_SUCCESS(status))InterlockedExchange(&b->Stopping,TRUE);
    return status;
}

static NTSTATUS StopAndHalt(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    NTSTATUS status=STATUS_SUCCESS;
    LARGE_INTEGER timeout;
    if(!b||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    FaultBackend(b);
    if(b->Thread){
        timeout.QuadPart=-20000000LL; /* bounded two-second worker join */
        status=ZwWaitForSingleObject(b->Thread,FALSE,&timeout);
        if(status!=STATUS_SUCCESS){
            if(status==STATUS_TIMEOUT)return STATUS_IO_TIMEOUT;
            return NT_SUCCESS(status)?STATUS_UNSUCCESSFUL:status;
        }
        (void)ZwClose(b->Thread);b->Thread=NULL;
    }
    BackendLock(b);
    if(b->Lease.Core){
        status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
        if(NT_SUCCESS(status)&&b->Vm.state!=J250_VM_EMPTY&&j250_vm_block(&b->Vm)!=J250_VM_OK)
            status=STATUS_DEVICE_HARDWARE_ERROR;
    }
    BackendUnlock(b);return status;
}

static NTSTATUS Restart(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    NTSTATUS status;
    if(!b||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    BackendLock(b);
    if(b->Thread||!b->Lease.Core||b->Vm.state!=J250_VM_BLOCKED||!Quiesced(b)){
        BackendUnlock(b);return STATUS_DEVICE_NOT_READY;
    }
    if(j250_vm_activate(&b->Vm)!=J250_VM_OK){BackendUnlock(b);return STATUS_DEVICE_HARDWARE_ERROR;}
    status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
    if(NT_SUCCESS(status))status=StartWorker(b);
    if(NT_SUCCESS(status))InterlockedExchange(&b->Ready,TRUE);
    else FaultBackend(b);
    BackendUnlock(b);return status;
}

static BOOLEAN InterruptResource(const CM_RESOURCE_LIST *resources)
{
    ULONG i,j;
    const CM_FULL_RESOURCE_DESCRIPTOR *full;
    if(!resources||resources->Count!=1U)return FALSE;
    full=resources->List;
    for(i=0;i<resources->Count;++i){
        if(full->PartialResourceList.Count>256U)return FALSE;
        for(j=0;j<full->PartialResourceList.Count;++j){
            const CM_PARTIAL_RESOURCE_DESCRIPTOR *r=&full->PartialResourceList.PartialDescriptors[j];
            if(r->Type==CmResourceTypeInterrupt&&r->u.Interrupt.Vector)return TRUE;
        }
        full=(const CM_FULL_RESOURCE_DESCRIPTOR *)&full->PartialResourceList.PartialDescriptors[
            full->PartialResourceList.Count];
    }
    return FALSE;
}

NTSTATUS J250WddmBackendCreate(J250_DEVICE *display,const CM_RESOURCE_LIST *resources,
                              J250_WDDM_BACKEND **out)
{
    J250_WDDM_BACKEND *b;
    J250_KMD_PAGING_OPS paging;
    J250_KMD_RENDER_OPS rendering;
    struct j250_vm_config config;
    struct j250_vm_ops vm;
    struct j250_vm_switch_ops mmu;
    PHYSICAL_ADDRESS low,high,boundary,physical;
    NTSTATUS status,cleanup;
    ULONG fbBytes;
    if(out)*out=NULL;
    if(!display||!out||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    if(!InterruptResource(resources)||!display->Dxgk.DxgkCbGetHandleData||
       !display->Dxgk.DxgkCbSynchronizeExecution||!display->Dxgk.DxgkCbNotifyInterrupt||
       !display->Dxgk.DxgkCbQueueDpc||!display->Dxgk.DxgkCbNotifyDpc)return STATUS_DEVICE_CONFIGURATION_ERROR;
    b=ExAllocatePoolWithTag(NonPagedPoolNx,sizeof(*b),BACKEND_TAG);
    if(!b)return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(b,sizeof(*b));b->Display=display;
    KeInitializeMutex(&b->Mutex,0U);KeInitializeEvent(&b->Event,SynchronizationEvent,FALSE);
    InitializeListHead(&b->Pins);
    b->Lease.Backend=b;
    status=J250GpuLease(display,&b->Lease);
    if(!NT_SUCCESS(status)){ExFreePoolWithTag(b,BACKEND_TAG);return status;}
    low.QuadPart=PAGE_SIZE;high.QuadPart=0xffffffffULL;boundary.QuadPart=0;
    J250BootValue(L"BackendStep",1);
    b->Tables=MmAllocateContiguousMemorySpecifyCache(J250_VM_TABLE_BYTES,low,high,boundary,MmNonCached);
    b->Owners=ExAllocatePoolWithTag(NonPagedPoolNx,J250_VM_PAGES*sizeof(*b->Owners),BACKEND_TAG);
    b->Bindings=ExAllocatePoolWithTag(NonPagedPoolNx,
        J250_RENDER_MAX_JOB_REFS*sizeof(*b->Bindings),BACKEND_TAG);
    if(!b->Tables||!b->Owners||!b->Bindings){status=STATUS_INSUFFICIENT_RESOURCES;goto fail;}
    J250BootValue(L"BackendStep",2);
    physical=MmGetPhysicalAddress(b->Tables);
    if(physical.QuadPart<=0||(ULONGLONG)physical.QuadPart+J250_VM_TABLE_BYTES>0x100000000ULL||
       (physical.LowPart&(PAGE_SIZE-1U))||((ULONG_PTR)b->Tables&(PAGE_SIZE-1U))){
        status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;
    }
    RtlZeroMemory(&config,sizeof(config));RtlZeroMemory(&vm,sizeof(vm));RtlZeroMemory(&mmu,sizeof(mmu));
    config.tables_cpu=b->Tables;config.tables_physical=physical.LowPart;config.tables_bytes=J250_VM_TABLE_BYTES;
    config.owners_cpu=b->Owners;config.owner_entries=J250_VM_PAGES;
    config.fixed[0].virtual_base=config.fixed[0].physical_base=J250_GPU_ARENA_BASE+J250_GPU_TABLE_BYTES;
    config.fixed[0].bytes=J250_GPU_ARENA_BYTES-J250_GPU_TABLE_BYTES;
    config.fixed[0].access=J250_VM_READ|J250_VM_WRITE;
    fbBytes=b->Lease.Smmu->config.framebuffer_bytes;
    if(!fbBytes||fbBytes>MAXULONG-PAGE_SIZE+1U){status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;}
    config.fixed[1].virtual_base=config.fixed[1].physical_base=b->Lease.Smmu->config.framebuffer_physical;
    config.fixed[1].bytes=(fbBytes+PAGE_SIZE-1U)&~(PAGE_SIZE-1U);
    config.fixed[1].access=J250_VM_READ|J250_VM_WRITE;config.fixed_count=2U;
    vm.context=b;vm.quiesced=Quiesced;vm.authorize_page=AuthorizePage;
    vm.authorize_dummy=AuthorizeDummy;vm.publish_root=Publish;
    mmu.context=b;mmu.read32=ReadMmu;mmu.write32=WriteMmu;mmu.barrier=Barrier;
    mmu.clean_tables=CleanTables;mmu.now_us=Now;mmu.delay_us=Delay;mmu.quiesced=Quiesced;mmu.route_valid=Route;
    J250BootValue(L"BackendStep",3);
    if(j250_vm_switch_init(&b->Switch,&mmu,b->Tables,physical.LowPart,J250_VM_TABLE_BYTES,GPU_WAIT_US)!=J250_VM_OK||
       j250_vm_build(&b->Vm,&vm,&config)!=J250_VM_OK){status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;}
    J250BootValue(L"BackendStep",4);
    status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
    if(!NT_SUCCESS(status))goto fail;
    J250BootValue(L"BackendStep",5);
    if(j250_vm_activate(&b->Vm)!=J250_VM_OK){status=STATUS_DEVICE_HARDWARE_ERROR;goto fail;}
    if(b->Lease.Core->config.region_count>=J250_GPU_MAX_REGIONS){status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;}
    {
        struct j250_gpu_region *region=&b->Lease.Core->config.regions[b->Lease.Core->config.region_count++];
        region->gpu_address=J250_VM_BASE;region->bytes=J250_VM_BYTES;region->access=J250_GPU_READ|J250_GPU_WRITE;
    }
    J250BootValue(L"BackendStep",6);
    status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
    if(!NT_SUCCESS(status))goto fail;
    RtlZeroMemory(&paging,sizeof(paging));paging.Context=b;paging.Ready=Ready;paging.Enter=PagingEnter;paging.Leave=PagingLeave;
    J250BootValue(L"BackendStep",7);
    status=J250RenderKmdCreateAdapter(&display->Dxgk,&paging,&b->Adapter);
    if(!NT_SUCCESS(status))goto fail;
    J250BootValue(L"BackendStep",8);
    status=StartWorker(b);
    if(!NT_SUCCESS(status))goto fail;
    InterlockedExchange(&b->Ready,TRUE);
    RtlZeroMemory(&rendering,sizeof(rendering));rendering.Context=b;rendering.Ready=Ready;
    rendering.KickWorker=KickWorker;rendering.StopAndHalt=StopAndHalt;rendering.Restart=Restart;
    J250BootValue(L"BackendStep",9);
    status=J250RenderKmdConfigureRendering(b->Adapter,&rendering);
    if(!NT_SUCCESS(status))goto fail;
    J250BootValue(L"BackendStep",10);
    b->Configured=TRUE;*out=b;return STATUS_SUCCESS;
fail:
    cleanup=J250WddmBackendDestroy(b);
    if(!NT_SUCCESS(cleanup)){*out=b;return cleanup;}
    return status;
}

J250_RENDER_KMD_ADAPTER *J250WddmBackendAdapter(J250_WDDM_BACKEND *b)
{
    return b?b->Adapter:NULL;
}

NTSTATUS J250WddmBackendDestroy(J250_WDDM_BACKEND *b)
{
    NTSTATUS status;
    if(!b||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    status=b->Configured&&b->Adapter?J250RenderResetFromTimeout(b->Adapter):StopAndHalt(b);
    if(!NT_SUCCESS(status))return status;
    if(b->Adapter){
        J250RenderKmdCollect(b->Adapter);
        status=J250RenderKmdDestroyAdapter(b->Adapter);
        if(!NT_SUCCESS(status))return status; /* every live handle/pin/table is retained */
        b->Adapter=NULL;
    }
    BackendLock(b);
    if(b->Lease.Smmu){
        /* This must publish the ORIGINAL independently retained empty root,
         * not the empty page within the table allocation about to be freed. */
        if(!Quiesced(b)||j250_smmu_detach(b->Lease.Smmu,GPU_WAIT_US)!=J250_SMMU_OK){
            BackendUnlock(b);return STATUS_DEVICE_HARDWARE_ERROR;
        }
        b->RootPublished=FALSE;
    }
    /* Do not release any backing until the exclusive lease's final ownership
     * check succeeds. Failed teardown remains safely retryable. */
    if(b->Lease.Core){
        status=J250GpuReleaseLease(b->Display,&b->Lease);
        if(!NT_SUCCESS(status)){BackendUnlock(b);return status;}
    }
    while(!IsListEmpty(&b->Pins)){
        J250_PAGE_PIN *p=CONTAINING_RECORD(RemoveHeadList(&b->Pins),J250_PAGE_PIN,Link);
        FreePin(p);
    }
    b->DummyCount=0U;
    if(b->Tables){MmFreeContiguousMemorySpecifyCache(b->Tables,J250_VM_TABLE_BYTES,MmNonCached);b->Tables=NULL;}
    if(b->Owners){ExFreePoolWithTag(b->Owners,BACKEND_TAG);b->Owners=NULL;}
    if(b->Bindings){ExFreePoolWithTag(b->Bindings,BACKEND_TAG);b->Bindings=NULL;}
    BackendUnlock(b);ExFreePoolWithTag(b,BACKEND_TAG);return STATUS_SUCCESS;
}
