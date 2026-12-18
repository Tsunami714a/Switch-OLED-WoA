/*
 * Nintendo Switch battery miniclass driver (battc), KMDF.
 *
 * ACPI device BAT0 (ACPI\SWOA0301) has two I2cSerialBus connections on I2C1:
 *   0: MAX17050 fuel gauge (0x36): RepSOC 0x06 (1/256 %), VCELL 0x09
 *      (bits 15:3 x 0.625 mV), Current 0x0A (signed, 1.5625 uV / 5 mOhm =
 *      0.3125 mA, + = charging), Temp 0x08 (signed 1/256 C)
 *   1: BQ24193 charger (0x6B): SYS_STAT 0x08 (VBUS_STAT 7:6: 1 USB host,
 *      2 adapter, 3 OTG; CHRG_STAT 5:4: 1 pre, 2 fast, 3 done; PG bit 2)
 * Capacity is reported relative (0-100 %), like the gauge's RepSOC. Values
 * and register meanings match what UEFI R363+ prints on the device.
 * The structure follows Microsoft's SimBatt sample.
 *
 * v4: connection 2 (UEFI R378+) is the BM92T USB-C PD controller (0x18).
 * UEFI only sets the USB-C role once at boot, so a device plugged in under
 * Windows got no VBUS. Every 500 ms this driver now repeats UEFI's decision
 * (3 equal samples in a row):
 *   host (INSERT+SRC_MODE+OTG_INSERT, no VBUS from the partner): BQ REG01 OTG,
 *     i.e. the Switch supplies VBUS; unplug turns it off again
 *   sink (INSERT+VSAFE+!SRC_MODE+!DFP, a charger hub): charge mode, input
 *     limit from the PD contract, DR_SWAP to host when the source is DRD
 *     (the same steps as UEFI R363ConfigureSink)
 * VBUS is never enabled while the partner supplies power (VSAFE or BQ
 * VBUS_STAT set). XUSB itself is left running by UEFI R378 in every case.
 *
 * v6: a USB stick plugged in directly stopped being seen after many
 * plug-ins, until a reboot. The BQ boost stops on its own on an overload
 * (inrush at plug-in) and stays off: REG09 BOOST_FAULT, REG08 VBUS_STAT no
 * longer 3 (OTG), while REG01 still says OTG, so the state machine stayed in
 * host with no VBUS. In host the driver now checks REG08/REG09 every poll;
 * after 2 bad polls it turns the boost off and on again (REG01 charge, then
 * OTG), at most 3 times in a row and then once every 5 s. When a partner is
 * inserted but neither role is taken for 5 s, STATUS1/2 are traced.
 *
 * v7: USB-C DisplayPort Alt Mode (the UEFI R424/R425/R432 steps, done again in
 * Windows so a hub/dock plugged in after boot can drive a TV). After the sink
 * setup, when the Switch is DFP: Discover Identity; a partner answering as the
 * Nintendo dock (057E:2003) that also offers the standard DP SVID (FF01) and
 * any other DP partner enter standard DP; the real dock enters Nintendo mode
 * and gets the dock VDMs (state, LED, USB hub). Then DP_ENTER_MODE, pin D
 * (2 lanes) and DP_CFG_AND_START_HPD. This driver stays the only reader of the
 * BM92T (ALERT is read-to-clear). The state goes to switchdisplay through the
 * kernel callback \Callback\SwitchWoaDpAlt (Argument1 = 1 up / 0 down,
 * Argument2 = DP_STATUS), on every change and every 5 s while up. Registry
 * DpAlt=0 turns it off.
 *
 * v8: DP Alt Mode also on the host path (the Switch powers VBUS), for
 * USB-C -> HDMI adapters and hubs without their own power: 2 s after VBUS
 * is on (and at start when UEFI left VBUS on), the same steps run once per
 * plug-in. A partner without USB PD just fails Discover Identity (step 2).
 *
 * v9: every battery poll (10 s) also reads the gauge's Current (0x0A) and
 * AvgCurrent (0x0B, signed, 0.3125 mA with the 5 mOhm sense resistor, + =
 * charging) and writes them to Parameters as LastCurrentMa / LastAvgCurrentMa
 * (REG_DWORD holding a signed value), and LastPowerMw = AvgCurrent x VCELL.
 * Only for measuring standby power (sleep stage S4); Windows still gets an
 * unknown rate, as before.
 * v10: also LastQh (0x4D, the gauge's coulomb counter, signed, 1 mAh with
 * 5 mOhm) and LastRepCapMah (0x05), with LastGaugeTick (100 ns, interrupt
 * time) of the read: a test script compares two readings to get the average
 * current over a stretch Windows spent in modern standby, when user-mode
 * scripts are paused.
 */
#include <ntddk.h>
#include <ntstrsafe.h>
#include <wdf.h>
#include <batclass.h>
#include <spb.h>

/* WinX bm92_dock state machine (ports the WinX 11f0045 dock protocol). */
enum { SwBatErista, SwBatLite, SwBatIowa, SwBatAula };
#include "bm92_dock.h"

#define GAUGE_REPSOC   0x06
#define GAUGE_TEMP     0x08
#define GAUGE_VCELL    0x09
#define GAUGE_CURRENT  0x0A
#define GAUGE_AVGCURRENT 0x0B
#define GAUGE_REPCAP   0x05
#define GAUGE_QH       0x4D
#define CHARGER_SYSSTAT 0x08
#define BATTERY_TAG    1
#define POLL_MS        10000

/* BM92T (Linux bm92txx / UEFI R288-R363) */
#define BM_STATUS1       0x03
#define BM_STATUS2       0x04
#define BM_COMMAND       0x05
#define BM_READ_PDOS_SRC 0x08
#define BM_CURRENT_PDO   0x28
#define BM_INSERT        (1u << 7)
#define BM_VSAFE         (1u << 10)
#define BM_SRC_MODE      (1u << 12)
#define BM_CMD_BUSY      (1u << 13)
#define BM_SPDSNK        (1u << 14)
#define BM_OTG_INSERT    (1u << 13)     /* STATUS2 */
#define BM_DR_SHIFT      8
#define BM_DR_UFP        1u
#define BM_DR_DFP        2u
#define BM_DR_SWAP_CMD   0x1818u
#define BM_PDO_DRD       (1u << 25)
/* BQ24193 */
#define BQ_INPUT_SRC     0x00
#define BQ_PWR_ON        0x01
#define BQ_TERM_TIMER    0x05
#define BQ_HIZ           0x80u
#define BQ_IINLIM_MASK   0x07u
#define BQ_RESET_BITS    0xC0u
#define BQ_MODE_MASK     0x30u
#define BQ_MODE_CHARGE   0x10u
#define BQ_MODE_OTG      0x20u
#define BQ_WATCHDOG_MASK 0x30u
#define USBC_POLL_MS     500
#define USBC_STREAK      3
#define BQ_FAULT         0x09
#define BQ_BOOST_FAULT   0x40u
#define BQ_VBUS_OTG      3u

/* USB-C OTG port power: BQ24193 boost + PX3/PK5 VBUS source enables, as swbatt. */
#define USBP_GPIO_BASE   0x6000D000ULL
#define USBP_GPIO_SIZE   0x1000
#define USBP_PINMUX_BASE 0x70003000ULL
#define USBP_PINMUX_PX3  (0x228 / 4)
#define USBP_PINMUX_PK5  (0x268 / 4)
#define USBP_PINMUX_PULL_DOWN (1u << 2)
#define USBP_GPIO_PX_CNF (0x50C / 4)
#define USBP_GPIO_PX_OE  (0x51C / 4)
#define USBP_GPIO_PX_OUT (0x52C / 4)
#define USBP_GPIO_PK_CNF (0x208 / 4)
#define USBP_GPIO_PK_OE  (0x218 / 4)
#define USBP_GPIO_PK_OUT (0x228 / 4)
#define USBP_PX3         (1u << 3)
#define USBP_PK5         (1u << 5)
#define USBP_PD_FW_TYPE  0x4B
#define USBP_PD_FW_REV   0x4C
#define USBP_PD_CONFIG1  0x06
#define USBP_PD_VENDOR   0x1A
#define USBP_PD_FW_OK    0x0603
#define USBP_CHG_REV     0x0A
#define USBP_CHG_REV_OK  0x2F
#define USBP_CAR_RST_U   (0x00C / 4)
#define USBP_CAR_ENB_U   (0x018 / 4)
#define USBP_CAR_XUSB    (1u << 25)
#define USBC_BOOST_BAD   2              /* bad polls before the boost is restarted */
#define USBC_BOOST_QUICK 3              /* quick restarts, then one every USBC_BOOST_WAIT polls */
#define USBC_BOOST_WAIT  10
#define USBC_STUCK_POLLS 10
/* v7: DP Alt Mode (BM92T, UEFI R424) */
#define BM_ALERT_STATUS         0x02
#define BM_DP_STATUS            0x18
#define BM_DP_ALERT_EN          0x19
#define BM_INCOMING_VDM         0x50
#define BM_OUTGOING_VDM         0x60
#define BM_ALERT_CMD_DONE       (1u << 2)
#define BM_ALERT_VDM_RECEIVED   (1u << 11)
#define BM_CMD_SEND_VDM         0x1111u
#define BM_CMD_ACCEPT_VDM       0x1616u
#define BM_CMD_DP_ENTER_MODE    0x3131u
#define BM_CMD_DP_CFG_START_HPD 0x3636u
#define BM_DP_SIGNAL_ON         (1u << 7)
#define BM_DP_EN                (1u << 15)
#define VDO_DP_UFP_D            (1u << 0)
#define VDO_DP_U_UFP_D          (1u << 1)
#define VDO_DP_SUPPORT          (1u << 2)
#define VDO_DP_RECEPTACLE       (1u << 6)
#define VDO_DP_PIN_C            (1u << 2)
#define VDO_DP_PIN_D            (1u << 3)
#define DPALT_NOTIFY_POLLS      10              /* re-notify every 5 s while up */
#define DPALT_HOST_POLLS        4               /* v8: try DP 2 s after VBUS on */
/* 1.0.0.30 B8: DpUp is refreshed during a PD backoff only this long after the
 * last successful PD read (KMD's own freshness rule is 7 s). */
#define PD_UP_FRESH_MS          10000u

typedef enum _USBC_STATE { UsbcIdle = 0, UsbcHost = 1, UsbcSink = 2 } USBC_STATE;

typedef struct _SWBAT_DEVICE {
    WDFIOTARGET Gauge;
    WDFIOTARGET Charger;
    WDFIOTARGET Pd;
    LARGE_INTEGER GaugeId, ChargerId, PdId;
    ULONG Connections;
    WDFWAITLOCK Lock;
    PVOID ClassHandle;
    WDFTIMER Timer;
    WDFTIMER UsbcTimer;
    volatile BOOLEAN Stopping;
    volatile LONG TimerRuns;
    BATTERY_STATUS Last;
    USBC_STATE Usbc;
    ULONG HostStreak, SinkStreak, GoneStreak;
    ULONG UsbcChanges;
    ULONG BoostBad, BoostRestartsInRow, BoostWait, BoostRestarts;
    ULONG StuckPolls;
    /* v7 DP Alt Mode */
    BOOLEAN DpAllowed;
    BOOLEAN DpUp;
    ULONG DpTries, DpUps, DpNotifyPolls;
    ULONG DpHostPolls;                          /* v8: polls since VBUS on */
    ULONG DpNotifyCount;
    USHORT DpStatus;
    PCALLBACK_OBJECT DpCallback;
    /* WinX bm92_dock state */
    ULONG PdBoard;
    SWDOCK_STATE Dock;
    NTSTATUS DockStatus, DockLastError;
    BOOLEAN DockFault, DockInputDone;
    /* v12: PD/I2C health, dock heartbeat and opt-in HPD-gated HubOn resend */
    BOOLEAN HubResendEnabled;
    ULONG HubResendMax, DockResendCount, DockResends;
    BOOLEAN DockHpdPrev;
    USHORT PendingAlert;
    ULONG DockHeartbeat, DockI2cErrors;
    ULONG PdFailures, PdResets;
    ULONGLONG PdBackoffUntil;
    ULONGLONG LastPdOkTick;                     /* 1.0.0.30 B8: ms of last successful PD read */
    ULONGLONG DockInputRetryAt;
    /* v13 A/B knobs: PdPoll=0 stops all BM92T I2C; PdReset=0 skips SYS_RESET */
    BOOLEAN PdPollEnabled, PdResetEnabled, PdResetBlocked;
    /* 1.0.0.29 S2: adopt DP Alt already entered by UEFI */
    BOOLEAN AdoptInheritedDp;
} SWBAT_DEVICE, *PSWBAT_DEVICE;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SWBAT_DEVICE, SwBatGetDevice)

typedef struct _SWBAT_TIMER {
    WDFDEVICE Device;
} SWBAT_TIMER, *PSWBAT_TIMER;
WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SWBAT_TIMER, SwBatGetTimer)

