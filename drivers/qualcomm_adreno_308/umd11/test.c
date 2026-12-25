/* SPDX-License-Identifier: MIT */
#ifdef PHONE_TEST
#include "private.h"
#include "sm4_texture.h"
#else
#define J250_TEST_PRESENT1 1
#include "umd11.c"
#include "programs.h"
#endif
#include "../render-kmd/tests/integration_bridge.h"
/* Keep row padding visible: a 16-pixel texture has a 128-byte row. */
#define TEST_ROW_WORDS (J250_RENDER_ROW_ALIGNMENT / sizeof(UINT))
#define TEST_PIXEL(x,y) ((y) * TEST_ROW_WORDS + (x))
static UINT pixels[4][1024],commands[2][64],slot,calls,checks;
static UINT *allocationPixels(UINT id){
    if(id==10||id==11)return pixels[id-10];
#ifndef PHONE_TEST
    if(id==12||id==14)return pixels[id==12?2:3];
#endif
    return NULL;
}
static D3DDDI_ALLOCATIONLIST lists[2][2];
static HRESULT error;
#ifndef PHONE_TEST
extern uint32_t ITKmdPresentTest(void);
static UINT mapped,busyAllocation,failedLockAllocation,lockCalls;
static HRESULT APIENTRY mockLock(HANDLE rt,D3DDDICB_LOCK *l){
    UINT id=l->hAllocation;UINT *backing=allocationPixels(id);
    if(rt!=(HANDLE)1||!backing||!l->Flags.LockEntire||(mapped&(1u<<id)))return E_FAIL;
    lockCalls++;
    if(id==failedLockAllocation)return E_OUTOFMEMORY;
    if(id==busyAllocation)return l->Flags.DonotWait?DXGI_ERROR_WAS_STILL_DRAWING:E_FAIL;
    mapped|=1u<<id;l->pData=backing;return S_OK;
}
static HRESULT APIENTRY mockUnlock(HANDLE rt,const D3DDDICB_UNLOCK *u){
    if(rt!=(HANDLE)1||u->NumAllocations!=1||!u->phAllocations)return E_FAIL;
    UINT id=*u->phAllocations;
    if(!allocationPixels(id)||!(mapped&(1u<<id)))return E_FAIL;
    mapped&=~(1u<<id);return S_OK;
}
static UINT groupedPresents;
static HRESULT APIENTRY presentTest(HANDLE rt,const DXGIDDICB_PRESENT *p){
    if(p->pDXGIContext==(PVOID)0x6211){
        groupedPresents++;
        return rt==(HANDLE)1&&p->hContext==(HANDLE)7&&p->hSrcAllocation==11&&
            !p->hDstAllocation&&!p->BroadcastContextCount?S_OK:E_FAIL;
    }
    if(rt!=(HANDLE)1||p->hContext!=(HANDLE)7||p->hSrcAllocation!=10||p->hDstAllocation!=11||
       p->pDXGIContext!=(PVOID)0x6210||p->BroadcastContextCount)return E_FAIL;
    return ITKmdPresentTest()?E_FAIL:S_OK;
}
#endif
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
    UINT token=a->hResource?(UINT)a->hResource:12;
    UINT *backing=allocationPixels(token);
    if(!backing||a->NumAllocations!=1)return E_FAIL;
    a->pAllocationInfo->hAllocation=token;
    return ITKmdAllocate(token,a->pAllocationInfo->pPrivateDriverData,a->pAllocationInfo->PrivateDriverDataSize,
                         backing,sizeof(pixels[0]));
}
static HRESULT APIENTRY release(HANDLE h,const D3DDDICB_DEALLOCATE *a){
    return ITKmdDestroyAllocation(a->hResource?(UINT)a->hResource:a->HandleList[0]);
}
static HRESULT APIENTRY render(HANDLE h,D3DDDICB_RENDER *a){
    ++calls;
    if(a->hContext!= (HANDLE)7 || (a->CommandLength!=96&&a->CommandLength!=224))return E_FAIL;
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
#ifndef PHONE_TEST
/* Capture native wire batches separately from the legacy CPU pixel model. */
static UINT wire[2][8+8*16],published;
static D3DDDI_ALLOCATIONLIST refs[2][6];
static HRESULT APIENTRY captureDraws(HANDLE rt,D3DDDICB_RENDER *r){
    (void)rt;
    if(r->CommandLength!=wire[published&1][2]||r->NumAllocations>6)return E_FAIL;
    published++;
    r->pNewCommandBuffer=wire[published&1];r->NewCommandBufferSize=sizeof(wire[0]);
    r->pNewAllocationList=refs[published&1];r->NewAllocationListSize=6;
    return S_OK;
}
static UINT testNativeBatch(void){
    static Device dev;
    static Shader vs,ps;
    static Texture a,b,vb,ib;
    static Layout layout;
    static BYTE data[16*16];
    static D3DDDI_DEVICECALLBACKS callbacks;
    D3D10DDI_HDEVICE h={&dev};
    DXGI_DDI_ARG_RESOLVESHAREDRESOURCE shared={(UINT_PTR)&dev,(UINT_PTR)&b};
    callbacks.pfnRenderCb=captureDraws;dev.cb=&callbacks;dev.error=setError;
    T(buffers(&dev,wire[0],sizeof(wire[0]),refs[0],6));
    a.owner=b.owner=&dev;a.allocation=10;b.allocation=11;
    a.width=a.height=b.width=b.height=16;
    dev.vs=&vs;dev.ps=&ps;vs.gpuAlloc=12;ps.gpuAlloc=13;
    vs.ir3Bin.pipeline_ready=ps.ir3Bin.pipeline_ready=1;
    vs.ir3Bin.inputs_count=1;vs.ir3Bin.inputs[0].slot=15;vs.ir3Bin.inputs[0].component_mask=15;
    dev.layout=&layout;layout.mask=1;layout.element[0].format=J250_IA_FLOAT4;
    dev.vb[0]=&vb;dev.stride[0]=16;vb.allocation=14;ib.allocation=15;
    vb.gpuCurrent=ib.gpuCurrent=vb.isBuffer=ib.isBuffer=1;
    vb.buffer=ib.buffer=data;vb.byteCount=ib.byteCount=sizeof(data);
    dev.ib=&ib;dev.indexSize=2;
    {
        J250SwVertex vertex;
        float attr[4]={.25f,.5f,.75f,1.f};
        memcpy(data+16,attr,16);
        vb.owner=&dev;vs.programmable=1;layout.mask=31;
        for(UINT r=0;r<5;r++){
            vs.program.inputs[r]=15;
            layout.element[r].format=J250_IA_FLOAT4;
        }
        vs.program.outputs[0]=15;vs.program.count=1;
        J250Instruction *mov=&vs.program.ins[0];
        mov->op=54;mov->sources=1;mov->a[0].type=2;mov->a[0].mask=15;
        mov->a[1].type=1;mov->a[1].index=4;mov->a[1].swizzle=0xe4;
        T(softwareVertex(&dev,1,0,0,NULL,&vertex)&&vertex.p[0]==.25f&&vertex.p[3]==1.f);
        layout.mask=15;
        T(!softwareVertex(&dev,1,0,0,NULL,&vertex));
        memset(&vs.program,0,sizeof(vs.program));vs.programmable=0;layout.mask=1;
        memset(data,0,sizeof(data));
    }
    #define STAGE(dst,src) submitCustomIr3Draw(&dev,dst,src,3,0,0,FALSE,FALSE,1,0,0,0,16,16,NULL,TRUE)
#ifdef J250_RT_BATCH_FIXED
    {
        static Sampler sampler;
        dev.samplers[0]=&sampler;
        T(STAGE(&b,NULL));
        submitVertices(&dev,&b,&a,3);
        T(!published&&wire[0][3]==7&&dev.stagedEntries==5);
        T(wire[0][8+4*16+11]==4&&refs[0][4].hAllocation==10&&!refs[0][4].WriteOperation);
        submitVertices(&dev,&b,&a,3);
        T(published==1&&wire[1][3]==3&&wire[1][8+11]==1);
        T(!resolveShared(&shared)&&published==2&&!dev.stagedDraws);
        published=0;dev.samplers[0]=NULL;
    }
#endif
    T(STAGE(&a,NULL)&&STAGE(&a,NULL)&&!published&&dev.stagedEntries==4);
    T(STAGE(&a,NULL)&&published==1&&refs[0][0].WriteOperation);
    T(STAGE(&b,&a)&&published==2);
    T(wire[0][8+7]==3&&refs[0][3].hAllocation==10&&!refs[0][3].WriteOperation);
    resourceHazard(h,(D3D10DDI_HRESOURCE){&a});T(published==2);
    resourceHazard(h,(D3D10DDI_HRESOURCE){&b});T(published==3);
    T(STAGE(&b,NULL)&&!resolveShared(&shared)&&published==4);
    UINT pending=0;
    T(submitCustomIr3Draw(&dev,&a,NULL,3,0,0,TRUE,FALSE,1,0,0,0,16,16,&pending,FALSE)&&pending==4);
    T(submitCustomIr3Draw(&dev,&a,NULL,3,3,0,TRUE,FALSE,1,0,0,0,16,16,&pending,TRUE)&&!pending);
    T(published==5&&wire[0][8+4*16]==J250_RENDER_CUSTOM_CONSTANTS&&wire[0][8+4*16+8]==6);
    b.misc=D3D10_DDI_RESOURCE_MISC_SHARED;
#ifdef J250_RT_BATCH_COMPOSITOR
    T(STAGE(&b,NULL)&&STAGE(&b,NULL)&&published==5&&dev.stagedDraws);
    T(!resolveShared(&shared)&&published==6&&!dev.stagedDraws);
#else
    T(STAGE(&b,NULL)&&published==6&&!dev.stagedDraws);
#endif
    View target={0};target.resource=&a;dev.target=&target;
    T(STAGE(&a,NULL)&&STAGE(&a,NULL)&&published==6);
    bindTargets(h,NULL,0,1,(D3D10DDI_HDEPTHSTENCILVIEW){0},NULL,NULL,0,0,0,0);
    T(published==7&&!dev.stagedDraws&&!dev.target);
    b.misc=0;b.bind=D3D10_DDI_BIND_PRESENT|D3D10_DDI_BIND_RENDER_TARGET;
#ifdef J250_RT_BATCH_COMPOSITOR
    T(STAGE(&b,NULL)&&published==7&&dev.stagedDraws);
    flushImmediate(h);
    T(published==8&&!dev.stagedDraws);
#else
    T(STAGE(&b,NULL)&&published==8&&!dev.stagedDraws);
#endif
    /* A second quad can start well beyond count in a shared stream. */
    T(submitCustomIr3Draw(&dev,&b,NULL,4,12,0,FALSE,TRUE,1,0,0,0,16,16,NULL,TRUE));
#ifdef J250_RT_BATCH_COMPOSITOR
    flushImmediate(h);
#endif
    T(published==9&&wire[0][8+16]==J250_RENDER_CUSTOM_CONSTANTS);
    T(wire[0][8+16+11]==12&&wire[0][8+16+13]==12&&wire[0][8+16+14]==15);
    /* A private swap-chain buffer with depth can defer publication until
     * a hazard or presentation. Both targets must remain writable. */
    static Texture z;static View depth;
    z.owner=&dev;z.allocation=16;z.isDepth=1;depth.resource=&z;dev.depthView=&depth;
    T(STAGE(&b,NULL)&&STAGE(&b,NULL)&&published==9&&dev.stagedEntries==5);
    T(refs[1][0].WriteOperation&&refs[1][3].WriteOperation&&refs[1][3].hAllocation==16);
    T(wire[1][8+3]==3&&wire[1][8+4*16+3]==3);
    resourceHazard(h,(D3D10DDI_HRESOURCE){&z});
    T(published==10&&!dev.stagedDraws);
    b.misc=D3D10_DDI_RESOURCE_MISC_SHARED;
    T(STAGE(&b,NULL)&&STAGE(&b,NULL)&&published==10&&dev.stagedDraws);
    T(!resolveShared(&shared)&&published==11&&!dev.stagedDraws);
    T(STAGE(&b,NULL)&&published==11);
    flushImmediate(h);
    T(published==12&&!dev.stagedDraws);
    /* A large dynamic stream may supply just a few records. A nonzero
     * IA offset and an indexed draw with a base vertex must apply once. */
    dev.rt=(HANDLE)1;callbacks.pfnLockCb=mockLock;callbacks.pfnUnlockCb=mockUnlock;
    callbacks.pfnAllocateCb=allocate;callbacks.pfnDeallocateCb=release;
    dev.streamPool[0][0][0]=14;dev.streamPool[1][0][0]=10;
    vb.usage=ib.usage=D3D10_DDI_USAGE_DYNAMIC;
    dev.vertexOffset[0]=16;
    data[4]=1;data[6]=2;data[8]=3;
    data[16]=42;data[95]=73;data[96]=99;
    T(submitCustomIr3Draw(&dev,&b,NULL,3,2,1,TRUE,FALSE,1,0,0,0,16,16,NULL,TRUE));
    T(wire[0][8+16+8]==0&&wire[0][8+16+13]==1&&wire[0][8+16+14]==3);
    T(wire[0][8+32+3]==0&&pixels[0][0]==0x20001&&pixels[0][1]==3);
    T(((BYTE*)pixels[3])[0]==42&&((BYTE*)pixels[3])[79]==73&&!pixels[3][20]);
    T(!resolveShared(&shared)&&published==13&&!mapped);
    memset(pixels,0,sizeof(pixels));
    dev.depthView=NULL;
    #undef STAGE
    return 0;
}
#endif
UINT J250IntegrationResources(UINT bgra){
#ifndef PHONE_TEST
    if(!bgra){UINT line=testNativeBatch();if(line)return line;}
#endif
    static D3D10_2DDI_ADAPTERFUNCS af;
    static D3DDDI_ADAPTERCALLBACKS ac;
    static D3DDDI_DEVICECALLBACKS cb;
    static D3D11DDI_CORELAYER_DEVICECALLBACKS layer;
#ifdef J250_PHONE13
    static D3DWDDM1_3DDI_DEVICEFUNCS f;
    static DXGI1_3_DDI_BASE_FUNCTIONS dx13;
#else
    static D3D11DDI_DEVICEFUNCS f;
#endif
    static Device storage;
    static Texture tex[2];
    static View view;
    D3D10DDIARG_OPENADAPTER open={0};D3D10DDIARG_CREATEDEVICE device={0};
    D3D10DDI_HDEVICE d={&storage};D3D10DDI_HRESOURCE src={tex},dst={tex+1};
    D3D10DDI_HRENDERTARGETVIEW v={&view};
    D3D11DDIARG_CREATERESOURCE res={0};D3D10DDIARG_CREATERENDERTARGETVIEW rt={0};
    D3D10DDI_MIPINFO mip={16,16,1,16,16,1};
    UINT n=0,i;UINT64 version[3]={0};
    FLOAT rgba[4]={1.25f,0.5f,-1.0f,0.25f};
    UINT color=bgra?0x40ff8000:0x400080ff;
    T(!ITKmdInitialize());ac.pfnQueryAdapterInfoCb=query;
    open.pAdapterFuncs_2=&af;open.pAdapterCallbacks=&ac;
    reject=1;T(FAILED(OpenAdapter10_2(&open)));reject=0;
    T(OpenAdapter10_2(&open)==S_OK);
#ifdef J250_PHONE13
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,NULL)&&n==3);
    n=2;T(af.pfnGetSupportedVersions(open.hAdapter,&n,version)==DXGI_ERROR_MORE_DATA&&n==3&&!version[0]);
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,version)&&n==3&&
        version[0]==D3DWDDM1_3_DDI_SUPPORTED&&version[1]==D3D11_1_DDI_SUPPORTED&&version[2]==D3D11_0_DDI_SUPPORTED);
