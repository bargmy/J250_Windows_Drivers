/* SPDX-License-Identifier: MS-PL */
/* Microsoft KMDOD interface model: Copyright (c) Microsoft Corporation.
 * J250F implementation and ownership integration: Copyright (c) 2026. */
#include "j250_display.h"

static ULONG J250RotationValue(D3DKMDT_VIDPN_PRESENT_PATH_ROTATION rotation)
{
    switch (rotation) {
    /* WDDM's rotation angles are counter-clockwise; portable blit angles
     * are clockwise. Do not copy enum ordinals across these conventions. */
    case D3DKMDT_VPPR_ROTATE90: return J250_ROTATE_270;
    case D3DKMDT_VPPR_ROTATE180: return J250_ROTATE_180;
    case D3DKMDT_VPPR_ROTATE270: return J250_ROTATE_90;
    default: return J250_ROTATE_0;
    }
}

static J250_RECT J250Rect(const RECT *r)
{
    J250_RECT result;
    result.left = r->left; result.top = r->top;
    result.right = r->right; result.bottom = r->bottom;
    return result;
}

/* Windows8.1's MmCopyMemory safely reads caller virtual memory (including
 * pageable/user addresses) without an unhandled kernel fault. Destination
 * storage is always NonPagedPoolNx. Clang ARM32 lacks SEH, so no naked
 * dereference of pSource or caller-provided rectangle arrays is used. */
static NTSTATUS J250Snapshot(PVOID destination, const VOID *source, SIZE_T length)
{
    MM_COPY_ADDRESS address;
    SIZE_T copied = 0;
    NTSTATUS status;
    if (!length) return STATUS_SUCCESS;
    if (!destination || !source || (ULONG_PTR)source > MAXULONG_PTR - (length - 1U))
        return STATUS_INVALID_PARAMETER;
    address.VirtualAddress = (PVOID)source;
    status = MmCopyMemory(destination, address, length, MM_COPY_MEMORY_VIRTUAL, &copied);
    if (!NT_SUCCESS(status)) return status;
    return copied == length ? STATUS_SUCCESS : STATUS_PARTIAL_COPY;
}

/* Validated dirty rectangles, in arbitrary order. The bitmap covers both
 * panel orientations. Join gaps smaller than eight rows to limit guarded
 * copy calls. Only use for packed partial updates. */
static ULONG J250RowRuns(const RECT *rects, ULONG count, ULONG first, ULONG end,
                         USHORT runs[16])
{
    ULONG bits[30]={0}, i, y, n=0;
    if (count<2 || count>32 || end>960 || end<=first+32U) return 0;
    for(i=0;i<count;i++){
        const RECT *r=rects+i;
        if(r->right==r->left)continue;
        for(y=(ULONG)r->top;y<(ULONG)r->bottom;y++)bits[y/32U]|=1U<<(y%32U);
    }
    for(y=first;y<end;y++){
        if(!(bits[y/32U]&(1U<<(y%32U))))continue;
        if(!n || y>=runs[n-1]+8U){
            if(n==16)return 0;
            runs[n++]=(USHORT)y;
            n++;
        }
        runs[n-1]=(USHORT)(y+1U);
    }
    return n>2?n:0;
}

