/* SPDX-License-Identifier: MIT
 * D3D9 UMD transport and resource implementation for Windows RT 8.1.
 * The DLL deliberately does not advertise a D3D feature level: the complete
 * shader/state/draw implementation is a separate integration requirement.
 */
#include "j250_umd.h"
#include <string.h>
#if J250_ENABLE_SHADER_COMPILER
#include "j250_shader.h"
#endif

#define MAX_DIMENSION 4096u
#define MAX_ALLOCATION_BYTES 0x08000000u
#define MAX_RESOURCES 128u
#define ROW_ALIGNMENT J250_RENDER_ROW_ALIGNMENT
#define PAGE_BYTES 4096u
#define RESOURCE_FLAGS_SUPPORTED 0x011b08cfu

_Static_assert(sizeof(void *) == 4u, "Windows RT ARM32 ABI required");
_Static_assert(sizeof(struct j250_render_resource_desc) == 64u, "resource ABI");
_Static_assert(sizeof(struct j250_render_adapter_info) == 32u, "adapter ABI");

typedef struct UMD_ADAPTER UMD_ADAPTER;
typedef struct UMD_DEVICE UMD_DEVICE;
typedef struct UMD_RESOURCE UMD_RESOURCE;

typedef struct UMD_SUBRESOURCE {
    UINT Width, Height, Offset, Pitch, Bytes;
    BYTE *SystemMemory;
} UMD_SUBRESOURCE;

struct UMD_ADAPTER {
    UMD_ADAPTER *Next;
    HANDLE RuntimeHandle;
    D3DDDI_ADAPTERCALLBACKS Callbacks;
    struct j250_render_adapter_info Info;
    UINT ActiveCalls, DeviceCount;
};

struct UMD_RESOURCE {
    UMD_RESOURCE *Next;
    HANDLE RuntimeHandle;
    D3DKMT_HANDLE Allocation, KernelResource;
    struct j250_render_resource_desc Desc;
    D3DDDIFORMAT Format;
    UINT Flags, SubresourceCount, AllocationBytes;
    BOOL SystemMemory, Locked, NotifyOnly, Orphan;
    UINT LockedSubresource;
    BYTE *LockedBase;
    UMD_SUBRESOURCE Sub[J250_RENDER_MAX_SUBRESOURCES];
};

struct UMD_DEVICE {
    UMD_DEVICE *Next;
    UMD_ADAPTER *Adapter;
    HANDLE RuntimeHandle, Context;
    D3DDDI_DEVICECALLBACKS Callbacks;
    CRITICAL_SECTION Lock;
    UINT ActiveCalls, ResourceCount;
    BOOL InOperation, Closing, Dead;
    HRESULT SubmissionFailure;
    UMD_RESOURCE *Resources;
    BYTE *CommandBuffer;
    UINT CommandBufferBytes;
    D3DDDI_ALLOCATIONLIST *AllocationList;
    UINT AllocationListCount;
    struct j250_render_command Commands[J250_RENDER_MAX_COMMANDS];
#if J250_ENABLE_SHADER_COMPILER
    J250_UMD_SHADER_STATE *Shaders;
#endif
};

/* Registry lookups compare opaque values before dereferencing. The registry
 * lock is never held while invoking a runtime callback. Device critical
 * sections serialize state; recursive entry is explicitly rejected. */
static SRWLOCK RegistryLock = SRWLOCK_INIT;
static UMD_ADAPTER *Adapters;
static UMD_DEVICE *Devices;

static void *allocate_bytes(SIZE_T bytes)
{
    return HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, bytes);
}

static void release_bytes(void *p)
{
    if (p) (void)HeapFree(GetProcessHeap(), 0u, p);
}

static UMD_ADAPTER *adapter_acquire(HANDLE handle)
{
    UMD_ADAPTER *a;
    AcquireSRWLockExclusive(&RegistryLock);
    for (a = Adapters; a && (HANDLE)a != handle; a = a->Next) { }
    if (a) ++a->ActiveCalls;
    ReleaseSRWLockExclusive(&RegistryLock);
    return a;
}

static void adapter_release(UMD_ADAPTER *a)
{
    AcquireSRWLockExclusive(&RegistryLock);
    --a->ActiveCalls;
    ReleaseSRWLockExclusive(&RegistryLock);
}

static UMD_DEVICE *device_acquire(HANDLE handle)
{
    UMD_DEVICE *d;
    AcquireSRWLockExclusive(&RegistryLock);
    for (d = Devices; d && (HANDLE)d != handle; d = d->Next) { }
    if (d && d->Closing) d = NULL;
    if (d) ++d->ActiveCalls;
    ReleaseSRWLockExclusive(&RegistryLock);
    if (!d) return NULL;
    EnterCriticalSection(&d->Lock);
    if (d->InOperation) {
        LeaveCriticalSection(&d->Lock);
        AcquireSRWLockExclusive(&RegistryLock);
        --d->ActiveCalls;
        ReleaseSRWLockExclusive(&RegistryLock);
        return NULL;
    }
    d->InOperation = TRUE;
    return d;
}

static HRESULT device_release(UMD_DEVICE *d, HRESULT status)
{
    BOOL dead;
    d->InOperation = FALSE;
    LeaveCriticalSection(&d->Lock);
    AcquireSRWLockExclusive(&RegistryLock);
    --d->ActiveCalls;
    dead = d->Dead && !d->ActiveCalls;
    ReleaseSRWLockExclusive(&RegistryLock);
    if (dead) {
        DeleteCriticalSection(&d->Lock);
        release_bytes(d);
    }
    return status;
}

#if J250_ENABLE_SHADER_COMPILER
#include "j250_shader_ddi.inc"
#endif

static UMD_RESOURCE *resource_find(UMD_DEVICE *d, HANDLE handle)
{
    UMD_RESOURCE *r;
    for (r = d->Resources; r; r = r->Next)
        if ((HANDLE)r == handle && !r->Orphan) return r;
    return NULL;
}

static UINT pixel_bytes(UINT format)
{
    if (format >= J250_RENDER_FORMAT_BGRA8 && format <= J250_RENDER_FORMAT_D24S8) return 4u;
    if (format == J250_RENDER_FORMAT_R16) return 2u;
    if (format == J250_RENDER_FORMAT_R32) return 4u;
    return 0u;
}

static D3DDDIFORMAT windows_format(UINT format)
{
    switch (format) {
    case J250_RENDER_FORMAT_BGRA8: return D3DDDIFMT_A8R8G8B8;
    case J250_RENDER_FORMAT_BGRX8: return D3DDDIFMT_X8R8G8B8;
    case J250_RENDER_FORMAT_RGBA8: return D3DDDIFMT_A8B8G8R8;
    case J250_RENDER_FORMAT_RGBX8: return D3DDDIFMT_X8B8G8R8;
    case J250_RENDER_FORMAT_D24S8: return D3DDDIFMT_D24S8;
    default: return D3DDDIFMT_UNKNOWN;
    }
}

