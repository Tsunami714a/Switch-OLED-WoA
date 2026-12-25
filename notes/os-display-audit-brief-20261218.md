# Switch OLED WoA — 外屏/Dock/PD/I2C 代码审计任务书（给外部审查）

> **状态更正（2026-12-26 复核）**：任务书里“底座 USB 热插拔不工作 / 不要热插拔”等是 2026-12-18 当时的安全约束；后续底座 USB hub（键鼠/U盘）与直插 USB-C OTG 均已按用户实机确认可用。下文仅作历史审计任务书，当前以 [`STATUS.md`](../STATUS.md) 为准。

> 本文件是 2026-12-18 的任务书（历史）；当前显示状态见 `notes/os-display-39.30-20261219.md`、`STATUS.md`。

- 生成时间：2026-12-18 16:30（Asia/Shanghai）
- 目标机器：Nintendo Switch OLED（Aula，Tegra X1/GM20B，WoA ARM64，Windows 11 22631）
- 目的：请外部审查 **做源码级审计**，找出“外接显示器（dock DP→HDMI/DP）无法被 Windows 枚举/提交”的最后根因，并审计本轮 KMD/switchbattery/swbatt 改动是否有错、给可执行补丁。
- 约束：**只读审计、给分析与补丁建议，不要部署、不要重启设备、不要 push**；不要把凭据写入报告（SSH/VPS 凭据不在本文件）。
- 附：此前已有三轮 审计（见 §9），本轮是在它们结论基础上的最新现场；请同时**审这些结论本身**，有错请直接指出。

---

## 1. 一页摘要（当前状态）

**目标**：Switch 插底座（USB-C DP Alt）→ 外接显示器；内屏正常；底座的 USB hub 已工作（`DockHubReady=1`）。外屏始终没有被 Windows 枚举/提交。

**当前部署（2026-12-18 16:20 写入 C:）**
| 组件 | 版本/哈希 | 大小 | 状态 |
|---|---|---|---|
| KMD `tegrapurender_v232.sys` | **39.16** `006083D4D2966141...`（完整 SHA 见 §8） | 448,928 B | **已上机验证（16:34）**：boot/dock/关系正常；OS 仍不枚举/不提交 target1（见下方“39.16 最终实测”） |
| switchbattery `switchbattery.sys` | **1.0.0.29** `CE7E70D4CDA27C48...` | 62,368 B | 已上机验证：I2C1 恢复 |
| swbatt `swbatt_f.sys` | **v6** `F09CC2179870C613...` | 38,816 B | 已上机验证：`PdRead` 已关，I2C1 恢复 |
| 注册表 | `PdPoll=1`、`PdReset=0`、`DpAlt=1`、`QChildOptimistic=0` | — | 生效前提（下次启动读取） |
| 备份 | `.bak` / `.b39xx` 文件在 `C:\Windows\System32\drivers\` | — | 39.15/39.14/39.11 均可回滚 |

**39.16 最终实测（2026-12-18 16:34，`BootId=87`，HPD=1）**
```
KmdBuild=3916; StartDockWaitMs=62; StartDockWaitResult=0; DockChildren=2; DockOnline=1; DockOpenStage=9
DockHpd=1; DockHpdProbed=1; DockDpUp=1; DockOpenStatus=0; DockConnected=1; DockModes=3; DockEdidResult=0; DockModeFallback=0; Poll=240
QChildRelationsCount=2; QChildRelationsDock=1; QChildRelationsWake=1; QChildUid1=1
QDevDescUid=1; RecModesTarget=1; ChildIndicated=3; ChildIndicatedCount=3; ConnectIndicated=1
QChildStatusCalls=0xDEAD; QChildStatusEarly=0xDEAD; QChildStatusConnected=0xDEAD; QChildStatusTgDock=0xDEAD
IsSupVidPnPaths=2; IsSupVidPnResult=1; IsSupVidPnReason=0; IsSupExtCount=57; IsSupExtResult1=1; IsSupExtStatus=0
EnumCount=10; EnumPaths=1; EnumPathsMax=1; EnumTarget=0; EnumTarget1=0xFFFFFFFF; EnumSawTarget1=0; EnumSawExternal=0
SetTargetSeen=1; SetTimingsSeen=1; ValidateSeen=0xDEAD; CommitSeen=0xDEAD; SetTimingsPathCount=1; ActiveTarget=0; set_timings=0; commit=0xDEAD
DockSetTargetExternal=0; DockSelected=0; LinkTrained=0
```
解读：`AlwaysConnected` 后 OS 不再调 `QueryChildStatus`（`Calls/Early/Connected/TgDock` 全 0xDEAD）；OS 反复用 external 2-path 问 `IsSupportedVidPn`（`IsSupExtCount=57`、`IsSupExtResult1=1`），但**从未把 target1 放进 `EnumCofunc` 的 VidPn**（`EnumSawTarget1=0`、`EnumPathsMax=1`），也未调用 `ValidateCommit`/`SetTimings`（`ValidateSeen/CommitSeen=0xDEAD`；`SetTargetSeen/SetTimingsSeen=1` 是内屏 target0 的调用，`SetTimingsActiveTarget=0`）。**按约定停止继续堆 KMD 版本**；外部审查 重点审计“OS 为什么不把 target1 放进 Enum/Commit”，以及 OS 侧/CCD/`IsSupExtSrc=2` 的影响。当前 C: 保持 39.16（内部显示正常、I2C 正常）；需要更保守可回滚到 39.15（`.b3915`）或 39.14（`.b3914`）。

**已经确认解决**
1. **I2C1**：39.10 前 boot 约 98s 后 I2C1 进入不可恢复超时（tegra210i2c `Timeouts` ~35/s、gauge/charger/PD 全 `0xC00000B5`）。换 SB 1.0.0.29 + swbatt v6（关闭 `PdRead`/`PdReadBytes` 对 I2C1 的直接操作）后：`Timeouts=34928` 12 秒不增、`GaugeTick` 前进、`LastGaugeError/LastChargerError=0`、`PdFailures=0`、`Cap=99`。**I2C1 修复属实**，且 hekate/大气层能读电池/PD，排除了硬件/接触问题。
2. **KMD 加载路径错误**：39.1–39.3 曾把修复写到 `tegrapurender_v232.sys`（无 g），而服务实际加载 `tegragpurender_v232.sys`（有 g），导致三版修复从未上机；39.3 后已纠正。
3. **旋转/分辨率锁死**：KMD `update_path_support()` 原来在当前 rotation 为固定值时跳过写 `RotationSupport`，Windows 设置里旋转/分辨率全灰；39.6 起 internal 无条件上报 `{Identity, Rotate90, Rotate180, Rotate270}`（`RotSupport=15`），横屏与设置均正常。
4. **KMD dock 死锁**：39.4 F13.4 门控在“首次 HPD 低、之后 HPD 升高、无中断”时永不重读 HPD；FailedEpoch 在无 DpUp 时 discover 失败一次就永久卡住。39.10 起修复（K1/K2）；39.11 起 `DockPollCount` 持续增长（`200→1160`）、`DockKmdEpoch=2`。
5. **共享 source0 / F12**：39.7/39.9/39.11 接受 external-only 的 2-path（source0→target0 internal + source0→target1 external），`IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`IsSupExtStatus=0`；39.10 的 K7 硬拒已撤回。
6. **HPD 无关/显示器自动休眠**：显示器无信号会自动关（HPD 变低），不能要求用户保持常亮。39.14 起 dock 在线判定改为 `DockProvider && RailClaimed / DpUp / BatteryReply` 等，HPD/EDID 失败不中止，`DockModeFallback=1`、`DockConnected=1`、`DockModes=3`（720p/1080p 兜底）。
7. **child status**：39.14 起 `QChildStatusConnected=1`；39.15 StartDevice 有界等待（~78ms）后 `QChildRelationsDock=1`、`QChildRelationsCount=2`、`QChildUid1=1`、`QChildRelationsWake=1`；OS 已调用 target1 的 `QueryDeviceDescriptor`（`QDevDescUid=1`）和 `RecommendMonitorModes`（`RecModesTarget=1`），已知道 target1 存在。
8. **39.16**：在 dock 在线时把 target1 的 `HpdAwareness` 改为 `HpdAwarenessAlwaysConnected`，并加 `EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount/IsSupExtCount/CommitSeen/SetTimingsSeen/SetTargetSeen` 等持久化 trace；**尚未开机验证**。

