# 状态快照 — 2026-12-19

> **2026-12-25 最新进度（同步版）**：功能开发进入收尾/验收阶段。已完成：SwitchCenter 0.19.0 中文（已移除“驱动”父级页）、开机自启 + 桌面快捷方式 + 单实例唤醒、`swrail 0.7.0`（合并 SwitchJOY 0.6.0，Joy-Con 热插拔已确认）、ACPI 节点启用（GPI0/FAN0/CPUC/RTC0/PWRB/SENS/I2C2/I2C5；GPU 资源冲突修复、风扇温控正常、风扇转速调节确认可用）、I2C1/I2C2 = 1.0.0.14。底座 USB、OTG、1080p 冷启动按用户确认可用。**唯一功能主线：底座视频实时热插拔检测/自动切屏**；之后回归/文档/发布。已暂缓：亮度（12/25 决定先放放；UEFI PWM0 修复已部署未验证）、I2C5、电源键、RTC、传感器。详见 [`notes/progress-report-20261222.md`](notes/progress-report-20261222.md) 与 [`notes/adapt-swoa-20261222.md`](notes/adapt-swoa-20261222.md)。本文件 §0/§1 为 12/19 历史快照，部分结论已过时。
>
> **2026-12-26 更新**：实时热插拔/自动切屏已完成并实测（首次 2.93 s、重插 4.41 s、拔出 revert 5.33 s）；显示器休眠通过 `Online/Connected` 保持外屏并尝试唤醒。经典 NVCP 391.35 实验判定不可行（需真实 NVIDIA 显示驱动栈），现场已恢复；记录见 [`notes/nvcp-20261226.md`](notes/nvcp-20261226.md)。下一目标：一键刷机工具（内置 UEFI + 驱动、可设置 Windows 分区大小、选卡自动刷入）。

> 本文件记录当前运行版本、已验证/待验证内容、已知问题和下一步。
> **2026-12-19 更新：底座 HDMI 外接显示已验证 1920×1080@60 Hz**（KMD 39.30 + 新 ARM64 UMD；手动切换由用户目视确认；`OsEnumAutoDock` 脚本已改 Width 1920，冷启动自动验证待做）；UEFI 内屏卡死根因已定位为构建路径长度并修复（当前 SD 运行 pathmatch U14 `D7BF6FF9…`，内屏正常）；底座 USB hub/外接鼠标仍不枚举。
> **2026-12-20 更新：底座 HDMI/DP 热插入只在 `auto_dock` 任务窗口内成功一次**（06:23 切到外屏）；之后两次重复插拔、任务已结束时没有自动重切（07:14 `DockSelected=0`、`DockLinkTrained=0`）。无脚本/常驻实时自动切屏尚未实现；USB hub 热插拔仍需带底座冷启动。见 `notes/dock-hdmi-hotplug-20261220.md`。
> 项目目标：**掌机模式与底座模式都达到日用基线**；当前主要缺口见 §0.2 及最新 notes。

> 阅读提示：顶部 §0/§1 为当前状态；§2 之后保留了不同阶段的快照，个别旧版本数字（如 build37/build38、switchbattery 1.0.0.25、UEFI v4）属于当时记录，以顶部和最新 notes 为准。

## 0. 一句话

- GPU/TDR/电池/息屏链路稳定；
- **底座 HDMI 外接显示已验证 1920×1080@60 Hz**：KMD 39.30 + 新 ARM64 UMD，V3（source0→target1）后外屏显示完整桌面，DWM 稳定；`OsEnumAutoDock` 脚本已改 Width 1920（冷启动自动验证待做）；
- 底座目前仍卡在：**dock USB hub / 外接鼠标不枚举**（root port 5 `GET_DESCRIPTOR` 失败，Problem 43）；风扇仍 100%、直插 OTG 未解决。

## 0.1 现在是否可以正常运行

