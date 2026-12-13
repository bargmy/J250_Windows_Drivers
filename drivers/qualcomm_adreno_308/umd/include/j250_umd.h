/* SPDX-License-Identifier: MIT */
#ifndef J250_UMD_H
#define J250_UMD_H

/* These are the original WDK 8.1 declarations, not a reconstructed DDI. */
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <d3d9types.h>
#include <d3dumddi.h>
#include "j250_render_wire.h"

#ifndef J250_ENABLE_SHADER_COMPILER
#define J250_ENABLE_SHADER_COMPILER 0
#endif

HRESULT APIENTRY OpenAdapter(D3DDDIARG_OPENADAPTER *args);

#endif
