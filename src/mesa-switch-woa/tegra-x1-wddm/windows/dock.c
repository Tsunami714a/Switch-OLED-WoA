/* SPDX-License-Identifier: GPL-2.0-only
 * Passive coordinator for the source-backed DCB/SOR1/AUX1 cores. One source
 * chooses either the inherited panel or this SST target. No clone/extended
 * desktop, borrowed I2C controller, guessed EDID, or synthetic flip receipt.
 */
#include <ntifs.h>
#include "adapter.h"
#include "dispatch_wait.h"

extern void TgGpuRecordValue(const char *,long);
extern void TgGpuRecordValueForce(const char *,long);

static NTSTATUS lock(KMUTEX *gate){return TgGpuWaitForGate(gate,NULL);}
static VOID unlock(KMUTEX *gate){KeReleaseMutex(gate,FALSE);}
static uint64_t now_us(void *p){UNREFERENCED_PARAMETER(p);return KeQueryInterruptTime()/10;}
static void delay_us(void *p,uint32_t us)
{
    UNREFERENCED_PARAMETER(p);
    if(us<=50)KeStallExecutionProcessor(us);
    else {LARGE_INTEGER t={.QuadPart=-(LONGLONG)us*10};KeDelayExecutionThread(KernelMode,FALSE,&t);}
}
static bool cancelled(void *p)
{TG_GPU_DOCK *d=p;return !d->Retiring&&InterlockedCompareExchange(&d->Stopping,0,0)!=0;}
static BOOLEAN owned(const TG_GPU_DOCK *d)
{return d->Request||d->ClaimUncertain||d->Token||d->Clock.owned||d->Aux.owned||d->Sor.owned||d->Link.owned||d->Video.owned;}

/* AUDIT2 build39.4: poll_port runs every ~250 ms; write a trace value only
 * when it changes. A sentinel cache is cleared on boot/reset so the first
 * observation always reaches the registry (canaries/tripwires stay visible). */
enum {
    TR_DockFiles, TR_DockBatteryStatus, TR_DockDpUp, TR_DockDpFlags, TR_DockDpEpoch,
    TR_DockHpd, TR_DockAuxReady, TR_DockConnected, TR_DockModes, TR_DockLinkTrained,
    TR_DockSelected, TR_DockNotified, TR_DockLinkStep, TR_DockLastStatus,
    TR_DockHpdGate, TR_DockHpdProbed, TR_DockFlagsGate, TR_DockNotifyAttempt,
    TR_DockNotifyReady, TR_DockKmdEpoch, TR_DockBatteryValid, TR_DockBatteryLanes,
    TR_DockProvider, TR_DockCallbackMode, TR_DockInvalidHpdPoll,
    TR_CanaryPoll, TR_CanaryNotify, TR_CanaryReqCb, TR_CanaryReqIoctl, TR_CanarySetTarget,
    TR_DockPollCount, TR_DockGateFails, TR_DockPollStage, TR_DockReqPendingOp,
    TR_DockReqPendingAddr, TR_DockReqPendingMs, TR_DockRetireStatus, TR_DockRetireFails,
    TR_DockDpCbCount, TR_DockDpCbLastUp, TR_DockDpCbAgeMs, TR_DockGate, TR_DockHpdLatched,
    TR_Count
};
static VOID trace_change(TG_GPU_DOCK *d, ULONG slot, const char *name, LONG value)
{
    if (!d || slot >= TR_Count || slot >= RTL_NUMBER_OF(d->TraceCache))
        return;
    if (InterlockedCompareExchange(&d->TraceCache[slot], value, value) == value)
        return;
    InterlockedExchange(&d->TraceCache[slot], value);
    TgGpuRecordValue(name, value);
}
/* 39.30: event ring value = (code<<24)|(milliseconds&0xFFFFFF). Codes:
 * 1=SetTarget begin, 2=SetTarget success, 3=SetTarget fail, 4=B15,
 * 5=deactivate, 6=poll link fail, 7=retire, 8=cache_disconnected,
 * 9=report connected, 10=report disconnected, 11=publish, 12=first flip,
 * 13=retrain success, 14=retrain fail. */
static VOID dock_event(TG_GPU_DOCK *d, ULONG code)
{
    const ULONG ms=(ULONG)(KeQueryInterruptTime()/10000ULL);
    const LONG i=InterlockedIncrement(&d->DockEvtIdx)-1;
    d->DockEvt[i&7]=(LONG)((code<<24)|(ms&0xFFFFFF));
}
static VOID reset_3930_stats(TG_GPU_DOCK *d)
{
    d->DockFailStep=d->DockFailLinkErr=d->DockFailAuxErr=d->DockFailPhase=0;
    d->DockFailCrMask=d->DockFailSinkPower=d->DockFailRate=d->DockFailLanes=0;
    d->DockFailHpdReal=0;
    d->PreSelected=d->PrePublished=d->PreTrained=d->PreActiveMode=0;
    d->PollFailLinkErr=d->PollFailAuxErr=d->PollLinkFails=0;
    d->DockRetrainCount=d->DockRetrainFails=d->DockWarmRetry=0;
    d->PubNotifyVBlank=d->PubNotifyMpo=d->DockHpdLowMs=0;
    d->RetrainKeepValid=0;d->RetrainKeep=(TG_DOCK_FLIP){0};
    d->ExtMpoCalls=d->ExtMpoStage=d->ExtMpoStatus=0;
    d->ExtMpoFirstStage=d->ExtMpoFirstStatus=d->ExtMpoRejects=0;
    d->ExtMpoW=d->ExtMpoH=d->ExtMpoPitch=d->ExtMpoRot=0;
    d->ExtPrimCalls=d->ExtPrimModeChange=d->ExtPrimHasAlloc=0;
    d->ExtPrimStage=d->ExtPrimStatus=0;
    d->VsyncMpo2Count=d->VsyncCrtcCount=d->VsyncPidLast=0;
    d->PanelPendingPidAtPark=d->PanelDisplayedPidAtPark=0;
    d->PresentFlipPassExt=0;
    d->DockDpcd005=d->DockSinkCount=d->DockDfp0=0;
    d->DispPix0=d->DispNz=d->MpoPix0=d->MpoNz=d->PendPix0=d->PendNz=0;
    d->RegFetch=d->Reg40=d->Reg41=d->RegVblank=d->RegSor16=0;
    for(ULONG i=0;i<RTL_NUMBER_OF(d->DockEvt);++i)d->DockEvt[i]=0;
    d->DockEvtIdx=0;
    d->RetrainAfter=0;
    d->HpdLowSince=0;
    d->DesiredSource=0;
}
/* 39.30 diagnostic: sample 64 rows x 4 columns of a physical scanout buffer
 * through the KMD's existing CPU-visible scanout mapping. Returns nonzero
 * sample count, or -1 when the address is outside the scanout segment. */
static LONG sample_scan_pixels(TG_GPU_ADAPTER *a, LONG addr, LONG *first)
{
    const UINT64 base=(UINT64)a->Tables.Scanout.SystemPhysicalAddress.QuadPart;
    const UINT64 bytes=a->Tables.Scanout.Bytes;
    const UINT64 pa=(UINT64)(ULONG)addr;
    if(!addr||!a->Tables.Scanout.CpuAddress||pa<base||pa>=base+bytes)return -1;
    const SIZE_T off=(SIZE_T)(pa-base);
    const UINT rows=(UINT)((bytes-off)/5120u);
    const UINT nrows=rows<64?rows:64;
    if(!nrows)return -1;
    const UCHAR *p=(const UCHAR *)a->Tables.Scanout.CpuAddress+off;
    LONG nz=0;
    *first=(LONG)*(const UINT32 *)p;
    for(UINT row=0;row<nrows;row++) {
        const UINT32 *r=(const UINT32 *)(p+(SIZE_T)row*5120);
        for(UINT x=0;x<4;x++)if(r[x*320])nz++;
    }
    return nz;
}
void TgGpuDockTraceReset(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d = &a->Dock;
    for (ULONG i = 0; i < RTL_NUMBER_OF(d->TraceCache); ++i)
        d->TraceCache[i] = 0x7fffffff;
}

VOID TgGpuDockInitialize(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    TgGpuRecordValue("KmdCanaryDockInit",3930);
    KeInitializeMutex(&d->Gate,0);KeInitializeMutex(&d->LifeGate,0);
    KeInitializeSpinLock(&d->CacheLock);KeInitializeSpinLock(&d->DpLock);
    KeInitializeEvent(&d->Wake,SynchronizationEvent,FALSE);
    d->Adapter=a;d->Stopping=TRUE;d->Initialized=TRUE;d->PanelReported=TRUE;
    d->RailClaimed=FALSE;d->PanelRestorePending=FALSE;
    d->DockHpd=0;d->HpdProbed=0;
    d->ConnectIndicated=FALSE;d->ChildIndicatedCount=0;d->QChildStatusCalls=0;d->ActiveSource=0;d->VisSource0=TRUE;d->VisSource1=TRUE;d->DockFlipCalls=0;d->PrimCalls=d->MpoCalls=d->FlipEnterCalls=d->FlipToDockCalls=0;d->DockFlipReapplyCalls=d->DockVideoQueueCalls=d->DockVblankAckCount=0;d->FlipOrigin=0;d->MpoCapsCalls=0;d->CheckMpoCalls=0;d->PresentCalls=0;d->FlipTrIrql=d->FlipTrWait=d->FlipTrPhase=d->FlipTrSync=d->FlipTrVisOut=d->FlipTrLast=0;d->VideoQueueLast=0;d->LastLatchedAddr=0;d->LastLatchedVisible=0;d->PrimResultLast=0;d->PrimAddrLast=0;d->MpoResultLast=0;d->MpoPlaneLast=0;d->MpoEnabledLast=0;d->MpoNativeRejectLast=0;d->MpoFallbackLast=0;d->MpoAddrLast=0;d->PresentResultLast=0;d->PresentBltLast=0;d->PresentWindowLast=0;d->PresentFlipMode=0;d->PresentFlipHandled=0;d->PresentFlipAddr=0;d->PresentFlipResult=0;d->PresentFlipAfterCopy=0;d->PresentDstAddr=0;d->PresentSrcAddr=0;d->PresentDstPitch=0;d->MpoExternalCalls=0;d->MpoPlane1Calls=0;d->MpoEnabled1Calls=0;d->PresentDstScanAddr=0;d->PresentDstScanPitch=0;d->PresentDstResolveFallback=0;d->PresentDstAllocSeg=0;d->PresentDstAllocOff=0;d->PresentDstAllocBytes=0;d->PresentDstAllocWidth=0;d->PresentDstAllocHeight=0;d->PresentDstAllocPitch=0;d->PresentDstAllocFormat=0;d->PresentDstGetStatus=0;d->PresentDstResolveStatus=0;d->PresentShadowToPrimary=0;d->PresentCopySrc=0;d->PresentCopyDst=0;d->PresentCopyStatus=0;d->DstFormat=0;d->DisplayedFormat=0;d->MpoFormatLast=0;d->MpoPitchLast=0;d->PFModeRead=0;d->PFAction=0;d->PresentCopyPitch=0;d->PresentCopyFormat=0;d->PresentSource=0;d->PresentGdi=0;d->PresentPid=0;d->PresentSource0Calls=0;d->PresentSource1Calls=0;d->PresentExternalCalls=0;d->DockLinkStage=0;d->DockFailDesiredMode=0;d->DockFailActiveMode=0;d->DockFailPublished=0;d->DockFailSelected=0;d->DockFailTrained=0;d->DockFailHpd=0;d->DockFailEdid=0;d->DockKeepFrame=0;d->DockKeepFrameResult=0;d->DockLinkPollFailures=0;d->PresentFlipDeferred=0;d->PresentCopyDone=0;d->PresentFlipPending=0;d->PresentFlipPitch=0;d->PresentFlipTries=0;d->PresentCopyDoneTrace=0;d->PresentFlipDeferredTrace=0;d->VideoReady=0;d->VideoModeW=0;d->VideoModeH=0;d->VideoPitch=0;d->VideoAddrLow=0;d->PresentFlipDue=0;d->EnumSawTarget1=d->EnumSawExternal=d->EnumPathsMax=d->EnumCount=0;d->IsSupExtCount=d->IsSupExtResult1=0;d->ValidateSeen=d->CommitSeen=d->SetTimingsSeen=d->SetTargetSeen=0;d->ValidateResultLast=0;
    d->HpdProbeTime=0;d->HpdReprobeInterval=50000000ULL;
    d->DpCbCount=0;d->DpCbLastUp=0;d->DpCbTime=0;d->ReqStartTime=0;
    d->RetireFails=0;d->GateFails=0;
    reset_3930_stats(d);
    TgGpuDockTraceReset(a);
}

/* Consume a terminal result before any subsequent request. Cancellation and
 * a one-second caller timeout do not prove the provider did not execute it.
 * Keep the exact File object and expected claim sequence until reconciled. */
