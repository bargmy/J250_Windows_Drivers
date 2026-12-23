/* SPDX-License-Identifier: BSD-2-Clause-Patent
 * Copyright (c) 2026 J250F graphics port contributors.
 * Genuine WDK8.1 binding for the bounded A306A transfer backend. This is GPU-
 * assisted display-only presentation; it exposes no Direct3D render DDIs.
 */
#include "j250_display.h"
#include "j250_gpu.h"
#include "j250_smmu.h"
#include "j250_sha256.h"
#include "j250_gpu_diagnostics.h"
#include "adreno308_gpu_handoff.h"
#if J250_ENABLE_RENDER_BACKEND
#include "j250_gpu_lease.h"
#include "j250_wddm_backend.h"
#endif

#define J250_GPU_TIMEOUT_US 100000U
#define J250_GPU_IMAGE_BYTES (J250_WIDTH * J250_HEIGHT * 4U)

typedef struct J250_GPU_WINDOWS {
    J250_GPU_HANDOFF Descriptor;
    struct j250_gpu Core;
    struct j250_smmu Smmu;
    volatile UCHAR *Csr;
    volatile UCHAR *SmmuRegisters;
    UCHAR *Arena, *Upload, *Scratch;
    UCHAR *Backing;
    PVOID Pm4Firmware;
    PVOID PfpFirmware;
    volatile LONG Busy;
    BOOLEAN HardwareTouched;
#if J250_ENABLE_RENDER_BACKEND
    BOOLEAN RenderLeased;
    J250_WDDM_BACKEND *Backend;
#endif
    BOOLEAN Enabled;
    BOOLEAN BackingValid;
    ULONG Sequence;
    ULONG MoveFrames, MoveRects, DirtyRects, FullFrames;
    ULONG GpuPresents, PartialFrames, LastPixels, TotalPixelsK;
    ULONG CpuFallbacks;
    ULONG CopyFailures;
    ULONG GpuFills;
    ULONG FillFailures;
    ULONG SoftwareFault;
    ULONG DrawCounters[4],DrawSerial;
    ULONG DrawStatus,DrawBusy,DrawWord,DrawFence,DrawRead,DrawWrite;
    ULONG CpMeStatus,CpQueue,CpError,SelfTestMask,TestRead,TestWrite,TestFence,TestKind,TestWord;
    NTSTATUS InitializeStatus;
    NTSTATUS FirmwareStatus;
    LONG SmmuResult;
    struct j250_smmu_fault Fault;
    ULONG BeforeAttach[2],AfterAttach[2];
} J250_GPU_WINDOWS;

static BOOLEAN HasResource(const CM_RESOURCE_LIST *list, ULONG address, ULONG bytes)
{
    ULONG i;
    ULONGLONG limit=(ULONGLONG)address+bytes;
    if(!list || list->Count!=1U || !bytes || limit>0x100000000ULL ||
       list->List[0].PartialResourceList.Count>256U) return FALSE;
    for(i=0;i<list->List[0].PartialResourceList.Count;++i) {
        const CM_PARTIAL_RESOURCE_DESCRIPTOR *r=&list->List[0].PartialResourceList.PartialDescriptors[i];
        ULONGLONG base, end;
        if(r->Type!=CmResourceTypeMemory ||
           (r->Flags&(CM_RESOURCE_MEMORY_READ_ONLY|CM_RESOURCE_MEMORY_WRITE_ONLY))) continue;
        base=(ULONGLONG)r->u.Memory.Start.QuadPart;end=base+r->u.Memory.Length;
        if(end>=base && address>=base && limit<=end) return TRUE;
    }
    return FALSE;
}

static PVOID Map(ULONG address, ULONG bytes)
{
    PHYSICAL_ADDRESS physical;physical.QuadPart=address;
    return MmMapIoSpace(physical,bytes,MmNonCached);
}

static BOOLEAN DescriptorValid(const J250_GPU_HANDOFF *h, const J250_DEVICE *d)
{
    ULONG i;
    if(h->Signature!=J250_GPU_HANDOFF_SIGNATURE || h->Version!=J250_GPU_HANDOFF_VERSION ||
       h->Size!=sizeof(*h) || h->Build!=J250_GPU_BUILD || h->Flags!=J250_GPU_READY_MASK ||
       h->Stage!=12U || h->LastStatus!=0U || h->ScmTransport!=0U ||
       (h->CoreClockHz!=200000000U && h->CoreClockHz!=400000000U) ||
       h->RpmBimcGpuKHz!=400000U || h->CxLevel!=384U ||
       h->ChipId!=J250_GPU_PROFILE_CHIP_ID ||
       h->CsrBase!=J250_GPU_CSR_BASE || h->CsrBytes!=J250_GPU_CSR_BYTES ||
       h->SmmuBase!=J250_GPU_SMMU_BASE || h->SmmuBytes!=J250_GPU_SMMU_BYTES ||
       h->ArenaBase!=J250_GPU_ARENA_BASE || h->ArenaBytes!=J250_GPU_ARENA_BYTES ||
       h->TableOffset!=J250_GPU_TABLE_OFFSET || h->TableBytes!=J250_GPU_TABLE_BYTES ||
       h->RingOffset!=J250_GPU_RING_OFFSET || h->RingBytes!=J250_GPU_RING_BYTES ||
       h->ControlOffset!=J250_GPU_CONTROL_OFFSET || h->ControlBytes!=J250_GPU_CONTROL_BYTES ||
       h->ShaderOffset!=J250_GPU_SHADER_OFFSET || h->ShaderBytes!=J250_GPU_SHADER_STORAGE_BYTES ||
       h->PrivateOffset!=J250_GPU_PRIVATE_OFFSET || h->PrivateBytes!=J250_GPU_PRIVATE_STORAGE_BYTES ||
       h->UploadOffset!=J250_GPU_UPLOAD_OFFSET || h->UploadBytes!=J250_GPU_UPLOAD_BYTES ||
       h->BackingOffset!=J250_GPU_BACKING_OFFSET || h->BackingBytes!=J250_GPU_BACKING_BYTES ||
       h->ScratchOffset!=J250_GPU_SCRATCH_OFFSET || h->ScratchBytes!=J250_GPU_SCRATCH_BYTES ||
       h->SmmuContextOffset!=J250_GPU_SMMU_CONTEXT_OFFSET ||
       h->GpuSmmuAliasOffset!=J250_GPU_SMMU_GPU_ALIAS_OFFSET ||
       h->SecureId!=J250_GPU_SECURE_ID || h->ScmResult!=0 ||
       h->FramebufferAddress!=d->Snapshot.FramebufferAddress ||
       h->FramebufferBytes!=d->Snapshot.FramebufferBytes ||
       h->FramebufferPitch!=d->Snapshot.Pitch || h->PixelFormat!=d->Snapshot.PixelFormat)
        return FALSE;
    for(i=0;i<16U;++i) if(h->Reserved[i])return FALSE;
    return TRUE;
}

static uint32_t GpuRead(void *context,uint32_t offset)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;ULONG value;
    if(!g->Csr || (offset&3U) || offset>J250_GPU_CSR_BYTES-4U) {
        g->SoftwareFault=1U;return 0xffffffffU;
    }
    J250MemoryBarrier();value=*(volatile ULONG *)(g->Csr+offset);J250MemoryBarrier();
    return value;
}

static void GpuWrite(void *context,uint32_t offset,uint32_t value)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;
    if(!g->Csr || (offset&3U) || offset>J250_GPU_CSR_BYTES-4U) {
        g->SoftwareFault=1U;return;
    }
    *(volatile ULONG *)(g->Csr+offset)=value;
#ifdef J250_WP81_RENDER
    /* ME_DATA and PFP_DATA are repeated writes to one Device register.
     * The loader drains each stream before selecting another port. */
    if(offset==0x1faU*4U || offset==0x1caU*4U)return;
#endif
    J250MemoryBarrier();
}

static uint32_t SmmuRead(void *context,uint32_t offset)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;ULONG value;
    if(!g->SmmuRegisters || (offset&3U) || offset>J250_GPU_SMMU_BYTES-4U) {
        g->SoftwareFault=2U;return 0xffffffffU;
    }
    J250MemoryBarrier();value=*(volatile ULONG *)(g->SmmuRegisters+offset);J250MemoryBarrier();
    return value;
}

static void SmmuWrite(void *context,uint32_t offset,uint32_t value)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;
    if(!g->SmmuRegisters || (offset&3U) || offset>J250_GPU_SMMU_BYTES-4U) {
        g->SoftwareFault=2U;return;
    }
    *(volatile ULONG *)(g->SmmuRegisters+offset)=value;J250MemoryBarrier();
}

static void Barrier(void *context)
{
    UNREFERENCED_PARAMETER(context);J250MemoryBarrier();
}

static uint64_t NowUs(void *context)
{
    UNREFERENCED_PARAMETER(context);return KeQueryInterruptTime()/10ULL;
}

static void DelayUs(void *context,uint32_t us)
{
    LARGE_INTEGER delay;UNREFERENCED_PARAMETER(context);
    if(us<=50U) {KeStallExecutionProcessor(us);return;}
    if(us>10000U)us=10000U;
    delay.QuadPart=-(LONGLONG)us*10LL;
    (void)KeDelayExecutionThread(KernelMode,FALSE,&delay);
}

static void SyncTables(void *context,const void *tables,size_t bytes)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;
    ULONG_PTR address=(ULONG_PTR)tables,base=(ULONG_PTR)g->Arena;
    if(address<base || bytes>J250_GPU_TABLE_BYTES || address-base>J250_GPU_TABLE_BYTES-bytes)
        g->SoftwareFault=3U;
    J250MemoryBarrier(); /* Entire table reservation has one NC CPU mapping. */
}

static int DmaHalted(void *context)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;
    return g->Core.dma_quiesced!=0U && g->Core.submitted==0U;
}

