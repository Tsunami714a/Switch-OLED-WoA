/* swrail - Nintendo Switch OLED Joy-Con rail driver (UART, no Bluetooth pairing)
 *
 * Reference: L4T switchroot/kernel/l4t-kernel-4.9 drivers/input/joystick/joycon-serdev.c
 *            (non-SIO UART mode: 0xA5 handshake, 19 01 03 / 19 81 03 frames, 0x91/0x92/0x94)
 *            and the existing Windows switchsio VHF/CRC/axis helpers.
 *
 * Right rail: ACPI\NVDA0100 (UAR2, UART-B 0x70006040, IRQ 0x45).
 * Left rail : UART-C 0x70006200 (needs the ACPI/UEFI node; see patches/swrail-acpi-left.patch).
 *
 * Only the new swrail sources/patches/notes are part of task-11; no existing driver is modified.
 * Not deployed.
 */
#include <ntddk.h>
#include <ntstrsafe.h>
#include <wdf.h>
#include <acpiioct.h>
#include <vhf.h>
#include "sio_protocol.h"

#define SWRAIL_RX_CAP       2048
#define SWRAIL_POLL_MS      8
#define SWRAIL_REPLY_MS     300
#define SWRAIL_INPUT_MS     1200
#define SWRAIL_INIT_RETRIES 4
#define MS_TO_100NS(ms)     ((ULONGLONG)(ms) * 10000ULL)

/* 8250-compatible register offsets (Tegra UART) */
enum { R_DATA = 0, R_IER, R_FIFO, R_LCR, R_MCR, R_LSR, R_MSR, R_SCR, R_IRDA };

/* L4T UART header commands (non-SIO / Joy-Con rail) */
#define JC_CMD_EXTSEND      0x91
#define JC_CMD_EXTRET       0x92
#define JC_CMD_INITRET      0x94
#define JC_CMD_HANDSHAKE    0xA5
#define JC_OUTPUT_RUMBLE    0x10
#define JC_OUTPUT_SUBCMD    0x01

/* Subcommands */
#define JC_SUBCMD_DEVINFO   0x02
#define JC_SUBCMD_REPORTMODE 0x03
#define JC_SUBCMD_SPI_READ  0x10
#define JC_SUBCMD_LEDS      0x30
#define JC_SUBCMD_ENABLE_IMU 0x40
#define JC_SUBCMD_ENABLE_VIB 0x48

/* Input report ids (inside 0x92 packets) */
#define JC_IN_ID_SUBCMD     0x21
#define JC_IN_ID_IMU        0x30
#define JC_IN_ID_MCU        0x31
#define JC_IN_ID_BUTTON     0x3F

#pragma pack(push, 1)
typedef struct {
    UCHAR Magic[3];       /* 19 01 03 TX; 19 81 03 RX */
    UCHAR Size;           /* 7 + data length */
    UCHAR Pad;
    UCHAR Command;
    UCHAR Header[5];
    UCHAR Crc;
} UART_PACKET;
#pragma pack(pop)
C_ASSERT(sizeof(UART_PACKET) == 12);

#pragma pack(push, 1)
typedef struct { UCHAR Id; USHORT Buttons; UCHAR Hat; SHORT Axis[4]; } PAD_REPORT;
typedef struct { UCHAR Id; UCHAR Count; SHORT Accel[3]; SHORT Gyro[3]; } IMU_REPORT;
typedef struct { UCHAR Id; UCHAR Level; UCHAR Charging; UCHAR Reserved; } BAT_REPORT;
#pragma pack(pop)
C_ASSERT(sizeof(PAD_REPORT) == 12);
C_ASSERT(sizeof(IMU_REPORT) == 14);
C_ASSERT(sizeof(BAT_REPORT) == 4);

static UCHAR InputDescriptor[] = {
    /* Game pad, report 1: 16 buttons, hat, 4 axes, 2 output reports (rumble/LED) */
    0x05,0x01, 0x09,0x05, 0xA1,0x01, 0x85,0x01,
    0x05,0x09, 0x19,0x01, 0x29,0x10, 0x15,0x00, 0x25,0x01, 0x75,0x01, 0x95,0x10, 0x81,0x02,
    0x05,0x01, 0x09,0x39, 0x15,0x00, 0x25,0x07, 0x75,0x04, 0x95,0x01, 0x81,0x42, 0x95,0x01, 0x81,0x03,
    0x09,0x30, 0x09,0x31, 0x09,0x33, 0x09,0x34, 0x16,0x01,0x80, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x04, 0x81,0x02,
    0x06,0x00,0xFF, 0x09,0x04, 0x85,0x04, 0x09,0x05, 0x15,0x00, 0x26,0xFF,0x00, 0x75,0x08, 0x95,0x08, 0x91,0x02,
    0x85,0x05, 0x09,0x06, 0x75,0x08, 0x95,0x01, 0x91,0x02, 0xC0,
    /* IMU, report 2: count + 3 accel + 3 gyro (int16) */
    0x06,0x00,0xFF, 0x09,0x07, 0xA1,0x01, 0x85,0x02,
    0x09,0x08, 0x15,0x00, 0x25,0x0F, 0x75,0x08, 0x95,0x01, 0x81,0x02,
    0x09,0x09, 0x16,0x00,0x80, 0x26,0xFF,0x7F, 0x75,0x10, 0x95,0x06, 0x81,0x02, 0xC0,
    /* Battery, report 3: level 0-100, charging */
    0x06,0x00,0xFF, 0x09,0x0A, 0xA1,0x01, 0x85,0x03,
    0x09,0x0B, 0x15,0x00, 0x25,0x64, 0x75,0x08, 0x95,0x01, 0x81,0x02,
    0x09,0x0C, 0x15,0x00, 0x25,0x01, 0x75,0x08, 0x95,0x01, 0x81,0x02,
    0x09,0x0D, 0x75,0x08, 0x95,0x01, 0x81,0x03, 0xC0
};

