# KMD 底座显示批量修复（build39）

- 日期：2026-12-18
- 任务：task-9（F1/F2/F3/F8/F9/F12/F13/F14 + 子审计 H1/H2/M1/L2/L3）
- 源码：`F:\switch-woa\repos\mesa-switch-woa\tegra-x1-wddm\windows\`
  - `panel_vidpn.c`（`SetTimings` 多 path、`recommend` pinned、H1/H2/M1、F14）
  - `dock.c` / `dock.h`（F9 退避、F13 Flags、L2、F14、`DesiredMode` 清理）
  - `panel.c`（F9.1 `QueryChildStatus` 与 notify 一致、F14）
  - `render_miniport.c`（F8 `set_power` 安全化）
  - `trace_compat.c`（F14 build/boot ID、tripwire 初始化）
- 构建：`F:\switch-woa\build-kmd245.ps1` → `F:\switch-woa\build\kmd-dock-39\`
- **build39 产物（最终）**：`kit\tegragpurender\tegragpurender.sys`
  - size: **427,936 B**
  - SHA-256: **`05CCA2B17A952C2ED67A6C28DCEF110ABE27DD959EF309A427204978E956F1BC`**
  - `signtool` 返回 `Successfully signed`；`Get-AuthenticodeSignature` 显示 `UnknownError`（测试证书未受信，与 build37/38 相同；不影响二进制 hash）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.patch`（46,558 B；基于 `repos` 当前 HEAD 的 KMD 源码 diff，已同步到 `publish/patches/`）
- 构建日志：`F:\switch-woa\build\v237-dock-build39.log`（无 error/fatal；`build rc=0`）
- **未做**：未改卡/系统、未部署、未重启、未 push；未修改 switchbattery/swbatt（本任务只动 KMD 源码/build/patches/notes）；build39 尚未上机，当前实机仍是 build37/v232。
- 同步快照：6 个 KMD 源文件已复制到 `publish/Switch-OLED-WoA/src/mesa-switch-woa/tegra-x1-wddm/windows/`，patch 已复制到 `publish/patches/`；均未 commit、未 push。

---

## 0. 结论摘要

build39 一次性完成 Claude 审计 F1/F2/F3/F8/F9/F13/F14（F12 评估并明确边界）以及子审计 H1/H2/M1/L2/L3。核心变化：

