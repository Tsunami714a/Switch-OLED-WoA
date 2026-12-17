# 底座 USB hub 不枚举排查（dock-usb）

日期：2026-12-17 夜
范围：`F:\switch-woa\build\switchbatt-test\switchbattery.c`、`bm92_dock.h`、WinX 上游 `11f0045`/`c029710`、USB 拓扑与历史会话。
约束：本轮只读（SSH 查询、读代码/注册表/会话日志），未重启 Switch、未改卡、未替换驱动、未 pnputil/restart-device。当前实机是 **U盘直插、无底座**，所以实机 `Dock*` 值大多是 1.0.0.19 那次底座的残留；结论主要靠历史会话中的底座轮次。

## 0. 结论摘要

1. **`HubOn` 不是没发，也不是 payload/`old_hub` 错了。** 1.0.0.19/1.0.20/1.0.21/1.0.23 底座轮次都有 `DockPhase=0xA`、`DockConfigured=1`、`DockHubReady=1`、`DockNintendo=1`；`DockHubReady=1` 只可能来自 `bm92_dock.h` 的 `d->hub_ready=!d->old_hub`，即 `old_hub=0` 且 Hub VDM 收到 0x20 回复且 `v[5]&1` 清零。`DockHubReady=1` **不等于 USB hub 已枚举**。
2. **Hub 只在 1.0.0.19 首次底座启动时真正枚举过一次**（20:13:30，`USB\VID_057E&PID_200C` Started）。同一驱动下，**20:19:36 用户拔掉 DP 线缆后 hub 变 Disconnected**；之后 1.0.0.20/21/23 多轮底座启动虽仍 `DockPhase=10/DockHubReady=1/UsbcState=2`，hub **再未 Started**。
3. **最可能根因**：`HubOn` 只在状态机进入 `SwDockReady` 前发一次；`SwDockReady` 阶段 `SwDockTick` 只读 `0x18`（DP status），**从不重发 HubOn**。如果发送时 DP/HDMI 线未接、HPD 低、或之后线缆被拔导致 dock 关掉 hub，后面即使 HPD 恢复（历史中 `DockHpd=1, DockOpenStatus=0` 时 hub 仍 Disconnected）也没有任何重发，hub 就永远起不来。**1.0.0.19 首次 boot 时 DP 线是接着的 → hub 起来了；拔线后 hub 掉；后续 boot 时线没接/HPD 低，HubOn 虽被 ack 但 hub 不起来；后来 HPD 恢复，仍然不重发。** 这条时间线与所有观测一致，但“HPD 绝对门控”还缺一次带 trace 的验证。dock-display 已核对：20:13 hub 起来时 KMD 是 build26，没有成功的 open_port/DP link，`Generic Monitor Disconnected`；因此 hub 起来**不是 KMD open_port/DP link 的结果**（见第 7 节）。
4. **次要差异**：本地 `SwBatUsbcPoll` 在 Sink 转换时**没有**像 WinX 上游那样调用 `SwBatConfigureSink`（上游在 Sink 就设 3000 mA 输入限流）；本地等到 `DockReady` 才设（`SwBatDockPoll:871-876`），也就是 **HubOn 先于输入限流**。dock 自带电源，这更可能不是 hub 不枚举的主因，但建议对齐上游。
5. `USB\VID_0000&PID_0002` Problem 43 是 hub 没起来/其下端口描述符失败后的二级现象，先修 hub 枚举；UEFI/XUSB 侧在 20:13 已成功枚举过该 hub，**不是“XUSB 完全没工作”**。

## 1. 当前实机快照（只读，1.0.0.23 + U盘直插）