NTSTATUS J250PresentDisplayOnly(CONST HANDLE context, CONST DXGKARG_PRESENT_DISPLAYONLY *present)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    DXGKARG_PRESENT_DISPLAYONLY arguments;
    NTSTATUS status = STATUS_SUCCESS;
    LARGE_INTEGER frequency,start;
    ULONG entered=KeQueryPerformanceCounter(NULL).LowPart;
    UCHAR localRects[256];
    ULONG i, width, height, rotation, stagingPitch, firstRow, endRow;
    SIZE_T bytes, moveBytes, dirtyBytes;
    J250_GPU_PRESENT_RESULT gpuResult;
    NTSTATUS gpuFailure;
    UCHAR *rectangles = NULL;
    D3DKMT_MOVE_RECT *moves = NULL;
    RECT *dirty = NULL;
    if (!d || !present) return STATUS_INVALID_PARAMETER;
    /* The DDI argument itself belongs to dxgkrnl. Snapshot its scalars once;
     * only its pointed-to buffers need MmCopyMemory fault handling. */
    arguments = *present;
    present = &arguments;
    if (present->VidPnSourceId != 0 || !present->pSource ||
        present->BytesPerPixel != 4U || present->Pitch <= 0 ||
        present->NumMoves > 65536U || present->NumDirtyRects > 65536U ||
        (present->NumMoves && !present->pMoves) ||
        (present->NumDirtyRects && !present->pDirtyRect)) return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&d->PresentMutex);
    if (!d->Started || !d->Owned || !d->Framebuffer || !d->SourceStaging || d->SystemDisplay) {
        status = STATUS_DEVICE_NOT_READY; goto done;
    }
    if (!d->ModeActive || !d->Visible || d->PathPoweredOff || d->AdapterPower != PowerDeviceD0 ||
        d->MonitorPower != PowerDeviceD0) goto done;
    if (!d->NeedsFullPresent && !present->NumMoves && !present->NumDirtyRects) goto done;
    rotation = present->Flags.Rotate ? J250RotationValue(d->Rotation) : J250_ROTATE_0;
    width = (rotation & 1U) ? J250_HEIGHT : J250_WIDTH;
    height = (rotation & 1U) ? J250_WIDTH : J250_HEIGHT;
    if ((ULONG)present->Pitch > 0x7fffffffU / height ||
        (ULONG)present->Pitch < width * 4U) { status = STATUS_INVALID_PARAMETER; goto done; }
    if ((ULONG_PTR)present->pSource > MAXULONG_PTR - ((SIZE_T)present->Pitch * (height - 1U) + width * 4U - 1U)) {
        status = STATUS_INVALID_PARAMETER; goto done;
    }
    stagingPitch = width * 4U;
    bytes = (SIZE_T)stagingPitch * height;
    moveBytes = (SIZE_T)present->NumMoves * sizeof(*moves);
    dirtyBytes = (SIZE_T)present->NumDirtyRects * sizeof(*dirty);
    if (present->NumMoves || present->NumDirtyRects) {
        rectangles = moveBytes+dirtyBytes<=sizeof(localRects)?localRects:(UCHAR *)ExAllocatePoolWithTag(NonPagedPoolNx, moveBytes + dirtyBytes, J250_POOL_TAG);
        if (!rectangles) { status = STATUS_INSUFFICIENT_RESOURCES; goto done; }
        moves = (D3DKMT_MOVE_RECT *)rectangles;
        dirty = (RECT *)(rectangles + moveBytes);
        status = J250Snapshot(moves, present->pMoves, moveBytes);
        if (!NT_SUCCESS(status)) goto done;
        status = J250Snapshot(dirty, present->pDirtyRect, dirtyBytes);
        if (!NT_SUCCESS(status)) goto done;
    }
    if ((present->NumMoves && !moves) || (present->NumDirtyRects && !dirty)) {
        status = STATUS_INSUFFICIENT_RESOURCES; goto done;
    }
    {
        /* Validate every move and dirty rectangle before the first write. */
        for (i = 0; i < present->NumMoves; ++i) {
            J250_RECT rect = J250Rect(&moves[i].DestRect);
            LONG sx = moves[i].SourcePoint.x;
            LONG sy = moves[i].SourcePoint.y;
            if (!j250_rect_valid(&rect, width, height) || sx < 0 || sy < 0 ||
                (ULONG)sx > width || (ULONG)sy > height ||
                (ULONG)(rect.right - rect.left) > width - (ULONG)sx ||
                (ULONG)(rect.bottom - rect.top) > height - (ULONG)sy) {
                status = STATUS_INVALID_PARAMETER; goto done;
            }
        }
        for (i = 0; i < present->NumDirtyRects; ++i) {
            J250_RECT rect = J250Rect(&dirty[i]);
            if (!j250_rect_valid(&rect, width, height)) { status = STATUS_INVALID_PARAMETER; goto done; }
        }
        /* Caller memory is only needed for dirty pixels. Keep a single
         * fault-checked snapshot for tightly packed rows. Moves read backing. */
        firstRow = d->NeedsFullPresent ? 0 : height;
        endRow = d->NeedsFullPresent ? height : 0;
        for (i = 0; i < present->NumDirtyRects; ++i) {
            if (dirty[i].top == dirty[i].bottom || dirty[i].left == dirty[i].right) continue;
            if ((ULONG)dirty[i].top < firstRow) firstRow = (ULONG)dirty[i].top;
            if ((ULONG)dirty[i].bottom > endRow) endRow = (ULONG)dirty[i].bottom;
        }
        start=KeQueryPerformanceCounter(&frequency);
        d->TimerHz=frequency.LowPart;
        d->CapturePitch=(ULONG)present->Pitch;
        if (firstRow < endRow && (ULONG)present->Pitch == stagingPitch) {
            USHORT runs[16];
            ULONG n=d->NeedsFullPresent?0:J250RowRuns(dirty,present->NumDirtyRects,firstRow,endRow,runs);
            if(!n){runs[0]=(USHORT)firstRow;runs[1]=(USHORT)endRow;n=2;}
            for(i=0;i<n;i+=2){
                SIZE_T offset=(SIZE_T)runs[i]*stagingPitch;
                ++d->CaptureCalls;
                status=J250Snapshot(d->SourceStaging+offset,
                    (const UCHAR *)present->pSource+offset,(SIZE_T)(runs[i+1]-runs[i])*stagingPitch);
                if(!NT_SUCCESS(status))goto done;
            }
        } else {
            /* One guarded read per strip. Do not read padding after the last
             * row, or copy any padding into the canonical image. */
            ULONG stride=(ULONG)present->Pitch;
            ULONG limit=(d->RowBatch&&stride<=stagingPitch+512U)?65536U/stride:1U;
            for (i = firstRow; i < endRow;) {
                ULONG rows=endRow-i, j;
                if(rows>limit)rows=limit;
                ++d->CaptureCalls;
                status=J250Snapshot(rows==1?d->SourceStaging+i*stagingPitch:d->RowBatch,
                    (const UCHAR *)present->pSource+(SIZE_T)i*stride,
                    (rows-1U)*stride+stagingPitch);
                if(!NT_SUCCESS(status))goto done;
                if(rows>1)for(j=0;j<rows;j++)
                    RtlCopyMemory(d->SourceStaging+(i+j)*stagingPitch,d->RowBatch+j*stride,stagingPitch);
                i+=rows;
            }
        }
        d->CaptureTicks+=KeQueryPerformanceCounter(NULL).LowPart-start.LowPart;
        gpuResult = J250GpuPresent(d, width, height, stagingPitch, rotation,
            moves, present->NumMoves, dirty, present->NumDirtyRects, &gpuFailure);
        if (gpuResult == J250_GPU_PRESENT_FAILED_BUSY ||
            gpuResult == J250_GPU_PRESENT_FAILED_QUIESCED) {
            status = gpuFailure; goto done;
        }
        if (gpuResult == J250_GPU_PRESENT_COMPLETE ||
            gpuResult == J250_GPU_PRESENT_SOFTWARE_RECOVERED) goto presented;
        if (!J250GpuCpuAccessSafe(d)) {status = STATUS_DEVICE_HARDWARE_ERROR; goto done;}
        if (d->NeedsFullPresent) {
            J250_RECT rect = {0, 0, (int32_t)width, (int32_t)height};
            if (!j250_blit_rect(d->Framebuffer, d->FramebufferBytes, d->Snapshot.Pitch,
                                J250_WIDTH, J250_HEIGHT, d->BytesPerPixel,
                                d->SourceStaging, bytes, stagingPitch,
                                width, height, &rect, rotation)) {
                status = STATUS_INVALID_PARAMETER; goto done;
            }
        } else {
            for (i = 0; i < present->NumMoves; ++i) {
                J250_RECT rect = J250Rect(&moves[i].DestRect);
                if (!j250_move_rect(d->Framebuffer, d->FramebufferBytes, d->Snapshot.Pitch,
                                    J250_WIDTH, J250_HEIGHT, d->BytesPerPixel, &rect,
                                    moves[i].SourcePoint.x, moves[i].SourcePoint.y, rotation)) {
                    status = STATUS_INVALID_PARAMETER; goto done;
                }
            }
            for (i = 0; i < present->NumDirtyRects; ++i) {
                J250_RECT rect = J250Rect(&dirty[i]);
                if (!j250_blit_rect(d->Framebuffer, d->FramebufferBytes, d->Snapshot.Pitch,
                                    J250_WIDTH, J250_HEIGHT, d->BytesPerPixel,
                                    d->SourceStaging, bytes, stagingPitch,
                                    width, height, &rect, rotation)) {
                    status = STATUS_INVALID_PARAMETER; goto done;
                }
            }
        }
        J250GpuCpuChanged(d);
presented:
        J250MemoryBarrier();
        d->NeedsFullPresent = FALSE;
        ++d->Presents;
        d->PresentStartTicks=entered;
        d->PresentWorkTicks=KeQueryPerformanceCounter(NULL).LowPart-entered;
        J250ReportScan(d);
        J250Report(d, J250_STAGE_PRESENT, STATUS_SUCCESS);
    }
