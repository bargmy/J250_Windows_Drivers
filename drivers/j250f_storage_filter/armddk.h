/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _ARMDDK_H_
#define _ARMDDK_H_

/* Declarations used by the ARM32 inline routines in MinGW's wdm.h. */
NTKERNELAPI PKTHREAD NTAPI KeGetCurrentThread(VOID);
NTKERNELAPI VOID NTAPI KeStallExecutionProcessor(ULONG Microseconds);
NTKERNELAPI KIRQL NTAPI KeAcquireSpinLockRaiseToDpc(PKSPIN_LOCK SpinLock);
NTKERNELAPI VOID NTAPI KeReleaseSpinLock(PKSPIN_LOCK SpinLock, KIRQL NewIrql);
#define KeAcquireSpinLock(SpinLock, OldIrql) (*(OldIrql) = KeAcquireSpinLockRaiseToDpc(SpinLock))

#endif