**唯一剩余阻塞（需要重点审计）**
- 即使 `QChildStatusConnected=1`、`QDevDescUid=1`、`RecModesTarget=1`、`IsSupVidPnPaths=2/Result=1`，Windows **仍不枚举/不提交外部 target1**：
  - 39.15 实测：`EnumCofunc=1`、`EnumPaths=1`、`EnumTarget=0`、`EnumTarget1=0xFFFFFFFF`；`SetTimingsPathCount=1`、`set_timings=0`、`commit=0xDEAD`、`ValidateResult=0xDEAD`、`DockSetTargetExternal=0`、`DockSelected=0`、`LinkTrained=0`。
  - `SetDisplayConfig(SDC_TOPOLOGY_EXTERNAL|SDC_APPLY)` rc=0 但无提交；`DisplaySwitch.exe /external` 无效果；Win+P 注入有时弹不出菜单（不可靠）。
  - 39.15 `IsSupExtSrc=2`（source Unsupported：source0 被内屏 native 占用）、`IsSupExtTgt=0`（unpinned）、`IsSupExtSrcPinned=1`、`IsSupExtTgtPinned=0`；`IsSupExtStatus=0`、`IsSupVidPnResult=1`。
  - 39.16 的 `EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount` 就是为了判定“OS 是否**曾经**给 target1 调过 `EnumCofunc`”，还是 OS 根本没把 target1 收入可枚举 target。

---

## 2. 系统与目标

- 硬件：Switch OLED（Aula），Tegra X1，4GB，OLED 720×1280 内屏（横屏 90°）。
- 系统：Windows 11 22631 ARM64，WoA；KMD 为 WDDM 显示驱动 `tegragpurender_v232.sys`（服务 `tegragpurender`），另有 `switchbattery.sys`（1.0.0.29）、`swbatt_f.sys`（v6，boot-start）、`tegra210i2c.sys`、`tegra210gpio.sys` 等。
- 底座：Switch OLED dock（Aula，4-lane DP Alt），USB hub + PD；外接显示器（PHLC39E，24E2G2200，HDMI/DP）。
- 目标：内屏正常；插 dock + 外接显示器时 Windows 出现第二个显示目标（target1），可切换“仅第二屏幕”，视频输出到外屏。显示器无信号会自动休眠（HPD 低），这是正常行为，**方案不得要求显示器常亮/提前开**。
- 已知怪癖：
  - 底座 USB 热插拔不工作；**不要热插拔底座**；I2C1 很脆弱；**不要 `pnputil /restart-device ACPI\SWOA0201\1`**（曾卡 >70s，之后 HPD 丢失）。
  - 显示器关闭/休眠后 boot，HPD 为低；旧 KMD（39.9 等）会在 `open_port` 返回 `0xC00000B5` 并让线程/门控卡死。
  - 电池曾低至 6–7%，gauge 读不到时不会自动低电关机；实验前应先充电（现约 96–100%）。

---

## 3. 关键文件与材料

