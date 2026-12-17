/* SPDX-License-Identifier: GPL-2.0-only
 * Passive coordinator for the source-backed DCB/SOR1/AUX1 cores. One source
 * chooses either the inherited panel or this SST target. No clone/extended
 * desktop, borrowed I2C controller, guessed EDID, or synthetic flip receipt.
 */
#include <ntifs.h>
#include "adapter.h"
#include "dispatch_wait.h"

extern void TgGpuRecordValue(const char *,long);
extern void TgGpuResetTripwires(void);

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

VOID TgGpuDockInitialize(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    KeInitializeMutex(&d->Gate,0);KeInitializeMutex(&d->LifeGate,0);
    KeInitializeSpinLock(&d->CacheLock);KeInitializeSpinLock(&d->DpLock);
    KeInitializeEvent(&d->Wake,SynchronizationEvent,FALSE);
    d->Adapter=a;d->Stopping=TRUE;d->Initialized=TRUE;d->PanelReported=TRUE;
    d->RailClaimed=FALSE;d->PanelRestorePending=FALSE;
    d->DockHpd=0;d->HpdProbed=0;
    /* F14: no other site called TgGpuResetTripwires, so KmdBuild/BootId and
     * every tripwire sentinel were never written. StartDevice runs at PASSIVE. */
    TgGpuResetTripwires();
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
        if(up&&d->FailedEpoch&&(!d->DpRetryTime||now-d->DpRetryTime>=retry)) {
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
        BOOLEAN gate=up||d->DockHpd||TgGpuDockConnected(d->Adapter)||!d->HpdProbed;
        b.Version=1;b.Flags=gate?3:0;b.Board=d->Adapter->Resources.DockBoard;
        b.Epoch=epoch?epoch:1;b.Lanes=2;b.DpStatus=status;
        TgGpuRecordValue("DockHpdGate",d->DockHpd?1:0);
        TgGpuRecordValue("DockHpdProbed",d->HpdProbed?1:0);
        TgGpuRecordValue("DockFlagsGate",gate?1:0);
        d->BatteryReply=b;
        return STATUS_SUCCESS;
    }
    d->RequestIoctl=ioctl;
    if(ioctl==TG_GPU_IOCTL_PMIC)d->RequestInput=*(const struct tg_gpu_pmic_request *)in;
    NTSTATUS s=TgDockRequestBegin(file,d->Owner,ioctl,in,bytes,bytes,&d->Request);
    if(s!=STATUS_SUCCESS)return s;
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
    if(d->Provider) {
        s=pmic(d,TG_GPU_PMIC_DP_QUERY,TG_GPU_DP_MAGIC,0,0);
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
            s=pmic(d,TG_GPU_PMIC_DP_CLAIM,d->ExpectedToken,1,TG_GPU_DP_ABI);TgGpuRecordValue("DockClaimStatus",(long)s);if(s!=STATUS_SUCCESS)return s;
            d->RailClaimed=TRUE;
            /* Read the actual firmware HPD and DMA handoff, not a board-name guess. */
            s=pmic(d,TG_GPU_PMIC_DP_SHARED_READ,0x7000319c,d->Token,0);
            TgGpuRecordValue("DockHpdRead1",(long)s);TgGpuRecordValue("DockHpdValue",(long)d->Reply.value);
            if(s!=STATUS_SUCCESS)return s;
            if((d->Reply.value&0x45f)!=0x50)return STATUS_DEVICE_CONFIGURATION_ERROR;
            s=pmic(d,TG_GPU_PMIC_DP_SHARED_READ,0x6000d700,d->Token,0);
            TgGpuRecordValue("DockHpdRead2",(long)s);
            if(s!=STATUS_SUCCESS)return s;
            if(d->Reply.value&2)return STATUS_DEVICE_CONFIGURATION_ERROR;
        }
    }
    uint32_t smmu=0,asid=0;
    {BOOLEAN r1=physical_read(d,0x70019010,&smmu);BOOLEAN r2=physical_read(d,0x70019244,&asid);
     TgGpuRecordValue("DockSmmuRead",r1?1:0);TgGpuRecordValue("DockSmmuValue",(long)smmu);
     TgGpuRecordValue("DockAsidRead",r2?1:0);TgGpuRecordValue("DockAsidValue",(long)asid);
     /* WinX TegraGpu treats an all-ones SMMU/MC probe as "not readable/no
      * ownership", not as a hard failure; only a real mapping failure is IO. */
     if(!r2)return STATUS_IO_DEVICE_ERROR;
     if(!r1&&smmu!=0xFFFFFFFFUL)return STATUS_IO_DEVICE_ERROR;}
    if(smmu!=0xFFFFFFFFUL&&(smmu&1)&&(asid&0x80000000))return STATUS_DEVICE_CONFIGURATION_ERROR;
    if(d->Provider) {
        s=pmic(d,TG_GPU_PMIC_DP_ENABLE,0x3c,1,d->Token<<16);TgGpuRecordValue("DockDpEnable",(long)s);if(s!=STATUS_SUCCESS)return s;
    }
    const struct tg_dock_clock_io clock={d,clock_read,clock_write,now_us,delay_us,cancelled};
    s=lock(&d->Adapter->Queue.DispatchGate);if(s!=STATUS_SUCCESS)return s;
    enum tg_dock_clock_result cr=tg_dock_clock_start(&d->Clock,&clock,d->Adapter->Resources.DockBoard);
    unlock(&d->Adapter->Queue.DispatchGate);TgGpuRecordValue("DockClockResult",(long)cr);if(cr!=TG_DOCK_CLOCK_OK)return STATUS_IO_DEVICE_ERROR;
    const struct tg_dpaux_io aux={d,aux_read,aux_write,now_us,delay_us,cancelled};
    {NTSTATUS as=tg_dpaux_open(&d->Aux,&aux,d->Adapter->Resources.DockBoard!=TG_DP_ICOSA)==TG_AUX_OK?
        STATUS_SUCCESS:STATUS_IO_DEVICE_ERROR;TgGpuRecordValue("DockAuxResult",(long)as);return as;}
}
static NTSTATUS discover(TG_GPU_DOCK *d)
{
    UCHAR edid[TG_DOCK_EDID_BYTES],caps[16];unsigned bytes,mask;
    enum tg_dpaux_result r=tg_dpaux_read(&d->Aux,0,caps,sizeof(caps));
    TgGpuRecordValue("DockCapsResult",(long)r);TgGpuRecordValue("DockCaps0",caps[0]);
    TgGpuRecordValue("DockCaps1",caps[1]);TgGpuRecordValue("DockCaps2",caps[2]);TgGpuRecordValue("DockCaps14",caps[14]);
    if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
    if(caps[14]&0x80){r=tg_dpaux_read(&d->Aux,0x2200,caps,sizeof(caps));TgGpuRecordValue("DockCapsExtResult",(long)r);if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;}
    unsigned lanes=caps[2]&31,rate=caps[1]>20?20:caps[1];
    if(caps[0]<0x10||(lanes!=1&&lanes!=2&&lanes!=4)||
       (caps[1]!=6&&caps[1]!=10&&caps[1]!=20&&caps[1]!=30)||(caps[14]&0x40)){TgGpuRecordValue("DockCapsCheck",1);return STATUS_DEVICE_PROTOCOL_ERROR;}
    if(lanes>d->Lanes)lanes=d->Lanes;
    if(caps[0]>=0x11&&!d->PowerSaved) {
        r=tg_dpaux_read(&d->Aux,0x600,&d->SinkPower,1);TgGpuRecordValue("DockPowerRead",(long)r);
        TgGpuRecordValue("DockSinkPower",(long)d->SinkPower);
        if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
        d->PowerSaved=TRUE; /* even an interrupted D0 write requires retirement */
        if(d->SinkPower&3) {
            /* DP_SET_POWER: 0=D0, 1=D1, 2=D2, 3=D3. D0 is the normal state and
             * must not be treated as an error; only wake a sleeping sink. */
            UCHAR power=(UCHAR)(d->SinkPower&~3u);
            r=tg_dpaux_write(&d->Aux,0x600,&power,1);TgGpuRecordValue("DockPowerWrite",(long)r);
            if(r!=TG_AUX_OK)return STATUS_IO_DEVICE_ERROR;
            delay_us(d,1000);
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
    return s;
}
static BOOLEAN select_panel(PVOID context);
static VOID notify(TG_GPU_DOCK *d)
{
    if(cancelled(d))return;
    BOOLEAN ready=InterlockedCompareExchange(&d->NotifyReady,0,0)!=0;
    if(!ready&&!(d->Reported&&d->Adapter->Panel.ChildReported))return;
    TgGpuRecordValue("DockNotifyAttempt",1);
    TgGpuRecordValue("DockNotifyReady",ready?1:0);
    TG_GPU_ADAPTER *a=d->Adapter;
    BOOLEAN connected=TgGpuDockConnected(a);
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
                if(TgGpuDockConnected(a)) {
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
            if(d->Notified&&NT_SUCCESS(notify_child(d,d->Target,FALSE)))d->Notified=FALSE;
            if(!d->PanelHidden&&!d->PanelReported) {
                if(NT_SUCCESS(notify_child(d,a->Panel.Boot.TargetId,TRUE)))d->PanelReported=TRUE;
            }
            return;
        }
    }
    if(!d->Notified) {
        NTSTATUS ns=notify_child(d,d->Target,TRUE);TgGpuRecordValue("DockNotifyChildStatus",(long)ns);
        if(!NT_SUCCESS(ns))return;
        d->Notified=TRUE;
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
    /* One worker serializes these indications; a failed indication is retried
     * on the next poll instead of being forgotten. */
    if(d->PanelHidden) {
        if(d->PanelReported&&NT_SUCCESS(notify_child(d,a->Panel.Boot.TargetId,FALSE)))
            d->PanelReported=FALSE;
    } else if(!d->PanelReported&&NT_SUCCESS(notify_child(d,a->Panel.Boot.TargetId,TRUE))) {
        d->PanelReported=TRUE;
    }
}
static VOID poll_port(TG_GPU_DOCK *d)
{
    if(d->Request) {
        d->LastStatus=complete_request(d,0);
        if(d->Request)return;
        /* A timed-out operation never resumes ordinary setup. */
        cache_disconnected(d);d->FailedEpoch=TRUE;d->BlockedEpoch=d->Epoch;
    }
    if(d->FailedEpoch&&owned(d)) {
        d->LastStatus=retire(d);if(owned(d))return;
    }
    d->LastStatus=files(d);TgGpuRecordValue("DockFiles",(long)d->LastStatus);if(d->LastStatus!=STATUS_SUCCESS)return;
    TG_DOCK_STATUS in={.Version=1};
    d->LastStatus=request(d,d->Battery,TG_DOCK_STATUS_IOCTL,&in,sizeof(in));
    TgGpuRecordValue("DockBatteryStatus",(long)d->LastStatus);
    if(d->Request)return;
    const TG_DOCK_STATUS *b=&d->BatteryReply;
    BOOLEAN valid=d->LastStatus==STATUS_SUCCESS&&b->Version==1&&b->Board==d->Adapter->Resources.DockBoard&&
        !b->Reserved&&(b->Flags&3)==3&&b->SampleAgeMs<=2000&&
        (b->Lanes==1||b->Lanes==2||(b->Lanes==4&&b->Board==TG_DP_AULA));
    TgGpuRecordValue("DockDpUp",d->DpUp?1:0);
    TgGpuRecordValue("DockDpFlags",(long)b->Flags);
    TgGpuRecordValue("DockDpEpoch",(long)b->Epoch);
    TgGpuRecordValue("DockKmdEpoch",(long)d->Epoch);
    TgGpuRecordValue("DockBatteryValid",valid?1:0);
    TgGpuRecordValue("DockBatteryLanes",(long)b->Lanes);
    TgGpuRecordValue("DockProvider",(d->Provider!=NULL)?1:0);
    TgGpuRecordValue("DockCallbackMode",d->CallbackMode?1:0);
    if(!valid||b->Epoch!=d->Epoch||b->Lanes!=d->Lanes) {
        cache_disconnected(d);d->LastStatus=retire(d);if(owned(d))return;
        if(!valid) {
            d->FailedEpoch=FALSE;
            if(!d->Aux.ready) {
                if(d->Battery){ObfDereferenceObject(d->Battery);d->Battery=NULL;}
                return;
            }
            /* F13.1: keep probing HPD through the already-open AUX even when
             * the callback has not reported DpUp; a real HPD edge re-enables
             * Flags=3 on the next poll without re-running open_port. */
            TgGpuRecordValue("DockStatusInvalidHpdPoll",1);
        } else {
            d->Epoch=b->Epoch;d->Lanes=b->Lanes;d->FailedEpoch=FALSE;
        }
    }
    if(d->FailedEpoch&&d->BlockedEpoch==d->Epoch)return;
    if(!d->Aux.ready) {
        d->LastStatus=open_port(d);TgGpuRecordValue("DockOpenStatus",(long)d->LastStatus);if(d->LastStatus!=STATUS_SUCCESS)goto failed;
    }
    bool hpd=false;
    if(tg_dpaux_hpd(&d->Aux,&hpd)!=TG_AUX_OK){d->LastStatus=STATUS_IO_DEVICE_ERROR;goto failed;}
    TgGpuRecordValue("DockHpd",hpd?1:0);
    TgGpuRecordValue("DockAuxReady",d->Aux.ready?1:0);
    d->DockHpd=hpd?1:0;d->HpdProbed=TRUE;
    if(!hpd) {
        d->LinkFailures=0;d->LinkRetryAfter=0;
        /* Keep the next poll probing through AUX; retire() closes AUX on a
         * real unplug, in which case HpdProbed=0 lets one open_port probe run. */
        d->HpdProbed=FALSE;
        if(TgGpuDockConnected(d->Adapter)) {
            cache_disconnected(d);d->LastStatus=retire(d);
        }
        return;
    }
    if(!TgGpuDockConnected(d->Adapter)) {
        d->LastStatus=discover(d);if(d->LastStatus!=STATUS_SUCCESS)goto failed;
    }
    TgGpuRecordValue("DockConnected",TgGpuDockConnected(d->Adapter)?1:0);TgGpuRecordValue("DockModes",(long)TgGpuDockModes(d->Adapter));
    TgGpuRecordValue("DockLinkTrained",d->Link.trained?1:0);
    TgGpuRecordValue("DockSelected",d->Selected?1:0);
    TgGpuRecordValue("DockNotified",d->Notified?1:0);
    if(d->Link.trained) {
        enum tg_dp_link_result lr=tg_dp_link_step(&d->Link);TgGpuRecordValue("DockLinkStep",(long)lr);
        if(lr!=TG_DP_OK){d->LastStatus=STATUS_IO_DEVICE_ERROR;goto failed;}
    }
    return;
failed:
    TgGpuRecordValue("DockLastStatus",(long)d->LastStatus);
    cache_disconnected(d);
    if(d->LinkFailures<8)d->LinkFailures++;
    d->FailedEpoch=TRUE;d->BlockedEpoch=d->Epoch;
    (VOID)retire(d);
}
static VOID NTAPI dock_thread(PVOID context)
{
    TG_GPU_DOCK *d=context;
    /* A completed suspend/reset retired the old link. If Windows had seen it
     * connected, report the retired state before rediscovery/reconfiguration. */
    notify(d);
    for(;;) {
        NTSTATUS s=lock(&d->Gate);BOOLEAN done=FALSE;
        if(s==STATUS_SUCCESS) {
            if(InterlockedCompareExchange(&d->Stopping,0,0)) {
                cache_disconnected(d);d->LastStatus=retire(d);
                done=!owned(d);
                if(done)close_files(d);
            } else poll_port(d);
            unlock(&d->Gate);
        }
        if(done)break;
        notify(d);
        LARGE_INTEGER interval={.QuadPart=-2500000};
        (VOID)KeWaitForSingleObject(&d->Wake,Executive,KernelMode,FALSE,&interval);
    }
    PsTerminateSystemThread(STATUS_SUCCESS);
}
NTSTATUS TgGpuDockStart(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    if(!d->Initialized||!a->Resources.DockAvailable||!a->Panel.Dc.owned||
       !a->Engine.Dxgk.DxgkCbIndicateChildStatus)return STATUS_NOT_SUPPORTED;
    NTSTATUS s=lock(&d->LifeGate);if(s!=STATUS_SUCCESS)return s;
    if(d->Thread) {s=STATUS_DEVICE_BUSY;goto done;}
    if(owned(d)){s=STATUS_INVALID_DEVICE_STATE;goto done;}
    d->Target=a->Panel.Boot.TargetId==0?1:0;d->FailedEpoch=FALSE;
    d->DesiredMode=0;d->LinkFailures=0;d->LinkRetryAfter=0;
    d->DockHpd=0;d->HpdProbed=0;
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
ULONG TgGpuDockModes(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;if(!d->Initialized)return 0;
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);ULONG mask=d->Connected?d->ModeMask:0;
    KeReleaseSpinLock(&d->CacheLock,irql);return mask;
}
BOOLEAN TgGpuDockConnected(TG_GPU_ADAPTER *a)
{return TgGpuDockModes(a)!=0;}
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
    d->Pending=(TG_DOCK_FLIP){0};d->Displayed=(TG_DOCK_FLIP){0};
    /* Retain ISR access even if a partial enable cannot yet be undone. */
    InterlockedExchange(&d->Published,TRUE);
    x->Status=STATUS_IO_DEVICE_ERROR;
    if(!tg_dp_video_vblank(&d->Video,!d->Stopping&&
        (d->Adapter->Panel.NotifyVBlank||d->Adapter->Panel.NotifyMpoVBlank)))return TRUE;
    tg_t214_dc_set_vblank(&d->Adapter->Panel.Dc,false);
    InterlockedExchange(&d->Selected,TRUE);x->Status=STATUS_SUCCESS;return TRUE;
}
static BOOLEAN select_panel(PVOID context)
{
    TG_GPU_DOCK *d=context;InterlockedExchange(&d->Selected,FALSE);
    TG_GPU_PANEL *panel=&d->Adapter->Panel;
    tg_t214_dc_set_vblank(&panel->Dc,!panel->Stopping&&(panel->NotifyVBlank||panel->NotifyMpoVBlank));
    return TRUE;
}
NTSTATUS TgGpuDockSetTarget(TG_GPU_ADAPTER *a,ULONG target,ULONG mode,BOOLEAN active)
{
    TgGpuRecordValue("DockSetTargetActive",active?1:0);TgGpuRecordValue("DockSetTargetMode",(long)mode);
    TgGpuRecordValue("DockSetTargetTarget",(long)target);
    TG_GPU_DOCK *d=&a->Dock;
    BOOLEAN external=TgGpuDockTarget(a,target);
    TgGpuRecordValue("DockSetTargetExternal",external?1:0);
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
    if(!external&&active&&InterlockedCompareExchange(&d->PanelHidden,0,0))
        return STATUS_DEVICE_NOT_READY;
    if(!d->Reported)return external?STATUS_DEVICE_NOT_READY:TgGpuPanelSetTargetActive(a,active);
    NTSTATUS s=lock(&d->Gate);if(s!=STATUS_SUCCESS)return s;
    if(!active&&external!=(d->Selected!=FALSE)) {
        s=external?STATUS_SUCCESS:TgGpuPanelSetTargetActive(a,FALSE);goto done;
    }
    if(!external||!active) {
        d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;
        if(s==STATUS_SUCCESS) {
            if(external)InterlockedExchange(&d->Selected,TRUE);
            else s=TgGpuPanelSynchronize(a,select_panel,d);
            if(s==STATUS_SUCCESS)s=TgGpuPanelSetTargetActive(a,!external&&active);
        }
        goto done;
    }
    if(cancelled(d)||d->DisconnectPending||d->FailedEpoch||!TgGpuDockConnected(a)||
       !(TgGpuDockModes(a)&mode)||!tg_dp_mode(mode)) {
        s=STATUS_DEVICE_NOT_READY;goto done;
    }
    if(d->Published&&d->ActiveMode==mode){s=STATUS_SUCCESS;goto done;}
    d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;if(s!=STATUS_SUCCESS)goto done;
    s=TgGpuPanelPark(a);if(s!=STATUS_SUCCESS)goto done;
    const struct tg_sor_io sor={d,sor_read,sor_write,pad,spread,macro,now_us,delay_us,cancelled};
    if(!d->Sor.ready&&tg_sor_open(&d->Sor,&sor,a->Resources.DockBoard)!=TG_SOR_OK) {
        s=STATUS_IO_DEVICE_ERROR;goto failed;
    }
    const struct tg_dp_link_io link={d,link_config,link_pattern,link_drive,now_us,delay_us,cancelled};
    enum tg_dp_link_result r=tg_dp_link_begin(&d->Link,&d->Aux,&link,a->Resources.DockBoard,d->Lanes,tg_dp_mode(mode)->pixel_khz);
    while(r==TG_DP_WAIT) {
        uint64_t now=now_us(d);
        if(d->Link.due>now)delay_us(d,(ULONG)(d->Link.due-now));
        r=tg_dp_link_step(&d->Link);
    }
    if(r!=TG_DP_OK){s=STATUS_IO_DEVICE_ERROR;goto failed;}
    const struct tg_dp_video_io video={d,video_read,video_write,now_us,delay_us,cancelled};
    if(tg_dp_video_start(&d->Video,&video,mode,d->Link.rate,d->Link.lanes,d->Link.enhanced)!=TG_DP_VIDEO_OK) {
        s=STATUS_IO_DEVICE_ERROR;goto failed;
    }
    d->ActiveMode=mode;DOCK_INTERRUPT_ACTION publication={d,STATUS_UNSUCCESSFUL};
    s=TgGpuPanelSynchronize(a,publish,&publication);
    if(s==STATUS_SUCCESS)s=publication.Status;
    if(s!=STATUS_SUCCESS)goto failed;
    d->DesiredMode=mode;d->LinkFailures=0;d->LinkRetryAfter=0;
    goto done;
failed:
    /* F9.2: a link/activation failure is a mode-set failure, not an unplug.
     * Keep the child connected so the OS reverts its topology, and retry with
     * an exponential per-plug backoff instead of a 3 s disconnect/reconnect
     * storm. Do not cache_disconnected() here. */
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
done:d->LastStatus=s;TgGpuRecordValue("DockSetTargetResult",(long)s);unlock(&d->Gate);return s;
}

static BOOLEAN latched(TG_GPU_DOCK *d)
{
    uint64_t address;unsigned pitch;bool visible;
    if(!tg_dp_video_latched(&d->Video,&address,&pitch,&visible))return FALSE;
    if(d->Pending.Address==address&&d->Pending.Pitch==pitch&&d->Pending.Visible==(BOOLEAN)visible) {
        d->Displayed=d->Pending;d->Pending=(TG_DOCK_FLIP){0};
    } else if(d->Displayed.Address!=address||d->Displayed.Pitch!=pitch||d->Displayed.Visible!=(BOOLEAN)visible)
        d->Displayed=(TG_DOCK_FLIP){.Address=address,.Pitch=pitch,.Visible=visible};
    return TRUE;
}
typedef struct {TG_GPU_DOCK *Dock;TG_DOCK_FLIP Flip;NTSTATUS Status;BOOLEAN Confirm;} DOCK_FLIP_ACTION;
static BOOLEAN flip_action(PVOID context)
{
    DOCK_FLIP_ACTION *x=context;TG_GPU_DOCK *d=x->Dock;
    if(!d->Published||!d->Selected||d->Stopping){x->Status=STATUS_DEVICE_NOT_READY;return TRUE;}
    BOOLEAN active=latched(d);
    if(x->Confirm) {
        x->Status=active&&d->Displayed.Address==x->Flip.Address&&d->Displayed.Pitch==x->Flip.Pitch&&
            d->Displayed.Visible==x->Flip.Visible&&d->Displayed.PresentId==x->Flip.PresentId?STATUS_SUCCESS:STATUS_PENDING;
        return TRUE;
    }
    if(d->Pending.Address){x->Status=STATUS_DEVICE_BUSY;return TRUE;}
    if(!x->Flip.Address) {
        if(x->Flip.Visible){x->Status=STATUS_INVALID_PARAMETER;return TRUE;}
        if(!active||!d->Displayed.Address){x->Status=STATUS_SUCCESS;return TRUE;}
        x->Flip.Address=d->Displayed.Address;x->Flip.Pitch=d->Displayed.Pitch;
    }
    x->Flip.Visible=x->Flip.Visible&&d->Adapter->Panel.SourceVisible;
    enum tg_dp_video_result r=tg_dp_video_queue(&d->Video,x->Flip.Address,x->Flip.Pitch,x->Flip.Visible!=FALSE);
    x->Status=r==TG_DP_VIDEO_OK?STATUS_SUCCESS:r==TG_DP_VIDEO_BUSY?STATUS_DEVICE_BUSY:STATUS_IO_DEVICE_ERROR;
    if(r==TG_DP_VIDEO_OK)d->Pending=x->Flip;
    return TRUE;
}
NTSTATUS TgGpuDockFlip(TG_GPU_ADAPTER *a,const TG_DOCK_FLIP *flip,BOOLEAN wait)
{
    if(wait&&KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;
    DOCK_FLIP_ACTION x={.Dock=&a->Dock,.Flip=*flip,.Status=STATUS_UNSUCCESSFUL};
    if(KeGetCurrentIrql()>DISPATCH_LEVEL){(VOID)flip_action(&x);return x.Status;}
    const ULONGLONG deadline=KeQueryInterruptTime()+500000;
    for(;;) {
        NTSTATUS s=TgGpuPanelSynchronize(a,flip_action,&x);if(s!=STATUS_SUCCESS)return s;
        if(!wait)return x.Status;
        if(x.Confirm&&x.Status==STATUS_SUCCESS)return STATUS_SUCCESS;
        if(!x.Confirm&&x.Status==STATUS_SUCCESS) {
            if(!x.Flip.Address)return STATUS_SUCCESS;
            x.Confirm=TRUE;
        } else if(x.Status!=STATUS_DEVICE_BUSY&&x.Status!=STATUS_PENDING)return x.Status;
        if(KeQueryInterruptTime()>=deadline)return STATUS_IO_TIMEOUT;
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
NTSTATUS TgGpuDockSetVisibility(TG_GPU_ADAPTER *a,BOOLEAN visible)
{
    TG_GPU_DOCK *d=&a->Dock;if(!d->Reported)return TgGpuPanelSetVisibility(a,visible);
    NTSTATUS s=lock(&d->Gate);if(s!=STATUS_SUCCESS)return s;
    if(!d->Selected||!d->Published){s=TgGpuPanelSetVisibility(a,visible);unlock(&d->Gate);return s;}
    DOCK_VISIBILITY x={.Dock=d,.Visible=visible};
    const ULONGLONG deadline=KeQueryInterruptTime()+500000;
    do {
        s=TgGpuPanelSynchronize(a,visibility,&x);if(s!=STATUS_SUCCESS||x.Have||!d->Published)break;
        if(!d->Pending.Address)break;
        delay_us(d,1000);
    }while(KeQueryInterruptTime()<deadline);
    if(s==STATUS_SUCCESS&&x.Have)s=TgGpuDockFlip(a,&x.Flip,TRUE);
    else if(s==STATUS_SUCCESS&&d->Pending.Address)s=STATUS_IO_TIMEOUT;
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
    (VOID)latched(d);
    if(!d->Selected||d->Stopping)return TRUE;
    const DXGKRNL_INTERFACE *dxgk=&a->Engine.Dxgk;
    if(a->Panel.NotifyMpoVBlank) {
        DXGK_MULTIPLANE_OVERLAY_VSYNC_INFO2 plane={.PresentId=d->Displayed.PresentId};
        DXGKARGCB_NOTIFY_INTERRUPT_DATA data={.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2,
            .CrtcVsyncWithMultiPlaneOverlay2={.VidPnTargetId=d->Target,.PhysicalAdapterMask=1,
                .MultiPlaneOverlayVsyncInfoCount=plane.PresentId?1:0,.pMultiPlaneOverlayVsyncInfo=plane.PresentId?&plane:NULL},
            .Flags={.ValidPhysicalAdapterMask=1}};
        dxgk->DxgkCbNotifyInterrupt(dxgk->DeviceHandle,&data);
    }
    if(a->Panel.NotifyVBlank) {
        DXGKARGCB_NOTIFY_INTERRUPT_DATA data={.InterruptType=DXGK_INTERRUPT_CRTC_VSYNC,
            .CrtcVsync={.VidPnTargetId=d->Target,.PhysicalAddress={.QuadPart=(LONGLONG)d->Displayed.Address}}};
        dxgk->DxgkCbNotifyInterrupt(dxgk->DeviceHandle,&data);
    }
    if(a->Panel.NotifyVBlank||a->Panel.NotifyMpoVBlank)(VOID)dxgk->DxgkCbQueueDpc(dxgk->DeviceHandle);
    return TRUE;
}
