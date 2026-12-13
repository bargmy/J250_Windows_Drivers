/* SPDX-License-Identifier: MIT
 * Standalone ARM32 DLL test. Runtime and kernel services are test doubles.
 * The draw path uses a real display adapter and private WDDM escape.
 */
#define PHONE_TEST
#include "draw_fixture.inc"
#include "programs.h"
HRESULT beginFrames(BOOL bgra);
HRESULT mapFrame(void **out);
void unmapFrame(void);
HRESULT clearFrame(UINT color);
HRESULT copyFrame(void);
void endFrames(void);
static UINT executed,active;
uint32_t ITKmdInitialize(void){return 0;}
uint32_t ITKmdShutdown(void){return active;}
uint32_t ITKmdCreateDevice(void){return 0;}
uint32_t ITKmdDestroyDevice(void){return 0;}
uint32_t ITKmdCreateContext(void){return 0;}
uint32_t ITKmdDestroyContext(void){return 0;}
uint32_t ITKmdAssertions(void){return 0;}
uint32_t ITKmdError(void){return 0;}
uint32_t ITKmdExecuted(void){return executed;}
uint32_t ITKmdQuery(void *out,uint32_t size){
    struct j250_render_adapter_info i={32,J250_RENDER_USER_ABI_VERSION,J250_RENDER_ADAPTER_MAGIC,
        J250_RENDER_USER_COMMAND_MASK,64,128,0,0};
    if(size!=sizeof(i))return E_FAIL;
    memcpy(out,&i,size);return 0;
}
uint32_t ITKmdAllocate(uint32_t id,const void *data,uint32_t bytes,void *backing,uint32_t len){
    const struct j250_render_resource_desc *d=data;
    if(bytes!=64 || d->width!=64 || d->height!=64 || d->kind!=J250_RENDER_TEXTURE2D ||
       id<10 || id>11 || backing!=pixels[id-10] || len!=16384 || active&(1u<<id))return E_FAIL;
    active|=1u<<id;return 0;
}
uint32_t ITKmdDestroyAllocation(uint32_t id){
    if(id<10 || id>11 || !(active&(1u<<id)))return E_FAIL;
    active&=~(1u<<id);return 0;
}
uint32_t ITKmdRender(const void *wire,uint32_t len,const void *list,uint32_t n){
    const Batch *b=wire;const UINT *w=b->command.word;
    const D3DDDI_ALLOCATIONLIST *l=list;
    if(len!=sizeof(Batch)||b->header.magic!=J250_RENDER_USER_BATCH_MAGIC||
       b->header.version!=J250_RENDER_USER_ABI_VERSION||b->header.command_count!=1||
       b->header.total_bytes!=len||w[1]!=64||l[0].hAllocation!=10||active!=0xc00)return E_FAIL;
    if(w[0]==J250_RENDER_CLEAR_TEXTURE2D && n==1 && l[0].WriteOperation && !w[2] && w[6]==64 && w[7]==64){
        if(FAILED(clearFrame(w[8])))return E_FAIL;
    }else if(w[0]==J250_RENDER_COPY_TEXTURE2D && n==2 && !l[0].WriteOperation &&
       l[1].hAllocation==11 && l[1].WriteOperation && !w[2] && w[3]==1 && w[10]==64 && w[11]==64){
        if(FAILED(copyFrame()))return E_FAIL;
    }else return E_FAIL;
    executed++;return 0;
}

