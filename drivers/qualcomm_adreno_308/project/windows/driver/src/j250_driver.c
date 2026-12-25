/* SPDX-License-Identifier: MS-PL
 * DOD interface organization follows Microsoft's KMDOD sample. The hardware
 * ownership protocol and implementation here are specific to the J250F.
 */
/* Microsoft KMDOD interface model: Copyright (c) Microsoft Corporation.
 * J250F implementation and ownership integration: Copyright (c) 2026. */
#include "j250_display.h"
#include "j250_scan.h"
#if J250_ENABLE_RENDER_BACKEND
#include "j250_wddm_backend.h"
#endif

#if J250_ENABLE_RASTER_SMOKE
DXGKDDI_ESCAPE J250DrawEscape;
#endif
#ifdef J250_EA8061S_LOCAL
#include "j250_panel.h"
static VOID BrightnessRef(PVOID context) { UNREFERENCED_PARAMETER(context); }
static NTSTATUS BrightnessLevels(PVOID context,ULONG size,PUCHAR count,PUCHAR levels)
{
    if(!context||!count)return STATUS_INVALID_PARAMETER;
    *count=23;
    if(size<23||!levels)return STATUS_BUFFER_TOO_SMALL;
    levels[0]=levels[1]=65;
    for(unsigned i=0;i<=20;i++)levels[i+2]=(UCHAR)(5*i);
    return STATUS_SUCCESS;
}
static NTSTATUS BrightnessGet(PVOID context,PUCHAR value)
{
    if(!context||!value)return STATUS_INVALID_PARAMETER;
    *value=(UCHAR)((J250_DEVICE *)context)->Brightness;
    return STATUS_SUCCESS;
}
static NTSTATUS BrightnessSet(PVOID context,UCHAR value)
{
    J250_DEVICE *d=context;
    if(!d||value>100)return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&d->PresentMutex);
    ULONG sample[22]={value,d->Started,d->Owned,d->PanelFault,d->SystemDisplay};
    if(d->PanelDsi&&d->Started&&!d->SystemDisplay&&d->AdapterPower==PowerDeviceD0){
        volatile ULONG *r=d->PanelDsi;
        sample[5]=r[0];sample[6]=r[1];sample[7]=r[2];sample[8]=r[11];
        sample[9]=r[0x15c/4];sample[10]=r[0x110/4];
        sample[12]=r[3];sample[13]=r[0x68/4];sample[14]=r[0xc0/4];
        sample[15]=r[0xb4/4];sample[16]=r[0x120/4];sample[17]=r[0x10c/4];
    }
    NTSTATUS status=STATUS_DEVICE_NOT_READY;
    if(d->Started&&d->PanelDsi&&!d->PanelFault&&!d->SystemDisplay){
        BOOLEAN asleep=d->AdapterPower!=PowerDeviceD0||d->MonitorPower!=PowerDeviceD0;
        status=asleep?STATUS_SUCCESS:PanelApply(d,value);
        if(!asleep){
            sample[18]=d->PanelDsi[0x110/4];sample[19]=d->PanelDsi[3];
            sample[20]=d->PanelDsi[2];sample[21]=d->PanelFault;
        }
        if(NT_SUCCESS(status)){
            InterlockedExchange(&d->Brightness,value);
            d->PanelPending=asleep;
        }
    }
    ExReleaseFastMutex(&d->PresentMutex);
    sample[11]=(ULONG)status;
    if(KeGetCurrentIrql()==PASSIVE_LEVEL){
        OBJECT_ATTRIBUTES attr;
        HANDLE key;
        UNICODE_STRING name,path;
        RtlInitUnicodeString(&name,L"PanelTrace");
        RtlInitUnicodeString(&path,L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\qcom_adreno308");
        InitializeObjectAttributes(&attr,&path,OBJ_KERNEL_HANDLE|OBJ_CASE_INSENSITIVE,NULL,NULL);
        if(NT_SUCCESS(ZwOpenKey(&key,KEY_SET_VALUE,&attr))){
            (void)ZwSetValueKey(key,&name,0,REG_BINARY,sample,sizeof(sample));
            ZwClose(key);
        }
    }
    return status;
}
static NTSTATUS BrightnessQuery(PVOID context,PQUERY_INTERFACE q)
{
    static const GUID id={0xfde5bba4,0xb3f9,0x46fb,{0xbd,0xaa,0x07,0x28,0xce,0x31,0x00,0xb4}};
    if(!context||!q||!q->InterfaceType||!q->Interface)return STATUS_INVALID_PARAMETER;
    if(!((J250_DEVICE *)context)->PanelDsi||q->Version!=DXGK_BRIGHTNESS_INTERFACE_VERSION_1||
       !IsEqualGUID(q->InterfaceType,&id))return STATUS_NOT_SUPPORTED;
    PDXGK_BRIGHTNESS_INTERFACE i=(PDXGK_BRIGHTNESS_INTERFACE)q->Interface;
    if(q->Size<sizeof(*i))return STATUS_BUFFER_TOO_SMALL;
    i->Size=sizeof(*i);i->Version=q->Version;i->Context=context;
    i->InterfaceReference=BrightnessRef;i->InterfaceDereference=BrightnessRef;
    i->GetPossibleBrightness=BrightnessLevels;
    i->GetBrightness=BrightnessGet;i->SetBrightness=BrightnessSet;
    return STATUS_SUCCESS;
}
#endif
NTSTATUS DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING registry)
{
#if J250_ENABLE_RENDER_BACKEND
    DRIVER_INITIALIZATION_DATA init;
#else
    KMDDOD_INITIALIZATION_DATA init;
#endif
    RtlZeroMemory(&init, sizeof(init));
#if J250_ENABLE_RENDER_BACKEND
    init.Version = DXGKDDI_INTERFACE_VERSION_WIN8;
#else
    init.Version = DXGKDDI_INTERFACE_VERSION;
#endif
#if J250_ENABLE_RASTER_SMOKE
    init.DxgkDdiEscape = J250DrawEscape;
#endif
    init.DxgkDdiAddDevice = J250AddDevice;
    init.DxgkDdiStartDevice = J250StartDevice;
    init.DxgkDdiStopDevice = J250StopDevice;
    init.DxgkDdiRemoveDevice = J250RemoveDevice;
    init.DxgkDdiDispatchIoRequest = J250DispatchIoRequest;
    init.DxgkDdiInterruptRoutine = J250InterruptRoutine;
    init.DxgkDdiDpcRoutine = J250DpcRoutine;
    init.DxgkDdiQueryChildRelations = J250QueryChildRelations;
#ifdef J250_EA8061S_LOCAL
    init.DxgkDdiQueryInterface=BrightnessQuery;
#endif
    init.DxgkDdiQueryChildStatus = J250QueryChildStatus;
    init.DxgkDdiQueryDeviceDescriptor = J250QueryDeviceDescriptor;
    init.DxgkDdiSetPowerState = J250SetPowerState;
    init.DxgkDdiResetDevice = J250ResetDevice;
    init.DxgkDdiUnload = J250Unload;
    init.DxgkDdiQueryAdapterInfo = J250QueryAdapterInfo;
    init.DxgkDdiSetPointerPosition = J250SetPointerPosition;
    init.DxgkDdiSetPointerShape = J250SetPointerShape;
    init.DxgkDdiIsSupportedVidPn = J250IsSupportedVidPn;
    init.DxgkDdiRecommendFunctionalVidPn = J250RecommendFunctionalVidPn;
    init.DxgkDdiEnumVidPnCofuncModality = J250EnumVidPnCofuncModality;
    init.DxgkDdiSetVidPnSourceVisibility = J250SetVidPnSourceVisibility;
    init.DxgkDdiCommitVidPn = J250CommitVidPn;
    init.DxgkDdiUpdateActiveVidPnPresentPath = J250UpdateActiveVidPnPresentPath;
    init.DxgkDdiRecommendMonitorModes = J250RecommendMonitorModes;
    init.DxgkDdiQueryVidPnHWCapability = J250QueryVidPnHWCapability;
    init.DxgkDdiGetScanLine=J250GetScanLine;
    init.DxgkDdiControlInterrupt=J250ControlInterrupt;
#if J250_ENABLE_RENDER_BACKEND
    J250WddmBindDisplayDdis(&init);
#else
    init.DxgkDdiPresentDisplayOnly = J250PresentDisplayOnly;
#endif
    init.DxgkDdiStopDeviceAndReleasePostDisplayOwnership = J250StopAndRelease;
    init.DxgkDdiSystemDisplayEnable = J250SystemDisplayEnable;
    init.DxgkDdiSystemDisplayWrite = J250SystemDisplayWrite;
#if J250_ENABLE_RENDER_BACKEND
    NTSTATUS result = DxgkInitialize(object, registry, &init);
#else
    NTSTATUS result = DxgkInitializeDisplayOnlyDriver(object, registry, &init);
#endif
    /* Persist the actual registration result even if PnP reports only Code 37. */
    OBJECT_ATTRIBUTES attr;
    HANDLE key;
    UNICODE_STRING value; RtlInitUnicodeString(&value, L"DisplayInitStatus");
    InitializeObjectAttributes(&attr, registry, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_SET_VALUE, &attr))) {
        (void)ZwSetValueKey(key, &value, 0, REG_DWORD, &result, sizeof(result));
        ZwClose(key);
    }
    return result;
}