#else
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,NULL)&&n==2);
    n=1;T(af.pfnGetSupportedVersions(open.hAdapter,&n,version)==DXGI_ERROR_MORE_DATA&&n==2&&!version[0]);
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,version)&&n==2&&
        version[0]==D3D11_1_DDI_SUPPORTED&&version[1]==D3D11_0_DDI_SUPPORTED);
#endif
    cb.pfnCreateContextCb=context;cb.pfnDestroyContextCb=drop;
    cb.pfnAllocateCb=allocate;cb.pfnDeallocateCb=release;cb.pfnRenderCb=render;
    layer.pfnSetErrorCb=setError;device.hDrvDevice=d;
#ifdef J250_PHONE13
    device.pWDDM1_3DeviceFuncs=&f;
    device.DXGIBaseDDI.pDXGIDDIBaseFunctions4=&dx13;
#else
    device.p11DeviceFuncs=&f;
#endif
    device.hRTDevice.handle=(HANDLE)1;device.pKTCallbacks=&cb;device.p11UMCallbacks=&layer;
#ifndef PHONE_TEST
    DXGI1_1_DDI_BASE_FUNCTIONS dx={0};DXGI_DDI_BASE_CALLBACKS dxcb={0};
    cb.pfnLockCb=mockLock;cb.pfnUnlockCb=mockUnlock;
    dxcb.pfnPresentCb=presentTest;
    device.DXGIBaseDDI.pDXGIBaseCallbacks=&dxcb;
    device.DXGIBaseDDI.pDXGIDDIBaseFunctions2=&dx;
