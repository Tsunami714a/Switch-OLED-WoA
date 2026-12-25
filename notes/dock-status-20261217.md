# Switch OLED 底座（Dock）问题排查报告（供审查）

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG 后续均已按用户实机确认可用；下文 OTG/port power 的 `pending`、未验证等均为 2026-12-17 当时历史。当前以 [`STATUS.md`](../STATUS.md) 为准。

> 本报告是 2026-12-17 的历史排查记录；后续审计与当前状态见 `notes/dock-usb-20261219.md`、`STATUS.md`。

> **2026-12-20 进一步观察**：06:23 在 `auto_dock` 任务窗口内热插入成功切到外屏；之后两次重复插拔（任务已结束）没有自动重切（07:14 `DockSelected=0`、`DockLinkTrained=0`）。因此，本报告“底座不能热插拔”对“无脚本/重复自动热插拔”仍然成立；显示链路可在脚本选中 target 后工作。USB hub 热插拔仍不工作。见 `notes/dock-hdmi-hotplug-20261220.md`。

- 时间：2026-12-17 23:30（Asia/Shanghai）
- 机器：Nintendo Switch OLED（Tegra X1+ / T210B01，Aula 板，`RsrcDockChip=0x2120`、`RsrcDockBoardId=0x40000` / board=3）
- 系统：Windows 11 ARM64；项目根 `F:\switch-woa`
- 目标：原装底座同时实现 **HDMI 外接显示** + **底座 USB hub（键盘/U盘）**；底座 AC 供电、HDMI 接 Philips 24E2G2200（`PHLC39E`）、U盘/键盘接底座 USB 口。
- 说明：本报告以**最近一次底座在场**（`DockHpd=1`、monitor `Started`）时的注册表/设备快照为准；最后几次现场查询是**U盘直插、无底座**（`DockHpd=0`、monitor `Disconnected`）。底座不能热插拔（**2026-12-20 进一步观察：显示链路可在 auto_dock 任务窗口内热插入切到外屏，但任务结束后重复插拔不会自动重切；USB hub 热插拔仍不工作**），重插后底座 LED 灭、状态机不重跑，需要重启。

---

## 0. 一句话结论

底座卡在两个相互独立的问题：

1. **显示**：KMD 的 DP 电源/时钟/AUX/EDID 全部打通（`DockOpenStatus=0`、`DockHpd=1`、`DockDiscoverMask=3`、`DockModes=3`、`DockNotified=1`），但 **Windows 从未激活 dock target 1**（OS 只反复激活集成 target 0：`DockSetTargetTarget=0`、`DockSetTargetExternal=0`、`DockSetTargetMode=0`、`DockSelected=0`、`DockLinkTrained=0`），所以没有 HDMI 输出、Win+P 看不到外接选项。
2. **USB**：`switchbattery` 的 WinX `bm92_dock` 状态机走到 `DockPhase=10`、`DockHubReady=1`，但 dock hub 实际没有枚举：`VID_057E&PID_200C` 一直 `Disconnected`，`USB\VID_0000&PID_0002` 报 Problem 43；`DiskDrive` 里没有 U盘。

---

## 1. 当前版本与物理状态

### 1.1 正在运行的版本（最后确认）

| 组件 | 当前运行 | 备注 |
|---|---|---|
| KMD `tegragpurender` | **build37 / v232**，SHA-256 `E70078AB07860D98FA150E7C7EC3E1FC9F2DB88FF94FE62DA1F1CC8D0976B74A`，424,352 B | `ImagePath=\SystemRoot\System32\drivers\tegragpurender_v232.sys` |
| `switchbattery` | **1.0.0.23**，`4ACAEA78D9DB42EC3CBA96504AC2E9B1F568B4BAE18C1158C529240E426E3EE9`，52,128 B | 1.0.0.24（`0D6249B4...`，54,176 B）已 pending，尚未验证加载 |
| `swbatt` | v5，`EDD739D9...`，40,864 B | I2C1-off（PD/DP 交给 switchbattery），DP rail supply 预置 |
| UEFI | v4（基于 `windows-switch`） | `usb-win11only` 已应用；`\tegra210b01_xusb_firmware` 在 FAT 根 |

### 1.2 关键物理/连接事实

