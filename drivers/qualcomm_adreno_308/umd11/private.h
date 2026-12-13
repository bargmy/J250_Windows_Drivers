/* SPDX-License-Identifier: MIT
 * Development-only Direct3D 11 DDI. No pipeline level is advertised.
 * Single-threaded immediate context, driver-private storage owned by runtime.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef LONG NTSTATUS;
#include <d3d10umddi.h>
#include "j250_render_wire.h"
#include <string.h>
#include "j250_sw_raster.h"
#include "j250_input_fetch.h"
#include "j250_compositor.h"
#include "../project/windows/driver/include/j250_draw.h"

typedef struct Shader { struct Device *owner; UINT stage,position,color,textured,programmable,nativePlan; J250CompPlan plan; J250Program program; } Shader;
typedef struct Blend { struct Device *owner; UINT mode; J250BlendState state; } Blend;
typedef struct Sampler { struct Device *owner; UINT bits; } Sampler;
typedef struct Layout {struct Device *owner;J250InputElement element[J250_IA_REGS];UINT mask;} Layout;
typedef struct Raster {struct Device *owner;UINT cull,scissor;} Raster;
typedef struct Depth {struct Device *owner;J250DepthState state;} Depth;
typedef struct Device {
    UINT ddiInterface;
    Shader *vs,*ps;
    HANDLE rt, context;
    PFNDDXGIDDI_PRESENTCB present;
    D3D10DDI_HRTCORELAYER layer;
    PFND3D10DDI_SETERROR_CB error;
    const D3DDDI_DEVICECALLBACKS *cb;
    void *commands;
    UINT commandBytes;
    D3DDDI_ALLOCATIONLIST *list;
    HRESULT failure;
    struct Texture *vb[J250_IA_SLOTS],*ib,*constant[2][J250_VM_CB];
    /* D3D11.1 offsets/counts are in 16-byte constants, not bytes. */
    UINT constantFirst[2][J250_VM_CB],constantCount[2][J250_VM_CB];
    UINT vertexOffset[J250_IA_SLOTS],stride[J250_IA_SLOTS],indexOffset,indexSize;
    struct View *target,*inputs[128],*depthView;
    Sampler *samplers[16];
    Blend *blend;
    FLOAT blendFactor[4];
    Layout *layout;
    Raster *raster;
    Depth *depth;
    UINT stencilRef;
    D3D10_DDI_VIEWPORT viewport;
    RECT scissor;
    UINT hasViewport,hasScissor,clipMin,clipMax;
    UINT suppressDraw;
    UINT uv[J250_MAX_VERTICES][2];
    D3D10_DDI_PRIMITIVE_TOPOLOGY topology;
    J250_DRAW_BATCH batch;
} Device;

typedef struct Texture {
    Device *owner;
    HANDLE rt;
    D3DKMT_HANDLE allocation;
    DXGI_FORMAT format;
    UINT width,height,views,bind,access,mapped,usage,isBuffer,isDepth,misc,offered;
    BYTE *buffer;
    UINT vertices[J250_MAX_VERTICES*8],vertexCount,background,cleared,byteCount,history;
} Texture;
typedef struct View { Texture *resource; UINT flags; } View;
typedef struct Batch {
    struct j250_render_batch_header header;
    struct j250_render_command command;
} Batch;
_Static_assert(sizeof(Batch)==96 && sizeof(void*)==4,"ARM32 JRB2");
HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *a);