#endif
    T(!ITKmdCreateDevice());
    device.Interface=D3D10_0_DDI_INTERFACE_VERSION;
    T(FAILED(af.pfnCreateDevice(open.hAdapter,&device)));
#ifdef J250_PHONE13
    device.Interface=D3DWDDM1_3_DDI_INTERFACE_VERSION;
    device.Version=D3DWDDM1_3_DDI_BUILD_VERSION<<16;
#else
    device.Interface=D3D11_0_DDI_INTERFACE_VERSION;
    device.Version=D3D11_0_DDI_BUILD_VERSION<<16;
#endif
    T(!af.pfnCreateDevice(open.hAdapter,&device));
#ifdef J250_PHONE13
    UINT quality=0;
    _Static_assert(offsetof(D3DWDDM1_3DDI_DEVICEFUNCS,pfnCheckCounterInfo)==0x184,"WP ARM counter slot");
    D3D10DDI_COUNTER_INFO counters;
    memset(&counters,0xff,sizeof(counters));
    T(f.pfnCheckCounterInfo && f.pfnCheckCounter);
    f.pfnCheckCounterInfo(d,&counters);
    T(!counters.LastDeviceDependentCounter&&!counters.NumSimultaneousCounters&&!counters.NumDetectableParallelUnits);
    T(dx13.pfnPresent1&&dx13.pfnPresent1(NULL)==E_INVALIDARG);
    {
        static Texture primary[2];
        BOOL direct=TRUE;
        for(UINT i=0;i<2;i++){
            primary[i].owner=&storage;primary[i].allocation=i+1;
            primary[i].width=540;primary[i].height=960;
            primary[i].format=DXGI_FORMAT_B8G8R8A8_UNORM;
            primary[i].bind=D3D10_DDI_BIND_PRESENT;
        }
        D3D10DDI_HRESOURCE a={primary},b={primary+1};
        f.pfnCheckDirectFlipSupport(d,a,b,0,&direct);
#ifdef J250_FORCE_COMPOSITION
        T(!direct);
#else
        T(direct);
#endif
        primary[0].height=783;
        f.pfnCheckDirectFlipSupport(d,a,b,0,&direct);
        T(!direct);
    }
    f.pfnCheckMultisampleQualityLevels(d,DXGI_FORMAT_B8G8R8A8_UNORM,1,0,&quality);
    T(quality==1);
    f.pfnCheckMultisampleQualityLevels(d,DXGI_FORMAT_B8G8R8A8_UNORM,1,1,&quality);
    T(!quality);