NTSTATUS J250AddDevice(PDEVICE_OBJECT pdo, PVOID *context)
{
    J250_DEVICE *d;
    if (!pdo || !context) return STATUS_INVALID_PARAMETER;
    *context = NULL;
    d = (J250_DEVICE *)ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*d), J250_POOL_TAG);
    if (!d) return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(d, sizeof(*d));
    d->Pdo = pdo;
    d->Brightness=65;
    d->AdapterPower = d->MonitorPower = PowerDeviceD0;
    d->Rotation = D3DKMDT_VPPR_IDENTITY;
    d->SourceWidth = J250_WIDTH;
    d->SourceHeight = J250_HEIGHT;
    ExInitializeFastMutex(&d->PresentMutex);
    *context = d;
    return STATUS_SUCCESS;
}

/* Resource access is limited to complete translated ACPI memory resources.
 * Descriptor contents alone never authorize an arbitrary physical mapping. */
static BOOLEAN J250HasResource(const CM_RESOURCE_LIST *list, ULONG address, ULONG bytes)
{
    ULONG i, j;
    ULONGLONG end = (ULONGLONG)address + bytes;
    /* This ACPI device supplies one full resource descriptor. Do not index
     * variable-sized CM_FULL_RESOURCE_DESCRIPTORs as a fixed-size array. */
    if (!list || !bytes || end > 0x100000000ULL || list->Count != 1U) return FALSE;
    for (i = 0; i < list->Count; ++i) {
        const CM_PARTIAL_RESOURCE_LIST *part = &list->List[i].PartialResourceList;
        if (part->Count > 256U) return FALSE;
        for (j = 0; j < part->Count; ++j) {
            const CM_PARTIAL_RESOURCE_DESCRIPTOR *r = &part->PartialDescriptors[j];
            ULONGLONG start, limit;
            if (r->Type != CmResourceTypeMemory ||
                (r->Flags & (CM_RESOURCE_MEMORY_READ_ONLY | CM_RESOURCE_MEMORY_WRITE_ONLY))) continue;
            start = (ULONGLONG)r->u.Memory.Start.QuadPart;
            limit = start + r->u.Memory.Length;
            if (limit >= start && address >= start && end <= limit) return TRUE;
        }
    }
    return FALSE;
}

