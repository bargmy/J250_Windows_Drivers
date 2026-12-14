/* SPDX-License-Identifier: GPL-2.0-only
 * Independent volume devices. Never translate file extents into raw writes.
 * Each device has a permanent worker, separate from the disk filter path.
 */
#define DATA_ROOT L"\\??\\Volume{26bceca7-9e09-47f2-aefe-a6af29dc81d2}\\"
#define SEED_ROOT L"\\SystemRoot\\System32\\drivers\\"
typedef struct {
    PCWSTR Name, Link, Path, Seed, Temporary;
    ULONG Length;
    HANDLE File;
    PDEVICE_OBJECT Device;
    LIST_ENTRY Pending;
    KSPIN_LOCK Lock;
    KEVENT Ready, Started;
    PDRIVER_OBJECT Driver;
    volatile ULONG *Status;
} WP_IMAGE;

#define WP_ENTRY(n,g,len) { L"\\Device\\J250f" n, L"\\GLOBAL??\\Volume{" g L"}", \
    DATA_ROOT n L".img", SEED_ROOT n L".img", DATA_ROOT n L".j250new", .Length = len }
static WP_IMAGE Images[] = {
    WP_ENTRY(L"DPP", L"4e309981-74cf-4070-8e6f-189dac8fbc11", 8388608),
    WP_ENTRY(L"MMOS", L"27a47557-8243-4c8e-9d30-846844c29c52", 75530240)
};

static VOID image_status(WP_IMAGE *im, ULONG status)
{
    if (im->Status) *im->Status = status;
}

static NTSTATUS image_open(PCWSTR path, HANDLE *h, ULONG mode, ULONG access,
                           PSECURITY_DESCRIPTOR security)
{
    UNICODE_STRING name;
    OBJECT_ATTRIBUTES oa;
    IO_STATUS_BLOCK ios;
    RtlInitUnicodeString(&name, path);
    InitializeObjectAttributes(&oa, &name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE,
                               NULL, security);
    return ZwCreateFile(h, access | SYNCHRONIZE | FILE_READ_ATTRIBUTES, &oa, &ios,
        NULL, FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM, 0, mode,
        FILE_NON_DIRECTORY_FILE | FILE_OPEN_REPARSE_POINT |
        FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH, NULL, 0);
}

static NTSTATUS image_validate(HANDLE h, ULONG length)
{
    IO_STATUS_BLOCK ios;
    FILE_STANDARD_INFORMATION info;
    FILE_ATTRIBUTE_TAG_INFORMATION tag;
    NTSTATUS st = ZwQueryInformationFile(h, &ios, &info, sizeof(info), FileStandardInformation);
    if (!NT_SUCCESS(st)) return st;
    if (info.NumberOfLinks != 1 || info.EndOfFile.QuadPart != length || info.DeletePending)
        return STATUS_FILE_CORRUPT_ERROR;
    st = ZwQueryInformationFile(h, &ios, &tag, sizeof(tag), FileAttributeTagInformation);
    if (!NT_SUCCESS(st)) return st;
    return (tag.FileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_ENCRYPTED |
             FILE_ATTRIBUTE_SPARSE_FILE | FILE_ATTRIBUTE_COMPRESSED)) ?
             STATUS_INVALID_PARAMETER : STATUS_SUCCESS;
}

/* Publish only a complete copy. FILE_CREATE and no-replace rename prevent
 * overwriting unrelated files, even after an interrupted first boot. */
