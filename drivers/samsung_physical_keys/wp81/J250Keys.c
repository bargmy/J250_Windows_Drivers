/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <wdm.h>
#include <acpiioct.h>
#include "armddk.h"
#include "hidport.h"
#include "J250fButtonState.h"

_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28, "Windows RT ARM32 IRP stack ABI");

// KbdClassWP binds only Generic Desktop usage EE, keyboard page 7.
#define KEY_REPORT 1U
#define REPORT_SIZE 5U

typedef struct {
    PDEVICE_OBJECT LowerDevice;
    volatile ULONG *Mailbox;
    IO_CSQ ReadQueue;
    LIST_ENTRY Reads;
    KSPIN_LOCK Lock;
    KEVENT StopEvent;
    HANDLE Thread;
    BOOLEAN Started;
} KEYS_EXT, *PKEYS_EXT;

/* Keep descriptors in .rdata: ARM COFF code addresses carry the Thumb bit. */
static const UCHAR ReportDescriptor[] = {
    0x05,0x01,0x09,0xee,0xa1,0x01,0x85,KEY_REPORT,
    0x05,0x07,
    // Bit order follows J250fButtonState. Remaining WP keys stay released.
    0x09,0x42,0x09,0x43,0x09,0x3b,0x09,0x68,
    0x09,0x29,0x09,0x3c,0x09,0x3f,0x09,0x40,
    0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
    0x95,0x18,0x81,0x03,0xc0
};

static const HID_DESCRIPTOR HidDescriptor = {
    sizeof(HID_DESCRIPTOR), HID_HID_DESCRIPTOR_TYPE, 0x0111, 0, 1,
    {{HID_REPORT_DESCRIPTOR_TYPE, sizeof(ReportDescriptor)}}
};

static NTSTATUS CompleteIrp(PIRP irp, NTSTATUS status, ULONG_PTR bytes)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static PKEYS_EXT QueueExtension(PIO_CSQ queue)
{
    return CONTAINING_RECORD(queue, KEYS_EXT, ReadQueue);
}

static NTSTATUS NTAPI InsertRead(PIO_CSQ queue, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(context);
    PKEYS_EXT ext = QueueExtension(queue);
    if (!ext->Started)
        return STATUS_DEVICE_NOT_READY;
    InsertTailList(&ext->Reads, &irp->Tail.Overlay.ListEntry);
    return STATUS_SUCCESS;
}

static VOID NTAPI RemoveRead(PIO_CSQ queue, PIRP irp)
{
    UNREFERENCED_PARAMETER(queue);
    RemoveEntryList(&irp->Tail.Overlay.ListEntry);
}

static PIRP NTAPI PeekRead(PIO_CSQ queue, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(context);
    PLIST_ENTRY head = &QueueExtension(queue)->Reads;
    PLIST_ENTRY next = irp ? irp->Tail.Overlay.ListEntry.Flink : head->Flink;
    return next == head ? NULL : CONTAINING_RECORD(next, IRP, Tail.Overlay.ListEntry);
}

static VOID NTAPI LockReads(PIO_CSQ queue, PKIRQL irql)
{
    KeAcquireSpinLock(&QueueExtension(queue)->Lock, irql);
}

static VOID NTAPI UnlockReads(PIO_CSQ queue, KIRQL irql)
{
    KeReleaseSpinLock(&QueueExtension(queue)->Lock, irql);
}

static VOID NTAPI CancelRead(PIO_CSQ queue, PIRP irp)
{
    UNREFERENCED_PARAMETER(queue);
    CompleteIrp(irp, STATUS_CANCELLED, 0);
}

static BOOLEAN ReportKeys(PKEYS_EXT ext, UCHAR id, UCHAR state)
{
    PIRP irp = IoCsqRemoveNextIrp(&ext->ReadQueue, NULL);
    if (!irp)
        return FALSE;
    PUCHAR report = irp->UserBuffer;
    RtlZeroMemory(report, REPORT_SIZE);
    report[0] = id;
    report[1] = state;
    CompleteIrp(irp, STATUS_SUCCESS, REPORT_SIZE);
    return TRUE;
}

/* The KEYS ACPI node owns the mailbox notification methods. Only this
 * passive worker evaluates them; CPU1 alone touches the controller until
 * it publishes UFN1 after stopping the endpoints. */
