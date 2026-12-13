/* SPDX-License-Identifier: MIT
 * ARM32 exception protection. Clang 19 cannot lower ARM Windows __try, so the
 * Clang build links the narrow native SEH thunk in j250_safe_call_arm.S. That
 * thunk uses the OS's actual __C_specific_handler and standard unwind tables;
 * no exception is replaced by unchecked pointer access.
 */
#include "j250_safe_access.h"

typedef NTSTATUS (*J250_PROTECTED_ROUTINE)(ULONG_PTR, ULONG_PTR, ULONG_PTR);

static __declspec(noinline) NTSTATUS Capture(ULONG_PTR dst, ULONG_PTR src, ULONG_PTR bytes)
{
    ProbeForRead((volatile VOID *)src, (SIZE_T)bytes, 1U);
    RtlCopyMemory((VOID *)dst, (const VOID *)src, (SIZE_T)bytes);
    return STATUS_SUCCESS;
}

static __declspec(noinline) NTSTATUS Pin(ULONG_PTR mdl, ULONG_PTR unused1, ULONG_PTR unused2)
{
    UNREFERENCED_PARAMETER(unused1);
    UNREFERENCED_PARAMETER(unused2);
    MmProbeAndLockPages((PMDL)mdl, KernelMode, IoModifyAccess);
    return STATUS_SUCCESS;
}

#if defined(__clang__) && defined(_ARM_)
/* Not a public IOCTL interface: fn is selected by the two wrappers below. */
NTSTATUS J250GuardedCall3(J250_PROTECTED_ROUTINE fn, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c);
#else
static NTSTATUS J250GuardedCall3(J250_PROTECTED_ROUTINE fn, ULONG_PTR a, ULONG_PTR b, ULONG_PTR c)
{
    __try {
        return fn(a, b, c);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return GetExceptionCode();
    }
}
#endif

NTSTATUS J250SafeCopyCommand(PVOID destination, const VOID *source, SIZE_T bytes)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !destination || !source || !bytes)
        return STATUS_INVALID_PARAMETER;
    return J250GuardedCall3(Capture, (ULONG_PTR)destination, (ULONG_PTR)source, bytes);
}

NTSTATUS J250SafeProbeAndLockPages(PMDL mdl)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL || !mdl ||
        (mdl->MdlFlags & (MDL_PAGES_LOCKED | MDL_SOURCE_IS_NONPAGED_POOL | MDL_PARTIAL)))
        return STATUS_INVALID_PARAMETER;
    return J250GuardedCall3(Pin, (ULONG_PTR)mdl, 0U, 0U);
}
