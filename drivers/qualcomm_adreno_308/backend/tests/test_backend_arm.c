/* SPDX-License-Identifier: MIT
 * Actual ARM backend, VM and SMMU instructions; GPU execution, NT services and
 * the separately tested KMD queue are explicit boundaries in this fixture.
 */
#include "../windows/j250_wddm_backend.c"

enum {
    CTL_PROBE_STATUS, CTL_PROBE_FLAGS, CTL_MAP_FAIL, CTL_THREAD_FAIL,
    CTL_JOIN_STATUS, CTL_MDL_FAIL, CTL_LOCKS, CTL_UNLOCKS,
    CTL_IO_MAPS, CTL_IO_UNMAPS, CTL_CACHE_CLEAN, CTL_CACHE_INVALIDATE,
    CTL_MUTEX_DEPTH, CTL_POOL_COUNT, CTL_POOL_FREE, CTL_MDL_COUNT,
    CTL_MDL_FREE, CTL_THREAD_COUNT, CTL_THREAD_CLOSE, CTL_STOP_AFTER_COMPLETE,
    CTL_COUNT
};
ULONG ModelControl[CTL_COUNT];
ULONG ModelRegisters[0x10000U/4U];
volatile ULONG ModelBoundaryCalls;
volatile int ModelBoundaryStatus=J250_GPU_HW_FAULT;
volatile ULONG ModelBoundaryArguments[5];
static ULONG Checks,CallbackErrors,LeaseHeld,ReleaseCount,Quiesces,Restarts,RawCalls;
VOID J250BootValue(PCWSTR name,NTSTATUS status) {(void)name;(void)status;}
VOID J250GpuReport(J250_DEVICE *d,ULONG stage,NTSTATUS status)
{(void)d;(void)stage;(void)status;}
/* This fixture exercises transfer and paging only. Never accept a draw here. */
int j250_gpu_custom_draw(struct j250_gpu *gpu,const struct j250_a3xx_textured_draw *draw,
                         int textured,uint32_t timeout)
{
    (void)gpu;(void)draw;(void)textured;(void)timeout;
    ++CallbackErrors;return J250_GPU_INVALID;
}
int j250_gpu_custom_pair(struct j250_gpu *gpu,const struct j250_a3xx_textured_draw *draw,
                         int textured,struct j250_a3xx_gmem_draw *next,uint32_t timeout)
{ (void)next;return j250_gpu_custom_draw(gpu,draw,textured,timeout); }
static ULONG FailQuiesce,FailRestart,FailRaw,FailDetach,FailSnapshot,FailAdapterDestroy;
static ULONG FailConfigure,FailLeaseRelease,Completed,SnapshotCalls,Queued;
static ULONGLONG ModelTime;
static __declspec(align(4096)) UCHAR OriginalTables[J250_GPU_TABLE_BYTES];
static __declspec(align(4096)) UCHAR CpuBytes[2][18U*PAGE_SIZE];
static uint32_t Pages[2][18];
static PMDL OsMdl[2];
static struct j250_gpu ModelGpu;
static struct j250_smmu ModelSmmu;
static J250_DEVICE Display;
static CM_RESOURCE_LIST Resources;
static J250_WDDM_BACKEND *Backend;
static J250_KMD_PAGING_OPS PagingOps;
static J250_KMD_RENDER_OPS RenderOps;
static J250_KMD_ALLOCATION_SNAPSHOT Snapshots[2];
static struct j250_render_job Job;
static J250_KMD_RENDER_WORK Work;
struct J250_RENDER_KMD_ADAPTER { ULONG Live; };
static struct J250_RENDER_KMD_ADAPTER Adapter;
#define T(x) do { ++Checks; if(!(x)) return __LINE__; } while(0)

/* The emulator replaces exactly these two physical/device-memory boundaries.
 * Their native default failure prevents an accidental success outside it. */
__declspec(noinline) VOID ModelRegisterMemory(PVOID cpu,const uint32_t *pages,ULONG count)
{
    ModelBoundaryArguments[0]=(ULONG)(ULONG_PTR)cpu;
    ModelBoundaryArguments[1]=(ULONG)(ULONG_PTR)pages;ModelBoundaryArguments[2]=count;
    ++ModelBoundaryCalls;
}
__declspec(noinline) int ModelDma(ULONG source,ULONG destination,ULONG bytes,ULONG fill,ULONG value)
{
    ModelBoundaryArguments[0]=source;ModelBoundaryArguments[1]=destination;
    ModelBoundaryArguments[2]=bytes;ModelBoundaryArguments[3]=fill;ModelBoundaryArguments[4]=value;
    return ModelBoundaryStatus;
}

static uint32_t MmuRead(void *p,uint32_t offset)
{
    UNREFERENCED_PARAMETER(p);
    if(offset>=sizeof(ModelRegisters)||(offset&3U)){++CallbackErrors;return MAXULONG;}
    if(FailDetach&&offset==0x8020U&&ModelRegisters[offset/4U]==J250_GPU_ARENA_BASE)
        return ModelRegisters[offset/4U]^PAGE_SIZE;
    return ModelRegisters[offset/4U];
}
static void MmuWrite(void *p,uint32_t offset,uint32_t value)
{
    UNREFERENCED_PARAMETER(p);
    if(offset>=sizeof(ModelRegisters)||(offset&3U)){++CallbackErrors;return;}
    if(!ModelGpu.dma_quiesced)++CallbackErrors;
    if(offset==0x8058U)ModelRegisters[offset/4U]&=~value;
    else ModelRegisters[offset/4U]=value;
}
static void MmuBarrier(void *p){UNREFERENCED_PARAMETER(p);J250MemoryBarrier();}
static uint64_t ModelNow(void *p){UNREFERENCED_PARAMETER(p);return ModelTime;}
static void ModelDelay(void *p,uint32_t us){UNREFERENCED_PARAMETER(p);ModelTime+=us;}
static void ModelSync(void *p,const void *tables,size_t bytes)
{UNREFERENCED_PARAMETER(p);if(tables!=OriginalTables||bytes!=sizeof(OriginalTables))++CallbackErrors;}
static int ModelQuiet(void *p)
{UNREFERENCED_PARAMETER(p);return ModelGpu.dma_quiesced&&!ModelGpu.submitted;}

