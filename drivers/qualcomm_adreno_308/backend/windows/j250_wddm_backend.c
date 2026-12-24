/* SPDX-License-Identifier: MIT
 * Windows RT execution and pinned VidMm backing for typed JRB2 commands.
 * One global aperture is used ONLY with checked fixed operations. No app PM4,
 * physical address, or native shader is accepted. Arbitrary shaders need a
 * further isolation and validation design before this policy can be expanded.
 */
#include <ntifs.h> /* genuine WDK declaration of ZwWaitForSingleObject */
#include "j250_wddm_backend.h"
#include "j250_gpu_lease.h"
#include "j250_gpu_windows.h"
#ifdef J250_WP81_TIMING
#include "j250_gpu_diagnostics.h"
#endif
#include "j250_safe_access.h"
#include "j250_vm_switch.h"
#include "j250_a3xx_raster.h"
#define BACKEND_TAG 'bF2J'
#define GPU_WAIT_US 100000U
#define MAX_DUMMY_PINS 128U

typedef struct J250_PAGE_PIN {
    LIST_ENTRY Link;
    ULONG Token,Count,Dummy;
    PMDL Mdl;
    PVOID Cpu,TemporaryMap;
    ULONGLONG ValidatedGen;
    ULONG ValidatedGpu;
    BOOLEAN OwnLocked;
    BOOLEAN ShaderFlushed;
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
    ULONGLONG VmGeneration;
    BOOLEAN Unmapping,InPaging,RootPublished,Configured,TimerResolution;
    J250_KMD_ALLOCATION_SNAPSHOT *Bindings;
    ULONG BindingCount;
#ifdef J250_WP81_RENDER
    ULONG RasterContext;
#ifdef J250_TEST_DIRECT_PIPE
    ULONG SavedClock;
    BOOLEAN ClockSaved;
#endif
#ifdef J250_WP81_TIMING
    ULONG ValidationTicks,CacheTicks,CommandTicks,FlipTicks;
    ULONG QueueWaitTicks,SwitchTicks;
    ULONG TransferTicks,RestartTicks,DrawTicks;
    struct jp_state profile;
#ifdef J250_RT_SAMPLE
    ULONG mismatches,mirrors;
#endif
    BOOLEAN presented;
    volatile LONG firstKick;
#endif
#endif
    ULONGLONG GpuBytes,CpuBytes;
    /* Single worker, serialized by Mutex. Keep this 4 KiB descriptor off
     * the ARM kernel stack across nested raster and GMEM calls. */
    struct j250_a3xx_textured_draw WorkerDraw;
    struct j250_a3xx_gmem_draw ExtraTile[J250_EXTRA_DRAWS];
};
#ifdef J250_WP81_TIMING
_Static_assert(0x500+sizeof(struct jp_page)<=0xfe8 && 0xfe8+24<=J250_DISPLAY_HANDOFF_BYTES,"profile exceeds handoff");
/* JFPB: keep cumulative clear/copy/draw counts for six recent large
 * offscreen destinations across flips. Count commands, not completions. */
static void TraceWriter(struct jp_state *p,const J250_KMD_ALLOCATION_SNAPSHOT *dst,ULONG shift)
{
    ULONG w=dst->Description.width,h=dst->Description.height;
    if(w<256||h<256||(w==540&&h==960))return;
    struct jp_input *v=p->inputs+6;
    unsigned i=0;
    while(i<6&&v[i].token!=dst->CoreHandle)i++;
    if(i==6){
        i=p->next_writer++%6;
        v[i]=(struct jp_input){(w<<16)|h,dst->CoreHandle,0};
    }
    ULONG mask=1023u<<shift;
    v[i].coverage=(v[i].coverage&~mask)|((v[i].coverage+(1u<<shift))&mask);
}
static void jp_charge(struct jp_state *p,uint32_t now)
{
    if(p->depth){
        uint32_t i=p->stack[p->depth-1].id;
        p->stats[i].self+=now-p->last;
        p->frame.self[i]+=now-p->last;
    }
    p->last=now;
}
void jp_start(struct jp_state *p,uint32_t id)
{
    if(!p)return;
    uint32_t now=KeQueryPerformanceCounter(NULL).LowPart;
    if(p->depth<12){
        jp_charge(p,now);
        if(id==JP_FENCE && p->depth){
            switch(p->stack[p->depth-1].id){
            case JP_FLIP:id=JP_WAIT_FLIP;break;
            case JP_CLEAR:id=JP_WAIT_CLEAR;break;
            case JP_COPY:id=JP_WAIT_COPY;break;
            case JP_BUFFER:id=JP_WAIT_BUFFER;break;
            case JP_DIRECT:id=JP_WAIT_DIRECT;break;
            case JP_UPLOAD:id=JP_WAIT_INIT;break;
            }
        }
        p->stack[p->depth].id=id;p->stack[p->depth].start=now;
    }
    ++p->depth;
}
void jp_stop(struct jp_state *p)
{
    if(!p||!p->depth)return;
    if(p->depth>12){--p->depth;return;}
    uint32_t now=KeQueryPerformanceCounter(NULL).LowPart;
    jp_charge(p,now);
    uint32_t n=--p->depth,dt=now-p->stack[n].start;
    struct jp_stat *s=&p->stats[p->stack[n].id];
    ++s->calls;s->total+=dt;if(dt>s->peak)s->peak=dt;
}
static void jp_publish(J250_WDDM_BACKEND *b)
{
    if(!b->Display->Handoff)return;
    volatile struct jp_page *out=(volatile struct jp_page *)((volatile UCHAR *)b->Display->Handoff+0x500);
    struct jp_state *p=&b->profile;
    LARGE_INTEGER hz;
    p->frame.end=KeQueryPerformanceCounter(&hz).LowPart;
    ++p->frame.id;
    p->frame.draws=b->Display->NativeDrawSuccess;
    out->seq=p->frame.id*2-1;
    J250MemoryBarrier();
    out->magic=0x4350464a;out->hz=hz.LowPart;out->frames=p->frame.id;
    for(unsigned i=0;i<JP_COUNT;i++)out->stats[i]=p->stats[i];
    out->ring[p->frame.id%5u]=p->frame;
    out->detail=p->detail;
    out->scan[p->frame.id%6u]=p->scan;
    for(unsigned i=0;i<12;i++)out->inputs[i]=p->inputs[i];
    out->input_count=p->input_count;
    out->lines=p->lines;
    p->input_count=0;
    out->triples=p->triples;
    for(unsigned i=0;i<4;i++)out->tile_cycles[i]=p->tile_cycles[i];
    for(unsigned i=0;i<6;i++)out->eligibility[i]=p->eligibility[i];
    J250MemoryBarrier();
    out->seq=p->frame.id*2;
#ifdef J250_RT_SAMPLE
    /* Sample the passive worker after completion, outside scheduler locks.
     * Bounded experiment: no writes after the first 1024 presentations. */
    if(p->scan.id==p->frame.id&&(p->scan.different[0]|p->scan.different[1]))++b->mismatches;
    if(!(p->frame.id%64)&&p->frame.id<=1024&&KeGetCurrentIrql()==PASSIVE_LEVEL){
        UNICODE_STRING path,name;
        RtlInitUnicodeString(&path,L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\qcom_adreno308");
        RtlInitUnicodeString(&name,L"FrameSample");
        OBJECT_ATTRIBUTES attr;
        HANDLE key;
        InitializeObjectAttributes(&attr,&path,OBJ_KERNEL_HANDLE|OBJ_CASE_INSENSITIVE,NULL,NULL);
        if(NT_SUCCESS(ZwOpenKey(&key,KEY_SET_VALUE,&attr))){
            ULONG sample[]={p->frame.id,hz.LowPart,b->mirrors,b->mismatches,p->frame.draws,
                p->stats[JP_DECODE].total,p->stats[JP_PACE].total,p->stats[JP_COPY].total,
                p->stats[JP_FLIP].total,p->stats[JP_QUEUE].total,p->stats[JP_DRAW].total,
                p->stats[JP_UPLOAD].total,p->stats[JP_WAIT_DIRECT].total,p->stats[JP_TILE_TS].total,
                p->stats[JP_CPU_BLIT].total,p->stats[JP_COMPLETE].total,p->stats[JP_WAIT_COPY].total};
            (void)ZwSetValueKey(key,&name,0,REG_BINARY,sample,sizeof(sample));
            ZwClose(key);
        }
    }
#endif
    RtlZeroMemory(p->frame.self,sizeof(p->frame.self));
    b->presented=FALSE;
}
#endif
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
    ++b->VmGeneration;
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
    if(drop&&drop->Token==b->PrimaryToken){
        b->PrimaryToken=0;
#ifdef J250_WP81_RENDER
        InterlockedExchange((volatile LONG *)&b->Display->VsyncPrimaryAddress,0);
#endif
    }
    if(drop){RemoveEntryList(&drop->Link);FreePin(drop);}
    if(dropDummy){RemoveEntryList(&dropDummy->Link);--b->DummyCount;FreePin(dropDummy);}
    b->Update=NULL;b->NewDummy=NULL;b->AuthorizationIndex=0U;b->InPaging=FALSE;
    BackendUnlock(b);return status;
}

/* Blit model. The aperture is GPU virtual memory, never a physical DSI
 * scanout address. Hold the same mutex as paging through the last pixel.
 * Tokens include a generation and unmap invalidates the selection. */
#if defined(J250_WD_TRACE) && defined(J250_PIXEL_TRACE)
#include "j250_gpu_diagnostics.h"
static void TracePixels(J250_WDDM_BACKEND *b,J250_PAGE_PIN *pin,ULONG bytes,ULONG slot)
{
    if(!pin||!pin->Cpu||!b->Display->Handoff||bytes/PAGE_SIZE>pin->Count)return;
    volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
        ((volatile UCHAR *)b->Display->Handoff+J250_GPU_DIAG_OFFSET);
    ULONG rgb=0;
    /* Sample sparsely and stop once nonblack is established. */
    for(ULONG i=0;i<bytes/4&&i<pin->Count*1024u&&!(rgb&0xffffffu);i+=509)
        rgb|=((const ULONG *)pin->Cpu)[i];
    if(slot==22){
        r->Reserved[23]|=(rgb&0xffffffu)?0x80000000u:0x8000u;
    }else r->Reserved[slot]+=1u+((rgb&0xffffffu)?65536u:0u);
}
#endif
#ifdef J250_WP81_RENDER
static NTSTATUS LeaveRaster(J250_WDDM_BACKEND *b);
/* The inherited panel scans the same BGRX surface we write. Start the
 * top-down transfer behind the beam, leaving time to write the first rows
 * before scan wraps. The validated 710 x 976 timing is ~17 us per line.
 * Only the passive flip worker may wait; never block a power/ISR callback. */