static NTSTATUS complete_request(TG_GPU_DOCK *d,ULONG ms)
{
    if(!d->Request)return STATUS_SUCCESS;
    UCHAR reply[sizeof(TG_DOCK_STATUS)]={0};
    const ULONG bytes=d->RequestIoctl==TG_DOCK_STATUS_IOCTL?sizeof(TG_DOCK_STATUS):sizeof(d->Reply);
    NTSTATUS s=TgDockRequestWait(d->Request,ms,reply,bytes);
    if(!TgDockRequestCompleted(d->Request))return STATUS_IO_TIMEOUT;
    /* Cancellation may have completed the IRP during Wait's timeout path. */
    s=TgDockRequestWait(d->Request,0,reply,bytes);
    const BOOLEAN submitted=TgDockRequestSubmitted(d->Request);
    if(d->RequestIoctl==TG_DOCK_STATUS_IOCTL) {
        if(s==STATUS_SUCCESS)RtlCopyMemory(&d->BatteryReply,reply,bytes);
    } else {
        if(s==STATUS_SUCCESS)RtlCopyMemory(&d->Reply,reply,bytes);
        switch(d->RequestInput.reg) {
        case TG_GPU_PMIC_DP_CLAIM:
            if(s==STATUS_SUCCESS&&d->Reply.address==(TG_GPU_RAIL_STATE_ACK|d->ExpectedToken)) {
                d->Token=d->ExpectedToken;d->Sequence=d->ExpectedToken;d->ClaimUncertain=FALSE;
            } else if(submitted) {
                d->ClaimUncertain=TRUE;
                if(s==STATUS_SUCCESS)s=STATUS_DEVICE_PROTOCOL_ERROR;
            }
            break;
        case TG_GPU_PMIC_DP_RELEASE:
            if(s==STATUS_SUCCESS)d->Token=0;
            break;
        case TG_GPU_PMIC_DP_QUERY:
            if(d->RecoverQuery&&s==STATUS_SUCCESS) {
                if(!(d->Reply.address&TG_GPU_RAIL_STATE_ACK)||
                   (d->Reply.value>>16)!=d->Adapter->Resources.DockBoard) s=STATUS_DEVICE_PROTOCOL_ERROR;
                else if(!(d->Reply.address&TG_GPU_RAIL_STATE_CLAIMED))d->ClaimUncertain=FALSE;
                else if((d->Reply.write&0xffff)==d->ExpectedToken&&
                        (d->Reply.write>>16)==d->ExpectedToken) {
                    d->Token=d->ExpectedToken;d->ClaimUncertain=FALSE;
                } else s=STATUS_DEVICE_BUSY; /* never release another owner */
            }
            d->RecoverQuery=FALSE;
            break;
        default:break;
        }
    }
    NTSTATUS release=TgDockRequestRelease(&d->Request);
    return release==STATUS_SUCCESS?s:release;
}
static NTSTATUS request(TG_GPU_DOCK *d,PFILE_OBJECT file,ULONG ioctl,const VOID *in,ULONG bytes)
{
    if(d->Request)return STATUS_DEVICE_BUSY;
    if(cancelled(d))return STATUS_CANCELLED;
    if(d->CallbackMode&&ioctl==TG_DOCK_STATUS_IOCTL) {
        trace_change(d,TR_CanaryReqCb,"KmdCanaryReqCb",3930);
        KIRQL irql;LONG up;ULONG status,epoch;
        ULONGLONG time,now=KeQueryInterruptTime();
        KeAcquireSpinLock(&d->DpLock,&irql);
        up=d->DpUp;status=d->DpStatus;epoch=d->DpEpoch;time=d->DpTime;
        ULONG failures=d->LinkFailures;
        ULONGLONG retry=30000000ULL;
        if(failures) {
            ULONG shift=failures<4?failures:3;
            retry=30000000ULL<<shift;
            if(retry>300000000ULL)retry=300000000ULL;
        }
        /* 39.10 K1/K2: retry a failed epoch on latched HPD or a low-rate
         * re-probe, not only on DpUp (which depends on this very reply). */
        BOOLEAN reprobe=d->HpdProbed&&!d->DockHpd&&
            (!d->HpdProbeTime||now-d->HpdProbeTime>=d->HpdReprobeInterval);
        if(d->FailedEpoch&&(up||d->DockHpd||reprobe)&&
           (!d->DpRetryTime||now-d->DpRetryTime>=retry)) {
            epoch=++d->DpEpoch;d->DpRetryTime=now;
        }
        KeReleaseSpinLock(&d->DpLock,irql);
        if(!up||!time||now<time||now-time>70000000ULL)up=0;
        TG_DOCK_STATUS b={0};
        /* F13.1: DpUp depends on switchbattery's DP Alt-up, which in turn needs
         * the KMD DP rail/open_port. Gating Flags=3 on DpUp deadlocked both
         * sides. Gate on real dock evidence instead: latched HPD, connected/
         * discovered dock, or the one-time boot probe. The probe is bounded by
         * HpdProbed; after a low HPD, only the existing AUX is polled until an
         * edge re-enables Flags=3. */
        /* F13.4: do not include Connected (it stayed true after discovery and
         * made the gate always true). Real HPD latch, first probe and
         * switchbattery DpUp are the only reasons to open the DP path;
         * handheld after the first low-HPD probe keeps Flags=0. */
        BOOLEAN gate=up||d->DockHpd||!d->HpdProbed||reprobe;
        b.Version=1;b.Flags=gate?3:0;b.Board=d->Adapter->Resources.DockBoard;
        b.Epoch=epoch?epoch:1;b.Lanes=2;b.DpStatus=status;
        trace_change(d,TR_DockHpdGate,"DockHpdGate",d->DockHpd?1:0);
        trace_change(d,TR_DockHpdProbed,"DockHpdProbed",d->HpdProbed?1:0);
        trace_change(d,TR_DockFlagsGate,"DockFlagsGate",gate?1:0);
        trace_change(d,TR_DockGate,"DockGate",gate?1:0);
        trace_change(d,TR_DockHpdLatched,"DockHpdLatched",d->DockHpd?1:0);
        d->BatteryReply=b;
        return STATUS_SUCCESS;
    }
    trace_change(d,TR_CanaryReqIoctl,"KmdCanaryReqIoctl",3930);
    d->RequestIoctl=ioctl;
    if(ioctl==TG_GPU_IOCTL_PMIC)d->RequestInput=*(const struct tg_gpu_pmic_request *)in;
    NTSTATUS s=TgDockRequestBegin(file,d->Owner,ioctl,in,bytes,bytes,&d->Request);
    if(s!=STATUS_SUCCESS)return s;
    d->ReqStartTime=KeQueryInterruptTime();
    return complete_request(d,1000);
}
static NTSTATUS pmic(TG_GPU_DOCK *d,ULONG op,ULONG address,ULONG write,ULONG value)
{
    const struct tg_gpu_pmic_request r={address,op,write,value};
    return request(d,d->Provider,TG_GPU_IOCTL_PMIC,&r,sizeof(r));
}
static PULONG car_shared(TG_GPU_DOCK *d,ULONG address)
{
    if(address<0x60006000||address>=0x60006100||(address&3))return NULL;
    if(!d->CarPage) {
        PHYSICAL_ADDRESS pa;pa.QuadPart=0x60006000;
        d->CarPage=MmMapIoSpace(pa,0x100,MmNonCached);
    }
    if(!d->CarPage)return NULL;
    return (PULONG)((PUCHAR)d->CarPage+(address-0x60006000));
}
static bool physical_read(TG_GPU_DOCK *d,ULONG address,uint32_t *value)
{
    if(address>=0x60006000&&address<0x60006100) {
        if(!d->Provider||!d->RailClaimed) {
            PULONG reg=car_shared(d,address);if(!reg)return false;
            *value=READ_REGISTER_ULONG(reg);return *value!=MAXULONG;
        }
        if(pmic(d,TG_GPU_PMIC_DP_SHARED_READ,address,d->Token,0)!=STATUS_SUCCESS)return false;
        *value=d->Reply.value;return *value!=MAXULONG;
    }
    PULONG reg=TgGpuDockRegister(&d->Adapter->Resources,address,FALSE);
    if(!reg)return false;*value=READ_REGISTER_ULONG(reg);return *value!=MAXULONG;
}
static bool physical_write(TG_GPU_DOCK *d,ULONG address,uint32_t value)
{
    if(address>=0x60006000&&address<0x60006100) {
        if(!d->Provider||!d->RailClaimed) {
            if(address!=0x600060f8)return false;
            PULONG reg=car_shared(d,address);if(!reg)return false;
            ULONG current=READ_REGISTER_ULONG(reg);
            WRITE_REGISTER_ULONG(reg,(current&~4u)|(value&4u));
            return true;
        }
        if(address==0x600060f8)
            return pmic(d,TG_GPU_PMIC_DP_SHARED_LEVEL2,address,d->Token,value&4u)==STATUS_SUCCESS;
        return false;
    }
    PULONG reg=TgGpuDockRegister(&d->Adapter->Resources,address,TRUE);
    if(!reg)return false;WRITE_REGISTER_ULONG(reg,value);return true;
}
static bool clock_read(void *p,enum tg_dock_block block,uint32_t offset,uint32_t *value)
{
    static const ULONG base[]={0x60006000,0x7000e400,0x70019000};
    return (unsigned)block<3&&physical_read(p,base[block]+offset,value);
}
static bool clock_write(void *p,enum tg_dock_block block,uint32_t offset,uint32_t value)
{
    static const ULONG base[]={0x60006000,0x7000e400,0x70019000};
    return (unsigned)block<3&&physical_write(p,base[block]+offset,value);
}
static bool aux_read(void *p,uint32_t word,uint32_t *v)
{return word<0x10000&&physical_read(p,0x54040000+word*4,v);}
static bool aux_write(void *p,uint32_t word,uint32_t v)
{return word<0x10000&&physical_write(p,0x54040000+word*4,v);}
static bool sor_read(void *p,uint32_t word,uint32_t *v)
{return word<0x10000&&physical_read(p,0x54580000+word*4,v);}
static bool sor_write(void *p,uint32_t word,uint32_t v)
{return word<0x10000&&physical_write(p,0x54580000+word*4,v);}
static bool video_read(void *p,bool sor,uint32_t word,uint32_t *v)
{return word<0x10000&&physical_read(p,(sor?0x54580000:0x54240000)+word*4,v);}
static bool video_write(void *p,bool sor,uint32_t word,uint32_t v)
{return word<0x10000&&physical_write(p,(sor?0x54580000:0x54240000)+word*4,v);}
static bool clock_operation(TG_GPU_DOCK *d,unsigned op,bool enable)
{
    KMUTEX *gate=&d->Adapter->Queue.DispatchGate;
    if(lock(gate)!=STATUS_SUCCESS)return false;
    bool ok=op==0?tg_dock_clock_pad(&d->Clock,enable):
        op==1?tg_dock_clock_spread(&d->Clock,enable):tg_dock_clock_macro(&d->Clock,enable);
    unlock(gate);return ok;
}
static bool pad(void *p,bool enable){return clock_operation(p,0,enable);}
static bool spread(void *p,bool enable){return clock_operation(p,1,enable);}
static bool macro(void *p,bool enable){return clock_operation(p,2,enable);}
static bool link_config(void *p,unsigned r,unsigned n,bool e,bool s)
{return tg_sor_configure(&((TG_GPU_DOCK *)p)->Sor,r,n,e,s);}
static bool link_pattern(void *p,unsigned pattern,unsigned lanes)
{return tg_sor_pattern(&((TG_GPU_DOCK *)p)->Sor,pattern,lanes);}
static bool link_drive(void *p,const struct tg_dp_drive *drive,unsigned lanes)
{return tg_sor_drive(&((TG_GPU_DOCK *)p)->Sor,drive,lanes);}

static VOID cache_disconnected(TG_GPU_DOCK *d)
{
    d->DisconnectPending=TRUE;
    d->DesiredMode=0;d->LinkRetryAfter=0;
    /* 39.30 P2-h: do not fake a reconnect indication here. Only a real
     * notify_child(FALSE) clears ConnectIndicated (see notify()). */
    dock_event(d,8);
    /* Hot-unplug notifications allow VidMm to retire the old primary. Keep
     * that connection receipt until the actual window fetch has stopped. */
    if(d->Video.owned)return;
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);
    d->Connected=FALSE;d->ModeMask=d->EdidBytes=0;
    KeReleaseSpinLock(&d->CacheLock,irql);
}
typedef struct {TG_GPU_DOCK *Dock;NTSTATUS Status;} DOCK_INTERRUPT_ACTION;
static BOOLEAN unpublish(PVOID context)
{
    DOCK_INTERRUPT_ACTION *x=context;TG_GPU_DOCK *d=x->Dock;
    x->Status=STATUS_IO_DEVICE_ERROR;
    if(d->Video.owned&&!tg_dp_video_vblank(&d->Video,false))return TRUE;
    InterlockedExchange(&d->Published,FALSE);
    x->Status=STATUS_SUCCESS;
    return TRUE;
}
static NTSTATUS stop_video(TG_GPU_DOCK *d)
{
    DOCK_INTERRUPT_ACTION x={d,STATUS_UNSUCCESSFUL};
    NTSTATUS s=TgGpuPanelSynchronize(d->Adapter,unpublish,&x);
    if(s!=STATUS_SUCCESS)return s;
    if(x.Status!=STATUS_SUCCESS)return x.Status;
    if(d->Video.owned&&tg_dp_video_stop(&d->Video)!=TG_DP_VIDEO_OK)return STATUS_IO_TIMEOUT;
    d->Pending=(TG_DOCK_FLIP){0};d->Displayed=(TG_DOCK_FLIP){0};d->ActiveMode=0;
    if(d->Link.owned&&tg_dp_link_stop(&d->Link)!=TG_DP_OK)return STATUS_IO_DEVICE_ERROR;
    return STATUS_SUCCESS;
}
/* Reverse acquisition order. No later stage is released across an unfinished
 * hardware/IRP operation. A failed Stop therefore keeps the adapter mappings. */
static NTSTATUS retire(TG_GPU_DOCK *d)
{
    d->Retiring=TRUE;
    NTSTATUS s=complete_request(d,0);
    if(d->Request)goto done;
    s=stop_video(d);if(s!=STATUS_SUCCESS)goto done;
    if(d->Sor.owned&&tg_sor_close(&d->Sor)!=TG_SOR_OK){s=STATUS_IO_DEVICE_ERROR;goto done;}
    if(d->PowerSaved) {
        bool hpd=false;
        if(tg_dpaux_quiesce(&d->Aux)!=TG_AUX_OK||tg_dpaux_hpd(&d->Aux,&hpd)!=TG_AUX_OK) {
            s=STATUS_IO_DEVICE_ERROR;goto done;
        }
        if(hpd&&tg_dpaux_retire_write(&d->Aux,0x600,&d->SinkPower,1)!=TG_AUX_OK) {
            s=STATUS_IO_DEVICE_ERROR;goto done;
        }
        d->PowerSaved=FALSE;
    }
    if(d->Aux.owned&&tg_dpaux_close(&d->Aux)!=TG_AUX_OK){s=STATUS_IO_DEVICE_ERROR;goto done;}
    if(d->Clock.owned) {
        s=lock(&d->Adapter->Queue.DispatchGate);if(s!=STATUS_SUCCESS)goto done;
        enum tg_dock_clock_result r=tg_dock_clock_stop(&d->Clock);
        unlock(&d->Adapter->Queue.DispatchGate);
        if(r!=TG_DOCK_CLOCK_OK){s=STATUS_IO_DEVICE_ERROR;goto done;}
    }
    if(d->Provider) {
        if(d->ClaimUncertain) {
            d->RecoverQuery=TRUE;
            s=pmic(d,TG_GPU_PMIC_DP_QUERY,TG_GPU_DP_MAGIC,0,0);
            if(s!=STATUS_SUCCESS||d->ClaimUncertain)goto done;
        }
        if(d->Token)s=pmic(d,TG_GPU_PMIC_DP_RELEASE,0x3c,1,d->Token<<16);
        else s=STATUS_SUCCESS;
    } else s=STATUS_SUCCESS;
done:
    if(s==STATUS_SUCCESS)d->RailClaimed=FALSE;
    if(d->DisconnectPending&&!d->Video.owned)cache_disconnected(d);
    d->Retiring=FALSE;return s;
}
static VOID dp_callback(PVOID context,PVOID up,PVOID status)
{
    TG_GPU_DOCK *d=context;KIRQL irql;
    LONG value=(LONG)(ULONG_PTR)up;ULONG dp=(ULONG)(ULONG_PTR)status;
    ULONGLONG now=KeQueryInterruptTime();
    KeAcquireSpinLock(&d->DpLock,&irql);
    if(d->DpUp!=(value?1:0)) { d->DpUp=value?1:0;d->DpEpoch++; }
    d->DpStatus=dp;d->DpTime=now;d->DpRetryTime=0;
    InterlockedIncrement(&d->DpCbCount);
    InterlockedExchange(&d->DpCbLastUp,value?1:0);
    d->DpCbTime=now;
    KeReleaseSpinLock(&d->DpLock,irql);
    KeSetEvent(&d->Wake,IO_NO_INCREMENT,FALSE);
}
static NTSTATUS register_dp_callback(TG_GPU_DOCK *d)
{
    UNICODE_STRING name;OBJECT_ATTRIBUTES oa;PCALLBACK_OBJECT cb=NULL;
    if(d->DpRegistration)return STATUS_SUCCESS;
    RtlInitUnicodeString(&name,L"\\Callback\\SwitchWoaDpAlt");
    InitializeObjectAttributes(&oa,&name,OBJ_CASE_INSENSITIVE|OBJ_KERNEL_HANDLE|OBJ_PERMANENT,NULL,NULL);
    NTSTATUS s=ExCreateCallback(&cb,&oa,TRUE,TRUE);
    if(!NT_SUCCESS(s))return s;
    PVOID reg=ExRegisterCallback(cb,dp_callback,d);
    if(!reg){ObDereferenceObject(cb);return STATUS_UNSUCCESSFUL;}
    d->DpCallback=cb;d->DpRegistration=reg;d->CallbackMode=TRUE;
    return STATUS_SUCCESS;
}
static VOID unregister_dp_callback(TG_GPU_DOCK *d)
{
    if(d->DpRegistration){ExUnregisterCallback(d->DpRegistration);d->DpRegistration=NULL;}
    if(d->DpCallback){ObDereferenceObject((PCALLBACK_OBJECT)d->DpCallback);d->DpCallback=NULL;}
    d->CallbackMode=FALSE;
}
static VOID close_files(TG_GPU_DOCK *d)
{
    unregister_dp_callback(d);
    if(d->CarPage){MmUnmapIoSpace(d->CarPage,0x100);d->CarPage=NULL;}
    if(d->Battery){ObfDereferenceObject(d->Battery);d->Battery=NULL;}
    if(d->Provider){ObfDereferenceObject(d->Provider);d->Provider=NULL;}
    if(d->Owner){ObfDereferenceObject(d->Owner);d->Owner=NULL;}
}
static NTSTATUS files(TG_GPU_DOCK *d)
{
    NTSTATUS s=STATUS_SUCCESS;
    if(!d->Provider&&!d->ProviderRejected) {
        s=TgGpuReferencePlatformBridge(&d->Adapter->Platform,&d->Provider,&d->Owner);
        if(NT_SUCCESS(s))d->ProviderQueryFailures=0;
    }
    if(d->DpRegistration||NT_SUCCESS(register_dp_callback(d)))return STATUS_SUCCESS;
    if(!d->Battery) {
        UNICODE_STRING name;PDEVICE_OBJECT target;
        RtlInitUnicodeString(&name,L"\\Device\\SwitchBattery");
        NTSTATUS b=IoGetDeviceObjectPointer(&name,FILE_READ_DATA,&d->Battery,&target);
        if(NT_SUCCESS(b))return STATUS_SUCCESS;
        return NT_SUCCESS(s)?b:s;
    }
    else return STATUS_SUCCESS;
}
static VOID drop_provider(TG_GPU_DOCK *d)
{
    if(d->Provider){ObfDereferenceObject(d->Provider);d->Provider=NULL;}
    if(d->Owner){ObfDereferenceObject(d->Owner);d->Owner=NULL;}
    d->RailClaimed=FALSE;
    d->ProviderRejected=TRUE;
}
static NTSTATUS open_port(TG_GPU_DOCK *d)
{
    NTSTATUS s=STATUS_SUCCESS;
    TgGpuRecordValue("DockOpenStage",1);
    if(d->Provider) {
        s=pmic(d,TG_GPU_PMIC_DP_QUERY,TG_GPU_DP_MAGIC,0,0);
        TgGpuRecordValue("DockQueryStatus",(long)s);
        if(!NT_SUCCESS(s)&&(s==STATUS_INVALID_PARAMETER||s==STATUS_NOT_SUPPORTED||
                            s==STATUS_ACCESS_DENIED)) {
            /* A provider without the DP-rail ABI (for example SwitchFan
             * owning the bridge name) must not block the callback path. */
            drop_provider(d);s=STATUS_SUCCESS;
        } else if(!NT_SUCCESS(s)&&s==STATUS_DEVICE_NOT_READY&&
                  ++d->ProviderQueryFailures>=3) {
            /* SwitchFan-on-OLED answers NOT_READY; allow a few transient
             * rail-not-ready replies before falling back, but do not latch a
             * non-capable provider forever. */
            drop_provider(d);s=STATUS_SUCCESS;
        } else if(!NT_SUCCESS(s)) return s;
        if(d->Provider) {
            d->ProviderQueryFailures=0;
            TgGpuRecordValue("DockQueryAddress",(long)d->Reply.address);
            TgGpuRecordValue("DockQueryValue",(long)d->Reply.value);
            const ULONG required=TG_GPU_RAIL_STATE_ACK|TG_GPU_DP_SHARED_IO|TG_GPU_RAIL_STATE_ISOLATED;
            if((d->Reply.address&required)!=required||(d->Reply.address&TG_GPU_RAIL_STATE_CLAIMED)||
               (d->Reply.value>>16)!=d->Adapter->Resources.DockBoard)return STATUS_DEVICE_NOT_READY;
            d->Sequence=d->Reply.write>>16;d->ExpectedToken=(d->Sequence+1)&0xffff;
            if(!d->ExpectedToken)d->ExpectedToken=1;
            TgGpuRecordValue("DockOpenStage",2);
            s=pmic(d,TG_GPU_PMIC_DP_CLAIM,d->ExpectedToken,1,TG_GPU_DP_ABI);TgGpuRecordValue("DockClaimStatus",(long)s);if(s!=STATUS_SUCCESS)return s;
            d->RailClaimed=TRUE;
            /* Read the actual firmware HPD and DMA handoff. 39.14: HPD is a
             * monitor power state (sleeping monitors drop HPD) and MUST NOT
             * fail open_port; read failures/mismatch are traced and skipped. */
            TgGpuRecordValue("DockOpenStage",3);
            s=pmic(d,TG_GPU_PMIC_DP_SHARED_READ,0x7000319c,d->Token,0);
            TgGpuRecordValue("DockHpdRead1",(long)s);TgGpuRecordValue("DockHpdValue",(long)d->Reply.value);
            if(!NT_SUCCESS(s)) TgGpuRecordValue("DockHpdReadFail",1);
            else if((d->Reply.value&0x45f)!=0x50) TgGpuRecordValue("DockHpdCheck",1);
            TgGpuRecordValue("DockOpenStage",4);
            s=pmic(d,TG_GPU_PMIC_DP_SHARED_READ,0x6000d700,d->Token,0);
            TgGpuRecordValue("DockHpdRead2",(long)s);
            if(!NT_SUCCESS(s)) TgGpuRecordValue("DockHpdReadFail",1);
            else if(d->Reply.value&2) TgGpuRecordValue("DockHpdCheck",1);
        }
    }
    TgGpuRecordValue("DockOpenStage",5);
    uint32_t smmu=0,asid=0;
    {BOOLEAN r1=physical_read(d,0x70019010,&smmu);BOOLEAN r2=physical_read(d,0x70019244,&asid);
     TgGpuRecordValue("DockSmmuRead",r1?1:0);TgGpuRecordValue("DockSmmuValue",(long)smmu);
     TgGpuRecordValue("DockAsidRead",r2?1:0);TgGpuRecordValue("DockAsidValue",(long)asid);
     /* WinX TegraGpu treats an all-ones SMMU/MC probe as "not readable/no
      * ownership", not as a hard failure; only a real mapping failure is IO. */
     if(!r2)return STATUS_IO_DEVICE_ERROR;
     if(!r1&&smmu!=0xFFFFFFFFUL)return STATUS_IO_DEVICE_ERROR;}
    if(smmu!=0xFFFFFFFFUL&&(smmu&1)&&(asid&0x80000000))return STATUS_DEVICE_CONFIGURATION_ERROR;
    TgGpuRecordValue("DockOpenStage",6);
    if(d->Provider) {
        s=pmic(d,TG_GPU_PMIC_DP_ENABLE,0x3c,1,d->Token<<16);TgGpuRecordValue("DockDpEnable",(long)s);
        /* 39.14: a sleeping/no-input monitor can make DP_ENABLE time out
         * (0xB5). DP Alt is already up via DpUp/claim; do not fail open_port
         * here or target1 can never be exposed / link-trained. */
        if(s!=STATUS_SUCCESS) TgGpuRecordValue("DockDpEnableIgnored",1);
    }
    TgGpuRecordValue("DockOpenStage",7);
    const struct tg_dock_clock_io clock={d,clock_read,clock_write,now_us,delay_us,cancelled};
    s=lock(&d->Adapter->Queue.DispatchGate);if(s!=STATUS_SUCCESS)return s;
    enum tg_dock_clock_result cr=tg_dock_clock_start(&d->Clock,&clock,d->Adapter->Resources.DockBoard);
    unlock(&d->Adapter->Queue.DispatchGate);TgGpuRecordValue("DockClockResult",(long)cr);if(cr!=TG_DOCK_CLOCK_OK)return STATUS_IO_DEVICE_ERROR;
    TgGpuRecordValue("DockOpenStage",8);
    const struct tg_dpaux_io aux={d,aux_read,aux_write,now_us,delay_us,cancelled};
    {NTSTATUS as=tg_dpaux_open(&d->Aux,&aux,d->Adapter->Resources.DockBoard!=TG_DP_ICOSA)==TG_AUX_OK?
        STATUS_SUCCESS:STATUS_IO_DEVICE_ERROR;TgGpuRecordValue("DockAuxResult",(long)as);TgGpuRecordValue("DockOpenStage",(long)(as==STATUS_SUCCESS?9:8));return as;}
}

