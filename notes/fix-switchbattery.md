# switchbattery 1.0.0.27 / 1.0.0.28 修复说明（USB/HubOn + PD/I2C + DpAlt + 双 Battery）

> **状态更正（2026-12-26 复核）**：本文件中的 USB hub 不枚举、OTG 供电待验证等，是 1.0.0.26–1.0.0.30 阶段的历史记录。最终底座 USB hub（键鼠/U盘）与直插 USB-C OTG 已按用户实机确认可用；当前状态以 [`STATUS.md`](../STATUS.md) 为准。

> **后续更新**：本文件主要记录 1.0.0.26–1.0.0.30 阶段；当前运行时为 switchbattery 1.0.0.31 测试版、UEFI pathmatch U14、KMD 39.30，最新状态见 `notes/dock-usb-20261219.md`、`STATUS.md`。

- 日期：2026-12-18；执行：audit-dock-usb（task-10）
- 基线：`switchbattery 1.0.0.26`（已加载 `D6A817EA`，源码 `62897 B`）；KMD build37/v232；当前无底座。
- 约束：**未改卡/系统、未部署、未重启、未热插拔、未 push**；只改 switchbattery/swbatt 源码、build、patches、notes。SSH 仅做只读查询（`ROOT\SWBATT` 信息）。
- 结果：**1.0.0.27 已构建并签名（未部署）**，patch 已生成并做反向 apply 校验；1.0.0.26 可从基线源码重建且 hash 与原版一致（作回滚）。

## 1. 产物与 hash

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `build/switchbatt-test/switchbattery.sys` / `build/switchbatt-27-pkg/switchbattery.sys` | 58,784 | `5AD58D5B21CE0C35BCB0A2B0DBC26AA74CDD1E8BC7D4336701B0CB6C9AC42D63` |
| `build/switchbatt-test/switchbattery.c`（= publish 源） | 72,003 | `9B36A53173970A399C19EBEC23764FD6A1FA0024ECF793CD3710C82773D13D8C` |
| `build/switchbatt-test/bm92_dock.h`（= publish 源） | 15,446 | `A7E3563AFCB3843DD9F99035351888C6942C8FEDE52C74E9A97011953D334E29` |
| `patches/switchbattery-1.0.0.27.patch` | 28,384 | `BD42204029F642058B81A502D2EDDA6B9E4373571F4B18B4A792E4F7759654CA` |
| `build/switchbatt-27-pkg/switchbattery.inf`（DriverVer 1.0.0.27） | 1,184 | `B10086496F13C7A467A383C66447DE653D4C589F1FA9283E789D142AF0D16769` |
| `build/switchbatt-27-pkg/switchbattery.cat`（makecat + wide.pfx 签名） | 2,157 | `DE01969DBB41EC57658260CF47C43C1796684B300D205341B265F00F0F17755B` |
| 回滚 `build/switchbatt-test/switchbattery-1.0.0.26-D6A817EA.sys`（由 1.0.0.26 源码重建） | 54,688 | `D6A817EADDA2D0D26F84EA149852B3FE99E7C1FF4259D72EA85B03795859796E` |

- 驱动签名：`CN=SwitchWOA Wide Test Signing`（`wide.pfx`）；`Get-AuthenticodeSignature` 为 `UnknownError` 属预期（测试根不受信任），`signtool verify /pa` 报同一原因。测试签名环境可加载；正式分发需替换为受信证书。
- 1.0.0.26 基线源码备份：`build/sb26-base/`、`build/switchbatt-test/switchbattery-1.0.0.26.c.bak`、`bm92_dock-1.0.0.26.h.bak`。
- 1.0.0.27 源码副本：`build/switchbatt-test/switchbattery-1.0.0.27.c`、`bm92_dock-1.0.0.27.h`；publish 源已同步（未 commit/push）。
- 打包：`build/switchbatt-27-pkg/`（sys + inf + cat + cdf + c/h）；INF 仅将 DriverVer 改为 `12/18/2026,1.0.0.27`，其余沿用。
- 编译命令（与 1.0.0.26 同一工具链/参数）：`clang-cl`（`F:\switch-woa\tools\llvm-full\LLVM\bin`）+ WDK `10.0.26100.0`/KMDF 1.15；`lld-link /driver /machine:arm64 /entry:FxDriverEntry`；`signtool sign /f build\cert-wide\wide.pfx /p switchwoa /fd sha256`。编译 0 error（`/W0`）。
- 单元测试：`build/switchbatt-test/test-bm92-dock.c`（llvm-mingw clang）→ **`ALL BM92 DOCK TESTS PASSED`**；覆盖 resend 失败保持 Ready、Hub 回复长度校验、retries 清零、StopStep 超时强制释放、Failed 5s 恢复、继承 DP_EN 强制 ExitDp。
- Patch 校验：`git -C publish/Switch-OLED-WoA apply --check --reverse patches/switchbattery-1.0.0.27.patch` → 0。

## 2. 修复内容（对照 审计 F4/F5/F10/F11、audit-dock-usb F1–F6、battery-audit）

### 2.1 HubOn 重发：默认关闭 + 严格门控（审计 F4/F5、F1/F2/F5/F9）

- **默认关闭**：`SwBatUsbcStart` 读 `HubResend`（默认 **0**）和 `HubResendMax`（默认 **2**，上限 8）；不配置时**完全不重发**。原先每 ~5s 无条件重发、函数内 static 计数（`HubResendPolls/HubResends`）已删除。
- **严格门控**：仅在 `HubResend=1` 且同时满足 `DpAllowed`、`Usbc==UsbcSink`、`Dock.phase==SwDockReady`、`Dock.configured`、`!Dock.old_hub`、`DockResendCount<HubResendMax`、**真实 HPD 上升沿**（`Dock.dp_status & BM_DP_SIGNAL_ON` 且上一 poll 为低）时重入 `SwDockHubDelay`；不再用定时器。
- **retries**：进入 Ready 成功、开始重发、重发失败三条路径均清零；`SwDockHub` 成功分支加 `retries=0`，避免跨 Ready 累计到第 11 次 busy 后 `SwDockFail`。
- **不因重发 Fail/掉 DP**：`SWDOCK_STATE` 新增 `resending/resend_failed`；`SwDockFail` 在 `resending` 时只恢复 `Ready`、保持 `configured=1`、`hub_ready=!old_hub`、`retries=0`、置 `resend_failed=1`（trace `DockHubResendFailed`），不置 Failed、不清 configured；重发成功清除 `resending`。`DockResendFailed` 之后 `SwBatDPsetUp` 仍用当前 HPD 状态，不强制掉 DP。
- **校验 Hub 回复**：`case SwDockHub` 要求 `v[0]==8` 且 `SwDockNintendoReply(v,8,0x20)`（同时校验 `v[1]==0x40`、`v[2]==0`、`v[3]==0x7e`、`v[4]==5`、`v[6]==2`、`v[7]==0x21`）；长度/message 不符不再当 Hub 成功。
- **HPD/Attention 不误解析**：重发窗口内任何 VDM/Attention 导致 `SwDockReply`/`SwDockTick` 失败时走 `resending` 恢复 Ready（不 Fail、不掉 configured），`DockHubResendFailed` 记录；`old_hub` 跳过重发；`HubOn` 初始发送仍只在 `SwDock` 已 docked（`UsbcSink`/insert）或 `SwBatDpAltEnter` 检测到 Nintendo dock 时发生。
- **幂等风险**：默认关闭；`HubResend=1` 只用于实测一次/少量（max 2）HPD 恢复；确认 dock 不因重复 HubOn 重置 hub 前不要长期开启。
- 预期 trace：默认 boot: `HubResendEnabled=0`、无 `DockHubResend`；开启后：`DockHpdEdge=1` → `DockHubResend`/`DockHubResendCount`，成功回 `DockPhase=0xA`；失败见 `DockHubResendFailed`，`DockPhase` 仍 0xA、`DockConfigured=1`。

### 2.2 StopStep / Failed 恢复 / 热插拔心跳（审计 F11、F7/F8）

