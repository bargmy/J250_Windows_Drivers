/* SPDX-License-Identifier: MS-PL
 * Single internal DSI panel. Source rotations are implemented by the CPU;
 * panel timings and DSI mode remain those validated at firmware handoff.
 */
/* Microsoft KMDOD interface model: Copyright (c) Microsoft Corporation.
 * J250F implementation and ownership integration: Copyright (c) 2026. */
#include "j250_display.h"
#if J250_ENABLE_RENDER_BACKEND
#include "j250_wddm_backend.h"
#endif

static D3DKMDT_VIDPN_PRESENT_PATH_ROTATION J250NormalizeRotation(
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation)
{
    if (rotation == D3DKMDT_VPPR_NOTSPECIFIED || rotation == D3DKMDT_VPPR_UNINITIALIZED)
        return D3DKMDT_VPPR_IDENTITY;
    return rotation;
}

static BOOLEAN J250RotationMatches(ULONG width, ULONG height,
                                   D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation,
                                   BOOLEAN allowUnpinned)
{
    rotation = J250NormalizeRotation(rotation);
#if J250_ENABLE_RENDER_BACKEND
    /* The render primary can also be landscape. CopyPrimary rotates it
     * into the fixed panel only when the path requests a quarter turn. */
    if(!j250_primary_size(width,height))return FALSE;
    if(width>height)
        return rotation==D3DKMDT_VPPR_ROTATE90 || rotation==D3DKMDT_VPPR_ROTATE270 ||
               (allowUnpinned && rotation==D3DKMDT_VPPR_UNPINNED);
#else
    /* VidPN's shared primary uses the NON-ROTATED dimensions. Only the
     * actual PresentDisplayOnly source-image layout swaps when Rotate is
     * set. Requiring a landscape source mode here would incorrectly reject
     * the native pinned mode for ROTATE90/270. */
    if (width != J250_WIDTH || height != J250_HEIGHT) return FALSE;
#endif
    return rotation == D3DKMDT_VPPR_IDENTITY || rotation == D3DKMDT_VPPR_ROTATE90 ||
           rotation == D3DKMDT_VPPR_ROTATE180 || rotation == D3DKMDT_VPPR_ROTATE270 ||
           (allowUnpinned && rotation == D3DKMDT_VPPR_UNPINNED);
}

BOOLEAN J250PathValid(const D3DKMDT_VIDPN_PRESENT_PATH *p, BOOLEAN allowUnpinned)
{
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation;
    D3DKMDT_VIDPN_PRESENT_PATH_SCALING scaling;
    if (!p || p->VidPnSourceId != 0 || p->VidPnTargetId != 0 ||
        p->GammaRamp.Type != D3DDDI_GAMMARAMP_DEFAULT ||
        p->VisibleFromActiveTLOffset.cx || p->VisibleFromActiveTLOffset.cy ||
        p->VisibleFromActiveBROffset.cx || p->VisibleFromActiveBROffset.cy)
        return FALSE;
    if (p->CopyProtection.CopyProtectionType != D3DKMDT_VPPMT_UNINITIALIZED &&
        p->CopyProtection.CopyProtectionType != D3DKMDT_VPPMT_NOPROTECTION)
        return FALSE;
    if (p->VidPnTargetColorBasis != D3DKMDT_CB_UNINITIALIZED &&
        p->VidPnTargetColorBasis != D3DKMDT_CB_SRGB &&
        p->VidPnTargetColorBasis != D3DKMDT_CB_SCRGB) return FALSE;
    scaling = p->ContentTransformation.Scaling;
    if (scaling != D3DKMDT_VPPS_IDENTITY && scaling != D3DKMDT_VPPS_NOTSPECIFIED &&
        scaling != D3DKMDT_VPPS_UNINITIALIZED &&
        !(allowUnpinned && scaling == D3DKMDT_VPPS_UNPINNED)) return FALSE;
    rotation = J250NormalizeRotation(p->ContentTransformation.Rotation);
    return rotation == D3DKMDT_VPPR_IDENTITY || rotation == D3DKMDT_VPPR_ROTATE90 ||
           rotation == D3DKMDT_VPPR_ROTATE180 || rotation == D3DKMDT_VPPR_ROTATE270 ||
           (allowUnpinned && rotation == D3DKMDT_VPPR_UNPINNED);
}