static NTSTATUS discover(TG_GPU_DOCK *d)
{
    UCHAR edid[TG_DOCK_EDID_BYTES],caps[16];unsigned bytes,mask;
    enum tg_dpaux_result r=tg_dpaux_read(&d->Aux,0,caps,sizeof(caps));
    TgGpuRecordValue("DockCapsResult",(long)r);TgGpuRecordValue("DockCaps0",caps[0]);
    TgGpuRecordValue("DockCaps1",caps[1]);TgGpuRecordValue("DockCaps2",caps[2]);TgGpuRecordValue("DockCaps14",caps[14]);
    if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
    if(caps[14]&0x80){r=tg_dpaux_read(&d->Aux,0x2200,caps,sizeof(caps));TgGpuRecordValue("DockCapsExtResult",(long)r);if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;}
    if(caps[0]>=0x11) {
        UCHAR v=0;
        if(tg_dpaux_read(&d->Aux,0x005,&v,1)==TG_AUX_OK)d->DockDpcd005=v;
        v=0;if(tg_dpaux_read(&d->Aux,0x200,&v,1)==TG_AUX_OK)d->DockSinkCount=v;
        v=0;if(tg_dpaux_read(&d->Aux,0x080,&v,1)==TG_AUX_OK)d->DockDfp0=v;
    }
    unsigned lanes=caps[2]&31,rate=caps[1]>20?20:caps[1];
    if(caps[0]<0x10||(lanes!=1&&lanes!=2&&lanes!=4)||
       (caps[1]!=6&&caps[1]!=10&&caps[1]!=20&&caps[1]!=30)||(caps[14]&0x40)){TgGpuRecordValue("DockCapsCheck",1);return STATUS_DEVICE_PROTOCOL_ERROR;}
    if(lanes>d->Lanes)lanes=d->Lanes;
    if(caps[0]>=0x11&&!d->PowerSaved) {
        r=tg_dpaux_read(&d->Aux,0x600,&d->SinkPower,1);TgGpuRecordValue("DockPowerRead",(long)r);
        TgGpuRecordValue("DockSinkPower",(long)d->SinkPower);
        if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
        d->PowerSaved=TRUE; /* even an interrupted D0 write requires retirement */
        /* DP_SET_POWER bits 2:0: 1=D0, 2=D3, 5=D3(AUX on), 0=reserved.
         * 39.29 wrote (value&~3), which is reserved for D0=1. Normalize a
         * reserved 0 to D0 and only wake a sink that is genuinely not in D0. */
        if((d->SinkPower&7u)==0)d->SinkPower=(UCHAR)((d->SinkPower&~7u)|1u);
        if((d->SinkPower&7u)!=1u) {
            UCHAR power=(UCHAR)((d->SinkPower&~7u)|1u);
            r=tg_dpaux_write(&d->Aux,0x600,&power,1);TgGpuRecordValue("DockPowerWrite",(long)r);
            if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
            /* 39.30 F4: record the D0 value actually written even if the
             * confirmation poll below times out; otherwise retire/link_stop
             * would write the old D3 value back. */
            d->SinkPower=power;
            for(unsigned i=0;i<20;++i) {
                UCHAR v=0;
                delay_us(d,5000);
                if(tg_dpaux_read(&d->Aux,0x600,&v,1)==TG_AUX_OK&&(v&7u)==1u) {
                    d->SinkPower=v;
                    break;
                }
            }
        }
    }
    r=tg_dpaux_edid_block(&d->Aux,0,edid);TgGpuRecordValue("DockEdidResult",(long)r);
    if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
    bytes=((unsigned)edid[126]+1)*128;
    if(bytes>sizeof(edid))return STATUS_NOT_SUPPORTED;
    for(unsigned i=1;i<bytes/128;++i) {
        r=tg_dpaux_edid_block(&d->Aux,i,edid+i*128);TgGpuRecordValue("DockEdidResult",(long)r);
        if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
    }
    mask=tg_dp_edid_modes(edid,bytes);
    for(unsigned id=1;id<=2;++id) {
        struct tg_dp_tu tu;
        if(!tg_dp_tu_config(tg_dp_mode(id),rate,lanes,(caps[2]&0x80)!=0,&tu))mask&=~id;
    }
    TgGpuRecordValue("DockDiscoverMask",(long)mask);
    if(!mask)return STATUS_NOT_SUPPORTED;
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);
    RtlCopyMemory(d->Edid,edid,bytes);d->EdidBytes=bytes;d->ModeMask=mask;d->Connected=TRUE;
    d->DisconnectPending=FALSE;
    KeReleaseSpinLock(&d->CacheLock,irql);return STATUS_SUCCESS;
}
static NTSTATUS notify_child(TG_GPU_DOCK *d,ULONG uid,BOOLEAN connected)
{
    DXGK_CHILD_STATUS child={.Type=StatusConnection,.ChildUid=uid,.HotPlug={.Connected=connected}};
    const DXGKRNL_INTERFACE *dxgk=&d->Adapter->Engine.Dxgk;
    NTSTATUS s=dxgk->DxgkCbIndicateChildStatus(dxgk->DeviceHandle,&child);
    TgGpuRecordValue("ChildIndicated",(long)(uid*2+(connected?1:0)));
    TgGpuRecordValue("ChildIndicateConnected",connected?1:0);
    TgGpuRecordValue("ChildIndicateReturn",(long)s);
    TgGpuRecordValue("ChildIndicatedCount",(long)InterlockedIncrement(&d->ChildIndicatedCount));
    return s;
}
static BOOLEAN select_panel(PVOID context);
static VOID notify(TG_GPU_DOCK *d)
{
    if(cancelled(d))return;
    BOOLEAN ready=InterlockedCompareExchange(&d->NotifyReady,0,0)!=0;
    if(!ready)return; /* 39.17 B3: only after QueryChildRelations set NotifyReady */
    trace_change(d,TR_CanaryNotify,"KmdCanaryNotify",3930);
    trace_change(d,TR_DockNotifyAttempt,"DockNotifyAttempt",1);
    trace_change(d,TR_DockNotifyReady,"DockNotifyReady",ready?1:0);
    TG_GPU_ADAPTER *a=d->Adapter;
    /* 39.30 F2: a pending disconnect means the link/target was retired even
     * if the DP-Alt callback or latched HPD still looks connected for a few
     * seconds. Never report a synthetic (re)connect while disconnecting. */
    BOOLEAN connected=TgGpuDockConnected(a)&&!d->DisconnectPending;
    BOOLEAN hidden=InterlockedCompareExchange(&d->PanelHidden,0,0)!=0;
    BOOLEAN selected=InterlockedCompareExchange(&d->Selected,0,0)!=0;
    if(d->PanelRestorePending&&!hidden&&!selected) {
        NTSTATUS s=lock(&d->Gate);
        if(s==STATUS_SUCCESS) {
            if(NT_SUCCESS(TgGpuPanelSetTargetActive(a,TRUE)))d->PanelRestorePending=FALSE;
            unlock(&d->Gate);
        }
    }
    if(!connected) {
        /* Restore the panel before reporting the dock unplugged: an OS that
         * commits the panel synchronously must not hit the PanelHidden guard. */
        if(hidden||selected) {
            NTSTATUS s=lock(&d->Gate);
            if(s==STATUS_SUCCESS) {
                if(TgGpuDockConnected(a)&&!d->DisconnectPending) {
                    connected=TRUE;
                } else {
                    hidden=InterlockedCompareExchange(&d->PanelHidden,0,0)!=0;
                    selected=InterlockedCompareExchange(&d->Selected,0,0)!=0;
                    d->Retiring=TRUE;
                    (VOID)TgGpuPanelSynchronize(a,select_panel,d);
                    d->Retiring=FALSE;
                    if(selected||hidden) {
                        d->PanelRestorePending=TRUE;
                        if(NT_SUCCESS(TgGpuPanelSetTargetActive(a,TRUE))) {
                            d->PanelRestorePending=FALSE;
                            if(hidden)InterlockedExchange(&d->PanelHidden,FALSE);
                        }
                    }
                }
                unlock(&d->Gate);
            }
        }
        if(!connected) {
            if(!d->Notified)d->ConnectIndicated=FALSE;
            else if(NT_SUCCESS(notify_child(d,d->Target,FALSE))) {
                d->Notified=FALSE;
                d->ConnectIndicated=FALSE;
                dock_event(d,10);
            }
            return;
        }
    }
    if(!d->Notified) {
        NTSTATUS ns=notify_child(d,d->Target,TRUE);TgGpuRecordValue("DockNotifyChildStatus",(long)ns);
        if(!NT_SUCCESS(ns))return;
        d->Notified=TRUE;
        d->ConnectIndicated=TRUE;
        dock_event(d,9);
    }
    selected=InterlockedCompareExchange(&d->Selected,0,0)!=0;
    hidden=InterlockedCompareExchange(&d->PanelHidden,0,0)!=0;
    if(selected&&!hidden) {
        NTSTATUS s=lock(&d->Gate);
        if(s==STATUS_SUCCESS) {
            if(InterlockedCompareExchange(&d->Selected,0,0)&&
               !InterlockedCompareExchange(&d->PanelHidden,0,0)&&
               NT_SUCCESS(TgGpuPanelSetTargetActive(a,FALSE))) {
                InterlockedExchange(&d->PanelHidden,TRUE);
            }
            unlock(&d->Gate);
        }
    } else if(hidden&&!selected) {
        NTSTATUS s=lock(&d->Gate);
        if(s==STATUS_SUCCESS) {
            if(!InterlockedCompareExchange(&d->Selected,0,0)) {
                d->Retiring=TRUE;
                (VOID)TgGpuPanelSynchronize(a,select_panel,d);
                d->Retiring=FALSE;
                d->PanelRestorePending=TRUE;
                if(NT_SUCCESS(TgGpuPanelSetTargetActive(a,TRUE))) {
                    d->PanelRestorePending=FALSE;
                    InterlockedExchange(&d->PanelHidden,FALSE);
                }
            }
            unlock(&d->Gate);
        }
    }
    /* 39.17 B3/B15: t0 is AlwaysConnected; do not send connection indications
     * for it (only target1/t1 is Interruptible). */
}
static NTSTATUS dock_retrain(TG_GPU_DOCK *d);
static VOID poll_port(TG_GPU_DOCK *d)
{
    trace_change(d,TR_CanaryPoll,"KmdCanaryPoll",3930);
    /* 39.26: video state from the actual object (VideoReady was previously only
     * written by flip_action, so a never-queued flip read 0). */
    d->VideoReady=d->Video.ready?1:0;
    d->VideoModeW=d->Video.mode?(LONG)d->Video.mode->width:0;
    d->VideoModeH=d->Video.mode?(LONG)d->Video.mode->height:0;
    d->VideoPitch=d->Video.mode?(LONG)(d->Video.mode->width*4):0;
    /* 39.22: flush IRQL-safe memory state from the PASSIVE dock poll thread.
     * flip_action/latched/vblank/publish run at DIRQL/DISPATCH and cannot
     * write the registry; these fields carry their last values. */
    TgGpuRecordValueForce("DockFlipCalls",(long)d->DockFlipCalls);
    TgGpuRecordValueForce("FlipToDockCalls",(long)d->FlipToDockCalls);
    TgGpuRecordValueForce("DockFlipIrql",(long)d->FlipTrIrql);
    TgGpuRecordValueForce("DockFlipWait",(long)d->FlipTrWait);
    TgGpuRecordValueForce("DockFlipPhase",(long)d->FlipTrPhase);
    TgGpuRecordValueForce("DockFlipSyncStatus",(long)d->FlipTrSync);
    TgGpuRecordValueForce("DockFlipVisibleOut",(long)d->FlipTrVisOut);
    TgGpuRecordValueForce("DockFlipLastResult",(long)d->FlipTrLast);
    TgGpuRecordValueForce("FlipOrigin",(long)d->FlipOrigin);
    TgGpuRecordValueForce("DockFlipReapplyCalls",(long)d->DockFlipReapplyCalls);
    TgGpuRecordValueForce("DockPublished",d->Published?1:0);
    TgGpuRecordValueForce("DockDisplayedAddr",(long)d->Displayed.Address);
    TgGpuRecordValueForce("DockDisplayedPitch",(long)d->Displayed.Pitch);
    TgGpuRecordValueForce("DockDisplayedVisible",d->Displayed.Visible?1:0);
    TgGpuRecordValueForce("DockPendingAddr",(long)d->Pending.Address);
    TgGpuRecordValueForce("DockPendingPitch",(long)d->Pending.Pitch);
    TgGpuRecordValueForce("DockPendingVisible",d->Pending.Visible?1:0);
    TgGpuRecordValueForce("DockVideoLatchedAddr",(long)d->LastLatchedAddr);
    TgGpuRecordValueForce("DockVideoLatchedVisible",(long)d->LastLatchedVisible);
    TgGpuRecordValueForce("DockVideoQueueCalls",(long)d->DockVideoQueueCalls);
    TgGpuRecordValueForce("DockVideoQueueLastResult",(long)d->VideoQueueLast);
    TgGpuRecordValueForce("DockVblankAckCount",(long)d->DockVblankAckCount);
    TgGpuRecordValueForce("PrimCalls",(long)d->PrimCalls);
    TgGpuRecordValueForce("PrimResultLast",(long)d->PrimResultLast);
    TgGpuRecordValueForce("PrimAddrLast",(long)d->PrimAddrLast);
    TgGpuRecordValueForce("MpoCalls",(long)d->MpoCalls);
    TgGpuRecordValueForce("MpoResultLast",(long)d->MpoResultLast);
    TgGpuRecordValueForce("MpoPlaneLast",(long)d->MpoPlaneLast);
    TgGpuRecordValueForce("MpoEnabledLast",(long)d->MpoEnabledLast);
    TgGpuRecordValueForce("MpoNativeRejectLast",(long)d->MpoNativeRejectLast);
    TgGpuRecordValueForce("MpoFallbackLast",(long)d->MpoFallbackLast);
    TgGpuRecordValueForce("MpoAddrLast",(long)d->MpoAddrLast);
    TgGpuRecordValueForce("PresentCalls",(long)d->PresentCalls);
    TgGpuRecordValueForce("PresentResultLast",(long)d->PresentResultLast);
    TgGpuRecordValueForce("PresentBlt",(long)d->PresentBltLast);
    TgGpuRecordValueForce("PresentWindow",(long)d->PresentWindowLast);
    TgGpuRecordValueForce("PresentFlipMode",(long)d->PresentFlipMode);
    TgGpuRecordValueForce("PresentFlipHandled",(long)d->PresentFlipHandled);
    TgGpuRecordValueForce("PresentFlipAddr",(long)d->PresentFlipAddr);
    TgGpuRecordValueForce("PresentFlipResult",(long)d->PresentFlipResult);
    TgGpuRecordValueForce("PresentFlipAfterCopy",(long)d->PresentFlipAfterCopy);
    TgGpuRecordValueForce("PresentDstAddr",(long)d->PresentDstAddr);
    TgGpuRecordValueForce("PresentSrcAddr",(long)d->PresentSrcAddr);
    TgGpuRecordValueForce("PresentDstPitch",(long)d->PresentDstPitch);
    TgGpuRecordValueForce("MpoExternalCalls",(long)d->MpoExternalCalls);
    TgGpuRecordValueForce("MpoPlane1Calls",(long)d->MpoPlane1Calls);
    TgGpuRecordValueForce("MpoEnabled1Calls",(long)d->MpoEnabled1Calls);
    TgGpuRecordValueForce("FlipEnterCalls",(long)d->FlipEnterCalls);
    TgGpuRecordValueForce("PresentDstScanAddr",(long)d->PresentDstScanAddr);
    TgGpuRecordValueForce("PresentDstAllocSeg",(long)d->PresentDstAllocSeg);
    TgGpuRecordValueForce("PresentDstAllocOff",(long)d->PresentDstAllocOff);
    TgGpuRecordValueForce("PresentDstAllocBytes",(long)d->PresentDstAllocBytes);
    TgGpuRecordValueForce("PresentDstAllocWidth",(long)d->PresentDstAllocWidth);
    TgGpuRecordValueForce("PresentDstAllocHeight",(long)d->PresentDstAllocHeight);
    TgGpuRecordValueForce("PresentDstAllocPitch",(long)d->PresentDstAllocPitch);
    TgGpuRecordValueForce("PresentDstAllocFormat",(long)d->PresentDstAllocFormat);
    TgGpuRecordValueForce("PresentDstGetStatus",(long)d->PresentDstGetStatus);
    TgGpuRecordValueForce("PresentDstResolveStatus",(long)d->PresentDstResolveStatus);
    TgGpuRecordValueForce("PresentShadowToPrimary",(long)d->PresentShadowToPrimary);
    TgGpuRecordValueForce("PresentCopySrc",(long)d->PresentCopySrc);
    TgGpuRecordValueForce("PresentCopyDst",(long)d->PresentCopyDst);
    TgGpuRecordValueForce("PresentCopyStatus",(long)d->PresentCopyStatus);
    TgGpuRecordValueForce("DstFormat",(long)d->DstFormat);
    TgGpuRecordValueForce("DisplayedFormat",(long)d->DisplayedFormat);
    TgGpuRecordValueForce("MpoFormat",(long)d->MpoFormatLast);
    TgGpuRecordValueForce("MpoPitch",(long)d->MpoPitchLast);
    TgGpuRecordValueForce("PFModeRead",(long)d->PFModeRead);
    TgGpuRecordValueForce("PFAction",(long)d->PFAction);
    TgGpuRecordValueForce("PresentCopyPitch",(long)d->PresentCopyPitch);
    TgGpuRecordValueForce("PresentCopyFormat",(long)d->PresentCopyFormat);
    TgGpuRecordValueForce("PresentSource",(long)d->PresentSource);
    TgGpuRecordValueForce("PresentGdi",(long)d->PresentGdi);
    TgGpuRecordValueForce("PresentPid",(long)d->PresentPid);
    TgGpuRecordValueForce("PresentSource0Calls",(long)d->PresentSource0Calls);
    TgGpuRecordValueForce("PresentSource1Calls",(long)d->PresentSource1Calls);
    TgGpuRecordValueForce("PresentExternalCalls",(long)d->PresentExternalCalls);
    TgGpuRecordValueForce("DockLinkStage",(long)d->DockLinkStage);
    TgGpuRecordValueForce("DockFailDesiredMode",(long)d->DockFailDesiredMode);
    TgGpuRecordValueForce("DockFailActiveMode",(long)d->DockFailActiveMode);
    TgGpuRecordValueForce("DockFailPublished",(long)d->DockFailPublished);
    TgGpuRecordValueForce("DockFailSelected",(long)d->DockFailSelected);
    TgGpuRecordValueForce("DockFailTrained",(long)d->DockFailTrained);
    TgGpuRecordValueForce("DockFailHpd",(long)d->DockFailHpd);
    TgGpuRecordValueForce("DockFailEdid",(long)d->DockFailEdid);
    TgGpuRecordValueForce("DockKeepFrame",(long)d->DockKeepFrame);
    TgGpuRecordValueForce("DockKeepFrameResult",(long)d->DockKeepFrameResult);
    TgGpuRecordValueForce("DockLinkPollFailures",(long)d->DockLinkPollFailures);
    TgGpuRecordValueForce("PresentDstScanPitch",(long)d->PresentDstScanPitch);
    TgGpuRecordValueForce("PresentDstResolveFallback",(long)d->PresentDstResolveFallback);
    TgGpuRecordValueForce("PresentCopyDone",(long)d->PresentCopyDone);
    TgGpuRecordValueForce("PresentFlipDeferred",(long)d->PresentFlipDeferred);
    TgGpuRecordValueForce("VideoReady",(long)d->VideoReady);
    TgGpuRecordValueForce("VideoModeW",(long)d->VideoModeW);
    TgGpuRecordValueForce("VideoModeH",(long)d->VideoModeH);
    TgGpuRecordValueForce("VideoPitch",(long)d->VideoPitch);
    TgGpuRecordValueForce("VideoAddrLow",(long)d->VideoAddrLow);
    TgGpuRecordValueForce("PresentFlipPassExt",(long)d->PresentFlipPassExt);
    TgGpuRecordValueForce("ExtMpoCalls",(long)d->ExtMpoCalls);
    TgGpuRecordValueForce("ExtMpoStage",(long)d->ExtMpoStage);
    TgGpuRecordValueForce("ExtMpoStatus",(long)d->ExtMpoStatus);
    TgGpuRecordValueForce("ExtMpoFirstStage",(long)d->ExtMpoFirstStage);
    TgGpuRecordValueForce("ExtMpoFirstStatus",(long)d->ExtMpoFirstStatus);
    TgGpuRecordValueForce("ExtMpoRejects",(long)d->ExtMpoRejects);
    TgGpuRecordValueForce("ExtMpoW",(long)d->ExtMpoW);
    TgGpuRecordValueForce("ExtMpoH",(long)d->ExtMpoH);
    TgGpuRecordValueForce("ExtMpoPitch",(long)d->ExtMpoPitch);
    TgGpuRecordValueForce("ExtMpoRot",(long)d->ExtMpoRot);
    TgGpuRecordValueForce("ExtPrimCalls",(long)d->ExtPrimCalls);
    TgGpuRecordValueForce("ExtPrimModeChange",(long)d->ExtPrimModeChange);
    TgGpuRecordValueForce("ExtPrimHasAlloc",(long)d->ExtPrimHasAlloc);
    TgGpuRecordValueForce("ExtPrimStage",(long)d->ExtPrimStage);
    TgGpuRecordValueForce("ExtPrimStatus",(long)d->ExtPrimStatus);
    TgGpuRecordValueForce("VsyncMpo2Count",(long)d->VsyncMpo2Count);
    TgGpuRecordValueForce("VsyncCrtcCount",(long)d->VsyncCrtcCount);
    TgGpuRecordValueForce("VsyncPidLast",(long)d->VsyncPidLast);
    TgGpuRecordValueForce("PanelPendingPidAtPark",(long)d->PanelPendingPidAtPark);
    TgGpuRecordValueForce("PanelDisplayedPidAtPark",(long)d->PanelDisplayedPidAtPark);
    TgGpuRecordValueForce("PreSelected",(long)d->PreSelected);
    TgGpuRecordValueForce("PrePublished",(long)d->PrePublished);
    TgGpuRecordValueForce("PreTrained",(long)d->PreTrained);
    TgGpuRecordValueForce("PreActiveMode",(long)d->PreActiveMode);
    TgGpuRecordValueForce("DockFailStep",(long)d->DockFailStep);
    TgGpuRecordValueForce("DockFailLinkErr",(long)d->DockFailLinkErr);
    TgGpuRecordValueForce("DockFailAuxErr",(long)d->DockFailAuxErr);
    TgGpuRecordValueForce("DockFailPhase",(long)d->DockFailPhase);
    TgGpuRecordValueForce("DockFailCrMask",(long)d->DockFailCrMask);
    TgGpuRecordValueForce("DockFailSinkPower",(long)d->DockFailSinkPower);
    TgGpuRecordValueForce("DockFailRate",(long)d->DockFailRate);
    TgGpuRecordValueForce("DockFailLanes",(long)d->DockFailLanes);
    TgGpuRecordValueForce("DockFailHpdReal",(long)d->DockFailHpdReal);
    TgGpuRecordValueForce("PollFailLinkErr",(long)d->PollFailLinkErr);
    TgGpuRecordValueForce("PollFailAuxErr",(long)d->PollFailAuxErr);
    TgGpuRecordValueForce("PollLinkFails",(long)d->PollLinkFails);
    TgGpuRecordValueForce("DockRetrainCount",(long)d->DockRetrainCount);
    TgGpuRecordValueForce("DockRetrainFails",(long)d->DockRetrainFails);
    TgGpuRecordValueForce("DockWarmRetry",(long)d->DockWarmRetry);
    TgGpuRecordValueForce("PubNotifyVBlank",(long)d->PubNotifyVBlank);
    TgGpuRecordValueForce("PubNotifyMpo",(long)d->PubNotifyMpo);
    TgGpuRecordValueForce("DockHpdLowMs",(long)d->DockHpdLowMs);
    TgGpuRecordValueForce("RetrainKeepValid",(long)d->RetrainKeepValid);
    TgGpuRecordValueForce("DockDpcd005",(long)d->DockDpcd005);
    TgGpuRecordValueForce("DockSinkCount",(long)d->DockSinkCount);
    TgGpuRecordValueForce("DockDfp0",(long)d->DockDfp0);
    TgGpuRecordValueForce("DockEvtIdx",(long)d->DockEvtIdx);
    {
        char name[16]="DockEvt0";
        for(ULONG i=0;i<RTL_NUMBER_OF(d->DockEvt);++i) {
            name[7]=(char)('0'+i);
            TgGpuRecordValueForce(name,(long)d->DockEvt[i]);
        }
    }
    {
        TG_GPU_ADAPTER *sa=d->Adapter;
        d->DispNz=sample_scan_pixels(sa,(LONG)(ULONG)d->Displayed.Address,&d->DispPix0);
        d->MpoNz=sample_scan_pixels(sa,d->MpoAddrLast,&d->MpoPix0);
        d->PendNz=sample_scan_pixels(sa,(LONG)(ULONG)d->Pending.Address,&d->PendPix0);
        TgGpuRecordValueForce("DispPix0",(long)d->DispPix0);
        TgGpuRecordValueForce("DispNz",(long)d->DispNz);
        TgGpuRecordValueForce("MpoPix0",(long)d->MpoPix0);
        TgGpuRecordValueForce("MpoNz",(long)d->MpoNz);
        TgGpuRecordValueForce("PendPix0",(long)d->PendPix0);
        TgGpuRecordValueForce("PendNz",(long)d->PendNz);
        if(d->Video.owned&&d->Video.io.read32) {
            uint32_t rv=0;
            d->RegFetch=d->Video.io.read32(d,false,0x402,&rv)?(LONG)rv:-1;
            d->Reg40=d->Video.io.read32(d,false,0x40,&rv)?(LONG)rv:-1;
            d->Reg41=d->Video.io.read32(d,false,0x41,&rv)?(LONG)rv:-1;
            d->RegVblank=d->Video.io.read32(d,false,0x37,&rv)?(LONG)rv:-1;
            d->RegSor16=d->Video.io.read32(d,true,0x16,&rv)?(LONG)rv:-1;
        } else {
            d->RegFetch=d->Reg40=d->Reg41=d->RegVblank=d->RegSor16=-1;
        }
        TgGpuRecordValueForce("RegFetch",(long)d->RegFetch);
        TgGpuRecordValueForce("Reg40",(long)d->Reg40);
        TgGpuRecordValueForce("Reg41",(long)d->Reg41);
        TgGpuRecordValueForce("RegVblank",(long)d->RegVblank);
        TgGpuRecordValueForce("RegSor16",(long)d->RegSor16);
    }
    trace_change(d,TR_DockDpCbCount,"DockDpCbCount",(long)d->DpCbCount);
    trace_change(d,TR_DockDpCbLastUp,"DockDpCbLastUp",(long)d->DpCbLastUp);
    { ULONGLONG t=KeQueryInterruptTime(),cb=d->DpCbTime;
      trace_change(d,TR_DockDpCbAgeMs,"DockDpCbAgeMs",cb&&t>cb?(long)((t-cb)/10000ULL):0); }
    if(d->Request) {
        d->LastStatus=complete_request(d,0);
        if(d->Request) {
            ULONGLONG t=KeQueryInterruptTime();
            if(d->ReqStartTime&&t>d->ReqStartTime&&t-d->ReqStartTime>=20000000ULL) {
                trace_change(d,TR_DockReqPendingOp,"DockReqPendingOp",(long)d->RequestInput.reg);
                trace_change(d,TR_DockReqPendingAddr,"DockReqPendingAddr",(long)d->RequestInput.address);
                d->ReqWaitMs=(ULONG)((t-d->ReqStartTime)/10000ULL);
                trace_change(d,TR_DockReqPendingMs,"DockReqPendingMs",(long)d->ReqWaitMs);
            }
            trace_change(d,TR_DockPollStage,"DockPollStage",1);
            return;
        }
        d->ReqStartTime=0;
        /* A timed-out operation never resumes ordinary setup. */
        cache_disconnected(d);d->FailedEpoch=TRUE;d->BlockedEpoch=d->Epoch;
    }
    if(d->FailedEpoch&&owned(d)) {
        d->LastStatus=retire(d);
        if(owned(d)) {
            d->RetireFails++;
            trace_change(d,TR_DockRetireStatus,"DockRetireStatus",(long)d->LastStatus);
            trace_change(d,TR_DockRetireFails,"DockRetireFails",(long)d->RetireFails);
            trace_change(d,TR_DockPollStage,"DockPollStage",2);
            return;
        }
        d->RetireFails=0;
    }
    d->LastStatus=files(d);trace_change(d,TR_DockFiles,"DockFiles",(long)d->LastStatus);
    if(d->LastStatus!=STATUS_SUCCESS){trace_change(d,TR_DockPollStage,"DockPollStage",3);return;}
    TG_DOCK_STATUS in={.Version=1};
    d->LastStatus=request(d,d->Battery,TG_DOCK_STATUS_IOCTL,&in,sizeof(in));
    trace_change(d,TR_DockBatteryStatus,"DockBatteryStatus",(long)d->LastStatus);
    if(d->Request){trace_change(d,TR_DockPollStage,"DockPollStage",4);return;}
    const TG_DOCK_STATUS *b=&d->BatteryReply;
    BOOLEAN valid=d->LastStatus==STATUS_SUCCESS&&b->Version==1&&b->Board==d->Adapter->Resources.DockBoard&&
        !b->Reserved&&(b->Flags&3)==3&&b->SampleAgeMs<=2000&&
        (b->Lanes==1||b->Lanes==2||(b->Lanes==4&&b->Board==TG_DP_AULA));
    trace_change(d,TR_DockDpUp,"DockDpUp",d->DpUp?1:0);
    trace_change(d,TR_DockDpFlags,"DockDpFlags",(long)b->Flags);
    trace_change(d,TR_DockDpEpoch,"DockDpEpoch",(long)b->Epoch);
    trace_change(d,TR_DockKmdEpoch,"DockKmdEpoch",(long)d->Epoch);
    trace_change(d,TR_DockBatteryValid,"DockBatteryValid",valid?1:0);
    trace_change(d,TR_DockBatteryLanes,"DockBatteryLanes",(long)b->Lanes);
    trace_change(d,TR_DockProvider,"DockProvider",(d->Provider!=NULL)?1:0);
    trace_change(d,TR_DockCallbackMode,"DockCallbackMode",d->CallbackMode?1:0);
    if(!valid||b->Epoch!=d->Epoch||b->Lanes!=d->Lanes) {
        cache_disconnected(d);d->LastStatus=retire(d);
        if(owned(d)){trace_change(d,TR_DockPollStage,"DockPollStage",2);return;}
        if(!valid) {
            d->FailedEpoch=FALSE;
            if(!d->Aux.ready) {
                if(d->Battery){ObfDereferenceObject(d->Battery);d->Battery=NULL;}
                trace_change(d,TR_DockPollStage,"DockPollStage",5);
                return;
            }
            /* F13.1: keep probing HPD through the already-open AUX even when
             * the callback has not reported DpUp. */
            trace_change(d,TR_DockInvalidHpdPoll,"DockStatusInvalidHpdPoll",1);
        } else {
            d->Epoch=b->Epoch;d->Lanes=b->Lanes;d->FailedEpoch=FALSE;
        }
    }
    if(d->FailedEpoch&&d->BlockedEpoch==d->Epoch){trace_change(d,TR_DockPollStage,"DockPollStage",6);return;}

    /* 39.14: dock presence does not depend on monitor HPD. Provider+claim or
     * DpAltUp (switchbattery Flags=3) or valid battery status is enough. */
    TgGpuRecordValue("DockOnline",TgGpuDockOnline(d->Adapter)?1:0);
    if(!d->Aux.ready) {
        d->LastStatus=open_port(d);TgGpuRecordValue("DockOpenStatus",(long)d->LastStatus);
        if(d->LastStatus!=STATUS_SUCCESS) {
            if(!TgGpuDockOnline(d->Adapter)) {
                trace_change(d,TR_DockPollStage,"DockPollStage",7);
                goto failed;
            }
            /* HPD/DP_ENABLE/AUX failure with an online dock: expose target1
             * with fixed fallback modes, keep HpdProbed=0 so request()'s
             * !HpdProbed gate retries open_port, and retry next poll. */
            TgGpuRecordValue("DockModeFallback",1);
            TgGpuRecordValue("DockEdidResult",(long)STATUS_IO_DEVICE_ERROR);
            trace_change(d,TR_DockHpdProbed,"DockHpdProbed",d->HpdProbed?1:0);
            trace_change(d,TR_DockConnected,"DockConnected",TgGpuDockConnected(d->Adapter)?1:0);
            trace_change(d,TR_DockModes,"DockModes",(long)TgGpuDockModes(d->Adapter));
            trace_change(d,TR_DockPollStage,"DockPollStage",9);
            return;
        }
    }
    /* 39.10 K8: HPD_CONFIG was just written; do not trust a single low read.
     * 39.14: a low HPD (monitor asleep/no input) or HPD read timeout is normal
     * and must not fail/disconnect the dock path. */
    bool hpd=false; BOOLEAN hpd_ok=TRUE;
    for(ULONG i=0;i<3;i++) {
        if(tg_dpaux_hpd(&d->Aux,&hpd)!=TG_AUX_OK) { hpd_ok=FALSE; break; }
        if(hpd)break;
        if(i<2)delay_us(d,10000);
    }
    if(!hpd_ok) TgGpuRecordValue("DockHpdReadFail",1);
    trace_change(d,TR_DockHpd,"DockHpd",hpd?1:0);
    trace_change(d,TR_DockAuxReady,"DockAuxReady",d->Aux.ready?1:0);
    d->DockHpd=hpd?1:0;d->HpdProbed=TRUE;
    d->HpdProbeTime=KeQueryInterruptTime();
    if(hpd) d->HpdReprobeInterval=50000000ULL;
    else if(d->HpdReprobeInterval<50000000ULL) d->HpdReprobeInterval=50000000ULL;
    else if(d->HpdReprobeInterval<300000000ULL) {
        d->HpdReprobeInterval*=2;
        if(d->HpdReprobeInterval>300000000ULL)d->HpdReprobeInterval=300000000ULL;
    }
    /* 39.30 P2-i: HPD low is normal for a sleeping monitor, but it must not
     * erase link failure history (a dead link would otherwise never reach the
     * retrain threshold). */
    /* 39.30 F3: HPD low alone cannot distinguish a sleeping monitor from a
     * real unplug. Keep the target for a bounded grace period (> T4's 30 s)
     * and then retire/report disconnect so a physical unplug is not silent. */
    if(hpd) {
        d->HpdLowSince=0;
        d->DockHpdLowMs=0;
    } else if(d->Selected&&(d->Published||d->DockRetrainFails>0||d->PollLinkFails>0)) {
        const ULONGLONG now=KeQueryInterruptTime();
        if(!d->HpdLowSince)d->HpdLowSince=now;
        d->DockHpdLowMs=(LONG)((now-d->HpdLowSince)/10000ULL);
        if(d->DockHpdLowMs>45000) {
            d->LastStatus=STATUS_IO_DEVICE_ERROR;
            goto failed;
        }
    } else {
        d->HpdLowSince=0;
        d->DockHpdLowMs=0;
    }
    if(!d->Connected) {
        if(d->Aux.ready) {
            TgGpuRecordValue("DockEdidResult",(long)STATUS_IO_DEVICE_ERROR);
            d->LastStatus=discover(d);
            if(d->LastStatus!=STATUS_SUCCESS) {
                TgGpuRecordValue("DockEdidResult",(long)d->LastStatus);
                if(!TgGpuDockOnline(d->Adapter)) {
                    trace_change(d,TR_DockPollStage,"DockPollStage",10);
                    goto failed;
                }
                /* No EDID (monitor asleep/no HPD): fallback 720p/1080p; keep
                 * target1 connected and retry EDID on later polls. */
                TgGpuRecordValue("DockModeFallback",1);
            } else {
                TgGpuRecordValue("DockModeFallback",0);
            }
        } else if(TgGpuDockOnline(d->Adapter)) {
            TgGpuRecordValue("DockEdidResult",(long)STATUS_IO_DEVICE_ERROR);
            TgGpuRecordValue("DockModeFallback",1);
        } else {
            trace_change(d,TR_DockPollStage,"DockPollStage",10);
            goto failed;
        }
    }
    trace_change(d,TR_DockConnected,"DockConnected",TgGpuDockConnected(d->Adapter)?1:0);trace_change(d,TR_DockModes,"DockModes",(long)TgGpuDockModes(d->Adapter));
    trace_change(d,TR_DockLinkTrained,"DockLinkTrained",d->Link.trained?1:0);
    trace_change(d,TR_DockSelected,"DockSelected",d->Selected?1:0);
    trace_change(d,TR_DockNotified,"DockNotified",d->Notified?1:0);
    /* 39.30 P2-g: once published+selected, a lost link is retrained in place
     * (without dropping Selected/Published or reporting a phantom disconnect)
     * while HPD is high. Only after 5 consecutive failed retrain attempts do
     * we fall through to the failure path and let the OS revert. */
    if(d->Selected&&(d->Published||d->DockRetrainFails>0||d->PollLinkFails>0)) {
        BOOLEAN bad=!d->Link.trained||!d->Published||d->DockRetrainFails>0;
        enum tg_dp_link_result lr=TG_DP_OK;
        if(!bad) {
            lr=tg_dp_link_step(&d->Link);
            trace_change(d,TR_DockLinkStep,"DockLinkStep",(long)lr);
            bad=(lr!=TG_DP_OK);
        }
        if(bad) {
            d->PollFailLinkErr=(LONG)d->Link.error;
            d->PollFailAuxErr=(LONG)d->Link.aux_error;
            d->PollLinkFails++;
            trace_change(d,TR_DockLinkStep,"DockLinkStep",(long)lr);
            dock_event(d,6);
            const ULONGLONG now=KeQueryInterruptTime();
            if(hpd&&(!d->RetrainAfter||now>=d->RetrainAfter)) {
                NTSTATUS rs=dock_retrain(d);
                d->DockRetrainCount++;
                if(rs==STATUS_SUCCESS) {
                    d->DockRetrainFails=0;d->RetrainAfter=0;d->PollLinkFails=0;
                    d->DockLinkStage=0;d->DockWarmRetry=0;d->RetrainKeepValid=0;
                    dock_event(d,13);
                } else {
                    d->DockRetrainFails++;
                    ULONG shift=d->DockRetrainFails>1?(d->DockRetrainFails-1):0;
                    if(shift>5)shift=5;
                    ULONGLONG backoff=2500000ULL<<shift;
                    if(backoff>50000000ULL)backoff=50000000ULL;
                    d->RetrainAfter=now+backoff;
                    d->DockLinkStage=1;
                    dock_event(d,14);
                }
            }
            if(d->DockRetrainFails<5) {
                d->LastStatus=STATUS_IO_DEVICE_ERROR;
                trace_change(d,TR_DockPollStage,"DockPollStage",9);
                return;
            }
            d->LastStatus=STATUS_IO_DEVICE_ERROR;
            goto failed;
        }
        d->RetrainAfter=0;
        d->DockRetrainFails=0;
        d->PollLinkFails=0;
        d->DockLinkStage=0;
        d->DockWarmRetry=0;
        d->RetrainKeepValid=0;
    }
    trace_change(d,TR_DockPollStage,"DockPollStage",9);
    return;
failed:
    trace_change(d,TR_DockPollStage,"DockPollStage",10);
    trace_change(d,TR_DockLastStatus,"DockLastStatus",(long)d->LastStatus);
    d->DockLinkPollFailures++;
    d->DockLinkStage=1;
    d->DockFailDesiredMode=(long)d->DesiredMode;
    d->DockFailActiveMode=(long)d->ActiveMode;
    d->DockFailPublished=d->Published?1:0;
    d->DockFailSelected=d->Selected?1:0;
    d->DockFailTrained=d->Link.trained?1:0;
    d->DockFailHpd=TgGpuDockConnected(d->Adapter)?1:0;
    d->DockFailEdid=TgGpuDockModes(d->Adapter)>0?1:0;
    TgGpuRecordValue("DockLinkStage",1);
    TgGpuRecordValue("DockFailDesiredMode",d->DockFailDesiredMode);
    TgGpuRecordValue("DockFailActiveMode",d->DockFailActiveMode);
    TgGpuRecordValue("DockFailPublished",d->DockFailPublished);
    TgGpuRecordValue("DockFailSelected",d->DockFailSelected);
    TgGpuRecordValue("DockFailTrained",d->DockFailTrained);
    TgGpuRecordValue("DockFailHpd",d->DockFailHpd);
    TgGpuRecordValue("DockFailEdid",d->DockFailEdid);
    /* 39.30: poll failures are tracked separately from SetTarget's retry
     * backoff (LinkFailures). The in-place retrain above has already used its
     * 5-attempt budget before we get here. */
    cache_disconnected(d);
    d->FailedEpoch=TRUE;d->BlockedEpoch=d->Epoch;
    dock_event(d,7);
    (VOID)retire(d);
}

