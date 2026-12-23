/* SPDX-License-Identifier: MIT
 * Actual ARM KMD + backend + VM + SMMU instructions in one focused integration.
 * Reuses the MIT backend fixture physical-memory model; GPU and NT services are
 * explicit boundaries. The real queue, snapshots and lifetime DDIs are linked.
 */
#include "../../backend/windows/j250_wddm_backend.c"
#include "../../backend/windows/j250_wddm_dispatch.c"
#include "../../project/windows/driver/src/j250_scan.c"
#include "../../project/windows/driver/src/j250_vsync.c"
static ULONG VsyncNotified;
static DRIVER_INITIALIZATION_DATA Routed;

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
static ULONG Checks,CallbackErrors,Quiesces,Restarts,RawCalls;
VOID J250BootValue(PCWSTR name,NTSTATUS status) {(void)name;(void)status;}
static ULONG FailQuiesce,FailRestart,FailRaw,FailDetach;
static ULONG Completed,Faulted,LastFence,StopAtFence;
ULONG ModelBackendMutex;
static ULONGLONG ModelTime;
static __declspec(align(4096)) UCHAR OriginalTables[J250_GPU_TABLE_BYTES];
static __declspec(align(4096)) UCHAR CpuBytes[2][18U*PAGE_SIZE];
static uint32_t Pages[2][18];
static PMDL OsMdl[2];
#define Barrier ModelDisplayBarrier
#include "../../project/windows/driver/src/j250_gpu_windows.c"
#undef Barrier
static J250_GPU_WINDOWS DisplayGpu;
#define ModelGpu DisplayGpu.Core
#define ModelSmmu DisplayGpu.Smmu
#define LeaseHeld DisplayGpu.RenderLeased
static ULONG DisplayCopies;
static UCHAR ScratchBytes[0x15000],CsrBytes[0x44];
static J250_DRAW Triangle;
static J250_DRAW_BATCH Group;
static ULONG ExpectedCount;
static UCHAR UploadBytes[0x4000+J250_MAX_VERTICES*32],BackingBytes[8*540*4],SourceBytes[8*540*4];
static J250_DEVICE Display;
static CM_RESOURCE_LIST Resources;
static J250_WDDM_BACKEND *Backend;
static J250_RENDER_KMD_ADAPTER *Adapter;
static HANDLE Device,Context,Allocations[2],Opened[2];
static ULONG Resident[2]={17U,49U};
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

