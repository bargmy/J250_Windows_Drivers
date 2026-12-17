/* SPDX-License-Identifier: GPL-3.0-only */
#include "J250fWifi.h"
#include <acpiioct.h>

NDIS_HANDLE JwDriverHandle;

/* Board-reserved diagnostics at the end of the handoff page, beyond config.
 * The NDIS wrapper can reject the PDO before MiniportInitializeEx runs. */
static PDRIVER_ADD_DEVICE JwNdisAdd;
static void JwProgress(ULONG slot, ULONG status)
{
    PHYSICAL_ADDRESS address;
    address.QuadPart = 0xD9000000u;
    volatile ULONG *p = MmMapIoSpace(address, 4096, MmNonCached);
    if (p) {
        p[1008 + slot] = status;
        MmUnmapIoSpace((PVOID)p, 4096);
    }
}
static NTSTATUS JwTraceAdd(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    NTSTATUS status = JwNdisAdd(driver, pdo);
    JwProgress(1, status);
    return status;
}

void JwHeader(NDIS_OBJECT_HEADER *h, UCHAR type, UCHAR revision, USHORT size)
{ h->Type = type; h->Revision = revision; h->Size = size; }
BOOLEAN JwRange(ULONG total, ULONG offset, ULONG length)
{ return offset <= total && length <= total - offset; }
BOOLEAN JwMacEqual(const UCHAR *a, const UCHAR *b)
{ return RtlCompareMemory(a, b, 6) == 6; }
BOOLEAN JwValidMac(const UCHAR *a)
{ static const UCHAR zero[6]; return !(a[0] & 1) && !JwMacEqual(a, zero); }
ULONG JwFrequency(UCHAR channel)
{ return channel == 14 ? 2484000u : (2407u + 5u * channel) * 1000u; }
ULONGLONG JwNowMs(void *context)
{ UNREFERENCED_PARAMETER(context); return KeQueryInterruptTime() / 10000u; }

NDIS_STATUS JwRadioStatus(int s)
{
    switch (s) {
    case RADIO_OK: return NDIS_STATUS_SUCCESS;
    case RADIO_CANCELLED: return NDIS_STATUS_REQUEST_ABORTED;
    case RADIO_NO_SPACE: return NDIS_STATUS_RESOURCES;
    case RADIO_UNSUPPORTED: return NDIS_STATUS_NOT_SUPPORTED;
    case RADIO_BAD: return NDIS_STATUS_INVALID_DATA;
    case RADIO_NOT_READY: return NDIS_STATUS_ADAPTER_NOT_READY;
    case RADIO_TIMEOUT: return NDIS_STATUS_FAILURE;
    default: return NDIS_STATUS_HARD_ERRORS;
    }
}

static int JwCancelled(void *context)
{
    JW_ADAPTER *a = context;
    return !a->Stopping && (a->Halting || a->Shutdown || a->CancelOperation || a->RadioFailed);
}
static int JwDelay(void *context, uint32_t milliseconds)
{
    LARGE_INTEGER interval;
    UNREFERENCED_PARAMETER(context);
    interval.QuadPart = -(LONGLONG)milliseconds * 10000;
    return NT_SUCCESS(KeDelayExecutionThread(KernelMode, FALSE, &interval)) ? 0 : -1;
}
static uint8_t JwSmemRead8(void *context, uint32_t offset)
{ return READ_REGISTER_UCHAR(((JW_ADAPTER *)context)->Smem + offset); }
static uint32_t JwSmemRead32(void *context, uint32_t offset)
{ return READ_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Smem + offset)); }
static void JwSmemWrite8(void *context, uint32_t offset, uint8_t value)
{ WRITE_REGISTER_UCHAR(((JW_ADAPTER *)context)->Smem + offset, value); }
static void JwSmemWrite32(void *context, uint32_t offset, uint32_t value)
{ WRITE_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Smem + offset), value); }
static uint32_t JwReadRegister(void *context, uint32_t offset)
{ return READ_REGISTER_ULONG((PULONG)(((JW_ADAPTER *)context)->Wlan + offset)); }
static void JwWriteRegister(void *context, uint32_t offset, uint32_t value)
{
    JW_ADAPTER *a = context;
    if (a->Shutdown && !((offset == 0x202018u && value == 0) ||
        (offset == 0x202014u && value == 0x1bu) ||
        (offset == 0x202000u && !(value & 1u)))) return;
    WRITE_REGISTER_ULONG((PULONG)(a->Wlan + offset), value);
}
static void JwBarrier(void *context)
{
    UNREFERENCED_PARAMETER(context);
#if defined(__clang__)
    /* Clang ARM does not lower MSVC's _ReadWriteBarrier intrinsic. Keep
     * compiler ordering and the full-system ARM DMB required by WCNSS DMA. */
    __asm__ __volatile__("" ::: "memory");
    __dmb(_ARM_BARRIER_SY);
    __asm__ __volatile__("" ::: "memory");
#else
    KeMemoryBarrier();
#endif
}
static void JwDoorbell(void *context)
{ WRITE_REGISTER_ULONG((PULONG)((JW_ADAPTER *)context)->Doorbell, 0x20000u); }