- `bm92_dock.h` 新增 `failed_at`、`stop_retry`：
  - **StopStep 超时**：原 `now>=deadline` 直接 `SwDockTimeout`（owner 永不释放）；现在未插入 → `SwDockStopped`；已插入 → 先补发一次 `Abort(0x0101)`/`ExitDp(0x3b3b)`，再超时强制 `SwDockStopped`（清 owned/stopping/configured）。
  - **Failed 恢复**：`SwDockTick` 对 `SwDockFailed` 设 `failed_at=now+5000`，5s 后 `SwDockStopped` 释放 owner，下一次 poll 可重新 `SwDockBegin`；不再永久卡 Failed。
  - **继承 DP_EN**：`SwDockBegin` 发现 `dp&0x8000` 时不再返回 Busy 死循环，而是置 `stopping/dp_owned` 并发 `ExitDp`，随后走 StopStep 超时/重试。
- `SwBatDockPoll`：传 `Stop = Dev->Stopping || (Usbc != UsbcSink)`；`DpAlt=0` 时也以 Stop 方式收尾；`SwBatEvtSelfManagedIoCleanup` 在停 timer 后、释放 DP callback 前尝试最多 6×100ms 停止 dock，仍 owned 则 `SwDockStopped`。
- **热插拔心跳**：per-device `DockHeartbeat`（每 10 poll trace 一次 `DockHeartbeat`）、`DockI2cErrors`、`DockResends`、`DockResendCount`、`DockHpdPrev` 全部移入 `SWBAT_DEVICE`（不再函数内 static）；`SwBatUsbcStart` 清零。
- 不再每 poll 用旧 `dp_status` 强行 `DpAltUp=1`：`SwBatDockPoll`/`SwBatUsbcPoll` Host/`SwBatDpAltEnter`/`DpAltCheck` 均按 `BM_DP_SIGNAL_ON`（真实 HPD）决定 Up；重发期间保留 configured，但不会伪造 HPD。Host 侧若 HPD 在一次性进入尝试后才升起，Host 分支会重读 `BM_DP_STATUS` 并更新 Up。

### 2.3 DockInputDone / Sink 输入限流（审计 F10；audit F3/F6）

- **Sink 转换**：`SwBatConfigureSink` 仍先调用（让普通充电器立即拿到限流），但 `DockInputDone` **始终先置 FALSE**；仅当 `NT_SUCCESS(cs)` 才置 `Usbc=UsbcSink`（对齐 WinX 上游 571-574；失败留 Idle 重试，不启动 dock 协议）。
- **Ready 重新施加**：`SwBatDockPoll` 在 `phase==Ready && !DockInputDone` 时调用 `SwBatConfigureSink`，**成功后才** `DockInputDone=TRUE`；失败 `DockInputRetryAt=Now+2000`（2s 重试），不再先置 TRUE 导致失败不重试。
- `DockInputDone` 在 `SwBatUsbcStart`/Idle/Failed/early return/Host/Sink 转换清零；实际效果：运行时插 dock 时 Sink 先给 5V/500mA 起步，DP 协商完成（PS_RDY/Ready）后重读 15V PDO 并施加 3A 限制，不再被 500mA 锁死。
- 同步阻塞已缩短：`SwBatConfigureSink` 的 PD 读失败 2 次即退出等待；DR swap 读失败 3 次退出；`SwBatDpWaitAlert` 读失败 5 次退出；`SwBatDpWaitNotBusy` 读失败 5 次退出（不再为死 PD 占锁 5–7s）。

### 2.4 Host/Sink 角色安全（audit F4）

- `UsbcHost`：`HostSeen==false`（`PartnerPower` 出现或伙伴消失）→ 先 `SwBatSetBqMode(CHARGE)`，成功后 `Usbc=Idle` 并清 DP/DockInput；避免 Host 时对供电 source 继续输出 VBUS。
- `UsbcSink`：`Inserted && HostSeen` → 回 `Usbc=Idle` 去抖（WinX 604-606），不再在 source 角色消失后继续跑 dock/保持 sink。
- `SwBatUsbcStart` 重新读取 `BM_STATUS1` 到 `S1`（此前 `S1` 为死值 0）；Host/Sink 初始判定保留。
- `HostSeen` 仍为 `Inserted && !PartnerPower`（保留直插 U盘 OTG 放宽）；未恢复 `VSAFE` 拒绝，因为现场直插 U盘 `0x4580` 含 VSAFE=1；需后续实测再决定是否加二次确认。

### 2.5 PD/DP Alt I2C 超时退避 + BM92T 复位 + I2C_BUS_CLEAR（battery-audit）

- 新增 `SwBatPdUsable/SwBatPdNoteOk/SwBatPdNoteFail`：
  - I2C 失败计数 + 指数退避（1/2/4/8/16/30s；`PdBackoffUntil`），退避期内 `SwBatUsbcPoll`/`SwBatDockPoll`/`SwBatDpAltEnter`/`SwBatDpAltCheck` 直接跳过 PD，把锁让给 gauge/charger 的 10s 电池 timer。
  - 连续 3 次失败：发 **BM92T SYS_RESET 0x0D0D**（L4T `SYS_RESET_CMD`），等 50ms，清 `Dock`/`DockInputDone`/HPD 状态并把 `DpUp` 置 FALSE（避免 `DpAltUp=1` 与 `DockPhase=Idle` 脱节），`PdResets++`，随后退避 5s；成功读清失败计数/退避。
  - **I2C_BUS_CLEAR**：`tegra210i2c` 已在超时路径执行 `TegraI2cBusClear`（`build/i2c-drv/tegra210i2c.c:167-179,255,263`；`build/drv-up1205/.../tegra210i2c.c:411,421`）。本次**未改 i2c 驱动**（超出 switchbattery/swbatt 范围）；如果实测 `Timeouts` 仍暴涨，下一步单独检查该驱动/BM92T 硬件，不在本 patch 内。
- 关键路径快速失败：`SwBatDpVdm` 写/命令失败即 `NoteFail` 返回；`SwBatDpWaitAlert` 读失败 5 次退出；`SwBatDpWaitNotBusy` 读失败 5 次退出；`SwBatDpAltEnter` 入口/每步检查 `PdUsable`，HPD 等待读失败 3 次退出；`SwBatDpAltEnter` 的 HubOn 循环仅在 `Dock` 且 `DpAllowed` 时执行（不再对非 dock 对象发 HubOn）。
- 1.0.0.26 的 gauge/charger 独立读取、timer 写 `Dev->Last`、QueryStatus 不写 Last **原样保留**（1.0.0.26 改动经审计正确）。

### 2.6 DpAlt 门控 / DpAlt=0 路径

- `DpAllowed` 在 `SwBatDpAltEnter`、`SwBatDpAltCheck`、`SwBatDockPoll` 全部生效；`DpAlt=0` 时：不进入 DP Alt、不发 HubOn、不跑 dock 状态机；已有 `Dock.owned` 以 Stop 方式退出；`Std` Sink 限流仍由 Sink 转换的 `SwBatConfigureSink` 处理（充电器可用）。
- `DpAlt=0` 可作 battery/I2C 隔离验证：若设 0 后 `Timeouts` 不再增长、gauge/charger 恢复，则确认 DP Alt/BM92T 路径是根因；源码开关 `SwBatRegGet(L"DpAlt", 1)`。
- HubOn 只在 docked/真实 HPD 相关路径：初始仅 `SwDock`/`SwBatDpAltEnter` 的 Nintendo dock；重发仅 HPD 上升且 opt-in；默认关闭。

### 2.7 双 Battery：`ROOT\SWBATT` Class Battery 清理

