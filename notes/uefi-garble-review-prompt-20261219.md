# UEFI garble review request — Switch OLED UEFI internal-screen garble (English)

Please review this Nintendo Switch OLED Windows-on-Switch UEFI internal-display corruption issue. Do not modify the SD card or device; only analyze root cause and suggest the smallest verifiable fix.

## Symptom

- The Switch **internal screen** is garbled during the **UEFI initialization** stage.
- The previous working build (loaded from SD `wp11/bl33.bin` via Hekate `l4t=1`) showed the internal UEFI screen normally:
  - `G:\wp11\bl33-v4.bin` (`648AF1FD…`), payload = `F:\switch-woa\build\dock-kit-20261217\TEGRA210_EFI.v4.fd` (`023E1015C5D78FCC…`, 917504 B, DEBUG build).
- Every U14 build made this session garbles the internal screen.

## Builds tested

Each `bl33` has the same 6064-byte WPSHIM header as the working v4 (byte-identical); payloads were verified.

| Build | Source/changes | Mode | Compiler | UEFI SHA-256 | Result |
|---|---|---|---|---|---|
| v4 (working) | old `/root/uefi-work` tree, built 12/17 | DEBUG | VPS newer GCC (likely 15) | `023E1015…` | internal screen OK |
| U14 release | local + rail + U14 | RELEASE | Ubuntu 22.04 GCC 11.4 | `6CA62836…` | garbled |
| U14 debug | local + rail + U14 | DEBUG | GCC 11.4 | `EB943B8E…` | garbled |
| U14 no-rail debug | local + U14, v4 DSDT + baseline ClockManagement | DEBUG | GCC 11.4 | `7C1E3135…` | garbled |
| U14 no-rail GCC12 | same | DEBUG | GCC 12.3 | failed at `UsbBusDxe` | not tested |

- U14 only changes three USB2-pad register writes in `XuPads()` in `Drivers/SdMmcDxe/SdMmc.c`.
- Rail only added `clock_enable_uart(1/2)` in `ClockManagement.c` and the UAR2/UAR3/SWOA0E01/SPWR DSDT nodes; removing rail still garbles.
- RELEASE and DEBUG both garble; no-rail still garbles.
- The new HDMI monitor showing solid blue is a separate issue; the user confirmed this garble is on the **internal screen**.
- `bl33` generated with `F:\switch-woa\repos\windows-switch\shim\build.py chain <FD> --clean --delay-ms 10000`; old/new shim headers are byte-identical.

## Source and build environment

- Current source: `F:\switch-woa\build\uefi-u14\local-edk2\root\uefi-work\edk2\NintendoSwitchPkg` (extracted from the WSL `ext4.vhdx`, source snapshot ~12/05; contains `XuPads`, `SdMmc.c` 96 KB; contains bl33-shim MemoryMap, Windows Boot Manager PlatformBm, EarlyMark/FbFont/Tegra8250SerialPortLib; `DpAltModeDxe` is disabled).
- The real v4 source was never archived. `build\upload\build-v4.log` shows v4 was built in `/root/uefi-work/edk2`, DEBUG.
- `build\uefi-u14\pkg` is a separate git tree (base `6c31d86`), with no `XuPads` and no bl33-shim MemoryMap; it was not used as final source.
- Local build VM: QEMU Ubuntu 22.04 (TCG), `aarch64-linux-gnu-gcc` 11.4. The working v4 was built on the VPS (Linux 7.3.9, likely GCC 15).
- Evidence: `F:\switch-woa\notes\uefi-garble-review-20261219.md`, `uefi-u14-build-20261219.md`.

## Questions

1. What is the most likely root cause: GCC 11/12 code-generation difference, missing display-init fixes between the 12/05 source snapshot and the 12/17 v4 build, or something else?
2. If the v4 source is lost, is **v4 UEFI with only the `SdMmcDxe` module replaced** feasible? What tools/steps are needed, or what is a better minimal verification?
3. Which 2–3 display-init files/registers/memory-map items should be checked first, and what is the smallest next experiment?
