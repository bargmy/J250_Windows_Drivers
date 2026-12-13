/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J250_GPU_DIAGNOSTICS_H
#define J250_GPU_DIAGNOSTICS_H
#define J250_GPU_DIAG_OFFSET 0x400U
#define J250_GPU_DIAG_SIGNATURE 0x3144474AU /* JGD1 */
#define J250_GPU_DIAG_VERSION 1U
enum J250_GPU_STAGE {
    J250_GPU_STAGE_PROBE=1, J250_GPU_STAGE_DESCRIPTOR=2,
    J250_GPU_STAGE_MAPPED=3, J250_GPU_STAGE_FIRMWARE=4,
    J250_GPU_STAGE_HALTED=5, J250_GPU_STAGE_SMMU=6,
    J250_GPU_STAGE_STARTED=7, J250_GPU_STAGE_UPLOAD=8,
    J250_GPU_STAGE_SUBMIT=9, J250_GPU_STAGE_COMPLETE=10,
    J250_GPU_STAGE_FALLBACK=11, J250_GPU_STAGE_QUIESCED=12,
    J250_GPU_STAGE_FAILED=13, J250_GPU_STAGE_STOPPED=14,
    J250_GPU_STAGE_SELFTEST=15
};
/* Separate from the immutable firmware descriptor at page+0x200. Windows is
 * the sole writer; matching even sequence snapshots identify stable reads. */
typedef struct J250_GPU_DIAGNOSTICS {
    unsigned int Signature, Version, Size, Build;
    volatile unsigned int Sequence;
    unsigned int Stage, LastStatus, CoreResult;
    unsigned int Enabled, CpuAccessSafe, BackingValid, GpuPresents;
    unsigned int CpuFallbacks, CopyFailures, InitializeStatus, FirmwareStatus;
    unsigned int PlatformFlags, ChipProfile, CsrAddress, SmmuAddress;
    unsigned int ArenaAddress, SourceGpuAddress, FramebufferAddress, FramebufferPitch;
    unsigned int DestinationBpp, CoreState, Submitted, DmaQuiesced;
    unsigned int WritePointer, NextFence, CompletedFence, IrqStatus;
    unsigned int PlatformFault, RbbmStatus, SoftwareFault, SmmuResult;
    unsigned int SelfTestMask; /* bit0copy32,bit1copy24,bit2fill32,bit3fill24 */
    unsigned int GpuFills, FillFailures;
    unsigned int Reserved[25];
} J250_GPU_DIAGNOSTICS;
typedef char J250_GPU_DIAG_SIZE_CHECK[sizeof(J250_GPU_DIAGNOSTICS)==256?1:-1];
#endif