static VOID NTAPI dock_thread(PVOID context)
{
    TG_GPU_DOCK *d=context;
    /* A completed suspend/reset retired the old link. If Windows had seen it
     * connected, report the retired state before rediscovery/reconfiguration. */
    notify(d);
    ULONG polls=0;
    for(;;) {
        NTSTATUS s=lock(&d->Gate);BOOLEAN done=FALSE;
        if(s==STATUS_SUCCESS) {
            if(InterlockedCompareExchange(&d->Stopping,0,0)) {
                cache_disconnected(d);d->LastStatus=retire(d);
                done=!owned(d);
                if(done)close_files(d);
            } else {
                poll_port(d);
                polls++;
                if((polls%40)==0)
                    trace_change(d,TR_DockPollCount,"DockPollCount",(long)polls);
            }
            unlock(&d->Gate);
        } else {
            trace_change(d,TR_DockGateFails,"DockGateFails",
                (long)InterlockedIncrement(&d->GateFails));
        }
        if(done)break;
        notify(d);
        /* 39.30 P2-h: notify() is now the single source of connected
         * indications. No extra "reconnected" indication is synthesized after
         * a silent cache_disconnected. */
        LARGE_INTEGER interval={.QuadPart=-2500000};
        (VOID)KeWaitForSingleObject(&d->Wake,Executive,KernelMode,FALSE,&interval);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
NTSTATUS TgGpuDockStart(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    TgGpuRecordValue("KmdCanaryDockStart",3930);
    if(!d->Initialized||!a->Resources.DockAvailable||!a->Panel.Dc.owned||
       !a->Engine.Dxgk.DxgkCbIndicateChildStatus)return STATUS_NOT_SUPPORTED;
    NTSTATUS s=lock(&d->LifeGate);if(s!=STATUS_SUCCESS)return s;
    if(d->Thread) {s=STATUS_DEVICE_BUSY;goto done;}
    if(owned(d)){s=STATUS_INVALID_DEVICE_STATE;goto done;}
    d->Target=a->Panel.Boot.TargetId==0?1:0;d->FailedEpoch=FALSE;
    d->DesiredMode=0;d->LinkFailures=0;d->LinkRetryAfter=0;
    d->ConnectIndicated=FALSE;d->ChildIndicatedCount=0;d->QChildStatusCalls=0;d->ActiveSource=0;d->VisSource0=TRUE;d->VisSource1=TRUE;d->DockFlipCalls=0;d->PrimCalls=d->MpoCalls=d->FlipEnterCalls=d->FlipToDockCalls=0;d->DockFlipReapplyCalls=d->DockVideoQueueCalls=d->DockVblankAckCount=0;d->FlipOrigin=0;d->MpoCapsCalls=0;d->CheckMpoCalls=0;d->PresentCalls=0;d->FlipTrIrql=d->FlipTrWait=d->FlipTrPhase=d->FlipTrSync=d->FlipTrVisOut=d->FlipTrLast=0;d->VideoQueueLast=0;d->LastLatchedAddr=0;d->LastLatchedVisible=0;d->PrimResultLast=0;d->PrimAddrLast=0;d->MpoResultLast=0;d->MpoPlaneLast=0;d->MpoEnabledLast=0;d->MpoNativeRejectLast=0;d->MpoFallbackLast=0;d->MpoAddrLast=0;d->PresentResultLast=0;d->PresentBltLast=0;d->PresentWindowLast=0;d->PresentFlipMode=0;d->PresentFlipHandled=0;d->PresentFlipAddr=0;d->PresentFlipResult=0;d->PresentFlipAfterCopy=0;d->PresentDstAddr=0;d->PresentSrcAddr=0;d->PresentDstPitch=0;d->MpoExternalCalls=0;d->MpoPlane1Calls=0;d->MpoEnabled1Calls=0;d->PresentDstScanAddr=0;d->PresentDstScanPitch=0;d->PresentDstResolveFallback=0;d->PresentDstAllocSeg=0;d->PresentDstAllocOff=0;d->PresentDstAllocBytes=0;d->PresentDstAllocWidth=0;d->PresentDstAllocHeight=0;d->PresentDstAllocPitch=0;d->PresentDstAllocFormat=0;d->PresentDstGetStatus=0;d->PresentDstResolveStatus=0;d->PresentShadowToPrimary=0;d->PresentCopySrc=0;d->PresentCopyDst=0;d->PresentCopyStatus=0;d->DstFormat=0;d->DisplayedFormat=0;d->MpoFormatLast=0;d->MpoPitchLast=0;d->PFModeRead=0;d->PFAction=0;d->PresentCopyPitch=0;d->PresentCopyFormat=0;d->PresentSource=0;d->PresentGdi=0;d->PresentPid=0;d->PresentSource0Calls=0;d->PresentSource1Calls=0;d->PresentExternalCalls=0;d->DockLinkStage=0;d->DockFailDesiredMode=0;d->DockFailActiveMode=0;d->DockFailPublished=0;d->DockFailSelected=0;d->DockFailTrained=0;d->DockFailHpd=0;d->DockFailEdid=0;d->DockKeepFrame=0;d->DockKeepFrameResult=0;d->DockLinkPollFailures=0;d->PresentFlipDeferred=0;d->PresentCopyDone=0;d->PresentFlipPending=0;d->PresentFlipPitch=0;d->PresentFlipTries=0;d->PresentCopyDoneTrace=0;d->PresentFlipDeferredTrace=0;d->VideoReady=0;d->VideoModeW=0;d->VideoModeH=0;d->VideoPitch=0;d->VideoAddrLow=0;d->PresentFlipDue=0;d->EnumSawTarget1=d->EnumSawExternal=d->EnumPathsMax=d->EnumCount=0;d->IsSupExtCount=d->IsSupExtResult1=0;d->ValidateSeen=d->CommitSeen=d->SetTimingsSeen=d->SetTargetSeen=0;d->ValidateResultLast=0;
    d->DockHpd=0;d->HpdProbed=0;
    d->HpdProbeTime=0;d->HpdReprobeInterval=50000000ULL;
    d->DpCbCount=0;d->DpCbLastUp=0;d->DpCbTime=0;d->ReqStartTime=0;
    d->RetireFails=0;d->GateFails=0;
    reset_3930_stats(d);
    d->Reported=TRUE;InterlockedExchange(&d->Stopping,FALSE);
    d->ProviderRejected=FALSE;d->ProviderQueryFailures=0;d->RailClaimed=FALSE;
    { KIRQL irql;KeAcquireSpinLock(&d->DpLock,&irql);
      d->DpUp=0;d->DpStatus=0;d->DpTime=0;d->DpRetryTime=0;d->DpEpoch++;
      KeReleaseSpinLock(&d->DpLock,irql); }
    OBJECT_ATTRIBUTES oa;InitializeObjectAttributes(&oa,NULL,OBJ_KERNEL_HANDLE,NULL,NULL);
    s=PsCreateSystemThread(&d->Thread,THREAD_ALL_ACCESS,&oa,NULL,NULL,dock_thread,d);
    if(s!=STATUS_SUCCESS){d->Thread=NULL;InterlockedExchange(&d->Stopping,TRUE);d->Reported=FALSE;}
done:unlock(&d->LifeGate);return s;
}
NTSTATUS TgGpuDockStop(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;if(!d->Initialized)return STATUS_SUCCESS;
    InterlockedExchange(&d->Stopping,TRUE);
    KeSetEvent(&d->Wake,IO_NO_INCREMENT,FALSE);
    NTSTATUS s=lock(&d->LifeGate);if(s!=STATUS_SUCCESS)return s;
    if(d->Thread) {
        LARGE_INTEGER timeout={.QuadPart=-10000000};
        s=ZwWaitForSingleObject(d->Thread,FALSE,&timeout);
        if(s==STATUS_SUCCESS){s=ZwClose(d->Thread);if(s==STATUS_SUCCESS)d->Thread=NULL;}
        else if(s==STATUS_TIMEOUT)s=STATUS_IO_TIMEOUT;
    } else s=owned(d)?STATUS_DEVICE_BUSY:STATUS_SUCCESS;
    unlock(&d->LifeGate);return s;
}
BOOLEAN TgGpuDockTarget(const TG_GPU_ADAPTER *a,ULONG uid)
{return a->Dock.Reported&&uid==a->Dock.Target;}
/* 39.14: dock presence without monitor HPD/EDID. */
/* 39.17 B1: only external evidence. d->DpUp/d->DpTime come from switchbattery's
 * DpAlt callback (not the KMD-synthesized callback-mode Flags=3 reply), and
 * d->DockHpd is the real AUX HPD; d->Connected means EDID was read. The old
 * Provider&&RailClaimed (self-claimed rail) and BatteryReply Flags=3
 * (KMD-synthesized) proofs are deliberately NOT used. */
static BOOLEAN dp_up_fresh(TG_GPU_DOCK *d)
{
    KIRQL irql;BOOLEAN up;ULONGLONG now=KeQueryInterruptTime();
    KeAcquireSpinLock(&d->DpLock,&irql);
    up=d->DpUp&&d->DpTime&&now>=d->DpTime&&now-d->DpTime<=70000000ULL;
    KeReleaseSpinLock(&d->DpLock,irql);
    return up;
}
BOOLEAN TgGpuDockOnline(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    if(!d->Initialized||!a->Resources.DockAvailable||!d->Reported||
       !a->Panel.ChildReported||!d->Target)return FALSE;
    if(dp_up_fresh(d))return TRUE;      /* switchbattery DP Alt configured, <=7 s */
    if(d->DockHpd)return TRUE;          /* real AUX HPD latched high */
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);
    BOOLEAN c=d->Connected;             /* EDID read */
    KeReleaseSpinLock(&d->CacheLock,irql);
    return c;
}
/* 39.22: short (<=300 ms) wait for online only, used by StartDevice before
 * QueryChildRelations. No dock: immediate. Different from the removed 3 s
 * 39.15 wait: no Connected requirement and no child-count change. */
ULONG TgGpuDockWaitOnline(TG_GPU_ADAPTER *a, ULONG timeout_ms)
{
    TG_GPU_DOCK *d=&a->Dock;
    ULONG result=3;
    ULONGLONG t0;
    if(!a->Resources.DockAvailable||!d->Reported) {
        TgGpuRecordValue("DockWaitMs",0);
        TgGpuRecordValue("DockWaitResult",2);
        TgGpuRecordValue("DockWaitOnline",TgGpuDockOnline(a)?1:0);
        return 2;
    }
    if(!d->Thread) {
        TgGpuRecordValue("DockWaitMs",0);
        TgGpuRecordValue("DockWaitResult",3);
        TgGpuRecordValue("DockWaitOnline",TgGpuDockOnline(a)?1:0);
        return 3;
    }
    t0=KeQueryInterruptTime();
    for(;;) {
        if(TgGpuDockOnline(a)){result=0;break;}
        ULONGLONG now=KeQueryInterruptTime();
        ULONG elapsed=(ULONG)((now-t0)/10000ULL);
        if(elapsed>=timeout_ms){result=1;break;}
        if(InterlockedCompareExchange(&d->Stopping,0,0)){result=3;break;}
        LARGE_INTEGER interval={.QuadPart=-500000};
        (VOID)KeDelayExecutionThread(KernelMode,FALSE,&interval);
    }
    TgGpuRecordValue("DockWaitMs",(long)((KeQueryInterruptTime()-t0)/10000ULL));
    TgGpuRecordValue("DockWaitResult",(long)result);
    TgGpuRecordValue("DockWaitOnline",TgGpuDockOnline(a)?1:0);
    return result;
}

ULONG TgGpuDockModes(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;if(!d->Initialized)return 0;
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);ULONG mask=d->Connected?d->ModeMask:0;
    KeReleaseSpinLock(&d->CacheLock,irql);
    /* 39.14: no EDID/HPD (monitor asleep) but dock online -> fixed 720p/1080p. */
    if(!mask&&TgGpuDockOnline(a))mask=3;
    return mask;
}
BOOLEAN TgGpuDockConnected(TG_GPU_ADAPTER *a)
{return TgGpuDockModes(a)!=0;}