NTSTATUS J250GpuLease(J250_DEVICE *d,J250_GPU_LEASE *lease)
{
    if(d!=&Display||!lease||LeaseHeld)return STATUS_DEVICE_BUSY;
    lease->Core=&ModelGpu;lease->Smmu=&ModelSmmu;lease->SavedConfig=ModelGpu.config;
    LeaseHeld=1U;return STATUS_SUCCESS;
}
NTSTATUS J250GpuReleaseLease(J250_DEVICE *d,J250_GPU_LEASE *lease)
{
    if(FailLeaseRelease)return STATUS_DEVICE_BUSY;
    if(d!=&Display||!LeaseHeld||lease->Core!=&ModelGpu||!ModelQuiet(NULL)||
       ModelSmmu.state!=J250_SMMU_BLOCKED||ModelRegisters[0x8020U/4U]!=J250_GPU_ARENA_BASE)
        return STATUS_DEVICE_HARDWARE_ERROR;
    ModelGpu.config=lease->SavedConfig;RtlZeroMemory(lease,sizeof(*lease));
    LeaseHeld=0U;++ReleaseCount;return STATUS_SUCCESS;
}
int j250_gpu_quiesce(struct j250_gpu *g,uint32_t timeout)
{
    ++Quiesces;
    if(g!=&ModelGpu||!timeout)return J250_GPU_INVALID;
    if(FailQuiesce){g->dma_quiesced=0U;g->state=J250_GPU_FAULT;return J250_GPU_TIMEOUT;}
    g->submitted=0U;g->dma_quiesced=1U;g->state=J250_GPU_QUIESCED;return J250_GPU_OK;
}
int j250_gpu_restart(struct j250_gpu *g,uint32_t timeout)
{
    ++Restarts;
    if(g!=&ModelGpu||!timeout||!g->dma_quiesced||g->submitted)return J250_GPU_NOT_READY;
    if(FailRestart){g->state=J250_GPU_FAULT;return J250_GPU_HW_FAULT;}
    g->dma_quiesced=0U;g->state=J250_GPU_READY;return J250_GPU_OK;
}
int j250_gpu_transfer_raw32(struct j250_gpu *g,const struct j250_gpu_copy *copy,
                          uint32_t fill,uint32_t color,uint32_t timeout)
{
    ULONG done,bytes,row;
    ++RawCalls;
    if(g!=&ModelGpu||!copy||!timeout||g->state!=J250_GPU_READY||g->dma_quiesced||
       g->submitted||!copy->height||copy->height>960U||(copy->height>32U&&(copy->height&7U))||copy->destination_bpp!=4U||!copy->width||copy->width>2047U||
       copy->height*copy->width>540U*960U)
        return J250_GPU_INVALID;
    if(FailRaw){g->submitted=1U;g->state=J250_GPU_FAULT;return J250_GPU_TIMEOUT;}
    bytes=copy->width*4U;
    if(copy->destination_pitch<bytes||copy->source_pitch<bytes)return J250_GPU_INVALID;
    for(row=0;row<copy->height;++row){
      done=0;
      while(done<bytes){
        uint32_t sp=0U,dp,access;ULONG chunk=bytes-done;int result;
        if(j250_vm_lookup(&Backend->Vm,copy->destination_gpu+row*copy->destination_pitch+done,&dp,&access)!=J250_VM_OK||access!=3U)
            return J250_GPU_HW_FAULT;
        if(!fill&&(j250_vm_lookup(&Backend->Vm,copy->source_gpu+row*copy->source_pitch+done,&sp,&access)!=J250_VM_OK||access!=3U))
            return J250_GPU_HW_FAULT;
        if(chunk>PAGE_SIZE-(dp&(PAGE_SIZE-1U)))chunk=PAGE_SIZE-(dp&(PAGE_SIZE-1U));
        if(!fill&&chunk>PAGE_SIZE-(sp&(PAGE_SIZE-1U)))chunk=PAGE_SIZE-(sp&(PAGE_SIZE-1U));
        result=ModelDma(sp,dp,chunk,fill,color);if(result)return result;done+=chunk;
    }
    }
    return J250_GPU_OK;
}

/* Protected probe/lock itself has separate genuine RT8.1 SEH tests. This
 * boundary supplies success/failure and MDL ownership variants to this model. */
NTSTATUS J250SafeProbeAndLockPages(PMDL mdl)
{
    if(ModelControl[CTL_PROBE_STATUS])return (NTSTATUS)ModelControl[CTL_PROBE_STATUS];
    MmProbeAndLockPages(mdl,KernelMode,IoModifyAccess);return STATUS_SUCCESS;
}