static UINT wire_format(D3DDDIFORMAT format)
{
    UINT f;
    for (f = J250_RENDER_FORMAT_BGRA8; f <= J250_RENDER_FORMAT_D24S8; ++f)
        if (windows_format(f) == format) return f;
    return J250_RENDER_FORMAT_RAW;
}

/* Mirrors the version-1 KMD linear layout. No user-provided pitch or offset
 * is sent to the KMD. Tests cross-check all returned lock offsets/pitches. */
static HRESULT make_layout(UMD_RESOURCE *r)
{
    const struct j250_render_resource_desc *x = &r->Desc;
    UINT i, face, level, width, height, largest, max_levels = 1u, bpp;
    UINT64 end = 0u;
    if (x->size != sizeof(*x) || x->version != J250_RENDER_ABI_VERSION ||
        !x->bind_flags || (x->bind_flags & ~255u)) return E_INVALIDARG;
    for (i = 0u; i < 6u; ++i) if (x->reserved[i]) return E_INVALIDARG;
    if (x->kind == J250_RENDER_BUFFER) {
        if (x->format || !x->byte_length || x->byte_length > MAX_ALLOCATION_BYTES ||
            x->width || x->height || x->levels || x->array_size ||
            (x->bind_flags & (J250_RENDER_BIND_RENDER_TARGET | J250_RENDER_BIND_DEPTH_STENCIL)))
            return E_INVALIDARG;
        r->SubresourceCount = 1u;
        r->Sub[0].Width = r->Sub[0].Pitch = r->Sub[0].Bytes = x->byte_length;
        r->Sub[0].Height = 1u;
        end = x->byte_length;
    } else {
        bpp = pixel_bytes(x->format);
        if (x->kind != J250_RENDER_TEXTURE2D || !bpp ||
            windows_format(x->format) == D3DDDIFMT_UNKNOWN || x->byte_length ||
            !x->width || !x->height || x->width > MAX_DIMENSION || x->height > MAX_DIMENSION ||
            !x->levels || x->levels > J250_RENDER_MAX_LEVELS ||
            !x->array_size || x->array_size > J250_RENDER_MAX_ARRAY_SIZE ||
            x->levels * x->array_size > J250_RENDER_MAX_SUBRESOURCES ||
            (x->bind_flags & (J250_RENDER_BIND_VERTEX_BUFFER | J250_RENDER_BIND_INDEX_BUFFER |
                             J250_RENDER_BIND_CONSTANT_BUFFER))) return E_INVALIDARG;
        if (x->format == J250_RENDER_FORMAT_D24S8) {
            if (x->bind_flags & J250_RENDER_BIND_RENDER_TARGET) return E_INVALIDARG;
        } else if (x->bind_flags & J250_RENDER_BIND_DEPTH_STENCIL) return E_INVALIDARG;
        largest = x->width > x->height ? x->width : x->height;
        while (largest > 1u) { largest >>= 1u; ++max_levels; }
        if (x->levels > max_levels) return E_INVALIDARG;
        for (face = 0u; face < x->array_size; ++face) {
            width = x->width; height = x->height;
            for (level = 0u; level < x->levels; ++level) {
                UMD_SUBRESOURCE *s = &r->Sub[r->SubresourceCount++];
                UINT pitch = (width * bpp + ROW_ALIGNMENT - 1u) & ~(ROW_ALIGNMENT - 1u);
                UINT64 bytes = (UINT64)pitch * height;
                end = (end + ROW_ALIGNMENT - 1u) & ~(UINT64)(ROW_ALIGNMENT - 1u);
                if (end + bytes > MAX_ALLOCATION_BYTES) return E_OUTOFMEMORY;
                s->Width = width; s->Height = height;
                s->Offset = (UINT)end; s->Pitch = pitch; s->Bytes = (UINT)bytes;
                end += bytes;
                if (width > 1u) width >>= 1u;
                if (height > 1u) height >>= 1u;
            }
        }
    }
    end = (end + PAGE_BYTES - 1u) & ~(UINT64)(PAGE_BYTES - 1u);
    if (end > MAX_ALLOCATION_BYTES) return E_OUTOFMEMORY;
    r->AllocationBytes = (UINT)end;
    return S_OK;
}

static BOOL rect_valid(const RECT *rect, const UMD_SUBRESOURCE *s)
{
    return rect->left >= 0 && rect->top >= 0 && rect->right > rect->left &&
           rect->bottom > rect->top && (UINT)rect->right <= s->Width &&
           (UINT)rect->bottom <= s->Height;
}

static BOOL range_valid(UINT offset, UINT size, UINT bytes)
{
    return size && offset <= bytes && size <= bytes - offset;
}

static BOOL ranges_overlap(UINT a, UINT b, UINT bytes)
{
    return a < b + bytes && b < a + bytes;
}

static BOOL command_memory_valid(void *command, UINT bytes,
                                 D3DDDI_ALLOCATIONLIST *allocations, UINT count)
{
    return command && !((ULONG_PTR)command & 3u) && bytes >= 96u &&
           allocations && !((ULONG_PTR)allocations & 3u) && count >= 2u;
}

static HRESULT submit(UMD_DEVICE *d, UMD_RESOURCE *src, UMD_RESOURCE *dst, UINT commands)
{
    D3DDDICB_RENDER call;
    struct j250_render_batch_header header;
    UINT bytes = sizeof(header) + commands * J250_RENDER_COMMAND_BYTES;
    UINT allocations = src && src->Allocation != dst->Allocation ? 2u : 1u;
    HRESULT status;
    if (FAILED(d->SubmissionFailure)) return d->SubmissionFailure;
    if (!commands || commands > J250_RENDER_MAX_COMMANDS ||
        commands > d->Adapter->Info.max_commands || d->CommandBufferBytes < bytes ||
        d->AllocationListCount < allocations) return E_OUTOFMEMORY;
    memset(&header, 0, sizeof(header));
    header.magic = J250_RENDER_USER_BATCH_MAGIC;
    header.version = J250_RENDER_USER_ABI_VERSION;
    header.total_bytes = bytes; header.command_count = commands;
    memcpy(d->CommandBuffer, &header, sizeof(header));
    memcpy(d->CommandBuffer + sizeof(header), d->Commands, commands * J250_RENDER_COMMAND_BYTES);
    memset(d->AllocationList, 0, allocations * sizeof(*d->AllocationList));
    if (allocations == 2u) {
        d->AllocationList[0].hAllocation = src->Allocation;
        d->AllocationList[1].hAllocation = dst->Allocation;
        d->AllocationList[1].WriteOperation = 1u;
    } else {
        d->AllocationList[0].hAllocation = dst->Allocation;
        d->AllocationList[0].WriteOperation = 1u;
    }
    memset(&call, 0, sizeof(call));
    call.CommandLength = bytes;
    call.NumAllocations = allocations;
    call.hContext = d->Context;
    /* The OS supplies ownership and residency through its allocation list.
     * User-mode supplies no physical addresses or input patch locations. */
    status = d->Callbacks.pfnRenderCb(d->RuntimeHandle, &call);
    if (FAILED(status)) {
        /* Do not retry an ambiguously submitted batch or reuse its buffer. */
        d->SubmissionFailure = status;
        return status;
    }
    if (!command_memory_valid(call.pNewCommandBuffer, call.NewCommandBufferSize,
                              call.pNewAllocationList, call.NewAllocationListSize)) {
        d->SubmissionFailure = E_FAIL;
        return E_FAIL;
    }
    d->CommandBuffer = call.pNewCommandBuffer;
    d->CommandBufferBytes = call.NewCommandBufferSize;
    d->AllocationList = call.pNewAllocationList;
    d->AllocationListCount = call.NewAllocationListSize;
    return S_OK;
}