/* 39.15: bounded, PASSIVE wait for the dock thread to reach online/connected.
 * Called from StartDevice after TgGpuDockStart and before returning children,
 * so the OS's first QueryChildRelations sees target1 as present/connected.
 * Result: 0=connected/online, 1=timeout, 2=no dock, 3=other (thread stopped). */
ULONG TgGpuDockWaitReady(TG_GPU_ADAPTER *a, ULONG timeout_ms)
{
    TG_GPU_DOCK *d=&a->Dock;
    ULONG result=3;
    ULONGLONG t0;
    if(!a->Resources.DockAvailable||!d->Reported) {
        TgGpuRecordValue("StartDockWaitMs",0);
        TgGpuRecordValue("StartDockWaitResult",2);
        TgGpuRecordValue("StartDockWaitOnline",TgGpuDockOnline(a)?1:0);
        TgGpuRecordValue("StartDockWaitConnected",TgGpuDockConnected(a)?1:0);
        return 2;
    }
    if(!d->Thread) {
        TgGpuRecordValue("StartDockWaitMs",0);
        TgGpuRecordValue("StartDockWaitResult",3);
        TgGpuRecordValue("StartDockWaitOnline",TgGpuDockOnline(a)?1:0);
        TgGpuRecordValue("StartDockWaitConnected",TgGpuDockConnected(a)?1:0);
        return 3;
    }
    t0=KeQueryInterruptTime();
    for(;;) {
        if(TgGpuDockConnected(a)||TgGpuDockOnline(a)) { result=0; break; }
        ULONGLONG now=KeQueryInterruptTime();
        ULONG elapsed=(ULONG)((now-t0)/10000ULL);
        if(elapsed>=timeout_ms) { result=1; break; }
        if(InterlockedCompareExchange(&d->Stopping,0,0)) { result=3; break; }
        LARGE_INTEGER interval={.QuadPart=-500000}; /* 50 ms; PASSIVE */
        (VOID)KeDelayExecutionThread(KernelMode,FALSE,&interval);
    }
    TgGpuRecordValue("StartDockWaitMs",(long)((KeQueryInterruptTime()-t0)/10000ULL));
    TgGpuRecordValue("StartDockWaitResult",(long)result);
    TgGpuRecordValue("StartDockWaitOnline",TgGpuDockOnline(a)?1:0);
    TgGpuRecordValue("StartDockWaitConnected",TgGpuDockConnected(a)?1:0);
    return result;
}
NTSTATUS TgGpuDockDescriptor(TG_GPU_ADAPTER *a,PDXGK_DEVICE_DESCRIPTOR descriptor)
{
    TG_GPU_DOCK *d=&a->Dock;KIRQL irql;
    if(!descriptor||!descriptor->DescriptorBuffer)return STATUS_INVALID_PARAMETER;
    KeAcquireSpinLock(&d->CacheLock,&irql);
    NTSTATUS s=STATUS_MONITOR_NO_DESCRIPTOR;
    if(d->Connected) {
        if(descriptor->DescriptorOffset>=d->EdidBytes)s=STATUS_MONITOR_NO_MORE_DESCRIPTOR_DATA;
        else if(descriptor->DescriptorLength>d->EdidBytes-descriptor->DescriptorOffset)s=STATUS_BUFFER_TOO_SMALL;
        else {RtlCopyMemory(descriptor->DescriptorBuffer,d->Edid+descriptor->DescriptorOffset,descriptor->DescriptorLength);s=STATUS_SUCCESS;}
    }
    KeReleaseSpinLock(&d->CacheLock,irql);return s;
}