DRIVER_INITIALIZE DriverEntry;
EVT_WDF_DRIVER_DEVICE_ADD SwBatEvtDeviceAdd;
EVT_WDF_DEVICE_PREPARE_HARDWARE SwBatEvtPrepareHardware;
EVT_WDF_DEVICE_SELF_MANAGED_IO_INIT SwBatEvtSelfManagedIoInit;
EVT_WDF_DEVICE_SELF_MANAGED_IO_CLEANUP SwBatEvtSelfManagedIoCleanup;
EVT_WDF_IO_QUEUE_IO_DEVICE_CONTROL SwBatEvtIoDeviceControl;
EVT_WDF_TIMER SwBatEvtTimer;
EVT_WDF_TIMER SwBatEvtUsbcTimer;
BCLASS_QUERY_TAG_CALLBACK SwBatQueryTag;
BCLASS_QUERY_INFORMATION_CALLBACK SwBatQueryInformation;
BCLASS_SET_INFORMATION_CALLBACK SwBatSetInformation;
BCLASS_QUERY_STATUS_CALLBACK SwBatQueryStatus;
BCLASS_SET_STATUS_NOTIFY_CALLBACK SwBatSetStatusNotify;
BCLASS_DISABLE_STATUS_NOTIFY_CALLBACK SwBatDisableStatusNotify;

/* ------------------------------------------------------------ diagnostics */

static WCHAR SwBatParamsPath[256];

static VOID SwBatTrace(PCWSTR Name, ULONG Value)
{
    if (SwBatParamsPath[0] != L'\0' && KeGetCurrentIrql() == PASSIVE_LEVEL) {
        (VOID)RtlWriteRegistryValue(RTL_REGISTRY_ABSOLUTE, SwBatParamsPath, Name, REG_DWORD, &Value, sizeof(Value));
    }
}

static ULONG SwBatRegGet(PCWSTR Name, ULONG Default)
{
    RTL_QUERY_REGISTRY_TABLE Q[2];
    ULONG Value = Default, Def = Default;
    if (SwBatParamsPath[0] == L'\0') {
        return Default;
    }
    RtlZeroMemory(Q, sizeof(Q));
    Q[0].Flags = RTL_QUERY_REGISTRY_DIRECT | RTL_QUERY_REGISTRY_TYPECHECK;
    Q[0].Name = (PWSTR)Name;
    Q[0].EntryContext = &Value;
    Q[0].DefaultType = (REG_DWORD << RTL_QUERY_REGISTRY_TYPECHECK_SHIFT) | REG_DWORD;
    Q[0].DefaultData = &Def;
    Q[0].DefaultLength = sizeof(Def);
    if (!NT_SUCCESS(RtlQueryRegistryValues(RTL_REGISTRY_ABSOLUTE, SwBatParamsPath, Q, NULL, NULL))) {
        return Default;
    }
    return Value;
}

/* ------------------------------------------------------------------- I2C */

static NTSTATUS SwBatOpenTarget(WDFDEVICE Device, LARGE_INTEGER Id, WDFIOTARGET *Target)
{
    WCHAR PathBuffer[64];
    UNICODE_STRING Path;
    WDF_IO_TARGET_OPEN_PARAMS Open;
    NTSTATUS Status;

    RtlInitEmptyUnicodeString(&Path, PathBuffer, sizeof(PathBuffer));
    Status = RtlUnicodeStringPrintf(&Path, L"\\Device\\RESOURCE_HUB\\%016I64x", (ULONG64)Id.QuadPart);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = WdfIoTargetCreate(Device, WDF_NO_OBJECT_ATTRIBUTES, Target);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    WDF_IO_TARGET_OPEN_PARAMS_INIT_OPEN_BY_NAME(&Open, &Path, GENERIC_READ | GENERIC_WRITE);
    Status = WdfIoTargetOpen(*Target, &Open);
    if (!NT_SUCCESS(Status)) {
        WdfObjectDelete(*Target);
        *Target = NULL;
    }
    return Status;
}

/* Write the register number, then read Length bytes (repeated start). */
static NTSTATUS SwBatReadRegs(WDFIOTARGET Target, UCHAR Register, PUCHAR Data, ULONG Length)
{
    SPB_TRANSFER_LIST_AND_ENTRIES(2) Sequence;
    PSPB_TRANSFER_LIST_ENTRY Entries = Sequence.List.Transfers;
    WDF_MEMORY_DESCRIPTOR Input;
    WDF_REQUEST_SEND_OPTIONS Options;
    ULONG_PTR Bytes = 0;
    NTSTATUS Status;

    if (Target == NULL) {
        return STATUS_DEVICE_NOT_READY;
    }
    SPB_TRANSFER_LIST_INIT(&Sequence.List, 2);
    Entries[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, &Register, 1);
    Entries[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, Data, Length);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&Input, &Sequence, sizeof(Sequence));
    WDF_REQUEST_SEND_OPTIONS_INIT(&Options, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    Options.Timeout = WDF_REL_TIMEOUT_IN_MS(500);
    Status = WdfIoTargetSendIoctlSynchronously(Target, NULL, IOCTL_SPB_EXECUTE_SEQUENCE, &Input, NULL, &Options, &Bytes);
    if (NT_SUCCESS(Status) && Bytes != 1 + Length) {
        Status = STATUS_DEVICE_PROTOCOL_ERROR;
    }
    return Status;
}

static NTSTATUS SwBatRead16(WDFIOTARGET Target, UCHAR Register, PUSHORT Value)
{
    UCHAR Buffer[2] = { 0, 0 };
    NTSTATUS Status = SwBatReadRegs(Target, Register, Buffer, 2);
    *Value = (USHORT)(Buffer[0] | (Buffer[1] << 8));
    return Status;
}

/* Write Register followed by Length (<= 2) data bytes. */
static NTSTATUS SwBatWriteRegs(WDFIOTARGET Target, UCHAR Register, const UCHAR *Data, ULONG Length)
{
    UCHAR Buffer[3];
    WDF_MEMORY_DESCRIPTOR Memory;
    WDF_REQUEST_SEND_OPTIONS Options;
    ULONG_PTR Bytes = 0;
    NTSTATUS Status;

    if (Target == NULL || Length > 2) {
        return STATUS_INVALID_PARAMETER;
    }
    Buffer[0] = Register;
    RtlCopyMemory(&Buffer[1], Data, Length);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&Memory, Buffer, 1 + Length);
    WDF_REQUEST_SEND_OPTIONS_INIT(&Options, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    Options.Timeout = WDF_REL_TIMEOUT_IN_MS(500);
    Status = WdfIoTargetSendWriteSynchronously(Target, NULL, &Memory, NULL, &Options, &Bytes);
    if (NT_SUCCESS(Status) && Bytes != 1 + Length) {
        Status = STATUS_DEVICE_PROTOCOL_ERROR;
    }
    return Status;
}

/* v7: Buf[0] is the register, Len <= 16 bytes in total. */
static NTSTATUS SwBatWriteBlock(WDFIOTARGET Target, const UCHAR *Buf, ULONG Len)
{
    UCHAR Buffer[16];
    WDF_MEMORY_DESCRIPTOR Memory;
    WDF_REQUEST_SEND_OPTIONS Options;
    ULONG_PTR Bytes = 0;
    NTSTATUS Status;

    if (Target == NULL || Len < 2 || Len > sizeof(Buffer)) {
        return STATUS_INVALID_PARAMETER;
    }
    RtlCopyMemory(Buffer, Buf, Len);
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&Memory, Buffer, Len);
    WDF_REQUEST_SEND_OPTIONS_INIT(&Options, WDF_REQUEST_SEND_OPTION_TIMEOUT);
    Options.Timeout = WDF_REL_TIMEOUT_IN_MS(500);
    Status = WdfIoTargetSendWriteSynchronously(Target, NULL, &Memory, NULL, &Options, &Bytes);
    if (NT_SUCCESS(Status) && Bytes != Len) {
        Status = STATUS_DEVICE_PROTOCOL_ERROR;
    }
    return Status;
}

static NTSTATUS SwBatWrite8(WDFIOTARGET Target, UCHAR Register, UCHAR Value)
{
    return SwBatWriteRegs(Target, Register, &Value, 1);
}

static VOID SwBatSleepMs(ULONG Ms)
{
    LARGE_INTEGER Delay;
    Delay.QuadPart = -(LONGLONG)Ms * 10000;
    KeDelayExecutionThread(KernelMode, FALSE, &Delay);
}

/* ------------------------------------------------------- USB-C role (v4) */

/* BQ REG01 charge configuration: BQ_MODE_CHARGE or BQ_MODE_OTG (VBUS out). */
static NTSTATUS SwBatSetBqMode(PSWBAT_DEVICE Dev, UCHAR Mode)
{
    UCHAR Pwr = 0, Verify = 0;
    NTSTATUS Status = SwBatReadRegs(Dev->Charger, BQ_PWR_ON, &Pwr, 1);
    if (NT_SUCCESS(Status)) {
        Status = SwBatWrite8(Dev->Charger, BQ_PWR_ON, (UCHAR)((Pwr & ~(BQ_RESET_BITS | BQ_MODE_MASK)) | Mode));
    }
    if (NT_SUCCESS(Status)) {
        Status = SwBatReadRegs(Dev->Charger, BQ_PWR_ON, &Verify, 1);
    }
    if (NT_SUCCESS(Status) && (Verify & BQ_MODE_MASK) != Mode) {
        Status = STATUS_DEVICE_DATA_ERROR;
    }
    SwBatTrace(L"UsbcBqReg01", Verify);
    return Status;
}

/* Nobody services the BQ watchdog; Linux sets ti,watchdog-timeout=0 too. */
static VOID SwBatDisableBqWatchdog(PSWBAT_DEVICE Dev)
{
    UCHAR Timer = 0;
    if (NT_SUCCESS(SwBatReadRegs(Dev->Charger, BQ_TERM_TIMER, &Timer, 1)) && (Timer & BQ_WATCHDOG_MASK) != 0) {
        (VOID)SwBatWrite8(Dev->Charger, BQ_TERM_TIMER, (UCHAR)(Timer & ~BQ_WATCHDOG_MASK));
    }
}

static ULONG SwBatLe32(const UCHAR *P)
{
    return (ULONG)P[0] | ((ULONG)P[1] << 8) | ((ULONG)P[2] << 16) | ((ULONG)P[3] << 24);
}

/* Charger hub attached: UEFI R363ConfigureSink. Caller holds Dev->Lock. */
static NTSTATUS SwBatConfigureSink(PSWBAT_DEVICE Dev)
{
    static const ULONG Limits[8] = { 100, 150, 500, 900, 1200, 1500, 2000, 3000 };
    UCHAR Pdos[29], Cur[5], In = 0;
    USHORT Status1 = 0;
    ULONG Pdo1 = 0, Pdo, Mv = 0, Ma = 0, LimitMa, Code, I;
    ULONG PdFails = 0;
    BOOLEAN Contract = FALSE;
    NTSTATUS Status;

    Status = SwBatSetBqMode(Dev, BQ_MODE_CHARGE);       /* never leave VBUS out with a source attached */
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    if (NT_SUCCESS(SwBatReadRegs(Dev->Pd, BM_READ_PDOS_SRC, Pdos, sizeof(Pdos))) && Pdos[0] >= 4) {
        Pdo1 = SwBatLe32(&Pdos[1]);
    }
    for (I = 0; I < 10 && !Contract; ++I) {
        if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_STATUS1, &Status1)) && (Status1 & BM_SPDSNK) != 0 &&
            NT_SUCCESS(SwBatReadRegs(Dev->Pd, BM_CURRENT_PDO, Cur, sizeof(Cur)))) {
            PdFails = 0;
            Pdo = SwBatLe32(&Cur[1]);
            if ((Pdo >> 30) == 0 && Pdo != 0) {
                Mv = ((Pdo >> 10) & 0x3FF) * 50;
                Ma = (Pdo & 0x3FF) * 10;
                Contract = TRUE;
                break;
            }
        } else if (++PdFails >= 2) {
            break;                       /* BM92T is not answering; do not hold the lock for 5 s */
        }
        if (I < 9) {
            SwBatSleepMs(500);
        }
    }
    SwBatTrace(L"UsbcContractMv", Mv);
    SwBatTrace(L"UsbcContractMa", Ma);

    /* Data role: be DFP (USB host). Swap only when the source offers DRD, like L4T. */
    if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_STATUS1, &Status1)) &&
        ((Status1 >> BM_DR_SHIFT) & 3) == BM_DR_UFP && (Pdo1 & BM_PDO_DRD) != 0) {
        UCHAR Cmd[2] = { (UCHAR)(BM_DR_SWAP_CMD & 0xFF), (UCHAR)(BM_DR_SWAP_CMD >> 8) };
        ULONG SwapFails = 0;
        if (NT_SUCCESS(SwBatWriteRegs(Dev->Pd, BM_COMMAND, Cmd, 2))) {
            for (I = 0; I < 20; ++I) {
                SwBatSleepMs(100);
                if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_STATUS1, &Status1))) {
                    SwapFails = 0;
                    if ((Status1 & BM_CMD_BUSY) == 0 &&
                        ((Status1 >> BM_DR_SHIFT) & 3) == BM_DR_DFP) {
                        break;
                    }
                } else if (++SwapFails >= 3) {
                    break;               /* do not block the battery timer on a dead PD */
                }
            }
        }
    }
    SwBatTrace(L"UsbcDataRole", (Status1 >> BM_DR_SHIFT) & 3);

    /* Input current limit from the contract (L4T: 5/9 V 2 A, 12 V 1.5 A, 15 V 1.2 A). */
    if (!Contract) {
        LimitMa = 500;
    } else if (Mv <= 9500) {
        LimitMa = 2000;
    } else if (Mv <= 12500) {
        LimitMa = 1500;
    } else if (Mv <= 15500) {
        LimitMa = 1200;
    } else {
        LimitMa = 500;
    }
    /* L4T Nintendo dock mode: 15 V with >= 2.6 A; allow the full 3 A input. */
    if (Contract && Mv == 15000 && Ma >= 2600) {
        LimitMa = (Ma > 3000) ? 3000 : Ma;
        SwBatTrace(L"UsbcDockMode", 1);
    } else if (Contract && Ma != 0 && Ma < LimitMa) {
        LimitMa = Ma;
    }
    for (Code = 7; Code > 0 && Limits[Code] > LimitMa; --Code) {}
    Status = SwBatReadRegs(Dev->Charger, BQ_INPUT_SRC, &In, 1);
    if (NT_SUCCESS(Status)) {
        Status = SwBatWrite8(Dev->Charger, BQ_INPUT_SRC, (UCHAR)((In & ~(BQ_HIZ | BQ_IINLIM_MASK)) | Code));
    }
    SwBatTrace(L"UsbcInputLimitMa", Limits[Code]);
    SwBatDisableBqWatchdog(Dev);
    return Status;
}

