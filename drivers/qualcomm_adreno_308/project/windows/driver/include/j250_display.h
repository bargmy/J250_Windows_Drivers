/* SPDX-License-Identifier: MS-PL */
#ifndef J250_DISPLAY_H
#define J250_DISPLAY_H
#include <ntddk.h>
#include <dispmprt.h>
#include "j250_display_handoff.h"
#include "j250_display_diagnostics.h"
#include "j250_blit.h"
#include "j250_gpu_windows.h"

#define J250_POOL_TAG 'dF2J'
DXGKDDI_GETSCANLINE J250GetScanLine;
#define J250_WIDTH 540U
#define J250_HEIGHT 960U

/* Complete and order all pixel/mailbox stores before publishing ownership.
 * Clang does not implement WDK8.1's out-of-line _ReadWriteBarrier spelling. */
static __forceinline VOID J250MemoryBarrier(VOID)
{
#if defined(__clang__)
    __asm__ __volatile__("dsb sy" ::: "memory");
#else
    KeMemoryBarrier();
    __dsb(0xFU);
#endif
}

typedef struct J250_DEVICE {
    PDEVICE_OBJECT Pdo;
    volatile LONG Brightness;
    volatile ULONG *PanelDsi;
    BOOLEAN PanelFault,PanelPending;
    const volatile ULONG *Timing;
    ULONG ScanQueries;
    volatile ULONG *PanelIrq;
    volatile ULONG VsyncCount,VsyncDpcs;
#ifdef J250_WP81_RENDER
    volatile ULONG VsyncPrimaryAddress;
#endif
    volatile BOOLEAN VsyncOn;
    BOOLEAN VsyncRequested;
    ULONG SyncChanges,SyncResult;
#if J250_ENABLE_RENDER_BACKEND
    struct J250_WDDM_BACKEND *RenderBackend;
    BOOLEAN RenderOnline,RenderSuspended;
#endif
    DXGKRNL_INTERFACE Dxgk;
    DXGK_DISPLAY_INFORMATION Post;
    J250_DISPLAY_HANDOFF Snapshot;
    volatile J250_DISPLAY_HANDOFF *Handoff;
    ULONG NativeDrawAttempts, NativeDrawSuccess, NativeDrawStatus;
    volatile UCHAR *Framebuffer;
    volatile UCHAR *GopFramebuffer;
    UCHAR *SourceStaging;
    ULONG CapturePitch,CaptureCalls,CaptureTicks,UploadTicks,EngineTicks,TimerHz;
    UCHAR *RowBatch;
    BOOLEAN DirectWrites;
    ULONG DirectFrames;
    ULONG PresentStartTicks, PresentWorkTicks;
    ULONG MoveFrames,MoveRects,DirtyRects,FullFrames;
    SIZE_T FramebufferBytes;
    SIZE_T GopBytes;
    ULONG BytesPerPixel;
    FAST_MUTEX PresentMutex;
    volatile LONG Started;
    volatile LONG Owned;
    volatile LONG SystemDisplay;
    BOOLEAN Visible;
    BOOLEAN ModeActive;
    BOOLEAN PathPoweredOff;
    BOOLEAN NeedsFullPresent;
    BOOLEAN GopSeparateMapping;
    DEVICE_POWER_STATE AdapterPower;
    DEVICE_POWER_STATE MonitorPower;
    D3DKMDT_VIDPN_PRESENT_PATH_ROTATION Rotation;
    ULONG SourceWidth;
    ULONG SourceHeight;
    ULONG Presents;
    ULONG LastError;
    ULONG ReportSequence;
    struct J250_GPU_WINDOWS *Gpu;
} J250_DEVICE;

DRIVER_INITIALIZE DriverEntry;
DXGKDDI_ADD_DEVICE J250AddDevice;
DXGKDDI_START_DEVICE J250StartDevice;
DXGKDDI_STOP_DEVICE J250StopDevice;
DXGKDDI_REMOVE_DEVICE J250RemoveDevice;
DXGKDDI_DISPATCH_IO_REQUEST J250DispatchIoRequest;
DXGKDDI_INTERRUPT_ROUTINE J250InterruptRoutine;
DXGKDDI_DPC_ROUTINE J250DpcRoutine;
DXGKDDI_QUERY_CHILD_RELATIONS J250QueryChildRelations;
DXGKDDI_QUERY_CHILD_STATUS J250QueryChildStatus;
DXGKDDI_QUERY_DEVICE_DESCRIPTOR J250QueryDeviceDescriptor;
DXGKDDI_SET_POWER_STATE J250SetPowerState;
DXGKDDI_RESET_DEVICE J250ResetDevice;
DXGKDDI_UNLOAD J250Unload;
DXGKDDI_QUERYADAPTERINFO J250QueryAdapterInfo;
DXGKDDI_SETPOINTERPOSITION J250SetPointerPosition;
DXGKDDI_SETPOINTERSHAPE J250SetPointerShape;
DXGKDDI_ISSUPPORTEDVIDPN J250IsSupportedVidPn;
DXGKDDI_RECOMMENDFUNCTIONALVIDPN J250RecommendFunctionalVidPn;
DXGKDDI_ENUMVIDPNCOFUNCMODALITY J250EnumVidPnCofuncModality;
DXGKDDI_SETVIDPNSOURCEVISIBILITY J250SetVidPnSourceVisibility;
DXGKDDI_COMMITVIDPN J250CommitVidPn;
DXGKDDI_UPDATEACTIVEVIDPNPRESENTPATH J250UpdateActiveVidPnPresentPath;
DXGKDDI_RECOMMENDMONITORMODES J250RecommendMonitorModes;
DXGKDDI_QUERYVIDPNHWCAPABILITY J250QueryVidPnHWCapability;
DXGKDDI_PRESENTDISPLAYONLY J250PresentDisplayOnly;
DXGKDDI_STOP_DEVICE_AND_RELEASE_POST_DISPLAY_OWNERSHIP J250StopAndRelease;
DXGKDDI_SYSTEM_DISPLAY_ENABLE J250SystemDisplayEnable;
DXGKDDI_SYSTEM_DISPLAY_WRITE J250SystemDisplayWrite;

NTSTATUS J250OwnershipCommand(J250_DEVICE *d, ULONG command);
VOID J250Blank(J250_DEVICE *d);
#if J250_ENABLE_RENDER_BACKEND
NTSTATUS J250WddmRefresh(J250_DEVICE *,BOOLEAN);
#endif
VOID J250Unmap(J250_DEVICE *d);
DXGKDDI_CONTROLINTERRUPT J250ControlInterrupt;
NTSTATUS J250SwitchVsync(J250_DEVICE *,BOOLEAN,BOOLEAN);
VOID J250ReportScan(J250_DEVICE *d);
VOID J250Report(J250_DEVICE *d, ULONG stage, NTSTATUS status);
BOOLEAN J250PathValid(const D3DKMDT_VIDPN_PRESENT_PATH *p, BOOLEAN allowUnpinned);
BOOLEAN J250SourceModeValid(const D3DKMDT_VIDPN_SOURCE_MODE *m);
BOOLEAN J250TargetModeValid(const D3DKMDT_VIDPN_TARGET_MODE *m);
VOID J250FillSignal(D3DKMDT_VIDEO_SIGNAL_INFO *s);
#endif
