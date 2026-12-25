# 驱动源码与出处（DRIVER_SOURCES）

本仓库的 `src/` 包含**我们当前使用/修改的驱动源码**，按上游来源分组；每个文件的版权与许可证以文件内 SPDX/版权头、上游 `LICENSE` 以及 `LICENSES/` 为准。

> 说明：`tegra-x1-wddm/docs`（32 MB 证据/文档）、`tests`、`tools` 未纳入本仓库；完整上游树见各自 GitHub 仓库。`tgd3d`/NVK、`SwitchFan`/`SwitchCpuClock`/`switchaudio`、`tegraxusb` 等组件未在本仓库展开，见文末“未包含的组件”。

> **版本口径（2026-12-26 最终实机）**：`src/` 是驱动源码/补丁集，不等同于每个最终二进制。**最终一键刷机 payload 与实机验收**使用 `tegragpurender` `0.1.0.227`（39.30 pretrace，`13EDD4DC…`，467,360 B）、ARM64X 转发器 `C28D14FA…`、ARM64 UMD `56143129…`、ARM64EC UMD `2455B002…`、`libvulkan_nouveau` 及 `_ec` ICD、`switchbattery 1.0.0.31`、`swbatt v6`。下方及各历史 note 中的 `AA6ABA7D… / 0.1.0.213`、早期 UMD/驱动数字是 12/19 前后的开发快照；当前状态只以 [`STATUS.md`](STATUS.md) 和 [`flasher/README.md`](flasher/README.md) 为准。

## 1. 一览

| 驱动/模块 | 本仓库路径 | 上游/基础 | 我们做的修改 | 许可证 |
|---|---|---|---|---|
| **tegragpurender**（KMD，WDDM display/miniport） | `src/mesa-switch-woa/tegra-x1-wddm/` | `ruje0504-2/mesa-switch-woa`，分支 `build25-dock`；`upstream/main` 无 dock 代码 | 本地 Aula dock/DP 集成；39.30：ISR MPO2+PresentId、Present 直通、真实 source0、0x600 修复/重训/断开/计数拆分/只读诊断 trace 等（`dock.c`、`panel_scanout.c`、`panel_vidpn.c`、`present.c` 等） | Mesa MIT + 每文件 SPDX；部分 GPL-2.0-only/GPL-2.0（见 `LICENSE.md`） |
| **switchbattery**（电池/BM92T/BQ24193/DP 回调） | `src/switchbattery/` | `ruje0504-2/winx` `WindowsDrivers/t214/Hoag/drivers/SwitchBattery/src/`（commit `11f0045` / `c029710`）；`bm92_dock.h` 源自 CTCaer `bm92txx.c` / Switchroot | 1.0.0.18 → 1.0.0.25：BM92T/BQ、DP Alt 回调、HubOn 重发、`SwBatUsbPortInit`、`DbgStage` 等 | GPL-2.0（WinX）；`bm92_dock.h` GPL-2.0-or-later |
| **swbatt**（电池/风扇/DP rail 供电桥） | `src/swbatt/swbatt.c` | `DanilKhmyrov/windows-switch` `drivers/swbatt/swbatt.c` | 本地 I2C1-off 变体（DP/PD 交给 switchbattery）、DP rail supply 预置、GPU PMIC bridge 等 | GPL-2.0（`windows-switch`） |
| **swhid**（HID/输入） | `src/windows-switch/drivers/swhid/` | `DanilKhmyrov/windows-switch` `drivers/swhid/swhid.c` | I2C5 内核对象锁 `\KernelObjects\SwitchWoaI2c5`（swbatt/swhid 共享） | GPL-2.0（`windows-switch`） |
| **swrail**（OLED Joy-Con 滑轨） | `src/swrail/` | 早期版本为本项目自研（参考 L4T/`switchsio`）；0.7.0 合并 `hayato41200/Windows-for-Switch-Drivers` 的 **SwitchJOY 0.6.0** 完整底座 | 保留 `swrail`/`swrailsvc` 身份、版本 0.7.0、参数读取 ABI 与本地构建；早期鼠标版留在 `pre-merge-20261222/` | GPL-2.0（上游 SwitchJOY）；历史自研部分见源文件头 |
| **windows-switch 基础版 swbatt/swhid** | `src/windows-switch/drivers/` | `DanilKhmyrov/windows-switch` | 作为上面两个驱动的对照/基础保留 | GPL-2.0 |

