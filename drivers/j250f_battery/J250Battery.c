// SPDX-License-Identifier: BSD-2-Clause-Patent
// J250F battery miniclass for the CPU1 gauge. No charger or gauge writes.
#include <ntifs.h>
#include <batclass.h>
_Static_assert(sizeof(IO_STACK_LOCATION)==0x28,"ARM WP IRP ABI");
NTKERNELAPI NTSTATUS NTAPI ZwSetSystemTime(PLARGE_INTEGER,PLARGE_INTEGER);
static ULONG rtcOffset;
/* CPU1 owns the PON channel. Only use the separate PM8937 RTC read
 * channel, and never write the counter or the alarm. */
static volatile ULONG *MapPage(ULONG address){
    PHYSICAL_ADDRESS a;a.QuadPart=address;
    return MmMapIoSpace(a,4096,MmNonCached);
}
static ULONG ReadRtc(void){
    volatile ULONG *table=MapPage(0x0200f000);
    if(!table)return 0;
    ULONG i=0;
    for(;i<256;i++)if((table[512+i]&0xfff00)==0x6000)break;
    MmUnmapIoSpace((PVOID)table,4096);
    if(i==256)return 0;
    volatile ULONG *p=MapPage(0x02c00000+i*0x8000);
    if(!p)return 0;
    ULONG raw=0;
    for(ULONG pass=0;pass<2;pass++){
        WRITE_REGISTER_ULONG(p+1,0);
        WRITE_REGISTER_ULONG(p,(1u<<27)|(0x60u<<12)|(0x48u<<4)|3u);
        ULONG status=0;
        for(ULONG n=0;n<4096&&!status;n++)status=READ_REGISTER_ULONG(p+2);
        if(status!=1){raw=0;break;}
        ULONG sample=READ_REGISTER_ULONG(p+6);
        if(pass&&sample-raw>1){raw=0;break;}
        raw=sample;
    }
    MmUnmapIoSpace((PVOID)p,4096);
    return raw;
}
typedef struct {
    PDEVICE_OBJECT lower;
    IO_REMOVE_LOCK lock;
    volatile ULONG *gauge,*trace;
    PVOID battery;
    KEVENT stop;
    HANDLE thread;
    volatile LONG running, notify, ready;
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
        /* 10010 mWh / 1000. Exact for 0..1000 without ARM division. */
        ULONG soc=word&1023;
        result->Capacity=soc*10+((soc*5243u)>>19);
        result->Voltage=(word>>10)&8191;
        result->PowerState=0;
        if((word&0x60000000)==0x60000000)result->PowerState|=BATTERY_POWER_ON_LINE;
        if(word&(1U<<23))result->PowerState|=BATTERY_DISCHARGING;
        if(word&(1U<<24))result->PowerState|=BATTERY_CHARGING;
        result->Rate=rate>0x7fffffffU?BATTERY_UNKNOWN_RATE:
            ((word&(1U<<23))?-(LONG)rate:(LONG)rate);
        if(d->trace){d->trace[2]=result->Capacity;d->trace[3]=result->PowerState;++d->trace[1];}
        return STATUS_SUCCESS;
    }
    return STATUS_DEVICE_BUSY;
}
static NTSTATUS QueryTag(PVOID context,PULONG tag){
    DEVICE *d=context;
    if(!d->ready){*tag=0;return STATUS_NO_SUCH_DEVICE;}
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
    ULONG last=0;
    while(KeWaitForSingleObject(&d->stop,Executive,KernelMode,FALSE,&delay)==STATUS_TIMEOUT){
        if(d->trace)++d->trace[10];
        if(rtcOffset){
            ULONG raw=ReadRtc(),now=0;
            LARGE_INTEGER t;
            KeQuerySystemTime(&t);
            RtlTimeToSecondsSince1970(&t,&now);
            if(d->trace){d->trace[4]=raw;d->trace[5]=now;d->trace[6]=rtcOffset;}
            if(raw>=1400000 && raw<0x40000000 && raw+rtcOffset>=1767225600u &&
               raw+rtcOffset<4102444800u && raw>last){
                /* WP's time service can restore a 2014 fallback after
                 * PnP startup. Retry only that invalid epoch, rate-limited;
                 * don't fight subsequent valid user/network corrections. */
                if(!last || (now<1577836800u && raw-last>=15)){
                    RtlSecondsSince1970ToTime(raw+rtcOffset,&t);
                    NTSTATUS st=ZwSetSystemTime(&t,NULL);
                    if(d->trace)d->trace[7]=st;
                    if(NT_SUCCESS(st))last=raw;
                }
            }
        }
        if(!d->ready && KeQueryInterruptTime()>600000000ULL && NT_SUCCESS(QueryStatus(d,1,&old))){
            InterlockedExchange(&d->ready,1);
            BatteryClassStatusNotify(d->battery);
        }
        if(d->ready && d->notify && NT_SUCCESS(QueryStatus(d,1,&s)) &&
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
            if(d->trace)MmUnmapIoSpace((PVOID)(d->trace-16),4096);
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
    d->trace=MapPage(0xd8053000);
    if(d->trace){d->trace+=16;for(int i=0;i<11;i++)d->trace[i]=0;d->trace[0]=0x34544142;d->trace[7]=STATUS_PENDING;}
    BATTERY_MINIPORT_INFO_V1_1 info={0};
    info.MajorVersion=BATTERY_CLASS_MAJOR_VERSION;info.MinorVersion=BATTERY_CLASS_MINOR_VERSION_1;
    info.Fdo=fdo;
    info.Context=d;info.Pdo=pdo;info.QueryTag=QueryTag;info.QueryStatus=QueryStatus;
    info.QueryInformation=QueryInfo;info.SetInformation=SetInfo;
    info.SetStatusNotify=Enable;info.DisableStatusNotify=Disable;
    fdo->Flags|=DO_BUFFERED_IO|DO_POWER_PAGABLE;
    st=BatteryClassInitializeDevice((PBATTERY_MINIPORT_INFO)&info,&d->battery);
    if(d->trace)d->trace[9]=st;
    if(!NT_SUCCESS(st)){
        if(d->trace)MmUnmapIoSpace((PVOID)(d->trace-16),4096);
        MmUnmapIoSpace((PVOID)d->gauge,12);IoDetachDevice(d->lower);IoDeleteDevice(fdo);return st;}
    fdo->Flags&=~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}
static VOID Unload(PDRIVER_OBJECT driver){UNREFERENCED_PARAMETER(driver);}
NTSTATUS DriverEntry(PDRIVER_OBJECT driver,PUNICODE_STRING registry){
    // PNP0C0A alone does not establish that the CPU1 mailbox exists.
    ULONG enabled=0;
    RTL_QUERY_REGISTRY_TABLE settings[3]={0};
    settings[0].Flags=RTL_QUERY_REGISTRY_DIRECT|RTL_QUERY_REGISTRY_REQUIRED|
        RTL_QUERY_REGISTRY_TYPECHECK;
    settings[0].DefaultType=REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT;
    settings[0].Name=L"J250fGauge";
    settings[0].EntryContext=&enabled;
    settings[1]=settings[0];
    settings[1].Flags&=~RTL_QUERY_REGISTRY_REQUIRED;
    settings[1].Name=L"RtcOffset";
    settings[1].EntryContext=&rtcOffset;
    if(!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE,registry->Buffer,
                                          settings,NULL,NULL)) || enabled!=1)
        return STATUS_NO_SUCH_DEVICE;
    for(unsigned i=0;i<=IRP_MJ_MAXIMUM_FUNCTION;++i)driver->MajorFunction[i]=Dispatch;
    driver->DriverExtension->AddDevice=Add;driver->DriverUnload=Unload;
    return STATUS_SUCCESS;
}
