/* SPDX-License-Identifier: MIT
 * Direct2D and DirectWrite expose their ordinary COM C++ interfaces here.
 * No C++ runtime, exceptions, allocation operators or DLL compiler are needed.
 */
#define WIN32_LEAN_AND_MEAN
#include "runtime_smoke.h"
#include <d2d1.h>
#include <dwrite.h>

#define RELEASE(p) do { if(p) { (p)->Release(); (p)=NULL; } } while(0)
#define TRY(call) do { hr=(call); if(FAILED(hr)) { j250_smoke_detail(#call,hr); goto done; } } while(0)

extern "C" HRESULT j250_smoke_d2d(ID3D11Device *device,ID3D11DeviceContext *context,
                                   UINT *pixels,UINT capacity)
{
    ID3D11Texture2D *texture=NULL;
    IDXGISurface *surface=NULL;
    ID2D1Factory *factory=NULL;
    ID2D1RenderTarget *target=NULL;
    ID2D1SolidColorBrush *brush=NULL;
    IDWriteFactory *write=NULL;
    IDWriteTextFormat *format=NULL;
    D3D11_TEXTURE2D_DESC textureDesc={};
    D2D1_FACTORY_OPTIONS options={};
    D2D1_RENDER_TARGET_PROPERTIES props={};
    const D2D1_COLOR_F blue={0,0,1,1},white={1,1,1,1};
    const D2D1_RECT_F rectangle={8,64,48,88},textRect={8,4,248,58};
    const WCHAR text[]=L"Adreno D2D / DirectWrite";
    UINT textPixels=0;
    HRESULT hr;
    if(capacity<256u*96u)return E_INVALIDARG;
    textureDesc.Width=256;textureDesc.Height=96;
    textureDesc.MipLevels=textureDesc.ArraySize=textureDesc.SampleDesc.Count=1;
    textureDesc.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
    textureDesc.Usage=D3D11_USAGE_DEFAULT;
    textureDesc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    TRY(device->CreateTexture2D(&textureDesc,NULL,&texture));
    TRY(texture->QueryInterface(__uuidof(IDXGISurface),reinterpret_cast<void**>(&surface)));
    TRY(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,__uuidof(ID2D1Factory),
                         &options,reinterpret_cast<void**>(&factory)));
    props.type=D2D1_RENDER_TARGET_TYPE_HARDWARE;
    props.pixelFormat.format=DXGI_FORMAT_B8G8R8A8_UNORM;
    props.pixelFormat.alphaMode=D2D1_ALPHA_MODE_PREMULTIPLIED;
    props.dpiX=props.dpiY=96;
    props.usage=D2D1_RENDER_TARGET_USAGE_NONE;
    props.minLevel=D2D1_FEATURE_LEVEL_9;
    TRY(factory->CreateDxgiSurfaceRenderTarget(surface,&props,&target));
    TRY(target->CreateSolidColorBrush(&white,NULL,&brush));
    TRY(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                            reinterpret_cast<IUnknown**>(&write)));
    TRY(write->CreateTextFormat(L"Segoe UI",NULL,DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,DWRITE_FONT_STRETCH_NORMAL,18,L"en-us",&format));
    target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target->BeginDraw();target->Clear(&blue);target->FillRectangle(&rectangle,brush);
    target->DrawText(text,static_cast<UINT32>(sizeof(text)/sizeof(text[0])-1),format,&textRect,
                     brush,D2D1_DRAW_TEXT_OPTIONS_CLIP,DWRITE_MEASURING_MODE_NATURAL);
    TRY(target->EndDraw(NULL,NULL));
    TRY(device->GetDeviceRemovedReason());
    TRY(j250_smoke_readback(device,context,texture,pixels,capacity));
    /* Check an opaque rectangle interior plus glyph coverage in a disjoint area.
     * This is a smoke test, not a glyph rasterization or ClearType oracle. */
    if(pixels[72u*256u+16u]!=0xffffffffu || pixels[95u*256u+255u]!=0xff0000ffu) {
        j250_smoke_value("D2D_rectangle_pixel",pixels[72u*256u+16u]);
        j250_smoke_value("D2D_background_pixel",pixels[95u*256u+255u]);hr=E_FAIL;goto done;
    }
    for(UINT y=4;y<58;y++)for(UINT x=8;x<248;x++)
        if((pixels[y*256u+x]&0x00ffffffu)!=0x000000ffu)++textPixels;
    j250_smoke_value("DirectWrite_nonbackground_pixels",textPixels);
    if(!textPixels)hr=E_FAIL;
done:
    RELEASE(format);RELEASE(write);RELEASE(brush);RELEASE(target);
    RELEASE(factory);RELEASE(surface);RELEASE(texture);
    return hr;
}