static HRESULT resource_lock(UMD_DEVICE *d, UMD_RESOURCE *r, UINT sub,
                             BOOL read_only, BOOL write_only, BOOL do_not_wait, BOOL notify)
{
    D3DDDICB_LOCK call;
    HRESULT status;
    if (r->Locked) return D3DDDIERR_WASSTILLDRAWING;
    if (sub >= r->SubresourceCount || (notify && !r->SystemMemory)) return E_INVALIDARG;
    if (FAILED(d->SubmissionFailure)) return d->SubmissionFailure;
    if (r->SystemMemory) {
        r->LockedBase = r->Sub[sub].SystemMemory;
    } else {
        memset(&call, 0, sizeof(call));
        call.hAllocation = r->Allocation;
        call.Flags.LockEntire = 1u;
        call.Flags.ReadOnly = read_only != FALSE;
        call.Flags.WriteOnly = write_only != FALSE;
        call.Flags.DonotWait = do_not_wait != FALSE;
        /* Conservative synchronization honors NoOverwrite/Discard without
         * exposing untracked renamed allocations or ignoring GPU hazards. */
        status = d->Callbacks.pfnLockCb(d->RuntimeHandle, &call);
        if (FAILED(status)) return status;
        if (call.hAllocation) r->Allocation = call.hAllocation;
        r->LockedBase = call.pData;
    }
    r->Locked = TRUE; r->LockedSubresource = sub; r->NotifyOnly = notify;
    if (!r->LockedBase || (!r->SystemMemory &&
        (UINT64)(ULONG_PTR)r->LockedBase + r->AllocationBytes > 0x100000000ull))
        return E_FAIL; /* retain the lock for cleanup */
    return S_OK;
}

static HRESULT resource_unlock(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_UNLOCK call;
    HRESULT status;
    if (!r->Locked) return E_INVALIDARG;
    if (!r->SystemMemory) {
        memset(&call, 0, sizeof(call));
        call.NumAllocations = 1u; call.phAllocations = &r->Allocation;
        status = d->Callbacks.pfnUnlockCb(d->RuntimeHandle, &call);
        if (FAILED(status)) return status;
    }
    r->Locked = FALSE; r->LockedBase = NULL; r->NotifyOnly = FALSE;
    return S_OK;
}

static BYTE *subresource_pointer(UMD_RESOURCE *r, UINT sub)
{
    return r->LockedBase + (r->SystemMemory ? 0u : r->Sub[sub].Offset);
}

static HRESULT resource_dispose(UMD_DEVICE *d, UMD_RESOURCE *r)
{
    D3DDDICB_DEALLOCATE call;
    UMD_RESOURCE **link;
    HRESULT status;
    if (r->Locked) {
        status = resource_unlock(d, r);
        if (FAILED(status)) return status;
    }
    if (!r->SystemMemory) {
        memset(&call, 0, sizeof(call));
        call.hResource = r->RuntimeHandle;
        status = d->Callbacks.pfnDeallocateCb(d->RuntimeHandle, &call);
        if (FAILED(status)) return status;
    }
    for (link = &d->Resources; *link && *link != r; link = &(*link)->Next) { }
    if (*link) *link = r->Next;
    --d->ResourceCount;
    release_bytes(r);
    return S_OK;
}