static PVOID J250Map(ULONG address, SIZE_T length)
{
    PHYSICAL_ADDRESS physical;
    physical.QuadPart = address;
    return MmMapIoSpace(physical, length, MmNonCached);
}

static BOOLEAN J250DescriptorValid(const J250_DISPLAY_HANDOFF *h)
{
    ULONG bpp, i;
    if (h->Signature != J250_DISPLAY_SIGNATURE || h->Version != J250_DISPLAY_VERSION ||
        h->Size != sizeof(*h) || (h->Flags & J250_DISPLAY_FLAG_READY) != J250_DISPLAY_FLAG_READY ||
        (h->Flags & ~0x1FU) ||
        h->Width != J250_WIDTH || h->Height != J250_HEIGHT ||
        h->GopAddress != 0xA8500000U || h->GopPitch != J250_WIDTH * 4U)
        return FALSE;
    for (i = 0; i < 8U; ++i) if (h->Reserved[i]) return FALSE;
    if (h->PixelFormat == J250_DISPLAY_FORMAT_BGR888) {
        if (h->FramebufferAddress != 0xA8001000U ||
            (h->Flags & J250_DISPLAY_FLAG_DIRECT32)) return FALSE;
        bpp = 3U;
    } else if (h->PixelFormat == J250_DISPLAY_FORMAT_BGRX8888) {
        if (h->FramebufferAddress != h->GopAddress ||
            !(h->Flags & J250_DISPLAY_FLAG_DIRECT32)) return FALSE;
        bpp = 4U;
    } else return FALSE;
    return h->Pitch == J250_WIDTH * bpp &&
           h->FramebufferBytes == h->Pitch * J250_HEIGHT &&
           j250_surface_valid(h->Width, h->Height, h->Pitch, bpp, h->FramebufferBytes);
}