### 3.1 本机路径（PC，`F:\switch-woa\`）
| 内容 | 路径 |
|---|---|
| 最新 KMD 产物 | `build\kmd-dock-39.16\kit\tegragpurender\tegragpurender.sys` |
| KMD 补丁（39.14/39.15/39.16） | `patches\dock-kmd-build39.14.patch`、`39.15`、`39.16` |
| KMD 当前源码（publish 快照） | `publish\Switch-OLED-WoA\src\mesa-switch-woa\tegra-x1-wddm\windows\`（`panel.c`、`panel_vidpn.c`、`dock.c`、`render_miniport.c`、`adapter.c`、`trace_compat.c` 等） |
| 39.10 基线源码副本 | `repos\mesa-switch-woa-b3910\tegra-x1-wddm\windows\`（39.16 从该基线继续改） |
| SB 1.0.0.29 源码/产物 | `build\switchbatt-29-pkg\switchbattery.c`、`switchbattery.sys`、`bm92_dock.h`、`switchbattery.inf` |
| SB 补丁/构建脚本 | `build\patch-sb29.py`、`build\build-sb29.ps1` |
| swbatt v6 源码/产物 | `build\swbatt-v6\swbatt.c`、`swbatt_f.sys`；`build\patch-swbatt-v6.py`、`build\build-swbatt-v6.ps1` |
| 审计报告 3 份 | `notes\dock-status-20261217.md`（最新 PD/I2C 专项，66KB）、`notes\dock-usb-findings.md`（USB 热插拔）、`notes\dock-audit-20261218.md`（AUDIT2 F1–F14） |
| 审计 结论摘要 | `notes\dock-status-20261217.md`、`notes\dock-usb-findings.md` |
| 现状/状态 | `HANDOFF-20261218.md`、`notes\fix-kmd-dock.md`（39.x 记录，含 §18–§23） |
| 只读采集脚本（Switch 上） | `build\check3910.ps1`、`build\look-i2c.ps1`、`build\look-events.ps1` |
| 本机热替换脚本 | `build\hotfix5..9-20261218.ps1`（分别对应 39.12–39.16） |
| 采样 | `notes\bat-39.9-20261218.txt`、`notes\bat-current-2125.txt`、`notes\check3910` 输出等 |

### 3.2 运行中的机器（如需现场只读采集；不要改）
- Switch：SSH `<switch-user>@<switch-ip>`（PC 热点网关 `<host-gateway>`）；**凭据不写入本文件**，由用户/操作者提供。
- 注册表键：
  - KMD：`HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters`
  - SB：`HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters`
  - I2C：`HKLM\SYSTEM\CurrentControlSet\Services\tegra210i2c\Parameters`
- `C:\swagent\bat.txt`（swbatt 采样，含 `usb:`、`gauge`、`rail` 等；注意 §6 的“证据纠偏”）。

---

## 4. 版本时间线（含失败与纠偏）

| 版本 | 主要改动/事件 | 结果/教训 |
|---|---|---|
| 39.0–39.3 | F1 F2 F3 F8 F9 F13 F14、canary；**写到错误文件名** | 从未上机；39.3 才纠正到 `tegragpurender_v232.sys`（有 g） |
| 39.4 | F12 多路径 IsSupported/Enum/ValidateCommit；HPD 感知门控（F13.4）；fill_timing_result；change-only；`fill` | 加载正确；HPD 低时 open_port 0xB5 首次出现；Win+P 菜单曾有选项 |
| 39.5 | source1→target1 修复 | 未上机/被 39.6 合并 |
| 39.6 | `RotationSupport` 无条件 internal 上报（`RotSupport=15`） | 横屏/旋转锁死解决；但 F12 `validate_external` 仍 Reason=5 |
| 39.7 | 共享 source0 external 校验放宽 | **`IsSupVidPnPaths=2/IsSupVidPnResult=1`**；child 早查询 `Connected=0` 未解 |
| 39.8 | child 两次 notify / Notified 清理 | 启动异常（后来确认 I2C/PD 异常；当时被当作回归）；已回滚 |
| 39.9 | 早查询 NOT_READY + poll 二次指示 | 同 I2C 异常；线程/rail 失败；已回滚 |
| 39.10 | K1/K2 死锁修复、K8、DockPollCount/DockGate；**K7 硬拒 count==2** | 线程活了，但 `Reason=10` 拒绝 external 2-path；I2C 仍坏 |
| T3（SB29+swbatt v6） | swbatt 关闭 `PdRead/PdReadBytes`；SB 1.0.0.29（读失败不切角色、`PdReset` 默认关等，见 §7.3） | **I2C1 恢复、dock 线程/发现健康**；`IsSupResult=1`（39.11） |
| 39.11 | 去掉 K7；安全二次指示（无 NOT_READY） | `QChildStatusConnected` 仍 0；OS 只查了一次早状态 |
| 39.12 | 早查询 NOT_READY + `QChildOptimistic` + `QChildStatusCalls` | 配置值被 reset/trace 自写为 1，NOT_READY 从未执行；optimistic 早 true 也被 OS 缓存 |
| 39.13 | 配置/trace 分离、移出 reset；`QChildRelationsWake` 唤醒 poll | `QChildOptActive=0`、NOT_READY 生效；但 boot 时 HPD 低/open_port 0xB5，dock 没起 |
| 39.14 | HPD 无关在线、EDID 失败兜底 `DockModeFallback=1/Modes=3`、`open_port` 阶段 trace、DP_ENABLE 失败忽略 | **`QChildStatusConnected=1`**；但 `QueryChildRelations` 在 dock 连上之前（`RelationsDock=0`），OS 不枚举 |
| 39.15 | StartDevice 等待 dock 在线（3000ms/50ms/PASSIVE） | `WaitMs=78`、`WaitResult=0`、`RelationsDock=1`；OS 查了 target1 descriptor/RecModes；但仍 `EnumPaths=1`、不提交 |
| 39.16 | dock 在线时 target1 `HpdAwarenessAlwaysConnected`；持久化枚举/提交 trace | **写入 C:，未开机验证** |

**重要纠偏（不要被旧结论误导）**
- 39.8/39.9 的“启动异常”**不是** child 状态机回归，根因是 I2C1/PD 侧；39.10/39.11 在 I2C 恢复后可正常启动。
- `bat.txt` 的 `usb: BM92T or charger read FAILED`、`gauge=FAIL` **不能单独证明 I2C1 坏**：swbatt 的 `Transfer()` 已固定返回 FALSE；`UsbStart` 曾在 `ChgRead` 前做 4 次直写 I2C1 的 `PdRead`（BootStart，早于 demand-start 的 tegra210i2c）。`rail lost=0xE` 是 swbatt 16 槽 rail 事件环形缓冲的溢出计数，不是掉电；旧 rail 行会被覆盖。
- SB 的 `DockPhase=10`、`DockConfigured=1`、`DpAltUp=1`、`UsbcStart*` 等是**粘滞值**（不做启动清零），不能当本次启动状态；要看 `FirstReadStatus`、`LastGaugeTick`、`TimerRuns`、`PdFailures`、`I2C_C000_Timeouts` 实时变化。
- `DockHpdGate` trace 曾记录 `d->DockHpd` 而不是门控 `gate`（39.10 后已加 `DockGate`/`DockHpdLatched` 区分）。
- `DockHpdValue=368 (0x170)` 是 PCC1 pinmux 配置，不是 HPD 电平；真实 HPD 在 DPAUX `AUX_STATUS` bit28 / GPIO IN `0x6000D730` bit1。
- `commit_vidpn=0xDEAD` 本身可能是正常（成功走 `set_timings` 路径时不必 commit）；成功判据应看 `SetTimingsPathCount=2`、`DockSetTargetExternal=1`、`DockSelected=1`、`LinkTrained=1`。

---

## 5. 已确认的代码/行为与 39.15 现场数值

### 5.1 39.15 现场（已验证）
```
KmdBuild=3915; StartDockWaitMs=78; StartDockWaitResult=0; WaitOnline=1; WaitConnected=1
DockOnline=1; DockOpenStage=9; DockHpd=1; DockHpdProbed=1; DockDpUp=1; DockOpenStatus=0
DockConnected=1; DockModes=3; DockEdidResult=0; DockModeFallback=0; DockPollCount=200
QChildRelationsCount=2; QChildRelationsDock=1; QChildRelationsWake=1; QChildRelationsCalls=0; QChildUid1=1
QChildStatusCalls=1; QChildUid=1; QChildStatusEarly=0; QChildStatusTgDock=1;
QChildStatusConnected=1; QChildStatusReturnStatus=0; ChildIndicated=3; ChildIndicatedCount=3; ConnectIndicated=1
QDevDesc=1; QDevDescUid=1; RecModes=1; RecModesTarget=1
IsSupVidPnPaths=2; IsSupVidPnResult=1; IsSupVidPnReason=0; IsSupExt=1; IsSupExtStatus=0;
IsSupExtMask=3; IsSupExtSrc=2; IsSupExtSrcPinned=1; IsSupExtTgt=0; IsSupExtTgtPinned=0
EnumCofunc=1; EnumPaths=1; EnumTarget=0; EnumTarget1=0xFFFFFFFF
SetTimingsPathCount=1; SetTimingsActiveTarget=0; set_timings=0; commit_vidpn=0xDEAD; ValidateResult=0xDEAD
DockSetTargetExternal=0; DockSelected=0; DockLinkTrained=0
```
`SetDisplayConfig(0x88)` → rc=0，但无提交；`DisplaySwitch /external` 无效果；Win+P 注入不可靠（39.4 曾弹出空白/选项，39.15 一次没弹出）。

### 5.2 39.16 实测（已验证）
- 见 §1“39.16 最终实测”：`StartDockWaitResult=0`、`RelationsDock=1`、`QDevDescUid=1`、`RecModesTarget=1`、`IsSupExtCount=57`、`IsSupExtResult1=1`；但 **`EnumSawTarget1=0`、`EnumSawExternal=0`、`EnumPathsMax=1`、`EnumCount=10`、`EnumTarget=0`、`EnumTarget1=0xFFFFFFFF`**；`ValidateSeen/CommitSeen=0xDEAD`；`SetTimingsSeen=1`/`SetTargetSeen=1` 来自内屏 target0。
- **`EnumSawTarget1=0` 的语义**：`enumerate_modes` 只有在 OS 传入的 VidPn 的 paths 里出现 target1（`TgGpuDockTarget` 命中）时才置 `EnumSawTarget1/EnumSawExternal`；本次 10 次 `EnumCofunc` 全是 count=1 的内屏路径，OS **从未把 target1 带进 Enum/Commit**。`IsSup` 却被 external 2-path 问了 57 次并接受——即 KMD 的 `IsSupportedVidPn` 已是 1，卡点在 OS/CCD 是否把 target1 作为可枚举/可提交目标。
- `AlwaysConnected` 的副作用：OS 不再调 `QueryChildStatus`（`Calls=0xDEAD`）；若外部审查 认为需要 child-status 指示来驱动枚举，则 39.16 的 AlwaysConnected 反而绕过了该触发，建议对照 39.15（Interruptible，`Calls=1/Connected=1`，同样 `EnumSawTarget1=0`）。
- **`EnumSawTarget1=0` 的判读边界**：该 flag 在 `enumerate_modes` 里 `acquire_all_paths` 成功且 paths 中出现 target1 后才置 1；若 OS 以含 target1 但 `acquire_all_paths` 失败（如 >2 paths/重复 target）的 VidPn 调 `EnumCofunc`，`EnumPaths=0`、`EnumPathsMax` 不增、`EnumSawTarget1` 仍为 0，但 `EnumCount` 会 +1。39.16 只有 `EnumCount=10`/`EnumPathsMax=1`，尚不能 100% 排除“OS 调过 target1 但 Enum 早失败”。建议审计时补 `EnumFailCount`/`EnumResultLast`/`EnumCountByPaths`，或直接抓 `DxgkDdiEnumVidPnCofuncModality` 入参（pivot/target/path 数）。不过结合 `IsSupExtCount=57`、`QDevDescUid=1`、`RecModesTarget=1`、`EnumTarget=0`，更可能是 OS 未把 target1 放进 Enum。

### 5.3 建议修复路线（按成功率/成本排序）
1. **先做 OS 侧显式提交（不改 KMD，最快验证）**：在 console session 用 `QueryDisplayConfig(QDC_ALL_PATHS)` 列出 OS 是否已有 target1；若有，构造显式的 source→target1 路径，用 `SetDisplayConfig(..., SDC_USE_SUPPLIED_DISPLAY_CONFIG|SDC_APPLY)` 强制提交（绕开 `SDC_TOPOLOGY_EXTERNAL` 的 no-op）。若成功，可包装成启动/热键工具，或让 KMD 自动触发。
2. **若 OS 的 QueryDisplayConfig 根本没有 target1**：改 KMD 的子目标/源映射：
   - 让 external 使用**独立 source1**（当前 `IsSupExtSrc=2`=共享 source0 的 internal native；参考 39.5 已实现 source1→target1 的路径，但 OS 39.15 提交的是 source0）；在 `is_supported/enumerate/commit/set_timings` 中让 external-only 优先/要求 source1，并确保 `EnumCofunc` 能枚举 source1；
   - 回到 `HpdAwarenessInterruptible`（39.15 形态，child status=1）并保留 39.15 的 Wait/Relations；`AlwaysConnected` 会让 OS 不再查 child status，可能反而少了一个枚举触发；
   - 必要时**延迟 `*children=2`** 到 dock 在线/EDID 后（39.15 已 Wait；仍 EnumSaw=0 时可试 count=1→后续再报 2 的策略，注意 OS buffer）；
   - 核对 target1 `ChildCapabilities`（HPD/InterfaceTechnology/MonitorOrientation）、`ChildUid`/`AcpiUid`、`QueryChildRelations` 顺序、`QueryDeviceDescriptor`/`RecModes` 是否满足 CCD 对 external target 的要求。
3. **兜底（不依赖 OS 提交）**：KMD 在 dock 在线时自行训练 DP 链路并输出固定 720p/1080p（镜像/内屏扫描），显示器收到信号即唤醒；工程量大、与 OS 显示配置冲突需评估，但可绕过“OS 不枚举 target1”。

### 5.3 关键源码函数（39.14–39.16）
- `panel_vidpn.c`：`is_supported`、`enumerate_modes`、`validate_commit`、`commit_vidpn_impl`、`set_timings_impl`、`validate_external_modes`、`validate_internal_modes`、`supported_path`、`update_path_support`、`TgGpuDockSetTarget`。
  - 39.7/39.11：接受 external+internal 共享 source0 的 2-path；`validate_external_modes` 以 target 为中心，source Native/Unsupported/Unpinned 放行；`IsSupExtSrc=2`（source0 内屏 native）因此出现，`IsSupExtStatus=0`。
  - `set_timings_impl` 拒绝 >1 个 active path；external-only 只有 1 active（应允许）；internal-only / external-only / 2-path 的 pivot 需核对。
  - `enumerate_modes` 用 `acquire_all_paths`；`QDevDescUid=1`/`RecModesTarget=1` 已证明 OS 调过 target1 的 descriptor 与 RecModes。
- `panel.c`：`query_children`（count = `Dock.Reported && dock_ready ? 2 : 1`；39.16 dock_ready 时 target1 `HpdAwarenessAlwaysConnected`）、`query_child_status`（UID 识别、`TgGpuDockConnected`、`QChildStatusEarly`、NOT_READY 仅真正离线；39.16 在线 Connected=1）、`query_device_descriptor`、`recommend_monitor_modes`。
- `render_miniport.c`：`start_device` wrapper 调 `TgGpuDockStart` 后**有界等待 3000ms/50ms**（PASSIVE，不持锁；`StartDockWait*`）；等待后 `*children` 2/1；`d.DxgkDdiStartDevice=start_device`；base `TgGpuDdiStartDevice` 先执行、不等待。
- `dock.c`：`TgGpuDockOnline`（39.14：`DockAvailable+Reported+ChildReported+Target 有效` 且 `DpUp`/`Provider&&RailClaimed`/BatteryReply Flags=3 任一）；`TgGpuDockModes` 无 EDID 在线→3；`TgGpuDockConnected=Modes!=0`；`open_port`（DP_QUERY/CLAIM/SHARED_READ/SMMU/DP_ENABLE/clock/AUX；39.14 HPD 失败/DP_ENABLE 失败不中止，`DockOpenStage` 1..9）；`discover` 失败且在线→`DockModeFallback=1`；`poll_port` open 失败在线不回退；`notify`/`notify_child`；`ConnectIndicated` 第二轮；`TgGpuDockSetTarget` external active 时先尝试 `open_port`，`DockSetTargetOpenStatus`；K1/K2/F13.4/FailedEpoch 修复。
- `trace_compat.c`：`write_named_raw`/`ZwSetValueKey`（39.3 起支持建缺失值）；`TgGpuResetTripwires`（reset 列表，`0xDEAD` sentinel）；39.13 起 `QChildOptimistic` 仅只读配置，trace 为 `QChildOptActive`（39.12 曾因同名被 reset 写 0xDEAD→读成 true→写回 1 的 bug）。
- `switchbattery.c`/`bm92_dock.h`（SB 1.0.0.29）：S1（读失败不切角色）、S3/S4/S5 等；`PdPoll`/`PdReset`；`AdoptInheritedDp`/`DockAdoptInherited`；`DockPhase`；`PdRead`；`Usbc*`。
- `swbatt.c`（v6）：`Transfer()` 固定 FALSE；`PdRead/PdReadBytes` 固定 FALSE（W1，不再直接动 I2C1 控制器）；`usb:`/`rail`/`gauge` 采样。

---

## 6. 需要外部审查 回答的问题（按优先级）

### A. 为什么 Windows 不枚举/不提交 target1（核心）
39.15 已满足：
- `QueryChildRelations`：count=2（`QChildRelationsCount=2`、`Uid1=1`、`RelationsDock=1`、`RelationsWake=1`）
- `QueryChildStatus(uid=1)`：`Connected=1`（`Calls=1`、`Early=0`、`TgDock=1`）
- OS 调用了 `QueryDeviceDescriptor(uid=1)`（`QDevDescUid=1`）和 `RecommendMonitorModes(target=1)`（`RecModesTarget=1`）
- `IsSupportedVidPn` 2-path：`IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`IsSupExtStatus=0`
- 但 `EnumPaths=1`、`EnumTarget=0`、`EnumTarget1=0xFFFFFFFF`；`SetTimingsPathCount=1`、`Validate/commit/SetTimings` 都未被调用；`SetDisplayConfig external` rc=0 不提交、`DisplaySwitch` 无效。