> **GPU 驱动（重点，开发基线）**：12/19 的开发机运行过 `tegragpurender` 39.30/v232 trace（`AA6ABA7D…`，`0.1.0.213`，`oem26.inf`，`Tegra X1 (GM20B)`）+ ARM64 UMD `56143129…`，桌面 60 FPS，不是 Microsoft Basic Display。最终一键刷机改用 pretrace `13EDD4DC…`（INF `0.1.0.227`），并由 `AllowNativeBoot` 放行 native start gate；见 `reports/gpu-driver-60fps-20261218.md`、`notes/os-display-39.30-20261219.md`、`notes/tgd3d-arm64ec-20261226.md` 与 `STATUS.md`。NVK 未安装。

> **出处说明**：本项目不是从零原创 GPU 驱动。WDDM KMD 与 `tgd3d`/NVK 的基础源码均来自 `ruje0504-2/mesa-switch-woa`；但当时拿到的只是有基础但远不完善的雏形（WDDM 不完整、TDR 未修、底座显示未打通）。整套 GPU 驱动栈的 OLED bring-up（GPU 的 ACPI/资源、供电/时钟/PMIC 桥接、WDDM 合规、TDR、60 FPS 桌面等）由本项目完成；当前 KMD 39.30 经过本项目高度重构（本地 39.30 patch 统计：13 个文件，+2,894/-357 行）；UMD 为 ARM64 重新构建并做关键兼容修复（ARM64/EC 补丁 3 个文件，+16/-7 行）；GPU/NVK 主体仍沿用上游起点。另外包含 OLED 适配、四类 WDDM 查询问题反馈、dock/DP/MPO 集成和底座显示等本地工作。

## 2. KMD（`tegragpurender`）出处

- 上游仓库：`https://github.com/ruje0504-2/mesa-switch-woa`（Mesa Switch for Windows ARM64：GM20B WDDM KMD、`tgd3d` D3D UMD、NVK Vulkan）。
- 本地分支：`build25-dock`，本地 HEAD：`518b2dfb94a`（`build25: build23 upstream core + local Aula dock/resources`）。
- `upstream/main`（`8f2895983af`）**不含 dock KMD**；dock 是本地/上游 WIP 分支内容，主要由以下提交/改动组成：
  - 上游显示底层提交（见 `reports/dock-merge-status-20261217.md`）：
    - `a0a0ae685b4` DPAUX transport（`t210_dpaux.c/h`）
    - `e9365130bf3` DisplayPort link training（`t210_dp_link.c/h`）
    - `501c8e46e19` SOR1 calibration（`t210_sor.c/h`）
    - `06461d1a62f` DP clocks/DISB（`t210_dock_clock.c/h`）
    - `9efa799fc40` EDID/DP video + DCB scanout（`t210_dp_video.c/h`）
    - `4e53a1d6ce0` dock resources + async request receipts（`dock_request.c/h`、`resources.c/h`）
    - `770e4a9c` exclusive dock target（`panel_vidpn.c`/`dock.c` 等）
  - 本地/后续提交：`78fb416592f`、`9e7607aa322`、`974132f2a25`、`8b0762877dd`、`518b2dfb94a` 等（dock provider/panel/HPD 修复）。
- 本仓库 `src/mesa-switch-woa/tegra-x1-wddm/` 包含 `core/`、`platform/`、`windows/`、`integration/` 以及 `LICENSE.md`、`NOTICE`、`UPSTREAM.md`、`README.md`、`LICENSES/`。
- 39.30 本地改动涉及：`tegra-x1-wddm/platform/t210_dp_link.c`、`t210_dp_video.c` 与 `windows/{adapter,allocation,dock,dock.h,panel,panel_scanout,panel_vidpn,platform_adapter,present,render_miniport,trace_compat}.c`；对应 diff 见 `patches/dock-kmd-build39.30.patch`（含只读像素/寄存器诊断 trace）。
- 构建产物（不随仓库分发）：39.30 trace `AA6ABA7D...`（468,384 B，12/19 开发机运行版本）；pre-trace `13EDD4DC...`（467,360 B，**最终一键刷机实机基线**，INF 版本 `0.1.0.227`，仍需 `AllowNativeBoot`）；39.29 `CC1D55FF...`（464,288 B，备份）。
- 许可证：`tegra-x1-wddm/LICENSE.md` 说明 NVK transport/build 改动沿用 Mesa MIT；驱动 core/WDDM 按每文件 SPDX；T214 power 与 KMDF probe 为 GPL-2.0-only；KMDF shim + SwitchFan 板级集成为 GPL-2.0。原始文本在 `LICENSES/` 与 `src/mesa-switch-woa/tegra-x1-wddm/LICENSES/`。

