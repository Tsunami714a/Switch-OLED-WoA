/* SPDX-License-Identifier: MIT
 *
 * Local bring-up tracing.
 *
 * Two paths, because the display DDIs run at different IRQLs:
 *   - PASSIVE callers append straight to the file, so a hang still leaves the
 *     last step on disk.
 *   - Raised-IRQL callers (SetVidPnSourceAddress, MPO3, the fault ISR) must
 *     never touch a file; they publish into a ring that a PASSIVE caller drains.
 *
 * Each slot carries a sequence number stamped after the payload is written, so
 * a consumer never reads a slot that is still being filled.
 */
#include <ntifs.h>

/* Published by the paging dispatch path and sampled by the PASSIVE heartbeat.
 * Upstream moved paging dispatch into TgGpuBuildPagingRequest and dropped the
 * definition; the diagnostics backend still reads it. */
volatile LONG TgGpuPagingInFlight;

#define TG_TRACE_RING 1024

typedef struct {
    volatile LONG Seq;      /* index+1 once the payload below is complete */
    unsigned long Id;
    unsigned long Value;
    unsigned char HasValue;
} TG_TRACE_SLOT;

static volatile LONG g_head;
static LONG g_tail;
static TG_TRACE_SLOT g_ring[TG_TRACE_RING];

static VOID write_line(ULONG id, ULONG value, BOOLEAN has_value)
{
    UNICODE_STRING path; OBJECT_ATTRIBUTES oa; IO_STATUS_BLOCK iosb; HANDLE f = NULL;
    char line[48]; ULONG n = 0; ULONG v; char tmp[12]; ULONG k;
    v = id; k = 0;
    do { tmp[k++] = (char)('0' + (v % 10)); v /= 10; } while (v);
    while (k) line[n++] = tmp[--k];
    if (has_value) {
        line[n++] = ':';
        v = value; k = 0;
        do { tmp[k++] = (char)('0' + (v % 10)); v /= 10; } while (v);
        while (k) line[n++] = tmp[--k];
    }
    line[n++] = '\r'; line[n++] = '\n';
    RtlInitUnicodeString(&path, L"\\??\\C:\\swagent\\step.log");
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (!NT_SUCCESS(ZwCreateFile(&f, FILE_APPEND_DATA | SYNCHRONIZE, &oa, &iosb, NULL,
            FILE_ATTRIBUTE_NORMAL, FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_OPEN_IF,
            FILE_SYNCHRONOUS_IO_NONALERT | FILE_WRITE_THROUGH, NULL, 0)))
        return;
    (VOID)ZwWriteFile(f, NULL, NULL, NULL, &iosb, line, n, NULL, NULL);
    ZwClose(f);
}

static VOID drain(void)
{
    ULONG budget = 64;   /* bounded: the fault ISR can outrun the card */
    if (KeGetCurrentIrql() != PASSIVE_LEVEL) return;
    /* Drop what a long stall left behind rather than wedging the consumer. */
    if ((ULONG)(g_head - g_tail) > TG_TRACE_RING)
        g_tail = g_head - TG_TRACE_RING;
    while (budget--) {
        LONG slot = g_tail % TG_TRACE_RING;
        if (g_ring[slot].Seq != g_tail + 1) break;   /* not published yet */
        write_line(g_ring[slot].Id, g_ring[slot].Value, g_ring[slot].HasValue != 0);
        g_tail++;
    }
}

/* Every ring entry used to be appended to C:\swagent\step.log with an
 * open/write/close per line and FILE_WRITE_THROUGH, up to 64 lines per call.
 * On the microSD system disk that stalls the graphics thread for hundreds of
 * milliseconds per present or submit, which is exactly the per-operation cost
 * measured on hardware. Default off; a bring-up run opts in with
 * Parameters\StepLog = 1 (read once, PASSIVE only). */
static volatile LONG g_file_log = -1;

static BOOLEAN file_log_enabled(void)
{
    LONG v = g_file_log;
    if (v >= 0)
        return v > 0;
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return FALSE;
    v = 0;
    {
        static WCHAR key_path[] =
            L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\tegragpurender\\Parameters";
        static WCHAR value_name_text[] = L"StepLog";
        UNICODE_STRING path, value_name;
        OBJECT_ATTRIBUTES oa;
        HANDLE key = NULL;
        ULONG returned = 0;
        UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG) + 8];
        RtlInitUnicodeString(&path, key_path);
        InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
        if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &oa))) {
            RtlInitUnicodeString(&value_name, value_name_text);
            if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                    buffer, sizeof(buffer), &returned)) &&
                returned >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG) &&
                *(PULONG)((KEY_VALUE_PARTIAL_INFORMATION *)buffer)->Data)
                v = 1;
            ZwClose(key);
        }
    }
    InterlockedExchange(&g_file_log, v);
    return v > 0;
}