enum {
    PH_START = 0, PH_MAC, PH_HID_DISC, PH_HID_CONN, PH_HID_RATE,
    PH_DEVINFO, PH_REPORTMODE, PH_VIB, PH_IMU, PH_LEDS, PH_READY
};

typedef struct {
    WDFDEVICE Device;
    WDFTIMER Timer;
    VHFHANDLE Vhf;
    volatile ULONG *Uart;
    ULONG Base;
    BOOLEAN IsRight;
    BOOLEAN Powered, Running;
    BOOLEAN VhfReady;

    UCHAR Rx[SWRAIL_RX_CAP];
    ULONG RxHead, RxCount;

    ULONG Phase;
    BOOLEAN Waiting;
    UCHAR ExpectedCmd;
    UCHAR ExpectedHdr;
    ULONG Retries;
    ULONGLONG PhaseTick;
    ULONGLONG LastSend;
    UCHAR SubcmdNum;
    UCHAR SubcmdWaiting;
    UCHAR SubcmdId;
    ULONGLONG LastInput;
    BOOLEAN HadInput;
    UCHAR DevType;         /* 1 left, 2 right */

    UCHAR PendingRumble[8];
    UCHAR LastRumble[8];
    volatile BOOLEAN RumblePending;
    UCHAR PendingLed;
    volatile BOOLEAN LedPending;

    PAD_REPORT LastPad;
    BOOLEAN PadDelivered;
    IMU_REPORT LastImu;
    BOOLEAN ImuDelivered;
    BAT_REPORT LastBat;
    BOOLEAN BatDelivered;
    UCHAR LastBatRaw;
    USHORT LastButtons;
    UCHAR LastHat;
    SHORT LastAxes[4];
    ULONG ReportedPhase;
} SWRAIL_DEVICE;

WDF_DECLARE_CONTEXT_TYPE_WITH_NAME(SWRAIL_DEVICE, SwRailDevice)

DRIVER_INITIALIZE DriverEntry;
static EVT_WDF_DRIVER_DEVICE_ADD Add;
static EVT_WDF_DEVICE_PREPARE_HARDWARE Prepare;
static EVT_WDF_DEVICE_RELEASE_HARDWARE Release;
static EVT_WDF_DEVICE_D0_ENTRY EnterD0;
static EVT_WDF_DEVICE_D0_ENTRY_POST_INTERRUPTS_ENABLED Start;
static EVT_WDF_DEVICE_D0_EXIT_PRE_INTERRUPTS_DISABLED Stop;
static EVT_WDF_DEVICE_D0_EXIT ExitD0;
static VOID Poll(WDFTIMER Timer);
static EVT_VHF_ASYNC_OPERATION WriteReport;

static ULONG ReadReg(SWRAIL_DEVICE *D, ULONG R) { return READ_REGISTER_ULONG(D->Uart + R); }
static VOID WriteReg(SWRAIL_DEVICE *D, ULONG R, ULONG V) { WRITE_REGISTER_ULONG(D->Uart + R, V); }

static VOID TracePhase(SWRAIL_DEVICE *D, ULONG Phase)
{
    WDFKEY Key;
    DECLARE_CONST_UNICODE_STRING(Name, L"RailPhase");
    if (Phase == D->ReportedPhase) return;
    D->ReportedPhase = Phase;
    if (NT_SUCCESS(WdfDeviceOpenRegistryKey(D->Device, PLUGPLAY_REGKEY_DEVICE, KEY_SET_VALUE,
                                           WDF_NO_OBJECT_ATTRIBUTES, &Key))) {
        (VOID)WdfRegistryAssignULong(Key, &Name, Phase);
        WdfRegistryClose(Key);
    }
}

/* Optional ACPI SPWR(0/1) on the rail device. Left UART-C (SWOA0E01) uses it for
 * CAR/SMUX/SGIO clock+pinmux; UAR2 (right) may not define SPWR, in which case the
 * UEFI patch is responsible and this call is ignored. */