- 只读确认（未改）：`ROOT\SWBATT\0000`：`Class=Battery`、`ClassGUID={72631e54-...}`、`Service=swbatt`、`swbatt_f.sys`（`EDD739D9`）boot start；`swbatt.c` `StartDevice` 已 `classData=NULL`（不注册 BatteryClass）；`C:\Windows\INF\oem*.inf` 中找不到 `SWBATT`/`swbatt` 引用，`C:\Windows\Temp\swbattfix` 不存在；PnP 类来自历史 INF 安装记录。
- **只改 swbatt.c 不能改 PnP Class**（`FILE_DEVICE_BATTERY` 只影响设备类型，Class 在 INF/Enum）；因此本次不改/不重编 `swbatt_f.sys`。
- 已提供 **`build/swbatt-classfix/swbatt-fix.inf`**：同一 `ROOT\SWBATT`/`swbatt` 服务/`swbatt_f.sys`，但 `Class=System`、`ClassGuid={4d36e97d-e325-11ce-bfc1-08002be10318}`；`DeviceDesc="Switch power/fan bridge (swbatt)"`。步骤/风险见 `build/swbatt-classfix/README.md`（备份 → 删除旧 root device → `devcon install swbatt-fix.inf ROOT\SWBATT` → 重启 → 验证 Class=System、`Win32_Battery` 只剩 `Nintendo Switch Battery`、fan/PD 桥接正常）。**本次未部署、未改卡/系统**。
- 备选（不推荐）：只改 `Enum\ROOT\SWBATT\0000` 的 `Class/ClassGUID`（绕过 INF/签名，PnP 可能回写）；临时 `pnputil /disable-device` 会让 swbatt 的 fan/PD 功能一起停，不推荐。

## 3. 未做 / 限制 / 风险

- **未部署、未重启、未改卡/系统、未 push**；1.0.0.27 未在实机验证。当前实机仍是 1.0.0.26 + KMD build37，无底座。
- **无硬件验证**：HubOn opt-in 重发对真实 dock 固件是否幂等/是否重置 hub 未知（这也是默认关闭的原因）；HPD 位按 `BM_DP_SIGNAL_ON`（bit7）解释来自现有 `SwBatDpAltEnter` 的 HPD 等待逻辑，仍需现场 `DockHpd`/`DpAltUp`/`DockHubResend` trace 确认。
- **BM92T SYS_RESET 0x0D0D** 来自 L4T，但若 BM92T 硬件/固件已挂死或 I2C 总线卡死，复位命令本身也可能失败；退避可避免拖死电池，但不保证恢复。`I2C_BUS_CLEAR` 依赖现有 `tegra210i2c`，本次未改。
- **双 Battery** 的 INF 方案需要删除/重装 `ROOT\SWBATT` 并重启，期间 fan/PD 桥接短暂不可用；旧 INF 不在仓库/系统，已新建 `swbatt-fix.inf`，需测试签名/受信环境；**未执行**。
- HPD 门控改变 `DpAltUp` 语义：HPD 低时不再报 Up（修复 stale 1），KMD 的 `DockHpd`/open_port 行为需现场验证；若 KMD 依赖“DP_EN 即 Up”，需在 dock 验证时重点观察 `DockSetTargetExternal/DockSelected/DockLinkTrained`。
- `SwBatDockPoll`/`SwBatUsbcPoll` 仍每 500ms 运行；已用退避/快速失败减少锁占用；若电池 timer 仍被长时间阻塞，下一步考虑拆分 PD 与 gauge/charger 的 lock/调度（超出本次最小修复）。
- 1.0.0.26 sys 本地已重建备份；部署前请先备份卡上/系统当前 `switchbattery.sys` 与参数。

## 4. 验证步骤（部署后由维护者/用户执行；本次未做）

**部署（任选其一，离线/换卡；不要热插拔）：**
1. 把 `build/switchbatt-27-pkg/switchbattery.sys` 与 `switchbattery.inf` 放入 offline/card 对应路径（或离线替换 `C:\Windows\System32\drivers\switchbattery.sys`，并在 offline SYSTEM `PendingFileRenameOperations` 里换名；当前 1.0.0.26 `switchbattery` 为 ACPI PnP 驱动，替换后重启/设备重启需按既有流程）。
2. 备份：卡/系统当前 sys、`HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters`；回滚用 `switchbattery-1.0.0.26-D6A817EA.sys`。
3. 重启后先只读验证，不先开 `HubResend`。

**A. 基本/版本**
- `certutil -hashfile C:\Windows\System32\drivers\switchbattery.sys SHA256` = `5AD58D5B...`；`reg query ...\switchbattery\Parameters | findstr DriverVersion` → `27`；`HubResendEnabled=0`、`HubResendMax=2`。

**B. 电池/I2C（当前主问题）**
- 观察 `LastGaugeError`/`LastChargerError`、`LastPowerState`（应随插拔 5↔2）、`LastCapacity`；`PdFailures`、`PdResets`、`PdI2cErrors`、`DockI2cErrors`、`DockHeartbeat`。
- `tegra210i2c` `I2C_C000_Timeouts` 增长速率；若设 `DpAlt=0` 后停止增长 → 确认 DP Alt/BM92T 路径为根因。
- 期望：PD 超时后先退避（无 500ms 连续超时），3 次后一次 `PdResetStatus`/`PdResets`，电池 timer 仍能读到 BQ（`LastPowerState` 变化）。

**C. 无底座/默认重发关闭**
- `HubResend=0` 下应无 `DockHubResend`；`DockHeartbeat` 每 ~5s 递增；`DockPhase` Idle/无 `DockHubResendFailed`；`DpAltUp` 不应在 HPD 低时为 1。
- 插充电器：`UsbcSink`，Sink 限流生效；`Dock` 不进入 HubOn（`DockPhase` 不应 Ready/无 `DockHubResend`）。
- 直插 U盘 OTG：`UsbcHost`、BQ OTG；拔掉/插入 source 时 `UsbcVbusRefused`→BQ charge→Idle，不持续对外供电。

**D. 底座（需要 KMD build37 或后续 build；本次不能热插拔）**
- 场景 1：底座+AC+HDMI+U盘/键盘，开机 ≥60s：`DockHeartbeat` 增；`DockPhase=0xA`、`DockConfigured=1`、`DockHubReady=1`、`UsbcState=2`；`VID_057E`/U盘/键盘稳定；`DockDpUp`/`DpAltUp` 与 HPD 一致。
- 场景 2（默认 off）：拔 DP 线再插回，观察 `DockHpdEdge=1`，不出现自动 `DockHubResend`（默认关闭）；若需测试恢复，先临时 `reg add ... /v HubResend /t REG_DWORD /d 1 /f`，重启/重载后：
  - 期望 `DockHpdEdge=1` → 下一次 poll 置 HubDelay → `DockHubResend=1`；成功回 Ready；若失败：`DockHubResendFailed` 且 `DockPhase=0xA`、`DockConfigured=1`、DP 不掉；`DockResendCount` 不超过 2；`old_hub=1` 时完全不重发。
  - 测试后把 `HubResend` 恢复 0；若验证 dock 对重复 HubOn 会重置 hub，永久保持 0。
- 场景 3：`DpAlt=0`：不进入 `SwDock`/HubOn，`DpAltUp=0`，电池状态仍更新；用于隔离 I2C 问题。

**E. 双 Battery（另行，不阻塞 switchbattery 验证）**
- 按 `build/swbatt-classfix/README.md` 备份→重装 INF→重启；`pnputil /enum-devices /instanceid "ROOT\SWBATT\0000"` → `Class Name: System`；`Win32_Battery` 只列 `Nintendo Switch Battery`；`swbatt` 服务 RUNNING、fan/PD 桥接正常。

## 5. 未决/后续

- 1.0.0.27 实机加载（维护者/用户决定；不要自动重启）；优先验证 `DpAlt=0` 的 I2C 隔离与默认 off 下的 `DpAltUp`/`DockHeartbeat`。
- 若 `DpAlt=0` 后仍 `LastErrorAddr=0x18`/`Timeouts` 增长：转查 `tegra210i2c`/BM92T 硬件/固件复位（本次范围外）。
- 若 HubOn opt-in 验证成功且 dock 幂等：再决定是否将其作为默认恢复；当前保持默认关闭（F5 安全）。
- 双 Battery 的 INF 如要纳入发布，需要受信签名/部署流程；本次只提供文件和步骤。

## 6. 参考

