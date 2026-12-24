#ifndef _ARMDDK_H_
#define _ARMDDK_H_

NTKERNELAPI
PKTHREAD
NTAPI
KeGetCurrentThread(VOID);

NTKERNELAPI
VOID
NTAPI
KeStallExecutionProcessor(IN ULONG MicroSeconds);

NTKERNELAPI
KIRQL
NTAPI
KeAcquireSpinLockRaiseToDpc(IN OUT PKSPIN_LOCK SpinLock);

NTKERNELAPI
VOID
NTAPI
KeReleaseSpinLock(IN OUT PKSPIN_LOCK SpinLock, IN KIRQL NewIrql);

#ifndef KeAcquireSpinLock
#define KeAcquireSpinLock(SpinLock, OldIrql) (*(OldIrql) = KeAcquireSpinLockRaiseToDpc(SpinLock))
#endif

NTSYSAPI NTSTATUS NTAPI ZwWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable,
                                            PLARGE_INTEGER Timeout);

#endif
