// SPDX-License-Identifier: MIT
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>
#include <string.h>
#define TRY(expr) do { hr=(expr); if(hr!=S_OK)goto done; } while(0)
static ID3D11Device *device;
static ID3D11DeviceContext *context;
static ID3D11Texture2D *back,*staging,*upload;
static IDXGISwapChain *chain;
static HWND win;
static D3D11_MAPPED_SUBRESOURCE mapped;
static UINT tight[4096];

HRESULT beginFrames(BOOL bgra)
{
    static const IID textureIID={0x6f15aaf2,0xd208,0x4e89,{0x9a,0xb4,0x48,0x95,0x35,0xd3,0x4f,0x9c}};
    D3D11_TEXTURE2D_DESC desc={0};

    DXGI_SWAP_CHAIN_DESC sc={0};
    HRESULT hr=E_FAIL;
    win=CreateWindowExW(0,L"STATIC",L"Adreno 308",WS_POPUP|WS_VISIBLE,
        40,60,256,256,NULL,NULL,GetModuleHandleW(NULL),NULL);
    if(!win)return E_FAIL;
    sc.OutputWindow=win;sc.BufferCount=1;sc.Windowed=TRUE;
    sc.BufferDesc.Width=sc.BufferDesc.Height=64;
    sc.BufferDesc.Format=bgra?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
    sc.SampleDesc.Count=1;sc.BufferUsage=DXGI_USAGE_RENDER_TARGET_OUTPUT;
    TRY(D3D11CreateDeviceAndSwapChain(NULL,D3D_DRIVER_TYPE_WARP,NULL,0,NULL,0,
        D3D11_SDK_VERSION,&sc,&chain,&device,NULL,&context));
    TRY(IDXGISwapChain_GetBuffer(chain,0,&textureIID,(void**)&back));
    ID3D11Texture2D_GetDesc(back,&desc);
    if(desc.Width!=64 || desc.Height!=64 || desc.Format!=sc.BufferDesc.Format){hr=E_FAIL;goto done;}
    desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    desc.BindFlags=desc.MiscFlags=0;
    TRY(ID3D11Device_CreateTexture2D(device,&desc,NULL,&staging));
    desc.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
    TRY(ID3D11Device_CreateTexture2D(device,&desc,NULL,&upload));
done:
    return hr;
}
HRESULT mapFrame(void **out)
{
    if(mapped.pData)return E_FAIL;
    HRESULT hr=ID3D11DeviceContext_Map(context,(ID3D11Resource*)upload,0,D3D11_MAP_WRITE,0,&mapped);
    if(FAILED(hr))return hr;
    *out=mapped.RowPitch==256?mapped.pData:tight;
    return S_OK;
}
void unmapFrame(void)
{
    if(!mapped.pData)return;
    if(mapped.RowPitch!=256){
        for(UINT y=0;y<64;y++)memcpy((BYTE*)mapped.pData+y*mapped.RowPitch,tight+y*64,256);
    }
    ID3D11DeviceContext_Unmap(context,(ID3D11Resource*)upload,0);
    mapped.pData=NULL;
}
HRESULT clearFrame(UINT color)
{
    void *dst;
    HRESULT hr=mapFrame(&dst);
    if(FAILED(hr))return hr;
    for(UINT i=0;i<4096;i++)((UINT*)dst)[i]=color;
    unmapFrame();
    return S_OK;
}
HRESULT copyFrame(void)
{
    if(mapped.pData)return E_FAIL;
    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource*)back,(ID3D11Resource*)upload);
    return ID3D11Device_GetDeviceRemovedReason(device);
}
HRESULT displayFrame(UINT *readback)
{
    HRESULT hr;
    D3D11_MAPPED_SUBRESOURCE map={0};
    ID3D11DeviceContext_CopyResource(context,(ID3D11Resource*)staging,(ID3D11Resource*)back);
    TRY(ID3D11DeviceContext_Map(context,(ID3D11Resource*)staging,0,D3D11_MAP_READ,0,&map));
    for(UINT y=0;y<64;y++)memcpy(readback+y*64,(BYTE*)map.pData+y*map.RowPitch,256);
    ID3D11DeviceContext_Unmap(context,(ID3D11Resource*)staging,0);
    TRY(IDXGISwapChain_Present(chain,1,0));
    Sleep(120);
done:
    return hr;
}
void endFrames(void)
{
    unmapFrame();
    if(upload)ID3D11Texture2D_Release(upload);
    if(staging)ID3D11Texture2D_Release(staging);
    if(back)ID3D11Texture2D_Release(back);
    if(chain)IDXGISwapChain_Release(chain);
    if(context)ID3D11DeviceContext_Release(context);
    if(device)ID3D11Device_Release(device);
    if(win)DestroyWindow(win);
    win=NULL;upload=staging=back=NULL;chain=NULL;context=NULL;device=NULL;
}
