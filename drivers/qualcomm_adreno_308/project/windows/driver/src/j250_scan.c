/* SPDX-License-Identifier: MIT */
#include "j250_display.h"
#include "j250_scan.h"
/* Caller holds PresentMutex. One observation per present, no polling wait. */
static NTSTATUS SampleTiming(J250_DEVICE *d,J250_SCAN_SAMPLE *out)
{
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    const volatile ULONG *regs=d->Timing;
    ULONG tries;
    if(!regs)return STATUS_NOT_SUPPORTED;
    if(!d->Started||!d->Owned||d->SystemDisplay||!d->ModeActive||d->PathPoweredOff||
       d->AdapterPower!=PowerDeviceD0||d->MonitorPower!=PowerDeviceD0)goto done;
    if(!(regs[0]&1U))goto done;
    for(tries=0;tries<3;tries++){
        ULONG frame=regs[0xac/4];
        ULONG hs=regs[8/4],period=regs[12/4],start=regs[0x1c/4],end=regs[0x24/4];
        ULONG skew=regs[0x4c/4],horizontal=regs[0x3c/4],line=regs[0xb0/4];
        if(regs[0xac/4]!=frame)continue;
        if(!J250ScanDecode(hs,period,start,end,skew,horizontal,frame,line,out))break;
        return STATUS_SUCCESS;
    }
done:
    return status;
}

VOID J250ReportScan(J250_DEVICE *d)
{
    J250_SCAN_SAMPLE sample={0};
    NTSTATUS status;
    volatile ULONG *p;
    if(!d->Timing||!d->Handoff)return;
    status=SampleTiming(d,&sample);
    p=(volatile ULONG *)((volatile UCHAR *)d->Handoff+0x180);
    p[0]=0;
    J250MemoryBarrier();
    p[1]=d->Presents;p[2]=status;p[3]=sample.frame;p[4]=sample.line;
    p[5]=sample.blank;p[6]=sample.first;p[7]=sample.total;
    p[8]=d->ScanQueries;p[9]=d->PresentStartTicks;p[10]=d->PresentWorkTicks;
    if(d->Started&&d->Owned&&!d->SystemDisplay&&d->ModeActive&&!d->PathPoweredOff&&
       d->AdapterPower==PowerDeviceD0&&d->MonitorPower==PowerDeviceD0){
        static const ULONG offset[]={0,8,12,28,36,60,76,168,172,176};
        ULONG i;
        for(i=0;i<RTL_NUMBER_OF(offset);i++)p[11+i]=d->Timing[offset[i]/4];
    }
    p[21]=d->VsyncCount;p[22]=d->VsyncDpcs;p[23]=d->VsyncOn;p[24]=d->VsyncRequested;
    p[25]=d->SyncChanges;p[26]=d->SyncResult;
    if(d->PanelIrq){p[27]=d->PanelIrq[0];p[28]=d->PanelIrq[1];}
    J250MemoryBarrier();p[0]=0x314e4353;
}

NTSTATUS APIENTRY J250GetScanLine(CONST HANDLE handle,DXGKARG_GETSCANLINE *a)
{
    J250_DEVICE *d=handle;
    J250_SCAN_SAMPLE sample;
    NTSTATUS status;
    if(!d||!a||a->VidPnTargetId||KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&d->PresentMutex);
    ++d->ScanQueries;
    status=SampleTiming(d,&sample);
    if(NT_SUCCESS(status)){
        a->ScanLine=sample.line;
        a->InVerticalBlank=(BOOLEAN)sample.blank;
    }
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}