请回答：
1. 在 WDDM/dxgkrnl 侧，OS 在什么条件下才会为一个 **connected 的 external child** 调用 `DxgkDdiEnumVidPnCofuncModality`（target pivot）/提交 `SetTimingsFromVidPn`/`CommitVidPn`？是 `HpdAwarenessInterruptible` vs `AlwaysConnected`、`ChildUid`/`AcpiUid`、`QueryChildRelations` 的 count/排序、`ChildCapabilities`（`InterfaceTechnology`、`MonitorOrientationAwareness`）、`QueryChildDescriptor`/`RecModes` 的返回，还是 `DxgkCbIndicateChildStatus` 的时机/调用上下文？
2. `IsSupExtSrc=2`（source Unsupported：source0 被 internal native 占用）在 **commit/SetTimings** 时是否会挡住 OS？39.14/39.15 的 `validate_external_modes` 放行 source Unsupported，但 `commit_vidpn_impl`/`validate_commit` 是否要求 external source 为 Unpinned/Native、target pinned？`is_supported` 通过后 OS 是否还会因 source state 放弃？
3. `QueryChildRelations` 返回的 `children[1].ChildUid=1`、`AcpiUid`、`ChildCapabilities` 是否完全符合 WDDM 要求？39.16 的 `AlwaysConnected` 是否可能反而让 OS 不触发 `QueryChildStatus`/不枚举？`HpdAwarenessAlwaysConnected` 与 `HpdAwarenessInterruptible` 的差异与推荐。
4. 39.16 的 `EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount` 判读：若 `EnumSawTarget1=0`，问题在 OS 侧呈现/枚举触发；若 `=1`，问题在 KMD 枚举返回值或 OS 的 commit 流程。请给出下一步可执行诊断/修复（含是否要延迟 `*children=2`、在 `QueryChildRelations` 内直接 `IndicateChildStatus`、或改用 AlwaysConnected/重新通知）。
5. 为什么 `SetDisplayConfig(SDC_TOPOLOGY_EXTERNAL|SDC_APPLY)` 返回 0 却无任何 `SetTimings`/commit/Validate 调用？是 OS 认为没有可选外部 target、还是必须用 `SDC_USE_SUPPLIED_DISPLAY_CONFIG` 显式提交？`Win+P`/`DisplaySwitch` 与 `SetDisplayConfig` 的差异（若有）。
6. `QueryChildRelationsBytes=84` 与 `sizeof(DXGK_CHILD_DESCRIPTOR)`：84 是否确实对应 2 children + sentinel？OS 是否可能只记录 1 个 child？是否有 UID/Idx 对齐问题？

