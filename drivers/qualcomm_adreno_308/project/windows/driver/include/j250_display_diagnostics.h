/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef J250_DISPLAY_DIAGNOSTICS_H
#define J250_DISPLAY_DIAGNOSTICS_H
#define J250_DIAGNOSTICS_OFFSET 0x100U
#define J250_DIAGNOSTICS_SIGNATURE 0x3144444AU /* "JDD1" */
#define J250_DIAGNOSTICS_VERSION 1U
#define J250_DIAGNOSTICS_BUILD 235U

enum {
    J250_STAGE_MAPPED = 1,
    J250_STAGE_DESCRIPTOR = 2,
    J250_STAGE_FRAMEBUFFERS = 3,
    J250_STAGE_POST_ACQUIRED = 4,
    J250_STAGE_ACQUIRE_REQUEST = 5,
    J250_STAGE_ACQUIRED = 6,
    J250_STAGE_STARTED = 7,
    J250_STAGE_COMMITTED = 8,
    J250_STAGE_PRESENT = 9,
    J250_STAGE_POWER = 10,
    J250_STAGE_RELEASE_REQUEST = 11,
    J250_STAGE_RELEASED = 12,
    J250_STAGE_STOPPED = 13,
    J250_STAGE_FAILED = 14
};

/* Windows is the sole writer. Reader must copy this record twice and accept
 * only matching even Sequence values. The physical address is handoff+0x100;
 * the firmware-owned first128bytes are never modified by this report. */
typedef struct J250_DISPLAY_DIAGNOSTICS {
    unsigned int Signature, Version, Size, Build;
    unsigned int Stage, LastStatus, Presents, SourceWidth;
    unsigned int SourceHeight, Rotation, BytesPerPixel, HandoffFlags;
    unsigned int Owner, RequestSequence, AckSequence, ProtocolStatus;
    unsigned int FramebufferAddress, FramebufferPitch, GopAddress, AdapterPower;
    unsigned int MonitorPower, Visible, ModeActive, LastCommand;
    volatile unsigned int Sequence;
    unsigned int PathPoweredOff;
    unsigned int Reserved[6];
} J250_DISPLAY_DIAGNOSTICS;
typedef char J250_DIAGNOSTICS_SIZE_CHECK[sizeof(J250_DISPLAY_DIAGNOSTICS) == 128 ? 1 : -1];
#endif