1. **F1**：`SetTimingsFromVidPn` 现在接受多 path（internal→external 的「先停旧 path、再启新 path」），按 target 找 path、校验 active path、先 deactivate 全部 inactive path 再 activate 唯一 active path；每个 path 都填写 `OutputFlags`/`TargetState`/`DiagnosticInfo`；trace `SetTimingsPathCount`/`ActiveCount`/`ActiveTarget`/`DeactivateStatus`；ETW flags 高字节带 PathCount。
2. **F2/F3**：`recommend_functional` 仅在 `RequestReason` = HOTKEY 或 USERMODE、dock 已连接且 target 有效时推荐；FIRMWARE/UNINITIALIZED/未 dock 一律返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`（保留 build37 行为）；推荐改为**先加 path、再加一个 pinned 的 preferred source/target mode**（`pfnPinMode`），不再是 unpinned 推荐；H1 状态快照与 `TgGpuDockTarget` 校验已合入。
3. **F8**：`set_power` 不再在 VidPN 未选中时激活 dock；D3 只做去激活且不失败；D0 仅在 `Selected && DesiredMode && TgGpuDockConnected()` 时恢复 target；断连/未选中 D0 直接成功；`DesiredMode` 在断连/失败/Start 时清零。
4. **F9**：`QueryChildStatus` 对内部屏返回 `!PanelHidden`，与 `notify` 一致；`TgGpuDockSetTarget` 链接/激活失败不再 `cache_disconnected`（保持 child connected，让 OS 自行回退拓扑），改为按 per-plug 失败次数指数退避（1/2/4/8/16/30 s），并通过 `DockLinkFailures`/`DockLinkRetryMs`/`DockLinkBackoff` 记录；`poll_port` 失败在 `request` 中按失败次数做 3/6/12/24 s 级退避；成功/Start/unplug 清零。
5. **F13**：`request` 的 `Flags=3` 不再强制；只有回调 `DpUp` 新鲜（7 s 内）才返回 `Flags=3`，否则 `Flags=0`，`poll_port` 走 invalid 路径并重新 `files()` 轮询（注册回调竞态通过 re-poll 解决）；不再每 boot 强制 `open_port`/DP rail。`Lanes=2` 保留（Aula 2-lane 设计，与 switchbattery 一致）。
6. **F14**：`KmdBuild=39`、`BootId`（boot 秒数）写入 Parameters；补齐真实 tripwire：`IsSupVidPn`、`EnumCofunc`、`commit_vidpn`、`set_timings`、`SetTimingsPathCount/ActiveCount/ActiveTarget/DeactivateStatus`、`QChildRelations/Bytes`、`QChildStatus/Uid/Type`、`QDevDesc/Uid`、`RecModes/Target`、`ChildIndicated`；新增 `DockRecFvpStep`、`DockPowerState`/`DockPowerD0Skip`、`DockLinkFailures`/`DockLinkRetryMs`/`DockLinkBackoff`、`DockSetTargetMappedMode` 等。
7. **H1/H2/M1/L2/L3**：H1 由 mask 单次快照 + `TgGpuDockTarget` 修复；H2 由 pinned 推荐修复；M1 修 `add_source`/`add_target` 的 `pfnAssign*` 任意失败都 release；L2 mode0 fallback 改 preferred 1080；L3 推荐 path 补 `RotationSupport.Offset0=TRUE`。
8. **F12**：**未实现 Extend/Duplicate**；只实现 F1 使「仅第二屏幕」成为可能。原因与边界见 §9。

---

## 1. 逐项实现与代码位置

### F1 — `SetTimingsFromVidPn` 多 path（High）

`panel_vidpn.c` 新增/修改：

- `acquire_target_path()`：按 target 遍历 topology（`pfnAcquireFirstPathInfo`/`pfnAcquireNextPathInfo`），不再要求 `PathCount==1`。
- `validate_target_path()`：只校验当前 target 的 path（`supported_path` + `pinned_source/target` + external pinned + mode mask），失败返回 `STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY`；没有该 target path 时 `attached=false`。
- `set_timings_impl()` 重写：
  - 校验 target 属于 `Boot.TargetId` 或 `TgGpuDockTarget`；拒绝 sync lock；拒绝重复 target；`Active` path 最多 1 个（否则 `INVALID_VIDPN_TOPOLOGY`）。
  - **先遍历所有 inactive path，调用 `TgGpuDockSetTarget(target, 0, FALSE)` 去激活**；再处理 active path（wire format/color space 校验、`validate_target_path`、`attached`/PreserveInherited 规则、`TgGpuDockSetTarget(target, mode, TRUE)`）。
  - **所有 path** 都调用 `fill_timing_result()`：`OutputFlags=0`；`TargetState={ConnectionChangeId(unique), TargetId, ConnectionStatus=TgGpuLinkConfigurationSucceeded}`；`DiagnosticInfo=0x00ffffff`。
  - `PathRotation` 在 active attached 成功时更新；`args->pResultsFlags->Value=0`。
  - trace：`SetTimingsPathCount`、`SetTimingsActiveCount`、`SetTimingsActiveTarget`、`SetTimingsDeactivateStatus`。
  - ETW `DISPLAY_WRAPPER(set_timings,...)` 的 input_flags 改为 `((PathCount & 0xff) << 8) | (SetFlags.Value & 0xff)`，保留 target0/path0 与 PathCount。
- `SetFlags.Value != 0` 仍返回 `STATUS_INVALID_PARAMETER`（WDK 当前没有定义 SetTimings flags；非本次改动）。
- **注意**：deactivate 失败、active 校验/激活失败时，仍会填完所有 path 的 result 再返回失败（便于 OS/ETW 看到失败 path 的 TargetState）；`TgGpuDockSetTarget` 失败返回状态。
- 新增 `add_pinned_source`/`add_pinned_target` 使用同一个 `mask` 选 preferred mode（`mask&2?2:1`），F1 与 F3 共用这套校验语义。

### F2 — 仅 HOTKEY/USERMODE + docked 才推荐（High）

`recommend_functional`（`panel_vidpn.c`）：

- 先取 `mask = TgGpuDockModes(adapter)`；`dock = mask != 0 && TgGpuDockTarget(adapter, adapter->Dock.Target)`（**一次快照 + target 校验，H1**）。
- `TgGpuRecordValue("DockRecFvp",0)`、`Reason`、`Dock`、`Target`、`Mask` 先记录。
- `if (!adapter->Panel.Dc.owned)` → `STATUS_DEVICE_NOT_READY`（L1）。
- `if (!dock || (RequestReason != DXGK_RFVR_HOTKEY && RequestReason != DXGK_RFVR_USERMODE))` → 返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`，`DockRecFvpStatus` 记录；**FIRMWARE/UNINITIALIZED/未 dock 全部保持 build37 行为**。
- 只有 HOTKEY/USERMODE + docked + `Dc.owned` 才继续，`DockRecFvp=1`、`DockRecFvpStep` 1..4。