- 底座：原装 dock，AC 供电，HDMI 接 Philips 24E2G2200。
- 显示器：`DISPLAY\PHLC39E\3&1ef10c3b&0&UID1`，`Generic Monitor (24E2G2200)`，**Started**。
- 集成屏：`DISPLAY\Default_Monitor\3&1ef10c3b&0&UID0`，`Integrated Monitor`，**Started**。
- 无底座/直插 U盘时：`DockHpd=0`、`PHLC39E` 变 `Disconnected`。
- 底座**不能热插拔**：把 Switch 拔下来再插回后底座 LED 不亮，`DockPhase=10/DockHubReady=1/DockConnected=1` 都是上一次握手的残留值；必须整机重启，让 `switchbattery` 重走 EnterNintendo/Configure/HubOn。

---

## 2. 已经打通的部分（不要再怀疑这些）

### 2.1 DP Alt / 底座协议 / 电源

KMD 最近一次底座在场时的参数（`HKLM\System\CurrentControlSet\Services\tegragpurender\Parameters`）：

```
DockStatus=0
DockBatteryValid=1              (KMD 合成状态；build37 callback 位 =3)
DockProvider=1
DockCallbackMode=1
DockOpenStatus=0x0              ← open_port 成功
DockLastStatus=0xc0000185       ← 旧失败残留，见 2.2
DockQueryAddress=0x8000000c     = ACK | SHARED_IO | ISOLATED
DockQueryValue=0x3c004          board=3 (Aula) / cfg
DockClaimStatus=0x0             ← DP_RAIL_CLAIM 成功
DockHpdRead1=0x0
DockHpdValue=0x170              (0x170 & 0x45f == 0x50，通过)
DockHpdRead2=0x0
DockSmmuRead=0x0
DockSmmuValue=0xffffffff        (视为无 SMMU 所有权/不可读，按 WinX 语义放行)
DockAsidRead=0x1
DockAsidValue=0x0
DockDpEnable=0x0                ← BQ OTG / LDO8 成功
DockClockResult=0x0             ← tg_dock_clock_start OK
DockAuxResult=0x0               ← tg_dpaux_open OK
DockHpd=1
DockAuxReady=1
DockCapsResult=0x0              ← DPCD 读成功
DockCaps0=0x12
DockCaps1=0x14                  (20, HBR2)
DockCaps2=0xc4                  (4 lanes 能力；KMD 按 Lanes=2 训练)
DockCaps14=0x04
DockPowerRead=0x0
DockSinkPower=0x0               (D0；修正了原先 !(SinkPower&3) 误判)
DockEdidResult=0x0              ← EDID 读成功
DockDiscoverMask=0x3            (720p/1080p 模式均可用)
DockConnected=1
DockModes=0x3
DockNotified=1
DockNotifyChildStatus=0x0       ← notify_child(UID1, connected) 成功
```

底座/PD 侧（`HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters`）：

```
DockPhase=10 (SwDockReady)
DockConfigured=1
DockNintendo=1
DockHubReady=1
DockProtocolStatus=0
DockLanes=2
DpAltUp=1
DpAltDpStatus=0
UsbcDockMode=1
DpAltStep=0xa
DpAltCaps=0xc0005
```

### 2.2 关于 `DockLastStatus=0xc0000185`

`DockLastStatus` 只在 `poll_port()` 的 `failed:` 路径写（`dock.c`），成功后不会清空；它是早期 `open_port` 失败（SMMU 读回 0xFFFFFFFF 被当 IO 错误）留下的旧值。`DockOpenStatus=0` 是当前 open_port 的结果，两者不矛盾。

### 2.3 显示器识别

- `DockDiscoverMask=0x3`、`DockEdidResult=0` → EDID/DPCD 读取正常。
- 系统里出现 `DISPLAY\PHLC39E\...\UID1 Generic Monitor (24E2G2200)` 并 **Started**。
- 说明：Windows 已经看到了外接显示器；问题不在 EDID/EDID 解析/monitor 驱动安装。

---

## 3. 问题 A：Windows 不激活 dock target（无 HDMI 输出）

### 3.1 现象

- `Generic Monitor (24E2G2200)` Started，但 `Integrated Monitor` 也 Started，Windows 只驱动集成面板。
- KMD 的 target 1（dock）从未被激活：
  - `DockSetTargetActive=1`
  - `DockSetTargetTarget=0`（0 = 集成面板）
  - `DockSetTargetMode=0`
  - **`DockSetTargetExternal=0`**
  - `DockSetTargetResult=0`
  - `DockSelected=0`
  - `DockLinkTrained=0`
  - `DockLinkStep` 从未出现