/*
 * v6: host with a partner inserted: is the BQ boost really giving VBUS?
 * REG09 latches faults, so it is read every poll (the read clears it).
 * Caller holds Dev->Lock.
 */
static VOID SwBatCheckBoost(PSWBAT_DEVICE Dev, UCHAR Sys)
{
    UCHAR Fault = 0;
    BOOLEAN Bad;
    NTSTATUS Status;

    (VOID)SwBatReadRegs(Dev->Charger, BQ_FAULT, &Fault, 1);
    Bad = ((Sys >> 6) & 3) != BQ_VBUS_OTG || (Fault & BQ_BOOST_FAULT) != 0;
    if (!Bad) {
        Dev->BoostBad = 0;
        Dev->BoostRestartsInRow = 0;
        Dev->BoostWait = 0;
        return;
    }
    if (Dev->BoostWait != 0) {
        Dev->BoostWait--;
        return;
    }
    if (++Dev->BoostBad < USBC_BOOST_BAD) {
        return;
    }
    Dev->BoostBad = 0;
    SwBatTrace(L"UsbcBoostSysStat", Sys);
    SwBatTrace(L"UsbcBoostFault", Fault);
    (VOID)SwBatSetBqMode(Dev, BQ_MODE_CHARGE);
    Status = SwBatSetBqMode(Dev, BQ_MODE_OTG);
    SwBatDisableBqWatchdog(Dev);
    SwBatTrace(L"UsbcBoostRestartStatus", (ULONG)Status);
    SwBatTrace(L"UsbcBoostRestarts", ++Dev->BoostRestarts);
    if (++Dev->BoostRestartsInRow >= USBC_BOOST_QUICK) {
        Dev->BoostWait = USBC_BOOST_WAIT;       /* a real short: do not hammer the boost */
    }
}

/* One 500 ms step of the role state machine. Caller holds Dev->Lock. */
/* ------------------------------------------------- DP Alt Mode (v7) */

static VOID SwBatDpNotify(PSWBAT_DEVICE Dev)
{
    if (Dev->DpCallback != NULL) {
        ExNotifyCallback(Dev->DpCallback, (PVOID)(ULONG_PTR)(Dev->DpUp ? 1 : 0), (PVOID)(ULONG_PTR)Dev->DpStatus);
    }
}

static VOID SwBatDpSetUp(PSWBAT_DEVICE Dev, BOOLEAN Up, USHORT DpStatus)
{
    BOOLEAN Changed = Dev->DpUp != Up;
    Dev->DpUp = Up;
    Dev->DpStatus = DpStatus;
    Dev->DpNotifyPolls = 0;
    if (Changed) {
        if (Up) {
            SwBatTrace(L"DpAltUps", ++Dev->DpUps);
        }
        SwBatTrace(L"DpAltUp", Up ? 1 : 0);
        SwBatTrace(L"DpAltDpStatus", DpStatus);
    }
    if ((++Dev->DpNotifyCount % 10u) == 0u) {
        SwBatTrace(L"DpNotifyCount", Dev->DpNotifyCount);
        SwBatTrace(L"DpNotifyLastUp", Up ? 1u : 0u);
    }
    SwBatDpNotify(Dev);
}

static VOID SwBatDpWaitNotBusy(PSWBAT_DEVICE Dev)
{
    USHORT S1 = 0;
    ULONG I;
    ULONG Fails = 0;
    for (I = 0; I < 40; ++I) {
        if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_STATUS1, &S1))) {
            Fails = 0;
            if ((S1 & BM_CMD_BUSY) == 0) {
                return;
            }
        } else if (++Fails >= 5) {
            break;                       /* PD is gone; do not spin for 200 ms */
        }
        SwBatSleepMs(5);
    }
}

static NTSTATUS SwBatDpCmd(PSWBAT_DEVICE Dev, USHORT Cmd)
{
    UCHAR B[2] = { (UCHAR)(Cmd & 0xFF), (UCHAR)(Cmd >> 8) };
    SwBatDpWaitNotBusy(Dev);
    return SwBatWriteRegs(Dev->Pd, BM_COMMAND, B, 2);
}

/* v12: BM92T/PD health. A timed-out BM92T must not make the 500 ms USB timer
 * keep the lock forever or let the battery timer starve; back off and do one
 * explicit BM92T SYS_RESET (0x0D0D) after repeated I2C failures. The I2C bus
 * clear itself is performed by tegra210i2c on timeout. */
static BOOLEAN SwBatPdUsable(PSWBAT_DEVICE Dev)
{
    return KeQueryInterruptTime() / 10000u >= Dev->PdBackoffUntil;
}

/* 1.0.0.30 B8: a DpUp refresh is only trustworthy while the PD I2C path
 * answered recently. During a backoff the state machine is frozen, so a dock
 * that was unplugged meanwhile would otherwise keep the KMD callback fresh for
 * the whole backoff (30 s, or forever while I2C is dead). */
static BOOLEAN SwBatPdUpFresh(PSWBAT_DEVICE Dev, ULONGLONG Now)
{
    return Dev->LastPdOkTick != 0 && Now >= Dev->LastPdOkTick &&
           (Now - Dev->LastPdOkTick) < PD_UP_FRESH_MS;
}

static VOID SwBatPdNoteOk(PSWBAT_DEVICE Dev)
{
    ULONGLONG Now = KeQueryInterruptTime() / 10000u;
    Dev->PdFailures = 0;
    Dev->PdBackoffUntil = 0;
    Dev->PdResetBlocked = FALSE;
    Dev->LastPdOkTick = Now;
    SwBatTrace(L"PdI2cError", 0);
    SwBatTrace(L"LastPdOkTickLo", (ULONG)Now);
}

static VOID SwBatPdNoteFail(PSWBAT_DEVICE Dev, NTSTATUS Status, ULONGLONG Now)
{
    ULONG Shift, Backoff;
    UCHAR Reset[2] = { 0x0D, 0x0D };
    NTSTATUS ResetStatus;

    Shift = Dev->PdFailures < 4 ? Dev->PdFailures : 4;
    Backoff = 1000u << Shift;
    if (Backoff > 30000u) {
        Backoff = 30000u;
    }
    Dev->PdFailures++;
    SwBatTrace(L"PdI2cError", (ULONG)Status);
    SwBatTrace(L"PdFailures", Dev->PdFailures);
    if (Dev->PdFailures >= 3) {
        Dev->PdFailures = 0;
        if (Dev->PdResetEnabled && !Dev->PdResetBlocked) {
            ResetStatus = SwBatWriteRegs(Dev->Pd, BM_COMMAND, Reset, sizeof(Reset));
            SwBatSleepMs(50);
            SwBatTrace(L"PdResetStatus", (ULONG)ResetStatus);
            Dev->PdResets++;
            SwBatTrace(L"PdResets", Dev->PdResets);
            if (!NT_SUCCESS(ResetStatus)) {
                /* The reset command itself timed out. Do not spam it every
                 * 5 s: preserve the dock/DP state (KMD's AUX HPD is still
                 * valid) and give the I2C bus a long quiet period. */
                Dev->PdResetBlocked = TRUE;
                SwBatTrace(L"PdResetBlocked", 1);
                Backoff = 30000;
            } else {
                Backoff = 5000;
            }
        } else {
            SwBatTrace(L"PdResetSkipped", 1);
            Backoff = 30000;
        }
    }
    Dev->PdBackoffUntil = Now + Backoff;
    SwBatTrace(L"PdBackoffMs", Backoff);
}

/* ALERT is read-to-clear: OR of all bits seen until one of Want, 0 on timeout. */
static USHORT SwBatDpWaitAlert(PSWBAT_DEVICE Dev, USHORT Want, ULONG TimeoutMs)
{
    USHORT A = 0, Seen = 0;
    ULONG T;
    ULONG Fails = 0;
    for (T = 0; T < TimeoutMs; T += 10) {
        if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &A))) {
            Fails = 0;
            Seen |= A;
            if ((Seen & Want) != 0) {
                return Seen;
            }
        } else if (++Fails >= 5) {
            SwBatPdNoteFail(Dev, STATUS_IO_TIMEOUT, KeQueryInterruptTime() / 10000u);
            break;                       /* PD is gone; do not spin for 3 s */
        }
        SwBatSleepMs(10);
    }
    return 0;
}

/* One VDM: Msg[0] = OUTGOING_VDM, Msg[1] = length. Reply[29] = INCOMING_VDM. */
static BOOLEAN SwBatDpVdm(PSWBAT_DEVICE Dev, const UCHAR *Msg, ULONG Len, PUCHAR Reply)
{
    USHORT A = 0;
    NTSTATUS Status;
    if (!SwBatPdUsable(Dev)) {
        return FALSE;
    }
    RtlZeroMemory(Reply, 29);
    (VOID)SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &A);         /* drop stale alerts */
    SwBatDpWaitNotBusy(Dev);
    Status = SwBatWriteBlock(Dev->Pd, Msg, Len);
    if (NT_SUCCESS(Status)) {
        Status = SwBatDpCmd(Dev, BM_CMD_SEND_VDM);
    }
    if (!NT_SUCCESS(Status)) {
        SwBatPdNoteFail(Dev, Status, KeQueryInterruptTime() / 10000u);
        return FALSE;
    }
    if ((SwBatDpWaitAlert(Dev, BM_ALERT_VDM_RECEIVED, 1500) & BM_ALERT_VDM_RECEIVED) == 0) {
        return FALSE;
    }
    if (!NT_SUCCESS(SwBatDpCmd(Dev, BM_CMD_ACCEPT_VDM))) {
        return FALSE;
    }
    (VOID)SwBatDpWaitAlert(Dev, BM_ALERT_CMD_DONE, 1000);
    return NT_SUCCESS(SwBatReadRegs(Dev->Pd, BM_INCOMING_VDM, Reply, 29));
}

/* Standard DP SVID: does the partner offer a UFP_D DP mode? */
static BOOLEAN SwBatDpGenericModes(PSWBAT_DEVICE Dev)
{
    static const UCHAR DiscSvid[6] = { BM_OUTGOING_VDM, 4, 0x02, 0x80, 0x00, 0xFF };
    static const UCHAR DiscMode[6] = { BM_OUTGOING_VDM, 4, 0x03, 0x80, 0x01, 0xFF };
    UCHAR Vdm[29];
    if (!SwBatDpVdm(Dev, DiscSvid, sizeof(DiscSvid), Vdm) || !SwBatDpVdm(Dev, DiscMode, sizeof(DiscMode), Vdm)) {
        return FALSE;
    }
    return Vdm[0] > 4 && Vdm[1] == (0x40 | 0x03) && Vdm[3] == 0x01 && Vdm[4] == 0xFF &&
           (Vdm[5] & VDO_DP_UFP_D) != 0 && (Vdm[5] & VDO_DP_SUPPORT) != 0;
}

/* The UEFI R424 stage 1. Returns the step reached (traced as DpAltStep):
 * 1 not DFP, 2 no Discover Identity, 3 not a DP partner, 4 Nintendo mode not
 * entered, 5 DP_ENTER_MODE, 6 no pin C/D, 7 DP configure, 10 done. Caller
 * holds Dev->Lock. */