NTSTATUS J250OwnershipCommand(J250_DEVICE *d, ULONG command)
{
    ULONG seq, expected, attempt;
    ULONGLONG startTime;
    LARGE_INTEGER delay;
    volatile J250_DISPLAY_HANDOFF *h = d->Handoff;
    if (!h || (command != J250_DISPLAY_COMMAND_ACQUIRE &&
               command != J250_DISPLAY_COMMAND_RELEASE)) return STATUS_INVALID_PARAMETER;
    expected = command == J250_DISPLAY_COMMAND_ACQUIRE ?
               J250_DISPLAY_OWNER_WINDOWS : J250_DISPLAY_OWNER_FIRMWARE;
    /* A RELEASE can be acknowledged after our wait times out. Relinquish
     * local ownership before publication so a later normal/crash callback
     * can never draw concurrently with resumed firmware in that case. */
    if (command == J250_DISPLAY_COMMAND_RELEASE) InterlockedExchange(&d->Owned, FALSE);
    seq = h->RequestSequence + 1U;
    if (seq == 0U) seq = 1U;
    /* Stop all local writes before asking firmware to resume. These are full
     * ARM barriers, including any outstanding noncacheable pixel stores. */
    J250MemoryBarrier();
    h->Command = command;
    J250MemoryBarrier();
    h->RequestSequence = seq;
    J250MemoryBarrier();
    J250Report(d, command == J250_DISPLAY_COMMAND_ACQUIRE ? J250_STAGE_ACQUIRE_REQUEST :
                J250_STAGE_RELEASE_REQUEST, STATUS_PENDING);
    startTime = KeQueryInterruptTime();
    delay.QuadPart = -10000LL; /* 1 ms; bounded wait, never a speculative ACK. */
    for (attempt = 0; attempt < 1000U; ++attempt) {
        if (h->AckSequence == seq) {
            J250MemoryBarrier();
            if (h->Status != J250_DISPLAY_STATUS_OK || h->Owner != expected) {
                J250Report(d, J250_STAGE_FAILED, STATUS_DEVICE_NOT_READY);
                return STATUS_DEVICE_NOT_READY;
            }
            InterlockedExchange(&d->Owned, expected == J250_DISPLAY_OWNER_WINDOWS);
            J250Report(d, command == J250_DISPLAY_COMMAND_ACQUIRE ? J250_STAGE_ACQUIRED :
                        J250_STAGE_RELEASED, STATUS_SUCCESS);
            return STATUS_SUCCESS;
        }
        /* Bound actual elapsed time too: a 1 ms delay can round up to a
         * scheduler tick on RT8.1 and must not make1000polls last16seconds. */
        if (KeQueryInterruptTime() - startTime >= 10000000ULL) break;
        (void)KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    d->LastError = (ULONG)STATUS_IO_TIMEOUT;
    J250Report(d, J250_STAGE_FAILED, STATUS_IO_TIMEOUT);
    return STATUS_IO_TIMEOUT;
}

VOID J250Unmap(J250_DEVICE *d)
{
    if(d->PanelDsi){
        MmUnmapIoSpace((PVOID)d->PanelDsi,0x200);
        d->PanelDsi=NULL;
    }
    if(d->PanelIrq){
        volatile ULONG *mapped=d->PanelIrq;
        /* Stop has already masked INTF1 under interrupt exclusion. */
        d->PanelIrq=NULL;
        MmUnmapIoSpace((PVOID)mapped,12);
    }
    if(d->Timing){
        MmUnmapIoSpace((PVOID)d->Timing,J250_INTF1_BYTES);
        d->Timing=NULL;
    }
    J250GpuUnmap(d);
    if (d->Gpu) return; /* Keep every ownership/DMA mapping on failed halt. */
    if (d->SourceStaging) ExFreePoolWithTag(d->SourceStaging, J250_POOL_TAG);
    d->SourceStaging = NULL;
    if(d->RowBatch)ExFreePoolWithTag(d->RowBatch,J250_POOL_TAG);
    d->RowBatch=NULL;
    if (d->GopSeparateMapping && d->GopFramebuffer)
        MmUnmapIoSpace((PVOID)d->GopFramebuffer, d->GopBytes);
    d->GopFramebuffer = NULL;
    d->GopSeparateMapping = FALSE;
    if (d->Framebuffer) MmUnmapIoSpace((PVOID)d->Framebuffer, d->FramebufferBytes);
    d->Framebuffer = NULL;
    if (d->Handoff) MmUnmapIoSpace((PVOID)d->Handoff, J250_DISPLAY_HANDOFF_BYTES);
    d->Handoff = NULL;
}

#if J250_ENABLE_RENDER_BACKEND
static VOID WriteDisplayStatus(PCWSTR name,NTSTATUS result)
{
    OBJECT_ATTRIBUTES attr;
    HANDLE key;
    UNICODE_STRING value,path;
    if(KeGetCurrentIrql()!=PASSIVE_LEVEL)return;
    RtlInitUnicodeString(&value,name);
    RtlInitUnicodeString(&path,L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\qcom_adreno308");
    InitializeObjectAttributes(&attr,&path,OBJ_KERNEL_HANDLE|OBJ_CASE_INSENSITIVE,NULL,NULL);
    if(NT_SUCCESS(ZwOpenKey(&key,KEY_SET_VALUE,&attr))){
        (void)ZwSetValueKey(key,&value,0,REG_DWORD,&result,sizeof(result));
        ZwClose(key);
    }
}
VOID J250BootValue(PCWSTR name,NTSTATUS result)
{
#if defined(J250_WP81_RENDER) && !defined(J250_BOOT_REGISTRY_TRACE)
    UNREFERENCED_PARAMETER(name);
    UNREFERENCED_PARAMETER(result);
#else
    WriteDisplayStatus(name,result);
#endif
}
static NTSTATUS StartDisplay(PVOID,PDXGK_START_INFO,PDXGKRNL_INTERFACE,PULONG,PULONG);
NTSTATUS J250StartDevice(PVOID ctx,PDXGK_START_INFO info,PDXGKRNL_INTERFACE iface,PULONG n,PULONG m)
{
    NTSTATUS result=StartDisplay(ctx,info,iface,n,m);
    J250BootValue(L"StartStatus",result);
    return result;
}
static NTSTATUS StartDisplay(
#else
NTSTATUS J250StartDevice(
#endif
PVOID context, PDXGK_START_INFO start,
                        PDXGKRNL_INTERFACE interface, PULONG sources, PULONG children)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    DXGK_DEVICE_INFO information;
    NTSTATUS status;
    ULONG i;
    ULONGLONG readyStart;
    LARGE_INTEGER readyDelay;
    BOOLEAN requested = FALSE;
    UNREFERENCED_PARAMETER(start);
    if (!d || !interface || !sources || !children || d->Started || d->Handoff)
        return STATUS_INVALID_PARAMETER;
    *sources = *children = 0;
    if (interface->Size < FIELD_OFFSET(DXGKRNL_INTERFACE, DxgkCbAcquirePostDisplayOwnership)+sizeof(interface->DxgkCbAcquirePostDisplayOwnership) ||
        !interface->DxgkCbGetDeviceInformation || !interface->DxgkCbAcquirePostDisplayOwnership ||
        !interface->DxgkCbQueryVidPnInterface)
        return STATUS_NOT_SUPPORTED;
    RtlZeroMemory(&d->Dxgk,sizeof(d->Dxgk));
    RtlCopyMemory(&d->Dxgk,interface,min(interface->Size,sizeof(d->Dxgk)));
    RtlZeroMemory(&information, sizeof(information));
    status = d->Dxgk.DxgkCbGetDeviceInformation(d->Dxgk.DeviceHandle, &information);
    if (!NT_SUCCESS(status)) return status;
    if (!J250HasResource(information.TranslatedResourceList,
                         J250_DISPLAY_HANDOFF_ADDRESS, J250_DISPLAY_HANDOFF_BYTES))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    d->Handoff = (volatile J250_DISPLAY_HANDOFF *)J250Map(
        J250_DISPLAY_HANDOFF_ADDRESS, J250_DISPLAY_HANDOFF_BYTES);
    if (!d->Handoff) return STATUS_INSUFFICIENT_RESOURCES;
    J250Report(d, J250_STAGE_MAPPED, STATUS_SUCCESS);
    /* EBS publishes the stable descriptor before CPU1 adds MONITOR. Allow
     * that final readiness bit to arrive without accepting missing geometry. */
    readyStart = KeQueryInterruptTime();
    readyDelay.QuadPart = -10000LL;
    while (d->Handoff->Signature == J250_DISPLAY_SIGNATURE &&
           (d->Handoff->Flags & (J250_DISPLAY_FLAG_READY & ~J250_DISPLAY_FLAG_MONITOR)) ==
             (J250_DISPLAY_FLAG_READY & ~J250_DISPLAY_FLAG_MONITOR) &&
           !(d->Handoff->Flags & J250_DISPLAY_FLAG_MONITOR)) {
        if (KeQueryInterruptTime() - readyStart >= 10000000ULL) break;
        (void)KeDelayExecutionThread(KernelMode, FALSE, &readyDelay);
    }
    J250MemoryBarrier();
    for (i = 0; i < sizeof(d->Snapshot) / sizeof(unsigned int); ++i)
        ((unsigned int *)&d->Snapshot)[i] = ((volatile unsigned int *)d->Handoff)[i];
    J250MemoryBarrier();
    if (!J250DescriptorValid(&d->Snapshot)) {
        status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
    }
    J250Report(d, J250_STAGE_DESCRIPTOR, STATUS_SUCCESS);
    d->FramebufferBytes = d->Snapshot.FramebufferBytes;
    d->GopBytes = (SIZE_T)d->Snapshot.GopPitch * J250_HEIGHT;
    d->BytesPerPixel = d->Snapshot.PixelFormat == J250_DISPLAY_FORMAT_BGR888 ? 3U : 4U;
    d->SourceStaging = (UCHAR *)ExAllocatePoolWithTag(NonPagedPoolNx,
        (SIZE_T)J250_WIDTH * J250_HEIGHT * 4U, J250_POOL_TAG);
    d->RowBatch=ExAllocatePoolWithTag(NonPagedPoolNx,65536U,J250_POOL_TAG);
    if (!d->SourceStaging) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
    if (!J250HasResource(information.TranslatedResourceList, d->Snapshot.FramebufferAddress,
                         (ULONG)d->FramebufferBytes) ||
        !J250HasResource(information.TranslatedResourceList, d->Snapshot.GopAddress,
                         (ULONG)d->GopBytes)) {
        status = STATUS_DEVICE_CONFIGURATION_ERROR; goto fail;
    }
    /* Direct panel scanout uses a single BGRX mapping with alpha ignored.
     * No second alias is created for GOP. */
    d->DirectWrites=FALSE;
    if(d->Snapshot.PixelFormat==J250_DISPLAY_FORMAT_BGRX8888 &&
       (d->Snapshot.Flags&J250_DISPLAY_FLAG_DIRECT32) &&
       d->Snapshot.GopAddress==d->Snapshot.FramebufferAddress){
        PHYSICAL_ADDRESS pa;
        pa.QuadPart=d->Snapshot.FramebufferAddress;
        d->Framebuffer=MmMapIoSpace(pa,d->FramebufferBytes,MmWriteCombined);
        d->DirectWrites=d->Framebuffer!=NULL;
    }
    if(!d->Framebuffer)d->Framebuffer = (volatile UCHAR *)J250Map(d->Snapshot.FramebufferAddress, d->FramebufferBytes);
    if (!d->Framebuffer) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
    if (d->Snapshot.GopAddress == d->Snapshot.FramebufferAddress) {
        d->GopFramebuffer = d->Framebuffer;
    } else {
        d->GopFramebuffer = (volatile UCHAR *)J250Map(d->Snapshot.GopAddress, d->GopBytes);
        if (!d->GopFramebuffer) { status = STATUS_INSUFFICIENT_RESOURCES; goto fail; }
        d->GopSeparateMapping = TRUE;
    }
    J250Report(d, J250_STAGE_FRAMEBUFFERS, STATUS_SUCCESS);
    RtlZeroMemory(&d->Post, sizeof(d->Post));
    status = d->Dxgk.DxgkCbAcquirePostDisplayOwnership(d->Dxgk.DeviceHandle, &d->Post);
    if (!NT_SUCCESS(status)) goto fail;
    if (d->Post.Width != J250_WIDTH || d->Post.Height != J250_HEIGHT ||
        d->Post.Pitch != d->Snapshot.GopPitch ||
        d->Post.PhysicAddress.QuadPart != d->Snapshot.GopAddress ||
        (d->Post.ColorFormat != D3DDDIFMT_X8R8G8B8 && d->Post.ColorFormat != D3DDDIFMT_A8R8G8B8)) {
        status = STATUS_GRAPHICS_DRIVER_MISMATCH; goto fail;
    }
    J250Report(d, J250_STAGE_POST_ACQUIRED, STATUS_SUCCESS);
    requested = TRUE;
    status = J250OwnershipCommand(d, J250_DISPLAY_COMMAND_ACQUIRE);
    if (!NT_SUCCESS(status)) goto fail;
    status = J250GpuInitialize(d, information.TranslatedResourceList);
    if (!NT_SUCCESS(status) && !J250GpuCpuAccessSafe(d)) goto fail;
    /* Optional on older firmware. Never derive a mapping from a handoff
     * address alone. Only use an exact read-only translated descriptor. */
    if(d->Snapshot.MdpAddress==0x01A00000U&&information.TranslatedResourceList&&
       information.TranslatedResourceList->Count==1){
        const CM_PARTIAL_RESOURCE_LIST *list=&information.TranslatedResourceList->List[0].PartialResourceList;
        ULONG index;
        for(index=0;index<list->Count&&list->Count<=256U;index++){
            const CM_PARTIAL_RESOURCE_DESCRIPTOR *res=&list->PartialDescriptors[index];
            if(res->Type==CmResourceTypeMemory&&(res->Flags&CM_RESOURCE_MEMORY_READ_ONLY)&&
               !(res->Flags&CM_RESOURCE_MEMORY_WRITE_ONLY)&&
               res->u.Memory.Start.QuadPart==J250_INTF1_BASE&&res->u.Memory.Length==J250_INTF1_BYTES){
                d->Timing=J250Map(J250_INTF1_BASE,J250_INTF1_BYTES);
                break;
            }
        }
    }
    if(!d->Timing||!J250HasResource(information.TranslatedResourceList,0x01A01010U,12U)||
       !d->Dxgk.DxgkCbSynchronizeExecution||!d->Dxgk.DxgkCbNotifyInterrupt||
       !d->Dxgk.DxgkCbQueueDpc||!d->Dxgk.DxgkCbNotifyDpc||
       !(d->Timing[0]&1U)||(d->Timing[2]>>16)!=710U||d->Timing[3]!=710U*976U||
       d->Timing[7]!=710U*12U||d->Timing[9]!=710U*972U-1U){
        status=STATUS_DEVICE_CONFIGURATION_ERROR;goto fail;
    }
    d->VsyncRequested=d->VsyncOn=FALSE;
    d->SyncChanges=0;d->SyncResult=0;
    d->PanelIrq=J250Map(0x01A01010U,12);
    if(!d->PanelIrq){status=STATUS_INSUFFICIENT_RESOURCES;goto fail;}
#ifdef J250_EA8061S_LOCAL
    if(J250HasResource(information.TranslatedResourceList,0x01A94000,0x200))
        d->PanelDsi=J250Map(0x01A94000,0x200);
#endif
    d->Post.TargetId = 0;
    d->Post.AcpiId = 0; /* Matches QueryChildRelations' internal panel UID. */
    d->AdapterPower = d->MonitorPower = PowerDeviceD0;
    d->Visible = TRUE;
    d->ModeActive = FALSE;
    d->PathPoweredOff = FALSE;
    d->NeedsFullPresent = TRUE;
    InterlockedExchange(&d->SystemDisplay, FALSE);
    InterlockedExchange(&d->Started, TRUE);
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"GpuInit",status);
    status=J250WddmAttach(d,information.TranslatedResourceList);
    if(!NT_SUCCESS(status)){
        InterlockedExchange(&d->Started,FALSE);
        if(d->RenderBackend && !NT_SUCCESS(J250WddmDetach(d))){
            J250Report(d,J250_STAGE_FAILED,status);
            return status;
        }
        goto fail;
    }
#endif
    J250Report(d, J250_STAGE_STARTED, STATUS_SUCCESS);
    *sources = *children = 1;
    return STATUS_SUCCESS;
fail:
    d->LastError = (ULONG)status;
    if (!NT_SUCCESS(J250GpuStop(d))) {
        /* An uncertain GPU can still own DMA. Preserve mappings and firmware
         * exclusion so neither a CPU fallback nor CpuMon races its writes. */
        J250Report(d, J250_STAGE_FAILED, status);
        return status;
    }
    if (requested) {
        /* Cancels even an acquire ACK that arrives after its timeout. A
         * persistent RELEASE request remains in reserved RAM if CPU1 is
         * unresponsive. Never touch pixels on this failure path. */
        (void)J250OwnershipCommand(d, J250_DISPLAY_COMMAND_RELEASE);
    }
    InterlockedExchange(&d->Owned, FALSE);
    J250Report(d, J250_STAGE_FAILED, status);
    J250Unmap(d);
    return status;
}

VOID J250Blank(J250_DEVICE *d)
{
    J250_GPU_PRESENT_RESULT gpuResult;
    NTSTATUS gpuFailure;
#if J250_ENABLE_RENDER_BACKEND
    if(d->RenderOnline){(void)J250WddmRefresh(d,TRUE);return;}
#endif
    if (!d->Owned || !d->Framebuffer || !J250GpuCpuAccessSafe(d)) return;
    gpuResult = J250GpuBlank(d, &gpuFailure);
    if (gpuResult == J250_GPU_PRESENT_FAILED_BUSY) return;
    if (gpuResult == J250_GPU_PRESENT_COMPLETE) {
        d->NeedsFullPresent = TRUE; return;
    }
    j250_clear_surface(d->Framebuffer, d->Snapshot.Pitch,
                       J250_WIDTH, J250_HEIGHT, d->BytesPerPixel);
    J250MemoryBarrier();
    J250GpuCpuChanged(d);
    d->NeedsFullPresent = TRUE;
}

NTSTATUS J250StopDevice(PVOID context)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    NTSTATUS status = STATUS_SUCCESS;
    if (!d) return STATUS_INVALID_PARAMETER;
#if J250_ENABLE_RENDER_BACKEND
    /* PnP excludes requests here. Joining the render worker must precede
     * the fast mutex, which raises IRQL to APC_LEVEL. */
    status=J250WddmDetach(d);
    if(!NT_SUCCESS(status))return status;
#endif
    ExAcquireFastMutex(&d->PresentMutex);
    status=J250SwitchVsync(d,FALSE,FALSE);
    if(!NT_SUCCESS(status)){ExReleaseFastMutex(&d->PresentMutex);return status;}
    InterlockedExchange(&d->Started, FALSE);
    d->Visible = d->ModeActive = FALSE;
    status = J250GpuStop(d);
    if (!NT_SUCCESS(status)) {
        J250Report(d, J250_STAGE_FAILED, status);
        ExReleaseFastMutex(&d->PresentMutex);
        return status;
    }
    if (d->Handoff) {
        J250MemoryBarrier();
        status = J250OwnershipCommand(d, J250_DISPLAY_COMMAND_RELEASE);
    }
    InterlockedExchange(&d->Owned, FALSE);
    J250Report(d, NT_SUCCESS(status) ? J250_STAGE_STOPPED : J250_STAGE_FAILED, status);
    J250Unmap(d);
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}