**掌机模式可以正常开机进入 Windows 11 桌面并日常使用**：GPU/TDR 已稳定，电池图标、电源、息屏正常（switchbattery **1.0.0.31 测试版** + swbatt **v6**）；**底座 HDMI 外接显示已验证 1920×1080@60 Hz**（KMD **39.30** + ARM64 UMD `56143129…`，V3 后外屏出图；已加 `OsEnumAutoDock` 开机自动切外屏任务，脚本 Width 已改 1920，日志 `auto_dock.log`；详见 `notes/os-display-39.30-20261219.md`、`notes/tgd3d-arm64-20261219.md`）；**UEFI 内屏卡死已修复**（见 `notes/uefi-build-path-hang-20261219.md`；当前 SD `bl33.bin` = pathmatch U14 `D7BF6FF9…`）；**底座 USB hub / 外接鼠标仍不枚举**，直插 U盘 OTG 未解决，风扇仍 100% 满转。

> **2026-12-18 更新**：系统精简后，开机 CPU 从 **100% → 12%**、频率 998 → **1786 MHz**、`System` 内核线程 94–132% → **2%**，`MsMpEng`/Windows Update 不再启动；触摸键盘保留，SSH/WiFi/KMD/switchbattery/swbatt 正常。详见 `reports/slim-performance-20261218.md` 与第 5 节。

| 使用场景 | 现在能否正常用 | 说明 |
|---|---|---|
| 掌机模式开机 / 桌面 / GPU | ✅ 可以 | KMD 39.30（当前 `AA6ABA7D…`，468,384 B）；TDR 已稳定；`tegragpurender` RUNNING |
| 电池图标 / 充电 / 息屏 | ✅ 可以 | switchbattery **1.0.0.31 测试版** + swbatt **v6**；I2C 稳定（`I2C_C000_Timeouts=34928`、gauge/charger 0 错误）；`ROOT\SWBATT` 不占 BatteryClass；息屏/休眠关闭 |
| 底座 HDMI 外接显示 | ✅ 可以 | KMD 39.30 + ARM64 UMD `56143129…`；外接 **1920×1080@60 Hz** 已由用户目视确认；DWM 稳定；`OsEnumAutoDock` 脚本 Width 1920（冷启动自动验证待做）；热插入仅在 `auto_dock` 窗口内成功，之后重复插拔不自动重切 |
| 底座 USB hub / U盘 / 键盘 / 鼠标 | ❌ 还不行 | root port 5 `VID_0000&PID_0002` Problem 43；`VID_057E&PID_200C` hub Phantom；`HubResend=0`/`HubResendForce=0` 冷启动后仍失败；U14 pathmatch 未修好；root-hub 重启、HDMI 拔掉、底座断电均无效；dock USB 审计完成（`notes/dock-usb-audit-20261219.md`）：根因候选 UEFI pad 或 D+/D− 硬件；下一步 HOS/L4T golden dump |
| 直插 U盘（USB-C OTG） | ❌ 还不行 | `UsbcState=0`、`UsbcBqReg01=0x10`；port power/SPDSRC 未解决 |
| 风扇 | ⚠️ 可开机但满转 | 100% 保护；真实温度控制未接 |
| 底座 HDMI/DP 视频热插拔 | ⚠️ 仅脚本窗口内 | 06:23 在 `auto_dock` 窗口内切到外屏；任务结束后两次插拔未自动重切；无脚本实时检测未实现；热拔出未单独验证 |
| 底座 USB hub 热插拔 | ❌ 仍不支持 | 热插入后 hub 仍 PHANTOM、root port 5 失败；USB hub 测试仍需带底座冷启动 |

## 0.2 正在进行的项目与进度

> 进度为粗略主观估计；以“已验证/待验证”为准。