- `switchbattery.sys` = `4ACAEA78D9DB42EC...`（1.0.0.23）；`1.0.0.24` (`0D6249B4...`) 已 pending，尚未生效。
- `UsbcState=0`、`UsbcBqReg01=0x10`、`UsbcStatus1=0x4580`、`UsbcStatus2=0`、`DockPhase=0xa`、`DockConfigured=1`、`DockHubReady=1`、`DockNintendo=1`、`DockLanes=2`、`DpAltUp=1`、`DpAltDpStatus=0`、`DpAltStep=0xa`、`DockHpdPin=0x170`。
- USB：`USB\VID_057E&PID_200C\MSFT20FW1000` Disconnected；`USB\VID_0000&PID_0002` ×4 Disconnected；`ACPI\PNP0D10\0`、`USB\ROOT_HUB30` Started；DiskDrive 只有 SD。
- 当前 `Dock*` 值不能作为“底座正在工作”的证据：无底座、`UsbcState=0`，是 1.0.0.19/1.0.20 残留。**下结论必须用带底座的会话时间线**（第 2 节）。

## 2. 底座轮次时间线（从 `session-fa5ee749` 工具结果提取；seq/turn 为会话内定位）

| 时间/轮次 | 驱动/状态 | Dock 参数 | USB hub | 备注 |
|---|---|---|---|---|
| 1.0.0.18（turn 108/109/110） | `DockPhase=0xb`，`DockProtocolStatus=0xc000000d`，`Configured=0`，`HubReady=0` | 失败 | Disconnected | `SwBatDockWrite` 还是 `SwBatWriteRegs`（>2 字节失败）；1.0.0.19 改用 `{Reg,data}+SwBatWriteBlock` 后通过 |
| **1.0.0.19，20:13:30（turn 113, seq 13001）** | `DockPhase=0xa`，`ProtocolStatus=0`，`Configured=1`，`HubReady=1`，`Nintendo=1`，`Lanes=2`，`UsbcStatus1=0x4580`，`DpAltUp=1`，`DpAltDpStatus=0`；KMD build26：`DockStatus=0`、`Generic Monitor Disconnected`、无成功 open_port/link | 成功 | **`VID_057E&PID_200C` Generic USB Hub Started** | 首次 HubOn 真正生效；U盘未进 DiskDrive，`VID_0000` Problem 43 已存在；hub 不是 KMD open_port 的结果 |
| **1.0.0.19，20:17:57 → 20:19:36（turn 114, seq 13035）** | 同上 `DockPhase=0xa/HubReady=1/Configured=1` | 成功 | **Disconnected** | 用户 20:17:57 消息“我拔掉了DP线缆”，20:19:36 hub 变 Disconnected；驱动未变 |
| 1.0.0.20 启动，20:27+（turn 115/118/119/124/126） | `DockPhase=0xa`、`HubReady=1`、`Configured=1`、`Nintendo=1`、`Lanes=2`；`UsbcState=2`（turn 119） | 成功 | Disconnected，从未再 Started | `HubReady=1` 但 hub 不枚举；`DockOpenStatus=0xc00000a3`（KMD claim 失败，与 hub 无关） |
| 1.0.0.20/21 后续（turn 129/130） | `DockHpd=1`、`DockOpenStatus=0`、`DockHpdValue=0x170`、`DockHpdRead1=0` | 成功 | **仍 Disconnected** | **HPD 已经恢复为 1，hub 仍不回来；此时没有 HubOn 重发** |
| 1.0.0.23 底座轮次（turn 133/135） | `DockPhase=0xa`、`HubReady=1`、`UsbcState=2`、`DpAltUp=1` | 成功 | Disconnected | 之后用户换回直插 U盘；仍无 HubOn 重发 |

关键点：**唯一一次 Started 之后，驱动版本/状态机对 HubOn 的行为没有变化**（1.0.0.20 只改了 DP 重通知和 Sink 旧通知分支；1.0.0.21 加了 port power，1.0.0.23 改了 SPDSRC 容错，都不影响 `SwDockTick` 的 HubOn 路径）。变化的是 **DP 线缆/HPD 状态** 与 “Ready 后不再重发”。

## 3. 代码路径与行号

本地 `F:\switch-woa\build\switchbatt-test\bm92_dock.h`（与 WinX 11f0045/c029710 的 `WindowsDrivers/t214/Hoag/drivers/SwitchBattery/src/bm92_dock.h` 仅 `SwDockBoardLanes(Aula)` 4 vs 2 的差异，lead 已核对）：