BOOLEAN J250SourceModeValid(const D3DKMDT_VIDPN_SOURCE_MODE *m)
{
    const D3DKMDT_GRAPHICS_RENDERING_FORMAT *g;
    if (!m || m->Type != D3DKMDT_RMT_GRAPHICS) return FALSE;
    g = &m->Format.Graphics;
    if (!J250RotationMatches(g->PrimSurfSize.cx, g->PrimSurfSize.cy, D3DKMDT_VPPR_UNPINNED, TRUE) ||
        g->VisibleRegionSize.cx != g->PrimSurfSize.cx ||
        g->VisibleRegionSize.cy != g->PrimSurfSize.cy ||
        g->PixelValueAccessMode != D3DKMDT_PVAM_DIRECT ||
        (g->PixelFormat != D3DDDIFMT_A8R8G8B8 && g->PixelFormat != D3DDDIFMT_X8R8G8B8) ||
        (g->ColorBasis != D3DKMDT_CB_SCRGB && g->ColorBasis != D3DKMDT_CB_SRGB &&
         g->ColorBasis != D3DKMDT_CB_UNINITIALIZED)) return FALSE;
    return g->Stride >= g->PrimSurfSize.cx * 4U &&
           g->Stride <= 0x7fffffffU / g->PrimSurfSize.cy;
}

VOID J250FillSignal(D3DKMDT_VIDEO_SIGNAL_INFO *s)
{
    RtlZeroMemory(s, sizeof(*s));
    s->VideoStandard = D3DKMDT_VSS_OTHER;
    /* Captured on J250F INTF1. StartDevice verifies the inherited mode. */
    s->ActiveSize.cx=J250_WIDTH;s->ActiveSize.cy=J250_HEIGHT;
    s->TotalSize.cx=710;s->TotalSize.cy=976;
    s->VSyncFreq.Numerator=60;s->VSyncFreq.Denominator=1;
    s->HSyncFreq.Numerator=976*60;s->HSyncFreq.Denominator=1;
    s->PixelRate=710*976*60;
    s->ScanLineOrdering = D3DDDI_VSSLO_PROGRESSIVE;
}

/* Logical monitor timings for the software-scaled connector. The actual
 * DSI clock, scanout and panel memory stay at the firmware handoff mode. */
static const ULONG monitorModes[][2]={{J250_WIDTH,J250_HEIGHT},
#if J250_ENABLE_RENDER_BACKEND
    J250_SCALED_MODES
#endif
};
static void MonitorSignal(D3DKMDT_VIDEO_SIGNAL_INFO *s,ULONG index)
{
    J250FillSignal(s);
    if(index){
        s->ActiveSize.cx=monitorModes[index][0];s->ActiveSize.cy=monitorModes[index][1];
        s->TotalSize.cx=s->ActiveSize.cx+170;s->TotalSize.cy=s->ActiveSize.cy+16;
        s->HSyncFreq.Numerator=s->TotalSize.cy*60;
        s->PixelRate=s->TotalSize.cx*s->HSyncFreq.Numerator;
    }
}
BOOLEAN J250TargetModeValid(const D3DKMDT_VIDPN_TARGET_MODE *m)
{
    const D3DKMDT_VIDEO_SIGNAL_INFO *s;
    if (!m) return FALSE;
    s = &m->VideoSignalInfo;
    for(ULONG k=0;k<RTL_NUMBER_OF(monitorModes);k++){
        D3DKMDT_VIDEO_SIGNAL_INFO expected;
        MonitorSignal(&expected,k);
        if(s->ActiveSize.cx!=expected.ActiveSize.cx||s->ActiveSize.cy!=expected.ActiveSize.cy)continue;
        return s->TotalSize.cx==expected.TotalSize.cx&&s->TotalSize.cy==expected.TotalSize.cy&&
           s->ScanLineOrdering==D3DDDI_VSSLO_PROGRESSIVE&&
           s->VSyncFreq.Denominator&&s->VSyncFreq.Numerator==60ULL*s->VSyncFreq.Denominator&&
           s->HSyncFreq.Denominator&&s->HSyncFreq.Numerator==(ULONGLONG)expected.HSyncFreq.Numerator*s->HSyncFreq.Denominator&&
           s->PixelRate==expected.PixelRate;
    }
    return FALSE;
}

