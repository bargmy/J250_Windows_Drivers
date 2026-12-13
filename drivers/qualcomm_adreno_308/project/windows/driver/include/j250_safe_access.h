/* SPDX-License-Identifier: MIT */
#ifndef J250_SAFE_ACCESS_H
#define J250_SAFE_ACCESS_H
#include <ntddk.h>

/* PASSIVE_LEVEL only. Both entry points contain a Windows exception scope;
 * callers must treat any failing result as no usable command/page capture.
 * A destination buffer is private, nonpaged kernel storage. Never supplied by
 * the application. A successful probe is not a substitute for this capture. */
NTSTATUS J250SafeCopyCommand(PVOID destination, const VOID *source, SIZE_T bytes);
NTSTATUS J250SafeProbeAndLockPages(PMDL mdl);

#endif
