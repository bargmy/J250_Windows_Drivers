/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Experimental Windows RT 8.1 DiskDrive lower filter for WinPE.
 * The only private backing requests are READ CAPACITY and READ(10).
 * DiskDrive is filtered below disk.sys. SDHost and SCSIAdapter are guarded
 * above their function drivers to deny direct user-mode opens of those stacks.
 */
#include <ntifs.h>
#include <srb.h>
#include <scsi.h>
#include <ntddscsi.h>
#include <ntddstor.h>
#include <ntdddisk.h>
#include "core/j250f_storage_view.h"

#define FILTER_TAG 0x4635324aUL
#define MAX_READ (1024UL * 1024UL)

/* Confirmed against the ARM32 WinPE kernel's IRP dispatch and completion. */
_Static_assert(FIELD_OFFSET(IRP, CurrentLocation) == 0x23, "ARM32 IRP location");
_Static_assert(FIELD_OFFSET(IRP, Tail.Overlay.CurrentStackLocation) == 0x60, "ARM32 IRP stack pointer");
_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28, "ARM32 I/O stack stride");
_Static_assert(FIELD_OFFSET(IO_STACK_LOCATION, DeviceObject) == 0x18, "ARM32 I/O stack device");
_Static_assert(FIELD_OFFSET(IO_STACK_LOCATION, CompletionRoutine) == 0x20, "ARM32 I/O completion");

NTKERNELAPI NTSTATUS NTAPI IoAttachDeviceToDeviceStackSafe(
    PDEVICE_OBJECT SourceDevice, PDEVICE_OBJECT TargetDevice,
    PDEVICE_OBJECT *AttachedToDeviceObject);

#if defined(J250F_FILTER_TRACE)
/* CPU1MON can read this reserved RAM if Windows stops during disk startup. */
typedef struct {
    ULONG Event, Irp, Location, Status, Detail;
} FILTER_TRACE_ENTRY;
static volatile FILTER_TRACE_ENTRY *trace_entries;
static ULONG trace_index;
#define TRACE_ENTRIES 1024U
#define TRACE_BYTES (6U * 4096U)

static VOID trace(ULONG event, PIRP irp, ULONG detail)
{
    if (!trace_entries)
        return;
    ULONG index = __atomic_fetch_add(&trace_index, 1, __ATOMIC_RELAXED) & (TRACE_ENTRIES - 1U);
    volatile FILTER_TRACE_ENTRY *entry = trace_entries + index;
    entry->Irp = (ULONG)(ULONG_PTR)irp;
    entry->Location = irp ? ((UCHAR)irp->CurrentLocation | ((ULONG)(UCHAR)irp->StackCount << 8)) : 0;
    entry->Status = irp ? (ULONG)irp->IoStatus.Status : 0;
    entry->Detail = detail;
    __atomic_store_n(&entry->Event, event, __ATOMIC_RELEASE);
}
#else
#define trace(Event, Irp, Detail) ((VOID)0)
#endif

typedef struct {
    PDEVICE_OBJECT Lower;
    IO_REMOVE_LOCK RemoveLock;
    KMUTEX ViewLock;
    volatile LONG PublishedSectors;
    BOOLEAN Disk;
    SCSI_ADDRESS Address;
    struct j250f_storage_view View;
} FILTER;

typedef struct {
    PIO_WORKITEM Item;
    PIRP Irp;
} READ_JOB;

static VOID put_be(PUCHAR p, ULONGLONG value, ULONG bytes)
{
    while (bytes) {
        p[--bytes] = (UCHAR)value;
        value >>= 8;
    }
}

static ULONGLONG get_be(const UCHAR *p, ULONG bytes)
{
    ULONGLONG value = 0;
    for (ULONG i = 0; i < bytes; ++i)
        value = (value << 8) | p[i];
    return value;
}