int j250_gpu_raster_triangle(struct j250_gpu *g,const struct j250_gpu_raster *draw,uint32_t timeout)
{
    if(draw->destination_gpu==J250_VM_BASE+Resident[1]*PAGE_SIZE){
        if(g!=&ModelGpu||!timeout||!DisplayGpu.Busy||!LeaseHeld||!ModelControl[CTL_MUTEX_DEPTH]||
           ModelRegisters[0x8020U/4U]!=Backend->Vm.root_physical||g->submitted||g->dma_quiesced||
           draw->width!=64||draw->height!=32||draw->destination_pitch!=256||
           draw->vertex_count!=3||*(ULONG*)(UploadBytes+0x4000+12)!=0x3f800000)return J250_GPU_INVALID;
        uint32_t dp,access;
        if(j250_vm_lookup(&Backend->Vm,draw->destination_gpu,&dp,&access)!=J250_VM_OK||access!=3U)
            return J250_GPU_HW_FAULT;
        return ModelDma(0,dp,4,1,0xff654321);
    }
    if(g!=&ModelGpu||!timeout||!DisplayGpu.Busy||!LeaseHeld||!ModelControl[CTL_MUTEX_DEPTH]||
       ModelRegisters[0x8020U/4U]!=Backend->Vm.root_physical||g->submitted||g->dma_quiesced||
       draw->destination_gpu!=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET+0x10000U||
       draw->vertex_count!=ExpectedCount)return J250_GPU_INVALID;
    *(ULONG *)(ScratchBytes+0x10000)=0xff112233;
    return J250_GPU_OK;
}
int j250_gpu_raster_texture(struct j250_gpu *g,const struct j250_gpu_raster *draw,
    const struct j250_gpu_texture *tex,uint32_t timeout)
{
    uint32_t sp,dp,access;
    if(g!=&ModelGpu||!timeout||!LeaseHeld||!ModelControl[CTL_MUTEX_DEPTH]||
       tex->address!=J250_VM_BASE+Resident[0]*PAGE_SIZE||tex->sampler!=39||draw->blend!=1||draw->cull!=4||
       !draw->clip||draw->left!=6||draw->top!=2||draw->right!=27||draw->bottom!=11||
       tex->width!=64||tex->height!=32||tex->pitch!=256||tex->bytes!=8192||
       draw->destination_gpu!=J250_VM_BASE+Resident[1]*PAGE_SIZE||draw->vertex_count!=3||
       *(ULONG*)(UploadBytes+0x4000+48+32)!=0x3f000000)return J250_GPU_INVALID;
    if(j250_vm_lookup(&Backend->Vm,tex->address,&sp,&access)!=J250_VM_OK||
       j250_vm_lookup(&Backend->Vm,draw->destination_gpu,&dp,&access)!=J250_VM_OK)
       return J250_GPU_HW_FAULT;
    return ModelDma(sp,dp,4,0,0);
}
/* Route the current draw descriptor to the same modeled GPU boundary. */
int j250_gpu_custom_draw(struct j250_gpu *g,const struct j250_a3xx_textured_draw *full,
                         int textured,uint32_t timeout)
{
    const struct j250_a3xx_draw *d=&full->draw;
    struct j250_gpu_raster draw={d->target_address,d->pitch,d->width,d->height,
        d->vertex_address,d->vertex_count,d->blend,d->cull,d->clip,d->left,d->top,
        d->right,d->bottom,d->color_layout};
    if(d->custom_shaders || full->tex_count>1U)return J250_GPU_INVALID;
    if(!textured)return j250_gpu_raster_triangle(g,&draw,timeout);
    struct j250_gpu_texture tex={full->texture_address,full->texture_bytes,full->texture_width,
        full->texture_height,full->texture_pitch,full->min_filter|(full->mag_filter<<1)|
        (full->address_u<<2)|(full->address_v<<4),full->texture_layout};
    return j250_gpu_raster_texture(g,&draw,&tex,timeout);
}
static ULONG InterleavedDraw(void)
{
    DXGKARG_ESCAPE request;
    ULONG i,prior=DisplayGpu.DrawSerial;
    RtlZeroMemory(&request,sizeof(request));
    request.pPrivateDriverData=&Triangle;request.PrivateDriverDataSize=sizeof(Triangle);
    ExpectedCount=3;Triangle.magic=J250_DRAW_MAGIC;Triangle.background=0xff665544;
    for(i=0;i<3;i++)Triangle.vertices[i*8+3]=0x3f800000;
    T(NT_SUCCESS(J250DrawEscape(&Display,&request)));
    T(Triangle.result==J250_DRAW_COMPLETE&&Triangle.fence==prior+1);
    T(Triangle.pixels[0]==0xff332211&&Triangle.pixels[4095]==Triangle.background);
    request.pPrivateDriverData=&Group;request.PrivateDriverDataSize=sizeof(Group);
    Group.frame=Triangle;Group.frame.magic=J250_BATCH_MAGIC;
    Group.count=J250_MAX_VERTICES+3;
    T(J250DrawEscape(&Display,&request)==STATUS_INVALID_PARAMETER);
    Group.count=4;
    T(J250DrawEscape(&Display,&request)==STATUS_INVALID_PARAMETER);
    Group.count=J250_MAX_VERTICES;
    for(i=0;i<J250_MAX_VERTICES-3;i++)Group.extra[i*8+3]=0x3f800000;
    Group.extra[RTL_NUMBER_OF(Group.extra)-1]=0x7fc00000;
    T(J250DrawEscape(&Display,&request)==STATUS_INVALID_PARAMETER);
    T(DisplayGpu.DrawSerial==prior+1 && Ready(Backend));
    Group.extra[RTL_NUMBER_OF(Group.extra)-1]=0x3f800000;
    ExpectedCount=Group.count;
    T(NT_SUCCESS(J250DrawEscape(&Display,&request)));
    T(Group.frame.fence==prior+2 && DisplayGpu.DrawWord==J250_MAX_VERTICES);
    T(Ready(Backend)&&LeaseHeld&&DisplayGpu.Busy&&!ModelControl[CTL_MUTEX_DEPTH]);
    return 0;
}
int j250_gpu_copy(struct j250_gpu *g,const struct j250_gpu_copy *c,uint32_t timeout)
{
    if(g!=&ModelGpu||!timeout||!DisplayGpu.Busy||g->state!=J250_GPU_READY||
       g->submitted||g->dma_quiesced||c->source_gpu!=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET||
       c->destination_gpu!=0xa8500000u||c->width!=4||c->height!=8||
       UploadBytes[0]!=SourceBytes[0]||
       (LeaseHeld&&(!ModelControl[CTL_MUTEX_DEPTH]||!Ready(Backend)||
       ModelRegisters[0x8020U/4U]!=Backend->Vm.root_physical)))return J250_GPU_INVALID;
    ++DisplayCopies;return J250_GPU_OK;
}
static ULONG DesktopFrame(BOOLEAN shared)
{
    RECT dirty={0,0,4,8};
    NTSTATUS status;
    ULONG prior=DisplayCopies;
    DisplayGpu.BackingValid=TRUE;Display.NeedsFullPresent=FALSE;
    ++SourceBytes[0];
    ExAcquireFastMutex(&Display.PresentMutex);
    J250_GPU_PRESENT_RESULT result=J250GpuPresent(&Display,540,960,2160,0,NULL,0,&dirty,1,&status);
    ExReleaseFastMutex(&Display.PresentMutex);
    T(result==J250_GPU_PRESENT_COMPLETE);
    T(NT_SUCCESS(status)&&DisplayCopies==prior+1&&DisplayGpu.Busy==shared);
    T(!ModelControl[CTL_MUTEX_DEPTH]&&J250GpuCpuAccessSafe(&Display)==!shared);
    return 0;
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
       g->submitted||!copy->height||copy->height>64U||(copy->height>32U&&(copy->height&7U))||copy->destination_bpp!=4U||!copy->width||copy->width>2047U)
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