- `F:\switch-woa\notes\dock-audit-20261218.md`（F4/F5/F10/F11）、`dock-usb-audit.md`、`battery-audit.md`
- `F:\switch-woa\notes\dock-usb-findings.md`、`dock-status-20261217.md`
- `F:\switch-woa\build\switchbatt-test\`（源码、测试、备份、1.0.0.26/27 产物）
- `F:\switch-woa\build\switchbatt-27-pkg\`（1.0.0.27 包）
- `F:\switch-woa\build\swbatt-classfix\`（双 Battery INF/说明）
- `F:\switch-woa\patches\switchbattery-1.0.0.27.patch`
- `F:\switch-woa\build\i2c-drv\tegra210i2c.c`、`...\drv-up1205\...\tegra210i2c.c`（现有 `TegraI2cBusClear`）

---

## 7. 1.0.0.28（2026-12-18，带底座实测 1.0.0.27 后）

### 7.1 1.0.0.27 实测证据（带底座、灯常亮）

1.0.0.27 上机后读到（registry + USB 查询）：

- `DriverVersion=27`，`DpAlt=1`，`HubResendEnabled=0`（`HubResend` 未设），`HubResendMax=2`，`DockOldHub=0`。
- `DockPhase=10`（Ready）、`DockConfigured=1`、`DockHubReady=1`、`DockNintendo=1`、`DockLanes=2`、`DockProtocolStatus=0`、`DockInputPolicyStatus=0`、`DockHeartbeat=0x1c3`；`UsbcState=2`、`UsbcStartState=2`、`UsbcStartStatus1=0x4580`、`UsbcChanges=1`。
- 旧 Host DP Alt trace：`DpAltTries=1`、`DpAltStep=10`、`DpAltPartner=0x57E2003`、`DpAltCfgStatus1=0x4680`、`DpAltCaps=0xc0005`、`DpAltUps=1`、`DpAltUp=0`、`DpAltDpStatus=0`。
- `PdFailures=3`、`PdResets` 从 3 增到 **21**、`PdResetStatus=0xC00000B5`、`PdI2cError=0xC00000B5`、`PdBackoffMs=0xfa0`；`LastGaugeError=LastChargerError=0xC00000B5`，`LastCapacity=7`、`LastVoltage=0xf7a`、`LastPowerState=5`。
- `I2C_C000_Timeouts=0x17e1 (6113)`、`LastErrorAddr=0x36`（gauge）、`Errors=0`、`Nacks=0`、`LastErrorStatus=0`；`SelfTest_BM92T_Status1=0x180`、`DpStatus=0x100`（上电初期 BM92T 还应答）。
- KMD：`DockHpd=1`、`DockDpUp=0`、`DockDpFlags=0`、`DockOpenStatus=0`、`DockDpEpoch=1`、`DockHpdValue=0x170`、`DockSetTargetTarget=0`、`DockLinkTrained=0`、`DockSelected=0`、`DockModes=3`。
- USB：**没有正常枚举**。present 里是 `USB\VID_0000&PID_0002\4&355858D2&0&5` = `Unknown USB Device (Device Descriptor Request Failed)`，`Problem 43 CM_PROB_FAILED_POST_START`，`LocationInformation=Port_#0005.Hub_#0001`（root port 5），`HardwareID=USB\DEVICE_DESCRIPTOR_FAILURE`；根 hub `USB\ROOT_HUB30\3&20a5d118&0&0` Started，`HardResetCount=0`。dock hub `USB\VID_057E&PID_200C\MSFT20FW1000` 仅历史记录/Disconnected（Port_#0005.Hub_#0001；历史 HardResetCount=4、DeviceSelectiveSuspended=1）；当前没有 present 的 VID_057E HID/网卡。

### 7.2 根因判断（对 1.0.0.27 的修正）

1. **`DpAltUp=0` 是 1.0.0.27 的回归（关键）**：1.0.0.27 把 `DpAltUp` 改成只跟 `BM_DP_STATUS` bit7（SIGNAL_ON）走；但 Aula dock 现场 `DpAltCfgStatus1=0x4680`（这是 `BM_STATUS1`：INSERT+VSAFE+SPDSNK，bit7 是 INSERT，不是 HPD），`DpAltDpStatus=0`，而 KMD 从 DPAUX 读到的真实 `DockHpd=1`。**BM92T DP_STATUS 的 SIGNAL_ON 不能当作 Aula 的 HPD**；KMD 的 AUX HPD 才是权威。
   - KMD F13 门控要求 fresh `DpUp` + `DockHpd`；`DpAltUp=0` → `DockDpUp=0` → `DockOpenStatus=0` → F13 死锁。
   - 1.0.0.27 的 `SwBatPdNoteFail` 还在每 3 次 I2C 失败时 `SwDockStopped` + `SwBatDpSetUp(FALSE)`，在 PD 总线已挂的情况下**周期性把 DpUp 清 0**，进一步锁死 KMD 门控；`PdResets=21` 也证明 reset 命令本身超时。
2. **`PdResets=21` / `PdResetStatus=0xC00000B5`**：BM92T SYS_RESET 写命令也没有 ACK/超时；1.0.0.27 每 3 次失败就再 reset，形成 5s 周期空转（21 次），并把 Dock/DpUp 清掉。需要：reset 失败后**锁定不再重试**、长退避；且 PD 失败**不拆 Dock/DpUp 状态**。
3. **`DpAlt=0` 无效的原因**：`DpAlt=0` 只关 DP Alt/Dock 流程，`SwBatUsbcStart`、`SwBatUsbcPoll`、`SwBatConfigureSink` 仍然每 500ms 读 BM92T；BM92T/PD 轮询没有被真正禁用。要隔离 PD/BM 必须新增 **`PdPoll=0`**（完全跳过 BM92T I2C），`DpAlt=0` + `PdPoll=0` 才是“无 PD/DP”。
4. **I2C1 全设备超时（gauge 0x36/charger 0x6B/BM92T 0x18）**：`I2C_C000_Timeouts=6113`、`LastErrorAddr=0x36`、`Errors/Nacks=0`；说明不是 NACK，而是总线/控制器超时；`TegraI2cBusClear` 在超时路径有执行，但未恢复。当前根因不能只归因于 DP Alt；需要 `PdPoll=0` / `PdReset=0` / KMD off / `tegra210i2c` 重启的 A/B 来区分 BM92T 轮询、KMD 干扰、I2C 控制器/硬件。
5. **Hub 枚举不是 HubOn 重发问题**：`DockHubReady=1` 只是 HubOn ACK；当前 USB 在 root port 5 的 **descriptor 阶段失败**，没有 present 的 VID_057E 设备。`HubResend` 默认 0 不是当前关键；重点转向 USB2 PHY/port5/pad/供电/DP bring-up 干扰、HardReset/selective suspend、KMD dock path off 的 A/B。
6. **历史对比**：20:13 唯一一次 hub 枚举是 **1.0.0.19 + KMD build26（无 open_port）**，当时 `DpAltUp=1`、`UsbcState=0`；后续 boot 多为 `UsbcState=2`、`DpAltUp=0` 或 KMD F13 状态不同。当前 KMD `DockOpenStatus=0` 说明 open_port 没跑，**不能用“KMD open_port 当前已跑”解释本轮失败**；仍需 A/B 验证 DpUp 恢复后 KMD 打开 port 是否影响 USB。

### 7.3 1.0.0.28 代码改动

- **DpAltUp 回调恢复（给 KMD）**：
  - `SwBatDpAltEnter` 成功配置 DP Alt（step 10）后 `SwBatDpSetUp(Dev, TRUE, Dp)`；HPD 采样从 3s 缩短为 5×100ms（KMD 已有 AUX HPD；不再等 BM92T SIGNAL_ON）。
  - `SwBatDockPoll`：`Dock.configured` 为 1 时 `SwBatDpSetUp(Dev, TRUE, Dock.dp_status)`，不再用 `BM_DP_STATUS.SIGNAL_ON` 压成 0；`DpAlt=0`/stop 时仍清 FALSE。
  - `SwBatDpAltCheck`（BM_DP_EN）、`SwBatUsbcPoll` Host 恢复/重通知均改为按 **`BM_DP_EN`** 报 Up（Host DP Alt 已建立），不再按 SIGNAL_ON。
  - **PD backoff 期间保持 KMD DpUp 新鲜**：`SwBatDockPoll` 在 `!SwBatPdUsable` 时若 `Dock.configured` 仍每 500ms 重发 `DpSetUp(TRUE)`；`SwBatUsbcPoll` 在 backoff 时若 `DpUp` 也重发。防止 PD I2C 超时导致 KMD 的 7s 新鲜度检查过期、F13 再次关门。