static void PaceFlip(J250_WDDM_BACKEND *b)
{
    J250_DEVICE *d=b->Display;
    const volatile ULONG *regs=d->Timing;
    if(!regs||KeGetCurrentIrql()!=PASSIVE_LEVEL||!(regs[0]&1u))return;
    JP_SCOPE(pace,&b->profile,JP_PACE);
    ULONG start=KeQueryInterruptTime(),line=regs[0xb0/4];
#ifdef J250_WP81_TIMING
    ULONG initial=line;
#endif
    /* A delayed worker may miss the window even after waking on time.
     * Re-sample before release and allow one more scan only on a miss.
     * Bound the wait if timing stops advancing during a power transition. */
    /* With the backend's 1 ms timer request this lands inside the window
     * even with a full tick of sleep overshoot. */
    const ULONG first=720u,end=816u;
    for(unsigned tries=0;tries<16&&line<976u;tries++){
        if(line>=first&&line<end){
            line=regs[0xb0/4];
            if(line>=first&&line<end)break;
            if(line>=976u)break;
        }
        /* Aim eight lines inside the safe window. Starting the copy near
         * its leading edge leaves more time for the following frame. */
        ULONG lines=(line<first?first:first+976u)+8u-line;
        ULONG us=lines*17u;
        ULONG elapsed=(ULONG)KeQueryInterruptTime()-start;
        if(elapsed>=350000u)break;
        if(us>10000u)us=10000u;
        if(elapsed+us*10u>350000u)break;
        Delay(b,us);
        if(!(regs[0]&1u)||b->Stopping)break;
        line=regs[0xb0/4];
    }
#ifdef J250_WP81_TIMING
    if(d->Handoff){
        volatile ULONG *p=(volatile ULONG *)((volatile UCHAR *)d->Handoff+0x1f4);
        p[0]=(initial<<16)|(line&65535u);
        p[1]++;
        if(line<first||line>=end)p[2]++;
    }
#endif
}
#endif
#include "j250_scan_scale.h"
#ifdef J250_RT_MIRROR
/* A native portrait-shaped primary on a landscape path has already been
 * rotated by DWM. Keep half turns on CopyPrimary's rotation path. */
static BOOLEAN PanelOrder(ULONG rotation)
{
    return rotation==D3DKMDT_VPPR_IDENTITY||rotation==D3DKMDT_VPPR_ROTATE90||
           rotation==D3DKMDT_VPPR_ROTATE270;
}

