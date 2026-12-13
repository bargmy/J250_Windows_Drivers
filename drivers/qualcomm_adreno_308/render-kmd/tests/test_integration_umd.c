/* SPDX-License-Identifier: MIT
 * Reuse the UMD's resource/copy assertions, replacing its simulated Render
 * callback with the actual KMD/VM bridge. Runtime allocation/lock policy and
 * final GPU execution remain explicit models. UM and KM headers never mix. */
#include "j250_umd.h"
#include "integration_bridge.h"
static HRESULT APIENTRY integration_open(D3DDDIARG_OPENADAPTER *);
#define OpenAdapter integration_open
#include "../../umd/tests/test_umd_arm.c"
#undef OpenAdapter

static D3DDDI_ADAPTERFUNCS RealAdapter;
static D3DDDI_DEVICEFUNCS RealDevice;
static D3DDDI_DEVICECALLBACKS RuntimeCallbacks;
static D3DDDI_ADAPTERCALLBACKS RuntimeAdapterCallbacks;

static HRESULT APIENTRY integration_query(HANDLE handle,const D3DDDICB_QUERYADAPTERINFO *args)
{
    HRESULT status=RuntimeAdapterCallbacks.pfnQueryAdapterInfoCb(handle,args);
    if(FAILED(status))return status;
    return (HRESULT)ITKmdQuery(args->pPrivateDriverData,args->PrivateDriverDataSize);
}
static HRESULT APIENTRY integration_context_create(HANDLE handle,D3DDDICB_CREATECONTEXT *args)
{
    HRESULT status=RuntimeCallbacks.pfnCreateContextCb(handle,args);
    if(FAILED(status))return status;
    return (HRESULT)ITKmdCreateContext();
}
static HRESULT APIENTRY integration_context_destroy(HANDLE handle,const D3DDDICB_DESTROYCONTEXT *args)
{
    HRESULT status=(HRESULT)ITKmdDestroyContext();
    if(FAILED(status))return status;
    return RuntimeCallbacks.pfnDestroyContextCb(handle,args);
}
static HRESULT APIENTRY integration_allocate(HANDLE handle,D3DDDICB_ALLOCATE *args)
{
    MODEL_ALLOCATION *allocation;
    HRESULT status=RuntimeCallbacks.pfnAllocateCb(handle,args);
    if(FAILED(status))return status;
    allocation=allocation_of(args->pAllocationInfo[0].hAllocation);M(allocation);
    return (HRESULT)ITKmdAllocate(args->pAllocationInfo[0].hAllocation,
        args->pAllocationInfo[0].pPrivateDriverData,args->pAllocationInfo[0].PrivateDriverDataSize,
        allocation->Data,allocation->Bytes);
}
static HRESULT APIENTRY integration_deallocate(HANDLE handle,const D3DDDICB_DEALLOCATE *args)
{
    UINT owner,slot;
    HRESULT status;
    for(owner=0u;owner<MODEL_CAPACITY&&Owners[owner].Runtime!=args->hResource;++owner){}
    M(owner<MODEL_CAPACITY);slot=Owners[owner].Slot;
    /* Drain/unmap/close the actual KMD object before the runtime frees backing.
     * A shared alias uses the same runtime allocation/open in this device. */
    if(Allocations[slot].Refs==1u){
        status=(HRESULT)ITKmdDestroyAllocation(10u+slot);
        if(FAILED(status))return status;
    }
    return RuntimeCallbacks.pfnDeallocateCb(handle,args);
}
static HRESULT APIENTRY integration_render(HANDLE handle,D3DDDICB_RENDER *args)
{
    HRESULT status;
    M(handle==RUNTIME_DEVICE&&args&&args->hContext==RUNTIME_CONTEXT&&
      !args->CommandOffset&&!args->NumPatchLocations&&!args->Flags.Value&&
      !args->BroadcastContextCount&&!args->PrivateDriverDataSize&&!args->pPrivateDriverData);
    ++RenderCount;
    if(ReenterRender)M(DeviceFunctions.pfnFlush(Device)==E_INVALIDARG);
    if(FailRender)return EXPECTED_FAILURE;
    /* This replaces, rather than supplements, the reference render callback
     * from the included UMD fixture. Only the KMD worker model writes pixels. */
    status=(HRESULT)ITKmdRender(CommandBuffers[CurrentBuffer],args->CommandLength,
        Lists[CurrentBuffer],args->NumAllocations);
    if(FAILED(status))return status;
    CurrentBuffer^=1u;args->pNewCommandBuffer=CommandBuffers[CurrentBuffer];
    args->NewCommandBufferSize=sizeof(CommandBuffers[0]);args->pNewAllocationList=Lists[CurrentBuffer];
    args->NewAllocationListSize=128u;return S_OK;
}
static HRESULT APIENTRY integration_device_destroy(HANDLE device)
{
    HRESULT status=RealDevice.pfnDestroyDevice(device);
    if(FAILED(status))return status;
    return (HRESULT)ITKmdDestroyDevice();
}
static HRESULT APIENTRY integration_device_create(HANDLE adapter,D3DDDIARG_CREATEDEVICE *args)
{
    D3DDDI_DEVICECALLBACKS callbacks=*args->pCallbacks;
    const D3DDDI_DEVICECALLBACKS *saved=args->pCallbacks;
    HRESULT status=(HRESULT)ITKmdCreateDevice();
    if(FAILED(status))return status;
    RuntimeCallbacks=callbacks;
    callbacks.pfnAllocateCb=integration_allocate;callbacks.pfnDeallocateCb=integration_deallocate;
    callbacks.pfnCreateContextCb=integration_context_create;callbacks.pfnDestroyContextCb=integration_context_destroy;
    callbacks.pfnRenderCb=integration_render;args->pCallbacks=&callbacks;
    status=RealAdapter.pfnCreateDevice(adapter,args);args->pCallbacks=saved;
    if(SUCCEEDED(status)){RealDevice=*args->pDeviceFuncs;args->pDeviceFuncs->pfnDestroyDevice=integration_device_destroy;}
    return status;
}
static HRESULT APIENTRY integration_close(HANDLE adapter)
{
    HRESULT status=RealAdapter.pfnCloseAdapter(adapter);
    if(FAILED(status))return status;
    return (HRESULT)ITKmdShutdown();
}
static HRESULT APIENTRY integration_open(D3DDDIARG_OPENADAPTER *args)
{
    D3DDDI_ADAPTERCALLBACKS callbacks=*args->pAdapterCallbacks;
    const D3DDDI_ADAPTERCALLBACKS *saved=args->pAdapterCallbacks;
    HRESULT status=(HRESULT)ITKmdInitialize();
    if(FAILED(status))return status;
    RuntimeAdapterCallbacks=callbacks;callbacks.pfnQueryAdapterInfoCb=integration_query;
    args->pAdapterCallbacks=&callbacks;status=OpenAdapter(args);args->pAdapterCallbacks=saved;
    if(SUCCEEDED(status)){
        RealAdapter=*args->pAdapterFuncs;args->pAdapterFuncs->pfnCreateDevice=integration_device_create;
        args->pAdapterFuncs->pfnCloseAdapter=integration_close;
    }
    return status;
}
UINT J250IntegrationResources(void){return J250UmdTestResources();}
UINT J250IntegrationCopies(void){return J250UmdTestCopies();}
UINT J250IntegrationAssertions(void){return Checks+ITKmdAssertions();}
UINT J250IntegrationError(void){return ITKmdError();}
UINT J250IntegrationExecuted(void){return ITKmdExecuted();}
