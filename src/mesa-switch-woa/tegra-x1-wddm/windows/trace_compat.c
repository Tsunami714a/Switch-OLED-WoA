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
    while (name[i] && i < RTL_NUMBER_OF(wname) - 1) {
        wname[i] = (WCHAR)(UCHAR)name[i];
        i++;
    }
    wname[i] = 0;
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
        "QDevDesc", "QDevDescUid", "RecModes", "RecModesTarget", "UpdLinkInfo",
        "IsSupVidPn", "IsSupVidPnResult", "QHwCaps", "EnumCofunc",
        "commit_vidpn", "set_timings", "update_active_path", "source_visibility",
        "SetPrimary", "SetPrimaryMpo", "QAI_Type", "QAI_Status", "QAI_FailType",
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
        "ChildIndicated",
        "DockHpdGate", "DockHpdProbed", "DockFlagsGate",
        "DockNotifyAttempt", "DockNotifyReady", "DockStatusInvalidHpdPoll",
        "DockChildren",
    };
    ULONG i;
    /* Bypass the first-occurrence cache on purpose: these names are distinct
     * literals from the call sites, and they must not consume its budget. */
    for (i = 0; i < RTL_NUMBER_OF(names); i++)
        write_named_raw(names[i], TG_TRIPWIRE_UNSET);
    /* F14: identify the image and this boot without relying on DriverVersion. */
    write_named_raw("KmdBuild", 391);
    write_named_raw("BootId", (long)(KeQueryInterruptTime() / 10000000ULL));
}

/* Submission and present paths run this on their first transaction, possibly
 * with a spinlock held: a registry write there can page or block and deadlock
 * the first GPU transaction. Those sites keep the ring only. */
void TgGpuRecordRingOnly(const char *name, long value)
{ UNREFERENCED_PARAMETER(name); push(7000u + ((ULONG)value & 0xFFu), 0, FALSE); }

/* Last-writer-wins named value: used for counters and phase timings where the
 * newest sample is the interesting one. */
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