static ULONG SwBatDpAltEnter(PSWBAT_DEVICE Dev)
{
    static const UCHAR DiscId[6]   = { BM_OUTGOING_VDM, 4, 0x01, 0x80, 0x00, 0xFF };
    static const UCHAR EnterNin[6] = { BM_OUTGOING_VDM, 4, 0x04, 0x81, 0x7E, 0x05 };
    static const UCHAR Query[10]   = { BM_OUTGOING_VDM, 8, 0x00, 0x00, 0x7E, 0x05, 0x00, 0x01, 0x16, 0x00 };
    static const UCHAR HubOn[10]   = { BM_OUTGOING_VDM, 8, 0x00, 0x00, 0x7E, 0x05, 0x01, 0x01, 0x20, 0x00 };
    static const UCHAR Led[14]     = { BM_OUTGOING_VDM, 12, 0x00, 0x00, 0x7E, 0x05, 0x01, 0x01, 0x01, 0x00,
                                       64, 0, 0, 128 };
    UCHAR Vdm[29], Caps[5], Cfg[6];
    USHORT S1 = 0, Dp = 0, A, Vid, Pid;
    ULONG W0, W2, Type, I, HpdFails;
    BOOLEAN Dock, Generic;
    UCHAR Pin;
    NTSTATUS S1Status;

    SwBatTrace(L"DpAltTries", ++Dev->DpTries);
    if (!Dev->DpAllowed || !Dev->PdPollEnabled || !SwBatPdUsable(Dev)) {
        return 0;
    }
    S1Status = SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
    if (!NT_SUCCESS(S1Status)) {
        SwBatPdNoteFail(Dev, S1Status, KeQueryInterruptTime() / 10000u);
        return 1;
    }
    if (((S1 >> BM_DR_SHIFT) & 3) != BM_DR_DFP) {
        return 1;
    }
    (VOID)SwBatWriteRegs(Dev->Pd, BM_DP_ALERT_EN, (const UCHAR *)"\0\0", 2);   /* as L4T */
    if (!SwBatDpVdm(Dev, DiscId, sizeof(DiscId), Vdm) || Vdm[1] != (0x40 | 0x01) || Vdm[0] < 16) {
        return 2;
    }
    W0 = SwBatLe32(&Vdm[5]);
    W2 = SwBatLe32(&Vdm[13]);
    Vid = (USHORT)(W0 & 0xFFFF);
    Type = (W0 >> 27) & 7;
    Pid = (USHORT)(W2 >> 16);
    SwBatTrace(L"DpAltPartner", ((ULONG)Vid << 16) | Pid);
    Dock = Type == 5 && Vid == 0x057E && Pid == 0x2003;
    /* Nintendo dock: Enter Nintendo Alt Mode immediately after Discover
     * Identity; probing the generic DP SVID first can leave the dock's VDM
     * engine unresponsive. */
    Generic = FALSE;
    if (Dock) {
        BOOLEAN entered = FALSE;
        int attempt;
        SwBatSleepMs(100);
        for (attempt = 0; attempt < 4 && !entered; ++attempt) {
            if (SwBatDpVdm(Dev, EnterNin, sizeof(EnterNin), Vdm) &&
                Vdm[1] == (0x40 | 0x04) && Vdm[2] == 0x81 &&
                Vdm[3] == 0x7E && Vdm[4] == 0x05) {
                entered = TRUE;
            } else if (attempt < 3) {
                SwBatSleepMs(150);
            }
        }
        if (!entered) {
            SwBatTrace(L"EnterNin0", Vdm[0]);
            SwBatTrace(L"EnterNin1", Vdm[1]);
            SwBatTrace(L"EnterNin2", Vdm[2]);
            SwBatTrace(L"EnterNin3", Vdm[3]);
            SwBatTrace(L"EnterNin4", Vdm[4]);
            /* Fall back to the standard DP Alt path if the dock NAKs Nintendo mode. */
            Generic = TRUE;
        }
    } else {
        Generic = SwBatDpGenericModes(Dev);
        if (!Generic) {
            return 3;
        }
    }
    SwBatTrace(L"DpAltGeneric", Generic ? 1 : 0);

    (VOID)SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &A);
    if (!NT_SUCCESS(SwBatDpCmd(Dev, BM_CMD_DP_ENTER_MODE))) {
        return 5;
    }
    SwBatSleepMs(100);
    if ((SwBatDpWaitAlert(Dev, BM_ALERT_CMD_DONE, 3000) & BM_ALERT_CMD_DONE) == 0 ||
        !NT_SUCCESS(SwBatReadRegs(Dev->Pd, BM_INCOMING_VDM, Caps, sizeof(Caps)))) {
        return 5;
    }
    SwBatTrace(L"DpAltCaps", SwBatLe32(&Caps[1]));
    SwBatTrace(L"DpAltCaps0", Caps[0]);
    SwBatTrace(L"DpAltCaps3", Caps[3]);
    /* L4T: pin D (2 lanes) first, then C. The dock uses the receptacle field. */
    Cfg[0] = BM_OUTGOING_VDM; Cfg[1] = 4; Cfg[2] = VDO_DP_SUPPORT | VDO_DP_U_UFP_D;
    Cfg[3] = 0; Cfg[4] = 0; Cfg[5] = 0;
    Pin = 0;
    for (I = 0; I < 2 && Pin == 0; ++I) {
        UCHAR Try = (I == 0) ? VDO_DP_PIN_D : VDO_DP_PIN_C;
        if (!Generic) {
            if ((Caps[3] & Try) != 0) { Cfg[4] = Try; Pin = Try; }
        } else if ((Caps[1] & VDO_DP_RECEPTACLE) == 0) {
            if ((Caps[2] & Try) != 0) { Cfg[3] = Try; Pin = Try; }
        } else {
            if ((Caps[3] & Try) != 0) { Cfg[3] = Try; Pin = Try; }
        }
    }
    if (Pin == 0) {
        /* Nintendo dock ignores the pin field; force pin D (2 lanes) even
         * when the caps VDO does not advertise it. */
        Pin = VDO_DP_PIN_D;
        if (Generic && (Caps[1] & VDO_DP_RECEPTACLE) != 0) {
            Cfg[3] = Pin;
        } else {
            Cfg[4] = Pin;
        }
        SwBatTrace(L"DpAltPinForced", Pin);
    }
    if (Pin == 0) {
        return 6;
    }
    (VOID)SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &A);
    SwBatDpWaitNotBusy(Dev);
    if (!NT_SUCCESS(SwBatWriteBlock(Dev->Pd, Cfg, sizeof(Cfg))) || !NT_SUCCESS(SwBatDpCmd(Dev, BM_CMD_DP_CFG_START_HPD))) {
        return 7;
    }
    A = SwBatDpWaitAlert(Dev, BM_ALERT_CMD_DONE, 3000);
    (VOID)SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
    SwBatTrace(L"DpAltCfgStatus1", S1);
    if ((A & BM_ALERT_CMD_DONE) == 0 || (S1 & BM_INSERT) == 0 || ((S1 >> 4) & 7) != 0) {
        return 7;
    }
    if (!Generic || Dock) {
        /* Nintendo dock VDMs; failures do not undo DP. */
        (VOID)SwBatDpVdm(Dev, Query, sizeof(Query), Vdm);
        (VOID)SwBatDpVdm(Dev, Led, sizeof(Led), Vdm);
        SwBatSleepMs(500);
        for (I = 0; I < 10; ++I) {
            if (!SwBatPdUsable(Dev)) {
                break;
            }
            if (!SwBatDpVdm(Dev, HubOn, sizeof(HubOn), Vdm)) {
                break;
            }
            if (!(Vdm[6] == 2 && Vdm[7] == 0x21 && (Vdm[5] & 1) != 0)) {
                break;
            }
            SwBatSleepMs(250);
        }
    }
    /* Sample the BM92T DP status briefly. DpAltUp means "DP Alt mode was
     * configured"; KMD owns the real HPD (AUX) and gates open_port on both
     * DockHpd and a fresh DpAltUp callback. Do not suppress DpAltUp when the
     * BM92T SIGNAL_ON bit is not set (Aula dock: DockHpd=1 while DpStatus=0). */
    HpdFails = 0;
    for (I = 0; I < 5; ++I) {
        if (!SwBatPdUsable(Dev)) {
            break;
        }
        if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_DP_STATUS, &Dp))) {
            HpdFails = 0;
            if ((Dp & BM_DP_SIGNAL_ON) != 0) {
                break;
            }
        } else if (++HpdFails >= 3) {
            break;
        }
        SwBatSleepMs(100);
    }
    SwBatDpSetUp(Dev, TRUE, Dp);
    return 10;
}

/* Sink state reached (UEFI or this driver): enter DP Alt Mode if the partner
 * has it and UEFI did not already. Caller holds Dev->Lock. */
static VOID SwBatDpAltCheck(PSWBAT_DEVICE Dev)
{
    USHORT Dp = 0;
    if (!Dev->DpAllowed || !Dev->PdPollEnabled || Dev->Pd == NULL || !SwBatPdUsable(Dev)) {
        return;
    }
    if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_DP_STATUS, &Dp)) && (Dp & BM_DP_EN) != 0) {
        SwBatTrace(L"DpAltStep", 11);                       /* already in DP mode (UEFI) */
        SwBatDpSetUp(Dev, TRUE, Dp);
        return;
    }
    if (!SwBatPdUsable(Dev)) {
        return;
    }
    SwBatTrace(L"DpAltStep", SwBatDpAltEnter(Dev));
}

/* ------------------------------------------------- WinX bm92_dock port */
static int32_t SwBatDockRead(void *Context, uint8_t Reg, uint8_t *Data, uint32_t Length)
{
    PSWBAT_DEVICE Dev = Context;
    NTSTATUS s = SwBatReadRegs(Dev->Pd, Reg, Data, Length);
    return NT_SUCCESS(s) ? 0 : (int32_t)s;
}

static int32_t SwBatDockWrite(void *Context, uint8_t Reg, const uint8_t *Data, uint32_t Length)
{
    PSWBAT_DEVICE Dev = Context;
    UCHAR Buffer[16];
    NTSTATUS s;
    if (Length == 0 || Length > sizeof(Buffer) - 1) {
        return STATUS_INVALID_PARAMETER;
    }
    Buffer[0] = Reg;
    RtlCopyMemory(&Buffer[1], Data, Length);
    s = SwBatWriteBlock(Dev->Pd, Buffer, 1 + Length);
    return NT_SUCCESS(s) ? 0 : (int32_t)s;
}

/* WinX UEFI DockHpd equivalent: put PCC1 (HPD) into DP input mode. The KMD
 * verifies this handoff before it opens the DP port; doing it here lets us
 * keep the current windows-switch UEFI without rebuilding BL33. */
static VOID SwBatDockPrepareHpd(VOID)
{
    PHYSICAL_ADDRESS Pa;
    volatile ULONG *Pin = NULL, *Cnf = NULL, *Oe = NULL;
    Pa.QuadPart = 0x7000319CULL; Pin = (volatile ULONG *)MmMapIoSpace(Pa, 4, MmNonCached);
    Pa.QuadPart = 0x6000D700ULL; Cnf = (volatile ULONG *)MmMapIoSpace(Pa, 4, MmNonCached);
    Pa.QuadPart = 0x6000D710ULL; Oe  = (volatile ULONG *)MmMapIoSpace(Pa, 4, MmNonCached);
    if (Pin && Cnf && Oe) {
        ULONG p = *Pin, c = *Cnf, o = *Oe;
        *Oe  = o & ~2u;
        *Pin = (p & ~0x45Fu) | 0x50u;
        *Cnf = c & ~2u;
        SwBatTrace(L"DockHpdPin", *Pin);
        SwBatTrace(L"DockHpdCnf", *Cnf);
        SwBatTrace(L"DockHpdOe",  *Oe);
    }
    if (Pin) MmUnmapIoSpace((PVOID)Pin, 4);
    if (Cnf) MmUnmapIoSpace((PVOID)Cnf, 4);
    if (Oe)  MmUnmapIoSpace((PVOID)Oe, 4);
}

