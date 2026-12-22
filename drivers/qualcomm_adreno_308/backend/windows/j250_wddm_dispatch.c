/* SPDX-License-Identifier: MIT */
#include "j250_wddm_backend.h"
#ifdef J250_WP81_RENDER
#include "j250_gpu_diagnostics.h"
/* Sole WP render build: reserve JGD1 slots 0..5 for startup diagnostics.
 * The display-only build uses these for copy statistics. */
static void StartupResult(J250_DEVICE *d,ULONG slot,NTSTATUS status)
{
    if(d && d->Handoff){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        r->Reserved[slot+1]=(ULONG)status;
        J250MemoryBarrier();
        InterlockedIncrement((volatile LONG *)&r->Reserved[slot]);
    }
}
#endif

/* Parent PnP owns the adapter. Call attach after the display and GPU have
 * started. Detach under OS stop exclusion after draining callbacks and DPCs,
 * before releasing mappings. A failed rollback retains the lease for retry. */
NTSTATUS J250WddmAttach(J250_DEVICE *d,const CM_RESOURCE_LIST *resources)
{
    NTSTATUS status;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!d||!resources)return STATUS_INVALID_PARAMETER;
    if(d->RenderBackend||d->RenderOnline)return STATUS_DEVICE_BUSY;
    if(!d->Started||!d->Owned||d->SystemDisplay||d->AdapterPower!=PowerDeviceD0)
        return STATUS_DEVICE_NOT_READY;
    status=J250WddmBackendCreate(d,resources,&d->RenderBackend);
    d->RenderSuspended=FALSE;
    d->RenderOnline=NT_SUCCESS(status);
    return status;
}

NTSTATUS J250WddmDetach(J250_DEVICE *d)
{
    NTSTATUS status;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL||!d)return STATUS_INVALID_PARAMETER;
    d->RenderOnline=FALSE;
    if(!d->RenderBackend)return STATUS_SUCCESS;
    status=J250WddmBackendDestroy(d->RenderBackend);
    if(NT_SUCCESS(status))d->RenderBackend=NULL;
    return status;
}

static J250_RENDER_KMD_ADAPTER *DisplayAdapter(const J250_DEVICE *d)
{
    return d&&d->RenderOnline?J250WddmBackendAdapter(d->RenderBackend):NULL;
}

/* Only adapter-level DDIs receive a J250_DEVICE. Device and context handles
 * must pass through unchanged, including Present, Render and RenderKm. */
#ifdef J250_WD_TRACE
static __declspec(noinline) void Flight(J250_DEVICE *d,ULONG slot,ULONG phase)
{
#ifdef J250_WP81_TIMING
    if(slot>=6 && slot<=11)return;
#endif
    if(d&&d->Handoff){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        r->Reserved[slot]=0xf0000000u|(phase<<24)|((ULONG)KeQueryInterruptTime()&0xffffffu);
    }
}
#else
#define Flight(d,s,p) ((void)0)
#endif
static VOID APIENTRY DisplayRenderDpc(CONST PVOID handle)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    Flight(handle,6,1);
    if(a)J250RenderKmdDpc(a);
    Flight(handle,6,2);
}

static NTSTATUS APIENTRY DisplayCreateDevice(CONST HANDLE handle, DXGKARG_CREATEDEVICE *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    NTSTATUS result=J250RenderCreateDevice(a,args);
#ifdef J250_WP81_RENDER
    StartupResult(handle,2,result);
#endif
    J250BootValue(L"CreateDevice60",result);return result;
}

#ifdef J250_WD_ALLOCATION_LOG
/* Diagnostic only: ARM WP 9651 watchdog.sys, WdError category 2.
 * Report only page offsets of call sites, never the event payload. */
