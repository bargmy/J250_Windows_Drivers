/* SPDX-License-Identifier: MIT
 * These tests execute the production ARM UMD and genuine DDI structures.
 * The D3D runtime/VidMm/GPU are explicit synchronous callback models, not a
 * claim that Windows or hardware executed the DLL.
 */
#include "j250_umd.h"
#include <string.h>

#define RUNTIME_ADAPTER ((HANDLE)0x1111u)
#define RUNTIME_DEVICE ((HANDLE)0x2222u)
#define RUNTIME_CONTEXT ((HANDLE)0x3333u)
#define MODEL_CAPACITY 32u
#define EXPECTED_FAILURE ((HRESULT)0x8007000eu)

static UINT Checks, CallbackFailure;
#define T(x) do { ++Checks; if (!(x)) return __LINE__; } while (0)
#define M(x) do { ++Checks; if (!(x)) { CallbackFailure = __LINE__; return E_FAIL; } } while (0)

volatile UINT J250TestHeapFailNext;

typedef struct MODEL_ALLOCATION {
    struct j250_render_resource_desc Desc;
    BYTE *Data;
    UINT Bytes, Refs, Locks;
    UINT Offset[96], Pitch[96], Width[96], Height[96];
} MODEL_ALLOCATION;

typedef struct MODEL_OWNER {
    HANDLE Runtime;
    UINT Slot;
} MODEL_OWNER;

static MODEL_ALLOCATION Allocations[MODEL_CAPACITY];
static MODEL_OWNER Owners[MODEL_CAPACITY];
static UINT CommandBuffers[2][1040];
static D3DDDI_ALLOCATIONLIST Lists[2][128];
static UINT CurrentBuffer, RenderCount, AllocateCount, DeallocateCount, LockCount, UnlockCount;
static UINT CreateContextCount, DestroyContextCount, Contexts;
static BOOL FailQuery, BadQuery, FailContext, BadContextBuffer, FailDestroyContext;
static BOOL FailAllocate, BadAllocationHandle, FailDeallocate, FailLock, FailUnlock;
static BOOL FailRender, BadNextBuffer, ReenterRender, WasStillDrawing;
static D3DDDICB_LOCK LastLock;
static D3DDDI_ADAPTERFUNCS AdapterFunctions;
static D3DDDI_DEVICEFUNCS DeviceFunctions;
static HANDLE Adapter, Device;

UINT J250UmdTestAssertions(void) { return Checks; }

static HRESULT APIENTRY query_adapter(HANDLE handle, const D3DDDICB_QUERYADAPTERINFO *args)
{
    struct j250_render_adapter_info *info;
    M(handle == RUNTIME_ADAPTER && args && args->pPrivateDriverData &&
      args->PrivateDriverDataSize == sizeof(*info));
    if (FailQuery) return EXPECTED_FAILURE;
    info = args->pPrivateDriverData;
    memset(info, 0, sizeof(*info));
    info->size = sizeof(*info); info->version = J250_RENDER_USER_ABI_VERSION;
    info->magic = BadQuery ? 0u : J250_RENDER_ADAPTER_MAGIC;
    info->command_mask = J250_RENDER_USER_COMMAND_MASK;
    info->max_commands = J250_RENDER_MAX_COMMANDS;
    info->max_allocations = J250_RENDER_MAX_ALLOCATION_LIST;
    return S_OK;
}

static HRESULT APIENTRY create_context(HANDLE handle, D3DDDICB_CREATECONTEXT *args)
{
    M(handle == RUNTIME_DEVICE && args && args->NodeOrdinal == 0u && args->EngineAffinity == 1u &&
      !args->Flags.Value && !args->pPrivateDriverData && !args->PrivateDriverDataSize);
    ++CreateContextCount;
    if (FailContext) return EXPECTED_FAILURE;
    M(!Contexts);
    Contexts = 1u; CurrentBuffer = 0u;
    args->hContext = RUNTIME_CONTEXT;
    args->pCommandBuffer = BadContextBuffer ? NULL : CommandBuffers[0];
    args->CommandBufferSize = sizeof(CommandBuffers[0]);
    args->pAllocationList = Lists[0]; args->AllocationListSize = 128u;
    return S_OK;
}

static HRESULT APIENTRY destroy_context(HANDLE handle, const D3DDDICB_DESTROYCONTEXT *args)
{
    M(handle == RUNTIME_DEVICE && args && args->hContext == RUNTIME_CONTEXT && Contexts == 1u);
    ++DestroyContextCount;
    if (FailDestroyContext) return EXPECTED_FAILURE;
    Contexts = 0u;
    return S_OK;
}