NTSTATUS J250RenderKmdCreateAdapter(const DXGKRNL_INTERFACE *dxgk,const J250_KMD_PAGING_OPS *ops,
                                   J250_RENDER_KMD_ADAPTER **out)
{
    if(dxgk!=&Display.Dxgk||Adapter.Live||!ops)return STATUS_INVALID_PARAMETER;
    Adapter.Live=1U;PagingOps=*ops;*out=&Adapter;return STATUS_SUCCESS;
}
NTSTATUS J250RenderKmdDestroyAdapter(J250_RENDER_KMD_ADAPTER *a)
{
    if(a!=&Adapter||!a->Live)return STATUS_INVALID_PARAMETER;
    if(FailAdapterDestroy)return STATUS_DEVICE_BUSY;
    a->Live=0U;return STATUS_SUCCESS;
}
VOID J250RenderKmdCollect(J250_RENDER_KMD_ADAPTER *a)
{if(a!=&Adapter)++CallbackErrors;}
NTSTATUS J250RenderKmdConfigureRendering(J250_RENDER_KMD_ADAPTER *a,const J250_KMD_RENDER_OPS *ops)
{
    if(a!=&Adapter||!a->Live||!ops||!ops->Ready(ops->Context))return STATUS_DEVICE_NOT_READY;
    if(FailConfigure)return STATUS_INSUFFICIENT_RESOURCES;
    RenderOps=*ops;return STATUS_SUCCESS;
}
NTSTATUS APIENTRY J250RenderResetFromTimeout(CONST HANDLE a)
{return a==&Adapter?RenderOps.StopAndHalt(RenderOps.Context):STATUS_INVALID_PARAMETER;}
NTSTATUS J250RenderKmdGetAllocationSnapshot(J250_RENDER_KMD_ADAPTER *a,ULONG packet,ULONG token,
                                          J250_KMD_ALLOCATION_SNAPSHOT *out)
{
    ULONG i;++SnapshotCalls;
    if(ModelControl[CTL_MUTEX_DEPTH])++CallbackErrors;
    if(FailSnapshot)return STATUS_INVALID_HANDLE;
    if(a!=&Adapter||packet!=Work.PacketToken)return STATUS_INVALID_PARAMETER;
    for(i=0U;i<2U;++i)if(Snapshots[i].CoreHandle==token){*out=Snapshots[i];return STATUS_SUCCESS;}
    return STATUS_INVALID_HANDLE;
}
NTSTATUS J250RenderKmdDequeue(J250_RENDER_KMD_ADAPTER *a,J250_KMD_RENDER_WORK *out)
{
    if(a!=&Adapter)return STATUS_INVALID_PARAMETER;
    if(!Queued)return STATUS_NO_MORE_ENTRIES;
    --Queued;*out=Work;return STATUS_SUCCESS;
}
NTSTATUS J250RenderKmdComplete(J250_RENDER_KMD_ADAPTER *a,ULONG token,ULONG epoch,NTSTATUS status)
{
    if(ModelControl[CTL_MUTEX_DEPTH])++CallbackErrors;
    if(a!=&Adapter||token!=Work.PacketToken||epoch!=Work.Epoch)return STATUS_INVALID_PARAMETER;
    if(NT_SUCCESS(status))++Completed;
    if(ModelControl[CTL_STOP_AFTER_COMPLETE])Backend->Stopping=TRUE;
    return status;
}

static VOID *APIENTRY GetHandleData(CONST DXGKARGCB_GETHANDLEDATA *q)
{UNREFERENCED_PARAMETER(q);return NULL;}
static NTSTATUS APIENTRY Synchronize(HANDLE h,PKSYNCHRONIZE_ROUTINE f,PVOID c,ULONG m,PBOOLEAN r)
{UNREFERENCED_PARAMETER(h);UNREFERENCED_PARAMETER(m);*r=f(c);return STATUS_SUCCESS;}
static VOID APIENTRY Notify(CONST HANDLE h,DXGKARGCB_NOTIFY_INTERRUPT_DATA *d)
{UNREFERENCED_PARAMETER(h);UNREFERENCED_PARAMETER(d);}
static BOOLEAN APIENTRY QueueDpc(HANDLE h){UNREFERENCED_PARAMETER(h);return TRUE;}
static VOID APIENTRY NotifyDpc(CONST HANDLE h){UNREFERENCED_PARAMETER(h);}