- **PD 失败不再拆 Dock/DpUp**：
  - `SwBatPdNoteFail` 不再 `SwDockStopped`、不再 `SwBatDpSetUp(FALSE)`；保留 `Dock` 状态；`Dock` 的 `Get` 仍然由 `SwBatDockPoll` 刷新。
  - `SYS_RESET` 失败后 `PdResetBlocked=TRUE`，退避 **30s**，不再每 5s 重试；成功读取后 `SwBatPdNoteOk` 清 `PdResetBlocked`。
  - 新增 `PdReset=0`（跳过 SYS_RESET）和 `PdPoll=0`（完全停止 BM92T/PD/DP I2C 轮询，仅保留 gauge/charger/BQ；`SwBatUsbcStart` 设 BQ charge 并直接返回）。两个值默认 **1**；均需驱动重新加载/重启后生效（`SwBatUsbcStart` 读取）。
- **A/B 观测 trace**：`PdPollEnabled`、`PdResetEnabled`、`DpAllowed`、`UsbcPdPollDisabled`、`UsbcPdBackoff`、`DockPdPollDisabled`、`DockPdBackoff`、`PdResetBlocked`、`PdResetSkipped`、`PdResetStatus`、`PdResets`；`DockHeartbeat`/`DockI2cErrors` 保留。
- **HubResend / HubOn**：本次不改语义；默认仍 0（`HubResend=1` 仅 opt-in）；不把 HubOn 重发当作 Hub 枚举修复。
- **i2c 驱动**：未改 `tegra210i2c`（范围外）；`TegraI2cBusClear` 仍在超时路径；A/B 再决定是否做控制器 reset/更激进恢复。

### 7.4 1.0.0.28 产物与 hash

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `build/switchbatt-test/switchbattery.sys` = `build/switchbatt-28-pkg/switchbattery.sys` | 60,320 | `D32D5EE4487DCE2DB0FA42181A9E4AD76616A2698E157005FB11B3BF3F9A4C19` |
| `build/switchbatt-test/switchbattery.c`（= publish 源） | 74,283 | `27458E7639A84DC7CD52E820D9A0D73CD72D3253FBD65BAA6B8C29013A245705` |
| `build/switchbatt-test/bm92_dock.h`（未变，= publish 源） | 15,446 | `A7E3563AFCB3843DD9F99035351888C6942C8FEDE52C74E9A97011953D334E29` |
| `patches/switchbattery-1.0.0.28.patch`（1.0.0.27→28） | 9,291 | `2EB80AED5A76C2F6B1505B29BB10DD06EEA08ED3816064D4A3F205EA4C9AA1FE` |
| `build/switchbatt-28-pkg/switchbattery.cat` | 2,157 | `1D038384AA124DE018DC3430199C32D7F9F444ADEA3D52A57BD32C83FFC64652` |
| `build/switchbatt-28-pkg/switchbattery.inf`（DriverVer 1.0.0.28） | 1,184 | `97FED27D581F0E3AA271D86EF562AC20864704220EF6DF6D1E284EC9A0CD010C` |
| 回滚 `build/switchbatt-test/switchbattery-1.0.0.27-5AD58D5B.sys` | 58,784 | `5AD58D5B21CE0C35BCB0A2B0DBC26AA74CDD1E8BC7D4336701B0CB6C9AC42D63` |

- 编译/签名/测试工具链与 1.0.0.27 相同；`DriverVersion=28`；`wide.pfx` 签名（测试根不受信任属预期）；`test-bm92-dock.exe` 仍 `ALL BM92 DOCK TESTS PASSED`；patch 反向 `git apply --check` 通过；源码/包在 `build/switchbatt-test`、`build/switchbatt-28-pkg`、`publish/src/switchbattery`。
- 1.0.0.27 基线：`build/sb27-base`、`switchbattery-1.0.0.27.c/.h`、`switchbattery-1.0.0.27-5AD58D5B.sys`。

### 7.5 下一步 A/B 计划（需要部署 1.0.0.28；本任务未部署/未重启/未改卡/未改系统）

**统一前提**：每次改动 `PdPoll`/`PdReset`/`DpAlt`/`HubResend` 后需要**冷启动/重载 switchbattery**（`DpAllowed` 在 PrepareHardware 读；`PdPoll/PdReset/PdAllowed` 在 UsbcStart 读；不要热插拔底座）。每组记录：KMD build/hash、switchbattery sys hash、registry 值、`DockHpd/DockDpUp/DockDpFlags/DockOpenStatus/DockSetTarget*/DockLinkTrained/DockSelected/DockPhase/DockConfigured/DockHubReady/DockOldHub`、`DpAltUp/DpAltStep/DpAltDpStatus`、`PdPollEnabled/PdResetEnabled/PdFailures/PdResets/PdResetStatus/PdResetBlocked/PdBackoffMs/DockI2cErrors`、`LastGaugeError/LastChargerError/LastPowerState/LastCapacity`、`I2C_C000_Timeouts/Errors/Nacks/LastErrorAddr`、USB `pnputil /enum-devices /class USB` 与 `USB\VID_0000&PID_0002\...`、dock hub `USB\VID_057E&PID_200C\...`、`HardResetCount/DeviceSelectiveSuspended`。

**T0（基线）**：1.0.0.28，`DpAlt=1`、`PdPoll=1`、`PdReset=1`、`HubResend=0`，KMD 当前 build（F13 gate：fresh DpUp + DockHpd）。
- 预期：`DpAltUp=1`（`DockConfigured=1` 起）、`DockDpUp=1`、`DockDpFlags=3`、`DockOpenStatus` 出现；`PdResets` 不再无限增（第一次失败后 `PdResetBlocked=1`，`PdResets` 不涨）；`DpAltUp` 在 `DockPdBackoff` 期间保持 1。
- 观察：`DockOpenStatus` 是否 0、hub 是否从 PHANTOM 变 Started、`DockLinkTrained/DockSelected` 是否出现；若 `DpAltUp=1` 但 KMD `DockDpUp=0` → 回调注册/新鲜度问题（查 `DpAltCallbackStatus`、`DpAltUps`、KMD `DockDpEpoch`）。

**T1（KMD dock path off）**：同 1.0.0.28，`DpAlt=1/PdPoll=1/PdReset=1`，KMD 用“dock path off / open_port 禁用 / F13 gate 关闭”的构建（由 KMD owner 提供；记录 build/hash）。
- 目的：把 KMD 的 DP rail/PMIC/clock/AUX/open_port 从 USB/DP 现象中剥离（F13/F8/F9 范围）。
- 判读：
  - T1 hub 枚举/T0 不枚举 → KMD `open_port`/DP rail/PMIC/clock/AUX 或时序影响 USB；转 KMD 侧（F13/F8/F9）。
  - T1/T0 都不枚举 → 不是当前 KMD open_port；继续 T2/T3/C。

**T2（无 BM92T/PD I2C）**：`PdPoll=0`、`DpAlt=1`（DpAlt 此时无意义）、`HubResend=0`，KMD off（同 T1）或当前。
- 目的：停止全部 BM92T I2C，验证 I2C1 超时是否由 PD/BM92T 轮询/DP Alt/HubOn 触发。
- 判读：`I2C_C000_Timeouts` 停止增长、`LastGaugeError/LastChargerError` 恢复 0、`LastPowerState` 随插拔变化 → BM92T/PD 路径是 I2C1 挂死触发；若仍超时 → I2C 控制器/其它设备/硬件（见 B 组）。

**T3（全隔离）**：`PdPoll=0`、`DpAlt=0`、`PdReset=0`、`HubResend=0`，KMD off。
- 目的：无 PD/DP/KMD；若 root port5 仍 descriptor fail → USB2 PHY/pad/供电/port5/dock hub 本身；若 hub 枚举 → DP/KMD/PD 路径是 USB 干扰源。