static VOID RailPower(SWRAIL_DEVICE *D, ULONG On)
{
    ACPI_EVAL_INPUT_BUFFER_SIMPLE_INTEGER Input;
    ACPI_EVAL_OUTPUT_BUFFER Reply;
    WDF_MEMORY_DESCRIPTOR In, Out;
    WDF_REQUEST_SEND_OPTIONS Options;
    ULONG_PTR Bytes = 0;
    RtlZeroMemory(&Input, sizeof(Input));
    RtlZeroMemory(&Reply, sizeof(Reply));
    Input.Signature = ACPI_EVAL_INPUT_BUFFER_SIMPLE_INTEGER_SIGNATURE;
    RtlCopyMemory(Input.MethodName, "SPWR", 4);
    Input.IntegerArgument = On;
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&In, &Input, sizeof(Input));
    WDF_MEMORY_DESCRIPTOR_INIT_BUFFER(&Out, &Reply, sizeof(Reply));
    WDF_REQUEST_SEND_OPTIONS_INIT(&Options, WDF_REQUEST_SEND_OPTION_TIMEOUT |
                                  WDF_REQUEST_SEND_OPTION_IGNORE_TARGET_STATE);
    WDF_REQUEST_SEND_OPTIONS_SET_TIMEOUT(&Options, WDF_REL_TIMEOUT_IN_MS(1500));
    (VOID)WdfIoTargetSendIoctlSynchronously(WdfDeviceGetIoTarget(D->Device), NULL,
        IOCTL_ACPI_EVAL_METHOD, &In, &Out, &Options, &Bytes);
}

static VOID UartWrite(SWRAIL_DEVICE *D, const UCHAR *Data, ULONG Len)
{
    ULONGLONG Deadline = KeQueryInterruptTime() + MS_TO_100NS(100);
    for (ULONG i = 0; i < Len; ++i) {
        while (!(ReadReg(D, R_LSR) & 0x20) && KeQueryInterruptTime() < Deadline)
            KeStallExecutionProcessor(5);
        WriteReg(D, R_DATA, Data[i]);
    }
}

static VOID SendPacket(SWRAIL_DEVICE *D, UCHAR Cmd, const UCHAR Hdr[5],
                       const UCHAR *Data, ULONG Len)
{
    UART_PACKET P;
    UCHAR Crc;
    RtlZeroMemory(&P, sizeof(P));
    P.Magic[0] = 0x19; P.Magic[1] = 0x01; P.Magic[2] = 0x03;
    P.Size = (UCHAR)(7 + Len);
    P.Command = Cmd;
    if (Hdr) RtlCopyMemory(P.Header, Hdr, 5);
    Crc = (Cmd == JC_CMD_HANDSHAKE) ? 0 : SioCrc8((const UCHAR *)&P.Pad, 7);
    P.Crc = Crc;
    UartWrite(D, (const UCHAR *)&P, sizeof(P));
    if (Data && Len) UartWrite(D, Data, Len);
}

static VOID SubmitPad(SWRAIL_DEVICE *D)
{
    HID_XFER_PACKET X;
    PAD_REPORT R;
    if (!D->Vhf) return;
    R.Id = 1;
    R.Buttons = D->LastButtons;
    R.Hat = D->LastHat;
    RtlCopyMemory(R.Axis, D->LastAxes, sizeof(R.Axis));
    if (D->PadDelivered && RtlEqualMemory(&R, &D->LastPad, sizeof(R))) return;
    X.reportId = R.Id;
    X.reportBuffer = (PUCHAR)&R;
    X.reportBufferLen = sizeof(R);
    if (NT_SUCCESS(VhfReadReportSubmit(D->Vhf, &X))) {
        D->LastPad = R;
        D->PadDelivered = TRUE;
    }
}

static VOID SubmitImu(SWRAIL_DEVICE *D, UCHAR Count, const SHORT Accel[3], const SHORT Gyro[3])
{
    HID_XFER_PACKET X;
    IMU_REPORT R;
    if (!D->Vhf) return;
    R.Id = 2;
    R.Count = Count;
    RtlCopyMemory(R.Accel, Accel, sizeof(R.Accel));
    RtlCopyMemory(R.Gyro, Gyro, sizeof(R.Gyro));
    X.reportId = R.Id;
    X.reportBuffer = (PUCHAR)&R;
    X.reportBufferLen = sizeof(R);
    (VOID)VhfReadReportSubmit(D->Vhf, &X);
}