> 结果：HPD 触发的 FIRMWARE/未初始化推荐不会再在无 dock 时改拓扑；Win+P/用户模式在 dock 已连接时才会推荐 external target。

### F3 — 推荐必须是 functional（pinned modes）（High）

`recommend_functional` 新流程（按 Claude F3 的顺序）：

1. 取 `topology` → `pfnCreateNewPathInfo` → 填 `VidPnSourceId=0`、`VidPnTargetId=Dock.Target`、`ImportanceOrdinal=PRIMARY`、`Content=GRAPHICS`、`VidPnTargetColorBasis=SRGB`、`VidPnTargetColorCoeffDynamicRanges={8,8,8,0}`、`Scaling/Rotation=IDENTITY`、`ScalingSupport.Identity`、`RotationSupport.Identity`+`Offset0`、`CopyProtection=NOPROTECTION`、`GammaRamp.Type=D3DDDI_GAMMARAMP_DEFAULT`；**`pfnAddPath` 先加 path**（成功由 AddPath 接管，不 release；失败 release）。
2. `add_pinned_source(api, vidpn, mask)`：
   - `pfnCreateNewSourceModeSet`；只创建一个 source mode（A8R8G8B8；`mask&2?1080:720`）；保存 `mode->Id`；`pfnAddMode`；`pfnPinMode(set,id)`；`pfnAssignSourceModeSet`；失败一律 release set。
3. `add_pinned_target(api, vidpn, target, mask)`：
   - 只创建一个 target mode（`TgGpuDockSignal`；`Preference=PREFERRED`）；保存 `Id`；`pfnAddMode`；`pfnPinMode`；`pfnAssignTargetModeSet`；失败 release set。
4. 成功 `DockRecFvpStep=4`、`DockRecFvpStatus=0`。

这样 `IsSupportedVidPn`/`EnumVidPnCofuncModality`/`CommitVidPn`/`SetTimings` 看到的推荐 source/target 都是 pinned；H2 中「unpinned 推荐被 `validate_commit` 拒绝」的路径被消除（`validate_commit` 的 external pinned 规则保持不变）。

### F8 — `set_power` 安全（High）

`render_miniport.c:set_power`：

```c
if(a && TgGpuDockTarget(a,uid)) {
    TgGpuRecordValue("DockPowerState",(long)state);
    if(state != PowerDeviceD0) {
        if(InterlockedCompareExchange(&a->Dock.Selected,0,0))
            (VOID)TgGpuDockSetTarget(a,uid,0,FALSE);
        return STATUS_SUCCESS;                 // D3 永不因 dock 失败
    }
    if(InterlockedCompareExchange(&a->Dock.Selected,0,0) && a->Dock.DesiredMode && TgGpuDockConnected(a))
        return TgGpuDockSetTarget(a,uid,a->Dock.DesiredMode,TRUE);
    TgGpuRecordValue("DockPowerD0Skip",1);
    return STATUS_SUCCESS;                     // D0 未选中/断连不激活、不失败
}
```

配合：

- `cache_disconnected()`：`DesiredMode=0; LinkRetryAfter=0;`
- `TgGpuDockSetTarget` 失败路径：`DesiredMode=0`；不清 `Selected`、不激活未选中 target。
- `TgGpuDockStart()`：`DesiredMode=0; LinkFailures=0; LinkRetryAfter=0;`

### F9 — QueryChildStatus/notify 一致 + link failure 退避 + undock（High）