/* Exclusive resources must be assigned to this PDO by PnP. Shared firmware
 * SMEM and its write-one doorbell require the explicit WRSC ACPI contract. */
static BOOLEAN JwOwnsResource(PNDIS_RESOURCE_LIST resources, ULONG start, ULONG size)
{
    ULONG i;
    if (!resources) return FALSE;
    for (i = 0; i < resources->Count; ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR r = &resources->PartialDescriptors[i];
        if (r->Type == CmResourceTypeMemory &&
            r->u.Memory.Start.QuadPart == start && r->u.Memory.Length == size)
            return TRUE;
    }
    return FALSE;
}
static PVOID JwMap(ULONG start, ULONG size)
{ PHYSICAL_ADDRESS p; p.QuadPart = start; return MmMapIoSpace(p, size, MmNonCached); }

static NTSTATUS JwAcpiComplete(PDEVICE_OBJECT device, PIRP irp, PVOID context)
{
    UNREFERENCED_PARAMETER(device); UNREFERENCED_PARAMETER(irp);
    KeSetEvent((PKEVENT)context, IO_NO_INCREMENT, FALSE);
    /* The waiter owns this IRP, including the timeout/cancellation race. */
    return STATUS_MORE_PROCESSING_REQUIRED;
}

static NTSTATUS JwSharedResources(JW_ADAPTER *a)
{
    ACPI_EVAL_INPUT_BUFFER input;
    DECLSPEC_ALIGN(8) UCHAR output[56];
    const ULONG expected[10] = {0x43535257u,1,40,WCNSS_SMEM_BASE,
        WCNSS_SMEM_SIZE,0x0B011008u,4,0x20000u,6,7};
    ULONG contract[10];
    PACPI_EVAL_OUTPUT_BUFFER result = (PACPI_EVAL_OUTPUT_BUFFER)output;
    KEVENT event;
    PIRP irp;
    PIO_STACK_LOCATION stack;
    NTSTATUS status;
    LARGE_INTEGER timeout;
    RtlZeroMemory(&input, sizeof(input));
    RtlZeroMemory(output, sizeof(output));
    input.Signature = ACPI_EVAL_INPUT_BUFFER_SIGNATURE;
    RtlCopyMemory(input.MethodName, "WRSC", 4);
    KeInitializeEvent(&event, NotificationEvent, FALSE);
    irp = IoAllocateIrp(a->Pdo->StackSize, FALSE);
    if (!irp) return STATUS_INSUFFICIENT_RESOURCES;
    RtlCopyMemory(output, &input, sizeof(input));
    irp->AssociatedIrp.SystemBuffer = output;
    irp->RequestorMode = KernelMode;
    irp->Flags = IRP_BUFFERED_IO | IRP_INPUT_OPERATION;
    irp->Tail.Overlay.Thread = PsGetCurrentThread();
    stack = IoGetNextIrpStackLocation(irp);
    stack->MajorFunction = IRP_MJ_DEVICE_CONTROL;
    stack->Parameters.DeviceIoControl.IoControlCode = IOCTL_ACPI_EVAL_METHOD;
    stack->Parameters.DeviceIoControl.InputBufferLength = sizeof(input);
    stack->Parameters.DeviceIoControl.OutputBufferLength = sizeof(output);
    IoSetCompletionRoutine(irp, JwAcpiComplete, &event, TRUE, TRUE, TRUE);
    status = IoCallDriver(a->Pdo, irp);
    if (status == STATUS_PENDING) {
        timeout.QuadPart = -50000000; /* Constant-buffer AML, five-second guard. */
        status = KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, &timeout);
        if (status == STATUS_TIMEOUT) {
            /* Do not release stack-backed buffers until ACPI returns the IRP. */
            IoCancelIrp(irp);
            KeWaitForSingleObject(&event, Executive, KernelMode, FALSE, NULL);
            IoFreeIrp(irp);
            return STATUS_IO_TIMEOUT;
        }
    }
    status = irp->IoStatus.Status;
    ULONG returned = (ULONG)irp->IoStatus.Information;
    IoFreeIrp(irp);
    if (!NT_SUCCESS(status)) return status;
    if (returned != sizeof(output) ||
        result->Signature != ACPI_EVAL_OUTPUT_BUFFER_SIGNATURE ||
        result->Length != sizeof(output) || result->Count != 1 ||
        result->Argument[0].Type != ACPI_METHOD_ARGUMENT_BUFFER ||
        result->Argument[0].DataLength != sizeof(contract))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    RtlCopyMemory(contract, output + FIELD_OFFSET(ACPI_EVAL_OUTPUT_BUFFER,Argument) +
        FIELD_OFFSET(ACPI_METHOD_ARGUMENT,Data), sizeof(contract));
    if (RtlCompareMemory(contract, expected, sizeof(expected)) != sizeof(expected))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    return STATUS_SUCCESS;
}

