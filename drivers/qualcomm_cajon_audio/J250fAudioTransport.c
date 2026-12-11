/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <wdm.h>
#include "q6_pcm.h"
#include "cajon_speaker.h"

_Static_assert(sizeof(IO_STACK_LOCATION) == 0x28, "Windows RT ARM32 IRP stack ABI");

#define SMEM_BASE 0x86300000U
#define SMEM_BYTES 0x100000U
#define TOC_OFFSET (SMEM_BYTES - 4096U)
#define ADSP_DOORBELL 0x0B011008U
#define PCM_ADDRESS 0xD8042000U
#define PCM_PAGE_SIZE 4096U
#define CODEC_DIGITAL 0x0C0F0000U
#define CODEC_MUX 0x0C051000U
#define SPMI_MAP 0x0200F800U

typedef struct {
    volatile UCHAR *digital;
    volatile UCHAR *spmi[2][2];
} CODEC;

typedef struct {
    ULONG Offset;
    ULONG Size;
} ITEM;

typedef struct {
    PDEVICE_OBJECT Lower;
    volatile UCHAR *Smem;
    volatile ULONG *Doorbell;
    volatile UCHAR *Channel;
    volatile UCHAR *Fifo;
    ULONG FifoSize;
    BOOLEAN Opened;
} AUDIO_DEVICE;

static ULONG Read32(volatile UCHAR *address)
{
    return *(volatile ULONG *)address;
}

static USHORT Read16(volatile UCHAR *address)
{
    return *(volatile USHORT *)address;
}

static VOID Write32(volatile UCHAR *address, ULONG value)
{
    *(volatile ULONG *)address = value;
}

static volatile UCHAR *Map(ULONG address, ULONG size)
{
    PHYSICAL_ADDRESS physical;
    physical.QuadPart = address;
    return MmMapIoSpace(physical, size, MmNonCached);
}

static bool CodecTransfer(CODEC *codec, uint16_t reg, uint8_t *value, bool write)
{
    if (reg >= 0x200) {
        volatile UCHAR *address = codec->digital + reg - 0x200;
        if (write)
            Write32(address, *value);
        else
            *value = (uint8_t)Read32(address);
        return true;
    }
    volatile UCHAR *base = codec->spmi[reg >> 8][write];
    if (write)
        Write32(base + 16, *value);
    Write32(base + 4, 0);
    Write32(base, (write ? 0 : 1U << 27) | ((reg & 255U) << 4));
    for (ULONG i = 0; i < 4096; ++i) {
        ULONG status = Read32(base + 8);
        if (!status)
            continue;
        if (status != 1)
            return false;
        if (!write)
            *value = (uint8_t)Read32(base + 24);
        return true;
    }
    return false;
}

static bool CodecRead(void *context, uint16_t reg, uint8_t *value)
{
    return CodecTransfer(context, reg, value, false);
}

static bool CodecWrite(void *context, uint16_t reg, uint8_t value)
{
    return CodecTransfer(context, reg, &value, true);
}

static void CodecDelay(void *context, unsigned microseconds)
{
    UNREFERENCED_PARAMETER(context);
    LARGE_INTEGER delay;
    delay.QuadPart = -(LONGLONG)microseconds * 10;
    KeDelayExecutionThread(KernelMode, FALSE, &delay);
}

static BOOLEAN MapCodec(CODEC *codec)
{
    volatile UCHAR *table = Map(SPMI_MAP, 1024);
    if (!table)
        return FALSE;
    for (ULONG channel = 0; channel < 256; ++channel) {
        ULONG peripheral = (Read32(table + channel * 4) >> 8) & 0xFFF;
        if (peripheral != 0x1F0 && peripheral != 0x1F1)
            continue;
        ULONG index = peripheral - 0x1F0;
        if (!codec->spmi[index][0]) {
            codec->spmi[index][0] = Map(0x02C00000U + channel * 0x8000U, 32);
            codec->spmi[index][1] = Map(0x02400000U + channel * 0x8000U, 32);
        }
    }
    MmUnmapIoSpace((PVOID)table, 1024);
    codec->digital = Map(CODEC_DIGITAL, 1024);
    return codec->digital && codec->spmi[0][0] && codec->spmi[0][1] &&
           codec->spmi[1][0] && codec->spmi[1][1];
}