static VOID SubmitBattery(SWRAIL_DEVICE *D, UCHAR Raw)
{
    HID_XFER_PACKET X;
    BAT_REPORT R;
    UCHAR Level;
    if (!D->Vhf) return;
    Level = (UCHAR)((Raw & 0x0F) * 25);
    if (Level > 100) Level = 100;
    R.Id = 3;
    R.Level = Level;
    R.Charging = (Raw & 0x10) ? 1 : 0;
    R.Reserved = 0;
    if (D->BatDelivered && Raw == D->LastBatRaw && R.Level == D->LastBat.Level &&
        R.Charging == D->LastBat.Charging) return;
    X.reportId = R.Id;
    X.reportBuffer = (PUCHAR)&R;
    X.reportBufferLen = sizeof(R);
    if (NT_SUCCESS(VhfReadReportSubmit(D->Vhf, &X))) {
        D->LastBat = R;
        D->LastBatRaw = Raw;
        D->BatDelivered = TRUE;
    }
}

static VOID SubmitNeutral(SWRAIL_DEVICE *D)
{
    D->LastButtons = 0;
    D->LastHat = 8;
    RtlZeroMemory(D->LastAxes, sizeof(D->LastAxes));
    D->PadDelivered = FALSE;
    SubmitPad(D);
}

static NTSTATUS StartHid(SWRAIL_DEVICE *D)
{
    VHF_CONFIG C;
    NTSTATUS S;
    VHF_CONFIG_INIT(&C, WdfDeviceWdmGetDeviceObject(D->Device),
                    sizeof(InputDescriptor), InputDescriptor);
    C.VhfClientContext = D;
    C.EvtVhfAsyncOperationWriteReport = WriteReport;
    S = VhfCreate(&C, &D->Vhf);
    if (NT_SUCCESS(S)) {
        S = VhfStart(D->Vhf);
        if (!NT_SUCCESS(S)) {
            VhfDelete(D->Vhf, TRUE);
            D->Vhf = NULL;
        } else {
            D->VhfReady = TRUE;
        }
    } else {
        D->Vhf = NULL;
    }
    return S;
}

/* VHF output report: ID 4 = 8-byte rumble, ID 5 = LED mask. */
static VOID WriteReport(PVOID Context, VHFOPERATIONHANDLE Op, PVOID OpContext,
                        PHID_XFER_PACKET Xfer)
{
    SWRAIL_DEVICE *D = (SWRAIL_DEVICE *)Context;
    UNREFERENCED_PARAMETER(OpContext);
    if (D && Xfer && Xfer->reportBuffer && Xfer->reportBufferLen) {
        UCHAR Id = Xfer->reportBuffer[0];
        if (Id == 4 && Xfer->reportBufferLen >= 9) {
            RtlCopyMemory(D->PendingRumble, Xfer->reportBuffer + 1, 8);
            D->RumblePending = TRUE;
        } else if (Id == 5 && Xfer->reportBufferLen >= 2) {
            D->PendingLed = Xfer->reportBuffer[1];
            D->LedPending = TRUE;
        }
    }
    VhfAsyncOperationComplete(Op, STATUS_SUCCESS);
}

static VOID NextPhase(SWRAIL_DEVICE *D);

static VOID SendSubcmd(SWRAIL_DEVICE *D, UCHAR Id, const UCHAR *Data, ULONG Len)
{
    UCHAR req[32];
    UCHAR hdr[5] = {0};
    USHORT size = (USHORT)(11 + Len);
    RtlZeroMemory(req, sizeof(req));
    req[0] = JC_OUTPUT_SUBCMD;
    req[1] = D->SubcmdNum;
    D->SubcmdNum = (UCHAR)((D->SubcmdNum + 1) & 0x0F);
    RtlCopyMemory(req + 2, D->LastRumble, 8);
    req[10] = Id;
    if (Data && Len) RtlCopyMemory(req + 11, Data, Len);
    hdr[0] = (UCHAR)(size >> 8);
    hdr[1] = (UCHAR)(size & 0xFF);
    D->SubcmdWaiting = Id;
    D->Waiting = TRUE;
    D->ExpectedCmd = JC_CMD_EXTRET;
    D->ExpectedHdr = Id;
    D->LastSend = KeQueryInterruptTime();
    D->PhaseTick = D->LastSend;
    SendPacket(D, JC_CMD_EXTRET, hdr, req, 11 + Len);
}