static NDIS_STATUS JwResources(JW_ADAPTER *a, PNDIS_RESOURCE_LIST resources)
{
    DEVICE_DESCRIPTION d;
    ULONG mapRegisters = 0;
    NTSTATUS status;
    if (!JwOwnsResource(resources, 0xD9000000u, 4096u) ||
        !JwOwnsResource(resources, 0x0A000000u, 0x280000u))
        return NDIS_STATUS_RESOURCE_CONFLICT;
    NdisMGetDeviceProperty(a->Miniport, &a->Pdo, NULL, NULL, NULL, NULL);
    if (!a->Pdo) return NDIS_STATUS_ADAPTER_NOT_FOUND;
    status = JwSharedResources(a);
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL,
        "J250fWifi: ACPI WRSC status %08lx\n", status);
    if (!NT_SUCCESS(status)) return NDIS_STATUS_RESOURCE_CONFLICT;
    a->Report = JwMap(0xD9000000u, 4096u);
    a->Smem = JwMap(WCNSS_SMEM_BASE, WCNSS_SMEM_SIZE);
    a->Doorbell = JwMap(0x0B011008u, 4u);
    a->Wlan = JwMap(0x0A000000u, 0x280000u);
    if (!a->Report || !a->Smem || !a->Doorbell || !a->Wlan)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(&d, sizeof(d));
    d.Version = DEVICE_DESCRIPTION_VERSION3;
    d.Master = TRUE;
    d.ScatterGather = TRUE;
    d.Dma32BitAddresses = TRUE;
    d.DmaAddressWidth = 32;
    d.InterfaceType = Internal;
    d.MaximumLength = WCNSS_RADIO_DMA_BYTES;
    a->DmaAdapter = IoGetDmaAdapter(a->Pdo, &d, &mapRegisters);
    if (!a->DmaAdapter || !a->DmaAdapter->DmaOperations ||
        !a->DmaAdapter->DmaOperations->AllocateCommonBuffer ||
        !a->DmaAdapter->DmaOperations->FreeCommonBuffer ||
        !a->DmaAdapter->DmaOperations->PutDmaAdapter)
        return NDIS_STATUS_NOT_SUPPORTED;
    a->DmaCpu = a->DmaAdapter->DmaOperations->AllocateCommonBuffer(
        a->DmaAdapter, WCNSS_RADIO_DMA_BYTES, &a->DmaLogical, FALSE);
    if (!a->DmaCpu) return NDIS_STATUS_RESOURCES;
    if (a->DmaLogical.QuadPart < 0 ||
        (ULONGLONG)a->DmaLogical.QuadPart + WCNSS_RADIO_DMA_BYTES > 0x100000000ULL)
        return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(a->DmaCpu, WCNSS_RADIO_DMA_BYTES);
    return NDIS_STATUS_SUCCESS;
}