- `59-74` `SwDockSend`：写 `0x60` VDM 后发 `0x1111` 命令，进入 `SwDockVdm` → `SwDockAccept` → `SwDockReply`。
- `225-231` `SwDockQueryNintendo` 回复：`old_hub=(v[11]&2)!=0`；随后发 Led；Led 回复后 `phase=SwDockHubDelay; not_before=now+500`。
- `232-240` `SwDockHub` 回复：`v[5]&1` 时 `HubRetry`（10 次/250 ms）；否则 **`hub_ready=!old_hub; phase=SwDockReady`**。
- `245-258` `SwDockTick`：`SwDockReady` 时**只做 `((status>>8)&3)!=2` 检查和 `SwDockRead16(0x18,&dp_status)`**，**没有再次发 HubOn 的路径**；`296-297` 只在 `HubDelay/HubRetry` 发一次 Hub。
- `290-295` `ConfigureDp`：DP 配置完成 → `QueryNintendo` → Led → Hub；即 **HubOn 在 DP 配置之后、Ready 之前只发一次**。

本地 `switchbattery.c`（当前工作源码）：

- `829-880` `SwBatDockPoll`：
  - `840`：`Usbc != UsbcSink && !Dock.owned` 时提前返回（当前直插即此路径，`Usbc=0`；底座时 `Usbc=2`，正常进入）。
  - `846-855`：读 `BM_ALERT_STATUS`、`BM_STATUS1`，调用 `SwDockTick(..., KeQueryInterruptTime()/10000, FALSE)`。
  - `856-863`：仅在 phase 变化时 trace `DockPhase/DockProtocolStatus/DockLanes/DockNintendo/DockConfigured/DockHubReady`。
  - `864-870`：`Dock.configured` 时每 500 ms 重发 `SwBatDpSetUp(TRUE, dp_status)`（这是 1.0.0.20 为 KMD 回调晚注册加的）。
  - `871-876`：`Dock.phase==SwDockReady` 时才首次调用 `SwBatConfigureSink`（设 BQ 输入限流）；**在 HubOn 之后**。
  - **没有任何在 Ready 后重发 HubOn / 重新进入 HubDelay 的逻辑。**
- `1007-1010`：`SwBatUsbcPoll` 的 Sink 转换只 `Dev->Usbc=UsbcSink; DockInputDone=FALSE`，**未调用 `SwBatConfigureSink`**。
  - WinX 上游 `11f0045` 同位置（`notes/dock-usb-work/switchbattery-upstream-11f0045.c:571-574`）：`Status = SwBatConfigureSink(Dev); SwBatTrace("UsbcSinkStatus"); if(NT_SUCCESS) Dev->Usbc=UsbcSink;`。
- `1103-1112` `SwBatEvtUsbcTimer`：`SwBatUsbcPoll` → `SwBatDockPoll`；Dock 状态机只在 `UsbcSink` 或 `Dock.owned` 时跑。
- `SwBatDockWrite`（`791-803`）：已改为 `{Reg}+SwBatWriteBlock`，支持 9/13 字节 VDM；1.0.0.19 起 `DockPhase=10` 证明它工作。

WinX `bm92_dock.h` 的 HubOn/old_hub 逻辑**与本地完全相同**，所以不是“忘了移植某条分支”。`old_hub` 的注释（238-240）明确：旧 dock 固件需要 USB device role，host-only XUSB 无法宣称 hub 可用，只能保证 DP；但当前观测 `DockHubReady=1` 说明 `old_hub=0`，本次不是 old_hub 门控。

## 4. 根因判断（按证据强度）

### 4.1 主因（高置信度，机制上确定；HPD 门控强度需一次验证）

