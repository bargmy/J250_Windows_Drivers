// SPDX-License-Identifier: BSD-2-Clause-Patent
// J250F battery miniclass for the CPU1 gauge. No charger or gauge writes.
#include <ntifs.h>
#include <batclass.h>
typedef struct {
    PDEVICE_OBJECT lower;
    IO_REMOVE_LOCK lock;
    volatile ULONG *gauge;
    PVOID battery;
    KEVENT stop;
    HANDLE thread;
    volatile LONG running, notify;
} DEVICE;
static NTSTATUS Finish(PIRP irp, NTSTATUS status) {
    irp->IoStatus.Status=status;
    irp->IoStatus.Information=0;
    IoCompleteRequest(irp,IO_NO_INCREMENT);
    return status;
}
static NTSTATUS QueryStatus(PVOID context,ULONG tag,PBATTERY_STATUS result) {
    DEVICE *d=context;
    if(tag!=1 || !d->running) return STATUS_NO_SUCH_DEVICE;
    for(unsigned i=0;i<8;i++){
        ULONG seq=READ_REGISTER_ULONG(d->gauge+2);
        ULONG word=READ_REGISTER_ULONG(d->gauge);
        ULONG rate=READ_REGISTER_ULONG(d->gauge+1);
        if((seq&1) || seq!=READ_REGISTER_ULONG(d->gauge+2)) continue;
        if(!(word&0x80000000U) || (word&1023)>1000)return STATUS_DEVICE_NOT_READY;
        result->Capacity=(word&1023)*10010/1000;
        result->Voltage=(word>>10)&8191;
        result->PowerState=0;
        if((word&0x60000000)==0x60000000)result->PowerState|=BATTERY_POWER_ON_LINE;
        if(word&(1U<<23))result->PowerState|=BATTERY_DISCHARGING;
        if(word&(1U<<24))result->PowerState|=BATTERY_CHARGING;
        result->Rate=rate>0x7fffffffU?BATTERY_UNKNOWN_RATE:
            ((word&(1U<<23))?-(LONG)rate:(LONG)rate);
        return STATUS_SUCCESS;
    }
    return STATUS_DEVICE_BUSY;
}
static NTSTATUS QueryTag(PVOID context,PULONG tag){
    BATTERY_STATUS s;
    NTSTATUS st=QueryStatus(context,1,&s);
    *tag=NT_SUCCESS(st)?1:0;
    return st;
}
static NTSTATUS QueryInfo(PVOID context,ULONG tag,BATTERY_QUERY_INFORMATION_LEVEL level,
                         LONG atRate,PVOID out,ULONG size,PULONG returned){
    BATTERY_INFORMATION info={0};
    BATTERY_REPORTING_SCALE scale={10,10010};
    static const WCHAR model[]=L"Galaxy J2 Pro Battery",vendor[]=L"Samsung";
    const void *data;
    UNREFERENCED_PARAMETER(context);UNREFERENCED_PARAMETER(atRate);
    *returned=0;
    if(tag!=1)return STATUS_NO_SUCH_DEVICE;
    switch(level){
    case BatteryInformation:
        info.Capabilities=BATTERY_SYSTEM_BATTERY;
        info.Technology=1;
        RtlCopyMemory(info.Chemistry,"LION",4);
        info.DesignedCapacity=info.FullChargedCapacity=10010;
        info.DefaultAlert1=500;info.DefaultAlert2=200;
        data=&info;*returned=sizeof(info);break;
    case BatteryGranularityInformation:data=&scale;*returned=sizeof(scale);break;
    case BatteryDeviceName:data=model;*returned=sizeof(model);break;
    case BatteryManufactureName:data=vendor;*returned=sizeof(vendor);break;
    default:return STATUS_INVALID_DEVICE_REQUEST;
    }
    if(size<*returned)return STATUS_BUFFER_TOO_SMALL;
    RtlCopyMemory(out,data,*returned);
    return STATUS_SUCCESS;
}
static NTSTATUS SetInfo(PVOID ctx,ULONG tag,BATTERY_SET_INFORMATION_LEVEL l,PVOID data){
    UNREFERENCED_PARAMETER(ctx);UNREFERENCED_PARAMETER(tag);UNREFERENCED_PARAMETER(l);UNREFERENCED_PARAMETER(data);
    return STATUS_NOT_SUPPORTED;
}
static NTSTATUS Enable(PVOID ctx,ULONG tag,PBATTERY_NOTIFY n){
    UNREFERENCED_PARAMETER(n);
    if(tag!=1)return STATUS_NO_SUCH_DEVICE;
    InterlockedExchange(&((DEVICE*)ctx)->notify,1);return STATUS_SUCCESS;
}
static NTSTATUS Disable(PVOID ctx){
    InterlockedExchange(&((DEVICE*)ctx)->notify,0);return STATUS_SUCCESS;
}
static VOID Worker(PVOID ctx){
    DEVICE *d=ctx;
    LARGE_INTEGER delay; delay.QuadPart=-20000000LL;
    BATTERY_STATUS old={0},s;
    while(KeWaitForSingleObject(&d->stop,Executive,KernelMode,FALSE,&delay)==STATUS_TIMEOUT){
        if(d->notify && NT_SUCCESS(QueryStatus(d,1,&s)) &&
           (s.PowerState!=old.PowerState || s.Capacity!=old.Capacity)){
            old=s;BatteryClassStatusNotify(d->battery);
        }
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
static NTSTATUS Start(PDEVICE_OBJECT fdo){
    DEVICE *d=fdo->DeviceExtension;
    if(d->running)return STATUS_SUCCESS;
    KeClearEvent(&d->stop);
    InterlockedExchange(&d->running,1);
    NTSTATUS st=PsCreateSystemThread(&d->thread,SYNCHRONIZE,NULL,NULL,NULL,Worker,d);
    if(!NT_SUCCESS(st))InterlockedExchange(&d->running,0);
    return st;
}
static void Stop(DEVICE *d){
    InterlockedExchange(&d->running,0);
    if(d->thread){
        KeSetEvent(&d->stop,IO_NO_INCREMENT,FALSE);
        ZwWaitForSingleObject(d->thread,FALSE,NULL);
        ZwClose(d->thread);d->thread=NULL;
    }
}
static NTSTATUS Dispatch(PDEVICE_OBJECT fdo,PIRP irp){
    DEVICE *d=fdo->DeviceExtension;
    PIO_STACK_LOCATION s=IoGetCurrentIrpStackLocation(irp);
    NTSTATUS st=IoAcquireRemoveLock(&d->lock,irp);
    if(!NT_SUCCESS(st))return Finish(irp,st);
    if(s->MajorFunction==IRP_MJ_PNP){
        switch(s->MinorFunction){
        case IRP_MN_START_DEVICE:
            if(!IoForwardIrpSynchronously(d->lower,irp))st=STATUS_UNSUCCESSFUL;
            else {st=irp->IoStatus.Status;if(NT_SUCCESS(st))st=Start(fdo);}
            IoReleaseRemoveLock(&d->lock,irp);return Finish(irp,st);
        case IRP_MN_STOP_DEVICE:case IRP_MN_SURPRISE_REMOVAL:Stop(d);break;
        case IRP_MN_REMOVE_DEVICE:
            Stop(d);IoReleaseRemoveLockAndWait(&d->lock,irp);
            BatteryClassUnload(d->battery);
            MmUnmapIoSpace((PVOID)d->gauge,12);
            IoSkipCurrentIrpStackLocation(irp);st=IoCallDriver(d->lower,irp);
            IoDetachDevice(d->lower);IoDeleteDevice(fdo);return st;
        }
    } else if(s->MajorFunction==IRP_MJ_DEVICE_CONTROL && d->running){
        st=BatteryClassIoctl(d->battery,irp);
        if(st!=STATUS_NOT_SUPPORTED){IoReleaseRemoveLock(&d->lock,irp);return st;}
    } else if(s->MajorFunction==IRP_MJ_CREATE || s->MajorFunction==IRP_MJ_CLOSE || s->MajorFunction==IRP_MJ_CLEANUP){
        IoReleaseRemoveLock(&d->lock,irp);return Finish(irp,STATUS_SUCCESS);
    }
    IoSkipCurrentIrpStackLocation(irp);
    st=IoCallDriver(d->lower,irp);
    IoReleaseRemoveLock(&d->lock,irp);return st;
}
static NTSTATUS Add(PDRIVER_OBJECT driver,PDEVICE_OBJECT pdo){
    PDEVICE_OBJECT fdo;
    NTSTATUS st=IoCreateDevice(driver,sizeof(DEVICE),NULL,FILE_DEVICE_BATTERY,FILE_DEVICE_SECURE_OPEN,FALSE,&fdo);
    if(!NT_SUCCESS(st))return st;
    DEVICE *d=fdo->DeviceExtension;
    IoInitializeRemoveLock(&d->lock,'B052',0,0);
    KeInitializeEvent(&d->stop,NotificationEvent,FALSE);
    d->lower=IoAttachDeviceToDeviceStack(fdo,pdo);
    if(!d->lower){IoDeleteDevice(fdo);return STATUS_NO_SUCH_DEVICE;}
    // J250fBattery.asl BTRG, fixed 12-byte read-only telemetry window.
    PHYSICAL_ADDRESS addr;addr.QuadPart=0xD8007008ULL;
    d->gauge=MmMapIoSpace(addr,12,MmNonCached);
    if(!d->gauge){IoDetachDevice(d->lower);IoDeleteDevice(fdo);return STATUS_INSUFFICIENT_RESOURCES;}
    BATTERY_MINIPORT_INFO info={0};
    info.MajorVersion=BATTERY_CLASS_MAJOR_VERSION;info.MinorVersion=BATTERY_CLASS_MINOR_VERSION;
    info.Context=d;info.Pdo=pdo;info.QueryTag=QueryTag;info.QueryStatus=QueryStatus;
    info.QueryInformation=QueryInfo;info.SetInformation=SetInfo;
    info.SetStatusNotify=Enable;info.DisableStatusNotify=Disable;
    fdo->Flags|=DO_BUFFERED_IO|DO_POWER_PAGABLE;
    st=BatteryClassInitializeDevice(&info,&d->battery);
    if(!NT_SUCCESS(st)){MmUnmapIoSpace((PVOID)d->gauge,12);IoDetachDevice(d->lower);IoDeleteDevice(fdo);return st;}
    fdo->Flags&=~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
static VOID Unload(PDRIVER_OBJECT driver){UNREFERENCED_PARAMETER(driver);}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry){
    // PNP0C0A alone does not establish that the CPU1 mailbox exists.
    ULONG enabled=0;
    RTL_QUERY_REGISTRY_TABLE settings[2]={0};
    settings[0].Flags=RTL_QUERY_REGISTRY_DIRECT|RTL_QUERY_REGISTRY_REQUIRED|
        RTL_QUERY_REGISTRY_TYPECHECK;
    settings[0].DefaultType=REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT;
    settings[0].Name=L"J250fGauge";
    settings[0].EntryContext=&enabled;
    if(!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE,registry->Buffer,
                                          settings,NULL,NULL)) || enabled!=1)
        return STATUS_NO_SUCH_DEVICE;
    for(unsigned i=0;i<=IRP_MJ_MAXIMUM_FUNCTION;++i)driver->MajorFunction[i]=Dispatch;
    driver->DriverExtension->AddDevice=Add;driver->DriverUnload=Unload;
    return STATUS_SUCCESS;
}
