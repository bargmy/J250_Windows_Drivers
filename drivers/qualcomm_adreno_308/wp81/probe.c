/* Headless phone probe. No desktop shell, window or WARP dependency. */
#define COBJMACROS
#include <windows.h>
#include <d3d11.h>

static void report(const char *phase, HRESULT hr)
{
    char number[] = "0x00000000\r\n";
    for (unsigned i = 0; i != 8; ++i)
        number[9-i] = "0123456789ABCDEF"[((UINT)hr >> (4*i)) & 15];
    OutputDebugStringA(phase);
    OutputDebugStringA(number);
}

void mainCRTStartup(void)
{
    ID3D11Device *device = NULL;
    ID3D11DeviceContext *ctx = NULL;
    ID3D11Texture2D *target = NULL, *staging = NULL;
    ID3D11RenderTargetView *view = NULL;
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_9_3, D3D_FEATURE_LEVEL_9_2, D3D_FEATURE_LEVEL_9_1};
    D3D_FEATURE_LEVEL level = 0;
    D3D11_TEXTURE2D_DESC desc = {0};
    D3D11_MAPPED_SUBRESOURCE mapped = {0};
    const FLOAT red[] = {1, 0, 0, 1};
    SetEnvironmentVariableW(L"J250_STRICT_HARDWARE", L"1");
    HRESULT hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_HARDWARE, NULL,
        D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, 3, D3D11_SDK_VERSION, &device, &level, &ctx);
    report("J250 hardware device: ", hr);
    if (FAILED(hr)) goto done;
    report("J250 feature level: ", (HRESULT)level);
    desc.Width = desc.Height = 16;
    desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET;
    hr = ID3D11Device_CreateTexture2D(device, &desc, NULL, &target);
    if (FAILED(hr)) goto done;
    hr = ID3D11Device_CreateRenderTargetView(device, (ID3D11Resource *)target, NULL, &view);
    if (FAILED(hr)) goto done;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    hr = ID3D11Device_CreateTexture2D(device, &desc, NULL, &staging);
    if (FAILED(hr)) goto done;
    ID3D11DeviceContext_ClearRenderTargetView(ctx, view, red);
    ID3D11DeviceContext_CopyResource(ctx, (ID3D11Resource *)staging, (ID3D11Resource *)target);
    hr = ID3D11DeviceContext_Map(ctx, (ID3D11Resource *)staging, 0, D3D11_MAP_READ, 0, &mapped);
    if (FAILED(hr)) goto done;
    if (!mapped.pData || mapped.RowPitch < 64) hr = E_FAIL;
    for (UINT y = 0; y < 16 && SUCCEEDED(hr); ++y) {
        const UINT *row = (const UINT *)((const BYTE *)mapped.pData + y*mapped.RowPitch);
        for (UINT x = 0; x < 16; ++x)
            if (row[x] != 0xffff0000u) hr = E_FAIL;
    }
    ID3D11DeviceContext_Unmap(ctx, (ID3D11Resource *)staging, 0);
done:
    report("J250 final result: ", hr);
    if (view) ID3D11RenderTargetView_Release(view);
    if (staging) ID3D11Texture2D_Release(staging);
    if (target) ID3D11Texture2D_Release(target);
    if (ctx) ID3D11DeviceContext_Release(ctx);
    if (device) ID3D11Device_Release(device);
    ExitProcess((UINT)hr);
}