#endif
    res.pMipInfoList=&mip;res.MipLevels=res.ArraySize=res.SampleDesc.Count=1;
    res.BindFlags=D3D10_DDI_BIND_RENDER_TARGET;res.ResourceDimension=D3D10DDIRESOURCE_TEXTURE2D;
    res.Format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    T(f.pfnCalcPrivateResourceSize(d,&res)==sizeof(Texture));
    /* A typeless source must accept the matching typed view and copy to
     * the typed destination without changing channel order. */
    res.Format=bgra?DXGI_FORMAT_B8G8R8A8_TYPELESS:DXGI_FORMAT_R8G8B8A8_TYPELESS;
    f.pfnCreateResource(d,&res,src,(D3D10DDI_HRTRESOURCE){(HANDLE)10});T(!error);
    res.Format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    f.pfnCreateResource(d,&res,dst,(D3D10DDI_HRTRESOURCE){(HANDLE)11});T(!error);
    rt.hDrvResource=src;rt.Format=res.Format;rt.ResourceDimension=res.ResourceDimension;rt.Tex2D.ArraySize=1;
    f.pfnCreateRenderTargetView(d,&rt,v,(D3D10DDI_HRTRENDERTARGETVIEW){0});T(!error);
    f.pfnDestroyResource(d,src);T(error==E_INVALIDARG);error=0;
    f.pfnResourceCopy(d,src,src);T(error==E_INVALIDARG&&!calls);error=0;
    f.pfnClearRenderTargetView(d,v,rgba);T(!error);
    f.pfnResourceCopy(d,dst,src);T(!error && calls==2 && ITKmdExecuted()==2);
    for(i=0;i<1024;i++){
        UINT x=i%TEST_ROW_WORDS,y=i/TEST_ROW_WORDS;
        T(pixels[0][i]==(x<16&&y<16?color:0)&&pixels[1][i]==pixels[0][i]);
    }
#ifndef PHONE_TEST
    DXGI_DDI_ARG_PRESENT p={0};
    {
        static Shader oldShader,newShader;
        oldShader.ir3Bytes=oldShader.ir3Bin.bytes=4;
        oldShader.ir3Words[0]=0x1234;oldShader.gpuAlloc=28;
        memcpy(storage.tgsiBuf,"AA",2);
        cacheShader(&storage,&oldShader,2,TRUE);
        storage.tgsiBuf[1]='a'; /* same cache slot, different shader */
        T(!cacheShader(&storage,&newShader,2,FALSE));
        storage.tgsiBuf[1]='A';
        T(cacheShader(&storage,&newShader,2,FALSE)&&newShader.ir3Ready&&
          newShader.ir3Words[0]==0x1234&&!newShader.gpuAlloc&&!newShader.ir3Bin.words);
    }
    DXGI_DDI_HRESOURCE pair[2]={(UINT_PTR)tex,(UINT_PTR)(tex+1)};
    DXGI_DDI_ARG_ROTATE_RESOURCE_IDENTITIES rot={(UINT_PTR)&storage,pair,2};
    UINT support=0;
    f.pfnCheckFormatSupport(d,res.Format,&support);T(support==(D3D10_DDI_FORMAT_SUPPORT_RENDERTARGET|D3D10_DDI_FORMAT_SUPPORT_BLENDABLE|D3D10_DDI_FORMAT_SUPPORT_SHADER_SAMPLE));
    f.pfnCheckMultisampleQualityLevels(d,res.Format,4,&support);T(!support);
    f.pfnFlush(d);T(!error);
    T(!dx.pfnRotateResourceIdentities(&rot)&&tex[0].allocation==11);
    T(!dx.pfnRotateResourceIdentities(&rot)&&tex[0].allocation==10);
    DXGI_DDI_ARG_PRESENTSURFACE surfaces[]={{pair[0],0},{pair[0],0},{pair[1],0}};
    DXGI_DDI_ARG_PRESENT1 group={0};
    group.hDevice=rot.hDevice;group.phSurfacesToPresent=surfaces;group.Flags.Blt=1;
    group.pDXGIContext=(PVOID)0x6211;
    T(present13(&group)==E_INVALIDARG);
    group.SurfacesToPresent=3;group.hDstResource=pair[0];
    T(present13(&group)==E_INVALIDARG);
    group.hDstResource=0;surfaces[2].SubResourceIndex=1;
    T(present13(&group)==E_INVALIDARG&&!groupedPresents);
    surfaces[2].SubResourceIndex=0;
    T(present13(&group)==S_OK&&groupedPresents==1);
    p.hDevice=rot.hDevice;p.hSurfaceToPresent=pair[0];p.hDstResource=pair[1];
    p.pDXGIContext=(PVOID)0x6210;p.Flags.Flip=1;
    T(dx.pfnPresent(&p)==DXGI_ERROR_UNSUPPORTED);
    p.Flags.Value=1;p.SrcSubResourceIndex=1;
    T(dx.pfnPresent(&p)==E_INVALIDARG&&ITKmdExecuted()==2);
    p.SrcSubResourceIndex=0;
    T(!dx.pfnPresent(&p)&&ITKmdExecuted()==5);
    for(i=0;i<1024;i++){
        UINT x=i%TEST_ROW_WORDS,y=i/TEST_ROW_WORDS;
        UINT copy=(x>=3&&x<6&&y>=4&&y<7)||(x>=9&&x<13&&y>=8&&y<10);
        T(pixels[1][i]==(x>=16||y>=16?0:copy?color:0x12345678u));
    }
    extern uint32_t ITKmdGdiTest(void);
    T(!ITKmdGdiTest() && ITKmdExecuted()==8);
    for(i=0;i<1024;i++){
        UINT x=i%TEST_ROW_WORDS,y=i/TEST_ROW_WORDS;
        UINT copy=(x>=2&&x<4&&y>=3&&y<5)||(x>=10&&y>=11);
        T(pixels[1][i]==(x>=16||y>=16?0:copy?color:0x76543210u));
    }