done:
    if (!NT_SUCCESS(status)) {
        d->LastError = (ULONG)status; d->NeedsFullPresent = TRUE;
        J250Report(d, J250_STAGE_FAILED, status);
    }
    if (rectangles && rectangles!=localRects) ExFreePoolWithTag(rectangles, J250_POOL_TAG);
    ExReleaseFastMutex(&d->PresentMutex);
    return status; /* Synchronous completion: never STATUS_PENDING. */
}

NTSTATUS J250SetVidPnSourceVisibility(CONST HANDLE context,
                                    CONST DXGKARG_SETVIDPNSOURCEVISIBILITY *visibility)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    if (!d || !visibility || (visibility->VidPnSourceId != 0 &&
        visibility->VidPnSourceId != D3DDDI_ID_ALL)) return STATUS_INVALID_PARAMETER;
    ExAcquireFastMutex(&d->PresentMutex);
#if J250_ENABLE_RENDER_BACKEND
    if(d->RenderOnline){
        /* Visibility may be the last wake callback, after both endpoints
         * returned to D0. Never display a hidden or disconnected source. */
        d->Visible=visibility->Visible;
        BOOLEAN show=d->Visible&&d->ModeActive&&d->AdapterPower==PowerDeviceD0&&
            d->MonitorPower==PowerDeviceD0;
        if(show){
            d->PathPoweredOff=FALSE;
            d->NeedsFullPresent=TRUE;
        }
        NTSTATUS result=J250WddmRefresh(d,!show);
        J250Report(d,J250_STAGE_POWER,result);
        ExReleaseFastMutex(&d->PresentMutex);
        return result;
    }
