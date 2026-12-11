/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#define CINTERFACE
#include <wdm.h>
#include <initguid.h>
typedef WCHAR TCHAR;
typedef struct { ULONG FifoSize, ChipsetDelay, CodecDelay; } KSRTAUDIO_HWLATENCY;
typedef struct _J250F_KSRTAUDIO_HWREGISTER KSRTAUDIO_HWREGISTER;
#include <portcls.h>
#include "J250fRender.h"

static const GUID Audio = {STATIC_KSDATAFORMAT_TYPE_AUDIO};
static const GUID Pcm = {STATIC_KSDATAFORMAT_SUBTYPE_PCM};
static const GUID WaveFormat = {STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX};
static const GUID Speaker = {STATIC_KSNODETYPE_SPEAKER};
static const GUID UnknownIid = {0, 0, 0, {0xC0, 0, 0, 0, 0, 0, 0, 0x46}};
static LONG ActiveStream;
static const GUID PinProperties = {STATIC_KSPROPSETID_Pin};
static NTSTATUS NTAPI ProposeFormat(PPCPROPERTY_REQUEST request);
static const PCPROPERTY_ITEM WaveProperties[] = {
    {&PinProperties, KSPROPERTY_PIN_PROPOSEDATAFORMAT,
     KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT, ProposeFormat},
};
static const PCAUTOMATION_TABLE WaveAutomation = {
    sizeof(WaveProperties[0]), RTL_NUMBER_OF(WaveProperties), WaveProperties,
    0, 0, NULL, 0, 0, NULL, 0
};

static KSDATARANGE_AUDIO RenderRange = {
    {sizeof(KSDATARANGE_AUDIO), 0, 4, 0,
     {STATIC_KSDATAFORMAT_TYPE_AUDIO}, {STATIC_KSDATAFORMAT_SUBTYPE_PCM},
     {STATIC_KSDATAFORMAT_SPECIFIER_WAVEFORMATEX}},
    2, 16, 16, 48000, 48000
};
static KSDATARANGE AnalogRange = {
    sizeof(KSDATARANGE), 0, 0, 0,
    {STATIC_KSDATAFORMAT_TYPE_AUDIO}, {STATIC_KSDATAFORMAT_SUBTYPE_ANALOG},
    {STATIC_KSDATAFORMAT_SPECIFIER_NONE}
};
static PKSDATARANGE WaveRanges[] = {&RenderRange.DataRange};
static PKSDATARANGE BridgeRanges[] = {&AnalogRange};
static const PCPIN_DESCRIPTOR WavePins[] = {
    {1, 1, 0, NULL,
     {.DataRangesCount = 1, .DataRanges = WaveRanges, .DataFlow = KSPIN_DATAFLOW_IN,
      .Communication = KSPIN_COMMUNICATION_SINK, .Category = &Audio}},
    {0, 0, 0, NULL,
     {.DataRangesCount = 1, .DataRanges = BridgeRanges, .DataFlow = KSPIN_DATAFLOW_OUT,
      .Communication = KSPIN_COMMUNICATION_NONE, .Category = &Audio}},
};
static const PCPIN_DESCRIPTOR TopologyPins[] = {
    {0, 0, 0, NULL,
     {.DataRangesCount = 1, .DataRanges = BridgeRanges, .DataFlow = KSPIN_DATAFLOW_IN,
      .Communication = KSPIN_COMMUNICATION_NONE, .Category = &Audio}},
    {0, 0, 0, NULL,
     {.DataRangesCount = 1, .DataRanges = BridgeRanges, .DataFlow = KSPIN_DATAFLOW_OUT,
      .Communication = KSPIN_COMMUNICATION_NONE, .Category = &Speaker}},
};
static const PCCONNECTION_DESCRIPTOR Connection = {PCFILTER_NODE, 0, PCFILTER_NODE, 1};
static const GUID WaveCategories[] = {
    {STATIC_KSCATEGORY_AUDIO}, {STATIC_KSCATEGORY_RENDER},
    {0xeb115ffc, 0x10c8, 0x4964, {0x83, 0x1d, 0x6d, 0xcb, 0x02, 0xe6, 0xf2, 0x3f}}
};
static const GUID TopologyCategories[] = {
    {STATIC_KSCATEGORY_AUDIO}, {STATIC_KSCATEGORY_TOPOLOGY}
};
static PCFILTER_DESCRIPTOR WaveFilter = {
    0, &WaveAutomation, sizeof(PCPIN_DESCRIPTOR), 2, WavePins, sizeof(PCNODE_DESCRIPTOR), 0, NULL,
    1, &Connection, RTL_NUMBER_OF(WaveCategories), WaveCategories
};
static PCFILTER_DESCRIPTOR TopologyFilter = {
    0, NULL, sizeof(PCPIN_DESCRIPTOR), 2, TopologyPins, sizeof(PCNODE_DESCRIPTOR), 0, NULL,
    1, &Connection, RTL_NUMBER_OF(TopologyCategories), TopologyCategories
};