static NTSTATUS J250OpenVidPn(J250_DEVICE *d, D3DKMDT_HVIDPN vidpn,
                              const DXGK_VIDPN_INTERFACE **interface,
                              D3DKMDT_HVIDPNTOPOLOGY *topology,
                              const DXGK_VIDPNTOPOLOGY_INTERFACE **topologyInterface,
                              SIZE_T *paths)
{
    NTSTATUS status;
    *interface = NULL; *topologyInterface = NULL; *topology = 0; *paths = 0;
    status = d->Dxgk.DxgkCbQueryVidPnInterface(vidpn, DXGK_VIDPN_INTERFACE_VERSION_V1, interface);
    if (!NT_SUCCESS(status)) return status;
    status = (*interface)->pfnGetTopology(vidpn, topology, topologyInterface);
    if (!NT_SUCCESS(status)) return status;
    return (*topologyInterface)->pfnGetNumPaths(*topology, paths);
}

/* Acquire/release both pinned mode infos on every path; this helper does not
 * retain framework-owned pointers in the device extension. */
static NTSTATUS J250CheckPinned(const DXGK_VIDPN_INTERFACE *v, D3DKMDT_HVIDPN vidpn,
                                const D3DKMDT_VIDPN_PRESENT_PATH *path,
                                BOOLEAN requirePinned, BOOLEAN *supported,
                                ULONG *width, ULONG *height)
{
    D3DKMDT_HVIDPNSOURCEMODESET sourceSet = 0;
    D3DKMDT_HVIDPNTARGETMODESET targetSet = 0;
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *si = NULL;
    const DXGK_VIDPNTARGETMODESET_INTERFACE *ti = NULL;
    const D3DKMDT_VIDPN_SOURCE_MODE *source = NULL;
    const D3DKMDT_VIDPN_TARGET_MODE *target = NULL;
    NTSTATUS status;
    *supported = FALSE; *width = *height = 0;
    status = v->pfnAcquireSourceModeSet(vidpn, 0, &sourceSet, &si);
    if (!NT_SUCCESS(status)) goto out;
    status = si->pfnAcquirePinnedModeInfo(sourceSet, &source);
    if (!NT_SUCCESS(status)) goto out;
    if (source) {
        if (!J250SourceModeValid(source) ||
            !J250RotationMatches(source->Format.Graphics.PrimSurfSize.cx,
                                  source->Format.Graphics.PrimSurfSize.cy,
                                  path->ContentTransformation.Rotation, !requirePinned)) goto out;
        *width = source->Format.Graphics.PrimSurfSize.cx;
        *height = source->Format.Graphics.PrimSurfSize.cy;
    } else if (requirePinned) goto out;
    status = v->pfnAcquireTargetModeSet(vidpn, 0, &targetSet, &ti);
    if (!NT_SUCCESS(status)) goto out;
    status = ti->pfnAcquirePinnedModeInfo(targetSet, &target);
    if (!NT_SUCCESS(status)) goto out;
    if (target ? !J250TargetModeValid(target) : requirePinned) goto out;
    *supported = TRUE;
out:
    if (source) (void)si->pfnReleaseModeInfo(sourceSet, source);
    if (sourceSet) (void)v->pfnReleaseSourceModeSet(vidpn, sourceSet);
    if (target) (void)ti->pfnReleaseModeInfo(targetSet, target);
    if (targetSet) (void)v->pfnReleaseTargetModeSet(vidpn, targetSet);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

NTSTATUS J250IsSupportedVidPn(CONST HANDLE context, DXGKARG_ISSUPPORTEDVIDPN *query)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    const DXGK_VIDPN_INTERFACE *v;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *t;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topology;
    SIZE_T paths;
    BOOLEAN supported;
    ULONG width, height;
    NTSTATUS status;
    if (!d || !query) return STATUS_INVALID_PARAMETER;
    query->IsVidPnSupported = FALSE;
    if (!query->hDesiredVidPn) { query->IsVidPnSupported = TRUE; return STATUS_SUCCESS; }
    status = J250OpenVidPn(d, query->hDesiredVidPn, &v, &topology, &t, &paths);
    if (!NT_SUCCESS(status)) return status;
    if (paths == 0) { query->IsVidPnSupported = TRUE; return STATUS_SUCCESS; }
    if (paths != 1) return STATUS_SUCCESS;
    status = t->pfnAcquireFirstPathInfo(topology, &path);
    if (!NT_SUCCESS(status)) return status;
    if (!path) return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"PathRotation60",path->ContentTransformation.Rotation);