static HRESULT make_resource(UMD_DEVICE *d, D3DDDIARG_CREATERESOURCE *args)
{
    UMD_RESOURCE *r;
    D3DDDICB_ALLOCATE call;
    D3DDDI_ALLOCATIONINFO info;
    HRESULT status;
    UINT i, binding = J250_RENDER_BIND_COPY_SOURCE | J250_RENDER_BIND_COPY_DESTINATION;
    BOOL buffer;
    if (FAILED(d->SubmissionFailure)) return d->SubmissionFailure;
    if (!args || !args->hResource || !args->pSurfList || !args->SurfCount ||
        args->SurfCount > J250_RENDER_MAX_SUBRESOURCES ||
        (args->Flags.Value & ~RESOURCE_FLAGS_SUPPORTED) ||
        (args->Rotation != 0 && args->Rotation != D3DDDI_ROTATION_IDENTITY) ||
        args->MultisampleType != D3DDDIMULTISAMPLE_NONE || args->MultisampleQuality ||
        (args->Pool != D3DDDIPOOL_SYSTEMMEM && args->Pool != D3DDDIPOOL_VIDEOMEMORY &&
         args->Pool != D3DDDIPOOL_LOCALVIDMEM && args->Pool != D3DDDIPOOL_NONLOCALVIDMEM &&
         args->Pool != D3DDDIPOOL_STAGINGMEM)) return E_INVALIDARG;
    if (d->ResourceCount >= MAX_RESOURCES) return E_OUTOFMEMORY;
    buffer = args->Flags.VertexBuffer || args->Flags.IndexBuffer;
    if ((args->Flags.VertexBuffer && args->Flags.IndexBuffer) ||
        (buffer && (args->Flags.Texture || args->Flags.CubeMap || args->Flags.RenderTarget || args->Flags.ZBuffer)) ||
        (args->Flags.RenderTarget && args->Flags.ZBuffer) ||
        (args->Pool == D3DDDIPOOL_SYSTEMMEM && args->Flags.SharedResource)) return E_INVALIDARG;
    r = allocate_bytes(sizeof(*r));
    if (!r) return E_OUTOFMEMORY;
    r->RuntimeHandle = args->hResource; r->Format = args->Format;
    r->Flags = args->Flags.Value;
    r->SystemMemory = args->Pool == D3DDDIPOOL_SYSTEMMEM;
    r->Desc.size = sizeof(r->Desc); r->Desc.version = J250_RENDER_ABI_VERSION;
    if (buffer) {
        if (args->SurfCount != 1u || args->MipLevels > 1u ||
            (args->Flags.VertexBuffer && args->Format != D3DDDIFMT_VERTEXDATA) ||
            (args->Flags.IndexBuffer && args->Format != D3DDDIFMT_INDEX16 && args->Format != D3DDDIFMT_INDEX32)) {
            status = E_INVALIDARG; goto fail;
        }
        r->Desc.kind = J250_RENDER_BUFFER;
        r->Desc.byte_length = args->pSurfList[0].Width;
        binding |= args->Flags.VertexBuffer ? J250_RENDER_BIND_VERTEX_BUFFER : J250_RENDER_BIND_INDEX_BUFFER;
    } else {
        r->Desc.kind = J250_RENDER_TEXTURE2D;
        r->Desc.format = wire_format(args->Format);
        r->Desc.width = args->pSurfList[0].Width;
        r->Desc.height = args->pSurfList[0].Height;
        r->Desc.levels = args->MipLevels ? args->MipLevels : 1u;
        r->Desc.array_size = args->Flags.CubeMap ? 6u : 1u;
        if ((!args->Flags.Texture && !args->Flags.CubeMap && r->Desc.levels != 1u) ||
            (args->Flags.CubeMap && r->Desc.width != r->Desc.height)) {
            status = E_INVALIDARG; goto fail;
        }
        if (args->Flags.Texture || args->Flags.CubeMap) binding |= J250_RENDER_BIND_SHADER_RESOURCE;
        if (args->Flags.RenderTarget) binding |= J250_RENDER_BIND_RENDER_TARGET;
        if (args->Flags.ZBuffer) binding |= J250_RENDER_BIND_DEPTH_STENCIL;
    }
    r->Desc.bind_flags = binding;
    status = make_layout(r);
    if (FAILED(status)) goto fail;
    if (r->SubresourceCount != args->SurfCount) { status = E_INVALIDARG; goto fail; }
    for (i = 0u; i < r->SubresourceCount; ++i) {
        const D3DDDI_SURFACEINFO *given = &args->pSurfList[i];
        UMD_SUBRESOURCE *s = &r->Sub[i];
        if (given->Width != s->Width || (!buffer && given->Height != s->Height) ||
            given->Depth > 1u || (buffer && given->Height > 1u)) {
            status = E_INVALIDARG; goto fail;
        }
        if (r->SystemMemory) {
            UINT row = buffer ? s->Width : s->Width * pixel_bytes(r->Desc.format);
            UINT pitch = buffer ? row : given->SysMemPitch;
            UINT64 length = (UINT64)pitch * (s->Height - 1u) + row;
            if (!given->pSysMem || pitch < row || length > MAX_ALLOCATION_BYTES ||
                (UINT64)(ULONG_PTR)given->pSysMem + length > 0x100000000ull) {
                status = E_INVALIDARG; goto fail;
            }
            s->SystemMemory = (BYTE *)given->pSysMem;
            s->Pitch = pitch; s->Bytes = (UINT)length;
        } else if (given->pSysMem) { status = E_INVALIDARG; goto fail; }
    }
    if (!r->SystemMemory) {
        memset(&info, 0, sizeof(info)); memset(&call, 0, sizeof(call));
        info.pPrivateDriverData = &r->Desc;
        info.PrivateDriverDataSize = sizeof(r->Desc);
        call.hResource = r->RuntimeHandle; call.NumAllocations = 1u; call.pAllocationInfo = &info;
        status = d->Callbacks.pfnAllocateCb(d->RuntimeHandle, &call);
        if (FAILED(status)) goto fail;
        r->Allocation = info.hAllocation; r->KernelResource = call.hKMResource;
        if (!r->Allocation) {
            /* Retain failed cleanup as an internal orphan, never a published
             * successful resource. DestroyDevice can retry deallocation. */
            r->Orphan = TRUE; r->Next = d->Resources; d->Resources = r; ++d->ResourceCount;
            (void)resource_dispose(d, r);
            return E_FAIL;
        }
    }
    r->Next = d->Resources; d->Resources = r; ++d->ResourceCount;
    args->hResource = r;
    return S_OK;
fail:
    release_bytes(r);
    return status;
}

static HRESULT APIENTRY create_resource(HANDLE handle, D3DDDIARG_CREATERESOURCE *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    if (!d) return E_INVALIDARG;
    return device_release(d, make_resource(d, args));
}

static HRESULT APIENTRY create_resource2(HANDLE handle, D3DDDIARG_CREATERESOURCE2 *args)
{
    D3DDDIARG_CREATERESOURCE old;
    HRESULT status;
    if (!args || args->Flags2.Value) return D3DDDIERR_NOTAVAILABLE;
    memset(&old, 0, sizeof(old));
    old.Format = args->Format; old.Pool = args->Pool;
    old.MultisampleType = args->MultisampleType; old.MultisampleQuality = args->MultisampleQuality;
    old.pSurfList = args->pSurfList; old.SurfCount = args->SurfCount; old.MipLevels = args->MipLevels;
    old.Fvf = args->Fvf; old.VidPnSourceId = args->VidPnSourceId; old.RefreshRate = args->RefreshRate;
    old.hResource = args->hResource; old.Flags = args->Flags; old.Rotation = args->Rotation;
    status = create_resource(handle, &old);
    if (SUCCEEDED(status)) args->hResource = old.hResource;
    return status;
}

static HRESULT APIENTRY open_resource(HANDLE handle, D3DDDIARG_OPENRESOURCE *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *r;
    HRESULT status;
    if (!d) return E_INVALIDARG;
    if (FAILED(d->SubmissionFailure)) return device_release(d, d->SubmissionFailure);
    if (!args || !args->hResource || !args->hKMResource || args->NumAllocations != 1u ||
        !args->pOpenAllocationInfo || !args->pOpenAllocationInfo[0].hAllocation ||
        !args->pOpenAllocationInfo[0].pPrivateDriverData ||
        args->pOpenAllocationInfo[0].PrivateDriverDataSize != sizeof(r->Desc) ||
        args->PrivateDriverDataSize || args->Flags.Value ||
        (args->Rotation != 0 && args->Rotation != D3DDDI_ROTATION_IDENTITY))
        return device_release(d, E_INVALIDARG);
    if (d->ResourceCount >= MAX_RESOURCES) return device_release(d, E_OUTOFMEMORY);
    r = allocate_bytes(sizeof(*r));
    if (!r) return device_release(d, E_OUTOFMEMORY);
    memcpy(&r->Desc, args->pOpenAllocationInfo[0].pPrivateDriverData, sizeof(r->Desc));
    status = make_layout(r);
    if (FAILED(status)) { release_bytes(r); return device_release(d, status); }
    r->Format = windows_format(r->Desc.format);
    r->RuntimeHandle = args->hResource; r->KernelResource = args->hKMResource;
    r->Allocation = args->pOpenAllocationInfo[0].hAllocation;
    r->Next = d->Resources; d->Resources = r; ++d->ResourceCount;
    args->hResource = r;
    return device_release(d, S_OK);
}

