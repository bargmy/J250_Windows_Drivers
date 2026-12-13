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
    return J250RenderCreateDevice(a,args);
}

static NTSTATUS APIENTRY DisplayCreateAllocation(CONST HANDLE handle, DXGKARG_CREATEALLOCATION *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderCreateAllocation(a,args);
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
    return J250RenderDescribeAllocation(a,args);
}

static NTSTATUS APIENTRY DisplayStandardAllocation(CONST HANDLE handle, DXGKARG_GETSTANDARDALLOCATIONDRIVERDATA *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderStandardAllocation(a,args);
}

static NTSTATUS APIENTRY DisplayQuerySegments(CONST HANDLE handle, CONST DXGKARG_QUERYADAPTERINFO *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!args)return STATUS_INVALID_PARAMETER;
    if(args->Type==DXGKQAITYPE_DRIVERCAPS){
        DXGK_DRIVERCAPS *c=args->pOutputData;
        if(!handle || !c || args->OutputDataSize<sizeof(*c))return STATUS_INVALID_PARAMETER;
        RtlZeroMemory(c,sizeof(*c));
        c->HighestAcceptableAddress.QuadPart=0xffffffffULL;
        c->WDDMVersion=DXGKDDI_WDDMv1_2;
        c->SupportNonVGA=TRUE;
        c->MaxAllocationListSlotId=J250_RENDER_MAX_ALLOCATION_LIST-1U;
        c->ApertureSegmentCommitLimit=J250_VM_BYTES;
        c->GpuEngineTopology.NbAsymetricProcessingNodes=1;
        c->SchedulingCaps.VSyncPowerSaveAware=TRUE;
        c->SchedulingCaps.PreemptionAware=TRUE;
        c->SchedulingCaps.CancelCommandAware=TRUE;
        c->PreemptionCaps.GraphicsPreemptionGranularity=D3DKMDT_GRAPHICS_PREEMPTION_DMA_BUFFER_BOUNDARY;
        c->PreemptionCaps.ComputePreemptionGranularity=D3DKMDT_COMPUTE_PREEMPTION_DMA_BUFFER_BOUNDARY;
        return STATUS_SUCCESS;
    }
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderQuerySegments(a,args);
}

static NTSTATUS APIENTRY DisplayBuildPagingBuffer(CONST HANDLE handle, DXGKARG_BUILDPAGINGBUFFER *args)
{
    J250_RENDER_KMD_ADAPTER *a=DisplayAdapter(handle);
    if(!a)return STATUS_DEVICE_NOT_READY;
    return J250RenderBuildPagingBuffer(a,args);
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

/* A partial development table. Capability declarations and scanout are
 * deliberately left to the full adapter before DxgkInitialize. */
VOID J250WddmBindDisplayDdis(DRIVER_INITIALIZATION_DATA *table)
{
    J250RenderBindDdis(table);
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