static VOID UnmapCodec(CODEC *codec)
{
    for (ULONG i = 0; i < 2; ++i)
        for (ULONG j = 0; j < 2; ++j)
            if (codec->spmi[i][j])
                MmUnmapIoSpace((PVOID)codec->spmi[i][j], 32);
    if (codec->digital)
        MmUnmapIoSpace((PVOID)codec->digital, 1024);
}

static VOID Notify(AUDIO_DEVICE *audio)
{
    __builtin_arm_dmb(0xf);
    *audio->Doorbell = 0x100;
    __builtin_arm_dmb(0xf);
}

static VOID SetState(AUDIO_DEVICE *audio, ULONG state)
{
    volatile UCHAR *local = audio->Channel;
    local[4] = local[5] = local[6] = (UCHAR)(state == 2);
    Write32(local, state);
    local[10] = 1;
    Notify(audio);
}

static NTSTATUS FindChannel(AUDIO_DEVICE *audio, ITEM items[512])
{
    static const CHAR name[] = "apr_audio_svc";
    static const ULONG ids[][3] = {{13, 14, 338}, {266, 138, 202}};
    volatile UCHAR *toc = audio->Smem + TOC_OFFSET;
    ULONG count = Read32(toc + 8);

    if (Read32(toc) != 0x434f5424 || Read32(toc + 4) != 1 || count > 84)
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    for (ULONG i = 0; i < count; ++i) {
        volatile UCHAR *entry = toc + 32 + i * 48;
        ULONG offset = Read32(entry), size = Read32(entry + 4);
        USHORT a = Read16(entry + 12), b = Read16(entry + 14);
        if (!((a == 0 && b == 2) || (a == 2 && b == 0) || (a == 0xfffe && b == 0xfffe)))
            continue;
        if (offset < 0x2000 || offset > TOC_OFFSET || size < 32 || size > TOC_OFFSET - offset)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        volatile UCHAR *part = audio->Smem + offset;
        ULONG end = Read32(part + 12);
        if (Read32(part) != 0x54525024 || Read32(part + 8) != size || end < 32 || end > size)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        for (ULONG cursor = 32; cursor < end;) {
            if (end - cursor < 16 || Read16(part + cursor) != 0xa5a5)
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            ULONG id = Read16(part + cursor + 2), length = Read32(part + cursor + 4);
            ULONG padding = Read16(part + cursor + 8), gap = Read16(part + cursor + 10);
            cursor += 16;
            if (gap > end - cursor || length > end - cursor - gap || padding > length)
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            cursor += gap;
            if (id < 512) {
                items[id].Offset = offset + cursor;
                items[id].Size = length - padding;
            }
            cursor += length;
        }
    }

    for (ULONG i = 0; i < RTL_NUMBER_OF(ids); ++i) {
        ITEM table = items[ids[i][0]];
        if (table.Size > 2048 || table.Size % 32)
            return STATUS_DEVICE_CONFIGURATION_ERROR;
        for (ULONG offset = 0; offset < table.Size; offset += 32) {
            volatile UCHAR *entry = audio->Smem + table.Offset + offset;
            if (Read32(entry + 24) != 0x201 || !Read32(entry + 28))
                continue;
            ULONG n = 0;
            while (n < sizeof(name) && entry[n] == (UCHAR)name[n])
                ++n;
            if (n != sizeof(name))
                continue;
            ULONG id = Read32(entry + 20);
            if (id >= 64)
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            ITEM channel = items[ids[i][1] + id], fifo = items[ids[i][2] + id];
            if (channel.Size != 40 || fifo.Size < 128 || (fifo.Size & (fifo.Size - 1)) ||
                ((channel.Offset | fifo.Offset) & 3))
                return STATUS_DEVICE_CONFIGURATION_ERROR;
            audio->Channel = audio->Smem + channel.Offset;
            audio->Fifo = audio->Smem + fifo.Offset;
            audio->FifoSize = fifo.Size / 2;
            return STATUS_SUCCESS;
        }
    }
    return STATUS_DEVICE_NOT_READY;
}

static NTSTATUS OpenChannel(AUDIO_DEVICE *audio)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    volatile UCHAR *local = audio->Channel, *remote = local + 20;
    ULONG remoteState = Read32(remote);
    if (Read32(local) != 0 || (remoteState != 1 && remoteState != 4))
        return STATUS_DEVICE_BUSY;
    audio->Opened = TRUE;
    Write32(local + 16, 0);
    Write32(remote + 12, 0);
    SetState(audio, 1);
    for (ULONG i = 0; i < 250 && Read32(remote) != 2; ++i)
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    if (Read32(remote) != 2)
        return STATUS_IO_TIMEOUT;
    SetState(audio, 2);
    if (Read32(local + 12) || Read32(remote + 16))
        return STATUS_DEVICE_PROTOCOL_ERROR;
    return STATUS_SUCCESS;
}