static void model_layout(MODEL_ALLOCATION *a)
{
    UINT i, face, mip, w, h, end = 0u;
    if (a->Desc.kind == J250_RENDER_BUFFER) {
        a->Width[0] = a->Pitch[0] = a->Desc.byte_length; a->Height[0] = 1u;
        a->Bytes = (a->Desc.byte_length + 4095u) & ~4095u;
        return;
    }
    for (face = 0u; face < a->Desc.array_size; ++face) {
        w = a->Desc.width; h = a->Desc.height;
        for (mip = 0u; mip < a->Desc.levels; ++mip) {
            i = face * a->Desc.levels + mip;
            a->Width[i] = w; a->Height[i] = h; a->Pitch[i] = (w * 4u + J250_RENDER_ROW_ALIGNMENT - 1u) & ~(J250_RENDER_ROW_ALIGNMENT - 1u);
            a->Offset[i] = end; end += a->Pitch[i] * h;
            if (w > 1u) w >>= 1u;
            if (h > 1u) h >>= 1u;
        }
    }
    a->Bytes = (end + 4095u) & ~4095u;
}

static HRESULT APIENTRY allocate_resource(HANDLE handle, D3DDDICB_ALLOCATE *args)
{
    MODEL_ALLOCATION *a;
    UINT i, owner;
    M(handle == RUNTIME_DEVICE && args && args->hResource && args->NumAllocations == 1u &&
      !args->PrivateDriverDataSize && !args->pPrivateDriverData && args->pAllocationInfo);
    M(args->pAllocationInfo[0].PrivateDriverDataSize == sizeof(a->Desc) &&
      args->pAllocationInfo[0].pPrivateDriverData && !args->pAllocationInfo[0].pSystemMem);
    ++AllocateCount;
    if (FailAllocate) return EXPECTED_FAILURE;
    for (i = 0u; i < MODEL_CAPACITY && Allocations[i].Refs; ++i) { }
    for (owner = 0u; owner < MODEL_CAPACITY && Owners[owner].Runtime; ++owner) { }
    M(i < MODEL_CAPACITY && owner < MODEL_CAPACITY);
    a = &Allocations[i]; memset(a, 0, sizeof(*a));
    memcpy(&a->Desc, args->pAllocationInfo[0].pPrivateDriverData, sizeof(a->Desc));
    M(a->Desc.size == 64u && a->Desc.version == J250_RENDER_ABI_VERSION);
    model_layout(a);
    a->Data = HeapAlloc(GetProcessHeap(), 0u, a->Bytes);
    if (!a->Data) return E_OUTOFMEMORY;
    memset(a->Data, 0xacu, a->Bytes); a->Refs = 1u;
    Owners[owner].Runtime = args->hResource; Owners[owner].Slot = i;
    args->hKMResource = 0x200u + i;
    args->pAllocationInfo[0].hAllocation = BadAllocationHandle ? 0u : 10u + i;
    return S_OK;
}

static HRESULT APIENTRY deallocate_resource(HANDLE handle, const D3DDDICB_DEALLOCATE *args)
{
    UINT i;
    MODEL_ALLOCATION *a;
    M(handle == RUNTIME_DEVICE && args && args->hResource && !args->NumAllocations && !args->HandleList);
    ++DeallocateCount;
    if (FailDeallocate) return EXPECTED_FAILURE;
    for (i = 0u; i < MODEL_CAPACITY && Owners[i].Runtime != args->hResource; ++i) { }
    M(i < MODEL_CAPACITY);
    a = &Allocations[Owners[i].Slot]; M(a->Refs && !a->Locks);
    Owners[i].Runtime = NULL;
    if (!--a->Refs) { (void)HeapFree(GetProcessHeap(), 0u, a->Data); a->Data = NULL; }
    return S_OK;
}

static MODEL_ALLOCATION *allocation_of(D3DKMT_HANDLE handle)
{
    UINT i = handle - 10u;
    return i < MODEL_CAPACITY && Allocations[i].Refs ? &Allocations[i] : NULL;
}

static HRESULT APIENTRY lock_allocation(HANDLE handle, D3DDDICB_LOCK *args)
{
    MODEL_ALLOCATION *a;
    M(handle == RUNTIME_DEVICE && args && (a = allocation_of(args->hAllocation)) != NULL &&
      args->Flags.LockEntire && !args->Flags.IgnoreSync && !args->Flags.Discard &&
      !args->Flags.AcquireAperture && !args->NumPages && !args->pPages);
    ++LockCount; LastLock = *args;
    if (FailLock) return EXPECTED_FAILURE;
    if (WasStillDrawing && args->Flags.DonotWait) return D3DDDIERR_WASSTILLDRAWING;
    M(!a->Locks); a->Locks = 1u; args->pData = a->Data;
    return S_OK;
}