static BOOLEAN publish(PVOID context)
{
    DOCK_INTERRUPT_ACTION *x=context;TG_GPU_DOCK *d=x->Dock;
    d->PubNotifyVBlank=d->Adapter->Panel.NotifyVBlank?1:0;
    d->PubNotifyMpo=d->Adapter->Panel.NotifyMpoVBlank?1:0;
    d->Pending=(TG_DOCK_FLIP){0};d->Displayed=(TG_DOCK_FLIP){0};
    /* Retain ISR access even if a partial enable cannot yet be undone. */
    InterlockedExchange(&d->Published,TRUE);
    TgGpuRecordValue("DockPublished",1);
    x->Status=STATUS_IO_DEVICE_ERROR;
    if(!tg_dp_video_vblank(&d->Video,!d->Stopping&&
        (d->Adapter->Panel.NotifyVBlank||d->Adapter->Panel.NotifyMpoVBlank)))return TRUE;
    tg_t214_dc_set_vblank(&d->Adapter->Panel.Dc,false);
    InterlockedExchange(&d->Selected,TRUE);x->Status=STATUS_SUCCESS;dock_event(d,11);return TRUE;
}
static BOOLEAN select_panel(PVOID context)
{
    TG_GPU_DOCK *d=context;InterlockedExchange(&d->Selected,FALSE);
    TG_GPU_PANEL *panel=&d->Adapter->Panel;
    tg_t214_dc_set_vblank(&panel->Dc,!panel->Stopping&&(panel->NotifyVBlank||panel->NotifyMpoVBlank));
    return TRUE;
}
/* 39.30 P2-g: SOR -> DP link -> video -> publish, shared by SetTarget and
 * in-place retrain. The caller owns d->Gate and has already stopped the old
 * video; fail_step identifies 1=SOR, 2=link, 3=video, 4=publish. */
static NTSTATUS dock_bringup(TG_GPU_DOCK *d, ULONG mode, int *fail_step)
{
    TG_GPU_ADAPTER *a=d->Adapter;
    if(fail_step)*fail_step=0;
    const struct tg_sor_io sor={d,sor_read,sor_write,pad,spread,macro,now_us,delay_us,cancelled};
    if(!d->Sor.ready&&tg_sor_open(&d->Sor,&sor,a->Resources.DockBoard)!=TG_SOR_OK) {
        if(fail_step)*fail_step=1;
        return STATUS_IO_DEVICE_ERROR;
    }
    const struct tg_dp_link_io link={d,link_config,link_pattern,link_drive,now_us,delay_us,cancelled};
    enum tg_dp_link_result r=TG_DP_INVALID;
    for(unsigned attempt=0;attempt<2;++attempt) {
        r=tg_dp_link_begin(&d->Link,&d->Aux,&link,a->Resources.DockBoard,d->Lanes,tg_dp_mode(mode)->pixel_khz);
        while(r==TG_DP_WAIT) {
            uint64_t now=now_us(d);
            if(d->Link.due>now)delay_us(d,(ULONG)(d->Link.due-now));
            r=tg_dp_link_step(&d->Link);
        }
        if(r==TG_DP_OK)break;
        if(attempt==0&&(r==TG_DP_AUX_ERROR||r==TG_DP_TRAINING_FAILED||r==TG_DP_BAD_PEER)) {
            d->DockWarmRetry=1;
            (VOID)tg_dp_link_stop(&d->Link);
            delay_us(d,200000);
            continue;
        }
        break;
    }
    if(r!=TG_DP_OK) {
        if(fail_step)*fail_step=2;
        return STATUS_IO_DEVICE_ERROR;
    }
    const struct tg_dp_video_io video={d,video_read,video_write,now_us,delay_us,cancelled};
    if(tg_dp_video_start(&d->Video,&video,mode,d->Link.rate,d->Link.lanes,d->Link.enhanced)!=TG_DP_VIDEO_OK) {
        if(fail_step)*fail_step=3;
        return STATUS_IO_DEVICE_ERROR;
    }
    d->ActiveMode=mode;DOCK_INTERRUPT_ACTION publication={d,STATUS_UNSUCCESSFUL};
    NTSTATUS s=TgGpuPanelSynchronize(a,publish,&publication);
    if(s==STATUS_SUCCESS)s=publication.Status;
    if(s!=STATUS_SUCCESS) {
        if(fail_step)*fail_step=4;
        return s;
    }
    return STATUS_SUCCESS;
}
/* In-place link retrain while Selected/Published stay true. Only the OS's
 * last displayed address is replayed; no synthetic/old internal surface. */