NTSTATUS J250StopAndRelease(PVOID context, D3DDDI_VIDEO_PRESENT_TARGET_ID target,
                           PDXGK_DISPLAY_INFORMATION display)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    NTSTATUS status;
    if (!d || !display || (target != 0 && target != D3DDDI_ID_UNINITIALIZED))
        return STATUS_INVALID_PARAMETER;
#if J250_ENABLE_RENDER_BACKEND
    /* PnP excludes requests here. Joining the render worker must precede
     * the fast mutex, which raises IRQL to APC_LEVEL. */
    status=J250WddmDetach(d);
    if(!NT_SUCCESS(status))return status;
#endif
    ExAcquireFastMutex(&d->PresentMutex);
    if (!d->Started || !d->Owned || !d->GopFramebuffer) {
        ExReleaseFastMutex(&d->PresentMutex); return STATUS_DEVICE_NOT_READY;
    }
    status=J250SwitchVsync(d,FALSE,FALSE);
    if(!NT_SUCCESS(status)){ExReleaseFastMutex(&d->PresentMutex);return status;}
    status = J250GpuStop(d);
    if (!NT_SUCCESS(status)) {
        ExReleaseFastMutex(&d->PresentMutex); return status;
    }
    /* The next POST consumer gets the original32-bit GOP buffer. Blank both
     * surfaces while exclusively owned before resuming24-bit conversion. */
    J250Blank(d);
    if (d->GopSeparateMapping)
        j250_clear_surface(d->GopFramebuffer, d->Snapshot.GopPitch, J250_WIDTH, J250_HEIGHT, 4U);
    J250MemoryBarrier();
    d->Visible = d->ModeActive = FALSE;
    status = J250OwnershipCommand(d, J250_DISPLAY_COMMAND_RELEASE);
    if (NT_SUCCESS(status)) {
        *display = d->Post;
        InterlockedExchange(&d->Started, FALSE);
        J250Report(d, J250_STAGE_STOPPED, STATUS_SUCCESS);
        J250Unmap(d);
    }
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}