- 即：OS 调用 `TgGpuDockSetTarget(target=0, mode=0, active=1)`（集成面板激活），但**从未调用 target=1**。
- 用户按 Win+P 看不到外接选项（底座挡住屏幕，无法确认菜单具体内容）；通过 SSH 在 session 1 运行 `DisplaySwitch.exe /external`、`/extend` 也**没有触发 KMD 任何 `DockSetTargetExternal=1`**；`SetDisplayConfig` 尝试挂起。

### 3.2 相关 KMD 代码（`F:\switch-woa\repos\mesa-switch-woa\tegra-x1-wddm\windows`）

- `dock.c` `TgGpuDockTarget(a, uid)`：`a->Dock.Reported && uid == a->Dock.Target`。
- `TgGpuDockStart()`：`d->Target = a->Panel.Boot.TargetId == 0 ? 1 : 0`；`d->Reported = TRUE`。当前 dock child UID = 1，与 PHLC39E 的 UID1 一致。
- `TgGpuDockModes()`：`d->Connected ? d->ModeMask : 0` → 3。
- `TgGpuDockDescriptor()`：返回 EDID 字节（`d->Connected` 时）。
- `TgGpuDockSetTarget()`：
  - `external = TgGpuDockTarget(a, target)`；
  - 只有 `external && active && (TgGpuDockModes & mode) && tg_dp_mode(mode)` 才会走 link/video；
  - mode=0 时（外部）会映射到第一个可用 mode（build37 加的兜底）；
  - 若 target=0 且 active=1，走 `!external || !active` 分支 → 只是 `stop_video` + `TgGpuPanelSetTargetActive(TRUE)`，不会碰 dock。
- `notify()`：
  - `connected = TgGpuDockConnected(a)`；
  - `if (!d->Notified) { notify_child(d, d->Target, TRUE); d->Notified = TRUE; }`；
  - `selected && !hidden` 时隐藏集成面板（`TgGpuPanelSetTargetActive(a, FALSE)` + `TgGpuPanelSynchronize(select_panel)`），`hidden` 时恢复。
- `panel.c` `query_child_status()`：`HotPlug.Connected = TgGpuDockTarget(...) ? TgGpuDockConnected(adapter) : TRUE`。
- `panel.c` `recommend_monitor_modes()`：对 target 1 创建 720p/1080p 两个 monitor source mode，并 `pfnAddMode`；`Preference` 取 `id==(mask&2?2:1)`。
- `panel_vidpn.c`：
  - `recommend_functional()` 当前**直接返回** `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`。
  - 历史分支 `backup/dock-build21`、`backup/pre-dock-cherry-20261217` 的 `recommend_functional_impl()` 也是同一个 `NO_RECOMMENDED`（只是多了 trace 包装），说明这不是最近才被删掉的实现。
  - `is_supported()` / `enumerate_modes()` 对 external 有支持：用 `TgGpuDockModes()`、`dock_mode()`、`dock_state()`、`TgGpuDockSignalMode()`；`supported_path()` 允许 `VidPnTargetId == Boot.TargetId || external`。
  - `validate_commit()`：external 时 `*mode_id = dock_mode(target)`；`target == PanelModeUnpinned` 等会判 invalid（要求 OS pin mode）。
- `dock_modes.c` `TgGpuDockSignal()` 构造 720p/1080p 的 `D3DKMDT_VIDEO_SIGNAL_INFO`，`TgGpuDockSignalMode()` 反查。

### 3.3 上游对照

- `mesa-switch-woa` 的 `upstream/main` **没有 dock.c/dock_request.c/panel_vidpn dock 代码**：整个 dock KMD 是本地 `build25-dock`/`wip dock` 分支，无更新可 cherry-pick。
- `winx` `TegraGpu` 没有 KMD dock（只有 `T210_DOCK_RESOURCES`、UEFI `GpuDockWindowsResources`/`DockHpd`、`SwitchFan dp_rail.h`、`SwitchBattery bm92_dock`）。
- WinX `T210_DOCK_RESOURCES` 与本地 `t214_resources.h` 逐项一致（21 项，含 SMMU/McDcbAsid）。`GpuDockWindowsResources.asl` 的等价映射由 KMD 的 `syntheticDock` 补齐（`RsrcDockSynthetic=1`）。
- WinX `winx-display` 是基础显示驱动（`bdd_dmm.cxx` 的 `RecommendFunctionalVidPn` 只做断言/无实际推荐），不能作为参考实现。
- `recommend_functional` 历史代码同样返回 NO。

### 3.4 已尝试/已排除