1. **F9.1 `panel.c:query_child_status`**：
```c
status->HotPlug.Connected = TgGpuDockTarget(adapter,status->ChildUid)?
    TgGpuDockConnected(adapter):
    (InterlockedCompareExchange(&adapter->Dock.PanelHidden,0,0)==0);
```
   内部屏在 `PanelHidden` 时报告 disconnected，与 `notify()` 隐藏面板后的 child indication 一致。
2. **F9.2 `TgGpuDockSetTarget` 失败路径**（`dock.c`）：
   - 不再调用 `cache_disconnected()`、不再设 `FailedEpoch`/`BlockedEpoch`；**保持 `Connected`/`ModeMask` 和 child connected**，只让本次 mode set 失败；`retire()` 释放已取得资源；OS 看到 Commit/SetTimings 失败后可回退拓扑。
   - `LinkFailures++`（上限 8）；`LinkRetryAfter = now_us + (1000 << min(failures,5)) ms`，上限 30 s；trace `DockLinkFailures`、`DockLinkRetryMs`。
   - 入口检查：`external && active && now_us(d) < LinkRetryAfter` → `STATUS_DEVICE_NOT_READY` + `DockLinkBackoff=1`（不再每 3 s 重试风暴）。
   - 成功：`LinkFailures=0; LinkRetryAfter=0; DesiredMode=mode;`。
   - `poll_port` 失败：`LinkFailures++`（上限 8），保留 `FailedEpoch`/`BlockedEpoch`；`request()` 的 epoch 重试间隔由固定 3 s 改为 `3s << min(failures,3)`，上限 30 s；HPD low 清零 `LinkFailures`/`LinkRetryAfter`。
   - per-plug：`TgGpuDockStart()` 和 HPD low/成功/断连清理；单次插拔内重试次数/间隔有界。
3. **undock**：恢复路径仍由 `notify` 的 `hidden||selected` + `select_panel` + `PanelSetTargetActive(TRUE)` 完成；F1 的 SetTimings 多 path 支持「external→internal」先停 target1 再启 target0；`DesiredMode`/backoff 清理；`QueryChildStatus` 内部屏恢复 connected。
4. **F9.3（未改）**：`TgGpuDockSetTarget` 在 `Gate` 内执行 link/video 步骤，`notify` 也取 `Gate`，极端情况下 `QueryChildStatus` 可能短暂阻塞；本次未重构锁层级（风险高、超出本任务范围），保留为已知项。

### F13 — Flags=3/DP rail 不再每 boot 强制（Medium）

`dock.c:request()`：

```c
if(!up||!time||now<time||now-time>70000000ULL)up=0;
TG_DOCK_STATUS b={0};
b.Version=1;b.Flags=up?3:0;b.Board=...;b.Epoch=...;b.Lanes=2;b.DpStatus=status;
```

- `DpUp` 来自 switchbattery 回调且必须 7 s 内新鲜；否则 `Flags=0`（不声称 configured/DP-up）。
- `poll_port` 收到 invalid/Flags=0 会 `cache_disconnected`-less invalid 路径：`FailedEpoch=FALSE`、释放 Battery 引用并 return，下一轮 `files()` 重新注册回调/等待 `DpUp`；**不用强制 Flags=3 来绕过注册竞态**，改为 re-poll。
- 因此无 dock / `DpUp=0` 时不再每 boot 调用 `open_port` → 不强制 DP rail/PMIC/clock/AUX 上电（KMD 侧）。
- `Lanes=2` 保留：Aula 2-lane/DP pin D 与 switchbattery 1.0.0.25 的 `bm92_dock.h` 一致；`DockDpFlags`/`DockDpUp` 可验证。
- **注意**：DP rail 的实际 `DpPrepareSupplies`/`DP_ENABLE` 在 `swbatt.c`，本任务范围只改 KMD，未改 swbatt；若 switchbattery 仍在无 dock 时主动配置/上电，需要另开任务（F13 A/B 仍建议做）。

### F14 — 可观测性（低成本）

- `trace_compat.c:TgGpuResetTripwires()`：reset 列表加入新 tripwire，并在末尾写：
  - `KmdBuild=39`
  - `BootId=KeQueryInterruptTime()/10000000`（boot 秒数；每次 StartDevice 刷新）