static ULONG Setup(VOID)
{
    struct j250_smmu_ops ops;
    struct j250_smmu_config config;
    RtlZeroMemory(&ModelGpu,sizeof(ModelGpu));RtlZeroMemory(&ModelSmmu,sizeof(ModelSmmu));
    RtlZeroMemory(&Display,sizeof(Display));RtlZeroMemory(&Resources,sizeof(Resources));
    RtlZeroMemory(&ops,sizeof(ops));RtlZeroMemory(&config,sizeof(config));
    RtlZeroMemory(ModelRegisters,sizeof(ModelRegisters));
    ModelRegisters[0x0020U/4U]=(1U<<30)|(1U<<26)|(1U<<9);
    ModelRegisters[0x0024U/4U]=(2U<<28)|1U;ModelRegisters[0x1000U/4U]=1U<<16;
    ModelGpu.state=J250_GPU_QUIESCED;ModelGpu.dma_quiesced=1U;ModelGpu.io.delay_us=ModelDelay;
    ModelGpu.config.chip_id=J250_GPU_CHIP_ID;
    ops.read32=MmuRead;ops.write32=MmuWrite;ops.barrier=MmuBarrier;ops.now_us=ModelNow;
    ops.delay_us=ModelDelay;ops.sync_tables=ModelSync;ops.gpu_quiesced=ModelQuiet;
    config.tables_cpu=OriginalTables;config.tables_physical=J250_GPU_ARENA_BASE;
    config.tables_bytes=sizeof(OriginalTables);config.secure_restore_confirmed=1U;
    config.framebuffer_physical=0xa8500000U;config.framebuffer_bytes=540U*960U*4U;
    T(j250_smmu_build(&ModelSmmu,&ops,&config)==J250_SMMU_OK);
    T(j250_smmu_attach(&ModelSmmu,1000U)==J250_SMMU_OK);
    ModelGpu.state=J250_GPU_READY;ModelGpu.dma_quiesced=0U;
    Display.Dxgk.DxgkCbGetHandleData=GetHandleData;Display.Dxgk.DxgkCbSynchronizeExecution=Synchronize;
    Display.Dxgk.DxgkCbNotifyInterrupt=Notify;Display.Dxgk.DxgkCbQueueDpc=QueueDpc;
    Display.Dxgk.DxgkCbNotifyDpc=NotifyDpc;
    Resources.Count=1U;Resources.List[0].PartialResourceList.Count=1U;
    Resources.List[0].PartialResourceList.PartialDescriptors[0].Type=CmResourceTypeInterrupt;
    Resources.List[0].PartialResourceList.PartialDescriptors[0].u.Interrupt.Vector=42U;
    return 0U;
}
static ULONG Start(VOID)
{
    ULONG result=Setup();if(result)return result;
    T(NT_SUCCESS(J250WddmBackendCreate(&Display,&Resources,&Backend)));
    T(Backend&&LeaseHeld&&Ready(Backend)&&Backend->Vm.state==J250_VM_ACTIVE);
    T(Backend->Lease.Core->config.region_count==1U&&Backend->Lease.Core->config.regions[0].gpu_address==J250_VM_BASE);
    return 0U;
}
static ULONG Allocate(ULONG index,ULONG count,ULONG token,ULONG virtualBase)
{
    ULONG i;J250_KMD_ALLOCATION_SNAPSHOT *s=&Snapshots[index];
    T(index<2U&&count&&count<=18U);
    for(i=0U;i<count;++i)Pages[index][i]=0x8e000000U+index*0x100000U+i*8192U;
    ModelRegisterMemory(CpuBytes[index],Pages[index],count);
    OsMdl[index]=IoAllocateMdl(CpuBytes[index],count*PAGE_SIZE,FALSE,FALSE,NULL);
    T(OsMdl[index]!=NULL);
    OsMdl[index]->MdlFlags|=MDL_PAGES_LOCKED|MDL_MAPPED_TO_SYSTEM_VA;
    OsMdl[index]->MappedSystemVa=CpuBytes[index];
    for(i=0U;i<count;++i)MmGetMdlPfnArray(OsMdl[index])[i]=Pages[index][i]/PAGE_SIZE;
    RtlZeroMemory(s,sizeof(*s));s->CoreHandle=token;s->GpuAddress=virtualBase;
    s->WriteAccess=1;
    s->ByteLength=count*PAGE_SIZE;s->ResidentPageCount=count;s->PhysicalPages=Pages[index];s->AddressSpace=&Backend->Vm;
    s->Description.kind=J250_RENDER_BUFFER;s->Description.byte_length=s->ByteLength;
    return 0U;
}
static ULONG Map(ULONG index)
{
    struct j250_vm *vm=NULL;PHYSICAL_ADDRESS dummy;int result;
    J250_KMD_ALLOCATION_SNAPSHOT *s=&Snapshots[index];dummy.QuadPart=0;
    T(NT_SUCCESS(PagingOps.Enter(PagingOps.Context,(HANDLE)1U,s->CoreHandle,OsMdl[index],0U,
        Pages[index],s->ResidentPageCount,FALSE,dummy,&vm)));
    T(vm==&Backend->Vm&&ModelGpu.dma_quiesced&&ModelControl[CTL_MUTEX_DEPTH]==1U);
    result=j250_vm_map(vm,s->GpuAddress,Pages[index],s->ResidentPageCount,s->CoreHandle,3U);
    T(result==J250_VM_OK);T(NT_SUCCESS(PagingOps.Leave(PagingOps.Context,vm,result)));
    T(FindPin(Backend,s->CoreHandle,0U)&&!ModelGpu.dma_quiesced&&!ModelControl[CTL_MUTEX_DEPTH]);
    return 0U;
}
static ULONG Unmap(ULONG index,ULONG physical)
{
    struct j250_vm *vm=NULL;PHYSICAL_ADDRESS dummy;int result;
    J250_KMD_ALLOCATION_SNAPSHOT *s=&Snapshots[index];dummy.QuadPart=physical;
    T(NT_SUCCESS(PagingOps.Enter(PagingOps.Context,(HANDLE)1U,s->CoreHandle,NULL,0U,
        Pages[index],s->ResidentPageCount,TRUE,dummy,&vm)));
    result=j250_vm_unmap_to_dummy(vm,s->GpuAddress,s->ResidentPageCount,s->CoreHandle,physical);
    T(result==J250_VM_OK);T(NT_SUCCESS(PagingOps.Leave(PagingOps.Context,vm,result)));
    T(!FindPin(Backend,s->CoreHandle,0U)&&FindPin(Backend,0U,physical));return 0U;
}
static VOID CloseOsMdls(VOID)
{
    ULONG i;for(i=0U;i<2U;++i)if(OsMdl[i]){IoFreeMdl(OsMdl[i]);OsMdl[i]=NULL;}
}
static VOID MakeWork(ULONG commands,ULONG references)
{
    ULONG i;RtlZeroMemory(&Job,sizeof(Job));RtlZeroMemory(&Work,sizeof(Work));
    Job.command_count=commands;Job.reference_count=references;
    for(i=0U;i<references;++i)Job.references[i]=Snapshots[i].CoreHandle;
    for(i=0U;i<commands;++i)Job.command[i].word[1]=J250_RENDER_COMMAND_BYTES;
    Work.Job=&Job;Work.PacketToken=17U;Work.Epoch=9U;Work.ContextId=3U;Work.SubmissionFenceId=7U;
}
ULONG J250BackendTestAssertions(VOID){return Checks;}