#endif
#ifndef PHONE_TEST
    {
        UINT input[6]={1,2,0xfeed,3,4,0xbeef};
        D3D10_DDI_BOX box={1,2,0,3,4,1};
        /* Model a 16x16 chain in the 4 KiB mock allocation. Mip 2 starts
         * after 16+8 aligned rows, and its own bounds are only 4x4. */
        tex[0].levels=3;
        f.pfnResourceUpdateSubresourceUP(d,src,2,&box,input,12,0);
        T(!error&&!mapped&&pixels[0][TEST_PIXEL(1,26)]==1&&pixels[0][TEST_PIXEL(2,27)]==4);
        T(pixels[0][TEST_PIXEL(1,2)]==color&&pixels[0][TEST_PIXEL(3,26)]==0);
        box.bottom=5;
        f.pfnResourceUpdateSubresourceUP(d,src,2,&box,input,12,0);
        T(error==E_INVALIDARG&&!mapped);error=0;
        box.bottom=4;
        f.pfnResourceUpdateSubresourceUP(d,src,3,&box,input,12,0);
        T(error==E_INVALIDARG&&!mapped);error=0;
        tex[0].levels=1;
        {
            BYTE uv[]={1,2,3,4,0xee,5,6,7,8};
            DXGI_FORMAT saved=tex[0].format;
            tex[0].expandedRG8=1;tex[0].format=DXGI_FORMAT_R8G8B8A8_UNORM;
            f.pfnResourceUpdateSubresourceUP(d,src,0,&box,uv,3,0);
            T(error==E_INVALIDARG&&!mapped);error=0;
            f.pfnResourceUpdateSubresourceUP(d,src,0,&box,uv,5,0);
            T(!error&&!mapped&&pixels[0][TEST_PIXEL(1,2)]==0xff000201u&&
              pixels[0][TEST_PIXEL(2,3)]==0xff000807u&&pixels[0][TEST_PIXEL(3,3)]==color);
            tex[0].expandedRG8=0;tex[0].format=saved;
        }
        f.pfnResourceUpdateSubresourceUP(d,src,0,&box,input,12,0);
        T(!error&&!mapped&&pixels[0][TEST_PIXEL(1,2)]==1&&pixels[0][TEST_PIXEL(2,2)]==2&&pixels[0][TEST_PIXEL(1,3)]==3&&pixels[0][TEST_PIXEL(2,3)]==4);
        f.pfnResourceCopyRegion(d,dst,0,4,5,0,src,0,&box);
        T(!error&&ITKmdExecuted()==9&&pixels[1][TEST_PIXEL(4,5)]==1&&pixels[1][TEST_PIXEL(5,6)]==4);
        f.pfnResourceCopyRegion(d,dst,0,15,5,0,src,0,&box);
        T(error==E_INVALIDARG&&ITKmdExecuted()==9);error=0;
        J250_PRIMARY_DESC desc={0};
        D3DDDI_OPENALLOCATIONINFO info={10,&desc,sizeof(desc)};
        D3D10DDIARG_OPENRESOURCE openArgs={0};static Texture alias;
        openArgs.NumAllocations=1;openArgs.pOpenAllocationInfo=&info;
        desc.Desc.size=sizeof(desc.Desc);desc.Desc.version=J250_RENDER_ABI_VERSION;
        desc.Desc.kind=J250_RENDER_TEXTURE2D;desc.Desc.levels=desc.Desc.array_size=1;
        desc.Desc.format=J250_RENDER_FORMAT_BGRA8;desc.Desc.width=540;desc.Desc.height=960;
        desc.Desc.bind_flags=J250_RENDER_BIND_COPY_DESTINATION|J250_RENDER_BIND_RENDER_TARGET;
        T(f.pfnCalcPrivateOpenedResourceSize(d,&openArgs)==sizeof(Texture));
        f.pfnOpenResource(d,&openArgs,(D3D10DDI_HRESOURCE){&alias},(D3D10DDI_HRTRESOURCE){(HANDLE)10});
        T(error==E_INVALIDARG&&!alias.owner);error=0;desc.Tag=PRIMARY_TAG;
        f.pfnOpenResource(d,&openArgs,(D3D10DDI_HRESOURCE){&alias},(D3D10DDI_HRTRESOURCE){(HANDLE)10});
        T(!error&&alias.owner==&storage&&alias.allocation==10&&alias.width==540&&alias.height==960);
    }