#endif
    if (J250PathValid(path, TRUE)) {
        status = J250CheckPinned(v, query->hDesiredVidPn, path, FALSE, &supported, &width, &height);
        if (NT_SUCCESS(status)) query->IsVidPnSupported = supported;
    }
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"Supported60",query->IsVidPnSupported);
#endif
    (void)t->pfnReleasePathInfo(topology, path);
    return status;
}

NTSTATUS J250RecommendFunctionalVidPn(CONST HANDLE context,
                                     CONST DXGKARG_RECOMMENDFUNCTIONALVIDPN *recommend)
{
    UNREFERENCED_PARAMETER(context); UNREFERENCED_PARAMETER(recommend);
    /* The OS constructs the one-path topology from child/mode enumeration. */
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
}

static NTSTATUS J250AddSourceMode(const DXGK_VIDPNSOURCEMODESET_INTERFACE *i,
                                  D3DKMDT_HVIDPNSOURCEMODESET set, ULONG width, ULONG height, D3DDDIFORMAT format)
{
    D3DKMDT_VIDPN_SOURCE_MODE *m = NULL;
    NTSTATUS status = i->pfnCreateNewModeInfo(set, &m);
    if (!NT_SUCCESS(status)) return status;
    /* Mode Id is assigned by dxgkrnl and must not be zeroed. */
    m->Type = D3DKMDT_RMT_GRAPHICS;
    RtlZeroMemory(&m->Format, sizeof(m->Format));
    m->Format.Graphics.PrimSurfSize.cx = width;
    m->Format.Graphics.PrimSurfSize.cy = height;
    m->Format.Graphics.VisibleRegionSize = m->Format.Graphics.PrimSurfSize;
#if J250_ENABLE_RENDER_BACKEND
    m->Format.Graphics.Stride = (width*4U+J250_RENDER_ROW_ALIGNMENT-1U)&~(J250_RENDER_ROW_ALIGNMENT-1U);
#else
    m->Format.Graphics.Stride = width * 4U;
#endif
    m->Format.Graphics.PixelFormat = format;
    /* The inherited panel consumes the same BGRX bytes that Windows supplies. */
    m->Format.Graphics.ColorBasis = D3DKMDT_CB_SRGB;
    m->Format.Graphics.PixelValueAccessMode = D3DKMDT_PVAM_DIRECT;
    status = i->pfnAddMode(set, m);
    if (!NT_SUCCESS(status)) (void)i->pfnReleaseModeInfo(set, m);
    return status == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET ? STATUS_SUCCESS : status;
}