- 真实 tripwire（进入 DDI 即写）：
  - `IsSupVidPn`、`EnumCofunc`、`commit_vidpn`、`set_timings`
  - `SetTimingsPathCount`、`SetTimingsActiveCount`、`SetTimingsActiveTarget`、`SetTimingsDeactivateStatus`
  - `QChildRelations`、`QChildRelationsBytes`、`QChildStatus`、`QChildStatusUid`、`QChildStatusType`
  - `QDevDesc`、`QDevDescUid`、`RecModes`、`RecModesTarget`、`ChildIndicated`
  - `DockRecFvp`/`DockRecFvpReason`/`DockRecFvpDock`/`DockRecFvpTarget`/`DockRecFvpMask`/`DockRecFvpStatus`/`DockRecFvpStep`
  - `DockLinkFailures`、`DockLinkRetryMs`、`DockLinkBackoff`、`DockSetTargetMappedMode`、`DockPowerState`、`DockPowerD0Skip`
- 既有 `DockSetTarget*`/`DockLastStatus`/`DockDpUp` 等保留；`SetTimings` ETW 现在带 `PathCount` 高字节。
- 注意：`TgGpuRecordValue` 仍是 last-writer-wins（除首次/trivial 缓存）；`KmdBuild`/`BootId` 可用于判断当前装载的镜像/是否同一次 boot，不依赖 `DriverVersion=10`。

### 顺带（子审计/清理）

- **H1**：`recommend` 单次 mask 快照 + `TgGpuDockTarget`；不再出现 `dock=true, mask=0` 或 target 非 dock target 的推荐。
- **H2**：pinned 推荐（F3）落地。
- **M1**：`add_source`/`add_target` 的 `pfnAssignSourceModeSet`/`pfnAssignTargetModeSet`：仅在 `NT_SUCCESS` 时直接返回；**任何失败都 release mode set**（原先只对 3 种 invalid 状态 release，其他失败会泄漏）。`add_pinned_*` 同样失败即释放。
- **L2**：`TgGpuDockSetTarget` mode0 fallback 改为 `(m&2)?2:((m&1)?1:0)`，与 preferred 1080 一致。
- **L3**：推荐 path 补 `RotationSupport.Offset0=TRUE`。
- **L1**：`recommend` 增加 `Dc.owned` 守卫。
- **`cache_disconnected`**：`DesiredMode=0; LinkRetryAfter=0;`；`TgGpuDockStart` 清零；成功清零。

---

## 2. 构建与产物

- 构建脚本：`F:\switch-woa\build-kmd245.ps1`（由 build244 复制，输出 `kmd-dock-39`，native-test-version 仍 227，与 build38 相同；日志 `v237-dock-build39.log`）
- 输出：`F:\switch-woa\build\kmd-dock-39\kit\tegragpurender\tegragpurender.sys`
  - **SHA-256 `05CCA2B17A952C2ED67A6C28DCEF110ABE27DD959EF309A427204978E956F1BC`**
  - 427,936 B；`build rc=0`；无 error/fatal/warning（编译日志检查）；`signtool` 成功。
  - `Get-AuthenticodeSignature` = `UnknownError`（测试证书链未受信，与 build37/build38 一样）；部署前沿用现有测试签名/白名单流程。
- Patch：`F:\switch-woa\patches\dock-kmd-build39.patch`（46,558 B；`git diff -- tegra-x1-wddm`，基于当前 HEAD `7773a4e`；包含 6 个文件：`panel_vidpn.c`、`dock.c`、`dock.h`、`panel.c`、`render_miniport.c`、`trace_compat.c`）。
- 同步：6 个源文件 + patch 已复制到 `publish/Switch-OLED-WoA`；未 commit、未 push。
- 本笔记：`F:\switch-woa\notes\fix-kmd-dock.md`（同时建议 lead 同步到 publish/notes）。

---

## 3. 上机验证步骤（build39 尚未部署，未执行）

> 与 Claude 审计 §5 一致；不要在未确认前写 dock 存储。