- `HubOn` 是**一次性**的（`bm92_dock.h:232-240, 296-297`；`SwDockReady` 后无重发）。
- 1.0.0.19 首次底座启动：DP 线连接，HubOn ack，hub Started；此时 KMD build26 **没有**成功的 open_port/DP link（`DockStatus=0`、`Generic Monitor Disconnected`），所以 hub 不是 KMD 开 DP 后才起来的。
- 20:17:57 用户拔掉 DP 线缆，20:19:36 **同一驱动**下 hub 变 Disconnected；`DockHubReady` 仍为 1。说明 dock 固件/状态在 DP 掉线时把 hub 关了，而 Windows 侧没有“重新使能 hook”。
- 之后多次 boot：`DockPhase=10/HubReady=1/UsbcState=2` 说明状态机仍在跑且 HubOn 得到 ack；但**要么 boot 时 HPD 仍低**（DP 线未接），**要么 HubOn 已过一次**；等后来 `DockHpd=1` 时，`SwDockReady` 分支不会再发 HubOn，所以 hub 永不返回。
- 因此最小修复不是改 `bm92_dock.h` 的 HubOn 字节，而是**在 Ready 后按条件/周期重新进入 Hub 发送流程**。

### 4.2 次要（低置信度，但应对齐 WinX）

- Sink 转换未先调 `SwBatConfigureSink`，导致 HubOn 发送时 BQ 输入限流还是默认值，Ready 后才设 3000 mA。dock 自带电源，理论上不决定 hub 枚举；但这是本地与 WinX 上游唯一明显的 Sink 路径行为差异，建议顺手对齐，减少变量。
- 1.0.0.19→1.0.0.20 的“每 500 ms 重发 DpSetUp”只影响 KMD 回调，不直接改 USB；目前没有证据表明它导致 hub 掉线（hub 掉线发生在 20:19 用户拔 DP 线，1.0.0.20 还没上）。

### 4.3 排除项

- **不是 HubOn 没发/写错长度**：DockPhase=10、DockHubReady=1、Nintendo=1、Configured=1；1.0.0.18 失败在 0xC000000D，1.0.0.19 改 `SwBatWriteBlock` 后通过。
- **不是 old_hub 反了**：`hub_ready=!old_hub`，观测 1 ⇒ old_hub=0；若要确认，需在 Ready 时 trace `Dock.old_hub`（见 5.3）。
- **不是 UEFI/XUSB 完全未启动**：XHC0/ROOT_HUB30 Started，同一 UEFI 下 hub 20:13 成功枚举过一次；`XFW0` Problem 28 是已知正常项。
- **不是 dock 需要 Switch 端口供电**：带自身电源的底座不需要 PX3/PK5/BQ OTG（本轮直插 U盘 port power 是另一条线）。
- **不是“KMD open_port/DP link 成功后 hub 才起来”**：20:13 hub Started 时 KMD build26 没有 open_port/link（dock-display 核对）；1.0.0.19→1.0.0.20 的 HubOn 路径本身未改。
- `USB\VID_0000&PID_0002` Problem 43 是 hub 不稳定/端口描述符失败的伴随现象；hub 恢复后再评估 U盘本身。

## 5. 最小补丁方案（建议由 lead 在 USB 启动修复后合并进下一版）

### 5.1 主补丁：`SwDockReady` 后周期重发 HubOn（`switchbattery.c`）

位置：`SwBatDockPoll`（当前 829-880），在 `SwDockTick` 之后、`SwBatDpSetUp` 之前。

在 `SWBAT_DEVICE` 增加（或复用现有计数）：`ULONG DockHubPolls; ULONG DockHubResends;`。

```c
/* 在 SwBatDockPoll 内，now 复用给 SwDockTick 的同一个时间戳 */
ULONGLONG Now = KeQueryInterruptTime() / 10000u;
Before = Dev->Dock.phase;
Result = SwDockTick(&Dev->Dock, &Io, SwBatAula, Alert, S1, Now, FALSE);
/* ...现有 phase 变化 trace... */
if (Dev->Dock.phase == SwDockReady) {
    if (++Dev->DockHubPolls >= 10) {           /* 10 * 500 ms = 5 s */
        Dev->DockHubPolls = 0;
        SwBatTrace(L"DockHubResend", ++Dev->DockHubResends);
        Dev->Dock.phase = SwDockHubDelay;      /* 让 SwDockTick 重新发 SwDockHub */
        Dev->Dock.not_before = Now + 100;      /* 100 ms 后；HubDelay 分支使用同一 ms 时基 */
        Dev->Dock.deadline = Now + 5000;       /* 关键：SwDockTick 在 switch 前检查 deadline，
                                                  旧 deadline 已过期会立即 SwDockFail(Timeout) */
    }
} else {
    Dev->DockHubPolls = 0;
}
```