static NTSTATUS dock_retrain(TG_GPU_DOCK *d)
{
    if(!d->Selected)return STATUS_DEVICE_NOT_READY;
    /* 39.30 F1: after a failed attempt Published may be FALSE and ActiveMode
     * cleared by unpublish/stop_video. DesiredMode and RetrainKeep persist so
     * the next poll can retry without losing the OS's last frame. */
    const ULONG mode=d->ActiveMode?d->ActiveMode:d->DesiredMode;
    if(!mode)return STATUS_DEVICE_NOT_READY;
    if(!d->RetrainKeepValid) {
        d->RetrainKeep=d->Displayed;
        d->RetrainKeepValid=1;
    }
    const TG_DOCK_FLIP keep=d->RetrainKeep;
    int fail_step=0;
    NTSTATUS s=STATUS_SUCCESS;
    if(d->Published||d->Video.owned||d->ActiveMode) {
        d->Retiring=TRUE;
        s=stop_video(d);
        d->Retiring=FALSE;
    }
    if(s==STATUS_SUCCESS)s=dock_bringup(d,mode,&fail_step);
    if(s!=STATUS_SUCCESS) {
        /* Roll back any partial publish before returning; otherwise the next
         * poll would see Published&&trained and never retry (F1). */
        if(d->Published||d->Video.owned||d->ActiveMode) {
            d->Retiring=TRUE;
            (VOID)stop_video(d);
            d->Retiring=FALSE;
        }
        d->DockFailStep=fail_step;
        d->DockFailLinkErr=(LONG)d->Link.error;
        d->DockFailAuxErr=(LONG)d->Link.aux_error;
        d->DockFailPhase=(LONG)d->Link.phase;
        d->DockFailCrMask=(LONG)d->Link.cr_mask;
        d->DockFailSinkPower=(LONG)d->Link.sink_power;
        d->DockFailRate=(LONG)d->Link.rate;
        d->DockFailLanes=(LONG)d->Link.lanes;
        {
            bool h=false;
            d->DockFailHpdReal=(d->Aux.ready&&tg_dpaux_hpd(&d->Aux,&h)==TG_AUX_OK)?(h?1:0):-1;
        }
        d->DockFailHpd=d->DockFailHpdReal;
        d->DockFailEdid=(d->EdidBytes!=0)?1:0;
        return s;
    }
    d->DockLinkStage=0;
    d->DockFailStep=d->DockFailLinkErr=d->DockFailAuxErr=d->DockFailPhase=0;
    d->DockFailCrMask=d->DockFailSinkPower=d->DockFailRate=d->DockFailLanes=0;
    d->DockFailHpdReal=0;d->DockFailHpd=0;d->DockFailEdid=0;
    d->RetrainKeepValid=0;
    d->RetrainKeep=(TG_DOCK_FLIP){0};
    if(keep.Address)(VOID)TgGpuDockFlip(d->Adapter,&keep,FALSE);
    return STATUS_SUCCESS;
}
NTSTATUS TgGpuDockSetTarget(TG_GPU_ADAPTER *a,ULONG target,ULONG mode,BOOLEAN active,ULONG source)
{
    TgGpuRecordValue("DockSetTargetActive",active?1:0);TgGpuRecordValue("DockSetTargetMode",(long)mode);
    TgGpuRecordValue("DockSetTargetTarget",(long)target);
    TgGpuRecordValue("DockSetTargetSource",(long)source);
    InterlockedExchange(&a->Dock.SetTargetSeen,1);TgGpuRecordValue("SetTargetSeen",1);
    TG_GPU_DOCK *d=&a->Dock;
    trace_change(d,TR_CanarySetTarget,"KmdCanarySetTarget",3930);
    d->PreSelected=d->Selected?1:0;
    d->PrePublished=d->Published?1:0;
    d->PreTrained=d->Link.trained?1:0;
    d->PreActiveMode=(LONG)d->ActiveMode;
    int fail_step=0;
    BOOLEAN external=TgGpuDockTarget(a,target);
    if(external&&active)dock_event(d,1);
    TgGpuRecordValue("DockSetTargetExternal",external?1:0);
    TgGpuRecordValue("B15Target0",(!external&&active&&target==a->Panel.Boot.TargetId)?1:0);
    if(external&&active&&mode==0) {
        ULONG m=TgGpuDockModes(a);
        if(m) { mode=(m&2)?2:((m&1)?1:0); TgGpuRecordValue("DockSetTargetMappedMode",(long)mode); }
    }
    if(!external&&target!=a->Panel.Boot.TargetId)return STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_TARGET;
    if(external&&active&&d->LinkRetryAfter&&now_us(d)<d->LinkRetryAfter) {
        TgGpuRecordValue("DockLinkBackoff",1);
        TgGpuRecordValue("DockSetTargetResult",(long)STATUS_DEVICE_NOT_READY);
        return STATUS_DEVICE_NOT_READY;
    }
    /* 39.17 B15: activating internal target0 must always be allowed even if
     * PanelHidden was set while external was active. */
    if(!d->Reported)return external?STATUS_DEVICE_NOT_READY:TgGpuPanelSetTargetActive(a,active);
    NTSTATUS s=lock(&d->Gate);if(s!=STATUS_SUCCESS)return s;
    if(external&&active&&!d->Aux.ready) {
        NTSTATUS os=open_port(d);TgGpuRecordValue("DockSetTargetOpenStatus",(long)os);
        if(os!=STATUS_SUCCESS){s=STATUS_DEVICE_NOT_READY;goto done;}
    }
    if(!active&&external!=(d->Selected!=FALSE)) {
        s=external?STATUS_SUCCESS:TgGpuPanelSetTargetActive(a,FALSE);goto done;
    }
    if(!external&&active) {
        /* 39.17 B15: OS/driver wants the internal panel back (PC screen only /
         * Clone revert). Always allow: stop external video, unselect dock,
         * select panel, activate t0, clear PanelHidden/PanelRestorePending. */
        d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;
        if(s==STATUS_SUCCESS) {
            InterlockedExchange(&d->Selected,FALSE);
            s=TgGpuPanelSynchronize(a,select_panel,d);
            if(s==STATUS_SUCCESS)s=TgGpuPanelSetTargetActive(a,TRUE);
            if(s==STATUS_SUCCESS) {
                InterlockedExchange(&d->PanelHidden,FALSE);
                d->PanelRestorePending=FALSE;
                InterlockedExchange(&d->ActiveSource,0);
                d->VisSource0=TRUE;
                a->Panel.SourceVisible=TRUE;
                TgGpuRecordValue("VisReset",1);
                TgGpuRecordValue("B15Target0",1);
                d->RetrainKeepValid=0;d->RetrainKeep=(TG_DOCK_FLIP){0};
                dock_event(d,4);
            }
        }
        goto done;
    }
    if(!external||!active) {
        /* Deactivating external (Selected must be cleared) or deactivating
         * internal. */
        d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;
        if(s==STATUS_SUCCESS) {
            if(external) {
                InterlockedExchange(&d->Selected,FALSE);
                InterlockedExchange(&d->ActiveSource,0);
                d->VisSource0=TRUE;
                a->Panel.SourceVisible=TRUE;
                TgGpuRecordValue("VisReset",1);
                d->RetrainKeepValid=0;d->RetrainKeep=(TG_DOCK_FLIP){0};
                dock_event(d,5);
            } else {
                s=TgGpuPanelSynchronize(a,select_panel,d);
                InterlockedExchange(&d->ActiveSource,0);
                d->VisSource0=TRUE;
                a->Panel.SourceVisible=TRUE;
                TgGpuRecordValue("VisReset",1);
            }
            if(s==STATUS_SUCCESS)s=TgGpuPanelSetTargetActive(a,!external&&active);
        }
        goto done;
    }
    if(cancelled(d)||d->DisconnectPending||d->FailedEpoch||!TgGpuDockConnected(a)||
       !(TgGpuDockModes(a)&mode)||!tg_dp_mode(mode)) {
        s=STATUS_DEVICE_NOT_READY;goto done;
    }
    if(d->Published&&d->ActiveMode==mode&&d->Link.trained){s=STATUS_SUCCESS;goto done;}
    d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;if(s!=STATUS_SUCCESS)goto done;
    d->PanelPendingPidAtPark=(LONG)a->Panel.Pending.PresentId;
    d->PanelDisplayedPidAtPark=(LONG)a->Panel.Displayed.PresentId;
    s=TgGpuPanelPark(a);if(s!=STATUS_SUCCESS)goto done;
    s=dock_bringup(d,mode,&fail_step);
    if(s!=STATUS_SUCCESS)goto failed;
    d->DesiredMode=mode;d->DesiredSource=source;d->LinkFailures=0;d->LinkRetryAfter=0;d->DockLinkStage=0;
    d->DockRetrainFails=0;d->RetrainAfter=0;d->PollLinkFails=0;d->DockWarmRetry=0;
    d->DockFailStep=d->DockFailLinkErr=d->DockFailAuxErr=d->DockFailPhase=0;
    d->DockFailCrMask=d->DockFailSinkPower=d->DockFailRate=d->DockFailLanes=0;
    d->DockFailHpdReal=0;d->DockFailHpd=0;d->DockFailEdid=0;
    d->DockFailDesiredMode=d->DockFailActiveMode=d->DockFailPublished=0;
    d->DockFailSelected=d->DockFailTrained=0;
    d->RetrainKeepValid=0;d->RetrainKeep=(TG_DOCK_FLIP){0};
    d->HpdLowSince=0;d->DockHpdLowMs=0;
    InterlockedExchange(&d->ActiveSource,(LONG)source);
    /* 39.19: switching to external s1 resets the new active source visibility
     * to TRUE so a stale source1=FALSE recorded before activation cannot black
     * the external output. OS source1=FALSE after this still turns it off. */
    if(source==1)d->VisSource1=TRUE;else d->VisSource0=TRUE;
    a->Panel.SourceVisible=TRUE;
    TgGpuRecordValue("VisReset",1);
    /* 39.30: no synthetic KeepFrame. video_start already outputs a valid black
     * 1280x720@60 raster, and scanning MpoAddrLast (old internal 720x1280
     * surface) was both stale and unsafe. */
    dock_event(d,2);
    goto done;
failed:
    /* F9.2: a link/activation failure is a mode-set failure, not an unplug.
     * Keep the child connected so the OS reverts its topology, and retry with
     * an exponential per-plug backoff instead of a 3 s disconnect/reconnect
     * storm. Do not cache_disconnected() here. */
    d->DockLinkStage=2;
    d->DockFailStep=fail_step;
    d->DockFailLinkErr=(LONG)d->Link.error;
    d->DockFailAuxErr=(LONG)d->Link.aux_error;
    d->DockFailPhase=(LONG)d->Link.phase;
    d->DockFailCrMask=(LONG)d->Link.cr_mask;
    d->DockFailSinkPower=(LONG)d->Link.sink_power;
    d->DockFailRate=(LONG)d->Link.rate;
    d->DockFailLanes=(LONG)d->Link.lanes;
    {
        bool h=false;
        d->DockFailHpdReal=(d->Aux.ready&&tg_dpaux_hpd(&d->Aux,&h)==TG_AUX_OK)?(h?1:0):-1;
    }
    d->DockFailHpd=d->DockFailHpdReal;
    d->DockFailEdid=(d->EdidBytes!=0)?1:0;
    dock_event(d,3);
    d->DockFailDesiredMode=(long)d->DesiredMode;
    d->DockFailActiveMode=(long)d->ActiveMode;
    d->DockFailPublished=d->Published?1:0;
    d->DockFailSelected=d->Selected?1:0;
    d->DockFailTrained=d->Link.trained?1:0;
    TgGpuRecordValue("DockLinkStage",2);
    TgGpuRecordValue("DockFailDesiredMode",d->DockFailDesiredMode);
    TgGpuRecordValue("DockFailActiveMode",d->DockFailActiveMode);
    TgGpuRecordValue("DockFailPublished",d->DockFailPublished);
    TgGpuRecordValue("DockFailSelected",d->DockFailSelected);
    TgGpuRecordValue("DockFailTrained",d->DockFailTrained);
    TgGpuRecordValue("DockFailHpd",d->DockFailHpd);
    TgGpuRecordValue("DockFailEdid",d->DockFailEdid);
    d->DesiredMode=0;
    if(d->LinkFailures<8)d->LinkFailures++;
    {
        ULONG shift=d->LinkFailures>5?5:d->LinkFailures;
        ULONGLONG ms=1000ULL<<shift;
        if(ms>30000ULL)ms=30000ULL;
        d->LinkRetryAfter=now_us(d)+ms*1000ULL;
        TgGpuRecordValue("DockLinkFailures",(long)d->LinkFailures);
        TgGpuRecordValue("DockLinkRetryMs",(long)ms);
    }
    d->FailedEpoch=FALSE;
    (VOID)retire(d);KeSetEvent(&d->Wake,IO_NO_INCREMENT,FALSE);
    if(!d->Published) {
        (VOID)TgGpuPanelSynchronize(a,select_panel,d);
        d->PanelRestorePending=TRUE;
        if(!InterlockedCompareExchange(&d->PanelHidden,0,0)&&
           NT_SUCCESS(TgGpuPanelSetTargetActive(a,TRUE))) {
            d->PanelRestorePending=FALSE;
        }
    }
done:
    d->LastStatus=s;
    TgGpuRecordValue("B15Selected",InterlockedCompareExchange(&d->Selected,0,0)?1:0);
    TgGpuRecordValue("B15PanelHidden",InterlockedCompareExchange(&d->PanelHidden,0,0)?1:0);
    TgGpuRecordValue("DockActiveSource",(long)InterlockedCompareExchange(&d->ActiveSource,0,0));
    TgGpuRecordValue("VisSource0",(long)(d->VisSource0?1:0));
    TgGpuRecordValue("VisSource1",(long)(d->VisSource1?1:0));
    TgGpuRecordValue("DockSourceVisible",(long)(a->Panel.SourceVisible?1:0));
    TgGpuRecordValue("PanelSourceVisible",(long)(a->Panel.SourceVisible?1:0));
    TgGpuRecordValue("DockSetTargetResult",(long)s);
    unlock(&d->Gate);return s;
}