static NDIS_STATUS JwReadMac(JW_ADAPTER *a)
{
    NDIS_CONFIGURATION_OBJECT object;
    NDIS_HANDLE configuration;
    NDIS_STATUS status;
    PVOID address = NULL;
    UINT length = 0;
    RtlZeroMemory(&object, sizeof(object));
    JwHeader(&object.Header, NDIS_OBJECT_TYPE_CONFIGURATION_OBJECT,
        NDIS_CONFIGURATION_OBJECT_REVISION_1, sizeof(object));
    object.NdisHandle = a->Miniport;
    status = NdisOpenConfigurationEx(&object, &configuration);
    if (status != NDIS_STATUS_SUCCESS) return status;
    NdisReadNetworkAddress(&status, &address, &length, configuration);
    if (status == NDIS_STATUS_SUCCESS && length == 6 && JwValidMac(address))
        RtlCopyMemory(a->Mac, address, 6);
    else status = NDIS_STATUS_INVALID_DATA;
    NdisCloseConfiguration(configuration);
    return status;
}

static void JwCleanup(JW_ADAPTER *a)
{
    if (a->ReceiveNbl) NdisFreeNetBufferList(a->ReceiveNbl);
    if (a->ReceiveMdl) NdisFreeMdl(a->ReceiveMdl);
    if (a->ReceivePool) NdisFreeNetBufferListPool(a->ReceivePool);
    a->ReceiveNbl = NULL; a->ReceiveMdl = NULL; a->ReceivePool = NULL;
    if (a->RetainDma) {
        /* No interrupts are registered. Preserve the DMA target, its adapter
         * and MMIO mappings until reboot if device ownership is uncertain. */
        DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_ERROR_LEVEL,
            "J250fWifi: DXE did not quiesce; retaining DMA memory until cold boot\n");
        return;
    }
    if (a->DmaCpu) a->DmaAdapter->DmaOperations->FreeCommonBuffer(a->DmaAdapter,
        WCNSS_RADIO_DMA_BYTES, a->DmaLogical, a->DmaCpu, FALSE);
    if (a->DmaAdapter && a->DmaAdapter->DmaOperations &&
        a->DmaAdapter->DmaOperations->PutDmaAdapter)
        a->DmaAdapter->DmaOperations->PutDmaAdapter(a->DmaAdapter);
    if (a->Report) MmUnmapIoSpace((PVOID)a->Report, 4096u);
    if (a->Smem) MmUnmapIoSpace(a->Smem, WCNSS_SMEM_SIZE);
    if (a->Doorbell) MmUnmapIoSpace(a->Doorbell, 4u);
    if (a->Wlan) MmUnmapIoSpace(a->Wlan, 0x280000u);
    if (a->Radio) { RtlSecureZeroMemory(a->Radio, wcnss_radio_size()); ExFreePoolWithTag(a->Radio, JW_TAG); }
    NdisFreeSpinLock(&a->Lock);
    RtlSecureZeroMemory(a, sizeof(*a));
    ExFreePoolWithTag(a, JW_TAG);
}

void JwFatalRadio(JW_ADAPTER *a, NDIS_STATUS status)
{
    a->Report[1013] = status;
    InterlockedExchange(&a->RadioFailed, 1);
    if (a->RadioStarted) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
        a->Stopping = FALSE; a->RadioStarted = FALSE;
    }
    JwDisassociate(a, DOT11_ASSOC_STATUS_SYSTEM_ERROR);
    /* Accepted transmissions have already been copied into independent DMA
     * memory. Upper NBL ownership can be returned even if DMA is retained. */
    JwCompleteAllSends(a, status);
}

