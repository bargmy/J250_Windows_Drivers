/* SPDX-License-Identifier: MIT
 * Real Windows RT / Direct3D runtime smoke test, not a driver-private fixture.
 * Uses the selected enumerated hardware adapter only; never requests WARP.
 * Link with runtime_smoke_d2d.cpp and the original SDK ARM import libraries.
 */
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include "runtime_smoke.h"
#include <dxgi1_2.h>
#include <shellapi.h>
#include <string.h>

#define WIDTH 129u
#define HEIGHT 97u
#define PIXEL_CAPACITY (512u * 128u)
#define WAIT_MS 10000u
#define RELEASE(p, iface) do { if(p) { iface##_Release(p); (p)=NULL; } } while(0)
#define TRY(call) do { hr=(call); if(FAILED(hr)) { j250_smoke_detail(#call,hr); goto done; } } while(0)
enum { FAIL_DEVICE=1, FAIL_CLEAR=2, FAIL_DRAW=4, FAIL_EVENT=8,
       FAIL_SHARE=16, FAIL_PRESENT=32, FAIL_RESIZE=64, FAIL_D2D=128 };
static HANDLE logFile=INVALID_HANDLE_VALUE;
static UINT failures;
static UINT pixels[PIXEL_CAPACITY];

static UINT strlength(const char *s) { UINT n=0; while(s[n]) ++n; return n; }
static void output(const char *s)
{
    DWORD n=strlength(s),written;
    HANDLE console=GetStdHandle(STD_OUTPUT_HANDLE);
    if(console && console!=INVALID_HANDLE_VALUE) (void)WriteFile(console,s,n,&written,NULL);
    if(logFile!=INVALID_HANDLE_VALUE) (void)WriteFile(logFile,s,n,&written,NULL);
}
static void hex(UINT value)
{
    char b[11]="0x00000000";
    static const char digits[]="0123456789abcdef";
    for(UINT i=0;i<8;i++) b[9-i]=digits[(value>>(4*i))&15u];
    output(b);
}
void j250_smoke_detail(const char *label,HRESULT hr)
{ output(label); output(" hr="); hex((UINT)hr); output("\r\n"); }
void j250_smoke_value(const char *label,UINT value)
{ output(label); output("="); hex(value); output("\r\n"); }
static void phase(const char *label,HRESULT hr,UINT bit)
{
    output(hr==S_OK?"PASS ":"FAIL "); j250_smoke_detail(label,hr);
    if(hr!=S_OK) failures|=bit;
}
static void description(const WCHAR *s)
{
    char b[512];
    int n=WideCharToMultiByte(CP_UTF8,0,s,-1,b,sizeof(b),NULL,NULL);
    if(n>0) output(b); else output("<description conversion failed>");
    output("\r\n");
}
static HRESULT removed(ID3D11Device *device)
{ return ID3D11Device_GetDeviceRemovedReason(device); }

HRESULT j250_smoke_readback(ID3D11Device *device,ID3D11DeviceContext *context,
                           ID3D11Texture2D *source,UINT *out,UINT capacity)
{
    D3D11_TEXTURE2D_DESC d;
    D3D11_MAPPED_SUBRESOURCE m={0};
    ID3D11Texture2D *staging=NULL;
    HRESULT hr;
    DWORD start;
    ID3D11Texture2D_GetDesc(source,&d);
    if(!d.Width || !d.Height || d.Width>16384u || (UINT64)d.Width*d.Height>capacity ||
       d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || d.MipLevels!=1 || d.ArraySize!=1 ||
       d.SampleDesc.Count!=1 || d.SampleDesc.Quality) return E_INVALIDARG;
    d.Usage=D3D11_USAGE_STAGING; d.BindFlags=d.MiscFlags=0;
    d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    hr=ID3D11Device_CreateTexture2D(device,&d,NULL,&staging);
    if(FAILED(hr)) return hr;
    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource*)staging,(ID3D11Resource*)source);
    ID3D11DeviceContext_Flush(context);
    start=GetTickCount();
    for(;;) {
        hr=removed(device);
        if(FAILED(hr)) break;
        hr=ID3D11DeviceContext_Map(context,(ID3D11Resource*)staging,0,D3D11_MAP_READ,
                                 D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
        if(hr!=DXGI_ERROR_WAS_STILL_DRAWING) break;
        if((DWORD)(GetTickCount()-start)>=WAIT_MS) { hr=HRESULT_FROM_WIN32(WAIT_TIMEOUT); break; }
        Sleep(1);
    }
    if(SUCCEEDED(hr)) {
        if(!m.pData || m.RowPitch<d.Width*4u) hr=E_FAIL;
        else for(UINT y=0;y<d.Height;y++)
            memcpy(out+y*d.Width,(const BYTE*)m.pData+(SIZE_T)y*m.RowPitch,d.Width*4u);
        ID3D11DeviceContext_Unmap(context,(ID3D11Resource*)staging,0);
    }
    ID3D11Texture2D_Release(staging);
    return hr;
}