static HRESULT APIENTRY unlock_allocation(HANDLE handle, const D3DDDICB_UNLOCK *args)
{
    MODEL_ALLOCATION *a;
    M(handle == RUNTIME_DEVICE && args && args->NumAllocations == 1u && args->phAllocations &&
      (a = allocation_of(args->phAllocations[0])) != NULL && a->Locks == 1u);
    ++UnlockCount;
    if (FailUnlock) return EXPECTED_FAILURE;
    a->Locks = 0u;
    return S_OK;
}

static HRESULT APIENTRY render(HANDLE handle, D3DDDICB_RENDER *args)
{
    const struct j250_render_batch_header *h = (void *)CommandBuffers[CurrentBuffer];
    const struct j250_render_command *commands = (void *)(CommandBuffers[CurrentBuffer] + 8u);
    D3DDDI_ALLOCATIONLIST *list = Lists[CurrentBuffer];
    UINT i, j;
    M(handle == RUNTIME_DEVICE && args && args->hContext == RUNTIME_CONTEXT &&
      !args->CommandOffset && !args->NumPatchLocations && !args->Flags.Value &&
      !args->BroadcastContextCount && !args->PrivateDriverDataSize && !args->pPrivateDriverData);
    M(h->magic == J250_RENDER_USER_BATCH_MAGIC && h->version == J250_RENDER_USER_ABI_VERSION &&
      !h->context_id && !h->flags && !h->reserved[0] && !h->reserved[1] &&
      h->command_count && h->command_count <= 64u && h->total_bytes == args->CommandLength &&
      h->total_bytes == 32u + h->command_count * 64u && args->NumAllocations && args->NumAllocations <= 2u);
    ++RenderCount;
    if (ReenterRender) M(DeviceFunctions.pfnFlush(Device) == E_INVALIDARG);
    if (FailRender) return EXPECTED_FAILURE;
    for (i = 0u; i < args->NumAllocations; ++i) M(!(list[i].Value & ~1u));
    for (i = 0u; i < h->command_count; ++i) {
        const UINT *c = commands[i].word;
        MODEL_ALLOCATION *s, *t;
        UINT row, used;
        M(c[1] == 64u && c[2] < args->NumAllocations);
        if (c[0] == J250_RENDER_CLEAR_TEXTURE2D) {
            t = allocation_of(list[c[2]].hAllocation);
            M(t && !t->Locks && list[c[2]].WriteOperation);
            M(c[3] < t->Desc.levels * t->Desc.array_size && c[4] + c[6] <= t->Width[c[3]] &&
              c[5] + c[7] <= t->Height[c[3]] && c[6] && c[7]);
            for (row = 0u; row < c[7]; ++row)
                for (j = 0u; j < c[6]; ++j)
                    memcpy(t->Data + t->Offset[c[3]] + (c[5] + row) * t->Pitch[c[3]] + (c[4] + j) * 4u, &c[8], 4u);
            used = 9u;
        } else {
            M(c[3] < args->NumAllocations);
            s = allocation_of(list[c[2]].hAllocation); t = allocation_of(list[c[3]].hAllocation);
            M(s && t && !s->Locks && !t->Locks && list[c[3]].WriteOperation);
            if (c[2] != c[3]) M(!list[c[2]].WriteOperation);
            if (c[0] == J250_RENDER_COPY_BUFFER) {
                M(c[4] + c[6] <= s->Desc.byte_length && c[5] + c[6] <= t->Desc.byte_length && c[6]);
                memmove(t->Data + c[5], s->Data + c[4], c[6]); used = 7u;
            } else {
                M(c[0] == J250_RENDER_COPY_TEXTURE2D && c[4] < s->Desc.levels * s->Desc.array_size &&
                  c[5] < t->Desc.levels * t->Desc.array_size && c[6] + c[10] <= s->Width[c[4]] &&
                  c[8] + c[10] <= t->Width[c[5]] && c[7] + c[11] <= s->Height[c[4]] &&
                  c[9] + c[11] <= t->Height[c[5]] && c[10] && c[11]);
                for (row = 0u; row < c[11]; ++row)
                    memmove(t->Data + t->Offset[c[5]] + (c[9] + row) * t->Pitch[c[5]] + c[8] * 4u,
                            s->Data + s->Offset[c[4]] + (c[7] + row) * s->Pitch[c[4]] + c[6] * 4u, c[10] * 4u);
                used = 12u;
            }
        }
        for (j = used; j < 16u; ++j) M(c[j] == 0u);
    }
    CurrentBuffer ^= 1u;
    args->pNewCommandBuffer = BadNextBuffer ? NULL : CommandBuffers[CurrentBuffer];
    args->NewCommandBufferSize = sizeof(CommandBuffers[0]);
    args->pNewAllocationList = Lists[CurrentBuffer]; args->NewAllocationListSize = 128u;
    return S_OK;
}