static BOOLEAN latched(TG_GPU_DOCK *d)
{
    uint64_t address;unsigned pitch;bool visible;
    if(!tg_dp_video_latched(&d->Video,&address,&pitch,&visible))return FALSE;
    if(d->Pending.Address==address&&d->Pending.Pitch==pitch&&d->Pending.Visible==(BOOLEAN)visible) {
        d->Displayed=d->Pending;d->Pending=(TG_DOCK_FLIP){0};
    } else if(d->Displayed.Address!=address||d->Displayed.Pitch!=pitch||d->Displayed.Visible!=(BOOLEAN)visible)
        d->Displayed=(TG_DOCK_FLIP){.Address=address,.Pitch=pitch,.Visible=visible};
    d->LastLatchedAddr=(LONG)(ULONG)address;
    d->LastLatchedVisible=visible?1:0;
    TgGpuRecordValue("DockVideoLatchedAddr",(long)address);
    TgGpuRecordValue("DockVideoLatchedVisible",visible?1:0);
    TgGpuRecordValue("DockDisplayedAddr",(long)d->Displayed.Address);
    TgGpuRecordValue("DockDisplayedPitch",(long)d->Displayed.Pitch);
    TgGpuRecordValue("DockDisplayedVisible",d->Displayed.Visible?1:0);
    TgGpuRecordValue("DockPendingAddr",(long)d->Pending.Address);
    TgGpuRecordValue("DockPendingPitch",(long)d->Pending.Pitch);
    TgGpuRecordValue("DockPendingVisible",d->Pending.Visible?1:0);
    return TRUE;
}
typedef struct {TG_GPU_DOCK *Dock;TG_DOCK_FLIP Flip;NTSTATUS Status;BOOLEAN Confirm;} DOCK_FLIP_ACTION;
static BOOLEAN flip_action(PVOID context)
{
    DOCK_FLIP_ACTION *x=context;TG_GPU_DOCK *d=x->Dock;
    const LONG active_src=d->Selected?InterlockedCompareExchange(&d->ActiveSource,0,0):0;
    TgGpuRecordValue("DockFlipSource",(long)active_src);
    TgGpuRecordValue("DockFlipVisibleIn",x->Flip.Visible?1:0);
    if(!d->Published||!d->Selected||d->Stopping) {
        x->Status=STATUS_DEVICE_NOT_READY;
        TgGpuRecordValue("DockFlipVisibleOut",0);
        TgGpuRecordValue("DockFlipLastResult",(long)x->Status);
        return TRUE;
    }
    BOOLEAN active=latched(d);
    if(x->Confirm) {
        x->Status=active&&d->Displayed.Address==x->Flip.Address&&d->Displayed.Pitch==x->Flip.Pitch&&
            d->Displayed.Visible==x->Flip.Visible&&d->Displayed.PresentId==x->Flip.PresentId?STATUS_SUCCESS:STATUS_PENDING;
        TgGpuRecordValue("DockFlipVisibleOut",x->Flip.Visible?1:0);
        TgGpuRecordValue("DockFlipLastResult",(long)x->Status);
        return TRUE;
    }
    if(d->Pending.Address){x->Status=STATUS_DEVICE_BUSY;TgGpuRecordValue("DockFlipVisibleOut",0);TgGpuRecordValue("DockFlipLastResult",(long)x->Status);return TRUE;}
    if(!x->Flip.Address) {
        if(x->Flip.Visible){x->Status=STATUS_INVALID_PARAMETER;TgGpuRecordValue("DockFlipVisibleOut",0);TgGpuRecordValue("DockFlipLastResult",(long)x->Status);return TRUE;}
        if(!active||!d->Displayed.Address){x->Status=STATUS_SUCCESS;TgGpuRecordValue("DockFlipVisibleOut",0);TgGpuRecordValue("DockFlipLastResult",(long)x->Status);return TRUE;}
        x->Flip.Address=d->Displayed.Address;x->Flip.Pitch=d->Displayed.Pitch;
    }
    /* 39.18: per-active-source visibility. External-only active source is s1
     * (or s0 when s0->t1 dock source was chosen); the inactive source's
     * visibility must NEVER black out the active output. */
    const BOOLEAN source_visible=(active_src==1)?(d->VisSource1!=0):(d->VisSource0!=0);
    x->Flip.Visible=x->Flip.Visible&&source_visible;
    TgGpuRecordValue("DockFlipVisibleOut",x->Flip.Visible?1:0);
    d->VideoReady=d->Video.ready?1:0;
    d->VideoModeW=d->Video.mode?(LONG)d->Video.mode->width:0;
    d->VideoModeH=d->Video.mode?(LONG)d->Video.mode->height:0;
    d->VideoPitch=(LONG)x->Flip.Pitch;
    d->VideoAddrLow=(LONG)(x->Flip.Address&0xFFF);
    enum tg_dp_video_result r=tg_dp_video_queue(&d->Video,x->Flip.Address,x->Flip.Pitch,x->Flip.Visible!=FALSE);
    x->Status=r==TG_DP_VIDEO_OK?STATUS_SUCCESS:r==TG_DP_VIDEO_BUSY?STATUS_DEVICE_BUSY:STATUS_IO_DEVICE_ERROR;
    if(r==TG_DP_VIDEO_OK)d->Pending=x->Flip;
    TgGpuRecordValue("DockVideoQueueCalls",(long)InterlockedIncrement(&d->DockVideoQueueCalls));
    d->VideoQueueLast=(LONG)r;
    TgGpuRecordValue("DockVideoQueueLastResult",(long)r);
    TgGpuRecordValue("DockPendingAddr",(long)d->Pending.Address);
    TgGpuRecordValue("DockPendingPitch",(long)d->Pending.Pitch);
    TgGpuRecordValue("DockPendingVisible",d->Pending.Visible?1:0);
    TgGpuRecordValue("DockFlipLastResult",(long)x->Status);
    return TRUE;
}
NTSTATUS TgGpuDockFlip(TG_GPU_ADAPTER *a,const TG_DOCK_FLIP *flip,BOOLEAN wait)
{
    TG_GPU_DOCK *d=&a->Dock;
    const KIRQL irql=KeGetCurrentIrql();
    const LONG flip_call=InterlockedIncrement(&a->Dock.DockFlipCalls);
    TgGpuRecordValue("DockFlipCalls",(long)flip_call);
    if(flip_call==1&&d->Selected)dock_event(d,12);
    TgGpuRecordValue("FlipToDockCalls",(long)InterlockedIncrement(&a->Dock.FlipToDockCalls));
    TgGpuRecordValue("FlipOrigin",(long)InterlockedCompareExchange(&a->Dock.FlipOrigin,0,0));
    TgGpuRecordValue("DockFlipIrql",(long)irql);
    TgGpuRecordValue("DockFlipWait",wait?1:0);
    d->FlipTrIrql=(LONG)irql;d->FlipTrWait=wait?1:0;d->FlipTrPhase=0;
    TgGpuRecordValue("DockFlipPhase",0);
    TgGpuRecordValue("DockFlipAddr",flip?(long)flip->Address:0);
    TgGpuRecordValue("DockFlipVisibleIn",(flip&&flip->Visible)?1:0);
    TgGpuRecordValue("DockFlipSource",(long)(a->Dock.Selected?InterlockedCompareExchange(&a->Dock.ActiveSource,0,0):0));
    if(!flip) {
        d->FlipTrVisOut=0;d->FlipTrLast=(LONG)STATUS_INVALID_PARAMETER;d->FlipTrPhase=2;
        TgGpuRecordValue("DockFlipVisibleOut",0);
        TgGpuRecordValue("DockFlipLastResult",(long)STATUS_INVALID_PARAMETER);
        TgGpuRecordValue("DockFlipPhase",2);
        return STATUS_INVALID_PARAMETER;
    }
    DOCK_FLIP_ACTION x={.Dock=&a->Dock,.Flip=*flip,.Status=STATUS_UNSUCCESSFUL};
    /* 39.20: only IRQL above DISPATCH must run inline. A wait request at
     * DISPATCH is downgraded to a single non-blocking synchronized callback
     * (DWM's first present can arrive at DISPATCH); never return INVALID for it. */
    if(irql>DISPATCH_LEVEL) {
        (VOID)flip_action(&x);
        d->FlipTrWait=0;d->FlipTrPhase=2;d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)x.Status;
        TgGpuRecordValue("DockFlipWait",0);
        TgGpuRecordValue("DockFlipPhase",2);
        return x.Status;
    }
    if(wait&&irql!=PASSIVE_LEVEL) {
        wait=FALSE;
        d->FlipTrWait=0;
        TgGpuRecordValue("DockFlipWait",0);
    }
    if(!wait) {
        NTSTATUS s=TgGpuPanelSynchronize(a,flip_action,&x);
        TgGpuRecordValue("DockFlipSyncStatus",(long)s);
        if(s!=STATUS_SUCCESS&&irql==DISPATCH_LEVEL) {
            /* If the callback cannot be synchronized at DISPATCH, run
             * flip_action directly (it only queues DP video / updates state). */
            TgGpuRecordValue("DockFlipSyncFallback",1);
            (VOID)flip_action(&x);
            s=x.Status;
        }
        d->FlipTrSync=(LONG)s;
        if(s!=STATUS_SUCCESS&&x.Status==STATUS_UNSUCCESSFUL) {
            d->FlipTrVisOut=0;d->FlipTrLast=(LONG)s;d->FlipTrPhase=2;
            TgGpuRecordValue("DockFlipVisibleOut",0);
            TgGpuRecordValue("DockFlipLastResult",(long)s);
            TgGpuRecordValue("DockFlipPhase",2);
            return s;
        }
        d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)x.Status;d->FlipTrPhase=1;
        TgGpuRecordValue("DockFlipVisibleOut",x.Flip.Visible?1:0);
        TgGpuRecordValue("DockFlipLastResult",(long)x.Status);
        TgGpuRecordValue("DockFlipPhase",1);
        return x.Status;
    }
    const ULONGLONG deadline=KeQueryInterruptTime()+500000;
    for(;;) {
        NTSTATUS s=TgGpuPanelSynchronize(a,flip_action,&x);
        TgGpuRecordValue("DockFlipSyncStatus",(long)s);
        d->FlipTrSync=(LONG)s;
        if(s!=STATUS_SUCCESS) {
            d->FlipTrVisOut=0;d->FlipTrLast=(LONG)s;d->FlipTrPhase=2;
            TgGpuRecordValue("DockFlipVisibleOut",0);
            TgGpuRecordValue("DockFlipLastResult",(long)s);
            TgGpuRecordValue("DockFlipPhase",2);
            return s;
        }
        if(x.Confirm&&x.Status==STATUS_SUCCESS) {
            d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)STATUS_SUCCESS;d->FlipTrPhase=1;
            TgGpuRecordValue("DockFlipVisibleOut",x.Flip.Visible?1:0);
            TgGpuRecordValue("DockFlipLastResult",(long)STATUS_SUCCESS);
            TgGpuRecordValue("DockFlipPhase",1);
            return STATUS_SUCCESS;
        }
        if(!x.Confirm&&x.Status==STATUS_SUCCESS) {
            if(!x.Flip.Address) {
                d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)STATUS_SUCCESS;d->FlipTrPhase=1;
                TgGpuRecordValue("DockFlipVisibleOut",x.Flip.Visible?1:0);
                TgGpuRecordValue("DockFlipLastResult",(long)STATUS_SUCCESS);
                TgGpuRecordValue("DockFlipPhase",1);
                return STATUS_SUCCESS;
            }
            x.Confirm=TRUE;
        } else if(x.Status!=STATUS_DEVICE_BUSY&&x.Status!=STATUS_PENDING) {
            d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)x.Status;d->FlipTrPhase=2;
            TgGpuRecordValue("DockFlipVisibleOut",x.Flip.Visible?1:0);
            TgGpuRecordValue("DockFlipLastResult",(long)x.Status);
            TgGpuRecordValue("DockFlipPhase",2);
            return x.Status;
        }
        if(KeQueryInterruptTime()>=deadline) {
            d->FlipTrVisOut=x.Flip.Visible?1:0;d->FlipTrLast=(LONG)STATUS_IO_TIMEOUT;d->FlipTrPhase=2;
            TgGpuRecordValue("DockFlipVisibleOut",x.Flip.Visible?1:0);
            TgGpuRecordValue("DockFlipLastResult",(long)STATUS_IO_TIMEOUT);
            TgGpuRecordValue("DockFlipPhase",2);
            return STATUS_IO_TIMEOUT;
        }
        delay_us(&a->Dock,1000);
    }
}
typedef struct {TG_GPU_DOCK *Dock;BOOLEAN Visible;TG_DOCK_FLIP Flip;BOOLEAN Have;} DOCK_VISIBILITY;
static BOOLEAN visibility(PVOID p)
{
    DOCK_VISIBILITY *x=p;TG_GPU_DOCK *d=x->Dock;
    d->Adapter->Panel.SourceVisible=x->Visible;
    x->Have=d->Published&&latched(d)&&!d->Pending.Address&&d->Displayed.Address;
    if(x->Have){x->Flip=d->Displayed;x->Flip.Visible=x->Visible;}
    return TRUE;
}
NTSTATUS TgGpuDockSetVisibility(TG_GPU_ADAPTER *a,ULONG source,BOOLEAN visible)
{
    TG_GPU_DOCK *d=&a->Dock;
    const LONG active_src=d->Selected?InterlockedCompareExchange(&d->ActiveSource,0,0):0;
    const BOOLEAN applied=(source==(ULONG)active_src);
    TgGpuRecordValue("VisSource",(long)source);
    TgGpuRecordValue("VisVisible",visible?1:0);
    TgGpuRecordValue("VisActiveSource",(long)active_src);
    if(!applied) {
        /* 39.19: do NOT record a non-active source's visibility at all. While
         * internal is active, OS source1=FALSE must not poison VisSource1; while
         * external s1 is active, OS source0=FALSE must not poison VisSource0. */
        TgGpuRecordValue("VisIgnoredSource",(long)source);
        TgGpuRecordValue("VisSource0",d->VisSource0?1:0);
        TgGpuRecordValue("VisSource1",d->VisSource1?1:0);
        TgGpuRecordValue("DockActiveSource",(long)active_src);
        TgGpuRecordValue("VisApplied",0);
        const BOOLEAN effective=(active_src==1)?(d->VisSource1!=0):(d->VisSource0!=0);
        TgGpuRecordValue("DockSourceVisible",effective?1:0);
        TgGpuRecordValue("PanelSourceVisible",a->Panel.SourceVisible?1:0);
        return STATUS_SUCCESS;
    }
    /* Only the active source's own visibility is recorded. */
    if(source==0)d->VisSource0=visible?1:0;
    else if(source==1)d->VisSource1=visible?1:0;
    const BOOLEAN effective=visible?1:0;
    TgGpuRecordValue("VisIgnoredSource",-1);
    TgGpuRecordValue("VisSource0",d->VisSource0?1:0);
    TgGpuRecordValue("VisSource1",d->VisSource1?1:0);
    TgGpuRecordValue("DockActiveSource",(long)active_src);
    TgGpuRecordValue("VisApplied",1);
    TgGpuRecordValue("DockSourceVisible",effective?1:0);
    TgGpuRecordValue("PanelSourceVisible",a->Panel.SourceVisible?1:0);
    if(!d->Reported) {
        NTSTATUS s=TgGpuPanelSetVisibility(a,effective);
        TgGpuRecordValue("PanelSourceVisible",a->Panel.SourceVisible?1:0);
        return s;
    }
    NTSTATUS s=lock(&d->Gate);if(s!=STATUS_SUCCESS)return s;
    if(!d->Selected||!d->Published){
        s=TgGpuPanelSetVisibility(a,effective);
        TgGpuRecordValue("PanelSourceVisible",a->Panel.SourceVisible?1:0);
        unlock(&d->Gate);return s;
    }
    DOCK_VISIBILITY x={.Dock=d,.Visible=effective};
    const ULONGLONG deadline=KeQueryInterruptTime()+500000;
    do {
        s=TgGpuPanelSynchronize(a,visibility,&x);if(s!=STATUS_SUCCESS||x.Have||!d->Published)break;
        if(!d->Pending.Address)break;
        delay_us(d,1000);
    }while(KeQueryInterruptTime()<deadline);
    if(s==STATUS_SUCCESS&&x.Have) {
        TgGpuRecordValue("DockFlipReapplyCalls",(long)InterlockedIncrement(&d->DockFlipReapplyCalls));
        InterlockedExchange(&d->FlipOrigin,3);
        s=TgGpuDockFlip(a,&x.Flip,TRUE);
    }
    else if(s==STATUS_SUCCESS&&d->Pending.Address)s=STATUS_IO_TIMEOUT;
    TgGpuRecordValue("PanelSourceVisible",a->Panel.SourceVisible?1:0);
    TgGpuRecordValue("DockSourceVisible",effective?1:0);
    unlock(&d->Gate);return s;
}
NTSTATUS TgGpuDockControlVblank(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    if(d->Published&&!tg_dp_video_vblank(&d->Video,!d->Stopping&&d->Selected&&
        (a->Panel.NotifyVBlank||a->Panel.NotifyMpoVBlank)))return STATUS_IO_DEVICE_ERROR;
    return STATUS_SUCCESS;
}
BOOLEAN TgGpuDockInterrupt(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    if(!d->Published||!tg_dp_video_ack_vblank(&d->Video))return FALSE;
    (VOID)InterlockedIncrement(&d->DockVblankAckCount);
    (VOID)latched(d);
    if(!d->Selected||d->Stopping)return TRUE;
    const DXGKRNL_INTERFACE *dxgk=&a->Engine.Dxgk;
    const TG_GPU_PANEL *panel=&a->Panel;
    /* 39.30 P1-a: match service_panel_interrupt(). Windows arms CRTC VBlank
     * even for an MPO3 flip; report the latched PresentId as MPO2, exactly
     * once, otherwise DWM's present queue never retires. */
    const BOOLEAN mpo_vsync=panel->NotifyMpoVBlank||
        (panel->NotifyVBlank&&(d->Pending.PresentId||d->Displayed.PresentId)&&
         TgGpuScanoutSupportsDirectFlip(&a->Tables));
    if(mpo_vsync) {
        DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 plane={.PresentId=d->Displayed.PresentId};
        DXGKARGCB_NOTIFY_INTERRUPT_DATA data={.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2,
            .CrtcVsyncWithMultiPlaneOverlay2={.VidPnTargetId=d->Target,.PhysicalAdapterMask=1,
                .MultiPlaneOverlayVsyncInfoCount=plane.PresentId?1:0,.pMultiPlaneOverlayVsyncInfo=plane.PresentId?&plane:NULL},
            .Flags={.ValidPhysicalAdapterMask=1}};
        dxgk->DxgkCbNotifyInterrupt(dxgk->DeviceHandle,&data);
        (VOID)InterlockedIncrement(&d->VsyncMpo2Count);
        d->VsyncPidLast=(LONG)plane.PresentId;
    } else if(panel->NotifyVBlank) {
        DXGKARGCB_NOTIFY_INTERRUPT_DATA data={.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC,
            .CrtcVsync={.VidPnTargetId=d->Target,.PhysicalAddress={.QuadPart=(LONGLONG)d->Displayed.Address}}};
        dxgk->DxgkCbNotifyInterrupt(dxgk->DeviceHandle,&data);
        (VOID)InterlockedIncrement(&d->VsyncCrtcCount);
    }
    if(panel->NotifyVBlank||panel->NotifyMpoVBlank)(VOID)dxgk->DxgkCbQueueDpc(dxgk->DeviceHandle);
    return TRUE;
}