**T4（复现 DpAlt=0 无效）**：`DpAlt=0`、`PdPoll=1`、KMD off；与 T2 对比。
- 预期：仍会读 BM92T（因为 DpAlt=0 不关 `SwBatUsbcPoll`/`ConfigureSink`），`Timeouts` 仍增；证明“DpAlt=0 无效”原因是 BM 轮询未被禁用，而非 DP Alt 本身。

**T5（PD reset 对比）**：`PdPoll=1`、`DpAlt=1`、`PdReset=0`，KMD off/当前，对比 T0/T1 的 `PdResets`、`PdResetStatus`、`Timeouts`。
- 判读：`PdReset=0` 后总线/电池是否更好；若更好，说明 SYS_RESET 尝试有害；若一样，reset 不是主因。

**T6（HardReset / selective suspend / port reset）**：不改 switchbattery/KMD，仅 USB 侧；可放在 T0 或 T3 条件下：
- 记录：`HardResetCount`（root hub 当前 0；dock hub 历史 4）、`DeviceSelectiveSuspended`（dock hub 历史 1）；`USB\VID_0000&PID_0002\...` 的 `LocationInformation=Port_#0005.Hub_#0001`。
- A：关闭 USB selective suspend（设备管理器/电源计划/注册表策略），冷启动；若 hub 枚举 → suspend 相关。
- B：`pnputil /restart-device /instanceid "USB\ROOT_HUB30\3&20a5d118&0&0"` 或 port5/`USB\VID_0000&PID_0002` 移除后 rescan（只用可回滚方式，记录 `HardResetCount`）；若枚举 → port reset/HardReset 相关。
- C：若 T3（无 PD/DP/KMD）仍 descriptor fail 且 T6 无效 → 转 USB2 PHY/pad/port5 供电/dock hub 硬件/firmware；检查 `swbatt` DP rail/`DP_ENABLE`（`DockDpEnable`）、XUSB pad/PHY、`usb-win11only`、`USB\ROOT_HUB30` 端口电源；这条不是 switchbattery 单驱动能修。

**T7（对照）**：无底座冷启动（当前已知正常）；带底座但不接 DP/HDMI 线；带底座接 DP 线；记录 `DockHpd`/`DpAltUp`/port5。用于确认“DP 线/HPD 是否参与触发 USB 失败”。

**B 组（I2C1 根因）**：

- 观察 `I2C_C000_Timeouts` 增速、`LastErrorAddr`、`Errors/Nacks`、`SelfTest_BM92T_*`；A/B 条件用 T0/T1/T2/T3/T4/T5。
- 若 T2（PdPoll=0）恢复、T0/T1 不恢复 → 触发在 **switchbattery 的 BM92T/PD 轮询**（含 DP Alt/ConfigureSink/HubOn）；进一步用 T4 区分 DP Alt 与普通 PD 轮询。
- 若 T2 仍超时且 `LastErrorAddr` 在 0x36/0x6B/0x18 轮换 → **I2C 控制器/总线**（bus clear 未恢复）或其它共享设备/硬件；A/B：`pnputil /restart-device` 对应 `tegra210i2c` 实例（先只读定位），观察 Timeouts 是否恢复；如恢复，考虑 i2c 驱动增加控制器 reset（单独任务，本次范围外）；如不恢复，需查总线/BM92T 硬件/供电。
- 若 T1（KMD off）恢复、T0 不恢复 → KMD DP rail/PMIC/DPAUX 与 I2C1 的耦合；转 KMD controller/DP 任务。
- `DpAlt=0` 单独无效已由 T4 解释；不要再用 `DpAlt=0` 作为“禁 PD”开关，用 `PdPoll=0`。

### 7.6 备注

- 本轮**未部署 1.0.0.28**，未改卡/系统，未重启，未 push；1.0.0.27 实测数据来自维护者的只读查询。
- KMD F13 门控：switchbattery 现在保证 `DpAltUp=1` 且 backoff 期间每 500ms 刷新；KMD 侧仍需 `DockHpd=1` + fresh DpUp；若 `DockDpUp` 仍 0，优先查 KMD 回调注册/`DockDpEpoch`，而不是 switchbattery 的 DpUp 值。
- `HubResend` 保持默认 0；本任务未把 HubOn 作为 Hub 枚举修复；若后续需要测试重发，用 `HubResend=1`，并在 HPD/Ready 条件下验证。
- `tegra210i2c` 的 `TegraI2cBusClear` 现有代码（`build/i2c-drv/tegra210i2c.c:167-179,255,263`）未改；若 A/B 指向控制器，需另立 i2c 任务。

---

## 8. 1.0.0.29 / 1.0.0.30 与 swbatt v6 / v7 评估（2026-12-18，fix-sb-swatt）

- 基线：SB **1.0.0.29**（`CE7E70D4…`）+ swbatt **v6**（`F09CC217…`）已在机验证；本任务只做 SB **1.0.0.30**（B8/B9）与 swbatt v7 评估。
- 约束：**未改 KMD、未部署、未重启、未改卡/系统、未 push**；只改 switchbattery/swbatt 源码、build、patches、notes。KMD 39.17 由另一项工作 并行处理，本任务不改 KMD，也不让 KMD 等待逻辑依赖 SB 改动。

### 8.1 1.0.0.29 / swbatt v6 的已验证事实与保留项

- **SB 1.0.0.29**：`build/switchbatt-29-pkg/switchbattery.sys` = 62,368 B，SHA-256 `CE7E70D4CDA27C48844852A271344D39CC8337A4886AC3245F6D928853E84900`；源码 `build/switchbatt-29-pkg/switchbattery.c`（78,434 B，`FF2271A2…`）、`bm92_dock.h`（16,524 B，`CC058D50…`）。
- **swbatt v6**：`build/swbatt-v6/swbatt_f.sys` = 38,816 B，SHA-256 `F09CC2179870C6137CA190E4101D18D4E9C87CF0B3597ACA2353DA03A9074432`；源码 `build/swbatt-v6/swbatt.c`（84,565 B，`902770C0…`，= `build/swbatt-noi2c1/swbatt.c`）。
- 上机验证（KMD 39.10/39.11，T3，2026-12-18）：`I2C_C000_Timeouts=34928` 12 s 不增；`GaugeTick` 前进；`LastGaugeError=LastChargerError=0`；`Cap=99/100`；`PdFailures=0`；`DockPhase=10`、`DockConfigured=1`、`DpAltUp=1`、`UsbcState=2`。**I2C1 已恢复，SB29 + v6 不回滚**。
- 因果仍不确凿（H2 最可能，H3/H5 未排除）：需多次冷启动观察 `I2C_C000_Timeouts` 不增；不要为验证而回滚 v5/28。
- swbatt v6 的副作用（**预期假象**）：gauge/TMP451/ALC5639 全部失效；风扇恒 100%（`swbatt.c:1866-1871`）；软件过温关机失效（`swbatt.c:1936`，`soc_dC=-1` 达不到 85 ℃）；耳机切换失效；`UsbStart` 不再为 OTG 供电（由 SB 的 BQ OTG 承担）。`bat.txt` 的 `gauge=FAIL`、`input=FFFFFFFF`、`fan=100`、`soc_dC=-1`、`pcb_C=-1` **不再能作为 I2C1 故障证据**。
- 回滚保留：SB 29 `build/switchbatt-29-pkg/switchbattery.sys`（`CE7E70D4…`）；swbatt v6 `build/swbatt-v6/swbatt_f.sys`（`F09CC217…`）；swbatt v5 `build/swbatt-noi2c1/swbatt_f.sys`（40,864 B，`EDD739D994D214B8DDB0D00A48D536E58D5BCA49742E7C21AC136C3D1C66883D`）。
- 补记 patch（上轮未生成）：`patches/switchbattery-1.0.0.29.patch`（28→29，包括 `bm92_dock.h` 的 `adopt_inherited`）、`patches/swbatt-v6.patch`（v5→v6，W1）。publish 快照同步：`src/switchbattery`=1.0.0.30，`src/swbatt`=v6。

### 8.2 1.0.0.30 改动（B8 + B9）