static HRESULT adapter_open(void)
{
    D3DDDI_ADAPTERCALLBACKS callbacks;
    D3DDDIARG_OPENADAPTER args;
    HRESULT status;
    memset(&callbacks, 0, sizeof(callbacks)); callbacks.pfnQueryAdapterInfoCb = query_adapter;
    memset(&args, 0, sizeof(args)); args.hAdapter = RUNTIME_ADAPTER; args.Interface = 9u;
    args.pAdapterCallbacks = &callbacks; args.pAdapterFuncs = &AdapterFunctions;
    status = OpenAdapter(&args);
    if (SUCCEEDED(status)) Adapter = args.hAdapter;
    return status;
}

static HRESULT device_create(void)
{
    D3DDDI_DEVICECALLBACKS callbacks;
    D3DDDIARG_CREATEDEVICE args;
    HRESULT status;
    memset(&callbacks, 0, sizeof(callbacks));
    callbacks.pfnAllocateCb = allocate_resource; callbacks.pfnDeallocateCb = deallocate_resource;
    callbacks.pfnCreateContextCb = create_context; callbacks.pfnDestroyContextCb = destroy_context;
    callbacks.pfnLockCb = lock_allocation; callbacks.pfnUnlockCb = unlock_allocation; callbacks.pfnRenderCb = render;
    memset(&args, 0, sizeof(args)); args.hDevice = RUNTIME_DEVICE; args.Interface = 9u;
    args.pCallbacks = &callbacks; args.pDeviceFuncs = &DeviceFunctions;
    args.Flags.AllowMultithreading = 1u;
    status = AdapterFunctions.pfnCreateDevice(Adapter, &args);
    if (SUCCEEDED(status)) Device = args.hDevice;
    return status;
}

static HRESULT buffer_create(HANDLE runtime, UINT bytes, HANDLE *resource)
{
    D3DDDI_SURFACEINFO surface;
    D3DDDIARG_CREATERESOURCE args;
    HRESULT status;
    memset(&surface, 0, sizeof(surface)); surface.Width = bytes; surface.Height = 1u;
    memset(&args, 0, sizeof(args)); args.Format = D3DDDIFMT_VERTEXDATA;
    args.Pool = D3DDDIPOOL_VIDEOMEMORY; args.pSurfList = &surface; args.SurfCount = 1u;
    args.Flags.VertexBuffer = 1u; args.Flags.Dynamic = 1u; args.hResource = runtime;
    status = DeviceFunctions.pfnCreateResource(Device, &args);
    if (SUCCEEDED(status)) *resource = args.hResource;
    return status;
}

static HRESULT texture_create(HANDLE runtime, UINT width, UINT height, UINT levels, D3DDDIFORMAT format,
                              BYTE *sysmem, UINT pitch, HANDLE *resource)
{
    D3DDDI_SURFACEINFO surface[16];
    D3DDDIARG_CREATERESOURCE args;
    UINT i;
    HRESULT status;
    memset(surface, 0, sizeof(surface)); memset(&args, 0, sizeof(args));
    args.Format = format; args.Pool = sysmem ? D3DDDIPOOL_SYSTEMMEM : D3DDDIPOOL_VIDEOMEMORY;
    args.pSurfList = surface; args.SurfCount = args.MipLevels = levels;
    args.Flags.Texture = 1u; args.hResource = runtime;
    for (i = 0u; i < levels; ++i) {
        surface[i].Width = width; surface[i].Height = height;
        surface[i].pSysMem = sysmem; surface[i].SysMemPitch = pitch;
        if (width > 1u) width >>= 1u;
        if (height > 1u) height >>= 1u;
    }
    status = DeviceFunctions.pfnCreateResource(Device, &args);
    if (SUCCEEDED(status)) *resource = args.hResource;
    return status;
}

static UINT slot_of_runtime(HANDLE runtime)
{
    UINT i;
    for (i = 0u; i < MODEL_CAPACITY; ++i) if (Owners[i].Runtime == runtime) return Owners[i].Slot;
    return MODEL_CAPACITY;
}

static HRESULT close_all(void)
{
    HRESULT status = DeviceFunctions.pfnDestroyDevice(Device);
    if (FAILED(status)) return status;
    Device = NULL;
    status = AdapterFunctions.pfnCloseAdapter(Adapter);
    if (SUCCEEDED(status)) Adapter = NULL;
    return status;
}