__declspec(dllimport) ULONG NTAPI WdLogGetRecentEvents(ULONG,ULONG,PVOID,ULONG);
static void AllocationLog(J250_DEVICE *d)
{
    ULONG records[3][8]={0};
    if(!d->Handoff || KeGetCurrentIrql()!=PASSIVE_LEVEL)return;
    volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
        ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
    WdLogGetRecentEvents(2,3,records,sizeof(records));
    r->Reserved[23]=(records[0][2]&4095)|((records[1][2]&4095)<<12);
    r->Reserved[24]=records[2][2]&4095;
}
#endif
static NTSTATUS APIENTRY DisplayCreateAllocation(CONST HANDLE handle, DXGKARG_CREATEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    Flight(handle,7,1);
    NTSTATUS result=J250RenderCreateAllocation(a,args);
#ifdef J250_WP81_RENDER
    StartupResult(handle,4,result);
#ifdef J250_WD_TRACE
#ifdef J250_WD_ALLOCATION_LOG
    AllocationLog(handle);
#endif
#endif
#endif
    J250BootValue(L"CreateAllocation60",result);Flight(handle,7,2);return result;
}

static NTSTATUS APIENTRY DisplayDestroyAllocation(CONST HANDLE handle, CONST DXGKARG_DESTROYALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    Flight(handle,8,1);
    NTSTATUS result=J250RenderDestroyAllocation(a,args);
    Flight(handle,8,2);return result;
}

static NTSTATUS APIENTRY DisplayDescribeAllocation(CONST HANDLE handle, DXGKARG_DESCRIBEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    { NTSTATUS result=J250RenderDescribeAllocation(a,args); J250BootValue(L"DescribeAllocation60",result); return result; }
}

static NTSTATUS APIENTRY DisplayStandardAllocation(CONST HANDLE handle, DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    { NTSTATUS result=J250RenderStandardAllocation(a,args); J250BootValue(L"StandardAllocation60",result);return result; }
}

static NTSTATUS APIENTRY DisplayQuerySegments(CONST HANDLE handle, CONST DXGKARG_QUERYADAPTERINFO *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!args)return STATUS_INVALID_PARAMETER;
#ifdef J250_WP81_RENDER
    if(args->Type==DXGKQAITYPE_UMDRIVERPRIVATE && a){
#ifdef J250_WP81_TIMING
        if(!args->InputDataSize && args->pOutputData && args->OutputDataSize==192){
            RtlZeroMemory(args->pOutputData,192);
            *(ULONG *)args->pOutputData=J250_RENDER_DIAG_MAGIC;
            return STATUS_SUCCESS;
        }
#endif
        if(!args->InputDataSize && args->pOutputData && args->OutputDataSize>=64 &&
           args->OutputDataSize<192 && !(args->OutputDataSize&3)){
            J250_DEVICE *d=handle;
            ULONG step=args->OutputDataSize/4-16;
            if(!d->Handoff)return STATUS_DEVICE_NOT_READY;
            volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
                ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
            RtlZeroMemory(args->pOutputData,args->OutputDataSize);
            /* FRAME emits a start marker before each device's first error.
             * Keep the latest record instead of ORing unrelated processes. */
            if(step>=30){
                InterlockedExchange((volatile LONG *)&r->Reserved[22],(LONG)(1U<<step));
                InterlockedIncrement((volatile LONG *)&r->Reserved[24]);
            }else InterlockedOr((volatile LONG *)&r->Reserved[22],(LONG)(1U<<step));
            return STATUS_SUCCESS;
        }
        NTSTATUS status=J250RenderQuerySegments(a,args);
        StartupResult(handle,0,status);
        J250BootValue(L"UmdInputBytes",args->InputDataSize);
        J250BootValue(L"UmdOutputBytes",args->OutputDataSize);
        J250BootValue(L"UmdQueryStatus",status);
        return status;
    }