static NTSTATUS seed_image(WP_IMAGE *im, PSECURITY_DESCRIPTOR sd)
{
    IO_STATUS_BLOCK ios;
    HANDLE src = NULL, dst = NULL;
    NTSTATUS st = image_open(im->Seed, &src, FILE_OPEN, FILE_READ_DATA, NULL);
    if (!NT_SUCCESS(st)) return st;
    st = image_validate(src, im->Length);
    if (!NT_SUCCESS(st)) goto end;
    st = image_open(im->Temporary, &dst, FILE_CREATE,
                    FILE_READ_DATA | FILE_WRITE_DATA | DELETE, sd);
    if (!NT_SUCCESS(st)) goto end;
    ULONG chunk = 256 * 1024;
    PUCHAR buf = ExAllocatePoolWithTag(PagedPool, chunk, FILTER_TAG);
    if (!buf) { st = STATUS_INSUFFICIENT_RESOURCES; goto end; }
    for (ULONG off = 0; off < im->Length; ) {
        ULONG bytes = min(chunk, im->Length - off);
        LARGE_INTEGER pos;
        pos.QuadPart = off;
        st = ZwReadFile(src, NULL, NULL, NULL, &ios, buf, bytes, &pos, NULL);
        if (!NT_SUCCESS(st) || ios.Information != bytes) { st = STATUS_IO_DEVICE_ERROR; break; }
        st = ZwWriteFile(dst, NULL, NULL, NULL, &ios, buf, bytes, &pos, NULL);
        if (!NT_SUCCESS(st) || ios.Information != bytes) { st = STATUS_IO_DEVICE_ERROR; break; }
        off += bytes;
        image_status(im, 0x10000000 | off);
    }
    ExFreePoolWithTag(buf, FILTER_TAG);
    if (NT_SUCCESS(st)) st = ZwFlushBuffersFile(dst, &ios);
    if (NT_SUCCESS(st)) st = image_validate(dst, im->Length);
    if (NT_SUCCESS(st)) {
        ULONG storage[64] = {0};
        PFILE_RENAME_INFORMATION ri = (PFILE_RENAME_INFORMATION)storage;
        UNICODE_STRING to;
        RtlInitUnicodeString(&to, im->Path);
        ri->FileNameLength = to.Length;
        RtlCopyMemory(ri->FileName, to.Buffer, to.Length);
        st = ZwSetInformationFile(dst, &ios, ri,
                FIELD_OFFSET(FILE_RENAME_INFORMATION, FileName) + to.Length, FileRenameInformation);
    }
end:
    if (dst) {
        if (!NT_SUCCESS(st)) {
            FILE_DISPOSITION_INFORMATION dispose = {TRUE};
            ZwSetInformationFile(dst, &ios, &dispose, sizeof(dispose), FileDispositionInformation);
        }
        ZwClose(dst);
    }
    ZwClose(src);
    return st;
}

static NTSTATUS reserve_image(WP_IMAGE *im)
{
    ULONG localSystem[] = {0x101, 0x05000000, 18};
    ULONG storage[16];
    PACL acl = (PACL)storage;
    SECURITY_DESCRIPTOR sd;
    NTSTATUS st = RtlCreateSecurityDescriptor(&sd, SECURITY_DESCRIPTOR_REVISION);
    if (!NT_SUCCESS(st)) return st;
    st = RtlCreateAcl(acl, sizeof(storage), ACL_REVISION);
    if (!NT_SUCCESS(st)) return st;
    st = RtlAddAccessAllowedAce(acl, ACL_REVISION, FILE_ALL_ACCESS, localSystem);
    if (!NT_SUCCESS(st)) return st;
    st = RtlSetDaclSecurityDescriptor(&sd, TRUE, acl, FALSE);
    if (!NT_SUCCESS(st)) return st;
    sd.Control |= SE_DACL_PROTECTED;
    ULONG access = FILE_READ_DATA | FILE_WRITE_DATA | READ_CONTROL;
    st = image_open(im->Path, &im->File, FILE_OPEN, access, NULL);
    if (st == STATUS_OBJECT_NAME_NOT_FOUND) {
        st = seed_image(im, &sd);
        if (!NT_SUCCESS(st)) return st;
        st = image_open(im->Path, &im->File, FILE_OPEN, access, NULL);
    }
    if (!NT_SUCCESS(st)) return st;
    st = image_validate(im->File, im->Length);
    if (!NT_SUCCESS(st)) return st;
    ULONG raw[128], actual;
    st = ZwQuerySecurityObject(im->File, DACL_SECURITY_INFORMATION, raw, sizeof(raw), &actual);
    if (!NT_SUCCESS(st)) return st;
    PACL stored = NULL;
    BOOLEAN present, def;
    st = RtlGetDaclSecurityDescriptor(raw, &present, &stored, &def);
    if (!NT_SUCCESS(st) || !present || !stored || stored->AceCount != 1 ||
        stored->AclSize < sizeof(ACL)+20 ||
        RtlCompareMemory(stored+1, acl+1, 20) != 20) return STATUS_ACCESS_DENIED;
    return STATUS_SUCCESS;
}