UINT J250UmdTestLifecycle(void)
{
    D3DDDIARG_OPENADAPTER invalid;
    D3DDDIARG_GETCAPS caps;
    UINT count = 99u;
    FORMATOP formats[4];
    memset(&invalid, 0, sizeof(invalid));
    T(OpenAdapter(NULL) == E_INVALIDARG); T(OpenAdapter(&invalid) == E_INVALIDARG);
    FailQuery = TRUE; T(adapter_open() == EXPECTED_FAILURE); FailQuery = FALSE;
    BadQuery = TRUE; T(adapter_open() == D3DDDIERR_NOTAVAILABLE); BadQuery = FALSE;
    J250TestHeapFailNext = 1u; T(adapter_open() == E_OUTOFMEMORY);
    T(adapter_open() == S_OK); T(Adapter != RUNTIME_ADAPTER);
    memset(&caps, 0, sizeof(caps)); caps.Type = D3DDDICAPS_GETFORMATCOUNT;
    caps.pData = &count; caps.DataSize = 4u;
    T(AdapterFunctions.pfnGetCaps(Adapter, &caps) == S_OK && count == 4u);
    caps.DataSize = 3u; T(AdapterFunctions.pfnGetCaps(Adapter, &caps) == E_INVALIDARG);
    caps.Type = D3DDDICAPS_GETD3D9CAPS;
    T(AdapterFunctions.pfnGetCaps(Adapter, &caps) == D3DDDIERR_NOTAVAILABLE);
    caps.Type = D3DDDICAPS_GETFORMATDATA; caps.pData = formats; caps.DataSize = sizeof(formats);
    T(AdapterFunctions.pfnGetCaps(Adapter, &caps) == S_OK);
    T(formats[0].Operations == (FORMATOP_OFFSCREENPLAIN | FORMATOP_PIXELSIZE));
    T(AdapterFunctions.pfnGetCaps((HANDLE)0xdeadbeefu, &caps) == E_INVALIDARG);
    J250TestHeapFailNext = 1u; T(device_create() == E_OUTOFMEMORY);
    FailContext = TRUE; T(device_create() == EXPECTED_FAILURE && Contexts == 0u); FailContext = FALSE;
    BadContextBuffer = TRUE; T(device_create() == E_FAIL && Contexts == 0u); BadContextBuffer = FALSE;
    T(device_create() == S_OK && Device != RUNTIME_DEVICE && Contexts == 1u);
    T(AdapterFunctions.pfnCloseAdapter(Adapter) == D3DDDIERR_WASSTILLDRAWING);
    T(DeviceFunctions.pfnCreateResource && DeviceFunctions.pfnOpenResource && DeviceFunctions.pfnColorFill);
#if J250_ENABLE_SHADER_COMPILER
    T(!DeviceFunctions.pfnDrawPrimitive && DeviceFunctions.pfnCreatePixelShader);
#else
    T(!DeviceFunctions.pfnDrawPrimitive && !DeviceFunctions.pfnCreatePixelShader);
#endif
    T(DeviceFunctions.pfnFlush(Device) == S_OK);
    T(DeviceFunctions.pfnFlush((HANDLE)0xdeadbeefu) == E_INVALIDARG);
    T(DeviceFunctions.pfnFlush1(Device, 0xffffffffu) == D3DDDIERR_NOTAVAILABLE);
    FailDestroyContext = TRUE;
    T(DeviceFunctions.pfnDestroyDevice(Device) == EXPECTED_FAILURE && Contexts == 1u);
    FailDestroyContext = FALSE; T(close_all() == S_OK && Contexts == 0u);
    T(AdapterFunctions.pfnCloseAdapter((HANDLE)0xdeadbeefu) == E_INVALIDARG);
    T(CallbackFailure == 0u);
    return 0u;
}