#endif
static NTSTATUS CopyPrimary(J250_WDDM_BACKEND *b,ULONG token,ULONG w,ULONG h,ULONG pitch,ULONG flipGpu,BOOLEAN mirrored)
{
    J250_DEVICE *d=b->Display;
    J250_PAGE_PIN *pin=FindPin(b,token,0);
    J250_RECT rect={0,0,(LONG)w,(LONG)h};
    ULONG rotation=J250_ROTATE_0;
    ULONG gain=256;
#ifdef J250_WP81_RENDER
    /* Leave a readable floor at Windows 0%; display-off is separate. */
    gain=32u+(224u*(ULONG)d->Brightness+50u)/100u;
#endif
    if(!pin||!pin->Cpu||!pin->Mdl||!w||!h||pitch<w*4U||
       (ULONGLONG)pitch*h>(ULONGLONG)pin->Count*PAGE_SIZE)
        return STATUS_INVALID_PARAMETER;
    if(!d->Owned||!d->Started||d->SystemDisplay||!d->Framebuffer||
       b->Lease.Core->submitted||b->Lease.Core->inflight||
       b->Lease.Core->state!=J250_GPU_READY)return STATUS_DEVICE_NOT_READY;
    if(!d->Visible||!d->ModeActive||d->PathPoweredOff||
       d->AdapterPower!=PowerDeviceD0||d->MonitorPower!=PowerDeviceD0)return STATUS_SUCCESS;
    if(!j250_primary_size(w,h))return STATUS_NOT_SUPPORTED;
    if(w>h){
        if(d->Rotation==D3DKMDT_VPPR_ROTATE270)rotation=J250_ROTATE_90;
        else if(d->Rotation==D3DKMDT_VPPR_ROTATE90)rotation=J250_ROTATE_270;
        else return STATUS_NOT_SUPPORTED;
    }
    else if(d->Rotation==D3DKMDT_VPPR_ROTATE180)rotation=J250_ROTATE_180;
    if(w>J250_HEIGHT||h>J250_HEIGHT||
       (gain<256&&d->BytesPerPixel==4&&(!flipGpu||rotation||!d->DirectWrites||d->Snapshot.Pitch!=w*4U))){
        if(d->BytesPerPixel!=4||!j250_scan_gain((volatile uint32_t *)d->Framebuffer,
           d->Snapshot.Pitch,d->FramebufferBytes,pin->Cpu,pitch,(SIZE_T)pin->Count*PAGE_SIZE,w,h,rotation,gain))
            return STATUS_INVALID_PARAMETER;
    }else if(!rotation&&d->DirectWrites&&d->BytesPerPixel==4&&d->Snapshot.Pitch==w*4U&&
       d->FramebufferBytes>=h*d->Snapshot.Pitch){
#ifdef J250_WP81_RENDER
        /* Only the passive worker supplies a validated, pinned GPU source. */
        if(flipGpu && !(h&7u) && !(pitch&3u) && pitch<=65535u){
            struct j250_gpu_copy op={0};
            NTSTATUS status=LeaveRaster(b);
            if(!NT_SUCCESS(status))return status;
            op.source_gpu=flipGpu;op.source_pitch=pitch;
            op.destination_gpu=d->Snapshot.FramebufferAddress;
            op.destination_pitch=d->Snapshot.Pitch;
            op.width=w;op.height=h;op.destination_bpp=4;
            /* The scheduler already receives panel vblank interrupts. Avoid
             * holding the worker and paging mutex for a second scan wait on
             * the portrait GPU path. Still retire the copy before completion. */
#ifndef J250_RT_LOW_LATENCY
            PaceFlip(b);
#endif
#ifdef J250_WP81_TIMING
            if(!mirrored&&d->Timing)b->profile.lines=d->Timing[0xb0/4]<<16;
#endif
            if(!mirrored){
#ifdef J250_RT_MIRROR
                PaceFlip(b);
#endif
                JP_RUN(b->Lease.Core->profile,JP_FLIP,status=GpuStatus(gain<256?
                    j250_gpu_dim(b->Lease.Core,&op,gain,GPU_WAIT_US):
                    j250_gpu_transfer_raw32(b->Lease.Core,&op,0,0,GPU_WAIT_US)));
            }
            if(!NT_SUCCESS(status))return status;
#ifdef J250_WP81_TIMING
            /* Sample only completed, pinned portrait flips. Ignore the panel's
             * unused alpha byte. Publish with the matching worker frame. */
            if(b->Lease.Core->profile){
                JP_SCOPE(compare,&b->profile,JP_TRACE);
                if(d->Timing)b->profile.lines|=d->Timing[0xb0/4]&65535u;
                struct jp_scan s={0};
                s.id=b->profile.frame.id+1;
                s.token=token;
                J250MemoryBarrier();
                for(ULONG i=0;i<64;i++){
                    ULONG x=((i%8)*2+1)*w/16,y=((i/8)*2+1)*h/16;
                    ULONG a=((const volatile ULONG *)((const UCHAR *)pin->Cpu+y*pitch))[x]&0xffffffu;
                    ULONG z=((const volatile ULONG *)(d->Framebuffer+y*d->Snapshot.Pitch))[x]&0xffffffu;
                    s.source=s.source*16777619u^a;
                    s.scanout=s.scanout*16777619u^z;
                    if(a)s.nonblack[i/32]|=1u<<(i%32);
                    if(a!=z)s.different[i/32]|=1u<<(i%32);
                }
                b->profile.scan=s;
            }
#endif
        }else
#else
        UNREFERENCED_PARAMETER(flipGpu);
        UNREFERENCED_PARAMETER(mirrored);
#endif
        /* X byte is ignored by the panel. Skip alignment padding in the primary. */
        {
        JP_SCOPE(blit,b->Lease.Core->profile,JP_CPU_BLIT);
        for(ULONG y=0;y<h;y++)
            RtlCopyMemory((UCHAR*)d->Framebuffer+y*d->Snapshot.Pitch,
                          (const UCHAR*)pin->Cpu+y*pitch,d->Snapshot.Pitch);
        }
    }else if(!j250_blit_rect(d->Framebuffer,d->FramebufferBytes,d->Snapshot.Pitch,
        J250_WIDTH,J250_HEIGHT,d->BytesPerPixel,pin->Cpu,(SIZE_T)pin->Count*PAGE_SIZE,
        pitch,w,h,&rect,rotation))return STATUS_INVALID_PARAMETER;
    J250MemoryBarrier();
#ifdef J250_WD_TRACE
#ifdef J250_PIXEL_TRACE
    JP_RUN(b->Lease.Core->profile,JP_TRACE,TracePixels(b,pin,pitch*h,24));
#endif
#endif
#ifdef J250_WP81_TIMING
    if(b->Lease.Core->profile)b->presented=TRUE;
#endif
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
        status=CopyPrimary(b,b->PrimaryToken,b->PrimaryWidth,b->PrimaryHeight,b->PrimaryPitch,0,FALSE);
    BackendUnlock(b);
    return status;
}
typedef struct { J250_WDDM_BACKEND *Backend; ULONG Address; } J250_BIND_CONTEXT;
#ifdef J250_WD_TRACE
#include "j250_gpu_diagnostics.h"
void J250TraceRender(PVOID context,ULONG phase)
{
    J250_DEVICE *d=((J250_WDDM_BACKEND *)context)->Display;
    if(d->Handoff){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        if(phase>=1u<<26)InterlockedOr((volatile LONG *)&r->Reserved[14],phase);
        else r->Reserved[15]=0xf0000000u|phase;
    }
}
#endif
#ifdef J250_WP81_RENDER
static ULONG PathRotation(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    return b->Display->Rotation;
}
#endif
static NTSTATUS BindPrimary(PVOID context,ULONG token,ULONG w,ULONG h,ULONG pitch)
{
    J250_BIND_CONTEXT *binding=context;
    J250_WDDM_BACKEND *b=binding->Backend;
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    BackendLock(b);
    if(Ready(b)){
        status=token?CopyPrimary(b,token,w,h,pitch,0,FALSE):STATUS_SUCCESS;
        if(NT_SUCCESS(status)){
            b->PrimaryToken=token;b->PrimaryWidth=w;b->PrimaryHeight=h;b->PrimaryPitch=pitch;
#ifdef J250_WP81_RENDER
            InterlockedExchange((volatile LONG *)&b->Display->VsyncPrimaryAddress,binding->Address);
#endif
        }
    }
    BackendUnlock(b);
    return status;
}
NTSTATUS APIENTRY J250WddmSetSource(CONST HANDLE handle,CONST DXGKARG_SETVIDPNSOURCEADDRESS *args)
{
    J250_DEVICE *d=handle;
    if(!d||!d->RenderOnline||!d->RenderBackend)return STATUS_DEVICE_NOT_READY;
    if(!args)return STATUS_INVALID_PARAMETER;
    J250_BIND_CONTEXT binding={d->RenderBackend,args->PrimaryAddress.LowPart};
    NTSTATUS result=J250RenderSelectPrimary(d->RenderBackend->Adapter,args,BindPrimary,&binding);
#ifdef J250_WD_TRACE
    if(d->Handoff){
        volatile J250_GPU_DIAGNOSTICS *diag=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        ULONG flags=args->Flags.Value&255u;
        ULONG bits=flags|(NT_SUCCESS(result)?flags<<8:flags<<16);
        if(KeGetCurrentIrql()!=PASSIVE_LEVEL)bits|=1u<<24;
        if(args->hAllocation&&args->PrimaryAddress.LowPart!=J250_VM_BASE)bits|=1u<<25;
        InterlockedOr((volatile LONG *)&diag->Reserved[14],bits);
    }
#endif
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
#ifdef J250_WP81_TIMING
    if(b)InterlockedCompareExchange(&b->firstKick,(LONG)KeQueryPerformanceCounter(NULL).LowPart,0);
#endif
    if(b)(void)KeSetEvent(&b->Event,IO_VIDEO_INCREMENT,FALSE);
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
    if(work->ExtraCount>J250_EXTRA_DRAWS)return STATUS_INVALID_PARAMETER;
    for(unsigned pass=0;pass<=work->ExtraCount;pass++){
      const struct j250_render_job *job=pass?work->ExtraJob[pass-1]:work->Job;
      if(!job->reference_count||job->reference_count>J250_RENDER_MAX_JOB_REFS)return STATUS_INVALID_PARAMETER;
      for(i=0;i<job->reference_count;++i){
        status=J250RenderKmdGetAllocationSnapshot(b->Adapter,pass?work->ExtraToken[pass-1]:work->PacketToken,
            job->references[i],&b->Bindings[b->BindingCount]);
        if(!NT_SUCCESS(status))return status;
        if(pass&&Binding(b,job->references[i]))continue;
        ++b->BindingCount;
      }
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
        if((p->ValidatedGen!=b->VmGeneration||p->ValidatedGpu!=s->GpuAddress)&&
           j250_vm_check_rw(&b->Vm,s->GpuAddress,s->PhysicalPages,p->Count)!=J250_VM_OK)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        for(j=0;j<p->Count;++j){
            if(s->PhysicalPages[j]!=(ULONG)MmGetMdlPfnArray(p->Mdl)[j]*PAGE_SIZE)
                return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
        p->ValidatedGen=b->VmGeneration;
        p->ValidatedGpu=s->GpuAddress;
    }
    return STATUS_SUCCESS;
}

static BOOLEAN ByteRange(const J250_KMD_ALLOCATION_SNAPSHOT *s,ULONG offset,ULONG bytes)
{
    return s&&bytes&&offset<=s->ByteLength&&bytes<=s->ByteLength-offset;
}

static NTSTATUS CpuRows(J250_WDDM_BACKEND *b,J250_KMD_ALLOCATION_SNAPSHOT *source,ULONG sourceOffset,
    J250_KMD_ALLOCATION_SNAPSHOT *destination,ULONG destinationOffset,ULONG bytes,
    ULONG fill,ULONG value,ULONG pixelBytes,ULONG rows,ULONG srcPitch,ULONG dstPitch)
{
    J250_PAGE_PIN *src=source?FindPin(b,source->CoreHandle,0U):NULL;
    J250_PAGE_PIN *dst=FindPin(b,destination->CoreHandle,0U);
    NTSTATUS status;
    ULONG i;
    if(!dst||(!fill&&!src)||!ByteRange(destination,destinationOffset,bytes)||
       (!fill&&!ByteRange(source,sourceOffset,bytes))||!pixelBytes||pixelBytes>4U||
       (fill&&bytes%pixelBytes)||!rows||
       (ULONGLONG)(rows-1)*dstPitch>destination->ByteLength-destinationOffset-bytes||
       (!fill&&(ULONGLONG)(rows-1)*srcPitch>source->ByteLength-sourceOffset-bytes))
        return STATUS_INVALID_PARAMETER;
    status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
    if(!NT_SUCCESS(status))return status;
    if(src)KeFlushIoBuffers(src->Mdl,TRUE,TRUE);
    KeFlushIoBuffers(dst->Mdl,TRUE,TRUE);
    J250MemoryBarrier();
    for(ULONG row=0;row<rows;row++){
      ULONG done=0;
      while(done<bytes){
        ULONG length=bytes-done;
        UCHAR *target=(UCHAR *)dst->Cpu+destinationOffset+row*dstPitch+done;
        if(b->Stopping)return STATUS_CANCELLED; /* halt remains held */
        if(length>65532U)length=65532U;
        if(fill){
            for(i=0;i<length;++i)target[i]=(UCHAR)(value>>(8U*((done+i)%pixelBytes)));
        }else RtlMoveMemory(target,(UCHAR *)src->Cpu+sourceOffset+row*srcPitch+done,length);
        done+=length;b->CpuBytes+=length;
      }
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
        return CpuRows(b,src,srcOffset,dst,dstOffset,bytes,fill,value,bpp,1,0,0);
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
        return CpuRows(b,src,srcOffset+done,dst,dstOffset+done,bytes-done,fill,value,bpp,1,0,0);
    return STATUS_SUCCESS;
}

static ULONG PixelBytes(ULONG format)
{
    switch(format){
    case J250_RENDER_FORMAT_R8:
    case J250_RENDER_FORMAT_A8: return 1U;
    case J250_RENDER_FORMAT_R16:
    case J250_RENDER_FORMAT_B5G6R5:
    case J250_RENDER_FORMAT_B5G5R5A1:
    case J250_RENDER_FORMAT_D16: return 2U;
    case J250_RENDER_FORMAT_BGRA8:
    case J250_RENDER_FORMAT_BGRX8:
    case J250_RENDER_FORMAT_RGBA8:
    case J250_RENDER_FORMAT_RGBX8:
    case J250_RENDER_FORMAT_D24S8:
    case J250_RENDER_FORMAT_R32:
    case J250_RENDER_FORMAT_BGRA8_SRGB:
    case J250_RENDER_FORMAT_RGBA8_SRGB:
    case J250_RENDER_FORMAT_R16G16F: return 4U;
    case J250_RENDER_FORMAT_R16G16B16A16F: return 8U;
    case J250_RENDER_FORMAT_BC1: return 8U;
    case J250_RENDER_FORMAT_BC2:
    case J250_RENDER_FORMAT_BC3: return 16U;
    default: return 0U;
    }
}

static NTSTATUS ExecuteCommand(J250_WDDM_BACKEND *b,const struct j250_render_command *command,BOOLEAN *mirror)
{
    (void)mirror;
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
#ifdef J250_WP81_TIMING
    TraceWriter(&b->profile,dst,fill?0u:10u);
#endif
    /* Narrow clears already require CPU access. Quiesce once per rectangle. */
    if(fill&&bpp<4U)
        return CpuRows(b,NULL,0,dst,ds->offset+dy*ds->row_pitch+dx*bpp,
                       width*bpp,fill,value,bpp,height,0,ds->row_pitch);
    /* Issue rectangular raw32 operations for distinct surfaces. Limit
     * work per submission for cancellation and the existing timeout. */
    row=0;
    if(bpp==4U&&width<=2047U&&ds->row_pitch<=65535U&&!(ds->row_pitch&3U)&&
       (fill||(src!=dst&&ss->row_pitch<=65535U&&!(ss->row_pitch&3U)))){
        while(row<height){
            struct j250_gpu_copy op;
            /* build_job chooses an exact divisor of the row count for
             * local_y. Small damage strips need neither a GPU reset for
             * CPU access nor a second dispatch overlapping the last rows. */
            ULONG lines=height-row;
            ULONG to=ds->offset+(dy+row)*ds->row_pitch+dx*4U;
            ULONG from=fill?0U:ss->offset+(sy+row)*ss->row_pitch+sx*4U;
            /* Bound each dispatch to a native screen's worth of pixels. */
            ULONG maxLines=((J250_WIDTH*J250_HEIGHT)/width)&~7U;
            if(maxLines>960U)maxLines=960U;
            if(lines>maxLines)lines=maxLines;
            if(lines>32U)lines&=~7U;
            if(b->Stopping)return STATUS_CANCELLED;
            if(!ByteRange(dst,to,(lines-1U)*ds->row_pitch+width*4U)||
               (!fill&&!ByteRange(src,from,(lines-1U)*ss->row_pitch+width*4U)))
                return STATUS_INVALID_PARAMETER;
            RtlZeroMemory(&op,sizeof(op));
            op.destination_gpu=dst->GpuAddress+to;op.destination_pitch=ds->row_pitch;
            op.source_gpu=fill?0U:src->GpuAddress+from;
            op.source_pitch=fill?ds->row_pitch:ss->row_pitch;
            op.width=width;op.height=lines;op.destination_bpp=4U;
#ifdef J250_RT_MIRROR
            /* Only one validated full live-primary copy, while holding the
             * display backend lock. The fixed panel is never a user operand. */
            J250_DEVICE *d=b->Display;
            if(mirror&&d->Brightness==100&&!fill&&dst->CoreHandle==b->PrimaryToken&&dst->WriteAccess&&
               dst->WriteCombined&&dst->SubresourceCount==1&&!to&&
               width==540&&lines==960&&height==960&&b->PrimaryWidth==width&&b->PrimaryHeight==height&&
               ds->width==width&&ds->height==height&&ds->row_pitch==b->PrimaryPitch&&
               j250_render_color32(dst->Description.format)&&
               !((op.source_gpu|op.source_pitch|op.destination_gpu|op.destination_pitch)&15u)&&
               d->Owned&&d->Started&&!d->SystemDisplay&&d->Framebuffer&&d->Visible&&d->ModeActive&&
               !d->PathPoweredOff&&d->AdapterPower==PowerDeviceD0&&d->MonitorPower==PowerDeviceD0&&
                PanelOrder(d->Rotation)&&d->DirectWrites&&d->BytesPerPixel==4&&
                d->Snapshot.Pitch==2160&&d->FramebufferBytes>=960*2160){
                /* The mirror writes the live framebuffer here, before
                 * CopyPrimary. Pace the actual store, not its completion. */
                PaceFlip(b);
                if(b->Stopping)return STATUS_CANCELLED;
#ifdef J250_WP81_TIMING
                if(d->Timing)b->profile.lines=d->Timing[0xb0/4]<<16;
#endif
                status=GpuStatus(j250_gpu_mirror(b->Lease.Core,&op,d->Snapshot.FramebufferAddress,GPU_WAIT_US));
                if(NT_SUCCESS(status))*mirror=TRUE;
#ifdef J250_RT_SAMPLE
                if(NT_SUCCESS(status))++b->mirrors;
#endif
            }else
#endif
            status=GpuStatus(j250_gpu_transfer_raw32(b->Lease.Core,&op,fill,value,GPU_WAIT_US));
            if(!NT_SUCCESS(status))return status;
            b->GpuBytes+=width*lines*4U;row+=lines;
        }
    }
    /* A partial workgroup with a byte fringe used to halt, invalidate
     * both allocations, clean and reload firmware for every single row. */
    if(row<height&&height-row<8U&&src!=dst&&((width*bpp)&31U)){
        return CpuRows(b,src,fill?0U:ss->offset+(sy+row)*ss->row_pitch+sx*bpp,
            dst,ds->offset+(dy+row)*ds->row_pitch+dx*bpp,width*bpp,fill,value,bpp,
            height-row,fill?0U:ss->row_pitch,ds->row_pitch);
    }
    for(;row<height;++row){
        ULONG sourceOffset=fill?0U:ss->offset+(sy+row)*ss->row_pitch+sx*bpp;
        ULONG destinationOffset=ds->offset+(dy+row)*ds->row_pitch+dx*bpp;
        status=Transfer(b,src,sourceOffset,dst,destinationOffset,width*bpp,fill,value,bpp);
        if(!NT_SUCCESS(status))return status;
    }
    return STATUS_SUCCESS;
}

#ifdef J250_WP81_RENDER
/* Only consecutive native draws from the same context may reuse 3D state.
 * The worker holds Mutex and every submit has already proved fence + idle. */
static NTSTATUS LeaveRaster(J250_WDDM_BACKEND *b)
{
#ifdef J250_TEST_DIRECT_PIPE
    {
        int drain=j250_gpu_pipeline_end(b->Lease.Core,GPU_WAIT_US);
        if(drain){b->ClockSaved=FALSE;return GpuStatus(drain);}
        if(b->ClockSaved){
            b->Lease.Core->io.write32(b->Lease.Core->io.context,0x40U,b->SavedClock);
            b->ClockSaved=FALSE;
        }
    }
#endif
    if(!b->RasterContext)return STATUS_SUCCESS;
    JP_SCOPE(reset,b->Lease.Core->profile,JP_RESET);
#ifdef J250_WP81_TIMING
    ULONG resetStart=KeQueryPerformanceCounter(NULL).LowPart;
#endif
    NTSTATUS status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
    if(NT_SUCCESS(status))status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
#ifdef J250_WP81_TIMING
    b->RestartTicks+=KeQueryPerformanceCounter(NULL).LowPart-resetStart;
#endif
    if(NT_SUCCESS(status))b->RasterContext=0;
    return status;
}
#endif

static PMDL RowSpan(J250_WDDM_BACKEND *b,J250_KMD_ALLOCATION_SNAPSHOT *s,ULONG lo,ULONG hi)
{
    ULONG pitch=s->Subresource[0].row_pitch;
    if(lo>=hi||!pitch||pitch>65535u||hi>4096u)return NULL;
    ULONG start=(lo*pitch)&~(PAGE_SIZE-1u);
    ULONG end=ROUND_TO_PAGES(hi*pitch);
    if(end>s->ByteLength||end<=start||end-start>=s->ByteLength)return NULL;
    PMDL src=FindPin(b,s->CoreHandle,0)->Mdl;
    PUCHAR addr=(PUCHAR)MmGetMdlVirtualAddress(src)+start;
    PMDL span=IoAllocateMdl(addr,end-start,FALSE,FALSE,NULL);
    if(span)IoBuildPartialMdl(src,span,addr,end-start);
    return span;
}

/* Restrict single-surface blits to complete rows, with full sync for
 * aliases, subresources, unsupported layouts and allocation failures. */
static PMDL TransferSpan(J250_WDDM_BACKEND *b,J250_KMD_ALLOCATION_SNAPSHOT *s,const uint32_t *w)
{
    ULONG y,h;
    if(s->SubresourceCount!=1||s->Subresource[0].offset||PixelBytes(s->Description.format)!=4)return NULL;
    if(w[0]==J250_RENDER_COPY_TEXTURE2D){
        if(w[2]==w[3]||w[4]||w[5])return NULL;
        y=s->CoreHandle==w[2]?w[7]:w[9];h=w[11];
    }else if(w[0]==J250_RENDER_CLEAR_TEXTURE2D&&!w[3]){
        y=w[5];h=w[7];
    }else return NULL;
    if(y>=s->Description.height||h>s->Description.height-y)return NULL;
    return RowSpan(b,s,y,y+h);
}

/* Only narrow clipped draws on one target. Include whole pages for every
 * draw in the worker batch; other resources retain their full DMA sync. */
static PMDL TargetSpan(J250_WDDM_BACKEND *b,const J250_KMD_RENDER_WORK *work)
{
    const uint32_t *state=work->Job->command[0].word;
    ULONG lo=MAXULONG,hi=0;
    if(state[0]!=J250_RENDER_CUSTOM_STATE||!(state[15]&32u)||state[3])return NULL;
    J250_KMD_ALLOCATION_SNAPSHOT *s=Binding(b,state[2]);
    if(!s||!s->WriteAccess||s->Description.height>4096u)return NULL;
    for(unsigned pass=0;pass<=work->ExtraCount;pass++){
        const struct j250_render_job *job=pass?work->ExtraJob[pass-1]:work->Job;
        const uint32_t *other=job->command[0].word;
        if(pass&&(other[0]!=J250_RENDER_CUSTOM_STATE||other[2]!=state[2]||other[3]||
                  !(other[15]&32u)||other[7]==state[2]))return NULL;
        for(ULONG i=1;i<job->command_count;i++){
            const uint32_t *w=job->command[i].word;
            switch(w[0]){
            case J250_RENDER_CUSTOM_DRAW:{
                ULONG top=w[4]>>16,bottom=w[5]>>16;
                if(top>=bottom||bottom>s->Description.height)return NULL;
                if(top<lo)lo=top;
                if(bottom>hi)hi=bottom;
                break;
            }
            case J250_RENDER_CUSTOM_TEXTURE:if(w[3]==state[2])return NULL;break;
            case J250_RENDER_CUSTOM_CONSTANTS:case J250_RENDER_CUSTOM_ATTR:
            case J250_RENDER_CUSTOM_VARYINGS:case J250_RENDER_CUSTOM_BLEND:
            case J250_RENDER_CUSTOM_RASTER:break;
            default:return NULL;
            }
        }
    }
    if(lo>=hi)return NULL;
    return RowSpan(b,s,lo&~31u,(hi+31u)&~31u);
}

#ifdef J250_WP81_TIMING
static void ProfileJob(struct jp_detail *d,const struct j250_render_job *j)
{
    unsigned draws=0,depth=0,hasDepth=0;
    _Static_assert(JBR_COUNT==16,"profile drain histogram");
    for(unsigned i=0;i<j->command_count;i++){
        const uint32_t *w=j->command[i].word;
        switch(w[0]){
        case J250_RENDER_CUSTOM_STATE:depth=!!w[3];break;
        case J250_RENDER_CUSTOM_DRAW:
            ++draws;d->vertices+=w[2];d->depth_draws+=depth;hasDepth|=depth;break;
        case J250_RENDER_CLEAR_TEXTURE2D:++d->clears;break;
        case J250_RENDER_COPY_TEXTURE2D:++d->copies;break;
        }
    }
    if(!draws)return;
    d->commands+=j->command_count;d->refs+=j->reference_count;
    d->depth_jobs+=hasDepth;d->uploads+=j->upload_bytes;
    ++d->batches[draws==1?0:draws==2?1:draws<=4?2:draws<=8?3:4];
    if(j->drain_tag && j->drain_tag<=JBR_COUNT){
        ++d->drains[j->drain_tag-1];
        if(hasDepth)++d->depth_drains[j->drain_tag-1];
    }else ++d->untagged;
}
#endif
static BOOLEAN NeedsCacheSync(const J250_KMD_ALLOCATION_SNAPSHOT *s)
{
#ifdef J250_RT_WC
    /* WC textures have no dirty CPU cache lines. Keep dsb sy at both
     * ownership boundaries, including after the final GPU fence. */
    if(s->WriteCombined&&s->Description.kind==J250_RENDER_TEXTURE2D)return FALSE;
#else
    (void)s;
#endif
    return TRUE;
}
static NTSTATUS ExecuteWork(J250_WDDM_BACKEND *b,const J250_KMD_RENDER_WORK *work,BOOLEAN *split)
{
    PMDL span=NULL;
    BOOLEAN mirrored=FALSE;
    ULONG spanToken=0;
    NTSTATUS status=STATUS_SUCCESS;
    ULONG i;
#ifdef J250_WP81_TIMING
    LARGE_INTEGER frequency;
    ULONG stamp=KeQueryPerformanceCounter(&frequency).LowPart;
#define CHARGE(field) do {ULONG now=KeQueryPerformanceCounter(NULL).LowPart; \
    b->field+=now-stamp;stamp=now;} while(0)
#else
#define CHARGE(field) ((void)0)
#endif
    if(!work->ContextSwitch&&!work->NullRendering){
        JP_RUN(&b->profile,JP_CAPTURE,status=CaptureBindings(b,work));
        if(!NT_SUCCESS(status))return status;
    }
    JP_RUN(&b->profile,JP_MUTEX,BackendLock(b));
    if(work->ExtraCount&&b->PrimaryToken==work->Job->command[0].word[2]){
        /* Preserve the intermediate copy for draws to the live front buffer.
         * No command has executed and both packets are still pinned. */
        *split=TRUE;
        BackendUnlock(b);
        return STATUS_SUCCESS;
    }
#ifdef J250_WP81_TIMING
    b->Lease.Core->profile=&b->profile;
#endif
    if(!Ready(b)||b->Vm.state!=J250_VM_ACTIVE||b->Lease.Core->state!=J250_GPU_READY||
       b->Lease.Core->submitted){status=STATUS_DEVICE_NOT_READY;goto done;}
    if(work->ContextSwitch){
        JP_SCOPE(switching,&b->profile,JP_SWITCH);
#ifdef J250_WP81_RENDER
        b->RasterContext=0;
#endif
        /* Real scheduler barrier: halt every client, publish empty root, then
         * restore the typed global address space and CP state. No prior app
         * descriptor or resource pointer survives this boundary. */
        b->BindingCount=0U;
        ++b->VmGeneration;
        status=GpuStatus(j250_gpu_quiesce(b->Lease.Core,GPU_WAIT_US));
        if(NT_SUCCESS(status)&&j250_vm_block(&b->Vm)!=J250_VM_OK)status=STATUS_DEVICE_HARDWARE_ERROR;
        if(NT_SUCCESS(status)&&j250_vm_activate(&b->Vm)!=J250_VM_OK)status=STATUS_DEVICE_HARDWARE_ERROR;
        if(NT_SUCCESS(status))status=GpuStatus(j250_gpu_restart(b->Lease.Core,GPU_WAIT_US));
        CHARGE(SwitchTicks);
        goto done;
    }
    if(work->NullRendering)goto done; /* explicit OS no-render request, in queue order */
    JP_RUN(&b->profile,JP_VALIDATE,status=ValidateBindings(b));
    if(!NT_SUCCESS(status))goto done;
#if defined(J250_RT_WC) && defined(J250_WP81_TIMING)
    /* WC trial: use input slots 0..5 for this frame's copy rectangles. */
    for(i=0;i<work->Job->command_count;i++){
        const uint32_t *w=work->Job->command[i].word;
        if(w[0]==J250_RENDER_COPY_TEXTURE2D)
            b->profile.inputs[b->profile.input_count++%6u]=(struct jp_input){
                (w[10]<<16)|w[11],w[2],w[3]};
    }
#endif
    CHARGE(ValidationTicks);
#ifdef J250_WP81_RENDER
    if(b->RasterContext && b->RasterContext!=work->ContextId){
        status=LeaveRaster(b);
        if(!NT_SUCCESS(status))goto done;
    }
    if(work->Job->command[0].word[0]==J250_KMD_FLIP){
        const J250_KMD_ALLOCATION_SNAPSHOT *src=&b->Bindings[0];
        ULONG pitch=src->Subresource[0].row_pitch;
        if(NeedsCacheSync(src)){
#ifdef J250_WD_TRACE
        JP_RUN(&b->profile,JP_POSTCACHE,KeFlushIoBuffers(FindPin(b,src->CoreHandle,0)->Mdl,TRUE,TRUE));
#else
        JP_RUN(&b->profile,JP_POSTCACHE,KeFlushIoBuffers(FindPin(b,src->CoreHandle,0)->Mdl,FALSE,TRUE));
#endif
        }
        J250MemoryBarrier();
        CHARGE(CacheTicks);
        status=CopyPrimary(b,src->CoreHandle,src->Description.width,src->Description.height,pitch,src->GpuAddress,FALSE);
        CHARGE(FlipTicks);
        if(NT_SUCCESS(status)){
            b->PrimaryToken=src->CoreHandle;b->PrimaryWidth=src->Description.width;
            b->PrimaryHeight=src->Description.height;b->PrimaryPitch=pitch;
            InterlockedExchange((volatile LONG *)&b->Display->VsyncPrimaryAddress,(LONG)src->GpuAddress);
        }
        goto done;
    }
#endif
    if(NeedsCacheSync(&b->Bindings[0]))
        JP_RUN(&b->profile,JP_SPAN,span=TargetSpan(b,work));
    if(span)spanToken=work->Job->command[0].word[2];
#ifdef J250_WP81_TIMING
    jp_start(&b->profile,JP_FLUSHLOOP);
#endif
    for(i=0;i<b->BindingCount;++i){
        J250_PAGE_PIN *pin=FindPin(b,b->Bindings[i].CoreHandle,0U);
        /* Copy destinations and writable bindings cannot promise immutability. */
        BOOLEAN isShader=!b->Bindings[i].WriteAccess&&
            b->Bindings[i].Description.bind_flags==J250_RENDER_BIND_SHADER_BINARY;
        if(!isShader)pin->ShaderFlushed=FALSE;
        if(!NeedsCacheSync(&b->Bindings[i]))continue;
        if(isShader&&pin->ShaderFlushed)continue;
        PMDL part=NULL;
        if(work->Job->command_count==1&&!work->ExtraCount){
            part=TransferSpan(b,&b->Bindings[i],work->Job->command[0].word);
            if(part&&b->Bindings[i].WriteAccess){
                span=part;spanToken=b->Bindings[i].CoreHandle;
            }
        }
        PMDL flush=part?part:span&&b->Bindings[i].CoreHandle==spanToken?span:pin->Mdl;
#ifdef J250_WP81_TIMING
        ULONG flags=b->Bindings[i].Description.bind_flags;
        unsigned kind=b->Bindings[i].WriteAccess?((flags&J250_RENDER_BIND_DEPTH_STENCIL)?1:0):
            (flags&J250_RENDER_BIND_VERTEX_BUFFER)?2:(flags&J250_RENDER_BIND_INDEX_BUFFER)?3:
            (flags&J250_RENDER_BIND_CONSTANT_BUFFER)?4:(flags&J250_RENDER_BIND_SHADER_BINARY)?5:6;
        ++b->profile.detail.cache_calls[kind];
        b->profile.detail.cache_kib[kind]+=MmGetMdlByteCount(flush)>>10;
#endif
        JP_RUN(&b->profile,b->Bindings[i].WriteAccess?JP_WRITE_FLUSH:JP_READ_FLUSH,
            KeFlushIoBuffers(flush,FALSE,TRUE));
        if(part&&part!=span)IoFreeMdl(part);
        if(isShader)pin->ShaderFlushed=TRUE;
    }
#ifdef J250_WP81_TIMING
    jp_stop(&b->profile);
#endif
    J250MemoryBarrier();
    CHARGE(CacheTicks);
#ifdef J250_TEST_DIRECT_PIPE
    j250_gpu_pipeline_begin(b->Lease.Core);
#endif
    {
        const uint32_t *custom_state=NULL;
        const uint32_t *custom_consts=NULL;
        const uint32_t *custom_blend=NULL;
        const uint32_t *custom_raster=NULL;
        const uint32_t *custom_varyings[4]={0};
        const uint32_t *custom_textures[J250_A3XX_MAX_TEXTURES]={0};
        const uint32_t *custom_attrs[J250_A3XX_MAX_VTX_ATTRS]={0};
        uint32_t custom_attr_count=0u, custom_var_cmds=0u, custom_tex_count=0u;
#ifdef J250_WP81_RENDER
        unsigned firstTextured=0;
#endif
        ULONG pass=0,extras=work->ExtraCount;
        const struct j250_render_job *job=work->Job;
        /* Share a tile only across complete independent scenes. A repeated
         * draw under one state, feedback or live scanout stays sequential. */
        const uint32_t target=job->command[0].word[2];
        if(!extras&&target!=b->PrimaryToken&&job->command[0].word[0]==J250_RENDER_CUSTOM_STATE){
            ULONG scenes=0;
            BOOLEAN open=FALSE;
            JP_SCOPE(scan,&b->profile,JP_SCAN);
            for(i=0;i<job->command_count;i++){
                const uint32_t *w=job->command[i].word;
                if(w[0]==J250_RENDER_CUSTOM_STATE){
                    if(open||w[2]!=target||w[3]||w[7]==target||
                       (w[15]&3u)==0||(w[15]&3u)==3u)break;
                    open=TRUE;
                }else if(!open)break;
                else if(w[0]==J250_RENDER_CUSTOM_DRAW){
                    if(++scenes>1+J250_EXTRA_DRAWS)break;
                    open=FALSE;
                }else if(w[0]<J250_RENDER_CUSTOM_CONSTANTS||w[0]>J250_RENDER_CUSTOM_RASTER||
                         (w[0]==J250_RENDER_CUSTOM_TEXTURE&&w[3]==target))break;
            }
            if(i==job->command_count&&!open&&scenes)extras=scenes-1;
        }
        for(i=0;;++i){
            if(i==job->command_count){
                if(pass>=work->ExtraCount)break;
                job=work->ExtraJob[pass++];i=0;
            }
            const struct j250_render_command *c=&job->command[i];
#ifdef J250_WP81_RENDER
            BOOLEAN fixedDraw=c->word[0]==J250_RENDER_COLOR_VERTEX||c->word[0]==J250_RENDER_TEXTURE_VERTEX;
#ifdef J250_RT_STREAM
            /* The fixed uploader reuses a single vertex bank. A pending
             * custom batch must retire before entering the fixed path. */
            fixedDraw=fixedDraw&&(b->Lease.Core->inflight||b->ClockSaved);
#endif
            if(fixedDraw||c->word[0]==J250_RENDER_COPY_BUFFER||c->word[0]==J250_RENDER_FILL_BUFFER||
               c->word[0]==J250_RENDER_COPY_TEXTURE2D||c->word[0]==J250_RENDER_CLEAR_TEXTURE2D){
                status=LeaveRaster(b);
                if(!NT_SUCCESS(status))break;
            }
#endif
            if(c->word[0]==J250_RENDER_COLOR_VERTEX||c->word[0]==J250_RENDER_TEXTURE_VERTEX){
                ULONG n=1;
                while(i+n<job->command_count&&c[n].word[0]==c->word[0]&&
                      c[n].word[15]==c->word[15]&&c[n].word[11]==c->word[11]&&c[n].word[14]==c->word[14]&&
                      c[n].word[2]==c->word[2])++n;
                JP_RUN(&b->profile,JP_LEGACY,status=J250ScheduledDraw(b->Display,Binding(b,c->word[2]),
                    c->word[0]==J250_RENDER_TEXTURE_VERTEX?Binding(b,c->word[11]):NULL,c,n));
#ifdef J250_RT_STREAM
                if(NT_SUCCESS(status))b->RasterContext=work->ContextId;
#endif
                i+=n-1;
            }else if(c->word[0]==J250_RENDER_CUSTOM_STATE){
                RtlZeroMemory(custom_textures,sizeof(custom_textures));
                custom_state=c->word;
                custom_consts=NULL;
                custom_blend=NULL;
                custom_raster=NULL;
                custom_var_cmds=0u;
                custom_tex_count=0u;
                custom_attr_count=0u;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_CONSTANTS){
                if(!custom_state){status=STATUS_INVALID_PARAMETER;break;}
                custom_consts=c->word;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_ATTR){
                if(!custom_state||custom_attr_count>=J250_A3XX_MAX_VTX_ATTRS){status=STATUS_INVALID_PARAMETER;break;}
                custom_attrs[custom_attr_count++]=c->word;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_VARYINGS){
                if(!custom_state||custom_var_cmds>=4u){status=STATUS_INVALID_PARAMETER;break;}
                custom_varyings[custom_var_cmds++]=c->word;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_TEXTURE){
                if(!custom_state||c->word[2]>=J250_A3XX_MAX_TEXTURES){status=STATUS_INVALID_PARAMETER;break;}
                custom_textures[c->word[2]]=c->word;
                if(c->word[2]+1u>custom_tex_count)custom_tex_count=c->word[2]+1u;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_BLEND){
                if(!custom_state){status=STATUS_INVALID_PARAMETER;break;}
                custom_blend=c->word;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_RASTER){
                if(!custom_state){status=STATUS_INVALID_PARAMETER;break;}
                custom_raster=c->word;
                status=STATUS_SUCCESS;
            }else if(c->word[0]==J250_RENDER_CUSTOM_DRAW){
                if(!custom_state){status=STATUS_INVALID_PARAMETER;break;}
                {
                    JP_SCOPE(tilebody,&b->profile,JP_TILEBODY);
                    const J250_KMD_ALLOCATION_SNAPSHOT *dst=Binding(b,custom_state[2]);
                    const J250_KMD_ALLOCATION_SNAPSHOT *dep=custom_state[3]?Binding(b,custom_state[3]):NULL;
                    const J250_KMD_ALLOCATION_SNAPSHOT *vsb=Binding(b,custom_state[4]);
                    const J250_KMD_ALLOCATION_SNAPSHOT *fsb=Binding(b,custom_state[5]);
                    const J250_KMD_ALLOCATION_SNAPSHOT *vbb=custom_state[6]?Binding(b,custom_state[6]):NULL;
                    const J250_KMD_ALLOCATION_SNAPSHOT *tex=custom_state[7]?Binding(b,custom_state[7]):NULL;
                    const J250_KMD_ALLOCATION_SNAPSHOT *vcb=(custom_consts&&custom_consts[2])?Binding(b,custom_consts[2]):NULL;
                    const J250_KMD_ALLOCATION_SNAPSHOT *fcb=(custom_consts&&custom_consts[4])?Binding(b,custom_consts[4]):NULL;
                    const J250_KMD_ALLOCATION_SNAPSHOT *ibb=(custom_consts&&custom_consts[6])?Binding(b,custom_consts[6]):NULL;
                    struct j250_a3xx_textured_draw *full=pass?&b->ExtraTile[pass-1].scene:&b->WorkerDraw;
                    struct j250_a3xx_draw *dr=&full->draw;
                    uint32_t rc=0u,k;
                    if(!dst||!vsb||!fsb||(!vbb&&!custom_attr_count)||(custom_state[3]&&!dep)||(custom_state[7]&&!tex)||
                       (custom_consts&&custom_consts[2]&&!vcb)||(custom_consts&&custom_consts[4]&&!fcb)||
                       (custom_consts&&custom_consts[6]&&!ibb)){
                        status=STATUS_INVALID_PARAMETER;break;
                    }
                    RtlZeroMemory(full,sizeof(*full));
                    dr->chip_id=b->Lease.Core->config.chip_id;
                    dr->target_address=(uint32_t)dst->GpuAddress;
                    dr->target_bytes=(uint32_t)dst->ByteLength;
                    dr->width=dst->Description.width;dr->height=dst->Description.height;
                    dr->pitch=dst->Subresource[0].row_pitch;
                    dr->color_layout=dst->Description.format==J250_RENDER_FORMAT_RGBA8?J250_A3XX_RGBA8:
                        dst->Description.format==J250_RENDER_FORMAT_BGRX8?J250_A3XX_BGRX8:J250_A3XX_BGRA8;
                    if(vbb){
                        dr->vertex_address=(uint32_t)vbb->GpuAddress;
                        dr->vertex_bytes=(uint32_t)vbb->ByteLength;
                    }
                    dr->vertex_count=c->word[2];dr->vertex_stride=c->word[3];
                    dr->index_bounds_valid=1u;dr->index_min=0u;
                    dr->index_max=c->word[2]?c->word[2]-1u:0u;
                    dr->draw_start=0u;dr->base_instance=0u;
                    dr->vs_address=(uint32_t)vsb->GpuAddress;dr->vs_bytes=custom_state[8];
                    dr->fs_address=(uint32_t)fsb->GpuAddress;dr->fs_bytes=custom_state[9];
                    dr->custom_shaders=1u;
                    dr->vs_meta.instruction_groups=custom_state[10]&1023u;
                    dr->vs_meta.full_registers=(custom_state[10]>>10)&63u;
                    dr->vs_meta.constant_vec4s=(custom_state[10]>>16)&1023u;
                    dr->vs_meta.varying_count=(custom_state[10]>>26)&31u;
                    dr->vs_meta.position_regid=custom_state[12]&255u;
                    dr->vs_meta.point_size_regid=252u;
                    for(k=0;k<4u;k++){
                        dr->vs_meta.varying_regids[k]=(custom_state[13]>>(8u*k))&255u;
                        dr->vs_meta.varying_masks[k]=15u;
                        dr->vs_meta.varying_locs[k]=(custom_state[14]>>(8u*k))&255u;
                    }
                    for(k=0;k<custom_var_cmds;k++){
                        const uint32_t *vw=custom_varyings[k];
                        uint32_t base_v=vw[2], cnt_v=vw[3], j;
                        for(j=0;j<cnt_v&&base_v+j<16u;j++){
                            dr->vs_meta.varying_regids[base_v+j]=vw[4u+j]&255u;
                            dr->vs_meta.varying_locs[base_v+j]=vw[8u+j]&255u;
                            dr->vs_meta.varying_masks[base_v+j]=(vw[12]>>(4u*j))&15u;
                            dr->vs_meta.varying_interp[base_v+j]=(vw[13]>>(4u*j))&15u;
                        }
                    }
                    dr->fs_meta.instruction_groups=custom_state[11]&1023u;
                    dr->fs_meta.full_registers=(custom_state[11]>>10)&63u;
                    dr->fs_meta.constant_vec4s=(custom_state[11]>>16)&1023u;
                    dr->fs_meta.sysval_components=(custom_state[11]>>26)&63u;
                    dr->fs_meta.color_regid[0]=(custom_state[12]>>8)&255u;
                    dr->fs_meta.color_regid[1]=dr->fs_meta.color_regid[2]=dr->fs_meta.color_regid[3]=252u;
                    dr->fs_meta.depth_regid=(custom_state[12]>>16)&255u;
                    dr->fs_meta.barycentric_regid=252u;
                    dr->vs_meta.half_registers=(custom_state[15]>>11)&63u;
                    dr->fs_meta.half_registers=(custom_state[15]>>17)&63u;
                    dr->fs_meta.flags=((custom_state[15]>>23)&1u)?J250_A3XX_META_NEEDS_PIXEL_LOD:0u;
                    if(custom_consts){
                        dr->vs_meta.total_input_components=custom_consts[9]&255u;
                        dr->fs_meta.total_input_components=(custom_consts[9]>>8)&255u;
                        dr->fs_meta.barycentric_regid=(custom_consts[9]>>16)&255u;
                        dr->vs_meta.point_size_regid=(custom_consts[9]>>24)&255u;
                        dr->prim_type=custom_consts[10]&255u;
                        dr->instance_count=(custom_consts[10]>>8)&0xffffu;
                        dr->draw_start=custom_consts[11];
                        dr->base_instance=custom_consts[12];
                        dr->index_min=custom_consts[13];
                        dr->index_max=custom_consts[14];
                        dr->index_bounds_valid=custom_consts[15]?1u:0u;
                        if(vcb){dr->vs_const_address=(uint32_t)vcb->GpuAddress;dr->vs_const_vec4s=custom_consts[3];}
                        if(fcb){dr->fs_const_address=(uint32_t)fcb->GpuAddress;dr->fs_const_vec4s=custom_consts[5];}
                        if(ibb){
                            dr->index_address=(uint32_t)ibb->GpuAddress+custom_consts[8];
                            dr->index_bytes=(uint32_t)ibb->ByteLength-custom_consts[8];
                            dr->index_size=custom_consts[7];
                        }
                    }
                    if(custom_attr_count){
                        dr->vtx_attr_count=custom_attr_count;
                        for(k=0;k<custom_attr_count;k++){
                            const uint32_t *aw=custom_attrs[k];
                            const J250_KMD_ALLOCATION_SNAPSHOT *avb=Binding(b,aw[2]);
                            if(!avb||aw[3]>=avb->ByteLength){status=STATUS_INVALID_PARAMETER;break;}
                            dr->vtx_attrs[k].address=(uint32_t)avb->GpuAddress+aw[3];
                            dr->vtx_attrs[k].stride=aw[4];
                            dr->vtx_attrs[k].vfmt=aw[5]&255u;
                            dr->vtx_attrs[k].regid=(aw[5]>>8)&255u;
                            dr->vtx_attrs[k].write_mask=(aw[5]>>16)&15u;
                            dr->vtx_attrs[k].shift_cnt=(aw[5]>>20)&31u;
                            dr->vtx_attrs[k].swap=(aw[5]>>25)&7u;
                            dr->vtx_attrs[k].is_int=(aw[5]>>28)&1u;
                            dr->vtx_attrs[k].per_instance=(aw[5]>>29)&1u;
                            dr->vtx_attrs[k].step_rate=aw[6];
                            if(!k){dr->vertex_address=(uint32_t)avb->GpuAddress;dr->vertex_bytes=(uint32_t)avb->ByteLength;}
                        }
                        if(!NT_SUCCESS(status))break;
                    }
                    dr->blend=custom_state[15]&3u;dr->cull=(custom_state[15]>>2)&7u;
                    dr->clip=(custom_state[15]>>5)&1u;
                    if(dr->clip){
                        dr->left=c->word[4]&0xffffu;dr->top=c->word[4]>>16;
                        dr->right=(c->word[5]&0xffffu)-1u;dr->bottom=(c->word[5]>>16)-1u;
                    }
                    if(dep){
                        dr->depth.format=dep->Description.format==J250_RENDER_FORMAT_D16?2u:1u;
                        dr->depth.address=(uint32_t)dep->GpuAddress;
                        dr->depth.bytes=(uint32_t)dep->ByteLength;
                        dr->depth.pitch=dep->Subresource[0].row_pitch;
                        dr->depth.test_enable=(custom_state[15]>>6)&1u;
                        dr->depth.write_enable=(custom_state[15]>>7)&1u;
                        dr->depth.func=(custom_state[15]>>8)&7u;
                    }
                    if(custom_blend){
                        uint32_t bw=custom_blend[2];
                        dr->general_blend.enable=bw&1u;
                        dr->general_blend.write_mask=(bw>>1)&15u;
                        dr->general_blend.rgb_src=(bw>>5)&31u;
                        dr->general_blend.rgb_dst=(bw>>10)&31u;
                        dr->general_blend.rgb_op=(bw>>15)&7u;
                        dr->general_blend.alpha_src=(bw>>18)&31u;
                        dr->general_blend.alpha_dst=(bw>>23)&31u;
                        dr->general_blend.alpha_op=(bw>>28)&7u;
                        for(k=0;k<4u;k++)dr->general_blend.constant_rgba[k]=custom_blend[3u+k];
                        if(dep){
                            uint32_t s0=custom_blend[7], s1=custom_blend[8];
                            dr->depth.stencil_enable=s0&1u;
                            dr->depth.stencil_func=(s0>>1)&7u;
                            dr->depth.stencil_fail=(s0>>4)&15u;
                            dr->depth.stencil_zfail=(s0>>8)&15u;
                            dr->depth.stencil_pass=(s0>>12)&15u;
                            dr->depth.stencil_ref=(s0>>16)&255u;
                            dr->depth.stencil_read_mask=(s0>>24)&255u;
                            dr->depth.stencil_write_mask=s1&255u;
                            dr->depth.stencil_enable_bf=(s1>>8)&1u;
                            dr->depth.stencil_func_bf=(s1>>9)&7u;
                            dr->depth.stencil_fail_bf=(s1>>12)&15u;
                            dr->depth.stencil_zfail_bf=(s1>>16)&15u;
                            dr->depth.stencil_pass_bf=(s1>>20)&15u;
                        }
                    }
                    if(custom_raster){
                        dr->has_viewport=(custom_raster[11]>>1)&1u;
                        dr->depth_clip_disable=custom_raster[11]&1u;
                        dr->vp_x=custom_raster[2];dr->vp_y=custom_raster[3];
                        dr->vp_w=custom_raster[4];dr->vp_h=custom_raster[5];
                        dr->vp_zmin=custom_raster[6];dr->vp_zmax=custom_raster[7];
                        dr->poly_offset_scale=custom_raster[8];
                        dr->poly_offset_offset=custom_raster[9];
                        dr->base_vertex_offset=(int32_t)custom_raster[10];
                    }
                    dr->regions[rc++]=(struct j250_a3xx_raster_region){
                        dr->target_address,dr->target_bytes,j250_a3xx_target_access(dr)};
                    if(vbb)dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->vertex_address,dr->vertex_bytes,1u};
                    for(k=0;k<custom_attr_count;k++){
                        const J250_KMD_ALLOCATION_SNAPSHOT *avb=Binding(b,custom_attrs[k][2]);
                        uint32_t m,dup=0u;
                        for(m=0;m<k;m++)if(custom_attrs[m][2]==custom_attrs[k][2]){dup=1u;break;}
                        if(!dup&&(!vbb||custom_attrs[k][2]!=custom_state[6]))
                            dr->regions[rc++]=(struct j250_a3xx_raster_region){(uint32_t)avb->GpuAddress,(uint32_t)avb->ByteLength,1u};
                    }
                    dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->vs_address,(uint32_t)vsb->ByteLength,1u};
                    dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->fs_address,(uint32_t)fsb->ByteLength,1u};
                    if(vcb)dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->vs_const_address,(uint32_t)vcb->ByteLength,1u};
                    if(fcb)dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->fs_const_address,(uint32_t)fcb->ByteLength,1u};
                    if(ibb)dr->regions[rc++]=(struct j250_a3xx_raster_region){(uint32_t)ibb->GpuAddress,(uint32_t)ibb->ByteLength,1u};
                    if(dep)dr->regions[rc++]=(struct j250_a3xx_raster_region){dr->depth.address,dr->depth.bytes,(dr->depth.write_enable||dr->depth.stencil_enable)?3u:1u};
                    if(tex){
                        uint32_t sbits=custom_state[12]>>24;
                        full->texture_address=(uint32_t)tex->GpuAddress;
                        full->texture_bytes=(uint32_t)tex->ByteLength;
                        full->texture_width=tex->Description.width;full->texture_height=tex->Description.height;
                        full->texture_pitch=tex->Subresource[0].row_pitch;
                        full->texture_layout=tex->Description.format==J250_RENDER_FORMAT_RGBA8?J250_A3XX_RGBA8:
                            tex->Description.format==J250_RENDER_FORMAT_BGRX8?J250_A3XX_BGRX8:
                            tex->Description.format==J250_RENDER_FORMAT_BGRA8_SRGB?J250_A3XX_BGRA8_SRGB:
                            tex->Description.format==J250_RENDER_FORMAT_RGBA8_SRGB?J250_A3XX_RGBA8_SRGB:
                            tex->Description.format==J250_RENDER_FORMAT_A8?J250_A3XX_A8:
                            tex->Description.format==J250_RENDER_FORMAT_R8?J250_A3XX_R8:
                            tex->Description.format==J250_RENDER_FORMAT_B5G6R5?J250_A3XX_B5G6R5:
                            tex->Description.format==J250_RENDER_FORMAT_B5G5R5A1?J250_A3XX_B5G5R5A1:
                            tex->Description.format==J250_RENDER_FORMAT_R16G16F?J250_A3XX_R16G16F:
                            tex->Description.format==J250_RENDER_FORMAT_R16G16B16A16F?J250_A3XX_R16G16B16A16F:
                            tex->Description.format==J250_RENDER_FORMAT_BC1?J250_A3XX_BC1:
                            tex->Description.format==J250_RENDER_FORMAT_BC2?J250_A3XX_BC2:
                            tex->Description.format==J250_RENDER_FORMAT_BC3?J250_A3XX_BC3:J250_A3XX_BGRA8;
                        full->min_filter=sbits&1u;full->mag_filter=(sbits>>1)&1u;
                        full->address_u=(sbits>>2)&3u;full->address_v=(sbits>>4)&3u;
                        dr->regions[rc++]=(struct j250_a3xx_raster_region){full->texture_address,full->texture_bytes,1u};
                    }
                    if(custom_tex_count){
                        full->tex_count=custom_tex_count;
                        for(k=0;k<custom_tex_count;k++){
                            const uint32_t *tw=custom_textures[k];
                            if(!tw)continue;
                            const J250_KMD_ALLOCATION_SNAPSHOT *tx=Binding(b,tw[3]);
                            if(!tx){status=STATUS_INVALID_PARAMETER;break;}
                            uint32_t sbits=tw[4], m;
                            struct j250_a3xx_tex_binding *binding=&full->textures[k];
                            binding->address=(uint32_t)tx->GpuAddress;
                            binding->bytes=(uint32_t)tx->ByteLength;
                            binding->width=tx->Description.width;
                            binding->height=tx->Description.height;
                            binding->pitch=tx->Subresource[0].row_pitch;
                            binding->layout=tx->Description.format==J250_RENDER_FORMAT_RGBA8?J250_A3XX_RGBA8:
                                tx->Description.format==J250_RENDER_FORMAT_BGRX8?J250_A3XX_BGRX8:
                                tx->Description.format==J250_RENDER_FORMAT_BGRA8_SRGB?J250_A3XX_BGRA8_SRGB:
                                tx->Description.format==J250_RENDER_FORMAT_RGBA8_SRGB?J250_A3XX_RGBA8_SRGB:
                                tx->Description.format==J250_RENDER_FORMAT_A8?J250_A3XX_A8:
                                tx->Description.format==J250_RENDER_FORMAT_R8?J250_A3XX_R8:
                                tx->Description.format==J250_RENDER_FORMAT_B5G6R5?J250_A3XX_B5G6R5:
                                tx->Description.format==J250_RENDER_FORMAT_B5G5R5A1?J250_A3XX_B5G5R5A1:
                                tx->Description.format==J250_RENDER_FORMAT_R16G16F?J250_A3XX_R16G16F:
                                tx->Description.format==J250_RENDER_FORMAT_R16G16B16A16F?J250_A3XX_R16G16B16A16F:
                                tx->Description.format==J250_RENDER_FORMAT_BC1?J250_A3XX_BC1:
                                tx->Description.format==J250_RENDER_FORMAT_BC2?J250_A3XX_BC2:
                                tx->Description.format==J250_RENDER_FORMAT_BC3?J250_A3XX_BC3:J250_A3XX_BGRA8;
                            binding->first_mip=tw[5];
                            binding->levels=tw[6]?tw[6]:tx->Description.levels;
                            for(m=0;m<16u&&m<tx->Description.levels;m++)
                                binding->mip_offsets[m]=(uint32_t)tx->Subresource[m].offset;
                            binding->min_filter=sbits&1u;
                            binding->mag_filter=(sbits>>1)&1u;
                            binding->address_u=(sbits>>2)&3u;
                            binding->address_v=(sbits>>4)&3u;
                            binding->address_w=(sbits>>6)&3u;
                            binding->mip_filter=(sbits>>8)&1u;
                            binding->min_lod=tw[7];
                            binding->max_lod=tw[8];
                            binding->lod_bias=tw[9];
                            if(!tex||tw[3]!=custom_state[7]){
                                uint32_t dup=0u;
                                for(m=0;m<k;m++)if(custom_textures[m]&&custom_textures[m][3]==tw[3]){dup=1u;break;}
                                if(!dup&&rc<J250_A3XX_RASTER_MAX_REGIONS)
                                    dr->regions[rc++]=(struct j250_a3xx_raster_region){binding->address,binding->bytes,1u};
                            }
                        }
                        if(!NT_SUCCESS(status))break;
                    }
                    dr->region_count=rc;
#ifdef J250_WP81_TIMING
                    TraceWriter(&b->profile,dst,20u);
                    /* Sample large color layers while their read bindings
                     * are pinned, before dispatch. Record coverage only. */
#ifndef J250_RT_WC
                    if(tex && tex->Description.width>=256 && tex->Description.height>=256 &&
                       PixelBytes(tex->Description.format)==4 && tex->SubresourceCount){
                        J250_PAGE_PIN *pin=FindPin(b,tex->CoreHandle,0);
                        ULONG w=tex->Description.width,h=tex->Description.height;
                        ULONG pitch=tex->Subresource[0].row_pitch;
                        if(pin&&pin->Cpu&&pitch>=4u*w&&(ULONGLONG)pitch*h<=(ULONGLONG)pin->Count*PAGE_SIZE){
                            JP_SCOPE(layer,&b->profile,JP_TRACE);
                            ULONG rgb=0,alpha=0;
                            for(ULONG j=0;j<16;j++){
                                ULONG x=(2*(j%4)+1)*w/8,y=(2*(j/4)+1)*h/8;
                                ULONG v=((const volatile ULONG *)((const UCHAR *)pin->Cpu+y*pitch))[x];
                                rgb+=!!(v&0xffffffu);alpha+=!!(v>>24);
                            }
                            struct jp_input *prev=&b->profile.inputs[(b->profile.input_count+5u)%6u];
                            if(!b->profile.input_count||prev->token!=tex->CoreHandle||
                               (prev->coverage>>16)!=(dst->CoreHandle&65535u))
                            b->profile.inputs[b->profile.input_count++%6u]=(struct jp_input){
                                (w<<16)|h,tex->CoreHandle,(dst->CoreHandle<<16)|(dr->blend<<14)|
                                 ((tex->Description.format&15u)<<10)|(alpha<<5)|rgb};
                        }
                    }
#endif
#endif
                    ++b->Display->NativeDrawAttempts;
                    unsigned textured=tex!=NULL||custom_tex_count!=0u;
                    if(pass){
                        b->ExtraTile[pass-1].textured=textured;
                        b->ExtraTile[pass-1].second=pass<extras?&b->ExtraTile[pass]:NULL;
                    }
#ifdef J250_WP81_RENDER
                    else firstTextured=textured;
#endif
                    if(pass<extras){
                        if(!work->ExtraCount)++pass;
                        continue;
                    }
                    struct j250_gpu *core=b->Lease.Core;
#ifdef J250_WP81_RENDER
                    ULONG clock=core->io.read32(core->io.context,0x40U);
                    if(clock==MAXULONG){status=STATUS_DEVICE_HARDWARE_ERROR;break;}
#ifdef J250_TEST_DIRECT_PIPE
                    /* Keep the saved value across queued draws; it is only
                     * restored once the pipeline has fully retired. */
                    if(!b->ClockSaved){b->SavedClock=clock;b->ClockSaved=TRUE;}
#endif
                    core->io.write32(core->io.context,0x40U,0);
#endif
#ifdef J250_WP81_RENDER
                    /* Shared deadline includes all per-tile CP restarts. */
#ifdef J250_WP81_TIMING
                    ULONG drawStart=KeQueryPerformanceCounter(NULL).LowPart;
#endif
                    int drawResult;
                    if(extras){
                        JP_RUN(&b->profile,JP_PAIR,drawResult=j250_gpu_custom_pair(core,&b->WorkerDraw,
                            firstTextured,b->ExtraTile,1000000U));
                    }else JP_RUN(&b->profile,JP_DRAW,drawResult=j250_gpu_custom_draw(core,full,textured,1000000U));
                    status=GpuStatus(drawResult);
#ifdef J250_WP81_TIMING
                    b->DrawTicks+=KeQueryPerformanceCounter(NULL).LowPart-drawStart;
                    if(extras==2&&NT_SUCCESS(status))++b->profile.triples;
#endif
#else
                    status=GpuStatus(j250_gpu_custom_draw(core,full,(tex!=NULL||custom_tex_count!=0u),GPU_WAIT_US));
#endif
#ifdef J250_WP81_RENDER
#ifdef J250_WD_TRACE
                    ULONG readPointer=core->io.read32(core->io.context,0x710U);
                    ULONG writtenFence=*core->config.fence_cpu;
#ifdef J250_WP81_TIMING
                    if(!NT_SUCCESS(status)&&b->Display->Handoff){
                        volatile ULONG *life=(volatile ULONG *)((volatile UCHAR *)b->Display->Handoff+0x300);
                        life[14]=(ULONG)drawResult;
                        life[15]=1u+extras;
                        volatile struct jp_page *page=(volatile struct jp_page *)
                            ((volatile UCHAR *)b->Display->Handoff+0x500);
                        page->failure[0]=b->profile.ring_start;
                        page->failure[1]=core->write_pointer;
                        page->failure[2]=readPointer;
                        page->failure[3]=writtenFence;
                        page->failure[4]=core->rbbm_status;
                        page->failure[5]=core->next_fence;
                    }
#endif
#endif
                    BOOLEAN live=core->state==J250_GPU_READY&&!core->submitted&&!core->dma_quiesced;
#ifdef J250_TEST_DIRECT_PIPE
                    if(!live&&NT_SUCCESS(status)&&core->direct_pipe&&core->state==J250_GPU_BUSY&&
                       core->inflight&&!core->dma_quiesced)live=TRUE;
#endif
                    if(NT_SUCCESS(status)&&work->ContextId&&live){
#ifdef J250_TEST_DIRECT_PIPE
                        if(!core->direct_pipe)
#endif
                        {
                            core->io.write32(core->io.context,0x40U,clock);
#ifdef J250_TEST_DIRECT_PIPE
                            b->ClockSaved=FALSE;
#endif
                        }
                        b->RasterContext=work->ContextId;
                    }else{
#ifdef J250_TEST_DIRECT_PIPE
                        b->ClockSaved=FALSE;
#endif
                        NTSTATUS halt=GpuStatus(j250_gpu_quiesce(core,GPU_WAIT_US));
                        if(NT_SUCCESS(halt)){
                            core->io.write32(core->io.context,0x40U,clock);
                            if(NT_SUCCESS(status))status=GpuStatus(j250_gpu_restart(core,GPU_WAIT_US));
                        }else if(NT_SUCCESS(status))status=halt;
                        b->RasterContext=0;
                    }
#endif
                    if(NT_SUCCESS(status))b->Display->NativeDrawSuccess+=1u+extras;
                    b->Display->NativeDrawStatus=(ULONG)status;
                    JP_RUN(&b->profile,JP_TRACE,J250GpuReport(b->Display,NT_SUCCESS(status)?10U:13U,status));
#ifdef J250_WD_TRACE
                    if(b->Display->Handoff){
                        volatile J250_GPU_DIAGNOSTICS *diag=(volatile J250_GPU_DIAGNOSTICS *)
                            ((volatile UCHAR *)b->Display->Handoff+J250_GPU_DIAG_OFFSET);
                        diag->Reserved[18]=writtenFence;
#ifdef J250_WP81_RENDER
                        diag->Reserved[17]=readPointer|(core->tile_start_us<<13);
#endif
                    }
#endif
                }
            }else{
#ifdef J250_WP81_TIMING
                ULONG transferStart=KeQueryPerformanceCounter(NULL).LowPart;
#endif
                JP_RUN(&b->profile,c->word[0]==J250_RENDER_CLEAR_TEXTURE2D?JP_CLEAR:
                    c->word[0]==J250_RENDER_COPY_TEXTURE2D?JP_COPY:JP_BUFFER,
                    status=ExecuteCommand(b,c,job->command_count==1&&!work->ExtraCount?&mirrored:NULL));
#ifdef J250_WP81_TIMING
                b->TransferTicks+=KeQueryPerformanceCounter(NULL).LowPart-transferStart;
#endif
            }
            if(!NT_SUCCESS(status))break;
        }
    }