0. **备份/回滚准备**：确认现有 `build37/v232` 或 `build38` 包、驱动存储、注册表参数可回退；记录当前 `Win32_SystemDriver` 路径与 hash。
1. **清 stale trace**：导出 `HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters` 与 switchbattery Parameters；删除 `Dock*`、`Usbc*` 等 trace 值（保留 `DpAlt` 等配置）；不要删除配置项。
2. **部署 build39**（由 lead/用户按既有流程执行；本任务未部署）：替换 `tegragpurender.sys`/catalog 或测试签名包，重启。
3. **确认装载**：`KmdBuild=39`、`BootId` 为本次 boot 秒数；`tegragpurender.sys` SHA-256 应为 `05CCA2B1...`；`DriverVersion` 不再是依据。
4. **冷启动无 dock**：
   - `DockDpFlags=0` / `DockDpUp=0` 时不应出现 `DockOpenStatus=0` 后的 DP rail/`open_port` 结果；`DockSetTarget*` 不应出现异常 target1。
   - 集成屏正常；`DockRecFvpDock=0`；`DockRecFvpStatus=0xC01E0000`（`NO_RECOMMENDED`，具体值以 WDK 常量为准）或 `DockRecFvp` 仅由 HOTKEY 触发；**FIRMWARE 不应触发 external 推荐**。
5. **带 dock + HDMI + AC 冷启动**：
   - 等 `DockPhase=10`、`DockDpUp=1`、`DockDpFlags=3`、`DockModes=3`；
   - `IsSupVidPn=1`、`EnumCofunc=1`、`RecModes=1`、`QChildRelations=1`、`QChildStatus=1` 等 tripwire 应出现；
   - 如 OS 调推荐：仅在 HOTKEY/USERMODE 下出现 `DockRecFvp=1`、`DockRecFvpDock=1`、`DockRecFvpTarget=1`、`DockRecFvpMask=3`、`DockRecFvpStatus=0`、`DockRecFvpStep=4`；FIRMWARE 不应出现 `DockRecFvp=1`。
6. **Win+P → 仅第二屏幕**：
   - ETW `{c27c1f9b-62e8-4e21-b29b-6bb2d585c6d0}` 中应有 SetTimings 事件（flags 高字节 PathCount=2）；`SetTimingsPathCount=2`、`SetTimingsActiveCount=1`、`SetTimingsActiveTarget=1`、`SetTimingsDeactivateStatus=0`；
   - `DockSetTargetActive=1`、`DockSetTargetTarget=1`、`DockSetTargetExternal=1`、`DockSetTargetMode=2`（或 1）、`DockSetTargetResult=0`、`DockSelected=1`、`DockLinkTrained=1`、`DockLinkStep=0`；
   - HDMI 出图；`QChildStatus`/`ChildIndicated` 中内部屏 `PanelHidden` 后为 disconnected（uid*2+0），外部屏 connected（uid*2+1）。
7. **F8 电源**：
   - D0 未选中时 `DockPowerD0Skip=1`，不应出现 target1 激活；D3 返回成功；
   - D0 选中+DesiredMode+Connected 时恢复 target；断连 D0 返回成功且不出现 `DockPowerD0Skip` 之外的激活尝试。
8. **F9 链接失败退避**：
   - 制造/观察链接失败（或拔 HDMI/坏线）：child 不应被反复 disconnect/reconnect（`ChildIndicated` 不应每 3 s 一组）；`DockLinkFailures` 递增，`DockLinkRetryMs` 按 1/2/4/8/16/30 s 递增，`DockLinkBackoff=1`；恢复后成功清零；
   - `poll_port` 失败时 `DockLastStatus` 非 0，`DockPhase`/`DockLinkStep` 可按 3/6/12/24 s 观察重试，不再 3 s 风暴。
9. **undock/replug**：
   - 拔 dock：`ChildIndicated` 报 target1 disconnected，`notify` 恢复面板，`DockRecFvpDock=0`、内部屏 `QChildStatus` connected；`DockSetTarget*` 无 target1 active；
   - 重插：`DockPhase` 0→…→10，`DockDpUp=1`，可再次 Win+P 切 external；无残留 `LinkRetryAfter` 阻塞（Start/unplug 清零）。
10. **F13 A/B（若需要）**：同一 switchbattery，对比 build26-like（无 open_port）与 build39 的 USB 枚举；KMD 侧本版已不强制 open_port；swbatt 侧 DP rail 仍待单独 A/B。

---

## 4. 已知限制/风险（诚实记录）