#endif
    J250BootValue(L"AdapterQuery",args->Type);
    if(args->Type==DXGKQAITYPE_DRIVERCAPS){
        DXGK_DRIVERCAPS *c=args->pOutputData;
        J250BootValue(L"CapsBytes",args->OutputDataSize);
        J250BootValue(L"CapsExpected",sizeof(*c));
        if(!handle || !c || args->OutputDataSize<sizeof(*c))return STATUS_INVALID_PARAMETER;
        RtlZeroMemory(c,sizeof(*c));
        c->HighestAcceptableAddress.QuadPart=0xffffffffULL;
        c->WDDMVersion=DXGKDDI_WDDMv1_2;
        c->SupportNonVGA=TRUE;
        c->PresentationCaps.NoScreenToScreenBlt=TRUE;
        c->PresentationCaps.NoOverlapScreenBlt=TRUE;
        c->PresentationCaps.NoSameBitmapAlphaBlend=TRUE;
        c->PresentationCaps.NoSameBitmapStretchBlt=TRUE;
        c->PresentationCaps.NoSameBitmapTransparentBlt=TRUE;
        c->MaxAllocationListSlotId=J250_RENDER_MAX_ALLOCATION_LIST-1U;
        /* The primary lives in system RAM behind the GPU-only SMMU.
         * There is no CPU I/O range for the aperture. */
        c->MemoryManagementCaps.SectionBackedPrimary=TRUE;
#ifdef J250_WP81_RENDER
        /* Shared native primaries are selectable by J250RenderSelectPrimary. */
        c->SupportDirectFlip=TRUE;
#endif
        c->ApertureSegmentCommitLimit=J250_VM_BYTES;
        c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
        /* Patch and SubmitCommand consume hContext even with one physical node. */
        c->SchedulingCaps.MultiEngineAware=TRUE;
        c->SchedulingCaps.VSyncPowerSaveAware=TRUE;
        c->SchedulingCaps.PreemptionAware=TRUE;
        c->SchedulingCaps.CancelCommandAware=TRUE;
        /* Adapter-wide TDR is implemented; per-engine hardware reset is not yet wired. */
        c->SupportPerEngineTDR=FALSE;
        c->PreemptionCaps.GraphicsPreemptionGranularity=D3DKMDT_GRAPHICS_PREEMPTION_DMA_BUFFER_BOUNDARY;
        c->PreemptionCaps.ComputePreemptionGranularity=D3DKMDT_COMPUTE_PREEMPTION_DMA_BUFFER_BOUNDARY;
        return STATUS_SUCCESS;
    }
    if(!a)return STATUS_DEVICE_NOT_READY;
    { NTSTATUS result=J250RenderQuerySegments(a,args); J250BootValue(L"SegmentResult",result);return result; }
}

static NTSTATUS APIENTRY DisplayBuildPagingBuffer(CONST HANDLE handle, DXGKARG_BUILDPAGINGBUFFER *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    Flight(handle,9,1);
    NTSTATUS result=J250RenderBuildPagingBuffer(a,args);
#ifdef J250_WD_TRACE
    J250_DEVICE *d=handle;
    if(args&&d->Handoff){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
#ifndef J250_WP81_TIMING
        ULONG pages=0;
        if(args->Operation==DXGK_OPERATION_MAP_APERTURE_SEGMENT)
            pages=(ULONG)args->MapApertureSegment.NumberOfPages;
        else if(args->Operation==DXGK_OPERATION_UNMAP_APERTURE_SEGMENT)
            pages=(ULONG)args->UnmapApertureSegment.NumberOfPages;
        r->Reserved[12]=(args->Operation<<24)|pages;
#endif
        if(!NT_SUCCESS(result))r->Reserved[13]=result;
    }
#endif
    Flight(handle,9,2);
    J250BootValue(L"BuildPagingBuffer60",result);
    if(args && !NT_SUCCESS(result))J250BootValue(L"FailedPagingOp60",args->Operation);
    Flight(handle,9,3);return result;
}