NTSTATUS J250RemoveDevice(PVOID context)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    NTSTATUS status;
    if (!d) return STATUS_INVALID_PARAMETER;
    if (d->Handoff) {
        status = J250StopDevice(d);
        if (d->Handoff || d->Gpu) return NT_SUCCESS(status) ? STATUS_DEVICE_BUSY : status;
    }
    ExFreePoolWithTag(d, J250_POOL_TAG);
    return STATUS_SUCCESS;
}

VOID J250Unload(VOID) { }

NTSTATUS J250DispatchIoRequest(PVOID context, ULONG source, PVIDEO_REQUEST_PACKET request)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(source);
    if (!request || !request->StatusBlock) return STATUS_INVALID_PARAMETER;
    request->StatusBlock->Status = STATUS_NOT_SUPPORTED;
    request->StatusBlock->Information = 0;
    return STATUS_NOT_SUPPORTED;
}

VOID J250ResetDevice(PVOID context)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    /* Called at arbitrary IRQL. Quiesce normal presentation; firmware is not
     * restarted here, and existing mappings remain available to crash DDI. */
    if (d) InterlockedExchange(&d->SystemDisplay, TRUE);
}

NTSTATUS J250QueryChildRelations(PVOID context, PDXGK_CHILD_DESCRIPTOR children, ULONG size)
{
    UNREFERENCED_PARAMETER(context);
    if (!children || size < 2U * sizeof(*children)) return STATUS_BUFFER_TOO_SMALL;
    RtlZeroMemory(children, size);
    children[0].ChildDeviceType = TypeVideoOutput;
    children[0].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected;
    children[0].ChildCapabilities.Type.VideoOutput.InterfaceTechnology = D3DKMDT_VOT_INTERNAL;
    children[0].ChildCapabilities.Type.VideoOutput.MonitorOrientationAwareness = D3DKMDT_MOA_NONE;
    children[0].ChildUid = 0;
    children[0].AcpiUid = 0;
    return STATUS_SUCCESS;
}

