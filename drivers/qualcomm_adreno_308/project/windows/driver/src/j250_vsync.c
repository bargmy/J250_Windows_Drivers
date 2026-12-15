/* SPDX-License-Identifier: MIT */
#include "j250_display.h"
#define INTF1_VSYNC (1U<<27)
typedef struct {J250_DEVICE *device; BOOLEAN enable,detach;} IRQ_CHANGE;

/* Called with the port driver's interrupt exclusion. Only acknowledge INTF1.
 * Never take a mutex in the ISR or in this callback. */
static BOOLEAN APIENTRY ChangeVsync(PVOID arg)
{
    IRQ_CHANGE *change=arg;
    J250_DEVICE *d=change->device;
    volatile ULONG *r=d->PanelIrq;
    ULONG mask;
    if(!r)return !change->enable;
    mask=r[0];
    if(change->enable){
        if(!d->Started||!d->Owned||d->SystemDisplay)return FALSE;
        if(!d->VsyncOn){
            r[2]=INTF1_VSYNC;J250MemoryBarrier();
            d->VsyncOn=TRUE;
            r[0]=mask|INTF1_VSYNC;J250MemoryBarrier();
            if(!(r[0]&INTF1_VSYNC)){d->VsyncOn=FALSE;return FALSE;}
        }
    }else{
        r[0]=mask&~INTF1_VSYNC;J250MemoryBarrier();
        if(r[0]&INTF1_VSYNC)return FALSE;
        r[2]=INTF1_VSYNC;J250MemoryBarrier();
        d->VsyncOn=FALSE;
        if(change->detach)d->PanelIrq=NULL;
    }
    return TRUE;
}

NTSTATUS J250SwitchVsync(J250_DEVICE *d,BOOLEAN enable,BOOLEAN detach)
{
    IRQ_CHANGE change={d,enable,detach};
    BOOLEAN called=FALSE;
    NTSTATUS status;
    if(!d->PanelIrq)return enable?STATUS_DEVICE_NOT_READY:STATUS_SUCCESS;
    if(!enable&&!d->VsyncOn&&!detach)return STATUS_SUCCESS;
    status=d->Dxgk.DxgkCbSynchronizeExecution(d->Dxgk.DeviceHandle,
        ChangeVsync,&change,0,&called);
    if(!NT_SUCCESS(status))return status;
    return called?STATUS_SUCCESS:STATUS_DEVICE_HARDWARE_ERROR;
}

NTSTATUS APIENTRY J250ControlInterrupt(CONST HANDLE handle,DXGK_INTERRUPT_TYPE type,BOOLEAN enable)
{
    J250_DEVICE *d=handle;
    NTSTATUS status;
    if(!d||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    if(type!=DXGK_INTERRUPT_DISPLAYONLY_VSYNC&&type!=DXGK_INTERRUPT_CRTC_VSYNC)
        return STATUS_NOT_SUPPORTED;
    ExAcquireFastMutex(&d->PresentMutex);
    ++d->SyncChanges;
    status=J250SwitchVsync(d,enable&&d->AdapterPower==PowerDeviceD0&&
        d->MonitorPower==PowerDeviceD0,FALSE);
    d->SyncResult=status;
    if(NT_SUCCESS(status))d->VsyncRequested=enable;
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}

#if defined(J250_WD_TRACE) && !defined(J250_WP81_TIMING)
#include "j250_gpu_diagnostics.h"
#define ISR_STAGE(n) do { if(d->Handoff) ((volatile J250_GPU_DIAGNOSTICS *) \
    ((volatile UCHAR *)d->Handoff+J250_GPU_DIAG_OFFSET))->Reserved[11]= \
    ((n)<<24)|(d->VsyncCount&0xffffffu); } while(0)
#else
#define ISR_STAGE(n) ((void)0)
#endif
BOOLEAN J250InterruptRoutine(PVOID context,ULONG message)
{
    J250_DEVICE *d=context;
    volatile ULONG *r;
    DXGKARGCB_NOTIFY_INTERRUPT_DATA n;
    UNREFERENCED_PARAMETER(message);
    if(!d||!d->VsyncOn||!(r=d->PanelIrq)||!(r[1]&INTF1_VSYNC))return FALSE;
    r[2]=INTF1_VSYNC;J250MemoryBarrier();
    if(!d->Started||!d->Owned||d->SystemDisplay)return TRUE;
    ++d->VsyncCount;
    RtlZeroMemory(&n,sizeof(n));
#if J250_ENABLE_RENDER_BACKEND
    n.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC;
    n.CrtcVsync.VidPnTargetId=0;
#ifdef J250_WP81_RENDER
    /* WDDM tracks the selected segment address, not the panel copy target. */
    n.CrtcVsync.PhysicalAddress.QuadPart=d->VsyncPrimaryAddress;
#else
    n.CrtcVsync.PhysicalAddress.QuadPart=d->Snapshot.FramebufferAddress;
#endif
#else
    n.InterruptType=DXGK_INTERRUPT_DISPLAYONLY_VSYNC;
    n.DisplayOnlyVsync.VidPnTargetId=0;
#endif
    ISR_STAGE(1);
    d->Dxgk.DxgkCbNotifyInterrupt(d->Dxgk.DeviceHandle,&n);
    ISR_STAGE(2);
    (void)d->Dxgk.DxgkCbQueueDpc(d->Dxgk.DeviceHandle);
    ISR_STAGE(3);
    return TRUE;
}

VOID J250DpcRoutine(PVOID context)
{
    J250_DEVICE *d=context;
    if(d&&d->Dxgk.DxgkCbNotifyDpc){
        ++d->VsyncDpcs;
        d->Dxgk.DxgkCbNotifyDpc(d->Dxgk.DeviceHandle);
    }
}
