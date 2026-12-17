# swrail — OLED Joy-Con rail driver (UART, no Bluetooth)

Task-11 implementation. New, standalone driver; no existing driver modified, not deployed.

- Reference: L4T `joycon-serdev` non-SIO UART mode (`0xA5`, `19 01 03`/`19 81 03`, `0x91/0x92/0x94`, CRC8 `0x8D`, `REQ_DEV_INFO`, `0x30` input, IMU/rumble/LED/battery).
- Right rail: `ACPI\NVDA0100` (UAR2/UART-B `0x70006040`, IRQ `0x45`). No DSDT change.
- Left rail: UART-C `0x70006200`; ACPI node needed (`ACPI\SWOA0E01`), proposal in `patches/swrail-acpi-left.patch` (not applied) + UEFI clock/pinmux.
- VHF HID: gamepad report 1 (16 buttons, hat, 4 axes), IMU report 2, battery report 3; output report 4 = 8-byte rumble, report 5 = LED mask.
- Hotplug: UART liveness/timeout (no hardware detect GPIO in v1); boot-with-attached works by starting the handshake immediately in D0.
- Not done in v1: high-baud switch (stays 1 Mbps), SPI calibration (uses 1024/2048/3072 defaults), detect GPIO, combined L+R gamepad, VHF output validation on hardware.

## Build

```powershell
powershell -ExecutionPolicy Bypass -File src\swrail\build-swrail.ps1 -OutDir F:\switch-woa\build\swrail
```

Output: `swrail.sys` (30,112 B, build `115A31D3...`), `swrail.inf`, `swrail.cdf`.
Build uses the WDK 10.0.26100 KMDF 1.15 headers/libs, `vhfkm.lib`, `libcntpr.lib`, and
`F:\switch-woa\tools\llvm-full\LLVM\bin` clang-cl/lld-link.

## Install (not performed; needs test signing / test VM)

1. `pnputil /add-driver swrail.inf /install` on the test Switch (test-signing enabled).
2. Right Joy-Con slid onto the rail; `Get-PnpDevice | ? InstanceId -match 'NVDA0100'` should show `swrail` bound.
3. `Get-PnpDevice -Class HIDClass` should show the new HID gamepad; `joy.cpl` buttons/sticks.
4. Left rail only after applying the ACPI/UEFI patch and rebuilding/installing the DSDT; check `SWOA0E01`.

See `notes/fix-rail.md` for details, protocol mapping, validation and open blockers.