static void JwWorker(PVOID context)
{
    JW_ADAPTER *a = context;
    LARGE_INTEGER timeout;
    timeout.QuadPart = -100000; /* 10 ms; all radio access is PASSIVE_LEVEL. */
    for (;;) {
        PNDIS_OID_REQUEST request;
        BOOLEAN cancel;
        NdisAcquireSpinLock(&a->Lock);
        request = a->PendingOid;
        a->PendingOid = NULL;
        a->ActiveOid = request;
        cancel = a->PendingCancelled;
        a->PendingCancelled = FALSE;
        if (cancel) InterlockedExchange(&a->CancelOperation, 1);
        NdisReleaseSpinLock(&a->Lock);
        if (request) {
            NDIS_STATUS status = (cancel || a->Halting || a->Shutdown) ? NDIS_STATUS_REQUEST_ABORTED : JwProcessOid(a, request);
            NdisAcquireSpinLock(&a->Lock);
            if (a->CancelOperation && status == NDIS_STATUS_SUCCESS) {
                status = NDIS_STATUS_REQUEST_ABORTED;
                if (a->ScanPending && a->ScanRequestId == request->RequestId) {
                    a->ScanPending = FALSE; a->ScanRequestId = NULL;
                }
                if (a->ConnectPending && a->ConnectRequestId == request->RequestId) {
                    a->ConnectPending = FALSE; a->ConnectRequestId = NULL;
                }
            }
            a->ActiveOid = NULL;
            NdisReleaseSpinLock(&a->Lock);
            /* Keep only request identifiers and status across later scans. */
            if (request->RequestType == NdisRequestSetInformation) {
                ULONG oid = request->DATA.SET_INFORMATION.Oid;
                a->Report[233] = oid;
                if (status != NDIS_STATUS_SUCCESS) {
                    a->Report[234] = oid;
                    a->Report[235] = status;
                }
                if (oid == OID_DOT11_CONNECT_REQUEST) {
                    a->Report[236]++;
                    a->Report[237] = status;
                }
            }
            /* The single worker owns this ring. Never record request data. */
            /* Diagnostic: keep only DOT11 control requests (connect, disconnect,
             * reset, keys, MIB sets) and skip scans/queries so the 16-entry ring still
             * covers a whole connect-to-disconnect sequence. Word 2 is the
             * completion time in ms (low 32 bits) instead of the buffer length. */
            {
                ULONG oid = request->DATA.QUERY_INFORMATION.Oid;
                if (request->RequestType != NdisRequestQueryInformation &&
                    request->RequestType != NdisRequestQueryStatistics &&
                    oid != OID_DOT11_SCAN_REQUEST && oid != OID_GEN_CURRENT_PACKET_FILTER && oid != 0x0E010179u &&
                    (oid == OID_PNP_SET_POWER || (oid >= 0x0D010300u && oid <= 0x0D0103FFu) || (oid >= 0x0E010100u && oid <= 0x0E0101FFu))) {
                    ULONG seq = a->Report[1014];
                    ULONG offset = 944 + (seq & 15u) * 4;
                    a->Report[offset] = request->RequestType;
                    a->Report[offset+1] = oid;
                    a->Report[offset+2] = (ULONG)JwNowMs(a);
                    a->Report[offset+3] = status;
                    a->Report[1014] = seq + 1;
                }
            }
            NdisMOidRequestComplete(a->Miniport, request, status);
        }
        if (a->Halting || a->Shutdown) break;
        if (a->ScanPending) JwRunScan(a);
        if (a->ConnectPending) JwRunConnect(a);
        /* Synchronous scan/join/key errors may poison the backend without
         * passing through poll. Every such failure must stop DMA once. */
        if (a->RadioStarted && a->RadioFailed)
            JwFatalRadio(a, NDIS_STATUS_HARD_ERRORS);
        if (a->RadioStarted && !a->RadioFailed && !a->Shutdown) {
            int rc = wcnss_radio_poll(a->Radio);
            if (rc < 0 && rc != RADIO_CANCELLED) {
                a->Report[1015] = (ULONG)rc;
                JwFatalRadio(a, NDIS_STATUS_HARD_ERRORS);
            }
        }
        JwRunSends(a);
        if (a->PauseRequested && a->OutstandingSends &&
            JwNowMs(a) - a->PauseStartedMs > 2000)
            JwFatalRadio(a, NDIS_STATUS_REQUEST_ABORTED);
        if (a->PauseRequested && !a->OutstandingSends && !a->ScanActive && !a->ConnectActive) {
            InterlockedExchange(&a->PauseRequested, 0);
            NdisMPauseComplete(a->Miniport);
        }
        if (!a->PauseRequested && !a->Halting)
            InterlockedExchange(&a->CancelOperation, 0);
        JwQuality(a);
        /* No DMA to service when powered down. OIDs and halt signal WorkEvent. */
        timeout.QuadPart = a->RadioStarted || a->PauseRequested ? -100000 : -10000000;
        KeWaitForSingleObject(&a->WorkEvent, Executive, KernelMode, FALSE, &timeout);
    }
    if (a->ScanPending) JwRunScan(a); /* Exactly one confirm for accepted scan. */
    if (a->ConnectPending) JwRunConnect(a);
    InterlockedExchange(&a->CancelOperation, 0); /* Stop must finish its cleanup. */
    if (a->RadioInitialized) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
    }
    JwCompleteAllSends(a, NDIS_STATUS_CLOSING);
    PsTerminateSystemThread(STATUS_SUCCESS);
}