- `SwDockTick` 下一次 poll 会走 `case SwDockHubDelay` → `SwDockSend(SwDockHub)` → 写 0x60 + 0x1111 → `SwDockVdm/Accept/Reply` → 回到 `SwDockReady`；`Dock.configured` 保持 1，`SwBatDpSetUp` 重通知不中断，`DockInputDone` 保持。
- `Dock.not_before` 与 `SwDockLed` 的 `now+500`、`SwDockHubRetry` 的 `now+250` 同一时基（`KeQueryInterruptTime()/10000`，单位 ms）；`Now+100` 实测若太短可改 `Now+250`。
- **风险**：HubOn 重发可能让 dock 重新协商/短暂扰动 DP；若实测掉显示，可改为 **10-15 s**，或改为“只在 HPD 由低变高时重发”（需要 HPD 可读，见 5.4）。先按 5 s 做一次验证。
- 该补丁只改 `switchbattery.c`，不改 `bm92_dock.h` 状态机语义；即使 HPD 仍低，重发也无副作用（hub 继续不亮，等 HPD 上来后下一次重发即可）。

### 5.2 次要对齐：Sink 转换时先设输入限流（可选，与 5.1 同版或后一版）

`switchbattery.c:1007-1010`：

```c
if (Dev->SinkStreak >= USBC_STREAK) {
    Status = SwBatConfigureSink(Dev);
    SwBatTrace(L"UsbcSinkStatus", (ULONG)Status);
    if (NT_SUCCESS(Status)) {
        Dev->Usbc = UsbcSink;
        Dev->DockInputDone = TRUE;   /* 已在 Sink 设过，Ready 不再重复 */
    }
}
```

同时把 `SwBatDockPoll:871-876` 的 Ready 首次配置保留为 `if (!DockInputDone)` 兜底。与 WinX 上游 11f0045 的 Sink 路径一致。

### 5.3 观测 trace（同上版，便于一次定位）

- 在 `SwBatDockPoll` 中 trace `DockOldHub`（`Dev->Dock.old_hub ? 1u : 0u`），放在 `phase==Ready` 或 phase 变化时；确认后续 boot 的 `old_hub` 确实为 0。
- `DockHubResend` 计数（5.1）用于确认 Ready 后确实发了；若 boot 时 HPD 低，应能看到 5 s 周期递增。
- 已有 `DockPhase/DockHubReady/DockConfigured/DockProtocolStatus` 足够；baseline：`DockPhase=0xA`、`DockHubReady=1`、`UsbcState=2`。

### 5.4 若 5.1 验证 hub 仍不回来（备选）

1. **HPD 感知重发**：`SwBatDockPoll` 读取 HPD（`0x7000319C` pad，或由 KMD 通过 `SwitchWoaDpAlt` 回调/共享状态通知），只在 low→high 时把 phase 重新置 `SwDockHubDelay`。这能避免周期重发对 DP 的扰动；但需要确认 HPD 的可读位（`DockHpdPin=0x170`、KMD `DockHpd` 取自 AUX）。
2. **确认 `old_hub`**：若 trace 显示后续 boot `DockOldHub=1`，则 `SwDockHub` 不会置 `hub_ready`（且不应出现 `DockHubReady=1`）；这时才需要讨论旧 dock 固件的 USB device role 问题或取消 `old_hub` 门控。
3. **UEFI/XUSB 复核**：仅当 `DockHubResend` 递增、`DockHpd=1`、`DockOpenStatus=0` 而 hub 仍不出现时，才检查 XUSB USB2 PHY/固件/`usb-win11only`；目前 20:13 成功枚举过一次，优先级低。
4. **不要** 先动 `bm92_dock.h` 的 VDM 字节或 `SwDockSend`——与 WinX 上游一致，且已有 ack。

## 6. 验证步骤与命令（只读查询；需一次手动重启）