**B8：PD 退避期间 DpUp 不再粘滞**（审计 `os-enum-audit-20261218.md` §4 B8）

- 根因：`SwBatDockPoll` 在 `!SwBatPdUsable` 的退避分支里，只要 `Dock.configured` 就每 500 ms 调 `SwBatDpSetUp(TRUE)`（旧 1020-1027）；`SwBatUsbcPoll` 的退避分支也重发 `TRUE`（旧 1222-1226）。PD I2C 挂住时状态机冻结，拔掉底座后 `DpUp` 仍被无限刷新；KMD 的 7 s 新鲜度检查永远满足，最坏 30 s（或 I2C 一直坏则无限）仍报在线。
- 改法：
  - `SWBAT_DEVICE` 新增 `LastPdOkTick`（ms，`switchbattery.c:215`）；`SwBatPdNoteOk` 中记录 `Now` 并 trace `LastPdOkTickLo`（`:638-640`）；`SwBatUsbcStart` 每次启动清零（`:1435`）。
  - 新增 `PD_UP_FRESH_MS 10000u`（`:172`）与 `SwBatPdUpFresh(Dev, Now)`（`:626-630`）：`LastPdOkTick != 0 && Now >= LastPdOkTick && Now - LastPdOkTick < 10000`（严格小于 10 s；到 10 s 的下一个 500 ms poll 即过期）。
  - `SwBatDockPoll` 退避分支（`:1036-1049`）：仅当 `Dock.configured && SwBatPdUpFresh` 才 `SwBatDpSetUp(TRUE, Dock.dp_status)`；否则若 `DpUp` 仍为真，trace `DpUpStale=1` 并 `SwBatDpSetUp(FALSE, 0)`。
  - `SwBatUsbcPoll` 退避分支（`:1244-1256`）：同一 10 s 规则（Host/DP Alt 路径）。
  - 启动 trace：`PdUpFreshMs=10000`、`DpUpStale=0`（`:1454-1455`）；`DpUpStale=1` 表示发生过“PD 读已超过 10 s 未成功而停止续命”。trace 是粘滞值，属事件标记。
- 保留：S1–S5、`PdPoll`/`PdReset`（默认 1/0）、`AdoptInheritedDp`（默认 1）、`HubResend`（默认 0）、`AdoptInheritedDp` 路径、Dock 状态机、`DpUp` 重发（健康时仍每 500 ms 重发）、`SwBatPdNoteOk` 清错误/退避逻辑。
- 行为变化（预期）：
  - PD 正常时：插拔底座仍由 `SwBatUsbcPoll` 的 GoneStreak/角色状态机清除 `DpUp`，健康 I2C 下拔底座约 1 s 内 `DpAltUp` 变 0；不依赖 10 s 路径。
  - PD 退避时：从“最后一次成功 PD 读”起，到 10 s 后的首个 500 ms poll（即 10.0–10.5 s 内）`DpUp` 变 0；之后不再刷新。KMD 仍可通过 AUX HPD / EDID 识别真实底座；KMD 的 gate（`dock.c` F13.4 当前 `gate = up || DockHpd || !HpdProbed || reprobe`）本就不只依赖 DpUp。**KMD 39.17 的 B1 应按“新鲜 DpUp / 锁存 AUX HPD / EDID”多证据判定，不要要求 SB 在 I2C 挂住时仍保持 DpUp 常新**。

**B9：版本号**

- `DriverEntry` 的 `DriverVersion` trace 由 28 改为 **30**（`:1991`）；`switchbattery.inf` 的 `DriverVer = 12/18/2026,1.0.0.30`（与包版本一致）。

### 8.3 SB 1.0.0.30 构建、产物与校验

| 文件 | 大小 | SHA-256 |
|---|---:|---|
| `build/switchbatt-30-pkg/switchbattery.sys` | 62,880 | `80756ABB24EA4C48125B55E8CCC8FB413130D225715722E8B29CA705B97ACFE2` |
| `build/switchbatt-30-pkg/switchbattery.cat` | 2,455 | `BF77FDD1FE8EAC4FF5968EA30C17E3BFF420740D81AFCA386D2E0C143EE6A529` |
| `build/switchbatt-30-pkg/switchbattery.inf` | 1,184 | `DA07EACABC239D63DC6F64FBC69DFD6E7E450676FBA57E6CBDD8DAEF6F76D809` |
| `build/switchbatt-30-pkg/switchbattery.c` | 79,960 | `5DD984E4E2969A1C4C628C80B707039BF61142B0B856E38008CA193A4177BB93` |
| `build/switchbatt-30-pkg/bm92_dock.h`（未变） | 16,524 | `CC058D50B5F218C669BBC84AD9B5BCFEF56136636764485FF23A83533E9D5B23` |
| `patches/switchbattery-1.0.0.29.patch`（28→29） | 9,383 | `51E4698CED9BE2E106D0F4EA2039FCE5FFD586656B23FF10915E2AC4FF34D927` |
| `patches/switchbattery-1.0.0.30.patch`（29→30） | 4,757 | `E859FAF1B078DAA491D38DD11CF5BCF27712BE667D722317C4BFF03C6CB2A4E5` |

- 构建：`build/patch-sb30.py`（从 `switchbatt-29-pkg` 生成 `switchbatt-30-pkg`，29-pkg 保持不动）+ `build/build-sb30.ps1`；工具链/参数与 29 相同（`clang-cl` + WDK 10.0.26100.0/KMDF 1.15 + `lld-link /driver /machine:arm64` + `signtool wide.pfx` + Inf2Cat 10_VB_ARM64）。编译 0 error/0 warning（`/W0`，无输出）；Inf2Cat Errors/Warnings None；签名成功（测试根不受信任属预期）。
- 单元测试：`build/switchbatt-test/test-bm92-dock.exe` → **`ALL BM92 DOCK TESTS PASSED`**。
- Patch 校验（临时目录）：`switchbattery-1.0.0.30.patch` 反向 apply 到 30 源码后精确等于 29（c/h hash 均匹配）；`switchbattery-1.0.0.29.patch` 正向 apply 到 28 基线（`switchbatt-test/switchbattery.c` = 28 + `sb27-base/bm92_dock.h` = 28）后精确等于 29（c/h hash 均匹配）。在 publish 快照内实测完整链路：30 → 反向 30 → 29（hash 匹配）→ 反向 29 → 28（与 HEAD 逐行一致）→ 正向 29 → 正向 30 → 30（hash 匹配）；`git apply --check --reverse` 对 30 与 swbatt-v6 均通过。
- `build/switchbatt-test/` 版本副本：`switchbattery-1.0.0.29.c`、`switchbattery-1.0.0.29-CE7E70D4.sys`、`bm92_dock-1.0.0.29.h`、`switchbattery-1.0.0.30.c`、`switchbattery-1.0.0.30-80756ABB.sys`、`bm92_dock-1.0.0.30.h`。`publish/patches/` 副本按既有约定为 CRLF（与 27/28 一致），其字节 hash 与根 `patches/` 的 LF 版本不同；上表为根 `patches/` 的 hash。
- 未上机：以上为源码/编译/静态/单元/patch 校验结果；**未部署、未重启**。

### 8.4 下个 boot 判读（SB 1.0.0.30）

**版本/健康**

- `HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters`：`DriverVersion=30`（`0x1e`）；`PdUpFreshMs=10000`（`0x2710`）；`DpUpStale=0`；`LastPdOkTickLo` 随 PD 成功读前进；`PdFailures=0`、`PdI2cError=0`、`LastGaugeError=0`、`LastChargerError=0`、`Cap=99/100`。
- `tegra210i2c`：`I2C_C000_Timeouts` 稳定不增；`LastErrorAddr` 不再轮换 0x18/0x36/0x6B。

**DpUp / 拔底座（核心）**