static BOOLEAN UsbMethod(PKEYS_EXT ext, ULONG name)
{
    ACPI_EVAL_INPUT_BUFFER in = {0};
    ACPI_EVAL_OUTPUT_BUFFER out = {0};
    IO_STATUS_BLOCK ios;
    KEVENT event;
    in.Signature = ACPI_EVAL_INPUT_BUFFER_SIGNATURE;
    in.MethodNameAsUlong = name;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    PIRP irp = IoBuildDeviceIoControlRequest(IOCTL_ACPI_EVAL_METHOD,
        ext->LowerDevice, &in, sizeof(in), &out, sizeof(out), FALSE, &event, &ios);
    if (!irp) return FALSE;
    NTSTATUS st = IoCallDriver(ext->LowerDevice, irp);
    if (st == STATUS_PENDING) {
        KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
        st = ios.Status;
    }
    return NT_SUCCESS(st) && out.Signature == ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE &&
        out.Count == 1 && out.Argument[0].Type == ACPI_METHOD_ARGUMENT_INTEGER &&
        out.Argument[0].Argument == 0x31464E55;
}

extern POBJECT_TYPE NTSYSAPI *IoDriverObjectType;
NTKERNELAPI NTSTATUS NTAPI ObReferenceObjectByName(PUNICODE_STRING, ULONG,
    PVOID, ACCESS_MASK, POBJECT_TYPE, KPROCESSOR_MODE, PVOID, PVOID *);

/* Notify(BusCheck) queues work; it is not itself a release acknowledgement.
 * The WP8.1 ChipIdea service is demand-loaded for this single controller.
 * Fail closed on any lookup error other than a missing driver object. */
static BOOLEAN UsbDriverGone(void)
{
    UNICODE_STRING name = RTL_CONSTANT_STRING(L"\\Driver\\usbfnchipidea");
    PVOID object;
    NTSTATUS st = ObReferenceObjectByName(&name, OBJ_CASE_INSENSITIVE, NULL,
        0, *IoDriverObjectType, KernelMode, NULL, &object);
    if (NT_SUCCESS(st)) ObDereferenceObject(object);
    return st == STATUS_OBJECT_NAME_NOT_FOUND;
}