static VOID push(ULONG id, ULONG value, BOOLEAN has_value)
{
    if (!file_log_enabled())
        return;
    LONG i = InterlockedIncrement(&g_head) - 1;
    LONG slot = i % TG_TRACE_RING;
    /* Invalidate, fill, then publish: a reader that sees Seq==i+1 sees the data. */
    g_ring[slot].Seq = 0;
    KeMemoryBarrier();
    g_ring[slot].Id = id;
    g_ring[slot].Value = value;
    g_ring[slot].HasValue = has_value ? 1 : 0;
    KeMemoryBarrier();
    g_ring[slot].Seq = i + 1;
    drain();
}

void TgGpuTraceRing(unsigned long id) { push((ULONG)id, 0, FALSE); }
void TgGpuTraceRingValue(unsigned long id, unsigned long value) { push((ULONG)id, (ULONG)value, TRUE); }
void TgGpuStepTrace(unsigned long id) { push((ULONG)id, 0, FALSE); }
void TgGpuTraceRingStart(void) { }
void TgGpuTraceRingStop(void) { }
void TgGpuRequestChildIndicate(void) { }
/* Named bring-up records go to the service key, not just the ring: the ring
 * only carries numeric ids, so a value read after the fact ("which child UID
 * did the firmware hand us?") is unrecoverable from it. Registry writes need
 * PASSIVE, so a raised-IRQL caller keeps the ring-only behaviour. */