#if defined(J250_TEST_DIRECT_PIPE) && defined(J250_WP81_RENDER)
    {
        int finish=j250_gpu_pipeline_end(b->Lease.Core,GPU_WAIT_US);
        if(NT_SUCCESS(status)&&finish)status=GpuStatus(finish);
        if(NT_SUCCESS(status)&&b->ClockSaved){
            b->Lease.Core->io.write32(b->Lease.Core->io.context,0x40U,b->SavedClock);
            b->ClockSaved=FALSE;
        }else if(!NT_SUCCESS(status))b->ClockSaved=FALSE;
    }
#endif
    CHARGE(CommandTicks);
    if(NT_SUCCESS(status)){
        JP_RUN(&b->profile,JP_POSTCACHE,for(i=0;i<b->BindingCount;++i)if(b->Bindings[i].WriteAccess&&NeedsCacheSync(&b->Bindings[i]))
            KeFlushIoBuffers(span&&b->Bindings[i].CoreHandle==spanToken?
                span:FindPin(b,b->Bindings[i].CoreHandle,0U)->Mdl,TRUE,TRUE));
        J250MemoryBarrier();
        CHARGE(CacheTicks);
#if defined(J250_WD_TRACE) && defined(J250_PIXEL_TRACE)
        for(i=0;i<work->Job->command_count;i++){
            const uint32_t *c=work->Job->command[i].word;
            if(c[0]==J250_RENDER_CUSTOM_STATE){
                TracePixels(b,FindPin(b,c[2],0),b->WorkerDraw.draw.target_bytes,23);
                if(c[7])TracePixels(b,FindPin(b,c[7],0),b->WorkerDraw.texture_bytes,22);
            }
        }
#endif
        if(b->PrimaryToken){
            for(i=0;i<work->Job->command_count;i++){
                const uint32_t *c=work->Job->command[i].word;
                if((c[0]==J250_RENDER_COPY_TEXTURE2D&&c[3]==b->PrimaryToken)||
                   ((c[0]==J250_RENDER_CLEAR_TEXTURE2D||c[0]==J250_RENDER_COLOR_VERTEX||
                     c[0]==J250_RENDER_TEXTURE_VERTEX||c[0]==J250_RENDER_CUSTOM_STATE)&&c[2]==b->PrimaryToken)){
                    ULONG gpu=0;
#ifdef J250_WP81_RENDER
                    /* RT uses a blit to the live primary instead of a flip.
                     * Reuse the same transfer only while this job owns the
                     * validated, writable binding. CopyPrimary paces it. */
                    const J250_KMD_ALLOCATION_SNAPSHOT *front=Binding(b,b->PrimaryToken);
                    if(front&&front->WriteAccess&&front->SubresourceCount==1&&
                       front->Description.width==b->PrimaryWidth&&front->Description.height==b->PrimaryHeight&&
                       front->Subresource[0].row_pitch==b->PrimaryPitch&&!front->Subresource[0].offset&&
                       j250_render_color32(front->Description.format)&&
                       (ULONGLONG)b->PrimaryPitch*b->PrimaryHeight<=front->ByteLength)
                        gpu=front->GpuAddress;
                    /* The passive worker also publishes direct front-buffer
                     * writes. Keep power and source-binding callbacks nonwaiting. */
                    J250_DEVICE *d=b->Display;
                    if(!gpu&&d->Visible&&d->ModeActive&&!d->PathPoweredOff&&
                       d->AdapterPower==PowerDeviceD0&&d->MonitorPower==PowerDeviceD0)
                        PaceFlip(b);
#endif
                    status=CopyPrimary(b,b->PrimaryToken,b->PrimaryWidth,b->PrimaryHeight,b->PrimaryPitch,gpu,mirrored);
                    CHARGE(FlipTicks);
                    break;
                }
            }
        }
    }