NTSTATUS J250QueryChildStatus(PVOID context, PDXGK_CHILD_STATUS child, BOOLEAN nondestructive)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    UNREFERENCED_PARAMETER(nondestructive);
    if (!d || !child || child->ChildUid != 0) return STATUS_INVALID_PARAMETER;
    if (child->Type != StatusConnection) return STATUS_NOT_SUPPORTED;
    child->HotPlug.Connected = d->Started != FALSE;
    return STATUS_SUCCESS;
}

NTSTATUS J250QueryDeviceDescriptor(PVOID context, ULONG child, PDXGK_DEVICE_DESCRIPTOR descriptor)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(descriptor);
    if (child != 0) return STATUS_INVALID_PARAMETER;
    /* Internal DSI panel has no EDID; its exact supported mode is supplied
     * by RecommendMonitorModes. Do not invent a monitor identity/EDID. */
    return STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
}

NTSTATUS J250SetPowerState(PVOID context, ULONG uid, DEVICE_POWER_STATE power, POWER_ACTION action)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    NTSTATUS status;
    UNREFERENCED_PARAMETER(action);
    if (!d || (uid != DISPLAY_ADAPTER_HW_ID && uid != 0) ||
        power < PowerDeviceD0 || power > PowerDeviceD3) return STATUS_INVALID_PARAMETER;