### B. 39.14/39.15/39.16 的 HPD 无关/兜底/等待设计是否安全
- `TgGpuDockOnline` 的判据（`DockAvailable+Reported+ChildReported+Target` 且 `DpUp`/`Provider&&RailClaimed`/BatteryReply Flags=3）是否足够/是否会在无底座/掌机时误报 target1？
- `TgGpuDockModes` 在 EDID 失败时兜底 3（720p/1080p）、`TgGpuDockDescriptor` 返回 NO_DESCRIPTOR、`RecModes` 使用兜底：OS 是否接受无 descriptor 的 external target？是否应合成 EDID / 固定 descriptor？
- `StartDevice` 3000ms 等待（PASSIVE、50ms 步进、`KeDelayExecutionThread`）：是否可能死锁（dock 线程持 Gate/锁等待 StartDevice？）、拖慢 boot、或与 PnP/电源转换竞争？上限/位置是否合理？
- 39.14 `open_port` 对 `DP_ENABLE=0xB5` 忽略并继续、HPD 读失败不 return：是否会导致 AUX/clock 未开却报 `DockOnline`/`DockConnected`，后续 `SetTarget` 失败（`DockSetTargetOpenStatus`）？兜底暴露与真正输出如何一致？
- 39.16 `HpdAwarenessAlwaysConnected` 与 hotplug/离线：offline boot 后热插 dock 时 OS relations buffer 可能仍 1 child（`BUFFER_TOO_SMALL`），这是否可接受/如何修？
- `QChildRelationsWake`/`KeSetEvent(&Dock.Wake)` 在 `QueryChildRelations` 内唤醒 poll：有无重入/竞态/资源释放问题？

