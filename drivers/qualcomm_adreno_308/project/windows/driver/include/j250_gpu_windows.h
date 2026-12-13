/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026 J250F graphics port contributors. */
#ifndef J250_GPU_WINDOWS_H
#define J250_GPU_WINDOWS_H

/* Kept independent of private GPU state so the display component can retain
 * its proven CPU implementation and genuine WDK layout. */
struct J250_DEVICE;
struct J250_GPU_WINDOWS;

typedef enum J250_GPU_PRESENT_RESULT {
    J250_GPU_PRESENT_UNUSED = 0,
    J250_GPU_PRESENT_COMPLETE = 1,
    J250_GPU_PRESENT_FAILED_QUIESCED = 2,
    J250_GPU_PRESENT_FAILED_BUSY = 3,
    J250_GPU_PRESENT_SOFTWARE_RECOVERED = 4
} J250_GPU_PRESENT_RESULT;

NTSTATUS J250GpuInitialize(struct J250_DEVICE *d, const CM_RESOURCE_LIST *resources);
J250_GPU_PRESENT_RESULT J250GpuPresent(struct J250_DEVICE *d, ULONG sourceWidth,
    ULONG sourceHeight, ULONG sourcePitch, ULONG rotation,
    const D3DKMT_MOVE_RECT *moves, ULONG moveCount, const RECT *dirty,
    ULONG dirtyCount, NTSTATUS *failure);
BOOLEAN J250GpuCpuAccessSafe(const struct J250_DEVICE *d);
NTSTATUS J250GpuStop(struct J250_DEVICE *d);
VOID J250GpuUnmap(struct J250_DEVICE *d);
VOID J250GpuReport(struct J250_DEVICE *d, ULONG stage, NTSTATUS status);
VOID J250GpuCpuChanged(struct J250_DEVICE *d);
J250_GPU_PRESENT_RESULT J250GpuBlank(struct J250_DEVICE *d, NTSTATUS *failure);

#endif