static VOID SwBatDockPoll(PSWBAT_DEVICE Dev)
{
    SWDOCK_IO Io = { Dev, SwBatDockRead, SwBatDockWrite };
    USHORT Alert = 0, S1 = 0;
    NTSTATUS s;
    unsigned Before;
    int32_t Result;
    ULONGLONG Now;
    BOOLEAN Hpd, HpdRise, Stop;

    if (!Dev->Pd || Dev->PdBoard != SwBatAula) {
        return;
    }
    Now = KeQueryInterruptTime() / 10000u;
    Dev->DockHeartbeat++;
    if ((Dev->DockHeartbeat % 10u) == 1u) {
        SwBatTrace(L"DockHeartbeat", Dev->DockHeartbeat);
    }
    if (!Dev->PdPollEnabled) {
        SwBatTrace(L"DockPdPollDisabled", 1);
        SwDockStopped(&Dev->Dock);
        if (Dev->DpUp) {
            SwBatDpSetUp(Dev, FALSE, 0);
        }
        Dev->DockInputDone = FALSE;
        Dev->DockInputRetryAt = 0;
        Dev->DockHpdPrev = FALSE;
        Dev->DockResendCount = 0;
        return;
    }
    if (Dev->Usbc != UsbcSink && !Dev->Dock.owned) {
        if (Dev->DpUp) {
            SwBatDpSetUp(Dev, FALSE, 0);
        }
        Dev->DockInputDone = FALSE;
        Dev->DockInputRetryAt = 0;
        Dev->DockHpdPrev = FALSE;
        return;
    }
    if (!Dev->DpAllowed) {
        SwBatTrace(L"DockDpAltDisabled", 1);
        if (Dev->Dock.owned) {
            (VOID)SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &Alert);
            (VOID)SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
            (VOID)SwDockTick(&Dev->Dock, &Io, SwBatAula, Alert, S1, Now, TRUE);
        }
        if (Dev->DpUp) {
            SwBatDpSetUp(Dev, FALSE, 0);
        }
        Dev->DockInputDone = FALSE;
        Dev->DockInputRetryAt = 0;
        Dev->DockHpdPrev = FALSE;
        Dev->DockResendCount = 0;
        return;
    }
    if (!SwBatPdUsable(Dev)) {
        SwBatTrace(L"DockPdBackoff", 1);
        /* 1.0.0.30 B8: refresh the KMD's DpAltUp callback while PD I2C is
         * backed off, but only while the last successful PD read is fresh.
         * After 10 s without a successful read, stop claiming DP Alt; the KMD
         * can still see the dock through AUX HPD/EDID and its 7 s freshness
         * rule for DpUp expires instead of being renewed forever. */
        if (Dev->Dock.configured && SwBatPdUpFresh(Dev, Now)) {
            SwBatDpSetUp(Dev, TRUE, Dev->Dock.dp_status);
        } else if (Dev->DpUp) {
            SwBatTrace(L"DpUpStale", 1);
            SwBatDpSetUp(Dev, FALSE, 0);
        }
        return;
    }
    s = SwBatRead16(Dev->Pd, BM_ALERT_STATUS, &Alert);
    if (NT_SUCCESS(s)) {
        /* 1.0.0.29 S3: ALERT is read-to-clear. Keep what we read until a
         * STATUS1 read also succeeds, so a failed poll cannot lose it. */
        Dev->PendingAlert |= Alert;
        s = SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
    }
    if (!NT_SUCCESS(s)) {
        Dev->DockI2cErrors++;
        SwBatTrace(L"DockI2cErrors", Dev->DockI2cErrors);
        if (Dev->PendingAlert) {
            SwBatTrace(L"DockAlertLost", Dev->PendingAlert);
        }
        SwBatPdNoteFail(Dev, s, Now);
        return;
    }
    SwBatPdNoteOk(Dev);
    Before = Dev->Dock.phase;
    Alert = Dev->PendingAlert;
    Dev->PendingAlert = 0;
    Dev->Dock.adopt_inherited = Dev->AdoptInheritedDp ? 1 : 0;
    Stop = Dev->Stopping || (Dev->Usbc != UsbcSink);
    Result = SwDockTick(&Dev->Dock, &Io, SwBatAula, Alert, S1, Now, Stop);
    SwBatTrace(L"DockOldHub", Dev->Dock.old_hub ? 1u : 0u);
    if (Dev->Dock.resend_failed) {
        SwBatTrace(L"DockHubResendFailed", (ULONG)Dev->Dock.error);
        Dev->Dock.resend_failed = 0;
    }
    if (Dev->Dock.phase != Before) {
        SwBatTrace(L"DockPhase", Dev->Dock.phase);
        SwBatTrace(L"DockProtocolStatus", (ULONG)Result);
        SwBatTrace(L"DockLanes", Dev->Dock.lanes);
        SwBatTrace(L"DockNintendo", Dev->Dock.nintendo ? 1u : 0u);
        SwBatTrace(L"DockConfigured", Dev->Dock.configured ? 1u : 0u);
        SwBatTrace(L"DockHubReady", Dev->Dock.hub_ready ? 1u : 0u);
        if (Dev->AdoptInheritedDp && Dev->Dock.configured && Dev->Dock.phase == SwDockReady) {
            SwBatTrace(L"DockAdoptInherited", 1);
        }
    }
    Hpd = (Dev->Dock.dp_status & BM_DP_SIGNAL_ON) != 0;
    HpdRise = Hpd && !Dev->DockHpdPrev;
    if (Hpd != Dev->DockHpdPrev) {
        SwBatTrace(L"DockHpdEdge", Hpd ? 1u : 0u);
    }
    Dev->DockHpdPrev = Hpd;
    /* v12: HubOn resend is opt-in (HubResend=1), capped, and triggered only
     * by a real HPD rising edge while docked and Ready. Default is off. */
    if (Dev->Dock.phase == SwDockReady && Dev->HubResendEnabled && Dev->DpAllowed &&
        Dev->Usbc == UsbcSink && Dev->Dock.configured && !Dev->Dock.old_hub &&
        Dev->DockResendCount < Dev->HubResendMax && HpdRise) {
        Dev->Dock.resending = 1;
        Dev->Dock.retries = 0;
        Dev->Dock.phase = SwDockHubDelay;
        Dev->Dock.not_before = Now + 100;
        Dev->Dock.deadline = Now + 5000;
        Dev->DockResendCount++;
        SwBatTrace(L"DockHubResend", ++Dev->DockResends);
        SwBatTrace(L"DockHubResendCount", Dev->DockResendCount);
    }
    if (Dev->Dock.configured) {
        /* Re-notify every poll: the KMD registers its callback when its dock
         * thread starts, which can be after our first Up notification. Only
         * report Up while the dock state machine has DP configured; KMD's
         * AUX HPD remains the authority for actual HPD. */
        SwBatDpSetUp(Dev, TRUE, Dev->Dock.dp_status);
    } else if (Dev->DpUp) {
        SwBatDpSetUp(Dev, FALSE, 0);
    }
    if (Dev->Dock.phase == SwDockReady && !Dev->DockInputDone && Now >= Dev->DockInputRetryAt) {
        NTSTATUS cs;
        cs = SwBatConfigureSink(Dev);
        SwBatTrace(L"DockInputPolicyStatus", (ULONG)cs);
        if (NT_SUCCESS(cs)) {
            Dev->DockInputDone = TRUE;
        } else {
            Dev->DockInputRetryAt = Now + 2000;
        }
    }
    if (Dev->Dock.phase == SwDockIdle || Dev->Dock.phase == SwDockFailed) {
        Dev->DockInputDone = FALSE;
        Dev->DockInputRetryAt = 0;
        Dev->DockHpdPrev = FALSE;
        Dev->DockResendCount = 0;
    }
}


/* The two VBUS source enables as GPIO outputs, from swbatt's port power. */
static volatile ULONG *g_usbpGpio;
static BOOLEAN g_usbpReady;

static VOID SwBatUsbPins(BOOLEAN On)
{
    if (g_usbpGpio == NULL) return;
    if (On) {
        g_usbpGpio[USBP_GPIO_PX_OUT] |= USBP_PX3;
        KeStallExecutionProcessor(10000);
        g_usbpGpio[USBP_GPIO_PK_OUT] |= USBP_PK5;
    } else {
        g_usbpGpio[USBP_GPIO_PK_OUT] &= ~USBP_PK5;
        g_usbpGpio[USBP_GPIO_PX_OUT] &= ~USBP_PX3;
    }
}