done:
#undef CHARGE
    if(span)IoFreeMdl(span);
#ifdef J250_WP81_TIMING
    b->Lease.Core->profile=NULL;
    if(b->Display->Handoff){
        volatile J250_GPU_DIAGNOSTICS *diag=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)b->Display->Handoff+J250_GPU_DIAG_OFFSET);
        diag->Reserved[6]=b->ValidationTicks;
        diag->Reserved[7]=b->CacheTicks;
        diag->Reserved[8]=b->CommandTicks;
        diag->Reserved[9]=b->FlipTicks;
        diag->Reserved[10]=b->QueueWaitTicks;
        diag->Reserved[11]=b->SwitchTicks;
        if(NT_SUCCESS(status)){
            diag->Reserved[12]=b->DrawTicks;
            diag->Reserved[17]=b->TransferTicks;
            diag->Reserved[18]=b->RestartTicks;
        }
        diag->Reserved[15]=frequency.LowPart;
    }
#endif
    b->BindingCount=0U;
    if(!NT_SUCCESS(status))FaultBackend(b);
    BackendUnlock(b);return status;
}

static NTSTATUS RunWork(J250_WDDM_BACKEND *b,const J250_KMD_RENDER_WORK *work)
{
    BOOLEAN split=FALSE;
    NTSTATUS status=ExecuteWork(b,work,&split);
    if(!split)return status;
    J250_KMD_RENDER_WORK single=*work;
    single.ExtraCount=0;
    for(ULONG n=0;;n++){
        status=ExecuteWork(b,&single,&split);
        if(!NT_SUCCESS(status)||n==work->ExtraCount)return status;
        single.Job=work->ExtraJob[n];single.PacketToken=work->ExtraToken[n];
        ++single.SubmissionFenceId;
    }
}

