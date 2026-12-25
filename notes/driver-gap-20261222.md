# 驱动差距对比（2026-12-22）

对比对象：
- 上游 **Windows-for-Switch-Drivers 2026.12.21.1**（`F:\switch-woa\build\upstream-20261221\drivers` 与 `src\kits`）
- **NS-Windows11-ARM64**（`repos\NS-Windows11-ARM64`，WinX 集成底座，部分驱动版本更新）
- 本机现状：`driver-audit-switch.txt`（Switch 实机 PnP / DriverStore 查询）

## 结论

1. **真正“没装”的驱动**：`switchdisplay`、`switchgpu`、`switchwlan`、`nvtsdhc`（SD 主机）、`switchtouch`（触控我们用 `swhid` 替代）、`swoadiag` / `SwoaHello`（诊断）。
2. **已装但没启用（缺 ACPI 节点）**：`switchfan`、`switchcpu`、`switchpwrbtn`、`switchrtc`、`switchsensor`、`tegra210gpio`、`switchtouch`。这些不是缺文件，而是我们的 DSDT/UEFI 没暴露 `SWOA0101/0401/0501/0601/0701/0801/0901`；上游 UEFI 有这些节点。当前直接表现：风扇满转、无 CPU 调频、无电源键/重启目标、无光线/倾斜传感器。
3. **有但版本落后**：`switchaudio`（1.0.0.11 vs 上游 1.1.3.0）、WiFi（`switchwifi 0.5.7.2` vs 上游 `switchwlan 0.6.16` / NS `switchwifi 0.5.9`）、`tegra210i2c`（1.0.0.8 vs NS 1.0.0.12）、`switchfan`（1.0.0.34 vs NS 1.0.0.39）。
4. **我们领先/已覆盖**：`switchbattery 1.0.0.18`（dock/DP 定制，上游 1.0.0.10）、`switchbt 1.0.0.20`（上游 1.0.0.13）、KMD `tegragpurender 0.1.0.213`（NS 0.1.0.161）、`swrail 0.7.0`（已并入 SwitchJOY 0.6.0）。
5. **不建议直接换**：上游 `switchdisplay 1.13.47` + `switchgpu 0.23.19` 是另一套 IddCx/GPU 模式显示栈，会替换我们的 KMD/UMD，风险大；`switchdisplay` 还会和现有 `ACPI\SWOA0E01`（当前 Error）及 `tegragpurender` 冲突。

## A. 上游有、我们没有（完全未安装）

| 驱动/组件 | 上游版本 | 绑定 | 说明 |
|---|---|---|---|
| `switchdisplay` + `Switch-Render` (UMD/Idd) | 1.13.47.0 | `ACPI\SWOA0E01` | 上游 TV/底座显示 + GPU 模式；我们用 `tegragpurender` KMD 替代，未装 |
| `switchgpu` | 0.23.19.0 | `ACPI\SWOA0F01` | 上游 GPU 模式驱动；我们 GPU 设备由 KMD 占用，未装 |
| `switchwlan` | 0.6.16.0 | `ACPI\SWOA0D01` | 新 WiFiCx 驱动；我们现用 `switchwifi 0.5.7.2`（NS 0.5.9） |
| `nvtsdhc`（Switch-Sd） | 0.3.2.0；NS 0.4.0.5 (T214) | `ACPI\NVDA0101` | 我们 SD 走 Windows inbox 通用 `SR01T` 驱动；未装 nvtsdhc |
| `switchtouch` | 1.0.0.9 | `ACPI\SWOA0501` | 我们触控由 `swhid 1.0.0.1` 绑定 `ACPI\SWTS0001`，功能在，但未用上游驱动 |
| `Switch-UsbDiag` (`swoadiag.sys`) | 无 INF/单独脚本 | 诊断 | USB 诊断 |
| `SwoaHello` (Stage0) | 无 DriverVer | 诊断 | 安装/内核加载诊断 |
| `Switch-Sleep` / `Switch-VolumeButtons` / `Switch-Watch` / `Switch-Patcher` / `Switch-Render` / `Switch-Wifi` | — | 脚本/工具 | 不是独立驱动：睡眠、音量键、看门狗、patcher、GPU 测试/固件导入 |

## B. 已装但当前无设备/未启用（缺 ACPI 节点）