static void write_named_raw(const char *name, long value)
{
    WCHAR wname[64];
    ULONG i = 0;
    ULONG data = (ULONG)value;
    if (!name || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;
    while (name[i] && i < RTL_NUMBER_OF(wname) - 1) {
        wname[i] = (WCHAR)(UCHAR)name[i];
        i++;
    }
    wname[i] = 0;
    /* AUDIT2 C / build39.3: RtlWriteRegistryValue did not reliably create
     * previously-missing names, so the new tripwires never appeared. Open (or
     * create) the Parameters key with KEY_SET_VALUE and use ZwSetValueKey,
     * which creates a missing value and overwrites an existing one. */
    UNICODE_STRING key_path, value_name;
    RtlInitUnicodeString(&key_path,
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\tegragpurender\\Parameters");
    RtlInitUnicodeString(&value_name, wname);
    OBJECT_ATTRIBUTES oa;
    InitializeObjectAttributes(&oa, &key_path,
        OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    HANDLE key = NULL;
    ULONG disposition = 0;
    NTSTATUS status = ZwCreateKey(&key, KEY_SET_VALUE, &oa, 0, NULL,
        REG_OPTION_NON_VOLATILE, &disposition);
    if (NT_SUCCESS(status) && key) {
        status = ZwSetValueKey(key, &value_name, 0, REG_DWORD, &data, sizeof(data));
        ZwClose(key);
        if (NT_SUCCESS(status))
            return;
    }
    /* Last-resort fallback for environments where the direct key open fails. */
    (VOID)RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"tegragpurender\\Parameters",
                                wname, REG_DWORD, &data, sizeof(data));
}

#define TG_NAMED_MAX 48
static const char *volatile g_named_seen[TG_NAMED_MAX];
static volatile LONG g_named_count;

/* Only the first occurrence of a name reaches the registry: Present, submit
 * and scanout call in per frame and a registry write there would dominate the
 * frame time. Later occurrences keep the ring-only path. */
static void record_named(const char *name, long value)
{
    LONG count, slot;
    /* A stale prototype once handed us the integer 1 as a string pointer.
     * Never dereference something that cannot be a static literal. */
    if (!name || (ULONG_PTR)name < 0x10000 || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;
    count = g_named_count;
    if (count > TG_NAMED_MAX)
        count = TG_NAMED_MAX;
    for (slot = 0; slot < count; slot++)
        if (g_named_seen[slot] == name)
            return;
    slot = InterlockedIncrement(&g_named_count) - 1;
    if (slot >= TG_NAMED_MAX)
        return;
    g_named_seen[slot] = name;
    write_named_raw(name, value);
}

/* A value left over from the previous activation must not read as "this boot
 * called that DDI". StartDevice stamps every tripwire with the sentinel first. */
#define TG_TRIPWIRE_UNSET 0xDEADL
void TgGpuResetTripwires(void)
{
    static const char *const names[] = {
        "QChildRelations", "QChildRelationsBytes", "BootTargetId", "BootAcpiId",
        "QChildStatus", "QChildStatusUid", "QChildStatusType",
        "QDevDesc", "QDevDescUid", "RecModes", "RecModesTarget",
        "IsSupVidPn", "IsSupVidPnResult", "QHwCaps", "EnumCofunc",
        "commit_vidpn", "set_timings", "update_active_path", "source_visibility",
        "ChildIndicated", "PanelStatus",
        "PanelRes", "PanelRegs", "PanelSeg", "PanelAcq", "PanelSync", "PanelDc",
        "PanelBootW", "PanelBootH", "PanelBootPitch", "PanelBootFmt",
        "PanelBootBase", "PanelBootTarget", "PanelBootAcpi",
        "KmdBuild", "BootId",
        "DockRecFvp", "DockRecFvpReason", "DockRecFvpDock", "DockRecFvpTarget",
        "DockRecFvpMask", "DockRecFvpStatus", "DockRecFvpStep",
        "SetTimingsPathCount", "SetTimingsActiveCount", "SetTimingsActiveTarget",
        "SetTimingsDeactivateStatus",
        "DockLinkFailures", "DockLinkRetryMs", "DockLinkBackoff",
        "DockSetTargetMappedMode", "DockPowerState", "DockPowerD0Skip",
        "DockHpdGate", "DockHpdProbed", "DockFlagsGate",
        "DockNotifyAttempt", "DockNotifyReady", "DockStatusInvalidHpdPoll",
        "DockChildren", "DockAvailable", "DockStartStatus",
        "DockFiles", "DockBatteryStatus", "DockDpUp", "DockDpFlags", "DockDpEpoch",
        "DockOpenStatus", "DockClaimStatus", "DockHpdRead1", "DockHpdRead2",
        "DockHpdValue", "DockQueryAddress", "DockQueryValue", "DockSmmuRead",
        "DockSmmuValue", "DockAsidRead", "DockAsidValue", "DockDpEnable",
        "DockClockResult", "DockAuxResult", "DockHpd", "DockAuxReady",
        "DockCapsResult", "DockCaps0", "DockCaps1", "DockCaps2", "DockCaps14",
        "DockCapsExtResult", "DockCapsCheck", "DockPowerRead", "DockSinkPower",
        "DockPowerWrite", "DockEdidResult", "DockDiscoverMask", "DockConnected",
        "DockModes", "DockLinkTrained", "DockSelected", "DockNotified",
        "DockLinkStep", "DockLastStatus", "DockNotifyChildStatus",
        "DockSetTargetActive", "DockSetTargetMode", "DockSetTargetTarget",
        "DockSetTargetExternal", "DockSetTargetResult",
        "QChildStatusConnected",
        "IsSupVidPnPaths", "IsSupVidPnTargets", "IsSupVidPnTarget0", "IsSupVidPnTarget1",
        "IsSupVidPnRot0", "IsSupVidPnRot1", "IsSupVidPnScale0", "IsSupVidPnScale1",
        "EnumPaths", "EnumTarget", "EnumTarget0", "EnumTarget1", "EnumInternalTarget", "EnumResult",
        "ValidatePaths", "ValidateTarget", "ValidateExternal", "ValidateResult",
        "DockKmdEpoch", "DockBatteryValid", "DockBatteryLanes", "DockProvider", "DockCallbackMode",
        "IsSupVidPnReason", "IsSupVidPnSrc0", "IsSupVidPnSrc1",
        "IsSupVidPnActive0", "IsSupVidPnActive1", "EnumSrc0", "EnumSrc1",
        "CommitPoweredOff",
        "RotSupport", "RotSupport0", "RotSupport1", "PathRot", "PathRot0", "PathRot1",
        "EnumPivot", "EnumPivotTarget",
        "IsSupExt", "IsSupExtPerPath", "IsSupExtSrc", "IsSupExtTgt",
        "IsSupExtSrcPinned", "IsSupExtTgtPinned", "IsSupExtMask",
        "IsSupExtReqPinned", "IsSupExtStatus",
        "QChildStatusDockTarget", "QChildStatusTgDock", "QChildStatusPanelHidden",
        "ChildIndicateConnected", "ChildIndicatedCount", "ConnectIndicated",
        "QChildStatusEarly", "QChildStatusCalls", "QChildStatusReturnStatus",
        "QChildRelationsCount", "QChildUid1", "QChildRelationsDock",
        "QChildRelationsCalls", "QChildRelationsWake", "QChildOptActive",
        "ChildIndicateReturn",
        "DockOpenStage", "DockQueryStatus", "DockHpdReadFail", "DockHpdCheck",
        "DockDpEnableIgnored", "DockModeFallback", "DockOnline",
        "DockSetTargetOpenStatus",
        "SourceCount", "IsSupTopology", "IsSupResult", "IsSupReason",
        "EnumTopology", "SetTimingsSrc0", "SetTimingsSrc1", "SetTimingsActiveSource",
        "DockSetTargetSource", "B15Target0", "B15Selected", "B15PanelHidden",
        "ValidateTopology",
        "VisSource", "VisVisible", "VisApplied", "VisSource0", "VisSource1",
        "DockActiveSource", "DockSourceVisible", "PanelSourceVisible",
        "VisReset", "VisIgnoredSource", "VisActiveSource",
        "DockFlipIrql", "DockFlipWait", "DockFlipPhase",
        "DockFlipSyncStatus", "DockFlipSyncFallback",
        "PrimCalls", "PrimSource", "PrimModeChange", "PrimHasAlloc", "PrimAddr", "PrimResult",
        "PresentCalls", "PresentFlags", "PresentDma", "PresentFlip", "PresentResult",
        "PresentBlt", "PresentWindow", "PresentResultLast",
        "PresentFlipMode", "PresentFlipHandled", "PresentFlipAddr", "PresentFlipResult",
        "PresentFlipAfterCopy", "PresentDstAddr", "PresentSrcAddr", "PresentDstPitch",
        "MpoExternalCalls", "MpoPlane1Calls", "MpoEnabled1Calls", "FlipEnterCalls",
        "PresentDstScanAddr", "PresentDstScanPitch", "PresentDstResolveFallback",
        "PresentShadowToPrimary", "PresentCopySrc", "PresentCopyDst", "PresentCopyStatus",
        "DstFormat", "DisplayedFormat", "MpoFormat", "MpoPitch",
        "PFModeRead", "PFAction", "PresentCopyPitch", "PresentCopyFormat",
        "PresentSource", "PresentGdi", "PresentPid",
        "PresentSource0Calls", "PresentSource1Calls", "PresentExternalCalls",
        "DockLinkStage", "DockFailDesiredMode", "DockFailActiveMode", "DockFailPublished",
        "DockFailSelected", "DockFailTrained", "DockFailHpd", "DockFailEdid",
        "DockKeepFrame", "DockKeepFrameResult", "DockLinkPollFailures",
        "PresentDstAllocSeg", "PresentDstAllocOff", "PresentDstAllocBytes",
        "PresentDstAllocWidth", "PresentDstAllocHeight", "PresentDstAllocPitch", "PresentDstAllocFormat",
        "PresentDstGetStatus", "PresentDstResolveStatus",
        "PresentCopyDone", "PresentFlipDeferred",
        "VideoReady", "VideoModeW", "VideoModeH", "VideoPitch", "VideoAddrLow",
        "DockWaitMs", "DockWaitResult", "DockWaitOnline",
        "PrimResultLast", "MpoResultLast", "MpoPlaneLast", "MpoEnabledLast",
        "MpoNativeRejectLast", "MpoFallbackLast", "MpoAddrLast", "PrimAddrLast",
        "DockVideoQueueLastResult", "DockVideoLatchedAddr", "DockVideoLatchedVisible",
        "MpoCalls", "MpoPlaneCount", "MpoSource", "MpoEnabled", "MpoAddr", "MpoResult",
        "MpoNativeReject", "MpoFallback", "MpoCapsCalls", "MpoCapsSource",
        "CheckMpoCalls", "CheckMpoPlaneCount", "CheckMpoSource", "CheckMpoSupported", "CheckMpoResult",
        "FlipEnterCalls", "FlipRejectReason", "FlipToDockCalls", "DockFlipReapplyCalls", "FlipOrigin",
        "DockPublished", "DockDisplayedAddr", "DockDisplayedPitch", "DockDisplayedVisible",
        "DockPendingAddr", "DockPendingPitch", "DockPendingVisible",
        "DockVideoLatchedAddr", "DockVideoLatchedVisible",
        "DockVideoQueueCalls", "DockVideoQueueLastResult", "DockVblankAckCount",
        "DockFlipCalls", "DockFlipVisibleIn", "DockFlipVisibleOut", "DockFlipReject",
        "DockFlipStorageW", "DockFlipStorageH", "DockFlipStoragePitch",
        "DockFlipModeW", "DockFlipModeH", "DockFlipAddr", "DockFlipSource",
        "DockFlipLastResult",
        "EnumSawTarget1", "EnumSawExternal", "EnumPathsMax", "EnumCount",
        "IsSupExtCount", "IsSupExtResult1", "ValidateSeen", "ValidateResultLast",
        "CommitSeen", "SetTimingsSeen", "SetTargetSeen",
        "DockPollCount", "DockGateFails", "DockPollStage",
        "DockReqPendingOp", "DockReqPendingAddr", "DockReqPendingMs",
        "DockRetireStatus", "DockRetireFails",
        "DockDpCbCount", "DockDpCbLastUp", "DockDpCbAgeMs",
        "DockGate", "DockHpdLatched",
        "PresentFlipPassExt", "ExtMpoCalls", "ExtMpoStage", "ExtMpoStatus",
        "ExtMpoFirstStage", "ExtMpoFirstStatus", "ExtMpoRejects",
        "ExtMpoW", "ExtMpoH", "ExtMpoPitch", "ExtMpoRot",
        "ExtPrimCalls", "ExtPrimModeChange", "ExtPrimHasAlloc", "ExtPrimStage", "ExtPrimStatus",
        "VsyncMpo2Count", "VsyncCrtcCount", "VsyncPidLast",
        "PanelPendingPidAtPark", "PanelDisplayedPidAtPark",
        "PreSelected", "PrePublished", "PreTrained", "PreActiveMode",
        "DockFailStep", "DockFailLinkErr", "DockFailAuxErr", "DockFailPhase",
        "DockFailCrMask", "DockFailSinkPower", "DockFailRate", "DockFailLanes", "DockFailHpdReal",
        "PollFailLinkErr", "PollFailAuxErr", "PollLinkFails",
        "DockRetrainCount", "DockRetrainFails", "DockWarmRetry",
        "PubNotifyVBlank", "PubNotifyMpo", "DockHpdLowMs", "RetrainKeepValid",
        "DockDpcd005", "DockSinkCount", "DockDfp0",
        "DispPix0", "DispNz", "MpoPix0", "MpoNz", "PendPix0", "PendNz",
        "RegFetch", "Reg40", "Reg41", "RegVblank", "RegSor16",
        "DockEvt0", "DockEvt1", "DockEvt2", "DockEvt3",
        "DockEvt4", "DockEvt5", "DockEvt6", "DockEvt7", "DockEvtIdx",
    };
    ULONG i;
    /* Bypass the first-occurrence cache on purpose: these names are distinct
     * literals from the call sites, and they must not consume its budget. */
    for (i = 0; i < RTL_NUMBER_OF(names); i++)
        write_named_raw(names[i], TG_TRIPWIRE_UNSET);
    /* F14: identify the image and this boot without relying on DriverVersion. */
    write_named_raw("KmdBuild", 3930);
    write_named_raw("BootId", (long)(KeQueryInterruptTime() / 10000000ULL));
    /* Canary: proves the reset path itself ran this boot. Canary names are
     * deliberately not in names[] so the per-site canaries survive reset. */
    write_named_raw("KmdCanaryReset", 3930);
}

/* Submission and present paths run this on their first transaction, possibly
 * with a spinlock held: a registry write there can page or block and deadlock
 * the first GPU transaction. Those sites keep the ring only. */
void TgGpuRecordRingOnly(const char *name, long value)
{ UNREFERENCED_PARAMETER(name); push(7000u + ((ULONG)value & 0xFFu), 0, FALSE); }

/* Last-writer-wins named value: used for counters and phase timings where the
 * newest sample is the interesting one. */

/* 39.12: opt-in escape hatch. Default 0 = QueryChildStatus returns NOT_READY
 * before EDID. Setting QChildOptimistic=1 in
 * \Registry\Machine\System\CurrentControlSet\Services\tegragpurender\Parameters
 * makes an early query return Connected=TRUE (no QChildStatusEarly trace). */
BOOLEAN TgGpuQueryChildOptimistic(void)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return FALSE;
    ULONG v = 0; /* 39.30: not-present defaults to strict; overwritten by config */
    static WCHAR key_path[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\tegragpurender\\Parameters";
    static WCHAR value_name_text[] = L"QChildOptimistic";
    UNICODE_STRING path, value_name;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    ULONG returned = 0;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG) + 8];
    RtlInitUnicodeString(&path, key_path);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &oa))) {
        RtlInitUnicodeString(&value_name, value_name_text);
        if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                buffer, sizeof(buffer), &returned)) &&
            returned >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG))
            v = *(PULONG)((KEY_VALUE_PARTIAL_INFORMATION *)buffer)->Data;
        ZwClose(key);
    }
    return v != 0;
}