static NTSTATUS J250EnsureSourceSet(const DXGK_VIDPN_INTERFACE *v,
                                    const DXGKARG_ENUMVIDPNCOFUNCMODALITY *args,
                                    const D3DKMDT_VIDPN_PRESENT_PATH *path)
{
    D3DKMDT_HVIDPNSOURCEMODESET set = 0;
    const DXGK_VIDPNSOURCEMODESET_INTERFACE *i = NULL;
    const D3DKMDT_VIDPN_SOURCE_MODE *m = NULL;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation =
        J250NormalizeRotation(path->ContentTransformation.Rotation);
    NTSTATUS status;
    status = v->pfnAcquireSourceModeSet(args->hConstrainingVidPn, 0, &set, &i);
    if (!NT_SUCCESS(status)) return status;
    status = i->pfnAcquirePinnedModeInfo(set, &m);
    if (!NT_SUCCESS(status)) goto out;
    if (m) {
        if (!J250SourceModeValid(m) ||
            !J250RotationMatches(m->Format.Graphics.PrimSurfSize.cx,
                                  m->Format.Graphics.PrimSurfSize.cy, rotation, TRUE))
            status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
        goto out;
    }
    if (args->EnumPivotType == D3DKMDT_EPT_VIDPNSOURCE && args->EnumPivot.VidPnSourceId == 0)
        goto out;
    status = v->pfnReleaseSourceModeSet(args->hConstrainingVidPn, set);
    set = 0;
    if (!NT_SUCCESS(status)) return status;
    status = v->pfnCreateNewSourceModeSet(args->hConstrainingVidPn, 0, &set, &i);
    if (!NT_SUCCESS(status)) return status;
    status = J250AddSourceMode(i, set, J250_WIDTH, J250_HEIGHT, D3DDDIFMT_A8R8G8B8);
    if (!NT_SUCCESS(status)) goto out;
#if J250_ENABLE_RENDER_BACKEND
    status=J250AddSourceMode(i,set,J250_WIDTH,J250_HEIGHT,D3DDDIFMT_X8R8G8B8);
    if(!NT_SUCCESS(status))goto out;
    for(unsigned k=1;k<RTL_NUMBER_OF(monitorModes);k++){
            ULONG w=monitorModes[k][0],h=monitorModes[k][1];
            status=J250AddSourceMode(i,set,w,h,D3DDDIFMT_A8R8G8B8);
            if(!NT_SUCCESS(status))goto out;
            status=J250AddSourceMode(i,set,w,h,D3DDDIFMT_X8R8G8B8);
            if(!NT_SUCCESS(status))goto out;
    }
    if(rotation==D3DKMDT_VPPR_ROTATE90 || rotation==D3DKMDT_VPPR_ROTATE270 ||
       rotation==D3DKMDT_VPPR_UNPINNED){
        status=J250AddSourceMode(i,set,J250_HEIGHT,J250_WIDTH,D3DDDIFMT_A8R8G8B8);
        if(!NT_SUCCESS(status))goto out;
        status=J250AddSourceMode(i,set,J250_HEIGHT,J250_WIDTH,D3DDDIFMT_X8R8G8B8);
        if(!NT_SUCCESS(status))goto out;
    }
#endif
    status = v->pfnAssignSourceModeSet(args->hConstrainingVidPn, 0, set);
    if (NT_SUCCESS(status)) set = 0; /* Ownership passed to dxgkrnl. */
out:
    if (m) (void)i->pfnReleaseModeInfo(set, m);
    if (set) (void)v->pfnReleaseSourceModeSet(args->hConstrainingVidPn, set);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

static NTSTATUS J250EnsureTargetSet(const DXGK_VIDPN_INTERFACE *v,
                                    const DXGKARG_ENUMVIDPNCOFUNCMODALITY *args)
{
    D3DKMDT_HVIDPNTARGETMODESET set = 0;
    const DXGK_VIDPNTARGETMODESET_INTERFACE *i = NULL;
    const D3DKMDT_VIDPN_TARGET_MODE *pinned = NULL;
    D3DKMDT_VIDPN_TARGET_MODE *m = NULL;
    NTSTATUS status = v->pfnAcquireTargetModeSet(args->hConstrainingVidPn, 0, &set, &i);
    if (!NT_SUCCESS(status)) return status;
    status = i->pfnAcquirePinnedModeInfo(set, &pinned);
    if (!NT_SUCCESS(status)) goto out;
    if (pinned) {
        if (!J250TargetModeValid(pinned)) status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
        goto out;
    }
    if (args->EnumPivotType == D3DKMDT_EPT_VIDPNTARGET && args->EnumPivot.VidPnTargetId == 0)
        goto out;
    status = v->pfnReleaseTargetModeSet(args->hConstrainingVidPn, set);
    set = 0;
    if (!NT_SUCCESS(status)) return status;
    status = v->pfnCreateNewTargetModeSet(args->hConstrainingVidPn, 0, &set, &i);
    if (!NT_SUCCESS(status)) return status;
    for(ULONG k=0;k<RTL_NUMBER_OF(monitorModes);k++){
        status = i->pfnCreateNewModeInfo(set, &m);
        if (!NT_SUCCESS(status)) goto out;
        MonitorSignal(&m->VideoSignalInfo,k);
        m->Preference = k?D3DKMDT_MP_NOTPREFERRED:D3DKMDT_MP_PREFERRED;
        status = i->pfnAddMode(set, m);
        if (NT_SUCCESS(status)) m = NULL;
        else goto out;
    }
    status = v->pfnAssignTargetModeSet(args->hConstrainingVidPn, 0, set);
    if (NT_SUCCESS(status)) set = 0;
out:
    if (m) (void)i->pfnReleaseModeInfo(set, m);
    if (pinned) (void)i->pfnReleaseModeInfo(set, pinned);
    if (set) (void)v->pfnReleaseTargetModeSet(args->hConstrainingVidPn, set);
    return NT_SUCCESS(status) ? STATUS_SUCCESS : status;
}

NTSTATUS J250EnumVidPnCofuncModality(CONST HANDLE context,
                                    CONST DXGKARG_ENUMVIDPNCOFUNCMODALITY *args)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    const DXGK_VIDPN_INTERFACE *v;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *t;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    D3DKMDT_VIDPN_PRESENT_PATH update;
    D3DKMDT_HVIDPNTOPOLOGY topology;
    SIZE_T paths;
    BOOLEAN changed = FALSE;
    NTSTATUS status;
    if (!d || !args) return STATUS_INVALID_PARAMETER;
    status = J250OpenVidPn(d, args->hConstrainingVidPn, &v, &topology, &t, &paths);
    if (!NT_SUCCESS(status)) return status;
    if (paths == 0) return STATUS_SUCCESS;
    if (paths != 1) return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    status = t->pfnAcquireFirstPathInfo(topology, &path);
    if (!NT_SUCCESS(status)) return status;
    if (!path) return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (!J250PathValid(path, TRUE)) { status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED; goto out; }
    status = J250EnsureSourceSet(v, args, path);
    if (!NT_SUCCESS(status)) goto out;
    status = J250EnsureTargetSet(v, args);
    if (!NT_SUCCESS(status)) goto out;
    update = *path;
    if (!(args->EnumPivotType == D3DKMDT_EPT_SCALING && args->EnumPivot.VidPnSourceId == 0 &&
          args->EnumPivot.VidPnTargetId == 0) &&
        path->ContentTransformation.Scaling == D3DKMDT_VPPS_UNPINNED) {
        RtlZeroMemory(&update.ContentTransformation.ScalingSupport,
                       sizeof(update.ContentTransformation.ScalingSupport));
        update.ContentTransformation.ScalingSupport.Identity = 1;
        changed = TRUE;
    }
    if (!(args->EnumPivotType == D3DKMDT_EPT_ROTATION && args->EnumPivot.VidPnSourceId == 0 &&
          args->EnumPivot.VidPnTargetId == 0) &&
        path->ContentTransformation.Rotation == D3DKMDT_VPPR_UNPINNED) {
        RtlZeroMemory(&update.ContentTransformation.RotationSupport,
                       sizeof(update.ContentTransformation.RotationSupport));
        update.ContentTransformation.RotationSupport.Identity = 1;
        update.ContentTransformation.RotationSupport.Rotate180 = 1;
        update.ContentTransformation.RotationSupport.Rotate90 = 1;
        update.ContentTransformation.RotationSupport.Rotate270 = 1;
        changed = TRUE;
    }
    if (changed) status = t->pfnUpdatePathSupportInfo(topology, &update);
out:
    (void)t->pfnReleasePathInfo(topology, path);
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"Enumerate60",status);
#endif
    return status;
}