NTSTATUS J250SafeCopyCommand(PVOID dst,CONST VOID *src,SIZE_T bytes)
{
    if(!dst||!src||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_ACCESS_VIOLATION;
    RtlCopyMemory(dst,src,bytes);return STATUS_SUCCESS;
}
static VOID *APIENTRY GetHandleData(CONST DXGKARGCB_GETHANDLEDATA *q)
{
    if(!q||q->Type!=DXGK_HANDLE_ALLOCATION||q->Flags.Value||q->hObject<100U||q->hObject>=102U)return NULL;
    return Allocations[q->hObject-100U];
}
static NTSTATUS APIENTRY Synchronize(HANDLE h,PKSYNCHRONIZE_ROUTINE f,PVOID c,ULONG m,PBOOLEAN r)
{
    KIRQL old;UNREFERENCED_PARAMETER(h);
    if(m||KeGetCurrentIrql()>DISPATCH_LEVEL)++CallbackErrors;
    KeRaiseIrql(3U,&old);*r=f(c);KeLowerIrql(old);return STATUS_SUCCESS;
}
static VOID APIENTRY Notify(CONST HANDLE h,DXGKARGCB_NOTIFY_INTERRUPT_DATA *d)
{
    UNREFERENCED_PARAMETER(h);
    if(KeGetCurrentIrql()!=3U||ModelControl[CTL_MUTEX_DEPTH])++CallbackErrors;
    if(d->InterruptType==DXGK_INTERRUPT_CRTC_VSYNC){
        if(d->CrtcVsync.VidPnTargetId||d->CrtcVsync.PhysicalAddress.QuadPart!=0xa8500000u)++CallbackErrors;
        ++VsyncNotified;
    }else if(d->InterruptType==DXGK_INTERRUPT_DMA_COMPLETED){
        ++Completed;LastFence=d->DmaCompleted.SubmissionFenceId;
        if(LastFence==StopAtFence)Backend->Stopping=TRUE;
    }else if(d->InterruptType==DXGK_INTERRUPT_DMA_FAULTED){
        ++Faulted;if(NT_SUCCESS(d->DmaFaulted.Status))++CallbackErrors;
    }else ++CallbackErrors;
}
static BOOLEAN APIENTRY QueueDpc(HANDLE h)
{UNREFERENCED_PARAMETER(h);if(KeGetCurrentIrql()!=3U)++CallbackErrors;return TRUE;}
static VOID APIENTRY NotifyDpc(CONST HANDLE h)
{UNREFERENCED_PARAMETER(h);if(KeGetCurrentIrql()!=DISPATCH_LEVEL)++CallbackErrors;}

static ULONG Setup(VOID)
{
    struct j250_smmu_ops ops;
    struct j250_smmu_config config;
    DXGKARG_CREATEDEVICE device;
    DXGKARG_CREATECONTEXT context;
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
    Display.Gpu=&DisplayGpu;Display.Started=Display.Owned=TRUE;
    Display.MonitorPower=Display.AdapterPower=PowerDeviceD0;
    Display.Snapshot.FramebufferAddress=0xa8500000u;Display.Snapshot.Pitch=2160;
    Display.BytesPerPixel=4;Display.SourceStaging=SourceBytes;
    DisplayGpu.Backing=BackingBytes;DisplayGpu.Upload=UploadBytes;
    DisplayGpu.Enabled=DisplayGpu.HardwareTouched=TRUE;
    DisplayGpu.SelfTestMask=63;DisplayGpu.Csr=CsrBytes;DisplayGpu.Scratch=ScratchBytes;
    Display.Dxgk.Size=sizeof(Display.Dxgk);Display.Dxgk.Version=DXGKDDI_INTERFACE_VERSION;
    Display.Dxgk.DxgkCbGetHandleData=GetHandleData;Display.Dxgk.DxgkCbSynchronizeExecution=Synchronize;
    Display.Dxgk.DxgkCbNotifyInterrupt=Notify;Display.Dxgk.DxgkCbQueueDpc=QueueDpc;
    Display.Dxgk.DxgkCbNotifyDpc=NotifyDpc;
    Resources.Count=1U;Resources.List[0].PartialResourceList.Count=1U;
    Resources.List[0].PartialResourceList.PartialDescriptors[0].Type=CmResourceTypeInterrupt;
    Resources.List[0].PartialResourceList.PartialDescriptors[0].u.Interrupt.Vector=42U;
    {
        static ULONG irq[3];
        KIRQL old;
        irq[0]=0x20U;Display.PanelIrq=irq;
        T(J250ControlInterrupt(&Display,DXGK_INTERRUPT_DMA_COMPLETED,TRUE)==STATUS_NOT_SUPPORTED);
        T(NT_SUCCESS(J250ControlInterrupt(&Display,DXGK_INTERRUPT_DISPLAYONLY_VSYNC,TRUE)));
        T(Display.VsyncOn&&irq[0]==0x08000020U&&irq[2]==0x08000000U);
        irq[2]=0;irq[1]=0x20U;
        KeRaiseIrql(3,&old);
        T(!J250InterruptRoutine(&Display,0)&&!irq[2]);
        irq[1]|=0x08000000U;
        T(J250InterruptRoutine(&Display,0)&&irq[2]==0x08000000U&&VsyncNotified==1);
        KeLowerIrql(old);
        KeRaiseIrql(DISPATCH_LEVEL,&old);J250DpcRoutine(&Display);KeLowerIrql(old);
        T(Display.VsyncDpcs==1&&Display.VsyncCount==1);
        T(NT_SUCCESS(J250ControlInterrupt(&Display,DXGK_INTERRUPT_DISPLAYONLY_VSYNC,FALSE)));
        T(!Display.VsyncOn&&irq[0]==0x20U&&!J250InterruptRoutine(&Display,0));
        T(NT_SUCCESS(J250SwitchVsync(&Display,FALSE,TRUE))&&!Display.PanelIrq);
    }
    J250WddmBindDisplayDdis(&Routed);
    {
        DXGK_DRIVERCAPS caps={0};
        DXGKARG_QUERYADAPTERINFO q={0};
        q.Type=DXGKQAITYPE_DRIVERCAPS;q.pOutputData=&caps;q.OutputDataSize=sizeof(caps);
        T(NT_SUCCESS(Routed.DxgkDdiQueryAdapterInfo(&Display,&q)));
        T(caps.GpuEngineTopology.NbAsymetricProcessingNodes==1&&caps.ApertureSegmentCommitLimit==J250_VM_BYTES);
        q.OutputDataSize--;
        T(Routed.DxgkDdiQueryAdapterInfo(&Display,&q)==STATUS_INVALID_PARAMETER);
    }
    {
        static ULONG timing[0xb4/4];
        DXGKARG_GETSCANLINE a={0};
        ULONG row;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_NOT_SUPPORTED);
        Display.Timing=timing;
        Display.ModeActive=TRUE;
        timing[0]=1;timing[0xa8/4]=3;timing[0xac/4]=0xffffffffU;
        timing[8/4]=(600U<<16)|8U;timing[12/4]=600U*1000U;
        timing[0x1c/4]=600U*16U+3U;timing[0x24/4]=600U*976U+2U;
        timing[0x4c/4]=3U;timing[0x3c/4]=(559U<<16)|20U;
        for(row=0;row<1000U;row++){
            BOOLEAN blank=row<16U||row>=976U;
            timing[0xb0/4]=row;
            T(NT_SUCCESS(Routed.DxgkDdiGetScanLine(&Display,&a)));
            T(a.InVerticalBlank==blank&&a.ScanLine==(blank?0:row-16U));
        }
        timing[0xb0/4]=1000U;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        timing[0xb0/4]=16U;timing[0xac/4]=0;timing[0xa8/4]=0;timing[0]=0;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        timing[0]=1;T(NT_SUCCESS(Routed.DxgkDdiGetScanLine(&Display,&a)));timing[12/4]++;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        timing[12/4]--;timing[0x24/4]--;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        timing[0x24/4]++;Display.PathPoweredOff=TRUE;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        Display.PathPoweredOff=FALSE;Display.Owned=FALSE;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_DEVICE_NOT_READY);
        Display.Owned=TRUE;a.VidPnTargetId=1;
        T(Routed.DxgkDdiGetScanLine(&Display,&a)==STATUS_INVALID_PARAMETER);
        Display.Timing=NULL;Display.ModeActive=FALSE;
    }
    T(Routed.DxgkDdiCreateDevice(&Display,&device)==STATUS_DEVICE_NOT_READY);
    T(NT_SUCCESS(J250WddmAttach(&Display,&Resources)));
    Backend=Display.RenderBackend;
    {
        DXGKARG_SETVIDPNSOURCEADDRESS q={0};
        T(NT_SUCCESS(Routed.DxgkDdiSetVidPnSourceAddress(&Display,&q)));
        q.hAllocation=(HANDLE)0x1234;
        T(Routed.DxgkDdiSetVidPnSourceAddress(&Display,&q)==STATUS_INVALID_PARAMETER);
        q.Flags.FlipOnNextVSync=1;
        T(Routed.DxgkDdiSetVidPnSourceAddress(&Display,&q)==STATUS_NOT_SUPPORTED);
    }
    T(J250WddmAttach(&Display,&Resources)==STATUS_DEVICE_BUSY);
    Adapter=J250WddmBackendAdapter(Backend);T(Adapter&&Ready(Backend)&&LeaseHeld);
    {
        static UCHAR scan[960*2160+4],source[960*2176];
        J250_PAGE_PIN pin={0};
        pin.Token=0x321;pin.Cpu=source;pin.Mdl=(PMDL)1;pin.Count=510;
        InsertTailList(&Backend->Pins,&pin.Link);
        Display.DirectWrites=TRUE;Display.Framebuffer=scan;Display.FramebufferBytes=960*2160;
        Display.Visible=Display.ModeActive=TRUE;
        Display.MonitorPower=PowerDeviceD0;
        Display.Rotation=D3DKMDT_VPPR_IDENTITY;
        scan[960*2160]=0x77;source[0]=0x20;source[2176]=0x40;
        source[2160]=0x55;source[959*2176+2156]=0x66;
        J250_BIND_CONTEXT binding={Backend,J250_VM_BASE};
        T(NT_SUCCESS(BindPrimary(&binding,pin.Token,540,960,2176)));
        T(scan[0]==0x20&&scan[2160]==0x40&&scan[960*2160-4]==0x66&&scan[960*2160]==0x77);
        T(NT_SUCCESS(J250WddmRefresh(&Display,TRUE))&&!scan[0]);
        T(NT_SUCCESS(J250WddmRefresh(&Display,FALSE))&&scan[0]==0x20);
        pin.Count--;
        T(BindPrimary(&binding,pin.Token,540,960,2176)==STATUS_INVALID_PARAMETER);
        pin.Count++;
        Display.Rotation=D3DKMDT_VPPR_ROTATE270;
        T(NT_SUCCESS(BindPrimary(&binding,pin.Token,960,540,3840)));
        T(scan[2156]==0x20&&scan[960*2160]==0x77);
        binding.Address=0;
        T(NT_SUCCESS(BindPrimary(&binding,0,0,0,0))&&!Backend->PrimaryToken);
        RemoveEntryList(&pin.Link);Display.DirectWrites=FALSE;Display.Framebuffer=NULL;Display.FramebufferBytes=0;
        Display.ModeActive=FALSE;Display.Rotation=D3DKMDT_VPPR_IDENTITY;
    }
    ModelBackendMutex=(ULONG)(ULONG_PTR)&Backend->Mutex;
    RtlZeroMemory(&device,sizeof(device));device.hDevice=(HANDLE)0x1111U;
    T(NT_SUCCESS(Routed.DxgkDdiCreateDevice(&Display,&device)));Device=device.hDevice;
    RtlZeroMemory(&context,sizeof(context));context.EngineAffinity=1U;context.hContext=(HANDLE)0x2222U;
    T(NT_SUCCESS(Routed.DxgkDdiCreateContext(Device,&context)));Context=context.hContext;return 0U;
}
static BOOLEAN TextureTest;
static ULONG Allocate(ULONG index)
{
    struct j250_render_resource_desc desc;
    DXGKARG_CREATEALLOCATION create;
    DXGK_ALLOCATIONINFO info;
    DXGKARG_OPENALLOCATION open;
    DXGK_OPENALLOCATIONINFO oi;
    DXGKARG_BUILDPAGINGBUFFER paging;
    ULONG i;uint32_t physical,access;
    RtlZeroMemory(&desc,sizeof(desc));desc.size=sizeof(desc);desc.version=J250_RENDER_ABI_VERSION;
    desc.bind_flags=3U;
    if(TextureTest){
        desc.bind_flags|=J250_RENDER_BIND_RENDER_TARGET|J250_RENDER_BIND_SHADER_RESOURCE;desc.kind=J250_RENDER_TEXTURE2D;desc.width=64U;desc.height=32U;
        desc.levels=desc.array_size=1U;desc.format=J250_RENDER_FORMAT_BGRA8;
    }else{desc.kind=J250_RENDER_BUFFER;desc.byte_length=2U*PAGE_SIZE;}
    RtlZeroMemory(&create,sizeof(create));RtlZeroMemory(&info,sizeof(info));
    info.pPrivateDriverData=&desc;info.PrivateDriverDataSize=sizeof(desc);
    create.NumAllocations=1U;create.pAllocationInfo=&info;
    T(NT_SUCCESS(Routed.DxgkDdiCreateAllocation(&Display,&create)));Allocations[index]=info.hAllocation;
    T(info.Size==2U*PAGE_SIZE);
    RtlZeroMemory(&open,sizeof(open));RtlZeroMemory(&oi,sizeof(oi));oi.hAllocation=100U+index;
    open.NumAllocations=1U;open.pOpenAllocation=&oi;
    T(NT_SUCCESS(Routed.DxgkDdiOpenAllocation(Device,&open)));Opened[index]=oi.hDeviceSpecificAllocation;
    for(i=0U;i<3U;++i)Pages[index][i]=0x8e000000U+index*0x100000U+i*8192U;
    ModelRegisterMemory(CpuBytes[index],Pages[index],3U);
    OsMdl[index]=IoAllocateMdl(CpuBytes[index],3U*PAGE_SIZE,FALSE,FALSE,NULL);T(OsMdl[index]!=NULL);
    OsMdl[index]->MdlFlags=MDL_PAGES_LOCKED|MDL_MAPPED_TO_SYSTEM_VA;
    OsMdl[index]->MappedSystemVa=CpuBytes[index];
    for(i=0U;i<3U;++i)MmGetMdlPfnArray(OsMdl[index])[i]=Pages[index][i]/PAGE_SIZE;
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_MAP_APERTURE_SEGMENT;
    paging.MapApertureSegment.hAllocation=Allocations[index];paging.MapApertureSegment.hDevice=Device;
    paging.MapApertureSegment.SegmentId=1U;paging.MapApertureSegment.OffsetInPages=Resident[index];
    paging.MapApertureSegment.NumberOfPages=2U;paging.MapApertureSegment.pMdl=OsMdl[index];
    paging.MapApertureSegment.MdlOffset=1U;
    T(NT_SUCCESS(Routed.DxgkDdiBuildPagingBuffer(&Display,&paging)));
    T(j250_vm_lookup(&Backend->Vm,J250_VM_BASE+Resident[index]*PAGE_SIZE,&physical,&access)==J250_VM_OK);
    T(physical==Pages[index][1]&&access==3U);
    /* The OS's borrowed MDL can disappear after synchronous map completion. */
    IoFreeMdl(OsMdl[index]);OsMdl[index]=NULL;
    T(ModelControl[CTL_LOCKS]==index+1U&&!ModelControl[CTL_UNLOCKS]);return 0U;
}
static NTSTATUS Unmap(ULONG index)
{
    DXGKARG_BUILDPAGINGBUFFER paging;
    RtlZeroMemory(&paging,sizeof(paging));paging.Operation=DXGK_OPERATION_UNMAP_APERTURE_SEGMENT;
    paging.UnmapApertureSegment.hAllocation=Allocations[index];paging.UnmapApertureSegment.hDevice=Device;
    paging.UnmapApertureSegment.SegmentId=1U;paging.UnmapApertureSegment.OffsetInPages=Resident[index];
    paging.UnmapApertureSegment.NumberOfPages=2U;paging.UnmapApertureSegment.DummyPage.QuadPart=0xa2000000U;
    return Routed.DxgkDdiBuildPagingBuffer(&Display,&paging);
}
static ULONG Dma[256],Private[16],PatchCount;
static D3DDDI_PATCHLOCATIONLIST Patches[128];
static DXGK_ALLOCATIONLIST List[2];
static struct {struct j250_render_batch_header Header;struct j250_render_command Command[2];} Wire;
static ULONG Prepare(ULONG fence,BOOLEAN faultOnly)
{
    static struct {struct j250_render_batch_header h;struct j250_render_command c[3];} tri;
    DXGKARG_RENDER render={.pCommand=TextureTest?(void*)&tri:(void*)&Wire,.CommandLength=TextureTest?sizeof(tri):sizeof(Wire)};
    DXGKARG_PATCH patch;
    DXGKARG_SUBMITCOMMAND submit;
    ULONG i;KIRQL old;NTSTATUS status;uint32_t *c;
    RtlZeroMemory(&Wire,sizeof(Wire));Wire.Header.magic=J250_RENDER_USER_BATCH_MAGIC;
    Wire.Header.version=J250_RENDER_USER_ABI_VERSION;Wire.Header.total_bytes=sizeof(Wire);
    Wire.Header.command_count=2U;
    c=Wire.Command[0].word;c[0]=J250_RENDER_FILL_BUFFER;c[1]=J250_RENDER_COMMAND_BYTES;
    c[2]=0U;c[3]=64U;c[4]=32U;c[5]=faultOnly?0x11223344U:0x80402010U;
    c=Wire.Command[1].word;c[0]=J250_RENDER_COPY_BUFFER;c[1]=J250_RENDER_COMMAND_BYTES;
    c[2]=0U;c[3]=1U;c[6]=2U*PAGE_SIZE;
    RtlZeroMemory(List,sizeof(List));for(i=0U;i<2U;++i){
        List[i].hDeviceSpecificAllocation=Opened[i];List[i].WriteOperation=1U;
        List[i].SegmentId=1U;List[i].PhysicalAddress.QuadPart=Resident[i]*PAGE_SIZE;
    }
    render.pAllocationList=List;render.AllocationListSize=2U;render.pDmaBuffer=Dma;render.DmaSize=sizeof(Dma);
    render.pDmaBufferPrivateData=Private;render.DmaBufferPrivateDataSize=sizeof(Private);
    render.pPatchLocationListOut=Patches;render.PatchLocationListOutSize=128U;
    if(TextureTest){

        tri.h=Wire.Header;tri.h.command_count=3;tri.h.total_bytes=sizeof(tri);
        for(i=0;i<3;i++){
            c=tri.c[i].word;c[0]=J250_RENDER_COLOR_VERTEX;c[1]=64;c[2]=1;c[6]=0x3f800000;
        }

        if(fence==5){
            for(i=0;i<3;i++){
                c=tri.c[i].word;c[0]=J250_RENDER_TEXTURE_VERTEX;c[12]=0x3f000000;c[14]=39|(6<<8)|(2<<18);c[15]=49|(27<<8)|(11<<18);
            }
            tri.c[1].word[15]=2;
            T(!NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));
            tri.c[1].word[15]=tri.c[2].word[15];
            tri.c[0].word[14]=63;
            T(!NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));
            tri.c[0].word[14]=tri.c[2].word[14];tri.c[0].word[11]=1;
            T(!NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));
            tri.c[0].word[11]=0;
        }
        tri.c[1].word[3]=0x7fc00000;
        T(!NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));
        tri.c[1].word[3]=0;tri.c[2].word[2]=0;
        T(!NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));
        tri.c[2].word[2]=1;
    }
    T(NT_SUCCESS(Routed.DxgkDdiRender(Context,&render)));PatchCount=(ULONG)(render.pPatchLocationListOut-Patches);
    T(PatchCount==(TextureTest&&fence==4?1U:2U));
    RtlZeroMemory(&patch,sizeof(patch));patch.hContext=Context;patch.pDmaBuffer=Dma;
    patch.DmaBufferSize=sizeof(Dma);patch.DmaBufferSubmissionEndOffset=sizeof(Dma);
    patch.pDmaBufferPrivateData=Private;patch.DmaBufferPrivateDataSize=sizeof(Private);
    patch.DmaBufferPrivateDataSubmissionEndOffset=sizeof(Private);patch.pAllocationList=List;
    patch.AllocationListSize=2U;patch.pPatchLocationList=Patches;patch.PatchLocationListSize=PatchCount;
    patch.PatchLocationListSubmissionLength=PatchCount;patch.SubmissionFenceId=fence;
    T(NT_SUCCESS(Routed.DxgkDdiPatch(&Display,&patch)));
    RtlZeroMemory(&submit,sizeof(submit));submit.hContext=Context;submit.DmaBufferSize=sizeof(Dma);
    submit.DmaBufferSubmissionEndOffset=sizeof(Dma);submit.pDmaBufferPrivateData=Private;
    submit.DmaBufferPrivateDataSize=sizeof(Private);submit.DmaBufferPrivateDataSubmissionEndOffset=sizeof(Private);
    submit.SubmissionFenceId=fence;KeRaiseIrql(DISPATCH_LEVEL,&old);
    status=Routed.DxgkDdiSubmitCommand(&Display,&submit);KeLowerIrql(old);T(NT_SUCCESS(status));return 0U;
}
static ULONG ContextBarrier(ULONG fence)
{
    DXGKARG_SUBMITCOMMAND submit;KIRQL old;NTSTATUS status;
    RtlZeroMemory(&submit,sizeof(submit));submit.Flags.ContextSwitch=1U;submit.Flags.Paging=1U;
    submit.SubmissionFenceId=fence;KeRaiseIrql(DISPATCH_LEVEL,&old);
    status=Routed.DxgkDdiSubmitCommand(&Display,&submit);KeLowerIrql(old);T(NT_SUCCESS(status));return 0U;
}
ULONG J250BackendIntegrationAssertions(VOID){return Checks;}
static ULONG PresentTest(void)
{
    DXGKARG_PRESENT a;
    DXGKARG_SUBMITCOMMAND sub;
    DXGK_ALLOCATIONLIST list[3];
    KIRQL old;
    NTSTATUS status;
    ULONG i,j;
    J250_KMD_RENDER_WORK work;
    RtlZeroMemory(list,sizeof(list));
    for(i=0;i<2;i++){
        list[i+1].hDeviceSpecificAllocation=Opened[i];
        list[i+1].SegmentId=1U;list[i+1].PhysicalAddress.QuadPart=Resident[i]*PAGE_SIZE;
    }
    list[2].WriteOperation=1;
    for(i=0;i<2;i++){
        RtlZeroMemory(&a,sizeof(a));a.pAllocationList=list;
        a.pDmaBuffer=Dma;a.DmaSize=sizeof(Dma);
        a.pDmaBufferPrivateData=Private;a.DmaBufferPrivateDataSize=sizeof(Private);
        a.Flags.Value=i?1U:2U;a.Color=0x6f6f6f6fu;
        a.DstRect=(RECT){0,0,64,32};
        if(i){
            a.DstRect=(RECT){4,14,28,20};
            a.SrcRect=(RECT){8,12,32,18};
        }
        T(NT_SUCCESS(Routed.DxgkDdiPresent(Context,&a)));
        RtlZeroMemory(&sub,sizeof(sub));sub.hContext=Context;
        sub.DmaBufferSize=sub.DmaBufferSubmissionEndOffset=sizeof(Dma);
        sub.DmaBufferPrivateDataSize=sub.DmaBufferPrivateDataSubmissionEndOffset=sizeof(Private);
        sub.pDmaBufferPrivateData=Private;sub.SubmissionFenceId=i+1;sub.Flags.Present=1;
        KeRaiseIrql(DISPATCH_LEVEL,&old);
        status=Routed.DxgkDdiSubmitCommand(&Display,&sub);KeLowerIrql(old);T(NT_SUCCESS(status));
        T(NT_SUCCESS(J250RenderKmdDequeue(Adapter,&work)));
        T(NT_SUCCESS(RunWork(Backend,&work)));
        T(NT_SUCCESS(J250RenderKmdComplete(Adapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(LastFence==i+1);
        {ULONG rc=InterleavedDraw();if(rc)return rc;}
        T(DesktopFrame(TRUE)==0);
        for(j=0;j<8192;j++){
            ULONG y=j/256,x=j%256;
            UCHAR expected=i&&y>=14&&y<20&&x>=16&&x<112?
                CpuBytes[0][PAGE_SIZE+(y-2)*256+x+16]:0x6f;
            T(CpuBytes[1][PAGE_SIZE+j]==expected);
        }
    }
    /* GDI and Present share the scheduler but have distinct contexts and
     * submission flags. Use a patterned source to verify the clip origin. */
    {
        struct {DXGK_RENDERKM_COMMAND fill,blt; RECT clip;} batch;
        DXGKARG_RENDER r={.pCommand=&batch,.CommandLength=sizeof(batch)};
        DXGKARG_CREATECONTEXT ctx;
        DXGK_GDIARG_COLORFILL *f=&batch.fill.Command.ColorFill;
        DXGK_GDIARG_BITBLT *b=&batch.blt.Command.BitBlt;
        ULONG before=RawCalls;
        RtlZeroMemory(&ctx,sizeof(ctx));ctx.hContext=(HANDLE)0x3333U;
        ctx.Flags.GdiContext=1;ctx.EngineAffinity=1;
        T(NT_SUCCESS(Routed.DxgkDdiCreateContext(Device,&ctx)));
        RtlZeroMemory(&batch,sizeof(batch));
        batch.fill.OpCode=DXGK_GDIOP_COLORFILL;batch.fill.CommandSize=sizeof(batch.fill);
        f->DstRect=(RECT){0,0,64,32};f->DstAllocationIndex=2;
        f->Rop=DXGK_GDIROPCF_PATCOPY;f->Color=0x55443322;
        batch.blt.OpCode=DXGK_GDIOP_BITBLT;batch.blt.CommandSize=sizeof(batch.blt)+sizeof(RECT);
        b->SrcRect=(RECT){7,1,55,25};b->DstRect=(RECT){2,3,50,27};
        b->SrcAllocationIndex=1;b->DstAllocationIndex=2;b->SrcPitch=b->DstPitch=256;
        b->Rop=DXGK_GDIROP_SRCCOPY;b->NumSubRects=1;b->pSubRects=&batch.clip;
        batch.clip=(RECT){6,7,38,23};
        r.pDmaBuffer=Dma;r.DmaSize=sizeof(Dma);
        r.pDmaBufferPrivateData=Private;r.DmaBufferPrivateDataSize=sizeof(Private);
        r.pPatchLocationListOut=Patches;r.PatchLocationListOutSize=128;
        r.pAllocationList=list;r.AllocationListSize=3;
        T(NT_SUCCESS(Routed.DxgkDdiRenderKm(ctx.hContext,&r)));
        T(r.pPatchLocationListOut==Patches+2);
        sub.Flags.Value=0;sub.hContext=ctx.hContext;sub.SubmissionFenceId=3;
        KeRaiseIrql(DISPATCH_LEVEL,&old);
        status=Routed.DxgkDdiSubmitCommand(&Display,&sub);KeLowerIrql(old);T(NT_SUCCESS(status));
        T(NT_SUCCESS(J250RenderKmdDequeue(Adapter,&work)));
        T(NT_SUCCESS(RunWork(Backend,&work))&&RawCalls==before+2);
        T(NT_SUCCESS(J250RenderKmdComplete(Adapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(LastFence==3&&Completed==3);
        for(j=0;j<8192;j++){
            ULONG y=j/256,x=j%256;
            UCHAR expected=y>=7&&y<23&&x>=24&&x<152?
                CpuBytes[0][PAGE_SIZE+(y-2)*256+x+20]:(UCHAR)(0x55443322U>>(8*(x&3)));
            T(CpuBytes[1][PAGE_SIZE+j]==expected);
        }
        T(NT_SUCCESS(Routed.DxgkDdiDestroyContext(ctx.hContext)));
    }
    return 0;
}
ULONG J250BackendIntegration(ULONG textures)
{
    ULONG result=Setup(),i,before;KIRQL old;
    J250_KMD_RENDER_WORK work;J250_KMD_ALLOCATION_SNAPSHOT snapshot;
    DXGKARG_QUERYCURRENTFENCE current;
    DXGKARG_CLOSEALLOCATION close;
    DXGKARG_DESTROYALLOCATION destroy;
    if(result)return result;
    TextureTest=textures?TRUE:FALSE;
    T(DisplayGpu.Backend==Backend&&DisplayGpu.Busy&&LeaseHeld);
    Display.SystemDisplay=1;T(J250WddmBeginDisplay(Backend)==STATUS_DEVICE_NOT_READY);
    Display.SystemDisplay=0;Display.MonitorPower=PowerDeviceD3;
    T(J250WddmBeginDisplay(Backend)==STATUS_DEVICE_NOT_READY);
    Display.MonitorPower=PowerDeviceD0;
    ModelGpu.submitted=1;T(J250WddmBeginDisplay(Backend)==STATUS_DEVICE_NOT_READY);
    ModelGpu.submitted=0;
    result=DesktopFrame(TRUE);if(result)return result;
    result=Allocate(0U);if(result)return result;result=Allocate(1U);if(result)return result;
    for(i=0U;i<2U*PAGE_SIZE;++i){CpuBytes[0][PAGE_SIZE+i]=(UCHAR)(i*37U+(i>>8));CpuBytes[1][PAGE_SIZE+i]=0x5aU;}
    if(TextureTest){
        result=PresentTest();if(result)return result;
        result=Prepare(4,FALSE);if(result)return result;
        T(NT_SUCCESS(J250RenderKmdDequeue(Adapter,&work)));
        T(NT_SUCCESS(RunWork(Backend,&work)));
        T(*(ULONG*)(CpuBytes[1]+PAGE_SIZE)==0xff654321&&DisplayGpu.DrawWord==3);
        T(NT_SUCCESS(J250RenderKmdComplete(Adapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(LastFence==4&&Completed==4);
        result=Prepare(5,FALSE);if(result)return result;
        T(NT_SUCCESS(J250RenderKmdDequeue(Adapter,&work)));
        T(NT_SUCCESS(RunWork(Backend,&work)));
        T(*(ULONG*)(CpuBytes[1]+PAGE_SIZE)==*(ULONG*)(CpuBytes[0]+PAGE_SIZE));
        T(NT_SUCCESS(J250RenderKmdComplete(Adapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
        T(LastFence==5&&Completed==5);goto teardown;
    }
    result=Prepare(1U,FALSE);if(result)return result;
    T(NT_SUCCESS(J250RenderKmdDequeue(Adapter,&work))&&work.Job&&work.Job->command_count==2U);
    T(NT_SUCCESS(J250RenderKmdGetAllocationSnapshot(Adapter,work.PacketToken,work.Job->references[0],&snapshot)));
    T(snapshot.GpuAddress==J250_VM_BASE+Resident[0]*PAGE_SIZE&&snapshot.PhysicalPages[0]==Pages[0][1]);
    before=ModelControl[CTL_UNLOCKS];T(!NT_SUCCESS(Unmap(0U))&&ModelControl[CTL_UNLOCKS]==before);
    T(Routed.DxgkDdiDestroyContext(Context)==STATUS_DEVICE_BUSY);
    T(NT_SUCCESS(RunWork(Backend,&work)));
    T(NT_SUCCESS(J250RenderKmdComplete(Adapter,work.PacketToken,work.Epoch,STATUS_SUCCESS)));
    T(Completed==1U&&LastFence==1U&&RawCalls==2U);
    for(i=0U;i<2U*PAGE_SIZE;++i)T(CpuBytes[1][PAGE_SIZE+i]==CpuBytes[0][PAGE_SIZE+i]);
    T(*(ULONG *)(CpuBytes[1]+PAGE_SIZE+64U)==0x80402010U);
    /* Run the actual worker against the real queue and real completion DDIs.
     * The modeled notification requests its stop only after the barrier. */
    result=Prepare(2U,FALSE);if(result)return result;result=ContextBarrier(3U);if(result)return result;
    StopAtFence=3U;before=Quiesces;Worker(Backend);
    T(Completed==3U&&LastFence==3U&&Quiesces==before+1U&&Backend->Stopping);
    T(!ModelControl[CTL_MUTEX_DEPTH]&&CallbackErrors==0U);
    RtlZeroMemory(&current,sizeof(current));T(NT_SUCCESS(Routed.DxgkDdiQueryCurrentFence(&Display,&current))&&current.CurrentFence==3U);
    T(NT_SUCCESS(Routed.DxgkDdiResetFromTimeout(&Display)));
    T(!Backend->Thread&&ModelQuiet(NULL));T(NT_SUCCESS(Routed.DxgkDdiRestartFromTimeout(&Display))&&Ready(Backend));
    /* A real backend failure must leave the real KMD active references pinned
     * until the real stop/join/halt recovery path succeeds. */
    result=Prepare(4U,TRUE);if(result)return result;FailRaw=1U;before=ModelControl[CTL_UNLOCKS];
    Worker(Backend);T(Faulted==1U&&Completed==3U&&ModelGpu.submitted&&!Ready(Backend));
    T(NT_SUCCESS(Routed.DxgkDdiQueryCurrentFence(&Display,&current))&&current.CurrentFence==3U);
    T(!NT_SUCCESS(Unmap(0U))&&ModelControl[CTL_UNLOCKS]==before);
    FailQuiesce=1U;T(Routed.DxgkDdiResetFromTimeout(&Display)==STATUS_IO_TIMEOUT);
    T(Routed.DxgkDdiDestroyContext(Context)==STATUS_DEVICE_BUSY&&ModelControl[CTL_UNLOCKS]==before);
    FailRaw=0U;FailQuiesce=0U;T(NT_SUCCESS(Routed.DxgkDdiResetFromTimeout(&Display)));
    T(NT_SUCCESS(Routed.DxgkDdiQueryCurrentFence(&Display,&current))&&current.CurrentFence==4U&&Completed==3U);
    T(NT_SUCCESS(Routed.DxgkDdiRestartFromTimeout(&Display))&&Ready(Backend));
teardown:
    for(i=0U;i<2U;++i){
        T(NT_SUCCESS(Unmap(i)));
        RtlZeroMemory(&close,sizeof(close));close.NumAllocations=1U;close.pOpenHandleList=&Opened[i];
        T(NT_SUCCESS(Routed.DxgkDdiCloseAllocation(Device,&close)));
        RtlZeroMemory(&destroy,sizeof(destroy));destroy.NumAllocations=1U;destroy.pAllocationList=&Allocations[i];
        T(NT_SUCCESS(Routed.DxgkDdiDestroyAllocation(&Display,&destroy)));Opened[i]=NULL;Allocations[i]=NULL;
    }
    T(ModelControl[CTL_UNLOCKS]==2U&&Backend->DummyCount==1U);
    T(NT_SUCCESS(Routed.DxgkDdiDestroyContext(Context)));Context=NULL;
    T(NT_SUCCESS(Routed.DxgkDdiDestroyDevice(Device)));Device=NULL;
    KeRaiseIrql(DISPATCH_LEVEL,&old);Routed.DxgkDdiDpcRoutine(&Display);KeLowerIrql(old);
    if(TextureTest){
        FailRestart=1;
        T(J250WddmDetach(&Display)==STATUS_DEVICE_HARDWARE_ERROR);
        T(!Display.RenderOnline&&Display.RenderBackend==Backend);
        T(LeaseHeld&&Backend->Tables&&ModelQuiet(NULL)&&!DisplayGpu.Enabled);
        T(ModelSmmu.state==J250_SMMU_BLOCKED&&DisplayGpu.Busy);
        FailRestart=0;
    }
    T(NT_SUCCESS(J250WddmDetach(&Display)));Backend=NULL;Adapter=NULL;ModelBackendMutex=0U;
    T(!Display.RenderBackend&&!Display.RenderOnline&&NT_SUCCESS(J250WddmDetach(&Display)));
    T(!LeaseHeld&&!DisplayGpu.Backend&&DisplayGpu.Enabled&&Display.NeedsFullPresent&&CallbackErrors==0U&&Restarts>0U);
    T(ModelControl[CTL_LOCKS]==ModelControl[CTL_UNLOCKS]&&ModelControl[CTL_IO_UNMAPS]==1U);
    T(ModelSmmu.state==J250_SMMU_ATTACHED&&ModelRegisters[0x8020U/4U]==ModelSmmu.root_physical);
    T(ModelGpu.config.region_count==0&&!DisplayGpu.Busy);
    result=DesktopFrame(FALSE);if(result)return result;
    {
        static UCHAR panel[8*2160];
        RECT dirty={3,1,537,7};
        NTSTATUS status;
        ULONG prior=DisplayCopies;
        Display.DirectWrites=TRUE;Display.Framebuffer=panel;
        for(i=0;i<sizeof(panel);i++)SourceBytes[i]=(UCHAR)(i*7+11);
        ExAcquireFastMutex(&Display.PresentMutex);
        J250_GPU_PRESENT_RESULT shown=J250GpuPresent(&Display,540,960,2160,0,NULL,0,&dirty,1,&status);
        ExReleaseFastMutex(&Display.PresentMutex);
        T(shown==J250_GPU_PRESENT_COMPLETE&&NT_SUCCESS(status));
        T(DisplayCopies==prior&&Display.DirectFrames==1&&!DisplayGpu.Busy);
        for(i=0;i<sizeof(panel);i++){
            ULONG x=i%2160,y=i/2160;
            T(panel[i]==((y>=1&&y<7&&x>=12&&x<2148)?SourceBytes[i]:0));
        }
    }
    return 0U;
}

/* Out-of-scope initialization entry points must never be invoked in this fixture. */
int j250_gpu_start(struct j250_gpu *g,const struct j250_gpu_ops *o,const struct j250_gpu_config *c,uint32_t n)
{(void)g;(void)o;(void)c;(void)n;++CallbackErrors;return J250_GPU_INVALID;}
int j250_gpu_fill(struct j250_gpu *g,const struct j250_gpu_fill *f,uint32_t n)
{(void)g;(void)f;(void)n;++CallbackErrors;return J250_GPU_INVALID;}
int j250_sha256(const void *p,size_t n,uint8_t digest[32])
{(void)p;(void)n;(void)digest;++CallbackErrors;return 0;}