1. **build39 未上机**；所有行为只是源码/编译验证；当前实机仍 build37/v232。没有 base/HDMI 在场。
2. **F12：Extend/Duplicate 未实现**（见 §5）。当前只支持「仅第二屏幕」（single source/one active path）。
3. **F1 的范围**：`SetTimingsFromVidPn` 支持多 path；`is_supported`/`enumerate_modes`/`acquire_path` 仍按单 path（`count != 1` → invalid/unsupported）。这不是新回归；Extend/Duplicate 的多 path 仍是 unsupported。`commit_vidpn_impl` 仍要求单 path（`validate_commit` 走 `acquire_path`）；本次只改 SetTimings，不改变 Commit 的单 path 语义。
4. **F2 的代价**：只有 HOTKEY/USERMODE 会让 KMD 推荐 external；HPD 的 FIRMWARE/未初始化调用不再推荐。若某些 Windows 版本在 HPD 时只发 FIRMWARE 而从不发 HOTKEY，Win+P 仍应触发 HOTKEY；若实测 HPD 不触发任何推荐，则需转向 `notify`/`QueryChildStatus`/`IsSupportedVidPn` 路径排查（F1/F12 解释），不要恢复强制 FIRMWARE 推荐。
5. **F3 pinned 推荐**：`pfnPinMode` 在 source/target mode set 上的使用按 WDK `d3dkmddi.h` 注释（mode Id 在 `pfnCreateNewModeInfo` 时分配；`pfnAddMode` 成功释放 mode info；`pfnPinMode` 用保存的 Id）；已编译但未上机验证 dxgkrnl 对推荐 pinned 模式的接受度。
6. **F9.2 退避**：`TgGpuDockSetTarget` 失败保持 child connected，依赖 OS 在 Commit/SetTimings 失败后回退拓扑；若 OS 不重试/不回退，可能保持黑屏/面板状态，需要上机观察；`LinkFailures` 上限 8、退避 30 s，单次插拔不会无限 3 s 风暴。`poll_port` 失败仍会 `cache_disconnected`（链路丢失/重新发现），但重试间隔按失败次数退避。
7. **F9.3 未改**：`TgGpuDockSetTarget` 持 `Gate` 做 link/video，`notify` 也取 `Gate`；`QueryChildStatus` 不取 `Gate`，但 `SetTarget` 慢时可能影响 `notify`/恢复；未做锁层级重构。
8. **F13**：只改 KMD；`swbatt.c` 的 `DpPrepareSupplies`/`DP_ENABLE` 仍按 switchbattery 自身策略执行；若 switchbattery 在无 dock 时主动配置，需另开 USB/swbatt 任务。`Lanes=2` 保留。
9. **F14**：tripwire 仍可能 last-writer-wins；`KmdBuild=39`/`BootId` 只能辅助判断本 boot/镜像，不是全局唯一 ID；`TgGpuRecordValue` 只在 PASSIVE 写；`IsSupVidPnResult` 等非入口结果未全部补齐（入口 tripwire 已真实写入）。
10. **M1**：`add_source`/`add_target` 已改为任意 assign 失败都 release；`add_pinned_*` 同样；如果 WDK 对 `pfnAssign*` 失败仍消费 set 的行为与文档不同，需要上机故障注入验证（正常路径无影响）。
11. **Patch 范围**：只含 KMD 6 文件；不含 build38 的旧 patch（build39 patch 基于当前 HEAD `7773a4e` 的 diff，应用后即 build39 源码）。未 commit/push；`publish` 源文件已同步但未 commit。
12. **签名**：`signed=UnknownError` 是测试证书未受信；二进制 hash 以 `05CCA2B1...` 为准；部署需按既有测试签名流程。

---

## 5. F12 评估：Extend / Duplicate

Claude 审计 F12 的结论与本版实现边界：

- **当前 KMD 结构**：单 source（source 0）、单 active path（`acquire_path` 要求 `pfnGetNumPaths()==1`；`is_supported`/`enumerate_modes`/`validate_commit` 均假设单 path）；`TgGpuDockFlip` 只有一个 `Pending/Displayed`；scanout 只有一个 panel/dock head；`source_visibility` 只处理 source 0。
- **Duplicate（镜像）**：需要一个 source 同时驱动 target0 + target1 两条 active path。需要：
  - `acquire_path`/`is_supported`/`enumerate_modes`/`validate_commit` 支持 2 path/同 source；
  - scanout 把同一 flip 同时提交到 DSI panel 和 DP dock（当前 `TgGpuDockFlip` 仅 dock 头；panel 侧 scanout 另走面板 flip）；
  - `notify`/`PanelHidden` 逻辑不能再隐藏 panel；
  - 双头同步/tearing/vblank 处理。**风险高，本次未做**。