static HRESULT APIENTRY destroy_resource(HANDLE handle, HANDLE resource)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *r;
    if (!d) return E_INVALIDARG;
    r = resource_find(d, resource);
    return device_release(d, r ? resource_dispose(d, r) : E_INVALIDARG);
}

static HRESULT APIENTRY lock_resource(HANDLE handle, D3DDDIARG_LOCK *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *r;
    UMD_SUBRESOURCE *s;
    UINT offset = 0u;
    HRESULT status;
    if (!d) return E_INVALIDARG;
    if (!args || !(r = resource_find(d, args->hResource)) ||
        args->SubResourceIndex >= r->SubresourceCount || (args->Flags.Value & ~0x2bfu) ||
        (args->Flags.ReadOnly && args->Flags.WriteOnly) ||
        (args->Flags.NoOverwrite && args->Flags.Discard) ||
        (args->Flags.ReadOnly && (args->Flags.NoOverwrite || args->Flags.Discard)) ||
        (args->Flags.AreaValid && args->Flags.RangeValid) ||
        (args->Flags.ReadOnly && (r->Flags & 0x40u)) ||
        ((r->Flags & 0x80u) != 0u)) return device_release(d, E_INVALIDARG);
    s = &r->Sub[args->SubResourceIndex];
    if (r->Desc.kind == J250_RENDER_BUFFER) {
        if (args->Flags.AreaValid || (args->Flags.RangeValid &&
            !range_valid(args->Range.Offset, args->Range.Size, r->Desc.byte_length)))
            return device_release(d, E_INVALIDARG);
        if (args->Flags.RangeValid) offset = args->Range.Offset;
    } else {
        if (args->Flags.RangeValid || (args->Flags.AreaValid && !rect_valid(&args->Area, s)))
            return device_release(d, E_INVALIDARG);
        if (args->Flags.AreaValid)
            offset = (UINT)args->Area.top * s->Pitch + (UINT)args->Area.left * pixel_bytes(r->Desc.format);
    }
    args->pSurfData = NULL; args->Pitch = 0u; args->SlicePitch = 0u;
    status = resource_lock(d, r, args->SubResourceIndex, args->Flags.ReadOnly,
                           args->Flags.WriteOnly, args->Flags.DoNotWait, args->Flags.NotifyOnly);
    if (SUCCEEDED(status)) {
        args->pSurfData = subresource_pointer(r, args->SubResourceIndex) + offset;
        args->Pitch = s->Pitch; args->SlicePitch = s->Bytes;
    }
    return device_release(d, status);
}

static HRESULT APIENTRY unlock_resource(HANDLE handle, const D3DDDIARG_UNLOCK *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *r;
    if (!d) return E_INVALIDARG;
    if (!args || !(r = resource_find(d, args->hResource)) || !r->Locked ||
        args->SubResourceIndex != r->LockedSubresource || (args->Flags.Value & ~1u) ||
        (args->Flags.NotifyOnly != 0u) != (r->NotifyOnly != FALSE))
        return device_release(d, E_INVALIDARG);
    return device_release(d, resource_unlock(d, r));
}

static HRESULT cpu_copy(UMD_DEVICE *d, UMD_RESOURCE *src, UINT src_sub, UINT sx, UINT sy,
                        UMD_RESOURCE *dst, UINT dst_sub, UINT dx, UINT dy, UINT width, UINT height)
{
    HRESULT status, cleanup;
    UINT bpp = src->Desc.kind == J250_RENDER_BUFFER ? 1u : pixel_bytes(src->Desc.format);
    UINT y;
    BYTE *s, *t;
    if (src == dst) return D3DDDIERR_NOTAVAILABLE;
    status = resource_lock(d, src, src_sub, TRUE, FALSE, FALSE, FALSE);
    if (FAILED(status)) return status;
    status = resource_lock(d, dst, dst_sub, FALSE, TRUE, FALSE, FALSE);
    if (SUCCEEDED(status)) {
        s = subresource_pointer(src, src_sub) + sy * src->Sub[src_sub].Pitch + sx * bpp;
        t = subresource_pointer(dst, dst_sub) + dy * dst->Sub[dst_sub].Pitch + dx * bpp;
        for (y = 0u; y < height; ++y)
            memmove(t + y * dst->Sub[dst_sub].Pitch, s + y * src->Sub[src_sub].Pitch, width * bpp);
        status = resource_unlock(d, dst);
    }
    cleanup = resource_unlock(d, src);
    return FAILED(status) ? status : cleanup;
}

static HRESULT buffer_copy(UMD_DEVICE *d, const D3DDDIARG_BUFFERBLT *args)
{
    UMD_RESOURCE *src, *dst;
    struct j250_render_command *cmd = &d->Commands[0];
    if (!args || !(src = resource_find(d, args->hSrcResource)) ||
        !(dst = resource_find(d, args->hDstResource)) || src->Locked || dst->Locked ||
        src->Desc.kind != J250_RENDER_BUFFER || dst->Desc.kind != J250_RENDER_BUFFER ||
        !range_valid(args->SrcRange.Offset, args->SrcRange.Size, src->Desc.byte_length) ||
        !range_valid(args->Offset, args->SrcRange.Size, dst->Desc.byte_length)) return E_INVALIDARG;
    if ((src == dst || (!src->SystemMemory && !dst->SystemMemory && src->Allocation == dst->Allocation)) &&
        ranges_overlap(args->SrcRange.Offset, args->Offset, args->SrcRange.Size)) return E_INVALIDARG;
    if (src->SystemMemory || dst->SystemMemory)
        return cpu_copy(d, src, 0u, args->SrcRange.Offset, 0u, dst, 0u, args->Offset, 0u, args->SrcRange.Size, 1u);
    memset(cmd, 0, sizeof(*cmd));
    cmd->word[0] = J250_RENDER_COPY_BUFFER; cmd->word[1] = sizeof(*cmd);
    cmd->word[2] = 0u; cmd->word[3] = src->Allocation == dst->Allocation ? 0u : 1u;
    cmd->word[4] = args->SrcRange.Offset; cmd->word[5] = args->Offset; cmd->word[6] = args->SrcRange.Size;
    return submit(d, src, dst, 1u);
}

static HRESULT APIENTRY buffer_blt(HANDLE handle, const D3DDDIARG_BUFFERBLT *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    if (!d) return E_INVALIDARG;
    return device_release(d, buffer_copy(d, args));
}

static HRESULT APIENTRY buffer_blt1(HANDLE handle, const D3DDDIARG_BUFFERBLT1 *args)
{
    D3DDDIARG_BUFFERBLT old;
    if (!args || args->CopyFlags) return D3DDDIERR_NOTAVAILABLE;
    old.hDstResource = args->hDstResource; old.hSrcResource = args->hSrcResource;
    old.Offset = args->Offset; old.SrcRange = args->SrcRange;
    return buffer_blt(handle, &old);
}

