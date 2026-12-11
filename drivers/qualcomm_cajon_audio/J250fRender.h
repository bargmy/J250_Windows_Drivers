/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J250F_RENDER_H
#define J250F_RENDER_H

enum { J250F_PERIOD_BYTES = 3840, J250F_QUEUED_PERIODS = 3 };

typedef struct {
    KEVENT Stop;
    volatile LONG Position;
    volatile LONG WritePosition;
    volatile UCHAR *Ring;
    ULONG Size;
    VOID (*PeriodComplete)(PVOID Context, ULONG Position);
    PVOID Context;
} J250F_RENDER;

NTSTATUS J250fRenderPcm(J250F_RENDER *render);
VOID J250fAudioTrace(ULONG slot, ULONG value);

#endif