ULONG J250BackendTestLifecycle(VOID)
{
    ULONG result=Setup(),before;J250_WDDM_BACKEND *unused=(VOID *)1U;
    if(result)return result;
    Resources.List[0].PartialResourceList.PartialDescriptors[0].u.Interrupt.Vector=0U;
    T(J250WddmBackendCreate(&Display,&Resources,&unused)==STATUS_DEVICE_CONFIGURATION_ERROR&&unused==NULL);
    Resources.List[0].PartialResourceList.PartialDescriptors[0].u.Interrupt.Vector=42U;
    T(NT_SUCCESS(J250WddmBackendCreate(&Display,&Resources,&Backend)));
    T(Backend&&J250WddmBackendAdapter(Backend)==&Adapter&&Ready(Backend)&&LeaseHeld);
    T(ModelRegisters[0x8020U/4U]==Backend->Vm.root_physical&&Backend->Vm.root_physical!=J250_GPU_ARENA_BASE);
    MakeWork(0U,0U);Work.ContextSwitch=TRUE;Work.NullRendering=TRUE;Work.Job=NULL;before=Quiesces;
    T(NT_SUCCESS(RunWork(Backend,&Work))&&Quiesces==before+1U&&Backend->Vm.state==J250_VM_ACTIVE);
    T(!Backend->BindingCount&&ModelGpu.state==J250_GPU_READY&&!ModelGpu.dma_quiesced);
    before=Quiesces;Work.ContextSwitch=FALSE;
    T(NT_SUCCESS(RunWork(Backend,&Work))&&Quiesces==before&&RawCalls==0U);
    T(NT_SUCCESS(RenderOps.StopAndHalt(RenderOps.Context)));
    T(!Ready(Backend)&&Backend->Vm.state==J250_VM_BLOCKED&&ModelQuiet(NULL)&&!Backend->Thread);
    T(NT_SUCCESS(RenderOps.Restart(RenderOps.Context))&&Ready(Backend)&&Backend->Thread);
    T(NT_SUCCESS(J250WddmBackendDestroy(Backend)));Backend=NULL;
    T(!LeaseHeld&&ReleaseCount==1U&&!Adapter.Live&&ModelSmmu.state==J250_SMMU_BLOCKED&&Restarts>0U);
    T(ModelRegisters[0x8020U/4U]==J250_GPU_ARENA_BASE&&ModelControl[CTL_THREAD_COUNT]==2U);
    T(ModelControl[CTL_THREAD_CLOSE]==2U&&CallbackErrors==0U);return 0U;
}

ULONG J250BackendTestPins(VOID)
{
    ULONG result=Start(),before;uint32_t physical,access;
    struct j250_vm *vm=NULL;PHYSICAL_ADDRESS dummy;int r;
    if(result)return result;result=Allocate(0U,3U,101U,J250_VM_BASE);if(result)return result;
    result=Map(0U);if(result)return result;
    T(ModelControl[CTL_LOCKS]==1U&&ModelControl[CTL_UNLOCKS]==0U);
    T(FindPin(Backend,101U,0U)->Mdl!=OsMdl[0]&&FindPin(Backend,101U,0U)->OwnLocked);
    IoFreeMdl(OsMdl[0]);OsMdl[0]=NULL;T(FindPin(Backend,101U,0U)->Mdl->MdlFlags&MDL_PAGES_LOCKED);
    {
        J250_KMD_ALLOCATION_SNAPSHOT *s=&Backend->Bindings[0];
        Backend->BindingCount=1;s->CoreHandle=101;s->WriteAccess=TRUE;
        s->ByteLength=3*PAGE_SIZE;s->Description.height=96;s->Subresource[0].row_pitch=128;
        Job.command_count=2;Job.command[0].word[0]=J250_RENDER_CUSTOM_STATE;
        Job.command[0].word[2]=101;Job.command[0].word[15]=32;
        Job.command[1].word[0]=J250_RENDER_CUSTOM_DRAW;
        Job.command[1].word[4]=33u<<16;Job.command[1].word[5]=63u<<16;
        Work.Job=&Job;Work.ExtraCount=0U;
        PMDL part=TargetSpan(Backend,&Work);
        T(part&&MmGetMdlByteCount(part)==PAGE_SIZE);
        T(MmGetMdlVirtualAddress(part)==CpuBytes[0]+PAGE_SIZE);
        T(MmGetMdlPfnArray(part)[0]==MmGetMdlPfnArray(FindPin(Backend,101,0)->Mdl)[1]);
        IoFreeMdl(part);
        Job.command[1].word[5]=65u<<16;
        part=TargetSpan(Backend,&Work);
        T(part&&MmGetMdlByteCount(part)==2*PAGE_SIZE);
        IoFreeMdl(part);
        Job.command[1].word[5]=63u<<16;
        Job.command_count=3;Job.command[2].word[0]=J250_RENDER_CUSTOM_TEXTURE;
        Job.command[2].word[3]=101;T(!TargetSpan(Backend,&Work));
        s->SubresourceCount=1;s->Subresource[0].offset=0;s->Description.format=J250_RENDER_FORMAT_BGRA8;
        uint32_t copy[16]={J250_RENDER_COPY_TEXTURE2D,64,101,102,0,0,0,32,0,0,32,32};
        part=TransferSpan(Backend,s,copy);
        T(part&&MmGetMdlVirtualAddress(part)==CpuBytes[0]+PAGE_SIZE&&MmGetMdlByteCount(part)==PAGE_SIZE);
        IoFreeMdl(part);
        copy[3]=101;T(!TransferSpan(Backend,s,copy));
        copy[2]=102;copy[9]=95;T(!TransferSpan(Backend,s,copy));
        copy[9]=0;part=TransferSpan(Backend,s,copy);
        T(part&&MmGetMdlVirtualAddress(part)==CpuBytes[0]&&MmGetMdlByteCount(part)==PAGE_SIZE);
        IoFreeMdl(part);
        Backend->BindingCount=0;RtlZeroMemory(&Job,sizeof(Job));
    }
    result=Unmap(0U,0xa2000000U);if(result)return result;
    T(ModelControl[CTL_LOCKS]==2U&&ModelControl[CTL_UNLOCKS]==1U&&Backend->DummyCount==1U);
    T(j250_vm_lookup(&Backend->Vm,J250_VM_BASE+PAGE_SIZE,&physical,&access)==J250_VM_OK&&physical==0xa2000000U);
    result=Allocate(1U,3U,202U,J250_VM_BASE);if(result)return result;
    result=Map(1U);if(result)return result;
    T(Backend->DummyCount==1U&&FindPin(Backend,0U,0xa2000000U));
    result=Unmap(1U,0xa2000000U);if(result)return result;
    T(ModelControl[CTL_LOCKS]==3U&&ModelControl[CTL_UNLOCKS]==2U&&Backend->DummyCount==1U);
    /* A second live mapping may not overwrite another allocation's pages.
     * Failed transactional preflight drops only its newly acquired pin. */
    result=Map(1U);if(result)return result;
    result=Allocate(0U,3U,101U,J250_VM_BASE);if(result)return result;dummy.QuadPart=0U;
    before=ModelControl[CTL_UNLOCKS];
    T(NT_SUCCESS(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],3U,FALSE,dummy,&vm)));
    r=j250_vm_map(vm,J250_VM_BASE,Pages[0],3U,101U,3U);T(r==J250_VM_COLLISION);
    T(NT_SUCCESS(PagingLeave(Backend,vm,r))&&!FindPin(Backend,101U,0U)&&FindPin(Backend,202U,0U));
    T(ModelControl[CTL_UNLOCKS]==before+1U&&Backend->DummyCount==1U);
    CloseOsMdls();T(NT_SUCCESS(J250WddmBackendDestroy(Backend)));Backend=NULL;
    T(ModelControl[CTL_LOCKS]==ModelControl[CTL_UNLOCKS]);
    T(ModelControl[CTL_IO_MAPS]==1U&&ModelControl[CTL_IO_UNMAPS]==1U&&CallbackErrors==0U);return 0U;
}