UINT J250UmdTestResources(void)
{
    HANDLE buffer = NULL, texture = NULL, alias, system = NULL;
    D3DDDIARG_LOCK lock;
    D3DDDIARG_UNLOCK unlock;
    D3DDDIARG_OPENRESOURCE open;
    D3DDDI_OPENALLOCATIONINFO info;
    BYTE sysmem[69];
    UINT slot, owner;
    T(adapter_open() == S_OK && device_create() == S_OK);
    T(buffer_create((HANDLE)0x9001u, 256u, &buffer) == S_OK);
    slot = slot_of_runtime((HANDLE)0x9001u); T(slot < MODEL_CAPACITY);
    memset(&lock, 0, sizeof(lock)); lock.hResource = buffer;
    lock.Range.Offset = 16u; lock.Range.Size = 32u; lock.Flags.RangeValid = lock.Flags.ReadOnly = 1u;
    T(DeviceFunctions.pfnLock(Device, &lock) == S_OK);
    T(lock.pSurfData == Allocations[slot].Data + 16u && lock.Pitch == 256u && lock.SlicePitch == 256u);
    T(LastLock.Flags.ReadOnly && LastLock.Flags.LockEntire);
    T(DeviceFunctions.pfnLock(Device, &lock) == D3DDDIERR_WASSTILLDRAWING);
    memset(&unlock, 0, sizeof(unlock)); unlock.hResource = buffer; unlock.SubResourceIndex = 1u;
    T(DeviceFunctions.pfnUnlock(Device, &unlock) == E_INVALIDARG);
    unlock.SubResourceIndex = 0u; T(DeviceFunctions.pfnUnlock(Device, &unlock) == S_OK);
    T(DeviceFunctions.pfnUnlock(Device, &unlock) == E_INVALIDARG);
    lock.Range.Offset = 250u; T(DeviceFunctions.pfnLock(Device, &lock) == E_INVALIDARG);
    T(texture_create((HANDLE)0x9002u, 8u, 4u, 3u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &texture) == S_OK);
    slot = slot_of_runtime((HANDLE)0x9002u); T(slot < MODEL_CAPACITY);
    memset(&lock, 0, sizeof(lock)); lock.hResource = texture; lock.SubResourceIndex = 1u;
    lock.Flags.AreaValid = 1u; lock.Area.left = lock.Area.top = 1; lock.Area.right = 3; lock.Area.bottom = 2;
    T(DeviceFunctions.pfnLock(Device, &lock) == S_OK);
    T(lock.Pitch == 128u && lock.SlicePitch == 256u && lock.pSurfData == Allocations[slot].Data + 644u);
    memset(&unlock, 0, sizeof(unlock)); unlock.hResource = texture; unlock.SubResourceIndex = 1u;
    T(DeviceFunctions.pfnUnlock(Device, &unlock) == S_OK);
    WasStillDrawing = TRUE; lock.Flags.DoNotWait = 1u;
    T(DeviceFunctions.pfnLock(Device, &lock) == D3DDDIERR_WASSTILLDRAWING && !Allocations[slot].Locks);
    WasStillDrawing = FALSE;
    memset(&open, 0, sizeof(open)); memset(&info, 0, sizeof(info));
    info.hAllocation = 10u + slot; info.pPrivateDriverData = &Allocations[slot].Desc;
    info.PrivateDriverDataSize = sizeof(Allocations[slot].Desc);
    open.hResource = (HANDLE)0x9003u; open.hKMResource = 0x200u + slot;
    open.NumAllocations = 1u; open.pOpenAllocationInfo = &info;
    info.PrivateDriverDataSize = 63u; T(DeviceFunctions.pfnOpenResource(Device, &open) == E_INVALIDARG);
    info.PrivateDriverDataSize = 64u; T(DeviceFunctions.pfnOpenResource(Device, &open) == S_OK);
    alias = open.hResource; T(alias != texture);
    for (owner = 0u; owner < MODEL_CAPACITY && Owners[owner].Runtime; ++owner) { }
    T(owner < MODEL_CAPACITY); Owners[owner].Runtime = (HANDLE)0x9003u; Owners[owner].Slot = slot;
    ++Allocations[slot].Refs;
    T(DeviceFunctions.pfnDestroyResource(Device, alias) == S_OK && Allocations[slot].Refs == 1u);
    memset(sysmem, 0x55, sizeof(sysmem));
    T(texture_create((HANDLE)0x9004u, 5u, 3u, 1u, D3DDDIFMT_A8R8G8B8, sysmem, 23u, &system) == S_OK);
    memset(&lock, 0, sizeof(lock)); lock.hResource = system; lock.Flags.NotifyOnly = 1u;
    lock.Flags.AreaValid = 1u; lock.Area.left = 1; lock.Area.top = 1; lock.Area.right = 4; lock.Area.bottom = 3;
    T(DeviceFunctions.pfnLock(Device, &lock) == S_OK && lock.pSurfData == sysmem + 27u && lock.Pitch == 23u);
    memset(&unlock, 0, sizeof(unlock)); unlock.hResource = system;
    T(DeviceFunctions.pfnUnlock(Device, &unlock) == E_INVALIDARG);
    unlock.Flags.NotifyOnly = 1u; T(DeviceFunctions.pfnUnlock(Device, &unlock) == S_OK);
    T(DeviceFunctions.pfnDestroyResource(Device, system) == S_OK);
    T(DeviceFunctions.pfnDestroyResource(Device, (HANDLE)0xdeadbeefu) == E_INVALIDARG);
    T(close_all() == S_OK && !Contexts && !Allocations[slot].Refs);
    T(CallbackFailure == 0u);
    return 0u;
}