NDIS_STATUS JwInitialize(NDIS_HANDLE handle, NDIS_HANDLE driverContext,
    PNDIS_MINIPORT_INIT_PARAMETERS parameters)
{
    JW_ADAPTER *a;
    NDIS_STATUS status;
    NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES registration;
    NET_BUFFER_LIST_POOL_PARAMETERS pool;
    struct wcnss_radio_memory memory;
    OBJECT_ATTRIBUTES threadAttributes;
    NTSTATUS ntstatus;
    const char *stage = "allocate";
    JwProgress(2, 1);
    UNREFERENCED_PARAMETER(driverContext);
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL, "J250fWifi: initialize 243\n");
    a = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*a), JW_TAG);
    if (!a) return NDIS_STATUS_RESOURCES;
    RtlZeroMemory(a, sizeof(*a));
    a->Miniport = handle; a->Paused = 1;
    NdisAllocateSpinLock(&a->Lock);
    KeInitializeEvent(&a->WorkEvent, SynchronizationEvent, FALSE);
    RtlZeroMemory(&registration, sizeof(registration));
    JwHeader(&registration.Header, NDIS_OBJECT_TYPE_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES,
        NDIS_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2,
        NDIS_SIZEOF_MINIPORT_ADAPTER_REGISTRATION_ATTRIBUTES_REVISION_2);
    registration.MiniportAdapterContext = a;
    /* The firmware handoff has a single owner per boot. Keep that owner
     * across standby: OID_PNP_SET_POWER drains DMA and stops the MAC on
     * Dx, then revalidates the channels and restarts the MAC on D0. */
    registration.AttributeFlags = NDIS_MINIPORT_ATTRIBUTES_HARDWARE_DEVICE |
        NDIS_MINIPORT_ATTRIBUTES_BUS_MASTER | NDIS_MINIPORT_ATTRIBUTES_NO_HALT_ON_SUSPEND;
    registration.InterfaceType = NdisInterfaceInternal;
    status = NdisMSetMiniportAttributes(handle, (PNDIS_MINIPORT_ADAPTER_ATTRIBUTES)&registration);
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "unique NetworkAddress";
    JwProgress(2, 2);
    status = JwReadMac(a); if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "ACPI resources/common DMA buffer";
    JwProgress(2, 3);
    status = JwResources(a, parameters->AllocatedResources); if (status != NDIS_STATUS_SUCCESS) goto fail;
    /* Before the first OID, publish WP initialization progress in the
     * last-OID fields. No addresses, SSIDs or key material are recorded. */
    a->Report[233] = 0x57490001u;
    stage = "backend allocation";
    a->Radio = ExAllocatePoolWithTag(NonPagedPoolNx, wcnss_radio_size(), JW_TAG);
    if (!a->Radio) { status = NDIS_STATUS_RESOURCES; goto fail; }
    RtlZeroMemory(a->Radio, wcnss_radio_size());
    a->Services.context = a;
    a->Services.smem.ctx = a;
    a->Services.smem.r8 = JwSmemRead8; a->Services.smem.r32 = JwSmemRead32;
    a->Services.smem.w8 = JwSmemWrite8; a->Services.smem.w32 = JwSmemWrite32;
    a->Services.smem.fence = JwBarrier; a->Services.smem.notify = JwDoorbell;
    a->Services.smem.physical_base = WCNSS_SMEM_BASE; a->Services.smem.size = WCNSS_SMEM_SIZE;
    a->Services.read_register = JwReadRegister; a->Services.write_register = JwWriteRegister;
    a->Services.barrier = JwBarrier; a->Services.now_ms = JwNowMs;
    a->Services.delay_ms = JwDelay; a->Services.cancelled = JwCancelled;
    a->Services.receive = JwReceive; a->Services.transmit_complete = JwTransmitComplete;
    a->Services.disconnected = JwPeerDisconnected;
    memory.cpu = a->DmaCpu; memory.bytes = WCNSS_RADIO_DMA_BYTES;
    memory.device_address = a->DmaLogical.QuadPart;
    stage = "revision-7 firmware handoff";
    a->Report[233] = 0x57490002u;
    status = JwRadioStatus(wcnss_radio_initialize(a->Radio, wcnss_radio_size(),
        &a->Services, &memory, (volatile uint32_t *)a->Report, 4096, a->Mac));
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    a->RadioInitialized = TRUE;
    stage = "NDIS receive buffers";
    a->Report[233] = 0x57490003u;
    JwResetMib(a);
    RtlZeroMemory(&pool, sizeof(pool));
    JwHeader(&pool.Header, NDIS_OBJECT_TYPE_DEFAULT, NET_BUFFER_LIST_POOL_PARAMETERS_REVISION_1, sizeof(pool));
    pool.ProtocolId = NDIS_PROTOCOL_ID_DEFAULT; pool.fAllocateNetBuffer = TRUE; pool.PoolTag = JW_TAG;
    a->ReceivePool = NdisAllocateNetBufferListPool(handle, &pool);
    if (!a->ReceivePool) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveMdl = NdisAllocateMdl(handle, a->ReceiveBuffer, sizeof(a->ReceiveBuffer));
    if (!a->ReceiveMdl) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveNbl = NdisAllocateNetBufferAndNetBufferList(a->ReceivePool, 0, 0, a->ReceiveMdl, 0, 0);
    if (!a->ReceiveNbl) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->ReceiveNbl->SourceHandle = handle;
    stage = "firmware MAC start";
    a->Report[233] = 0x57490004u;
    status = JwRadioStatus(wcnss_radio_start(a->Radio));
    if (status != NDIS_STATUS_SUCCESS) goto fail;
    a->RadioStarted = TRUE;
    stage = "native Wi-Fi attributes";
    a->Report[233] = 0x57490005u;
    status = JwSetAttributes(a); if (status != NDIS_STATUS_SUCCESS) goto fail;
    stage = "PASSIVE worker";
    a->Report[233] = 0x57490006u;
    InitializeObjectAttributes(&threadAttributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    ntstatus = PsCreateSystemThread(&a->WorkerHandle, THREAD_ALL_ACCESS, &threadAttributes,
        NULL, NULL, JwWorker, a);
    if (!NT_SUCCESS(ntstatus)) { status = NDIS_STATUS_RESOURCES; goto fail; }
    a->Report[233] = 0x57490007u;
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_INFO_LEVEL, "J250fWifi: initialization complete\n");
    return NDIS_STATUS_SUCCESS;