static VOID NTAPI Worker(PVOID context)
{
    J250_WDDM_BACKEND *b=context;
    /* Favor render completion without entering the real-time band. */
    (void)KeSetPriorityThread(KeGetCurrentThread(),LOW_REALTIME_PRIORITY-4);
    while(!b->Stopping){
        J250_KMD_RENDER_WORK work;
        NTSTATUS status;
        JP_RUN(&b->profile,JP_DEQUEUE,status=J250RenderKmdDequeue(b->Adapter,&work));
        if(status==STATUS_NO_MORE_ENTRIES){
#ifdef J250_WP81_TIMING
            InterlockedExchange(&b->firstKick,0);
            ULONG waitStart=KeQueryPerformanceCounter(NULL).LowPart;
#endif
            JP_RUN(&b->profile,JP_QUEUE,(void)KeWaitForSingleObject(&b->Event,Executive,KernelMode,FALSE,NULL));
#ifdef J250_WP81_TIMING
            ULONG wake=b->profile.last,kick=(ULONG)b->firstKick;
            b->QueueWaitTicks+=wake-waitStart;
            /* Ignore a previously signalled event or a kick racing the
             * start of the wait. Split only a measured, in-scope wake. */
            if(kick && kick-b->profile.stack[0].start<=wake-b->profile.stack[0].start){
                ULONG delay=wake-kick;
                struct jp_stat *s=&b->profile.stats[JP_WAKE];
                b->profile.stats[JP_QUEUE].self-=delay;
                b->profile.frame.self[JP_QUEUE]-=delay;
                b->profile.frame.self[JP_WAKE]+=delay;
                ++s->calls;s->self+=delay;s->total+=delay;
                if(delay>s->peak)s->peak=delay;
            }
#endif
            continue;
        }
        if(!NT_SUCCESS(status)){FaultBackend(b);break;}
#ifdef J250_WP81_TIMING
        for(unsigned i=0;i<6;i++)b->profile.eligibility[i]+=(work.TileFlags>>i)&1u;
        if(!work.ContextSwitch&&!work.NullRendering){
            ProfileJob(&b->profile.detail,work.Job);
            for(unsigned i=0;i<work.ExtraCount;i++)ProfileJob(&b->profile.detail,work.ExtraJob[i]);
        }
#endif
        JP_RUN(&b->profile,JP_DECODE,status=RunWork(b,&work));
        /* No GPU mutex is held while acquiring KMD ownership or notifying
         * the scheduler. Only actual completion reaches the success case. */
        JP_RUN(&b->profile,JP_COMPLETE,status=J250RenderKmdComplete(b->Adapter,work.PacketToken,work.Epoch,status));
#ifdef J250_WP81_TIMING
        if(b->presented)jp_publish(b);
#endif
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
    /* Display pacing waits for a scanline window narrower than a 15.6 ms
     * default tick. Request the 1 ms timer only once this backend owns the
     * GPU lease; failures above cannot leak the request, failures below are
     * balanced by J250WddmBackendDestroy. */
    ExSetTimerResolution(10000UL,TRUE);b->TimerResolution=TRUE;
    low.QuadPart=PAGE_SIZE;high.QuadPart=0xffffffffULL;boundary.QuadPart=0;
    J250BootValue(L"BackendStep",1);
    b->Tables=MmAllocateContiguousMemorySpecifyCache(J250_VM_TABLE_BYTES,low,high,boundary,MmNonCached);
    b->Owners=ExAllocatePoolWithTag(NonPagedPoolNx,J250_VM_PAGES*sizeof(*b->Owners),BACKEND_TAG);
    b->Bindings=ExAllocatePoolWithTag(NonPagedPoolNx,
        (1u+J250_EXTRA_DRAWS)*J250_RENDER_MAX_JOB_REFS*sizeof(*b->Bindings),BACKEND_TAG);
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
#if defined(J250_WP81_RENDER) && defined(J250_WP81_TIMING)
    if(NT_SUCCESS(status)&&display->Handoff)
        J250RenderTrackPressure(b->Adapter,(volatile ULONG *)((volatile UCHAR *)display->Handoff+0xfe8),
            (volatile ULONG *)((volatile UCHAR *)display->Handoff+0x300));
#endif
    if(!NT_SUCCESS(status))goto fail;
    J250BootValue(L"BackendStep",8);
    status=StartWorker(b);
    if(!NT_SUCCESS(status))goto fail;
    InterlockedExchange(&b->Ready,TRUE);
    RtlZeroMemory(&rendering,sizeof(rendering));rendering.Context=b;rendering.Ready=Ready;
#ifdef J250_WP81_TIMING
    rendering.Profile=&b->profile;
#endif
    rendering.KickWorker=KickWorker;rendering.StopAndHalt=StopAndHalt;rendering.Restart=Restart;
#ifdef J250_WP81_RENDER
    rendering.PathRotation=PathRotation;
#endif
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
    BackendUnlock(b);
    if(b->TimerResolution){ExSetTimerResolution(0UL,FALSE);b->TimerResolution=FALSE;}
    ExFreePoolWithTag(b,BACKEND_TAG);return STATUS_SUCCESS;
}