- **不是 KMD open_port 失败**：`DockOpenStatus=0`，所有 `DockQuery/Claim/DpEnable/Clock/Aux/Hpd/Edid` 都成功。
- **不是 EDID/monitor 驱动**：`PHLC39E` Started。
- **不是 notify 失败**：`DockNotifyChildStatus=0`、`DockNotified=1`。
- **不是模式未枚举**：`DockModes=3`、`recommend_monitor_modes` 添加了两个模式。
- **Win+P / DisplaySwitch**：SSH 在 session 0，直接 `DisplaySwitch` 无效；通过计划任务（`LogonType Interactive`，session 1）跑 `/external`、`/extend`，LastTaskResult=0，但 KMD 从未收到 target1；`SetDisplayConfig` 任务挂起（267009）；`SendKeys` Win+P 也挂起。**尚未确认 Windows 显示拓扑里是否真的包含 target1**。
- **未尝试**：在 KMD 侧强制隐藏集成面板/上报集成 disconnected；实现真正的 `RecommendFunctionalVidPn`；用 `QueryDisplayConfig` 在 session1 列出实际路径。

### 3.5 假设（请重点审）

1. **`recommend_functional` 返回 `NO_RECOMMENDED` 是否会导致 Window 在 hotplug 时不把 target1 加进可用拓扑**？Windows 的 `RecommendFunctionalVidPn` 在 `IndicateChildStatus(connected)` 后是否必然会要求驱动给出包含外接 target 的推荐拓扑？如果返回 NO，OS 是否可能保留旧拓扑（只含集成 target 0）而不自动扩展？
2. 如果 `recommend_functional` 不是原因，**为什么 `QueryChildStatus=connected`、monitor Started、`DockModes=3`、`recommend_monitor_modes` 成功的情况下，Win+P/DisplaySwitch 仍不出现外接 target**？需要检查 `is_supported`、`enumerate_modes`、`validate_commit` 的哪一步被 OS 拒绝（例如 external 的 `pinned_source/pinned_target` 状态、`PanelModeUnpinned`、`dock_mode` 的 ID 映射、`source_layout` 的 stride/pitch 校验）。
3. 是否有 **KMD 主动切换** 的合法做法：在 dock connected 且未 selected 时隐藏集成 target（`TgGpuPanelSetTargetActive(FALSE)` + `notify_child(Boot.TargetId, FALSE)`），迫使 Windows 选择唯一的外接 target？风险/回退是什么？
4. 或者应该实现 `RecommendFunctionalVidPn` 返回一个包含 source0 + internal target0 + external target1 的 functional VidPn（需要 `DXGK_VIDPN_INTERFACE` 的 `pfnCreateNewPathInfo`/`pfnAddMode`/`pfnAssign...` 等具体 WDDM 调用顺序，请给出可编译的骨架）。

### 3.6 候选修复方向

- **方向 A（推荐先试，风险中）**：KMD `notify()` 在 dock connected、`!selected` 时主动隐藏集成 panel 并 `notify_child(Boot.TargetId, FALSE)`；验证 OS 是否自动把外接 target 激活。注意：build28/29 曾在 `open_port`（持有 `d->Gate`）里调用 `TgGpuPanelSetTargetActive(FALSE)` 导致 `VIDEO_SCHEDULER_INTERNAL_ERROR` BSOD；**绝对不要在 `open_port`/Gate 内做面板切换**，应在 `notify()`（dock 线程、Gate 外）按现有 `selected && !hidden` 的安全路径做。
- **方向 B（正确但复杂）**：实现 `DxgkDdiRecommendFunctionalVidPn`，在 dock 连接时推荐/包含外接 target；或修 `is_supported`/`enumerate_modes` 中 OS 拒绝的点。
- **方向 C（诊断）**：在 session 1 通过 `QueryDisplayConfig` 打印当前路径/目标列表，确认 target1 是否被 OS 纳入；再决定 A/B。

---

## 4. 问题 B：dock USB hub 不枚举

### 4.1 现象

- `switchbattery`：`DockHubReady=1`、`DockPhase=10`、`DockConfigured=1`、`DockNintendo=1`、`DockProtocolStatus=0`。
- Windows USB 树（底座在场时）：
  - `USB\VID_057E&PID_200C\MSFT20FW1000`，Generic USB Hub，**Disconnected**；
  - `USB\VID_0000&PID_0002\4&355858d2&0&5`，Unknown USB Device (Device Descriptor Request Failed)，**Problem 43 (0x2B)**；
  - `USB\VID_0000&PID_0002\5&...&1/3/4` Disconnected；
  - `ACPI\PNP0D10\0`（USB xHCI）**Started**；
  - `USB\ROOT_HUB30\3&20a5d118&0&0` **Started**；
  - `DiskDrive` 只有 SD 卡，**没有 U盘**；
  - 键盘没有出现（系统只有 `HID\SWTS0001&Col03`，那是 Switch 自带按键/手柄，不是 USB 键盘）。
