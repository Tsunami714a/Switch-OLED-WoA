/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef TG_GPU_DOCK_H
#define TG_GPU_DOCK_H
#include <ntddk.h>
#include <dispmprt.h>
#include "dock_request.h"
#include "pmic.h"
#include "../platform/t210_dock_clock.h"
#include "../platform/t210_dpaux.h"
#include "../platform/t210_sor.h"
#include "../platform/t210_dp_video.h"

struct _TG_GPU_ADAPTER;
#define TG_DOCK_EDID_BYTES 1024u
/* SwitchBattery dock_ioctl.h v1, shared with WinX 11f0045824d0.
 * Configured means BM92 negotiated DP; it does not mean HPD/link/video. */
#define TG_DOCK_STATUS_IOCTL 0x00226064u
typedef struct _TG_DOCK_STATUS {
    ULONG Version,Flags,Board,Epoch,Phase,Lanes,CableSide;
    ULONG DpStatus,SampleAgeMs,LastStatus,ProtocolError,Reserved;
} TG_DOCK_STATUS;
_Static_assert(sizeof(TG_DOCK_STATUS)==48,"SwitchBattery dock ABI");
typedef struct _TG_DOCK_FLIP {
    UINT64 Address,PresentId,Submission;
    ULONG Pitch;
    D3DDDIFORMAT Format;
    BOOLEAN Visible,SharedPrimaryTransition;
} TG_DOCK_FLIP;
typedef struct _TG_GPU_DOCK {
    KMUTEX Gate,LifeGate;
    KSPIN_LOCK CacheLock;
    KSPIN_LOCK DpLock;
    KEVENT Wake;
    HANDLE Thread;
    struct _TG_GPU_ADAPTER *Adapter;
    PFILE_OBJECT Provider,Battery;
    PDEVICE_OBJECT Owner;
    PVOID DpCallback,DpRegistration,CarPage;
    TG_DOCK_REQUEST *Request;
    struct tg_gpu_pmic_request RequestInput,Reply;
    TG_DOCK_STATUS BatteryReply;
    ULONG RequestIoctl,ExpectedToken,Sequence,Token,Epoch,Lanes,BlockedEpoch;
    NTSTATUS LastStatus;
    volatile LONG Stopping,Selected,Published,NotifyReady,PanelHidden;
    volatile LONG ConnectIndicated;
    volatile LONG ActiveSource;
    BOOLEAN VisSource0,VisSource1;
    LONG DockFlipCalls;
    LONG PrimCalls,MpoCalls,FlipEnterCalls,FlipToDockCalls;
    LONG DockFlipReapplyCalls,DockVideoQueueCalls,DockVblankAckCount;
    LONG FlipOrigin,MpoCapsCalls,CheckMpoCalls;
    LONG PresentCalls;
    LONG FlipTrIrql,FlipTrWait,FlipTrPhase,FlipTrSync,FlipTrVisOut,FlipTrLast;
    LONG VideoQueueLast,LastLatchedAddr,LastLatchedVisible;
    LONG PrimResultLast,PrimAddrLast,MpoResultLast,MpoPlaneLast,MpoEnabledLast;
    LONG MpoNativeRejectLast,MpoFallbackLast,MpoAddrLast;
    LONG PresentResultLast,PresentBltLast,PresentWindowLast;
    LONG PresentFlipMode,PresentFlipHandled,PresentFlipAddr,PresentFlipResult;
    LONG PresentFlipAfterCopy,PresentDstAddr,PresentSrcAddr,PresentDstPitch;
    LONG MpoExternalCalls,MpoPlane1Calls,MpoEnabled1Calls;
    LONG PresentDstScanAddr,PresentDstScanPitch,PresentDstResolveFallback;
    LONG PresentDstAllocSeg,PresentDstAllocOff,PresentDstAllocBytes;
    LONG PresentDstAllocWidth,PresentDstAllocHeight,PresentDstAllocPitch,PresentDstAllocFormat;
    LONG PresentDstGetStatus,PresentDstResolveStatus;
    LONG PresentShadowToPrimary,PresentCopySrc,PresentCopyDst,PresentCopyStatus;
    LONG DstFormat,DisplayedFormat,MpoFormatLast,MpoPitchLast;
    LONG PFModeRead,PFAction,PresentCopyPitch,PresentCopyFormat;
    LONG PresentSource,PresentGdi,PresentPid;
    LONG PresentSource0Calls,PresentSource1Calls,PresentExternalCalls;
    LONG DockLinkStage,DockFailDesiredMode,DockFailActiveMode,DockFailPublished;
    LONG DockFailSelected,DockFailTrained,DockFailHpd,DockFailEdid;
    /* 39.30 diagnostics: distinguish "OS never flipped" from "flip rejected",
     * and identify the exact SetTarget bring-up step. */
    LONG DockFailStep,DockFailLinkErr,DockFailAuxErr,DockFailPhase,DockFailCrMask;
    LONG DockFailSinkPower,DockFailRate,DockFailLanes,DockFailHpdReal;
    LONG PreSelected,PrePublished,PreTrained,PreActiveMode;
    LONG PollFailLinkErr,PollFailAuxErr,PollLinkFails;
    LONG DockRetrainCount,DockRetrainFails,DockWarmRetry;
    LONG PubNotifyVBlank,PubNotifyMpo,DockHpdLowMs;
    LONG RetrainKeepValid;
    LONG ExtMpoCalls,ExtMpoStage,ExtMpoStatus,ExtMpoFirstStage,ExtMpoFirstStatus,ExtMpoRejects;
    LONG ExtMpoW,ExtMpoH,ExtMpoPitch,ExtMpoRot;
    LONG ExtPrimCalls,ExtPrimModeChange,ExtPrimHasAlloc,ExtPrimStage,ExtPrimStatus;
    LONG VsyncMpo2Count,VsyncCrtcCount,VsyncPidLast;
    LONG PanelPendingPidAtPark,PanelDisplayedPidAtPark;
    LONG PresentFlipPassExt;
    LONG DockDpcd005,DockSinkCount,DockDfp0;
    LONG DispPix0,DispNz,MpoPix0,MpoNz,PendPix0,PendNz;
    LONG RegFetch,Reg40,Reg41,RegVblank,RegSor16;
    LONG DockEvt[8],DockEvtIdx;
    LONG DockKeepFrame,DockKeepFrameResult,DockLinkPollFailures;
    LONG PresentFlipDeferred,PresentCopyDone,PresentFlipPending,PresentFlipPitch,PresentFlipTries;
    LONG PresentCopyDoneTrace,PresentFlipDeferredTrace;
    LONG VideoReady,VideoModeW,VideoModeH,VideoPitch,VideoAddrLow;
    UINT64 PresentFlipDue;
    LONG ChildIndicatedCount;
    LONG QChildStatusCalls;
    LONG EnumSawTarget1,EnumSawExternal,EnumPathsMax,EnumCount;
    LONG IsSupExtCount,IsSupExtResult1;
    LONG ValidateSeen,CommitSeen,SetTimingsSeen,SetTargetSeen;
    NTSTATUS ValidateResultLast;
    BOOLEAN Initialized,Reported,Connected,Notified,ClaimUncertain,Retiring,ProviderRejected;
    BOOLEAN PanelReported,RailClaimed,PanelRestorePending;
    BOOLEAN FailedEpoch,RecoverQuery,PowerSaved,DisconnectPending;
    BOOLEAN CallbackMode;
    LONG DpUp;
    volatile LONG DockHpd,HpdProbed;
    ULONGLONG HpdProbeTime,HpdReprobeInterval,ReqStartTime,DpCbTime;
    volatile LONG DpCbCount,DpCbLastUp,GateFails;
    ULONG RetireFails,ReqWaitMs;
    ULONG DpStatus,DpEpoch;
    ULONGLONG DpTime,DpRetryTime;
    UCHAR SinkPower;
    ULONG Target,ModeMask,EdidBytes,ActiveMode,DesiredMode,DesiredSource,ProviderQueryFailures;
    ULONG LinkFailures;
    ULONGLONG LinkRetryAfter;
    ULONGLONG RetrainAfter;
    ULONGLONG HpdLowSince;
    LONG TraceCache[64];
    UCHAR Edid[TG_DOCK_EDID_BYTES];
    TG_DOCK_FLIP Pending,Displayed;
    TG_DOCK_FLIP RetrainKeep;
    struct tg_dock_clock Clock;
    struct tg_dpaux Aux;
    struct tg_sor Sor;
    struct tg_dp_link Link;
    struct tg_dp_video Video;
} TG_GPU_DOCK;