typedef struct {
    IMiniportWaveRTStreamNotification Interface;
    LONG References;
    PPORTWAVERTSTREAM Port;
    PMDL Mdl;
    HANDLE Worker;
    volatile LONG WorkerStatus;
    KSPIN_LOCK NotificationLock;
    PKEVENT NotificationEvent;
    ULONG NotificationBytes;
    J250F_RENDER Render;
} STREAM;

static BOOLEAN SameGuid(const GUID *first, const GUID *second)
{
    return RtlCompareMemory(first, second, sizeof(GUID)) == sizeof(GUID);
}

static BOOLEAN ValidFormat(PKSDATAFORMAT format)
{
    if (!format || format->FormatSize < sizeof(KSDATAFORMAT) + FIELD_OFFSET(WAVEFORMATEX, cbSize) ||
        !SameGuid(&format->MajorFormat, &Audio) || !SameGuid(&format->SubFormat, &Pcm) ||
        !SameGuid(&format->Specifier, &WaveFormat))
        return FALSE;
    WAVEFORMATEX *wave = &((PKSDATAFORMAT_WAVEFORMATEX)format)->WaveFormatEx;
    if (wave->nChannels != 2 || wave->nSamplesPerSec != 48000 ||
        wave->wBitsPerSample != 16 || wave->nBlockAlign != 4 ||
        wave->nAvgBytesPerSec != 192000)
        return FALSE;
    if (wave->wFormatTag == WAVE_FORMAT_PCM)
        return TRUE;
    if (format->FormatSize < sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE) ||
        wave->wFormatTag != WAVE_FORMAT_EXTENSIBLE || wave->cbSize < 22)
        return FALSE;
    WAVEFORMATEXTENSIBLE *extended = (WAVEFORMATEXTENSIBLE *)wave;
    return extended->Samples.wValidBitsPerSample == 16 &&
           SameGuid(&extended->SubFormat, &Pcm);
}

static NTSTATUS NTAPI ProposeFormat(PPCPROPERTY_REQUEST request)
{
    if (request->InstanceSize < sizeof(ULONG) || *(PULONG)request->Instance != 0)
        return STATUS_INVALID_PARAMETER;
    if (request->Verb & KSPROPERTY_TYPE_BASICSUPPORT) {
        if (request->ValueSize < sizeof(ULONG))
            return STATUS_BUFFER_TOO_SMALL;
        *(PULONG)request->Value = KSPROPERTY_TYPE_SET | KSPROPERTY_TYPE_BASICSUPPORT;
        request->ValueSize = sizeof(ULONG);
        return STATUS_SUCCESS;
    }
    PKSDATAFORMAT format = request->Value;
    J250fAudioTrace(8, request->ValueSize);
    if (request->ValueSize >= sizeof(KSDATAFORMAT) + FIELD_OFFSET(WAVEFORMATEX, cbSize)) {
        const WAVEFORMATEX *wave = (const WAVEFORMATEX *)(format + 1);
        J250fAudioTrace(9, format->FormatSize);
        J250fAudioTrace(10, wave->nSamplesPerSec);
        J250fAudioTrace(11, wave->wBitsPerSample | ((ULONG)wave->nChannels << 16));
        J250fAudioTrace(12, wave->wFormatTag);
    }
    NTSTATUS status = STATUS_NO_MATCH;
    if (request->ValueSize >= sizeof(KSDATAFORMAT)) {
        J250fAudioTrace(13, format->FormatSize);
        J250fAudioTrace(14, format->MajorFormat.Data1);
        J250fAudioTrace(15, format->SubFormat.Data1);
        J250fAudioTrace(16, format->Specifier.Data1);
        if (format->FormatSize == sizeof(KSDATAFORMAT) &&
            SameGuid(&format->MajorFormat, &Audio) && SameGuid(&format->SubFormat, &Pcm))
            status = STATUS_SUCCESS;
        if (format->FormatSize <= request->ValueSize && ValidFormat(format))
            status = STATUS_SUCCESS;
    }
    J250fAudioTrace(1, status);
    return status;
}