static VOID SendPhase(SWRAIL_DEVICE *D)
{
    UCHAR hdr[5] = {0};
    UCHAR data[16] = {0};
    D->Waiting = TRUE;
    D->PhaseTick = KeQueryInterruptTime();
    D->LastSend = D->PhaseTick;
    D->ExpectedHdr = 0;
    switch (D->Phase) {
    case PH_START: {
        const UCHAR magic[4] = {0xA1, 0xA2, 0xA3, 0xA4};
        UartWrite(D, magic, sizeof(magic));
        hdr[0] = 0x02; hdr[1] = 0x01; hdr[2] = 0x7E;
        D->ExpectedCmd = JC_CMD_HANDSHAKE;
        SendPacket(D, JC_CMD_HANDSHAKE, hdr, NULL, 0);
        break;
    }
    case PH_MAC:
        hdr[0] = 0x01;
        D->ExpectedCmd = JC_CMD_INITRET; D->ExpectedHdr = 0x01;
        SendPacket(D, JC_CMD_EXTSEND, hdr, NULL, 0);
        break;
    case PH_HID_DISC:
        hdr[0] = 0x11;
        D->ExpectedCmd = JC_CMD_INITRET; D->ExpectedHdr = 0x11;
        SendPacket(D, JC_CMD_EXTSEND, hdr, NULL, 0);
        break;
    case PH_HID_CONN:
        hdr[0] = 0x10;
        D->ExpectedCmd = JC_CMD_INITRET; D->ExpectedHdr = 0x10;
        SendPacket(D, JC_CMD_EXTSEND, hdr, NULL, 0);
        break;
    case PH_HID_RATE:
        hdr[0] = 0x12; hdr[1] = 0x04; hdr[2] = 0x00; hdr[3] = 0x00; hdr[4] = 0x12;
        data[0] = 0x0F; data[1] = 0x00; data[2] = 0x00; data[3] = 0x00;
        D->ExpectedCmd = JC_CMD_INITRET; D->ExpectedHdr = 0x12;
        SendPacket(D, JC_CMD_EXTSEND, hdr, data, 4);
        break;
    case PH_DEVINFO:
        SendSubcmd(D, JC_SUBCMD_DEVINFO, NULL, 0);
        break;
    case PH_REPORTMODE:
        data[0] = 0x30;
        SendSubcmd(D, JC_SUBCMD_REPORTMODE, data, 1);
        break;
    case PH_VIB:
        data[0] = 0x01;
        SendSubcmd(D, JC_SUBCMD_ENABLE_VIB, data, 1);
        break;
    case PH_IMU:
        data[0] = 0x01;
        SendSubcmd(D, JC_SUBCMD_ENABLE_IMU, data, 1);
        break;
    case PH_LEDS:
        data[0] = (D->DevType == 2) ? 0x01 : 0x02;
        SendSubcmd(D, JC_SUBCMD_LEDS, data, 1);
        break;
    default:
        D->Waiting = FALSE;
        break;
    }
}

static VOID NextPhase(SWRAIL_DEVICE *D)
{
    D->Waiting = FALSE;
    D->Retries = 0;
    D->SubcmdWaiting = 0;
    D->PhaseTick = KeQueryInterruptTime();
    if (D->Phase < PH_LEDS) {
        D->Phase++;
    } else {
        D->Phase = PH_READY;
        D->LastInput = KeQueryInterruptTime();
        D->HadInput = FALSE;
    }
    TracePhase(D, D->Phase);
    if (D->Phase != PH_READY) SendPhase(D);
}

static VOID ResetRail(SWRAIL_DEVICE *D)
{
    D->Phase = PH_START;
    D->Waiting = FALSE;
    D->Retries = 0;
    D->PhaseTick = KeQueryInterruptTime();
    D->SubcmdWaiting = 0;
    D->HadInput = FALSE;
    D->DevType = 0;
    D->PadDelivered = D->ImuDelivered = D->BatDelivered = FALSE;
    D->RumblePending = D->LedPending = FALSE;
    TracePhase(D, D->Phase);
    SubmitNeutral(D);
}