### C. KMD 39.10–39.16 代码审查（找 bug/回归）
逐项审：
- K1/K2 死锁修复、F13.4 门控（`gate = up || DockHpd || !HpdProbed`）、FailedEpoch 修复：是否在 `up=0`、HPD 低/高、HPD 读失败、retire/request 时仍可能卡住？`HpdProbed` 语义（request 分支 vs poll）是否被 trace 误读？
- `DockOpenStage`、`open_port` 的 provider (`pmic`) 阶段：`DP_QUERY/CLAIM/SHARED_READ/SMMU/DP_ENABLE/clock/AUX` 各失败语义；`0xB5` 具体来源；39.14 忽略 `DP_ENABLE` 失败是否安全。
- `open_port` 在线兜底与 `DockOpenStatus`/`DockConnected`/`DockAuxReady`/`DockModeFallback` 的一致性；`TgGpuDockSetTarget` external 时 `open_port` 重试与 `DockSetTargetOpenStatus`。
- `IsSupExtSrc=2`、`validate_external_modes`/`validate_commit`/`commit_vidpn_impl`/`set_timings_impl` 对 shared source0、external-only 1 active、rotations/scaling 的处理；`EnumCofunc` 的 `EnumPivot`（SOURCE/TARGET/SCALING/ROTATION）。
- `QChildRelations` 的 `HpdAwarenessAlwaysConnected`（39.16）与 `QueryChildStatus`/`QChildStatus*`/`QChildRelationsDock`/`Wake`；`QChildOptimistic` 只读修复（39.13）后是否还有同名写入/重置。
- `TgGpuResetTripwires`/`write_named_raw`（`ZwSetValueKey`）的注册表写入/新增值/清零范围；`0xDEAD` sentinel 与新 trace 名冲突风险；`QChildOptimistic` 类 bug 是否还有。
- canary/KmdBuild/BootId；`StartDockWait*`；`KmdCanaryStartChildren/DockChildren` 在离线/超时路径是否正确。
- 39.16 持久化 trace（`EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount/IsSupExtCount/IsSupExtResult1/ValidateSeen/ValidateResultLast/CommitSeen/SetTimingsSeen/SetTargetSeen`）是否会被 reset/Init/内屏调用覆盖；数值语义。

