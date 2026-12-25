# UEFI `XuPads` U14 补丁（待审查，未构建/未刷）

> **状态更正（2026-12-26 复核）**：本文件是 2026-12-19 的历史审查稿，其中 hub 在 `GET_DESCRIPTOR` 失败是当时现场；后续底座 USB hub（键鼠/U盘）与直插 USB-C OTG 均已按用户实机确认可用。当前以 [`STATUS.md`](../STATUS.md) 为准。

日期：2026-12-19。依据：`notes/dock-usb-findings.md` §7、§9.4、U14；当前 USB 现场（根端口 5 的 hub 在 `GET_DESCRIPTOR` 失败、`VID_0000&PID_0002` Problem 43）。

**状态：已在本地改过的 UEFI 源码上应用并生成 diff，未编译、未部署、未刷 UEFI。** 需要审查、构建、备份原 UEFI 后再决定。

## 当前 UEFI 与源码定位（2026-12-19）

- 当前使用的镜像：**`F:\switch-woa\build\ucefi\NintendoSwitch-rail-acpi.fd`**，917,504 B，SHA-256 `7BBEB50FFB996457488F39201F24377F27BDF006D29699CA7401E69FE19D3580`（12/18 03:27）。含 `ClockManagement` 的 UART-B/C enable + `Dsdt.asl` 的 `UAR2` 可见 / `UAR3`+`SWOA0E01`+`SPWR`；`NintendoSwitch.fd`（`C165AD6C…`）是仅 UART 的中间版，`TEGRA210_EFI-baseline.fd`（`98A1E6CD…`）是未加 rail 的基线。
- **本地改过的源码**：WSL 磁盘 `F:\switch-woa\wsl\Ubuntu2204\ext4.vhdx` 里的 `/root/uefi-work/edk2/NintendoSwitchPkg`（167 个文件；`FwReleaseInfo` 为 `09c3ade4` / `12/05/2026`）。本机 WSL2 的 HCS 服务不可用（`HCS_E_SERVICE_NOT_AVAILABLE`），不能直接 `wsl -d`；已用 7-Zip 从 vhdx 解到：
  `F:\switch-woa\build\uefi-u14\local-edk2\root\uefi-work\edk2\NintendoSwitchPkg`
- 在该本地源码上再应用 `build/ucefi/rail-uefi-valid.diff`（ClockManagement）和 `rail-valid.diff`（Dsdt，`patch -F 5` 成功），得到与当前 rail-acpi 对应的源码；然后应用本 U14 改动。
- 当前 UEFI 的构建树记录在 VPS `/root/swrail-build/edk2/NintendoSwitchPkg`（见 `notes/fix-rail-build.md`）；本地源码 + rail 补丁与之对应。**U14 尚未同步回 VPS，也尚未构建。**

## 改动（`Drivers/SdMmcDxe/SdMmc.c` 的 `XuPads()`）

1. `USB2_OTG_PAD0_CTL0 0x7009F088`：在 mask 中加 `BIT27`，清除 **PD2**；保留 `HS_CURR = fuse+6`。
2. `USB2_OTG_PAD0_CTL1 0x7009F08C`：mask 加 `3U`，把 **PD_DISC_OVRD / PD_CHRP_OVRD（bits1:0）** 清为 Linux host 值 0。
3. `USB2_BIAS_PAD_CTL0 0x7009F284`：HS_SQUELCH 从 fuse `[31:29]` 改为 **2**（mainline T210 常量）；DISCON 仍为 7，待 U7 Linux golden dump 再定。

对应 diff：`patches/uefi-xupads-u14-20261219.patch`（现在是对**本地改过的源码**应用后的精确 diff，hunk 为 `@@ -1771,14 +1771,17 @@`；已用 `patch --dry-run` 验证可干净应用）。

## 依据

- 审计 F2：HS 设备（U 盘、内部端口 1/4）在 hub 后失败，FS 键盘成功；`XuPads` 的 SQUELCH/DISCON/PD2/OVRD 与 mainline 不同，是首要嫌疑。
- F2 预测：根端口 5 的 hub 也是 HS；hub 自身在描述符阶段失败，与 HS 接收裕量/PD 检测器未清相符。
- U14 是审计给出的长期修正项；`U7` L4T golden dump 未做，因此本 patch 是**可回滚的 A/B**，不是已验证 fix。

## 未做/风险

- **未编译**：当前环境无可用 WSL/EDK2 构建树（`F:\switch-woa\repos\edk2` 的 `NintendoSwitchPkg` 不在 Windows 树；`wsl` vhdx 未注册）；需要先在可构建环境应用并编译。
- **未验证**：PD2/OVRD/SQUELCH 改错可能导致 USB 完全不起或启动异常；先备份当前 UEFI（`build/ucefi/NintendoSwitch.fd`、`NintendoSwitch-rail-acpi.fd`），并保留 v4 baseline。
- 审计还建议（本次**未**改）：`USB2_PORT_CAP 0x7009F008` host-only A/B、`0x288` trk clock 收尾、Falcon `MSG_ENABLED` 保持关闭、DSDT `_PRW/_S0W` 暂不添加。
- `U7`（Linux golden dump）未做；DISCON=7 和 SQUELCH=2 的最终值应由 U7 确认。

## 刷后验证（建议）

1. 冷启动带底座 + 有线鼠标/键盘 + U 盘；检查 `USB\VID_057E&PID_200C` 是否枚举、根端口 5 是否不再 `VID_0000&PID_0002`。
2. 热插拔鼠标/键盘（U2/U5）；检查键盘 FS、U 盘 HS；记录 UsbTreeView hub 与各口速度。
3. 若 USB 异常或无法启动，立即回滚原 UEFI 镜像；不要现场改多组寄存器。
4. 记录 `XuPads` 返回值/日志与 `DockPhase`、`DockHubReady`、`VID_*` PnP 结果。