| 项目 | 目标 | 进度 | 状态 / 下一步 |
|---|---|---|---|
| 掌机模式稳定性 | 开机进桌面、GPU/TDR/电源/电池稳定 | ~95% | 已稳定；风扇/真实温度待完善 |
| 底座 HDMI 输出 | 底座 HDMI 1080p60 出图 | ~100% | KMD 39.30 + ARM64 UMD；外接 1920×1080@60 Hz 已验证；热插入自动切屏已验证；自动切 1080p 冷启动复测待做 |
| 底座 USB hub / 外接鼠标 | 底座 U盘/键盘/鼠标枚举 | ~70% | root port 5 描述符请求失败；HubResend/Force 已关仍失败；U14 未修好；dock USB 审计完成（`notes/dock-usb-audit-20261219.md`）；下一步 HOS 判定与 U7 golden dump |
| 直插 U盘 OTG | USB-C 直插 U盘读写 | ~30% | `PD_CONFIG1.SPDSRC=0xc0e0` 写不进；`DbgStage` 待定位 |
| 风扇 / 温控 | 按真实温度调速，退出 100% 保护 | ~20% | 当前 100%；温度回退 40°C 保护 |
| 文档 / 发布 | 资料、证据、补丁可复现 | 完成 | 已发布到 GitHub；随验证更新 |

