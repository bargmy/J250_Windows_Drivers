/* SPDX-License-Identifier: MIT */
#ifndef J250_WDDM_BACKEND_H
#define J250_WDDM_BACKEND_H
#include "j250_display.h"
#include "j250_kmd_objects.h"
typedef struct J250_WDDM_BACKEND J250_WDDM_BACKEND;
/* PASSIVE lifecycle; caller excludes display presentation. A failed Create may
 * retain *out if live hardware/table/page ownership cannot safely be released. */
NTSTATUS J250WddmBackendCreate(J250_DEVICE *,const CM_RESOURCE_LIST *,J250_WDDM_BACKEND **);
NTSTATUS J250WddmBeginDisplay(J250_WDDM_BACKEND *);
VOID J250WddmEndDisplay(J250_WDDM_BACKEND *);
NTSTATUS J250WddmBackendDestroy(J250_WDDM_BACKEND *);
J250_RENDER_KMD_ADAPTER *J250WddmBackendAdapter(J250_WDDM_BACKEND *);
#if J250_ENABLE_RENDER_BACKEND
DXGKDDI_SETVIDPNSOURCEADDRESS J250WddmSetSource;
NTSTATUS J250ScheduledDraw(J250_DEVICE *,const J250_KMD_ALLOCATION_SNAPSHOT *,
                             const J250_KMD_ALLOCATION_SNAPSHOT *src,
                            const struct j250_render_command *,ULONG);
NTSTATUS J250WddmAttach(J250_DEVICE *,const CM_RESOURCE_LIST *);
NTSTATUS J250WddmDetach(J250_DEVICE *);
VOID J250WddmBindDisplayDdis(DRIVER_INITIALIZATION_DATA *);
#endif
#endif

VOID J250BootValue(PCWSTR,NTSTATUS);