ULONG J250BackendTestTransfers(VOID)
{
    ULONG result=Start(),i,j,before;uint32_t *c;
    if(result)return result;result=Allocate(0U,18U,101U,J250_VM_BASE);if(result)return result;
    result=Allocate(1U,18U,202U,J250_VM_BASE+0x20000U);if(result)return result;
    result=Map(0U);if(result)return result;result=Map(1U);if(result)return result;
    for(i=0U;i<sizeof(CpuBytes[0]);++i){CpuBytes[0][i]=(UCHAR)(i*37U+(i>>8));CpuBytes[1][i]=0x6dU;}
    Snapshots[0].WriteAccess=0;
    MakeWork(1U,2U);c=Job.command[0].word;c[0]=J250_RENDER_COPY_BUFFER;c[2]=101U;c[3]=202U;c[6]=70003U;
    T(NT_SUCCESS(RunWork(Backend,&Work))&&RawCalls==2U&&Backend->GpuBytes==69984U&&Backend->CpuBytes==19U);
    for(i=0U;i<70003U;++i)T(CpuBytes[1][i]==CpuBytes[0][i]);
    T(CpuBytes[1][70003U]==0x6dU);
    Snapshots[0].WriteAccess=1;
    /* Mixed commands require invalidating GPU writes before the CPU reads,
     * and cleaning CPU writes before the next GPU command consumes them. */
    MakeWork(3U,2U);c=Job.command[0].word;c[0]=J250_RENDER_FILL_BUFFER;c[2]=202U;c[3]=100U;c[4]=64U;c[5]=0x80402010U;
    c=Job.command[1].word;c[0]=J250_RENDER_COPY_BUFFER;c[2]=202U;c[3]=101U;c[4]=101U;c[5]=301U;c[6]=13U;
    c=Job.command[2].word;c[0]=J250_RENDER_COPY_BUFFER;c[2]=101U;c[3]=202U;c[4]=300U;c[5]=400U;c[6]=32U;
    before=RawCalls;T(NT_SUCCESS(RunWork(Backend,&Work))&&RawCalls==before+2U&&Backend->CpuBytes==32U);
    for(i=0U;i<13U;++i)T(CpuBytes[0][301U+i]==(UCHAR)(0x80402010U>>(8U*((1U+i)&3U))));
    for(i=0U;i<32U;++i)T(CpuBytes[1][400U+i]==CpuBytes[0][300U+i]);
    T(CpuBytes[0][300U]==(UCHAR)(300U*37U+(300U>>8)));
    /* R16 rectangle clear and copy preserve padding and perform no accidental
     * opaque-alpha or four-byte pixel conversion. */
    for(j=0U;j<2U;++j){Snapshots[j].Description.kind=J250_RENDER_TEXTURE2D;Snapshots[j].Description.format=J250_RENDER_FORMAT_R16;
        Snapshots[j].SubresourceCount=1U;Snapshots[j].Subresource[0]=(struct j250_render_subresource){64U,192U,64U,9U,3U};}
    RtlFillMemory(CpuBytes[0]+64U,192U,0x55U);RtlFillMemory(CpuBytes[1]+64U,192U,0xaaU);
    MakeWork(2U,2U);c=Job.command[0].word;c[0]=J250_RENDER_CLEAR_TEXTURE2D;c[2]=101U;c[4]=2U;c[5]=1U;c[6]=5U;c[7]=2U;c[8]=0x0000beefU;
    c=Job.command[1].word;c[0]=J250_RENDER_COPY_TEXTURE2D;c[2]=101U;c[3]=202U;c[6]=2U;c[7]=1U;c[8]=1U;c[9]=0U;c[10]=5U;c[11]=2U;
    before=RawCalls;T(NT_SUCCESS(RunWork(Backend,&Work))&&RawCalls==before);
    for(j=0U;j<3U;++j)for(i=0U;i<64U;++i){
        UCHAR expected=j>=1U&&i>=4U&&i<14U?(i&1U?0xbeU:0xefU):0x55U;
        T(CpuBytes[0][64U+j*64U+i]==expected);
        expected=j<2U&&i>=2U&&i<12U?(i&1U?0xbeU:0xefU):0xaaU;
        T(CpuBytes[1][64U+j*64U+i]==expected);
    }
    /* 73 rows split into 72 and one tail row. Different pitches,
     * nonzero origins and sentinels catch writes outside either surface. */
    Snapshots[0].Description.format=Snapshots[1].Description.format=J250_RENDER_FORMAT_BGRA8;
    Snapshots[0].Subresource[0]=(struct j250_render_subresource){64U,9728U,128U,30U,76U};
    Snapshots[1].Subresource[0]=(struct j250_render_subresource){128U,14592U,192U,44U,76U};
    RtlFillMemory(CpuBytes[0],10000U,0x31U);RtlFillMemory(CpuBytes[1],15000U,0x82U);
    MakeWork(2U,2U);c=Job.command[0].word;c[0]=J250_RENDER_CLEAR_TEXTURE2D;
    c[2]=101U;c[4]=3;c[5]=2;c[6]=16;c[7]=73;c[8]=0x12345678;
    c=Job.command[1].word;c[0]=J250_RENDER_COPY_TEXTURE2D;c[2]=101U;c[3]=202U;
    c[6]=3;c[7]=2;c[8]=5;c[9]=1;c[10]=16;c[11]=73;
    before=RawCalls;T(NT_SUCCESS(RunWork(Backend,&Work))&&RawCalls==before+4);
    for(i=0;i<10000U;i++){
        ULONG off=i-64U;
        T(CpuBytes[0][i]==(i>=64U&&off/128U>=2U&&off/128U<75U&&off%128U>=12U&&off%128U<76U?
            (UCHAR)(0x12345678U>>(8U*(i&3U))):0x31U));
    }
    for(i=0;i<15000U;i++){
        ULONG off=i-128U;
        T(CpuBytes[1][i]==(i>=128U&&off/192U>=1U&&off/192U<74U&&off%192U>=20U&&off%192U<84U?
            (UCHAR)(0x12345678U>>(8U*(i&3U))):0x82U));
    }
    /* Run the actual worker instructions through modeled KMD dequeue/complete
     * and prove that completion runs outside the GPU mutex. */
    MakeWork(0U,0U);Work.Job=NULL;Work.ContextSwitch=TRUE;Queued=1U;
    ModelControl[CTL_STOP_AFTER_COMPLETE]=1U;Worker(Backend);
    T(SnapshotCalls>0U&&!Queued&&Completed==1U&&Backend->Stopping&&CallbackErrors==0U);
    CloseOsMdls();T(NT_SUCCESS(J250WddmBackendDestroy(Backend)));Backend=NULL;
    T(ModelControl[CTL_LOCKS]==ModelControl[CTL_UNLOCKS]&&CallbackErrors==0U);return 0U;
}