static NTSTATUS complete(PIRP irp, NTSTATUS status, ULONG bytes)
{
    trace(6, irp, (ULONG)status);
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI signal_completion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(device);
    UNREFERENCED_PARAMETER(irp);
    trace(4, irp, 0);
    KeSetEvent(context, IO_NO_INCREMENT, FALSE);
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS wait_for_lower(FILTER *filter, PIRP irp, PKEVENT event)
{
    IoSetCompletionRoutine(irp, signal_completion, event, TRUE, TRUE, TRUE);
    IoCallDriver(filter->Lower, irp);
    KeWaitForSingleObject(event, Executive, KernelMode, FALSE, NULL);
    return irp->IoStatus.Status;
}

static NTSTATUS NTAPI release_completion(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    FILTER *filter = context;
    UNREFERENCED_PARAMETER(device);
    trace(3, irp, filter->Disk);
    if (irp->PendingReturned)
        IoMarkIrpPending(irp);
    IoReleaseRemoveLock(&filter->RemoveLock, irp);
    return STATUS_CONTINUE_COMPLETION;
}

static NTSTATUS forward_locked(FILTER *filter, PIRP irp)
{
    trace(2, irp, filter->Disk);
    IoCopyCurrentIrpStackLocationToNext(irp);
    IoSetCompletionRoutine(irp, release_completion, filter, TRUE, TRUE, TRUE);
    return IoCallDriver(filter->Lower, irp);
}

static NTSTATUS private_scsi(FILTER *filter, UCHAR opcode, ULONG lba, USHORT sectors,
                             PVOID buffer, ULONG bytes, UCHAR flags)
{
    SCSI_REQUEST_BLOCK srb;
    KEVENT event;
    UCHAR sense[18];
    PIRP irp = IoAllocateIrp(filter->Lower->StackSize, FALSE);
    if (!irp)
        return STATUS_INSUFFICIENT_RESOURCES;
    PMDL mdl = bytes ? IoAllocateMdl(buffer, bytes, FALSE, FALSE, irp) : NULL;
    if (bytes && !mdl) {
        IoFreeIrp(irp);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    if (mdl)
        MmBuildMdlForNonPagedPool(mdl);
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    RtlZeroMemory(&srb, sizeof(srb));
    RtlZeroMemory(sense, sizeof(sense));
    srb.Length = sizeof(srb);
    srb.Function = SRB_FUNCTION_EXECUTE_SCSI;
    srb.PathId = filter->Address.PathId;
    srb.TargetId = filter->Address.TargetId;
    srb.Lun = filter->Address.Lun;
    srb.CdbLength = 10;
    srb.SrbFlags = (opcode == SCSIOP_WRITE ? SRB_FLAGS_DATA_OUT :
                    bytes ? SRB_FLAGS_DATA_IN : SRB_FLAGS_NO_DATA_TRANSFER) |
                   SRB_FLAGS_DISABLE_SYNCH_TRANSFER |
                   SRB_FLAGS_NO_QUEUE_FREEZE;
    srb.TimeOutValue = 15;
    srb.DataBuffer = buffer;
    srb.DataTransferLength = bytes;
    srb.SenseInfoBuffer = sense;
    srb.SenseInfoBufferLength = sizeof(sense);
    srb.OriginalRequest = irp;
    srb.Cdb[0] = opcode;
    if (opcode == SCSIOP_READ || opcode == SCSIOP_WRITE) {
        srb.Cdb[1] = flags;
        put_be(srb.Cdb + 2, lba, 4);
        put_be(srb.Cdb + 7, sectors, 2);
    }
    PIO_STACK_LOCATION next = IoGetNextIrpStackLocation(irp);
    next->MajorFunction = IRP_MJ_SCSI;
    next->Parameters.Scsi.Srb = &srb;
    irp->RequestorMode = KernelMode;
    irp->IoStatus.Status = STATUS_NOT_SUPPORTED;

    trace(7, irp, opcode);
    NTSTATUS status = wait_for_lower(filter, irp, &event);
    trace(8, irp, (ULONG)status);
    if (NT_SUCCESS(status) &&
        (SRB_STATUS(srb.SrbStatus) != SRB_STATUS_SUCCESS || srb.DataTransferLength != bytes))
        status = STATUS_IO_DEVICE_ERROR;
    if (mdl)
        IoFreeMdl(mdl);
    IoFreeIrp(irp);
    return status;
}

static int read_backing(void *context, uint64_t lba, uint32_t sectors, void *output)
{
    FILTER *filter = context;
    ULONG bytes = sectors * J250F_VIEW_SECTOR_SIZE;
    PVOID buffer = ExAllocatePoolWithTag(NonPagedPoolNx, bytes, FILTER_TAG);
    if (!buffer)
        return 0;
    NTSTATUS status = private_scsi(filter, SCSIOP_READ, (ULONG)lba, (USHORT)sectors, buffer, bytes, 0);
    if (NT_SUCCESS(status))
        RtlCopyMemory(output, buffer, bytes);
    ExFreePoolWithTag(buffer, FILTER_TAG);
    return NT_SUCCESS(status);
}

static NTSTATUS init_view(FILTER *filter)
{
    ULONG primary_sectors = 1U + J250F_VIEW_ENTRY_SECTORS;
    ULONG copy_bytes = primary_sectors * J250F_VIEW_SECTOR_SIZE;
    PUCHAR buffer = ExAllocatePoolWithTag(NonPagedPoolNx, 2U * copy_bytes, FILTER_TAG);
    if (!buffer)
        return STATUS_INSUFFICIENT_RESOURCES;
    KEVENT event;
    IO_STATUS_BLOCK iosb;
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    RtlZeroMemory(&filter->Address, sizeof(filter->Address));
    PIRP address_irp = IoBuildDeviceIoControlRequest(
        IOCTL_SCSI_GET_ADDRESS, filter->Lower, NULL, 0,
        &filter->Address, sizeof(filter->Address), FALSE, &event, &iosb);
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    if (address_irp) {
        status = IoCallDriver(filter->Lower, address_irp);
        if (status == STATUS_PENDING) {
            KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
            status = iosb.Status;
        }
        /* Sdstor's single-LUN PDO can also omit IOCTL_SCSI_GET_ADDRESS. */
        if (status == STATUS_INVALID_DEVICE_REQUEST || status == STATUS_NOT_SUPPORTED) {
            RtlZeroMemory(&filter->Address, sizeof(filter->Address));
            status = STATUS_SUCCESS;
        }
    }
    if (NT_SUCCESS(status))
        status = private_scsi(filter, SCSIOP_READ_CAPACITY, 0, 0, buffer, 8, 0);
    ULONGLONG physical_sectors = 0;
    if (NT_SUCCESS(status)) {
        physical_sectors = get_be(buffer, 4) + 1U;
        if (get_be(buffer + 4, 4) != J250F_VIEW_SECTOR_SIZE ||
            physical_sectors != J250F_VIEW_PHYSICAL_SECTORS)
            status = STATUS_NOT_SUPPORTED;
    }
    if (NT_SUCCESS(status))
        status = private_scsi(filter, SCSIOP_READ, 1, (USHORT)primary_sectors, buffer, copy_bytes, 0);
    if (NT_SUCCESS(status))
        status = private_scsi(filter, SCSIOP_READ, (ULONG)physical_sectors - primary_sectors,
                              (USHORT)primary_sectors, buffer + copy_bytes, copy_bytes, 0);
    if (NT_SUCCESS(status) &&
        j250f_view_init(&filter->View, physical_sectors, buffer, buffer + J250F_VIEW_SECTOR_SIZE,
                       buffer + 2U * copy_bytes - J250F_VIEW_SECTOR_SIZE, buffer + copy_bytes)
            != J250F_VIEW_OK)
        status = STATUS_DISK_CORRUPT_ERROR;
    /* Match the firmware's disk layout before publishing capacity. */
    if (NT_SUCCESS(status) &&
        j250f_view_select_os(&filter->View, buffer + J250F_VIEW_SECTOR_SIZE,
                             read_backing, filter) != J250F_VIEW_OK)
        status = STATUS_DISK_CORRUPT_ERROR;
    ExFreePoolWithTag(buffer, FILTER_TAG);
    return status;
}

static PVOID data_buffer(PIRP irp, PSCSI_REQUEST_BLOCK srb, ULONG bytes)
{
    if (!irp->MdlAddress)
        return srb->DataBuffer;
    ULONG_PTR mdl_start = (ULONG_PTR)MmGetMdlVirtualAddress(irp->MdlAddress);
    ULONG_PTR offset = (ULONG_PTR)srb->DataBuffer - mdl_start;
    ULONG mdl_bytes = MmGetMdlByteCount(irp->MdlAddress);
    if (offset > mdl_bytes || bytes > mdl_bytes - offset)
        return NULL;
    PUCHAR mapped = MmGetSystemAddressForMdlSafe(irp->MdlAddress, NormalPagePriority);
    return mapped ? mapped + offset : NULL;
}

static NTSTATUS finish_srb(FILTER *filter, PIRP irp, PSCSI_REQUEST_BLOCK srb,
                           NTSTATUS status, ULONG bytes)
{
    if (srb) {
        srb->SrbStatus = NT_SUCCESS(status) ? SRB_STATUS_SUCCESS : SRB_STATUS_INVALID_REQUEST;
        srb->ScsiStatus = NT_SUCCESS(status) ? SCSISTAT_GOOD : SCSISTAT_CHECK_CONDITION;
        srb->DataTransferLength = bytes;
        if (!NT_SUCCESS(status) && srb->SenseInfoBuffer && srb->SenseInfoBufferLength >= 18) {
            PUCHAR sense = srb->SenseInfoBuffer;
            RtlZeroMemory(sense, 18);
            sense[0] = 0x70;
            sense[2] = status == STATUS_MEDIA_WRITE_PROTECTED ? 7 : 5;
            sense[7] = 10;
            sense[12] = status == STATUS_MEDIA_WRITE_PROTECTED ? 0x27 : 0x24;
            srb->SrbStatus |= SRB_STATUS_AUTOSENSE_VALID;
        }
    }
    IoReleaseRemoveLock(&filter->RemoveLock, irp);
    return complete(irp, status, bytes);
}

static VOID NTAPI read_worker(PDEVICE_OBJECT device, PVOID context)
{
    READ_JOB *job = context;
    PIRP irp = job->Irp;
    FILTER *filter = device->DeviceExtension;
    PSCSI_REQUEST_BLOCK srb = IoGetCurrentIrpStackLocation(irp)->Parameters.Scsi.Srb;
    const UCHAR *cdb = srb->Cdb;
    BOOLEAN short_cdb = srb->CdbLength == 10;
    BOOLEAN writing = cdb[0] == SCSIOP_WRITE || cdb[0] == SCSIOP_WRITE16;
    ULONGLONG lba = get_be(cdb + 2, short_cdb ? 4 : 8);
    ULONGLONG count = get_be(cdb + (short_cdb ? 7 : 10), short_cdb ? 2 : 4);
    ULONG bytes = srb->DataTransferLength;
    NTSTATUS status = STATUS_INVALID_PARAMETER;
    KeWaitForSingleObject(&filter->ViewLock, Executive, KernelMode, FALSE, NULL);
    if (irp->Cancel) {
        status = STATUS_CANCELLED;
    } else if (__atomic_load_n(&filter->PublishedSectors, __ATOMIC_ACQUIRE) == 0) {
        status = STATUS_DEVICE_NOT_READY;
    } else if (cdb[0] == SCSIOP_SYNCHRONIZE_CACHE) {
        status = private_scsi(filter, SCSIOP_SYNCHRONIZE_CACHE, 0, 0, NULL, 0, 0);
    } else if (writing && count <= MAX_READ / J250F_VIEW_SECTOR_SIZE &&
               bytes == count * J250F_VIEW_SECTOR_SIZE) {
        uint32_t physical;
        if (!j250f_view_translate_write(&filter->View, lba, count, &physical)) {
            status = STATUS_MEDIA_WRITE_PROTECTED;
        } else {
            PVOID data = data_buffer(irp, srb, bytes);
            if (data) {
                PVOID buffer = ExAllocatePoolWithTag(NonPagedPoolNx, bytes, FILTER_TAG);
                status = STATUS_INSUFFICIENT_RESOURCES;
                if (buffer) {
                    RtlCopyMemory(buffer, data, bytes);
                    status = private_scsi(filter, SCSIOP_WRITE, physical, (USHORT)count,
                                          buffer, bytes, cdb[1] & 8U);
                    ExFreePoolWithTag(buffer, FILTER_TAG);
                }
            }
        }
    } else if (!writing && lba <= filter->View.sectors && count <= MAX_READ / J250F_VIEW_SECTOR_SIZE &&
               bytes == count * J250F_VIEW_SECTOR_SIZE) {
        PVOID data = data_buffer(irp, srb, bytes);
        enum j250f_view_status result =
            j250f_view_read(&filter->View, read_backing, filter,
                            lba * J250F_VIEW_SECTOR_SIZE, bytes, data);
        if (result == J250F_VIEW_OK)
            status = STATUS_SUCCESS;
        else if (result == J250F_VIEW_IO_ERROR)
            status = STATUS_IO_DEVICE_ERROR;
    }
    KeReleaseMutex(&filter->ViewLock, FALSE);
    IoFreeWorkItem(job->Item);
    ExFreePoolWithTag(job, FILTER_TAG);
    finish_srb(filter, irp, srb, status, NT_SUCCESS(status) ? bytes : 0);
}

static NTSTATUS queue_read(PDEVICE_OBJECT device, PIRP irp, PSCSI_REQUEST_BLOCK srb)
{
    FILTER *filter = device->DeviceExtension;
    READ_JOB *job = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*job), FILTER_TAG);
    if (!job)
        return finish_srb(filter, irp, srb, STATUS_INSUFFICIENT_RESOURCES, 0);
    job->Item = IoAllocateWorkItem(device);
    if (!job->Item) {
        ExFreePoolWithTag(job, FILTER_TAG);
        return finish_srb(filter, irp, srb, STATUS_INSUFFICIENT_RESOURCES, 0);
    }
    job->Irp = irp;
    IoMarkIrpPending(irp);
    IoQueueWorkItem(job->Item, read_worker, DelayedWorkQueue, job);
    return STATUS_PENDING;
}