/* Parse one complete UART RX packet (P points at 19 81 03 ...). */
static VOID HandlePacket(SWRAIL_DEVICE *D, const UCHAR *P, ULONG Total)
{
    UCHAR Cmd = P[5];
    const UCHAR *Hdr = P + 6;
    const UCHAR *Data = P + 12;
    ULONG DataLen = Total - 12;
    if (DataLen > 300) return;

    if (Cmd == JC_CMD_HANDSHAKE) {
        if (D->Waiting && D->ExpectedCmd == JC_CMD_HANDSHAKE) {
            D->Phase = PH_MAC;
            NextPhase(D);
        }
        return;
    }
    if (Cmd == JC_CMD_INITRET) {
        if (D->Waiting && D->ExpectedCmd == JC_CMD_INITRET && Hdr[0] == D->ExpectedHdr)
            NextPhase(D);
        return;
    }
    if (Cmd != JC_CMD_EXTRET || DataLen < 1) return;

    if (Data[0] == JC_IN_ID_SUBCMD && DataLen >= 18) {
        /* joycon_input_report: 0 id, 1 timer, 2 bat, 3-5 buttons, 6-11 sticks,
         * 12 vibrator, 13 ack, 14 id, 15.. data. */
        UCHAR Ack = Data[13];
        UCHAR Id = Data[14];
        if (D->Waiting && D->ExpectedCmd == JC_CMD_EXTRET && Id == D->SubcmdWaiting) {
            if (Id == JC_SUBCMD_DEVINFO && DataLen > 17) {
                D->DevType = Data[17];
                if (D->DevType != 1 && D->DevType != 2) D->DevType = D->IsRight ? 2 : 1;
            }
            if (Ack & 0x80) {
                NextPhase(D);
            } else {
                D->Retries++;
                if (D->Retries > SWRAIL_INIT_RETRIES) ResetRail(D);
                else { D->Waiting = FALSE; D->SubcmdWaiting = 0; }
            }
        }
        return;
    }

    if (Data[0] == JC_IN_ID_IMU || Data[0] == JC_IN_ID_BUTTON || Data[0] == JC_IN_ID_MCU) {
        UCHAR Bat = Data[2];
        ULONG Btn = (ULONG)Data[3] | ((ULONG)Data[4] << 8) | ((ULONG)Data[5] << 16);
        USHORT B = 0;
        UCHAR x, y, Hat;
        SHORT Axes[4];
        D->LastInput = KeQueryInterruptTime();
        D->HadInput = TRUE;

        if (Btn & (1u << 3)) B |= (1u << 0);      /* A */
        if (Btn & (1u << 2)) B |= (1u << 1);      /* B */
        if (Btn & (1u << 1)) B |= (1u << 2);      /* X */
        if (Btn & (1u << 0)) B |= (1u << 3);      /* Y */
        if (Btn & (1u << 22)) B |= (1u << 4);     /* L */
        if (Btn & (1u << 6)) B |= (1u << 5);      /* R */
        if (Btn & (1u << 23)) B |= (1u << 6);     /* ZL */
        if (Btn & (1u << 7)) B |= (1u << 7);      /* ZR */
        if (Btn & (1u << 8)) B |= (1u << 8);      /* - */
        if (Btn & (1u << 9)) B |= (1u << 9);      /* + */
        if (Btn & (1u << 11)) B |= (1u << 10);    /* L3 */
        if (Btn & (1u << 10)) B |= (1u << 11);    /* R3 */
        if (Btn & (1u << 12)) B |= (1u << 12);    /* Home */
        if (Btn & (1u << 13)) B |= (1u << 13);    /* Capture */
        if (Btn & ((1u << 21) | (1u << 5))) B |= (1u << 14); /* SL */
        if (Btn & ((1u << 20) | (1u << 4))) B |= (1u << 15); /* SR */
        x = (UCHAR)(!!(Btn & (1u << 18)) - !!(Btn & (1u << 19)));
        y = (UCHAR)(!!(Btn & (1u << 16)) - !!(Btn & (1u << 17)));
        {
            static const UCHAR hat[3][3] = {{7,0,1},{6,8,2},{5,4,3}};
            Hat = hat[y + 1][x + 1];
        }
        {
            int lx = Data[6] | ((Data[7] & 15) << 8);
            int ly = (Data[7] >> 4) | (Data[8] << 4);
            int rx = Data[9] | ((Data[10] & 15) << 8);
            int ry = (Data[10] >> 4) | (Data[11] << 4);
            Axes[0] = (D->DevType == 2) ? SioAxis(rx) : SioAxis(lx);
            Axes[1] = (D->DevType == 2) ? (SHORT)-SioAxis(ry) : (SHORT)-SioAxis(ly);
            Axes[2] = (SHORT)-SioAxis(ry);
            Axes[3] = SioAxis(rx);
        }
        if (B != D->LastButtons || Hat != D->LastHat || !RtlEqualMemory(Axes, D->LastAxes, sizeof(Axes))) {
            D->LastButtons = B;
            D->LastHat = Hat;
            RtlCopyMemory(D->LastAxes, Axes, sizeof(Axes));
            SubmitPad(D);
        }
        SubmitBattery(D, Bat);
        if (DataLen >= 14 && Data[0] == JC_IN_ID_IMU) {
            UCHAR Count = (UCHAR)(Data[12] & 0x0F);
            if (Count && 13u + (ULONG)Count * 12u <= DataLen) {
                const UCHAR *S = Data + 13 + (Count - 1) * 12;
                SHORT Accel[3], Gyro[3];
                Accel[0] = (SHORT)(-SioSigned16(S + 2) * 1000 / 4096);
                Accel[1] = (SHORT)(SioSigned16(S) * 1000 / 4096);
                Accel[2] = (SHORT)(SioSigned16(S + 4) * 1000 / 4096);
                Gyro[0] = (SHORT)SioSigned16(S + 6);
                Gyro[1] = (SHORT)SioSigned16(S + 8);
                Gyro[2] = (SHORT)SioSigned16(S + 10);
                SubmitImu(D, Count, Accel, Gyro);
            }
        }
        return;
    }
}