static HRESULT texture_copy_validate(UMD_RESOURCE *src, UINT src_sub, const RECT *sr,
                                     UMD_RESOURCE *dst, UINT dst_sub, const RECT *dr)
{
    if (!src || !dst || src->Locked || dst->Locked || src->Desc.kind != J250_RENDER_TEXTURE2D ||
        dst->Desc.kind != J250_RENDER_TEXTURE2D || src->Desc.format != dst->Desc.format ||
        src_sub >= src->SubresourceCount || dst_sub >= dst->SubresourceCount ||
        !rect_valid(sr, &src->Sub[src_sub]) || !rect_valid(dr, &dst->Sub[dst_sub])) return E_INVALIDARG;
    if (sr->right - sr->left != dr->right - dr->left ||
        sr->bottom - sr->top != dr->bottom - dr->top) return D3DDDIERR_NOTAVAILABLE;
    if ((src == dst || (!src->SystemMemory && !dst->SystemMemory && src->Allocation == dst->Allocation)) &&
        src_sub == dst_sub && sr->left < dr->right && dr->left < sr->right &&
        sr->top < dr->bottom && dr->top < sr->bottom) return E_INVALIDARG;
    return S_OK;
}

static void texture_command(struct j250_render_command *cmd, UMD_RESOURCE *src, UINT src_sub,
                             const RECT *sr, UMD_RESOURCE *dst, UINT dst_sub, const RECT *dr)
{
    memset(cmd, 0, sizeof(*cmd));
    cmd->word[0] = J250_RENDER_COPY_TEXTURE2D; cmd->word[1] = sizeof(*cmd);
    cmd->word[2] = 0u; cmd->word[3] = src->Allocation == dst->Allocation ? 0u : 1u;
    cmd->word[4] = src_sub; cmd->word[5] = dst_sub;
    cmd->word[6] = (UINT)sr->left; cmd->word[7] = (UINT)sr->top;
    cmd->word[8] = (UINT)dr->left; cmd->word[9] = (UINT)dr->top;
    cmd->word[10] = (UINT)(sr->right - sr->left); cmd->word[11] = (UINT)(sr->bottom - sr->top);
}

static HRESULT APIENTRY blt(HANDLE handle, const D3DDDIARG_BLT *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *src, *dst;
    HRESULT status;
    if (!d) return E_INVALIDARG;
    if (!args) return device_release(d, E_INVALIDARG);
    /* Equal-size point copies only; no implied filtering, mirroring, color
     * conversion, DWM presentation, or synchronization-flag emulation. */
    if (args->Flags.Value & ~1u) return device_release(d, D3DDDIERR_NOTAVAILABLE);
    src = resource_find(d, args->hSrcResource); dst = resource_find(d, args->hDstResource);
    status = texture_copy_validate(src, args->SrcSubResourceIndex, &args->SrcRect,
                                   dst, args->DstSubResourceIndex, &args->DstRect);
    if (FAILED(status)) return device_release(d, status);
    if (src->SystemMemory || dst->SystemMemory)
        status = cpu_copy(d, src, args->SrcSubResourceIndex, (UINT)args->SrcRect.left, (UINT)args->SrcRect.top,
                          dst, args->DstSubResourceIndex, (UINT)args->DstRect.left, (UINT)args->DstRect.top,
                          (UINT)(args->SrcRect.right - args->SrcRect.left),
                          (UINT)(args->SrcRect.bottom - args->SrcRect.top));
    else {
        texture_command(&d->Commands[0], src, args->SrcSubResourceIndex, &args->SrcRect,
                         dst, args->DstSubResourceIndex, &args->DstRect);
        status = submit(d, src, dst, 1u);
    }
    return device_release(d, status);
}

static HRESULT APIENTRY texture_blt(HANDLE handle, const D3DDDIARG_TEXBLT *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *src, *dst;
    UINT first = 0u, levels, i, src_base, dst_base;
    HRESULT status;
    RECT sr, dr;
    if (!d) return E_INVALIDARG;
    if (!args || !(src = resource_find(d, args->hSrcResource)) ||
        !(dst = resource_find(d, args->hDstResource)) || src->Desc.kind != J250_RENDER_TEXTURE2D ||
        dst->Desc.kind != J250_RENDER_TEXTURE2D || args->CubeMapFace >= src->Desc.array_size ||
        args->CubeMapFace >= dst->Desc.array_size) return device_release(d, E_INVALIDARG);
    /* Full-chain UpdateTexture is implemented, including different top mip
     * dimensions. Partial multi-level dirty rectangles are not guessed. */
    if (args->DstPoint.x || args->DstPoint.y || args->SrcRect.left || args->SrcRect.top ||
        (UINT)args->SrcRect.right != src->Desc.width || (UINT)args->SrcRect.bottom != src->Desc.height)
        return device_release(d, D3DDDIERR_NOTAVAILABLE);
    while (first < src->Desc.levels &&
           (src->Sub[first].Width != dst->Desc.width || src->Sub[first].Height != dst->Desc.height)) ++first;
    if (first == src->Desc.levels) return device_release(d, E_INVALIDARG);
    levels = src->Desc.levels - first;
    if (levels > dst->Desc.levels) levels = dst->Desc.levels;
    src_base = args->CubeMapFace * src->Desc.levels + first;
    dst_base = args->CubeMapFace * dst->Desc.levels;
    for (i = 0u; i < levels; ++i) {
        sr.left = sr.top = dr.left = dr.top = 0;
        sr.right = dr.right = (LONG)src->Sub[src_base + i].Width;
        sr.bottom = dr.bottom = (LONG)src->Sub[src_base + i].Height;
        status = texture_copy_validate(src, src_base + i, &sr, dst, dst_base + i, &dr);
        if (FAILED(status)) return device_release(d, status);
        texture_command(&d->Commands[i], src, src_base + i, &sr, dst, dst_base + i, &dr);
    }
    if (!src->SystemMemory && !dst->SystemMemory) status = submit(d, src, dst, levels);
    else {
        status = S_OK;
        for (i = 0u; i < levels && SUCCEEDED(status); ++i)
            status = cpu_copy(d, src, src_base + i, 0u, 0u, dst, dst_base + i, 0u, 0u,
                              src->Sub[src_base + i].Width, src->Sub[src_base + i].Height);
    }
    return device_release(d, status);
}

static HRESULT APIENTRY texture_blt1(HANDLE handle, const D3DDDIARG_TEXBLT1 *args)
{
    D3DDDIARG_TEXBLT old;
    if (!args || args->CopyFlags) return D3DDDIERR_NOTAVAILABLE;
    old.hDstResource = args->hDstResource; old.hSrcResource = args->hSrcResource;
    old.CubeMapFace = args->CubeMapFace; old.DstPoint = args->DstPoint; old.SrcRect = args->SrcRect;
    return texture_blt(handle, &old);
}