static ULONG PacketWord(const UCHAR *buffer)
{
    return (ULONG)buffer[0] | (ULONG)buffer[1] << 8 |
           (ULONG)buffer[2] << 16 | (ULONG)buffer[3] << 24;
}

static NTSTATUS Exchange(AUDIO_DEVICE *audio, const UCHAR *request, ULONG length,
                         ULONG expected, UCHAR reply[128], ULONG *replySize, ULONG *payload)
{
    LARGE_INTEGER delay;
    delay.QuadPart = -10000;
    volatile UCHAR *local = audio->Channel, *remote = local + 20;
    volatile UCHAR *receive = audio->Fifo + audio->FifoSize;
    ULONG ring = audio->FifoSize, head = Read32(local + 16), tail = Read32(local + 12);
    ULONG mask = ring - 1;
    if (head >= ring || tail >= ring)
        return STATUS_DEVICE_PROTOCOL_ERROR;
    if (((tail - head - 1) & mask) < length + 20)
        return STATUS_DEVICE_BUSY;
    for (ULONG i = 0; i < 20 + length; ++i) {
        UCHAR value = i == 0 ? (UCHAR)length : 0;
        if (i >= 20)
            value = request[i - 20];
        audio->Fifo[(head + i) & mask] = value;
    }
    __builtin_arm_dmb(0xf);
    Write32(local + 16, (head + 20 + length) & mask);
    local[8] = 1;
    Notify(audio);

    for (ULONG i = 0; i < 500; ++i) {
        ULONG end = Read32(remote + 16);
        __builtin_arm_dmb(0xf);
        tail = Read32(remote + 12);
        if (end >= ring || tail >= ring)
            return STATUS_DEVICE_PROTOCOL_ERROR;
        ULONG available = (end - tail) & mask;
        if (available >= 20) {
            UCHAR prefix[4];
            for (ULONG j = 0; j < sizeof(prefix); ++j)
                prefix[j] = receive[(tail + j) & mask];
            ULONG size = PacketWord(prefix);
            if (size < 20 || size > 128)
                return STATUS_DEVICE_PROTOCOL_ERROR;
            if (available >= 20 + size) {
                for (ULONG j = 0; j < size; ++j)
                    reply[j] = receive[(tail + 20 + j) & mask];
                Write32(remote + 12, (tail + 20 + size) & mask);
                local[9] = 1;
                Notify(audio);
                ULONG offset = ((reply[0] >> 4) & 15) * 4;
                if (offset < 20 || offset > size ||
                    ((ULONG)reply[2] | (ULONG)reply[3] << 8) != size)
                    return STATUS_DEVICE_PROTOCOL_ERROR;
                if (reply[4] != request[8] || reply[5] != 4 ||
                    reply[8] != request[4] || reply[9] != 5 ||
                    PacketWord(reply + 12) != PacketWord(request + 12))
                    continue;
                ULONG opcode = PacketWord(reply + 16);
                if (opcode == 0x110E8) {
                    if (size - offset < 8)
                        return STATUS_DEVICE_PROTOCOL_ERROR;
                    if (PacketWord(reply + offset) != PacketWord(request + 16))
                        continue;
                    if (PacketWord(reply + offset + 4))
                        return STATUS_DEVICE_PROTOCOL_ERROR;
                }
                if (opcode == expected) {
                    *replySize = size;
                    *payload = offset;
                    return STATUS_SUCCESS;
                }
                continue;
            }
        }
        KeDelayExecutionThread(KernelMode, FALSE, &delay);
    }
    return STATUS_IO_TIMEOUT;
}