static NTSTATUS APIENTRY DisplayPatch(CONST HANDLE handle,CONST DXGKARG_PATCH *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    Flight(handle,16,1);
    NTSTATUS result=J250RenderPatch(a,args);
    Flight(handle,16,NT_SUCCESS(result)?2:3);
#ifdef J250_WD_PATCH_LOG
    J250_DEVICE *d=handle;
    if(args&&d->Handoff&&!NT_SUCCESS(result)){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        r->Reserved[16]=0xe0000000u|(KeGetCurrentIrql()<<24)|
            ((args->Flags.Value&255)<<16)|((args->AllocationListSize&255)<<8)|
            (args->PatchLocationListSubmissionLength&255);
    }
#endif
    return result;
}

static NTSTATUS APIENTRY DisplaySubmitCommand(CONST HANDLE handle,CONST DXGKARG_SUBMITCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    Flight(handle,10,1);
    NTSTATUS result=J250RenderSubmitCommand(a,args);
#ifdef J250_WD_TRACE
    J250_DEVICE *d=handle;
    if(args&&d->Handoff&&(args->Flags.Present||args->Flags.Flip||!NT_SUCCESS(result))){
        volatile J250_GPU_DIAGNOSTICS *r=(volatile J250_GPU_DIAGNOSTICS *)
            ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET);
        InterlockedOr((volatile LONG *)&r->Reserved[13],
            (args->Flags.Value&255u)<<(NT_SUCCESS(result)?0:8));
    }
#endif
    Flight(handle,10,NT_SUCCESS(result)?2:3);return result;
}

static NTSTATUS APIENTRY DisplayCancelCommand(CONST HANDLE handle,CONST DXGKARG_CANCELCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderCancelCommand(a,args);
}

static NTSTATUS APIENTRY DisplayPreemptCommand(CONST HANDLE handle,CONST DXGKARG_PREEMPTCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderPreemptCommand(a,args);
}

static NTSTATUS APIENTRY DisplayQueryCurrentFence(CONST HANDLE handle,DXGKARG_QUERYCURRENTFENCE *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderQueryCurrentFence(a,args);
}

static NTSTATUS APIENTRY DisplayResetFromTimeout(CONST HANDLE handle)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderResetFromTimeout(a);
}

static NTSTATUS APIENTRY DisplayRestartFromTimeout(CONST HANDLE handle)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderRestartFromTimeout(a);
}

