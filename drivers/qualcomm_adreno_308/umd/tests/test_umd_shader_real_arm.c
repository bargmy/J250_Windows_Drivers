/* SPDX-License-Identifier: MIT
 * Actual DDI -> bounded D3D frontend -> separately linked native Mesa DLL.
 * The runtime/VidMm/Win32/CRT environment still requires a documented model.
 * This file deliberately defines no compiler function or substitute shader.
 */
#include "test_umd_arm.c"
HRESULT J250UmdTestShaderBinding(HANDLE,UINT,UINT,UINT[4],UINT *);

UINT J250UmdTestShaderCompile(void)
{
    static const UINT vertex[]={0xfffe0200u,0x0200001fu,0x80000000u,0x900f0000u,
        0x0200001fu,0x8000000au,0x900f0001u,0x02000001u,0xc00f0000u,0x90e40000u,
        0x02000001u,0xd00f0000u,0x90e40001u,0x0000ffffu};
    static const UINT pixel[]={0xffff0300u,0x05000051u,0xa00f0000u,0x3f800000u,
        0x80000000u,0x00000001u,0x7f7fffffu,0x02000001u,0x800f0800u,0xa0e40000u,0x0000ffffu};
    D3DDDIARG_CREATEVERTEXSHADERFUNC vs={sizeof(vertex),NULL};
    D3DDDIARG_CREATEPIXELSHADER ps={sizeof(pixel),NULL};
    D3DDDIARG_SETPIXELSHADERCONST constants={0u,1u};
    UINT values[4]={0u,0u,0u,0u},out[4],bytes;
    T(adapter_open()==S_OK&&device_create()==S_OK);
    T(DeviceFunctions.pfnCreateVertexShaderFunc(Device,&vs,vertex)==S_OK&&vs.ShaderHandle);
    T(DeviceFunctions.pfnCreatePixelShader(Device,&ps,pixel)==S_OK&&ps.ShaderHandle);
    T(DeviceFunctions.pfnSetVertexShaderFunc(Device,vs.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnSetPixelShader(Device,ps.ShaderHandle)==S_OK);
    T(J250UmdTestShaderBinding(Device,0u,0u,out,&bytes)==S_OK&&bytes>0u&&!(bytes&3u));
    T(DeviceFunctions.pfnSetPixelShaderConst(Device,&constants,(const FLOAT *)values)==S_OK);
    T(J250UmdTestShaderBinding(Device,1u,0u,out,&bytes)==S_OK&&bytes>0u&&!(bytes&3u));
    T(out[0]==0x3f800000u&&out[1]==0x80000000u&&out[2]==1u&&out[3]==0x7f7fffffu);
    T(!RenderCount&&!DeviceFunctions.pfnDrawPrimitive);
    T(DeviceFunctions.pfnDeleteVertexShaderFunc(Device,vs.ShaderHandle)==S_OK);
    T(DeviceFunctions.pfnDeletePixelShader(Device,ps.ShaderHandle)==S_OK);
    T(close_all()==S_OK&&CallbackFailure==0u);return 0u;
}