### 2.1 tgd3d UMD（`TegraGpuD3DVk.dll`）

- 源码：`ruje0504-2/mesa-switch-woa` 的 `src/nouveau/tgd3d`（本仓库只放兼容修复补丁，不展开完整 Mesa 树）。
- 修复：`patch` 见 `patches/tgd3d-arm64ec-build25-fix-20261219.patch`（ARM64EC 构建兼容）与 `patches/tgd3d-arm64-build25-20261219.patch`（同一组 tgd3d 源码修复，用于 ARM64 构建）。
- 构建：`scripts/build-tgd3d-arm64.ps1` + `scripts/arm64-windows-f.txt`（ARM64）；`mesa-build/build-tgd3d-arm64ec.ps1` + `arm64ec-windows-f.txt`（EC，历史）。
- 产物：ARM64 `56143129...`（2,245,024 B，DWM/外屏使用）；旧 ARM64 `40F9AFDA...`（1,782,688 B）；早期 ARM64EC `176E06F2...`（2,364,320 B，仅历史构建）；最终 payload 的 ARM64EC 为 `2455B002...`（2,118,560 B），配合 ARM64X 转发器 `C28D14FA...` 与 `libvulkan_nouveau_ec.dll`。这些 UMD 二进制不随仓库分发。
- 详见 `notes/tgd3d-arm64-20261219.md` 与 `notes/tgd3d-arm64ec-20261219.md`（含更正）。

## 3. switchbattery 出处

- 基础：`ruje0504-2/winx` 的 `WindowsDrivers/t214/Hoag/drivers/SwitchBattery/src/switchbattery.c` 与 `bm92_dock.h`（参考 commit `11f0045` / `c029710`）。
- `bm92_dock.h` 文件头声明：
  - `SPDX-License-Identifier: GPL-2.0-or-later`
  - 改编自 CTCaer 的 `bm92txx.c`（Copyright 2020-2023 CTCaer），Switchroot kernel `2d0059fd3167a8df756de2aa0489d4aa70a9fc15`；板级 lane 数来自 DTS `cf785c4c176499b301170d79fe57b77f365b73cd`。
- 仓库 `src/switchbattery/switchbattery.c` 为 **1.0.0.30** 源码（`F:\switch-woa\build\switchbatt-30-pkg\switchbattery.c`）；最终一键刷机 payload 与 12/26 实机使用 **1.0.0.31 测试版**（`0543E05B…`，63,904 B），31 仅作为二进制/记录，仓库未含 31 源码。相对 WinX 基础版本的本地演进包括（按版本）：
  - 1.0.0.18 → 1.0.0.20：SwitchBattery 合并 WinX `bm92_dock`、DP Alt 回调、电池/充电逻辑；
  - 1.0.0.21–1.0.0.24：OTG port power（`SwBatUsbPortInit`、PX3/PK5、BQ OTG）、host 判定放宽、`DbgStage`；
  - 1.0.0.25：`SwBatDockPoll` Ready 后周期重入 `SwDockHubDelay` 重发 HubOn、`DockOldHub`/`DockHubResend` trace、Sink 先调 `SwBatConfigureSink`；
  - 1.0.0.26：gauge/charger 独立读取、timer 写 `Dev->Last`、`QueryStatus` 不写 Last；
  - 1.0.0.27：HubOn 重发默认关闭 + 严格门控 + 回复校验、StopStep/Failed 恢复、`DockInputDone`、PD 1–30 s 退避 + BM92T SYS_RESET、DpAlt 门控；
  - 1.0.0.28：`DpAltUp` 回调恢复（不再看 `SIGNAL_ON`）、PD 失败保留 Dock/DpUp、`PdResetBlocked`、`PdPoll`/`PdReset` 开关、backoff 期间保持 `DpAltUp`；
  - 1.0.0.29：S1–S5（charger 读失败不切角色、`AdoptInheritedDp` 默认 1、`PendingAlert`、`PdReset` 默认 0、per-boot 时间戳/错误清除）；配合 swbatt v6 去掉直接 I2C1 访问后，I2C1 超时稳定；
  - 1.0.0.30：B8（PD 退避期间仅在最后一次成功 PD 读 10 s 内才刷新 `DpUp`，`DpUpStale` trace）、B9（`DriverVersion=30`、INF `DriverVer=1.0.0.30`）；详见 `notes/fix-switchbattery.md` §8。