/* Once: verify BM92T/BQ, allow source switches, set PX3/PK5 as GPIO outputs. */
static NTSTATUS SwBatUsbPortInit(PSWBAT_DEVICE Dev)
{
    PHYSICAL_ADDRESS pa;
    volatile ULONG *car = NULL, *pinmux = NULL;
    BOOLEAN host;
    USHORT type = 0, rev = 0, cfg = 0, vendor = 0;
    UCHAR chg = 0;
    NTSTATUS s;

    if (g_usbpReady) return STATUS_SUCCESS;
    SwBatTrace(L"DbgStage", 30);
    pa.QuadPart = USBP_GPIO_BASE;
    g_usbpGpio = MmMapIoSpace(pa, USBP_GPIO_SIZE, MmNonCached);
    if (g_usbpGpio == NULL) {
        SwBatTrace(L"UsbPortGpioStatus", STATUS_INSUFFICIENT_RESOURCES);
        return STATUS_INSUFFICIENT_RESOURCES;
    }
    SwBatTrace(L"DbgStage", 31);
    pa.QuadPart = 0x60006000ULL;
    car = MmMapIoSpace(pa, 0x100, MmNonCached);
    if (car == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    host = !(car[USBP_CAR_RST_U] & USBP_CAR_XUSB) && (car[USBP_CAR_ENB_U] & USBP_CAR_XUSB);
    MmUnmapIoSpace((PVOID)car, 0x100);
    if (!host) {
        SwBatTrace(L"UsbPortHostStatus", 0);
        return STATUS_DEVICE_NOT_READY;
    }
    SwBatTrace(L"DbgStage", 32);
    s = SwBatRead16(Dev->Pd, USBP_PD_FW_TYPE, &type);
    if (NT_SUCCESS(s)) s = SwBatRead16(Dev->Pd, USBP_PD_FW_REV, &rev);
    if (NT_SUCCESS(s)) s = SwBatRead16(Dev->Pd, USBP_PD_CONFIG1, &cfg);
    if (NT_SUCCESS(s)) s = SwBatRead16(Dev->Pd, USBP_PD_VENDOR, &vendor);
    if (NT_SUCCESS(s)) s = SwBatReadRegs(Dev->Charger, USBP_CHG_REV, &chg, 1);
    SwBatTrace(L"UsbPortPmicStatus", (ULONG)s);
    SwBatTrace(L"DbgStage", 33);
    if (!NT_SUCCESS(s) || type != USBP_PD_FW_OK || chg != USBP_CHG_REV_OK) {
        SwBatTrace(L"UsbPortPmicType", type);
        return STATUS_DEVICE_NOT_READY;
    }
    if ((vendor & (1u << 2)) &&
        (!NT_SUCCESS(SwBatWrite8(Dev->Pd, USBP_PD_VENDOR, (UCHAR)(vendor & ~(1u << 2)))) ||
         !NT_SUCCESS(SwBatRead16(Dev->Pd, USBP_PD_VENDOR, &vendor)) || (vendor & (1u << 2)))) {
        SwBatTrace(L"UsbPortOcpStatus", vendor);
        return STATUS_DEVICE_NOT_READY;
    }
    if (cfg & (3u << 14)) {
        /* Best effort: some firmware/BM92T revisions keep SPDSRC read-only.
         * Record it but still configure PX3/PK5 and the BQ boost. */
        (VOID)SwBatWrite8(Dev->Pd, USBP_PD_CONFIG1, (UCHAR)(cfg & ~(3u << 14)));
        (VOID)SwBatRead16(Dev->Pd, USBP_PD_CONFIG1, &cfg);
        SwBatTrace(L"UsbPortSrcStatus", cfg);
    }
    pa.QuadPart = USBP_PINMUX_BASE;
    pinmux = MmMapIoSpace(pa, 0x1000, MmNonCached);
    if (pinmux == NULL) return STATUS_INSUFFICIENT_RESOURCES;
    g_usbpGpio[USBP_GPIO_PX_OUT] &= ~USBP_PX3;
    g_usbpGpio[USBP_GPIO_PX_OE] |= USBP_PX3;
    g_usbpGpio[USBP_GPIO_PX_CNF] |= USBP_PX3;
    g_usbpGpio[USBP_GPIO_PK_OUT] &= ~USBP_PK5;
    g_usbpGpio[USBP_GPIO_PK_OE] |= USBP_PK5;
    g_usbpGpio[USBP_GPIO_PK_CNF] |= USBP_PK5;
    pinmux[USBP_PINMUX_PX3] = USBP_PINMUX_PULL_DOWN;
    pinmux[USBP_PINMUX_PK5] = USBP_PINMUX_PULL_DOWN | 1;
    MmUnmapIoSpace((PVOID)pinmux, 0x1000);
    g_usbpReady = TRUE;
    SwBatTrace(L"UsbPortReady", 1);
    SwBatTrace(L"DbgStage", 34);
    return STATUS_SUCCESS;
}

static VOID SwBatUsbcPoll(PSWBAT_DEVICE Dev)
{
    USHORT S1 = 0, S2 = 0;
    UCHAR Sys = 0;
    BOOLEAN Inserted, HostSeen, SinkSeen, PartnerPower;
    USBC_STATE Old = Dev->Usbc;
    NTSTATUS Status;
    ULONGLONG Now;

    SwBatTrace(L"DbgStage", 40);
    Now = KeQueryInterruptTime() / 10000u;
    if (!Dev->PdPollEnabled) {
        SwBatTrace(L"UsbcPdPollDisabled", 1);
        if (Dev->DpUp) {
            SwBatDpSetUp(Dev, FALSE, 0);
        }
        return;
    }
    if (!SwBatPdUsable(Dev)) {
        SwBatTrace(L"UsbcPdBackoff", 1);
        /* 1.0.0.30 B8: same 10 s freshness rule as SwBatDockPoll. */
        if (Dev->DpUp && !SwBatPdUpFresh(Dev, Now)) {
            SwBatTrace(L"DpUpStale", 1);
            SwBatDpSetUp(Dev, FALSE, 0);
        } else if (Dev->DpUp) {
            SwBatDpSetUp(Dev, TRUE, Dev->DpStatus);
        }
        return;
    }
    Status = SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
    if (!NT_SUCCESS(Status)) {
        Dev->HostStreak = Dev->SinkStreak = 0;
        SwBatPdNoteFail(Dev, Status, Now);
        return;
    }
    Status = SwBatRead16(Dev->Pd, BM_STATUS2, &S2);
    if (!NT_SUCCESS(Status)) {
        Dev->HostStreak = Dev->SinkStreak = 0;
        SwBatPdNoteFail(Dev, Status, Now);
        return;
    }
    SwBatPdNoteOk(Dev);
    Status = SwBatReadRegs(Dev->Charger, CHARGER_SYSSTAT, &Sys, 1);
    if (!NT_SUCCESS(Status)) {
        /* 1.0.0.29 S1: an unknown charger state is not "the partner stopped
         * supplying power". Never flip the role or drop DP Alt on a failed
         * read; retry on the next poll. */
        SwBatTrace(L"UsbcChargerReadFail", (ULONG)Status);
        Dev->HostStreak = Dev->SinkStreak = 0;
        return;
    }
    SwBatTrace(L"UsbcChargerReadFail", 0);
    Inserted = (S1 & BM_INSERT) != 0;
    PartnerPower = ((Sys >> 6) & 3) == 1 || ((Sys >> 6) & 3) == 2;     /* BQ sees input power */
    /* A sink/OTG device (USB flash drive) can report INSERT without SRC_MODE or
     * OTG_INSERT; the only hard requirement for host VBUS is that the partner
     * is not already sourcing power. VSAFE is stale on some adapters. */
    HostSeen = Inserted && !PartnerPower;
    SinkSeen = Inserted && PartnerPower;
    SwBatTrace(L"UsbcInserted", Inserted ? 1 : 0);
    SwBatTrace(L"UsbcPartnerPower", PartnerPower ? 1 : 0);
    SwBatTrace(L"UsbcHostSeen", HostSeen ? 1 : 0);
    SwBatTrace(L"UsbcSinkSeen", SinkSeen ? 1 : 0);

    switch (Dev->Usbc) {
    case UsbcIdle:
        /* v6: inserted, but no role for a while: keep the PD state for the trace. */
        Dev->StuckPolls = Inserted ? Dev->StuckPolls + 1 : 0;
        if (Dev->StuckPolls == USBC_STUCK_POLLS) {
            SwBatTrace(L"UsbcStuckStatus1", S1);
            SwBatTrace(L"UsbcStuckStatus2", S2);
            SwBatTrace(L"UsbcStuckSysStat", Sys);
        }
        Dev->HostStreak = HostSeen ? Dev->HostStreak + 1 : 0;
        Dev->SinkStreak = SinkSeen ? Dev->SinkStreak + 1 : 0;
        if (Dev->SinkStreak >= USBC_STREAK) {
            NTSTATUS cs;
            SwBatTrace(L"UsbcSinkStatus", 0);
            /* Sink-time policy gives a charger its input limit immediately.
             * For a dock this is only the 5 V/500 mA starting contract: keep
             * DockInputDone FALSE so the Ready state re-reads the 15 V PDO
             * after PS_RDY (review F10). */
            cs = SwBatConfigureSink(Dev);
            SwBatTrace(L"UsbcSinkPolicyStatus", (ULONG)cs);
            Dev->DockInputDone = FALSE;
            Dev->DockInputRetryAt = 0;
            if (NT_SUCCESS(cs)) {
                Dev->Usbc = UsbcSink;            /* WinX dock state machine owns RDO/DR swap/DP */
            }
        } else if (Dev->HostStreak >= USBC_STREAK) {
            SwBatTrace(L"UsbcHostBranch", 1);
            Status = SwBatUsbPortInit(Dev);
            SwBatTrace(L"UsbcPortInitStatus", (ULONG)Status);
            if (NT_SUCCESS(Status)) {
                Status = SwBatSetBqMode(Dev, BQ_MODE_OTG);
                SwBatDisableBqWatchdog(Dev);
                SwBatTrace(L"UsbcHostStatus", (ULONG)Status);
                if (NT_SUCCESS(Status)) {
                    SwBatUsbPins(TRUE);
                    Dev->Usbc = UsbcHost;
                    Dev->BoostBad = Dev->BoostRestartsInRow = Dev->BoostWait = 0;
                    Dev->DpHostPolls = 0;
                }
            }
        }
        break;
    case UsbcHost:
    case UsbcSink:
        Dev->GoneStreak = Inserted ? 0 : Dev->GoneStreak + 1;
        if (Dev->GoneStreak >= 2) {
            if (Dev->DpUp) {
                SwBatDpSetUp(Dev, FALSE, 0);
            }
            if (Dev->Usbc == UsbcHost) {
                SwBatUsbPins(FALSE);
                SwBatTrace(L"UsbcVbusOffStatus", (ULONG)SwBatSetBqMode(Dev, BQ_MODE_CHARGE));
            }
            Dev->Usbc = UsbcIdle;
            Dev->DockInputDone = FALSE;
            Dev->DockInputRetryAt = 0;
            Dev->HostStreak = Dev->SinkStreak = Dev->GoneStreak = Dev->StuckPolls = 0;
        } else if (Dev->Usbc == UsbcHost) {
            if (!HostSeen) {
                /* v12: a source appeared (PartnerPower) or the partner left:
                 * stop sourcing VBUS instead of leaving the boost on. */
                NTSTATUS bs;
                SwBatTrace(L"UsbcVbusRefused", S1);
                bs = SwBatSetBqMode(Dev, BQ_MODE_CHARGE);
                SwBatTrace(L"UsbcVbusOffStatus", (ULONG)bs);
                if (NT_SUCCESS(bs)) {
                    if (Dev->DpUp) {
                        SwBatDpSetUp(Dev, FALSE, 0);
                    }
                    Dev->Usbc = UsbcIdle;
                    Dev->DockInputDone = FALSE;
                    Dev->DockInputRetryAt = 0;
                    Dev->HostStreak = Dev->SinkStreak = 0;
                }
            } else {
                SwBatCheckBoost(Dev, Sys);
                /* v8: unpowered DP adapters: try DP Alt once, 2 s after VBUS on */
                if (!Dev->DpUp && Dev->DpHostPolls < DPALT_HOST_POLLS &&
                    ++Dev->DpHostPolls == DPALT_HOST_POLLS) {
                    SwBatDpAltCheck(Dev);
                }
                if (!Dev->DpUp && Dev->DpHostPolls >= DPALT_HOST_POLLS) {
                    /* DP Alt may have been configured before the one-shot
                     * attempt; report it once BM92T sees DP_EN. */
                    USHORT Dp = 0;
                    if (NT_SUCCESS(SwBatRead16(Dev->Pd, BM_DP_STATUS, &Dp)) &&
                        (Dp & BM_DP_EN) != 0) {
                        SwBatDpSetUp(Dev, TRUE, Dp);
                    }
                }
                /* v9: re-notify Host DP state periodically (WinX DockPoll does
                 * this for the dock path, which is handled below). */
                if (!(Dev->DpUp && ++Dev->DpNotifyPolls >= DPALT_NOTIFY_POLLS)) {
                    break;
                }
                {
                    USHORT Dp = Dev->DpStatus;
                    (VOID)SwBatRead16(Dev->Pd, BM_DP_STATUS, &Dp);
                    SwBatDpSetUp(Dev, (Dp & BM_DP_EN) != 0, Dp);
                }
            }
        } else { /* UsbcSink */
            if (Inserted && HostSeen) {
                /* v12: the source role disappeared while still inserted;
                 * debounce back to Idle before driving VBUS (WinX behavior). */
                SwBatTrace(L"UsbcSinkToHost", S1);
                if (Dev->DpUp) {
                    SwBatDpSetUp(Dev, FALSE, 0);
                }
                Dev->Usbc = UsbcIdle;
                Dev->DockInputDone = FALSE;
                Dev->DockInputRetryAt = 0;
                Dev->HostStreak = Dev->SinkStreak = 0;
            }
            /* For the dock, WinX DockPoll owns DP notifications. */
        }
        break;
    }
    if (Dev->Usbc != Old) {
        SwBatTrace(L"UsbcState", Dev->Usbc);
        SwBatTrace(L"UsbcStatus1", S1);
        SwBatTrace(L"UsbcStatus2", S2);
        SwBatTrace(L"UsbcChanges", ++Dev->UsbcChanges);
    }
}

/* Start state: keep what UEFI set up (VBUS out = host). Caller holds Dev->Lock. */
static VOID SwBatUsbcStart(PSWBAT_DEVICE Dev)
{
    USHORT S1 = 0, S2 = 0;
    UCHAR Pwr = 0, Sys = 0;
    BOOLEAN PartnerPower;

    Dev->Usbc = UsbcIdle;
    Dev->HostStreak = Dev->SinkStreak = Dev->GoneStreak = Dev->StuckPolls = 0;
    Dev->DockInputDone = FALSE;
    Dev->DockInputRetryAt = 0;
    Dev->DockHpdPrev = FALSE;
    Dev->DockResendCount = 0;
    Dev->DockResends = 0;
    Dev->DockHeartbeat = 0;
    Dev->DockI2cErrors = 0;
    Dev->PdFailures = 0;
    Dev->PdBackoffUntil = 0;
    Dev->PdResetBlocked = FALSE;
    Dev->LastPdOkTick = 0;
    Dev->PdPollEnabled = SwBatRegGet(L"PdPoll", 1) != 0;
    /* 1.0.0.29 S4: a timed-out SYS_RESET write may still have reset BM92T;
     * default off, enable only for a deliberate recovery test. */
    Dev->PdResetEnabled = SwBatRegGet(L"PdReset", 0) != 0;
    Dev->AdoptInheritedDp = SwBatRegGet(L"AdoptInheritedDp", 1) != 0;
    Dev->PendingAlert = 0;
    Dev->DpNotifyCount = 0;
    Dev->HubResendEnabled = SwBatRegGet(L"HubResend", 0) != 0;
    Dev->HubResendMax = SwBatRegGet(L"HubResendMax", 2);
    if (Dev->HubResendMax > 8) {
        Dev->HubResendMax = 8;
    }
    SwBatTrace(L"UsbcStartEnter", 1);
    SwBatTrace(L"DbgStage", 20);
    SwBatTrace(L"PdPollEnabled", Dev->PdPollEnabled ? 1u : 0u);
    SwBatTrace(L"PdResetEnabled", Dev->PdResetEnabled ? 1u : 0u);
    SwBatTrace(L"DpAllowed", Dev->DpAllowed ? 1u : 0u);
    SwBatTrace(L"AdoptInheritedDp", Dev->AdoptInheritedDp ? 1u : 0u);
    SwBatTrace(L"PdUpFreshMs", PD_UP_FRESH_MS);
    SwBatTrace(L"DpUpStale", 0);
    if (!Dev->PdPollEnabled) {
        /* A/B isolation: no BM92T/PD/DP I2C at all; keep the charger safe
         * (charge mode, no VBUS out) and let the battery timer read BQ/gauge. */
        (VOID)SwBatSetBqMode(Dev, BQ_MODE_CHARGE);
        SwBatTrace(L"UsbcPdPollDisabled", 1);
        SwBatTrace(L"UsbcStartState", Dev->Usbc);
        SwBatTrace(L"UsbcState", Dev->Usbc);
        SwBatTrace(L"DbgStage", 22);
        return;
    }
    {
        NTSTATUS Cs = SwBatReadRegs(Dev->Charger, CHARGER_SYSSTAT, &Sys, 1);
        if (!NT_SUCCESS(Cs)) {
            SwBatTrace(L"UsbcChargerReadFail", (ULONG)Cs);
            Sys = 0;
        }
    }
    SwBatTrace(L"DbgStage", 21);
    (VOID)SwBatRead16(Dev->Pd, BM_STATUS1, &S1);
    (VOID)SwBatRead16(Dev->Pd, BM_STATUS2, &S2);
    PartnerPower = ((Sys >> 6) & 3) == 1 || ((Sys >> 6) & 3) == 2;
    SwBatTrace(L"UsbcStartStatus1", S1);
    SwBatTrace(L"UsbcStartStatus2", S2);
    SwBatTrace(L"UsbcStartSysStat", Sys);
    if (NT_SUCCESS(SwBatReadRegs(Dev->Charger, BQ_PWR_ON, &Pwr, 1)) && (Pwr & BQ_MODE_MASK) == BQ_MODE_OTG) {
        Dev->Usbc = UsbcHost;                       /* GoneStreak turns VBUS off if nothing is there */
        Dev->DpHostPolls = 0;                       /* v8: UEFI R444 may have entered DP on this path */
        SwBatUsbPins(TRUE);
    } else if (PartnerPower) {
        Dev->Usbc = UsbcSink;                       /* WinX dock state machine takes over */
    }
    SwBatTrace(L"UsbcStartState", Dev->Usbc);
    SwBatTrace(L"UsbcState", Dev->Usbc);           /* v5: otherwise a value from an earlier boot stays */
    SwBatTrace(L"UsbcStartReg01", Pwr);
    SwBatTrace(L"HubResendEnabled", Dev->HubResendEnabled ? 1u : 0u);
    SwBatTrace(L"HubResendMax", Dev->HubResendMax);
    SwBatTrace(L"DbgStage", 22);
}

VOID SwBatEvtUsbcTimer(WDFTIMER Timer)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(SwBatGetTimer(Timer)->Device);
    WdfWaitLockAcquire(Dev->Lock, NULL);
    SwBatUsbcPoll(Dev);
    SwBatDockPoll(Dev);
    WdfWaitLockRelease(Dev->Lock);
    if (!Dev->Stopping) {
        WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(USBC_POLL_MS));    /* one-shot timer, re-armed */
    }
}