- 底座 AC 供电正常；U盘插底座 USB 口、键盘插底座 USB 口都无效；重插底座无效（LED 灭）。

### 4.2 协议侧

- `bm92_dock.h`（本地）与 WinX 上游 `11f0045:WindowsDrivers/t214/Hoag/drivers/SwitchBattery/src/bm92_dock.h` 的 diff **只有** `SwDockBoardLanes(Aula)`：上游 4、本地 2（为匹配 KMD CallbackMode 的 Lanes=2）。
- `HubOn` VDM 字节：`{0x7E, 8, 0x00, 0x00, 0x7E, 0x05, 0x01, 0x01, 0x20, 0x00}`；`SwDockQueryNintendo` 读 `v[11]&2` 存 `old_hub`；`SwDockHub` 检查 `v[5]&1` 决定重试，成功时 `hub_ready = !old_hub`。
- 注释原文：*"Old dock firmware requires a USB device role; this host-only XUSB profile cannot claim that hub as working. DP can still work."* —— 即 `DockHubReady` 只表示 `!old_hub` 且 HubOn 命令被接受，不代表 hub 真的枚举。
- `switchbattery.c` 里 `SwBatDpAltCheck()`（hayato 旧路径）也会发送 Query/Led/HubOn（`for I<10` 重试，检查 `Vdm[6]==2 && Vdm[7]==0x21 && (Vdm[5]&1)`）；WinX `SwDockTick()` 也发 HubOn；两条路径在 Sink 状态下存在交叠可能（`SwBatUsbcPoll` 的 Sink 分支仍保留旧 DpAlt 通知/检查逻辑）。
- `switchbattery` 1.0.0.20 起把 `SwBatDpSetUp(TRUE)` 改为每 500ms 重发（为 KMD 回调），并移除 Sink 旧 `BM_DP_STATUS` 通知；1.0.0.21–1.0.0.24 是直插 OTG port power 的改动（不影响 dock 的 HubOn 协议）。
- **历史事实**：早期某次启动（约 switchbattery 1.0.0.19 / KMD build26 时期）出现过 `VID_057E&PID_200C Generic USB Hub Started`；之后多数时间是 Disconnected/Problem 43。说明 hub 链路曾经物理通过一次，不是完全不通。

### 4.3 UEFI/USB 侧

- UEFI `usb-win11only.patch` 已应用（`F:\switch-woa\build\uefi-build2.log` 可见 `apply ...usb-win11only.patch`；同日志里 `wifi-win11only`、`hekate` 等补丁曾 apply failed）。
- UEFI 做 XUSB host 准备（`XusbPrepare` in `SdMmc.c`）：PLLU/UTMI PLL、XUSBA/XUSBC、UTMI pad/lane5、加载 Falcon 固件（FAT 根 `\tegra210b01_xusb_firmware`，122,368 B）、留 host halted 给 Windows。
- ACPI：`XHC0` = `PNP0D10`（inbox `USBXHCI`）→ Started；`XFW0` = `SWOA0D02`（WinX `tegraxusb` 用）→ Problem 28，README 明确说明“not installed yet and shows as an unknown device”，**正常、不影响 inbox USBXHCI**。
- `xusbfw` 不是 Windows 服务；`usbxhci` RUNNING；`ACPI\PNP0D10` Started；`USB\ROOT_HUB30` Started。
- 直插 U盘（无底座）：`UsbcStatus1=0x4580`、`UsbcStatus2=0`、`UsbcState=0`、`UsbcBqReg01=0x10`；直插 OTG 5V 未起来，属于另一个问题（见第 5 节）。

### 4.4 已尝试/已排除

- 重启 USB 根 hub（`pnputil /restart-device USB\ROOT_HUB30\...`）→ 无效。
- 删除 Problem 43 设备 + `pnputil /scan-devices` → 无效。
- 重启 xHCI（`ACPI\PNP0D10`）→ 命令挂起；系统仍活着；之后 USB 无变化。
- `sc stop switchbattery` → 1052（PnP 驱动不接受停止控制）。
- 重启 battery/switchbattery（`pnputil /restart-device ACPI\SWOA0301`）→ 挂起；之后无变化。
- 重新插拔底座 → 硬件/驱动不支持热插拔，LED 灭，状态残留；无效。
- 直插 U盘测试受 OTG port power 影响，不能用于判定 dock hub。
- 未尝试：HubOn 重发/延迟/改到 DP 之后；`old_hub`/`v[11]` 追踪；`SwBatDpAltCheck` 与 WinX `SwDockTick` 的冲突处理；hub 供电/复位（若 dock 侧有 GPIO/BM92T 命令）。