NTSTATUS J250CommitVidPn(CONST HANDLE context, CONST DXGKARG_COMMITVIDPN *commit)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    const DXGK_VIDPN_INTERFACE *v;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *t;
    const D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topology;
    SIZE_T paths;
    ULONG width, height;
    BOOLEAN supported;
    NTSTATUS status;
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"EnterCommit60",1);
#endif
    if (!d || !commit || (commit->AffectedVidPnSourceId != 0 &&
        commit->AffectedVidPnSourceId != D3DDDI_ID_ALL)) return STATUS_INVALID_PARAMETER;
    status = J250OpenVidPn(d, commit->hFunctionalVidPn, &v, &topology, &t, &paths);
    if (!NT_SUCCESS(status)) return status;
    if (paths == 0) {
        ExAcquireFastMutex(&d->PresentMutex);
        J250Blank(d); d->ModeActive = FALSE;
        ExReleaseFastMutex(&d->PresentMutex);
        return STATUS_SUCCESS;
    }
    if (paths != 1) return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    status = t->pfnAcquireFirstPathInfo(topology, &path);
    if (!NT_SUCCESS(status)) return status;
    if (!path) return STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY;
    if (!J250PathValid(path, FALSE)) { status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED; goto out; }
    status = J250CheckPinned(v, commit->hFunctionalVidPn, path, TRUE, &supported, &width, &height);
    if (!NT_SUCCESS(status)) goto out;
    if (!supported) { status = STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED; goto out; }
    ExAcquireFastMutex(&d->PresentMutex);
    if (!d->Started || !d->Owned) status = STATUS_DEVICE_NOT_READY;
    else {
        /* Keep the visible frame during an active same-mode recommit.
         * Power-off, source hide, disconnect and mode changes still blank. */
        D3DKMDT_VIDPN_PRESENT_PATH_ROTATION next =
            J250NormalizeRotation(path->ContentTransformation.Rotation);
        if (!d->ModeActive || !d->Visible || d->PathPoweredOff ||
            commit->Flags.PathPoweredOff || d->Rotation != next ||
            d->SourceWidth != width || d->SourceHeight != height)
            J250Blank(d);
        d->Rotation = next;
        d->SourceWidth = width; d->SourceHeight = height;
        d->ModeActive = TRUE;
        /* A mode can change while powered off. Keep the new software
         * configuration without displaying it until the path powers on. */
        d->PathPoweredOff = commit->Flags.PathPoweredOff;
        d->NeedsFullPresent = TRUE;
#if J250_ENABLE_RENDER_BACKEND
        if(d->RenderOnline)status=J250WddmRefresh(d,d->PathPoweredOff||!d->Visible);
#endif
        J250Report(d, J250_STAGE_COMMITTED, status);
    }
    ExReleaseFastMutex(&d->PresentMutex);
