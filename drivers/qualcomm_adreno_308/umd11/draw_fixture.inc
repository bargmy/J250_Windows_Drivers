/* SPDX-License-Identifier: MIT */
#ifdef PHONE_TEST
#include "private.h"
#else
#include "j250umd11.c"
#endif
#include "../render-kmd/tests/integration_bridge.h"
static UINT pixels[2][4096],commands[2][64],slot,calls,checks;
static D3DDDI_ALLOCATIONLIST lists[2][2];
static HRESULT error;
static int reject,broken;
static HRESULT APIENTRY query(HANDLE h,const D3DDDICB_QUERYADAPTERINFO *a){
    if(reject)return E_FAIL;
    return ITKmdQuery(a->pPrivateDriverData,a->PrivateDriverDataSize);
}
static HRESULT APIENTRY context(HANDLE h,D3DDDICB_CREATECONTEXT *a){
    a->hContext= (HANDLE)7;a->pCommandBuffer=commands[0];a->CommandBufferSize=sizeof(commands[0]);
    a->pAllocationList=lists[0];a->AllocationListSize=2;
    return ITKmdCreateContext();
}
static HRESULT APIENTRY drop(HANDLE h,const D3DDDICB_DESTROYCONTEXT *a){
    return a->hContext== (HANDLE)7?(HRESULT)ITKmdDestroyContext():E_FAIL;
}
static HRESULT APIENTRY allocate(HANDLE h,D3DDDICB_ALLOCATE *a){
    UINT token=(UINT)a->hResource;
    if(token<10 || token>11 || a->NumAllocations!=1)return E_FAIL;
    a->pAllocationInfo->hAllocation=token;
    return ITKmdAllocate(token,a->pAllocationInfo->pPrivateDriverData,a->pAllocationInfo->PrivateDriverDataSize,
                         pixels[token-10],16384);
}
static HRESULT APIENTRY release(HANDLE h,const D3DDDICB_DEALLOCATE *a){
    return ITKmdDestroyAllocation((UINT)a->hResource);
}
static HRESULT APIENTRY render(HANDLE h,D3DDDICB_RENDER *a){
    ++calls;
    if(a->hContext!= (HANDLE)7 || a->CommandLength!=96)return E_FAIL;
    if(broken)return S_OK;
    HRESULT hr=ITKmdRender(commands[slot],a->CommandLength,lists[slot],a->NumAllocations);
    if(FAILED(hr))return hr;
    slot^=1;a->pNewCommandBuffer=commands[slot];a->NewCommandBufferSize=sizeof(commands[slot]);
    a->pNewAllocationList=lists[slot];a->NewAllocationListSize=2;return S_OK;
}
static void APIENTRY setError(D3D10DDI_HRTCORELAYER layer,HRESULT hr){error=hr;}
UINT J250IntegrationError(void){return ITKmdError();}
UINT J250IntegrationExecuted(void){return ITKmdExecuted();}
UINT J250IntegrationAssertions(void){return checks+ITKmdAssertions();}
#define T(x) do{++checks;if(!(x))return __LINE__;}while(0)