static HRESULT APIENTRY color_fill(HANDLE handle, const D3DDDIARG_COLORFILL *args)
{
    UMD_DEVICE *d = device_acquire(handle);
    UMD_RESOURCE *r;
    struct j250_render_command *cmd;
    UINT value, x, y;
    HRESULT status;
    if (!d) return E_INVALIDARG;
    if (!args || !(r = resource_find(d, args->hResource)) || r->Locked ||
        r->Desc.kind != J250_RENDER_TEXTURE2D || args->SubResourceIndex >= r->SubresourceCount ||
        !rect_valid(&args->DstRect, &r->Sub[args->SubResourceIndex])) return device_release(d, E_INVALIDARG);
    if (args->Flags.Value || r->Desc.format < J250_RENDER_FORMAT_BGRA8 ||
        r->Desc.format > J250_RENDER_FORMAT_RGBX8) return device_release(d, D3DDDIERR_NOTAVAILABLE);
    value = args->Color;
    if (r->Desc.format == J250_RENDER_FORMAT_RGBA8 || r->Desc.format == J250_RENDER_FORMAT_RGBX8)
        value = (value & 0xff00ff00u) | ((value & 255u) << 16u) | ((value >> 16u) & 255u);
    if (r->Desc.format == J250_RENDER_FORMAT_BGRX8 || r->Desc.format == J250_RENDER_FORMAT_RGBX8)
        value |= 0xff000000u;
    if (r->SystemMemory) {
        status = resource_lock(d, r, args->SubResourceIndex, FALSE, TRUE, FALSE, FALSE);
        if (SUCCEEDED(status)) {
            for (y = (UINT)args->DstRect.top; y < (UINT)args->DstRect.bottom; ++y) {
                BYTE *row = subresource_pointer(r, args->SubResourceIndex) + y * r->Sub[args->SubResourceIndex].Pitch;
                for (x = (UINT)args->DstRect.left; x < (UINT)args->DstRect.right; ++x)
                    memcpy(row + x * 4u, &value, sizeof(value));
            }
            status = resource_unlock(d, r);
        }
    } else {
        cmd = &d->Commands[0]; memset(cmd, 0, sizeof(*cmd));
        cmd->word[0] = J250_RENDER_CLEAR_TEXTURE2D; cmd->word[1] = sizeof(*cmd);
        cmd->word[2] = 0u; cmd->word[3] = args->SubResourceIndex;
        cmd->word[4] = (UINT)args->DstRect.left; cmd->word[5] = (UINT)args->DstRect.top;
        cmd->word[6] = (UINT)(args->DstRect.right - args->DstRect.left);
        cmd->word[7] = (UINT)(args->DstRect.bottom - args->DstRect.top); cmd->word[8] = value;
        status = submit(d, NULL, r, 1u);
    }
    return device_release(d, status);
}

static HRESULT APIENTRY flush(HANDLE handle)
{
    UMD_DEVICE *d = device_acquire(handle);
    if (!d) return E_INVALIDARG;
    /* Every supported operation submits immediately; there is no pending
     * user-mode batch. Flush is not an invented GPU-completion fence. */
    return device_release(d, d->SubmissionFailure);
}

static HRESULT APIENTRY flush1(HANDLE handle, UINT flags)
{
    if (flags) return D3DDDIERR_NOTAVAILABLE;
    return flush(handle);
}

static HRESULT APIENTRY destroy_device(HANDLE handle)
{
    UMD_DEVICE *d = device_acquire(handle), **link;
    D3DDDICB_DESTROYCONTEXT call;
    HRESULT status;
    if (!d) return E_INVALIDARG;
    AcquireSRWLockExclusive(&RegistryLock);
    if (d->ActiveCalls != 1u) {
        ReleaseSRWLockExclusive(&RegistryLock);
        return device_release(d, D3DDDIERR_WASSTILLDRAWING);
    }
    d->Closing = TRUE;
    ReleaseSRWLockExclusive(&RegistryLock);
    while (d->Resources) {
        status = resource_dispose(d, d->Resources);
        if (FAILED(status)) goto fail;
    }
    call.hContext = d->Context;
    status = d->Callbacks.pfnDestroyContextCb(d->RuntimeHandle, &call);
    if (FAILED(status)) goto fail;
#if J250_ENABLE_SHADER_COMPILER
    J250UmdShadersDestroy(d->Shaders); d->Shaders = NULL;
#endif
    AcquireSRWLockExclusive(&RegistryLock);
    for (link = &Devices; *link && *link != d; link = &(*link)->Next) { }
    if (*link) *link = d->Next;
    --d->Adapter->DeviceCount; d->Dead = TRUE;
    ReleaseSRWLockExclusive(&RegistryLock);
    return device_release(d, S_OK);
fail:
    AcquireSRWLockExclusive(&RegistryLock);
    d->Closing = FALSE;
    ReleaseSRWLockExclusive(&RegistryLock);
    return device_release(d, status);
}

static void device_functions(D3DDDI_DEVICEFUNCS *f)
{
    memset(f, 0, sizeof(*f));
    f->pfnCreateResource = create_resource;
    f->pfnCreateResource2 = create_resource2;
    f->pfnOpenResource = open_resource;
    f->pfnDestroyResource = destroy_resource;
    f->pfnLock = lock_resource; f->pfnUnlock = unlock_resource;
    f->pfnBufBlt = buffer_blt; f->pfnBufBlt1 = buffer_blt1;
    f->pfnBlt = blt; f->pfnTexBlt = texture_blt; f->pfnTexBlt1 = texture_blt1;
    f->pfnColorFill = color_fill;
    f->pfnFlush = flush; f->pfnFlush1 = flush1;
    f->pfnDestroyDevice = destroy_device;
#if J250_ENABLE_SHADER_COMPILER
    shader_device_functions(f);
#endif
}