1. 构建带 5.1+5.3 的版本（建议在 USB 启动修复之后；当前 1.0.0.24 pending，`.old7`/`.new8` 已占，下一版用新唯一名如 `.oldA`/`.new9` 或先清理旧目标）。
2. **场景 A（关键）**：**底座 + AC + HDMI/DP 线接着 + U盘插底座**，手动重启；开机后等 10-15 s。
   - 期望：`DockHubResend` 递增（≥1）；`USB\VID_057E&PID_200C` Started；`DiskDrive` 出现 U盘；`DockPhase=0xa`、`DockHubReady=1`、`UsbcState=2`、`DockHpd=1`、`DockOpenStatus=0`。
3. **场景 B（判别 HPD 门控）**：带底座开机时**先不接 HDMI/DP**，等 10 s 看 hub 是否 Disconnected；再插上 DP/HDMI，等 ≤6 s。
   - 期望：插线后下一轮 `DockHubResend` 触发，hub Started；若仍不来，记录 `DockHpd`、`DockOldHub`、`DockHubResend`。
4. 查询命令（Switch SSH，只读）：
```cmd
certutil -hashfile C:\Windows\System32\drivers\switchbattery.sys SHA256
reg query HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters | findstr /i "Dock UsbcState DpAlt DbgStage"
pnputil /enum-devices /class USB | findstr /i "VID_057E VID_0000 Status"
pnputil /enum-devices /class DiskDrive
```
5. 如需确认 HPD/KMD：`reg query ...\tegragpurender\Parameters | findstr /i "DockHpd DockOpenStatus DockDpUp DockSetTarget"`。

## 7. 与 dock-display 的交换/未决

- dock-display 已核对并回复（task-2）：20:13 hub Started 时是 switchbattery 1.0.0.19 + KMD build26，KMD 没有成功 open_port/DP link，`Generic Monitor Disconnected`、`DockStatus=0`；**hub 不是 KMD open_port/DP link 的结果，是 switchbattery/HubOn 路径起来的**。20:17:57 用户“我拔掉了DP线缆”，20:19:36 hub 变 Disconnected，是目前唯一可见触发事件。
- `DockHpdPin=0x170`（`&0x45f==0x50`）是 `SwBatDockPrepareHpd` 写入的 PAD 配置（bit7=0），**不是实时 HPD 电平**；build26 没有 `DockHpd` trace，不能据 `DockHpdPin` 断言 20:13 HPD 高。可靠事实只有：20:13 DP 线接着且 KMD 未 link，hub 起来；20:17:57 拔线后 hub 掉。
- 未决：`old_hub` 需 trace 确认；HPD 是否绝对门控仍需一次带 trace 的验证。`HubOn` 重发（5.1）可同时覆盖“HPD 低时发过、HPD 回来需重发”和“hub 被 dock 复位”两种情况，是当前最小可验证动作。
- dock-display 的根因（`panel_vidpn.c:406 recommend_functional` 无条件 NO_RECOMMENDED，target1 未进入 VidPn）与补丁只动 `panel_vidpn.c`，**与我们的 `switchbattery.c` HubOn 重发不冲突**；可同版验证。详见 `F:\switch-woa\notes\dock-display-findings.md`。

## 8. 参考文件

- `F:\switch-woa\build\switchbatt-test\switchbattery.c`（`SwBatDockPoll` 829-880、`SwBatUsbcPoll` 984-1010、`SwBatEvtUsbcTimer` 1103-1112）
- `F:\switch-woa\build\switchbatt-test\bm92_dock.h`（`SwDockSend` 59-74、`SwDockReply` 204-244、`SwDockTick` 245-301）
- `F:\switch-woa\notes\dock-usb-work\switchbattery-upstream-11f0045.c`（WinX `SwitchBattery/src/switchbattery.c`，Sink 路径 571-574）
- `F:\switch-woa\notes\dock-usb-work\bm92_dock-upstream-11f0045.h`（WinX `bm92_dock.h`）
- 会话：`session-fa5ee749-bc6b-419e-a226-96a65953281c` 的 seq 13001/13035/13188/13385/13734/13758/14028 等（工具结果原文）