/* v9: gauge current for standby measurements. Caller holds Dev->Lock. */
static VOID SwBatTraceCurrent(PSWBAT_DEVICE Dev, ULONG VoltageMv)
{
    USHORT Cur = 0, Avg = 0, Qh = 0, RepCap = 0;
    LONG CurMa, AvgMa;
    ULONGLONG Tick;

    if (!NT_SUCCESS(SwBatRead16(Dev->Gauge, GAUGE_CURRENT, &Cur)) ||
        !NT_SUCCESS(SwBatRead16(Dev->Gauge, GAUGE_AVGCURRENT, &Avg))) {
        return;
    }
    /* 1 LSB = 0.3125 mA = 5/16 mA */
    CurMa = ((LONG)(SHORT)Cur * 5) / 16;
    AvgMa = ((LONG)(SHORT)Avg * 5) / 16;
    SwBatTrace(L"LastCurrentMa", (ULONG)CurMa);
    SwBatTrace(L"LastAvgCurrentMa", (ULONG)AvgMa);
    SwBatTrace(L"LastPowerMw", (ULONG)(LONG)(((LONGLONG)AvgMa * (LONGLONG)VoltageMv) / 1000));
    /* v10: coulomb counter and remaining capacity, 1 mAh per LSB with 5 mOhm */
    if (NT_SUCCESS(SwBatRead16(Dev->Gauge, GAUGE_QH, &Qh)) && NT_SUCCESS(SwBatRead16(Dev->Gauge, GAUGE_REPCAP, &RepCap))) {
        Tick = KeQueryInterruptTime();
        SwBatTrace(L"LastQh", (ULONG)(LONG)(SHORT)Qh);
        SwBatTrace(L"LastRepCapMah", RepCap);
        SwBatTrace(L"LastGaugeTickLo", (ULONG)Tick);
        SwBatTrace(L"LastGaugeTickHi", (ULONG)(Tick >> 32));
    }
}

/* Read gauge + charger into a BATTERY_STATUS. Caller holds Dev->Lock. */
static NTSTATUS SwBatReadStatus(PSWBAT_DEVICE Dev, PBATTERY_STATUS Out)
{
    USHORT Soc = 0, Vcell = 0;
    UCHAR Sys = 0;
    ULONG Percent = 0, VbusStat, ChrgStat;
    BOOLEAN Online, GaugeOk = FALSE, ChargerOk = FALSE;
    NTSTATUS GaugeStatus, Status;

    /* Gauge and charger are independent I2C devices. A gauge timeout must not
     * stop us from reading BQ SYS_STAT: otherwise AC/charging never updates
     * and the battery icon stays stale after plug/unplug. */
    GaugeStatus = SwBatRead16(Dev->Gauge, GAUGE_REPSOC, &Soc);
    if (NT_SUCCESS(GaugeStatus)) {
        GaugeStatus = SwBatRead16(Dev->Gauge, GAUGE_VCELL, &Vcell);
    }
    if (NT_SUCCESS(GaugeStatus)) {
        SwBatTrace(L"LastGaugeError", 0);
        GaugeOk = TRUE;
        Percent = Soc >> 8;
        if (Percent > 100) {
            Percent = 100;
        }
    } else {
        SwBatTrace(L"LastGaugeError", (ULONG)GaugeStatus);
    }

    Status = SwBatReadRegs(Dev->Charger, CHARGER_SYSSTAT, &Sys, 1);
    if (NT_SUCCESS(Status)) {
        SwBatTrace(L"LastChargerError", 0);
        SwBatTrace(L"LastChargerOkTickLo", (ULONG)(KeQueryInterruptTime() / 10000u));
        ChargerOk = TRUE;
        VbusStat = (Sys >> 6) & 3;
        ChrgStat = (Sys >> 4) & 3;
        Online = (VbusStat == 1 || VbusStat == 2) && (Sys & 0x04) != 0;   /* OTG (3) = Switch supplies VBUS */
        Out->PowerState = 0;
        if (Online) {
            Out->PowerState |= BATTERY_POWER_ON_LINE;
            if (ChrgStat == 1 || ChrgStat == 2) {
                Out->PowerState |= BATTERY_CHARGING;
            }
        } else {
            Out->PowerState |= BATTERY_DISCHARGING;
        }
    } else {
        /* Keep the previous AC/charging state rather than inventing "on battery". */
        SwBatTrace(L"LastChargerError", (ULONG)Status);
        Out->PowerState = Dev->Last.PowerState;
    }

    Out->Capacity = GaugeOk ? Percent : Dev->Last.Capacity;
    Out->Voltage = GaugeOk ? (((ULONG)(Vcell >> 3) * 625u) / 1000u) : Dev->Last.Voltage;
    Out->Rate = (LONG)BATTERY_UNKNOWN_RATE;
    if (!GaugeOk && !ChargerOk) {
        return GaugeStatus;
    }
    return STATUS_SUCCESS;
}

/* -------------------------------------------------------- battery class */

