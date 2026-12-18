# UEFI 内屏初始化花屏 — 审查包（2026-12-19）

> **后续更新**：内屏花屏根因已定位为构建路径长度，并在 pathmatch 构建中验证；本文件保留当时的审查包与假设，最终结论见 `notes/uefi-build-path-hang-20261219.md`。

## 现象

- 花屏发生在 **Switch 内屏** 的 UEFI 初始化阶段（非新 HDMI 外接屏）。
- 旧可工作版本：`build\dock-kit-20261217\TEGRA210_EFI.v4.fd`（`023E1015C5D78FCC…`），经 `G:\wp11\bl33.bin`（`648AF1FD…`，`bl33-v4.bin`）由 Hekate `l4t=1` 加载，内屏正常。
- 本次 U14 的所有构建都内屏花屏（含去掉 rail、DEBUG、无 U14 之外改动）。

## 已测试构建（全部 `bl33` 头 6064 B 与旧版逐字节相同，payload 逐字节核对）

| 构建 | 源码 | 模式 | 工具链 | UEFI SHA-256 | 结果 |
|---|---|---|---|---|---|
| v4（旧可用） | 12/17 旧工作区（unavailable） | DEBUG | VPS（Linux 7.3.9，疑 GCC15） | `023E1015C5D78FCC…` | 内屏正常 |
| U14 release | local + rail + U14 | RELEASE | Ubuntu 22.04 GCC 11.4 | `6CA62836…` | 花屏 |
| U14 debug | local + rail + U14 | DEBUG | GCC 11.4 | `EB943B8E…` | 花屏 |
| U14 no-rail debug | local + U14，v4 DSDT + 基线 ClockManagement | DEBUG | GCC 11.4 | `7C1E3135…` | 花屏 |
| U14 no-rail GCC12 | 同上 | DEBUG | GCC 12.3（构建中） | 待定 | 待测 |

- shim：`F:\switch-woa\repos\windows-switch\shim\build.py chain <FD> --clean --delay-ms 10000`；新旧 bl33 的 6064 字节头 **逐字节相同**。
- 部署：`G:\wp11\bl33.bin`；旧版备份 `G:\wp11\bl33-before-u14.bin`（=`bl33-v4`）。

## 源码状态

- `local-edk2\root\uefi-work\edk2\NintendoSwitchPkg`（从 WSL `ext4.vhdx` 解出，源码快照约 12/05）：
  - 含 `bl33` shim 的 MemoryMap（`// bl33 shim: EL2 exception vectors…`）、Windows Boot Manager PlatformBm、EarlyMark/FbFont/Tegra8250 等。
  - `SdMmc.c` 96 KB，含 `XuPads`；U14 3 处已应用。
  - `DpAltModeDxe` 已禁用（DSC 注释：ReadyToBoot I2C0/DPAUX1 会 hang console）。
  - 应用过 rail：`ClockManagement.c` 的 `clock_enable_uart(1/2)` + DSDT UAR2/UAR3/SWOA0E01/SPWR。
- 最新 no-rail 构建已把 `ClockManagement.c` 换回 vhdx 基线（无 rail 调用）、DSDT 换回 `build\upload\Dsdt.v4.asl`（v4 工作版 DSDT），保留 U14。
- `build\uefi-u14\pkg`：另一份 git 树（base `6c31d86`），**无 XuPads**、MemoryMap 无 bl33 shim、PlatformBm 较旧；未作为最终源码。
- `wsl-uefi-work`：仅部分 Drivers；非完整树。
- v4 的真实源码从未归档；`build\upload\build-v4.log` 显示其为 `/root/uefi-work/edk2`、DEBUG、`TEGRA210_EFI.v4.fd`。

## 已排除

- rail（no-rail 仍花屏）。
- U14 的 `XuPads` 3 处写 USB2 pad；不涉及显示；no-rail debug 仍花屏。
- bl33 shim（新旧头相同）。
- 新 HDMI 显示器（用户确认花屏在内屏）。
- RELEASE/LTO（DEBUG 同样花屏）。

## 待查假设

1. **工具链**：v4 由 VPS 新 GCC 构建；本地为 GCC 11。GCC 12 构建中，若通过则定位为 GCC 11 误编译/代码生成差异。
2. **源码快照差异**：local 是 12/05 `uefi-work` 快照，v4 构建于 12/17；12/05→12/17 之间可能还有显示初始化修复（如 `SimpleFbDxe`、`MemoryMap`、`PlatformBm`、`EarlyMark`/`Tegra8250`）未在 local 中。
3. 需对比 v4 UEFI 与 U14 的显示初始化模块/内存映射，确认 `SimpleFbDxe`/GOP/BootLogo 路径差异。

## 关键文件

- 旧 v4：`F:\switch-woa\build\dock-kit-20261217\TEGRA210_EFI.v4.fd`、`bl33-v4.bin`
- 新 U14：`F:\switch-woa\build\uefi-u14\TEGRA210_EFI-u14{,-debug,-norail-debug}.fd`
- 源码：`F:\switch-woa\build\uefi-u14\local-edk2\root\uefi-work\edk2\NintendoSwitchPkg`
- 构建记录：`F:\switch-woa\notes\uefi-u14-build-20261219.md`
- 构建机：QEMU Ubuntu 22.04（`build\uefi-u14\vm`），日志 `uefi-build-*.log`
