/* SPDX-License-Identifier: MIT */
#ifndef J250_RUNTIME_SMOKE_H
#define J250_RUNTIME_SMOKE_H
#include <windows.h>
#include <d3d11.h>
#ifdef __cplusplus
extern "C" {
#endif
void j250_smoke_detail(const char *label, HRESULT hr);
void j250_smoke_value(const char *label, UINT value);
HRESULT j250_smoke_readback(ID3D11Device *device, ID3D11DeviceContext *context,
                           ID3D11Texture2D *source, UINT *pixels, UINT capacity);
HRESULT j250_smoke_d2d(ID3D11Device *device, ID3D11DeviceContext *context,
                      UINT *pixels, UINT capacity);
#ifdef __cplusplus
}
#endif
#endif