- **Extend（扩展）**：需要两个 source（source0→target0、source1→target1），KMD 只有一个 source/一个 scanout window 和一个 GPU present 源；需要新增 source1、第二个 MMU/scanout 配置、display 资源分配等。**远超本任务，未做**。
- **「仅第二屏幕」**：单 source、单 active path（target1），只是 SetTimings 里「先停 target0、再启 target1」的 2-path 请求。本版 F1 已让这类 SetTimings 通过；F2/F3 让 OS 在 docked+hotkey/user 时能推荐并 pin target1。**这是本版唯一新增的可用模式**。
- 测试建议：Win+P 中 Duplicate/Extend 仍应无效/回退（unsupported）；「仅第二屏幕」应触发 `SetTimingsPathCount=2/AcitveTarget=1` 并出图；若 Windows 11 强制先走 Duplicate/Extend，可能仍卡在 `is_supported=false`（说明需后续 F12 实现）。
- **结论**：本版没有把「不能 Extend/Duplicate」误报为已解决；F1 只是让 SetTimings 多 path 的“第二屏幕”路径具备条件。F12 的完整实现应另立任务（多 path/多 source），不建议在 build39 里草率放开 `acquire_path` 的 `count!=1`。

---

## 6. 改动文件清单

```
tegra-x1-wddm/windows/panel_vidpn.c   +371/-?  F1/F2/F3/H1/H2/M1/L3/F14
tegra-x1-wddm/windows/dock.c          +146/-?  F9/F13/L2/F14
tegra-x1-wddm/windows/dock.h          +2       LinkFailures/LinkRetryAfter
tegra-x1-wddm/windows/panel.c         +16/-?   F9.1/F14
tegra-x1-wddm/windows/render_miniport.c +18/-? F8/F14
tegra-x1-wddm/windows/trace_compat.c  +11      F14
```

（`git diff --stat` 显示 6 files changed, 484 insertions, 80 deletions，含 build38 已提交后的全部 build39 改动；确切 diff 见 `patches/dock-kmd-build39.patch`。）

---

## 7. 给 lead 的下一步

1. 审阅 `patches/dock-kmd-build39.patch` 与 build39 hash；若认可，按既有流程部署/上机（本任务未部署、未重启）。
2. 上机优先看：`KmdBuild=39` → `DockRecFvp`（仅 HOTKEY/USERMODE）→ `SetTimingsPathCount=2/ActiveTarget=1` → `DockSetTargetExternal=1/Target=1/Result=0` → `DockSelected=1/LinkTrained=1`。
3. 若仍无外接显示：
   - 有 `DockRecFvp=1` 但无 `DockSetTargetTarget=1`：看 `DockRecFvpStatus`（失败步骤）以及 ETW SetTimings 退出状态；
   - 无 `DockRecFvp=1`：确认 Win+P/UserMode 是否触发；若只有 FIRMWARE/HPD，按 F2 设计走 F1/F12 路径（不要再强制 FIRMWARE 推荐）；
   - `DockSetTargetResult != 0`：看 `DockLinkFailures`/`DockLinkBackoff`/`DockPhase`，区分链路失败退避与真实未连接。
4. F13 A/B 与 F12（Extend/Duplicate）另立任务；F9.3 锁层级如出现卡顿再处理。
5. 把本笔记 + patch + 源码同步到 publish/repo 后由 lead 决定是否 commit/push；本子任务未 push、未部署。

---

## 8. 声明

- 本任务只修改 KMD 源码（`repos` + 同步 `publish` 快照）、构建产物 `build/kmd-dock-39`、patch、notes；未改卡/系统、未部署、未重启、未 push、未改 switchbattery/swbatt。
- build39 未上机；所有“预期行为”需按 §3 验证；`signed=UnknownError` 为测试证书链问题，按现有测试部署流程处理。