> Switch Lite 适配项目见 [ruje0504-2/mesa-switch-woa](https://github.com/ruje0504-2/mesa-switch-woa)。

## 1. 版本与部署状态

| 组件 | 版本/构建 | SHA-256 前缀 | 大小 | 状态 |
|---|---|---|---|---|
| KMD `tegragpurender` | 39.30 / v232（trace） | `AA6ABA7D` | 468,384 B | **当前运行**；含只读像素/DC B 寄存器诊断 trace；外屏工作 |
| KMD `tegragpurender` | 39.30 / v232（pre-trace） | `13EDD4DC` | 467,360 B | 39.30 原始版本；备份 `.b3930` |
| KMD `tegragpurender` | 39.29 / v232 | `CC1D55FF` | 464,288 B | 备份 `.b3929` |
| UMD `TegraGpuD3DVk.dll` | ARM64 build | `56143129` | 2,245,024 B | **当前运行**；新 ARM64 UMD，外屏成功 |
| UMD `TegraGpuD3DVk.dll` | ARM64 旧版 | `40F9AFDA` | 1,782,688 B | 备份 `.arm64-40F9`；外屏 MPO 被拒（`0x887B0002`） |
| UMD `TegraGpuD3DVk.dll` | ARM64EC | `176E06F2` | 2,364,320 B | 备份 `.arm64ec`；**不能用于 ARM64 DWM**（`0x8898008D`） |
| `switchbattery` | 1.0.0.31 测试版 | `0543E05B` | 63,904 B | **当前运行**；`HubResend=0`、`HubResendForce=0`（冷启动后）；hub 仍不枚举 |
| `switchbattery` | 1.0.0.30 | `80756ABB` | 62,880 B | 备份 `.b30`；旧 HubResend=1 配置 |
| `swbatt` | v6 | — | — | 运行（I2C1-off，DP rail 预置） |
| UEFI | pathmatch U14 DEBUG（bl33） | `D7BF6FF9` | 923,568 B | **当前运行**；内屏正常；FD `33B8ED36…`；UEFI 构建需 20 字符 WORKSPACE 路径（见 `notes/uefi-build-path-hang-20261219.md`） |

当前 `ImagePath`：`\SystemRoot\System32\drivers\tegragpurender_v232.sys`。

**当前部署说明（2026-12-19 05:40）**：

- KMD：v232 当前为 `AA6ABA7D…`（39.30 + 像素/寄存器 trace）；原 `13EDD4DC…` 备份 `.b3930`，39.29 `CC1D55FF…` 备份 `.b3929`。
- UMD：`TegraGpuD3DVk.dll` 当前为 ARM64 `56143129…`；旧 ARM64 `40F9AFDA…` 备份 `.arm64-40F9`；ARM64EC `176E06F2…` 备份 `.arm64ec`。
- 外屏：手动切换到 1920×1080@60 Hz 已由用户确认正常；当前 `DockSelected=1`；`run_auto_dock.ps1` 已改 Width 1920，冷启动自动验证待做。
- UEFI：当前 SD `G:\wp11\bl33.bin` = pathmatch U14 DEBUG `D7BF6FF9…`；v4 `648AF1FD…`、pathmatch no-U14 `B336E9CE…` 备份在 SD。
- 底座 USB hub：`HubResend=0`、`HubResendForce=0` 冷启动后仍不枚举；root port 5 `VID_0000&PID_0002` Problem 43；详见 `notes/dock-usb-20261219.md`。
- 旧 build37/build38 pending 说明已过时，保留在历史提交/笔记中。

## 2. 已验证/已知事实

### 2.1 GPU / 电源 / 电池

- `HardwareStatus=0`、`BootGpuMeasuredKhz=729600`、`BootGpuRailUv=0xc3500`；`tegragpurender` 服务 RUNNING。
- 电池图标只剩 `Nintendo Switch Battery`（switchbattery）；`ROOT\SWBATT` 不带 BatteryClass。
- 息屏/休眠关闭：`VIDEOIDLE` AC/DC=0、`STANDBYIDLE` AC/DC=0、`powercfg /hibernate off`。
- 风扇仍 100%（温度回退 40°C 保护），待接真实温度。

### 2.2 底座 DP / 协议 / EDID（底座在场时的快照）

```
DockStatus=0
DockBatteryValid=1, DockProvider=1, DockCallbackMode=1
DockOpenStatus=0
DockLastStatus=0xc0000185     ← 旧失败残留，仅 poll_port failed 分支写
DockQueryAddress=0x8000000c, DockQueryValue=0x3c004
DockClaimStatus=0
DockHpdRead1/2=0, DockHpdValue=0x170
DockSmmuRead=0, DockSmmuValue=0xffffffff   (视为无所有权放行)
DockAsidRead=1, DockAsidValue=0
DockDpEnable=0, DockClockResult=0, DockAuxResult=0
DockHpd=1, DockAuxReady=1
DockCapsResult=0, Caps0=0x12, Caps1=0x14, Caps2=0xc4, Caps14=0x4
DockPowerRead=0, DockSinkPower=0
DockEdidResult=0, DockDiscoverMask=3
DockConnected=1, DockModes=3
DockNotified=1, DockNotifyChildStatus=0
```

- 外接显示器：`DISPLAY\PHLC39E\...\UID1`，`Generic Monitor (24E2G2200)` **Started**。
- 集成屏：`DISPLAY\Default_Monitor\...\UID0`，`Integrated Monitor` **Started**。
- 无底座时：`DockHpd=0`，`PHLC39E` Disconnected。

### 2.3 底座显示未激活（待验证修复）

- OS 只提交集成 target0：`DockSetTargetActive=1`、`DockSetTargetTarget=0`、`DockSetTargetExternal=0`、`DockSetTargetMode=0`、`DockSetTargetResult=0`、`DockSelected=0`、`DockLinkTrained=0`。
- KMD 从未收到 `TgGpuDockSetTarget(target=1)`；Win+P/DisplaySwitch 看不到/切不到外接。
- root cause（`dock-display` 独立审计）：`panel_vidpn.c:406` 的 `recommend_functional` 无条件返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`，不填 `hRecommendedFunctionalVidPn`；HPD 后 OS 没有包含 target1 的 functional VidPn。
- build38 修改：在 `recommend_functional` 中：
  - `dock = TgGpuDockConnected(adapter)`；
  - `target = dock ? adapter->Dock.Target : adapter->Panel.Boot.TargetId`；
  - `mask = dock ? TgGpuDockModes(adapter) : 0`；
  - 用现有 `add_source`/`add_target`，再 `pfnGetTopology` → `pfnCreateNewPathInfo` → `pfnAddPath`；
  - 新增 trace：`DockRecFvp`、`DockRecFvpReason`、`DockRecFvpDock`、`DockRecFvpTarget`、`DockRecFvpMask`、`DockRecFvpStatus`。
- 预期（若成功）：`DockRecFvp=1`/`Status=0`、`DockSetTargetExternal=1`、`DockSetTargetTarget=1`、`DockSetTargetMode=1|2`、`DockSelected=1`、`DockLinkTrained=1`；Philips 出图。
- 已知限制：单 source，仅推荐外接单屏，不支持 Extend 双屏；**禁止**在 `open_port`/`d->Gate` 内停面板（build28/29 BSOD 教训）。

### 2.4 底座 USB hub 不枚举（待验证修复）

> **2026-12-19 本轮更新**：以下为 1.0.0.28/29 时期的记录。当前已试路径对齐 U14、`HubResend=0`/`HubResendForce=0`、root-hub 重启、HDMI 拔出冷启动、底座彻底断电冷启动，仍不枚举；最新状态见 `notes/dock-usb-20261219.md`。

- 现象：`DockPhase=10`、`DockConfigured=1`、`DockHubReady=1`、`DockNintendo=1`、`DockLanes=2`、`DpAltUp=1`；但 `VID_057E&PID_200C` **Disconnected**、`USB\VID_0000&PID_0002` **Problem 43**；无 U盘。
- 唯一一次 hub Started：switchbattery 1.0.0.19，20:13:30（DP 线接着）；20:19:36 拔 DP 线后同一驱动下变 Disconnected；之后 1.0.0.20/21/23 多轮底座重启未再 Started。
- root cause（`dock-usb` 独立审计）：HubOn 只在进入 `SwDockReady` 前发一次；Ready 后 `SwDockTick` 只读 0x18，无重发；DP/HPD 掉线后 dock 关 hub，恢复后无重使能。`DockHubReady=1` 只代表 `HubOn` ack + `hub_ready=!old_hub`，不代表 USB 枚举。
- 1.0.0.25 修改：
  - `SwBatDockPoll` 在 `SwDockReady` 每约 5s（10 个 500ms poll）重新进入 `SwDockHubDelay`：
    - `phase=SwDockHubDelay`、`not_before=Now+100`、`deadline=Now+5000`（必须重置 deadline，`SwDockTick` 在 dispatch 前检查 deadline）；
    - trace `DockHubResend`（递增计数）；
  - 每 poll trace `DockOldHub`；
  - Sink 转换先调用 `SwBatConfigureSink`（对齐 WinX 先设 3000mA 限流），失败则 `DockInputDone=FALSE` 以便 Ready 重试。
- 预期（若成功）：`DockHubResend` 递增、`DockOldHub=0`、`VID_057E&PID_200C` hub Started、`Generic USB Hub` Started。
- 上游对照：`bm92_dock.h` 与 WinX `11f0045` 仅 Aula lanes 不同（本地 2、上游 4）；`HubOn`/`SwDockHub` 状态机相同；`mesa-switch-woa` README 把 dock/DP output 列为 unresolved；`windows-switch` README 把 dock 列为待测。

### 2.5 直插 U盘（OTG）

- 未通；当前直插：`UsbcState=0`、`UsbcStartState=0`、`UsbcBqReg01=0x10`、`UsbcStatus1=0x4580`、`UsbcStatus2=0`、`UsbcDataRole=2`。
- 1.0.0.21 的 `SwBatUsbPortInit` 读到 `PD_CONFIG1` 的 `SPDSRC=0xc0e0`，写不进去；1.0.0.23 改为 best-effort；`UsbPortPmicStatus=0`、`UsbPortSrcStatus=0xc0e0`；`UsbPortReady` 未出现。
- 1.0.0.24/25 加了 `DbgStage`（1..10 EvtPrepare、20..22 UsbcStart、30..34 UsbPortInit、40 Poll），待下一次直插测试定位。
- `swbatt` 的 port power 旧路径因 I2C1-off 停用；当前 host OTG 逻辑在 switchbattery 中但未触发。

## 3. 已知风险/限制

- 底座 **USB hub** 热插拔后不枚举，USB hub 测试必须带底座冷启动；**HDMI/DP 热插入只在 `auto_dock` 窗口内成功过一次，重复插拔不会自动重切**（热拔出未单独验证）。
- KMD 早期加载；pending 后可能要 GPU 重启/离线换卡才生效。
- pending 目标文件已存在会导致整组改名失败（`.old4` 教训）。
- `switchbattery` 是 PnP 驱动，`sc stop` 返回 1052；`pnputil /restart-device` 曾挂起。
- `xHCI` 重启可能挂起。
- SSH 在 session 0；Win+P/DisplaySwitch/SetDisplayConfig 需 session 1，且本次未触发 target1。
- 面板切换不能在 `open_port`/`d->Gate` 内做（build28/29 BSOD）。
- 风扇 100%；温度回退 40°C 保护。
- 外接显示仅支持单屏（Extend 双屏未实现）。
- 直插 U盘 OTG 未通。
- 待发布内容已脱敏；`SwitchWOA` 作为产品/证书/回调名保留；详细脱敏见 `REDACTION.md`。

## 4. 下一步

1. 带底座 + HDMI + U盘整机重启，检查：
   - `certutil -hashfile C:\Windows\System32\drivers\tegragpurender_v232.sys SHA256` 是否 `BF6CC706...`（build38）；
   - `switchbattery.sys` 是否 `BEF94C40...`（1.0.0.25）；
   - KMD 参数 `DockRecFvp*`、`DockSetTargetExternal`、`DockSelected`、`DockLinkTrained`；
   - switchbattery 参数 `DockHubResend`、`DockOldHub`、`DockPhase`、`DockHubReady`；
   - USB `VID_057E` 是否 Started、Monitor 是否 Started、Philips 是否出图。
2. 若 KMD 未加载 build38：`pnputil /restart-device ACPI\SWOA0F01\0` 后再查。
3. 若 `DockRecFvp` 不存在：查 HPD/notify 时序与 `QueryChildStatus`；若存在但 target 仍 0：考虑在推荐中 pin preferred mode（`id=2`）或查 `is_supported`/`validate_commit`。
4. 若 `DockHubResend` 递增但 hub 仍不枚举：改为 HPD 感知重发/DP 后重发，检查 `old_hub`/HubOn ack、必要时的 dock 复位序列。
5. 直插 OTG：解决 SPDSRC/PX3/PK5/BQ boost 与 host 判定（`UsbPortSrcStatus=0xc0e0`、`UsbPortReady` 未出现）。
6. 风扇接真实温度。
7. 仓库已发布到 `https://github.com/Tsunami714a/Switch-OLED-WoA`；后续随验证结果持续更新。

## 5. 系统精简与性能（2026-12-18）

### 5.1 问题与定位

- 开机后 4 核 100%、CPU 停在 998 MHz；GPU 0%、DWM 0%、磁盘 0%、无换页、可用内存 1.4–1.7 GB。
- 最高占用是 `System`（PID 4）的单个内核线程（`ntoskrnl.exe+0x3976D0`，93–132% 内核态），不在 `tegragpurender.sys`；用户态为 `MsMpEng` 30–73%、`wuauserv` 47–52%、`services` 40–47%、`RuntimeBroker` 35%、`explorer` 25–52%、`Widgets` 63%、`msedgewebview2` 49% 等。
- 当时 KMD 是 build37/v232（`E70078AB`），build38 未加载；switchbattery 1.0.0.25 已加载。
- **结论：系统/软件负载（Defender + Windows Update + Widgets/WebView2 + OneDrive/Search/RuntimeBroker），不是 GPU/KMD 驱动。**

### 5.2 已做精简

- 在线：关闭 Defender 实时/行为/IOAV/脚本扫描并写策略；停用 `wuauserv`、`UsoSvc`、`InstallService`、`BITS`、`WaaSMedicSvc`、`DoSvc`、`DiagTrack`、`SysMain`、`WSearch`；移除 Widgets/WebExperience、Bing、GetHelp、Solitaire、People、Feedback、Maps、Xbox 系列、YourPhone、Zune 等 Appx；清空 Run/Startup，禁用 Defender/Update/OneDrive/Edge/CEIP 计划任务。
- 离线（SD 卡插 PC，SYSTEM hive 备份后修改）：`WinDefend`、`WdNisSvc`、`MDCoreSvc`、`SecurityHealthService`、`wscsvc`、`Sense`、`WaaSMedicSvc`、`DoSvc`、`BITS`、`UsoSvc`、`InstallService`、`wuauserv`、`WSearch`、`DiagTrack`、`SysMain` 全部 `Start=4`；追加禁用打印/地图/WMP/UPnP/远程注册表/WinRM/WebClient/PCA/诊断/错误报告/Xbox/钱包/传感器/定位/CDP/WSD/时间同步/TermService/dmwappush 等。
- 后续卸载：Edge（`MicrosoftEdge.Stable` + setup，`msedge.exe` 不存在）、Outlook Appx（残留 provisioned 记录）；OneDrive 二进制保留但无启动/进程。
- **保留**：触摸键盘（`TextInputHost`）、SSH/WiFi、音频/HID、KMD、switchbattery/swbatt/swhid/switchaudio/switchwifi/switchbt、USB、资源管理器。

### 5.3 重启后结果

| 指标 | 精简前 | 精简后 |
|---|---|---|
| CPU 总占用 | 100% | **12%** |
| CPU 频率 | 998 MHz | **1786 MHz** |
| `System` 内核线程 | 93–132% | **2%** |
| `MsMpEng` | 30–73% | **无进程** |
| `WinDefend` | Running/Automatic | **Stopped/Manual**（MsMpEng 不启动） |
| `wscsvc`/`SecurityHealthService`/`MDCoreSvc`/`WdNisSvc`/`Sense` | Running | **Stopped/Disabled** |
| `wuauserv`/BITS/DoSvc/UsoSvc | Running/占 CPU | Stopped/Disabled |
| Widgets/OneDrive/SearchIndexer | 运行 | 无进程 |
| 触摸键盘 / SSH / WiFi / 音频 / HID | 正常 | **正常** |
| KMD / switchbattery / swbatt | build37 / 1.0.0.25 / v5 | **不变、全部 Running** |

### 5.4 风险与回滚

- Defender/Windows Update/安全中心已关闭；系统不再自动更新、无实时防病毒，仅适合离线/受控测试环境。
- `Microsoft.SecHealthUI`、`SecurityHealthService.exe`、`OneDrive` 二进制仍在系统里，但服务/启动已禁用；`WinDefend` 为 Stopped/Manual（若被拉起需复查）。
- 回滚：用 `F:\switch-woa\backup\slim-offline-20261218\SYSTEM` 覆盖回 SYSTEM hive；日志在 `F:\switch-woa\build\offline-slim-log.txt`、`slim-apply-out.txt`、`slim-boot-check-out.txt`。
- 详细证据/命令见 `reports/slim-performance-20261218.md`。

## 6. GPU 驱动与 60FPS 桌面（重点）

**GPU 使用我们自己的驱动栈，桌面 60 FPS；不是 Microsoft Basic Display。**

| 项 | 值 |
|---|---|
| 设备 | `ACPI\SWOA0F01\0` → `Tegra X1 (GM20B)`，DriverVersion **0.1.0.213**，`oem26.inf`，Status **OK** |
| KMD | `tegragpurender` RUNNING；`tegragpurender_v232.sys` build37/v232 `E70078AB`，424,352 B |
| UMD / DriverStore | `tegragpuno3d.dll`；`tegragpurender.inf_arm64_*` |
| GPU 状态 | `HardwareStatus=0`、`HardwareStage=0x13a`；`BootGpuTargetKhz=729600`、`BootGpuMeasuredKhz=729600`、`BootGpuRailUv=0xc3500` |
| 面板 / 桌面 | 720×1280，**60 FPS 桌面（60 Hz VSync）**；D3D11 硬件设备可用 |

- 来源：`ruje0504-2/mesa-switch-woa` 本地 `build25-dock`；build38（含 dock 显示修复）**尚未加载**。
- 60FPS 桌面不影响底座问题：dock target 未激活是推荐/WDDM 拓扑问题，不是 GPU 桌面驱动问题。
- 历史 2026-12-01 记录为 `tegragpuw1.sys` + `TegraGpuD3DVk.dll` + `libvulkan_nouveau.dll`；当前机上是 `tegragpurender_v232.sys` + `tegragpuno3d.dll`。
- 详细见 `reports/gpu-driver-60fps-20261218.md`。
