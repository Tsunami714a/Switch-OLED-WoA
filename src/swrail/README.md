# swrail — SwitchWOA Joy-Con rail driver (0.7.0, merged from SwitchJOY 0.6.0)

Our own build/identity of the mature **SwitchJOY 0.6.0** rail base (upstream
`hayato41200/Windows-for-Switch-Drivers`, `drivers/SwitchJoy`). The complete
upstream code was merged into this folder so the driver is built, signed and
maintained by this project and SwitchCenter calls it as `swrail` / `swrailsvc`.

## What is in the merged base

- Both rails on one device: `ACPI\NVDA0100`; UART-B (right, `0x70006040`) and UART-C
  (left, `0x70006200`), clocks/pinmux/GPIO mapped by the driver — no new UEFI node.
- **Real-time attach/detach**: `Detect()` senses the TX-line level on PE6 (left)
  and PH6 (right) through GPIO; every 500 ms while disconnected, and every 100 ms
  when a connected Joy-Con stops answering. Records `L_/R_Detected`, `Connected`,
  `Attaches`; attach increments immediately, detach calls `Gone()`.
- Battery, charge mode, SPI stick calibration, colors, HD rumble, player LEDs.
- Both Joy-Con together = one XInput controller; optional VHF HID gamepad.
- `swrailsvc`: auto-pair on the rail, wireless Joy-Con bridged into the gamepad;
  state/events under `HKLM\SOFTWARE\SwitchWOA\JoyCon` (kept so SwitchCenter notices
  keep working).
- Quick-menu input hold: device interface `{5C0E3A52-7F0B-4C5E-9A41-5B2D574A4F59}`,
  IOCTL `0x0022A404`; SwitchCenter's `PadHold` uses it unchanged.

## Merge/identity changes from upstream 0.6.0

| Item | Upstream | Here |
|---|---|---|
| Driver/service | `switchjoy` | `swrail` |
| User service | `switchjoysvc` | `swrailsvc` |
| Parameters | `Services\switchjoy\Parameters` | `Services\swrail\Parameters` |
| Driver version | 0.6.0.0 | 0.7.0.0 |
| Binaries | `switchjoy.sys`, `switchjoysvc.exe` | `swrail.sys`, `swrailsvc.exe` |
| Notice state key | `SOFTWARE\SwitchWOA\JoyCon` | unchanged |
| XInput / PadHold GUIDs | upstream GUIDs | unchanged |

SwitchCenter (`app/SwitchCenter/src`) was updated to read `swrail` / `swrailsvc`
(Notices.cs, QuickMenu.cs, MainForm.cs, LangZh.cs). The old mouse-mode swrail
source is kept under `pre-merge-20261222/` as a reference; SwitchCenter's mouse
mode continues to use XInput.

## Build

```powershell
powershell -ExecutionPolicy Bypass -File src\swrail\build-swrail.ps1
```

Output (default `F:\switch-woa\build\swrail-merge-20261222`):
`swrail.sys`, `swrailsvc.exe`, `swrail.inf`, `swrail.cat`, signed with
`F:\switch-woa\build\cert-wide\wide.pfx` (Switch trusts `SwitchWOA Wide Test Signing`).

Clang-cl/lld from `F:\switch-woa\tools\llvm-full\LLVM\bin`; WDK 10.0.26100.0;
MSVC ARM64 headers/libs from `msvc-aarch64\crt\include` and `msvc-arm64-lib`.

## Install / rollback

The driver package binds `ACPI\NVDA0100`. Uninstalling the old `switchjoy` device
requires a reboot before Windows re-enumerates the rail. Backup of old package and
parameters: `D:\wp11\backup\switchjoy-20261222-1535`.
Details and verification checklist: `notes/swrail-merge-20261222.md`.