VOID TgGpuDockInitialize(struct _TG_GPU_ADAPTER *);
void TgGpuDockTraceReset(struct _TG_GPU_ADAPTER *);
NTSTATUS TgGpuDockStart(struct _TG_GPU_ADAPTER *);
NTSTATUS TgGpuDockStop(struct _TG_GPU_ADAPTER *);
BOOLEAN TgGpuDockTarget(const struct _TG_GPU_ADAPTER *,ULONG);
ULONG TgGpuDockModes(struct _TG_GPU_ADAPTER *);
BOOLEAN TgGpuDockConnected(struct _TG_GPU_ADAPTER *);
BOOLEAN TgGpuDockOnline(struct _TG_GPU_ADAPTER *);
ULONG TgGpuDockWaitReady(struct _TG_GPU_ADAPTER *, ULONG timeout_ms);
ULONG TgGpuDockWaitOnline(struct _TG_GPU_ADAPTER *, ULONG timeout_ms);
NTSTATUS TgGpuDockDescriptor(struct _TG_GPU_ADAPTER *,PDXGK_DEVICE_DESCRIPTOR);
BOOLEAN TgGpuDockSignal(ULONG,D3DKMDT_VIDEO_SIGNAL_INFO *);
ULONG TgGpuDockSignalMode(const D3DKMDT_VIDEO_SIGNAL_INFO *);
NTSTATUS TgGpuDockSetTarget(struct _TG_GPU_ADAPTER *,ULONG Target,ULONG Mode,BOOLEAN Active,ULONG Source);
NTSTATUS TgGpuDockSetVisibility(struct _TG_GPU_ADAPTER *,ULONG Source,BOOLEAN);
NTSTATUS TgGpuDockFlip(struct _TG_GPU_ADAPTER *,const TG_DOCK_FLIP *,BOOLEAN Wait);
/* These two run in the existing display interrupt synchronization class. */
NTSTATUS TgGpuDockControlVblank(struct _TG_GPU_ADAPTER *);
BOOLEAN TgGpuDockInterrupt(struct _TG_GPU_ADAPTER *);
#endif