### 4.5 假设（请重点审）

1. `bm92_dock.h` 的 `HubOn` 已经发送并被 ACK（`DockHubReady=1`），但 hub 依然 Problem 43——是 HubOn 发送**时机太早**（在 DP Alt/EnterDp 完成前）还是**顺序/次数**不对？上游 `SmDockTick` 是否要求 `HubOn` 之后再做别的操作（例如 USB role、DP 配置）？
2. `old_hub` 判定（`v[11]&2`）是否正确？若 `old_hub=1`，`hub_ready=0`；当前 `DockHubReady=1` 说明逻辑走了 `!old_hub`。有没有可能 dock 固件需要 `HubOn` **重发**（在 DP 已配置后）而 WinX 只发一次？
3. `SwBatDpAltCheck()`（旧 hayato，`switchbattery.c` 700–738）在 Sink 状态仍在运行吗？它会与 WinX `SwDockTick` 同时/先后发 HubOn，是否造成冲突/提前发？`SwBatUsbcPoll` 的 Sink 分支是否还调用它？
4. 为什么早期 1.0.0.19 曾 `Generic USB Hub Started`，而 1.0.0.20 之后 consistently Problem 43？1.0.0.20 的改动仅是把 `SwBatDpSetUp(TRUE)` 每 500ms 重发 + 移除 Sink 旧 `BM_DP_STATUS` 通知；是否有可能这个重发/移除改变了 BM92T/DP 时序，间接影响 HubOn？还是只是偶发？
5. 如果 HubOn 协议层无法保证，是否要改为在 `SwBatDockPoll`/`SwDockTick` 里检测 `HubReady` 后重发 HubOn，或等待 DP link/HPD 完成后再发 HubOn？或 `xHCI`/USB2 PHY 侧（UEFI `XusbPrepare`/`tegra210b01_xusb_firmware`）的问题？

### 4.6 候选修复方向

- **B1**：在 `switchbattery` 的 WinX `bm92_dock` 路径中，**在 DP/HPD 完成（DockPhase 接近 Ready）后再发一次 HubOn**，或在 `DockHubReady=0` 时重试 HubOn；加 trace `HubOnAttempt/HubOnAck/old_hub`。
- **B2**：检查 `SwBatDpAltCheck` 是否在 Sink 路径仍被调用；如果会，禁用它（WinX `SwDockTick` 已负责），避免重复/提前 HubOn。
- **B3**：若协议层无解，查 xHCI/port power/dock hub 供电；对比 1.0.0.19 的源码/二进制（`F:\switch-woa\backup\...`）与 1.0.0.20 的 diff，定位回归点。
- **B4**：抓取 UEFI `XusbPrepare` 日志/状态（`XHC0`/`XFW0`、`\tegra210b01_xusb_firmware` 是否存在/大小）；确认不是 USB 主机/固件侧。

---

## 5. 附带：直插 U盘（OTG）为什么没通（不是 dock 问题，但相关）

- 之前用户确认“U盘直插 Switch USB-C 曾经读写成功”；当前直插不识别。
- `swbatt` 的 USB port power（BM92T + BQ24193、PX3/PK5）是早期实现；现在 `swbatt` 是 I2C1-off（I2C1 交给 switchbattery），日志 `BM92T or charger read FAILED, port power not used`。
- `switchbattery` 里仍保留 host OTG 路径（`SwBatUsbcPoll` → `HostSeen` → `SwBatSetBqMode(BQ_MODE_OTG)`）；1.0.0.21 加入 `SwBatUsbPortInit`（PX3/PK5/BM92T source 配置），但 `PD_CONFIG1` 的 `SPDSRC` 位写不进去（`UsbPortSrcStatus=0xc0e0`）；1.0.0.23 改为 best-effort；1.0.0.24 加了 `DbgStage` 用于定位 `SwBatUsbcStart` 之前是否被阻塞（pending，未验证）。
- 直插时实测：`UsbcState=0`、`UsbcBqReg01=0x10`、`UsbcStatus1=0x4580`、`UsbcStatus2=0`、`DockHpd=0`。如需要，另开 OTG 问题单，不与 dock 混在一起。