### D. SB 1.0.0.29 + swbatt v6 审查
- swbatt v6：`PdRead`/`PdReadBytes` 固定 FALSE 是否影响 UEFI/Windows 启动路径、USB-PD/UsbStart、`bat.txt` 采样；`Transfer()` 固定 FALSE 的副作用；是否还有其它直接 I2C1 操作（`swbatt.c` 的 `PdRead`/寄存器写）。
- SB 29：S1（读失败不切角色）、S3（丢 alert）、S4（SYS_RESET）、S5；`PdPoll/PdReset` 默认；`AdoptInheritedDp/DockAdoptInherited`；`PdFailures/PdResetBlocked/Usbc*` 粘滞值；`DriverVersion` 参数仍显示 28（hash 已是 29）是否是 SB 未写/INF 未生效，影响？
- I2C1 恢复是否可能只是暂时（`Timeouts=34928` 稳定多久？长时间/多次 reboot 是否复发）；T2（PdPoll=0/PdReset=0）下仍坏，换 SB29/v6 后恢复的因果是否确凿？`tegra210i2c` 是否有自身恢复缺陷（H3）？
- 是否应保留 SB29/v6，还是需要进一步改（如关 `PdPoll` 仅诊断、`PdReset` 默认 0、禁用 swbatt 全部 I2C1 访问）？

### E. 证据与既有结论复核
- PD/I2C 报告（`notes\dock-status-20261217.md`）中 S-1/S-2、H1–H5、K1–K8、S1–S5、W1、T2、hekate 判读等，哪些仍成立/需修正？
- 我们的“39.8/39.9 失败是 I2C 不是 child”结论是否可靠？39.14 的 `open_port=0xB5` 在 HPD 低时是否与旧 39.9 同因？
- `DockHpdValue=368`、`HpdAwareness`、`QChildStatus*`、`Enum*` 的解读是否准确；有无我们漏掉的 OS 侧/固件侧因素（底座固件、UEFI、ACPI、EDID、DP alt 配置）？

### F. 给出可执行修复方案
- 具体到文件/函数/行的补丁（或 diff 思路），优先 **最小、可回滚、不破坏内屏/旋转/HPD 休眠/充电**。
- 明确判据（`EnumSawTarget1/EnumPathsMax/EnumTarget1/SetTimingsPathCount/DockSetTargetExternal/DockSelected/LinkTrained`）与测试矩阵（显示器开/休眠、boot 插 dock/离线 boot、HPD 高/低、T2 等）。
- 如认为“无法在 OS 侧解决”或需要 UEFI/固件/Windows 侧改动，请明确说明及证据。

---

## 7. 审计时的注意事项
1. **不要**自动重启/关机/热插拔底座；实验由人手动做。
2. **不要** `pnputil /restart-device ACPI\SWOA0201\1`（I2C）或 `ACPI\SWOA0301\0`（SB 设备）：曾卡死/丢 HPD。不要重启 `tegra210i2c` 控制器。
3. 写卡/离线改注册表要备份；卡上 `H:` 根需管理员；`tegragpurender_v232.sys`（有 g）才是服务加载文件；诱饵 `tegrapurender_v232.sys`（无 g）不要混淆。
4. 优先只读采集（`check3910.ps1`、`look-i2c.ps1`）；改代码/产物由维护者/构建流程做，**不要部署/不要 push**。
5. 电池保持电量（当前 ~96–100%）；gauge 读不到时系统不会自动低电保护。
6. 凭据/密码/Token 不入文档、不入仓库。
7. 报告请用中文，给出证据（文件:行/现场值）、明确的 yes/no、可执行步骤；不确定的明确标注。

