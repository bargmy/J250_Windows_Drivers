/* SPDX-License-Identifier: MIT */
#include "j250_wddm_backend.h"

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
static VOID APIENTRY DisplayRenderDpc(CONST PVOID handle)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(a)J250RenderKmdDpc(a);
}

static NTSTATUS APIENTRY DisplayCreateDevice(CONST HANDLE handle, DXGKARG_CREATEDEVICE *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    { NTSTATUS result=J250RenderCreateDevice(a,args); J250BootValue(L"CreateDevice60",result);return result; }
}

static NTSTATUS APIENTRY DisplayCreateAllocation(CONST HANDLE handle, DXGKARG_CREATEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    { NTSTATUS result=J250RenderCreateAllocation(a,args); J250BootValue(L"CreateAllocation60",result);return result; }
}

static NTSTATUS APIENTRY DisplayDestroyAllocation(CONST HANDLE handle, CONST DXGKARG_DESTROYALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderDestroyAllocation(a,args);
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
        c->ApertureSegmentCommitLimit=J250_VM_BYTES;
        c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
        /* Patch and SubmitCommand consume hContext even with one physical node. */
        c->SchedulingCaps.MultiEngineAware=TRUE;
        c->SchedulingCaps.VSyncPowerSaveAware=TRUE;
        c->SchedulingCaps.PreemptionAware=TRUE;
        c->SchedulingCaps.CancelCommandAware=TRUE;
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
    { NTSTATUS result=J250RenderBuildPagingBuffer(a,args); J250BootValue(L"BuildPagingBuffer60",result); if(args && !NT_SUCCESS(result))J250BootValue(L"FailedPagingOp60",args->Operation); return result; }
}

static NTSTATUS APIENTRY DisplayPatch(CONST HANDLE handle,CONST DXGKARG_PATCH *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderPatch(a,args);
}

static NTSTATUS APIENTRY DisplaySubmitCommand(CONST HANDLE handle,CONST DXGKARG_SUBMITCOMMAND *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderSubmitCommand(a,args);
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
}