static NTSTATUS scsi(PDEVICE_OBJECT device, PIRP irp, PIO_STACK_LOCATION stack)
{
    FILTER *filter = device->DeviceExtension;
    PSCSI_REQUEST_BLOCK srb = stack->Parameters.Scsi.Srb;
    if (!srb || srb->Length < sizeof(*srb))
        return finish_srb(filter, irp, NULL, STATUS_INVALID_PARAMETER, 0);
    trace(9, irp, srb->Function | ((ULONG)srb->Cdb[0] << 8) | ((ULONG)srb->CdbLength << 16));
    if (srb->Function == SRB_FUNCTION_CLAIM_DEVICE || srb->Function == SRB_FUNCTION_RELEASE_DEVICE ||
        srb->Function == SRB_FUNCTION_RELEASE_QUEUE)
        return forward_locked(filter, irp);
    if (srb->Function != SRB_FUNCTION_EXECUTE_SCSI ||
        srb->CdbLength == 0 || srb->CdbLength > sizeof(srb->Cdb))
        return finish_srb(filter, irp, srb, STATUS_INVALID_DEVICE_REQUEST, 0);
    UCHAR opcode = srb->Cdb[0];
    if (irp->RequestorMode == KernelMode &&
        ((opcode == SCSIOP_WRITE && srb->CdbLength == 10) ||
         (opcode == SCSIOP_WRITE16 && srb->CdbLength == 16)) &&
        (srb->SrbFlags & (SRB_FLAGS_DATA_IN | SRB_FLAGS_DATA_OUT)) == SRB_FLAGS_DATA_OUT)
        return queue_read(device, irp, srb);
    if (srb->SrbFlags & SRB_FLAGS_DATA_OUT)
        return finish_srb(filter, irp, srb, STATUS_MEDIA_WRITE_PROTECTED, 0);
    ULONG sectors = (ULONG)__atomic_load_n(&filter->PublishedSectors, __ATOMIC_ACQUIRE);
    if (!sectors)
        return finish_srb(filter, irp, srb, STATUS_DEVICE_NOT_READY, 0);

    if (opcode == SCSIOP_SYNCHRONIZE_CACHE && srb->CdbLength == 10 &&
        srb->DataTransferLength == 0 && irp->RequestorMode == KernelMode)
        return queue_read(device, irp, srb);
    if (opcode == SCSIOP_TEST_UNIT_READY && srb->CdbLength == 6 &&
        srb->DataTransferLength == 0)
        return forward_locked(filter, irp);
    if ((opcode == SCSIOP_READ && srb->CdbLength == 10) ||
        (opcode == SCSIOP_READ16 && srb->CdbLength == 16)) {
        if ((srb->SrbFlags & SRB_FLAGS_DATA_IN) == 0)
            return finish_srb(filter, irp, srb, STATUS_INVALID_DEVICE_REQUEST, 0);
        return queue_read(device, irp, srb);
    }
    if (opcode == SCSIOP_INQUIRY && srb->CdbLength == 6)
        return forward_locked(filter, irp);

    UCHAR response[32] = {0};
    ULONG bytes = 0;
    if (opcode == SCSIOP_READ_CAPACITY && srb->CdbLength == 10) {
        put_be(response, sectors - 1U, 4);
        put_be(response + 4, J250F_VIEW_SECTOR_SIZE, 4);
        bytes = 8;
    } else if (opcode == SCSIOP_READ_CAPACITY16 && srb->CdbLength == 16 && srb->Cdb[1] == 0x10) {
        put_be(response, sectors - 1U, 8);
        put_be(response + 8, J250F_VIEW_SECTOR_SIZE, 4);
        bytes = sizeof(response);
    } else if (opcode == SCSIOP_MODE_SENSE && srb->CdbLength == 6) {
        response[0] = 3;
        bytes = 4;
    } else if (opcode == SCSIOP_MODE_SENSE10 && srb->CdbLength == 10) {
        response[1] = 6;
        bytes = 8;
    } else {
        /* Includes erase, FORMAT UNIT, UNMAP, security commands and vendor CDBs. */
        return finish_srb(filter, irp, srb, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
    if (bytes > srb->DataTransferLength)
        bytes = srb->DataTransferLength;
    PVOID buffer = data_buffer(irp, srb, bytes);
    if (bytes && !buffer)
        return finish_srb(filter, irp, srb, STATUS_INVALID_PARAMETER, 0);
    if (bytes)
        RtlCopyMemory(buffer, response, bytes);
    return finish_srb(filter, irp, srb, STATUS_SUCCESS, bytes);
}

static NTSTATUS pnp(PDEVICE_OBJECT device, PIRP irp, PIO_STACK_LOCATION stack)
{
    FILTER *filter = device->DeviceExtension;
    if (stack->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        __atomic_store_n(&filter->PublishedSectors, 0, __ATOMIC_RELEASE);
        IoReleaseRemoveLockAndWait(&filter->RemoveLock, irp);
        IoSkipCurrentIrpStackLocation(irp);
        NTSTATUS status = IoCallDriver(filter->Lower, irp);
        IoDetachDevice(filter->Lower);
        IoDeleteDevice(device);
        return status;
    }
    if (stack->MinorFunction == IRP_MN_START_DEVICE && filter->Disk) {
        __atomic_store_n(&filter->PublishedSectors, 0, __ATOMIC_RELEASE);
        NTSTATUS status = STATUS_INVALID_DEVICE_REQUEST;
        if (IoForwardIrpSynchronously(filter->Lower, irp))
            status = irp->IoStatus.Status;
        trace(5, irp, (ULONG)status);
        if (NT_SUCCESS(status)) {
            KeWaitForSingleObject(&filter->ViewLock, Executive, KernelMode, FALSE, NULL);
            status = init_view(filter);
            if (NT_SUCCESS(status))
                __atomic_store_n(&filter->PublishedSectors, (LONG)filter->View.sectors,
                                 __ATOMIC_RELEASE);
            KeReleaseMutex(&filter->ViewLock, FALSE);
        }
        IoReleaseRemoveLock(&filter->RemoveLock, irp);
        return complete(irp, status, 0);
    }
    if (stack->MinorFunction == IRP_MN_DEVICE_USAGE_NOTIFICATION) {
        IoReleaseRemoveLock(&filter->RemoveLock, irp);
        return complete(irp, STATUS_NOT_SUPPORTED, 0);
    }
    if (stack->MinorFunction == IRP_MN_STOP_DEVICE ||
        stack->MinorFunction == IRP_MN_SURPRISE_REMOVAL)
        __atomic_store_n(&filter->PublishedSectors, 0, __ATOMIC_RELEASE);
    return forward_locked(filter, irp);
}


/* ResetApp needs exclusive access to Data. The RAM disk must not start
 * MainOS workers that open DPP.img and MMOS.img on that volume. */
#ifndef J250F_UPDATE_OS
#include "J250fImages.h"
#endif

static NTSTATUS NTAPI dispatch(PDEVICE_OBJECT device, PIRP irp)
{
#ifndef J250F_UPDATE_OS
    if (device == Images[0].Device || device == Images[1].Device)
        return image_dispatch(*(WP_IMAGE **)device->DeviceExtension, irp);
#endif
    FILTER *filter = device->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    trace(1, irp, stack->MajorFunction | ((ULONG)stack->MinorFunction << 8) |
          ((ULONG)filter->Disk << 16));
    NTSTATUS status = IoAcquireRemoveLock(&filter->RemoveLock, irp);
    if (!NT_SUCCESS(status))
        return complete(irp, status, 0);
    if (!filter->Disk && stack->MajorFunction != IRP_MJ_PNP &&
        stack->MajorFunction != IRP_MJ_POWER) {
        if (irp->RequestorMode == KernelMode)
            return forward_locked(filter, irp);
        IoReleaseRemoveLock(&filter->RemoveLock, irp);
        return complete(irp, STATUS_ACCESS_DENIED, 0);
    }
    switch (stack->MajorFunction) {
    case IRP_MJ_PNP:
        return pnp(device, irp, stack);
    case IRP_MJ_POWER:
        PoStartNextPowerIrp(irp);
        return forward_locked(filter, irp);
    case IRP_MJ_SCSI:
        return scsi(device, irp, stack);
    case IRP_MJ_DEVICE_CONTROL:
        trace(10, irp, stack->Parameters.DeviceIoControl.IoControlCode);
        if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_DISK_IS_WRITABLE &&
            __atomic_load_n(&filter->PublishedSectors, __ATOMIC_ACQUIRE)) {
            status = STATUS_SUCCESS;
            break;
        }
        if (irp->RequestorMode == KernelMode &&
            stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_SCSI_GET_ADDRESS)
            return forward_locked(filter, irp);
        if (stack->Parameters.DeviceIoControl.IoControlCode == IOCTL_STORAGE_QUERY_PROPERTY &&
            stack->Parameters.DeviceIoControl.InputBufferLength >= FIELD_OFFSET(STORAGE_PROPERTY_QUERY, AdditionalParameters) &&
            irp->AssociatedIrp.SystemBuffer) {
            const STORAGE_PROPERTY_QUERY *query = irp->AssociatedIrp.SystemBuffer;
            if ((query->QueryType == PropertyStandardQuery || query->QueryType == PropertyExistsQuery) &&
                (query->PropertyId == StorageDeviceProperty ||
                 query->PropertyId == StorageAdapterProperty ||
                 query->PropertyId == StorageDeviceIdProperty ||
                 query->PropertyId == StorageAccessAlignmentProperty))
                return forward_locked(filter, irp);
        }
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    case IRP_MJ_CREATE:
    case IRP_MJ_CLOSE:
    case IRP_MJ_CLEANUP:
        return forward_locked(filter, irp);
    case IRP_MJ_WRITE:
        status = STATUS_MEDIA_WRITE_PROTECTED;
        break;
    case IRP_MJ_FLUSH_BUFFERS:
    case IRP_MJ_SHUTDOWN:
        return forward_locked(filter, irp);
    default:
        status = STATUS_INVALID_DEVICE_REQUEST;
        break;
    }
    IoReleaseRemoveLock(&filter->RemoveLock, irp);
    return complete(irp, status, 0);
}

static NTSTATUS NTAPI add_device(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    WCHAR class_id[39];
    ULONG required;
    UNICODE_STRING actual, disk, host, adapter;
    NTSTATUS status = IoGetDeviceProperty(pdo, DevicePropertyClassGuid, sizeof(class_id),
                                          class_id, &required);
    if (!NT_SUCCESS(status))
        return status;
    if (required != sizeof(class_id) || class_id[38] != 0)
        return STATUS_INVALID_DEVICE_REQUEST;
    RtlInitUnicodeString(&actual, class_id);
    RtlInitUnicodeString(&disk, L"{4d36e967-e325-11ce-bfc1-08002be10318}");
    RtlInitUnicodeString(&host, L"{a0a588a4-c46f-4b37-b7ea-c82fe89870c6}");
    RtlInitUnicodeString(&adapter, L"{4d36e97b-e325-11ce-bfc1-08002be10318}");
    BOOLEAN disk_stack = RtlEqualUnicodeString(&actual, &disk, TRUE);
    if (!disk_stack && !RtlEqualUnicodeString(&actual, &host, TRUE) &&
        !RtlEqualUnicodeString(&actual, &adapter, TRUE))
        return STATUS_INVALID_DEVICE_REQUEST;

    PDEVICE_OBJECT device;
    status = IoCreateDevice(driver, sizeof(FILTER), NULL, FILE_DEVICE_UNKNOWN,
                            FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (!NT_SUCCESS(status))
        return status;
    FILTER *filter = device->DeviceExtension;
    RtlZeroMemory(filter, sizeof(*filter));
    filter->Disk = disk_stack;
    IoInitializeRemoveLock(&filter->RemoveLock, FILTER_TAG, 0, 0);
    KeInitializeMutex(&filter->ViewLock, 0);
    status = IoAttachDeviceToDeviceStackSafe(device, pdo, &filter->Lower);
    if (!NT_SUCCESS(status)) {
        IoDeleteDevice(device);
        return status;
    }
    device->DeviceType = filter->Lower->DeviceType;
    device->Flags |= filter->Lower->Flags & (DO_BUFFERED_IO | DO_DIRECT_IO | DO_POWER_PAGABLE);
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

static VOID NTAPI unload(PDRIVER_OBJECT driver)
{
    UNREFERENCED_PARAMETER(driver);
#if defined(J250F_FILTER_TRACE)
    if (trace_entries)
        MmUnmapIoSpace((PVOID)trace_entries, TRACE_BYTES);
#endif
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry_path)
{
    UNREFERENCED_PARAMETER(registry_path);
#if defined(J250F_FILTER_TRACE)
    PHYSICAL_ADDRESS address;
    address.QuadPart = 0xD8030000;
    trace_entries = MmMapIoSpace(address, TRACE_BYTES, MmNonCached);
    if (trace_entries)
        RtlZeroMemory((PVOID)trace_entries, sizeof(*trace_entries) * TRACE_ENTRIES);
#endif
    for (ULONG i = 0; i <= IRP_MJ_MAXIMUM_FUNCTION; ++i)
        driver->MajorFunction[i] = dispatch;
    driver->DriverExtension->AddDevice = add_device;
#ifdef J250F_UPDATE_OS
    driver->DriverUnload = unload;
#else
    (void)unload; /* Image threads live until shutdown. */
    IoRegisterDriverReinitialization(driver, start_images, NULL);
#endif
    return STATUS_SUCCESS;
}