#endif
    if (!J250GpuCpuAccessSafe(d)) {
        ExReleaseFastMutex(&d->PresentMutex); return STATUS_DEVICE_HARDWARE_ERROR;
    }
    if (!visibility->Visible) J250Blank(d);
    if (!J250GpuCpuAccessSafe(d)) {
        ExReleaseFastMutex(&d->PresentMutex); return STATUS_DEVICE_HARDWARE_ERROR;
    }
    d->Visible = visibility->Visible;
    d->NeedsFullPresent = TRUE;
    ExReleaseFastMutex(&d->PresentMutex);
    return STATUS_SUCCESS;
}

NTSTATUS J250SystemDisplayEnable(PVOID context, D3DDDI_VIDEO_PRESENT_TARGET_ID target,
                                PDXGKARG_SYSTEM_DISPLAY_ENABLE_FLAGS flags,
                                UINT *width, UINT *height, D3DDDIFORMAT *format)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    UNREFERENCED_PARAMETER(flags);
    if (!d || !width || !height || !format || (target != 0 && target != D3DDDI_ID_UNINITIALIZED))
        return STATUS_INVALID_PARAMETER;
    /* No waiting, allocation, pageable code, new mappings or firmware commands
     * on the bugcheck path. Only an already-owned live framebuffer is usable. */
    if (!d->Owned || !d->Framebuffer || !d->Handoff ||
        d->Handoff->Owner != J250_DISPLAY_OWNER_WINDOWS) return STATUS_DEVICE_NOT_READY;
    InterlockedExchange(&d->SystemDisplay, TRUE);
    if (!J250GpuCpuAccessSafe(d)) return STATUS_DEVICE_NOT_READY;
    *width = J250_WIDTH; *height = J250_HEIGHT;
    *format = D3DDDIFMT_X8R8G8B8;
    J250Blank(d);
    return STATUS_SUCCESS;
}

VOID J250SystemDisplayWrite(PVOID context, PVOID source, UINT width, UINT height,
                           UINT stride, UINT x, UINT y)
{
    J250_DEVICE *d = (J250_DEVICE *)context;
    SIZE_T bytes;
    if (!d || !d->Owned || !d->SystemDisplay || !d->Framebuffer ||
        !J250GpuCpuAccessSafe(d) ||
        !source || !height || stride > 0x7fffffffU / height) return;
    bytes = (SIZE_T)stride * height;
    (void)j250_blit_tile(d->Framebuffer, d->FramebufferBytes, d->Snapshot.Pitch,
                         J250_WIDTH, J250_HEIGHT, d->BytesPerPixel,
                         (const uint8_t *)source, bytes, stride, width, height, x, y);
    J250MemoryBarrier();
}