static NTSTATUS image_control(WP_IMAGE *im, PIRP irp, PIO_STACK_LOCATION s)
{
    ULONG n = s->Parameters.DeviceIoControl.OutputBufferLength;
    PVOID buf = irp->AssociatedIrp.SystemBuffer;
    switch (s->Parameters.DeviceIoControl.IoControlCode) {
    case IOCTL_DISK_GET_LENGTH_INFO:
        if (n < sizeof(GET_LENGTH_INFORMATION)) break;
        ((PGET_LENGTH_INFORMATION)buf)->Length.QuadPart = im->Length;
        return complete(irp, STATUS_SUCCESS, sizeof(GET_LENGTH_INFORMATION));
    case IOCTL_DISK_GET_DRIVE_GEOMETRY: {
        if (n < sizeof(DISK_GEOMETRY)) break;
        PDISK_GEOMETRY geo = buf;
        geo->MediaType = FixedMedia;
        geo->BytesPerSector = 512;
        geo->TracksPerCylinder = 1;
        geo->SectorsPerTrack = 64;
        geo->Cylinders.QuadPart = im->Length / 32768;
        return complete(irp, STATUS_SUCCESS, sizeof(*geo));
    }
    case IOCTL_DISK_CHECK_VERIFY:
    case IOCTL_STORAGE_CHECK_VERIFY:
    case IOCTL_STORAGE_CHECK_VERIFY2:
        if (n >= sizeof(ULONG)) {
            *(PULONG)buf = 1;
            return complete(irp, STATUS_SUCCESS, sizeof(ULONG));
        }
        return complete(irp, STATUS_SUCCESS, 0);
    case IOCTL_DISK_IS_WRITABLE:
        return complete(irp, STATUS_SUCCESS, 0);
    default: return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
    return complete(irp, STATUS_BUFFER_TOO_SMALL, 0);
}

static NTSTATUS image_dispatch(WP_IMAGE *im, PIRP irp)
{
    PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
    switch (s->MajorFunction) {
    case IRP_MJ_CREATE:
    case IRP_MJ_CLOSE:
    case IRP_MJ_CLEANUP:
        return complete(irp, STATUS_SUCCESS, 0);
    case IRP_MJ_DEVICE_CONTROL: return image_control(im, irp, s);
    case IRP_MJ_READ:
    case IRP_MJ_WRITE: {
        ULONG n = s->Parameters.Read.Length;
        LARGE_INTEGER pos = s->Parameters.Read.ByteOffset;
        if (pos.QuadPart < 0 || pos.QuadPart > im->Length ||
            n > im->Length-pos.LowPart || ((n|pos.LowPart)&511))
            return complete(irp, STATUS_INVALID_PARAMETER, 0);
        if (!n) return complete(irp, STATUS_SUCCESS, 0);
        if (!irp->MdlAddress || MmGetMdlByteCount(irp->MdlAddress) < n)
            return complete(irp, STATUS_INVALID_PARAMETER, 0);
        break;
    }
    case IRP_MJ_FLUSH_BUFFERS:
    case IRP_MJ_SHUTDOWN: break;
    default: return complete(irp, STATUS_INVALID_DEVICE_REQUEST, 0);
    }
    IoMarkIrpPending(irp);
    ExInterlockedInsertTailList(&im->Pending, &irp->Tail.Overlay.ListEntry, &im->Lock);
    KeSetEvent(&im->Ready, IO_NO_INCREMENT, FALSE);
    return STATUS_PENDING;
}

static VOID NTAPI image_worker(PVOID context)
{
    WP_IMAGE *im = context;
    NTSTATUS st;
    LARGE_INTEGER delay;
    delay.QuadPart = -1000000;
    for (ULONG i=0;;++i) {
        st = reserve_image(im);
        if (im->File || i >= 60 || (st != STATUS_OBJECT_PATH_NOT_FOUND &&
            st != STATUS_NO_SUCH_DEVICE && st != STATUS_DEVICE_NOT_READY &&
            st != STATUS_OBJECT_NAME_NOT_FOUND)) break;
        image_status(im, st);
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    if (!NT_SUCCESS(st)) goto failed;
    UNICODE_STRING link, target;
    RtlInitUnicodeString(&link, im->Link);
    RtlInitUnicodeString(&target, im->Name);
    PDEVICE_OBJECT device;
    st = IoCreateDevice(im->Driver, sizeof(WP_IMAGE *), &target, FILE_DEVICE_DISK,
                        FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (!NT_SUCCESS(st)) goto failed;
    *(WP_IMAGE **)device->DeviceExtension = im;
    device->Flags |= DO_DIRECT_IO;
    device->SectorSize = 512;
    device->AlignmentRequirement = FILE_512_BYTE_ALIGNMENT;
    im->Device = device;
    st = IoCreateSymbolicLink(&link, &target);
    if (!NT_SUCCESS(st)) {
        im->Device = NULL;
        IoDeleteDevice(device);
        goto failed;
    }
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    image_status(im, 2);
    KeSetEvent(&im->Started, IO_NO_INCREMENT, FALSE);
    for (;;) {
        KeWaitForSingleObject(&im->Ready, Executive, KernelMode, FALSE, NULL);
        PLIST_ENTRY node;
        while ((node=ExInterlockedRemoveHeadList(&im->Pending,&im->Lock)) != NULL) {
            PIRP irp = CONTAINING_RECORD(node, IRP, Tail.Overlay.ListEntry);
            PIO_STACK_LOCATION s = IoGetCurrentIrpStackLocation(irp);
            IO_STATUS_BLOCK ios = {0};
            if (irp->Cancel) st = STATUS_CANCELLED;
            else if (s->MajorFunction == IRP_MJ_FLUSH_BUFFERS || s->MajorFunction == IRP_MJ_SHUTDOWN)
                st = ZwFlushBuffersFile(im->File, &ios);
            else {
                PVOID buf = MmGetSystemAddressForMdlSafe(irp->MdlAddress, NormalPagePriority);
                LARGE_INTEGER offset = s->Parameters.Read.ByteOffset;
                ULONG n = s->Parameters.Read.Length;
                if (!buf) st = STATUS_INSUFFICIENT_RESOURCES;
                else if (s->MajorFunction == IRP_MJ_READ)
                    st = ZwReadFile(im->File,NULL,NULL,NULL,&ios,buf,n,&offset,NULL);
                else st = ZwWriteFile(im->File,NULL,NULL,NULL,&ios,buf,n,&offset,NULL);
                if (NT_SUCCESS(st) && ios.Information != n) st = STATUS_IO_DEVICE_ERROR;
            }
            complete(irp,st,NT_SUCCESS(st) ? (ULONG)ios.Information : 0);
        }
    }
failed:
    if (im->File) ZwClose(im->File);
    image_status(im, st);
    KeSetEvent(&im->Started, IO_NO_INCREMENT, FALSE);
    PsTerminateSystemThread(st);
}

static VOID NTAPI start_images(PDRIVER_OBJECT driver, PVOID context, ULONG count)
{
    UNREFERENCED_PARAMETER(context);
    UNREFERENCED_PARAMETER(count);
    volatile ULONG *status = NULL;
#if !defined(J250F_FILTER_TRACE)
    PHYSICAL_ADDRESS address;
    address.QuadPart = 0xD8030000;
    status = MmMapIoSpace(address, 4096, MmNonCached);
    if (status) status[0] = 0x31474D49;
#endif
    for (ULONG i=0; i<RTL_NUMBER_OF(Images); ++i) {
        WP_IMAGE *im = &Images[i];
        im->Driver = driver;
        if (status) im->Status = status + 1 + i;
        image_status(im, 1);
        InitializeListHead(&im->Pending);
        KeInitializeSpinLock(&im->Lock);
        KeInitializeEvent(&im->Ready, SynchronizationEvent, FALSE);
        KeInitializeEvent(&im->Started, NotificationEvent, FALSE);
        HANDLE thread;
        NTSTATUS st = PsCreateSystemThread(&thread, THREAD_ALL_ACCESS, NULL, NULL, NULL, image_worker, im);
        if (NT_SUCCESS(st)) ZwClose(thread);
        else {
            image_status(im, st);
            KeSetEvent(&im->Started, IO_NO_INCREMENT, FALSE);
        }
    }
    /* Bound the wait if Data itself depends on later startup work. */
    for (ULONG i=0; i<RTL_NUMBER_OF(Images); ++i) {
        LARGE_INTEGER timeout;
        timeout.QuadPart = -100000000;
        if (KeWaitForSingleObject(&Images[i].Started, Executive, KernelMode, FALSE, &timeout)
            == STATUS_TIMEOUT) break;
    }
}
