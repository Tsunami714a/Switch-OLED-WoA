# switchbattery 1.0.0.27 修复说明（USB/HubOn + PD/I2C + DpAlt + 双 Battery）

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

## 2. 修复内容（对照 Claude F4/F5/F10/F11、audit-dock-usb F1–F6、battery-audit）

### 2.1 HubOn 重发：默认关闭 + 严格门控（Claude F4/F5、F1/F2/F5/F9）

- **默认关闭**：`SwBatUsbcStart` 读 `HubResend`（默认 **0**）和 `HubResendMax`（默认 **2**，上限 8）；不配置时**完全不重发**。原先每 ~5s 无条件重发、函数内 static 计数（`HubResendPolls/HubResends`）已删除。
- **严格门控**：仅在 `HubResend=1` 且同时满足 `DpAllowed`、`Usbc==UsbcSink`、`Dock.phase==SwDockReady`、`Dock.configured`、`!Dock.old_hub`、`DockResendCount<HubResendMax`、**真实 HPD 上升沿**（`Dock.dp_status & BM_DP_SIGNAL_ON` 且上一 poll 为低）时重入 `SwDockHubDelay`；不再用定时器。
- **retries**：进入 Ready 成功、开始重发、重发失败三条路径均清零；`SwDockHub` 成功分支加 `retries=0`，避免跨 Ready 累计到第 11 次 busy 后 `SwDockFail`。
- **不因重发 Fail/掉 DP**：`SWDOCK_STATE` 新增 `resending/resend_failed`；`SwDockFail` 在 `resending` 时只恢复 `Ready`、保持 `configured=1`、`hub_ready=!old_hub`、`retries=0`、置 `resend_failed=1`（trace `DockHubResendFailed`），不置 Failed、不清 configured；重发成功清除 `resending`。`DockResendFailed` 之后 `SwBatDPsetUp` 仍用当前 HPD 状态，不强制掉 DP。
- **校验 Hub 回复**：`case SwDockHub` 要求 `v[0]==8` 且 `SwDockNintendoReply(v,8,0x20)`（同时校验 `v[1]==0x40`、`v[2]==0`、`v[3]==0x7e`、`v[4]==5`、`v[6]==2`、`v[7]==0x21`）；长度/message 不符不再当 Hub 成功。
- **HPD/Attention 不误解析**：重发窗口内任何 VDM/Attention 导致 `SwDockReply`/`SwDockTick` 失败时走 `resending` 恢复 Ready（不 Fail、不掉 configured），`DockHubResendFailed` 记录；`old_hub` 跳过重发；`HubOn` 初始发送仍只在 `SwDock` 已 docked（`UsbcSink`/insert）或 `SwBatDpAltEnter` 检测到 Nintendo dock 时发生。
- **幂等风险**：默认关闭；`HubResend=1` 只用于实测一次/少量（max 2）HPD 恢复；确认 dock 不因重复 HubOn 重置 hub 前不要长期开启。
- 预期 trace：默认 boot: `HubResendEnabled=0`、无 `DockHubResend`；开启后：`DockHpdEdge=1` → `DockHubResend`/`DockHubResendCount`，成功回 `DockPhase=0xA`；失败见 `DockHubResendFailed`，`DockPhase` 仍 0xA、`DockConfigured=1`。

### 2.2 StopStep / Failed 恢复 / 热插拔心跳（Claude F11、F7/F8）

- `bm92_dock.h` 新增 `failed_at`、`stop_retry`：
  - **StopStep 超时**：原 `now>=deadline` 直接 `SwDockTimeout`（owner 永不释放）；现在未插入 → `SwDockStopped`；已插入 → 先补发一次 `Abort(0x0101)`/`ExitDp(0x3b3b)`，再超时强制 `SwDockStopped`（清 owned/stopping/configured）。
  - **Failed 恢复**：`SwDockTick` 对 `SwDockFailed` 设 `failed_at=now+5000`，5s 后 `SwDockStopped` 释放 owner，下一次 poll 可重新 `SwDockBegin`；不再永久卡 Failed。
  - **继承 DP_EN**：`SwDockBegin` 发现 `dp&0x8000` 时不再返回 Busy 死循环，而是置 `stopping/dp_owned` 并发 `ExitDp`，随后走 StopStep 超时/重试。
- `SwBatDockPoll`：传 `Stop = Dev->Stopping || (Usbc != UsbcSink)`；`DpAlt=0` 时也以 Stop 方式收尾；`SwBatEvtSelfManagedIoCleanup` 在停 timer 后、释放 DP callback 前尝试最多 6×100ms 停止 dock，仍 owned 则 `SwDockStopped`。
- **热插拔心跳**：per-device `DockHeartbeat`（每 10 poll trace 一次 `DockHeartbeat`）、`DockI2cErrors`、`DockResends`、`DockResendCount`、`DockHpdPrev` 全部移入 `SWBAT_DEVICE`（不再函数内 static）；`SwBatUsbcStart` 清零。
- 不再每 poll 用旧 `dp_status` 强行 `DpAltUp=1`：`SwBatDockPoll`/`SwBatUsbcPoll` Host/`SwBatDpAltEnter`/`DpAltCheck` 均按 `BM_DP_SIGNAL_ON`（真实 HPD）决定 Up；重发期间保留 configured，但不会伪造 HPD。Host 侧若 HPD 在一次性进入尝试后才升起，Host 分支会重读 `BM_DP_STATUS` 并更新 Up。

### 2.3 DockInputDone / Sink 输入限流（Claude F10；audit F3/F6）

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

## 4. 验证步骤（部署后由 lead/用户执行；本次未做）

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

- 1.0.0.27 实机加载（lead/用户决定；不要自动重启）；优先验证 `DpAlt=0` 的 I2C 隔离与默认 off 下的 `DpAltUp`/`DockHeartbeat`。
- 若 `DpAlt=0` 后仍 `LastErrorAddr=0x18`/`Timeouts` 增长：转查 `tegra210i2c`/BM92T 硬件/固件复位（本次范围外）。
- 若 HubOn opt-in 验证成功且 dock 幂等：再决定是否将其作为默认恢复；当前保持默认关闭（F5 安全）。
- 双 Battery 的 INF 如要纳入发布，需要受信签名/部署流程；本次只提供文件和步骤。

## 6. 参考

- `F:\switch-woa\notes\claude-dock-audit-20261218.md`（F4/F5/F10/F11）、`dock-usb-audit.md`、`battery-audit.md`
- `F:\switch-woa\notes\dock-usb-findings.md`、`dock-status-for-gemini-20261217.md`
- `F:\switch-woa\build\switchbatt-test\`（源码、测试、备份、1.0.0.26/27 产物）
- `F:\switch-woa\build\switchbatt-27-pkg\`（1.0.0.27 包）
- `F:\switch-woa\build\swbatt-classfix\`（双 Battery INF/说明）
- `F:\switch-woa\patches\switchbattery-1.0.0.27.patch`
- `F:\switch-woa\build\i2c-drv\tegra210i2c.c`、`...\drv-up1205\...\tegra210i2c.c`（现有 `TegraI2cBusClear`）
