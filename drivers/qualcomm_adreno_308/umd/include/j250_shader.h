/* SPDX-License-Identifier: MIT */
#ifndef J250_UMD_SHADER_H
#define J250_UMD_SHADER_H
#include "j250_umd.h"
#include "j250_d3d9_shader.h"
#include "j250_ir3_runtime.h"

typedef struct J250_UMD_SHADER_STATE J250_UMD_SHADER_STATE;
enum J250_UMD_CONSTANT_KIND { J250_UMD_FLOAT_CONSTANT, J250_UMD_INT_CONSTANT, J250_UMD_BOOL_CONSTANT };
struct J250_UMD_VERTEX_ELEMENT {
    D3DDDIVERTEXELEMENT Ddi;
    UINT A3xxFormat, Components, Bytes;
};
struct J250_UMD_VERTEX_DECLARATION {
    UINT Count;
    struct J250_UMD_VERTEX_ELEMENT Element[16];
};
/* Caller serializes all operations on one state with the device lock. The
 * implementation also serializes Mesa compilation across different devices.
 * Process-local binaries are owned by the compiler DLL and never submitted
 * through the current typed copy/fill kernel ABI. */
HRESULT J250UmdShadersCreate(J250_UMD_SHADER_STATE **);
VOID J250UmdShadersDestroy(J250_UMD_SHADER_STATE *);
HRESULT J250UmdShaderCreate(J250_UMD_SHADER_STATE *,UINT stage,const VOID *code,UINT bytes,HANDLE *);
HRESULT J250UmdShaderBind(J250_UMD_SHADER_STATE *,UINT stage,HANDLE);
HRESULT J250UmdShaderDelete(J250_UMD_SHADER_STATE *,UINT stage,HANDLE);
HRESULT J250UmdShaderConstants(J250_UMD_SHADER_STATE *,UINT stage,UINT kind,UINT start,UINT count,const VOID *);
HRESULT J250UmdShaderDeclarationCreate(J250_UMD_SHADER_STATE *,UINT count,const D3DDDIVERTEXELEMENT *,HANDLE *);
HRESULT J250UmdShaderDeclarationBind(J250_UMD_SHADER_STATE *,HANDLE);
HRESULT J250UmdShaderDeclarationDelete(J250_UMD_SHADER_STATE *,HANDLE);
/* Borrowed only while the owning device lock and object remain held. This
 * prepares shader-local DEF/DEFI/DEFB overlays from independent device state.
 * It is compiler/binding information, not hardware authorization or a Draw. */
HRESULT J250UmdShaderBinding(J250_UMD_SHADER_STATE *,UINT stage,
    const struct j250_ir3_binary **,const uint32_t (**constants)[4]);
const struct J250_UMD_VERTEX_DECLARATION *J250UmdShaderDeclaration(J250_UMD_SHADER_STATE *);
#endif