#if J250_ENABLE_RENDER_BACKEND
    if(d->RenderOnline){
        if(KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
        if(uid==DISPLAY_ADAPTER_HW_ID){
            J250_RENDER_KMD_ADAPTER *a=J250WddmBackendAdapter(d->RenderBackend);
            if(power!=PowerDeviceD0&&!d->RenderSuspended){
                status=J250RenderResetFromTimeout(a);
                if(!NT_SUCCESS(status))return status;
                d->RenderSuspended=TRUE;
            }else if(power==PowerDeviceD0&&d->RenderSuspended){
                status=J250RenderRestartFromTimeout(a);
                if(!NT_SUCCESS(status))return status;
                d->RenderSuspended=FALSE;
            }
        }
        ExAcquireFastMutex(&d->PresentMutex);
        BOOLEAN wasAwake=d->MonitorPower==PowerDeviceD0&&d->AdapterPower==PowerDeviceD0;
        if(uid==DISPLAY_ADAPTER_HW_ID)d->AdapterPower=power;
        else d->MonitorPower=power;
        BOOLEAN awake=d->MonitorPower==PowerDeviceD0&&d->AdapterPower==PowerDeviceD0;
#ifdef J250_EA8061S_LOCAL
        ULONG resumeFlags=(d->PathPoweredOff?1u:0u)|(d->Visible?2u:0u)|
            (d->ModeActive?4u:0u)|(uid==DISPLAY_ADAPTER_HW_ID?8u:0u);
#endif
        /* A D0 transition need not be followed by another VidPn commit.
         * Release the previous blank only on resume, never on a redundant
         * D0 notification or while the other endpoint is still off. */
        if(awake&&!wasAwake){
            d->PathPoweredOff=FALSE;
            d->NeedsFullPresent=TRUE;
        }
        status=J250SwitchVsync(d,awake&&d->VsyncRequested,FALSE);
#ifdef J250_EA8061S_LOCAL
        if(awake&&d->PanelPending&&NT_SUCCESS(PanelApply(d,(UCHAR)d->Brightness)))
            d->PanelPending=FALSE;
#endif
        if(NT_SUCCESS(status))status=J250WddmRefresh(d,!awake);
        J250Report(d,J250_STAGE_POWER,status);
        ExReleaseFastMutex(&d->PresentMutex);
#ifdef J250_EA8061S_LOCAL
        if(awake&&!wasAwake)
            WriteDisplayStatus(L"ResumeFlags",(NTSTATUS)(resumeFlags|(NT_SUCCESS(status)?16u:0u)));
#endif
        return status;
    }
#endif
    ExAcquireFastMutex(&d->PresentMutex);
    if (!J250GpuCpuAccessSafe(d)) {
        ExReleaseFastMutex(&d->PresentMutex); return STATUS_DEVICE_HARDWARE_ERROR;
    }
    if(power!=PowerDeviceD0){
        status=J250SwitchVsync(d,FALSE,FALSE);
        if(!NT_SUCCESS(status)){ExReleaseFastMutex(&d->PresentMutex);return status;}
        J250Blank(d);
    }
    if (!J250GpuCpuAccessSafe(d)) {
        ExReleaseFastMutex(&d->PresentMutex); return STATUS_DEVICE_HARDWARE_ERROR;
    }
    if (uid == DISPLAY_ADAPTER_HW_ID && power != PowerDeviceD0) {
        /* Firmware's startup clock/SCM attestation is not a GPU resume
         * contract. Leave DMA halted and the SMMU blocked across adapter
         * sleep; use CPU presentation after D0 until the next device start. */
        status = J250GpuStop(d);
        if (!NT_SUCCESS(status)) {
            ExReleaseFastMutex(&d->PresentMutex); return status;
        }
    }
    if (uid == DISPLAY_ADAPTER_HW_ID) d->AdapterPower = power;
    else d->MonitorPower = power;
    if (power == PowerDeviceD0) {
        d->NeedsFullPresent = TRUE;
        d->PathPoweredOff = FALSE;
    }
    if(d->VsyncRequested&&d->MonitorPower==PowerDeviceD0&&d->AdapterPower==PowerDeviceD0){
        status=J250SwitchVsync(d,TRUE,FALSE);
        if(!NT_SUCCESS(status)){ExReleaseFastMutex(&d->PresentMutex);return status;}
    }
    J250Report(d, J250_STAGE_POWER, STATUS_SUCCESS);
    ExReleaseFastMutex(&d->PresentMutex);
    /* Panel clocks/rails stay in inherited boot state. This is pixel blanking
     * only; power gating and deep resume are not falsely advertised. */
    return STATUS_SUCCESS;
}

NTSTATUS J250QueryAdapterInfo(CONST HANDLE context, CONST DXGKARG_QUERYADAPTERINFO *query)
{
    DXGK_DRIVERCAPS *caps;
    UNREFERENCED_PARAMETER(context);
    if (!query || !query->pOutputData) return STATUS_INVALID_PARAMETER;
    if (query->Type != DXGKQAITYPE_DRIVERCAPS) return STATUS_NOT_SUPPORTED;
    if (query->OutputDataSize < sizeof(*caps)) return STATUS_BUFFER_TOO_SMALL;
    caps = (DXGK_DRIVERCAPS *)query->pOutputData;
    RtlZeroMemory(caps, sizeof(*caps));
    caps->WDDMVersion = DXGKDDI_WDDMv1_3;
    caps->HighestAcceptableAddress.QuadPart = 0xFFFFFFFFULL;
    caps->SupportNonVGA = TRUE;
    caps->SchedulingCaps.VSyncPowerSaveAware=TRUE;
    /* Commit orientation changes through the full mode path. */
    caps->SupportSmoothRotation = FALSE;
    /* PointerCaps and render caps stay zero. Windows composes
     * the software cursor into its surface. This device is display-only. */
    return STATUS_SUCCESS;
}

NTSTATUS J250SetPointerPosition(CONST HANDLE context, CONST DXGKARG_SETPOINTERPOSITION *position)
{
    UNREFERENCED_PARAMETER(context);
    if (!position || position->VidPnSourceId != 0) return STATUS_INVALID_PARAMETER;
    return position->Flags.Visible ? STATUS_NOT_SUPPORTED : STATUS_SUCCESS;
}

NTSTATUS J250SetPointerShape(CONST HANDLE context, CONST DXGKARG_SETPOINTERSHAPE *shape)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(shape);
    return STATUS_NOT_SUPPORTED;
}