ULONG J250BackendTestFailures(ULONG mode)
{
    ULONG result=Start(),before,locked;struct j250_vm *vm=NULL;PHYSICAL_ADDRESS dummy;int r;
    if(result)return result;dummy.QuadPart=0;
    if(mode==0U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;
        before=ModelControl[CTL_UNLOCKS];ModelControl[CTL_PROBE_STATUS]=STATUS_ACCESS_VIOLATION;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_ACCESS_VIOLATION);
        T(!vm&&!FindPin(Backend,101U,0U)&&ModelControl[CTL_UNLOCKS]==before);
        ModelControl[CTL_PROBE_STATUS]=0U;
        ModelControl[CTL_PROBE_FLAGS]=MDL_PAGES_LOCKED|MDL_IO_SPACE;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_NOT_SUPPORTED);
        T(!vm&&!FindPin(Backend,101U,0U)&&ModelControl[CTL_UNLOCKS]==before+1U);
        before=ModelControl[CTL_UNLOCKS];ModelControl[CTL_PROBE_FLAGS]=MDL_SOURCE_IS_NONPAGED_POOL|MDL_PAGES_LOCKED;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_NOT_SUPPORTED);
        T(ModelControl[CTL_UNLOCKS]==before);
        ModelControl[CTL_PROBE_FLAGS]=MDL_PARTIAL|MDL_PAGES_LOCKED;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_NOT_SUPPORTED);
        T(ModelControl[CTL_UNLOCKS]==before);ModelControl[CTL_PROBE_FLAGS]=0U;
        Pages[0][1]^=PAGE_SIZE;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_INVALID_PARAMETER);
        T(ModelControl[CTL_UNLOCKS]==before+1U&&!FindPin(Backend,101U,0U));Pages[0][1]^=PAGE_SIZE;
        ModelControl[CTL_MAP_FAIL]=1U;
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_INSUFFICIENT_RESOURCES);
        T(ModelControl[CTL_UNLOCKS]==before+2U);ModelControl[CTL_MAP_FAIL]=0U;
        result=Map(0U);if(result)return result;
    }else if(mode==1U){
        ModelControl[CTL_JOIN_STATUS]=STATUS_TIMEOUT;before=Quiesces;
        T(J250WddmBackendDestroy(Backend)==STATUS_IO_TIMEOUT&&Backend->Thread&&LeaseHeld);
        T(Quiesces==before&&Backend->Tables&&Adapter.Live);
        ModelControl[CTL_JOIN_STATUS]=STATUS_ALERTED;
        T(J250WddmBackendDestroy(Backend)==STATUS_UNSUCCESSFUL&&Backend->Thread&&LeaseHeld);
        T(Quiesces==before&&Backend->Tables&&Adapter.Live);
        ModelControl[CTL_JOIN_STATUS]=0U;
    }else if(mode==2U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;
        FailQuiesce=1U;before=ModelControl[CTL_UNLOCKS];
        T(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)==STATUS_IO_TIMEOUT);
        T(!vm&&FindPin(Backend,101U,0U)&&!Ready(Backend)&&ModelControl[CTL_UNLOCKS]==before);
        T(J250WddmBackendDestroy(Backend)==STATUS_IO_TIMEOUT&&LeaseHeld&&Backend->Tables);
        FailQuiesce=0U;
    }else if(mode==3U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;
        T(NT_SUCCESS(PagingEnter(Backend,NULL,101U,OsMdl[0],0U,Pages[0],2U,FALSE,dummy,&vm)));
        r=j250_vm_map(vm,J250_VM_BASE,Pages[0],2U,101U,3U);T(r==J250_VM_OK);
        FailRestart=1U;before=ModelControl[CTL_UNLOCKS];
        T(PagingLeave(Backend,vm,r)==STATUS_DEVICE_HARDWARE_ERROR&&!Ready(Backend));
        T(FindPin(Backend,101U,0U)&&ModelControl[CTL_UNLOCKS]==before&&ModelGpu.dma_quiesced);
        FailRestart=0U;
    }else if(mode==4U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;result=Map(0U);if(result)return result;
        MakeWork(1U,1U);Job.command[0].word[0]=J250_RENDER_FILL_BUFFER;Job.command[0].word[2]=101U;
        Job.command[0].word[4]=64U;Job.command[0].word[5]=0x01020304U;
        FailRaw=1U;before=ModelControl[CTL_UNLOCKS];
        T(RunWork(Backend,&Work)==STATUS_IO_TIMEOUT&&RawCalls==1U&&Backend->CpuBytes==0U);
        T(ModelGpu.submitted&&!Ready(Backend)&&FindPin(Backend,101U,0U)&&ModelControl[CTL_UNLOCKS]==before);
        FailRaw=0U;
    }else if(mode==5U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;result=Map(0U);if(result)return result;
        result=Unmap(0U,0xa2000000U);if(result)return result;CloseOsMdls();
        FailDetach=1U;locked=ModelControl[CTL_LOCKS]-ModelControl[CTL_UNLOCKS];
        T(J250WddmBackendDestroy(Backend)==STATUS_DEVICE_HARDWARE_ERROR&&ModelSmmu.state==J250_SMMU_POISONED);
        T(Backend->Tables&&LeaseHeld&&!Adapter.Live&&FindPin(Backend,0U,0xa2000000U));
        FailDetach=0U;
        T(J250WddmBackendDestroy(Backend)==STATUS_DEVICE_HARDWARE_ERROR);
        T(LeaseHeld&&Backend->Tables&&ModelControl[CTL_LOCKS]-ModelControl[CTL_UNLOCKS]==locked);
        T(ReleaseCount==0U&&ModelControl[CTL_IO_UNMAPS]==0U&&CallbackErrors==0U);return 0U;
    }else if(mode==6U){
        FailAdapterDestroy=1U;T(J250WddmBackendDestroy(Backend)==STATUS_DEVICE_BUSY);
        T(Backend->Tables&&LeaseHeld&&Adapter.Live&&ModelSmmu.state==J250_SMMU_ATTACHED);
        FailAdapterDestroy=0U;
    }else if(mode==7U){
        FailLeaseRelease=1U;T(J250WddmBackendDestroy(Backend)==STATUS_DEVICE_BUSY);
        T(Backend->Tables&&LeaseHeld&&!Adapter.Live&&ModelSmmu.state==J250_SMMU_BLOCKED);
        FailLeaseRelease=0U;
    }else if(mode==8U){
        result=Allocate(0U,2U,101U,J250_VM_BASE);if(result)return result;result=Map(0U);if(result)return result;
        MakeWork(1U,1U);Job.command[0].word[0]=J250_RENDER_FILL_BUFFER;Job.command[0].word[2]=101U;
        Job.command[0].word[4]=4U;Snapshots[0].PhysicalPages=Pages[1];
        T(RunWork(Backend,&Work)==STATUS_DEVICE_CONFIGURATION_ERROR&&RawCalls==0U&&Backend->CpuBytes==0U);
        T(!Ready(Backend)&&FindPin(Backend,101U,0U));
    }else return __LINE__;
    CloseOsMdls();T(NT_SUCCESS(J250WddmBackendDestroy(Backend)));Backend=NULL;
    T(!LeaseHeld&&ReleaseCount==1U&&CallbackErrors==0U);
    T(ModelControl[CTL_LOCKS]==ModelControl[CTL_UNLOCKS]);return 0U;
}


/* Standalone paging model has no KMD object manager or raster device.
 * The integrated test links both implementations and exercises both DDIs. */
NTSTATUS J250RenderSelectPrimary(J250_RENDER_KMD_ADAPTER *a,CONST DXGKARG_SETVIDPNSOURCEADDRESS *q,
                                 J250_PRIMARY_BIND bind,PVOID context)
{ (void)a;(void)q;(void)bind;(void)context;return STATUS_NOT_SUPPORTED; }
NTSTATUS J250ScheduledDraw(J250_DEVICE *d,const J250_KMD_ALLOCATION_SNAPSHOT *t,
                            const J250_KMD_ALLOCATION_SNAPSHOT *src,
                            const struct j250_render_command *v,ULONG n)
{ (void)src;(void)d;(void)t;(void)v;(void)n;return STATUS_NOT_SUPPORTED; }