static VOID DrainRx(SWRAIL_DEVICE *D)
{
    UCHAR In[128];
    for (;;) {
        ULONG n = 0;
        while (n < sizeof(In) && (ReadReg(D, R_LSR) & 1)) {
            In[n++] = (UCHAR)ReadReg(D, R_DATA);
            if (n > 96) break;
        }
        if (!n) break;
        for (ULONG i = 0; i < n; ++i) {
            if (D->RxCount < SWRAIL_RX_CAP) {
                D->Rx[(D->RxHead + D->RxCount) % SWRAIL_RX_CAP] = In[i];
                D->RxCount++;
            }
        }
        /* Consume complete 19 81 03 packets. */
        for (;;) {
            ULONG skip = 0;
            UCHAR tmp[4];
            while (skip + 3 <= D->RxCount) {
                for (ULONG j = 0; j < 3; ++j)
                    tmp[j] = D->Rx[(D->RxHead + skip + j) % SWRAIL_RX_CAP];
                if (tmp[0] == 0x19 && tmp[1] == 0x81 && tmp[2] == 0x03) break;
                skip++;
            }
            if (skip + 4 > D->RxCount) {
                /* keep last 3 bytes for a magic that may straddle reads */
                ULONG keep = D->RxCount < 3 ? D->RxCount : 3;
                D->RxHead = (D->RxHead + D->RxCount - keep) % SWRAIL_RX_CAP;
                D->RxCount = keep;
                break;
            }
            if (skip) {
                D->RxHead = (D->RxHead + skip) % SWRAIL_RX_CAP;
                D->RxCount -= skip;
            }
            if (D->RxCount < 4) break;
            {
                UCHAR sz = D->Rx[(D->RxHead + 3) % SWRAIL_RX_CAP];
                ULONG total = (ULONG)sz + 5;
                UCHAR Pkt[320];
                if (total < 12 || total > sizeof(Pkt)) {
                    D->RxHead = (D->RxHead + 1) % SWRAIL_RX_CAP;
                    D->RxCount--;
                    continue;
                }
                if (D->RxCount < total) break;
                for (ULONG j = 0; j < total; ++j)
                    Pkt[j] = D->Rx[(D->RxHead + j) % SWRAIL_RX_CAP];
                D->RxHead = (D->RxHead + total) % SWRAIL_RX_CAP;
                D->RxCount -= total;
                HandlePacket(D, Pkt, total);
            }
        }
    }
}

static VOID Tick(SWRAIL_DEVICE *D)
{
    ULONGLONG Now = KeQueryInterruptTime();
    if (!D->Powered || !D->Running) return;
    DrainRx(D);
    if (D->Vhf && D->VhfReady && D->Phase == PH_READY) {
        if (D->RumblePending) {
            UCHAR r[9];
            r[0] = JC_OUTPUT_RUMBLE;
            RtlCopyMemory(r + 1, D->PendingRumble, 8);
            RtlCopyMemory(D->LastRumble, D->PendingRumble, 8);
            D->RumblePending = FALSE;
            SendPacket(D, JC_CMD_EXTRET, NULL, r, sizeof(r));
        }
        if (D->LedPending && !D->Waiting) {
            UCHAR d[1];
            d[0] = D->PendingLed;
            D->LedPending = FALSE;
            SendSubcmd(D, JC_SUBCMD_LEDS, d, 1);
        }
        if (D->HadInput && Now - D->LastInput > MS_TO_100NS(SWRAIL_INPUT_MS)) {
            ResetRail(D);
        }
    }
    if (D->Waiting) {
        if (Now - D->LastInput > MS_TO_100NS(SWRAIL_REPLY_MS) &&
            Now - D->LastSend > MS_TO_100NS(SWRAIL_REPLY_MS)) {
            D->Retries++;
            if (D->Retries > SWRAIL_INIT_RETRIES) ResetRail(D);
            else { D->Waiting = FALSE; D->SubcmdWaiting = 0; }
        }
    } else if (D->Phase != PH_READY && D->VhfReady &&
               (D->Phase == PH_START || Now - D->PhaseTick > MS_TO_100NS(100))) {
        SendPhase(D);
    }
}

static VOID Poll(WDFTIMER Timer)
{
    SWRAIL_DEVICE *D = SwRailDevice((WDFDEVICE)WdfTimerGetParentObject(Timer));
    Tick(D);
}

static NTSTATUS EnterD0(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Previous)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    UNREFERENCED_PARAMETER(Previous);
    D->Powered = FALSE;
    RailPower(D, 1);
    /* 1 Mbps low-rate detection baud; UART-B (48 MHz) needs divisor 3, UART-C (16 MHz) 1. */
    {
        UCHAR dll = D->IsRight ? 3 : 1;
        WriteReg(D, R_LCR, 0x83);
        WriteReg(D, R_DATA, dll);
        WriteReg(D, R_IER, 0);
        WriteReg(D, R_LCR, 3);
        WriteReg(D, R_IRDA, 0);
        WriteReg(D, R_FIFO, 0x47);
        WriteReg(D, R_MCR, 0x62);
    }
    D->RxHead = D->RxCount = 0;
    D->Powered = TRUE;
    ResetRail(D);
    return STATUS_SUCCESS;
}

