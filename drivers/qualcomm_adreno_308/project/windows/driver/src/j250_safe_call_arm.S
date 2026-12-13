/* SPDX-License-Identifier: MIT
 * ARMNT / Thumb-2 only. A single protected call with no local allocations.
 * Standard Microsoft ARM .pdata/.xdata and SCOPE_TABLE_ARM. The language
 * handler's unwind return value is ExceptionRecord->ExceptionCode in r0.
 * r11 and lr are restored by the shared epilogue on normal and exception paths.
 * Compile with Clang's integrated COFF assembler, not an ELF assembler.
 */
    .text
    .syntax unified
    .def J250GuardedCall3; .scl 2; .type 32; .endef
    .globl J250GuardedCall3
    .p2align 1
    .thumb
    .thumb_func
J250GuardedCall3:
    .seh_proc J250GuardedCall3
    push.w {r11, lr}
    .seh_save_regs_w {r11, lr}
    mov r11, sp
    .seh_save_sp r11
    .seh_endprologue
    mov r12, r0
    mov r0, r1
    mov r1, r2
    mov r2, r3
.Lprotected_call:
    blx r12
.Lprotected_end:
    b .Lreturn
.Lexception:
    /* RtlUnwindEx returns the caught NTSTATUS in r0. */
    b .Lreturn
.Lreturn:
    .seh_startepilogue
    pop.w {r11, pc}
    .seh_save_regs_w {r11, lr}
    .seh_endepilogue
    .seh_handler __C_specific_handler, %except
    .seh_handlerdata
    .long 1
    .rva .Lprotected_call
    .rva .Lprotected_end
    .long 1
    .rva .Lexception
    .text
    .seh_endproc