UINT J250UmdTestCopies(void)
{
    HANDLE src = NULL, dst = NULL, tex1 = NULL, tex2 = NULL, rgba = NULL, sys = NULL, chain1 = NULL, chain2 = NULL;
    D3DDDIARG_BUFFERBLT copy;
    D3DDDIARG_BLT blt;
    D3DDDIARG_COLORFILL fill;
    D3DDDIARG_TEXBLT tex;
    BYTE pixels[69];
    UINT i, s, t, v, calls, row, level;
    T(adapter_open() == S_OK && device_create() == S_OK);
    T(buffer_create((HANDLE)0xa001u, 256u, &src) == S_OK);
    T(buffer_create((HANDLE)0xa002u, 256u, &dst) == S_OK);
    s = slot_of_runtime((HANDLE)0xa001u); t = slot_of_runtime((HANDLE)0xa002u);
    T(s < MODEL_CAPACITY && t < MODEL_CAPACITY);
    for (i = 0u; i < 256u; ++i) Allocations[s].Data[i] = (BYTE)i;
    memset(&copy, 0, sizeof(copy)); copy.hSrcResource = src; copy.hDstResource = dst;
    copy.SrcRange.Offset = 1u; copy.SrcRange.Size = 63u; copy.Offset = 7u;
    ReenterRender = TRUE; T(DeviceFunctions.pfnBufBlt(Device, &copy) == S_OK); ReenterRender = FALSE;
    for (i = 0u; i < 63u; ++i) T(Allocations[t].Data[7u + i] == (BYTE)(i + 1u));
    T(Allocations[t].Data[6] == 0xacu && Allocations[t].Data[70] == 0xacu);
    copy.hDstResource = src; copy.Offset = 100u; T(DeviceFunctions.pfnBufBlt(Device, &copy) == S_OK);
    T(Allocations[s].Data[100] == 1u && Allocations[s].Data[162] == 63u);
    copy.Offset = 2u; calls = RenderCount;
    T(DeviceFunctions.pfnBufBlt(Device, &copy) == E_INVALIDARG && RenderCount == calls);
    T(texture_create((HANDLE)0xa003u, 5u, 3u, 1u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &tex1) == S_OK);
    T(texture_create((HANDLE)0xa004u, 5u, 3u, 1u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &tex2) == S_OK);
    s = slot_of_runtime((HANDLE)0xa003u); t = slot_of_runtime((HANDLE)0xa004u);
    memset(&fill, 0, sizeof(fill)); fill.hResource = tex1; fill.DstRect.right = 5; fill.DstRect.bottom = 3;
    fill.Color = 0x11223344u; T(DeviceFunctions.pfnColorFill(Device, &fill) == S_OK);
    memcpy(&v, Allocations[s].Data + J250_RENDER_ROW_ALIGNMENT + 4u, 4u); T(v == 0x11223344u);
    T(Allocations[s].Data[20] == 0xacu && Allocations[s].Data[192] == 0xacu);
    memset(&blt, 0, sizeof(blt)); blt.hSrcResource = tex1; blt.hDstResource = tex2;
    blt.SrcRect.left = blt.SrcRect.top = 1; blt.SrcRect.right = 4; blt.SrcRect.bottom = 3;
    blt.DstRect.left = 2; blt.DstRect.right = 5; blt.DstRect.bottom = 2;
    T(DeviceFunctions.pfnBlt(Device, &blt) == S_OK);
    memcpy(&v, Allocations[t].Data + J250_RENDER_ROW_ALIGNMENT + 8u, 4u); T(v == 0x11223344u);
    T(Allocations[t].Data[7] == 0xacu && Allocations[t].Data[128] == 0xacu);
    blt.Flags.Linear = 1u; T(DeviceFunctions.pfnBlt(Device, &blt) == D3DDDIERR_NOTAVAILABLE);
    T(texture_create((HANDLE)0xa005u, 2u, 2u, 1u, D3DDDIFMT_A8B8G8R8, NULL, 0u, &rgba) == S_OK);
    fill.hResource = rgba; fill.DstRect.right = fill.DstRect.bottom = 2;
    T(DeviceFunctions.pfnColorFill(Device, &fill) == S_OK);
    s = slot_of_runtime((HANDLE)0xa005u); memcpy(&v, Allocations[s].Data, 4u); T(v == 0x11443322u);
    for (i = 0u; i < sizeof(pixels); ++i) pixels[i] = (BYTE)(i + 17u);
    T(texture_create((HANDLE)0xa006u, 5u, 3u, 1u, D3DDDIFMT_A8R8G8B8, pixels, 23u, &sys) == S_OK);
    memset(&tex, 0, sizeof(tex)); tex.hSrcResource = sys; tex.hDstResource = tex2;
    tex.SrcRect.right = 5; tex.SrcRect.bottom = 3; calls = RenderCount;
    T(DeviceFunctions.pfnTexBlt(Device, &tex) == S_OK && RenderCount == calls);
    for (row = 0u; row < 3u; ++row)
        for (i = 0u; i < 20u; ++i) T(Allocations[t].Data[row * Allocations[t].Pitch[0] + i] == pixels[row * 23u + i]);
    T(Allocations[t].Data[20] == 0xacu);
    T(texture_create((HANDLE)0xa007u, 8u, 8u, 4u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &chain1) == S_OK);
    T(texture_create((HANDLE)0xa008u, 4u, 4u, 3u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &chain2) == S_OK);
    s = slot_of_runtime((HANDLE)0xa007u); t = slot_of_runtime((HANDLE)0xa008u);
    for (level = 0u; level < 4u; ++level)
        memset(Allocations[s].Data + Allocations[s].Offset[level], (int)(0x40u + level),
               Allocations[s].Pitch[level] * Allocations[s].Height[level]);
    tex.hSrcResource = chain1; tex.hDstResource = chain2; tex.SrcRect.right = tex.SrcRect.bottom = 8;
    T(DeviceFunctions.pfnTexBlt(Device, &tex) == S_OK);
    for (level = 0u; level < 3u; ++level) {
        T(Allocations[t].Data[Allocations[t].Offset[level]] == 0x41u + level);
        T(Allocations[t].Data[Allocations[t].Offset[level] + Allocations[t].Width[level] * 4u] == 0xacu);
    }
    tex.SrcRect.right = 6; T(DeviceFunctions.pfnTexBlt(Device, &tex) == D3DDDIERR_NOTAVAILABLE);
    T(close_all() == S_OK); T(CallbackFailure == 0u);
    return 0u;
}