fail:
    JwProgress(3, status);
    if (a->Report) {
        a->Report[234] = a->Report[233];
        a->Report[235] = status;
    }
    DbgPrintEx(DPFLTR_IHVNETWORK_ID, DPFLTR_ERROR_LEVEL,
        "J250fWifi: initialization failed at %s: %08lx\n", stage, status);
    if (a->RadioInitialized) {
        a->Stopping = TRUE;
        int rc = wcnss_radio_stop(a->Radio);
        a->RetainDma = rc != RADIO_OK || !wcnss_radio_dma_quiescent(a->Radio);
    }
    JwCleanup(a);
    return status;
}

void JwHalt(NDIS_HANDLE context, NDIS_HALT_ACTION action)
{
    JW_ADAPTER *a = context;
    a->Report[1012] = action + 1;
    InterlockedExchange(&a->Halting, 1);
    InterlockedExchange(&a->CancelOperation, 1);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    if (a->WorkerHandle) {
        ZwWaitForSingleObject(a->WorkerHandle, FALSE, NULL);
        ZwClose(a->WorkerHandle); a->WorkerHandle = NULL;
    }
    JwCleanup(a);
}
NDIS_STATUS JwPause(NDIS_HANDLE context, PNDIS_MINIPORT_PAUSE_PARAMETERS parameters)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(parameters);
    InterlockedExchange(&a->Paused, 1);
    a->PauseStartedMs = JwNowMs(a);
    InterlockedExchange(&a->CancelOperation, 1);
    InterlockedExchange(&a->PauseRequested, 1);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    return NDIS_STATUS_PENDING;
}
NDIS_STATUS JwRestart(NDIS_HANDLE context, PNDIS_MINIPORT_RESTART_PARAMETERS parameters)
{
    JW_ADAPTER *a = context;
    ++a->Report[1016];
    UNREFERENCED_PARAMETER(parameters);
    if (a->Shutdown || a->Halting || a->RadioFailed) return NDIS_STATUS_HARD_ERRORS;
    if (a->Report[233] == 0x57490007u) a->Report[233] = 0x57490008u;
    InterlockedExchange(&a->CancelOperation, 0);
    InterlockedExchange(&a->Paused, 0);
    KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    return NDIS_STATUS_SUCCESS;
}
void JwPnpEvent(NDIS_HANDLE context, PNET_DEVICE_PNP_EVENT event)
{
    JW_ADAPTER *a = context;
    if (event->DevicePnPEvent == NdisDevicePnPEventSurpriseRemoved) {
        InterlockedExchange(&a->RadioFailed, 1);
        InterlockedExchange(&a->CancelOperation, 1);
        KeSetEvent(&a->WorkEvent, IO_NO_INCREMENT, FALSE);
    }
}
void JwShutdown(NDIS_HANDLE context, NDIS_SHUTDOWN_ACTION action)
{
    JW_ADAPTER *a = context;
    UNREFERENCED_PARAMETER(action);
    InterlockedExchange(&a->Shutdown, 1);
    if (a->RadioInitialized) wcnss_radio_emergency_stop(a->Radio);
}
void JwUnload(PDRIVER_OBJECT object)
{ UNREFERENCED_PARAMETER(object); NdisMDeregisterMiniportDriver(JwDriverHandle); JwDriverHandle = NULL; }