#endif
#ifndef PHONE_TEST
    {
        static Texture vb,output;
        static View colorView;
        D3D10DDI_HRESOURCE vertex={&vb},colorTarget={&output};
        D3D10DDI_HRENDERTARGETVIEW colorHandle={&colorView};
        UINT stride=32,offset=0;
        FLOAT points[48]={-.5f,-.5f,.5f,1,1,0,0,1, 0,.5f,.5f,1,1,0,0,1, .5f,-.5f,.5f,1,1,0,0,1};
        memcpy(points+24,points,96);
        D3D10_DDIARG_SUBRESOURCE_UP initial={points,0,0};
        D3D10DDI_MIPINFO dim={192,1,1,192,1,1};
        D3D11DDIARG_CREATERESOURCE b={0};
        b.ResourceDimension=D3D10DDIRESOURCE_BUFFER;b.BindFlags=D3D10_DDI_BIND_VERTEX_BUFFER;
        b.Usage=D3D10_DDI_USAGE_IMMUTABLE;b.pMipInfoList=&dim;b.pInitialDataUP=&initial;
        b.ArraySize=b.MipLevels=1;
        mip.TexelWidth=mip.PhysicalWidth=32;res.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        res.BindFlags|=D3D10_DDI_BIND_PRESENT;
        f.pfnCreateResource(d,&res,colorTarget,(D3D10DDI_HRTRESOURCE){(HANDLE)12});T(!error);
        rt.hDrvResource=colorTarget;rt.Format=res.Format;
        f.pfnCreateRenderTargetView(d,&rt,colorHandle,(D3D10DDI_HRTRENDERTARGETVIEW){0});T(!error);
        f.pfnSetRenderTargets(d,&colorHandle,1,0,(D3D10DDI_HDEPTHSTENCILVIEW){0},NULL,NULL,1,0,0,0);
        f.pfnIaSetTopology(d,D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        static Shader shaders[2];
        D3D10DDI_HSHADER vs={shaders},ps={shaders+1};
        f.pfnCreateVertexShader(d,bgra?sm4solidvs:vsCode,vs,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnCreatePixelShader(d,bgra?sm4solidps:psCode,ps,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnVsSetShader(d,vs);f.pfnPsSetShader(d,ps);T(!error);
        f.pfnCreateResource(d,&b,vertex,(D3D10DDI_HRTRESOURCE){(HANDLE)13});T(!error);
        f.pfnIaSetVertexBuffers(d,0,1,&vertex,&stride,&offset);T(!error);
        UINT before=calls;
        f.pfnDraw(d,6,0);
        T(!error&&calls==before+2&&ITKmdExecuted()==15);
        f.pfnDestroyResource(d,vertex);
        f.pfnDestroyShader(d,vs);f.pfnDestroyShader(d,ps);
        static Texture sampled;
        D3D10DDI_HRESOURCE sampleResource={&sampled};
        res.BindFlags=D3D10_DDI_BIND_SHADER_RESOURCE;
        f.pfnCreateResource(d,&res,sampleResource,(D3D10DDI_HRTRESOURCE){(HANDLE)14});T(!error);
        D3D11DDIARG_CREATESHADERRESOURCEVIEW srv={0};
        srv.hDrvResource=sampleResource;srv.ResourceDimension=res.ResourceDimension;
        srv.Format=res.Format;srv.Tex2D.MipLevels=srv.Tex2D.ArraySize=1;
        View inputView={0};D3D10DDI_HSHADERRESOURCEVIEW ih={&inputView};
        f.pfnCreateShaderResourceView(d,&srv,ih,(D3D10DDI_HRTSHADERRESOURCEVIEW){0});
        f.pfnPsSetShaderResources(d,0,1,&ih);T(!error&&sampled.views==1);
        f.pfnPsSetShaderResources(d,127,1,&ih);T(!error&&storage.inputs[127]==&inputView);
        Sampler sampler={0};D3D10DDI_HSAMPLER sh={&sampler};
        D3D10_DDI_SAMPLER_DESC sd={0};
        sd.Filter=D3D10_DDI_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU=D3D10_DDI_TEXTURE_ADDRESS_BORDER;sd.AddressV=D3D10_DDI_TEXTURE_ADDRESS_MIRROR;
        f.pfnCreateSampler(d,&sd,sh,(D3D10DDI_HRTSAMPLER){0});T(!error&&sampler.bits==39);error=0;
        sd.AddressU=D3D10_DDI_TEXTURE_ADDRESS_WRAP;
        f.pfnCreateSampler(d,&sd,sh,(D3D10DDI_HRTSAMPLER){0});T(!error&&sampler.bits==39);
        f.pfnPsSetSamplers(d,0,1,&sh);
        f.pfnPsSetSamplers(d,15,1,&sh);T(!error&&storage.samplers[15]==&sampler);
        f.pfnVsSetSamplers(d,15,1,&sh);
        f.pfnGsSetSamplers(d,0,1,&sh);
        T(!error&&storage.stageSamplers[0][15]==&sampler&&storage.stageSamplers[1][0]==&sampler);
        T(!storage.stageSamplers[0][0]&&!storage.stageSamplers[1][15]);
        f.pfnCreateVertexShader(d,bgra?sm4texvs:texvs,vs,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnCreatePixelShader(d,bgra?sm4texps:texps,ps,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnVsSetShader(d,vs);f.pfnPsSetShader(d,ps);T(!error);
        FLOAT tv[30]={-1,-1,.5f,1,1,1,1,1,0,1, 0,1,.5f,1,1,1,1,1,.5f,0, 1,-1,.5f,1,1,1,1,1,1,1};
        stride=40;initial.pSysMem=tv;dim.TexelWidth=dim.PhysicalWidth=sizeof(tv);
        f.pfnCreateResource(d,&b,vertex,(D3D10DDI_HRTRESOURCE){(HANDLE)13});
        f.pfnIaSetVertexBuffers(d,0,1,&vertex,&stride,&offset);T(!error);
        Layout layout={0};Raster raster={0};Depth depth={0};
        D3D10DDI_HELEMENTLAYOUT lh={&layout};D3D10DDI_HRASTERIZERSTATE rh={&raster};
        D3D10DDI_HDEPTHSTENCILSTATE dh={&depth};
        D3D10DDIARG_INPUT_ELEMENT_DESC elements[3]={0};
        for(UINT e=0;e<3;e++){
            elements[e].InputRegister=e;elements[e].AlignedByteOffset=e*16;
            elements[e].Format=e==2?DXGI_FORMAT_R32G32_FLOAT:DXGI_FORMAT_R32G32B32A32_FLOAT;
        }
        D3D10DDIARG_CREATEELEMENTLAYOUT il={elements,3};
        f.pfnCreateElementLayout(d,&il,lh,(D3D10DDI_HRTELEMENTLAYOUT){0});T(!error&&layout.owner==&storage&&layout.mask==7&&
            layout.element[2].offset==32&&j250_input_size(layout.element[2].format)==8);
        f.pfnIaSetInputLayout(d,lh);
        D3D10_DDI_RASTERIZER_DESC rd={0};rd.FillMode=D3D10_DDI_FILL_SOLID;rd.CullMode=D3D10_DDI_CULL_NONE;
        rd.ScissorEnable=TRUE;rd.DepthClipEnable=TRUE;
        f.pfnCreateRasterizerState(d,&rd,rh,(D3D10DDI_HRTRASTERIZERSTATE){0});
        f.pfnSetRasterizerState(d,rh);
        D3D10_DDI_DEPTH_STENCIL_DESC ds={0};
        f.pfnCreateDepthStencilState(d,&ds,dh,(D3D10DDI_HRTDEPTHSTENCILSTATE){0});
        f.pfnSetDepthStencilState(d,dh,0);T(!error);
        D3D10_DDI_VIEWPORT vp={4,2,24,12,0,1};
        RECT clip={6,1,40,12};
        RECT clips[16]={{6,1,40,12},{0,0,1,1}};
        f.pfnSetScissorRects(d,16,0,clips);
        T(!error&&storage.hasScissor&&storage.scissor.right==40);
        f.pfnSetViewports(d,1,0,&vp);f.pfnSetScissorRects(d,1,0,&clip);
        D3D10_1_DDI_BLEND_DESC blend={0};Blend state={0};
        D3D10DDI_HBLENDSTATE bh={&state};
        D3D10_DDI_RENDER_TARGET_BLEND_DESC1 *br=&blend.RenderTarget[0];
        br->RenderTargetWriteMask=15;br->BlendEnable=1;
        br->BlendOp=br->BlendOpAlpha=D3D10_DDI_BLEND_OP_ADD;
        br->SrcBlend=br->SrcBlendAlpha=D3D10_DDI_BLEND_ONE;
        br->DestBlend=br->DestBlendAlpha=D3D10_DDI_BLEND_INV_SRC_ALPHA;
        f.pfnCreateBlendState(d,&blend,bh,(D3D10DDI_HRTBLENDSTATE){0});T(!error&&state.mode==1);
        f.pfnSetBlendState(d,bh,NULL,0);f.pfnDraw(d,3,0);T(!error&&ITKmdExecuted()==15);
        f.pfnSetBlendState(d,bh,NULL,~0U);
        f.pfnDraw(d,3,0);
#ifdef J250_RT_BATCH_FIXED
        T(storage.stagedDraws&&ITKmdExecuted()==15);
        flushImmediate(d);
#endif
        T(!error&&ITKmdExecuted()==18);
        /* Exercise both sides of the 192-vertex preflight cache boundary. */
        f.pfnDrawInstanced(d,3,64,0,0);T(!error&&ITKmdExecuted()==210);
        f.pfnDrawInstanced(d,3,65,0,0);
#ifdef J250_RT_BATCH_FIXED
        flushImmediate(d);
#endif
        T(!error&&ITKmdExecuted()==405);
        f.pfnDestroyDepthStencilState(d,dh);f.pfnDestroyRasterizerState(d,rh);
        f.pfnDestroyElementLayout(d,lh);
        f.pfnDestroyBlendState(d,bh);T(!storage.blend);
        f.pfnDestroySampler(d,sh);f.pfnDraw(d,3,0);T(error==E_INVALIDARG&&ITKmdExecuted()==405&&!storage.samplers[15]);error=0;
        T(!storage.stageSamplers[0][15]&&!storage.stageSamplers[1][0]);
        f.pfnDestroyShaderResourceView(d,ih);T(!sampled.views&&!storage.inputs[0]&&!storage.inputs[127]);
        f.pfnDestroyResource(d,sampleResource);f.pfnDestroyShader(d,vs);f.pfnDestroyShader(d,ps);
        f.pfnDestroyResource(d,vertex);f.pfnDestroyRenderTargetView(d,colorHandle);
        f.pfnDestroyResource(d,colorTarget);T(!error);
    }
#endif
#ifdef PHONE_TEST
    {
        Layout layout={0};D3D10DDI_HELEMENTLAYOUT lh={&layout};
        D3D10DDIARG_INPUT_ELEMENT_DESC elements[16]={0};
        D3D10DDIARG_CREATEELEMENTLAYOUT il={0};
        f.pfnCreateElementLayout(d,&il,lh,(D3D10DDI_HRTELEMENTLAYOUT){0});
        T(!error&&layout.owner==&storage&&!layout.mask);
        f.pfnDestroyElementLayout(d,lh);
        for(UINT i=0;i<16;i++){
            elements[i].InputRegister=i;elements[i].AlignedByteOffset=i*8;
            elements[i].Format=DXGI_FORMAT_R16G16B16A16_SINT;
        }
        il.pVertexElements=elements;il.NumElements=16;
        f.pfnCreateElementLayout(d,&il,lh,(D3D10DDI_HRTELEMENTLAYOUT){0});
        T(!error&&layout.mask==65535&&layout.element[15].offset==120);
        f.pfnDestroyElementLayout(d,lh);
        static Shader shader[2];static Texture vertex;
        D3D10DDI_HSHADER vs={shader},ps={shader+1};
        D3D10DDI_HRESOURCE vb={&vertex};
        D3D10DDI_HSHADERRESOURCEVIEW ih={0};View input={0};ih.pDrvPrivate=&input;
        D3D11DDIARG_CREATESHADERRESOURCEVIEW srv={0};
        f.pfnDestroyResource(d,dst);T(!error);
        res.BindFlags=D3D10_DDI_BIND_SHADER_RESOURCE;
        f.pfnCreateResource(d,&res,dst,(D3D10DDI_HRTRESOURCE){(HANDLE)11});T(!error);
        srv.hDrvResource=dst;srv.ResourceDimension=res.ResourceDimension;srv.Format=res.Format;
        srv.Tex2D.MipLevels=srv.Tex2D.ArraySize=1;
        f.pfnCreateShaderResourceView(d,&srv,ih,(D3D10DDI_HRTSHADERRESOURCEVIEW){0});
        f.pfnPsSetShaderResources(d,0,1,&ih);
        f.pfnSetRenderTargets(d,&v,1,0,(D3D10DDI_HDEPTHSTENCILVIEW){0},NULL,NULL,1,0,0,0);
        f.pfnIaSetTopology(d,D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        f.pfnCreateVertexShader(d,sm4texvs,vs,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnCreatePixelShader(d,sm4texps,ps,(D3D10DDI_HRTSHADER){0},NULL);
        f.pfnVsSetShader(d,vs);f.pfnPsSetShader(d,ps);
        T(!error&&shader[0].textured&&shader[1].textured);
        Sampler sampler={0};D3D10DDI_HSAMPLER sh={&sampler};D3D10_DDI_SAMPLER_DESC sd={0};
        sd.Filter=D3D10_DDI_FILTER_MIN_MAG_MIP_POINT;
        sd.AddressU=sd.AddressV=sd.AddressW=D3D10_DDI_TEXTURE_ADDRESS_CLAMP;
        f.pfnCreateSampler(d,&sd,sh,(D3D10DDI_HRTSAMPLER){0});f.pfnPsSetSamplers(d,0,1,&sh);T(!error);
        FLOAT tv[30]={-1,-1,.5f,1,1,1,1,1,0,1, 0,1,.5f,1,1,1,1,1,.5f,0, 1,-1,.5f,1,1,1,1,1,1,1};
        UINT stride=40,offset=0;
        D3D10_DDIARG_SUBRESOURCE_UP initial={tv,0,0};
        D3D10DDI_MIPINFO dim={120,1,1,120,1,1};
        D3D11DDIARG_CREATERESOURCE b={0};
        b.ResourceDimension=D3D10DDIRESOURCE_BUFFER;b.BindFlags=D3D10_DDI_BIND_VERTEX_BUFFER;
        b.Usage=D3D10_DDI_USAGE_IMMUTABLE;b.pMipInfoList=&dim;b.pInitialDataUP=&initial;
        b.ArraySize=b.MipLevels=1;
        f.pfnCreateResource(d,&b,vb,(D3D10DDI_HRTRESOURCE){(HANDLE)13});
        f.pfnIaSetVertexBuffers(d,0,1,&vb,&stride,&offset);T(!error);
        f.pfnDraw(d,3,0);T(!error&&ITKmdExecuted()==5);
        f.pfnDestroyResource(d,vb);f.pfnDestroySampler(d,sh);
        f.pfnDestroyShader(d,vs);f.pfnDestroyShader(d,ps);
        f.pfnDestroyShaderResourceView(d,ih);T(!error);
    }
#endif
#if defined(J250_PHONE13) || !defined(PHONE_TEST)
    DXGI_DDI_ARG_BLT blt={0};
    blt.hDevice=(UINT_PTR)&storage;blt.hSrcResource=(UINT_PTR)tex;blt.hDstResource=(UINT_PTR)(tex+1);
    blt.DstRight=blt.DstBottom=16;blt.Flags.Present=1;
    pixels[0][TEST_PIXEL(7,8)]=0x1234abcdu;pixels[1][TEST_PIXEL(7,8)]=0;
#ifdef J250_PHONE13
    T(!dx13.pfnBlt(&blt));
#else
    T(!dx.pfnBlt(&blt));
#endif
    T(!error&&pixels[1][TEST_PIXEL(7,8)]==0x1234abcdu);
#endif
#ifndef PHONE_TEST
    static Texture inset;
    D3D10DDI_HRESOURCE small={&inset};
    D3D10DDI_MIPINFO dims={7,5,1,7,5,1};
    D3D11DDIARG_CREATERESOURCE desc=res;desc.pMipInfoList=&dims;desc.Format=tex[1].format;
    f.pfnCreateResource(d,&desc,small,(D3D10DDI_HRTRESOURCE){(HANDLE)14});T(!error);
    for(i=0;i<1024;i++){pixels[3][i]=0x12340000u+i;pixels[1][i]=0xdeadbeefu;}
    blt.hSrcResource=(UINT_PTR)&inset;blt.DstLeft=3;blt.DstTop=4;blt.DstRight=10;blt.DstBottom=9;
    T(!dx.pfnBlt(&blt)&&!error);
    for(i=0;i<1024;i++){
        UINT x=i%TEST_ROW_WORDS,y=i/TEST_ROW_WORDS;
        T(pixels[1][i]==(x>=3&&x<10&&y>=4&&y<9?pixels[3][TEST_PIXEL(x-3,y-4)]:0xdeadbeefu));
    }
    UINT submitted=calls;
    blt.Flags.Stretch=1;T(dx.pfnBlt(&blt)==DXGI_ERROR_UNSUPPORTED);
    blt.Flags.Stretch=0;blt.DstRight=11;T(dx.pfnBlt(&blt)==DXGI_ERROR_UNSUPPORTED);
    blt.DstLeft=10;blt.DstRight=17;T(dx.pfnBlt(&blt)==E_INVALIDARG&&calls==submitted);
    f.pfnDestroyResource(d,small);T(!error);
#endif
    UINT expected=calls+1;
    broken=1;f.pfnResourceCopy(d,dst,src);T(error==E_FAIL && calls==expected);
    error=0;f.pfnClearRenderTargetView(d,v,rgba);T(error==E_FAIL && calls==expected);error=0;
    f.pfnDestroyRenderTargetView(d,v);f.pfnDestroyResource(d,src);f.pfnDestroyResource(d,dst);
    f.pfnDestroyDevice(d);T(!error);T(!ITKmdDestroyDevice());
    T(!af.pfnCloseAdapter(open.hAdapter));T(!ITKmdShutdown());return 0;
}


#ifndef PHONE_TEST
#include "test_11_1.inc"
#endif