UINT J250UmdTestFailures(void)
{
    HANDLE resource = NULL;
    D3DDDIARG_LOCK lock;
    D3DDDIARG_UNLOCK unlock;
    D3DDDIARG_COLORFILL fill;
    UINT slot, count;
    T(adapter_open() == S_OK && device_create() == S_OK);
    J250TestHeapFailNext = 1u; T(buffer_create((HANDLE)0xb001u, 256u, &resource) == E_OUTOFMEMORY);
    FailAllocate = TRUE; T(buffer_create((HANDLE)0xb001u, 256u, &resource) == EXPECTED_FAILURE); FailAllocate = FALSE;
    BadAllocationHandle = TRUE; FailDeallocate = TRUE;
    T(buffer_create((HANDLE)0xb001u, 256u, &resource) == E_FAIL && resource == NULL);
    BadAllocationHandle = FALSE; FailDeallocate = FALSE;
    T(close_all() == S_OK); /* orphan created by broken callback is retained and cleaned */
    T(adapter_open() == S_OK && device_create() == S_OK);
    T(buffer_create((HANDLE)0xb002u, 256u, &resource) == S_OK);
    slot = slot_of_runtime((HANDLE)0xb002u); T(slot < MODEL_CAPACITY);
    memset(&lock, 0, sizeof(lock)); lock.hResource = resource;
    FailLock = TRUE; T(DeviceFunctions.pfnLock(Device, &lock) == EXPECTED_FAILURE && !Allocations[slot].Locks);
    FailLock = FALSE; T(DeviceFunctions.pfnLock(Device, &lock) == S_OK);
    memset(&unlock, 0, sizeof(unlock)); unlock.hResource = resource;
    FailUnlock = TRUE; T(DeviceFunctions.pfnUnlock(Device, &unlock) == EXPECTED_FAILURE && Allocations[slot].Locks);
    T(DeviceFunctions.pfnDestroyResource(Device, resource) == EXPECTED_FAILURE && Allocations[slot].Refs);
    FailUnlock = FALSE; T(DeviceFunctions.pfnUnlock(Device, &unlock) == S_OK);
    FailDeallocate = TRUE; T(DeviceFunctions.pfnDestroyResource(Device, resource) == EXPECTED_FAILURE);
    FailDeallocate = FALSE; T(DeviceFunctions.pfnDestroyResource(Device, resource) == S_OK);
    T(texture_create((HANDLE)0xb003u, 2u, 2u, 1u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &resource) == S_OK);
    memset(&fill, 0, sizeof(fill)); fill.hResource = resource; fill.DstRect.right = fill.DstRect.bottom = 2;
    FailRender = TRUE; T(DeviceFunctions.pfnColorFill(Device, &fill) == EXPECTED_FAILURE); FailRender = FALSE;
    count = RenderCount;
    T(DeviceFunctions.pfnColorFill(Device, &fill) == EXPECTED_FAILURE && RenderCount == count);
    T(DeviceFunctions.pfnFlush(Device) == EXPECTED_FAILURE);
    T(close_all() == S_OK); /* deallocation/teardown remains available after submission failure */
    T(adapter_open() == S_OK && device_create() == S_OK);
    T(texture_create((HANDLE)0xb004u, 2u, 2u, 1u, D3DDDIFMT_A8R8G8B8, NULL, 0u, &resource) == S_OK);
    fill.hResource = resource; BadNextBuffer = TRUE;
    T(DeviceFunctions.pfnColorFill(Device, &fill) == E_FAIL); BadNextBuffer = FALSE; count = RenderCount;
    T(DeviceFunctions.pfnColorFill(Device, &fill) == E_FAIL && RenderCount == count);
    T(close_all() == S_OK); T(CallbackFailure == 0u);
    return 0u;
}
