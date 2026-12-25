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
#include "j250_sm4_to_tgsi.h"
#include "j250_ir3_link.h"
#include "../project/windows/driver/include/j250_draw.h"

typedef struct Shader {
    struct Device *owner;
    UINT stage,position,color,textured,programmable,nativePlan,tgsiReady,ir3Ready,ir3Bytes;
    BOOL compilePending;
    D3DKMT_HANDLE gpuAlloc;
    D3DKMT_HANDLE gatheredAlloc;
    D3DKMT_HANDLE constAlloc[8];
    UINT constSlot;
    UINT uploadedVec4s;
    uint32_t uploadedConstants[512];
    HANDLE gpuRt;
    struct j250_a3xx_shader_meta ir3Meta;
    struct j250_ir3_binary ir3Bin;
    uint32_t ir3Words[1024];
    J250CompPlan plan;
    J250Program program;
} Shader;
typedef struct Blend { struct Device *owner; UINT mode; J250BlendState state; } Blend;
typedef struct Sampler {
    struct Device *owner;
    UINT bits, min_filter, mag_filter, mip_filter;
    UINT address_u, address_v, address_w;
    UINT min_lod, max_lod, lod_bias;
} Sampler;
typedef struct Layout {
    struct Device *owner;J250InputElement element[J250_IA_REGS];UINT mask;
    D3DKMT_HANDLE packed[J250_IA_REGS];UINT capacity[J250_IA_REGS];
} Layout;
typedef struct Raster {
    struct Device *owner;
    UINT cull, scissor;
    UINT depth_bias_scale, depth_bias_offset, depth_clip_disable;
} Raster;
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
    UINT commandBytes,listEntries;
    UINT stagedDraws,stagedEntries;
    /* Small rotating snapshots for frequently rewritten IA streams. */
    D3DKMT_HANDLE streamPool[2][4][8];
    UINT streamNext[2][4];
#ifdef J250_WP81_TRACE
    UINT batchTrace,uploadBytes;
#endif
    D3DDDI_ALLOCATIONLIST *list;
    HRESULT failure;
    UINT modePresents,modeRotation;
#ifdef J250_WP81_TRACE
    D3D10DDI_HADAPTER traceHandle;
    UINT firstErrorLine,ir3Reject;
#endif
    struct Texture *vb[J250_IA_SLOTS],*ib,*constant[2][J250_VM_CB];
    /* D3D11.1 offsets/counts are in 16-byte constants, not bytes. */
    UINT constantFirst[2][J250_VM_CB],constantCount[2][J250_VM_CB];
    UINT vertexOffset[J250_IA_SLOTS],stride[J250_IA_SLOTS],indexOffset,indexSize;
    struct View *target,*inputs[128],*depthView;
    Sampler *samplers[16];
    Sampler *stageSamplers[5][16];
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
    union {
        char tgsiBuf[32768];
        float gathered[96][J250_VM_IO][4];
    };
    uint32_t vsConstDwords[512], fsConstDwords[512];
    struct j250_ir3_binary tmpIr3Bin;
    struct j250_a3xx_shader_meta tmpLinkMeta;
    struct j250_render_command attrCmds[J250_A3XX_MAX_VTX_ATTRS];
    struct j250_render_command extraCmds[24];
    UINT strictHardware, nativeDrawsSubmitted, softwareDrawsRejected;
    UINT htmlGlyphMasks;
} Device;

typedef struct Texture {
    UINT volumeDepth;
    Device *owner;
    HANDLE rt;
    D3DKMT_HANDLE allocation;
    DXGI_FORMAT format;
    UINT width,height,levels,arraySize,views,bind,access,mapped,usage,isBuffer,isDepth,misc,offered;
    BYTE *buffer;
    UINT gpuCurrent;
    UINT expandedRG8;
    UINT vertices[J250_MAX_VERTICES*8],vertexCount,background,cleared,byteCount,history;
} Texture;
typedef struct View { Texture *resource; UINT flags, firstMip, mipCount; } View;
typedef struct Batch {
    struct j250_render_batch_header header;
    struct j250_render_command command;
} Batch;
_Static_assert(sizeof(Batch)==96 && sizeof(void*)==4,"ARM32 JRB2");
HRESULT APIENTRY OpenAdapter10_2(D3D10DDIARG_OPENADAPTER *a);
