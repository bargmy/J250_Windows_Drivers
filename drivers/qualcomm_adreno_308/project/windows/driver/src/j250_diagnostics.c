/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "j250_display.h"

VOID J250Report(J250_DEVICE *d, ULONG stage, NTSTATUS status)
{
    volatile J250_DISPLAY_DIAGNOSTICS *r;
    ULONG seq;
    if (!d || !d->Handoff) return;
    r = (volatile J250_DISPLAY_DIAGNOSTICS *)((volatile UCHAR *)d->Handoff + J250_DIAGNOSTICS_OFFSET);
    seq = (d->ReportSequence + 2U) & ~1U;
    d->ReportSequence = seq;
    r->Sequence = seq | 1U;
    J250MemoryBarrier();
    r->Signature = J250_DIAGNOSTICS_SIGNATURE;
    r->Version = J250_DIAGNOSTICS_VERSION;
    r->Size = sizeof(*r);
    r->Build = J250_DIAGNOSTICS_BUILD;
    r->Stage = stage;
    r->LastStatus = (ULONG)status;
    r->Presents = d->Presents;
    r->SourceWidth = d->SourceWidth;
    r->SourceHeight = d->SourceHeight;
    r->Rotation = d->Rotation;
    r->BytesPerPixel = d->BytesPerPixel;
    r->HandoffFlags = d->Handoff->Flags;
    r->Owner = d->Handoff->Owner;
    r->RequestSequence = d->Handoff->RequestSequence;
    r->AckSequence = d->Handoff->AckSequence;
    r->ProtocolStatus = d->Handoff->Status;
    r->FramebufferAddress = d->Snapshot.FramebufferAddress;
    r->FramebufferPitch = d->Snapshot.Pitch;
    r->GopAddress = d->Snapshot.GopAddress;
    r->AdapterPower = d->AdapterPower;
    r->MonitorPower = d->MonitorPower;
    r->Visible = d->Visible;
    r->ModeActive = d->ModeActive;
    r->LastCommand = d->Handoff->Command;
    r->PathPoweredOff = d->PathPoweredOff;
    r->Reserved[0]=d->MoveFrames;
    r->Reserved[1]=d->MoveRects;
    r->Reserved[2]=d->DirtyRects;
    r->Reserved[3]=d->FullFrames;
    r->Reserved[4]=d->PresentStartTicks;
    r->Reserved[5]=d->PresentWorkTicks;
    J250MemoryBarrier();
    r->Sequence = seq;
    J250MemoryBarrier();
}