NTSTATUS DriverEntry(PDRIVER_OBJECT object, PUNICODE_STRING registryPath)
{
    NDIS_MINIPORT_DRIVER_CHARACTERISTICS c;
    RtlZeroMemory(&c, sizeof(c));
    JwHeader(&c.Header, NDIS_OBJECT_TYPE_MINIPORT_DRIVER_CHARACTERISTICS,
        NDIS_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2,
        NDIS_SIZEOF_MINIPORT_DRIVER_CHARACTERISTICS_REVISION_2);
    c.MajorNdisVersion = 6; c.MinorNdisVersion = 40;
    c.MajorDriverVersion = 0; c.MinorDriverVersion = 243;
    c.InitializeHandlerEx = JwInitialize; c.HaltHandlerEx = JwHalt;
    c.UnloadHandler = JwUnload; c.PauseHandler = JwPause; c.RestartHandler = JwRestart;
    c.OidRequestHandler = JwOidRequest; c.CancelOidRequestHandler = JwCancelOid;
    c.DirectOidRequestHandler = JwDirectOid; c.CancelDirectOidRequestHandler = JwCancelDirectOid;
    c.SendNetBufferListsHandler = JwSendNetBufferLists; c.CancelSendHandler = JwCancelSend;
    c.ReturnNetBufferListsHandler = JwReturnNetBufferLists;
    c.DevicePnPEventNotifyHandler = JwPnpEvent; c.ShutdownHandlerEx = JwShutdown;
    NDIS_STATUS status = NdisMRegisterMiniportDriver(object, registryPath, NULL, &c, &JwDriverHandle);
    for (ULONG i = 2; i <= 12; ++i) JwProgress(i, 0);
    JwProgress(0, 0x57495033);
    JwProgress(1, STATUS_PENDING);
    if (status == NDIS_STATUS_SUCCESS && object->DriverExtension->AddDevice) {
        JwNdisAdd = object->DriverExtension->AddDevice;
        object->DriverExtension->AddDevice = JwTraceAdd;
    }
    return status;
}