NTSTATUS SwBatQueryTag(PVOID Context, PULONG BatteryTag)
{
    PSWBAT_DEVICE Dev = (PSWBAT_DEVICE)Context;
    *BatteryTag = (Dev->Gauge != NULL) ? BATTERY_TAG : BATTERY_TAG_INVALID;
    return (Dev->Gauge != NULL) ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

static NTSTATUS SwBatReturn(PVOID Source, ULONG Size, PVOID Buffer, ULONG BufferLength, PULONG ReturnedLength)
{
    *ReturnedLength = Size;
    if (BufferLength < Size) {
        return STATUS_BUFFER_TOO_SMALL;
    }
    RtlCopyMemory(Buffer, Source, Size);
    return STATUS_SUCCESS;
}

NTSTATUS SwBatQueryInformation(PVOID Context, ULONG BatteryTag, BATTERY_QUERY_INFORMATION_LEVEL Level, LONG AtRate,
                               PVOID Buffer, ULONG BufferLength, PULONG ReturnedLength)
{
    PSWBAT_DEVICE Dev = (PSWBAT_DEVICE)Context;
    UNREFERENCED_PARAMETER(AtRate);

    *ReturnedLength = 0;
    if (BatteryTag != BATTERY_TAG) {
        return STATUS_NO_SUCH_DEVICE;
    }
    switch (Level) {
    case BatteryInformation: {
        BATTERY_INFORMATION Info;
        RtlZeroMemory(&Info, sizeof(Info));
        Info.Capabilities = BATTERY_SYSTEM_BATTERY | BATTERY_CAPACITY_RELATIVE;
        Info.Technology = 1;                       /* rechargeable */
        Info.Chemistry[0] = 'L'; Info.Chemistry[1] = 'I'; Info.Chemistry[2] = 'O'; Info.Chemistry[3] = 'N';
        Info.DesignedCapacity = 100;
        Info.FullChargedCapacity = 100;
        Info.DefaultAlert1 = 5;
        Info.DefaultAlert2 = 10;
        Info.CriticalBias = 0;
        Info.CycleCount = 0;
        return SwBatReturn(&Info, sizeof(Info), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryGranularityInformation: {
        BATTERY_REPORTING_SCALE Scale = { 1, 100 };
        return SwBatReturn(&Scale, sizeof(Scale), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryTemperature: {
        USHORT Raw = 0;
        ULONG Kelvin10;
        NTSTATUS Status;
        WdfWaitLockAcquire(Dev->Lock, NULL);
        Status = SwBatRead16(Dev->Gauge, GAUGE_TEMP, &Raw);
        WdfWaitLockRelease(Dev->Lock);
        if (!NT_SUCCESS(Status)) {
            return Status;
        }
        Kelvin10 = (ULONG)((((LONG)(SHORT)Raw) * 10) / 256 + 2732);
        return SwBatReturn(&Kelvin10, sizeof(Kelvin10), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryEstimatedTime: {
        ULONG Time = BATTERY_UNKNOWN_TIME;
        return SwBatReturn(&Time, sizeof(Time), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryDeviceName: {
        static const WCHAR Name[] = L"Nintendo Switch Battery";
        return SwBatReturn((PVOID)Name, sizeof(Name), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryManufactureName: {
        static const WCHAR Name[] = L"Nintendo";
        return SwBatReturn((PVOID)Name, sizeof(Name), Buffer, BufferLength, ReturnedLength);
    }
    case BatteryUniqueID: {
        static const WCHAR Name[] = L"SwitchBAT0";
        return SwBatReturn((PVOID)Name, sizeof(Name), Buffer, BufferLength, ReturnedLength);
    }
    default:
        return STATUS_INVALID_DEVICE_REQUEST;
    }
}

NTSTATUS SwBatSetInformation(PVOID Context, ULONG BatteryTag, BATTERY_SET_INFORMATION_LEVEL Level, PVOID Buffer)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryTag);
    UNREFERENCED_PARAMETER(Level);
    UNREFERENCED_PARAMETER(Buffer);
    return STATUS_NOT_SUPPORTED;
}

NTSTATUS SwBatQueryStatus(PVOID Context, ULONG BatteryTag, PBATTERY_STATUS BatteryStatus)
{
    PSWBAT_DEVICE Dev = (PSWBAT_DEVICE)Context;
    NTSTATUS Status;
    if (BatteryTag != BATTERY_TAG) {
        return STATUS_NO_SUCH_DEVICE;
    }
    WdfWaitLockAcquire(Dev->Lock, NULL);
    Status = SwBatReadStatus(Dev, BatteryStatus);
    WdfWaitLockRelease(Dev->Lock);
    return Status;
}

/* Status changes are found by the poll timer, which calls BatteryClassStatusNotify. */
NTSTATUS SwBatSetStatusNotify(PVOID Context, ULONG BatteryTag, PBATTERY_NOTIFY BatteryNotify)
{
    UNREFERENCED_PARAMETER(Context);
    UNREFERENCED_PARAMETER(BatteryNotify);
    return (BatteryTag == BATTERY_TAG) ? STATUS_SUCCESS : STATUS_NO_SUCH_DEVICE;
}

NTSTATUS SwBatDisableStatusNotify(PVOID Context)
{
    UNREFERENCED_PARAMETER(Context);
    return STATUS_SUCCESS;
}

VOID SwBatEvtTimer(WDFTIMER Timer)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(SwBatGetTimer(Timer)->Device);
    BATTERY_STATUS Now;
    BOOLEAN Changed = FALSE;

    WdfWaitLockAcquire(Dev->Lock, NULL);
    if (NT_SUCCESS(SwBatReadStatus(Dev, &Now))) {
        Changed = (Now.PowerState != Dev->Last.PowerState) || (Now.Capacity != Dev->Last.Capacity);
        SwBatTrace(L"LastPowerState", Now.PowerState);
        SwBatTrace(L"LastCapacity", Now.Capacity);
        SwBatTrace(L"LastVoltage", Now.Voltage);
        SwBatTraceCurrent(Dev, Now.Voltage);
        /* v11: timer owns Dev->Last so a QueryStatus between ticks cannot
         * swallow a power-state transition; notify below uses the old value. */
        Dev->Last = Now;
    }
    WdfWaitLockRelease(Dev->Lock);
    SwBatTrace(L"TimerRuns", (ULONG)InterlockedIncrement(&Dev->TimerRuns));
    if (Changed && Dev->ClassHandle != NULL) {
        (VOID)BatteryClassStatusNotify(Dev->ClassHandle);
    }
    if (!Dev->Stopping) {
        WdfTimerStart(Timer, WDF_REL_TIMEOUT_IN_MS(POLL_MS));    /* one-shot timer, re-armed */
    }
}

/* ------------------------------------------------------------------- PnP */

NTSTATUS SwBatEvtPrepareHardware(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(Device);
    ULONG Count = WdfCmResourceListGetCount(Translated), Index;
    UNREFERENCED_PARAMETER(Raw);
    SwBatTrace(L"DbgStage", 1);

    Dev->Connections = 0;
    for (Index = 0; Index < Count; ++Index) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR Desc = WdfCmResourceListGetDescriptor(Translated, Index);
        if (Desc != NULL && Desc->Type == CmResourceTypeConnection &&
            Desc->u.Connection.Class == CM_RESOURCE_CONNECTION_CLASS_SERIAL &&
            Desc->u.Connection.Type == CM_RESOURCE_CONNECTION_TYPE_SERIAL_I2C) {
            LARGE_INTEGER Id;
            Id.LowPart = Desc->u.Connection.IdLowPart;
            Id.HighPart = (LONG)Desc->u.Connection.IdHighPart;
            if (Dev->Connections == 0) {
                Dev->GaugeId = Id;
            } else if (Dev->Connections == 1) {
                Dev->ChargerId = Id;
            } else if (Dev->Connections == 2) {
                Dev->PdId = Id;                     /* BM92T, UEFI R378+ */
            }
            Dev->Connections++;
        }
    }
    SwBatTrace(L"I2cConnections", Dev->Connections);
    SwBatTrace(L"GaugeIdLow", Dev->GaugeId.LowPart);
    SwBatTrace(L"GaugeIdHigh", (ULONG)Dev->GaugeId.HighPart);
    SwBatTrace(L"ChargerIdLow", Dev->ChargerId.LowPart);
    return (Dev->Connections >= 2) ? STATUS_SUCCESS : STATUS_DEVICE_CONFIGURATION_ERROR;
}

NTSTATUS SwBatEvtSelfManagedIoInit(WDFDEVICE Device)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(Device);
    BATTERY_MINIPORT_INFO Info;
    BATTERY_STATUS First;
    NTSTATUS Status;

    { ULONGLONG T0 = KeQueryInterruptTime();
      SwBatTrace(L"SbStartTickLo", (ULONG)T0);
      SwBatTrace(L"SbStartTickHi", (ULONG)(T0 >> 32)); }
    Status = SwBatOpenTarget(Device, Dev->GaugeId, &Dev->Gauge);
    SwBatTrace(L"OpenGaugeStatus", (ULONG)Status);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Status = SwBatOpenTarget(Device, Dev->ChargerId, &Dev->Charger);
    SwBatTrace(L"OpenChargerStatus", (ULONG)Status);    /* not fatal: unknown = on battery */

    WdfWaitLockAcquire(Dev->Lock, NULL);
    Status = SwBatReadStatus(Dev, &First);
    if (NT_SUCCESS(Status)) {
        Dev->Last = First;
    }
    WdfWaitLockRelease(Dev->Lock);
    SwBatTrace(L"FirstReadStatus", (ULONG)Status);
    if (NT_SUCCESS(Status)) {
        SwBatTrace(L"FirstCapacity", First.Capacity);
        SwBatTrace(L"FirstVoltage", First.Voltage);
        SwBatTrace(L"FirstPowerState", First.PowerState);
    }

    RtlZeroMemory(&Info, sizeof(Info));
    Info.MajorVersion = BATTERY_CLASS_MAJOR_VERSION;
    Info.MinorVersion = BATTERY_CLASS_MINOR_VERSION;
    Info.Context = Dev;
    Info.QueryTag = SwBatQueryTag;
    Info.QueryInformation = SwBatQueryInformation;
    Info.SetInformation = SwBatSetInformation;
    Info.QueryStatus = SwBatQueryStatus;
    Info.SetStatusNotify = SwBatSetStatusNotify;
    Info.DisableStatusNotify = SwBatDisableStatusNotify;
    Info.Pdo = WdfDeviceWdmGetPhysicalDevice(Device);
    Info.DeviceName = NULL;
    Status = BatteryClassInitializeDevice(&Info, &Dev->ClassHandle);
    SwBatTrace(L"ClassInitStatus", (ULONG)Status);
    if (!NT_SUCCESS(Status)) {
        Dev->ClassHandle = NULL;
        return Status;
    }

    if (Dev->Timer == NULL) {
        WDF_TIMER_CONFIG TimerConfig;
        WDF_OBJECT_ATTRIBUTES Attributes;
        /* v3: v2 used a periodic passive-level timer, which never ran (no
         * LastPowerState trace, AC icon stuck after unplugging). KMDF does
         * not allow periodic timers at passive level, so use a one-shot
         * timer that the callback re-arms. */
        WDF_TIMER_CONFIG_INIT(&TimerConfig, SwBatEvtTimer);
        TimerConfig.AutomaticSerialization = FALSE;
        WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attributes, SWBAT_TIMER);
        Attributes.ParentObject = Device;
        Attributes.ExecutionLevel = WdfExecutionLevelPassive;
        Status = WdfTimerCreate(&TimerConfig, &Attributes, &Dev->Timer);
        SwBatTrace(L"TimerCreateStatus", (ULONG)Status);
        if (NT_SUCCESS(Status)) {
            SwBatGetTimer(Dev->Timer)->Device = Device;
        } else {
            Dev->Timer = NULL;
        }
    }
    Dev->Stopping = FALSE;
    if (Dev->Timer != NULL) {
        WdfTimerStart(Dev->Timer, WDF_REL_TIMEOUT_IN_MS(POLL_MS));
    }

    /* v4: USB-C role switching, only with the BM92T connection (R378+) and the charger. */
    SwBatTrace(L"DbgStage", 2);
    if (Dev->Connections >= 3 && Dev->Charger != NULL && Dev->Pd == NULL) {
        Status = SwBatOpenTarget(Device, Dev->PdId, &Dev->Pd);
        SwBatTrace(L"OpenPdStatus", (ULONG)Status);
    }
    SwBatTrace(L"DbgStage", 3);
    if (Dev->Pd != NULL) {
        SwBatTrace(L"DbgStage", 4);
        Dev->PdBoard = SwBatAula;                    /* OLED/Aula: 4-lane dock */
        SwBatTrace(L"DbgStage", 5);
        SwBatDockPrepareHpd();
        SwBatTrace(L"DbgStage", 6);
        Dev->DpAllowed = SwBatRegGet(L"DpAlt", 1) != 0;
        if (Dev->DpCallback == NULL) {
            SwBatTrace(L"DbgStage", 7);
            UNICODE_STRING Name;
            OBJECT_ATTRIBUTES Oa;
            RtlInitUnicodeString(&Name, L"\\Callback\\SwitchWoaDpAlt");
            InitializeObjectAttributes(&Oa, &Name, OBJ_CASE_INSENSITIVE | OBJ_PERMANENT | OBJ_KERNEL_HANDLE, NULL, NULL);
            SwBatTrace(L"DpAltCallbackStatus", (ULONG)ExCreateCallback(&Dev->DpCallback, &Oa, TRUE, TRUE));
        }
        SwBatTrace(L"DbgStage", 8);
        WdfWaitLockAcquire(Dev->Lock, NULL);
        SwBatUsbcStart(Dev);
        WdfWaitLockRelease(Dev->Lock);
        SwBatTrace(L"DbgStage", 9);
        if (Dev->UsbcTimer == NULL) {
            WDF_TIMER_CONFIG TimerConfig;
            WDF_OBJECT_ATTRIBUTES Attributes;
            WDF_TIMER_CONFIG_INIT(&TimerConfig, SwBatEvtUsbcTimer);
            TimerConfig.AutomaticSerialization = FALSE;
            WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attributes, SWBAT_TIMER);
            Attributes.ParentObject = Device;
            Attributes.ExecutionLevel = WdfExecutionLevelPassive;
            Status = WdfTimerCreate(&TimerConfig, &Attributes, &Dev->UsbcTimer);
            SwBatTrace(L"UsbcTimerCreateStatus", (ULONG)Status);
            if (NT_SUCCESS(Status)) {
                SwBatGetTimer(Dev->UsbcTimer)->Device = Device;
            } else {
                Dev->UsbcTimer = NULL;
            }
        }
        if (Dev->UsbcTimer != NULL) {
            WdfTimerStart(Dev->UsbcTimer, WDF_REL_TIMEOUT_IN_MS(USBC_POLL_MS));
        }
        SwBatTrace(L"DbgStage", 10);
    }
    return STATUS_SUCCESS;
}

VOID SwBatEvtSelfManagedIoCleanup(WDFDEVICE Device)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(Device);
    Dev->Stopping = TRUE;
    if (Dev->Timer != NULL) {
        WdfTimerStop(Dev->Timer, TRUE);
    }
    if (Dev->UsbcTimer != NULL) {
        WdfTimerStop(Dev->UsbcTimer, TRUE);
    }
    if (Dev->Pd != NULL && Dev->Dock.owned) {
        ULONG I;
        WdfWaitLockAcquire(Dev->Lock, NULL);
        for (I = 0; I < 6 && Dev->Dock.owned; ++I) {
            SwBatDockPoll(Dev);
            if (Dev->Dock.owned) {
                SwBatSleepMs(100);
            }
        }
        if (Dev->Dock.owned) {
            SwDockStopped(&Dev->Dock);
        }
        WdfWaitLockRelease(Dev->Lock);
    }
    if (Dev->DpCallback != NULL) {
        ObDereferenceObject(Dev->DpCallback);       /* the object itself stays (OBJ_PERMANENT) */
        Dev->DpCallback = NULL;
    }
    if (Dev->ClassHandle != NULL) {
        (VOID)BatteryClassUnload(Dev->ClassHandle);
        Dev->ClassHandle = NULL;
    }
}

VOID SwBatEvtIoDeviceControl(WDFQUEUE Queue, WDFREQUEST Request, size_t OutputLength, size_t InputLength, ULONG IoControlCode)
{
    PSWBAT_DEVICE Dev = SwBatGetDevice(WdfIoQueueGetDevice(Queue));
    NTSTATUS Status = STATUS_NOT_SUPPORTED;
    UNREFERENCED_PARAMETER(OutputLength);
    UNREFERENCED_PARAMETER(InputLength);
    UNREFERENCED_PARAMETER(IoControlCode);

    if (Dev->ClassHandle != NULL) {
        /* battc completes the IRP itself unless it does not handle it. */
        Status = BatteryClassIoctl(Dev->ClassHandle, WdfRequestWdmGetIrp(Request));
    }
    if (Status == STATUS_NOT_SUPPORTED) {
        WdfRequestComplete(Request, Status);
    }
}

NTSTATUS SwBatEvtDeviceAdd(WDFDRIVER Driver, PWDFDEVICE_INIT DeviceInit)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
    WDF_OBJECT_ATTRIBUTES Attributes;
    WDF_IO_QUEUE_CONFIG QueueConfig;
    WDFDEVICE Device;
    PSWBAT_DEVICE Dev;
    NTSTATUS Status;
    UNREFERENCED_PARAMETER(Driver);

    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pnp);
    Pnp.EvtDevicePrepareHardware = SwBatEvtPrepareHardware;
    Pnp.EvtDeviceSelfManagedIoInit = SwBatEvtSelfManagedIoInit;
    Pnp.EvtDeviceSelfManagedIoCleanup = SwBatEvtSelfManagedIoCleanup;
    WdfDeviceInitSetPnpPowerEventCallbacks(DeviceInit, &Pnp);

    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&Attributes, SWBAT_DEVICE);
    Status = WdfDeviceCreate(&DeviceInit, &Attributes, &Device);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }
    Dev = SwBatGetDevice(Device);
    Status = WdfWaitLockCreate(WDF_NO_OBJECT_ATTRIBUTES, &Dev->Lock);
    if (!NT_SUCCESS(Status)) {
        return Status;
    }

    WDF_IO_QUEUE_CONFIG_INIT_DEFAULT_QUEUE(&QueueConfig, WdfIoQueueDispatchParallel);
    QueueConfig.EvtIoDeviceControl = SwBatEvtIoDeviceControl;
    return WdfIoQueueCreate(Device, &QueueConfig, WDF_NO_OBJECT_ATTRIBUTES, WDF_NO_HANDLE);
}

NTSTATUS DriverEntry(PDRIVER_OBJECT DriverObject, PUNICODE_STRING RegistryPath)
{
    WDF_DRIVER_CONFIG Config;

    if (RegistryPath->Length / sizeof(WCHAR) + 12 < RTL_NUMBER_OF(SwBatParamsPath)) {
        RtlCopyMemory(SwBatParamsPath, RegistryPath->Buffer, RegistryPath->Length);
        RtlCopyMemory(&SwBatParamsPath[RegistryPath->Length / sizeof(WCHAR)], L"\\Parameters", sizeof(L"\\Parameters"));
        (VOID)RtlCreateRegistryKey(RTL_REGISTRY_ABSOLUTE, SwBatParamsPath);
    }
    SwBatTrace(L"DriverVersion", 30);

    WDF_DRIVER_CONFIG_INIT(&Config, SwBatEvtDeviceAdd);
    return WdfDriverCreate(DriverObject, RegistryPath, WDF_NO_OBJECT_ATTRIBUTES, &Config, WDF_NO_HANDLE);
}