static NTSTATUS Start(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Previous)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    UNREFERENCED_PARAMETER(Previous);
    if (!D->VhfReady) {
        NTSTATUS S = StartHid(D);
        if (!NT_SUCCESS(S)) return S;
    }
    D->Running = TRUE;
    WdfTimerStart(D->Timer, WDF_REL_TIMEOUT_IN_MS(1));
    return STATUS_SUCCESS;
}

static NTSTATUS Stop(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    UNREFERENCED_PARAMETER(Target);
    D->Running = FALSE;
    WdfTimerStop(D->Timer, TRUE);
    D->Powered = FALSE;
    SubmitNeutral(D);
    return STATUS_SUCCESS;
}

static NTSTATUS ExitD0(WDFDEVICE Device, WDF_POWER_DEVICE_STATE Target)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    UNREFERENCED_PARAMETER(Target);
    D->Powered = FALSE;
    RailPower(D, 0);
    return STATUS_SUCCESS;
}

static NTSTATUS Release(WDFDEVICE Device, WDFCMRESLIST Translated)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    UNREFERENCED_PARAMETER(Translated);
    if (D->Vhf) { VhfDelete(D->Vhf, TRUE); D->Vhf = NULL; D->VhfReady = FALSE; }
    if (D->Uart) { MmUnmapIoSpace((PVOID)D->Uart, 0x40); D->Uart = NULL; }
    return STATUS_SUCCESS;
}

static NTSTATUS Prepare(WDFDEVICE Device, WDFCMRESLIST Raw, WDFCMRESLIST Translated)
{
    SWRAIL_DEVICE *D = SwRailDevice(Device);
    LARGE_INTEGER Uart = {0};
    BOOLEAN Have = FALSE;
    for (ULONG i = 0; i < WdfCmResourceListGetCount(Translated); ++i) {
        PCM_PARTIAL_RESOURCE_DESCRIPTOR T = WdfCmResourceListGetDescriptor(Translated, i);
        PCM_PARTIAL_RESOURCE_DESCRIPTOR R = WdfCmResourceListGetDescriptor(Raw, i);
        if (!T || !R) continue;
        if (T->Type == CmResourceTypeMemory && R->Type == CmResourceTypeMemory &&
            T->u.Memory.Length >= 0x40) {
            Uart = T->u.Memory.Start;
            Have = TRUE;
            break;
        }
    }
    if (!Have) return STATUS_DEVICE_CONFIGURATION_ERROR;
    D->Base = (ULONG)Uart.QuadPart;
    D->IsRight = (D->Base == 0x70006040);
    D->Uart = MmMapIoSpaceEx(Uart, 0x40, PAGE_READWRITE | PAGE_NOCACHE);
    if (!D->Uart) return STATUS_INSUFFICIENT_RESOURCES;
    return STATUS_SUCCESS;
}

static NTSTATUS Add(WDFDRIVER Driver, PWDFDEVICE_INIT Init)
{
    WDF_PNPPOWER_EVENT_CALLBACKS Pnp;
    WDF_TIMER_CONFIG Timer;
    WDF_OBJECT_ATTRIBUTES A;
    WDFDEVICE Device;
    SWRAIL_DEVICE *D;
    NTSTATUS S;
    UNREFERENCED_PARAMETER(Driver);
    WDF_PNPPOWER_EVENT_CALLBACKS_INIT(&Pnp);
    Pnp.EvtDevicePrepareHardware = Prepare;
    Pnp.EvtDeviceReleaseHardware = Release;
    Pnp.EvtDeviceD0Entry = EnterD0;
    Pnp.EvtDeviceD0EntryPostInterruptsEnabled = Start;
    Pnp.EvtDeviceD0ExitPreInterruptsDisabled = Stop;
    Pnp.EvtDeviceD0Exit = ExitD0;
    WdfDeviceInitSetPnpPowerEventCallbacks(Init, &Pnp);
    WDF_OBJECT_ATTRIBUTES_INIT_CONTEXT_TYPE(&A, SWRAIL_DEVICE);
    S = WdfDeviceCreate(&Init, &A, &Device);
    if (!NT_SUCCESS(S)) return S;
    D = SwRailDevice(Device);
    RtlZeroMemory(D, sizeof(*D));
    D->Device = Device;
    WDF_TIMER_CONFIG_INIT(&Timer, Poll);
    Timer.AutomaticSerialization = FALSE;
    WDF_OBJECT_ATTRIBUTES_INIT(&A);
    A.ParentObject = Device;
    A.ExecutionLevel = WdfExecutionLevelPassive;
    S = WdfTimerCreate(&Timer, &A, &D->Timer);
    if (!NT_SUCCESS(S)) return S;
    return STATUS_SUCCESS;
}

NTSTATUS DriverEntry(PDRIVER_OBJECT Object, PUNICODE_STRING Path)
{
    WDF_DRIVER_CONFIG C;
    WDF_DRIVER_CONFIG_INIT(&C, Add);
    return WdfDriverCreate(Object, Path, WDF_NO_OBJECT_ATTRIBUTES, &C, WDF_NO_HANDLE);
}