static HRESULT APIENTRY create_device(HANDLE handle, D3DDDIARG_CREATEDEVICE *args)
{
    UMD_ADAPTER *a = adapter_acquire(handle);
    UMD_DEVICE *d;
    D3DDDICB_CREATECONTEXT context;
    D3DDDICB_DESTROYCONTEXT cleanup;
    HRESULT status;
    if (!a) return E_INVALIDARG;
    if (!args || args->Interface != 9u || !args->hDevice || !args->pCallbacks ||
        !args->pDeviceFuncs || (args->Flags.Value & ~1u) ||
        !args->pCallbacks->pfnAllocateCb || !args->pCallbacks->pfnDeallocateCb ||
        !args->pCallbacks->pfnLockCb || !args->pCallbacks->pfnUnlockCb ||
        !args->pCallbacks->pfnRenderCb || !args->pCallbacks->pfnCreateContextCb ||
        !args->pCallbacks->pfnDestroyContextCb) {
        adapter_release(a); return E_INVALIDARG;
    }
    d = allocate_bytes(sizeof(*d));
    if (!d) { adapter_release(a); return E_OUTOFMEMORY; }
    if (!InitializeCriticalSectionEx(&d->Lock, 0u, 0u)) {
        release_bytes(d); adapter_release(a); return E_OUTOFMEMORY;
    }
    d->Adapter = a; d->RuntimeHandle = args->hDevice; d->Callbacks = *args->pCallbacks;
#if J250_ENABLE_SHADER_COMPILER
    status = J250UmdShadersCreate(&d->Shaders);
    if (FAILED(status)) goto fail;
#endif
    memset(&context, 0, sizeof(context)); context.EngineAffinity = 1u;
    status = d->Callbacks.pfnCreateContextCb(d->RuntimeHandle, &context);
    if (FAILED(status)) goto fail;
    if (!context.hContext || !command_memory_valid(context.pCommandBuffer, context.CommandBufferSize,
                                                    context.pAllocationList, context.AllocationListSize)) {
        cleanup.hContext = context.hContext;
        if (context.hContext) (void)d->Callbacks.pfnDestroyContextCb(d->RuntimeHandle, &cleanup);
        status = E_FAIL; goto fail;
    }
    d->Context = context.hContext; d->CommandBuffer = context.pCommandBuffer;
    d->CommandBufferBytes = context.CommandBufferSize;
    d->AllocationList = context.pAllocationList; d->AllocationListCount = context.AllocationListSize;
    AcquireSRWLockExclusive(&RegistryLock);
    d->Next = Devices; Devices = d; ++a->DeviceCount;
    ReleaseSRWLockExclusive(&RegistryLock);
    device_functions(args->pDeviceFuncs); args->hDevice = d;
    adapter_release(a);
    return S_OK;
fail:
#if J250_ENABLE_SHADER_COMPILER
    J250UmdShadersDestroy(d->Shaders);
#endif
    DeleteCriticalSection(&d->Lock); release_bytes(d); adapter_release(a);
    return status;
}

static HRESULT APIENTRY get_caps(HANDLE handle, const D3DDDIARG_GETCAPS *args)
{
    UMD_ADAPTER *a = adapter_acquire(handle);
    HRESULT status = D3DDDIERR_NOTAVAILABLE;
    static const FORMATOP formats[] = {
        {D3DDDIFMT_A8R8G8B8, FORMATOP_DISPLAYMODE | FORMATOP_OFFSCREENPLAIN | FORMATOP_PIXELSIZE, 0u, 0u, 32u},
        {D3DDDIFMT_X8R8G8B8, FORMATOP_DISPLAYMODE | FORMATOP_OFFSCREENPLAIN | FORMATOP_PIXELSIZE, 0u, 0u, 32u},
        {D3DDDIFMT_A8B8G8R8, FORMATOP_OFFSCREENPLAIN | FORMATOP_PIXELSIZE, 0u, 0u, 32u},
        {D3DDDIFMT_X8B8G8R8, FORMATOP_OFFSCREENPLAIN | FORMATOP_PIXELSIZE, 0u, 0u, 32u}
    };
    if (!a) return E_INVALIDARG;
    if (!args || (!args->pData && args->DataSize)) status = E_INVALIDARG;
    else if (args->Type == D3DDDICAPS_GETFORMATCOUNT || args->Type == D3DDDICAPS_GETD3DQUERYCOUNT) {
        if (!args->pData || args->DataSize != sizeof(UINT)) status = E_INVALIDARG;
        else {
            *(UINT *)args->pData = args->Type == D3DDDICAPS_GETFORMATCOUNT ? 4u : 0u;
            status = S_OK;
        }
    } else if (args->Type == D3DDDICAPS_GETFORMATDATA) {
        if (!args->pData || args->DataSize != sizeof(formats)) status = E_INVALIDARG;
        else { memcpy(args->pData, formats, sizeof(formats)); status = S_OK; }
    }
    /* GETD3D9CAPS stays NOTAVAILABLE. A partial copy/fill device must not
     * promise SM2/SM3, FL9_x, textures, MSAA, drawing, or hardware D3D. */
    adapter_release(a);
    return status;
}

static HRESULT APIENTRY close_adapter(HANDLE handle)
{
    UMD_ADAPTER *a = adapter_acquire(handle), **link;
    if (!a) return E_INVALIDARG;
    AcquireSRWLockExclusive(&RegistryLock);
    if (a->DeviceCount || a->ActiveCalls != 1u) {
        --a->ActiveCalls; ReleaseSRWLockExclusive(&RegistryLock);
        return D3DDDIERR_WASSTILLDRAWING;
    }
    for (link = &Adapters; *link && *link != a; link = &(*link)->Next) { }
    if (*link) *link = a->Next;
    ReleaseSRWLockExclusive(&RegistryLock);
    release_bytes(a);
    return S_OK;
}

HRESULT APIENTRY OpenAdapter(D3DDDIARG_OPENADAPTER *args)
{
    UMD_ADAPTER *a;
    D3DDDICB_QUERYADAPTERINFO query;
    HRESULT status;
    if (!args || args->Interface != 9u || !args->hAdapter || !args->pAdapterFuncs ||
        !args->pAdapterCallbacks || !args->pAdapterCallbacks->pfnQueryAdapterInfoCb) return E_INVALIDARG;
    a = allocate_bytes(sizeof(*a));
    if (!a) return E_OUTOFMEMORY;
    a->RuntimeHandle = args->hAdapter; a->Callbacks = *args->pAdapterCallbacks;
    memset(&query, 0, sizeof(query));
    query.pPrivateDriverData = &a->Info; query.PrivateDriverDataSize = sizeof(a->Info);
    status = a->Callbacks.pfnQueryAdapterInfoCb(a->RuntimeHandle, &query);
    if (FAILED(status)) { release_bytes(a); return status; }
    if (a->Info.size != sizeof(a->Info) || a->Info.version != J250_RENDER_USER_ABI_VERSION ||
        a->Info.magic != J250_RENDER_ADAPTER_MAGIC ||
        a->Info.command_mask != J250_RENDER_USER_COMMAND_MASK ||
        !a->Info.max_commands || a->Info.max_commands > J250_RENDER_MAX_COMMANDS ||
        a->Info.max_allocations < 2u || a->Info.max_allocations > J250_RENDER_MAX_ALLOCATION_LIST ||
        a->Info.flags || a->Info.reserved) {
        release_bytes(a); return D3DDDIERR_NOTAVAILABLE;
    }
    AcquireSRWLockExclusive(&RegistryLock);
    a->Next = Adapters; Adapters = a;
    ReleaseSRWLockExclusive(&RegistryLock);
    args->pAdapterFuncs->pfnGetCaps = get_caps;
    args->pAdapterFuncs->pfnCreateDevice = create_device;
    args->pAdapterFuncs->pfnCloseAdapter = close_adapter;
    args->DriverVersion = D3D_UMD_INTERFACE_VERSION;
    args->hAdapter = a;
    return S_OK;
}