static uint32_t PlatformFault(void *context)
{
    J250_GPU_WINDOWS *g=(J250_GPU_WINDOWS *)context;
    if(g->SoftwareFault)return 0x80000000U|g->SoftwareFault;
    if(g->Smmu.state==J250_SMMU_ATTACHED)
        return j250_smmu_fault_status(&g->Smmu,&g->Fault);
    return 0;
}

BOOLEAN J250GpuCpuAccessSafe(const J250_DEVICE *d)
{
    const J250_GPU_WINDOWS *g=d->Gpu;
    if(!g)return TRUE;
    if(g->Busy)return FALSE;
    J250MemoryBarrier();
    if(!g->HardwareTouched)return TRUE;
    return g->Core.submitted==0U &&
        (g->Core.dma_quiesced!=0U || g->Core.state==J250_GPU_READY);
}

VOID J250GpuReport(J250_DEVICE *d,ULONG stage,NTSTATUS status)
{
    J250_GPU_WINDOWS *g=d->Gpu;
    volatile J250_GPU_DIAGNOSTICS *r;
    ULONG i,seq;
    if(!g || !d->Handoff)return;
    r=(volatile J250_GPU_DIAGNOSTICS *)((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
    seq=g->Sequence+1U;if(!(seq&1U))++seq;
    r->Sequence=seq;J250MemoryBarrier();
    r->Signature=J250_GPU_DIAG_SIGNATURE;r->Version=J250_GPU_DIAG_VERSION;
    r->Size=sizeof(*r);r->Build=J250_GPU_BUILD;r->Stage=stage;r->LastStatus=(ULONG)status;
    r->CoreResult=(ULONG)g->Core.last_error;r->Enabled=g->Enabled;
    r->CpuAccessSafe=J250GpuCpuAccessSafe(d);r->BackingValid=g->BackingValid;
    r->GpuPresents=g->GpuPresents;r->CpuFallbacks=g->CpuFallbacks;
    r->CopyFailures=g->CopyFailures;r->InitializeStatus=(ULONG)g->InitializeStatus;
    r->FirmwareStatus=(ULONG)g->FirmwareStatus;r->PlatformFlags=g->Descriptor.Flags;
    r->ChipProfile=g->Descriptor.ChipId;r->CsrAddress=g->Descriptor.CsrBase;
    r->SmmuAddress=g->Descriptor.SmmuBase;r->ArenaAddress=g->Descriptor.ArenaBase;
    r->SourceGpuAddress=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET;
    r->FramebufferAddress=d->Snapshot.FramebufferAddress;r->FramebufferPitch=d->Snapshot.Pitch;
    r->DestinationBpp=d->BytesPerPixel;r->CoreState=(ULONG)g->Core.state;
    r->Submitted=g->Core.submitted;r->DmaQuiesced=g->Core.dma_quiesced;
    r->WritePointer=g->Core.write_pointer;r->NextFence=g->Core.next_fence;
    r->CompletedFence=g->Core.completed_fence;r->IrqStatus=g->Core.irq_status;
    r->PlatformFault=g->Core.platform_status;r->RbbmStatus=g->Core.rbbm_status;
    r->SoftwareFault=g->SoftwareFault;r->SmmuResult=(ULONG)g->SmmuResult;
    r->SelfTestMask=g->SelfTestMask;
    r->GpuFills=g->GpuFills;r->FillFailures=g->FillFailures;
#ifdef J250_WP81_RENDER
    /* Slots 22..24 accumulate UMD and pixel observations across draws. */
    for(i=6;i<22U;++i)if(i!=13&&i!=14)r->Reserved[i]=i<10U?g->Smmu.readback_values[i]:0;
#else
    for(i=0;i<25U;++i)r->Reserved[i]=i<10U?g->Smmu.readback_values[i]:0;
#endif
    r->Reserved[10]=g->Fault.global_fsr;r->Reserved[11]=g->Fault.fsr;
    r->Reserved[12]=g->Fault.far_low;
#ifndef J250_WP81_RENDER
    r->Reserved[13]=g->Fault.far_high;
    r->Reserved[14]=g->Fault.syndrome;
#endif
    r->Reserved[15]=g->BeforeAttach[0];r->Reserved[16]=g->BeforeAttach[1];
    r->Reserved[17]=g->AfterAttach[0];r->Reserved[18]=g->AfterAttach[1];
    r->Reserved[15]=g->CpMeStatus;r->Reserved[16]=g->CpQueue;
    r->Reserved[19]=g->TestRead;r->Reserved[20]=g->TestWrite;r->Reserved[21]=g->TestFence;
#ifndef J250_WP81_RENDER
    r->Reserved[22]=g->TestKind;
#endif
#ifndef J250_WP81_RENDER
    r->Reserved[23]=g->TestWord;r->Reserved[24]=g->CpError;
    r->Reserved[0]=g->PartialFrames;r->Reserved[1]=g->LastPixels;r->Reserved[2]=g->TotalPixelsK;
#endif
#if J250_ENABLE_RASTER_SMOKE
    for(i=0;i<4;++i)r->Reserved[15+i]=g->DrawCounters[i];
#ifndef J250_WP81_RENDER
    r->Reserved[3]=g->DrawStatus;r->Reserved[4]=g->DrawBusy;r->Reserved[5]=g->DrawWord;
#endif
    r->Reserved[6]=g->DrawFence;r->Reserved[7]=g->DrawRead;r->Reserved[8]=g->DrawWrite;
#endif
    r->Reserved[9]=d->DirectFrames;
    d->MoveFrames=g->MoveFrames;d->MoveRects=g->MoveRects;
    d->DirtyRects=g->DirtyRects;d->FullFrames=g->FullFrames;
    r->Reserved[19]=d->CapturePitch;r->Reserved[20]=d->CaptureCalls;
    r->Reserved[21]=d->CaptureTicks;
#ifndef J250_WP81_RENDER
    r->Reserved[22]=d->UploadTicks;
#endif
#ifndef J250_WP81_RENDER
    r->Reserved[23]=d->EngineTicks;r->Reserved[24]=d->TimerHz;
#endif
#if J250_ENABLE_RENDER_BACKEND
    r->Reserved[19]=d->NativeDrawAttempts;
    r->Reserved[20]=d->NativeDrawSuccess;
    r->Reserved[21]=d->NativeDrawStatus;
#endif
    J250MemoryBarrier();r->Sequence=seq+1U;J250MemoryBarrier();g->Sequence=seq+1U;
}

/* No caller-controlled path. Refuse truncated, oversized or wrong firmware
 * before powering a command processor with it. Files stay separate binaries. */
static NTSTATUS ReadFirmware(PCWSTR path,ULONG expectedBytes,const UCHAR expectedHash[32],PVOID *output)
{
    UNICODE_STRING name;OBJECT_ATTRIBUTES attributes;IO_STATUS_BLOCK io;
    FILE_STANDARD_INFORMATION info;HANDLE file=NULL;LARGE_INTEGER offset;
    PVOID memory=NULL;NTSTATUS status;UCHAR digest[32];ULONG i,difference=0;
    *output=NULL;
    if(!expectedBytes || expectedBytes>65536U || (expectedBytes&3U))return STATUS_INVALID_PARAMETER;
    RtlInitUnicodeString(&name,path);
    InitializeObjectAttributes(&attributes,&name,OBJ_CASE_INSENSITIVE|OBJ_KERNEL_HANDLE,NULL,NULL);
    status=ZwCreateFile(&file,FILE_READ_DATA|SYNCHRONIZE,&attributes,&io,NULL,
        FILE_ATTRIBUTE_NORMAL,FILE_SHARE_READ,FILE_OPEN,
        FILE_NON_DIRECTORY_FILE|FILE_SYNCHRONOUS_IO_NONALERT,NULL,0);
    if(!NT_SUCCESS(status))return status;
    status=ZwQueryInformationFile(file,&io,&info,sizeof(info),FileStandardInformation);
    if(!NT_SUCCESS(status))goto done;
    if(info.Directory || info.EndOfFile.QuadPart!=(LONGLONG)expectedBytes) {
        status=STATUS_INVALID_IMAGE_FORMAT;goto done;
    }
    memory=ExAllocatePoolWithTag(NonPagedPoolNx,expectedBytes,J250_POOL_TAG);
    if(!memory) {status=STATUS_INSUFFICIENT_RESOURCES;goto done;}
    offset.QuadPart=0;
    status=ZwReadFile(file,NULL,NULL,NULL,&io,memory,expectedBytes,&offset,NULL);
    if(!NT_SUCCESS(status))goto done;
    if(io.Information!=expectedBytes) {status=STATUS_END_OF_FILE;goto done;}
    if(!j250_sha256(memory,expectedBytes,digest)) {status=STATUS_INVALID_IMAGE_FORMAT;goto done;}
    for(i=0;i<32U;++i)difference|=digest[i]^expectedHash[i];
    if(difference) {status=STATUS_IMAGE_CHECKSUM_MISMATCH;goto done;}
    *output=memory;memory=NULL;status=STATUS_SUCCESS;
done:
    if(memory)ExFreePoolWithTag(memory,J250_POOL_TAG);
    ZwClose(file);return status;
}

static NTSTATUS CoreStatus(int status)
{
    switch(status) {
    case J250_GPU_OK:return STATUS_SUCCESS;
    case J250_GPU_INVALID:return STATUS_INVALID_PARAMETER;
    case J250_GPU_UNSUPPORTED:return STATUS_NOT_SUPPORTED;
    case J250_GPU_TIMEOUT:return STATUS_IO_TIMEOUT;
    case J250_GPU_NOT_READY:return STATUS_DEVICE_NOT_READY;
    case J250_GPU_RING_FULL:return STATUS_DEVICE_BUSY;
    default:return STATUS_DEVICE_HARDWARE_ERROR;
    }
}

/* Execute the real GPU shader paths into reserved scratch and compare every
 * result/padding byte before permitting the first live framebuffer dispatch.
 * This is a startup hardware test, not a software-generated success marker. */
#if J250_ENABLE_RASTER_SMOKE
static NTSTATUS ComputeSelfTest(J250_DEVICE *d,ULONG preserveMask)
#else
static NTSTATUS SelfTest(J250_DEVICE *d)
#endif
{
    J250_GPU_WINDOWS *g=d->Gpu;
    volatile UCHAR *source=g->Upload+0x1000U;
    volatile UCHAR *scratch=g->Scratch;
    struct j250_gpu_copy copy;struct j250_gpu_fill fill;
    ULONG kind,bpp,x,y,i,destinationPitch;int result;UCHAR expected;
    const ULONG width=16U,height=8U,sourcePitch=80U,base=64U,checkBytes=1024U;
#if J250_ENABLE_RASTER_SMOKE
    g->SelfTestMask=preserveMask&32U;
#else
    g->SelfTestMask=0;
#endif
    for(y=0;y<height;++y)for(x=0;x<sourcePitch;++x)
        source[(SIZE_T)y*sourcePitch+x]=(UCHAR)(x*17U+y*29U+3U);
    for(kind=0;kind<5U;++kind) {
        bpp=(kind&1U)?3U:4U;destinationPitch=width*bpp+16U;
        for(i=0;i<checkBytes;++i)scratch[i]=0xa7U;
        J250MemoryBarrier();
        InterlockedExchange(&g->Busy,TRUE);
        if(kind<2U) {
            RtlZeroMemory(&copy,sizeof(copy));
            copy.source_gpu=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET+0x1000U;
            copy.destination_gpu=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET+base;
            copy.source_pitch=sourcePitch;copy.destination_pitch=destinationPitch;
            copy.width=width;copy.height=height;copy.destination_bpp=bpp;
            result=j250_gpu_copy(&g->Core,&copy,J250_GPU_TIMEOUT_US);
        } else {
            RtlZeroMemory(&fill,sizeof(fill));
            fill.destination_gpu=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET+base;
            fill.destination_pitch=destinationPitch;fill.width=width;fill.height=height;
            fill.destination_bpp=bpp;fill.color_bgrx=0x7f123456U;
            result=kind==4U?j250_gpu_triangle(&g->Core,&fill,12U,J250_GPU_TIMEOUT_US):
                j250_gpu_fill(&g->Core,&fill,J250_GPU_TIMEOUT_US);
        }
        InterlockedExchange(&g->Busy,FALSE);
        g->CpMeStatus=GpuRead(g,0x7dc);g->CpQueue=GpuRead(g,0x7f4);g->CpError=GpuRead(g,0x9c);
        g->TestRead=GpuRead(g,0x710);g->TestWrite=GpuRead(g,0x714);
        g->TestKind=kind;g->TestFence=*g->Core.config.fence_cpu;
        g->TestWord=*(volatile ULONG *)(scratch+base);
        if(result!=J250_GPU_OK)return CoreStatus(result);
        J250MemoryBarrier();
        for(i=0;i<checkBytes;++i) {
            expected=0xa7U;
            if(i>=base && i-base<destinationPitch*height) {
                y=(i-base)/destinationPitch;x=(i-base)%destinationPitch;
                if(x<width*bpp) {
                    ULONG component=x%bpp;
                    if(component==3U)expected=0xffU;
                    else if(kind<2U)expected=source[(SIZE_T)y*sourcePitch+(x/bpp)*4U+component];
                    else if(kind==4U && x/bpp+y>=12U)expected=0;
                    else expected=(UCHAR)(0x00123456U>>(component*8U));
                }
            }
            if(scratch[i]!=expected)return STATUS_DATA_ERROR;
        }
        g->SelfTestMask|=1U<<kind;
        J250GpuReport(d,J250_GPU_STAGE_SELFTEST,STATUS_SUCCESS);
    }
#if J250_ENABLE_RASTER_SMOKE
    return (g->SelfTestMask&31U)==31U?STATUS_SUCCESS:STATUS_DATA_ERROR;
#else
    return g->SelfTestMask==31U?STATUS_SUCCESS:STATUS_DATA_ERROR;
#endif
}

#if J250_ENABLE_RASTER_SMOKE
/* This opt-in hardware test exercises actual vertex and fragment programs and
 * CP_DRAW_INDX. Passing this is not a Direct3D runtime/conformance result. */
static NTSTATUS RasterSelfTest(J250_DEVICE *d)
{
    static const ULONG vertices[24]={
        0xbf000000U,0xbf000000U,0x3f000000U,0x3f800000U, 0,0x3f800000U,0,0x3f800000U,
        0,0x3f000000U,0x3f000000U,0x3f800000U,          0,0x3f800000U,0,0x3f800000U,
        0x3f000000U,0xbf000000U,0x3f000000U,0x3f800000U,0,0x3f800000U,0,0x3f800000U
    };
    static const ULONG inside[5][2]={{31,31},{31,32},{24,39},{39,39},{31,43}};
    static const ULONG outside[8][2]={{0,0},{63,0},{0,63},{63,63},{31,4},{4,31},{59,31},{31,59}};
    J250_GPU_WINDOWS *g=d->Gpu;
    volatile ULONG *upload=(volatile ULONG *)(g->Upload+0x4000U);
    volatile ULONG *target=(volatile ULONG *)(g->Scratch+0x1000U);
    volatile UCHAR *scratch=g->Scratch;
    struct j250_gpu_raster draw;ULONG i,green=0,value;int result;
    for(i=0;i<24U;++i)upload[i]=vertices[i];
    for(i=0;i<0x6000U;++i)scratch[i]=0xa7U;
    J250MemoryBarrier();
    RtlZeroMemory(&draw,sizeof(draw));
    draw.destination_gpu=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET+0x1000U;
    draw.destination_pitch=256U;draw.width=64U;draw.height=64U;
    draw.vertices_gpu=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET+0x4000U;
    draw.vertex_count=3U;
    g->TestKind=5U;g->TestWord=0;
    InterlockedExchange(&g->Busy,TRUE);
    /* Count instances, dispatched vertices, VFD stalls, PC->VPC primitives. */
    GpuWrite(g,0xc48U*4U,1);GpuWrite(g,0xc49U*4U,7);
    GpuWrite(g,0xc4aU*4U,9);GpuWrite(g,0xc4bU*4U,2);
    for(i=0;i<4;++i)g->DrawCounters[i]=GpuRead(g,(0x96U+2U*i)*4U);
    /* Temporarily keep the graphics units awake during this single draw.
     * The mandatory restart below restores the standard clock policy. */
    GpuWrite(g,0x10U*4U,0);
    result=j250_gpu_raster_triangle(&g->Core,&draw,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    g->CpMeStatus=GpuRead(g,0x7dc);g->CpQueue=GpuRead(g,0x7f4);g->CpError=GpuRead(g,0x9c);
    g->TestRead=GpuRead(g,0x710);g->TestWrite=GpuRead(g,0x714);
    g->TestFence=*g->Core.config.fence_cpu;
    for(i=0;i<4;++i)g->DrawCounters[i]=GpuRead(g,(0x96U+2U*i)*4U)-g->DrawCounters[i];
    if(result!=J250_GPU_OK)return CoreStatus(result);
    J250MemoryBarrier();
    for(i=0;i<5U;++i) {
        value=target[inside[i][1]*64U+inside[i][0]];g->TestWord=value;
        if(value!=0xff00ff00U)return STATUS_DATA_ERROR;
    }
    for(i=0;i<8U;++i) {
        value=target[outside[i][1]*64U+outside[i][0]];g->TestWord=value;
        if(value!=0xa7a7a7a7U)return STATUS_DATA_ERROR;
    }
    for(i=0;i<4096U;++i) {
        value=target[i];
        if(value==0xff00ff00U)++green;
        else if(value!=0xa7a7a7a7U) {g->TestWord=value;return STATUS_DATA_ERROR;}
    }
    /* The triangle has area512. A broad count bound tolerates boundary fill
     * conventions while still rejecting a few samples or a full-surface fill. */
    if(green<450U || green>600U) {g->TestWord=green;return STATUS_DATA_ERROR;}
    for(i=0;i<0x6000U;++i) {
        if(i>=0x1000U && i<0x5000U)continue;
        if(scratch[i]!=0xa7U) {g->TestWord=scratch[i];return STATUS_DATA_ERROR;}
    }
    g->TestWord=target[31U*64U+31U];
    g->SelfTestMask|=32U;
    J250GpuReport(d,J250_GPU_STAGE_SELFTEST,STATUS_SUCCESS);
    return STATUS_SUCCESS;
}
#endif

#if J250_ENABLE_RASTER_SMOKE
static NTSTATUS SelfTest(J250_DEVICE *d)
{
    /* Isolate draw state from compute. Only a verified draw earns bit 5.
     * All paths require a confirmed DMA halt, reset and full compute retest. */
    J250_GPU_WINDOWS *g=d->Gpu;
    int result;
    NTSTATUS status=RasterSelfTest(d);
    g->DrawStatus=(ULONG)status;g->DrawBusy=g->Core.rbbm_status;
    g->DrawWord=g->TestWord;g->DrawFence=g->TestFence;
    g->DrawRead=g->TestRead;g->DrawWrite=g->TestWrite;
    InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    if(result==J250_GPU_OK && !g->Core.platform_status && !g->Core.irq_status)
        result=j250_gpu_restart(&g->Core,J250_GPU_TIMEOUT_US);
    else if(result==J250_GPU_OK)result=J250_GPU_HW_FAULT;
    InterlockedExchange(&g->Busy,FALSE);
    if(result!=J250_GPU_OK)return CoreStatus(result);
    if(!NT_SUCCESS(status) && status!=STATUS_IO_TIMEOUT)return status;
    return ComputeSelfTest(d,NT_SUCCESS(status)?32U:0U);
}
#endif

NTSTATUS J250GpuInitialize(J250_DEVICE *d,const CM_RESOURCE_LIST *resources)
{
    static const UCHAR pm4Hash[32]={0xf7,0x8c,0x57,0xe8,0x79,0xe9,0x6a,0x2c,0x0c,0xee,0xea,0x31,0xdb,0xd3,0x0f,0x7f,0x1d,0x45,0x26,0xf9,0xc8,0x76,0xe8,0x04,0x81,0xc6,0x54,0xf0,0x8d,0xaa,0xec,0xd3};
    static const UCHAR pfpHash[32]={0xb6,0xe6,0x64,0x00,0xd4,0x6d,0x52,0xdc,0x34,0x3d,0x37,0x0b,0x94,0x36,0x2d,0x56,0x4a,0x76,0x59,0x94,0xbd,0xa4,0x7d,0xc0,0x26,0x96,0x1d,0xd4,0x7a,0x9c,0xa7,0xa9};
    J250_GPU_WINDOWS *g;const volatile ULONG *published;
    struct j250_gpu_ops gpuOps;struct j250_gpu_config config;
    struct j250_smmu_ops mmuOps;struct j250_smmu_config mmuConfig;
    NTSTATUS status;ULONG i;int result;
    if(!d || !d->Handoff || !d->Owned || d->Gpu)return STATUS_INVALID_PARAMETER;
    g=(J250_GPU_WINDOWS *)ExAllocatePoolWithTag(NonPagedPoolNx,sizeof(*g),J250_POOL_TAG);
    if(!g)return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(g,sizeof(*g));d->Gpu=g;g->InitializeStatus=STATUS_PENDING;
    J250GpuReport(d,J250_GPU_STAGE_PROBE,STATUS_PENDING);
    published=(const volatile ULONG *)((const volatile UCHAR *)d->Handoff+
        (J250_GPU_HANDOFF_ADDRESS-J250_DISPLAY_HANDOFF_ADDRESS));
    J250MemoryBarrier();
    for(i=0;i<sizeof(g->Descriptor)/sizeof(ULONG);++i)((ULONG *)&g->Descriptor)[i]=published[i];
    J250MemoryBarrier();
    if(!DescriptorValid(&g->Descriptor,d)) {status=STATUS_NOT_SUPPORTED;goto fail;}
    if(!HasResource(resources,J250_GPU_CSR_BASE,J250_GPU_CSR_BYTES) ||
       !HasResource(resources,J250_GPU_SMMU_BASE,J250_GPU_SMMU_BYTES) ||
       !HasResource(resources,J250_GPU_ARENA_BASE,J250_GPU_ARENA_BYTES)) {
        status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;
    }
    J250GpuReport(d,J250_GPU_STAGE_DESCRIPTOR,STATUS_SUCCESS);
    status=ReadFirmware(L"\\SystemRoot\\System32\\drivers\\qcom_adreno308\\a300_pm4.fw",9220U,pm4Hash,&g->Pm4Firmware);
    g->FirmwareStatus=status;if(!NT_SUCCESS(status))goto fail;
    status=ReadFirmware(L"\\SystemRoot\\System32\\drivers\\qcom_adreno308\\a300_pfp.fw",1156U,pfpHash,&g->PfpFirmware);
    g->FirmwareStatus=status;if(!NT_SUCCESS(status))goto fail;
    J250GpuReport(d,J250_GPU_STAGE_FIRMWARE,STATUS_SUCCESS);
    g->Csr=(volatile UCHAR *)Map(J250_GPU_CSR_BASE,J250_GPU_CSR_BYTES);
    g->SmmuRegisters=(volatile UCHAR *)Map(J250_GPU_SMMU_BASE,J250_GPU_SMMU_BYTES);
    /* Disjoint mappings: only the CPU-to-GPU pixel stream is write combined.
     * Keep command/fence, translation tables and self-test readback uncached. */
    g->Arena=(UCHAR *)Map(J250_GPU_ARENA_BASE,J250_GPU_UPLOAD_OFFSET);
    {
        PHYSICAL_ADDRESS pa;
        pa.QuadPart=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET;
        g->Upload=(UCHAR *)MmMapIoSpace(pa,J250_GPU_UPLOAD_BYTES,MmWriteCombined);
    }
    g->Scratch=(UCHAR *)Map(J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET,J250_GPU_SCRATCH_BYTES);
    g->Backing=(UCHAR *)ExAllocatePoolWithTag(NonPagedPoolNx,J250_GPU_IMAGE_BYTES,J250_POOL_TAG);
    if(!g->Csr || !g->SmmuRegisters || !g->Arena || !g->Upload || !g->Scratch || !g->Backing) {
        status=STATUS_INSUFFICIENT_RESOURCES;goto fail;
    }
    J250GpuReport(d,J250_GPU_STAGE_MAPPED,STATUS_SUCCESS);
    RtlZeroMemory(&gpuOps,sizeof(gpuOps));gpuOps.context=g;gpuOps.read32=GpuRead;
    gpuOps.write32=GpuWrite;gpuOps.barrier=Barrier;gpuOps.now_us=NowUs;
    gpuOps.delay_us=DelayUs;gpuOps.platform_fault=PlatformFault;
    RtlZeroMemory(&config,sizeof(config));config.chip_id=J250_GPU_PROFILE_CHIP_ID;
    config.ring_cpu=(uint32_t *)(g->Arena+J250_GPU_RING_OFFSET);
    config.ring_gpu=J250_GPU_ARENA_BASE+J250_GPU_RING_OFFSET;config.ring_dwords=J250_GPU_RING_DWORDS;
    config.fence_cpu=(volatile uint32_t *)(g->Arena+J250_GPU_CONTROL_OFFSET);
    config.fence_gpu=J250_GPU_ARENA_BASE+J250_GPU_CONTROL_OFFSET;
    config.shader_cpu=(uint32_t *)(g->Arena+J250_GPU_SHADER_OFFSET);
    config.shader_gpu=J250_GPU_ARENA_BASE+J250_GPU_SHADER_OFFSET;config.shader_bytes=J250_GPU_SHADER_BYTES;
#if J250_ENABLE_RASTER_SMOKE
    config.shader_bytes=8192U; /* Descriptor reserves0x7000; compute uses first4KiB. */
#endif
    config.private_gpu=J250_GPU_ARENA_BASE+J250_GPU_PRIVATE_OFFSET;config.private_bytes=J250_GPU_PRIVATE_BYTES;
    config.pm4_firmware=g->Pm4Firmware;config.pm4_bytes=9220U;
    config.pfp_firmware=g->PfpFirmware;config.pfp_bytes=1156U;
    config.regions[0].gpu_address=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET;
    config.regions[0].bytes=J250_GPU_UPLOAD_BYTES;config.regions[0].access=J250_GPU_READ;
    config.regions[1].gpu_address=d->Snapshot.FramebufferAddress;
    config.regions[1].bytes=d->Snapshot.FramebufferBytes;config.regions[1].access=J250_GPU_WRITE;
    config.regions[2].gpu_address=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET;
    config.regions[2].bytes=J250_GPU_SCRATCH_BYTES;config.regions[2].access=J250_GPU_WRITE;
    config.region_count=3U;
    g->Core.io=gpuOps;g->Core.config=config;
    g->HardwareTouched=TRUE;InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    if(result!=J250_GPU_OK) {status=CoreStatus(result);goto fail;}
    J250GpuReport(d,J250_GPU_STAGE_HALTED,STATUS_SUCCESS);
    RtlZeroMemory(&mmuOps,sizeof(mmuOps));mmuOps.context=g;mmuOps.read32=SmmuRead;
    mmuOps.write32=SmmuWrite;mmuOps.barrier=Barrier;mmuOps.now_us=NowUs;
    mmuOps.delay_us=DelayUs;mmuOps.sync_tables=SyncTables;mmuOps.gpu_quiesced=DmaHalted;
    RtlZeroMemory(&mmuConfig,sizeof(mmuConfig));mmuConfig.tables_cpu=g->Arena;
    mmuConfig.tables_physical=J250_GPU_ARENA_BASE;mmuConfig.tables_bytes=J250_GPU_TABLE_BYTES;
    mmuConfig.framebuffer_physical=d->Snapshot.FramebufferAddress;
    mmuConfig.framebuffer_bytes=d->Snapshot.FramebufferBytes;mmuConfig.secure_restore_confirmed=1U;
    g->SmmuResult=j250_smmu_build(&g->Smmu,&mmuOps,&mmuConfig);
    if(g->SmmuResult!=J250_SMMU_OK) {status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;}
    g->BeforeAttach[0]=SmmuRead(g,0x48);g->BeforeAttach[1]=SmmuRead(g,0x8058);
    g->SmmuResult=j250_smmu_attach(&g->Smmu,J250_GPU_TIMEOUT_US);
    if(g->SmmuResult!=J250_SMMU_OK) {status=STATUS_DEVICE_HARDWARE_ERROR;goto fail;}
    g->AfterAttach[0]=SmmuRead(g,0x48);g->AfterAttach[1]=SmmuRead(g,0x8058);
    J250GpuReport(d,J250_GPU_STAGE_SMMU,STATUS_SUCCESS);
    InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_start(&g->Core,&gpuOps,&config,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    if(result!=J250_GPU_OK) {status=CoreStatus(result);goto fail;}
    status=SelfTest(d);if(!NT_SUCCESS(status))goto fail;
    g->Enabled=TRUE;g->InitializeStatus=STATUS_SUCCESS;
    J250GpuReport(d,J250_GPU_STAGE_STARTED,STATUS_SUCCESS);return STATUS_SUCCESS;
fail:
    g->Enabled=FALSE;g->InitializeStatus=status;
    /* A rejected hardware self-test also leaves the engine held, even when
     * its completed fence already proves that CPU access would be safe. */
    if(g->HardwareTouched && (!g->Core.dma_quiesced || g->Core.submitted)) {
        InterlockedExchange(&g->Busy,TRUE);
        (void)j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
        InterlockedExchange(&g->Busy,FALSE);
    }
    J250GpuReport(d,J250_GPU_STAGE_FAILED,status);return status;
}

VOID J250GpuCpuChanged(J250_DEVICE *d)
{
    if(d->Gpu)d->Gpu->BackingValid=FALSE;
}

J250_GPU_PRESENT_RESULT J250GpuBlank(J250_DEVICE *d,NTSTATUS *failure)
{
    J250_GPU_WINDOWS *g=d->Gpu;struct j250_gpu_fill fill;int result;
    *failure=STATUS_SUCCESS;
    if(!g)return J250_GPU_PRESENT_UNUSED;
    if(!J250GpuCpuAccessSafe(d)) {
        *failure=STATUS_DEVICE_HARDWARE_ERROR;return J250_GPU_PRESENT_FAILED_BUSY;
    }
    g->BackingValid=FALSE;
    /* Never enter an engine, wait, allocate, or use normal recovery from the
     * crash display path. It can only use an already safe CPU framebuffer. */
    if(!g->Enabled || d->SystemDisplay || d->AdapterPower!=PowerDeviceD0 ||
       d->MonitorPower!=PowerDeviceD0)return J250_GPU_PRESENT_UNUSED;
    RtlZeroMemory(&fill,sizeof(fill));fill.destination_gpu=d->Snapshot.FramebufferAddress;
    fill.destination_pitch=d->Snapshot.Pitch;fill.width=J250_WIDTH;fill.height=J250_HEIGHT;
    fill.color_bgrx=0xff000000U;fill.destination_bpp=d->BytesPerPixel;
    InterlockedExchange(&g->Busy,TRUE);
    /* Crash takeover publishes SystemDisplay before checking Busy. Either it
     * sees this reservation, or this recheck prevents a later GPU dispatch. */
    if(d->SystemDisplay) {
        InterlockedExchange(&g->Busy,FALSE);*failure=STATUS_DEVICE_NOT_READY;
        return J250_GPU_PRESENT_FAILED_BUSY;
    }
    result=j250_gpu_fill(&g->Core,&fill,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    if(result==J250_GPU_OK) {
        ++g->GpuFills;J250GpuReport(d,J250_GPU_STAGE_COMPLETE,STATUS_SUCCESS);
        return J250_GPU_PRESENT_COMPLETE;
    }
    ++g->FillFailures;g->Enabled=FALSE;*failure=CoreStatus(result);
    InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    J250GpuReport(d,J250_GPU_STAGE_FAILED,*failure);
    return result==J250_GPU_OK?J250_GPU_PRESENT_FAILED_QUIESCED:J250_GPU_PRESENT_FAILED_BUSY;
}

static BOOLEAN SeedBacking(J250_DEVICE *d,BOOLEAN shared)
{
    J250_GPU_WINDOWS *g=d->Gpu;ULONG x,y;
    if(!g || !g->Backing || (!shared && !J250GpuCpuAccessSafe(d)))return FALSE;
    for(y=0;y<J250_HEIGHT;++y)for(x=0;x<J250_WIDTH;++x) {
        const volatile UCHAR *source=d->Framebuffer+(SIZE_T)y*d->Snapshot.Pitch+(SIZE_T)x*d->BytesPerPixel;
        UCHAR *target=g->Backing+((SIZE_T)y*J250_WIDTH+x)*4U;
        target[0]=source[0];target[1]=source[1];target[2]=source[2];target[3]=0xffU;
    }
    J250MemoryBarrier();g->BackingValid=TRUE;return TRUE;
}

/* Combine validated rectangles into one dispatch. Gaps retain the
 * canonical backing, including pixels moved earlier in this frame. */
static void IncludeUpdate(J250_RECT *box,const J250_RECT *rect)
{
    if(rect->left>=rect->right || rect->top>=rect->bottom)return;
    if(rect->left<box->left)box->left=rect->left;
    if(rect->top<box->top)box->top=rect->top;
    if(rect->right>box->right)box->right=rect->right;
    if(rect->bottom>box->bottom)box->bottom=rect->bottom;
}

/* Rotate a captured, tightly packed full image in cache. Never scatter
 * individual stores into the write-combined panel mapping. */
static void RotateFull(ULONG *dst,const ULONG *src,ULONG rotation)
{
    ULONG x,y,bx,by;
    if(rotation==J250_ROTATE_180){
        for(x=0;x<J250_WIDTH*J250_HEIGHT;x++)
            dst[J250_WIDTH*J250_HEIGHT-1U-x]=src[x];
        return;
    }
    for(by=0;by<J250_WIDTH;by+=16U)for(bx=0;bx<J250_HEIGHT;bx+=16U)
        for(x=bx;x<bx+16U && x<J250_HEIGHT;x++){
            ULONG row=(rotation==J250_ROTATE_90?x:J250_HEIGHT-1U-x)*J250_WIDTH;
            for(y=by;y<by+16U && y<J250_WIDTH;y++){
                ULONG col=rotation==J250_ROTATE_90?J250_WIDTH-1U-y:y;
                dst[row+col]=src[y*J250_HEIGHT+x];
            }
        }
}

/* Normal cached BGRX storage only. X is ignored on scanout. For
 * horizontal overlap use the existing nonpaged strip as a row scratch.
 * Vertical overlap is resolved by choosing traversal order. */
static BOOLEAN MoveCached(UCHAR *image,UCHAR *scratch,const J250_RECT *r,LONG sx,LONG sy)
{
    const ULONG pitch=J250_WIDTH*4U;
    ULONG i,w,h;
    if(!j250_rect_valid(r,J250_WIDTH,J250_HEIGHT) || sx<0 || sy<0)return FALSE;
    w=(ULONG)(r->right-r->left);h=(ULONG)(r->bottom-r->top);
    if((ULONG)sx>J250_WIDTH-w || (ULONG)sy>J250_HEIGHT-h)return FALSE;
    if(!w || !h || (sx==r->left && sy==r->top))return TRUE;
    if(sy==r->top && !scratch)
        return j250_move_rect(image,J250_GPU_IMAGE_BYTES,pitch,J250_WIDTH,J250_HEIGHT,4U,
                              r,sx,sy,J250_ROTATE_0)!=0;
    for(i=0;i<h;++i){
        ULONG j=r->top>sy?h-1U-i:i;
        UCHAR *from=image+((ULONG)sy+j)*pitch+(ULONG)sx*4U;
        UCHAR *to=image+((ULONG)r->top+j)*pitch+(ULONG)r->left*4U;
        if(sy==r->top){
            RtlCopyMemory(scratch,from,w*4U);
            from=scratch;
        }
        RtlCopyMemory(to,from,w*4U);
    }
    return TRUE;
}

/* For a single large update the snapshot already holds most pixels.
 * Restore untouched margins from the previous image and exchange buffers.
 * No pixels outside the validated rectangle are taken from the caller. */
static void KeepMargins(UCHAR *next,const UCHAR *prev,ULONG pitch,ULONG height,
                        const J250_RECT *r)
{
    SIZE_T first=(SIZE_T)r->top*pitch,end=(SIZE_T)r->bottom*pitch;
    SIZE_T left=(SIZE_T)r->left*4U,right=(SIZE_T)r->right*4U;
    if(first)RtlCopyMemory(next,prev,first);
    if(end<(SIZE_T)height*pitch)
        RtlCopyMemory(next+end,prev+end,(SIZE_T)height*pitch-end);
    if(left || right<pitch){
        for(SIZE_T row=first;row<end;row+=pitch){
            if(left)RtlCopyMemory(next+row,prev+row,left);
            if(right<pitch)RtlCopyMemory(next+row+right,prev+row+right,pitch-right);
        }
    }
}

static J250_GPU_PRESENT_RESULT PresentLocked(J250_DEVICE *d,ULONG width,ULONG height,
    ULONG pitch,ULONG rotation,const D3DKMT_MOVE_RECT *moves,ULONG moveCount,
    const RECT *dirty,ULONG dirtyCount,NTSTATUS *failure,BOOLEAN shared)
{
    J250_GPU_WINDOWS *g=d->Gpu;struct j250_gpu_copy job;
    J250_RECT full={0,0,(int32_t)J250_WIDTH,(int32_t)J250_HEIGHT};
    J250_RECT box={J250_WIDTH,J250_HEIGHT,0,0};
    BOOLEAN replace=d->NeedsFullPresent;
    ULONG i,y;int result;SIZE_T span,dirtyBytes=0;
    ULONG tick=KeQueryPerformanceCounter(NULL).LowPart;
    *failure=STATUS_SUCCESS;
    if(!g)return J250_GPU_PRESENT_UNUSED;
    if(!shared && !J250GpuCpuAccessSafe(d)) {
        *failure=STATUS_DEVICE_HARDWARE_ERROR;return J250_GPU_PRESENT_FAILED_BUSY;
    }
    BOOLEAN rotated=FALSE;
    if(g->Enabled && !shared && !d->SystemDisplay && d->DirectWrites &&
       d->BytesPerPixel==4 && d->Snapshot.Pitch==J250_WIDTH*4U &&
       (rotation==J250_ROTATE_90 || rotation==J250_ROTATE_180 || rotation==J250_ROTATE_270) &&
       width==((rotation&1U)?J250_HEIGHT:J250_WIDTH) &&
       height==((rotation&1U)?J250_WIDTH:J250_HEIGHT) && pitch==width*4U &&
       !moveCount && dirtyCount<=65536U && (!dirtyCount || dirty) &&
       (replace || (dirtyCount==1 && !dirty[0].left && !dirty[0].top &&
                    dirty[0].right==(LONG)width && dirty[0].bottom==(LONG)height))){
        RotateFull((ULONG *)g->Backing,(const ULONG *)d->SourceStaging,rotation);
        width=J250_WIDTH;height=J250_HEIGHT;pitch=width*4U;
        rotated=replace=TRUE;
        rotation=J250_ROTATE_0;
    }
    if(!g->Enabled || rotation!=J250_ROTATE_0 || width!=J250_WIDTH || height!=J250_HEIGHT ||
       pitch!=J250_WIDTH*4U || d->SystemDisplay) {
        ++g->CpuFallbacks;g->BackingValid=FALSE;
        J250GpuReport(d,J250_GPU_STAGE_FALLBACK,STATUS_NOT_SUPPORTED);
        return J250_GPU_PRESENT_UNUSED;
    }
    if(moveCount>65536U || dirtyCount>65536U || (moveCount&&!moves) || (dirtyCount&&!dirty)) {
        *failure=STATUS_INVALID_PARAMETER;return J250_GPU_PRESENT_FAILED_QUIESCED;
    }
    if(dirtyCount==1 && !dirty[0].left && !dirty[0].top &&
       dirty[0].right==(LONG)width && dirty[0].bottom==(LONG)height)replace=TRUE;
    if(moveCount)++g->MoveFrames;
    g->MoveRects+=moveCount;
    g->DirtyRects+=dirtyCount;
    if(replace)++g->FullFrames;
    if(rotated) {
        box=full;
    } else if(replace) {
        /* Both buffers are equal-size nonpaged pool allocations. Swap after
         * successful capture, leaving the old backing for the next snapshot.
         * Shaders and the recovery blitter set the output alpha themselves. */
        UCHAR *old=g->Backing;
        g->Backing=d->SourceStaging;d->SourceStaging=old;
        box=full;
    } else {
        if(!g->BackingValid && !SeedBacking(d,shared)) {
            *failure=STATUS_DEVICE_HARDWARE_ERROR;return J250_GPU_PRESENT_FAILED_BUSY;
        }
        for(i=0;i<moveCount;++i) {
            J250_RECT rect={moves[i].DestRect.left,moves[i].DestRect.top,
                            moves[i].DestRect.right,moves[i].DestRect.bottom};
            if(!MoveCached(g->Backing,d->RowBatch,&rect,
                           moves[i].SourcePoint.x,moves[i].SourcePoint.y))goto invalid;
            IncludeUpdate(&box,&rect);
        }
        for(i=0;i<dirtyCount;++i) {
            J250_RECT rect={dirty[i].left,dirty[i].top,dirty[i].right,dirty[i].bottom};
            SIZE_T rowBytes;
            if(!j250_rect_valid(&rect,width,height))goto invalid;
            if(rect.left==rect.right || rect.top==rect.bottom)continue;
            rowBytes=(SIZE_T)(rect.right-rect.left)*4U;
            /* Limit accounting to short lists, keeping totals within 32 bits. */
            if(dirtyCount<=32)dirtyBytes+=rowBytes*(SIZE_T)(rect.bottom-rect.top);
            if(!moveCount && dirtyCount==1 &&
               rowBytes*(SIZE_T)(rect.bottom-rect.top)>3U*J250_GPU_IMAGE_BYTES/4U){
                UCHAR *old=g->Backing;
                KeepMargins(d->SourceStaging,old,pitch,height,&rect);
                g->Backing=d->SourceStaging;d->SourceStaging=old;
            }else if(rowBytes==pitch){
                SIZE_T offset=(SIZE_T)rect.top*pitch;
                SIZE_T bytes=(SIZE_T)(rect.bottom-rect.top)*pitch;
                RtlCopyMemory(g->Backing+offset,d->SourceStaging+offset,bytes);
            }else for(y=(ULONG)rect.top;y<(ULONG)rect.bottom;y++) {
                SIZE_T offset=(SIZE_T)y*pitch+(SIZE_T)rect.left*4U;
                RtlCopyMemory(g->Backing+offset,d->SourceStaging+offset,rowBytes);
            }
            IncludeUpdate(&box,&rect);
        }
    }
    if(box.left>=box.right || box.top>=box.bottom)return J250_GPU_PRESENT_COMPLETE;
    /* Already composited, same pitch. The panel ignores X. Preserve the
     * cached canonical image for moves and do not submit a redundant copy. */
#if defined(J250_WP81)
#if J250_WIDTH != 540 || J250_HEIGHT != 960 || J250_ENABLE_RENDER_BACKEND
#error WP8.1 display-only presentation requires the native 540x960 path
#endif
    /* A full native frame can use the existing, self-tested A3xx copy
     * path. Keep small dirty updates on the write-combined CPU mapping. */
    if(!replace && !shared && d->DirectWrites && d->BytesPerPixel==4 && d->Snapshot.Pitch==pitch){
#else
    if(!shared && d->DirectWrites && d->BytesPerPixel==4 && d->Snapshot.Pitch==pitch){
#endif
        ULONG now=KeQueryPerformanceCounter(NULL).LowPart;
        UCHAR *out=(UCHAR *)d->Framebuffer;
        if(InterlockedCompareExchange(&g->Busy,TRUE,FALSE)){
            *failure=STATUS_DEVICE_BUSY;return J250_GPU_PRESENT_FAILED_BUSY;
        }
        if(d->SystemDisplay){
            InterlockedExchange(&g->Busy,FALSE);
            *failure=STATUS_DEVICE_NOT_READY;return J250_GPU_PRESENT_FAILED_BUSY;
        }
        d->UploadTicks+=now-tick;
        span=(SIZE_T)(box.right-box.left)*4U;
        SIZE_T copied=span*(SIZE_T)(box.bottom-box.top);
        /* For separated updates, leave clean pixels on the panel untouched.
         * Moves, recovery and large lists use the complete bounding box. */
        if(!replace && !moveCount && dirtyBytes && dirtyBytes<copied/2U){
            for(i=0;i<dirtyCount;i++){
                SIZE_T length=(SIZE_T)(dirty[i].right-dirty[i].left)*4U;
                if(!length)continue;
                for(y=(ULONG)dirty[i].top;y<(ULONG)dirty[i].bottom;y++){
                    SIZE_T offset=(SIZE_T)y*pitch+(SIZE_T)dirty[i].left*4U;
                    RtlCopyMemory(out+offset,g->Backing+offset,length);
                }
            }
            copied=dirtyBytes;
        }else if(span==pitch){
            SIZE_T offset=(SIZE_T)box.top*pitch;
            RtlCopyMemory(out+offset,g->Backing+offset,(SIZE_T)(box.bottom-box.top)*pitch);
        } else for(y=(ULONG)box.top;y<(ULONG)box.bottom;y++){
            SIZE_T offset=(SIZE_T)y*pitch+(SIZE_T)box.left*4U;
            RtlCopyMemory(out+offset,g->Backing+offset,span);
        }
        J250MemoryBarrier();
        d->EngineTicks+=KeQueryPerformanceCounter(NULL).LowPart-now;
        InterlockedExchange(&g->Busy,FALSE);
        g->LastPixels=(ULONG)(copied/4U);
        if(g->LastPixels<width*height)++g->PartialFrames;
        g->TotalPixelsK+=(g->LastPixels+1023U)/1024U;
        ++d->DirectFrames;g->BackingValid=TRUE;
        J250GpuReport(d,J250_GPU_STAGE_COMPLETE,STATUS_SUCCESS);
        return J250_GPU_PRESENT_COMPLETE;
    }
    /* Align to four pixels, including packed BGR24. Panel width is 540. */
    box.left&=~3;box.right=(box.right+3)&~3;
    /* Keep all eight Y lanes active even for odd-height damage.
     * The expanded rows are valid in the backing image. 960 is divisible by 8. */
    box.top&=~7;box.bottom=(box.bottom+7)&~7;
    span=(SIZE_T)(box.right-box.left)*4U;
    if(span==pitch) {
        SIZE_T offset=(SIZE_T)box.top*pitch;
        RtlCopyMemory(g->Upload+offset,g->Backing+offset,(SIZE_T)(box.bottom-box.top)*pitch);
    } else for(y=(ULONG)box.top;y<(ULONG)box.bottom;y++) {
        SIZE_T offset=(SIZE_T)y*pitch+(SIZE_T)box.left*4U;
        RtlCopyMemory(g->Upload+offset,g->Backing+offset,span);
    }
    J250MemoryBarrier();
    RtlZeroMemory(&job,sizeof(job));
    job.source_gpu=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET+(ULONG)box.top*pitch+(ULONG)box.left*4U;
    job.destination_gpu=d->Snapshot.FramebufferAddress+(ULONG)box.top*d->Snapshot.Pitch+(ULONG)box.left*d->BytesPerPixel;
    job.source_pitch=pitch;job.destination_pitch=d->Snapshot.Pitch;
    job.width=(ULONG)(box.right-box.left);job.height=(ULONG)(box.bottom-box.top);
    job.destination_bpp=d->BytesPerPixel;
    InterlockedExchange(&g->Busy,TRUE);
    if(d->SystemDisplay) {
        if(!shared){InterlockedExchange(&g->Busy,FALSE);}g->BackingValid=FALSE;
        *failure=STATUS_DEVICE_NOT_READY;return J250_GPU_PRESENT_FAILED_QUIESCED;
    }

    {
        ULONG now=KeQueryPerformanceCounter(NULL).LowPart;
        d->UploadTicks+=now-tick;
        result=j250_gpu_copy(&g->Core,&job,J250_GPU_TIMEOUT_US);
        d->EngineTicks+=KeQueryPerformanceCounter(NULL).LowPart-now;
    }
    if(!shared){InterlockedExchange(&g->Busy,FALSE);}
    if(result==J250_GPU_OK) {
        g->LastPixels=job.width*job.height;
        if(g->LastPixels<width*height)++g->PartialFrames;
        g->TotalPixelsK+=(g->LastPixels+1023U)/1024U;
        ++g->GpuPresents;g->BackingValid=TRUE;
        J250GpuReport(d,J250_GPU_STAGE_COMPLETE,STATUS_SUCCESS);return J250_GPU_PRESENT_COMPLETE;
    }
    ++g->CopyFailures;g->Enabled=FALSE;*failure=CoreStatus(result);
    InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    if(!shared){InterlockedExchange(&g->Busy,FALSE);}
    if(result!=J250_GPU_OK) {
        g->BackingValid=FALSE;J250GpuReport(d,J250_GPU_STAGE_FAILED,*failure);
        return J250_GPU_PRESENT_FAILED_BUSY;
    }
    /* A timed-out GPU may have changed any destination pixel. Replaying a
     * move against that partial output would corrupt it. Recover by copying
     * the complete canonical backing only after DMA halt is proven. */
    if(!j250_blit_rect(d->Framebuffer,d->FramebufferBytes,d->Snapshot.Pitch,J250_WIDTH,J250_HEIGHT,d->BytesPerPixel,
        g->Backing,J250_GPU_IMAGE_BYTES,J250_WIDTH*4U,J250_WIDTH,J250_HEIGHT,&full,J250_ROTATE_0)) {
        g->BackingValid=FALSE;J250GpuReport(d,J250_GPU_STAGE_FAILED,STATUS_INVALID_PARAMETER);
        return J250_GPU_PRESENT_FAILED_QUIESCED;
    }
    J250MemoryBarrier();++g->CpuFallbacks;g->BackingValid=TRUE;
    J250GpuReport(d,J250_GPU_STAGE_FALLBACK,*failure);
    return J250_GPU_PRESENT_SOFTWARE_RECOVERED;
invalid:
    g->BackingValid=FALSE;*failure=STATUS_INVALID_PARAMETER;
    return J250_GPU_PRESENT_FAILED_QUIESCED;
}

J250_GPU_PRESENT_RESULT J250GpuPresent(J250_DEVICE *d,ULONG width,ULONG height,
    ULONG pitch,ULONG rotation,const D3DKMT_MOVE_RECT *moves,ULONG moveCount,
    const RECT *dirty,ULONG dirtyCount,NTSTATUS *failure)
{
    J250_GPU_PRESENT_RESULT result;
    BOOLEAN shared=FALSE;
#if J250_ENABLE_RENDER_BACKEND
    J250_WDDM_BACKEND *backend=d->Gpu?d->Gpu->Backend:NULL;
    if(backend){
        *failure=J250WddmBeginDisplay(backend);
        if(!NT_SUCCESS(*failure))return J250_GPU_PRESENT_FAILED_BUSY;
        shared=TRUE;
    }
#endif
    result=PresentLocked(d,width,height,pitch,rotation,moves,moveCount,dirty,dirtyCount,failure,shared);
#if J250_ENABLE_RENDER_BACKEND
    if(shared)J250WddmEndDisplay(backend);
#endif
    return result;
}

NTSTATUS J250GpuStop(J250_DEVICE *d)
{
    J250_GPU_WINDOWS *g=d->Gpu;int result;
    if(!g)return STATUS_SUCCESS;
#if J250_ENABLE_RENDER_BACKEND
    if(g->RenderLeased)return STATUS_DEVICE_BUSY;
#endif
    g->Enabled=FALSE;g->BackingValid=FALSE;
    if(!g->HardwareTouched)return STATUS_SUCCESS;
    InterlockedExchange(&g->Busy,TRUE);
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    InterlockedExchange(&g->Busy,FALSE);
    if(result!=J250_GPU_OK) {
        NTSTATUS status=CoreStatus(result);J250GpuReport(d,J250_GPU_STAGE_FAILED,status);return status;
    }
    J250GpuReport(d,J250_GPU_STAGE_QUIESCED,STATUS_SUCCESS);
    if(g->Smmu.state==J250_SMMU_ATTACHED) {
        g->SmmuResult=j250_smmu_detach(&g->Smmu,J250_GPU_TIMEOUT_US);
        if(g->SmmuResult!=J250_SMMU_OK) {
            J250GpuReport(d,J250_GPU_STAGE_FAILED,STATUS_DEVICE_HARDWARE_ERROR);
            return STATUS_DEVICE_HARDWARE_ERROR;
        }
    }
    if(g->Smmu.state==J250_SMMU_POISONED)return STATUS_DEVICE_HARDWARE_ERROR;
    J250GpuReport(d,J250_GPU_STAGE_STOPPED,STATUS_SUCCESS);return STATUS_SUCCESS;
}

VOID J250GpuUnmap(J250_DEVICE *d)
{
    J250_GPU_WINDOWS *g=d->Gpu;
    if(!g)return;
    /* This function never tries to turn an uncertain DMA lifetime into a
     * successful teardown. Its caller must first complete J250GpuStop. */
    if(!J250GpuCpuAccessSafe(d) ||
       (g->HardwareTouched && (!g->Core.dma_quiesced ||
        g->Smmu.state==J250_SMMU_ATTACHED || g->Smmu.state==J250_SMMU_POISONED)))return;
    if(g->Scratch)MmUnmapIoSpace(g->Scratch,J250_GPU_SCRATCH_BYTES);
    if(g->Upload)MmUnmapIoSpace(g->Upload,J250_GPU_UPLOAD_BYTES);
    if(g->Arena)MmUnmapIoSpace(g->Arena,J250_GPU_UPLOAD_OFFSET);
    if(g->SmmuRegisters)MmUnmapIoSpace((PVOID)g->SmmuRegisters,J250_GPU_SMMU_BYTES);
    if(g->Csr)MmUnmapIoSpace((PVOID)g->Csr,J250_GPU_CSR_BYTES);
    if(g->Backing)ExFreePoolWithTag(g->Backing,J250_POOL_TAG);
    if(g->Pm4Firmware)ExFreePoolWithTag(g->Pm4Firmware,J250_POOL_TAG);
    if(g->PfpFirmware)ExFreePoolWithTag(g->PfpFirmware,J250_POOL_TAG);
    d->Gpu=NULL;ExFreePoolWithTag(g,J250_POOL_TAG);
}


#if J250_ENABLE_RENDER_BACKEND
NTSTATUS J250GpuLease(J250_DEVICE *d,J250_GPU_LEASE *lease)
{
    J250_GPU_WINDOWS *g;
    if(!d || !lease || !lease->Backend || !(g=d->Gpu) || KeGetCurrentIrql()!=PASSIVE_LEVEL ||
       g->RenderLeased || !g->Enabled || g->Core.state!=J250_GPU_READY ||
       g->Core.submitted || d->SystemDisplay)return STATUS_DEVICE_NOT_READY;
    if(InterlockedCompareExchange(&g->Busy,TRUE,FALSE)!=FALSE)return STATUS_DEVICE_BUSY;
    if(d->SystemDisplay) {InterlockedExchange(&g->Busy,FALSE);return STATUS_DEVICE_NOT_READY;}
    g->Backend=lease->Backend;g->RenderLeased=TRUE;g->BackingValid=FALSE;
    lease->Core=&g->Core;lease->Smmu=&g->Smmu;lease->SavedConfig=g->Core.config;
    return STATUS_SUCCESS;
}
NTSTATUS J250GpuReleaseLease(J250_DEVICE *d,J250_GPU_LEASE *lease)
{
    J250_GPU_WINDOWS *g;
    if(!d || !lease || !(g=d->Gpu) || !g->RenderLeased || lease->Core!=&g->Core ||
       !g->Core.dma_quiesced || g->Core.submitted || g->Smmu.state!=J250_SMMU_BLOCKED)
        return STATUS_DEVICE_HARDWARE_ERROR;
    if(g->Backend!=lease->Backend || lease->Smmu!=&g->Smmu)return STATUS_INVALID_PARAMETER;
    g->Enabled=FALSE;
    if(d->Started && d->Owned && !d->SystemDisplay && d->AdapterPower==PowerDeviceD0){
        NTSTATUS status=J250RestoreDisplayEngine(lease,J250_GPU_TIMEOUT_US);
        if(!NT_SUCCESS(status))return status;
        g->Enabled=TRUE;
    }else g->Core.config=lease->SavedConfig;
    d->NeedsFullPresent=TRUE;
    g->BackingValid=FALSE;g->Backend=NULL;g->RenderLeased=FALSE;
    RtlZeroMemory(lease,sizeof(*lease));InterlockedExchange(&g->Busy,FALSE);
    return STATUS_SUCCESS;
}
#endif

#if J250_ENABLE_RASTER_SMOKE
#include "j250_draw.h"
#if J250_ENABLE_RENDER_BACKEND
/* Called by the sole render worker with the backend mutex held. VidMm
 * placement and the pin for every page were checked by ValidateBindings. */
NTSTATUS J250ScheduledDraw(J250_DEVICE *d,const J250_KMD_ALLOCATION_SNAPSHOT *t,
                            const J250_KMD_ALLOCATION_SNAPSHOT *src,
                            const struct j250_render_command *vertices,ULONG n)
{
    J250_GPU_WINDOWS *g=d->Gpu;
    struct j250_gpu_raster draw={0};
    volatile ULONG *v;
    ULONG clock,i,j;
    int result,halt;
    if(!g||!g->RenderLeased||!g->Enabled||!g->Upload||d->SystemDisplay||
       !d->Started||!d->Owned||!t||!vertices||!n||n%3U||n>J250_RENDER_MAX_COMMANDS||
       t->SubresourceCount!=1||!j250_render_color32(t->Description.format)||
       !(t->Description.bind_flags&J250_RENDER_BIND_RENDER_TARGET)||
       t->GpuAddress<J250_VM_BASE||t->GpuAddress>=J250_VM_BASE+J250_VM_BYTES||
       t->ByteLength>J250_VM_BASE+J250_VM_BYTES-t->GpuAddress)return STATUS_INVALID_PARAMETER;
    draw.color_layout=t->Description.format==J250_RENDER_FORMAT_RGBA8?1u:t->Description.format==J250_RENDER_FORMAT_BGRX8?2u:0u;
    draw.destination_gpu=t->GpuAddress;draw.destination_pitch=t->Subresource[0].row_pitch;
    draw.width=t->Description.width;draw.height=t->Description.height;
    if(!draw.width||!draw.height||draw.width>4096U||draw.height>4096U||
       draw.destination_pitch<draw.width*4U||(draw.destination_pitch&127U)||
       (ULONGLONG)draw.height*draw.destination_pitch>t->ByteLength)return STATUS_INVALID_PARAMETER;
    draw.vertices_gpu=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET+0x4000U;
    draw.vertex_count=n;draw.blend=vertices[0].word[15]&3U;
    draw.cull=(vertices[0].word[15]>>2)&7U;draw.clip=(vertices[0].word[15]>>5)&1U;
    draw.left=(vertices[0].word[14]>>8)&1023U;draw.top=vertices[0].word[14]>>18;
    draw.right=(vertices[0].word[15]>>8)&1023U;draw.bottom=vertices[0].word[15]>>18;
    struct j250_gpu_texture tex={0};
    ULONG stride=src?12:8;
    if(src){
        if(src==t||src->SubresourceCount!=1||!j250_render_color32(src->Description.format)||
           !(src->Description.bind_flags&J250_RENDER_BIND_SHADER_RESOURCE))return STATUS_INVALID_PARAMETER;
        tex.color_layout=src->Description.format==J250_RENDER_FORMAT_RGBA8?1u:src->Description.format==J250_RENDER_FORMAT_BGRX8?2u:0u;
        if(vertices[0].word[14]&J250_TEXTURE_RGB_ONLY)
            tex.color_layout=tex.color_layout==1u?3u:2u;
        tex.address=src->GpuAddress;tex.bytes=src->ByteLength;tex.pitch=src->Subresource[0].row_pitch;
        tex.width=src->Description.width;tex.height=src->Description.height;tex.sampler=vertices[0].word[14]&63U;
    }
    v=(volatile ULONG *)(g->Upload+0x4000U);
    for(i=0;i<n;i++){
        if(vertices[i].word[0]!=(src?J250_RENDER_TEXTURE_VERTEX:J250_RENDER_COLOR_VERTEX)||vertices[i].word[2]!=t->CoreHandle)
            return STATUS_INVALID_PARAMETER;
        for(j=0;j<8;j++)v[i*stride+j]=vertices[i].word[3+j];
        if(src){
            if(vertices[i].word[11]!=src->CoreHandle||(vertices[i].word[14]&63U)!=tex.sampler)return STATUS_INVALID_PARAMETER;
            v[i*stride+8]=vertices[i].word[12];v[i*stride+9]=vertices[i].word[13];
            v[i*stride+10]=0;v[i*stride+11]=0x3f800000;
        }
    }
    J250MemoryBarrier();
    clock=GpuRead(g,0x40U);
    if(clock==MAXULONG)return STATUS_DEVICE_HARDWARE_ERROR;
    GpuWrite(g,0x40U,0);
    if(src)JP_RUN(g->Core.profile,JP_DRAW,result=j250_gpu_raster_texture(&g->Core,&draw,&tex,J250_GPU_TIMEOUT_US));
    else JP_RUN(g->Core.profile,JP_DRAW,result=j250_gpu_raster_triangle(&g->Core,&draw,J250_GPU_TIMEOUT_US));
#ifdef J250_RT_STREAM
    /* Synchronous fixed draws have already retired fence, RPTR and busy.
     * The backend owns the context transition before the next compute job. */
    if(result==J250_GPU_OK&&g->Core.state==J250_GPU_READY&&!g->Core.submitted&&
       !g->Core.inflight&&!g->Core.dma_quiesced&&!g->Core.platform_status&&
       !g->Core.irq_status&&!d->SystemDisplay){
        GpuWrite(g,0x40U,clock);
        ++g->DrawSerial;g->DrawWord=n;g->DrawFence=g->DrawSerial;
        return STATUS_SUCCESS;
    }
#endif
    JP_RUN(g->Core.profile,JP_RESET,halt=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US));
    if(halt!=J250_GPU_OK)return CoreStatus(halt);
    GpuWrite(g,0x40U,clock);
    if(result!=J250_GPU_OK)return CoreStatus(result);
    if(g->Core.platform_status||g->Core.irq_status||d->SystemDisplay)return STATUS_DEVICE_HARDWARE_ERROR;
    JP_RUN(g->Core.profile,JP_RESET,result=j250_gpu_restart(&g->Core,J250_GPU_TIMEOUT_US));
    if(result==J250_GPU_OK){++g->DrawSerial;g->DrawWord=n;g->DrawFence=g->DrawSerial;}
    return CoreStatus(result);
}
#endif
DXGKDDI_ESCAPE J250DrawEscape;
NTSTATUS APIENTRY J250DrawEscape(CONST HANDLE adapter, CONST DXGKARG_ESCAPE *args)
{
    J250_DEVICE *d=(J250_DEVICE *)adapter;
    J250_GPU_WINDOWS *g;
    J250_DRAW *io;
    ULONG bg,i,clock,count=3U;
    J250_DRAW_BATCH *batch=NULL;
    volatile ULONG *upload,*target;
    struct j250_gpu_raster draw;
    int result;
    BOOLEAN shared=FALSE;
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    if(!d || !args || (args->PrivateDriverDataSize!=sizeof(J250_DRAW) &&
       args->PrivateDriverDataSize!=sizeof(J250_DRAW_BATCH)) ||
       !args->pPrivateDriverData || ((ULONG_PTR)args->pPrivateDriverData&3U) ||
       KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    io=(J250_DRAW *)args->pPrivateDriverData;
    if(args->PrivateDriverDataSize==sizeof(J250_DRAW_BATCH)){
        batch=(J250_DRAW_BATCH *)io;
        if(io->magic!=J250_BATCH_MAGIC)return STATUS_NOT_SUPPORTED;
        count=batch->count;
        if(!count||count>J250_MAX_VERTICES||count%3U)return STATUS_INVALID_PARAMETER;
    }else if(io->magic!=J250_DRAW_MAGIC)return STATUS_NOT_SUPPORTED;
    io->result=0;io->fence=0;
    /* The hardware target is BGRA. The development ABI returns RGBA. */
    bg=io->background;
    bg=(bg&0xff00ff00U)|((bg&255U)<<16)|((bg>>16)&255U);
    ExAcquireFastMutex(&d->PresentMutex);
    g=d->Gpu;
    if(!g || !d->Started || !d->Owned || d->SystemDisplay ||
       d->AdapterPower!=PowerDeviceD0 || d->MonitorPower!=PowerDeviceD0 ||
       !g->Enabled || g->SelfTestMask!=63U)goto done;
#if J250_ENABLE_RENDER_BACKEND
    if(g->RenderLeased){
        status=J250WddmBeginDisplay(g->Backend);
        if(!NT_SUCCESS(status))goto done;
        shared=TRUE;
        status=STATUS_DEVICE_NOT_READY;
    }else
#endif
    if(!J250GpuCpuAccessSafe(d)||g->Core.state!=J250_GPU_READY||
       InterlockedCompareExchange(&g->Busy,TRUE,FALSE))goto done;
    if(d->SystemDisplay)goto release;
    /* Separate from the startup oracle and normal upload, using its idle arena. */
    upload=(volatile ULONG *)(g->Upload+0x4000U);
    target=(volatile ULONG *)(g->Scratch+0x10000U);
    /* Capture each input once into the exclusively reserved upload arena.
     * Invalid data never reaches the command processor. */
    for(i=0;i<count*8U;i++){
        ULONG value=i<24U?io->vertices[i]:batch->extra[i-24U];
        if((value&0x7fffffffU)>0x3f800000U ||
           ((i&7U)>=2U && value>0x3f800000U) ||
           ((i&7U)==3U && value!=0x3f800000U)){
            status=STATUS_INVALID_PARAMETER;goto release;
        }
        upload[i]=value;
    }
    for(i=0;i<4096U;++i)target[i]=bg;
    target[-1]=target[4096]=0x6ba519d3U;
    J250MemoryBarrier();
    RtlZeroMemory(&draw,sizeof(draw));
    draw.destination_gpu=J250_GPU_ARENA_BASE+J250_GPU_SCRATCH_OFFSET+0x10000U;
    draw.destination_pitch=256U;draw.width=64U;draw.height=64U;
    draw.vertices_gpu=J250_GPU_ARENA_BASE+J250_GPU_UPLOAD_OFFSET+0x4000U;
    draw.vertex_count=count;
    clock=GpuRead(g,0x40U);
    if(clock==0xffffffffU)goto release;
    GpuWrite(g,0x40U,0);
    result=j250_gpu_raster_triangle(&g->Core,&draw,J250_GPU_TIMEOUT_US);
    J250MemoryBarrier();
    status=CoreStatus(result);
    if(result==J250_GPU_OK && (target[-1]!=0x6ba519d3U || target[4096]!=0x6ba519d3U))
        status=STATUS_DATA_ERROR;
    if(NT_SUCCESS(status)) {
        for(i=0;i<4096U;++i) {
            ULONG pixel=target[i];
            io->pixels[i]=(pixel&0xff00ff00U)|((pixel&255U)<<16)|((pixel>>16)&255U);
        }
    }
    /* A3xx retains graphics state across idle. Reinitialize before allowing
     * the desktop compute shader to run. Never reuse an unhalted ring. */
    result=j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    if(result==J250_GPU_OK) {
        GpuWrite(g,0x40U,clock);
        if(NT_SUCCESS(status) && !g->Core.platform_status && !g->Core.irq_status && !d->SystemDisplay)
            result=j250_gpu_restart(&g->Core,J250_GPU_TIMEOUT_US);
        else if(NT_SUCCESS(status))status=STATUS_DEVICE_HARDWARE_ERROR;
    }
    if(result!=J250_GPU_OK) {
        status=CoreStatus(result);
        if(!g->Core.dma_quiesced)(void)j250_gpu_quiesce(&g->Core,J250_GPU_TIMEOUT_US);
    }
    if(NT_SUCCESS(status)) {
        /* Submission serial spans resets. Hardware fences restart at 1. */
        if(++g->DrawSerial==0U)++g->DrawSerial;
        g->DrawFence=g->DrawSerial;g->DrawWord=count;
        io->fence=g->DrawSerial;
        io->result=J250_DRAW_COMPLETE;
    } else {
        g->Enabled=FALSE;g->BackingValid=FALSE;
    }
release:
#if J250_ENABLE_RENDER_BACKEND
    if(shared)J250WddmEndDisplay(g->Backend);
#endif
    if(!shared)InterlockedExchange(&g->Busy,FALSE);
done:
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}
#endif
