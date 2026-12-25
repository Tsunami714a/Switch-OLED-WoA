## 维护声明

- **刷机脚本发布条件**：当日用基线达到可验证标准后发布（掌机 72h 稳定、底座 HDMI 1080p60 冷启动验证、known issues 清单明确）。
- **维护节奏**：本仓库由作者持续维护，`STATUS.md` 随验证结果更新。
- **关于维护状态**：作者因个人健康状况，维护频率可能随状态调整；如遇长期无法维护，会提前在仓库公告，并确保已发布版本的文档、许可证、回滚方案完整可用。
- **给后来者**：所有失败路径、坑位、补丁均记录在 `notes/`、`patches/`、`DRIVER_SOURCES.md`。即使维护停止，后来者也可据此继续推进。

## 推进节奏

- 每周六视状态推进项目；周日不推进。
- 状态好的时候会多做一些；状态一般时优先保证稳定性测试、文档更新与 known issues 记录。
- 重大节点（如刷机脚本发布、版本冻结）会提前在 README/Release 说明。

> **你在找 Switch Lite 的适配项目吗？请看这里：**
> [ruje0504-2/mesa-switch-woa](https://github.com/ruje0504-2/mesa-switch-woa)

> ## ⭐ GPU 驱动（重点）：桌面 **60 FPS**
> 本机使用**本项目在上游基础上深度改造的 GPU 驱动栈**（起点为 `ruje0504-2/mesa-switch-woa`，本项目完成 OLED bring-up、KMD 高度重构和 UMD ARM64 重建），不是 Microsoft Basic Display：`tegragpurender` KMD（39.30/v232，`AA6ABA7D`，468,384 B，`oem26.inf`，`Tegra X1 (GM20B)`，驱动版本 `0.1.0.213`，`HardwareStatus=0`，`BootGpuMeasuredKhz=729600`）+ ARM64 `tegragpuno3d.dll` UMD（`56143129…`）；桌面以 **60 FPS（60 Hz VSync）** 运行。详见 [reports/gpu-driver-60fps-20261218.md](reports/gpu-driver-60fps-20261218.md)。

# Switch OLED WoA

Nintendo Switch OLED（Tegra X1+ / T210B01，Aula）运行 **Windows 11 ARM64** 的整机驱动移植与掌机/底座双模式日用基线工作记录。

> 已发布到 GitHub：https://github.com/Tsunami714a/Switch-OLED-WoA ；所有敏感信息已脱敏，详见 `REDACTION.md`。

> **2026-12-25 进度更新**：功能开发已进入收尾 / 验收阶段。已完成：SwitchCenter 0.19.0 中文界面（已按用户要求移除“驱动”父级页）、开机自启 + 桌面快捷方式 + 单实例唤醒、`swrail 0.7.0`（合并 SwitchJOY 0.6.0；Joy-Con 热插拔已验证）、GPI0/FAN0/CPUC/RTC0/PWRB/SENS 等 ACPI 节点与驱动启用（GPU 资源冲突已修复；风扇温控正常；风扇转速调节已确认可用）、I2C1/I2C2 切到 `1.0.0.14`。按用户确认，底座 USB、OTG、1080p 冷启动已可用。已暂缓/可放缓：亮度调节（12/25 决定先放放，UEFI 背光 PWM0 修复已部署未验证）、I2C5、电源键、RTC、传感器；新 HDMI 显示器整屏蓝为独立遗留。完整进度与版本快照见 [`notes/progress-report-20261222.md`](notes/progress-report-20261222.md)；本轮适配记录见 [`notes/adapt-swoa-20261222.md`](notes/adapt-swoa-20261222.md)。

> **2026-12-26 更新**：底座视频实时热插拔 / 自动切屏已完成并实测（常驻 watcher + 0.25 s/1.5 s 去抖 + `osenum -Fast`；实测首次切外屏 2.93 s、重插恢复 4.41 s、拔出回内屏 5.33 s）；显示器休眠时通过 `Online/Connected` 保持外屏并尝试唤醒，不再强制开关显示器。经典 NVIDIA 控制面板（391.35 旧版）实验判定**不可行**（安装器/前两个崩溃可绕过，但运行时需要真实 NVIDIA 显示驱动/COM/NVAPI 栈；现场已恢复），记录见 [`notes/nvcp-20261226.md`](notes/nvcp-20261226.md)。下一目标：一键刷机工具（内置 UEFI + 全部驱动、可设置 Windows 分区大小、选卡自动刷入）。

> **2026-12-26 ARM64EC 更新**：x64 Direct3D11 已可通过 ARM64EC UMD 使用 GPU。`TegraGpuD3DVk.dll` 改为 ARM64X 纯转发器，分别转发到 ARM64（DWM）与 ARM64EC（x64 程序）payload；EC UMD 改用 `/MD` + ARM64X VC 运行库，并加载独立 `libvulkan_nouveau_ec.dll`。实测 `d3d11-probe-x64` 设备创建、清屏、回读全部成功；DWM 仍稳定使用 ARM64 UMD。详见 [`notes/arm64ec-umd-20261226.md`](notes/arm64ec-umd-20261226.md)。尚待：冷启动验证、清理调试日志、固化进驱动包/一键刷机工具。

> **2026-12-26 收尾更新**：已构建无 Debug UEFI（RELEASE + CLEAN_BOOT + GenFw -z；FD `C91EAB8B…` / bl33 `6E8E1BD8…`，未实机重启验证）；一键刷机工具已做 VHD 冒烟（仅显示内存卡、全新分区/使用现有分区、ISO/WIM/ESD 镜像选择、MBR/FAT32/NTFS、BCD、Windows 11 23H2、驱动/EC/Setup payload）；**内置全部 osenum 底座热插拔脚本并首次开机自动注册 `OsEnumAutoDock`**；**内置 SwitchCenter 控制面板并设置登录自启**；镜像默认使用用户提供的 `Windows11-arm64.iso`（含 `autounattend.xml`，映射到 `Windows\Panther`）。工具在 `build/flasher/`；说明见 [`notes/uefi-clean-20261226.md`](notes/uefi-clean-20261226.md) 与 `build/flasher/README.md`。尚待实机整卡启动、OOBE/驱动首次安装与底座任务/面板自启验收。

> **2026-12-26 状态更正（重要）**：底座 USB（hub / 键鼠 / U盘）、直插 USB-C OTG、1080p 冷启动已按用户确认**可用**；手柄滑轨 `swrail 0.7.0`（合并 SwitchJOY 0.6.0）已部署、Joy-Con 热插拔已由用户确认；底座视频实时热插拔/自动切屏已实测（首次 2.93 s、重插 4.41 s、拔出 5.33 s）。本文件 §1 及历史段落中“底座 USB/OTG 未通、手柄滑轨未部署、热插拔仅脚本窗口内、风扇 100%”等均为 2026-12-19 前后旧记录，**已经过时**；最新状态以 [`STATUS.md`](STATUS.md) 为准。

## 项目目标

本仓库的主体是**整台 Switch OLED 在 Windows 11 ARM64 上的可用性**，不是只做底座。目标是让 **掌机模式** 和 **底座模式** 都达到日常使用基线：

- **掌机模式**：开机进入桌面、GPU/TDR 稳定、内屏与触摸、60 FPS 桌面、电量/充电、WiFi/SSH、音频/HID、按键/手柄、风扇温控、直插 USB-C OTG 等日常能力。**已解决**：Joy-Con 滑轨（`swrail 0.7.0`，热插拔确认）、OTG 直插、风扇温控/面板调速。剩余暂缓：亮度调光、I2C5、电源键、RTC、传感器；睡眠/待机策略待完善。
- **底座模式**：HDMI 视频输出、底座 USB hub/有线网络/键鼠、充电、自动切屏、稳定运行与底座 HDMI 热插入。**已解决**：1920×1080@60Hz 视频输出、底座 USB（hub/键鼠/U盘，用户确认）、1080p 冷启动（用户确认）、视频实时热插拔/自动切屏（实测）。剩余：Extend 双屏未实现；新 HDMI 显示器整屏蓝为独立问题；亮度调光暂缓。

具体进度和证据见 `STATUS.md` 及 `notes/`。

## 特别鸣谢

特别感谢 **ruje0504-2** —— [mesa-switch-woa](https://github.com/ruje0504-2/mesa-switch-woa) 的作者。该项目的 GM20B WDDM KMD、`tgd3d` 和 Mesa NVK 是本项目在 Switch OLED 上进行 Windows 11 ARM64 GPU 工作的上游起点与部分基础工作；**当前 39.30 KMD 已由本项目高度重构，UMD 经过 ARM64 重建与关键兼容修复**。

当时拿到的 GPU 部分只是一个有一定基础但远不完善的雏形（对 OLED 来说 WDDM 不完整、TDR 未修、底座显示未打通）；本项目在此基础上由作者主导完成了**整套 GPU 驱动栈的 OLED bring-up 和深度改造**：GPU 的 ACPI/资源、供电/时钟/PMIC 桥接、WDDM 合规（含四类 WDDM 查询问题的定位与反馈）、TDR、MPO/Present/ISR、KMD 39.30 高度重构、UMD ARM64 重建、60 FPS 桌面与底座显示等。KMD 39.30 的本地 patch 覆盖 13 个文件、约 2,900 行新增/350 行删除；UMD 为 ARM64 重新构建并做了关键兼容修复。当前运行栈是高度改造后的本地版本：**不是从零原创，也不是上游的现成可用驱动**。感谢作者的开放分享。

---

## 1. 当前状态（2026-12-19 历史快照）

> 以下 §1 为 2026-12-19 的历史快照；其中“风扇 100%”“Joy-Con 未部署”“底座 USB/OTG 未通”等已被 2026-12-22/25 的进展覆盖，最新状态以 [`STATUS.md`](STATUS.md) 为准。

| 子系统 | 状态 | 说明 |
|---|---|---|
| GPU / TDR / KMD 基础 | ✅ 稳定 | 当前 KMD 39.30（`AA6ABA7D`，468,384 B，含只读像素/DC-B trace）+ ARM64 UMD `56143129…`；60 FPS 桌面；`HardwareStatus=0`、`BootGpuMeasuredKhz=729600` |
| 电池图标 / 充电 | ✅ 已解决 | switchbattery **1.0.0.31 测试版**（`0543E05B`，63,904 B）+ swbatt **v6**（`F09CC217`）；I2C 稳定（`I2C_C000_Timeouts=34928` 不再增长、gauge/charger 0 错误、`PdFailures=0`）；图标/充电状态实时、拔插电正常；当前 `HubResend=0`/`HubResendForce=0` |
| 风扇 | ✅ 已解决 | `switchfan` 温控正常（43℃ / Duty 55）；面板风扇调速用户确认可用；旧“100% 保护”记录已过时 |
| 息屏/休眠 | ✅ 已关闭 | `VIDEOIDLE`/`STANDBYIDLE` AC/DC=0，`powercfg /hibernate off` |
| 底座 DP/EDID 链路 | ✅ 已通 | 带底座实测 `DockHpd=1`、`DockAuxReady=1`、`DockDiscoverMask=3`、`DockConfigured=1`、`DockHubReady=1`；外接显示输出已可用 |
| 底座 HDMI 视频输出 | ✅ 已解决 | 1920×1080@60Hz 用户目视确认；底座视频实时热插拔/自动切屏已实测（2.93 s / 4.41 s / 5.33 s）；1080p 冷启动用户确认；新 HDMI 显示器整屏蓝为独立未解决问题 |
| 底座 USB hub | ✅ 已解决 | 按用户确认可用（hub / 键鼠 / U盘）；历史排查见 `notes/dock-usb-*.md` |
| USB-C OTG 直插 U盘 | ✅ 已解决 | 按用户确认可用（直插 U盘）；历史排查见 `notes/progress-report-20261222.md` |
| 手柄滑轨（Joy-Con） | ✅ 已解决 | `swrail 0.7.0`（合并 SwitchJOY 0.6.0，保留 swrail/swrailsvc）；Joy-Con 热插拔用户确认；面板显示电量/连接状态；见 `notes/swrail-merge-20261222.md` |

**最新状态（2026-12-26）**：底座 HDMI、底座 USB、直插 OTG、1080p 冷启动、手柄滑轨均已解决；底座视频实时热插拔已实测；详见 [`STATUS.md`](STATUS.md) 与 `notes/`。以下 12/19–12/20 更新为历史记录。

> **2026-12-20 更新（历史，已被 12/26 实时热插拔覆盖）**：当时底座 HDMI/DP 热插入只在 `auto_dock` 任务窗口内成功一次，重复插拔不会自动重切；此后已实现常驻 watcher，实测首次 2.93 s、重插 4.41 s、拔出 5.33 s（见 `notes/realtime-autodock-20261225.md`）。详见 [`notes/dock-hdmi-hotplug-20261220.md`](notes/dock-hdmi-hotplug-20261220.md)。

### 1.1 现在是否可以正常运行？

**掌机与底座双模式日用基线已基本达成（2026-12-26）**：GPU/TDR、60 FPS、电池/充电、风扇温控、Joy-Con 滑轨（热插拔）、底座 HDMI 1080p + 实时自动切屏、底座 USB、直插 OTG、1080p 冷启动均已解决；剩余主要为亮度/I2C5/电源键/RTC/传感器等暂缓项，以及新 HDMI 显示器整屏蓝、Extend 双屏等独立限制。

| 使用场景 | 现在能否正常用 | 说明 |
|---|---|---|
| 掌机模式开机 / 桌面 / GPU | ✅ 可以 | KMD 39.30/v232；TDR 已稳定；`tegragpurender` RUNNING |
| 电池图标 / 充电 | ✅ 正常 | switchbattery **1.0.0.31 测试版** + swbatt v6；I2C 稳定，图标/充电实时，拔插电正常；`ROOT\SWBATT` 第二 Battery 未再出现 |
| 底座 HDMI 外接显示 | ✅ 已解决 | **1920×1080@60Hz** 已验证；底座视频实时热插拔/自动切屏已实测；1080p 冷启动用户确认 |
| 底座 USB hub / U盘 / 键盘 | ✅ 已解决 | 按用户确认可用；历史排查见 `notes/dock-usb-*.md` |
| 直插 U盘（USB-C OTG） | ✅ 已解决 | 按用户确认可用 |
| 手柄滑轨 Joy-Con（直插、不配对） | ✅ 已解决 | `swrail 0.7.0`（合并 SwitchJOY 0.6.0）；Joy-Con 热插拔用户确认；面板显示状态/电量 |
| 风扇 | ✅ 已解决 | `switchfan` 温控正常；面板调速用户确认可用 |
| 底座 HDMI/DP 视频热插拔 | ✅ 已解决 | 常驻 `run_auto_dock.ps1`；首次 2.93 s、重插 4.41 s、拔出 5.33 s；显示器休眠用 Online/Connected 兜底 |
| 底座 USB hub 热插拔 | ✅ 已解决 | 按用户确认可用 |

### 1.2 正在进行的项目与进度

> 进度是粗略主观估计，仅用于说明当前投入方向；以“已验证/待验证”为准。

| 项目 | 目标 | 进度 | 状态 / 下一步 |
|---|---|---|---|
| 掌机模式稳定性 | 开机进桌面、GPU/TDR/电源/电池稳定 | ~95% | 已稳定；剩余亮度/I2C5/电源键/RTC/传感器暂缓 |
| 底座 HDMI 输出 | 底座 HDMI 1080p60 出图 | ~100% | **已解决**：1080p60 + 实时热插拔/自动切屏 + 冷启动确认 |
| 底座 USB hub | 底座 U盘/键盘枚举 | ~100% | **已解决**：按用户确认可用 |
| 手柄滑轨（Joy-Con） | 掌机直插左右 Joy-Con 即用、不配对 | ~100% | **已解决**：`swrail 0.7.0`；热插拔确认 |
| 直插 U盘 OTG | USB-C 直插 U盘读写 | ~100% | **已解决**：按用户确认可用 |
| 风扇 / 温控 | 按真实温度调速，退出 100% 保护 | ~100% | **已解决**：温控正常；面板调速可用 |
| 文档 / 发布 | 资料、证据、补丁可复现 | 完成 | 本仓库已发布；随验证结果持续更新 |

> Switch Lite 适配项目见 [ruje0504-2/mesa-switch-woa](https://github.com/ruje0504-2/mesa-switch-woa)。

### 1.3 系统精简与性能（2026-12-18）

开机后曾出现 CPU 100%（998 MHz）卡顿；排查确认是 **系统/软件负载**，不是 GPU/KMD 驱动（GPU 0%、DWM 0%、磁盘 0%、无换页；高 CPU 内核线程在 `ntoskrnl.exe`，不在 `tegragpurender.sys`）。

已做系统精简（离线改 SYSTEM hive + 在线移除组件/启动项）：停用 Defender/安全中心、Windows Update/遥测/诊断/搜索索引/SysMain、Widgets/WebView2、OneDrive 自启、打印/地图/Xbox/远程/传感器/钱包等冗余服务；卸载 Edge/Outlook（OneDrive 二进制保留但无启动/进程）；**触摸键盘、SSH、WiFi、音频/HID 和所有 Switch 驱动保持不变**。

**重启后实测：CPU 100% → 12%，CPU 频率 998 → 1786 MHz，`System` 内核线程 94–132% → 2%，`MsMpEng` 无进程，`wscsvc`/`SecurityHealthService`/`WinDefend` 等全部停止/禁用；触摸键盘正常、SSH/WiFi/KMD/switchbattery/swbatt 正常。** 详见 [reports/slim-performance-20261218.md](reports/slim-performance-20261218.md)。注意：Defender/Windows Update 已关闭，属于受控测试环境配置，不适合直接当日常安全系统用。

### 1.4 GPU 驱动与 60FPS 桌面（重点）

| 项 | 值 |
|---|---|
| 设备 | `ACPI\SWOA0F01\0` → `Tegra X1 (GM20B)`，Status **OK / Started** |
| KMD | `tegragpurender` 服务 **RUNNING**；驱动版本 **0.1.0.213**，`oem26.inf`，39.30/v232 trace `AA6ABA7D`（468,384 B） |
| UMD / DriverStore | `tegragpuno3d.dll`（`tegragpurender.inf_arm64_*` 配套）；当前 ARM64 UMD `56143129…` |
| 状态 | `HardwareStatus=0`；`BootGpuMeasuredKhz=729600`；`BootGpuRailUv=0xc3500` |
| 面板 / 桌面 | 720×1280 面板；**60 FPS 桌面（60 Hz VSync）**，不是 Microsoft Basic Display |

GPU 基础源码来自 `ruje0504-2/mesa-switch-woa`（含其 WDDM KMD 与 `tgd3d`/NVK；当时只是基础雏形）；**当前运行的 GPU 驱动栈是以 KMD 高度重构、UMD 重建/关键修复为核心的本地版本**（非从零原创；KMD 39.30/v232 + ARM64 UMD `56143129…`，含本项目对 dock/DP/MPO、部分 WDDM/TDR 问题、60 FPS 桌面等工作的本地修改）。当前 dock 外接显示已可用（当前显示器 1920×1080@60Hz）。GPU 桌面正常与 60FPS 不受底座 USB/性能问题影响；详见 [reports/gpu-driver-60fps-20261218.md](reports/gpu-driver-60fps-20261218.md)。

---

## 2. 仓库结构

```
Switch-OLED-WoA/
├─ README.md            本文件
├─ STATUS.md            当前版本、已验证/待验证状态、已知问题与下一步
├─ DRIVER_SOURCES.md    驱动源码清单、上游出处、提交/修改点与许可证
├─ NOTICE.md            上游来源、参考与许可证说明
├─ REDACTION.md         脱敏规则、排除项、发布清单
├─ MANIFEST.md          自动生成的收录/排除说明
├─ LICENSES/            Mesa MIT、GPL-2.0 等许可证文本
├─ docs/                历史技术文档与项目报告（中文）
├─ reports/             2026-12-17 底座/ TDR / 部署 / 上游修复报告
├─ notes/               底座 USB、外接显示两份独立审计 findings 与审查报告
├─ patches/             当前未提交的 KMD 与 Windows-for-Switch 驱动 diff
├─ src/                 驱动源码：KMD（tegra-x1-wddm 的 core/platform/windows/integration）
│                       + switchbattery + swbatt + swhid（含 windows-switch 基础版）
└─ scripts/             KMD 构建脚本、离线/pending 部署与恢复脚本
```

### 推荐阅读顺序

1. [STATUS.md](STATUS.md) — 现在到底走到哪、哪些已验证、哪些 pending
2. [notes/dock-status-20261217.md](notes/dock-status-20261217.md) — 底座两条链路的完整证据与给审查的问题
3. [notes/dock-display-findings.md](notes/dock-display-findings.md) — 外接 target 未激活的根因与 `recommend_functional` 补丁
4. [notes/dock-usb-findings.md](notes/dock-usb-findings.md) — dock hub 不枚举的时间线与 HubOn 重发补丁
5. [reports/dock-merge-status-20261217.md](reports/dock-merge-status-20261217.md) — dock 驱动合并/版本树
6. [docs/底座DP_技术参考.md](docs/底座DP_技术参考.md) — 底座 DP 的硬件/协议参考
7. [DRIVER_SOURCES.md](DRIVER_SOURCES.md) — 驱动源码在哪、来自哪个上游/提交、我们改了什么、什么许可证
8. [notes/dock-hdmi-hotplug-20261220.md](notes/dock-hdmi-hotplug-20261220.md) — 底座 HDMI/DP 热插入观察：脚本窗口内成功，重复热插拔未自动重切

---

## 3. 硬件与软件基线

- 主机：Nintendo Switch OLED（Aula，Tegra X1+ / T210B01），`RsrcDockChip=0x2120`、`RsrcDockBoardId=0x40000`
- 系统：Windows 11 ARM64（UEFI = pathmatch U14 DEBUG，基于 `windows-switch` + `usb-win11only`；当前 SD `bl33.bin` `D7BF6FF9…`；UEFI 构建必须保持 20 字符 WORKSPACE 路径，见 `notes/uefi-build-path-hang-20261219.md`）
- 底座：原装 dock，AC 供电，HDMI 接 Philips 24E2G2200（`PHLC39E`），USB 口接 U盘/键盘
- 已知限制：USB hub 热插拔、HDMI/DP 实时热插拔与自动切屏已于 2026-12-22/26 解决（按用户确认 + 实测）；当前限制为 Extend 双屏未实现、新 HDMI 显示器整屏蓝（独立）、亮度/I2C5/电源键/RTC/传感器暂缓
- 固件：`\tegra210b01_xusb_firmware` 需在 FAT 根（UEFI 加载）
- KMD：`tegragpurender`（Mesa-based WDDM display/miniport），`ImagePath` 指向 `tegragpurender_v232.sys`
- 辅助驱动：`switchbattery`（BM92T/BQ24193/gauge/battery class）、`swbatt`（DP rail 供电预置，I2C1-off）、`swhid`

### 关键版本（详细见 `STATUS.md`）

| 组件 | 当前运行/基线 | SHA-256 前缀 | 大小 |
|---|---|---|---|
| KMD 39.30 / v232（trace） | 当前运行 | `AA6ABA7D` | 468,384 B |
| KMD 39.30（pre-trace） | 备份 `.b3930` | `13EDD4DC` | 467,360 B |
| UMD `TegraGpuD3DVk.dll` ARM64 | 当前运行 | `56143129` | 2,245,024 B |
| switchbattery 1.0.0.31 测试版 | 当前运行；`HubResend=0`/`HubResendForce=0` | `0543E05B` | 63,904 B |
| switchbattery 1.0.0.30 | 备份 `.b30` | `80756ABB` | 62,880 B |
| swbatt v6 | 当前运行 | — | — |
| UEFI pathmatch U14 DEBUG（bl33） | 当前运行；内屏正常 | `D7BF6FF9` | 923,568 B |

---

## 4. 底座问题摘要（当前重点）

完整证据见 `notes/dock-status-20261217.md`；结论来自 `dock-display` / `dock-usb` 两份独立审计与维护者的交叉核对。

### 4.1 显示：已解决（底座 HDMI 外接 1080p60）

- **已解决**：KMD 39.30（`AA6ABA7D…`）+ ARM64 UMD `56143129…`；V3（source0→target1）后外接显示器出完整桌面，DWM 稳定。
- **2026-12-19 验证**：外接 **1920×1080@60Hz** 已由用户目视确认正常；CCD active path 为 source0 1920×1080 → target1 1920×1080；KMD `DockSetTargetMode=2`、`DockSetTargetExternal=1`、`DockSelected=1`、`DockLinkTrained=1`；`ExtMpoW/H=1920/1080`、`ExtMpoPitch=7680`、`ExtMpoCalls` 持续增长、`ExtMpoRejects=0`、`ExtMpoStatus=0`；DWM 稳定。
- **自动切换**：`OsEnumAutoDock` 开机自动切外屏已启用；`host-tools/osenum/run_auto_dock.ps1` 已由 `-Width 1280` 改为 `-Width 1920`（冷启动自动复测待做）。
- **独立未解决**：新 HDMI 显示器在 Windows 下整屏蓝（换 720p/1080p 均蓝，OS 截图为正常 1920×1080 桌面）；这是该显示器/EDID/线材/口的独立问题，用户暂缓，不影响当前显示器的视频输出结论。
- **历史记录（build38 前）**：曾因 `panel_vidpn.c` 的 `recommend_functional` 未填充 `hRecommendedFunctionalVidPn`，OS 不提交 target1；后续 KMD build38/39.30 修复并验证。当前 KMD 单 source，推荐的是**外接单屏**（Extend 双屏不支持）；**禁止**在 `open_port`/`d->Gate` 内停面板（build28/29 曾因此 BSOD）。

### 4.2 USB：dock hub（已解决，历史记录）

- **当前状态（2026-12-26）**：底座 USB hub / 键鼠 / U盘已按用户确认可用；不再作为已知问题跟踪。
- **历史（2026-12-19）**：根端口 5 `VID_0000&PID_0002` Problem 43、dock hub `VID_057E&PID_200C` PHANTOM 等现象；完整排查过程保留在 `notes/dock-usb-audit-20261219.md`、`notes/dock-usb-20261219.md`、`notes/dock-usb-findings.md`。
- 底座 HDMI/DP 实时热插拔已由常驻 `run_auto_dock.ps1` 解决；见 `notes/realtime-autodock-20261225.md`。

### 4.3 直插 U盘（OTG）（已解决，历史记录）

- **当前状态（2026-12-26）**：直插 USB-C OTG U盘已按用户确认可用；不再作为已知问题跟踪。
- **历史（2026-12-19）**：`PD_CONFIG1.SPDSRC` 写不进、`UsbcState=0` 等排查记录保留在 `notes/progress-report-20261222.md` 及各阶段笔记中。

---

## 5. 部署方式（仅记录本项目实际用过的方法）

> 路径/主机名均为本地示例；`<switch-ip>`、`<switch-user>`、`<ssh-key>` 已脱敏。

- **KMD 是早期加载**：`PendingFileRenameOperations` 只更新磁盘文件，本次启动仍加载旧 KMD；需要离线换卡，或 pending 后重启、再 `pnputil /restart-device ACPI\SWOA0F01\0` 重载 GPU。
- **pending 目标文件必须不存在**：`PendingFileRenameOperations` 中目标（如 `.old4`）已存在时整组改名会失败；应使用唯一目标名（`.old6`、`.old7`…）或先移走旧文件。
- **switchbattery 是 PnP 驱动**：`sc stop switchbattery` 返回 1052；`pnputil /restart-device ACPI\SWOA0301` 曾挂起；离线换卡最稳。
- **xHCI 重启**（`ACPI\PNP0D10`）可能挂起。
- **USB hub 测试不要热插拔底座**：必须**整机重启**（带 AC + HDMI + U盘）；HDMI/DP 热插入目前只在 `auto_dock` 窗口内成功，重复插拔不会自动重切（见 `notes/dock-hdmi-hotplug-20261220.md`）。
- **SSH 在 session 0**：`DisplaySwitch`/`SetDisplayConfig`/`SendKeys` 需要 console session 1（`launch1.ps1` + 计划任务）；`osenum.ps1` 的 apply V3 已成功（当前 1920×1080@60Hz）。
- **不要**在 `open_port`（持有 `d->Gate`）里调用 `TgGpuPanelSetTargetActive(FALSE)`；build28/29 因此 BSOD（`VIDEO_SCHEDULER_INTERNAL_ERROR`）。

`scripts/` 保留了构建与部署脚本（证书口令已脱敏为 `<REDACTED_PASSWORD>`，自行替换）。

---

## 6. 上游来源与参考

见 [NOTICE.md](NOTICE.md)。核心参考：

- `ruje0504-2/mesa-switch-woa`（Mesa / Tegra X1 WDDM；本地 dock 分支 `build25-dock`）
- `ruje0504-2/winx`（`SwitchBattery/bm92_dock.h`、`SwitchFan/dp_rail.h`、UEFI `DockHpd`/`GpuDockWindowsResources`；无 KMD dock）
- `DanilKhmyrov/windows-switch`（UEFI、USB/XUSB、`usb-win11only`；README 将 dock 列为待测）
- `ruje0504-2/Windows-for-Switch-Drivers` / `drv-up1205`（HDH-001 `TegraXusb`/`switchbattery` port power 参考）
- WDK `d3dkmddi.h`（`RecommendFunctionalVidPn` 语义）与 `stdvga` 样例（HPD 后推荐 functional VidPn 流程）

---

## 7. 免责声明与许可证

- 这是**硬件 bring-up 实验记录**，包含未验证/失败路径；按现状提供，不保证可启动、不保证不损坏设备。
- **驱动源码按各自许可证分发**：KMD（`tegra-x1-wddm`）为 Mesa MIT + 每文件 SPDX（其中 T214 power/KMDF probe 为 GPL-2.0-only，KMDF shim/SwitchFan 为 GPL-2.0）；`switchbattery` 与 `bm92_dock.h` 为 GPL-2.0 / GPL-2.0-or-later；`swbatt`/`swhid` 为 GPL-2.0。许可证全文在 `LICENSES/`，逐项说明见 `DRIVER_SOURCES.md` 与 `NOTICE.md`。
- **本仓库的文档、排查笔记、报告**的许可证**待定**（建议与上游兼容的 MIT/CC-BY-4.0，发布前确认）；与 GPL 源码同仓库分发不改变各文件原有许可证。
- 所有敏感值已脱敏；如发现遗漏请联系维护者修正。

---

## 8. 尚未完成 / 下一步

- [x] 底座 HDMI 视频输出：**1920×1080@60Hz 已验证**（KMD 39.30 + ARM64 UMD `56143129…`；DWM 稳定；用户目视确认）；
- [x] 底座视频实时热插拔/自动切屏（实测 2.93 s / 4.41 s / 5.33 s）；1080p 冷启动用户确认；
- [x] 底座 USB hub / 键鼠 / U盘（按用户确认可用）；
- [x] 直插 U盘 OTG（按用户确认可用）；
- [x] 手柄滑轨 Joy-Con（`swrail 0.7.0`，热插拔用户确认）；
- [x] 风扇温控与面板调速（`switchfan`，Duty 55，面板调速确认）；
- [ ] 控制面板彩蛋（后期与性能优化一起）：识别 GPU；显示拓扑（内部 OLED + 底座 HDMI）；电源模式映射到 KMD `GpuDvfsMode`；不做其他 3D 功能；
- [ ] 新 HDMI 显示器整屏蓝（独立问题，暂缓）；
- [ ] 亮度调光（暂缓；clean UEFI 已含背光 PWM0 路由修复，待实机验证）；
- [ ] 一键刷机工具真实整卡首次开机 / 自动部署验收（clean UEFI、OOBE、驱动、底座任务、SwitchCenter 自启）；