---

## 6. 部署/调试踩坑记录

- **KMD 是早期加载**：`PendingFileRenameOperations` 只更新磁盘文件，当前启动仍加载旧 KMD；需离线换卡，或 pending 后重启、再 `pnputil /restart-device ACPI\SWOA0F01\0` 重载 GPU（注意：GPU 重启后 switchbattery 的 DP 回调对象会失配，`DockDpUp` 变 0；build37 用 `Flags=3` 绕过）。
- **pending 目标文件必须不存在**：`PendingFileRenameOperations` 中 `.old4` 若已存在，第一组改名会失败，整组不执行；应使用不存在的唯一名（`.old6/.old7` 等）或先移走旧文件。
- **`switchbattery` 是 PnP 驱动**：`sc stop` 返回 1052；`pnputil /restart-device ACPI\SWOA0301` 曾挂起；离线换卡最稳。
- **xHCI 重启**（`ACPI\PNP0D10`）可能挂起；不要把它当作可靠恢复手段。
- **底座不能热插拔**：重插后 LED 灭、状态残留；必须重启。
- **SSH 在 session 0**：`DisplaySwitch`/`SetDisplayConfig`/`SendKeys` 必须在 console session 1 通过计划任务（`LogonType Interactive`）跑；即使如此本次也未触发 KMD 的 target1。
- **面板切换禁止在 `open_port`/`d->Gate` 内**：build28/29 曾在 `open_port` 里调用 `TgGpuPanelSetTargetActive(FALSE)`，导致 `VIDEO_SCHEDULER_INTERNAL_ERROR` BSOD；已回退 build27 后稳定。
- **SSH 常用**：

```powershell
$key='C:\Users\<pc-user>\.ssh\<ssh-key>'
$args=@('-i',$key,'-o','StrictHostKeyChecking=no','-o','UserKnownHostsFile=C:\Users\<pc-user>\.ssh\<known-hosts>','-o','ConnectTimeout=25','-o','BatchMode=yes','<switch-user>@<switch-ip>')
& ssh.exe @args 'cmd /c "chcp 65001>nul & reg query HKLM\System\CurrentControlSet\Services\tegragpurender\Parameters"'
& ssh.exe @args 'cmd /c "chcp 65001>nul & reg query HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters"'
& ssh.exe @args 'cmd /c "chcp 65001>nul & pnputil /enum-devices /class USB & pnputil /enum-devices /class Monitor & pnputil /enum-devices /class DiskDrive"'
```

---

## 7. 关键文件与备份

- KMD 源码：`F:\switch-woa\repos\mesa-switch-woa\tegra-x1-wddm\windows\dock.c`、`panel.c`、`panel_vidpn.c`、`dock_modes.c`；分支 `build25-dock`。
- KMD 构建：`F:\switch-woa\build-kmd242.ps1`（build37 使用 `build-kmd242.ps1`；输出 `F:\switch-woa\build\kmd-dock-37\kit\tegragpurender\tegragpurender.sys`）。
- KMD 运行文件：`C:\Windows\System32\drivers\tegragpurender_v232.sys`。
- `switchbattery` 源码：`F:\switch-woa\build\switchbatt-test\switchbattery.c`、`bm92_dock.h`。
- `switchbattery` 构建/签名：见历史命令；产物 `F:\switch-woa\build\switchbatt-test\switchbattery.sys`。
- `switchbattery` 版本：
  - 1.0.0.18 `42AE1607...`（49,056 B）——PC 备份 `F:\switch-woa\backup\switchbattery-42AE-20261217.sys`（即 `switchbattery-0179-1.0.0.20.sys` 那个文件名实际内容也是 42AE，文件名有误导）。
  - 1.0.0.20 `0179F076...`（49,056 B）——卡上曾作为 `.old4` 保留；PC 侧未单独留 0179 备份。
  - 1.0.0.21 `2F2D8A0D...`（51,616 B）。
  - 1.0.0.23 `4ACAEA78...`（52,128 B，当前运行）。
  - 1.0.0.24 `0D6249B4...`（54,176 B，pending）。