out:
    (void)t->pfnReleasePathInfo(topology, path);
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"Commit60",status);
#endif
    return status;
}

NTSTATUS J250UpdateActiveVidPnPresentPath(CONST HANDLE context,
                                         CONST DXGKARG_UPDATEACTIVEVIDPNPRESENTPATH *update)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    NTSTATUS status = STATUS_SUCCESS;
    if (!d || !update) return STATUS_INVALID_PARAMETER;
    if (!J250PathValid(&update->VidPnPresentPathInfo, FALSE))
        return STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED;
    ExAcquireFastMutex(&d->PresentMutex);
    if (!d->Started || !d->Owned) status = STATUS_DEVICE_NOT_READY;
    else {
        d->Rotation = J250NormalizeRotation(update->VidPnPresentPathInfo.ContentTransformation.Rotation);
#if !J250_ENABLE_RENDER_BACKEND
        d->SourceWidth = J250_WIDTH; d->SourceHeight = J250_HEIGHT;
#endif
        d->NeedsFullPresent = TRUE;
    }
    ExReleaseFastMutex(&d->PresentMutex);
    return status;
}

NTSTATUS J250RecommendMonitorModes(CONST HANDLE context,
                                   CONST DXGKARG_RECOMMENDMONITORMODES *recommend)
{
    D3DKMDT_MONITOR_SOURCE_MODE *mode = NULL;
    const DXGK_MONITORSOURCEMODESET_INTERFACE *i;
    NTSTATUS status;
    UNREFERENCED_PARAMETER(context);
    if (!recommend || recommend->VideoPresentTargetId != 0 ||
        !recommend->pMonitorSourceModeSetInterface) return STATUS_INVALID_PARAMETER;
    i = recommend->pMonitorSourceModeSetInterface;
    for(ULONG k=0;k<RTL_NUMBER_OF(monitorModes);k++){
    status = i->pfnCreateNewModeInfo(recommend->hMonitorSourceModeSet, &mode);
    if (!NT_SUCCESS(status)) return status;
    MonitorSignal(&mode->VideoSignalInfo,k);
    mode->Origin = D3DKMDT_MCO_DRIVER;
    mode->Preference = k?D3DKMDT_MP_NOTPREFERRED:D3DKMDT_MP_PREFERRED;
    mode->ColorBasis = D3DKMDT_CB_SRGB;
    mode->ColorCoeffDynamicRanges.FirstChannel = 8;
    mode->ColorCoeffDynamicRanges.SecondChannel = 8;
    mode->ColorCoeffDynamicRanges.ThirdChannel = 8;
    mode->ColorCoeffDynamicRanges.FourthChannel = 0;
    status = i->pfnAddMode(recommend->hMonitorSourceModeSet, mode);
    if (!NT_SUCCESS(status)) (void)i->pfnReleaseModeInfo(recommend->hMonitorSourceModeSet, mode);
    if(!NT_SUCCESS(status)&&status!=STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET)return status;
    mode=NULL;
    }
#if J250_ENABLE_RENDER_BACKEND
    J250BootValue(L"Monitor60",status);
#endif
    return status == STATUS_GRAPHICS_MODE_ALREADY_IN_MODESET ? STATUS_SUCCESS : status;
}

NTSTATUS J250QueryVidPnHWCapability(CONST HANDLE context, DXGKARG_QUERYVIDPNHWCAPABILITY *caps)
{
    UNREFERENCED_PARAMETER(context);
    if (!caps || caps->SourceId != 0 || caps->TargetId != 0) return STATUS_INVALID_PARAMETER;
    RtlZeroMemory(&caps->VidPnHWCaps, sizeof(caps->VidPnHWCaps));
    caps->VidPnHWCaps.DriverRotation = 1;
    caps->VidPnHWCaps.DriverColorConvert = 0;
    return STATUS_SUCCESS;
}