static NTSTATUS QueryDsp(AUDIO_DEVICE *audio)
{
    UCHAR request[Q6_CORE_QUERY_SIZE], reply[128];
    ULONG size, payload;
    NTSTATUS status = OpenChannel(audio);
    if (!NT_SUCCESS(status))
        return status;
    q6_core_query(request, 0);
    status = Exchange(audio, request, sizeof(request), 0x1290D, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        return status;
    bool ready;
    if (!q6_core_ready(reply, size, 0, &ready))
        return STATUS_DEVICE_PROTOCOL_ERROR;
    return ready ? STATUS_SUCCESS : STATUS_DEVICE_NOT_READY;
}

static NTSTATUS ValidatePlayback(AUDIO_DEVICE *audio)
{
    UCHAR request[Q6_MI2S_CONFIG_SIZE], reply[128];
    ULONG size, payload, token = 1, map = 0;
    USHORT endpoint = 0xFFFF;
    BOOLEAN stream = FALSE, clock = FALSE, port = FALSE, codecClock = FALSE, pinsSet = FALSE;
    CODEC codec = {0};
    CajonSpeaker speaker = {&codec, CodecRead, CodecWrite, CodecDelay, {0}, 0};
    volatile UCHAR *mux = NULL, *tlmm = NULL;
    ULONG savedPins[6], savedMux[2];
    PHYSICAL_ADDRESS address;
    address.QuadPart = PCM_ADDRESS;
    PVOID buffer = MmMapIoSpace(address, PCM_PAGE_SIZE, MmNonCached);
    if (!buffer)
        return STATUS_INSUFFICIENT_RESOURCES;
    RtlZeroMemory(buffer, PCM_PAGE_SIZE);
    __builtin_arm_dmb(0xf);

    q6_pcm_open(request, 1, 1, token++);
    NTSTATUS status = Exchange(audio, request, Q6_PCM_OPEN_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    stream = TRUE;
    q6_pcm_format(request, 1, 1, token++);
    status = Exchange(audio, request, Q6_PCM_FORMAT_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    q6_mi2s_clock(request, token++, true);
    status = Exchange(audio, request, Q6_MI2S_CLOCK_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    clock = TRUE;
    q6_codec_clock(request, token++, true);
    status = Exchange(audio, request, Q6_MI2S_CLOCK_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    codecClock = TRUE;
    mux = Map(CODEC_MUX, 8);
    tlmm = Map(0x01045000, 0x6000);
    if (!mux || !tlmm || !MapCodec(&codec)) {
        status = STATUS_INSUFFICIENT_RESOURCES;
        goto cleanup;
    }
    savedMux[0] = Read32(mux);
    savedMux[1] = Read32(mux + 4);
    Write32(mux, savedMux[0] | 0x200000);
    Write32(mux + 4, savedMux[1] | 0x10000);
    for (ULONG pin = 0; pin < 6; ++pin) {
        volatile UCHAR *config = tlmm + pin * 4096;
        savedPins[pin] = Read32(config);
        Write32(config, (savedPins[pin] & ~0x3FFU) | (pin < 4 ? 0xC9 : 0xC5));
    }
    pinsSet = TRUE;
    q6_mi2s_config(request, token++);
    status = Exchange(audio, request, Q6_MI2S_CONFIG_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    q6_mi2s_control(request, token++, true);
    status = Exchange(audio, request, Q6_MI2S_CONTROL_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    port = TRUE;
    q6_speaker_open(request, token++);
    status = Exchange(audio, request, Q6_SPEAKER_OPEN_SIZE, 0x10329, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    if (size - payload < 8 || PacketWord(reply + payload) ||
        (endpoint = (USHORT)PacketWord(reply + payload + 4)) == 0xFFFF) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto cleanup;
    }
    q6_speaker_route(request, token++, 1, endpoint);
    status = Exchange(audio, request, Q6_SPEAKER_ROUTE_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    q6_pcm_map(request, token++, PCM_ADDRESS, PCM_PAGE_SIZE);
    status = Exchange(audio, request, Q6_PCM_MAP_SIZE, 0x10D93, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    if (size - payload < 4 || !(map = PacketWord(reply + payload))) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto cleanup;
    }
    q6_pcm_run(request, 1, 1, token++);
    status = Exchange(audio, request, Q6_PCM_RUN_SIZE, 0x110E8, reply, &size, &payload);
    if (!NT_SUCCESS(status))
        goto cleanup;
    if (!cajon_speaker_enable(&speaker)) {
        status = STATUS_DEVICE_PROTOCOL_ERROR;
        goto cleanup;
    }
    // Quiet, fixed-frequency startup test. One 20 ms buffer at 400 Hz.
    volatile SHORT *samples = buffer;
    ULONG phase = 0;
    for (ULONG frame = 0; frame < 960; ++frame) {
        LONG triangle = phase < 60 ? (LONG)phase : 120 - (LONG)phase;
        SHORT sample = (SHORT)((triangle - 30) * 55);
        samples[frame * 2] = samples[frame * 2 + 1] = sample;
        if (++phase == 120)
            phase = 0;
    }
    __builtin_arm_dmb(0xf);
    for (ULONG period = 0; period < 50; ++period) {
        q6_pcm_write(request, 1, 1, token++, PCM_ADDRESS, map, 3840);
        status = Exchange(audio, request, Q6_PCM_WRITE_SIZE, 0x10D99, reply, &size, &payload);
        if (!NT_SUCCESS(status))
            goto cleanup;
        if (size - payload < 16 || PacketWord(reply + payload) != PCM_ADDRESS ||
            PacketWord(reply + payload + 4) || PacketWord(reply + payload + 8) != map ||
            PacketWord(reply + payload + 12)) {
            status = STATUS_DEVICE_PROTOCOL_ERROR;
            goto cleanup;
        }
    }

cleanup:
    if (speaker.applied && !cajon_speaker_disable(&speaker) && NT_SUCCESS(status))
        status = STATUS_DEVICE_PROTOCOL_ERROR;
    if (stream) {
        q6_pcm_close(request, token++, 1, 1);
        Exchange(audio, request, Q6_PCM_CLOSE_SIZE, 0x110E8, reply, &size, &payload);
    }
    if (endpoint != 0xFFFF) {
        q6_speaker_close(request, token++, endpoint);
        Exchange(audio, request, Q6_PCM_CLOSE_SIZE, 0x110E8, reply, &size, &payload);
    }
    if (port) {
        q6_mi2s_control(request, token++, false);
        Exchange(audio, request, Q6_MI2S_CONTROL_SIZE, 0x110E8, reply, &size, &payload);
    }
    if (map) {
        q6_pcm_unmap(request, token++, map);
        Exchange(audio, request, Q6_PCM_UNMAP_SIZE, 0x110E8, reply, &size, &payload);
    }
    UnmapCodec(&codec);
    if (pinsSet) {
        for (ULONG pin = 0; pin < 6; ++pin)
            Write32(tlmm + pin * 4096, savedPins[pin]);
        Write32(mux, savedMux[0]);
        Write32(mux + 4, savedMux[1]);
    }
    if (tlmm)
        MmUnmapIoSpace((PVOID)tlmm, 0x6000);
    if (mux)
        MmUnmapIoSpace((PVOID)mux, 8);
    if (codecClock) {
        q6_codec_clock(request, token++, false);
        Exchange(audio, request, Q6_MI2S_CLOCK_SIZE, 0x110E8, reply, &size, &payload);
    }
    if (clock) {
        q6_mi2s_clock(request, token, false);
        Exchange(audio, request, Q6_MI2S_CLOCK_SIZE, 0x110E8, reply, &size, &payload);
    }
    MmUnmapIoSpace(buffer, PCM_PAGE_SIZE);
    return status;
}

static BOOLEAN HasResources(PCM_RESOURCE_LIST resources)
{
    BOOLEAN smem = FALSE, doorbell = FALSE;
    if (!resources)
        return FALSE;
    PCM_FULL_RESOURCE_DESCRIPTOR group = resources->List;
    for (ULONG i = 0; i < resources->Count; ++i) {
        PCM_PARTIAL_RESOURCE_LIST partial = &group->PartialResourceList;
        PCM_PARTIAL_RESOURCE_DESCRIPTOR item = partial->PartialDescriptors;
        for (ULONG j = 0; j < partial->Count; ++j, ++item) {
            if (item->Type != CmResourceTypeMemory)
                continue;
            if (item->u.Memory.Start.QuadPart == SMEM_BASE && item->u.Memory.Length == SMEM_BYTES)
                smem = TRUE;
            if (item->u.Memory.Start.QuadPart == ADSP_DOORBELL && item->u.Memory.Length == sizeof(ULONG))
                doorbell = TRUE;
        }
        group = (PCM_FULL_RESOURCE_DESCRIPTOR)item;
    }
    return smem && doorbell;
}

static NTSTATUS Start(AUDIO_DEVICE *audio, PCM_RESOURCE_LIST resources)
{
    if (!HasResources(resources))
        return STATUS_DEVICE_CONFIGURATION_ERROR;
    PHYSICAL_ADDRESS address;
    address.QuadPart = SMEM_BASE;
    audio->Smem = MmMapIoSpace(address, SMEM_BYTES, MmNonCached);
    address.QuadPart = ADSP_DOORBELL;
    audio->Doorbell = MmMapIoSpace(address, sizeof(ULONG), MmNonCached);
    NTSTATUS status = STATUS_INSUFFICIENT_RESOURCES;
    if (audio->Smem && audio->Doorbell) {
        ITEM *items = ExAllocatePoolWithTag(NonPagedPoolNx, sizeof(ITEM) * 512, 'AudJ');
        if (items) {
            RtlZeroMemory(items, sizeof(ITEM) * 512);
            status = FindChannel(audio, items);
            ExFreePoolWithTag(items, 'AudJ');
            if (NT_SUCCESS(status))
                status = QueryDsp(audio);
            if (NT_SUCCESS(status))
                status = ValidatePlayback(audio);
        }
    }
    if (audio->Opened) {
        SetState(audio, 0);
        audio->Opened = FALSE;
    }
    if (audio->Doorbell) {
        MmUnmapIoSpace((PVOID)audio->Doorbell, sizeof(ULONG));
        audio->Doorbell = NULL;
    }
    if (audio->Smem) {
        MmUnmapIoSpace((PVOID)audio->Smem, SMEM_BYTES);
        audio->Smem = NULL;
    }
    return status;
}

static NTSTATUS Complete(PIRP irp, NTSTATUS status, ULONG bytes)
{
    irp->IoStatus.Status = status;
    irp->IoStatus.Information = bytes;
    IoCompleteRequest(irp, IO_NO_INCREMENT);
    return status;
}

static NTSTATUS NTAPI Pnp(PDEVICE_OBJECT device, PIRP irp)
{
    AUDIO_DEVICE *audio = device->DeviceExtension;
    PIO_STACK_LOCATION stack = IoGetCurrentIrpStackLocation(irp);
    if (stack->MinorFunction == IRP_MN_START_DEVICE) {
        if (!IoForwardIrpSynchronously(audio->Lower, irp))
            return Complete(irp, STATUS_UNSUCCESSFUL, 0);
        NTSTATUS status = irp->IoStatus.Status;
        if (NT_SUCCESS(status))
            status = Start(audio, stack->Parameters.StartDevice.AllocatedResourcesTranslated);
        return Complete(irp, status, 0);
    }
    if (stack->MinorFunction == IRP_MN_REMOVE_DEVICE) {
        PDEVICE_OBJECT lower = audio->Lower;
        IoSkipCurrentIrpStackLocation(irp);
        NTSTATUS status = IoCallDriver(lower, irp);
        IoDetachDevice(lower);
        IoDeleteDevice(device);
        return status;
    }
    IoSkipCurrentIrpStackLocation(irp);
    return IoCallDriver(audio->Lower, irp);
}

static NTSTATUS NTAPI Power(PDEVICE_OBJECT device, PIRP irp)
{
    AUDIO_DEVICE *audio = device->DeviceExtension;
    IoSkipCurrentIrpStackLocation(irp);
    return PoCallDriver(audio->Lower, irp);
}

static VOID NTAPI Unload(PDRIVER_OBJECT driver)
{
    UNREFERENCED_PARAMETER(driver);
}

static NTSTATUS NTAPI AddDevice(PDRIVER_OBJECT driver, PDEVICE_OBJECT pdo)
{
    PDEVICE_OBJECT device;
    NTSTATUS status = IoCreateDevice(driver, sizeof(AUDIO_DEVICE), NULL,
                                     FILE_DEVICE_UNKNOWN, FILE_DEVICE_SECURE_OPEN, FALSE, &device);
    if (!NT_SUCCESS(status))
        return status;
    AUDIO_DEVICE *audio = device->DeviceExtension;
    audio->Lower = IoAttachDeviceToDeviceStack(device, pdo);
    if (!audio->Lower) {
        IoDeleteDevice(device);
        return STATUS_NO_SUCH_DEVICE;
    }
    device->Flags |= audio->Lower->Flags & DO_POWER_PAGABLE;
    device->Flags &= ~DO_DEVICE_INITIALIZING;
    return STATUS_SUCCESS;
}

NTSTATUS NTAPI DriverEntry(PDRIVER_OBJECT driver, PUNICODE_STRING registry)
{
    UNREFERENCED_PARAMETER(registry);
    driver->DriverExtension->AddDevice = AddDevice;
    driver->DriverUnload = Unload;
    driver->MajorFunction[IRP_MJ_PNP] = Pnp;
    driver->MajorFunction[IRP_MJ_POWER] = Power;
    return STATUS_SUCCESS;
}