static ULONG STDMETHODCALLTYPE StreamAddRef(IMiniportWaveRTStreamNotification *self)
{
    return _InterlockedIncrement(&((STREAM *)self)->References);
}

static VOID StopWorker(STREAM *stream)
{
    if (stream->Worker) {
        KeSetEvent(&stream->Render.Stop, IO_NO_INCREMENT, FALSE);
        ZwWaitForSingleObject(stream->Worker, FALSE, NULL);
        ZwClose(stream->Worker);
        stream->Worker = NULL;
    }
}

static VOID STDMETHODCALLTYPE FreeBuffer(IMiniportWaveRTStreamNotification *self, PMDL mdl, ULONG bytes)
{
    UNREFERENCED_PARAMETER(bytes);
    STREAM *stream = (STREAM *)self;
    if (!mdl || mdl != stream->Mdl)
        return;
    StopWorker(stream);
    stream->Port->lpVtbl->UnmapAllocatedPages(stream->Port, (PVOID)stream->Render.Ring, mdl);
    stream->Port->lpVtbl->FreePagesFromMdl(stream->Port, mdl);
    stream->Render.Ring = NULL;
    stream->Render.Size = 0;
    stream->NotificationBytes = 0;
    stream->Mdl = NULL;
}

static ULONG STDMETHODCALLTYPE StreamRelease(IMiniportWaveRTStreamNotification *self)
{
    STREAM *stream = (STREAM *)self;
    ULONG references = _InterlockedDecrement(&stream->References);
    if (!references) {
        FreeBuffer(self, stream->Mdl, stream->Render.Size);
        stream->Port->lpVtbl->Release(stream->Port);
        ExFreePoolWithTag(stream, 'StrJ');
        _InterlockedExchange(&ActiveStream, 0);
    }
    return references;
}