static NTSTATUS APIENTRY DisplayQueryDependentEngineGroup(CONST HANDLE handle,
    DXGKARG_QUERYDEPENDENTENGINEGROUP *args)
{
    if(!DisplayAdapter(handle))return STATUS_DEVICE_NOT_READY;
    if(!args||args->NodeOrdinal)return STATUS_INVALID_PARAMETER;
    args->DependentNodeOrdinalMask=1U;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DisplayQueryEngineStatus(CONST HANDLE handle,
    DXGKARG_QUERYENGINESTATUS *args)
{
    const J250_DEVICE *d=handle;
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a||!d)return STATUS_DEVICE_NOT_READY;
    if(!args||args->NodeOrdinal)return STATUS_INVALID_PARAMETER;
    args->EngineStatus.Responsive=(d->Started && d->RenderOnline && !d->RenderSuspended)?TRUE:FALSE;
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DisplayResetEngine(CONST HANDLE handle,
    DXGKARG_RESETENGINE *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    DXGKARG_QUERYCURRENTFENCE fence={0};
    NTSTATUS status;
    if(!a)return STATUS_DEVICE_NOT_READY;
    if(!args||args->NodeOrdinal)return STATUS_INVALID_PARAMETER;
    status=J250RenderResetFromTimeout(a);
    if(!NT_SUCCESS(status))return status;
    status=J250RenderQueryCurrentFence(a,&fence);
    if(NT_SUCCESS(status))args->LastAbortedFenceId=fence.CurrentFence;
    return J250RenderRestartFromTimeout(a);
}

/* The fixed panel accepts true colour only. */
static NTSTATUS APIENTRY DisplayPalette(CONST HANDLE h, CONST DXGKARG_SETPALETTE *p)
{
    if(!h||!p||p->VidPnSourceId)return STATUS_INVALID_PARAMETER;
    return p->NumEntries?STATUS_NOT_SUPPORTED:STATUS_SUCCESS;
}
static NTSTATUS APIENTRY DisplayEscape(CONST HANDLE h, CONST DXGKARG_ESCAPE *c)
{
    return h && c ? STATUS_NOT_SUPPORTED : STATUS_INVALID_PARAMETER;
}
static NTSTATUS APIENTRY DisplayDebug(CONST HANDLE h, CONST DXGKARG_COLLECTDBGINFO *info)
{
    const J250_DEVICE *d=h;
    ULONG state[6];
    if(!d||!info||!info->pBuffer)return STATUS_INVALID_PARAMETER;
    if(info->BufferSize<sizeof(state))return STATUS_BUFFER_TOO_SMALL;
    state[0]=info->Reason;
    state[1]=d->Started;
    state[2]=d->Owned;
    state[3]=d->RenderOnline;
    state[4]=d->RenderSuspended;
    state[5]=d->Rotation;
    RtlCopyMemory(info->pBuffer,state,sizeof(state));
    return STATUS_SUCCESS;
}

static NTSTATUS APIENTRY DisplayOpen(CONST HANDLE h,CONST DXGKARG_OPENALLOCATION *args)
{
    NTSTATUS result=J250RenderOpenAllocation(h,args);
    J250BootValue(L"Open60",result);
    if(args)J250BootValue(L"OpenBytes60",args->PrivateDriverSize);
    return result;
}
static NTSTATUS APIENTRY DisplayContext(CONST HANDLE h,DXGKARG_CREATECONTEXT *args)
{
    NTSTATUS result=J250RenderCreateContext(h,args);
    J250BootValue(L"Context60",result);
    if(args)J250BootValue(L"Engine60",args->EngineAffinity);
    return result;
}
/* A partial development table. Capability declarations and scanout are
 * deliberately left to the full adapter before DxgkInitialize. */
VOID J250WddmBindDisplayDdis(DRIVER_INITIALIZATION_DATA *table)
{
    J250RenderBindDdis(table);
    table->DxgkDdiOpenAllocation=DisplayOpen;
    table->DxgkDdiCreateContext=DisplayContext;
    table->DxgkDdiSetPalette=DisplayPalette;
    table->DxgkDdiEscape=DisplayEscape;
    table->DxgkDdiCollectDbgInfo=DisplayDebug;
    table->DxgkDdiSetVidPnSourceAddress=J250WddmSetSource;
    table->DxgkDdiGetScanLine=J250GetScanLine;
    table->DxgkDdiDpcRoutine=DisplayRenderDpc;
    table->DxgkDdiCreateDevice=DisplayCreateDevice;
    table->DxgkDdiCreateAllocation=DisplayCreateAllocation;
    table->DxgkDdiDestroyAllocation=DisplayDestroyAllocation;
    table->DxgkDdiDescribeAllocation=DisplayDescribeAllocation;
    table->DxgkDdiGetStandardAllocationDriverData=DisplayStandardAllocation;
    table->DxgkDdiQueryAdapterInfo=DisplayQuerySegments;
    table->DxgkDdiBuildPagingBuffer=DisplayBuildPagingBuffer;
    table->DxgkDdiPatch=DisplayPatch;
    table->DxgkDdiSubmitCommand=DisplaySubmitCommand;
    table->DxgkDdiCancelCommand=DisplayCancelCommand;
    table->DxgkDdiPreemptCommand=DisplayPreemptCommand;
    table->DxgkDdiQueryCurrentFence=DisplayQueryCurrentFence;
    table->DxgkDdiResetFromTimeout=DisplayResetFromTimeout;
    table->DxgkDdiRestartFromTimeout=DisplayRestartFromTimeout;
    table->DxgkDdiQueryDependentEngineGroup=DisplayQueryDependentEngineGroup;
    table->DxgkDdiQueryEngineStatus=DisplayQueryEngineStatus;
    table->DxgkDdiResetEngine=DisplayResetEngine;
}