static PFND3DKMT_ESCAPE submit;
static D3DKMT_HANDLE adapter;
static NTSTATUS lastStatus;
static HRESULT APIENTRY dispatch(HANDLE h,const D3DDDICB_ESCAPE *a){
    D3DKMT_ESCAPE q={0};
    q.hAdapter=adapter;q.Type=D3DKMT_ESCAPE_DRIVERPRIVATE;q.Flags=a->Flags;
    q.pPrivateDriverData=a->pPrivateDriverData;q.PrivateDriverDataSize=a->PrivateDriverDataSize;
    lastStatus=submit(&q);
    return lastStatus<0?E_FAIL:S_OK;
}
static BOOL locked;
static HRESULT APIENTRY lockTarget(HANDLE h,D3DDDICB_LOCK *l){
    if(locked || l->hAllocation!=10 || active!=0xc00 || !l->Flags.WriteOnly || !l->Flags.LockEntire)return E_FAIL;
    HRESULT hr=mapFrame(&l->pData);locked=SUCCEEDED(hr);return hr;
}
static HRESULT APIENTRY unlockTarget(HANDLE h,const D3DDDICB_UNLOCK *l){
    if(!locked || l->NumAllocations!=1 || *l->phAllocations!=10)return E_FAIL;
    unmapFrame();locked=FALSE;return S_OK;
}
HRESULT displayFrame(UINT *readback);
static UINT run(UINT bgra){
    executed=active=slot=error=0;
    static D3D10_2DDI_ADAPTERFUNCS af;
    static D3DDDI_ADAPTERCALLBACKS ac;
    static D3DDDI_DEVICECALLBACKS cb;
    static D3D11DDI_CORELAYER_DEVICECALLBACKS layer;
    static D3D11DDI_DEVICEFUNCS f;
    static Device storage;
    static Texture tex[2];
    static View view;
    D3D10DDIARG_OPENADAPTER open={0};D3D10DDIARG_CREATEDEVICE device={0};
    D3D10DDI_HDEVICE d={&storage};D3D10DDI_HRESOURCE src={tex},dst={tex+1};
    D3D10DDI_HRENDERTARGETVIEW v={&view};
    D3D11DDIARG_CREATERESOURCE res={0};D3D10DDIARG_CREATERENDERTARGETVIEW rt={0};
    D3D10DDI_MIPINFO mip={64,64,1,64,64,1};
    UINT n=0,i;UINT64 version[2]={0};
    FLOAT rgba[4]={1.25f,0.5f,-1.0f,0.25f};

    T(!ITKmdInitialize());ac.pfnQueryAdapterInfoCb=query;
    open.pAdapterFuncs_2=&af;open.pAdapterCallbacks=&ac;
    reject=1;T(FAILED(OpenAdapter10_2(&open)));reject=0;
    T(OpenAdapter10_2(&open)==S_OK);
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,NULL)&&n==2);
    T(!af.pfnGetSupportedVersions(open.hAdapter,&n,version)&&n==2&&
        version[0]==D3D11_1_DDI_SUPPORTED&&version[1]==D3D11_0_DDI_SUPPORTED);
    cb.pfnLockCb=lockTarget;cb.pfnUnlockCb=unlockTarget;cb.pfnEscapeCb=dispatch;cb.pfnCreateContextCb=context;cb.pfnDestroyContextCb=drop;
    cb.pfnAllocateCb=allocate;cb.pfnDeallocateCb=release;cb.pfnRenderCb=render;
    layer.pfnSetErrorCb=setError;device.hDrvDevice=d;device.p11DeviceFuncs=&f;
    device.hRTDevice.handle=(HANDLE)1;device.pKTCallbacks=&cb;device.p11UMCallbacks=&layer;
    T(!ITKmdCreateDevice());
    device.Interface=D3D10_0_DDI_INTERFACE_VERSION;
    T(FAILED(af.pfnCreateDevice(open.hAdapter,&device)));
    device.Interface=D3D11_0_DDI_INTERFACE_VERSION;
    device.Version=D3D11_0_DDI_BUILD_VERSION<<16;
    T(!af.pfnCreateDevice(open.hAdapter,&device));
    res.pMipInfoList=&mip;res.MipLevels=res.ArraySize=res.SampleDesc.Count=1;
    res.BindFlags=D3D10_DDI_BIND_RENDER_TARGET;res.ResourceDimension=D3D10DDIRESOURCE_TEXTURE2D;
    res.Format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    T(f.pfnCalcPrivateResourceSize(d,&res)==sizeof(Texture));
    f.pfnCreateResource(d,&res,src,(D3D10DDI_HRTRESOURCE){(HANDLE)10});T(!error);
    f.pfnCreateResource(d,&res,dst,(D3D10DDI_HRTRESOURCE){(HANDLE)11});T(!error);
    rt.hDrvResource=src;rt.Format=res.Format;rt.ResourceDimension=res.ResourceDimension;rt.Tex2D.ArraySize=1;
    f.pfnCreateRenderTargetView(d,&rt,v,(D3D10DDI_HRTRENDERTARGETVIEW){0});T(!error);

    static Texture data;
    D3D10DDI_HRESOURCE vertex={&data};
    UINT stride=32,offset=0,prior=0;
    float points[48]={-0.5f,-0.5f,0.5f,1, 1,0,0,1, 0,0.5f,0.5f,1, 1,0,0,1, 0.5f,-0.5f,0.5f,1, 1,0,0,1};
    D3D10_DDIARG_SUBRESOURCE_UP init={points,0,0};
    D3D10DDI_MIPINFO dim={192,1,1,192,1,1};
    D3D11DDIARG_CREATERESOURCE buffer={0};
    buffer.ResourceDimension=D3D10DDIRESOURCE_BUFFER;
    buffer.BindFlags=D3D10_DDI_BIND_VERTEX_BUFFER;buffer.Usage=D3D10_DDI_USAGE_IMMUTABLE;
    buffer.pMipInfoList=&dim;buffer.pInitialDataUP=&init;buffer.ArraySize=buffer.MipLevels=1;
    f.pfnSetRenderTargets(d,&v,1,0,(D3D10DDI_HDEPTHSTENCILVIEW){0},NULL,NULL,1,0,0,0);
    f.pfnIaSetTopology(d,D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    static Shader shaders[2];
    D3D10DDI_HSHADER vs={&shaders[0]},ps={&shaders[1]};
    D3D10DDI_HRTSHADER shaderRT={0};
    T(f.pfnCalcPrivateShaderSize(d,vsCode,NULL)==sizeof(Shader));
    UINT bad[sizeof(vsCode)/sizeof(UINT)];
    memcpy(bad,vsCode,sizeof(bad));bad[2]^=1;
    f.pfnCreateVertexShader(d,bad,vs,shaderRT,NULL);T(error==E_NOTIMPL);error=0;
    f.pfnCreateVertexShader(d,vsCode,vs,shaderRT,NULL);T(!error);
    f.pfnCreatePixelShader(d,psCode,ps,shaderRT,NULL);T(!error);
    f.pfnPsSetShader(d,vs);T(error==E_INVALIDARG);error=0;
    f.pfnVsSetShader(d,vs);f.pfnPsSetShader(d,ps);T(!error);
    for(UINT pass=0;pass<6;pass++){
        if(pass==1)for(i=0;i<24;i+=8){points[i]+=0.25f;points[i+4]=0;points[i+6]=1;}
        if(pass==2){
            const float quad[48]={
              -.5f,-.5f,.5f,1, 0,1,0,1, -.5f,.5f,.5f,1, 0,1,0,1, .5f,.5f,.5f,1, 0,1,0,1,
              -.5f,-.5f,.5f,1, 0,1,0,1, .5f,.5f,.5f,1, 0,1,0,1, .5f,-.5f,.5f,1, 0,1,0,1};
            memcpy(points,quad,sizeof(points));
        }
        if(pass==3){
            /* Four strip vertices, green selected into red by PS. */
            memcpy(points+16,points+40,32);
            memcpy(points+24,points+32,32);
            f.pfnPsSetShader(d,(D3D10DDI_HSHADER){0});
            f.pfnDestroyShader(d,ps);T(!error);
            UINT alt[sizeof(psCode)/sizeof(UINT)];
            memcpy(alt,psCode,sizeof(alt));alt[12]=0x101e16U;
            f.pfnCreatePixelShader(d,alt,ps,shaderRT,NULL);T(!error);
            f.pfnPsSetShader(d,ps);
            f.pfnIaSetTopology(d,D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
        }
        f.pfnCreateResource(d,&buffer,vertex,(D3D10DDI_HRTRESOURCE){(HANDLE)12});T(!error);
        f.pfnIaSetVertexBuffers(d,0,1,&vertex,&stride,&offset);T(!error);
        f.pfnClearRenderTargetView(d,v,rgba);T(!error);
        f.pfnDraw(d,pass>=3?2:4,0);T(error==E_INVALIDARG);error=0;
        f.pfnDraw(d,6,1);T(error==E_INVALIDARG);error=0;
        f.pfnDraw(d,3,0xffffffffU);T(error==E_INVALIDARG);error=0;
        if(pass<4)f.pfnDraw(d,pass==3?4:pass==2?6:3,0);
        else{
            static Texture indices;
            D3D10DDI_HRESOURCE ib={&indices};
            USHORT shortList[]={77,77,1,2,4,1,4,3};
            UINT longStrip[]={77,77,1,2,4,0xffffffffU,1,4,3};
            BOOL wide=pass==5;
            UINT size=wide?sizeof(longStrip):sizeof(shortList);
            D3D10DDI_MIPINFO idim={size,1,1,size,1,1};
            D3D10_DDIARG_SUBRESOURCE_UP initIndex={wide?(void*)longStrip:(void*)shortList,0,0};
            D3D11DDIARG_CREATERESOURCE create=buffer;
            create.pMipInfoList=&idim;create.pInitialDataUP=&initIndex;
            create.BindFlags=D3D10_DDI_BIND_INDEX_BUFFER;
            DXGI_FORMAT fmt=wide?DXGI_FORMAT_R32_UINT:DXGI_FORMAT_R16_UINT;
            f.pfnCreateResource(d,&create,ib,(D3D10DDI_HRTRESOURCE){(HANDLE)13});T(!error);
            f.pfnIaSetIndexBuffer(d,ib,fmt,1);T(error==E_INVALIDARG);error=0;
            f.pfnIaSetIndexBuffer(d,ib,fmt,wide?4:2);T(!error);
            f.pfnIaSetTopology(d,wide?D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP:D3D10_DDI_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            f.pfnDrawIndexed(d,3,1,-2);T(error==E_INVALIDARG);error=0;
            f.pfnDrawIndexed(d,3,0xffffffffU,0);T(error==E_INVALIDARG);error=0;
            f.pfnDrawIndexed(d,3,1,0x7fffffff);T(error==E_INVALIDARG);error=0;
            f.pfnDrawIndexed(d,wide?7:3,1,-1);T(!error);
            if(!wide){
                UINT fence=storage.batch.frame.fence;
                T(fence>prior && tex[0].history==3);
                f.pfnDrawIndexed(d,3,4,-1);
                T(!error && storage.batch.frame.fence>fence);
            }
            T(tex[0].history==6);
            f.pfnDestroyResource(d,ib);T(!error && !storage.ib);
        }
        if(error)return lastStatus?(UINT)lastStatus:__LINE__;
        T(storage.batch.frame.result==J250_DRAW_COMPLETE && storage.batch.frame.fence>prior);
        prior=storage.batch.frame.fence;
        T(!locked);
        f.pfnResourceCopy(d,dst,src);T(!error);
        memcpy(pixels[1],storage.batch.frame.pixels,sizeof(pixels[1]));
        memset(storage.batch.frame.pixels,0,sizeof(storage.batch.frame.pixels));
        HRESULT present=displayFrame(storage.batch.frame.pixels);
        if(present!=S_OK)return present? (UINT)present:702;
        for(i=0;i<4096;i++)T(storage.batch.frame.pixels[i]==pixels[1][i]);
        if(bgra)for(i=0;i<4096;i++){
            UINT c=storage.batch.frame.pixels[i];
            storage.batch.frame.pixels[i]=(c&0xff00ff00U)|((c&255U)<<16)|(c>>16&255U);
        }
        if(pass>=2)for(i=0;i<4096;i++){
            UINT x=i%64,y=i/64;
            T(storage.batch.frame.pixels[i]==((x>=16&&x<48&&y>=16&&y<48)?(pass>=3?0xff0000ffU:0xff00ff00U):0x400080ffU));
        }
        static const WCHAR *const names[2][6]={{L"red.bin",L"blue.bin",L"quad.bin",L"strip.bin",L"index16.bin",L"index32.bin"},{L"bgra-red.bin",L"bgra-blue.bin",L"bgra-quad.bin",L"bgra-strip.bin",L"bgra-index16.bin",L"bgra-index32.bin"}};
        HANDLE file=CreateFileW(names[bgra][pass],GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
        DWORD bytes=0;
        T(file!=INVALID_HANDLE_VALUE);
        BOOL ok=WriteFile(file,&storage.batch.frame,sizeof(storage.batch.frame),&bytes,NULL);
        CloseHandle(file);T(ok && bytes==sizeof(storage.batch.frame));
        f.pfnDestroyResource(d,vertex);T(!error);
    }
    f.pfnDestroyShader(d,vs);f.pfnDestroyShader(d,ps);T(!error && !storage.vs && !storage.ps);
    f.pfnDestroyRenderTargetView(d,v);f.pfnDestroyResource(d,src);f.pfnDestroyResource(d,dst);
    f.pfnDestroyDevice(d);T(!error);T(!af.pfnCloseAdapter(open.hAdapter));T(!active);
    return 0;
}
void mainCRTStartup(void){
    HMODULE lib=LoadLibraryW(L"gdi32.dll");
    PFND3DKMT_ENUMADAPTERS enumerate=(PFND3DKMT_ENUMADAPTERS)GetProcAddress(lib,"D3DKMTEnumAdapters");
    PFND3DKMT_CLOSEADAPTER close=(PFND3DKMT_CLOSEADAPTER)GetProcAddress(lib,"D3DKMTCloseAdapter");
    submit=(PFND3DKMT_ESCAPE)GetProcAddress(lib,"D3DKMTEscape");
    if(!enumerate || !close || !submit)ExitProcess(700);
    D3DKMT_ENUMADAPTERS adapters={0};
    NTSTATUS status=enumerate(&adapters);
    if(status<0)ExitProcess((UINT)status);
    UINT result=701;
    for(UINT i=0;i<adapters.NumAdapters;i++){
        D3DKMT_CLOSEADAPTER a={adapters.Adapters[i].hAdapter};
        if(!adapter && adapters.Adapters[i].NumOfSources){
            adapter=a.hAdapter;
            for(UINT fmt=0;fmt<2;fmt++){
                result=(UINT)beginFrames(fmt);
                if(!result)result=run(fmt);
                endFrames();
                if(result)break;
            }
        }
        (void)close(&a);
    }
    ExitProcess(result);
}