- `swbatt`：`F:\switch-woa\build\swbatt-noi2c1\swbatt.c`、`swbatt_f.sys`；备份 `swbatt_f-5F50-v4-20261217.sys`。
- 早期 KMD 备份：`F:\switch-woa\backup\tegragpurender_v226-build29-or-bad-20261217.sys`（build29，曾 BSOD）；build25/26/27/28/30/33/37 在 `F:\switch-woa\build\kmd-dock-*`。
- 卡备份：`F:\switch-woa\backup\card-20261217-0510`（视当时内容）。
- 上游：`F:\switch-woa\repos\winx`（c029710、11f0045）；`F:\switch-woa\repos\windows-switch`（usb-win11only.patch、README USB 节）；`F:\switch-woa\repos\mesa-switch-woa`（upstream/main 无 dock）。
- 其他相关笔记：`F:\switch-woa\docs\底座DP_技术参考.md`；`F:\switch-woa\docs\...` 历史报告；`F:\switch-woa\build\drv-up1205\...`（HDH-001 TegraXusb/switchbattery 1.0.0.7 port power 参考）。

---

## 8. 给审查者的问题（可直接复制）

1. WDDM 热插拔语义：当 `DxgkCbIndicateChildStatus(connected)` 成功、monitor Started、`TgGpuDockModes=3`、`recommend_monitor_modes` 已添加 720p/1080p 两个模式，但 `DxgkDdiRecommendFunctionalVidPn` 直接返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN` 时，Windows 是否可能保留旧拓扑（仅集成 target0）而不把 target1 加入可用显示？`RecommendFunctionalVidPn` 返回 NO 在 WDDM 1.2+/Windows 11 的准确语义是什么？
2. 若要使 Win+P/显示切换看到 target1，KMD 侧最小、正确的修改是什么：实现 `RecommendFunctionalVidPn` 推荐 external target（请给 `DXGK_VIDPN_INTERFACE` 调用骨架），还是修 `is_supported`/`enumerate_modes` 的某个判定，或 KMD 在 dock connected 时隐藏集成/上报 disconnected（风险）？
3. 基于上面的 `DockSetTarget*`/`DockConnected`/`DockModes`/`DockNotified` 证据，如何判断 OS 是否把 target1 纳入拓扑？`QueryDisplayConfig`/`D3DKMDT` 侧应看哪些字段？
4. dock hub：HubOn 已被 ack（`DockHubReady=1`，且与 WinX 上游 `11f0045` 的 `bm92_dock.h` HubOn/SwDockHub 完全一致，仅 Aula lanes 2 vs 4），但 `VID_057E&PID_200C` Disconnected、`USB\VID_0000&PID_0002` Problem 43；`DockHubReady` 的语义（`hub_ready=!old_hub`）是否足以说明 HubOn 实际成功？HubOn 应在 DP 配置前还是后发、是否需要重发？`switchbattery` 的旧 `SwBatDpAltCheck`（Sink 路径）与 WinX `SwDockTick` 是否在争抢/提前发 HubOn？
5. 为什么 1.0.0.19 时期曾有一次 `Generic USB Hub Started`，而 1.0.0.20 之后始终 Problem 43？1.0.0.20 的 `SwBatDpSetUp(TRUE)` 每 500ms 重发 + 移除 Sink 旧 `BM_DP_STATUS` 通知是否可能间接改变 HubOn/DP 时序？若只回退 `SwitchBattery` 到 1.0.0.19（保留 KMD build37），是否值得作为 A/B 定位？
6. UEFI/USB 主机侧：`usb-win11only` 已应用、`XHC0` Started、`XFW0` Problem 28（README 称正常），`\tegra210b01_xusb_firmware` 已放 FAT 根；是否还有需要检查的 XUSB/USB2 PHY/port power 项会导致 dock hub Problem 43？

---

## 9. 当前现场快照（最后一次查询，直插 U盘、无底座）

```
switchbattery.sys = 4ACAEA78... (1.0.0.23)
UsbcState=0, UsbcStartState=0, UsbcBqReg01=0x10
UsbcStatus1=0x4580, UsbcStatus2=0
UsbPortPmicStatus=0, UsbPortSrcStatus=0xc0e0
DockPhase=10, DockConfigured=1, DockHubReady=1 (stale)
DockHpd=0, DockDpUp=0 (dock unplugged)
monitor: PHLC39E Disconnected, Integrated Started
USB: VID_057E Generic USB Hub Disconnected; USB\VID_0000&PID_0002 Disconnected/Problem 43 历史
pending: switchbattery 1.0.0.24 (new8 -> sys)，尚未重启验证
```

> 注：底座相关证据来自此前几次**底座在场**的启动（`DockHpd=1`、PHLC39E Started、KMD 参数完整）。如果要重新抓取，请插回底座、确保 AC/HDMI、**重启**（不要热插拔），然后重新读取上述两个 Parameters 键和 USB/Monitor 枚举。