static VOID NTAPI PollKeys(PVOID context)
{
    PKEYS_EXT ext = context;
    LARGE_INTEGER delay;
    delay.QuadPart = -100000LL;
    UCHAR previous = 0, stable = 0, reported = 0;
    UCHAR lastNav = 0;
    UCHAR wakeKeys = 0, consumed = 0;
    ULONGLONG backUntil = 0;
    PHYSICAL_ADDRESS address;
    /* JDD1 display diagnostics, MonitorPower at word 20. */
    address.QuadPart = 0xD800C100;
    volatile ULONG *display = MmMapIoSpace(address, 84, MmNonCached);
    address.QuadPart = 0xD8053000;
    volatile ULONG *page = MmMapIoSpace(address, 4096, MmNonCached);
    if (page) {
        page[6] = 0x4b455953;
        page[7] = page[8] = page[9] = 0;
        if (page[64] == 0x314E4F4D && UsbMethod(ext, 0x4B484355)) // UCHK
            page[64] = 0x314D5241;
    }
    BOOLEAN armed = FALSE;
    ULONG attempts = 0;
    ULONG rundown = 0;
    while (KeWaitForSingleObject(&ext->StopEvent, Executive, KernelMode,
                                 FALSE, &delay) == STATUS_TIMEOUT) {
        if (page && page[64] == 0x314D5241) {
            attempts = rundown = 0;
        } else if (page && page[65] == 0x454D4954 &&
                   (page[64] == 0x314E4957 || page[64] == 0x314E4655)) {
            /* TIME: no host address for 60 s. Withdraw UFN0, then require
             * a full second of driver absence before granting ownership. */
            if (!rundown) {
                if (UsbMethod(ext, 0x46464F55)) rundown = 1; // UOFF
            } else if (!UsbDriverGone()) {
                rundown = 1;
            } else if (++rundown > 100) {
                page[64] = 0x314B4342; // BCK1
            }
        } else if (page && page[64] == 0x314E4655 && attempts < 3) {
            ++attempts;
            /* Leave a visible disconnect before Windows enables the pullup. */
            LARGE_INTEGER detach;
            detach.QuadPart = -1000000LL;
            if (KeWaitForSingleObject(&ext->StopEvent, Executive, KernelMode,
                                      FALSE, &detach) != STATUS_TIMEOUT)
                break;
            if (UsbMethod(ext, 0x304F4755)) page[64] = 0x314E4957; // UGO0
        }
        ULONG word = *ext->Mailbox;
        if ((word & 0xFFFF0000U) != J250F_BUTTON_VALID)
            continue;
        UCHAR state = (UCHAR)(word & 0xF);
        if (!armed) {
            /* Ignore keys held across boot, especially the power button. */
            armed = state == 0;
            continue;
        }
        if (state == previous)
            stable = state;
        previous = state;
        /* WP keeps HID reads posted in screen-off idle. Latch wake-only
         * edges through release, even if D0 returns while still held. */
        UCHAR pressed = stable & (J250F_BUTTON_POWER | J250F_BUTTON_HOME);
        UCHAR down = pressed & ~wakeKeys;
        consumed &= pressed;
        if (down && display && display[0] == 0x3144444a && display[20] == PowerDeviceD3) {
            consumed |= down;
            PoSetSystemState(ES_USER_PRESENT);
        }
        wakeKeys = pressed;

        ULONG nav = page ? page[0] : 0;
        UCHAR touch = (nav & ~3u) == 0x4e560000 ? nav & 3u : 0;
        if (page && touch != lastNav) ++page[7];
        ULONGLONG now = KeQueryInterruptTime();
        /* WP8.1 opens the task switcher on a long Back. A tap of Recents
         * generates one hold; physical Back follows the actual contact. */
        if ((touch & 1) && !(lastNav & 1))
            backUntil = now + 9000000ULL;
        lastNav = touch;
        UCHAR combined = (stable & ~consumed) | (((touch & 2) || now < backUntil) ? 0x10 : 0);
        if (combined != reported && ReportKeys(ext, KEY_REPORT, combined)) {
            if (page && ((combined ^ reported) & 0x10)) ++page[8];
            reported = combined;
        }
        if (page) page[9] = reported;
    }
    if (page && page[64] == 0x314D5241) page[64] = 0x314E4F4D;
    if (page) MmUnmapIoSpace((PVOID)page, 4096);
    if (display) MmUnmapIoSpace((PVOID)display, 84);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

static NTSTATUS NTAPI HidRequest(PDEVICE_OBJECT device, PIRP irp)
{
    PHID_DEVICE_EXTENSION hid = device->DeviceExtension;
    PKEYS_EXT ext = hid->MiniDeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    ULONG length = stack->Parameters.DeviceIoControl.OutputBufferLength;
    const VOID *data;
    ULONG size;
    switch (stack->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_HID_GET_DEVICE_DESCRIPTOR:
        data = &HidDescriptor;
        size = sizeof(HidDescriptor);
        break;
    case IOCTL_HID_GET_REPORT_DESCRIPTOR:
        data = ReportDescriptor;
        size = sizeof(ReportDescriptor);
        break;
    case IOCTL_HID_GET_DEVICE_ATTRIBUTES: {
        static const HID_DEVICE_ATTRIBUTES attributes = {
            sizeof(HID_DEVICE_ATTRIBUTES), 0x04E8, 0x2501, 0x0100, {0}
        };
        data = &attributes;
        size = sizeof(attributes);
        break;
    }
    case IOCTL_HID_READ_REPORT: {
        if (!irp->UserBuffer || length < REPORT_SIZE)
            return CompleteIrp(irp, STATUS_BUFFER_TOO_SMALL, 0);
        NTSTATUS status = IoCsqInsertIrpEx(&ext->ReadQueue, irp, NULL, NULL);
        return NT_SUCCESS(status) ? STATUS_PENDING : CompleteIrp(irp, status, 0);
    }
    case IOCTL_HID_ACTIVATE_DEVICE:
    case IOCTL_HID_DEACTIVATE_DEVICE:
        return CompleteIrp(irp, STATUS_SUCCESS, 0);
    default:
        return CompleteIrp(irp, STATUS_NOT_SUPPORTED, 0);
    }
    if (!irp->UserBuffer || length < size)
        return CompleteIrp(irp, STATUS_BUFFER_TOO_SMALL, 0);
    RtlCopyMemory(irp->UserBuffer, data, size);
    return CompleteIrp(irp, STATUS_SUCCESS, size);
}

static VOID StopKeys(PKEYS_EXT ext)
{
    KIRQL irql;
    KeAcquireSpinLock(&ext->Lock, &irql);
    ext->Started = FALSE;
    KeReleaseSpinLock(&ext->Lock, irql);
    if (ext->Thread) {
        KeSetEvent(&ext->StopEvent, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(ext->Thread, FALSE, NULL);
        ZwClose(ext->Thread);
        ext->Thread = NULL;
    }
    PIRP irp;
    while ((irp = IoCsqRemoveNextIrp(&ext->ReadQueue, NULL)) != NULL)
        CompleteIrp(irp, STATUS_DEVICE_NOT_READY, 0);
    if (ext->Mailbox) {
        MmUnmapIoSpace((PVOID)ext->Mailbox, sizeof(*ext->Mailbox));
        ext->Mailbox = NULL;
    }
}

static NTSTATUS StartKeys(PKEYS_EXT ext, PCM_RESOURCE_LIST resources)
{
    if (!resources)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    /* ACPI supplies one translated, read-only register in one resource group. */
    if (resources->Count != 1)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    PCM_PARTIAL_RESOURCE_LIST partial = &resources->List[0].PartialResourceList;
    for (ULONG i = 0; i < partial->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR resource = &partial->PartialDescriptors[i];
        if (resource->Type == CmResourceTypeMemory &&
            resource->u.Memory.Start.QuadPart == J250F_BUTTON_ADDRESS &&
            resource->u.Memory.Length == sizeof(*ext->Mailbox)) {
            ext->Mailbox = MmMapIoSpace(resource->u.Memory.Start,
                                        sizeof(*ext->Mailbox), MmNonCached);
            break;
        }
    }
    if (!ext->Mailbox)
        return STATUS_DEVICE_CONFIGURATION_ERROR;

    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeInitializeEvent(&ext->StopEvent, NotificationEvent, FALSE);
    NTSTATUS status = PsCreateSystemThread(&ext->Thread, SYNCHRONIZE, &attributes,
                                          NULL, NULL, PollKeys, ext);
    if (!NT_SUCCESS(status)) {
        StopKeys(ext);
        return status;
    }
    KIRQL irql;
    KeAcquireSpinLock(&ext->Lock, &irql);
    ext->Started = TRUE;
    KeReleaseSpinLock(&ext->Lock, irql);
    return STATUS_SUCCESS;
}

static NTSTATUS NTAPI Pnp(PDEVICE_OBJECT device, PIRP irp)
{
    PHID_DEVICE_EXTENSION hid = device->DeviceExtension;
    PKEYS_EXT ext = hid->MiniDeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->MinorFunction == IRP_MN_START_DEVICE) {
        if (!IoForwardIrpSynchronously(ext->LowerDevice, irp))
            return CompleteIrp(irp, STATUS_UNSUCCESSFUL, 0);
        NTSTATUS status = irp->IoStatus.Status;
        if (NT_SUCCESS(status))
            status = StartKeys(ext, stack->Parameters.StartDevice.AllocatedResourcesTranslated);
        return CompleteIrp(irp, status, 0);
    }
    if (stack->MinorFunction == IRP_MN_STOP_DEVICE ||
        stack->MinorFunction == IRP_MN_SURPRISE_REMOVAL ||
        stack->MinorFunction == IRP_MN_REMOVE_DEVICE)
        StopKeys(ext);
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(ext->LowerDevice, irp);
}

static NTSTATUS NTAPI Power(PDEVICE_OBJECT device, PIRP irp)
{
    PHID_DEVICE_EXTENSION hid = device->DeviceExtension;
    /* Vista and later do not require PoStartNextPowerIrp. */
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(hid->NextDeviceObject, irp);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT device)
{
    UNREFERENCED_PARAMETER(driver);
    PHID_DEVICE_EXTENSION hid = device->DeviceExtension;
    PKEYS_EXT ext = hid->MiniDeviceExtension;
    RtlZeroMemory(ext, sizeof(*ext));
    ext->LowerDevice = hid->NextDeviceObject;
    InitializeListHead(&ext->Reads);
    KeInitializeSpinLock(&ext->Lock);
    return IoCsqInitializeEx(&ext->ReadQueue, InsertRead, RemoveRead, PeekRead,
                             LockReads, UnlockReads, CancelRead);
}

static VOID NTAPI Unload(PDRIVER_OBJECT driver)
{
    UNREFERENCED_PARAMETER(driver);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registryPath)
{
    HID_MINIDRIVER_REGISTRATION registration = {0};
    driver->MajorFunction[IRP_MJ_INTERNAL_DEVICE_CONTROL] = HidRequest;
    driver->MajorFunction[IRP_MJ_DEVICE_CONTROL] = HidRequest;
    driver->MajorFunction[IRP_MJ_PNP] = Pnp;
    driver->MajorFunction[IRP_MJ_POWER] = Power;
    driver->DriverExtension->AddDevice = AddDevice;
    driver->DriverUnload = Unload;
    registration.Revision = HID_REVISION;
    registration.DriverObject = driver;
    registration.RegistryPath = registryPath;
    registration.DeviceExtensionSize = sizeof(KEYS_EXT);
    return HidRegisterMinidriver(&registration);
}