---

## 8. 文件哈希/版本速查
- KMD 39.16：`006083D4D29661412B0F69FEA2671394344B6CBF3AA0218DE3D339DCCBCD40BE`（448,928 B）— **已验证（16:34）：OS 不枚举 target1，见 §1/§5.2**
- KMD 39.15：`6CC05CD4417B64C6CB32F51D63CAB81FBBB1FBFC447FAFFEC33862D235FDB515`（447,392 B）— 已验证：Wait/Relations/child 成功，OS 不枚举
- KMD 39.14：`5811C15BFAA6EECACC905E4BF8CF27132A3B00C26112D80498D764ED8C06A945`（445,856 B）— HPD 无关/兜底/child=1
- KMD 39.13：`AADD583474F06EB9F37C07F1A054E942A0F7E2B1979CFE40CC4A5B30341EF880`（444,832 B）— `QChildOptimistic` 修复；HPD 低 boot 失败
- KMD 39.12：`4257BB59BB969C99A05CA81230948E7DBAFB2B49755C79DC82C514C98A1B79F0`（444,320 B）— 配置自锁 bug
- KMD 39.11：`10603F35D5DEB794A08A0E5BCF9607B2AF018C15DD3EECA7E5D9A5E3362DCB33`（444,320 B）— K7 修复；OS 不重查
- KMD 39.10：`507C7EFF79FCB23450AA80717365EE398000E41BEBE581018B1A322DB7C41DF2`（443,296 B）— 死锁修复 + K7 回归
- KMD 39.9：`8D2CF871718B04B6C7AEB3E6E5C51BBA2113171C55580EC9A2BBB3A519C33189`（440,224 B）— 旧
- KMD 39.8：`BB9A8C2246286A7460949B28480492627EBE8AB0864E2E6A33E8588B10818058`（440,224 B）— 旧
- KMD 39.7：`A18A78B2F764840D7FE7EDAAA6E1E63D619C98DB18933D49A8EDC45F9144BEEF`（439,712 B）
- SB 1.0.0.29：`CE7E70D4CDA27C48844852A271344D39CC8337A4886AC3245F6D928853E84900`（62,368 B）
- SB 1.0.0.28（旧）：`D32D5EE4487DCE2D...`（60,320 B）
- swbatt v6：`F09CC2179870C6137CA190E4101D18D4E9C87CF0B3597ACA2353DA03A9074432`（38,816 B）
- swbatt v5（旧）：`EDD739D994D214B8...`（40,864 B）
- 39.16 持久化 trace 名：`EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount/IsSupExtCount/IsSupExtResult1/ValidateSeen/ValidateResultLast/CommitSeen/SetTimingsSeen/SetTargetSeen`；配置只读 `QChildOptimistic`，trace `QChildOptActive`。
- 最新 审计报告：`notes\dock-status-20261217.md`（66KB）；out：`notes\dock-status-20261217.md`。

---

## 9. 此前审计报告与结论（供核对，不要盲信）
1. `notes\dock-audit-20261218.md`（AUDIT2，F1–F14）：F12 多路径、F13 死锁、F14 KmdBuild、F9.2/9.3、F1/F2/F3；T3 后 F1 多路径 SetTimings、F9、F13/F14 已陆续落地，F12 由 39.4/39.7 逐步实现；仍有“Commit 要求 target pinned / SetTimings unpinned fallback”等未做项。
2. `notes\dock-usb-findings.md`：端口 1/4 是底座内置设备（LAN 等）、Error 21 只能重启、39.2 gate 常开问题、U0–U15 测试矩阵；其中 S1–S5 部分进了 SB 1.0.0.29。
3. `notes\dock-status-20261217.md`（PD/I2C，最新）：
   - KMD 两个死锁（F13.4、FailedEpoch）确认；39.10 已修。
   - PD/gauge/charger 同时 `0xC00000B5` = I2C1 控制器/总线层；KMD 不碰 I2C1。
   - SB28 严重问题：charger 读失败→误判底座不再供电→退 DP Alt、HPD 掉、DpUp=0；swbatt `PdRead` 直接动 I2C1；建议 SB29 + swbatt v6（已做）；**不要回滚 SB 到 27**。
   - 39.9 早期 NOT_READY 不符合 WDDM 的担忧；但 39.14/39.15 实测显示：在 HPD 无关+等待后 child=1 已达成，问题转为 OS 不枚举；请审该结论。
   - QChildRelations/child 与 OS re-query 的时序；`bat.txt` 证据纠偏；hekate 可读→硬件排除。
   - 报告 §7 的 K7 表述与 39.10 的实现方向相左（39.10 误加 count==2 硬拒，39.11 撤回）；请核对原始 K7 定义。
4. 关键未做/边界（截至 39.15）：真 Extend/Duplicate；shared source0 尺寸；HPD 重插；自动切外屏；F9.3 锁层级；`fill_timing_result` 前半段；commit target pinned fallback；UEFI/ACPI 侧。

---

## 10. 期望交付
请输出一份 `/AUDIT-REPORT.md`（或本机 `F:\switch-woa\notes\external-audit-20261218.md`）：
1. 根因结论（按 A–F 问题逐条；明确 yes/no；证据/行号/现场值）；
2. 源码级 bug 清单（严重度、位置、触发条件、建议补丁）；
3. 最小可执行修复方案（优先改 KMD `panel_vidpn.c`/`panel.c`/`render_miniport.c`/`dock.c` 或 OS 侧配置；给出 diff 思路/伪代码/测试判据）；
4. 还需补充的 trace/实验（含如何在不要求显示器常亮的前提下测试）；
5. 对既有审计/我们结论的纠错；
6. 风险/回滚建议（保留 39.15/39.14/39.11 可回退）。

**不要部署、不要重启、不要改卡/改系统、不要 push。**