static NTSTATUS STDMETHODCALLTYPE StreamQuery(IMiniportWaveRTStreamNotification *self, REFIID iid, PVOID *result)
{
    *result = NULL;
    if (!SameGuid(iid, &UnknownIid) && !SameGuid(iid, &IID_IMiniportWaveRTStream) &&
        !SameGuid(iid, &IID_IMiniportWaveRTStreamNotification))
        return STATUS_NOINTERFACE;
    *result = self;
    StreamAddRef(self);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE SetFormat(IMiniportWaveRTStreamNotification *self, PKSDATAFORMAT format)
{
    UNREFERENCED_PARAMETER(self);
    NTSTATUS status = ValidFormat(format) ? STATUS_SUCCESS : STATUS_NO_MATCH;
    J250fAudioTrace(22, status);
    return status;
}

static VOID NTAPI RenderWorker(PVOID context)
{
    STREAM *stream = context;
    NTSTATUS status = J250fRenderPcm(&stream->Render);
    J250fAudioTrace(6, status);
    _InterlockedExchange(&stream->WorkerStatus, status);
    PsTerminateSystemThread(status);
}

static NTSTATUS STDMETHODCALLTYPE SetState(IMiniportWaveRTStreamNotification *self, KSSTATE state)
{
    STREAM *stream = (STREAM *)self;
    if (state == KSSTATE_RUN)
        J250fAudioTrace(5, 1);
    if (state <= KSSTATE_RUN)
        J250fAudioTrace(24 + state, 1);
    J250fAudioTrace(17, state);
    if (state != KSSTATE_RUN) {
        StopWorker(stream);
        if (state == KSSTATE_STOP) {
            _InterlockedExchange(&stream->Render.Position, 0);
            _InterlockedExchange(&stream->Render.WritePosition, 0);
        }
        return STATUS_SUCCESS;
    }
    if (!stream->Mdl)
        return STATUS_INVALID_DEVICE_STATE;
    if (stream->Worker)
        return STATUS_SUCCESS;
    OBJECT_ATTRIBUTES attributes;
    InitializeObjectAttributes(&attributes, NULL, OBJ_KERNEL_HANDLE, NULL, NULL);
    KeClearEvent(&stream->Render.Stop);
    _InterlockedExchange(&stream->WorkerStatus, STATUS_SUCCESS);
    NTSTATUS status = PsCreateSystemThread(&stream->Worker, SYNCHRONIZE, &attributes,
                                           NULL, NULL, RenderWorker, stream);
    J250fAudioTrace(18, status);
    return status;
}

static NTSTATUS STDMETHODCALLTYPE GetPosition(IMiniportWaveRTStreamNotification *self, PKSAUDIO_POSITION position)
{
    STREAM *stream = (STREAM *)self;
    ULONG cursor = (ULONG)_InterlockedCompareExchange(&stream->Render.Position, 0, 0);
    position->PlayOffset = cursor;
    position->WriteOffset =
        (ULONG)_InterlockedCompareExchange(&stream->Render.WritePosition, 0, 0);
    return _InterlockedCompareExchange(&stream->WorkerStatus, 0, 0);
}

static NTSTATUS AllocateRing(STREAM *stream, ULONG requested, ULONG periods,
    PMDL *mdl, ULONG *actual, ULONG *offset, MEMORY_CACHING_TYPE *cache)
{
    J250fAudioTrace(3, requested);
    if (stream->Mdl || requested > 192000)
        return STATUS_INVALID_PARAMETER;
    ULONG blocks = (requested + J250F_PERIOD_BYTES - 1) / J250F_PERIOD_BYTES;
    // Keep at least two unqueued periods per notification interval.
    const ULONG minimumBlocks = 2 * (J250F_QUEUED_PERIODS + 2);
    if (blocks < minimumBlocks)
        blocks = minimumBlocks;
    if (periods == 2)
        blocks = (blocks + 1) & ~1U;
    ULONG bytes = blocks * J250F_PERIOD_BYTES;
    PHYSICAL_ADDRESS high;
    high.QuadPart = MAXULONG;
    PMDL pages = stream->Port->lpVtbl->AllocatePagesForMdl(stream->Port, high, bytes);
    if (!pages)
        return STATUS_INSUFFICIENT_RESOURCES;
    PVOID ring = stream->Port->lpVtbl->MapAllocatedPages(stream->Port, pages, MmCached);
    if (!ring) {
        stream->Port->lpVtbl->FreePagesFromMdl(stream->Port, pages);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(ring, bytes);
    stream->Mdl = pages;
    stream->Render.Ring = ring;
    stream->Render.Size = bytes;
    stream->Render.Position = 0;
    stream->Render.WritePosition = 0;
    *mdl = pages;
    *actual = bytes;
    *offset = 0;
    *cache = MmCached;
    J250fAudioTrace(4, bytes);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE AllocateBuffer(IMiniportWaveRTStreamNotification *self, ULONG requested,
    PMDL *mdl, ULONG *actual, ULONG *offset, MEMORY_CACHING_TYPE *cache)
{
    return AllocateRing((STREAM *)self, requested, 1, mdl, actual, offset, cache);
}

static NTSTATUS STDMETHODCALLTYPE AllocateWithNotification(IMiniportWaveRTStreamNotification *self,
    ULONG count, ULONG requested, PMDL *mdl, ULONG *actual, ULONG *offset, MEMORY_CACHING_TYPE *cache)
{
    J250fAudioTrace(19, count);
    if (count != 1 && count != 2)
        return STATUS_INVALID_PARAMETER;
    STREAM *stream = (STREAM *)self;
    NTSTATUS status = AllocateRing(stream, requested, count, mdl, actual, offset, cache);
    if (NT_SUCCESS(status))
        stream->NotificationBytes = count == 2 ? *actual / 2 : *actual;
    return status;
}

static NTSTATUS STDMETHODCALLTYPE RegisterNotification(IMiniportWaveRTStreamNotification *self,
    PKEVENT event)
{
    STREAM *stream = (STREAM *)self;
    KIRQL irql;
    KeAcquireSpinLock(&stream->NotificationLock, &irql);
    NTSTATUS status = stream->NotificationEvent && stream->NotificationEvent != event
        ? STATUS_DEVICE_BUSY : STATUS_SUCCESS;
    if (NT_SUCCESS(status))
        stream->NotificationEvent = event;
    KeReleaseSpinLock(&stream->NotificationLock, irql);
    J250fAudioTrace(20, status);
    return status;
}

static NTSTATUS STDMETHODCALLTYPE UnregisterNotification(IMiniportWaveRTStreamNotification *self,
    PKEVENT event)
{
    STREAM *stream = (STREAM *)self;
    KIRQL irql;
    KeAcquireSpinLock(&stream->NotificationLock, &irql);
    NTSTATUS status = stream->NotificationEvent == event ? STATUS_SUCCESS : STATUS_NOT_FOUND;
    if (NT_SUCCESS(status))
        stream->NotificationEvent = NULL;
    KeReleaseSpinLock(&stream->NotificationLock, irql);
    return status;
}

static VOID PeriodComplete(PVOID context, ULONG position)
{
    STREAM *stream = context;
    if (!stream->NotificationBytes || (position && position != stream->NotificationBytes))
        return;
    KIRQL irql;
    KeAcquireSpinLock(&stream->NotificationLock, &irql);
    if (stream->NotificationEvent)
        KeSetEvent(stream->NotificationEvent, IO_NO_INCREMENT, FALSE);
    KeReleaseSpinLock(&stream->NotificationLock, irql);
}

static VOID STDMETHODCALLTYPE GetLatency(IMiniportWaveRTStreamNotification *self, KSRTAUDIO_HWLATENCY *latency)
{
    UNREFERENCED_PARAMETER(self);
    RtlZeroMemory(latency, sizeof(*latency));
    latency->FifoSize = 0;
    J250fAudioTrace(23, 1);
}

static NTSTATUS STDMETHODCALLTYPE NoRegister(IMiniportWaveRTStreamNotification *self, KSRTAUDIO_HWREGISTER *reg)
{
    UNREFERENCED_PARAMETER(self);
    UNREFERENCED_PARAMETER(reg);
    return STATUS_NOT_SUPPORTED;
}

static IMiniportWaveRTStreamNotificationVtbl StreamTable = {
    StreamQuery, StreamAddRef, StreamRelease, SetFormat, SetState, GetPosition,
    AllocateBuffer, FreeBuffer, GetLatency, NoRegister, NoRegister,
    AllocateWithNotification, FreeBuffer, RegisterNotification, UnregisterNotification
};

static NTSTATUS STDMETHODCALLTYPE NewStream(IMiniportWaveRT *self, PMINIPORTWAVERTSTREAM *result,
    PPORTWAVERTSTREAM port, ULONG pin, BOOLEAN capture, PKSDATAFORMAT format)
{
    UNREFERENCED_PARAMETER(self);
    *result = NULL;
    BOOLEAN valid = !pin && !capture && ValidFormat(format);
    J250fAudioTrace(2, valid ? 1 : STATUS_NO_MATCH);
    if (!valid)
        return STATUS_NO_MATCH;
    if (_InterlockedCompareExchange(&ActiveStream, 1, 0))
        return STATUS_DEVICE_BUSY;
    STREAM *stream = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(*stream), 'StrJ');
    if (!stream) {
        _InterlockedExchange(&ActiveStream, 0);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    RtlZeroMemory(stream, sizeof(*stream));
    stream->Interface.lpVtbl = &StreamTable;
    stream->References = 1;
    stream->Port = port;
    port->lpVtbl->AddRef(port);
    KeInitializeEvent(&stream->Render.Stop, NotificationEvent, FALSE);
    KeInitializeSpinLock(&stream->NotificationLock);
    stream->Render.PeriodComplete = PeriodComplete;
    stream->Render.Context = stream;
    *result = (PMINIPORTWAVERTSTREAM)&stream->Interface;
    return STATUS_SUCCESS;
}

static ULONG STDMETHODCALLTYPE WaveRef(IMiniportWaveRT *self)
{
    UNREFERENCED_PARAMETER(self);
    return 1;
}

static ULONG STDMETHODCALLTYPE TopologyRef(IMiniportTopology *self)
{
    UNREFERENCED_PARAMETER(self);
    return 1;
}

static NTSTATUS STDMETHODCALLTYPE WaveQuery(IMiniportWaveRT *self, REFIID iid, PVOID *result)
{
    *result = NULL;
    if (!SameGuid(iid, &UnknownIid) && !SameGuid(iid, &IID_IMiniPort) &&
        !SameGuid(iid, &IID_IMiniportWaveRT))
        return STATUS_NOINTERFACE;
    *result = self;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyQuery(IMiniportTopology *self, REFIID iid, PVOID *result)
{
    *result = NULL;
    if (!SameGuid(iid, &UnknownIid) && !SameGuid(iid, &IID_IMiniPort) &&
        !SameGuid(iid, &IID_IMiniportTopology))
        return STATUS_NOINTERFACE;
    *result = self;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE WaveDescription(IMiniportWaveRT *self, PPCFILTER_DESCRIPTOR *result)
{
    UNREFERENCED_PARAMETER(self);
    *result = &WaveFilter;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyDescription(IMiniportTopology *self, PPCFILTER_DESCRIPTOR *result)
{
    UNREFERENCED_PARAMETER(self);
    *result = &TopologyFilter;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE WaveIntersection(IMiniportWaveRT *self, ULONG pin, PKSDATARANGE input,
    PKSDATARANGE matching, ULONG outputSize, PVOID output, PULONG required)
{
    J250fAudioTrace(7, input->FormatSize);
    UNREFERENCED_PARAMETER(self);
    UNREFERENCED_PARAMETER(matching);
    if (pin || !SameGuid(&input->Specifier, &WaveFormat))
        return STATUS_NOT_IMPLEMENTED;
    if (input->FormatSize < sizeof(KSDATARANGE_AUDIO))
        return STATUS_NO_MATCH;
    const KSDATARANGE_AUDIO *range = (const KSDATARANGE_AUDIO *)input;
    if (range->MaximumChannels < 2 || range->MinimumBitsPerSample > 16 ||
        range->MaximumBitsPerSample < 16 || range->MinimumSampleFrequency > 48000 ||
        range->MaximumSampleFrequency < 48000)
        return STATUS_NO_MATCH;
    *required = sizeof(KSDATAFORMAT) + sizeof(WAVEFORMATEXTENSIBLE);
    if (!outputSize)
        return STATUS_BUFFER_OVERFLOW;
    if (outputSize < *required)
        return STATUS_BUFFER_TOO_SMALL;
    PKSDATAFORMAT header = output;
    WAVEFORMATEXTENSIBLE *format = (WAVEFORMATEXTENSIBLE *)(header + 1);
    RtlZeroMemory(output, *required);
    *header = RenderRange.DataRange;
    header->FormatSize = *required;
    format->Format.wFormatTag = WAVE_FORMAT_EXTENSIBLE;
    format->Format.nChannels = 2;
    format->Format.nSamplesPerSec = 48000;
    format->Format.nAvgBytesPerSec = 192000;
    format->Format.nBlockAlign = 4;
    format->Format.wBitsPerSample = 16;
    format->Format.cbSize = 22;
    format->Samples.wValidBitsPerSample = 16;
    format->dwChannelMask = KSAUDIO_SPEAKER_STEREO;
    format->SubFormat = Pcm;
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyIntersection(IMiniportTopology *self, ULONG pin,
    PKSDATARANGE input, PKSDATARANGE matching, ULONG size, PVOID output, PULONG required)
{
    UNREFERENCED_PARAMETER(self);
    UNREFERENCED_PARAMETER(pin);
    UNREFERENCED_PARAMETER(input);
    UNREFERENCED_PARAMETER(matching);
    UNREFERENCED_PARAMETER(size);
    UNREFERENCED_PARAMETER(output);
    UNREFERENCED_PARAMETER(required);
    return STATUS_NOT_IMPLEMENTED;
}

static NTSTATUS STDMETHODCALLTYPE WaveInit(IMiniportWaveRT *self, PUNKNOWN adapter,
    PRESOURCELIST resources, PPORTWAVERT port)
{
    UNREFERENCED_PARAMETER(self);
    UNREFERENCED_PARAMETER(adapter);
    UNREFERENCED_PARAMETER(resources);
    UNREFERENCED_PARAMETER(port);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE TopologyInit(IMiniportTopology *self, PUNKNOWN adapter,
    PRESOURCELIST resources, PPORTTOPOLOGY port)
{
    UNREFERENCED_PARAMETER(self);
    UNREFERENCED_PARAMETER(adapter);
    UNREFERENCED_PARAMETER(resources);
    UNREFERENCED_PARAMETER(port);
    return STATUS_SUCCESS;
}

static NTSTATUS STDMETHODCALLTYPE DescribeDma(IMiniportWaveRT *self, PDEVICE_DESCRIPTION description)
{
    UNREFERENCED_PARAMETER(self);
    RtlZeroMemory(description, sizeof(*description));
    description->Version = DEVICE_DESCRIPTION_VERSION;
    description->Master = TRUE;
    description->ScatterGather = TRUE;
    description->Dma32BitAddresses = TRUE;
    description->InterfaceType = Internal;
    description->MaximumLength = 192000;
    return STATUS_SUCCESS;
}

static IMiniportWaveRTVtbl WaveTable = {
    WaveQuery, WaveRef, WaveRef, WaveDescription, WaveIntersection, WaveInit, NewStream, DescribeDma
};
static IMiniportTopologyVtbl TopologyTable = {
    TopologyQuery, TopologyRef, TopologyRef, TopologyDescription, TopologyIntersection, TopologyInit
};
static IMiniportWaveRT WaveMiniport = {&WaveTable};
static IMiniportTopology TopologyMiniport = {&TopologyTable};

static NTSTATUS RegisterPort(PDEVICE_OBJECT device, PIRP irp, PRESOURCELIST resources,
    const GUID *classId, PUNKNOWN miniport, PCWSTR name, PPORT *port)
{
    NTSTATUS status = PcNewPort(port, classId);
    if (!NT_SUCCESS(status))
        return status;
    status = (*port)->lpVtbl->Init(*port, device, irp, miniport, NULL, resources);
    if (NT_SUCCESS(status))
        status = PcRegisterSubdevice(device, (PWSTR)name, (PUNKNOWN)*port);
    return status;
}

static NTSTATUS NTAPI StartDevice(PDEVICE_OBJECT device, PIRP irp, PRESOURCELIST resources)
{
    J250fAudioTrace(21, 0x00100000);
    PPORT wave = NULL, topology = NULL;
    NTSTATUS status = RegisterPort(device, irp, resources, &CLSID_PortTopology,
                                  (PUNKNOWN)&TopologyMiniport, L"Topology", &topology);
    if (NT_SUCCESS(status))
        status = RegisterPort(device, irp, resources, &CLSID_PortWaveRT,
                              (PUNKNOWN)&WaveMiniport, L"Wave", &wave);
    if (NT_SUCCESS(status))
        status = PcRegisterPhysicalConnection(device, (PUNKNOWN)wave, 1, (PUNKNOWN)topology, 0);
    if (wave)
        wave->lpVtbl->Release(wave);
    if (topology)
        topology->lpVtbl->Release(topology);
    return status;
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    return PcAddAdapterDevice(driver, pdo, StartDevice, 2, 0);
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    return PcInitializeAdapterDriver(driver, registry, AddDevice);
}
