/* SPDX-License-Identifier: MIT. Type-checked separately for 11.1 and WDDM 1.3. */
#include "j250_device_common.inc"
    f->pfnCalcPrivateRasterizerStateSize=rasterSize11_1;f->pfnCreateRasterizerState=createRaster11_1;
    f->pfnCalcPrivateBlendStateSize=blendSize11_1;f->pfnCreateBlendState=createBlend11_1;
    f->pfnCalcPrivateShaderSize=shaderSize11_1;
    f->pfnCreateVertexShader=createVS11_1;f->pfnCreatePixelShader=createPS11_1;
    f->pfnResourceCopyRegion=copyRegion11_1;f->pfnResourceUpdateSubresourceUP=updatePixels11_1;
    f->pfnDefaultConstantBufferUpdateSubresourceUP=updatePixels11_1;
    f->pfnGsSetConstantBuffers=f->pfnHsSetConstantBuffers=f->pfnDsSetConstantBuffers=f->pfnCsSetConstantBuffers=unusedCB1;
    f->pfnVsSetConstantBuffers=vsConstants11_1;f->pfnPsSetConstantBuffers=psConstants11_1;
    f->pfnFlush=flush11_1;f->pfnDiscard=discard11_1;f->pfnClearView=clearView11_1;
    f->pfnCheckDirectFlipSupport=directFlip11_1;
    f->pfnDynamicConstantBufferMapNoOverwrite=mapTexture;