- 端口供电/BM92T/BQ 逻辑参考了 `swbatt`（`src/swbatt/swbatt.c`）和 `drv-up1205`（HDH-001 `TegraXusb`/`switchbattery` port power 参考，`Windows-for-Switch-Drivers`）。
- 许可证：WinX 仓库为 **GPL-2.0**（`LICENSES/winx-GPL-2.0.txt`）；`bm92_dock.h` 为 **GPL-2.0-or-later**（`LICENSES/GPL-2.0-or-later.txt`）；`switchbattery.c` 作为 WinX 衍生文件按 GPL-2.0 分发（如上游另有声明，以 `winx` 为准）。

## 4. swbatt / swhid / swrail 出处

- `swbatt`：基础为 `DanilKhmyrov/windows-switch` 的 `drivers/swbatt/swbatt.c`（GPL-2.0）；本地变体位于 `src/swbatt/swbatt.c`（当前 **v6**，`build/swbatt-v6/swbatt.c`，`F09CC217…`），主要改动：I2C1-off（`Transfer`/`PdRead`/`PdReadBytes` 全部不触碰 I2C1 控制器）、DP rail supply 预置、GPU PMIC bridge 适配、与 switchbattery 分工。v6 的已知取舍：gauge/TMP451/ALC5639 失效、风扇恒 100%、软件过温关机与耳机切换失效；v7（经 SB IOCTL/SPB 恢复温度/风扇/过温）评估为**暂不建议改**（v4 DSDT 基线下无 TMP451 SPB 连接），见 `notes/fix-switchbattery.md` §8.5。
- `swhid`：基础为 `windows-switch` 的 `drivers/swhid/swhid.c`；本地改动为 I2C5 内核对象锁 `\KernelObjects\SwitchWoaI2c5`（`patches/windows-switch-swbatt-swhid.patch`）。
- `swrail`：早期 v0.6 风格 OLED UART/VHF 滑轨驱动为本项目自研，参考 L4T `joycon-serdev` 和 `switchsio` 辅助代码；最终 0.7.0 以上游 SwitchJOY 0.6.0 完整实现为底座，仅保留本地服务身份、ABI 与构建。详见 `notes/swrail-merge-20261222.md`，不能把最终版说成纯自研或纯上游原样。
- 许可证：`windows-switch` 为 **GPL-2.0**（`LICENSES/windows-switch-GPL-2.0.txt`）。

## 5. 未包含的组件（仍属项目，但不在此源码快照）

| 组件 | 来源/说明 |
|---|---|
| `tgd3d` D3D UMD、NVK Vulkan | `ruje0504-2/mesa-switch-woa`（本仓库只含 KMD `tegra-x1-wddm`） |
| `SwitchFan`、`SwitchCpuClock`、`switchaudio` | WinX / hayato / `Windows-for-Switch-Drivers` 平台驱动；本仓库未展开 |
| `tegraxusb`（XUSB Falcon mailbox，`XFW0`） | WinX / `drv-up1205`；本机未安装（`XFW0` Problem 28 为已知正常项） |
| UEFI / `usb-win11only.patch` / DSDT | 基础为 `DanilKhmyrov/windows-switch`/`imbushuo/NintendoSwitchPkg`，含本项目大量板级改造；最终实机为 clean + SD3 修复，bl33 `36851290…` / FD `B61556B1…`；源码不在此目录，见 `notes/uefi-sd3-rail-20261226.md` |
| `switchbattery` 早期 hayato 版（旧回调） | 历史构建在 `F:\switch-woa\build\hayato-drivers\`，未纳入本仓库 |

## 6. 相关补丁与报告

- `patches/dock-kmd-build39.30.patch`：KMD 39.30 当前 diff（含只读诊断 trace）；`patches/dock-kmd-build39.29.patch` 等为历史版本。
- `patches/windows-switch-swbatt-swhid.patch`：`windows-switch` 的 `drivers/swbatt/swbatt.c`、`drivers/swhid/swhid.c` 当前 diff。
- `patches/switchbattery-1.0.0.27.patch`、`-1.0.0.28.patch`、`-1.0.0.29.patch`、`-1.0.0.30.patch`：switchbattery 逐版本 diff（27→28→29→30）；`patches/swbatt-v6.patch`：swbatt v5→v6。
- `patches/local-host-build.patch`：本地构建相关补丁。
- `reports/dock-merge-status-20261217.md`、`reports/upstream-fixes-20261217.md`、`notes/dock-*-findings.md`：合并/出处/验证细节。