static HRESULT makeTarget(ID3D11Device *device,UINT width,UINT height,UINT misc,
                          ID3D11Texture2D **texture,ID3D11RenderTargetView **view)
{
    D3D11_TEXTURE2D_DESC d={0};
    HRESULT hr;
    *texture=NULL; *view=NULL;
    d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.Usage=D3D11_USAGE_DEFAULT;
    d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;d.MiscFlags=misc;
    hr=ID3D11Device_CreateTexture2D(device,&d,NULL,texture);
    if(FAILED(hr)) return hr;
    hr=ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource*)*texture,NULL,view);
    if(FAILED(hr)) RELEASE(*texture,ID3D11Texture2D);
    return hr;
}
static HRESULT uniformPixels(UINT color,UINT count)
{
    for(UINT i=0;i<count;i++) if(pixels[i]!=color) {
        j250_smoke_value("pixel_index",i);j250_smoke_value("expected_BGRA",color);
        j250_smoke_value("actual_BGRA",pixels[i]);return E_FAIL;
    }
    return S_OK;
}
static HRESULT clearTest(ID3D11Device *device,ID3D11DeviceContext *context)
{
    ID3D11Texture2D *target=NULL;ID3D11RenderTargetView *rtv=NULL;
    static const FLOAT blue[4]={0,0,1,1};
    HRESULT hr;
    TRY(makeTarget(device,WIDTH,HEIGHT,0,&target,&rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context,rtv,blue);
    TRY(j250_smoke_readback(device,context,target,pixels,PIXEL_CAPACITY));
    hr=uniformPixels(0xff0000ffu,WIDTH*HEIGHT);
done:
    RELEASE(rtv,ID3D11RenderTargetView);RELEASE(target,ID3D11Texture2D);
    return hr;
}
static HRESULT loadShader(const WCHAR *name,void **data,UINT *size)
{
    WCHAR path[MAX_PATH];DWORD n,bytes,total=0;HANDLE file;LARGE_INTEGER length;
    HRESULT hr=S_OK;
    *data=NULL;*size=0;
    n=GetModuleFileNameW(NULL,path,MAX_PATH);
    if(!n || n>=MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    while(n && path[n-1]!=L'\\' && path[n-1]!=L'/') --n;
    for(UINT i=0;;i++) {
        if(n+i>=MAX_PATH) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
        path[n+i]=name[i];if(!name[i])break;
    }
    file=CreateFileW(path,GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE) return HRESULT_FROM_WIN32(GetLastError());
    if(!GetFileSizeEx(file,&length)) {hr=HRESULT_FROM_WIN32(GetLastError());goto done;}
    if(length.QuadPart<32 || length.QuadPart>1024*1024) {hr=E_INVALIDARG;goto done;}
    *size=(UINT)length.QuadPart;*data=HeapAlloc(GetProcessHeap(),0,*size);
    if(!*data){hr=E_OUTOFMEMORY;goto done;}
    while(total<*size) {
        if(!ReadFile(file,(BYTE*)*data+total,*size-total,&bytes,NULL)) {
            hr=HRESULT_FROM_WIN32(GetLastError());break;
        }
        if(!bytes){hr=HRESULT_FROM_WIN32(ERROR_HANDLE_EOF);break;}
        total+=bytes;
    }
done:
    CloseHandle(file);
    if(FAILED(hr) && *data){HeapFree(GetProcessHeap(),0,*data);*data=NULL;*size=0;}
    return hr;
}
static void saveBitmap(const WCHAR *name,UINT width,UINT height)
{
    /* Top-down, uncompressed 32-bit BMP. Diagnostics only; file failures do not
     * change the graphics result. Width/height originate in the test itself. */
    BYTE header[54]={0};DWORD bytes, imageBytes=width*height*4u;
    UINT fields[10]={40,width,(UINT)(-(INT)height),0x00200001,0,imageBytes,0,0,0,0};
    UINT size=54u+imageBytes,offset=54;
    HANDLE file=CreateFileW(name,GENERIC_WRITE,0,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(file==INVALID_HANDLE_VALUE){j250_smoke_detail("save_bitmap",HRESULT_FROM_WIN32(GetLastError()));return;}
    header[0]='B';header[1]='M';memcpy(header+2,&size,4);memcpy(header+10,&offset,4);
    memcpy(header+14,fields,sizeof(fields));
    if(!WriteFile(file,header,sizeof(header),&bytes,NULL) || bytes!=sizeof(header) ||
       !WriteFile(file,pixels,imageBytes,&bytes,NULL) || bytes!=imageBytes)
        output("WARNING bitmap write incomplete\r\n");
    CloseHandle(file);
}
static HRESULT drawTest(ID3D11Device *device,ID3D11DeviceContext *context)
{
    ID3D11Texture2D *target=NULL;ID3D11RenderTargetView *rtv=NULL;
    ID3D11VertexShader *vs=NULL;ID3D11PixelShader *ps=NULL;ID3D11InputLayout *layout=NULL;
    ID3D11Buffer *vertices=NULL,*cbuf=NULL;ID3D11RasterizerState *raster=NULL;
    void *vcode=NULL,*pcode=NULL;UINT vbytes=0,pbytes=0;
    static const FLOAT triangle[3][8]={
        {-.75f,-.75f,.5f,1,1,1,1,1},{0,.75f,.5f,1,1,1,1,1},{.75f,-.75f,.5f,1,1,1,1,1}};
    static const FLOAT cbData[8]={1.f,1.f,0.f,0.f, 1.f,0.f,0.f,1.f};
    static const FLOAT blue[4]={0,0,1,1};
    D3D11_INPUT_ELEMENT_DESC elements[2]={
        {"POSITION",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0},
        {"COLOR",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,16,D3D11_INPUT_PER_VERTEX_DATA,0}};
    D3D11_BUFFER_DESC bd={sizeof(triangle),D3D11_USAGE_IMMUTABLE,D3D11_BIND_VERTEX_BUFFER,0,0,0};
    D3D11_BUFFER_DESC cbd={sizeof(cbData),D3D11_USAGE_IMMUTABLE,D3D11_BIND_CONSTANT_BUFFER,0,0,0};
    D3D11_SUBRESOURCE_DATA initial={triangle,0,0};
    D3D11_SUBRESOURCE_DATA cbInitial={cbData,0,0};
    D3D11_RASTERIZER_DESC rd={0};D3D11_VIEWPORT viewport={0,0,WIDTH,HEIGHT,0,1};
    UINT stride=32,offset=0;HRESULT hr;
    TRY(loadShader(L"runtime_smoke_vs.cso",&vcode,&vbytes));
    TRY(loadShader(L"runtime_smoke_ps.cso",&pcode,&pbytes));
    TRY(ID3D11Device_CreateVertexShader(device,vcode,vbytes,NULL,&vs));
    TRY(ID3D11Device_CreatePixelShader(device,pcode,pbytes,NULL,&ps));
    TRY(ID3D11Device_CreateInputLayout(device,elements,2,vcode,vbytes,&layout));
    TRY(ID3D11Device_CreateBuffer(device,&bd,&initial,&vertices));
    TRY(ID3D11Device_CreateBuffer(device,&cbd,&cbInitial,&cbuf));
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    TRY(ID3D11Device_CreateRasterizerState(device,&rd,&raster));
    TRY(makeTarget(device,WIDTH,HEIGHT,0,&target,&rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context,rtv,blue);
    ID3D11DeviceContext_OMSetRenderTargets(context,1,&rtv,NULL);
    ID3D11DeviceContext_RSSetState(context,raster);
    ID3D11DeviceContext_RSSetViewports(context,1,&viewport);
    ID3D11DeviceContext_IASetInputLayout(context,layout);
    ID3D11DeviceContext_IASetVertexBuffers(context,0,1,&vertices,&stride,&offset);
    ID3D11DeviceContext_IASetPrimitiveTopology(context,D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ID3D11DeviceContext_VSSetShader(context,vs,NULL,0);
    ID3D11DeviceContext_VSSetConstantBuffers(context,0,1,&cbuf);
    ID3D11DeviceContext_PSSetShader(context,ps,NULL,0);
    ID3D11DeviceContext_Draw(context,3,0);
    TRY(removed(device));
    ID3D11DeviceContext_OMSetRenderTargets(context,0,NULL,NULL);
    TRY(j250_smoke_readback(device,context,target,pixels,PIXEL_CAPACITY));
    saveBitmap(L"j250-runtime-draw.bmp",WIDTH,HEIGHT);
    /* Probe comfortably away from edges, where coverage rounding is irrelevant. */
    if(pixels[(HEIGHT/2u)*WIDTH+WIDTH/2u]!=0xffff0000u || pixels[0]!=0xff0000ffu) {
        j250_smoke_value("draw_center_BGRA",pixels[(HEIGHT/2u)*WIDTH+WIDTH/2u]);
        j250_smoke_value("draw_corner_BGRA",pixels[0]);hr=E_FAIL;
    }
done:
    ID3D11DeviceContext_ClearState(context);
    RELEASE(raster,ID3D11RasterizerState);RELEASE(cbuf,ID3D11Buffer);RELEASE(vertices,ID3D11Buffer);
    RELEASE(layout,ID3D11InputLayout);RELEASE(vs,ID3D11VertexShader);RELEASE(ps,ID3D11PixelShader);
    RELEASE(rtv,ID3D11RenderTargetView);RELEASE(target,ID3D11Texture2D);
    if(vcode)HeapFree(GetProcessHeap(),0,vcode);if(pcode)HeapFree(GetProcessHeap(),0,pcode);
    return hr;
}
static HRESULT eventTest(ID3D11Device *device,ID3D11DeviceContext *context)
{
    D3D11_QUERY_DESC desc={D3D11_QUERY_EVENT,0};ID3D11Query *query=NULL;
    ID3D11Texture2D *target=NULL;ID3D11RenderTargetView *rtv=NULL;
    static const FLOAT white[4]={1,1,1,1};HRESULT hr;BOOL complete=FALSE;DWORD start;
    TRY(ID3D11Device_CreateQuery(device,&desc,&query));
    TRY(makeTarget(device,WIDTH,HEIGHT,0,&target,&rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context,rtv,white);
    ID3D11DeviceContext_End(context,(ID3D11Asynchronous*)query);
    ID3D11DeviceContext_Flush(context);start=GetTickCount();
    for(;;) {
        TRY(removed(device));
        hr=ID3D11DeviceContext_GetData(context,(ID3D11Asynchronous*)query,&complete,sizeof(complete),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(hr!=S_FALSE)break;
        if((DWORD)(GetTickCount()-start)>=WAIT_MS){hr=HRESULT_FROM_WIN32(WAIT_TIMEOUT);goto done;}
        Sleep(1);
    }
    if(hr!=S_OK || !complete){if(SUCCEEDED(hr))hr=E_FAIL;goto done;}
    TRY(j250_smoke_readback(device,context,target,pixels,PIXEL_CAPACITY));
    hr=uniformPixels(0xffffffffu,WIDTH*HEIGHT);
done:
    RELEASE(query,ID3D11Query);RELEASE(rtv,ID3D11RenderTargetView);RELEASE(target,ID3D11Texture2D);
    return hr;
}
static HRESULT sameAdapter(ID3D11Device *device,const DXGI_ADAPTER_DESC1 *expected)
{
    IDXGIDevice *dxgi=NULL;IDXGIAdapter *actual=NULL;DXGI_ADAPTER_DESC desc;
    HRESULT hr;
    TRY(ID3D11Device_QueryInterface(device,&IID_IDXGIDevice,(void**)&dxgi));
    TRY(IDXGIDevice_GetAdapter(dxgi,&actual));TRY(IDXGIAdapter_GetDesc(actual,&desc));
    if(desc.AdapterLuid.LowPart!=expected->AdapterLuid.LowPart ||
       desc.AdapterLuid.HighPart!=expected->AdapterLuid.HighPart)hr=E_FAIL;
done:
    RELEASE(actual,IDXGIAdapter);RELEASE(dxgi,IDXGIDevice);return hr;
}
static HRESULT sharedTest(IDXGIAdapter1 *adapter,const DXGI_ADAPTER_DESC1 *adapterDesc,
    ID3D11Device *device,ID3D11DeviceContext *context,D3D_FEATURE_LEVEL level,UINT flags)
{
    ID3D11Device *other=NULL;ID3D11DeviceContext *otherContext=NULL;
    ID3D11Texture2D *shared=NULL,*opened=NULL;ID3D11RenderTargetView *rtv=NULL;
    IDXGIResource *resource=NULL;HANDLE handle=NULL;D3D_FEATURE_LEVEL actualLevel;
    static const FLOAT green[4]={0,1,0,1};HRESULT hr;
    TRY(makeTarget(device,WIDTH,HEIGHT,D3D11_RESOURCE_MISC_SHARED,&shared,&rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context,rtv,green);
    /* A producer readback establishes completion before the second device
     * consumes the allocation. Submission alone is not GPU completion. */
    TRY(j250_smoke_readback(device,context,shared,pixels,PIXEL_CAPACITY));
    TRY(uniformPixels(0xff00ff00u,WIDTH*HEIGHT));
    TRY(ID3D11Texture2D_QueryInterface(shared,&IID_IDXGIResource,(void**)&resource));
    TRY(IDXGIResource_GetSharedHandle(resource,&handle));
    if(!handle){hr=E_FAIL;goto done;}
    TRY(D3D11CreateDevice((IDXGIAdapter*)adapter,D3D_DRIVER_TYPE_UNKNOWN,NULL,flags,
        &level,1,D3D11_SDK_VERSION,&other,&actualLevel,&otherContext));
    if(actualLevel!=level){hr=E_FAIL;goto done;}
    TRY(sameAdapter(other,adapterDesc));
    TRY(ID3D11Device_OpenSharedResource(other,handle,&IID_ID3D11Texture2D,(void**)&opened));
    TRY(j250_smoke_readback(other,otherContext,opened,pixels,PIXEL_CAPACITY));
    hr=uniformPixels(0xff00ff00u,WIDTH*HEIGHT);
done:
    if(otherContext)ID3D11DeviceContext_ClearState(otherContext);
    RELEASE(opened,ID3D11Texture2D);RELEASE(resource,IDXGIResource);
    RELEASE(rtv,ID3D11RenderTargetView);RELEASE(shared,ID3D11Texture2D);
    RELEASE(otherContext,ID3D11DeviceContext);RELEASE(other,ID3D11Device);
    /* GetSharedHandle returns the legacy DXGI share token, not a CloseHandle NT handle. */
    return hr;
}
static void pump(void)
{MSG m;while(PeekMessageW(&m,NULL,0,0,PM_REMOVE)){TranslateMessage(&m);DispatchMessageW(&m);}}
static HRESULT paintBackBuffer(IDXGISwapChain *chain,ID3D11Device *device,
    ID3D11DeviceContext *context,UINT width,UINT height)
{
    ID3D11Texture2D *back=NULL;ID3D11RenderTargetView *rtv=NULL;D3D11_TEXTURE2D_DESC desc;
    static const FLOAT yellow[4]={1,1,0,1};HRESULT hr;
    TRY(IDXGISwapChain_GetBuffer(chain,0,&IID_ID3D11Texture2D,(void**)&back));
    ID3D11Texture2D_GetDesc(back,&desc);
    if(desc.Width!=width || desc.Height!=height){hr=E_FAIL;goto done;}
    TRY(ID3D11Device_CreateRenderTargetView(device,(ID3D11Resource*)back,NULL,&rtv));
    ID3D11DeviceContext_ClearRenderTargetView(context,rtv,yellow);
    TRY(j250_smoke_readback(device,context,back,pixels,PIXEL_CAPACITY));
    TRY(uniformPixels(0xffffff00u,width*height));
    pump();hr=IDXGISwapChain_Present(chain,1,0);
    if(hr==DXGI_STATUS_OCCLUDED)output("Present was occluded; display result not observed.\r\n");
done:
    RELEASE(rtv,ID3D11RenderTargetView);RELEASE(back,ID3D11Texture2D);return hr;
}
static void presentationTest(IDXGIFactory1 *factory,ID3D11Device *device,ID3D11DeviceContext *context)
{
    HWND window=NULL;IDXGISwapChain *chain=NULL;DXGI_SWAP_CHAIN_DESC desc={0};HRESULT hr;
    window=CreateWindowExW(0,L"STATIC",L"Adreno runtime smoke",WS_OVERLAPPEDWINDOW|WS_VISIBLE,
        20,40,320,240,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if(!window){phase("window_creation",HRESULT_FROM_WIN32(GetLastError()),FAIL_PRESENT|FAIL_RESIZE);return;}
    desc.BufferDesc.Width=WIDTH;desc.BufferDesc.Height=HEIGHT;
    desc.BufferDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;desc.SampleDesc.Count=1;
    desc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;desc.BufferCount=2;
    desc.OutputWindow=window;desc.Windowed=TRUE;desc.SwapEffect=DXGI_SWAP_EFFECT_DISCARD;
    hr=IDXGIFactory1_CreateSwapChain(factory,(IUnknown*)device,&desc,&chain);
    if(FAILED(hr)){phase("swap_chain_creation",hr,FAIL_PRESENT|FAIL_RESIZE);goto done;}
    phase("present_BGRA",paintBackBuffer(chain,device,context,WIDTH,HEIGHT),FAIL_PRESENT);
    ID3D11DeviceContext_ClearState(context);ID3D11DeviceContext_Flush(context);
    hr=IDXGISwapChain_ResizeBuffers(chain,0,193,113,DXGI_FORMAT_UNKNOWN,0);
    if(hr==S_OK)hr=paintBackBuffer(chain,device,context,193,113);
    phase("resize_and_present_BGRA",hr,FAIL_RESIZE);
done:
    RELEASE(chain,IDXGISwapChain);DestroyWindow(window);pump();
}
static BOOL equalW(const WCHAR *a,const WCHAR *b)
{while(*a && *a==*b){a++;b++;}return *a==*b;}
static BOOL parseIndex(const WCHAR *s,UINT *out)
{
    UINT n=0;if(!*s)return FALSE;
    while(*s){if(*s<L'0'||*s>L'9'||n>1000)return FALSE;n=n*10u+(UINT)(*s++-L'0');}
    *out=n;return TRUE;
}
void mainCRTStartup(void)
{
    IDXGIFactory1 *factory=NULL;IDXGIAdapter1 *adapter=NULL,*candidate=NULL;
    ID3D11Device *device=NULL;ID3D11DeviceContext *context=NULL;
    DXGI_ADAPTER_DESC1 adapterDesc={0};HRESULT hr;UINT selected=0,flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL level=0;
    static const D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_9_3,D3D_FEATURE_LEVEL_9_2,D3D_FEATURE_LEVEL_9_1};
    int argc=0;WCHAR **argv=CommandLineToArgvW(GetCommandLineW(),&argc);
    logFile=CreateFileW(L"j250-runtime-smoke.log",GENERIC_WRITE,FILE_SHARE_READ,NULL,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    output("J250 actual runtime hardware smoke test (strict hardware mode)\r\n");
    SetEnvironmentVariableW(L"J250_STRICT_HARDWARE",L"1");
    if(!argv){phase("arguments",E_OUTOFMEMORY,FAIL_DEVICE);goto done;}
    for(int i=1;i<argc;i++) {
        if(equalW(argv[i],L"--debug"))flags|=D3D11_CREATE_DEVICE_DEBUG;
        else if(equalW(argv[i],L"--adapter") && i+1<argc && parseIndex(argv[i+1],&selected))++i;
        else {output("Usage: runtime_smoke.exe [--adapter N] [--debug]\r\n");failures|=FAIL_DEVICE;goto done;}
    }
    TRY(CreateDXGIFactory1(&IID_IDXGIFactory1,(void**)&factory));
    for(UINT index=0;;index++) {
        DXGI_ADAPTER_DESC1 d;
        hr=IDXGIFactory1_EnumAdapters1(factory,index,&candidate);
        if(hr==DXGI_ERROR_NOT_FOUND)break;
        if(FAILED(hr))goto done;
        hr=IDXGIAdapter1_GetDesc1(candidate,&d);
        if(FAILED(hr))goto done;
        j250_smoke_value("adapter_index",index);output("adapter_description=");description(d.Description);
        j250_smoke_value("vendor_id",d.VendorId);j250_smoke_value("device_id",d.DeviceId);
        j250_smoke_value("adapter_flags",d.Flags);j250_smoke_value("luid_high",(UINT)d.AdapterLuid.HighPart);
        j250_smoke_value("luid_low",d.AdapterLuid.LowPart);
        if(index==selected){adapter=candidate;candidate=NULL;adapterDesc=d;}
        RELEASE(candidate,IDXGIAdapter1);
    }
    if(!adapter || (adapterDesc.Flags&DXGI_ADAPTER_FLAG_SOFTWARE)) {
        output("Selected adapter is missing or is a software adapter.\r\n");hr=DXGI_ERROR_UNSUPPORTED;goto done;
    }
    {
        LARGE_INTEGER version={0};
        HRESULT vhr=IDXGIAdapter1_CheckInterfaceSupport(adapter,&IID_IDXGIDevice,&version);
        j250_smoke_detail("legacy_DXGI_UMD_version_query",vhr);
        if(SUCCEEDED(vhr)){j250_smoke_value("UMD_version_high",version.HighPart);j250_smoke_value("UMD_version_low",version.LowPart);}
        output("Legacy UMD version is diagnostic only; it does not identify a separate D3D11 binary version.\r\n");
    }
    j250_smoke_value("selected_adapter",selected);
    hr=D3D11CreateDevice((IDXGIAdapter*)adapter,D3D_DRIVER_TYPE_UNKNOWN,NULL,flags,
        levels,sizeof(levels)/sizeof(levels[0]),D3D11_SDK_VERSION,&device,&level,&context);
    phase("hardware_D3D11CreateDevice",hr,FAIL_DEVICE);
    if(FAILED(hr))goto done;
    j250_smoke_value("actual_feature_level",level);
    hr=sameAdapter(device,&adapterDesc);phase("actual_adapter_LUID",hr,FAIL_DEVICE);
    if(FAILED(hr))goto done;
    if(level!=D3D_FEATURE_LEVEL_9_1 && level!=D3D_FEATURE_LEVEL_9_2 && level!=D3D_FEATURE_LEVEL_9_3) {
        phase("requested_downlevel_contract",E_FAIL,FAIL_DEVICE);goto done;
    }
    phase("BGRA_clear_readback_odd_width",clearTest(device,context),FAIL_CLEAR);
    phase("SM4_level9_triangle_readback",drawTest(device,context),FAIL_DRAW);
    phase("event_query_completion",eventTest(device,context),FAIL_EVENT);
    phase("shared_resource_second_device",sharedTest(adapter,&adapterDesc,device,context,level,flags),FAIL_SHARE);
    presentationTest(factory,device,context);
    hr=j250_smoke_d2d(device,context,pixels,PIXEL_CAPACITY);
    phase("hardware_Direct2D_DirectWrite",hr,FAIL_D2D);
    if(hr==S_OK)saveBitmap(L"j250-runtime-d2d.bmp",256,96);
    hr=removed(device);phase("final_device_removal_reason",hr,FAIL_DEVICE);
done:
    if(!device && !failures)phase("adapter_or_device_initialization",hr,FAIL_DEVICE);
    if(context){ID3D11DeviceContext_ClearState(context);ID3D11DeviceContext_Flush(context);}
    RELEASE(context,ID3D11DeviceContext);RELEASE(device,ID3D11Device);
    RELEASE(candidate,IDXGIAdapter1);RELEASE(adapter,IDXGIAdapter1);RELEASE(factory,IDXGIFactory1);
    if(argv)LocalFree(argv);
    j250_smoke_value("failure_bitmask",failures);
    output(failures?"RESULT FAIL: see the first failing API and phase above.\r\n":"RESULT PASS: basic runtime smoke only; full driver validation remains necessary.\r\n");
    if(logFile!=INVALID_HANDLE_VALUE)CloseHandle(logFile);
    ExitProcess(failures?failures:0);
}