- 健康 I2C（默认）：插底座 → `DpAltUp=1`、`DockConfigured=1`、`DockPhase=10`；拔底座 → `UsbcStatus1` 的 INSERT 清除、`UsbcState` 变化，约 1 s 内 `DpAltUp=0`、`DpUpStale` 保持 0。
- PD 退避场景（I2C 坏）：`PdFailures` 增、`PdI2cError=0xC00000B5`；从最后一次成功 PD 读起，**10 s 后的首个 poll（10.0–10.5 s）** `DpUpStale=1` 且 `DpAltUp=0`；之后 `DockPdBackoff=1` 持续但不再把 `DpUp` 刷新为 1。若之后恢复读成功，`LastPdOkTickLo` 更新，下一 poll 重新按 `Dock.configured` 恢复 `DpUp=1`。
- KMD 侧：`DockDpUp` 在 healthy 时仍应 =1；拔底座后应随回调变 0；KMD gate 使用锁存 HPD / EDID 时，不应因 SB 的 10 s 过期而误判真实底座离线（原 F13.4 已用 `DockHpd`）。KMD 39.17 B1 的多证据判定与 SB30 兼容；**不要让 KMD 等待逻辑依赖 SB 的 DpUp 常新**。

**swbatt（未改，仍 v6）**

- `bat.txt` 预期：`gauge=FAIL`、`input=FFFFFFFF`、`soc_dC=-1`、`pcb_C=-1`、`fan=100`；`fan=100` 是读不到温度时的 fail-safe，**不代表 I2C1 更进一步变坏**。
- 过温/耳机：仍无软件保护（依赖未知的硬件 SOC_THERM）；耳机切换仍失效；`UsbStart` 仍不为 OTG 供电。若观察到 `fan` 不是 100 或 `gauge=ok`，反而说明 swbatt 仍在直接访问 I2C1（异常，需排查是否加载了旧版）。

### 8.5 swbatt v7 评估：**暂不建议改**（保留 v6）

**结论**：本轮不构建 v7，不改 swbatt。原因不是“没时间”，而是当前 ACPI/UEFI 下没有**不碰 I2C1 控制器**且可验证的 SoC 温度来源；强行实现会把 I2C1 稳定性重新置于风险中，收益小于风险。

**事实依据**

1. **当前 UEFI v4 DSDT 没有 TMP451 的 SPB 连接**：`build/dock-kit-20261217/source/Dsdt.v4.asl` 中 I2C1 只给 `BAT0` 暴露 `0x36`（gauge）、`0x6B`（charger）、`0x18`（BM92T）三个 `I2cSerialBusV2`；`AUD0` 在 v4 里也去掉了 codec 0x1C 连接；没有 `FAN0`/`SWOA0401`/`CPUC` 节点。当前部署 UEFI 为 v4（`notes/dock-status-20261217.md`），故：
   - SB 的 SPB target 只能打开 `0x36/0x6B/0x18`；`SwBatOpenTarget` 用 `\Device\RESOURCE_HUB\<id>`，目标地址在 ACPI 连接里固定，不能改地址访问 0x4C；
   - SB 目前没有自定义 IOCTL（只处理 battc IOCTL），也没有 TMP451 目标；仅加 SB IOCTL 仍读不到 TMP451；
   - swbatt 无 ACPI 连接，无法自己用 SPB 打开 0x4C；直接 MMIO 操作 I2C1 正是 v5 的 H2 嫌疑，v6 已去掉，不能回退。
2. **直接 I2C1 控制器访问不可接受**：v5→v6 后 I2C1 恢复（`Timeouts` 稳定、gauge/charger 错误=0），H2（swbatt 抢占控制器）是最高可能因果；v7 若重新引入任何直接访问，等于回滚本轮最重要的修复。
3. **SOC_THERM MMIO 不是现成低风险方案**：`SOC_THERM_BASE=0x700E2000`，但需要 CAR 时钟、TSENSOR 校准（fuse）和寄存器定义；本仓库只有 hekate 的基址定义，没有 L4T 驱动/寄存器文档，UEFI 是否配置 `THERMTRIP` 也未知（审计 §11 不确定项 8）。在未上机验证前写 MMIO 读温度风险高（可能读错误值触发误关机，或访问未时钟化模块）。
4. **风扇本身是 PWM，不是 I2C1**：`SetFan` 写 `0x7000A000`；v6 在温度读失败时已 fail-safe 到 **100%**（`swbatt.c:1868-1871`），当前过温风险主要由“风扇常转”+（未知的）硬件 THERMTRIP 承担；软件关机缺失是已知取舍（审计 §10）。
5. **电池温度不能替代 SoC 温度**：MAX17050 的 `Temp` 是电池包温度，且 SB 现在能读；但高负载时 SoC 可远高于电池温度，用电池温度降风扇会降低散热安全裕度；用 SB trace 传电池温度给 swbatt 做关机也不是 SoC 过温保护。**不建议**用它替代 TMP451。

**后续可行方案（需要 ACPI/UEFI 改动，另立任务；本次不执行）**

1. **DSDT**：在 `Dsdt.v4.asl`（以及/或 rail/OLED DSDT）把 TMP451 暴露为 SPB 客户端：优先在 `BAT0._CRS` 增加第 4 个 `I2cSerialBusV2 (0x004C, ControllerInitiated, 100000, AddressingMode7Bit, "\\_SB.I2C1", 0x00, ResourceConsumer, , Shared, )`；或恢复 `FAN0`/`SWOA0401`（0x4C 连接）并让 SB 以第 4 连接打开。注意原 stock DSDT 里 0x4C 是 `Shared`（FAN0/CPUC 共用），不要设 `Exclusive`。
2. **SB 1.0.1.0（或 1.0.0.31）**：`PrepareHardware` 取第 4 个连接 `TempId`，`SwBatOpenTarget` 打开；在 10 s 电池 timer（不要 500 ms）读 TMP451 remote（0x01/0x10）与 local（0x00）；trace `SocTempDeciC`/`PcbTempC`/`SocTempTickLo`；在 SB 内实现过温关机（如 `socDeciC >= 850` 连续 3 次 → `ZwInitiatePowerAction`）；可选提供只读 IOCTL / 设备接口给 swbatt/用户态。
3. **swbatt v7**：保持 `Transfer`/`PdRead`/`PdReadBytes` 全部 I2C1-off；从 SB IOCTL（或 SB 写的 `SocTempDeciC`+tick，带新鲜度检查）取温度；恢复 `FanForTemp` 曲线与软件过温关机；读失败时继续 fail-safe 100% 风扇。不要直接碰 I2C1 控制器。
4. **验证/回滚**：改 DSDT 后需重建/刷 UEFI（本次范围外；当前 UEFI v4 备份 `build/ucefi/TEGRA210_EFI-baseline.fd`，`98A1E6CD…`）；新 TMP451 SPB 客户端会与 gauge/charger/BM92T 共享 I2C1，需多次冷启动确认 `I2C_C000_Timeouts` 不增；任何异常回滚到 v6 + 原 UEFI。耳机切换（ALC5639 0x1C）同样需要 ACPI 连接，优先级低于过温；可后续再加。

**风险摘要**：DSDT/UEFI 改动与刷机风险 > 当前 v6 的“风扇 100% + 软件过温失效”风险；在 KMD 39.17 调试期间不应同时引入 I2C1 新客户端和 UEFI 变更。故 **v7 暂不建议改**；待 KMD 稳定、UEFI 变更窗口可用时，再按上述 1→4 执行。

### 8.6 本任务改动文件与边界

- 源码/构建：`build/patch-sb30.py`、`build/build-sb30.ps1`、`build/gen-patch-sb30.py`、`build/gen-patch-swbatt-v6.py`、`build/switchbatt-30-pkg/`（新产物；`switchbatt-29-pkg` 未改）。
- patches：`patches/switchbattery-1.0.0.29.patch`、`patches/switchbattery-1.0.0.30.patch`、`patches/swbatt-v6.patch`；并同步 `publish/patches/`。
- publish 快照：`src/switchbattery/switchbattery.c`、`src/switchbattery/bm92_dock.h`（= 1.0.0.30）、`src/swbatt/swbatt.c`（= v6）、`notes/fix-switchbattery.md`、`DRIVER_SOURCES.md`；**未 commit/push**。
- 未改：KMD 任何文件、UEFI/DSDT、注册表、卡、系统、部署脚本；未部署/未重启/未改卡/未 push。