/* 39.22: PASSIVE-only forced writer that bypasses the first-occurrence cache.
 * The dock poll thread (PASSIVE) flushes IRQL-safe memory counters here so
 * DIRQL/DISPATCH updates (flip_action/latched/vblank/publish) are observable. */
/* 39.24: PresentFlipCfg is the CONFIG value (never written by trace/reset):
 *   0/1 = A: external Present Flip -> NOT_SUPPORTED; external Present Blt ->
 *            after-copy TgGpuDockFlip (re-arm video layer)
 *   2   = B: external Present Flip -> direct TgGpuDockFlip; external Blt after-copy flip
 *   3   = C: external Present Flip + Blt -> NOT_SUPPORTED (force SetVidPnSourceAddress/MPO)
 * The registry also contains the trace name PresentFlipMode (1=A,2=B,3=C); the
 * two names are deliberately distinct so trace writes cannot overwrite config. */
ULONG TgGpuQueryPresentFlipCfg(void)
{
    if (KeGetCurrentIrql() != PASSIVE_LEVEL)
        return 2;
    ULONG v = 0;
    static WCHAR key_path[] =
        L"\\Registry\\Machine\\System\\CurrentControlSet\\Services\\tegragpurender\\Parameters";
    static WCHAR value_name_text[] = L"PresentFlipCfg";
    UNICODE_STRING path, value_name;
    OBJECT_ATTRIBUTES oa;
    HANDLE key = NULL;
    ULONG returned = 0;
    UCHAR buffer[sizeof(KEY_VALUE_PARTIAL_INFORMATION) + sizeof(ULONG) + 8];
    RtlInitUnicodeString(&path, key_path);
    InitializeObjectAttributes(&oa, &path, OBJ_CASE_INSENSITIVE | OBJ_KERNEL_HANDLE, NULL, NULL);
    if (NT_SUCCESS(ZwOpenKey(&key, KEY_QUERY_VALUE, &oa))) {
        RtlInitUnicodeString(&value_name, value_name_text);
        if (NT_SUCCESS(ZwQueryValueKey(key, &value_name, KeyValuePartialInformation,
                buffer, sizeof(buffer), &returned)) &&
            returned >= FIELD_OFFSET(KEY_VALUE_PARTIAL_INFORMATION, Data) + sizeof(ULONG)) {
            v = *(PULONG)((KEY_VALUE_PARTIAL_INFORMATION *)buffer)->Data;
            /* 39.28: 1=A, 3=C, everything else (0/2/default) = B */
            if (v == 1) v = 1;
            else if (v == 3) v = 3;
            else v = 2;
        }
        ZwClose(key);
    }
    return v;
}

void TgGpuRecordValueForce(const char *name, long value)
{
    if (!name || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;
    write_named_raw(name, value);
}

void TgGpuRecordValue(const char *name, long value)
{
    if (!name || KeGetCurrentIrql() != PASSIVE_LEVEL)
        return;
    write_named_raw(name, value);
}

void TgGpuRecordStartStep(const char *name, long value)
{ record_named(name, value); push(7000u + ((ULONG)value & 0xFFu), 0, FALSE); }
void TgGpuRecordStageOnce(const char *name, long value)
{ record_named(name, value); push(7100u + ((ULONG)value & 0xFFu), 0, FALSE); }