| 驱动 | 本机包版本 | 上游 | 期望 ACPI ID | 现状 |
|---|---|---|---|---|
| `switchfan` | 1.0.0.34 | 1.0.0.5（NS 1.0.0.39） | `SWOA0401` | `SWOA0401` 不存在；风扇仍 100% 保护 |
| `switchcpu` | 1.0.0.4 | 1.0.0.6 | `SWOA0701` | 无设备；CPU 由 UEFI 固定 2.4GHz |
| `switchpwrbtn` | 1.0.0.9 | 1.0.4.0 | `SWOA0601` | 无设备；电源键/重启目标不能用 |
| `switchrtc` | 1.0.0.5 | 1.0.0.2（我们版本更高） | `SWOA0801` | 无设备 |
| `switchsensor` | 1.0.0.2 | 1.0.0.1（我们版本更高） | `SWOA0901` | 无设备；光线/倾斜传感器缺失 |
| `tegra210gpio` | 1.0.0.6 | 1.0.1.0 | `SWOA0101` | 无设备 |
| `switchtouch` | 1.0.0.5 | 1.0.0.9 | `SWOA0501` | 无设备；触控由 `swhid` 提供 |

> 这些驱动文件已在 DriverStore 里，但 Windows 不会在没有对应 ACPI 设备时加载。要启用，必须把上游 DSDT 中对应节点（GPIO/FAN0/TOUCH/PWRBTN/CPU0/RTC0/SENSOR）合并进我们当前的自定义 UEFI/DSDT；上游最新 UEFI 是 **R449H**，我们用的是本地 2.4GHz+RAIL+NOGPIO 构建。

## C. 有但版本落后（可升级）

| 模块 | 本机 | 上游 | NS 仓库 | 备注 |
|---|---|---|---|---|
| `switchaudio` | 1.0.0.11（active） | **1.1.3.0** | 1.0.0.9 | 上游版本号更高，同绑定 `SWOA0C01`，升级风险低 |
| WiFi | `switchwifi 0.5.7.2`（active） | `switchwlan 0.6.16.0` | `switchwifi 0.5.9` | 两条路线：换 WiFiCx 新驱动或先升 0.5.9 |
| `tegra210i2c` | 1.0.0.8（active） | 1.0.0.4 | **1.0.0.12** | NS 最新，同 `SWOA0201` |
| `switchfan` | 1.0.0.34 | 1.0.0.5 | **1.0.0.39** | 版本号体系不同；当前无设备，先补 ACPI |
| `switchtouch` | 1.0.0.5（inactive） | **1.0.0.9** | — | 当前触控用 swhid |
| `switchcpu` | 1.0.0.4（inactive） | **1.0.0.6** | — | 先补 `SWOA0701` |
| `switchpwrbtn` | 1.0.0.9（inactive） | **1.0.4.0** | — | 先补 `SWOA0601` |
| `tegra210gpio` | 1.0.0.6（inactive） | **1.0.1.0** | 1.0.0.5 | 先补 `SWOA0101` |

## D. 我们领先/已覆盖

- `switchbattery 1.0.0.18`（active，定制 dock/DP/HubOn；上游 1.0.0.10，NS 1.0.0.16）
- `switchbt 1.0.0.20`（active；上游 1.0.0.13，NS 1.0.0.19）
- `switchrtc 1.0.0.5`、`switchsensor 1.0.0.2`、`tegra210i2c 1.0.0.8`（均高于上游对应版本）
- `tegragpurender 0.1.0.213` + 自建 ARM64 UMD（NS 是 KMD 0.1.0.161；上游走 switchdisplay/switchgpu）
- `swrail 0.7.0`（从 SwitchJOY 0.6.0 完整底座合并，已含 GPIO 热插拔）
- `swhid 1.0.0.1`（FTS4 触控）、`swbatt`（电池/电源桥）

## E. 建议优先级

1. **先补 ACPI 节点**：`FAN0 / CPU0 / PWRBTN / RTC / SENSOR / GPIO`（+ 对应驱动升级）。直接收益最大：风扇不再满转、CPU 配置可用、电源键/重启目标可用、自动亮度/旋转有传感器；但要改 UEFI/DSDT，需谨慎备份。
2. **再升级低风险驱动**：`switchaudio 1.1.3.0`、WiFi `switchwlan 0.6.16`（或 NS 0.5.9）、`tegra210i2c 1.0.0.12`。
3. **SD 驱动 `nvtsdhc 0.4.0.5`**：需要配 SD loader/ACPI（`NVDA0101`、`NVD0D40`），改动比普通驱动大；当前 inbox 通用驱动能用但速度/稳定性未必最佳。
4. **显示/GPU 栈**：暂不替换；上游 `switchdisplay`/`switchgpu` 与我们的 KMD 是二选一，不是补装。
5. **非驱动**：睡眠、音量键、看门狗是脚本/DSDT 功能；可后面单独看。
