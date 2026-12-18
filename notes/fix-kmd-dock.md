# KMD 底座显示批量修复（build39）

> 本文件是 build39 时期的本地修复记录；外接显示最终已在 KMD 39.30 下验证（见 `notes/os-display-39.30-20261219.md`），当前状态见 `STATUS.md`。

- 日期：2026-12-18
- 任务：task-9（F1/F2/F3/F8/F9/F12/F13/F14 + 独立审计 H1/H2/M1/L2/L3）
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

build39 一次性完成 审计 F1/F2/F3/F8/F9/F13/F14（F12 评估并明确边界）以及独立审计 H1/H2/M1/L2/L3。核心变化：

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

`recommend_functional` 新流程（按 审计 F3 的顺序）：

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

### 顺带（独立审计/清理）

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
- 本笔记：`F:\switch-woa\notes\fix-kmd-dock.md`（同时建议维护者同步到 publish/notes）。

---

## 3. 上机验证步骤（build39 尚未部署，未执行）

> 与 审计 §5 一致；不要在未确认前写 dock 存储。

0. **备份/回滚准备**：确认现有 `build37/v232` 或 `build38` 包、驱动存储、注册表参数可回退；记录当前 `Win32_SystemDriver` 路径与 hash。
1. **清 stale trace**：导出 `HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters` 与 switchbattery Parameters；删除 `Dock*`、`Usbc*` 等 trace 值（保留 `DpAlt` 等配置）；不要删除配置项。
2. **部署 build39**（由维护者/用户按既有流程执行；本任务未部署）：替换 `tegragpurender.sys`/catalog 或测试签名包，重启。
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

审计 F12 的结论与本版实现边界：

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

## 7. 给维护者的下一步

1. 审阅 `patches/dock-kmd-build39.patch` 与 build39 hash；若认可，按既有流程部署/上机（本任务未部署、未重启）。
2. 上机优先看：`KmdBuild=39` → `DockRecFvp`（仅 HOTKEY/USERMODE）→ `SetTimingsPathCount=2/ActiveTarget=1` → `DockSetTargetExternal=1/Target=1/Result=0` → `DockSelected=1/LinkTrained=1`。
3. 若仍无外接显示：
   - 有 `DockRecFvp=1` 但无 `DockSetTargetTarget=1`：看 `DockRecFvpStatus`（失败步骤）以及 ETW SetTimings 退出状态；
   - 无 `DockRecFvp=1`：确认 Win+P/UserMode 是否触发；若只有 FIRMWARE/HPD，按 F2 设计走 F1/F12 路径（不要再强制 FIRMWARE 推荐）；
   - `DockSetTargetResult != 0`：看 `DockLinkFailures`/`DockLinkBackoff`/`DockPhase`，区分链路失败退避与真实未连接。
4. F13 A/B 与 F12（Extend/Duplicate）另立任务；F9.3 锁层级如出现卡顿再处理。
5. 把本笔记 + patch + 源码同步到 publish/repo 后由维护者决定是否 commit/push；本子任务未 push、未部署。

---

## 8. 声明

- 本任务只修改 KMD 源码（`repos` + 同步 `publish` 快照）、构建产物 `build/kmd-dock-39`、patch、notes；未改卡/系统、未部署、未重启、未 push、未改 switchbattery/swbatt。
- build39 未上机；所有“预期行为”需按 §3 验证；`signed=UnknownError` 为测试证书链问题，按现有测试部署流程处理。

---

## 9. build39.1：实机反馈后的修复（task-14，2026-12-18）

### 9.1 build39 实机结果（维护者提供）

带底座（灯常亮），KMD `05CCA2B1`（build39）已加载：

- `DockHpd=1`、`DockAuxReady=1`、`DockDiscoverMask=3`
- `DockSetTargetActive=1`、`DockSetTargetTarget=0`、`DockSetTargetExternal=0`、`DockSelected=0`、`DockLinkTrained=0`
- `DockDpUp=0`、`DockDpFlags=0`、`DockDpEnable=0`
- `DockRecFvp`/`DockRecFvpStep` 从未出现；`SetTimingsPathCount=1`
- switchbattery：`DpAltUp=0`、`UsbcStatus1=0`、`PdResets=3`、`DockConfigured=1`、`DockHubReady=1`
- 另：`KmdBuild`/`BootId` 为空

### 9.2 build39.1 产物

- 源码：同 6 个 KMD 文件（新增 `DockHpd/HpdProbed`、`TgGpuResetTripwires` 调用、HPD 门控、target1 早广告、notify 放宽等）
- 构建脚本：`F:\switch-woa\build-kmd246.ps1` → `F:\switch-woa\build\kmd-dock-39.1\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.1\kit\tegragpurender\tegragpurender.sys`
  - size **428,960 B**
  - SHA-256 **`12472F62BA7C590D9997B6F7BA50C64F16F20C15ADB7597C7C8C17AC62D142EE`**
  - `build rc=0`；无 error/fatal；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（测试证书链，同 build37/38/39）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.1.patch`（50,501 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v238-dock-build391.log`
- `KmdBuild` 值改为 **391**；`TgGpuResetTripwires` 现在真的会在 `TgGpuDockInitialize`（AddDevice，PASSIVE）被调用；`BootId=KeQueryInterruptTime()/10000000`（boot 秒数）；所有 tripwire 先写 `0xDEAD` sentinel。

### 9.3 修复 1：F13 的 DpUp 死锁 → 改为真实 HPD/dock 门控

**问题**：build39 的 `request` 仅在 `DpUp` 新鲜时返回 `Flags=3`；`DpUp` 来自 switchbattery 的 `DpAltUp`，而 `DpAltUp` 又依赖 DP rail/open_port/DP_ENABLE。双方互相等待时，KMD 永远不返回 `Flags=3`，`open_port`/`poll_port` 无法推进。

**build39.1**（`dock.c` / `dock.h`）：

- 新增 `DockHpd` / `HpdProbed`（`volatile LONG`）。
- `request` 的门控改为：
  ```c
  gate = up || d->DockHpd || TgGpuDockConnected(d->Adapter) || !d->HpdProbed;
  b.Flags = gate ? 3 : 0;
  ```
  - 第一次 poll（`HpdProbed=0`）允许 `Flags=3` 做**一次** `open_port` 探测；
  - `poll_port` 读到 HPD 后 `DockHpd=hpd; HpdProbed=TRUE`；HPD=1 时 `DockHpd` 锁定，后续即使 `DpUp=0` 也保持 `Flags=3`，**不再等 DpUp**，从而打破循环；
  - HPD=0 时 `HpdProbed=FALSE`（允许下一次重新探测），`DockHpd=0`；`DockHpd=0/Connected=0/up=0` 时 `Flags=0`；
  - 新增 trace：`DockHpdGate`、`DockHpdProbed`、`DockFlagsGate`、`DockStatusInvalidHpdPoll`。
- `poll_port` 在 `valid==false` 但 `d->Aux.ready` 时**不再直接 return**，继续通过已打开 AUX 读 HPD：
  - HPD=1 → 置 `DockHpd` → `discover`（若未 connected）→ 下一轮 `Flags=3`；
  - HPD=0 → `HpdProbed=FALSE`、`cache_disconnected`/`retire`（如已 connected）→ 返回；不会每轮重新 `open_port`；
  - 若 `Aux` 未打开仍按原逻辑释放 Battery 引用并返回，下一轮由 `files()` 重新注册/等待。
- `TgGpuDockStart` 清 `DockHpd/HpdProbed`；`TgGpuDockInitialize` 清零。
- **预期**：`DockHpd=1` 时即使 `DpUp=0`，`DockFlagsGate=1`、`Flags=3`、`DockHpdGate=1`；`open_port`/`Aux`/`EDID` 仍可完成；不再出现“DpUp=0 → Flags=0 → 不再 open_port”的死锁。
- **说明**：build39 实机里 `DockDpEnable=0` 是 `open_port` 里 `pmic(...DP_ENABLE...)` 的 **NTSTATUS 返回值**（0=STATUS_SUCCESS），不是“DP_ENABLE 没开”；`DockAuxReady=1`、`DockDiscoverMask=3` 也证明 `open_port` 实际成功过。build39 的 `DpUp=0/DpFlags=0` 与 no-target1 有关；本版门控修正仍是必要且正确的，但不应仅凭 `DockDpEnable=0` 判定 DP_ENABLE 失败。

### 9.4 修复 2：KmdBuild/BootId 未写入

**根因**：`TgGpuResetTripwires()` 在整个 KMD 中**没有任何调用点**（只在 `trace_compat.c` 定义），因此 `KmdBuild`/`BootId` 及所有 sentinel 从未写入。build39 的 `KmdBuild` 为空正是此因。

**build39.1**（`dock.c`）：

- `TgGpuDockInitialize()` 末尾调用 `TgGpuResetTripwires()`（`AddDevice` 阶段，PASSIVE；`dock.h` 外部声明）。
- `KmdBuild=391`；`BootId=KeQueryInterruptTime()/10000000`。
- 注意：**`DockRecFvp`/`DockRecFvpStep` 等 tripwire 现在会被初始化为 `0xDEAD` sentinel**；判读规则：
  - `0xDEAD`（3735928559）= 该 DDI 没被调用；
  - `0` = 被调用但走了跳过/返回路径（如 recommend 的 FIRMWARE/undocked NO）；
  - `1`/其他 = 实际值。
  - 因此 build39 的“DockRecFvp 从未出现”与 build39.1 的 `DockRecFvp=0xDEAD` 都表示 **recommend 未被调用**；build39.1 的 sentinel 反而让“未调用”可观测。

### 9.5 修复 3：DockHpd=1 但 recommend_functional 未被调用 / DockRecFvp 不出现

**微软文档证据**（`DXGK_RECOMMENDFUNCTIONALVIDPN_REASON`）：

- `DXGK_RFVR_HOTKEY`：用户按热键请求切换显示方式时调用；
- `DXGK_RFVR_USERMODE`：用户模式请求（显示设置等）；
- `DXGK_RFVR_FIRMWARE`：OS 在启动/休眠恢复时要求描述继承自固件的拓扑；
- **没有 HPD/hot-plug reason**；Supporting Display Output 文档也把 RecommendFunctionalVidPn 与 ACPI/hotkey 切换关联。

**结论**：

1. `DockHpd=1` 只说明 KMD 读到了 AUX HPD 并完成 EDID/discover；**HPD 本身不会让 dxgkrnl 调用 `RecommendFunctionalVidPn`**。build38/39 的“HPD 会调用 recommend”前提不成立（审计 F2/F7 已指出）。
2. 因此 `DockRecFvp` 不出现、`SetTimingsPathCount=1`、`DockSetTargetTarget=0` 的组合，与“**没有 Win+P / 用户模式切换**”一致：OS 沿用 build 继承的内屏拓扑，只对 target0 做 SetTimings/SetTarget（`DockSetTargetActive=1` 即 panel target0），完全没有进入 target1 的 VIDPN 切换。
3. **F2 严格限制**：`recommend_functional` 只在 HOTKEY/USERMODE + docked + Dc.owned 时推荐；FIRMWARE/UNINITIALIZED/undocked 返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`。这是刻意保留 build37 的启动/恢复行为，不是“遗漏调用”；如果 OS 在 HPD 后不调用 recommend，再放宽 FIRMWARE 也不会产生调用。
4. **另一个可修复的隐患（已修）**：build39 的 `render_miniport` 只在 `TgGpuDockStart` 首次返回成功时把 `*children=2`；若首次 Start 失败（例如早期 `Dc.owned`/callback 未就绪），`*children=1`、`Dock.Reported=FALSE`，而 `adapter_reset` 之后重试成功时 OS 已查询过 child relations，target1 可能从未被告知，`NotifyReady` 不置位，`notify` 永远提前返回 → `DockHpd=1` 但 OS 不知道 target1。build39.1 修正：
   - `render_miniport`：只要 `Resources.DockAvailable`，无论首次 `TgGpuDockStart` 返回什么，都设 `Dock.Target=Boot.TargetId==0?1:0`、`Dock.Reported=TRUE`、`*children=2`（`adapter_reset` 之后可重试线程）；`DockChildren` trace。
   - `notify`：不再仅因 `NotifyReady=0` 就 return；`Reported && Panel.ChildReported` 时也允许尝试 `notify_child`，失败则下一轮 poll 重试；`DockNotifyAttempt`/`DockNotifyReady` trace（`DockNotifyChildStatus`/`DockNotified`/`ChildIndicated` 已有）。
   - `TgGpuDockTarget`/`QueryChildStatus`/`query_children` 因此从开机起即包含 target1；target1 在 dock 未连接时报告 disconnected，连接后由 `notify_child` 报告 connected。
5. **仍然需要一次用户/OS 切换动作**：按上述文档，HPD 不调用 recommend；要进入 target1，需要 **Win+P → “仅第二屏幕”**（触发 HOTKEY → `RecommendFunctionalVidPn`）或用户显示设置（USERMODE → 触发）。本版没有自动隐藏内屏/自动从 target0 切 target1（那会在缺乏上机验证时带来黑屏风险）；如果维护者要“插底座自动切外屏”，需要另立设计（例如 docked+HPD 时提前报告内屏 disconnected 并拒绝 target0 active），并先评估黑屏/回退风险。
6. 下一次带底座验证的判据：
   - 先确认 `KmdBuild=391`、`BootId` 非空；`DockHpdGate=1`、`DockFlagsGate=1`、`DockHpdProbed=1`、`DockHpd=1`；
   - `DockChildren=2`；`QChildRelations` 字节数应含 2 个 child；`DockNotifyAttempt=1`、`DockNotifyReady`、`DockNotifyChildStatus=0`、`DockNotified=1`、`ChildIndicated` 应有 target1 connected；
   - 然后按 **Win+P → 仅第二屏幕**：期望 `DockRecFvp=1`、`DockRecFvpStep=4`、`SetTimingsPathCount=2`、`SetTimingsActiveTarget=1`、`DockSetTargetExternal=1/Target=1/Result=0`、`DockSelected/LinkTrained=1`；
   - 若仍无 `DockRecFvp`（0xDEAD）：检查 Win+P 是否真的触发 HOTKEY/DisplaySwitch；若 OS 只发 SetTimings 而不发 Recommend，则 F2 的 recommend 路径不是可行入口，需改走 `SetTimings` 多 path（F1）或用户模式路径；
   - 若 `DockRecFvp=0`：说明 recommend 被调用但被 F2 跳过（看 `DockRecFvpReason` 是否 FIRMWARE/UNINITIALIZED/undocked）；若 `DockRecFvp=1` 但无 `SetTimingsPathCount=2`：看 `IsSupVidPn`/`EnumCofunc`/ETW SetTimings 退出状态；
   - 若 `DockNotifyAttempt=0`：检查 `Dock.Reported`/`Panel.ChildReported`/thread；若 `DockNotifyChildStatus != 0`：看 child 是否已被 OS 认知（`QChildRelations`/`DockChildren`）。
7. **`DockDpUp=0/DpAltUp=0`** 的最终判定需要 switchbattery 侧（task-12/13/15 范围）：KMD build39.1 只保证不再因 `DpUp` 阻止 `Flags=3`/open_port；若 `DpAltUp` 仍 0，需结合 `DockDpEnable`（注意 0=成功）、`DockAuxReady`、`DockDiscoverMask` 与 switchbattery 的 `DpAltUp`/`DockConfigured` 状态机共同判断；本任务未改 switchbattery。

### 9.6 build39.1 改动文件

```
tegra-x1-wddm/windows/dock.h            +DockHpd/HpdProbed
tegra-x1-wddm/windows/dock.c            +HPD gate/one-time probe/UART fallthrough/notify relax/reset call/KmdBuild 391
tegra-x1-wddm/windows/render_miniport.c +target1/2-children advertisement independent of first Start
tegra-x1-wddm/windows/trace_compat.c    +new tripwires, KmdBuild=391
（panel_vidpn.c / panel.c 保持 build39 的 F1/F2/F3/F8/F9.1/M1/L3 修改）
```

### 9.7 待确认/风险

- build39.1 未上机；KmdBuild/BootId 实际写入需在实机看 `KmdBuild=391`/`BootId` 非空确认。
- “插底座自动切外屏”未实现；需 Win+P/用户模式触发或后续自动隐藏内屏设计。
- `DockDpEnable=0` 是状态成功；真正的 `DpAltUp=0` 仍需 switchbattery 侧证据。
- `TgGpuResetTripwires` 现在在 AddDevice 调用；若 AddDevice 早于注册表/Parameters 可写，KmdBuild 仍可能写失败；上机若仍空，需把 reset 移到 `TgGpuPanelStart` 或 StartDevice（并验证 PASSIVE）；这是低成本备选。
- `notify` 放宽后可能更早调用 `DxgkCbIndicateChildStatus`；若 OS 未就绪会返回失败并重试；需看上机 `DockNotifyChildStatus`/`ChildIndicated` 是否稳定。

---

## 10. build39.2：39.1 未生效根因 / K4 / K5 / K6（task-14 后续）

### 10.1 build39.2 产物

- 构建脚本：`F:\switch-woa\build-kmd248.ps1` → `F:\switch-woa\build\kmd-dock-39.2\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.2\kit\tegragpurender\tegragpurender.sys`
  - size **429,472 B**
  - SHA-256 **`CD054194B6783E28791CE8431D1DDCE6E6356682B54182D634E21C7FB08FE650`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（测试证书，同前）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.2.patch`（54,738 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v239-dock-build392.log`
- 6 个源文件已同步 `publish` 快照；未部署、未重启、未改卡/系统、未 push；`KmdBuild=392`。

### 10.2 为什么 39.1 没生效：**加载镜像其实是 build39，不是 39.1**

现场（只读 SSH，2026-12-18 04:0x）实际读数：

| 观察 | 值 |
|---|---|
| `Win32_OperatingSystem.LastBootUpTime` | **2026-12-18 04:03:51** |
| `Win32_SystemDriver`（tegragpurender） | Running，`C:\Windows\system32\drivers\tegrapurender_v232.sys` |
| **本会话第一次** SSH（boot 后）读 `v232.sys` | **427,936 B，SHA `05CCA2B1...`（build39），LastWrite 02:52:54** |
| **稍后第二次** SSH 读 `v232.sys` | **428,960 B，SHA `12472F62...`（build39.1），LastWrite 03:19:56，CreationTime 03:39:21** |
| `PendingFileRenameOperations` | **空** |
| `C:\Windows\Temp\kmd39-restore.sys` | 427,936 B，SHA `05CCA2B1...`（build39 备份/恢复文件） |
| `C:\Windows\Temp\dock-check39.ps1` | 03:32 的检查脚本 |
| 当前 KMD 参数 | `KmdBuild`/`BootId`/`DockChildren`/`DockHpdGate`/`DockFlagsGate`/`DockNotifyAttempt` **全部缺失**；旧名 `DockNotifyChildStatus=0`、`DockNotified=1`、`ChildIndicated=3`、`QChildRelations=1`、`QChildRelationsBytes=84`、`SetTimingsPathCount=1` |

结论：

1. **第一次读取（boot 后）时，`v232.sys` 还是 build39（05CCA2B1 / 427,936 / 02:52:54）**；39.1（12472F62 / 428,960 / 03:19:56）是**之后才落到 `C:\Windows\System32\drivers\`** 的（或至少 boot 时加载的是 build39）。当前文件已是 39.1，但**本次 boot 没有重启**，Windows 运行的仍是已加载的 build39 映像。
2. 因此 build39.1 的所有新代码（`TgGpuResetTripwires` 调用、`DockHpdGate`/`DockFlagsGate`/`DockChildren`/`DockNotifyAttempt`、children=2、notify 放宽）**根本没有执行**；`KmdBuild`/`BootId` 缺失与 build39 没有 reset 调用完全一致；`ChildIndicated=3`/`DockNotified=1` 等旧名则可能是 build39/更早的残留（build39 不 reset，无法区分）。
3. **不是 39.1 源码/二进制缺这些代码**：直接对 build39.1 二进制做字符串检查，`DockChildren`/`DockHpdGate`/`DockFlagsGate`/`DockNotifyAttempt`/`DockAvailable`/`DockStartStatus` 均存在（本次对 build39.2 也做了同样核对，全部存在）。build39.1 的 `TgGpuDockInitialize` 调用在源码里；AUDIT2 仍建议放 `start_device` 顶部（K4），本版照做。
4. **部署注意**：文件时间（LastWrite/Creation）可能被复制工具保留，**不能仅凭文件时间/当前盘上 hash 判断已加载镜像**；必须在**替换后重启**，再以 `KmdBuild` 确认；`KmdBuild` 未出现 = 本 boot 仍未加载带 reset 的镜像。`PendingFileRenameOperations` 当前为空；部署脚本/恢复脚本（`kmd39-restore.sys`、`dock-check39.ps1`）可能把盘上文件换回 build39，需确认。
5. **不是 `DockAvailable` 导致 children=1 的 39.1 逻辑**：39.1 时根本没加载；`DockAvailable` 顺序是 `adapter.c:124` `TgGpuAcquireResources` → `adapter.c:133` `DockScanout` → StartDevice；本版仍加 `DockAvailable`/`DockStartStatus` trace 直接确认。

### 10.3 QChildRelations=1 / bytes=84 的含义（build39 的机制）

`query_children()`（`panel.c:296-326`）：

- `count = adapter->Dock.Reported ? 2 : 1`；
- `if (bytes < (count+1) * sizeof(*children)) return STATUS_BUFFER_TOO_SMALL;`
- `NotifyReady=TRUE` 只在 `count==2` 且通过 buffer 检查后设置。

build39 的 `render_miniport` 只在 `TgGpuDockStart` **首次返回成功**时 `*children=2`；若首次 Start 失败（Dc/callback 未就绪），`*children=1`、OS 按 1 个 child 分配 **84 B**（`QChildRelationsBytes=84`）；之后 dock 线程由 `adapter_reset` 重试成功，`Dock.Reported=TRUE`，OS 再调 `query_children` 时 `count=2`，但 `(2+1)*sizeof` > 84 → **`STATUS_BUFFER_TOO_SMALL`，在设置 `NotifyReady` 之前就返回** → target1 永远不进入 OS child relations；`ChildIndicated=3`/`DockNotified=1` 只能是旧 boot 残留。**这与现场 `QChildRelations=1`/bytes 84/无 target1/`SetTimingsPathCount=1` 完全吻合。**

build39.2：

- `render_miniport`：`DockAvailable || dock_status==SUCCESS || Dock.Reported || Dock.Thread` 任一为真 → `Target/Reported=TRUE`、`*children=2`；新增 `DockAvailable`/`DockStartStatus`/`DockChildren` trace；即使首次 Start 失败也保证 OS 按 2 child 分配（≥ `(count+1)*sizeof`）。
- `notify`：`Reported && Panel.ChildReported` 时即使 `NotifyReady=false` 也尝试 `notify_child` 并每轮重试（39.1 已有）；`DockNotifyAttempt`/`DockNotifyReady`/`DockNotifyChildStatus`/`ChildIndicated` 可验证。
- 预期下一 boot：`DockChildren=2`、`QChildRelationsBytes` **>84（2 child）**、`DockNotifyAttempt=1`、`ChildIndicated` 有 target1；`QChildRelations=1` 是“该 DDI 被调用”的标记，不是 child 数量。

### 10.4 K4：`TgGpuResetTripwires` 移到 `start_device` 顶部

- `render_miniport.c:128 start_device`：`TgGpuResetTripwires()` 作为第一动作（在 `TgGpuRecordStartup` 前）；`extern` 声明在文件头（AUDIT2 K4）。
- `dock.c`：移除 `TgGpuDockInitialize` 中的 reset 调用（AddDevice 阶段不写；保留 `DockHpd/HpdProbed` 字段初始化）；`KmdBuild` 值改为 **392**；`BootId=KeQueryInterruptTime()/10000000`。
- reset 后：所有 tripwire（含 K5 dock 名）先写 `0xDEAD`；`KmdBuild`/`BootId` 写实际值；后续 writer 覆盖。
- 仍需重启并使用新镜像才会看到 `KmdBuild=392`；若仍缺失，检查是否真的重启/加载了 build39.2（不要只看盘上 hash）。

### 10.5 K5/K6：tripwire 列表清理

**K5（追加到 reset 列表，避免旧 boot 残留）**：

`DockFiles DockBatteryStatus DockDpUp DockDpFlags DockDpEpoch DockOpenStatus DockClaimStatus DockHpdRead1 DockHpdRead2 DockHpdValue DockQueryAddress DockQueryValue DockSmmuRead DockSmmuValue DockAsidRead DockAsidValue DockDpEnable DockClockResult DockAuxResult DockHpd DockAuxReady DockCapsResult DockCaps0 DockCaps1 DockCaps2 DockCaps14 DockCapsExtResult DockCapsCheck DockPowerRead DockSinkPower DockPowerWrite DockEdidResult DockDiscoverMask DockConnected DockModes DockLinkTrained DockSelected DockNotified DockLinkStep DockLastStatus DockNotifyChildStatus DockSetTargetActive DockSetTargetMode DockSetTargetTarget DockSetTargetExternal DockSetTargetResult`，以及本版新增的 `DockChildren/DockAvailable/DockStartStatus/DockHpdGate/DockHpdProbed/DockFlagsGate/DockNotifyAttempt/DockNotifyReady/DockStatusInvalidHpdPoll/DockLinkFailures/DockLinkRetryMs/DockLinkBackoff/DockSetTargetMappedMode/DockPowerState/DockPowerD0Skip`。

**K6（13 个无 writer 名字）处理**：

- 补 writer（7 个）：
  - `commit_vidpn`、`update_active_path`、`source_visibility`：`DISPLAY_WRAPPER` 在 `name##_impl` 后 `TgGpuRecordValue(#name,(long)status)`（`set_timings` 原本已有 writer，wrapper 也会写它的 status）；
  - `IsSupVidPnResult`：`is_supported` 入口写 0，空/成功路径写结果；
  - `QHwCaps`：`query_hardware_capability` 入口写 1；
  - `BootTargetId`、`BootAcpiId`：`query_children` 写实际值。
- 从 reset 列表删除（6 个，无 writer）：`UpdLinkInfo`、`SetPrimary`、`SetPrimaryMpo`、`QAI_Type`、`QAI_Status`、`QAI_FailType`（7 个补 writer + 6 个删除 = AUDIT2 K6 的 13 个名字；不再长期 `0xDEAD` 误判）。
- 重复的 `ChildIndicated` 只保留一处。
- 其余 dock 名均有实际 writer（见 `dock.c` / `render_miniport.c`）；`DockHpdEdge` 是 **switchbattery 1.0.0.27+** 的 trace，不是 KMD 名，未加入 KMD 列表（现场 KMD 参数里出现它应是读取/混列）。

### 10.6 下一 boot 必读参数（按顺序）

> 必须先**替换镜像后重启**；建议先确认盘上 hash = `CD054194...`，重启后先看 `KmdBuild`。

1. `KmdBuild=392`、`BootId` 非空；`DockAvailable=1`；`DockStartStatus`（0 或失败码）；`DockChildren=2`。
2. `DockHpdGate`/`DockHpdProbed`/`DockFlagsGate` 为实际值（0/1，不应是 0xDEAD）；`DockHpd=1`、`DockDpUp`、`DockDpFlags`；`DockNotifyAttempt=1`、`DockNotifyReady`、`DockNotifyChildStatus`、`DockNotified=1`、`ChildIndicated`（uid*2+1=3 表示 target1 connected）。
3. `QChildRelations=1`、**`QChildRelationsBytes` > 84**（2 child 的 buffer；例如 168/252，按 WDK 对齐）；`QChildRelations` 是“DDI 被调用”，不是 child 数。
4. `SetTimingsPathCount=1`、`SetTimingsActiveTarget=0`、`DockSetTargetActive=1/Target=0/External=0` 在**开机默认内屏**时仍属正常（boot modeset 单 path target0）；**Win+P → 仅第二屏幕**后应变为 `SetTimingsPathCount=2`、`SetTimingsActiveTarget=1`、`DockSetTargetExternal=1/Target=1/Result=0`、`DockSelected/LinkTrained=1`。
5. **`DockRecFvp` 可能仍 `0xDEAD`（未调用）**：HPD 不调用 `RecommendFunctionalVidPn`（WDK 只有 HOTKEY/USERMODE/FIRMWARE）；不要以它作为 Win+P 成功判据；以 **`QChildRelationsBytes` > 84 + `SetTimingsPathCount=2` + `DockSetTargetExternal=1`** 为准。若 Win+P 后 `DockRecFvp` 仍 0xDEAD，说明 OS 走的是 `SetDisplayConfig`/SetTimings 而非 Recommend；F1 的多 path SetTimings 仍应生效。
6. 若 `KmdBuild` 仍缺失：**镜像没真正加载/未重启**（回到 §10.2），或 reset 未执行；检查 `DockChildren`/`DockHpdGate` 是否也缺（若全缺=旧镜像；若只有 KmdBuild 缺=reset 未跑）。
7. 若 `DockChildren=2` 但 `QChildRelationsBytes` 仍 84：OS 按旧 child 数分配/缓存；看 `ChildIndicated`/`DockNotifyChildStatus`，必要时用 `pnputil`/Win+P 触发重枚举；说明 `*children=2` 已对但 OS 未更新 buffer。

### 10.7 本次未做/限制

- 未部署、未重启、未改卡/系统、未 push；build39.2 未上机；build39.1 未真正加载过，未验证其代码（39.2 包含其改动）。
- 未改 switchbattery；`DockDpUp=1/DpFlags=3` 现由 switchbattery 1.0.0.28 报告；`DockDpEnable=0` 是 DP_ENABLE 的 NTSTATUS 成功；`DockHpdEdge` 是 switchbattery trace。
- 未实现“插底座自动切外屏”；仍需 Win+P/用户模式；推荐 DDI 不是 HPD 触发。
- K4 选择 `start_device`，已移除 `TgGpuDockInitialize` 的 reset；若 start_device 之前有 DDI 写 tripwire，会被 reset 覆盖（首次任何 DDI 前已有；符合 AUDIT2 K4）。

---

## 11. build39.3：canary 定位真实 StartDevice 入口 + Zw 建值 + children=2（2026-12-18 04:4x）

### 11.1 build39.3 产物

- 构建脚本：`F:\switch-woa\build-kmd250.ps1` → `F:\switch-woa\build\kmd-dock-39.3\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.3\kit\tegragpurender\tegragpurender.sys`
  - size **430,496 B**
  - SHA-256 **`FF468B456F2402A5F1337F2E1C93CCF46C5FDB330D2DE65996330C4A51D98EED`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（测试证书，同前）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.3.patch`（62,138 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v240-dock-build393.log`
- 8 个源文件已同步 `publish` 快照；未部署、未重启、未改卡/系统、未 push；`KmdBuild=393`。

### 11.2 39.2 现场与“为什么 reset 没跑”的静态核对

**现场（维护者提供 + 本会话只读 SSH 复核）**：

- boot `2026-12-18 04:42:56`；`v232.sys` = 429,472 B / `CD054194…`（39.2）；`Page`/module 显示 v232 Running、base=0xfffff8032ae50000、size=466944；完整 boot（HiberbootEnabled=0、无 hiberfil、无 41/42/107）。
- 预建的 `KmdBuild/BootId/DockChildren/DockAvailable/DockStartStatus/DockHpdGate/DockHpdProbed/DockFlagsGate/DockNotifyAttempt/DockNotifyReady/DockStatusInvalidHpdPoll` 全 **0**；`commit_vidpn=0xDEAD`（旧）；`KmdBuild` 未变 393/392。
- 当前 SSH 读数：`DockDpUp=1`、`DockDpFlags=3`、`DockDpEpoch=2`、`DockHpd=1`、`DockAuxReady=1`、`DockOpenStatus=0`、`DockEdidResult=0`、`DockDiscoverMask=3`、`DockConnected=1`、`DockModes=3`、`DockSelected=0`；`DockFiles=0`、`DockBatteryStatus=0`；`QChildRelations=1`、`QChildRelationsBytes=84`；`SetTimingsPathCount=1`；`DockRecFvp` 空；`DockNotified=1`、`ChildIndicated=3`、`DockNotifyChildStatus=0`（旧值，可能旧 boot 残留）。

**静态入口核对（39.2 源码/对象）**：

1. `render_miniport.c:377`：`d.DxgkDdiStartDevice=start_device;`；`start_device`（render wrapper）顶部 line 135 `TgGpuResetTripwires();`。
2. `render_miniport.c:162`：wrapper 调 `TgGpuDdiStartDevice(context,start,dxgk,sources,children)`；后者 `adapter.c:108`，在 `adapter.c:181` 由 `TgGpuRegisterAdapterDdis` 先设成 `DxgkDdiStartDevice`，随后被 render 的 `start_device` 覆盖；**整个源码只有这两处 `DxgkDdiStartDevice=`**；`probe.c` 的 DriverEntry 是 WDF control 驱动，不是 display 入口。
3. **反汇编 `render_miniport.obj`（39.2）**：
   - `start_device` 0x4c：`BL TgGpuResetTripwires`（relocation 明确）；0x5c `BL TgGpuRecordStartup`；即 **39.2 wrapper 确实含 reset 调用**（不是源码/obj 缺失）。
   - `adapter.obj` 的 `TgGpuDdiStartDevice`（39.2）**没有** reset 调用（只有资源/引擎初始化）；39.3 才加入。
4. 因此 **静态 DDI 入口链 = `start_device` wrapper → `TgGpuDdiStartDevice` base**；**39.2 的 reset 在 wrapper**；若真实 boot 走 wrapper，reset 应运行；若不运行，只可能是：
   - (a) 实际执行的镜像不是 39.2（文件 hash/module metadata 不等于内存代码）；
   - (b) 真实入口是 base（`TgGpuDdiStartDevice`）而不是 wrapper（例如实际 DriverEntry/DDI 表不是 render 的；AUDIT2 的 K4 建议正基于此风险）；
   - (c) `TgGpuResetTripwires` 执行但 `RtlWriteRegistryValue` 在早期 StartDevice 失败（预建值仍 0 不支持“Rtl 成功重写”；但若只写新值名，可能失败）；
   - (d) `CallbackMode`/路径分支解释不了 `DockChildren=0`/`KmdBuild=0`，只解释 `DockHpdGate=0`。
5. **39.3 的对策**：
   - reset 同时放在 **`TgGpuDdiStartDevice` base**（adapter.c）和 **`start_device` wrapper**（保留）；
   - 用 **`ZwCreateKey`+`ZwSetValueKey`** 替换 `RtlWriteRegistryValue`，确保缺失值可创建、已有值可覆盖；
   - 加 **canary**（见 §11.3）覆盖 AddDevice/DdiStart/StartDevice/Platform/PanelStart/DockInit/DockStart/Poll/Request(Cb/Ioctl)/QueryChildren/Notify/SetTarget/Children；
   - children=2 同时放在 base（`DockAvailable || DockBoard || DockSynthetic`）与 wrapper。
   - **无法在静态上进一步区分 (a)/(b)/(c)；canary 一次 boot 即可定案。**

### 11.3 canary 列表与判读（**必须下个 boot 前删除/预建 `KmdCanary*`**）

39.3 在以下位置写 `KmdCanary* = 393`（均为 DWORD；**canary 名字故意不放进 reset 列表**，避免 reset 把 AddDevice/入口 canary 清掉；因此**请在部署/boot 前删除所有 `KmdCanary*` 值，或预建为 0**；`write_named_raw` 现用 Zw 可自建，但旧镜像不会写）：

| canary | 写入位置 | 含义 |
|---|---|---|
| `KmdCanaryReset` | `TgGpuResetTripwires` 末尾 | reset 真的执行了（且 Zw 写入可用） |
| `KmdCanaryStartDevice` | `start_device`（render wrapper）reset 后 | wrapper 被调用 |
| `KmdCanaryDdiStart` | `TgGpuDdiStartDevice` 入口 | base 被调用 |
| `KmdCanaryDdiAfterReset` | base 内 `TgGpuResetTripwires` 后 | base 的 reset 执行 |
| `KmdCanaryDockInit` | `TgGpuDockInitialize`（AddDevice） | AddDevice/DockInitialize 被调用 |
| `KmdCanaryPlatform` | `TgGpuStartPlatformAdapter` | platform 启动 |
| `KmdCanaryPanelStart` | `TgGpuPanelStart` | panel 启动 |
| `KmdCanaryDockStart` | `TgGpuDockStart` | dock 线程启动 |
| `KmdCanaryPoll` | `poll_port` | dock 轮询（dock 线程确实跑） |
| `KmdCanaryReqCb` | `request` 回调分支 | callback mode 生效 |
| `KmdCanaryReqIoctl` | `request` IOCTL 分支 | 走 SwitchBattery IOCTL |
| `KmdCanaryQueryChildren` | `query_children` | OS 查询 child relations |
| `KmdCanaryNotify` | `notify` | child indication/恢复逻辑进入 |
| `KmdCanarySetTarget` | `TgGpuDockSetTarget` | SetTarget 被调用 |
| `KmdCanaryDdiChildren` | base `TgGpuDdiStartDevice` 末尾 | base 返回的 `*children`（0/1/2） |
| `KmdCanaryStartChildren` | render wrapper 末尾 | wrapper 返回的 `*children`（1/2） |
| `KmdCanaryDdiDockAvail` | base | base 时 `Resources.DockAvailable` |
| `KmdCanaryDdiBoard` | base | base 时 `Resources.DockBoard` |

额外观测（已有/新增）：

- `KmdBuild=393`、`BootId` 非空；
- `DockChildren`、`DockAvailable`、`DockBoard`、`DockStartStatus`；
- `QChildRelations=1`、`QChildRelationsBytes`（首次 QueryChildRelations 的 buffer；children=2 时应 >84）；
- `SetTimingsPathCount`；`DockDpUp`/`DockDpFlags`/`DockDpEpoch`；`DockNotifyAttempt`/`DockNotifyReady`/`DockNotifyChildStatus`/`ChildIndicated`；`DockHpdGate`/`DockHpdProbed`/`DockFlagsGate`。

**判读矩阵**：

- **`KmdCanaryPoll=393`、`KmdCanaryStartDevice=393`、`KmdCanaryDdiStart=393`、`KmdCanaryReset=393`、`KmdBuild=393`**：39.3 已加载；wrapper/base 均走；reset/Zw 正常；看 `DockChildren/QChildRelationsBytes` 是否 2/>84。
- **`KmdCanaryDdiStart=393` 但 `KmdCanaryStartDevice` 缺失/0**：真实入口是 base（`TgGpuDdiStartDevice`），wrapper 未走；39.3 的 base reset/children 生效；`DockChildren` 可能仍 0（wrapper 未写），看 `KmdCanaryDdiChildren`/`KmdCanaryStartChildren`；若 base 走了但 Panel/Dock 未启动，需把 panel/dock 启动也移到 base 或修正 DDI 表。
- **只有 `KmdCanaryDockInit=393`/`KmdCanaryPoll=393`，入口 canary 全无**：StartDevice 走了另一条路径/别的镜像；`KmdCanaryPoll=393` 至少证明 39.3 代码在跑。
- **全部 canary 缺失/仍为 0，`DockDpUp` 仍被重写**：磁盘/加载镜像仍是旧 build（`KmdBuild` 不出现）；先解决“重启后加载镜像”问题，再看代码。
- **`KmdCanaryStartDevice=393` 但 `KmdCanaryReset` 缺失，且 `KmdBuild` 非 393**：wrapper 进入但 reset 调用/写入未生效（检查 `KmdCanaryStartDevice` 是否在 reset 后、Zw 是否可用；39.3 已把 reset 放 base+ wrapper）。
- **入口 canary 有，`DockHpdGate` 0 但 `KmdCanaryReqIoctl=393`、`KmdCanaryReqCb` 缺失**：`CallbackMode=false`，走 IOCTL；`Flags` 来自 switchbattery；需查回调注册（`\Callback\SwitchWoaDpAlt`/`register_dp_callback`）。
- **`DockChildren=2` 但 `QChildRelationsBytes` 仍 84**：首次 `*children` 已 2，但 OS 仍按 1 child 分配/缓存；看 `KmdCanaryQueryChildren`/`KmdCanaryDdiChildren`/`KmdCanaryStartChildren`，必要时用 `pnputil` 重枚举/确认 OS 是否再次 QueryChildRelations。
- **`DockChildren=2` 且 `QChildRelationsBytes` >84**：child 列表已正确，target1 在 OS 中可见；之后只需 Win+P 触发 SetTimings 多 path（`SetTimingsPathCount=2`、`DockSetTargetTarget=1`、`External=1`、`Selected=1`）。
- **`DockRecFvp` 仍可能 0xDEAD（未调用）**：HPD 不调用 RecommendFunctionalVidPn；不要作判据；以 `QChildRelationsBytes`>84 + `SetTimingsPathCount=2` + `DockSetTargetExternal=1` 为准。

### 11.4 children=2 的双保险（首次 QueryChildRelations 即 2）

- **base `TgGpuDdiStartDevice`**（adapter.c）：在 `TgGpuAcquireResources` 之后、返回前：
  ```c
  if(DockAvailable || DockBoard || DockSynthetic) {
      Dock.Target = Boot.TargetId==0?1:0;
      Dock.Reported = TRUE;
      *children = 2;
  }
  ```
  `TgGpuRecordValue("KmdCanaryDdiChildren",(long)*children)` 记录实际返回。
- **render wrapper `start_device`**：`DockAvailable || DockBoard || DockSynthetic || dock_status==SUCCESS || Reported || Thread` → `*children=2`；`KmdCanaryStartChildren`/`DockChildren` 记录。
- 这样无论 dxgkrnl 直接调 base 还是 wrapper，首次 StartDevice 返回的 `*children` 都是 2（只要 dock 硬件存在）；不再依赖后续 Retry/QueryChildRelations 重新分配 84B buffer。
- 若 `DockAvailable` 在首次 StartDevice 尚为 false 但 `DockBoard`/`DockSynthetic` 已置位，仍返回 2；`KmdCanaryDdiDockAvail`/`KmdCanaryDdiBoard` 会显示当时状态。

### 11.5 `write_named_raw` 改为 Zw 建值/覆写（C）

- 39.2 及以前：`RtlWriteRegistryValue(RTL_REGISTRY_SERVICES, L"tegragpurender\\Parameters", ...)`；新值名/metadata 在某些时机不出现。
- 39.3：`ZwCreateKey(KEY_SET_VALUE)` 打开/创建 `\Registry\Machine\System\CurrentControlSet\Services\tegragpurender\Parameters`；`ZwSetValueKey(..., REG_DWORD, ...)` 创建缺失值并覆写已有值；失败才 fallback 到 `RtlWriteRegistryValue`。
- 仍保留 PASSIVE 限制（`KeGetCurrentIrql()!=PASSIVE_LEVEL` 直接返回）；`TgGpuRecordValue` 也检查 PASSIVE。
- **若下个 boot `KmdCanary*`/`KmdBuild` 出现，说明 Zw writer 可用；若仍全 0 但入口 canary 不出现，是镜像/入口问题，不是 writer。**

### 11.6 其他保留/未改

- 39.2 的 K5/K6 清理、`KmdBuild` 值（392→393）、F1/F2/F3/F8/F9/F13/H1/H2/M1/L2/L3 全保留。
- 未改 switchbattery；`DockDpUp=1/DockDpFlags=3` 为当前值；`DockDpEnable=0` 是 DP_ENABLE 的 NTSTATUS 成功；`DockHpdEdge` 是 switchbattery trace。
- 未实现“自动切外屏”；仍需 Win+P/用户模式。
- **canary 名字未加入 reset 列表**：boot 前请删除 `KmdCanary*`（或预建 0）；否则旧 boot canary 可能残留。`KmdBuild/BootId`/Dock*/Q* 等仍在 reset 列表内。
- 39.3 的 `TgGpuDdiStartDevice` 新增 reset/children 也会被单元测试调用（`tests/test_context_windows.c` 直接调 base）；未运行测试；若测试对 `*children==0` 有断言，需要同步更新测试/评估（本次只构建，不改 tests）。

---

## 12. build39.4：F12 多路径 + 收口版（2026-12-18 05:1x）

> **本版为 KMD 收口版**：39.3 已证明 canary/Zw writer/reset/children 生效；39.4 把 F12 多路径、AUDIT2 §1.8 剩余 KMD 项、HPD 感知门控、可观测性一次做完。未部署、未重启、未改卡/系统、未 push；switchbattery 1.0.0.28 不动。

### 12.1 build39.4 产物

- 构建脚本：`F:\switch-woa\build-kmd252.ps1` → `F:\switch-woa\build\kmd-dock-39.4\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.4\kit\tegragpurender\tegragpurender.sys`
  - size **436,640 B**
  - SHA-256 **`C5F90663859D8D0169F66E2A26295067E5A12F179A2A719993A3D38EDD95D3CE`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（测试证书，同前）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.4.patch`（89,486 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v241-dock-build394.log`
- 8 个源文件已同步 `publish` 快照；`KmdBuild=394`；canary 值 **394**；未部署/未重启/未改卡/未 push。

### 12.2 39.4 包含项 / 仍未做项（总清单）

**包含（KMD 收口）**

1. **F12 多路径**：`acquire_all_paths`/`release_all_paths`、`validate_external_modes`/`validate_internal_modes`、`update_path_support`；`add_source` 支持 native+dock 并集；`is_supported`、`enumerate_modes`、`validate_commit` 重写；`commit_vidpn_impl` 走多路径 validate；`SetTimings` 多路径（39.3 已有，保持）。
2. **F12 trace**：`IsSupVidPnPaths/Targets/Target0/Target1/Rot0/Rot1/Scale0/Scale1/Result`、`EnumPaths/EnumTarget/EnumTarget0/EnumTarget1/EnumInternalTarget/EnumResult`、`ValidatePaths/ValidateTarget/ValidateExternal/ValidateResult`。
3. **HPD 感知门控**：`gate = up || DockHpd || !HpdProbed`（去掉 `Connected`），HPD low 时 `HpdProbed=1` 并 `retire()` 释放探测时的 AUX/rail/clock；保留 `DpUp`/HPD 死锁修复；`DockHpdGate/Probed/FlagsGate` 仍写（change-only）。
4. **`QChildStatusConnected`**：`query_child_status` 写实际 `status->HotPlug.Connected`（0/1）。
5. **`fill_timing_result`**：接收 `set_timings_impl` 实际 `status`；成功 `ConnectionStatus=14`，失败 **`TgGpuLinkConfigurationFailed=13`**；不再永远报成功。
6. **高频写改 change-only**：`poll_port`/`request`/`notify` 的定点 trace 用 `trace_change`（`TraceCache` sentinel，首次/变化时写）；`TgGpuDockTraceReset` 在 DockInit、start_device reset 后、base reset 后清 cache；canary `KmdCanaryPoll/Notify/ReqCb/ReqIoctl/SetTarget` 改 change/once，仍会首次写 394；`KmdCanaryDockInit/StartDevice/DdiStart/...` 仍直接写；`DockRecFvp` 不强制调用。
7. **K5/K6**：39.2 的 7 个 writer + 删除 6 个无 writer 名字保留；新增 `QChildStatusConnected`、F12 trace、`DockKmdEpoch/DockBatteryValid/DockBatteryLanes/DockProvider/DockCallbackMode` 进 reset 列表；`commit_vidpn/update_active_path/source_visibility` 走 `DISPLAY_WRAPPER` 真实写 status；`IsSupVidPnResult/QHwCaps/BootTargetId/BootAcpiId` 有 writer。
8. **canary/Zw**：39.3 机制保留；`KmdCanary*` 值改 394（与 393 区分）；`ZwCreateKey/ZwSetValueKey` 保留；canary 名仍不在 reset 列表（boot 前请删除/预建 0）。
9. **39.2 的 F13 gate** 修复已并入；`DockHpGate` 不再恒真。

**仍未做 / 明确边界**

1. **真 Extend / 真 Duplicate**：KMD 仍是单 source、单 active path。`is_supported` 会接受 external+internal（含 source1 的 extend 形态）并选 **external**；`validate_commit`/`commit` 也选 external、忽略 internal；`enumerate` 在 source 未 pinned 时同时列 internal 模式、pinned 到 dock 时只列 external。结果是 **外屏可出图**，但 **不是真 Extend（双 source/双 scanout）也不是真 Duplicate（双 active 同内容）**；internal 会保持关闭。真 Extend 需要 source1/第二 CRTC，真 Duplicate 需要双头 flip/同步，未实现。
2. **F9.3** `TgGpuDockSetTarget` 持 `Gate` 做 link/video、`notify` 也取 `Gate` 未重构。
3. **`fill_timing_result`** 仅在后半段（validate/deactivate/activate 后）按实际 status 填；`set_timings_impl` 最前面的结构错误（坏 target/sync/重复/active>1）仍直接 return、不填 result；如需所有失败都带 TargetState，可后续补。
4. **自动切外屏** 未做：HPD 不调用 `RecommendFunctionalVidPn`；仍需 Win+P/用户模式或 `SetDisplayConfig`；`DockRecFvp` 可能仍 0xDEAD（正常）。
5. **HPD 重插**：HPD 感知门控下，HPD low 后 `HpdProbed=1`、`DockHpd=0`、无 AUX/rail；重插依赖 switchbattery `DpUp`（1.0.0.28 当前为 1）或新的 HPD 边沿（KMD 已关闭 AUX，不能轮询 HPD）；若 `DpUp` 不回升，重插可能不自动重新 open_port。**这是 HPD 感知门控的代价**；需要 switchbattery DpUp/回调或另加低频重探。
6. **switchbattery/USB/热插拔/PHY/UEFI/I2C/charger/双电池** 不在本任务；`DockDpUp=1/DpFlags=3` 由 1.0.0.28 提供。
7. **`commit_vidpn` 2 路径** 选择 external；`PathPoweredOff` 时仍会去激活 external；无 `DXGKARG_COMMITVIDPN` 每 path active 语义；真 clone/extend 未做。
8. **`validate_commit`** 对 2 路径 external+internal 只要求 external pinned；internal 路径被忽略（即使 source1/unpinned）；这是 external 优先策略，不是真正校验双路可同时驱动。

### 12.3 F12 改了哪些函数（`panel_vidpn.c`）

```text
acquire_all_paths()/release_all_paths()      topology 遍历（最多 2 path），替代 count==1 限制
validate_external_modes()                   external path 的 pinned/source/target/dock mask 校验；require_pinned 控制 IsSupported(可 unpinned) vs Commit(必须 pinned)
validate_internal_modes()                   internal-only path 校验（native；external 存在时 internal 被忽略）
update_path_support()                       per-path Scaling/RotationSupport/pivot 更新
add_source(..., ULONG mask, BOOLEAN native) source mode set：native + 720p/1080p 并集
is_supported()                              接受 0/1/2 path；external+internal → external 有效即 supported（internal 视为 inactive/忽略）；>2、重复 target、source!=0、坏 target → false；记录 IsSupVidPnPaths/Targets/Target0/1/Rot0/1/Scale0/1/Result
enumerate_modes()                           path 数不再==1；external 优先：枚举 target1 720/1080；source 未 pinned 时把 internal native 并集加入 source mode set、target0 列 native、target1 列 dock；source 已 pinned dock 时跳过 internal；记录 EnumPaths/Target/Target0/1/InternalTarget/Result
validate_commit()                           多 path：external 优先、校验 external（需 pinned）；internal-only 走 internal 校验；2 path internal 被忽略；记录 ValidatePaths/Target/External/Result
commit_vidpn_impl()                         继续调用 validate_commit；2 path 提交选 external target/mode；PathPoweredOff 时去激活
set_timings_impl()                          F1 多 path 保持；fill_timing_result 按实际 status 报 13/14；validate_target_path 仍按 target 校验
```

- `acquire_path()` 删除（不再需要 count==1）；`acquire_target_path`/`validate_target_path`（SetTimings 用）保留。
- `is_supported` 对 `acquire_all_paths` 的 `INVALID_VIDPN_TOPOLOGY`（>2）返回 `STATUS_SUCCESS` + `IsVidPnSupported=FALSE`（与旧行为一致：无效拓扑=不支持）；`enumerate`/`validate` 返回 invalid。

### 12.4 预期 trace（Win+P / SetDisplayConfig external / extend / clone）

**external 2-path（target0 内屏 + target1 外屏；Win+P/SetDisplayConfig 常见形态）**

- `IsSupVidPn=1`、`IsSupVidPnPaths=2`、`IsSupVidPnTargets = 0 | (1<<8) = 256`（若 Boot.TargetId=0，Dock.Target=1）；`IsSupVidPnTarget0=0`、`IsSupVidPnTarget1=1`、`IsSupVidPnRot0/1`、`IsSupVidPnScale0/1`；**`IsSupVidPnResult=1`**。
- `EnumCofunc=1`、`EnumPaths=2`、`EnumTarget0=0`、`EnumTarget1=1`、`EnumTarget=1`、`EnumResult=0`；source 未 pinned 时 `EnumInternalTarget=0`；source 已 pinned dock 时无 `EnumInternalTarget`（internal 跳过）。
- `set_timings` 成功路径：`set_timings=0`、`SetTimingsPathCount=2`、`SetTimingsActiveCount=1`、`SetTimingsActiveTarget=1`、`SetTimingsDeactivateStatus=0`；`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`；`DockSelected=1`、`DockLinkTrained=1`、`DockLinkStep=0`。  
  - 失败时 `fill_timing_result` 使 `TargetState.ConnectionStatus=13`（`LinkConfigurationFailed`）而不是 14。
- `CommitVidPn` 路径：`commit_vidpn=0`、`ValidatePaths=2`、`ValidateTarget=1`、`ValidateExternal=1`、`ValidateResult=0`；`DockSetTarget...` 同。
- **若 `IsSupVidPnPaths=2` 但 `IsSupVidPnResult=0`**：看 `IsSupVidPnTargets/Target0/1` 是否 target 非法/重复，external 的 `TgGpuDockModes` 是否 0、pinned 模式是否不在 Mask、`DockHpd`/`DockDpUp` 状态；`IsSupVidPnResult` 已真实写入。
- **extend（双 source：source0+source1）**：`is_supported` 会接受（internal 被忽略）；`ValidateTarget=1`/`ValidateExternal=1`；实际只激活 external；`source1` 不会驱动；不是真 extend。
- **clone（同 source0，target0+target1 双 active）**：`IsSupVidPnResult=1`；`commit`/`SetTimings` 后只 external 激活；`DockSelected=1`；internal 关闭；不是真 clone。

**internal-only**：`IsSupVidPnPaths=1`、`IsSupVidPnTargets=0`、`IsSupVidPnResult=1`（或 0 当模式不支持）；`EnumPaths=1`、`EnumTarget=0`；`ValidatePaths=1`、`ValidateTarget=0`、`ValidateExternal=0`；`ValidateResult=0`。

**`DockHpdGate` 预期**

| 状态 | `DockHpd` | `DockHpdProbed` | `DockHpdGate` | `DockFlagsGate` | 说明 |
|---|---|---|---|---|---|
| 掌机，boot 首次探测前 | 0 | 0 | 0 | 1（`!HpdProbed`） | 允许一次 open_port 探测 |
| 掌机，首次 HPD 低后 | 0 | 1 | 0 | 0 | `retire()` 释放 AUX/rail；后续 Flags=0，不常开 |
| 底座，HPD 高 | 1 | 1 | 1 | 1 | 锁存 HPD；即使 `DpUp=0` 也保持打开（死锁修复） |
| 底座，DpUp=1（1.0.0.28） | 1/0 | 1 | 1/0 | 1（DpUp） | HPD 锁存或 DpUp 任一可开 |
| 拔底座 HPD 低 | 0 | 1 | 0 | 0（若 DpUp 也 0） | 释放 AUX/rail；等待重插 DpUp/HPD |

- **`Connected` 不再参与 gate**；`DockHpdProbed` 为 1 是“已探测”，不是“已连接”。
- 若掌机 `DockHpdGate=1` 或 `DockFlagsGate=1` 持续：检查 `DpUp` 是否被 switchbattery 误报 1（`up` 为真）或 `HpdProbed` 未置位（复位逻辑）；`DockHpd=1` 不应在掌机出现。
- 重插：`DpUp` 可能由 switchbattery 置 1；若 `HpdProbed=1` 且 `DockHpd=0` 且 `DpUp=0`，KMD 不会自己重开 AUX（无 HPD 边沿可读）——见 §12.2 未做项 5。

**`QChildStatusConnected`**：`query_child_status` 对 target1 应写 1（connected），内部屏在 `PanelHidden=true` 时写 0、否则 1；`QChildStatusUid` 对应 0/1。

### 12.5 canary 与 reset 注意（39.4）

- canary 值改为 **394**（`KmdCanary*`；`KmdBuild=394`）；`KmdCanaryReset` 在 `TgGpuResetTripwires` 内写 394；canary 名仍**不在** reset 列表；boot 前请删除 `KmdCanary*` 或预建 0。
- `TgGpuDockTraceReset` 清 `TraceCache`（sentinel `0x7fffffff`）；调用点：`TgGpuDockInitialize`、`start_device` reset 后、`TgGpuDdiStartDevice` reset 后；保证 change-only trace 首次/恢复写仍出现。
- 保留 39.3 的 `TgGpuDockTraceReset`/`TgGpuDockInitialize`/`start_device`/`TgGpuDdiStartDevice` canary 与 Zw writer。
- `DockRecFvp` 仍不强制调用；`DockRecFvp=0xDEAD` 属正常；以 `QChildRelations=2`/`QChildRelationsBytes`>84 + `SetTimingsPathCount=2` + `DockSetTargetExternal=1` 为准。

### 12.6 风险/限制

- F12 的“external 优先、internal 忽略”是单 source 硬件下的折中；若 Windows 期望真 clone/extend 并把 internal 保持 active，实际只外屏出图，可能影响 OS 拓扑状态；上机优先验证 external-only/“仅第二屏幕”。
- `is_supported` 对 2 path 接受，可能让 Windows 认为 extend/clone 可行并继续提交；commit 后 internal 被忽略；若 OS 因 internal 未激活而重试/黑屏，需要后续真多路径实现或只接受 external-only（当前策略偏“先让外屏亮”）。
- `fill_timing_result` 早期结构错误不填（见未做项 3）。
- HPD 重插依赖 DpUp（见未做项 5）。
- **未部署/未重启/未改卡/未 push**；39.4 未上机；以上为源码/编译验证与预期。

### 12.7 下一 boot 必读

1. `KmdBuild=394`；`KmdCanaryReset/StartDevice/DdiStart/DdiAfterReset/DockInit/Platform/PanelStart/DockStart/Poll/ReqCb/ReqIoctl/QueryChildren/Notify/SetTarget` = 394（按需删除/预建）；`KmdCanaryPoll` 现在是 change/首次写，仍应出现一次。
2. `QChildStatusConnected`（target1 应为 1）；`DockHpdGate/Probed/FlagsGate` 按 §12.4 判断；`DockHpd`/`DockDpUp`/`DockDpFlags`。
3. Win+P/SetDisplayConfig external 后：`IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`、`IsSupVidPnResult=1`；`EnumPaths=2`、`EnumTarget=1`、`EnumResult=0`；`ValidatePaths=2`、`ValidateTarget=1`、`ValidateExternal=1`、`ValidateResult=0`；`SetTimingsPathCount=2`/`ActiveTarget=1` 或 `commit_vidpn=0`；`DockSetTargetTarget=1/External=1/Result=0`；`DockSelected=1/LinkTrained=1`。
4. 若 `IsSupVidPnResult=0`：看 `IsSupVidPnPaths/Targets`（0/1/2；target 是否 0/1）、`TgGpuDockModes`、`DockHpd`；若 `ValidateResult!=0` 看 `ValidateTarget/External`、pinned 模式、`TgGpuDockModes`。
5. 若 `SetTimingsPathCount=1` 且 `IsSupVidPnResult=1`：OS 可能仍以单 path 提交/未真正切换；看 `SetTimingsActiveTarget`/`DockSetTarget...`/`commit_vidpn`；必要时 `SetDisplayConfig` 在 console session 再试或 Win+P 选“仅第二屏幕”。
6. 若掌机 `DockHpdGate=1` 持续：看 `DockHpdProbed`（应为 1）和 `DpUp`（应 0）；若 `DockHpd=1` 无底座，检查 HPD 读取/AUX；若 `HpdProbed=0` 复位逻辑。
7. 若重插不外屏：看 `DockDpUp` 是否回升到 1；若 0，KMD 因 HPD 感知门控不会自己重开（未做项 5）。

---

## 13. build39.5：external source1（39.4b 热修，2026-12-18 05:2x）

### 13.1 现场结论（39.4）

- `IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`（Target0=0、Target1=1）、`Rot0=1/Rot1=254`、`Scale0=1/Scale1=254`，但 **`IsSupVidPnResult=0`**。
- `EnumPaths=1`、`EnumTarget=0`、`EnumTarget1=0xFFFFFFFF`、`EnumResult=0`：OS 只枚举到内屏（source0→target0）。
- `SetDisplayConfig(external)` 不提交：`commit_vidpn=0xDEAD`、`SetTimingsPathCount=1`、`DockSelected=0/LinkTrained=0/LinkStep=0xDEAD`；GPU 已起（Display OK、BootGpuMeasuredKhz=729600、DockDpUp=1、DockModes=3、DockEdidResult=0）。
- **根因（与维护者判断一致）**：Windows external-only/second-screen 形态可以是 **external path = source1→target1**（internal path 是 source0→target0，inactive/保留）。39.4 的 `supported_path()` 要求 `VidPnSourceId==0`，且 `is_supported` 首轮 `if (path->VidPnSourceId != 0 ...) supported=FALSE`，因此 **source1 的 external path 被直接拒** → `IsSupVidPnResult=0` → OS 只枚举/保留内屏；`EnumPaths=1` 是结果而不是原因。`Rot1/Scale1=254` 是 UNPINNED（允许），不是拒绝原因。

### 13.2 build39.5 产物

- 构建脚本：`F:\switch-woa\build-kmd254.ps1` → `F:\switch-woa\build\kmd-dock-39.5\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.5\kit\tegragpurender\tegragpurender.sys`
  - size **438,176 B**
  - SHA-256 **`3F31CF2EF55DAB8DDAA2B19F74E21EAAC83151EDC7DEFFF900EF96ABED23F275`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（测试证书，同前）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.5.patch`（98,435 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v242-dock-build395.log`
- 10 个源文件已同步 `publish` 快照；`KmdBuild=395`；canary 值 **395**；未部署/未重启/未改卡/未 push。

### 13.3 改了哪些函数/行

**`panel_vidpn.c`**

- `supported_path()`：`external` 的 source 允许 **0 或 1**；internal target0 仍只允许 **source0**（`(path->VidPnSourceId == 0 || (external && path->VidPnSourceId == 1))`）。
- `pinned_source()`：新增 `source_id` 参数，`pfnAcquireSourceModeSet(vidpn, source_id, ...)`（不再写死 source0）。
- `add_source()`：新增 `source_id` 参数，`pfnCreateNewSourceModeSet(vidpn, source_id, ...)` / `pfnAssignSourceModeSet(vidpn, source_id, set)`（不再写死 source0）。
- `validate_external_modes()` / `validate_internal_modes()` / `validate_target_path()`：按 path 的 `VidPnSourceId` 调 `pinned_source`；external source1、internal source0。
- `is_supported()`（重写）：
  - source 规则：external 0/1；internal 0；internal source1 → 拒绝；
  - target 非法、重复 target、>2 path 拒绝；
  - external 优先（internal 视为 inactive）；external 校验失败 reason=5；internal 校验失败 reason=6；2 path 无 external reason=7；
  - trace：`IsSupVidPnSrc0/Src1`、`IsSupVidPnActive0/Active1`、`IsSupVidPnReason`、`IsSupVidPnResult`、`IsSupVidPnPaths/Targets/Target0/1/Rot0/1/Scale0/1`。
- `enumerate_modes()`（重写）：
  - external source 可为 0/1；`pinned_source(ext_source)`、`add_source(ext_source)`；
  - **internal source0 独立枚举**（不再依赖 external source unpinned）：internal source0 pinned native/unpinned → 列 target0 native；external source0/1 → 列 target1 720/1080；
  - source pivot 按各自的 `VidPnSourceId` 判断；`EnumSrc0/EnumSrc1`、`EnumTarget0/EnumTarget1`、`EnumInternalTarget`、`EnumTarget`、`EnumResult`。
- `validate_commit()`：external source1 走 `validate_external_modes`；target/mode 取 external；internal source0 走 internal；`commit_vidpn_impl` 仍调它并 `TgGpuDockSetTarget(target1,mode,active)`（**KMD 实际驱动 target1，source 号只做校验**）；新增 `CommitPoweredOff` trace。
- `query_hardware_capability()`：`SourceId` 允许 0/1；`source_visibility_impl()`：允许 0/1（external remap 到 source1）；`DISPLAY_WRAPPER` 的 `source_visibility` 仍用原 source id。
- `set_timings_impl()`：`validate_target_path` 现按 path source id 校验；target1/source1 可激活；`fill_timing_result`（39.4 的 13/14 保留）。

**`panel_scanout.c`**：`set_primary`、`set_primary_mpo`、`get_mpo_caps`、`set_pointer_position`、`set_pointer_shape` 允许 `VidPnSourceId` 0/1（source1 仅用于 external 形态；KMD 仍按 target1 选择 scanout）。
**`allocation.c`**：shared primary 允许 `VidPnSourceId` 0/1（source1 external 的 primary 分配不被拒）。

**`trace_compat.c`**：新增 `IsSupVidPnReason/Src0/Src1/Active0/Active1`、`EnumSrc0/EnumSrc1`、`CommitPoweredOff` 入 reset；`KmdBuild=395`；canary 395。
**`render/adapter/dock/panel/platform`**：canary 数值 394→395（机制不变）；39.4 的 change-only/HPD gate/fill/K6 等全部保留。

### 13.4 预期下个 boot 的 trace（source1 external 形态）

- `IsSupVidPnPaths=2`；`IsSupVidPnTargets=256`；`IsSupVidPnTarget0=0`、`IsSupVidPnTarget1=1`；**`IsSupVidPnSrc0=0`、`IsSupVidPnSrc1=1`**；`IsSupVidPnRot0=1/Rot1=254`、`Scale0=1/Scale1=254`；**`IsSupVidPnReason=0`**；**`IsSupVidPnResult=1`**。
- `IsSupVidPnActive0/Active1 = -1`：**IsSupportedVidPn 的 path 没有 Active/PathPoweredOff 字段**（只有 SetTimings 的 `Input.Active` 和 Commit 的 `Flags.PathPoweredOff`）；active 由 `SetTimingsActiveCount/ActiveTarget` 与 `CommitPoweredOff` 记录，不要误以为 -1 是失败。
- `EnumCofunc=1`；`EnumPaths=2`；`EnumTarget0=0`、`EnumTarget1=1`；`EnumSrc0=0`、`EnumSrc1=1`；**`EnumTarget=1`**；`EnumInternalTarget=0`（internal source0 有效时）；**`EnumResult=0`**。
  - 若 source0 internal 被 pinned 为 dock 模式（异常），internal 不加入，`EnumInternalTarget` 可能不出现；external 仍列 target1。
- Win+P / `SetDisplayConfig(external)` 后：
  - SetTimings 路径：`SetTimingsPathCount=2`、`SetTimingsActiveCount=1`、`SetTimingsActiveTarget=1`、`SetTimingsDeactivateStatus=0`、`set_timings=0`；`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`；`DockSelected=1`、`DockLinkTrained=1`、`DockLinkStep=0`。
  - Commit 路径：`commit_vidpn=0`、`CommitPoweredOff=0`；`ValidatePaths=2`、`ValidateTarget=1`、`ValidateExternal=1`、`ValidateResult=0`；`DockSetTarget...` 同上。
- 若 `IsSupVidPnResult` 仍 0：看 **`IsSupVidPnReason`**：
  - `1` >2 path / topology invalid；`2` external source 非 0/1；`3` bad target；`4` duplicate target；`5` external validate 失败（pinned 模式/TgGpuDockModes/mask）；`6` internal-only validate 失败；`7` 2 path 无 external；`8` internal source1；`9` acquire 错误；`0` 成功。
  - 配合 `IsSupVidPnSrc0/Src1`、`Targets`、`Rot/Scale`、`DockModes`、`DockHpd`、`DockDpUp` 判读。
- 若 `IsSupVidPnResult=1` 但 `EnumPaths` 仍 1：OS 未为 target1 枚举（看 `Enum*`/`QChildStatusConnected`/`RecModesTarget`）；若 `EnumPaths=2` 但 `EnumTarget1≠1`：看 `IsSupVidPnTargets`/`EnumSrc1` 与 Win+P/SetDisplayConfig 调用。
- 若 `ValidateResult!=0` 或 `SetTimings` 失败：看 target1/source1 pinned 模式、`TgGpuDockModes`、`DockSelected`；`fill_timing_result` 失败会报 13。
- `DockRecFvp` 仍可能 `0xDEAD`（HPD 不调用 Recommend）；以 `IsSupVidPnResult=1` + `EnumTarget1=1` + `SetTimingsPathCount=2`（或 `commit_vidpn=0`）+ `DockSetTargetExternal=1` 为准。

### 13.5 仍未做/边界（39.5）

- 真 Extend/真 Duplicate 仍未实现：external 优先、internal 保持关闭；source1 只是 external 的 source 号（KMD 实际驱动 target1）；真正双 source/双 active flip 未实现。
- F9.3 锁层级、`fill_timing_result` 前半段结构错误不填、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均同 39.4（未变）。
- `IsSupVidPnActive0/1=-1`：IsSupported 无 active 字段；不是失败。
- 39.5 未上机；以上为源码/编译验证与预期；**canary 值=395，boot 前请删除/预建 `KmdCanary*`**。

---

## 14. build39.6：RotationSupport 永久上报（修复 Settings 旋转/分辨率灰掉，2026-12-18 05:3x）

### 14.1 现场与根因

- 用户现场：引导修复后显示配置从 90° 横屏回落到 identity 竖屏（720×1280 截图）；Windows 设置里分辨率/旋转角度全部灰掉；DWM 正常、无显卡错误、`HardwareStage=314`、`BootGpuMeasuredKhz=729600`、`IsSupVidPnRot0=1`（identity）。
- 根因在 `panel_vidpn.c update_path_support()`（39.4/39.5 仍然存在）：
  ```c
  if (!fixed_rotation(rotation) && (args->EnumPivotType != D3DKMDT_EPT_ROTATION || !path_pivot)) {
      update.ContentTransformation.RotationSupport = {Identity=1, Rotate90=!external, Rotate180=!external, Rotate270=!external, Offset0=1};
  }
  ```
  当前旋转是固定值（identity/90/180/270）时 `!fixed_rotation(rotation)` 为 false，**整个 RotationSupport 块被跳过**；`pfnUpdatePathSupportInfo` 保留的是旧 `update.ContentTransformation.RotationSupport`（通常只有 identity 或 0），Windows 只看到当前旋转 → Settings 分辨率/旋转全灰；external 也只 identity。
- 39.6 改为**无条件写** `ScalingSupport` 与 `RotationSupport`，与 pivot 类型/当前 rotation 无关：
  - internal target：`{Identity=1, Rotate90=1, Rotate180=1, Rotate270=1, Offset0=1}`；
  - external target：`{Identity=1, Offset0=1}`（仍不支持 90/180/270）；
  - `ScalingSupport`：始终 `{Identity=1}`。

### 14.2 build39.6 产物

- 构建脚本：`F:\switch-woa\build-kmd256.ps1` → `F:\switch-woa\build\kmd-dock-39.6\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.6\kit\tegragpurender\tegragpurender.sys`
  - size **438,688 B**
  - SHA-256 **`CA58A95A9C56F031486143F0AC4166AE0C8D23F18777DC51D2D7DA9635C2CE03`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`（同前）
- Patch：`F:\switch-woa\patches\dock-kmd-build39.6.patch`（99,829 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v243-dock-build396.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=396`；canary 值 **396**；未部署/未重启/未改卡/未 push。

### 14.3 改动点（含行/函数）

**`panel_vidpn.c`**

- `update_path_support()` 重写（原来 `@461`）：
  - 删除 `path_pivot` 与 `fixed_rotation(rotation)` 条件；**总是**：
    ```c
    update.ContentTransformation.ScalingSupport = {.Identity=1};
    update.ContentTransformation.RotationSupport = external
        ? {.Identity=1, .Offset0=1}
        : {.Identity=1, .Rotate90=1, .Rotate180=1, .Rotate270=1, .Offset0=1};
    ```
  - 无论 `EnumPivotType` 是 SOURCE/TARGET/SCALING/ROTATION/NOPIVOT、无论当前 `rotation` 是否 identity/90/180/270，都写；
  - 新增 trace：`RotSupport`（internal=0x0F；external=0x01）、`PathRot`（当前 path rotation）、`EnumPivot`、`EnumPivotTarget`（TARGET/SCALING/ROTATION 时取 `EnumPivot.VidPnTargetId`，否则 -1）。
- `enumerate_modes()`（`@631` 附近）新增 trace：
  - `EnumPivot`、`EnumPivotTarget`；
  - `PathRot0/PathRot1`（各 path 当前 rotation）；
  - `RotSupport0/RotSupport1`（各 path：internal=15、external=1；无 path1 时为 -1）。
  - `EnumPaths/EnumTarget/Target0/1/Src0/1/Result` 等 39.4/39.5 的 trace 保留。
- **`is_supported`/`validate_internal_modes`/`validate_commit`/`SetTimings` 对 internal 90/180/270**：
  - `supported_path()` 已允许 internal `D3DKMDT_VPPR_IDENTITY..ROTATE270`（1..4）；external 仍只 identity；39.5 的 source0/1 规则未改变；
  - `validate_internal_modes()` 走 `supported_path`，未限制 rotation；
  - `validate_commit()` internal 路径走 `validate_internal_modes`，`path_rotation()` 返回 90/180/270，`commit_vidpn_impl` 写 `adapter->Panel.PathRotation`；
  - `set_timings_impl()` 走 `validate_target_path()`（`supported_path` + `path_rotation`），写 `Panel.PathRotation`；
  - F12 多路径的 external 优先策略未改；internal 90 在 internal-only / 2path 的 internal 校验中放行；`update_active_path` 的 `fixed_rotation` 路径保持。
  - **未发现需要额外放行的 rotation 90 拒绝点**；`panel_scanout`/`allocation` 的 source1 放行保留。
- `query_hardware_capability`/`source_visibility_impl`/`panel_scanout`/`allocation` 的 source1 支持（39.5）保留。

**`trace_compat.c`**：新增 `RotSupport/RotSupport0/RotSupport1/PathRot/PathRot0/PathRot1/EnumPivot/EnumPivotTarget` 入 reset；`KmdBuild=396`；canary 396。
**`render/adapter/dock/panel/platform`**：canary 值 395→396；机制不变。

### 14.4 预期下个 boot 的 trace

- `KmdBuild=396`；canary 396；`KmdCanary*` 按需删除/预建。
- `IsSupVidPnResult=1`（source1 external 形态）；`IsSupVidPnReason=0`；`IsSupVidPnPaths=2`、`Targets=256`、`Src0=0/Src1=1`（39.5）。
- **Settings 旋转/分辨率不再灰的关键**：
  - `EnumCofunc=1`；`EnumPaths=2`（external 形态）或 1（internal-only）；
  - **`RotSupport=15`**（internal；0x0F）或 `EnumPaths` 中 internal 的 `RotSupport0/1=15`；external `=1`；
  - `PathRot`/`PathRot0/1`：boot 若 identity 则为 **1**；若 OS 实际转 90 则为 **2**；180=3、270=4；
  - `EnumPivot` 为 0..（`D3DKMDT_EPT_*`）；`EnumPivotTarget` 在 ROTATION/SCALING/TARGET pivot 时为 target（0/1），SOURCE/NOPIVOT 时 -1；
  - 当 OS 以 `EnumPivotType=ROTATION` 或 `SCALING` 调用时，`update_path_support` 仍会写 `RotationSupport=15`（internal）并记录 `EnumPivot`/`EnumPivotTarget`/`RotSupport`。
- Windows Settings：应出现旋转 90/180/270（internal）与对应分辨率；external 仍只 identity。
- **注意**：`IsSupVidPnRot0=1` / `PathRot0=1` 是 **当前** rotation；KMD 不能强制 OS 在 boot 自动横屏（Windows 用 boot/CCD 配置），但 RotationSupport 正确后 Settings/Settings API 应可改/旋转；若 boot 仍是 identity，不是 RotationSupport 失败（`RotSupport=15` 才是判据）。**39.6 未硬编码 boot 90**，不破坏 portrait 回退。
- `SetTimings`/`commit` 走 internal 90 时：`ValidateResult=0`、`commit_vidpn=0` 或 `set_timings=0`、`SetTimingsActiveTarget=0`、`DockSetTargetTarget=0/External=0`；`PathRot`/`Panel.PathRotation` 变 2；`Enum` 时 `PathRot0=2`、`RotSupport=15`。
- `DockRecFvp` 仍可能 0xDEAD（HPD 不调 Recommend）；以 `IsSupVidPnResult=1` + `EnumTarget1=1` + `RotSupport=15` + `SetTimingsPathCount=2`/`commit_vidpn=0` 为准。

### 14.5 仍未做/边界

- **KMD 不强制 boot 默认 90**：当前 `IsSupVidPnRot0=1` 是 Windows 继承/boot 配置；KMD 只保证 RotationSupport 与 commit/SetTimings 接受 90。若需要 boot 自动横屏，需要 Windows boot 配置/CCD 设置，或后续评估 `Panel.Boot` 默认；本版未硬编码，避免破坏正常 portrait 回退。
- 真 Extend/真 Duplicate、F9.3 锁层级、fill_timing_result 前半段结构错误、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均同 39.5（未变）。
- 39.6 未上机；以上为源码/编译验证与预期；**canary=396，boot 前删除/预建 `KmdCanary*`**。

---

## 15. build39.7：shared source0（Src0=0/Src1=0）external validate 修复 + QChildStatusConnected（2026-12-18 05:4x）

### 15.1 现场与根因

39.6 上机（KmdBuild=396、RotSupport=15、PathRot=1；旋转修复确认）后，Win+P“仅第二屏幕”时：

- `IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`、`Target0=0/Target1=1`、**`Src0=0/Src1=0`**（两条 path 都是 source0，不是 source1）、`Rot0=2`（内屏 rotate90）、`Rot1=254`（UNPINNED）、`Scale0=1`、`Scale1=254`（UNPINNED）；**`IsSupVidPnReason=5`、`Result=0`**。
- `EnumPaths=1`、`EnumPivot=3`（ROTATION）、`EnumPivotTarget=0`；`QChildStatusUid=1`、**`QChildStatusConnected=0`**，但 `DockConnected=1/DockModes=3/DockHpd=1/ChildIndicated=3/DockNotified=1/DockNotifyChildStatus=0`；`SetTimingsPathCount=1`、`commit_vidpn=0xDEAD`、`DockSelected=0`。

**根因 1（external validate，reason=5）**：Windows external-only 形态是 **source0→target0（internal，rotate90）+ source0→target1（external）**，两条 path 共享 source0。source0 被内屏 native 模式占用（或 unpinned）；`pinned_source(path->VidPn, vidpn, 0, TRUE)` 用 **external 规则** 解析 source0 → `PanelModeUnsupported`（native 720×1280 不是 dock 720p/1080p）；旧 `validate_external_modes` 把 `source==Unsupported`（以及 source/target 不一致）判失败 → `IsSupVidPnReason=5` → `IsSupVidPnResult=0` → OS 只枚举到内屏（`EnumPaths=1/EnumTarget1=0xFFFFFFFF`）。而 target1 本身合法（`Rot1=254`/`Scale1=254` 为 UNPINNED；`DockModes=3`）；source 号/模式只是共享校验，不应否决外部 target。

**根因 2（QChildStatusConnected=0）**：`query_child_status` 旧逻辑 `TgGpuDockTarget(adapter,uid) ? TgGpuDockConnected : !PanelHidden`。`TgGpuDockTarget` 依赖 `Dock.Reported`；当该条件不成立时，uid=1 落到 internal 分支，`PanelHidden` 为真（外部切换窗口）→ 返回 0，尽管 `DockConnected=1`、`ChildIndicated=3`、`uid==Dock.Target`。

### 15.2 build39.7 产物

- 构建脚本：`F:\switch-woa\build-kmd258.ps1` → `F:\switch-woa\build\kmd-dock-39.7\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.7\kit\tegragpurender\tegragpurender.sys`
  - size **439,712 B**
  - SHA-256 **`A18A78B2F764840D7FE7EDAAA6E1E63D619C98DB18933D49A8EDC45F9144BEEF`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.7.patch`（103,040 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v244-dock-build397.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=397`；canary **397**；未部署/未重启/未改卡/未 push。

### 15.3 改动（函数/逻辑）

**`panel_vidpn.c`**

- `validate_external_modes()` 重写 + 细分 trace：
  - 进入：`IsSupExt=1`、`IsSupExtReqPinned`；`supported_path` → `IsSupExtPerPath`；
  - `pinned_source(external)` 解析 source；若 status 失败或 Unsupported（共享 source0 被 internal native 占用）**不再否决**；`pinned_target` 取 target1；
  - 记录 `IsSupExtSrc/Tgt`（枚举值：0 Unpinned、1 Native、2 Unsupported、3 Dock720、4 Dock1080）、`IsSupExtSrcPinned`、`IsSupExtTgtPinned`、`IsSupExtMask`；
  - 判定改为 **target 中心**：
    - `target_mode==Unsupported` 或 `mask==0` 或 target 已 pinned 但不在 mask → 失败；
    - `require_pinned` 只要求 **target 已 pinned**（Commit 用；IsSupported/Enum/SetTimings 用 false）；
    - `source`：`Native`/`Unsupported`/`Unpinned` 全部允许（共享 source0）；仅当 source 已 pinned 到 dock 模式时检查 mask 与 target 是否一致；
    - 每个 return 前写 `IsSupExtStatus`（成功 0）。
  - `IsSupVidPnReason=5` 仍表示 external validate 失败；细分看 `IsSupExt*`。
- `validate_target_path()`：external 分支改为调 `validate_external_modes(..., FALSE, ...)`（不再要求 source 与 target 一致/pinned）；SetTimings 时 target1 若 unpinned → `mode_id=0`，由 `TgGpuDockSetTarget` 的 preferred fallback 选择；internal 分支保持原校验；rotation 90 仍放行。
- `validate_commit()`：external 用 `validate_external_modes(..., require_pinned=!inherited)`；Commit 要求 **target1 已 pinned**，source 可为 native/共享；`mode_id=dock_mode(target_mode)`；commit 仍选 target1。
- `enumerate_modes()`：external 的 `source_mode==Unsupported`（source0 被 internal native 占用）不再失败；只要求 `target_mode` 有效且 `dock_mask` 非 0；source 未 pinned 才建 source mode set；internal source0 独立枚举；`EnumTarget1` 可在 external 时出现；`EnumSrc0/1`、`EnumPivot/EnumPivotTarget`、`PathRot/RotSupport` 保留。
- `is_supported()`：两条 source0 合法（external path source0；internal source0）；external 校验后 `IsSupVidPnReason=0`、`IsSupVidPnResult=1`；`IsSupVidPnReason` 映射不变（5=external validate）。
- `source1` external 支持、`RotSupport` 15、`panel_scanout/allocation` source1 放行全部保留。

**`panel.c`**

- `query_child_status`：
  ```c
  BOOLEAN dock_target = (status->ChildUid == adapter->Dock.Target &&
      adapter->Dock.Target != adapter->Panel.Boot.TargetId) ||
      TgGpuDockTarget(adapter,status->ChildUid);
  if (dock_target) Connected = TgGpuDockConnected(adapter);
  else if (uid == Boot.TargetId) Connected = !PanelHidden;
  else return INVALID_PARAMETER;
  ```
  不再让 `Dock.Reported` 缺席时把 uid=1 误判为 internal；新增 `QChildStatusDockTarget/QChildStatusTgDock/QChildStatusPanelHidden`，`QChildStatusConnected` 仍写实际值。
- `notify`/`notify_child`：`ChildIndicateConnected` 记录每次 child indication 的 connected 值（`ChildIndicated` 保留）；connected 后 `ChildIndicated=3` 可在下个 boot 对照 `QChildStatusConnected`。

**`dock.c`**：只加 `ChildIndicateConnected`；`notify` 的 `ChildIndicated=3`/`DockNotifyChildStatus=0`/`DockNotified=1` 逻辑不变；39.4 的 HPD 感知 gate/change-only 保留。
**`trace_compat.c`**：新增 `IsSupExt*`、`QChildStatusDockTarget/TgDock/PanelHidden`、`ChildIndicateConnected` 入 reset；`KmdBuild=397`；canary 397。

### 15.4 预期下个 boot（shared source0 形态）

- `IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`、`IsSupVidPnTarget0=0`、`IsSupVidPnTarget1=1`、`IsSupVidPnSrc0=0`、`IsSupVidPnSrc1=0`、`IsSupVidPnRot0=2`（如内屏仍 90）、`IsSupVidPnRot1=254`、`Scale0=1/Scale1=254`。
- **`IsSupExt=1`、`IsSupExtPerPath=1`**；`IsSupExtSrc` = **1（Native，source0 pinned 720×1280）或 2（Unsupported）或 0（Unpinned）**；`IsSupExtTgt` = **3/Dock720 或 4/Dock1080 或 0（Unpinned）**；`IsSupExtSrcPinned` = 1/0；`IsSupExtTgtPinned` = 1/0；`IsSupExtMask=3`；`IsSupExtReqPinned=0`；**`IsSupExtStatus=0`**；**`IsSupVidPnReason=0`、`IsSupVidPnResult=1`**。
- `EnumCofunc=1`；**`EnumPaths=2`**；`EnumTarget0=0`、**`EnumTarget1=1`**、`EnumTarget=1`；`EnumSrc0=0`、`EnumSrc1=0`；`EnumPivot=3`（ROTATION）、`EnumPivotTarget=0`；`PathRot/PathRot0/1`、`RotSupport=15`；**`EnumResult=0`**；internal source0 有效时 `EnumInternalTarget=0`。
- Win+P/`SetDisplayConfig(external)` 后：
  - SetTimings：`SetTimingsPathCount=2`、`ActiveCount=1`、`ActiveTarget=1`、`DeactivateStatus=0`、`set_timings=0`；`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`；`DockSelected=1/LinkTrained=1/LinkStep=0`。  
    （target1 unpinned 时 `TgGpuDockSetTarget` 用 preferred fallback；若 OS pin 了 dock mode，按 pin。）
  - Commit：`commit_vidpn=0`、`CommitPoweredOff=0`、`ValidatePaths=2`、`ValidateTarget=1`、`ValidateExternal=1`、`ValidateResult=0`；`DockSetTarget*` 同上。
- `QChildStatus`：`QChildStatusUid=1`、`QChildStatusDockTarget=1`、`QChildStatusTgDock=1`、`QChildStatusPanelHidden`（切换窗口可能 1）、**`QChildStatusConnected=1`**；`ChildIndicateConnected=1`、`ChildIndicated=3`；内部屏 uid=0：`QChildStatusDockTarget=0`、Connected=`!PanelHidden`。
- 若 `IsSupExtStatus` 非 0：看 `IsSupExtTgt`/`IsSupExtTgtPinned`/`IsSupExtMask`：
  - `IsSupExtTgt=2`（Unsupported）→ target1 pinned 模式无法解析成 dock 720/1080；
  - `IsSupExtMask=0` → `TgGpuDockModes` 为 0（HPD/EDID/连接时序）；
  - `IsSupExtTgt` 为 3/4 但 `IsSupExtMask` 不含该位 → 模式不匹配；
  - `IsSupExtSrc` 为 3/4 且与 target 不同 → source0 被 pin 到不匹配 dock mode（shared source0 正常应为 1/2/0）。
- 若 `QChildStatusConnected` 仍 0：看 `QChildStatusDockTarget`/`QChildStatusTgDock`/`DockConnected`/`DockModes`/`ChildIndicateConnected`；若 `TgDock=1` 而 query 仍 0，说明 query 发生在连接前（看 `DockNotifyAttempt`/`ChildIndicated` 时序），OS 侧需重新查询；这是 KMD 能提供的最细时序证据。
- `DockRecFvp` 仍可能 `0xDEAD`（HPD 不调 Recommend）；以 `IsSupVidPnResult=1` + `EnumTarget1=1` + `SetTimingsPathCount=2`/`commit_vidpn=0` + `DockSetTargetExternal=1` 为准。

### 15.5 仍未做/边界（39.7）

- 真 Extend/真 Duplicate、KMD 强制 boot 90、F9.3、`fill_timing_result` 前半段结构错误、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均同 39.6。
- **Commit 要求 target1 已 pinned**；若 OS 提交 unpinned functional VidPn，`ValidateResult` 仍会失败（SetTimings 路径允许 unpinned target 并走 preferred fallback）；若上机出现 `ValidateResult!=0` 且 `IsSupExtTgtPinned=0`，可考虑为 commit 增加 unpinned→preferred 处理（当前未做，避免改变 WDDM commit 语义）。
- `source0` shared 时 external 的 source mode 可能与 target mode 尺寸不一致（如 native 720×1280 vs dock 720p/1080p）；KMD 按 target1/mode 驱动 dock 头，source 仅校验；若实际 scanout/合成需要尺寸一致，则需进一步在 `panel_scanout`/`TgGpuDock` 处理（本版未改）。
- 39.7 未上机；以上为源码/编译验证与预期；**canary=397，boot 前删除/预建 `KmdCanary*`**。

---

## 16. build39.8：QChildStatus 早查询/重通知（child status 时序，2026-12-18 05:5x）

### 16.1 现场与根因

39.7 上机（KmdBuild=397）后 F12 共享 source0 修复成功：

- `SetDisplayConfig external` 后 `IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=2`、`IsSupExtSrcPinned=1`、`IsSupExtTgt=0`。
- 但外屏仍不提交：`QChildStatusUid=1`、`QChildStatusType=1`、`QChildStatusDockTarget=1`、**`QChildStatusTgDock=0`**、`QChildStatusPanelHidden=0`、**`QChildStatusConnected=0`**；`ChildIndicateConnected=1`、`ChildIndicated=3`、`DockConnected=1`、`DockModes=3`、`DockHpd=1`、`DockNotifyReady=1`、`DockNotifyAttempt=1`、`DockNotified=1`、`DockNotifyChildStatus=0`、`DockChildren=2`、`DockAvailable=1`。
- 结果：`SetDisplayConfig external` 虽 `IsSupVidPnResult=1`，但 `SetTimingsPathCount=1`、`commit_vidpn=0xDEAD`、`DockSetTargetExternal=0/Selected=0/LinkTrained=0`；OS 认为 target1 未连接。

**根因（时序）**：

1. OS 在 EDID/`DockModes` 完成前查询了 `QChildStatus(uid=1)`；当时 `TgGpuDockConnected=0`，39.7 的 `query_child_status` 仍返回 **Success + Connected=0**。
2. 之后 `discover` 成功、`TgGpuDockConnected=1`，`notify` 发了 `ChildIndicated=3`；但 `Dock.Notified=1` 阻止再次发送；OS 没有重新 `QueryChildStatus`，继续认为 target1 disconnected → 不提交 target1。
3. 39.7 的 `QChildStatusTgDock=0` 已直接证明“查询发生在 EDID 前”；`ChildIndicated=3/ChildIndicateConnected=1` 是之后才发的。

### 16.2 build39.8 产物

- 构建脚本：`F:\switch-woa\build-kmd260.ps1` → `F:\switch-woa\build\kmd-dock-39.8\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.8\kit\tegragpurender\tegragpurender.sys`
  - size **440,224 B**
  - SHA-256 **`BB9A8C2246286A7460949B28480492627EBE8AB0864E2E6A33E8588B10818058`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.8.patch`（105,948 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v245-dock-build398.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=398`；canary **398**；未部署/未重启/未改卡/未 push。

### 16.3 改动（最小 child-status 时序）

**`panel.c query_child_status`**

- UID 白名单允许 `uid == Dock.Target`（不再只靠 `TgGpuDockTarget`，避免 `Dock.Reported` 缺席时在入口就 INVALID）。
- `dock_target` 仍先按 UID 识别；新增 `dock_connected = TgGpuDockConnected(adapter)`，**在写 Connected 前判断**：
  ```c
  if (dock_target) {
      if (!dock_connected) {
          TgGpuRecordValue("QChildStatusEarly",1);
          return STATUS_DEVICE_NOT_READY;   /* 不返回 Success+Connected=0 */
      }
      status->HotPlug.Connected = TRUE;
  } else if (uid == Boot.TargetId) {
      status->HotPlug.Connected = !PanelHidden;
  }
  ```
- 早查询只写 `QChildStatus/QChildStatusUid/QChildStatusType/QChildStatusDockTarget/QChildStatusTgDock/QChildStatusPanelHidden/QChildStatusEarly=1`，不写 `QChildStatusConnected`；连接后写 `QChildStatusEarly=0`、`QChildStatusConnected=1`。
- 保留 `QChildStatusDockTarget/QChildStatusTgDock/QChildStatusPanelHidden`、`QChildStatusUid/Type`、`QChildStatus`。

**`dock.c`**

- `discover()`（EDID 成功、`Connected=TRUE/ModeMask` 之后）：**`d->Notified=FALSE; d->ConnectIndicated=FALSE;`**；允许在“真正 connected”之后重新发指示。
- `notify()` connected 分支：
  ```c
  if (!d->Notified) { notify_child(target1,TRUE); if success d->Notified=TRUE; }
  else if (!d->ConnectIndicated) { notify_child(target1,TRUE); if success d->ConnectIndicated=TRUE; }
  TgGpuRecordValue("ConnectIndicated", d->ConnectIndicated?1:0);
  ```
  即第一次 connected 轮询发一次；**下一次轮询再发第二次**（`ConnectIndicated` 从未置位→置位）；两次都走 `notify_child`（`ChildIndicated`/`ChildIndicateConnected` 保留）。
- `notify()` disconnected 分支：`Notified`/`ConnectIndicated` 清零；`TgGpuDockInitialize`/`TgGpuDockStart` 重置 `Notified=FALSE; ConnectIndicated=FALSE; ChildIndicatedCount=0;`。
- `notify_child()`：每次 indication **`InterlockedIncrement(&d->ChildIndicatedCount)`** 并写 `ChildIndicatedCount`；`ChildIndicateConnected`/`ChildIndicated` 保留。
- 只保留 `notify()` 在 `TgGpuDockConnected`（EDID 完成）后才发 connected；`ChildIndicated=3` 不再可能早于 `discover`。`ChildReported`/`Dock.Reported`/`NotifyReady` 顺序不变（`query_children` 返回 2 后 `NotifyReady=1`；`notify` guard 保留）。
- 39.4 的 HPD 感知 gate/change-only、39.5 source1、39.6 RotSupport、39.7 shared source0/`validate_external_modes` 全部保留。

**`trace_compat.c`**：新增 `ChildIndicatedCount`、`ConnectIndicated`、`QChildStatusEarly` 入 reset；`KmdBuild=398`；canary 398。

### 16.4 预期下个 boot 的 trace

- `KmdBuild=398`；canary 398；`KmdCanary*` 按需删除/预建。
- 早查询（EDID 前）：
  - `QChildStatus=1`、`QChildStatusUid=1`、`QChildStatusDockTarget=1`、`QChildStatusTgDock=0`、`QChildStatusPanelHidden` 可能 0/1、**`QChildStatusEarly=1`**；**返回 `STATUS_DEVICE_NOT_READY`**（OS 应重查）；`QChildStatusConnected` **不更新**（可能保留旧值或不出现）。
- EDID 完成/connected 后：
  - `discover` → `DockConnected=1`、`DockModes=3`；`notify` 两次 connected：
    - **`ChildIndicated=3` 两次**（`ChildIndicateConnected=1` 两次）；**`ChildIndicatedCount`** 递增（从 0/含面板；target1 connected 应有两次；若面板也发过上/下线则总数更大，判读看 `ChildIndicated` 为 3 的次数）；
    - `ConnectIndicated` 先 0（第一次后）再 1（第二次后）；
    - `DockNotifyChildStatus=0`、`DockNotified=1`、`DockNotifyAttempt=1`、`DockNotifyReady=1`。
  - 之后 `QueryChildStatus(uid=1)`：**`QChildStatusEarly=0`**、`QChildStatusTgDock=1`、**`QChildStatusConnected=1`**、`QChildStatusDockTarget=1`。
- `IsSupVidPnResult=1`（39.7 形态不变）：`IsSupVidPnPaths=2`、`Targets=256`、`Src0=0/Src1=0`、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=2/1/0`、`IsSupExtTgt=0/3/4`。
- 之后 Win+P/`SetDisplayConfig external` 应真正提交：`SetTimingsPathCount=2`/`ActiveTarget=1`/`set_timings=0` 或 `commit_vidpn=0`/`ValidatePaths=2/ValidateTarget=1/ValidateExternal=1/ValidateResult=0`；`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`；`DockSelected=1/LinkTrained=1/LinkStep=0`。
- 若 `QChildStatusConnected` 仍 0：看 `QChildStatusEarly` 最后值（1=仍早查询/未重查；0=查询时已连接）、`QChildStatusTgDock`、`ChildIndicated` 两次、`ChildIndicatedCount`、`ConnectIndicated`、`DockNotifyChildStatus`；若 `TgDock=1` 且 `Early=0` 仍 0，才是逻辑问题（当前逻辑内 dock_target+connected 必为 1）。
- 若 `ChildIndicated` 只出现一次 3 或 `ChildIndicatedCount` 只增 1：检查 `discover` 后是否立即 `notify`（第一次）、下一次 poll 是否走 `else if(!ConnectIndicated)`；`notify` 早退（`NotifyReady`/`ChildReported`）或 `notify_child` 失败会阻止第二次。
- `DockRecFvp` 仍可能 `0xDEAD`（正常）；以 `QChildStatusConnected=1` + `IsSupVidPnResult=1` + `SetTimingsPathCount=2`/`commit_vidpn=0` + `DockSetTargetExternal=1` 为准。

### 16.5 仍未做/边界

- 39.7 的“Commit 要求 target1 pinned / SetTimings 允许 unpinned fallback”、shared source0 尺寸不一致、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均同前。
- `ChildIndicatedCount` 是**所有 child indication**（target1 connected/disconnected、内部面板 connected/disconnected）的累计；判读 target1 两次连接看 `ChildIndicated=3` 次数 + `ChildIndicateConnected=1`，不要只看总数。
- 39.8 未上机；以上为源码/编译验证与预期；**canary=398，boot 前删除/预建 `KmdCanary*`**。

---

## 17. build39.9：回退 39.8 高风险改动，仅保留低风险 QChildStatus 修复（2026-12-18 06:1x）

### 17.1 39.8 上机回归（boot 06:04:29）

- `KmdBuild=398`；`KmdCanaryStartDevice/DdiStart/DockInit/DockStart/Poll/Notify/PanelStart/Platform=398`；`DockStartStatus=0`；`DockAvailable=1`、`DockChildren=2`、`KmdCanaryDdiChildren=2`、`HardwareStage=314`、`InitializeStatus=0`、`BootGpuMeasuredKhz=729600`。
- **异常**：`DockHpdGate=0`、`DockHpdProbed=0`、`DockDpUp=0`、`DockFlagsGate=1`、`DockDpFlags=3`、`DockHpdValue=0x170`、`DockHpdRead1/2=0`；`DockHpd`/`DockConnected`/`DockModes`/`DockEdidResult`/`ChildIndicated`/`ChildIndicateConnected`/`ChildIndicatedCount`/`QChildStatusConnected`/`DockNotifyChildStatus`/`IsSupVidPnResult`/`SetTimings*` 均为 `0xDEAD`；`DockNotifyReady=0`、`DockNotifyAttempt=1`；Display 设备 OK/`Win32_VideoController` 分辨率为空；屏幕无输出；已回滚 39.7（C: 为 A18A78B2）。

**卡点边界**：`KmdCanaryPoll=398` 已写、`open_port` 的 HPD 读已成功（Read1/2=0、value=0x170），但 `DockHpdProbed`/`DockHpd`/`DockAuxReady`/`DockEdidResult`/`DockConnected` 都没有写 → dock 线程卡在/退出于 `poll_port` 的 `open_port` 中段（HPD 读之后、`tg_dpaux_hpd`/discover 之前）。初始 `notify` 的 `DockNotifyAttempt=1` 已写，随后 `NotifyReady=0` 返回；**39.8 的 connected 第二次 notify 分支在这个 boot 中并没有执行到**（`notify` 在 poll 返回后才运行，poll 已卡住）。

**39.8 相对 39.7 的差异（全部已回退/替换）**：

1. `TgGpuDockInitialize`：新增 `Notified=FALSE; ConnectIndicated=FALSE; ChildIndicatedCount=0;`。
2. `TgGpuDockStart`：新增同样三项重置。
3. `discover`：EDID 完成后新增 `Notified=FALSE; ConnectIndicated=FALSE;`（去掉原 `return` 前的直接返回）。
4. `notify`：connected 分支新增 `else if(!ConnectIndicated)` 第二次 `notify_child`、`ConnectIndicated` trace；disconnected 分支新增 `ConnectIndicated=FALSE`。
5. `notify_child`：新增 `ChildIndicatedCount` 自增/写。
6. `panel.c`：`query_child_status` 早查询改 `STATUS_DEVICE_NOT_READY`（低风险，保留）。

**为什么无法唯一指认到某一行**：卡点在 `open_port` 中段，发生在 child-status 的 connected 分支之前；这些改动本身都不直接改 `open_port`。可能原因是 (a) 39.8 对 `TgGpuDockInitialize`/`TgGpuDockStart`/`discover` 的状态清零/新增字段改变 dock 状态或结构布局，间接导致 open_port/线程卡住；(b) 该 boot 的 dock/AUX/clock/PMIC 在 open_port 中段卡住，与 39.8 child-status 改动无关（39.7 同硬件可用，但一次 boot 无法排除偶发）。**可以确定的是：39.8 的 diff 没有触及 open_port 代码本身；`DockHpdRead1/2=0`、`HpdValue=0x170` 是卡点前最后两个可证事实。** 39.9 全部回退上述 1–4 的 39.8 改动，只保留早查询 NOT_READY 与一个低风险 poll 线程单次额外 indication；若 39.9 仍卡在同一位置，下一步应查 `open_port` 的 SMMU/ASID/`DP_ENABLE`/clock/AUX（不是 child-status）。

### 17.2 build39.9 产物

- 构建脚本：`F:\switch-woa\build-kmd262.ps1` → `F:\switch-woa\build\kmd-dock-39.9\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.9\kit\tegragpurender\tegragpurender.sys`
  - size **440,224 B**
  - SHA-256 **`8D2CF871718B04B6C7AEB3E6E5C51BBA2113171C55580EC9A2BBB3A519C33189`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.9.patch`（105,134 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v246-dock-build399.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=399`；canary **399**；未部署/未重启/未改卡/未 push。

### 17.3 39.9 改动（39.7 基线 + 最小 QChildStatus）

**回退（恢复 39.7 行为）**

- `TgGpuDockInitialize`：移除 39.8 的 `Notified/ConnectIndicated/ChildIndicatedCount` 清零（恢复 39.7；字段零初始化由 adapter 分配保证）。
- `TgGpuDockStart`：移除 39.8 的同样三项清零（恢复 39.7）。
- `discover`：移除 EDID 后的 `Notified=FALSE; ConnectIndicated=FALSE;`，恢复 `KeReleaseSpinLock(...); return STATUS_SUCCESS;` 直接返回。
- `notify`：connected 分支恢复 39.7 的**只发一次**（`if(!d->Notified) notify_child(target1,TRUE); Notified=TRUE;`）；删除 `else if(!ConnectIndicated)` 第二次 notify 与 `ConnectIndicated` trace；disconnected 分支删除 `ConnectIndicated=FALSE`（不动 `Notified` 清除逻辑）。
- `TgGpuDockInitialize`/`Start` 不再改 `Notified`；39.7 的 `Notified` 逻辑保持。

**保留的低风险 QChildStatus**

- `panel.c query_child_status`：
  - UID 白名单允许 `uid==Dock.Target`；
  - `dock_target && !TgGpuDockConnected` → 写 `QChildStatusEarly=1`、**返回 `STATUS_DEVICE_NOT_READY`**（不写 Connected）；
  - 连接后写 `QChildStatusEarly=0`、`QChildStatusConnected=1`、`QChildStatusTgDock=1`、`QChildStatusDockTarget=1`；internal → `!PanelHidden`；
  - 保留 `QChildStatusUid/Type/PanelHidden`。
- `dock.c`：
  - `notify_child`：每次 indication 递增并写 `ChildIndicatedCount`；`ChildIndicated`/`ChildIndicateConnected` 保留。
  - `cache_disconnected`：只加 `d->ConnectIndicated=FALSE;`（断线/失败后允许重发一次；**不动 `Notified`**）。
  - **dock_thread 轮询末尾（`unlock(&d->Gate)` 之后、`notify(d)` 之后）**：
    ```c
    if (TgGpuDockConnected(d->Adapter) && !d->ConnectIndicated) {
        NTSTATUS ns = notify_child(d, d->Target, TRUE);
        TgGpuRecordValue("DockNotifyChildStatus", (long)ns);
        if (NT_SUCCESS(ns)) {
            d->ConnectIndicated = TRUE;
            TgGpuRecordValue("ConnectIndicated", 1);
        }
    }
    ```
    即：第一次 connected 由 `notify()` 发（39.7 原逻辑，`Notified` 置位）；随后 poll 线程在**不持 `Gate`、不在 `discover` 内**再发一次 target1 TRUE（`ConnectIndicated=TRUE`）；**不修改 `Notified` 清除时机**。`ChildIndicated=3` 两次、`ChildIndicatedCount` 累加、`ConnectIndicated=1`。
- 39.7 的 shared source0（`IsSupExt*`、`IsSupVidPnReason`）、39.6 的 `RotSupport=15`/`PathRot`、39.5 source1、39.4 HPD gate/change-only/fill 13/14/K6 全部保留。
- `trace_compat`：保留 `ChildIndicatedCount`/`ConnectIndicated`/`QChildStatusEarly` 入 reset；`KmdBuild=399`；canary 399。

### 17.4 预期下个 boot

- `KmdBuild=399`；canary 399；`KmdCanary*` 按需删除/预建。
- **boot 健康**：`DockHpdGate=1`、`DockHpdProbed=1`、`DockHpd=1`、`DockDpUp=1`、`DockDpFlags=3`、`DockConnected=1`、`DockModes=3`、`DockEdidResult=0`、`DockDiscoverMask=3`、`DockChildren=2`、`DockNotifyReady=1`、`DockNotifyAttempt=1`、`DockNotified=1`、`DockNotifyChildStatus=0`；`TgGpuPanelStart`/`HardwareStage=314`/`BootGpuMeasuredKhz=729600` 正常；显示亮屏。
- **Child indication**：
  - 第一次 connected：`notify()` 发 `ChildIndicated=3`、`ChildIndicateConnected=1`、`ChildIndicatedCount` +1；`DockNotified=1`；
  - 随后 poll 线程额外一次：`ChildIndicated=3`、`ChildIndicateConnected=1`、`ChildIndicatedCount` 再 +1；**`ConnectIndicated=1`**、`DockNotifyChildStatus=0`；
  - 若面板也发过 indication，`ChildIndicatedCount` 总数更大；判读 target1 两次连接看 `ChildIndicated=3` 次数/`ChildIndicateConnected=1`，不要只看总数。
- **QChildStatus**：
  - 早查询（EDID 前）：`QChildStatusUid=1`、`QChildStatusDockTarget=1`、`QChildStatusTgDock=0`、`QChildStatusEarly=1`、返回 `STATUS_DEVICE_NOT_READY`（不写 Connected）；
  - 连接后：`QChildStatusEarly=0`、`QChildStatusTgDock=1`、`QChildStatusDockTarget=1`、**`QChildStatusConnected=1`**。
- **F12**：`IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`、`IsSupVidPnSrc0=0/Src1=0`、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=2`（或 1/0）、`IsSupExtTgt=0`（或 3/4）；**`IsSupVidPnReason=0`、`IsSupVidPnResult=1`**；`EnumPaths=2`、`EnumTarget1=1`；`RotSupport=15`、`PathRot`。
- 之后 Win+P/`SetDisplayConfig external` 应真正提交：`SetTimingsPathCount=2`/`ActiveTarget=1`/`set_timings=0` 或 `commit_vidpn=0`/`ValidatePaths=2/ValidateTarget=1/ValidateExternal=1/ValidateResult=0`；`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`；`DockSelected=1/LinkTrained=1/LinkStep=0`。
- 若 `QChildStatusConnected` 仍 0：先看 `QChildStatusEarly` 最后值（1=仍早查询/未重查；0=查询时已连接）、`QChildStatusTgDock`、`ChildIndicated=3` 次数、`ConnectIndicated`、`DockNotifyChildStatus`；`TgDock=1/Early=0` 仍 0 才是逻辑问题。
- 若 `ChildIndicated=3` 只出现一次：看 `ConnectIndicated` 是否 1；若 `ConnectIndicated=0`，检查 poll 线程额外处是否被 `TgGpuDockConnected` 条件挡住（`DockConnected`/`DockModes`）或 `notify_child` 失败（`DockNotifyChildStatus`）。
- 若 39.9 仍卡在 `open_port`（`DockHpdRead1/2=0`、`DockHpdValue=0x170` 后无 `HpdProbed`/`DockHpd`/`DockEdidResult`）：不是 child-status；下一步查 `open_port` 的 SMMU/ASID/`DP_ENABLE`/clock/AUX。
- `DockRecFvp` 仍可能 `0xDEAD`（正常）；以 `QChildStatusConnected=1` + `IsSupVidPnResult=1` + `SetTimingsPathCount=2`/`commit_vidpn=0` + `DockSetTargetExternal=1` 为准。

### 17.5 仍未做/边界

- 39.7 的 Commit target pinned / SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均同前。
- 39.8 卡死的**精确根因未能在单次 boot 日志中定位到具体一行**（卡点在 `open_port` 中段，早于 39.8 的 connected notify 分支）；39.9 采用“回退 39.8 全部状态机改动 + poll 线程单次额外 indication”的低风险方案。若 39.9 仍复现同一卡点，需按 `open_port` 分段排查，而非 child-status。
- 39.9 未上机；以上为源码/编译验证与预期；**canary=399，boot 前删除/预建 `KmdCanary*`**。

---

## 18. build39.11：去掉 K7 双路径硬拒 + 安全第二轮 connected 指示（T3 热修，2026-12-18 15:3x）

### 18.1 T3 现场（KMD 39.10 + SB 1.0.0.29 + swbatt v6）

**健康部分**：

- KMD 39.10：`KmdBuild=3910`；`DockPollCount=400`、`DockKmdEpoch=2`、`DockGate=1`、`DockHpdGate=1`、`DockHpdLatched=1`、`DockHpdProbed=1`、`DockHpd=1`、`DockDpUp=1`、`DockDpFlags=3`、`DockDpEpoch=2`、`DockDpCbCount=93`、`DockDpCbLastUp=1`、`DockDpCbAgeMs=250`、`DockConnected=1`、`DockModes=3`、`DockOpenStatus=0`、`DockAuxReady=1` → dock 线程/K1/K2（I2C1/dock 线程恢复）正常；`DockLastStatus`/`DockRetire*`/`DockReqPending*`/`DockGateFails` 为 `0xDEAD`（change-only 未变）。
- I2C1：`I2C_C000_Timeouts=34928` 12s 不增；`GaugeTick` 前进；`PdFailures=0`、`PdI2cError=0`、`Cap=99`、`Volt=4175`、`DockPhase=10`、`DockConfigured=1`、`DpAltUp=1`、`UsbcChanges=1`、`UsbcState=2`。SB/swbatt 健康，不在 39.11 改动范围内。

**问题 1：K7 硬拒双路径（39.10 新增回归）**：

- 39.10 在 `panel_vidpn.c is_supported()` 加了：
  ```c
  /* 39.10 K7: set_timings_impl rejects more than one active path, so a
   * dual-path topology must not pass IsSupportedVidPn. */
  if (supported && count == 2) { supported = FALSE; reason = 10; }
  ```
- 显示设备重启后 OS 提交 external-only 形态：`IsSupVidPnPaths=2`、`Targets=256`、`Target0=0/Target1=1`、`IsSupExt=1`、`IsSupExtStatus=0`、`IsSupExtSrc=3`（Dock720）、`IsSupExtTgt=3`、`SrcPinned=1/TgtPinned=1`、`Mask=3`；但 **`IsSupVidPnResult=0`、`Reason=10`**。39.7/39.9 同形态 `Result=1`，故 K7 方向反了：**`set_timings_impl` 拒绝的是 >1 个 active path；external-only 只有 1 个 active（internal 为 inactive），IsSupported 不应因双 path 拒绝**。

**问题 2：QChildStatus 时序（39.10 回退过头）**：

- `QChildStatus=1`、`Uid=1`、`DockTarget=1`、`QChildStatusConnected=0`、`QChildStatusEarly=0`；`DockConnected=1`、`ChildIndicated=3`、`ChildIndicateConnected=1`、`ChildIndicatedCount=0`、`DockNotifyAttempt=1`、`DockNotifyReady=1`、`DockNotifyChildStatus=0`。
- OS 在 dock 连接前查了 target1（`Connected=0`）；39.10 只有一次 notify，OS 不重查，继续认为 target1 未连接。39.10 的 `query_child_status` 已回退为 39.7 的 Success+`Connected=0` 语义（无 NOT_READY）；`ChildIndicatedCount` 在 39.10 中无计数（T3 为 0/旧值）。

### 18.2 build39.11 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.10 基线，保留 K1/K2/K8、`DockPollCount`、全部新 trace）
- 构建脚本：`F:\switch-woa\build-kmd264.ps1` → `F:\switch-woa\build\kmd-dock-39.11\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.11\kit\tegragpurender\tegragpurender.sys`
  - size **444,320 B**
  - SHA-256 **`10603F35D5DEB794A08A0E5BCF9607B2AF018C15DD3EECA7E5D9A5E3362DCB33`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.11.patch`（110,578 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v248-dock-build3911.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3911`；canary **3911**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 18.3 改动（39.11 相对 39.10）

**`panel_vidpn.c`**

- **删除 K7**：`if (supported && count == 2) { supported = FALSE; reason = 10; }` 整块移除，恢复 39.7/39.9 的双路径接受：
  - external+internal（共享 source0 或 source1）合法；external 优先，internal 视为 inactive；
  - external 校验通过（`validate_external_modes`，`IsSupExtStatus=0`）即 supported；`IsSupVidPnReason=0`；
  - 仅保留 `set_timings_impl` 对 **>1 个 active path** 的拒绝（external-only 仅 1 active，OK）；
  - `EnumTarget1=1` 可正常出现（external 枚举路径恢复）。
- K7 之外 39.10 的 shared source0/`IsSupExt*`/`RotSupport`/`PathRot` 逻辑保持。

**`panel.c query_child_status`**

- **保持 39.7 语义（不加 NOT_READY）**：早查询 dock_target 且未连接时仍返回 `STATUS_SUCCESS` + `Connected=0`；连接后返回 `Connected=1`；internal = `!PanelHidden`；
- 新增 **`QChildStatusEarly`** trace：`(dock_target && !TgGpuDockConnected) ? 1 : 0`；其余 `QChildStatusUid/Type/DockTarget/TgDock/PanelHidden/Connected` 保留；
- 因此早查询 trace 为 `QChildStatusEarly=1`、`QChildStatusConnected=0`；连接后 `QChildStatusEarly=0`、`QChildStatusConnected=1`。

**`dock.c`**

- 新增 `ConnectIndicated`/`ChildIndicatedCount` 状态（`dock.h`）：
  - `TgGpuDockInitialize`：仅清 `ConnectIndicated=FALSE; ChildIndicatedCount=0;`；
  - `TgGpuDockStart`：仅清同样两项；**不清 `Notified`**；
  - `cache_disconnected`：仅清 `ConnectIndicated=FALSE`；**不动 `Notified`**；
  - `notify_child`：每次 indication 递增并写 `ChildIndicatedCount`（`ChildIndicated`/`ChildIndicateConnected` 保留）。
- **安全第二轮 connected 指示（poll 线程、不持 `Gate`、不在 `discover` 内）**：
  - `dock_thread` 在 `unlock(&d->Gate)` 之后、`notify(d)` 之后：
    ```c
    if (TgGpuDockConnected(d->Adapter) && !d->ConnectIndicated) {
        NTSTATUS ns = notify_child(d, d->Target, TRUE);
        TgGpuRecordValue("DockNotifyChildStatus", (long)ns);
        if (NT_SUCCESS(ns)) {
            d->ConnectIndicated = TRUE;
            TgGpuRecordValue("ConnectIndicated", 1);
        }
    }
    ```
  - 第一次 connected 仍由 `notify()` 按 39.7/39.10 原逻辑发（`if(!Notified)` → `Notified=TRUE`）；poll 线程只补发**一次**（`ConnectIndicated` 从 false→true）；
  - **不修改 `notify()` 的两次/`Notified` 清除逻辑，不改 `discover`，不改 `TgGpuDockInitialize/Start` 的 `Notified`**（避免重蹈 39.8 的回归）。
- K1/K2（死锁/I2C1/dock 线程）、K8（HPD 三次读）、`DockPollCount`、`DockGate/HpdLatched/DpCb` 等 39.10 项全部保留；`KmdCanary*` 3910→3911。

**`trace_compat.c`**：新增 `ChildIndicatedCount`、`ConnectIndicated`、`QChildStatusEarly` 在 reset 列表；`KmdBuild=3911`；`KmdCanaryReset=3911`。

### 18.4 预期下个 boot 的 trace（T3 硬件）

- `KmdBuild=3911`；canary 全部 **3911**；`KmdCanaryDdiChildren=2`、`DockChildren=2`、`DockAvailable=1`；`KmdCanary` 3911 确认加载。
- **K7 回归消失**：
  - `IsSupVidPnPaths=2`、`IsSupVidPnTargets=256`、`IsSupVidPnTarget0=0/Target1=1`、`IsSupVidPnSrc0=0/Src1=0`（或 source1 形态）；
  - `IsSupExt=1`、`IsSupExtStatus=0`、`IsSupExtSrc=3`（或 1/2）、`IsSupExtTgt=3`、`IsSupExtSrcPinned=1/TgtPinned=1`、`IsSupExtMask=3`；
  - **`IsSupVidPnReason=0`、`IsSupVidPnResult=1`**；`EnumPaths=2`、**`EnumTarget1=1`**、`EnumTarget=1`；`RotSupport=15`、`PathRot` 保持。
- **boot 健康**：`DockPollCount` 继续增长、`DockGate=1`、`DockHpdGate=1`、`DockHpdLatched=1`、`DockHpdProbed=1`、`DockHpd=1`、`DockDpUp=1`、`DockDpFlags=3`、`DockConnected=1`、`DockModes=3`、`DockOpenStatus=0`、`DockAuxReady=1`；K1/K2/K8 不回退。
- **Child status**：
  - 第一次 connected：`notify()` 发 `ChildIndicated=3`、`ChildIndicateConnected=1`、`ChildIndicatedCount` 递增（1）、`DockNotified=1`、`DockNotifyChildStatus=0`；
  - poll 线程第二轮：`ChildIndicated=3`、`ChildIndicateConnected=1`、**`ChildIndicatedCount` 再递增（2）**、**`ConnectIndicated=1`**、`DockNotifyChildStatus=0`；
  - 早查询（EDID 前）：`QChildStatus=1`、`Uid=1`、`DockTarget=1`、`TgDock=0`、**`QChildStatusEarly=1`**、`QChildStatusConnected=0`（**Success+0，不是 NOT_READY**）；
  - 第二轮后 OS 重查：**`QChildStatusEarly=0`、`QChildStatusTgDock=1`、`QChildStatusConnected=1`**。
  - `ChildIndicatedCount` 是所有 child indication 的累计（可能含内部面板 connected/disconnected）；target1 两次 connected 看 `ChildIndicated=3` 次数 + `ConnectIndicated=1`。
- 之后 Win+P/`SetDisplayConfig external`：`SetTimingsPathCount=2`、`ActiveCount=1`、`ActiveTarget=1`、`set_timings=0` 或 `commit_vidpn=0`、`ValidateResult=0`；**`DockSetTargetActive=1/Target=1/External=1/Mode=1|2/Result=0`**；`DockSelected=1`、`DockLinkTrained=1`、`DockLinkStep=0`。
- 若 `IsSupVidPnResult` 仍 0：看 `IsSupVidPnReason`（**不应再出现 10**）；`5`=external validate；`4`=重复 target；`8`=internal source1；配合 `IsSupExtStatus/Src/Tgt/Mask`。
- 若 `QChildStatusConnected` 仍 0：看 `QChildStatusEarly`（1=仍早查询/未重查；0=查询时已连接）、`QChildStatusTgDock`、`ChildIndicated=3` 次数、`ChildIndicatedCount`、`ConnectIndicated`、`DockNotifyChildStatus`；若 `TgDock=1` 且 `ConnectIndicated=1` 仍 0，才是逻辑问题。
- 若 `ChildIndicatedCount` 只增 1 或 `ConnectIndicated=0`：检查 poll 线程第二轮是否执行（`TgGpuDockConnected` 条件/`notify_child` 返回）；`DockNotifyChildStatus` 应为 0。
- `DockRecFvp` 仍可能 `0xDEAD`（正常）；以 `IsSupVidPnResult=1` + `IsSupExtStatus=0` + `ChildIndicatedCount` 递增两次 + `QChildStatusConnected=1` + `SetTimingsPathCount=2`/`DockSetTargetExternal=1` 为准。

### 18.5 边界/未做

- 39.8 的 `Notified`/`discover`/`notify` 两次发送**未重新引入**；仅保留安全 poll 线程第二轮 + `ConnectIndicated`/`ChildIndicatedCount`。
- 39.7 的 Commit 要求 target1 pinned / SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、HPD 重插依赖 DpUp、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- `QChildStatusEarly` 只是 trace，不改变 39.7/39.10 的 Success+0 语义；**无 NOT_READY**。
- 39.11 未上机；以上为源码/编译验证与预期；**canary=3911，boot 前删除/预建 `KmdCanary*`**。

---

## 19. build39.12：child 重查（默认 NOT_READY + QChildOptimistic 备用）+ 重查证据 trace（2026-12-18 15:4x）

### 19.1 39.11 上机结果（T3 健康）

- I2C1 已修好（SB 1.0.0.29 + swbatt v6）：`I2C_C000_Timeouts=34928` 12s 不增、`GaugeTick` 前进、`LastGaugeError/LastChargerError=0`、`PdFailures=0`、`Cap=99/100`。
- dock 线程健康：`PollCount=240..1160`、`KmdEpoch=2`、`Hpd=1`、`Probed=1`、`DpUp=1`、`Connected=1`、`Modes=3`、`OpenStatus=0`、`LastStatus=0xDEAD`、`DpCbCount=93`、`DpCbLastUp=1`、`DpCbAgeMs=250`。
- **39.11 K7 已修**：external-only 2-path `IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`、`IsSupExtStatus=0`、`Src0=0/Src1=0`、`Targets=256`。
- **但 OS 始终不重查 target1**：`QChildStatus=1`、`Uid=1`、`DockTarget=1`、`QChildStatusEarly=1`、`QChildStatusConnected=0`、`QChildStatusTgDock=0`；`ChildIndicated=3`、`ChildIndicateConnected=1`、`ChildIndicatedCount=3→30`（HPD 低/高切换多次）、`ConnectIndicated=1`、`DockNotifyAttempt=1`、`DockNotifyReady=1`、`DockNotifyChildStatus=0`；`EnumPaths=1`、`EnumTarget1=0xFFFFFFFF`、`SetTimingsPathCount=1`、`commit=0xDEAD`。HPD 真实低→高（`DockHpd` 0→1、Count 13→30）也试过，OS 仍只查了早期那一次；`QChildStatus` 最后仍是 `Early=1/Connected=0`。显示设备重启也一样。
- 39.9 对照无效：无 K1/K2，boot 后 `DockOpenStatus=0xC00000B5`、`DockHpd=0xDEAD`、`DockAuxReady=0xDEAD`、`DockConnected=0xDEAD`，线程没起来。
- **结论**：39.11 的 poll 第二轮指示（`ChildIndicated=3`、`ConnectIndicated=1`、`ChildIndicatedCount` 递增）确实发出，但 OS 仍不重查 target1；需要让早期 `QueryChildStatus` 不返回 `Success+Connected=0`（改为 NOT_READY 让 OS 重试/重查），并增加证据 trace；若 OS 仍不重查，用 `QChildOptimistic=1` 备用。

### 19.2 build39.12 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.11 基线；保留 K1/K2/K8、K7 已去掉、39.10 全部 trace、`IsSupVidPnResult=1`）
- 构建脚本：`F:\switch-woa\build-kmd266.ps1` → `F:\switch-woa\build\kmd-dock-39.12\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.12\kit\tegragpurender\tegragpurender.sys`
  - size **444,320 B**
  - SHA-256 **`4257BB59BB969C99A05CA81230948E7DBAFB2B49755C79DC82C514C98A1B79F0`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.12.patch`（115,029 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v249-dock-build3912.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3912`；canary **3912**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 19.3 改动（39.12 相对 39.11；只改 child 查询/指示）

**`panel.c query_child_status`**

- **默认行为：早查询 NOT_READY**：
  - `dock_target && !TgGpuDockConnected` → 写 `QChildStatusEarly=1`、`QChildStatusReturnStatus=STATUS_DEVICE_NOT_READY`，**不写 `QChildStatusConnected`**，返回 `STATUS_DEVICE_NOT_READY`；
  - 连接后：`QChildStatusEarly=0`、`QChildStatusConnected=1`、`QChildStatusReturnStatus=0`，返回 Success；internal = `!PanelHidden`；
  - 保留 39.11 的 UID 识别（`uid==Dock.Target`/`TgGpuDockTarget`）、`QChildStatusUid/Type/DockTarget/TgDock/PanelHidden/Connected`。
- **备用开关 `QChildOptimistic`**（registry，默认 0）：
  - `BOOLEAN TgGpuQueryChildOptimistic(void)`（`trace_compat.c`，`Rtl/ZwQueryValueKey` 读 `\Registry\Machine\System\CurrentControlSet\Services\tegragpurender\Parameters\QChildOptimistic`；非 PASSIVE/不存在 = 0）；
  - `QChildOptimistic=1` 时，早查询直接 `Connected=TRUE` 返回 Success，**不写 `QChildStatusEarly`**；`QChildStatusConnected=1`、`QChildStatusReturnStatus=0`；`QChildOptimistic` trace 记录当前值；
  - 默认 0 → 仍走 NOT_READY；**未引入 `QChildNotifyDelay`**（二选一，先给 `QChildOptimistic`）。
- **证据 trace**：
  - `QChildStatusCalls`：`InterlockedIncrement(&adapter->Dock.QChildStatusCalls)`，**每次 query_child_status 递增**并写；判断 OS 是否重查（**>1 即重查**）；
  - `QChildStatusReturnStatus`：每个 return 前写返回码（0/0xC00000B5/0xC000000D/0xC00000BB）；
  - `QChildRelationsCount`：`query_children` 的 `count`（应为 2）；
  - `QChildUid1`：`children[1].ChildUid`（应为 1，`count!=2` 时为 -1）；
  - `QChildStatusEarly` 保留（默认早查询 1，连接后 0；optimistic 早查询不写）；
  - `QChildStatusConnected` 写实际值（NOT_READY 早查询不写）。

**`dock.c` / `dock.h`**

- `ChildIndicateReturn`：`notify_child` 每次写 `DxgkCbIndicateChildStatus` 返回的 NTSTATUS（`ChildIndicated`/`ChildIndicateConnected`/`ChildIndicatedCount` 保留）；
- `QChildStatusCalls` 字段（`LONG`），`TgGpuDockInitialize`/`TgGpuDockStart` 清零（**不清 `Notified`/`ConnectIndicated` 之外的 39.11 语义**；`ConnectIndicated`/`ChildIndicatedCount` 仍按 39.11 重置）；
- **保留 39.11 的 poll 第二轮 connected 指示**（`dock_thread` 在 unlock/notify 之后，`TgGpuDockConnected && !ConnectIndicated` → `notify_child(target1,TRUE)` 一次，`ConnectIndicated=TRUE`、`ChildIndicatedCount++`、`DockNotifyChildStatus`）；
- **不改** `notify()`/`discover`/`Notified` 清除逻辑；不引入 39.8 的高风险改动；K1/K2/K8/K7 保留；`KmdCanary*` 3911→3912。

**`trace_compat.c`**：新增 `QChildStatusCalls`、`QChildStatusReturnStatus`、`QChildRelationsCount`、`QChildUid1`、`QChildOptimistic`、`ChildIndicateReturn` 入 reset；`KmdBuild=3912`；`KmdCanaryReset=3912`。

### 19.4 下个 boot 判读（重点：`QChildStatusCalls` 是否 >1、`QChildStatusConnected` 是否 1、`EnumTarget1` 是否 1）

1. **确认加载**：`KmdBuild=3912`；canary 全部 3912；`DockChildren=2`、`DockAvailable=1`、`DockPollCount` 增长、`DockHpdProbed=1`、`DockConnected=1`、`DockModes=3`。
2. **初始拓扑**：`IsSupVidPnPaths=2`、`Targets=256`、`Src0=0/Src1=0`、`IsSupExt=1`、`IsSupExtStatus=0`、`IsSupExtSrc=3`、`IsSupExtTgt=3`、`Mask=3`、`IsSupVidPnReason=0`、`IsSupVidPnResult=1`。
3. **重查证据**：
   - `QChildRelationsCount=2`、`QChildUid1=1`；
   - `QChildOptimistic=0`（默认）；
   - 早查询：`QChildStatusCalls=1`、`QChildStatusEarly=1`、`QChildStatusReturnStatus=0xC00000B5`（NOT_READY）、`QChildStatusTgDock=0`、`QChildStatusConnected` 不写（或保持旧值）；
   - poll 第二轮：`ChildIndicated=3` 两次、`ChildIndicateConnected=1`、`ChildIndicatedCount` 递增两次、`ChildIndicateReturn=0`（每次）、`ConnectIndicated=1`、`DockNotifyChildStatus=0`；
   - **OS 重查**：`QChildStatusCalls` **>1**（至少 2）；第二次 `QChildStatusEarly=0`、`QChildStatusTgDock=1`、`QChildStatusConnected=1`、`QChildStatusReturnStatus=0`；之后 `EnumPaths=2`、**`EnumTarget1=1`**、`EnumTarget=1`、`SetTimingsPathCount=2`、`DockSetTargetExternal=1`/`Selected=1`/`LinkTrained=1`。
4. **若 `QChildStatusCalls` 仍 =1**（OS 没有重查）：
   - 说明 NOT_READY + 第二轮 indication 仍未触发 OS 重查（`ChildIndicated=3`/`ChildIndicateReturn=0`/`ConnectIndicated=1` 已在 trace 中）；
   - **备用方案**：把 registry `HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters\QChildOptimistic` 设为 `DWORD 1`（重启/重载后），早查询直接 `Connected=TRUE`（`QChildOptimistic=1`；不写 `QChildStatusEarly`）；再观察 `QChildStatusConnected=1`、`EnumTarget1=1`；
   - 若 `QChildOptimistic=1` 下 `QChildStatusCalls` 仍 1，但 `QChildStatusConnected=1`，则 OS 首次查询就拿到已连接，应能枚举 target1；若仍 `EnumPaths=1/EnumTarget1=0xFFFFFFFF`，则问题不在 child 查询（看 PnP/EnumCofunc/EDID/Windows 侧）。
5. **若 `QChildStatusCalls>1` 但仍 `Connected=0`**：看每次的 `QChildStatusReturnStatus`/`QChildStatusEarly`/`QChildStatusTgDock`；若某次 `Early=0/TgDock=1` 仍 `Connected=0`，才是逻辑问题；若某次 `TgDock=0` 说明查询仍早于 EDID，继续重试。
6. **`ChildIndicatedCount`** 是所有 child indication 累计（可能含内部面板）；target1 两次 connected 看 `ChildIndicated=3` 次数 + `ConnectIndicated=1`；`ChildIndicateReturn` 每次应为 0。
7. `DockRecFvp` 仍可能 `0xDEAD`（正常）；以 `QChildStatusCalls>1`（或 `QChildOptimistic=1` 时 `Connected=1`）+ `QChildStatusConnected=1` + `EnumTarget1=1` + `SetTimingsPathCount=2`/`DockSetTargetExternal=1` 为准。

### 19.5 边界/未做

- `QChildOptimistic` 默认 0（不改变默认 NOT_READY 行为）；`QChildNotifyDelay` 未实现（二选一备用）。
- 39.11 的 poll 第二轮、K1/K2/K8、K7 去掉、39.7 shared source0/`IsSupExt*`/`RotSupport=15`、39.4-39.6 项全部保留；**不改** `Notified`/`discover`/`notify`；SB 1.0.0.29/swbatt v6 不在本产物内。
- 39.7 的 Commit target pinned/SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、HPD 重插、switchbattery/USB/I2C 均未改。
- 39.12 未上机；以上为源码/编译验证与预期；**canary=3912，boot 前删除/预建 `KmdCanary*`**。

---

## 20. build39.13：QChildOptimistic 配置/自锁修复 + 早期 NOT_READY 默认 + relations 唤醒（2026-12-18 15:5x）

### 20.1 39.12 上机：QChildOptimistic 自锁 bug（NOT_READY 默认路径从未执行）

- 上机前 `QChildOptimistic=0`；boot/显示重启后 trace：**`QChildOptimistic=1`**、`QChildStatusCalls=1`、`QChildStatusConnected=1`、`QChildStatusEarly=0xDEAD`（未写）、`QChildStatusTgDock=0`、`QChildStatusReturnStatus=0`；`QChildRelationsCount=2`、`QChildUid1=1`；`IsSupPaths=2/IsSupResult=1/Reason=0`；但 `EnumPaths=1`、`EnumTarget1=0xFFFFFFFF`、`SetTimingsPathCount=1`、`commit=0xDEAD`；显示重启后注册表 `QChildOptimistic` 被 KMD 写回 1（set0 后重启仍 1）。
- **根因**：`QChildOptimistic` 同时出现在 `trace_compat.c` 的 reset/写入名单里。`TgGpuResetTripwires` 先把它写 `0xDEAD`（非 0）→ `TgGpuQueryChildOptimistic()` 读到非 0 → optimistic=true；随后 `TgGpuRecordValue("QChildOptimistic",1)` 又把注册表配置值改写为 1 → 永久 optimistic。且 optimistic=1 早查询在 EDID 前返回 `Connected=TRUE`，OS 缓存后不重查（Calls=1、EnumPaths=1），所以该路径本身也不能作为方案；39.12 的 NOT_READY 默认分支实际从未执行。

### 20.2 build39.13 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.12 基线；39.11 全部保留）
- 构建脚本：`F:\switch-woa\build-kmd268.ps1` → `F:\switch-woa\build\kmd-dock-39.13\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.13\kit\tegragpurender\tegragpurender.sys`
  - size **444,832 B**
  - SHA-256 **`AADD583474F06EB9F37C07F1A054E942A0F7E2B1979CFE40CC4A5B30341EF880`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.13.patch`（115,628 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v250-dock-build3913.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3913`；canary **3913**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 20.3 改动（39.13 相对 39.12）

**`trace_compat.c`**

- **配置名与 trace 名分开**：
  - 配置仍读 `...\Parameters\QChildOptimistic`（`TgGpuQueryChildOptimistic()`，默认 0；**只读**）；
  - **`QChildOptimistic` 从 reset/写入名单彻底移除**：`TgGpuResetTripwires` 不再写它，`TgGpuRecordValue` 不再写它；KMD **绝不写**该注册表值；
  - trace 改用 **`QChildOptActive`** 记录本次读到的值（0/1）；reset 名单只含 `QChildOptActive`，不含 `QChildOptimistic`。
- 新增 trace 入 reset：`QChildRelationsDock`、`QChildRelationsCalls`、`QChildRelationsWake`、`QChildOptActive`；保留 `QChildStatusCalls/QChildRelationsCount/QChildUid1/QChildStatusReturnStatus/ChildIndicateReturn`。
- `KmdBuild=3913`；`KmdCanaryReset=3913`。

**`panel.c query_child_status`**

- **早期一律 NOT_READY**：`dock_target && !dock_connected` → `QChildStatusEarly=1`、`QChildStatusReturnStatus=STATUS_DEVICE_NOT_READY`，**不写 Connected**，返回 `STATUS_DEVICE_NOT_READY`；连接后 `QChildStatusEarly=0`、`QChildStatusConnected=1`、`ReturnStatus=0`，返回 Success。
- **QChildOptimistic=1 不再在 EDID 前报 true**：`optimistic` 只用于 `QChildOptActive` trace；早期分支无 optimistic 特判（即即使配置为 1，EDID 前仍 NOT_READY）；EDID 就绪后正常返回 Connected=1。
- 保留 UID 识别（`uid==Dock.Target`/`TgGpuDockTarget`）、`QChildStatusUid/Type/DockTarget/TgDock/PanelHidden/Connected`，以及 39.12 的 `QChildStatusCalls/QChildStatusReturnStatus`。

**`panel.c query_children`（更可靠重查机制，不延迟 `*children=2`）**

- 新增 `QChildRelationsDock`（`TgGpuDockConnected`）、`QChildRelationsCalls`（当时的 `QChildStatusCalls`）；
- 当 `count==2 && TgGpuDockConnected && !ConnectIndicated` 时：写 `QChildRelationsWake=1` 并 **`KeSetEvent(&adapter->Dock.Wake, IO_NO_INCREMENT, FALSE)`**，立即唤醒 dock 轮询线程发出 39.11 的第二轮 connected indication（不在 `QueryChildRelations` 回调内直接调 `notify_child`，避免重入/死锁）；否则 `QChildRelationsWake=0`。
- 保留 `*children=2` 行为（不延迟），`NotifyReady=TRUE` 仍在此设置。

**`dock.c` / `dock.h`**

- 保留 39.11 poll 第二轮（`ConnectIndicated`/`ChildIndicatedCount`/`DockNotifyChildStatus`）与 39.12 `ChildIndicateReturn`、`QChildStatusCalls` 计数/清零；
- **不改** `notify()`/`discover`/`Notified`（不重新引入 39.8 高风险改动）；K1/K2/K8、K7 去掉、39.7 shared source0/`IsSupExt*`/`RotSupport=15`、39.4-39.6 项全部保留；
- `KmdCanary*` 3912→3913。

### 20.4 下个 boot 判读（重点：配置是否仍 0、Calls 是否 >1、Early/Connected/EnumTarget1）

1. **先验证自锁修复**：
   - 上机前 `QChildOptimistic=0`；boot/显示重启后 **`QChildOptActive=0`**（而不是 1）；`QChildStatusEarly=1`（早查询确实走了 NOT_READY 路径）；注册表 `QChildOptimistic` 仍为 0（KMD 未写回）；`QChildOptimistic` 不再出现在 trace 输出中（只出现 `QChildOptActive`）。
   - 若 `QChildOptActive=1` 而注册表设置是 0：说明配置读到的仍是旧值/其它写入（检查谁写；39.13 已保证 KMD 不写）。
2. **加载/基础**：`KmdBuild=3913`；canary 全部 3913；`DockChildren=2`、`DockAvailable=1`、`DockPollCount` 增长、`DockHpdProbed=1`、`DockConnected=1`、`DockModes=3`；`IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`、`IsSupExtStatus=0`、`Src0=0/Src1=0`、`Targets=256`。
3. **关系/查询时序**：
   - `QChildRelationsCount=2`、`QChildUid1=1`、`QChildRelationsDock`（0/1）、`QChildRelationsCalls`（当时 Calls 数）、`QChildRelationsWake`（1=已唤醒 poll）。
   - 早查询：`QChildStatusCalls=1`、`QChildStatusEarly=1`、`QChildStatusReturnStatus=0xC00000B5`、`QChildStatusTgDock=0`、`QChildStatusConnected` 不写。
   - poll 第二轮：`ChildIndicated=3` 两次、`ChildIndicateConnected=1`、`ChildIndicatedCount` 递增两次、`ChildIndicateReturn=0` 每次、`ConnectIndicated=1`、`DockNotifyChildStatus=0`。
4. **OS 是否重查**：**`QChildStatusCalls>1`**；第二次 `QChildStatusEarly=0`、`QChildStatusTgDock=1`、**`QChildStatusConnected=1`**、`QChildStatusReturnStatus=0`；随后 `EnumPaths=2`、**`EnumTarget1=1`**、`EnumTarget=1`、`SetTimingsPathCount=2`、`DockSetTargetExternal=1/Selected=1/LinkTrained=1`。
5. **若 `QChildStatusCalls` 仍=1**（NOT_READY 仍不触发 OS 重查）：
   - 39.13 的 `QChildOptimistic` 已**不会**在 EDID 前报 true（避免 39.12 的缓存问题）；该开关不再用于早查询；
   - 看 `QChildRelationsDock`/`QChildRelationsWake`：若 relations 时 `Dock=1/Wake=1`，第二轮 indication 已即时发出；若 OS 仍不重查，下一步建议（未在本版做）：**延迟 `*children=2` 直到 `TgGpuDockConnected`**，或 **在 `QueryChildRelations` 返回 count=2 且已连接时直接发一次 indication**（需评估重入），或查 OS 侧为何忽略 `IndicateChildStatus`；
   - 若 `Calls>1` 但仍 `Connected=0`：看每次 `Early/TgDock/ReturnStatus`；`Early=0/TgDock=1` 仍 0 才是逻辑问题。
6. `ChildIndicatedCount` 为所有 child indication 累计（可能含面板）；target1 看 `ChildIndicated=3` 次数 + `ConnectIndicated=1`；`ChildIndicateReturn` 每次应为 0。
7. `DockRecFvp` 仍可能 `0xDEAD`（正常）；以 `QChildOptActive=0` + `QChildStatusCalls>1` + `QChildStatusConnected=1` + `EnumTarget1=1` + `SetTimingsPathCount=2`/`DockSetTargetExternal=1` 为准。

### 20.5 边界/未做

- `QChildOptimistic=1` 保留为只读配置/trace（`QChildOptActive`），**不再在 EDID 前返回 true**；早查询始终 NOT_READY 直到 `TgGpuDockConnected`。
- 未延迟 `*children=2`；未在 `QueryChildRelations` 内直接发 indication（用 poll 线程 + Wake 避免重入）；若 NOT_READY 仍不触发重查，按 20.4 第 5 条评估下一步。
- 39.8 的 `Notified`/`discover`/`notify` 两次未重新引入；39.7 的 Commit target pinned/SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、HPD 重插、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.13 未上机；以上为源码/编译验证与预期；**canary=3913，boot 前删除/预建 `KmdCanary*`**。

---

## 21. build39.14：HPD 无关的 dock target 暴露 + 兜底 720p/1080p（2026-12-18 16:0x）

### 21.1 方向调整与 39.13 现场

- 用户指出：外接显示器无视频输入会自动休眠/关机，HPD 变低是正常行为；不能要求显示器常亮。
- 39.13 现场：显示器休眠（HPD=0）时 `DockHpd` 未读/0、`DockHpdProbed=0`、`DockOpenStatus=0xC00000B5`、`DockAuxReady=0xDEAD`、`DockConnected=0xDEAD`、`PollStage` 停在 `open_port`；`DockProvider=1`、`DockQueryAddress=0x8000000C`、`DockQueryValue=0x3C004`、`DockClaimStatus=0`、`DockHpdValue=368`、`DockRead1/2=0`；SB 健康（`DpAltUp=1`、`DockPhase=10`、`DockConfigured=1`、`Cap=96`、gauge/charger 0 错误）；I2C1 健康（Timeouts 不增）。
- 39.11 等显示器亮着（HPD=1）时：`OpenStatus=0`、`DockConnected=1`、`DockModes=3`、`IsSupVidPnResult=1`；显示器一睡就全挂。
- **open_port 0xB5（STATUS_IO_TIMEOUT）出处**：
  - `open_port` 中返回 `pmic` 原始状态的阶段只有 `DP_QUERY`、`DP_CLAIM`、`SHARED_READ #1/#2`、`DP_ENABLE`；39.13 现场已证 `DockClaimStatus=0`、`DockHpdRead1/2=0`、`DockHpdValue=368`、`DockQueryAddress/Value` 合法，故 **0xB5 最可能是 `DP_ENABLE` 的 pmic 请求超时**（原代码 `DockDpEnable=s; if(s!=SUCCESS) return s;` → `DockOpenStatus=0xB5`），且原代码在 HPD 读失败/不匹配时也会 return。39.14 新增 `DockOpenStage`（1=query、2=claim、3=HPD1、4=HPD2、5=SMMU、6=DP_ENABLE、7=clock、8=AUX、9=done）、`DockQueryStatus`、`DockHpdReadFail`、`DockHpdCheck`、`DockDpEnableIgnored`，下个 boot 可直接确认最后一阶段。
  - 若 `DockOpenStage` 停在 5/7/8，则 0xB5 来自 SMMU/ASID（原返回 IO_DEVICE_ERROR，一般不是 0xB5）/clock/AUX（原返回 IO_DEVICE_ERROR）；trace 会区分。

### 21.2 build39.14 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.13 基线；保留 K1/K2/K8、K7 去掉、IsSupExt/shared source0、RotSupport=15、QChildOptimistic 只读修复、39.4-39.13 项）
- 构建脚本：`F:\switch-woa\build-kmd270.ps1` → `F:\switch-woa\build\kmd-dock-39.14\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.14\kit\tegragpurender\tegragpurender.sys`
  - size **445,856 B**
  - SHA-256 **`5811C15BFAA6EECACC905E4BF8CF27132A3B00C26112D80498D764ED8C06A945`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.14.patch`（121,441 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v251-dock-build3914.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3914`；canary **3914**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 21.3 改动（39.14 相对 39.13）

**1) 在线判定不看 HPD（`dock.c` / `dock.h`）**

- 新增 `TgGpuDockOnline(a)`：`DockAvailable` + `Reported` + `ChildReported` + `Target` 有效，且满足任一：`DpUp`（switchbattery DP Alt-up）/**`Provider && RailClaimed`**/**有效 BatteryReply `Flags&3==3`**；**完全不看 HPD/EDID**。
- `TgGpuDockModes(a)`：真实 EDID `Connected?ModeMask:0`；若为 0 且 `TgGpuDockOnline(a)` → **兜底 `3`（720p/1080p）**；`TgGpuDockConnected` 仍为 `Modes!=0`。`TgGpuDockDescriptor` 无 EDID 时返回 `STATUS_MONITOR_NO_DESCRIPTOR`（允许）。
- `query_child_status`：`dock_target` 的 `Connected=TgGpuDockConnected`（含兜底）→ 只要 dock 在线即 1；**NOT_READY 仅用于真正不在线**，不因显示器休眠返回 NOT_READY；保留 39.13 的 `QChildStatusCalls/Early/ReturnStatus/QChildOptActive` 等 trace。

**2) `open_port`：HPD 无关 + 阶段 trace + 失败不卡死**

- 新增 `DockOpenStage`（1..9）、`DockQueryStatus`。
- **HPD 读失败/不匹配不再 return**：`DockHpdRead1/2` 失败 → `DockHpdReadFail=1`；值检查失败 → `DockHpdCheck=1`；继续。
- **`DP_ENABLE` 失败不再 return**：`DockDpEnable` 记录实际值；失败 → `DockDpEnableIgnored=1`；继续到 clock/AUX（显示器休眠时 DP_ENABLE 可能超时，但 DP Alt 已经 up，clock/AUX/链路仍可工作）。
- `DP_QUERY`/`DP_CLAIM`/SMMU/clock/AUX 保持原有失败语义（失败时由 poll 兜底暴露，不置 HpdProbed，下轮重试）。
- `poll_port`：`open_port` 失败时，若 `TgGpuDockOnline` 为真 → 不 `failed`/不 `cache_disconnected`/不 `retire`，写 `DockModeFallback=1`、`DockEdidResult=失败`、`DockConnected=1`、`DockModes=3`，`HpdProbed` 保持 0（`request` 的 `!HpdProbed` gate 保持 3，继续重试）；若不在线才 `failed`。
- **HPD=0 不再断连/retire**：`poll_port` HPD low 分支只清 `LinkFailures/LinkRetryAfter`，**不 `cache_disconnected`、不 `retire`、不 return**；继续暴露 target1。`DockHpdGate` 仍只用于 `request()` 的 rail/AUX 省电 gate（`up||DockHpd||!HpdProbed||reprobe`），不挡 target 暴露/输出。

**3) 无 HPD/无 EDID 时的 target1 暴露与输出**

- `discover` 失败（caps/EDID；显示器休眠）且 dock 在线：不 `failed`；`DockEdidResult` 写失败、`DockModeFallback=1`；`DockConnected=1`、`DockModes=3`；后续 poll 继续尝试 `discover`（`!d->Connected` 时），EDID 可读后自动 `Connected=TRUE/ModeMask` 并 `DockModeFallback=0`。
- `recommend_monitor_modes`/`EnumCofunc`/`IsSupportedVidPn` 使用 `TgGpuDockModes` → 兜底 3；`QueryDeviceDescriptor` 可返回 `STATUS_MONITOR_NO_DESCRIPTOR`。
- `TgGpuDockSetTarget`：external active 且 `!d->Aux.ready` 时先尝试 `open_port`（`DockSetTargetOpenStatus`），不再因 HPD=0 拒绝；`!TgGpuDockConnected`/`Modes&mode` 走兜底；mode=0 时映到 preferred（`m&2?2:1`）；训练/启动 DP（SOR/link/video）不依赖显示器 HPD。
- `TgGpuDockOnline`/`DockModeFallback`/`DockOnline`/`DockOpenStage` 等 trace 新增入 reset。

**4) 保留**

- K1/K2（I2C1/dock 线程）、K8（HPD 三次读）、K7 去掉、IsSupExt/shared source0、RotSupport=15、`QChildOptimistic` 只读（`QChildOptActive`，KMD 不写配置）、39.11 poll 第二轮（`ConnectIndicated`/`ChildIndicatedCount`）、39.12/39.13 child traces；`KmdCanary*` 3913→3914；`KmdBuild=3914`；`KmdCanaryReset=3914`。

### 21.4 无 HPD/无 EDID 时的预期 trace（显示器休眠）

- 加载/基础：`KmdBuild=3914`；canary 全部 3914；`DockChildren=2`、`DockAvailable=1`、`KmdCanaryDdiChildren=2`。
- 在线/打开：`DockProvider=1`、`DockQueryAddress=0x8000000C`、`DockQueryValue=0x3C004`、`DockQueryStatus=0`、`DockClaimStatus=0`；`DockOpenStage` 最终 **9**（或失败时停 5/7/8）；`DockDpEnable` 可能 `0xC00000B5` 且 `DockDpEnableIgnored=1`；`DockOpenStatus=0`；`DockAuxReady=1`；`DockClockResult=0`；`DockAuxResult=0`。
- HPD/EDID（显示器休眠）：`DockHpd=0`、`DockHpdProbed=1`（或 open_port 失败时仍 0，gate 重试）、`DockHpdReadFail/DockHpdCheck` 可能 1；`DockHpdGate=0`、`DockGate=1`（DpUp/claim 使 gate 保持 3）；`DockEdidResult` = 失败（如 0xC00000B5/IO 错误）、`DockModeFallback=1`；**`DockConnected=1`、`DockModes=3`**；`DockOnline=1`。
- 暴露/输出：
  - `QChildRelationsCount=2`、`QChildUid1=1`、`QChildRelationsDock=1`、`QChildRelationsWake=1`（已连接时）；`QChildStatusCalls` 至少 1；`QChildStatusEarly=0`、`QChildStatusTgDock=1`、`QChildStatusDockTarget=1`、**`QChildStatusConnected=1`**、`QChildStatusReturnStatus=0`；`QChildOptActive=0`。
  - `IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=3`（或 1/2）、`IsSupExtTgt=3`（或 0/4）；`EnumPaths=2`、**`EnumTarget1=1`**；`RotSupport=15`。
  - Win+P/`SetDisplayConfig external`：`SetTimingsPathCount=2`、`ActiveTarget=1`、`set_timings=0` 或 `commit_vidpn=0`；`DockSetTargetExternal=1`、`DockSetTargetTarget=1`、`DockSetTargetMode=2`（1080p，或 1）、`DockSetTargetOpenStatus=0`、`DockSetTargetResult=0`、**`DockSelected=1`**、**`DockLinkTrained=1`**；`LinkTrained` 在 `open_port` 成功后由 link begin/step 置位；`DockSetTargetExternal=1`。
- 显示器被视频信号唤醒后（后续 poll）：`DockHpd` 0→1、`DockHpdProbed=1`、`DockHpdGate` 0→1/`DockGate=1`；`discover` 成功 → `DockEdidResult=0`、`DockModeFallback=0`、`DockConnected=1`、`DockModes=3`（真实 EDID mask）；之后 `DockModes` 按 EDID 更新。
- 若 `open_port` 仍 0xB5：看 `DockOpenStage`：
  - 停 5 → SMMU/ASID（`DockSmmuRead/AsidRead`）；停 7 → `DockClockResult`；停 8 → `DockAuxResult`；停 6 且 `DockDpEnable=0xB5` → `DP_ENABLE`（39.14 已忽略并继续，应到 9；若仍停 6 说明在 clock 前返回）。
  - 若 `DockOpenStatus!=0` 且 `DockConnected=1/DockModes=3`：说明兜底暴露成功但 SetTarget 时 `DockSetTargetOpenStatus` 仍失败 → 看 `DockOpenStage`/`DockAuxReady`，此时无法训练 link（需要再修 open_port 失败阶段）。
- 若 `DockConnected=1/Modes=3` 但 `QChildStatusConnected=0`：看 `QChildStatusTgDock/Early/Calls`；若 `TgDock=1` 仍 0 才是逻辑问题。
- 若 `EnumTarget1` 仍 0xFFFFFFFF：看 `EnumPaths`/`EnumTarget`/`IsSup*`/`DockOnline`/`DockModeFallback`；若 `IsSup=1` 且 `EnumPaths=2`，检查 `EnumTarget1` trace/OS 枚举。
- `DockRecFvp` 仍可能 `0xDEAD`；以 `DockConnected=1` + `DockModes=3` + `IsSupVidPnResult=1` + `QChildStatusConnected=1` + `EnumTarget1=1` + `SetTimingsPathCount=2` + `DockSetTargetExternal=1` + `DockSelected=1` + `LinkTrained=1` 为准。

### 21.5 边界/未做

- 显示器休眠时 HPD=0 属正常：本版不再因 HPD/EDID/DP_ENABLE 超时断开 target1；HPD 仅用于 rail/AUX gate 与事后 EDID 刷新；**未要求显示器常亮**。
- `DockAvailable`/`DockHubReady`：当前结构体中只有 `Resources.DockAvailable`/`DockBoard`，无独立 `DockHubReady` 字段；在线判定用 `DockAvailable` + `Provider/RailClaimed`/`DpUp`/`BatteryReply`。
- `open_port` 的 `DP_QUERY`/`DP_CLAIM`/SMMU/clock/AUX 仍可能失败；失败时 39.14 保证 **target1 兜底暴露 + 不置 HpdProbed + 下轮重试**，但若 AUX/clock 未成功，SetTarget 训练会返回 NOT_READY（`DockSetTargetOpenStatus`），需下一版按 `DockOpenStage` 精确修；DP_ENABLE/HPD 超时已确认忽略并继续。
- 39.12 的 optimistic 早 true 不再使用；`QChildOptimistic` 保持只读；39.8 Notified/discover/notify 两次未引入；39.7 Commit target pinned/SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.14 未上机；以上为源码/编译验证与预期；**canary=3914，boot 前删除/预建 `KmdCanary*`**。

---

## 22. build39.15：StartDevice 有界等待 dock 在线（OS 首次枚举即含 target1，2026-12-18 16:1x）

### 22.1 39.14 上机结果（HPD=1 正常 boot）

- `KmdBuild=3914`、`DockOnline=1`、`DockOpenStage=9`、`DpEnable=0`、`OpenStatus=0`、`DockConnected=1`、`DockModes=3`、`DockEdidResult=0`、`Poll=80`、`Hpd=1`。
- `QChildRelationsCount=2`、`QChildUid1=1`、**`QChildRelationsDock=0`**、`QChildRelationsWake=1`；`QChildStatusCalls=1`、`QChildUid=1`、`QChildStatusEarly=0`、`QChildStatusConnected=1`、`Return=0`、`TgDock=1`；`ChildIndicated=3`、`Count=3`、`ConnectIndicated=1`。
- `IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`；但 **`EnumPaths=1`、`EnumTarget1=0xFFFFFFFF`**；`SetTimingsPathCount=1`、`SetTimingsActiveTarget=0`、`commit=0xDEAD`；SDC external rc=0 不提交。
- 重启显示设备后：`RelationsCount=2`、`RelationsDock=0`、`RelationsWake=0`、`Calls=1`、`Early=0`、`Connected=1`、`TgDock=1`，仍 `EnumPaths=1`/`EnumTarget1=0xFFFFFFFF`。
- **根因**：`QueryChildRelations` 在 dock 线程完成 open/discover 之前运行；此时 `TgGpuDockConnected=0`，OS 将 target1 视为未连接/未呈现。之后 `QueryChildStatus` 虽返回 1，但 OS 不重新枚举 target1（`RelationsWake` 仅在 relations 时已 connected 才置位，故 39.14 此形态不触发）。`IsSup`/`QChildStatus` 正确也无法让 OS 补枚举。

### 22.2 build39.15 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.14 基线；保留 HPD 无关在线/兜底、DockOpenStage、HPD/EDID 失败不中止、K7 去掉、K1/K2/K8、IsSupExt/shared source0、RotSupport=15、QChildOptimistic 只读、child traces）
- 构建脚本：`F:\switch-woa\build-kmd272.ps1` → `F:\switch-woa\build\kmd-dock-39.15\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.15\kit\tegragpurender\tegragpurender.sys`
  - size **447,392 B**
  - SHA-256 **`6CC05CD4417B64C6CB32F51D63CAB81FBBB1FBFC447FAFFEC33862D235FDB515`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.15.patch`（124,576 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v252-dock-build3915.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3915`；canary **3915**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 22.3 等待实现位置/上限

- **位置**：`render_miniport.c` 的 `start_device()`（OS 实际注册的 StartDevice wrapper，`d.DxgkDdiStartDevice=start_device`）：
  - `TgGpuDockStart(a)` 之后（dock 线程已创建）；
  - `Dock.Reported/Target` 与 `*children=2` 已设置之后；
  - `KmdCanaryStartChildren` 之前、`return status` 之前；
  - 即 **`TgGpuDockStart` 之后、返回 children 之前**。
- **基类 `TgGpuDdiStartDevice`**：它在 wrapper 之前执行，此时 dock 线程尚未创建，无法等待；它保留 `KmdCanaryDdiChildren=2` 作为早期声明；实际 StartDevice 路径由 wrapper 覆盖（wrapper 调用 base 后再执行 dock 启动与等待）。**未把等待放在 base**，避免 base 启动时无意义等待 3s。
- **上限**：**3000 ms**；**50 ms** 步进；`KeDelayExecutionThread(KernelMode,FALSE,&interval)`；**PASSIVE**；不持 `Gate`/`CacheLock`；`Stopping` 时提前退出。
- **判定**：`TgGpuDockConnected(a) || TgGpuDockOnline(a)`（39.14 的在线判定：Provider+RailClaimed / DpUp / 有效 BatteryReply；**不依赖 HPD**）。
- **结果**（`StartDockWaitResult`）：`0`=已连接/在线；`1`=超时；`2`=无底座（`!DockAvailable || !Reported`；含 `*children!=2`）；`3`=其他（`Thread` 未建立/Stopping）。
- **trace**：`StartDockWaitMs`、`StartDockWaitResult`、`StartDockWaitOnline`、`StartDockWaitConnected`；`StartDockWait*` 入 reset；`KmdBuild=3915`；`KmdCanaryReset=3915`；`KmdCanary*` 3914→3915。
- 无底座/`*children!=2`：立即返回（Ms=0、Result=2），不等待；线程未建：Result=3、Ms=0；**不会卡 boot 超过 3s**。

### 22.4 下个 boot 预期

- 加载：`KmdBuild=3915`；canary 全部 3915；`KmdCanaryStartDevice/DdiStart/DockInit/DockStart/StartDevice/DdiChildren/StartChildren` 3915。
- **等待**：`StartDockWaitResult=0`；`StartDockWaitMs` 通常 0..~2500（若 `DpUp` 早已使 `TgGpuDockOnline` 为真，可能 0；若需 open/claim/discover 则按实际）；`StartDockWaitOnline=1`、`StartDockWaitConnected=1`；`DockStartStatus=0`、`DockChildren=2`、`KmdCanaryStartChildren=2`。
- **HPD=1 正常 boot**：`DockHpd=1`、`DockHpdProbed=1`、`DockOpenStage=9`、`DockDpEnable=0`、`DockOpenStatus=0`、`DockConnected=1`、`DockModes=3`、`DockEdidResult=0`、`DockOnline=1`；`DockModeFallback` 0（真实 EDID）或 1（EDID 尚未完成但 online 兜底）。
- **HPD=0（显示器休眠）**：`DockHpd=0`、`DockDpEnable` 可能 0xB5 + `DockDpEnableIgnored=1`、`DockOpenStage=9`、`DockOpenStatus=0`、`DockEdidResult`=失败、`DockModeFallback=1`、`DockConnected=1`、`DockModes=3`、`DockOnline=1`；`StartDockWaitResult` 仍 0（在线不依赖 HPD）。
- **Relations**：**`QChildRelationsCount=2`**、`QChildUid1=1`、**`QChildRelationsDock=1`**、`QChildRelationsCalls`（此时 Calls 通常 0）、**`QChildRelationsWake=1`**（若 `ConnectIndicated` 尚未置位；否则 0）。
- **首次 QueryChildStatus**：`QChildStatusCalls=1`、`QChildStatusDockTarget=1`、**`QChildStatusEarly=0`**、`QChildStatusTgDock=1`、**`QChildStatusConnected=1`**、`QChildStatusReturnStatus=0`；`QChildOptActive=0`。
- **首次枚举**：**`EnumPaths=2`**、**`EnumTarget1=1`**、`EnumTarget=1`、`EnumTarget0=0`、`EnumSrc0/1=0`、`EnumPivot` 正常；`IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`、`IsSupExtStatus=0`、`IsSupExtMask=3`；`RotSupport=15`。
- **提交/输出**：Win+P/`SetDisplayConfig external` → **`SetTimingsPathCount=2`**、`ActiveTarget=1`、`set_timings=0` 或 `commit_vidpn=0`；**`DockSetTargetExternal=1`**、`DockSetTargetTarget=1`、`DockSetTargetMode=2`（或 1）、`DockSetTargetOpenStatus=0`、`DockSetTargetResult=0`、**`DockSelected=1`**、**`LinkTrained=1`**。
- **若仍 `EnumPaths=1`**：先看 `StartDockWaitResult/Ms`、`RelationsDock`、`RelationsWake`：
  - `Result=1`（超时 ~3000ms）/`RelationsDock=0`：等待内未达 online；看 `DockOnline/DpUp/Provider/RailClaimed/DockOpenStage/Hpd`，可能需要把上限提高或先修 open；`RelationsWake=0` 因 relations 时未 connected。
  - `Result=0`、`RelationsDock=1`、`RelationsWake=1` 仍 `EnumPaths=1`：relations 时已在线，问题不在等待；看 `QChildStatusCalls`/`Early`/`Connected`、`ConnectIndicated`/`ChildIndicated`、`EnumPaths`/`EnumTarget1`。39.14 已保留 `RelationsWake`；`QueryChildRelations` 在 count=2 且 connected 时置 Wake 唤醒 poll 发第二轮 indication（不直接回调）。
  - `Result=2/3`：无底座/线程未建；`RelationsDock=0`、`QChildStatusEarly=1`、NOT_READY 属预期（真正离线）。
  - `Calls` 仍=1 但 `RelationsDock=1`：OS 首次查询已得 Connected=1；若仍不枚举，查 OS 侧/EnumCofunc/target 呈现。
- `DockRecFvp` 仍可能 `0xDEAD`；以 `StartDockWaitResult=0` + `RelationsDock=1` + `QChildStatusConnected=1` + `EnumPaths=2` + `EnumTarget1=1` + `SetTimingsPathCount=2` + `DockSetTargetExternal=1` + `DockSelected=1` + `LinkTrained=1` 为准。

### 22.5 边界/未做

- 等待只在 wrapper；base `TgGpuDdiStartDevice` 在 dock 线程创建前执行，无法等待（保留其 `KmdCanaryDdiChildren=2`）。若 OS 通过 base 直接调用 StartDevice（当前注册覆盖为 wrapper），base 不会等待；实际路径为 wrapper。
- 上限 3000ms；若 dock/open 超过 3s 仍未 online，则 `Result=1`，OS 可能已 QueryChildRelations 为 0；本版不把等待延长到 3s 以上（避免卡 boot）；下轮看 `StartDockWaitMs/Result` 决定。
- 39.8 `Notified`/`discover`/`notify` 两次未重新引入；39.14 HPD 无关/兜底 720p/1080p/`DockOpenStage` 保留；39.7 Commit target pinned/SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.15 未上机；以上为源码/编译验证与预期；**canary=3915，boot 前删除/预建 `KmdCanary*`**。

---

## 23. build39.16：target1 改 AlwaysConnected + 持久化枚举/提交 trace（2026-12-18 16:2x）

### 23.1 39.15 上机结果（HPD=1 正常 boot，显示器开着）

- `StartDockWaitMs=78`、`StartDockWaitResult=0`、`StartDockWaitOnline=1`、`StartDockWaitConnected=1`；`DockOnline=1`、`DockOpenStage=9`、`DockHpd=1`、`DockHpdProbed=1`、`DockDpUp=1`、`OpenStatus=0`、`DockConnected=1`、`DockModes=3`、`DockEdidResult=0`、`DockModeFallback=0`、`Poll=200`。
- `QChildRelationsCount=2`、`QChildRelationsDock=1`、`QChildRelationsWake=1`、`QChildRelationsCalls=0`、`QChildUid1=1`；`QChildStatusCalls=1`、`QChildStatusUid=1`、`Early=0`、`TgDock=1`、`QChildStatusConnected=1`、`Return=0`；`ChildIndicated=3`、`Count=3`、`ConnectIndicated=1`。
- **OS 已查询 target1 descriptor/RecModes**：`QDevDesc=1`、`QDevDescUid=1`、`RecModes=1`、`RecModesTarget=1`。
- `IsSupVidPnPaths=2`、`IsSupVidPnResult=1`、`Reason=0`、`IsSupExt=1`、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=2`（source Unsupported）、`IsSupExtSrcPinned=1`、`IsSupExtTgt=0`（unpinned）、`IsSupExtTgtPinned=0`。
- **但**：`EnumCofunc=1`、`EnumPaths=1`、`EnumTarget=0`、`EnumTarget1=0xFFFFFFFF`；`SetTimingsPathCount=1`、`set_timings=0`、`commit=0xDEAD`、`ValidateResult=0xDEAD`、`DockSetTargetExternal=0`、`Selected=0`、`LinkTrained=0`；SDC external rc=0 不提交；DisplaySwitch /external 无效；Win+P 注入未弹出（不作结论）。
- **结论**：Wait/relations/child/descriptor/RecModes 已通；OS 已认得 target1 但**不为它枚举/提交**。39.15 的 target1 `HpdAwareness=Interruptible`，OS 可能仍按 HPD/child 指示决定是否纳入可枚举 target；`EnumCofunc` 从未给出 target1（`EnumPaths=1`、`EnumTarget1=0xFFFFFFFF`），也从未进入 validate/commit/SetTimings/SetTarget。需要把 target1 在 dock 在线时声明为 `HpdAwarenessAlwaysConnected`，并用持久 trace 证明 OS 是否**曾经**为 target1 枚举/validate/commit。

### 23.2 build39.16 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.15 基线；保留 Wait 3000ms/50ms/PASSIVE、HPD 无关在线/兜底、DockOpenStage、HPD/EDID 失败不中止、K7 去掉、K1/K2/K8、IsSupExt/shared source0、RotSupport=15、QChildOptimistic 只读、child traces）
- 构建脚本：`F:\switch-woa\build-kmd274.ps1` → `F:\switch-woa\build\kmd-dock-39.16\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.16\kit\tegragpurender\tegragpurender.sys`
  - size **448,928 B**
  - SHA-256 **`006083D4D29661412B0F69FEA2671394344B6CBF3AA0218DE3D339DCCBCD40BE`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.16.patch`（128,885 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v253-dock-build3916.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3916`；canary **3916**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 23.3 改动（39.16 相对 39.15）

**1) `AlwaysConnected` + target1 暴露仅在 dock 在线（`panel.c` / `render_miniport.c`）**

- `query_children`：
  - `dock_ready = TgGpuDockOnline(adapter) || TgGpuDockConnected(adapter)`；
  - `count = (adapter->Dock.Reported && dock_ready) ? 2 : 1`：**dock 在线才报 target1**；离线/掌机 `count=1`，不报 stale target1；
  - `count==2` 时 **`children[1].ChildCapabilities.HpdAwareness = HpdAwarenessAlwaysConnected`**（原来 Interruptible）；内部面板仍 AlwaysConnected；`NotifyReady` 仍只在 count==2 时置位；`QChildRelationsDock/Wake/Calls/Uid1` 保留；
  - `QChildRelationsWake` 条件改为 `count==2 && dock_ready && !ConnectIndicated`。
- `TgGpuDockWaitReady`（39.15 的 3000ms/50ms/PASSIVE 等待）保留；**wrapper 在等待后再次判定**：若 `StartDockWaitResult==2/3` 或 `!TgGpuDockOnline && !TgGpuDockConnected` → **`*children=1`**；`DockChildren`/`KmdCanaryStartChildren` 在等待后写最终值（在线=2、离线/超时=1）。**离线 boot 不报 target1**。
- `QueryChildStatus` 不变：target1 在线（含兜底）→ Connected=1；真正离线 → NOT_READY（39.13 语义）；`TgGpuDockTarget`/UID 保留。
- 兼容显示器休眠（HPD=0）：在线判定仍走 `DpUp/Provider+RailClaimed/BatteryReply` 兜底；`DockConnected=1/Modes=3`，仍报 target1 AlwaysConnected。

**2) 持久化 trace（不被后续内屏调用覆盖）**

- `dock.h` 新增持久字段（Init/Start 清零）：`EnumSawTarget1`、`EnumSawExternal`、`EnumPathsMax`、`EnumCount`、`IsSupExtCount`、`IsSupExtResult1`、`ValidateSeen`、`ValidateResultLast`、`CommitSeen`、`SetTimingsSeen`、`SetTargetSeen`、`ValidateResultLast`。
- 写入位置：
  - `enumerate_modes`：`EnumCount` 每次 +1；`EnumPathsMax` 取历史最大；若路径含 external target1 → `EnumSawTarget1=1`、`EnumSawExternal=1`；每次写 `EnumSawTarget1/EnumSawExternal/EnumPathsMax/EnumCount`；`EnumPaths/EnumTarget1` 保留当前值。
  - `validate_external_modes`：每次 `IsSupExtCount++`；成功时 `IsSupExtResult1=1`；写 `IsSupExtCount/IsSupExtResult1`；`IsSupExt`/`IsSupExtStatus` 保留当前值。
  - `commit_vidpn_impl`：进入写 `CommitSeen=1`；调用 `validate_commit` 后写 `ValidateSeen=1`、`ValidateResultLast=status`；`commit_vidpn` 现有 trace 保留。
  - `set_timings_impl`：进入写 `SetTimingsSeen=1`；`SetTimingsPathCount` 保留。
  - `TgGpuDockSetTarget`：进入写 `SetTargetSeen=1`；`DockSetTarget*` 保留。
- 所有新 trace 入 reset；`KmdBuild=3916`；`KmdCanaryReset=3916`；`KmdCanary*` 3915→3916。
- `IsSupExtSrc=2` 未调整（shared source0 下仍可能报 Unsupported）；`IsSupExtResult1=1` / `IsSupVidPnResult=1` 仍保证；`IsSupExtMask=3`、`IsSupExtTgt=0` 保持。

### 23.4 下个 boot 预期（dock 在线/HPD=1 或 HPD=0 均可）

- 加载：`KmdBuild=3916`；canary 全部 3916；`StartDockWaitResult=0`、`DockChildren=2`、`KmdCanaryStartChildren=2`（在线）；离线/无底座：`StartDockWaitResult=2/3`、`DockChildren=1`、`KmdCanaryStartChildren=1`。
- Relations：`QChildRelationsCount=2`、`QChildRelationsDock=1`、`QChildUid1=1`、`QChildRelationsWake=1`（若 ConnectIndicated 未置位）；`AlwaysConnected` 已用于 target1。
- Child：`QChildStatusCalls=1`、`Early=0`、`TgDock=1`、`Connected=1`、`Return=0`；`ChildIndicated=3`、`Count=3`、`ConnectIndicated=1`。
- 首次枚举/验证/提交：
  - **`EnumCount>=1`**；**`EnumPathsMax=2`**；`EnumPaths=2`；**`EnumTarget1=1`**、`EnumTarget=1`、`EnumTarget0=0`；**`EnumSawTarget1=1`**、**`EnumSawExternal=1`**；
  - `IsSupExtCount>=1`、`IsSupExtResult1=1`、`IsSupExtStatus=0`、`IsSupVidPnResult=1`、`Reason=0`；
  - `SetTimingsSeen=1`、**`SetTimingsPathCount=2`**、`SetTimingsActiveTarget=1`、`set_timings=0`；`DockSetTargetExternal=1`、`DockSetTargetTarget=1`、`DockSetTargetOpenStatus=0`、`DockSetTargetResult=0`、`SetTargetSeen=1`、**`DockSelected=1`**、**`LinkTrained=1`**；
  - 若 OS 走 commit：`CommitSeen=1`、`ValidateSeen=1`、`ValidateResultLast=0`、`commit_vidpn=0`；`ValidatePaths=2`、`ValidateTarget=1`、`ValidateResult=0`。
- **若仍 `EnumPaths=1`**：
  - **`EnumSawTarget1=0`、`EnumSawExternal=0`、`EnumPathsMax=1`、`EnumCount` 有值**：证明 OS 从未为 target1 调用 `EnumCofunc`（不是 KMD 枚举返回 1，而是 OS 根本没给 target1）；`AlwaysConnected` + relations/child/descriptor/RecModes 仍未让 OS 收入可枚举 target。下一步应查 OS 侧呈现/EnumCofunc pivot/CCD/驱动呈现配置，或试延迟 `*children=2`（本版未做）。
  - **`EnumSawTarget1=1` 但 `EnumPaths=1`**：OS 曾给出 target1 但当前枚举路径未含（看 `EnumCount`/`EnumPathsMax`/`EnumTarget1`）。
  - `RelationsDock=0` 但 `StartDockWaitResult=0`：关系时在线状态丢失（看 `DockOnline`/`DockConnected`/`DockModeFallback`）；`RelationsWake=0` 因未 connected。
  - `QChildStatusCalls=0`：OS 未查 target1；`Calls>1` 说明重查；`Early=1` 说明查询时仍离线。
- 离线/掌机：`StartDockWaitResult=2/3`、`DockChildren=1`、`QChildRelationsCount=1`、`QChildUid1=-1`、`QChildRelationsDock=0`、`QChildStatusEarly=1`（若被问）、NOT_READY；target1 不 stale。
- `DockRecFvp` 仍可能 `0xDEAD`；以 `StartDockWaitResult=0`/`DockChildren=2` + `RelationsDock=1` + `EnumSawTarget1=1` + `EnumPathsMax=2` + `EnumTarget1=1` + `SetTimingsPathCount=2` + `DockSetTargetExternal=1` + `DockSelected=1` + `LinkTrained=1` 为准。

### 23.5 边界/未做

- `AlwaysConnected` 仅在 `dock_ready` 时；离线 count=1。**离线 boot 后热插 dock**：OS 可能未为 target1 分配 relations buffer（此前 count=1），后续 QueryChildRelations count=2 可能 BUFFER_TOO_SMALL；本版优先保证“dock 在线 boot / 离线不 stale”，热插重枚举需另评估（等待/NotifyReady/重启显示设备）。
- `IsSupExtSrc=2` 未改；`IsSupResult=1` 保留；`IsSupExtResult1` 用于事后证明 external validate 曾成功。
- 39.8 Notified/discover/notify 两次未引入；39.14 HPD 无关/兜底 720p/1080p/DockOpenStage 保留；39.7 Commit target pinned/SetTimings unpinned fallback、shared source0 尺寸、真 Extend/Duplicate、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.16 未上机；以上为源码/编译验证与预期；**canary=3916，boot 前删除/预建 `KmdCanary*`**。

---

## 24. build39.17：2 sources + 拒绝 Clone + external-only s1→t1 + B1/B2/B15（2026-12-18 17:5x）

### 24.1 OSENUM 审计结论（`notes/os-enum-audit-20261218.md`）

- OS **从未尝试激活 target1**：10 次 Enum 只有 t0；57 次带 t1 的 IsSup 是探测（`IsSupExtTgtPinned=0`），之后无 t1 Enum/SetTimings；KMD validate/commit/SetTimings 没被 t1 走到。
- **只有 1 个 source**：`render_miniport.c:199` 设 `*sources=*children=1`，OS 只有 s0；2-path `{s0→t0, s0→t1}` 是 **Clone**，不是 external-only；KMD 对 Clone 回“支持”是错的（s0 钉 720×1280 竖屏，DC B 只能横屏）。
- `SDC_TOPOLOGY_EXTERNAL`/DisplaySwitch/Win+P rc=0 但请求未到 KMD（CCD/拓扑层，另查 `osenum.ps1`）。
- AlwaysConnected（39.16）与 Interruptible（39.15）失败相同，均非根因；建议固定 2 children + Interruptible，撤 Wait/动态 child 数。
- KMD 缺陷：**B1** `TgGpuDockOnline` 自证（掌机幻影 t1）；**B15** 外屏激活后切回内屏被 NOT_READY 拒绝/Selected 异常；**B2** StartDevice child 数与 QueryRelations 竞态；B3 QueryRelations 前 Indicate；B4 QueryChildStatus NOT_READY；B5 `validate_external_modes` 放行非 dock 源。

### 24.2 build39.17 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.16 基线；保留 39.14 HPD 无关/兜底 720p/1080p/`DockOpenStage`、K1/K2/K8、K7 去掉、`RotSupport=15`、`QChildOptimistic` 只读、child/持久 trace）
- 构建脚本：`F:\switch-woa\build-kmd276.ps1` → `F:\switch-woa\build\kmd-dock-39.17\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.17\kit\tegragpurender\tegragpurender.sys`
  - size **448,928 B**
  - SHA-256 **`F7D1447A5313E55B8290C68E5A5537ABD6E6E28A3EB89AE871C83328850021EC`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.17.patch`（135,157 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v254-dock-build3917.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3917`；canary **3917**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 24.3 改动（39.17 相对 39.16）

**1) 2 sources + 固定 2 children + 撤 Wait / 动态 child（B2/B3/B4）**

- `adapter.c` 基类 `TgGpuDdiStartDevice` 与 `render_miniport.c` wrapper 均输出 **`*sources=2`、`*children=2`**；`SourceCount=2`、`DockChildren=2`、`KmdCanaryStartChildren=2`、`KmdCanaryDdiChildren=2` 恒定；`s0=内屏 t0`、`s1=外屏 t1`。
- **删除 39.15/39.16 的 StartDevice 3000 ms wait** 与动态 `children=2/1`；`StartDockWait*` trace 移除（`TgGpuDockWaitReady` 保留但不再调用）。
- `query_children`：**count 固定 2**；`HpdAwareness=Interruptible`（内部 t0 仍 AlwaysConnected）；`NotifyReady` 仍只在 QueryRelations 置位；`QChildRelationsCount=2/QChildUid1=1/QChildRelationsDock/QChildRelationsWake/QChildRelationsCalls` 保留；`QueryChildRelationsBytes` 应 84；无 BUFFER_TOO_SMALL。
- `query_child_status`：**不再返回 NOT_READY**；dock_target 返回 **SUCCESS + `Connected = TgGpuDockConnected`**（在线含 HPD 无关兜底=1；无底座=0）；`QChildStatusEarly` 仅 trace（1=未连接）；`QChildStatusReturnStatus=0`；`QChildStatusConnected` 写实际值；内部 `Connected=!PanelHidden`。
- `notify()`：**只在 `NotifyReady` 后运行**（删除 `Reported&&ChildReported` 提前门）；**不再对 t0（AlwaysConnected）发 IndicateChildStatus**；只发 target1/t1；Dispatcher 重入/启动前指示消除（B3）。
- `TgGpuDockSetTarget` 增加 `Source` 参数（`DockSetTargetSource` trace）；`set_power`/commit/SetTimings 全部传 source（外部=1、内部=0）。
- 离线/掌机：`DockChildren=2`、`QueryChildRelationsCount=2`、`QChildUid1=1`，但 `QueryChildStatus` → `Success+Connected=0`（Interruptible）；target1 不 stale connected（B1/B2/B4）。

**2) B1：在线只认外部证据（`TgGpuDockOnline`）**

- 新增 `dp_up_fresh(d)`：`d->DpUp` 且 `d->DpTime` 新鲜（≤7 s，与 `request()` 的 7 s 规则一致；来自 switchbattery DpAlt 回调，**不是** KMD 合成的 callback-mode `Flags=3`）。
- `TgGpuDockOnline` 只认：`dp_up_fresh`、`d->DockHpd`（真实 AUX HPD）、`d->Connected`（EDID 已读）；**删除 `Provider&&RailClaimed`（自 claim）与 `BatteryReply Flags=3`（自合成）**。
- 掌机/无底座：DpUp=0、HPD=0、EDID=0 → 不 online；`TgGpuDockModes` 不兜底 3；`QueryChildStatus=0`；无幻影 t1。HPD 低/显示器休眠但 SB DpUp 新鲜 → 仍 online，`DockModes=3` 兜底保留（39.14）。
- `DockModeFallback`、`DockOpenStage`、HPD/EDID 失败不中止、`DockConnected=1/Modes=3`（在线时）全部保留。

**3) 拓扑：拒绝 Clone/Extend；接受 external-only s1→t1（B5）**

- 新增 `classify_topology` + `IsSupTopology`：
  - `0=Internal`（s0→t0）、`1=External`（external-only；s1→t1 或合法 s0→t1）、`2=Extend`（s0→t0+s1→t1）、`3=Clone`（s0→t0+s0→t1）、`4=Invalid`。
- `is_supported`：
  - **Clone**（`s0→t0 + s0→t1`）→ **`IsSupVidPnResult=0`、`IsSupVidPnReason=10`、`IsSupResult=0`、`IsSupReason=10`、`IsSupTopology=3`**（57 次探测应改答不支持）；不再调用 external validate；
  - **Extend**（`s0→t0 + s1→t1`）→ `Reason=11`、`Result=0`、`Topology=2`（硬件只有 1 active，SetTimings 拒绝 >1 active；先 external-only，未实现真 Extend）；
  - **External-only**（单路径 `s1→t1`）→ `IsSupTopology=1`、`validate_external_modes`、`IsSupExtStatus=0`、`IsSupExtSrc` 应为 Unpinned（0）或 dock（3/4），**不再是 Unsupported(2)**；`IsSupResult=1`、`Reason=0`；
  - **Internal-only** → `Topology=0`、内部校验；Invalid → `Reason=12`。
  - 新增 `IsSupResult`/`IsSupReason` 别名（与 `IsSupVidPnResult`/`Reason` 同值）；`IsSupTopology`；`IsSupExtCount`/`IsSupExtResult1` 保留。
- `validate_external_modes`（external-only 单路径）：target 必须非 Unsupported、mask 非 0；`require_pinned` 只要求 target pinned；source 只允许 **Unpinned 或与 target 一致的 dock 模式**；**Native/Unsupported（如 720×1280 竖屏）拒绝**（B5）。
- `enumerate_modes`：
  - Clone/Extend/Invalid → `EnumTopology`、`EnumTarget1` 仅记录、返回 `INVALID_VIDPN_TOPOLOGY`（不枚举 t1 模式）；
  - external-only → `EnumPaths=1`、**`EnumTarget1=external target(1)`**、`EnumTarget0=1`、`EnumTarget=1`、`EnumSrc0=1`、`EnumSrc1=-1`、`EnumSawTarget1=1`、`EnumSawExternal=1`、`EnumPathsMax=1`；source 严格（Unpinned/dock），支持 source1 的 pivot/`add_source`；
  - **`EnumTarget1` 语义改为“外部 target（含 external-only 单路径）”**，不再仅 `paths[1]`；内部-only 仍 -1；
  - `EnumCount/EnumPathsMax/EnumSawTarget1/EnumSawExternal` 持久。
- `validate_commit` / `commit_vidpn_impl`：
  - 新增 `ValidateTopology`；Clone/Extend/Invalid 拒绝；external-only 单路径用 `validate_external_modes(...,!inherited)`、`source_id` 输出、`CommitSeen`/`ValidateSeen`/`ValidateResultLast` 保留；`TgGpuDockSetTarget(...,source)`。
- `set_timings_impl`：
  - 新增 **`SetTimingsSrc0`/`SetTimingsSrc1`**（按 target 映射：external→s1、internal→s0）、`SetTimingsActiveSource`；`SetTimingsActiveTarget=1`（external-only）保留；`TgGpuDockSetTarget` 传 source；`SetTimingsSeen` 保留；
  - external-only（单路径，或 internal↔external 切换两路径：旧 path inactive + t1 active）支持 s1→t1、单 active path、target1 激活。

**4) B15：外屏激活后切回内屏必须成功（`dock.c`）**

- 删除 `TgGpuDockSetTarget` 中 `if(!external&&active&&PanelHidden) return NOT_READY`。
- `SetTarget` 分支重写：
  - **`!external && active`（内屏回切）**：`stop_video` → `Selected=FALSE` → `select_panel` → `TgGpuPanelSetTargetActive(TRUE)` → **`PanelHidden=FALSE`、`PanelRestorePending=FALSE`**；`B15Target0=1`；
  - **external 停用**：`stop_video` 后 **`Selected=FALSE`**（原为 TRUE 的 B15 bug）；
  - 内部停用：select_panel + SetTargetActive(FALSE)；
- `notify()`：`PanelHidden` 只在 `selected && !hidden`（external active）时置位；`hidden&&!selected` 时恢复；不再对 t0 发指示；`B15Selected`/`B15PanelHidden` trace。
- 预期：外屏激活后 `Selected=1/PanelHidden=1`；回切内屏 `B15Target0=1`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`SetTimingsActiveTarget=0`、`DockSetTargetResult=0`；不再 NOT_READY。

### 24.4 下个 boot 判读

- 加载：`KmdBuild=3917`；canary 全部 3917；**`SourceCount=2`**；`DockChildren=2`、`KmdCanaryStartChildren=2`、`KmdCanaryDdiChildren=2`；无 `StartDockWait*`（已撤等待）。
- 固定 children：`QChildRelationsCount=2`、`QChildRelationsBytes=84`、`QChildUid1=1`、**`Interruptible`**（不再 AlwaysConnected）；`QChildStatusCalls`、`QChildStatusEarly`（在线=0、无底座=1）、`QChildStatusConnected`（在线=1、无底座=0）、`QChildStatusReturnStatus=0`；`ChildIndicated=3/ChildIndicateReturn=0/ConnectIndicated=1`；无启动前 Indicate。
- **Clone 探测**（`{s0→t0, s0→t1}`）：`IsSupVidPnPaths=2`、`Src0=0/Src1=0`、`Targets=256`、**`IsSupTopology=3`、`IsSupVidPnReason=10`、`IsSupResult=0`、`IsSupReason=10`**；`IsSupExtCount` 不应因 Clone 增加；**`EnumSawTarget1`** 仍 0（若 OS 不再 Enum Clone）。
- **Extend 探测**（`{s0→t0, s1→t1}`）：`IsSupTopology=2`、`Reason=11`、`Result=0`（硬件不支持双 active）。
- **external-only**（`s1→t1`）：`IsSupVidPnPaths=1`、`Src0=1`、`Target0=1`、`IsSupTopology=1`、**`IsSupResult=1`/`IsSupReason=0`**、`IsSupExtStatus=0`、`IsSupExtMask=3`、`IsSupExtSrc=0/3/4`（**非 2**）、`IsSupExtTgt=0/3/4`、`IsSupExtResult1=1`；`EnumPaths=1`、`EnumSawTarget1=1`、`EnumSawExternal=1`、`EnumPathsMax=1`、**`EnumTarget1=1`、`EnumTarget=1`**、`EnumSrc0=1`。
  - `SetTimings`（osenum V1/V3）：`SetTimingsSrc0=1`、`SetTimingsActiveTarget=1`、`SetTimingsActiveSource=1`、`SetTimingsPathCount=1`（external-only 单路径）或 2（t0 inactive + t1 active）；`DockSetTargetExternal=1`、`DockSetTargetTarget=1`、`DockSetTargetSource=1`、`DockSetTargetMode=2`（或 1）、**`DockSelected=1`、`LinkTrained=1`**、`B15Selected=1`、`B15PanelHidden` 由 notify 置 1。
  - 若 OS 走 commit：`CommitSeen=1`、`ValidateSeen=1`、`ValidateResultLast=0`、`ValidateTopology=1`、`ValidateExternal=1`、`commit_vidpn=0`。
- **B15 回切内屏**（Win+P“仅电脑屏幕”/SDC internal/Clone revert）：`SetTimingsPathCount=2`（t1 inactive + t0 active）或 1；`SetTimingsActiveTarget=0`、`SetTimingsSrc0=0`、`SetTimingsActiveSource=0`；**`DockSetTargetExternal=0`、`DockSetTargetSource=0`、`B15Target0=1`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetResult=0`**；`set_timings=0`；不再 NOT_READY。
- **若仍 `EnumPaths=1`/`EnumSawTarget1=0`**：先看 `IsSupTopology=3/Reason=10`（Clone 已被拒，属预期）；若 OS 已发 external-only s1→t1 而 `EnumSawTarget1` 仍 0，则 `EnumCount`/`EnumPaths` 证明 OS 未给 t1（C.1 CCD/拓扑层；查 `osenum.ps1` dump/validate/apply）；若 `EnumSawTarget1=1` 但 `SetTimingsActiveTarget=0`，看 `DockSetTargetSource`/`B15*`/`DockSetTargetResult`。
- **若 `QueryChildStatusConnected=0` 但 `DockOnline=1`**：看 `DpUp` 新鲜度（7s）/`DockHpd`/`Connected`；B1 下 DpUp 粘滞（SB B8）可能短暂幻影，但不再由 KMD 自证。
- `DockRecFvp` 仍可能 `0xDEAD`；以 `SourceCount=2` + `QueryChildRelationsCount=2` + Clone `IsSupResult=0/Reason=10` + external-only `IsSupResult=1/EnumTarget1=1/SetTimingsActiveTarget=1/DockSetTargetExternal=1/DockSelected=1/LinkTrained=1` + B15 `B15Target0=1/Selected=0/PanelHidden=0` 为准。

### 24.5 边界/未做

- **Extend 未实现**：`s0→t0 + s1→t1` 被拒绝（Reason=11）；硬件/SetTimings 仅 1 active；先保证 external-only（s1→t1）与 B15 回切。真 Extend 需双 active 输出，本版不做。
- **source1 外屏**：按任务书实现；审计报告曾建议不要 source1（等 C.1 证据），但本版按维护者要求给出 s1→t1 并拒绝 Clone；`s0→t1` 单路径仅在 source0 为 Unpinned/dock 模式时接受。
- **B1 残留**：SB 的 DpUp 在 PD 退避期间可能粘滞（审计 B8，SB 侧修）；B1 去掉了 KMD 自证，但外部 DpUp 仍可能短暂偏真；HPD/EDID 可纠正。
- 39.8 `Notified`/`discover`/`notify` 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.17 未上机；以上为源码/编译验证与预期；**canary=3917，boot 前删除/预建 `KmdCanary*`**。

---

## 25. build39.18：per-source visibility + flip trace（背光亮黑屏修复，2026-12-18 18:0x）

### 25.1 39.17 上机结果与 smoking gun

- **OS 已真正激活 external-only**：`SetDisplayConfig variant=3 flags=0x4A0 rc=0 OK`（V1 path-only 曾 `DockLinkFailures=1`，V3 显式 1280×720 成功）；`DockSetTargetExternal=1`、`DockSetTargetSource=1`、`DockSetTargetTarget=1`、`DockSetTargetMode=1`、`Result=0`、`DockSelected=1`、`DockLinkTrained=1`、`LinkFailures=1`、`B15Selected=1`、`B15Target0=0`；`SetTimingsActiveTarget=1`、`SetTimingsActiveSource=1`、`SetTimingsPathCount=2`、`IsSupTopology=1/IsSupResult=1`、`EnumTarget1=1`、`EnumSawTarget1=1`。
- QDC：target1 **active 1280×720**，Win32 分辨率 1280×720；**显示器背光亮、无画面**。
- **`source_visibility=0`**（trace 最后值）。
- 代码：`source_visibility_impl` 只校验 source 0/1 后调 `TgGpuDockSetVisibility(context, args->Visible)`，**不区分 source**；`TgGpuDockSetVisibility` 在 `Dock.Selected` 时写全局 `Panel.SourceVisible`；`flip_action` 用 `x->Flip.Visible && Panel.SourceVisible`；`flip()` 用全局 `Dock.Selected`。
- **推断**：external-only 后 OS 调 `SetVidPnSourceVisibility(source0, FALSE)`（可能还 source1 TRUE），KMD 用 source0 FALSE 把全局 `Panel.SourceVisible` 清零 → 外屏所有 flip 的 Visible 被 AND 成 false → 黑屏（背光/链路正常；DP 时序仍在送）。

### 25.2 build39.18 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.17 基线；保留 2 sources/固定 2 children/Interruptible/Clone 拒绝/external-only s1→t1/B1/B2/B3/B4/B15/无等待/39.14 HPD 无关兜底）
- 构建脚本：`F:\switch-woa\build-kmd278.ps1` → `F:\switch-woa\build\kmd-dock-39.18\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.18\kit\tegragpurender\tegragpurender.sys`
  - size **450,464 B**
  - SHA-256 **`D1E36585A5936A1C8994D0F4E5ADB6C7F650DE33DA85BDFD773BB01AA10892B1`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.18.patch`（145,107 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v255-dock-build3918.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3918`；canary **3918**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 25.3 改动（39.18 相对 39.17）

**1) per-source visibility（核心）**

- `dock.h`/`dock.c` 新增状态：
  - `VisSource0`、`VisSource1`（最近各 source 的可见性；Init/Start 默认 TRUE）；
  - `ActiveSource`（当前激活的 source：external s1→1，internal s0→0；由 `TgGpuDockSetTarget(...,Source)` 设置）；
  - `DockFlipCalls`。
- `source_visibility_impl`：**把 `args->VidPnSourceId` 传给 `TgGpuDockSetVisibility(a, source, visible)`**。
- `TgGpuDockSetVisibility(a, source, visible)`：
  - 记录 `VisSource`/`VisVisible`，更新 `VisSource0/1`；
  - `active_src = Selected ? ActiveSource : 0`；**`applied = (source == active_src)`**；
  - **非 active source 的可见性被忽略**（`VisApplied=0`，直接返回 Success，不写 `Panel.SourceVisible`、不重排队 flip）；
  - active source：`effective = (active_src==1) ? VisSource1 : VisSource0`；写 `Panel.SourceVisible=effective`；external 时用 `visibility` + `TgGpuDockFlip` **重新应用当前 displayed flip**（source0 FALSE→source1 TRUE 时外屏恢复可见）；internal 时用 `TgGpuPanelSetVisibility`；
  - trace：`VisSource`、`VisVisible`、`VisApplied`、`VisSource0`、`VisSource1`、`DockActiveSource`、`DockSourceVisible`、`PanelSourceVisible`。
- `TgGpuDockSetTarget`：
  - external active：`ActiveSource=source`；`Panel.SourceVisible = source==1 ? VisSource1 : VisSource0`；
  - internal active / external 停用 / internal 停用：`ActiveSource=0`，`Panel.SourceVisible=VisSource0`；
  - `done` 写 `DockActiveSource`、`DockSourceVisible`、`PanelSourceVisible`；`B15*` 保留。
- `flip_action`：
  - `active_src = Selected ? ActiveSource : 0`；**`source_visible = active_src==1 ? VisSource1 : VisSource0`**；
  - `x->Flip.Visible = x->Flip.Visible && source_visible`；不再用全局 `Panel.SourceVisible` 作为唯一判据（全局仍同步 active source，供内屏 `program_flip`/`PanelTargetActive` 使用）；
  - trace：`DockFlipVisibleIn`、`DockFlipVisibleOut`、`DockFlipSource`、`DockFlipLastResult`。
- **内部 active 时 source0 生效、source1 忽略；external s1 active 时 source0 FALSE 被忽略、source1 生效；B15 回内屏后 source0 生效、source1 忽略**。

**2) flip 校验与 trace（证明 Storage 是否拒）**

- `panel_scanout.c flip()` external 分支：
  - 新增 `DockFlipAddr`、`DockFlipVisibleIn`、`DockFlipStorageW/H/Pitch`、`DockFlipModeW/H`、`DockFlipSource`、`DockFlipReject`；
  - 若 `scanout.Address && (!mode || Rotation!=IDENTITY || Storage.rotation!=IDENTITY || Storage.width!=mode->width || Storage.height!=mode->height || Storage.pitch!=mode->width*4)` → `DockFlipReject=1`、`DockFlipLastResult=NOT_READY`，返回；否则 `DockFlipReject=0`；
  - 通过后 `TgGpuDockFlip`。
- `TgGpuDockFlip`：`DockFlipCalls` 每次 +1；`DockFlipAddr`、`DockFlipVisibleIn`、`DockFlipSource`；`flip_action` 写 `DockFlipVisibleOut`/`DockFlipLastResult`。
- 新增 trace 全部入 reset；`KmdBuild=3918`；`KmdCanaryReset=3918`；`KmdCanary*` 3917→3918。

**3) 保留**

- 39.17 全部：2 sources/固定 2 children/Interruptible/Clone 拒绝/Extend 拒绝/external-only s1→t1/B1 online 外部证据/B2/B3/B4/B15/无 StartDevice 等待/`QChildOptimistic` 只读/`RotSupport=15`/K1/K2/K8/39.14 HPD 无关兜底 720p/1080p/`DockModeFallback`/`DockOpenStage`。

### 25.4 下个 boot 判读（重点：VisSource/VisApplied/DockSourceVisible/DockFlip*）

- 加载：`KmdBuild=3918`；canary 全部 3918；`SourceCount=2`、`DockChildren=2`、`QChildRelationsCount=2`、`Interruptible`。
- external-only 激活：`IsSupTopology=1/IsSupResult=1`、`EnumTarget1=1`、`SetTimingsPathCount=2`、`SetTimingsActiveTarget=1`、`SetTimingsActiveSource=1`、`DockSetTargetExternal=1`、`DockSetTargetSource=1`、`DockSetTargetMode=1`、`DockSetTargetResult=0`、`DockSelected=1`、`LinkTrained=1`、`B15Selected=1`。
- **OS 发 source0 FALSE（external s1 active）**：`VisSource=0`、`VisVisible=0`、`VisSource0=0`、`DockActiveSource=1`、**`VisApplied=0`**、`DockSourceVisible=1`、`PanelSourceVisible=1`（应保持）；不应黑屏。
- **OS 发 source1 TRUE**：`VisSource=1`、`VisVisible=1`、`VisSource1=1`、`DockActiveSource=1`、**`VisApplied=1`**、`DockSourceVisible=1`、`PanelSourceVisible=1`；若此前 source1 为 0，会重新应用当前 displayed flip（`DockFlipCalls` 增加、`DockFlipVisibleOut=1`）。
- **flip 校验**（V3 1280×720）：`DockFlipStorageW=1280`、`DockFlipStorageH=720`、`DockFlipStoragePitch=5120`；`DockFlipModeW=1280`、`DockFlipModeH=720`；**`DockFlipReject=0`**；`DockFlipAddr` 为有效地址；`DockFlipSource=1`；`DockFlipVisibleIn=1`；**`DockFlipVisibleOut=1`**；`DockFlipLastResult=0`；`DockFlipCalls` 递增。
  - 若 `DockFlipReject=1`：对照 `StorageW/H/Pitch` 与 `ModeW/H`（V3 应为 1280×720/5120 vs 1280×720）；若 `Storage.rotation`/`scanout.Rotation` 非 IDENTITY 也会 reject（本 trace 未单独列 rotation，可结合代码/后续加）。
- **成功判据**：TV 出 1280×720 桌面；`DockSelected=1/LinkTrained=1` 不变；`VisApplied` 对 active source=1、对 inactive source=0；`DockFlipVisibleOut=1`、`DockFlipReject=0`。
- **B15 回内屏**：`SetTimingsActiveTarget=0/Src0=0/ActiveSource=0`；`DockSetTargetExternal=0/DockSetTargetSource=0`、`B15Target0=1`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetResult=0`；之后 `VisSource=0` 的 FALSE/TRUE 才生效（`DockActiveSource=0`、`VisApplied=1`），source1 被忽略；内屏正常。
- 若仍黑屏但 `DockFlipReject=0/DockFlipVisibleOut=1`：看 `DockFlipStorage*`/`DockFlipMode*`、`DockFlipAddr`、`DockFlipSource`、`DockFlipLastResult`；再看 `DockSourceVisible`/`PanelSourceVisible` 是否在 OS 的 source1 TRUE 后恢复为 1；若 `DockFlipVisibleOut` 仍 0，检查 `VisSource1`/`ActiveSource`/`source_visibility` 顺序。
- 若 `VisApplied=1` 但 source0 FALSE 仍把外屏清 0：检查 `DockActiveSource` 是否为 1（external s1）；若 `DockSetTargetSource=1` 但 `ActiveSource` 不是 1，说明 SetTarget 分支未走到（看 `DockSetTargetResult`/`Selected`）。
- `DockRecFvp` 仍可能 `0xDEAD`；以 `DockSelected=1/LinkTrained=1` + `DockFlipVisibleOut=1/DockFlipReject=0` + TV 画面为准。

### 25.5 边界/未做

- per-source visibility 只覆盖 source0/source1 两个 source；外部 active source 由 `Dock.ActiveSource`（SetTarget source）决定，s1→t1 时为 1，s0→t1 时为 0。切换瞬间若 OS 先发旧 source TRUE/FALSE：非 active 被忽略；active 到达后重新应用。
- `flip_action` 的 `DockFlipVisibleOut` 在 `Confirm`/pending/空地址早退路径也有写；`DockFlipLastResult` 是最后一次 flip_action 结果；`DockFlipCalls` 是 `TgGpuDockFlip` 调用次数（`flip()` 被 storage 拒绝时不计入 `DockFlipCalls`，但 `DockFlipReject=1`/`DockFlipLastResult=NOT_READY` 会写）。
- 39.17 的 Extend 未实现（Reason=11）；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8，SB 侧）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.18 未上机；以上为源码/编译验证与预期；**canary=3918，boot 前删除/预建 `KmdCanary*`**。

---

## 26. build39.19：只跟踪 active source 可见性 + active 切换重置 TRUE（39.18 黑屏修复，2026-12-18 18:1x）

### 26.1 39.18 上机结果（BootId=99）

- 显示器断电重启后 V3 成功：`SetDisplayConfig variant=3 flags=0x4A0 rc=0`；`ActiveTarget=1`、`ActiveSource=1`、`DockSetTargetExternal=1`、`DockSetTargetSource=1`、`DockSetTargetMode=1`、`Result=0`、`DockSelected=1`、`LinkTrained=1`、`B15Target0=0`；`DockLinkFailures=2` 是显示器黑屏/链路状态导致的旧失败，重启后恢复。
- **但**：`VisSource=0`、`VisVisible=0`、**`VisApplied=1`**、`VisSource0=0`、**`VisSource1=0`**、`DockActiveSource=1`、**`DockSourceVisible=0`、`PanelSourceVisible=0`**、`FlipCalls=0xDEAD`、`FlipReject=0xDEAD`；TV 黑。
- 根因（与维护者判断一致）：
  - 39.18 `TgGpuDockSetVisibility` **不管 source 是否 active 都写 `VisSource0/VisSource1`**；内屏 active 时 OS 发的 `source1=FALSE` 被存成 `VisSource1=0`；切到 external s1 后 OS 没再发 source1 TRUE。
  - `TgGpuDockSetTarget` external 分支只把 `Panel.SourceVisible=(source==1?VisSource1:VisSource0)`，直接变成 0；`flip_action` 用 `source_visible=VisSource1` → 0；DWM 看 source1 invisible，可能不 present（`DockFlipCalls=0xDEAD`）。
  - 内屏 active 时 OS 也发过 `source0=FALSE`（`VisSource0=0`）；切回内屏时同样会黑。

### 26.2 build39.19 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.18 基线；保留 per-source 框架、`Vis*`/`DockFlip*` trace、B15、2 sources/Clone 拒绝/Interruptible/无等待/`DockLinkFailures` 重试/39.14 HPD 无关兜底）
- 构建脚本：`F:\switch-woa\build-kmd280.ps1` → `F:\switch-woa\build\kmd-dock-39.19\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.19\kit\tegragpurender\tegragpurender.sys`
  - size **450,976 B**
  - SHA-256 **`6CFE092CEBF9D1ECDE1EF13FD6877585F86CFAE21BEE8F0710234BF073988BFF`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.19.patch`（146,620 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v256-dock-build3919.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3919`；canary **3919**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 26.3 改动（39.19 相对 39.18）

**`dock.c TgGpuDockSetVisibility(a, source, visible)`**

- 先算 `active_src = Selected ? ActiveSource : 0`、`applied = (source == active_src)`；先写 `VisSource`/`VisVisible`/`VisActiveSource`。
- **非 active source：完全不记录**：
  - `VisIgnoredSource = source`、`VisSource0/1` 保持旧值、`VisApplied=0`、`DockSourceVisible/PanelSourceVisible` 保持；
  - 直接返回 Success；**不写 `VisSource0/VisSource1`、不写 `Panel.SourceVisible`、不重排 flip**。
  - 即：internal active 时 OS 发 source1 FALSE/TRUE 被忽略（`VisSource1` 保持 TRUE，不再被污染）；external s1 active 时 source0 FALSE 被忽略（`VisSource0` 保持之前的值或 TRUE，不影响外屏）。
- **active source**：只更新该 source 的 `VisSource0/1`；`VisIgnoredSource=-1`、`VisApplied=1`、`effective=visible`；写 `Panel.SourceVisible=effective`；external 时 `visibility` + `TgGpuDockFlip` 重新应用当前 displayed flip（source1 TRUE 后外屏可见）；internal 时 `TgGpuPanelSetVisibility`；trace 保留。
- 新增 trace：`VisReset`、`VisIgnoredSource`、`VisActiveSource`（`VisActiveSource` 与 `DockActiveSource` 同值）。

**`dock.c TgGpuDockSetTarget`（active source 切换时重置新 active source 可见性为 TRUE）**

- **internal active**（B15 回内屏 / t0 激活）：`ActiveSource=0`、**`VisSource0=TRUE`**、**`Panel.SourceVisible=TRUE`**、`VisReset=1`；`B15Target0=1`。
- **external active**（s1→t1 或 s0→t1）：`ActiveSource=source`、**`VisSource1=TRUE`（source==1）或 `VisSource0=TRUE`（source==0）**、**`Panel.SourceVisible=TRUE`**、`VisReset=1`；旧的 source1=FALSE 不再污染外屏。
- **external 停用 / internal 停用**：`ActiveSource=0`、**`VisSource0=TRUE`**、**`Panel.SourceVisible=TRUE`**、`VisReset=1`。
- `done` 写 `DockActiveSource`、`VisSource0/1`、`DockSourceVisible`、`PanelSourceVisible`、`B15*`、`DockSetTargetResult`。
- **OS 在新 active 状态下再发 FALSE 仍能关掉**（active 后调用正常写入）；切换前对旧/新 source 的非 active 调用被忽略，切换时重置 TRUE，不阻塞后续 FALSE。
- `flip_action`/`DockFlipCalls`/`DockFlipVisibleOut`/`DockFlipReject`/`DockFlipStorage*`/`DockFlipMode*`/`DockFlipLastResult` 39.18 逻辑保留；`KmdBuild=3919`；`KmdCanaryReset=3919`；`KmdCanary*` 3918→3919。

### 26.4 下个 boot 判读（external 后成功判据）

- 加载：`KmdBuild=3919`；canary 全部 3919；`SourceCount=2`、`DockChildren=2`、`QChildRelationsCount=2`、`Interruptible`。
- external-only 激活：`SetTimingsActiveTarget=1/ActiveSource=1`、`DockSetTargetExternal=1/Source=1/Mode=1/Result=0`、`DockSelected=1`、`LinkTrained=1`、`B15Target0=0`。
- **切换重置**：`VisReset=1`；`VisSource1=1`（新 active source 被重置 TRUE）；`DockActiveSource=1`；**`DockSourceVisible=1`、`PanelSourceVisible=1`**。
- OS 再发 **source0 FALSE**（external s1 active）：`VisSource=0`、`VisVisible=0`、`VisActiveSource=1`、**`VisIgnoredSource=0`**、**`VisApplied=0`**、`VisSource0`（保持，不再写）与 `VisSource1=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`；**不黑屏**。
- OS 发 **source1 TRUE**（external active）：`VisSource=1`、`VisVisible=1`、`VisActiveSource=1`、**`VisIgnoredSource=-1`**、**`VisApplied=1`**、`VisSource1=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`；重排 displayed flip。
- **flip 首帧**：`DockFlipCalls` 应 **>0**（不再 0xDEAD/0）；`DockFlipStorageW/H/Pitch=1280/720/5120`；`DockFlipModeW/H=1280/720`；`DockFlipReject=0`；`DockFlipVisibleIn=1`；**`DockFlipVisibleOut=1`**；`DockFlipAddr` 有效；`DockFlipSource=1`；`DockFlipLastResult=0`。
- **成功判据**：TV 出 1280×720 桌面；`DockSelected=1/LinkTrained=1` 不变；`VisSource1=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`、`DockFlipCalls>0`、`DockFlipReject=0`、`DockFlipVisibleOut=1`。
- **B15 回内屏**：`B15Target0=1`、`VisReset=1`、`VisSource0=1`、`Panel.SourceVisible=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；之后 source0 FALSE 才生效（`VisIgnoredSource=-1`、`VisApplied=1`），source1 被忽略（`VisIgnoredSource=1`、`VisApplied=0`）；内屏正常。
- **internal 期间 source1 FALSE**：`VisSource=1`、`VisActiveSource=0`、**`VisIgnoredSource=1`**、`VisApplied=0`、`VisSource1` 保持 **1**（不再被写 0）；之后切 external 直接 `VisSource1=1`/`PanelSourceVisible=1`。
- 若 `DockFlipCalls` 仍 0：看 `DockSourceVisible/PanelSourceVisible` 是否 1、`VisApplied` 是否对 source1 为 1、`VisSource1` 是否 1；再看 DWM/OS 是否 present（KMD 侧 `DockFlipVisibleIn` 无调用）。
- 若 `VisApplied=0` 但 source 应为 active：看 `DockActiveSource`/`VisActiveSource` 与 `DockSetTargetSource` 是否一致（external s1 应为 1）。
- 若 `DockFlipReject=1`：对照 `DockFlipStorageW/H/Pitch`（应 1280/720/5120）与 `DockFlipModeW/H`（1280/720）；`scanout.Storage.rotation` 非 identity 也会 reject。
- `DockLinkFailures` 在显示器断电/重启时可能先增后恢复（39.18 现场 LinkFailures=2），不是 39.19 回归；等显示器重启后 V3 成功即可。
- `DockRecFvp` 仍可能 `0xDEAD`；以 TV 画面 + `DockSelected=1/LinkTrained=1` + `DockFlipVisibleOut=1/DockFlipReject=0` 为准。

### 26.5 边界/未做

- 只跟踪 active source 的可见性：非 active source 的调用完全忽略（不记录、不重排）；active source 切换时新 active source 强制 TRUE（`VisReset=1`）；之后 OS 的 FALSE 仍正常生效。
- `VisReset` 为最近一次 active source 切换（SetTarget 内写 1；`SetVisibility` 不覆盖，便于事后确认发生过 reset）；`VisIgnoredSource` 为最近一次 SetVisibility 是否被忽略（-1=应用）。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8，SB 侧）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.19 未上机；以上为源码/编译验证与预期；**canary=3919，boot 前删除/预建 `KmdCanary*`**。

---

## 27. build39.20：DISPATCH 下 TgGpuDockFlip 不再 INVALID + flip 全路径 trace（2026-12-18 18:2x）

### 27.1 39.19 上机结果（BootId 新，V3 成功）

- `ActiveTarget=1`、`ActiveSource=1`、`DockSetTargetExternal=1/Source=1/Mode=1/Result=0`、`DockSelected=1`、`LinkTrained=1`、`B15Target0=0`。
- `VisReset=1`、`VisSource1=1`、`DockActiveSource=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`、`VisSource=0/VisVisible=1/VisApplied=0/VisIgnored=0`（source0 FALSE 被忽略，正确）；`DockFlipCalls=1`、`DockFlipAddr=3911188480`、`DockFlipVisIn=1`、`DockFlipSource=1`、`FlipReject=0`、`DockFlipStorage=1280x720/5120`、`DockFlipMode=1280x720`；**但 `DockFlipVisibleOut=0xDEAD`、`DockFlipLastResult=0xDEAD`**。
- `flip_action` 所有 early-return 都写 `DockFlipVisibleOut/LastResult`；两者仍 0xDEAD ⇒ **`flip_action` 根本没被调用**。`TgGpuDockFlip` 在 `DockFlipCalls++`/Addr/VisibleIn/Source 之后、`TgGpuPanelSynchronize` 之前只有一个直接返回：`if(wait&&KeGetCurrentIrql()!=PASSIVE_LEVEL)return STATUS_INVALID_PARAMETER;`。`panel_scanout.c` 在 DWM 首次 present 于 **DISPATCH** 且 `Immediate/mode_change` 时传 `wait=TRUE` → INVALID_PARAMETER，第一次 flip 被拒，之后未再 present（FlipCalls 停在 1）。另一可能：`TgGpuPanelSynchronize` 在 DISPATCH 失败导致 callback 未跑。

### 27.2 build39.20 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.19 基线；保留 active-source-only visibility、切换 reset TRUE、Vis*/B15/DockFlip* trace、Storage 校验、2 sources/Clone 拒绝/Interruptible/无等待/link 重试）
- 构建脚本：`F:\switch-woa\build-kmd282.ps1` → `F:\switch-woa\build\kmd-dock-39.20\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.20\kit\tegragpurender\tegragpurender.sys`
  - size **452,000 B**
  - SHA-256 **`7636959FA0EBBCF4B00BB3F7B9E8E977AD6558E80CC6156D83D16B32ADA52F97`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.20.patch`（151,359 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v257-dock-build3920.log`
- 10 个源文件同步 `publish` 快照；`KmdBuild=3920`；canary **3920**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 27.3 改动（39.20 相对 39.19）

**`dock.c TgGpuDockFlip`（核心：DISPATCH/IRQL 处理）**

- 入口记录：`DockFlipCalls`、`DockFlipIrql`、`DockFlipWait`（请求值）、`DockFlipPhase=0`、`DockFlipAddr`、`DockFlipVisibleIn`、`DockFlipSource`。
- `flip==NULL`：写 `DockFlipVisibleOut=0`、`DockFlipLastResult=INVALID_PARAMETER`、`DockFlipPhase=2`，返回。
- **`irql > DISPATCH_LEVEL`：inline 执行 `flip_action` 并返回 `x.Status`**（不再返回 INVALID；`DockFlipWait=0`、`DockFlipPhase=2`）。
- **`wait && irql != PASSIVE`（即 DISPATCH）：不再 INVALID；`wait=FALSE`（降级）**，`DockFlipWait=0`。
- **非等待路径**：`TgGpuPanelSynchronize(a,flip_action,&x)` 一次；写 `DockFlipSyncStatus`；
  - 若 `sync!=SUCCESS` 且 `irql==DISPATCH`：`DockFlipSyncFallback=1` 并**直接执行 `flip_action`**（`flip_action` 只做 DP video queue/状态更新，可在 DISPATCH）；仍失败才写 `VisibleOut=0`/`LastResult`/`Phase=2`；
  - 成功写 `DockFlipVisibleOut=x.Flip.Visible`、`DockFlipLastResult=x.Status`、`DockFlipPhase=1`，返回 `x.Status`。
- **等待路径（PASSIVE）**：保留 500 ms 轮询；每次 `TgGpuPanelSynchronize` 写 `DockFlipSyncStatus`；`Confirm`/无地址/错误/超时**所有 return 前都写** `DockFlipVisibleOut`/`DockFlipLastResult`/`DockFlipPhase`；超时写 `LastResult=STATUS_IO_TIMEOUT`。
- `flip_action` 现有的 `DockFlipVisibleIn/Out`、`DockFlipSource`、`DockFlipLastResult` 保留；`DockFlipVisibleOut` 在所有路径由 `TgGpuDockFlip` 或 `flip_action` 写。

**`panel_scanout.c flip()` external 分支**

- `wait` 改为 `(KeGetCurrentIrql()==PASSIVE_LEVEL) && (mode_change||scanout.Immediate)`；DISPATCH 下直接传 `wait=FALSE`（双保险，与 `TgGpuDockFlip` 降级一致）。
- Storage/Mode/Addr/Source/Reject/VisibleIn trace 保留。

**`trace_compat.c`**：新增 `DockFlipIrql`、`DockFlipWait`、`DockFlipPhase`、`DockFlipSyncStatus`、`DockFlipSyncFallback`；`KmdBuild=3920`；`KmdCanaryReset=3920`；`KmdCanary*` 3919→3920。

### 27.4 下个 boot 判读

- 加载：`KmdBuild=3920`；canary 全部 3920。
- external 激活：`DockSetTargetExternal=1/Source=1/Mode=1/Result=0`、`DockSelected=1`、`LinkTrained=1`、`B15Target0=0`、`VisReset=1`、`VisSource1=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`。
- DWM 首次 flip：`DockFlipCalls` 递增（>1 若后续继续 present）；**`DockFlipIrql`** = 0（PASSIVE）/2（DISPATCH）/1（APC，少见）；**`DockFlipWait`** = 0（DISPATCH 或非 Immediate）/1（PASSIVE+Immediate/mode_change）；`DockFlipPhase=1`（已同步/已排队）或 2（早退，看 Last）；`DockFlipSyncStatus=0`；若 `DockFlipSyncFallback=1` 说明 DISPATCH 同步失败已改直接 `flip_action`。
- **成功判据**：`DockFlipVisibleOut=1`、`DockFlipLastResult=0`、`DockFlipReject=0`、`DockFlipStorageW/H/Pitch=1280/720/5120`、`DockFlipModeW/H=1280/720`；TV 出 1280×720 桌面；`DockSelected=1/LinkTrained=1` 不变；`DockFlipCalls` 持续增长。
- 若 `DockFlipCalls` 仍停在 1/很小且 `DockFlipVisibleOut=1/LastResult=0`：KMD 已接受首次 flip，后续看 DWM/OS 是否继续 present（非 KMD 拒绝）。
- 若 `DockFlipVisibleOut=0`/`LastResult!=0`：看 `DockFlipPhase`、`DockFlipSyncStatus`、`DockFlipSyncFallback`、`DockFlipVisibleIn`、`DockFlipAddr`、`DockFlipStorage*/Mode*`；`LastResult=0xC00000B5`(NOT_READY)/`0xC000000D`(INVALID)/`0xC00000B0`(IO_TIMEOUT) 对应同步失败/参数/超时。
- 若 `DockFlipIrql=2`（DISPATCH）且 `DockFlipWait=0`、`DockFlipSyncStatus=0`、`DockFlipPhase=1`、`VisibleOut=1`：39.19 的 INVALID 已消除；仍黑看 Storage/Mode 或 DP video 层。
- **B15 回内屏**：仍按 39.19/39.17 判读（`B15Target0=1`、`VisSource0=1`、`VisReset=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`）；后续 source0 FALSE 生效、source1 忽略。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复（39.18 现场=2），不是 39.20 回归。
- `DockRecFvp` 仍可能 `0xDEAD`；以 TV 画面 + `DockFlipVisibleOut=1/DockFlipLastResult=0/DockFlipReject=0` + `DockFlipCalls` 增长为准。

### 27.5 边界/未做

- `DockFlipWait` 记录最终值（DISPATCH 降级后为 0；初始请求值在降级前已写但同名被覆盖；`DockFlipIrql=2` 可判断是 DISPATCH）；`DockFlipPhase` 0=入口、1=已同步/已排队、2=早退；`DockFlipSyncFallback=1` 仅当 DISPATCH 同步失败改直接执行。
- 39.19 的 active-source-only visibility/切换 reset TRUE 保留；39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB DpUp 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.20 未上机；以上为源码/编译验证与预期；**canary=3920，boot 前删除/预建 `KmdCanary*`**。

---

## 28. build39.21：DDI/DP-video 全链路 trace + MPO source1/fallback/PlaneCount=0 修复（2026-12-18 18:3x）

### 28.1 39.20 上机结果（V3 成功，显示器开着）

- `ActiveTarget=1`、`ActiveSource=1`、`DockSetTargetExternal=1/Source=1/Mode=1/Result=0`、`DockSelected=1`、`LinkTrained=1`、`B15Target0=0`。
- `VisReset=1`、`VisSource1=1`、`DockActiveSource=1`、`DockSourceVisible=1`、`PanelSourceVisible=1`；`VisSource=0/VisVisible=1/VisApplied=0/VisIgnored=0`（source0 false 被忽略，正确）。
- DWM 首次 flip：`DockFlipCalls=1`、`DockFlipIrql=0`、`DockFlipWait=1`、`DockFlipPhase=1`、`DockFlipSyncStatus=0`、`DockFlipReject=0`、`DockFlipVisibleIn=1`、`DockFlipVisibleOut=1`、`DockFlipLastResult=0`、`DockFlipAddr=3911188480 (0xE91A0C00)`、`DockFlipStorage=1280x720/5120`、`DockFlipMode=1280x720`、`DockFlipSource=1`。
- **但** TV 黑（背光亮）；`DockDpCbCount=613`、`DockDpCbLastUp=1`、`DockDpCbAgeMs=281`（SB 回调在跑）；Win32 分辨率 1280×720；session 1 桌面截图完整（`shot-ext.png`）；jiggle/notepad/重启 DWM 后 `DockFlipCalls` 仍=1。
- **关键更正**：`DxgkDdiPresent` **并非没有实现**——`panel_scanout.c` 注册里没有，但 `submit_ddi.c:155` 的 `TgGpuRegisterDisplaySubmissionDdis` 注册了 `d->DxgkDdiPresent=TgGpuDdiPresent`；实现在 `present.c`。`TgGpuDdiPresent` 对 `Flip` 标志 + 无 `pDmaBuffer` 的 MMIO flip 直接返回 `STATUS_SUCCESS`（注释：Panel DDIs perform the scheduled MMIO flip）；普通 Blt 走 shadow/窗口 copy。39.20 现场 `DockFlipCalls=1` 可能来自 `TgGpuDockSetVisibility` 的 reapply（`FlipOrigin=3`）或 `set_primary`/`set_primary_mpo`（1/2），需要 `FlipOrigin`/DDI trace 区分。

### 28.2 build39.21 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.20 基线；保留 IRQL 降级、active-source visibility、B15、2 sources/Clone 拒绝、link 重试）
- 构建脚本：`F:\switch-woa\build-kmd284.ps1` → `F:\switch-woa\build\kmd-dock-39.21\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.21\kit\tegragpurender\tegragpurender.sys`
  - size **454,560 B**
  - SHA-256 **`B40D30C703F2095CD133C02EA6C5F2CE78A185F511C8FF3D8E80C99113E2CDA7`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.21.patch`（169,408 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v258-dock-build3921.log`
- 11 个源文件（含 `present.c`）同步 `publish` 快照；`KmdBuild=3921`；canary **3921**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 28.3 改动（39.21 相对 39.20）

**1) DDI 入口/结果/路径 trace（每次调用计数）**

- `set_primary`：`PrimCalls`（+1）、`PrimSource`、`PrimModeChange`、`PrimHasAlloc`、`PrimAddr`、`PrimResult`（所有 return 前写）；`FlipOrigin=1`。
- `set_primary_mpo`：`MpoCalls`（+1）、`MpoSource`、`MpoPlaneCount`、`MpoEnabled`、`MpoAddr`、`MpoResult`（所有 return 前写）；`FlipOrigin=2`；新增 `MpoNativeReject`、`MpoFallback`。
- `check_mpo`：`CheckMpoCalls`、`CheckMpoPlaneCount`、`CheckMpoSource`、`CheckMpoSupported`、`CheckMpoResult`；**允许 source0/source1**（原 `!plane->VidPnSourceId` 拒绝所有 source1 MPO 探测）。
- `get_mpo_caps`：`MpoCapsCalls`、`MpoCapsSource`。
- `present.c TgGpuDdiPresent`：`PresentCalls`（+1）、`PresentFlags`、`PresentDma`、`PresentFlip`、`PresentResult`（flip 路径）；**注册已存在**（`submit_ddi.c`），不再“未实现”。
- `flip()`：`FlipEnterCalls`（+1）、`FlipRejectReason`（0=ok,1=无 mode,2=rotation,3=storage rot,4=w/h,5=pitch）；`DockFlipReject`/`DockFlipLastResult` 保留。
- `TgGpuDockFlip`：`FlipToDockCalls`（+1）、`FlipOrigin`（1=set_primary,2=set_primary_mpo,3=visibility reapply,0=other）；`DockFlipCalls` 保留。
- `TgGpuDockSetVisibility`：reapply 时 `DockFlipReapplyCalls`（+1）并 `FlipOrigin=3`，用于区分“visibility 重应用”与 DWM present。

**2) DP video 状态 trace**

- `DockPublished`（publish 置 1）；`latched()`：`DockVideoLatchedAddr`、`DockVideoLatchedVisible`、`DockDisplayedAddr/Pitch/Visible`、`DockPendingAddr/Pitch/Visible`。
- `flip_action`：`DockVideoQueueCalls`、`DockVideoQueueLastResult`（`tg_dp_video_queue` 结果）、`DockPending*`。
- `TgGpuDockInterrupt`：`DockVblankAckCount`（每次 `tg_dp_video_ack_vblank` 成功 +1）。
- 用于核对首帧地址 `0xE91A0C00` 是否进入 `Pending→Displayed/latched`，以及 `DockDisplayedAddr` 是否等于 `0xE91A0C00`。

**3) 根因修复（按 trace 可判）**

- **`check_mpo` 允许 source1**：external-only 下 `VidPnSourceId=1` 的 MPO 探测不再一律 FALSE；`CheckMpoSupported` 应可 1。
- **`set_primary_mpo` PlaneCount==0**：不再只是 `SUCCESS`；若 external active/published 且 `Displayed.Address` 存在，**重新 `TgGpuDockFlip` 当前 displayed 帧**（`MpoResult` 记录结果），避免 DWM 认为 present 已消费但无新帧排队；无 displayed 时仍 SUCCESS。
- **`set_primary_mpo` native_plane 失败**：若 allocation 是 identity 且尺寸/pitch 匹配当前 dock mode，**退化到 legacy full-surface scanout** 调 `flip()`（`MpoNativeReject=1`、`MpoFallback=1`），不再直接 INVALID 卡住 DWM；否则保持 INVALID。
- `set_primary`/legacy 仍严格 `storage_matches`（external 1280×720/5120）并在失败写 `PrimResult`；`flip()` 再校验并写 `FlipRejectReason`。
- **未改** `present.c` 的 flip 语义（MMIO flip 返回 SUCCESS 由 panel DDI 完成）；本次只加 trace；若 `PresentCalls` 增长而 `PrimCalls/MpoCalls` 不增长，则确认 DWM 在走 `DxgkDdiPresent` 的 flip 路径（需下一版评估在 Present 中落地 flip/地址，或让 OS 不走该路径）。

**4) 保留**：39.20 全部（`DockFlipIrql/Wait/Phase/SyncStatus/SyncFallback`、IRQL 降级/回退、active-source-only visibility、Vis*/B15、Storage 校验、2 sources/Clone 拒绝/Interruptible/无等待/link 重试）；`KmdBuild=3921`；`KmdCanaryReset=3921`；`KmdCanary*` 3920→3921。

### 28.4 下个 boot 判读

- 加载：`KmdBuild=3921`；canary 全部 3921。
- **先看 DWM 后续到底调了谁**（jiggle/记事本/重启 DWM 后）：
  - `PresentCalls` 增长？
  - `PrimCalls`/`MpoCalls` 增长？
  - `CheckMpoCalls`/`MpoCapsCalls` 增长？
  - `FlipEnterCalls` vs `FlipToDockCalls`/`DockFlipCalls` 增长？
  - `FlipOrigin`：1=set_primary，2=set_primary_mpo，3=visibility reapply。
- **首次 flip（`0xE91A0C00`）来自哪里**：`FlipOrigin`（1/2/3）；`DockFlipReapplyCalls`（>0 表示 visibility 重应用）；`DockFlipCalls=1` 若是 `FlipOrigin=3`，则 DWM 从未走到 set_primary/MPO；若 `FlipOrigin=1/2`，则首次是 DWM 的 legacy/MPO。
- **DP video 首帧**：`DockPublished=1`；`DockVideoQueueCalls`（首次后）；`DockPendingAddr=0xE91A0C00`；`DockVideoLatchedAddr`、`DockDisplayedAddr` 是否=0xE91A0C00；`DockDisplayedVisible=1`；`DockVblankAckCount` 是否增长；`DockVideoQueueLastResult`（0=OK）。
  - 若 `DockDisplayedAddr=0xE91A0C00/Visible=1` 且 `DockVblankAckCount>0`，视频层已 latch 该帧 → 黑屏不是地址/latch 问题，查 DWM 后续 present/DP 时序。
  - 若 `DockDisplayedAddr=0`/`DockVideoLatched*` 未写：`tg_dp_video_queue` 或 vblank/latch 未运行；看 `DockVideoQueueLastResult`、`DockPending*`、`DockVblankAckCount`（0 = ack 未发生）。
- **DWM 路径**：
  - 若 `PrimCalls` 增长且 `PrimResult!=0`：看 `PrimSource`/`PrimHasAlloc`/`PrimAddr`/`PrimModeChange`；`PrimResult` 常见：`0xC00000BB`(NOT_SUPPORTED，如 Segment/PrimarySegment)、`0xC01E0000`(INVALID_VIDEO_PRESENT_SOURCE_MODE，storage mismatch)、`0xC000000D`(INVALID)；对应 `FlipRejectReason`/`DockFlipStorage*/Mode*`。
  - 若 `MpoCalls` 增长：看 `MpoPlaneCount`、`MpoEnabled`、`MpoResult`、`MpoNativeReject`、`MpoFallback`；`PlaneCount=0` 已 reapply displayed；`native_plane` 失败已 fallback；`STATUS_RETRY` 仅在 `Immediate && IRQL!=PASSIVE`。
  - 若 `CheckMpoCalls` 增长且 `CheckMpoSupported=1` 后 `MpoCalls` 仍不增长：DWM 可能选择 legacy/直接 present；看 `PrimCalls`/`PresentCalls`。
  - 若 `PresentCalls` 增长而 `PrimCalls/MpoCalls` 不增长：DWM 使用 `DxgkDdiPresent` **flip** 路径（`PresentFlip=1`、`PresentDma=0`、`PresentResult=0`），KMD 当前直接返回 SUCCESS 而不排队新帧（39.21 仅加 trace，未改语义）；这是下一版要处理的根因候选（在 Present flip 路径落地翻转/地址，或返回合适状态让 OS 走 SetVidPnSourceAddress）。
  - 若 `PresentCalls`/`PrimCalls`/`MpoCalls` 都不增长：DWM 没再提交任何 DDI；结合 `DockSelected/LinkTrained`、`DockDpCbCount`、`DWM PID`、`CheckMpoCaps/Supported` 查 OS/CCD 呈现侧。
- 若 `MpoFallback=1` 与 `MpoNativeReject=1`：MPO 属性不符合 native，已改 legacy full-surface；若仍黑看 `flip()`（`FlipRejectReason`）/`DockFlipLastResult`。
- 若 `CheckMpoSupported=1` 且 `MpoCalls` 增长但 `MpoResult=0xC000000D`：看 `MpoPlaneCount`/`MpoEnabled`/`MpoNativeReject`/`MpoFallback`。
- **B15 回内屏**：仍按 39.19/39.17（`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`）；`FlipOrigin` 可能 1（target0 的 set_primary）。
- **TV 出 1280×720 桌面**为最终判据（`DockSelected=1/LinkTrained=1` 不变）。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复（39.18 现场=2），不是 39.21 回归。
- `DockRecFvp` 仍可能 `0xDEAD`；以 TV 画面 + `DockFlipVisibleOut=1/DockFlipLastResult=0/DockFlipReject=0` + `DockDisplayedAddr=0xE91A0C00` 为准。

### 28.5 边界/未做

- `DxgkDdiPresent` **确实已注册**（`submit_ddi.c`）+ 已加 `PresentCalls` trace；**未改 Present 的 MMIO flip 语义**（仍返回 SUCCESS，由 panel DDI 完成）——若 trace 证明 DWM 后续只走 Present flip 且不再调 set_primary/MPO，需要在下一版把 Present flip 导向实际 flip/address（需从 `DXGKARG_PRESENT` 取分配/地址，风险较高，本版先 trace + MPO/legacy 修复）。
- `check_mpo` 允许 source1 后，仍受 `native_plane` 严格属性约束；已加 legacy fallback。
- `set_primary_mpo PlaneCount=0` 重新应用 displayed 帧；无 displayed 时仍 SUCCESS。
- `DockDisplayed/Pending/latched` trace 只在 `latched()`/`flip_action` 写；`DockPublished` 仅 publish 写；首帧前后以 `DockVideoQueueCalls`/`DockVblankAckCount` 判读。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.21 未上机；以上为源码/编译验证与预期；**canary=3921，boot 前删除/预建 `KmdCanary*`**。

---

## 29. build39.22：IRQL-safe trace（poll flush）+ Present/MPO 字段 + 300ms online 短等待（2026-12-18 18:4x）

### 29.1 39.21 上机结果（V3 成功，LinkTrained=1，TV 黑）

- `Sel=1/ActiveTarget=1/External=1/Source=1/Mode=1`、`VisReset=1/VisSource1=1/DockVisible=1/PanelVisible=1`；
- `Mpo=35`（`MpoPlane=1`、`MpoResult=0`、`MpoNativeReject=0`、`MpoFallback=0xDEAD`）、`Present=34`（`PresentFlags=1`、`PresentFlip=0`、`PresentDma=1`、`PresentResult=0`）、`Prim=0`、`CheckMpo=0`、`MpoCaps=0`。
- `FlipEnter=35`、`FlipToDock=1`、`DockFlipCalls=1`、`FlipOrigin=2`、`DockFlipReapplyCalls=0xDEAD`、`FlipVisOut=1`、`FlipLast=0`、`FlipReject=0`、`FlipRejectReason=0`、`Addr=0xE91A0C00`、`Storage=1280x720/5120`、`Mode=1280x720`、`Irql=0/Wait=1/Phase=1/Sync=0`。
- `DockPublished=0xDEAD`、`DockVideoQueueCalls=0xDEAD`、`DockDisplayedAddr=0xDEAD`、`DockPendingAddr=0xDEAD`、`DockVideoLatchedAddr=0xDEAD`、`DockVblankAckCount=0xDEAD`；`DpCb=387/Age=0`。
- **解释（关键）**：`TgGpuRecordValue` 只在 PASSIVE 写、且**每个名字只写第一次**（first-occurrence cache）。39.21 的新 trace 都走 `TgGpuRecordValue`：
  - `MpoCalls=35`/`PresentCalls=34`/`FlipEnter=35` 是**首个 PASSIVE 调用时的累计值**，不代表最后累计；
  - `DockFlipCalls=1`/`FlipToDock=1` 是**首个 PASSIVE flip** 的值；后续 34 次在 DISPATCH/DIRQL 的 `TgGpuDockFlip`/`flip_action`/`latched`/`TgGpuDockInterrupt` 全部**没有写注册表**；
  - `DockPublished` 在 `publish()` 同步回调（DIRQL）里写，`latched`/`VblankAck` 在 ISR/DIRQL 写，`DockDisplayed/Pending/VideoLatched` 同理 → 全部 0xDEAD 不能证明它们没发生。
  - 因此 39.21 现场**不能区分“后续 MPO 没到 dock”还是“到了但视频层黑”**；39.22 改为内存字段 + PASSIVE poll flush。

### 29.2 build39.22 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.21 基线；保留 MPO source1/fallback/PlaneCount=0、Present trace、IRQL 降级、visibility、B15、link 重试、2 sources/Clone 拒绝）
- 构建脚本：`F:\switch-woa\build-kmd286.ps1` → `F:\switch-woa\build\kmd-dock-39.22\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.22\kit\tegragpurender\tegragpurender.sys`
  - size **456,608 B**
  - SHA-256 **`B40B3DB83AAD0A6B97006BD4F6F4CF01C1BE3150C861FAEEF4D3E88B72864A13`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.22.patch`（179,299 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v259-dock-build3922.log`
- 11 个源文件（含 `present.c`）同步 `publish` 快照；`KmdBuild=3922`；canary **3922**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 29.3 改动（39.22 相对 39.21）

**1) IRQL-safe trace：内存字段 + PASSIVE poll flush（不再依赖 `TgGpuRecordValue` 的 PASSIVE/first-occurrence）**

- 新增 `TgGpuRecordValueForce`（`trace_compat.c`，仅 PASSIVE、绕过 first-occurrence cache）。
- `dock.h` 新增内存字段：
  - `FlipTrIrql/Wait/Phase/Sync/VisOut/Last`（`TgGpuDockFlip` 全路径写，含 DISPATCH/DIRQL inline、降级、sync 失败、Confirm、超时）；
  - `VideoQueueLast`、`LastLatchedAddr/Visible`（`flip_action`/`latched` 写，DIRQL）；
  - `PrimResultLast/PrimAddrLast`、`MpoResultLast/MpoPlaneLast/MpoEnabledLast/MpoNativeRejectLast/MpoFallbackLast/MpoAddrLast`；
  - `PresentResultLast/PresentBltLast/PresentWindowLast`。
- **`poll_port`（PASSIVE）每个 poll 用 `TgGpuRecordValueForce` flush**：`DockFlipCalls`、`FlipToDockCalls`、`DockFlipIrql/Wait/Phase/SyncStatus/VisibleOut/LastResult`、`FlipOrigin`、`DockFlipReapplyCalls`、`DockPublished`、`DockDisplayedAddr/Pitch/Visible`、`DockPendingAddr/Pitch/Visible`、`DockVideoLatchedAddr/Visible`、`DockVideoQueueCalls`、`DockVideoQueueLastResult`、`DockVblankAckCount`、`PrimCalls`、`PrimResultLast`、`PrimAddrLast`、`MpoCalls`、`MpoResultLast`、`MpoPlaneLast`、`MpoEnabledLast`、`MpoNativeRejectLast`、`MpoFallbackLast`、`MpoAddrLast`、`PresentCalls`、`PresentResultLast`、`PresentBlt`、`PresentWindow`。
- `DockPublished` 字段来自 `d->Published`；`DockDisplayed/Pending` 来自 `Displayed/Pending`；`DockVideoLatched` 来自 `LastLatched*`（`latched()` 在 ISR/DIRQL 更新）。
- **下个 boot 每个 key 会显示最后一次值（不再 0xDEAD / 首次值）**；`DockFlipCalls`/`FlipToDockCalls` 反映真实累计；`DockFlipIrql` 为最后一次 flip 的 IRQL。

**2) Present / MPO 内容路径 trace 与字段**

- `present.c`：`PresentBltLast`（`a->Flags.Blt`）、`PresentWindowLast`（`!c->Flags.GdiContext`）、`PresentResultLast`（flip 路径）；`PresentCalls/Flags/Dma/Flip` 保留。
- `set_primary_mpo`：所有 return 前写 `MpoResultLast`；`MpoPlaneLast/MpoEnabledLast/MpoNativeRejectLast/MpoFallbackLast/MpoAddrLast`；`MpoNativeReject=0` 时 `MpoFallbackLast` 保持 0（首帧 0xDEAD 的误解消除）。
- `set_primary`：各 return 前写 `PrimResultLast`/`PrimAddrLast`；`FlipOrigin=1`。
- `flip()`/`TgGpuDockFlip`：`FlipEnterCalls`、`FlipRejectReason`、`FlipOrigin`、`FlipTr*` 保留/写字段；`DockFlipCalls`/`FlipToDockCalls` 由 poll flush 显示最终值。
- **未改 MPO/Present 的内容语义**：39.21 的 `check_mpo` source1、`PlaneCount=0` reapply、`native_plane` fallback 保留；39.22 先保证能判读（`Displayed`=0xE91A0C00？`VblankAck` 增长？`PresentWindow/Blt`？`MpoAddr` vs `Displayed`？）。

**3) child 早查询短等待（300 ms，仅 Online；不恢复 3 s / 不改 children）**

- 新增 `TgGpuDockWaitOnline(a, timeout_ms)`：仅等 `TgGpuDockOnline`；上限 **300 ms**、50 ms 步进、PASSIVE；**无底座/`!DockAvailable` 立即返回**（`DockWaitResult=2/3`、`DockWaitMs=0`）；不等待 `Connected`/EDID，不改 `*children`。
- `render_miniport.c start_device` 在 `TgGpuDockStart` 之后、`KmdCanaryStartChildren` 之前调用 `TgGpuDockWaitOnline(a,300)`；trace `DockWaitMs`、`DockWaitResult`（0=online/1=timeout/2=无底座/3=其他）、`DockWaitOnline`。
- 固定 2 sources/2 children 保留；无 StartDockWait*；早查询 `QChildStatusEarly=1` 的概率降低（若非 dock 在线则 0）。

**4) 保留**：39.21 全部（MPO source1/fallback/PlaneCount=0、Present trace、IRQL 降级、active-source visibility、B15、Storage 校验、2 sources/Clone 拒绝/Interruptible/无 3s 等待/link 重试）；`KmdBuild=3922`；`KmdCanaryReset=3922`；`KmdCanary*` 3921→3922。

### 29.4 下个 boot 判读

- 加载：`KmdBuild=3922`；canary 全部 3922；`DockWaitResult` 通常 0（在线）或 2/3（无底座），`DockWaitMs<=300`；`DockChildren=2`、`SourceCount=2`、`QChildRelationsCount=2`、`Interruptible`。
- **首帧/后续 flip（IRQL-safe）**：
  - `DockFlipCalls`/`FlipToDockCalls` = 真实累计（应随 `MpoCalls` 增长）；`DockFlipIrql` = 最后一次（0=PASSIVE/2=DISPATCH）；`DockFlipWait`（0/1）、`DockFlipPhase`（1/2）、`DockFlipSyncStatus`、`DockFlipVisibleOut`、`DockFlipLastResult`；`FlipOrigin`（1/2/3）。
  - `DockFlipCalls`>1 说明后续 MPO 确实进了 `TgGpuDockFlip`；`DockFlipVisibleOut` 长期 1、`LastResult=0` 说明每次 flip 接受。
- **DP video 状态（关键）**：
  - `DockPublished` 应 1；
  - `DockDisplayedAddr` 是否 **0xE91A0C00**、`DockDisplayedVisible=1`；`DockPendingAddr` 是否清 0/新地址；`DockVideoLatchedAddr`/`DockVideoLatchedVisible`；
  - `DockVideoQueueCalls`/`DockVideoQueueLastResult`（0=OK）；`DockVblankAckCount` 是否增长。
  - 若 `DockDisplayedAddr=0xE91A0C00`、`DockVblankAckCount>0`、`DockVideoQueueLastResult=0`：视频层已 latch 首帧；黑屏是**内容/MPO 源地址**或 DWM 后续帧未更新。对比 `MpoAddrLast` 与 `DockDisplayedAddr`；若后续 MPO 地址变化但 `Displayed` 不变/`Pending` 不清 → queue/latch 问题。
  - 若 `DockDisplayedAddr=0`/`DockVideoLatched*` 未写、`DockVblankAckCount=0`：vblank/latch 未发生（`TgGpuDockInterrupt`/IRQ/Published）；若 `DockPendingAddr=0xE91A0C00` 一直挂着 → queue 成功但 latch 未跑。
  - 若 `DockPendingAddr` 每次新地址、`Displayed` 不更新 → `latched()` 没看到 `tg_dp_video_latched`（vblank/IRQ）或 `DockFlipCalls` 未进 `flip_action`。
- **MPO/Present 路径**：
  - `MpoCalls` 35→增长；`MpoResultLast=0`；`MpoPlaneLast=1`；`MpoEnabledLast=1`；`MpoNativeRejectLast=0`；`MpoFallbackLast=0`；`MpoAddrLast` 与 `DockDisplayedAddr` 对比；
  - `PresentCalls` 增长；`PresentBlt`？`PresentWindow`？`PresentResultLast`；`PresentFlip=0/PresentDma=1`（Blt/DMA）；若 `PresentBlt=1`/`PresentWindow=1` 且 `PresentResultLast=0`，DWM 走 window copy 到主表面，需看 GPU copy/同步是否完成（Present 返回 0 只代表 DMA 入队）。
  - `PrimCalls` 若增长/`PrimResultLast`；`CheckMpoCalls/MpoCapsCalls` 若增长。
- **若 `MpoCalls` 与 `DockFlipCalls` 同步增长、`DockDisplayed=0xE91A0C00`、`VblankAck>0` 但 TV 黑**：问题在 MPO 内容源/主表面（Present DMA 是否写入 MPO 的 primary？`MpoAddrLast` 与 `Present` 目标地址是否一致）或 DP 视频层；下一步查 `present.c` 的 source/destination 与 `MpoAddr` 是否同一 allocation。
- **若 `DockDisplayed` 不是 0xE91A0C00（首帧地址）**：看 `DockFlipAddr` 首次、`MpoAddrLast`、`DockPendingAddr`、`DockVideoQueueLastResult`；可能 MPO 地址解析/`SegmentAddress` 错。
- **B15 回内屏**：仍按 39.19/39.17；`DockWait*` 不影响；`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`。
- **child 早查询**：`QChildStatusEarly=0`（多数）或 1（300ms 未 online/无底座）；`QChildStatusConnected` 在线 1/离线 0；`DockWaitResult=0` 后应 `Early=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 `0xDEAD`；以 TV 出 1280×720 桌面 + `DockFlipVisibleOut=1/DockFlipLastResult=0/DockFlipReject=0` + `DockDisplayedAddr=0xE91A0C00` 为准。

### 29.5 边界/未做

- 39.22 重点是 **IRQL-safe 判读**（`TgGpuRecordValueForce` + poll flush）+ 300ms 短等待；**未改 MPO/Present 内容语义**（保留 39.21 的 source1/fallback/PlaneCount=0）；**未改 `TgGpuDdiPresent` Blt/DMA 实现**（`present.c` 仍按原逻辑编码 Blt/copy 并返回；新增 `PresentBlt/Window/ResultLast` 字段供判读）。若 trace 证明 Present DMA/MPO 源地址/主表面不一致，下一版再做内容路径修复。
- `TgGpuRecordValueForce` 每个 poll（约 250ms）写一组 key；比 `TgGpuRecordValue` 频繁，但仅在 PASSIVE poll 线程；如担心 microSD 写放大可后续改 change-only。
- `DockFlipCalls` 等 key 在 `TgGpuRecordValue`（PASSIVE 首次）和 `TgGpuRecordValueForce`（poll 每次）都写；最终值为 poll 刷新值。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.22 未上机；以上为源码/编译验证与预期；**canary=3922，boot 前删除/预建 `KmdCanary*`**。

---

## 30. build39.23：Present Flip 重定向（A=默认返回不支持迫使 OS 走 SetVidPnSourceAddress/MPO；B=直接翻转）（2026-12-18 18:5x）

### 30.1 39.22 上机结果（根因确认）

- child 已修：`DockWaitMs=53/WaitResult=0`、`QChildConnected=1/Early=0`。
- 外屏 active：`ActiveTarget=1/ActiveSource=1/External=1/Source=1/Mode=1`、`Sel=1/LinkTrained=1`、`VisReset=1/VisSource1=1/DockVisible=1/PanelVisible=1`、`Published=1`、`VblankAck=1194`。
- MPO：`MpoCalls=23`、`MpoPlane=1`、**`MpoEnabled=0`**、`MpoResult=0`、`MpoNativeReject=0`、`MpoFallback=0`、`MpoAddr=0xE9...`；`CheckMpoCalls=0`、`MpoCaps=0`。
- Present：`PresentCalls=22`、`PresentFlags=12`、**`PresentFlip=1`**、**`PresentDma=0`**、`PresentWindow=1`、`PresentBlt=0`、`PresentResult=0`。
- Flip：**`DockFlipCalls=0`、`FlipToDock=0`**、`FlipOrigin=2`、`FlipEnter=0xDEAD`、`DockFlipIrql=0/Wait=0/Phase=0/VisOut=0/Last=0`、`Reject/Reason=0xDEAD`；`QueueCalls=0`、`Displayed/Pending/Latched=0`、`PrimCalls=0`。
- **根因**：DWM 后续走 `DxgkDdiPresent` 的 **Flip** 路径（`PresentFlip=1`、`PresentDma=0`）；`present.c:72` 对 `a->Flags.Flip && !(Flags&~flips) && !pDmaBuffer && !MultipassOffset` **直接返回 `STATUS_SUCCESS`**，没有做任何 flip/地址；`Dwg` 依赖后续 `SetVidPnSourceAddress`/MPO，但本 boot `PrimCalls=0`、`MpoEnabled=0`、`CheckMpoCalls=0/MpoCapsCalls=0` → 后续画面全丢，TV 黑。

### 30.2 build39.23 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.22 基线；保留 IRQL-safe poll flush、MPO/Present trace、IRQL 降级、active-source visibility、B15、300ms online wait、2 sources/Clone 拒绝）
- 构建脚本：`F:\switch-woa\build-kmd288.ps1` → `F:\switch-woa\build\kmd-dock-39.23\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.23\kit\tegragpurender\tegragpurender.sys`
  - size **457,632 B**
  - SHA-256 **`438E0999A5755A61DB6312747367244045DF9B344CB35B5A9A11A6A6A07BD7B8`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.23.patch`（184,282 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v260-dock-build3923.log`
- 11 个源文件（含 `present.c`）同步 `publish` 快照；`KmdBuild=3923`；canary **3923**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 30.3 改动（39.23 相对 39.22）

**1) `present.c` Present Flip 分支（方案 A 默认，B 可切）**

- 仅当 **external active（`Dock.Selected`）** 时改变 Present Flip 行为；**internal/未选外屏保持原语义（直接 SUCCESS）**，避免影响内屏 DWM。
- 新增 `<Parameters>\PresentFlipMode`（`TgGpuQueryPresentFlipMode`，PASSIVE 读，默认 **A**）：
  - `0`/`1`/缺失 → **A**（默认）；
  - `2` → **B**（如需回滚/实验：注册表设为 `2`）。
- **A（默认）**：external active 下 `DxgkDdiPresent` 的 MMIO Flip 分支返回 **`STATUS_NOT_SUPPORTED`**（不再假 SUCCESS），迫使 Dxgkrnl/DWM 回退到 `SetVidPnSourceAddress`/MPO（KMD 已有 `set_primary`/`set_primary_mpo` → `flip()` → `TgGpuDockFlip`）。
- **B**：用最近地址（`Dock.Displayed.Address`，否则 `MpoAddrLast`）和 pitch（`Displayed.Pitch`，否则 5120）构造 `TG_DOCK_FLIP{.Visible=TRUE}`，**直接调用 `TgGpuDockFlip(ad,&f,FALSE)`**；无地址时不乱翻，按 NOT_SUPPORTED 处理。后续 DWM 换地址时以 `Displayed/MpoAddrLast` 跟踪。
- trace（IRQL-safe 字段 + poll flush）：
  - `PresentFlipMode`（1=A，2=B）、`PresentFlipHandled`（1=已翻转/0=未翻转或返回不支持）、`PresentFlipAddr`、`PresentFlipResult`；
  - `PresentResultLast` 同步记录实际返回；`PresentCalls/PresentFlip/PresentDma/PresentBlt/PresentWindow` 保留。

**2) MPO/CheckMpo 说明**

- 39.22 现场 `MpoEnabled=0`、`CheckMpoCalls=0`、`MpoCapsCalls=0`：DWM 并未被 `check_mpo`/`get_mpo_caps` 引导到 MPO；它走 Present Flip，而 KMD 的 Present Flip 直接 SUCCESS 不翻转。
- 39.23 的 A 让 DWM 回退到 `SetVidPnSourceAddress`/MPO 后，应看到 `PrimCalls` 或 `MpoCalls` 增长；若仍走 Present，会看到 `PresentFlipMode=1/PresentFlipHandled=0/PresentFlipResult=0xC00000BB` 持续增长而 Prim/Mpo 不增长（则需切 B 或进一步调查 OS 回退）。
- `PresentFlipMode=2`（B）时，不需要 OS 改变路径，直接由 KMD 在 Present Flip 里调 `TgGpuDockFlip`；适合 A 仍黑或内屏回归时回滚测试。

**3) 保留**

- 39.22 全部：IRQL-safe 字段 + poll flush、MPO/Present trace、`check_mpo` source1、`PlaneCount=0` reapply、`native_plane` fallback、IRQL 降级、active-source visibility、B15、300ms `TgGpuDockWaitOnline`、2 sources/固定 2 children/Clone 拒绝、link 重试、39.14 HPD 无关兜底。
- `KmdBuild=3923`；`KmdCanaryReset=3923`；`KmdCanary*` 3922→3923。

### 30.4 下个 boot 判读（重点：PresentFlipMode、PrimCalls/MpoCalls/MpoEnabled、DockFlipCalls、DisplayedAddr、TV 画面、内屏）

- 加载：`KmdBuild=3923`；canary 全部 3923；`DockWaitMs/WaitResult` 正常（53/0 左右）；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`。
- **A（默认）**：
  - `PresentFlipMode=1`；**`PresentFlipHandled=0`**；**`PresentFlipResult=0xC00000BB`（NOT_SUPPORTED）**；`PresentResultLast=0xC00000BB`；`PresentCalls` 可能先增长再停/继续。
  - 期望随后出现 **`PrimCalls` 增长（`PrimResultLast=0`、`PrimAddrLast`/`DockFlipCalls` 增长、`FlipEnter`/`FlipOrigin=1`）** 或 **`MpoCalls` 增长且有 `MpoEnabled=1`、`MpoAddrLast`、`DockFlipCalls`/`DockDisplayedAddr`**；`DockFlipReapplyCalls` 可能 >0；`DockFlipIrql` 0/2；`DockFlipVisibleOut=1`、`DockFlipLastResult=0`、`DockFlipReject=0`。
  - **TV 出 1280×720**为成功；`DockDisplayedAddr` 应=当前 Present 地址（0xE91A0C00 或后续）；`DockVblankAckCount` 继续增长。
  - **内屏**（`Dock.Selected=0`）：Present Flip 仍返回 SUCCESS（`PresentFlipMode=1`、`PresentFlipHandled=0`、`PresentFlipResult=0`），内屏 DWM 不受影响；B15 回内屏后同样走原路径。
- **若 A 后 `PresentCalls` 继续增长而 `PrimCalls/MpoCalls` 仍不增长**：OS/DWM 未回退；切 **B**（注册表 `PresentFlipMode=DWORD 2`，重载后）→ 看 `PresentFlipHandled=1`、`PresentFlipAddr`、`PresentFlipResult=0`、`DockFlipCalls` 增长、`DockDisplayedAddr`=将当前 displayed/MPO 地址；TV 是否出图。若 B 出图，A 失败原因即 OS 不响应 NOT_SUPPORTED（可后续保留 B 或改返回码/能力）。
- **若 A 后 `MpoCalls` 增长但 `MpoEnabled=0`**：看 `MpoPlaneLast/MpoNativeRejectLast/MpoFallbackLast/MpoAddrLast`；`MpoEnabled=0` 是 `PlaneAttributes.Enabled` 为 0（可能仅 disable 调用）；若只有 `PlaneCount=0` 的 disable，需看 DWM 是否另发有效 plane；`MpoResult=0` 不代表显示。
- **若 B 后 `PresentFlipAddr`/`DockDisplayedAddr` 不是 0xE91A0C00**：看 `DockDisplayedAddr`/`MpoAddrLast`/`PresentFlipAddr`；B 使用最近 `Displayed`/`MpoAddrLast`，若 first flip 时两者为 0 会返回 NOT_SUPPORTED；可先 A 让 OS 发一次 SetVidPn 再切 B，或看 `MpoAddrLast`。
- **若 `DockFlipCalls` 仍 0**：看 `PresentFlipMode/Handled/Result`（A/B 是否生效）、`PrimCalls/MpoCalls`、`CheckMpoCalls/MpoCapsCalls`；确认 DWM 是否落到 `SetVidPnSourceAddress`/MPO。
- **若首帧/后续 MPO 地址与 `Displayed` 不一致**：看 `DockDisplayedAddr`、`DockPendingAddr`、`DockVideoLatchedAddr`、`DockVideoQueueLastResult`、`DockVblankAckCount`（39.22 字段）；`Displayed` 应最终等于 MPO/Primary 当前地址。
- **B15 回内屏**：仍按 39.19/39.17；`PresentFlipMode=1` 但 `Dock.Selected=0` → `PresentFlipResult=0/PresentFlipHandled=0`；`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 `0xDEAD`；以 TV 出 1280×720 桌面 + `DockDisplayedAddr` 有效 + `DockFlipCalls>0` + `DockSelected=1/LinkTrained=1` 为准。

### 30.5 边界/未做

- A 默认只在 **external active** 生效；internal/未选外屏保持 Present Flip 原 SUCCESS，避免内屏回归（内屏如也走 Present Flip，仍按原逻辑；39.22/39.21 内屏正常证明原路径可用）。
- B 使用最近 `Displayed`/`MpoAddrLast` 地址，无法获得 Present 当前 args 的新地址（`pDmaBuffer` 为空、无 `hAllocation`）；若 DWM 在 Present Flip 时才换地址，B 可能翻旧帧/无地址返回 NOT_SUPPORTED；A 是首选。
- `PresentFlipMode` 注册表：缺失/0/1=A；2=B；非 PASSIVE/读取失败=A。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.23 未上机；以上为源码/编译验证与预期；**canary=3923，boot 前删除/预建 `KmdCanary*`**。

---

## 31. build39.24：PresentFlipCfg 配置/ trace 分离 + external Present Blt/DMA 后翻转 + MPO 路径计数（2026-12-18 18:5x）

### 31.1 39.23 上机结果（A 生效但回退到 Present Blt；配置被 trace 覆盖）

- child/外屏正常：`DockWaitMs=59/WaitResult=0`、`QChildConnected=1/Early=0`、`Sel=1/ActiveTarget=1/LinkTrained=1`、`VisSource1=1/DockVisible=1`。
- **A 生效**：`PresentFlipMode=1`、`PresentFlipHandled=0`、`PresentFlipResult=0`；`PresentFlip=0`（不再走 Flip）；但 DWM 回退成 **Present Blt/DMA**：`PresentCalls=33`、`PresentBlt=1`、`PresentDma=1`、`PresentWindow=0`、`PresentResult=0`；`PrimCalls=0`。
- MPO：`MpoCalls=29`、`MpoPlane=1`、`MpoEnabled=1`、`MpoResult=0`、`MpoAddr=0xE91A0C00`。
- 视频：`DispAddr=0xE91A0C00`、`LatchAddr=0xE91A0C00`、`QueueCalls=1`、`VblankAck=6685`。
- Flip：`FlipCalls=1`、`FlipEnter=29`、`FlipToDock=1`、`FlipOrigin=2`、`Irql=0/Wait=1/Phase=1/Sync=0/VisOut=1/Last=0/Reject=0/Reason=0`、`Storage=1280x720/5120`、`Addr=0xE91A0C00`。
- **B 无法生效**：`reg add PresentFlipMode=2` 后立即读回 1——KMD trace 同名写回 1（与 QChildOptimistic 同样的自锁）；`PresentFlipMode` 被 39.23 既当配置又当 trace。
- **根因**：Present 的 Blt/DMA 路径只把 copy 命令放进 DMA/窗口（`PresentResult=0` 只代表入队），没有翻转/更新视频层；`DispAddr` 仍是首帧 MPO 地址；TV 黑。`MpoCalls=29` 而 `FlipToDock=1` 需用 external/plane1/enabled1 计数区分（可能 28 次 `PlaneCount=0`/disable 等）。

### 31.2 build39.24 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.23 基线；保留 A 重定向、B、300ms child 等待、IRQL-safe、39.21 MPO/Present/visibility/B15/2 sources/Clone 拒绝）
- 构建脚本：`F:\switch-woa\build-kmd290.ps1` → `F:\switch-woa\build\kmd-dock-39.24\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.24\kit\tegragpurender\tegragpurender.sys`
  - size **458,656 B**
  - SHA-256 **`3CF6F2F9C537B2FF32FE23D3F6CA0F37DBC59310C25F23B8046BA6FF8A82AE63`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.24.patch`（190,400 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v261-dock-build3924.log`
- 11 个源文件（含 `present.c`）同步 `publish` 快照；`KmdBuild=3924`；canary **3924**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 31.3 改动（39.24 相对 39.23）

**1) 配置/trace 彻底分离**

- **配置键**：`<Parameters>\PresentFlipCfg`（`TgGpuQueryPresentFlipCfg`，PASSIVE 读，默认 **0**）：
  - `0`/`1` = **A**；
  - `2` = **B**；
  - `3` = **C**；
  - 其它值按 0/A；**不在任何 reset/trace 写入名单**（`TgGpuRecordValue*` 不写 `PresentFlipCfg`）。
- **trace 名**：`PresentFlipMode`（1=A，2=B，3=C；仅记录当前模式，不参与配置读取）；`PresentFlipHandled/Addr/Result`；`PresentFlipAfterCopy`；`PresentDstAddr/SrcAddr/DstPitch`。
- 因此 `reg add PresentFlipCfg=2` 后 KMD 读回 2、trace `PresentFlipMode` 写 2，不再自锁；设 0/1 回 A、设 3 切 C。

**2) external 下 Present Blt/DMA（核心）**

- 仅 external active（`Dock.Selected`）改变 Blt 行为；internal/未选外屏保持原 Blt 路径（`PresentFlipCfg` 仍读、trace 记录，但不翻转/不改返回）。
- **A（默认）/B**：Blt/DMA 仍执行原有 GPU copy 编码；**copy 入队成功（`next==total`）后**，用当前 `Displayed.Address`（否则 `MpoAddrLast`）与 `Displayed.Pitch`（否则 `destination.Pitch`/5120）构造 `TG_DOCK_FLIP{.Visible=TRUE}`，调用 **`TgGpuDockFlip(ad,&f,FALSE)`**（IRQL-safe；Present 为 PASSIVE，flip 内部按 39.20 规则；失败返回失败）；写 `PresentFlipAfterCopy=1/Handled=1/FlipAddr/FlipResult/PresentResultLast`；无地址时不翻、`PresentFlipAfterCopy=0`、`PresentFlipResult=NOT_SUPPORTED`（不伪造）。
- **A/B 的 Flip 分支**：A 仍对 external Present Flip 返回 `NOT_SUPPORTED`（39.23）；B 仍直接 `TgGpuDockFlip`（39.23）；C 对外部 Flip 也返回 `NOT_SUPPORTED`。
- **C**：external Blt/DMA 在编码前直接返回 `STATUS_NOT_SUPPORTED`（`PresentFlipAfterCopy=0`、`PresentFlipResult=NOT_SUPPORTED`），迫使 DWM 走 `SetVidPnSourceAddress`/MPO。
- `PresentBlt=1` 时 trace：`PresentDstAddr`（`dst->AllocationVirtualAddress`，GPU VA）、`PresentSrcAddr`、`PresentDstPitch`（`destination.Pitch`）、`PresentFlipAfterCopy`、`PresentFlipAddr`（扫描地址 = `Displayed`/`MpoAddrLast`）、`PresentFlipResult`、`PresentResult`；`DockFlipCalls/FlipToDockCalls/FlipEnterCalls` 均 IRQL-safe/poll flush。

**3) MPO 路径计数（解释 29 vs 1）**

- `MpoExternalCalls`：`Dock.Selected` 或 `VidPnSourceId==1` 的 set_primary_mpo 调用数；
- `MpoPlane1Calls`：`PlaneCount==1` 的调用数；
- `MpoEnabled1Calls`：`scanout.Visible`（`Enabled=1`）的调用数；
- 均 IRQL-safe 字段 + poll flush；与 `MpoCalls/MpoResultLast/MpoEnabledLast/MpoPlaneLast/MpoAddrLast/FlipEnterCalls/FlipToDockCalls/DockFlipCalls` 对照：
  - 若 `MpoEnabled1Calls` 高而 `FlipToDock` 低，查 `set_primary_mpo` 在 Enabled=1 时为何未进 `flip()`/`TgGpuDockFlip`；
  - 若 28 次为 `PlaneCount=0`（disable），`MpoPlane1Calls` 应很小，属正常；
  - `FlipEnterCalls` 现在也 poll flush（39.22 只有 `TgGpuRecordValue` 首次值）。

**4) 保留**：39.23 全部（A 重定向、B、300ms child 等待、IRQL-safe 字段/poll flush、39.21 MPO/Present/visibility/B15、2 sources/固定 2 children/Clone 拒绝、link 重试）；`KmdBuild=3924`；`KmdCanaryReset=3924`；`KmdCanary*` 3923→3924。

### 31.4 下个 boot 判读

- 加载：`KmdBuild=3924`；canary 全部 3924；`DockWaitMs/WaitResult` 正常（约 53–60/0）；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`。
- **配置读回**：`reg query ...\Parameters /v PresentFlipCfg` 应保持你设的值（0/1/2/3），KMD 不再写回。trace `PresentFlipMode`：A=1、B=2、C=3。
- **A（默认，PresentFlipCfg=0/1）**：
  - external Present Flip 仍 `PresentFlip=0`、`PresentFlipHandled=0`、`PresentFlipResult=0xC00000BB`；
  - external Present Blt：`PresentBlt=1`、`PresentDma=1`、`PresentWindow=0`；**`PresentFlipAfterCopy=1`**、`PresentFlipAddr`（应为 `DispAddr`/`MpoAddr`，如 0xE91A0C00）、`PresentFlipResult=0`、`PresentResult=0`；`DockFlipCalls/FlipToDockCalls/FlipEnterCalls` 随 Present 增长；`DockFlipIrql`（Present 为 PASSIVE 时 0）、`DockFlipVisibleOut=1/Last=0/Reject=0`；
  - `PresentDstAddr`（GPU VA）/`PresentSrcAddr`/`PresentDstPitch` 与 `DispAddr` 对照；`DispAddr` 应随 `PresentFlipAddr`/MPO 更新；
  - **TV 出 1280×720** 为成功；`VblankAck` 继续增长。
- **B（PresentFlipCfg=2）**：`PresentFlipMode=2`；external Present Flip 直接翻转：`PresentFlipHandled=1`、`PresentFlipAddr`、`PresentFlipResult=0`、`DockFlipCalls` 增长；Blt 仍 copy 后翻转（`PresentFlipAfterCopy=1`）；若 A 的 Blt 后翻转仍黑，B 可验证 Flip 分支是否正常。
- **C（PresentFlipCfg=3）**：`PresentFlipMode=3`；external Flip/Blt 都返回 `NOT_SUPPORTED`（`PresentFlipHandled=0`、`PresentFlipAfterCopy=0`、`PresentFlipResult=0xC00000BB`）；期望 `PrimCalls` 或 `MpoCalls`（`MpoEnabled1Calls`）增长、`DockFlipCalls` 增长；若 DWM 完全不 present 则说明 C 过激，回 A/B。
- **MPO 29 vs 1**：看 `MpoExternalCalls`、`MpoPlane1Calls`、`MpoEnabled1Calls` 与 `MpoCalls`：
  - `MpoExternalCalls`≈`MpoCalls` 且 `MpoPlane1Calls` 小（28 次 PlaneCount=0）→ 正常 disable/查询；
  - `MpoEnabled1Calls` 高而 `FlipToDockCalls` 低 → `set_primary_mpo` Enabled=1 未调 `flip()`/`TgGpuDockFlip`（下一版修）；
  - `MpoPlane1Calls` 高且 `MpoEnabled1Calls` 高、`FlipEnterCalls` 高而 `FlipToDockCalls` 低 → `flip()` 内 `Dock.Selected`/reject 路径问题（看 `FlipRejectReason`/`FlipOrigin`）。
- **视频层**：`DispAddr` 应为 `PresentFlipAddr`/`PresentDstAddr` 对应的扫描地址；`LatchAddr`/`QueueCalls`/`VblankAck` 是否随翻转更新；若 `PresentFlipAfterCopy=1` 且 `DockFlipVisibleOut=1/Last=0` 但 TV 仍黑，看 `PresentDstAddr` 与 `DispAddr` 是否同一 allocation（Present 写入的主表面 vs MPO 扫描地址），以及 GPU copy 是否在翻转前完成（Present 返回 0 仅入队）。
- **内屏**（`Dock.Selected=0`）：Flip/Blt 保持原逻辑（Flip SUCCESS；Blt 仅 copy，不额外翻转）；`PresentFlipMode` 仍记录配置；内屏应正常（B15 回内屏同样）。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`（无底座时 WaitResult 2/3、Early 可能 1）。
- **B15**：仍按 39.19/39.17；`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 `0xDEAD`；以 TV 出 1280×720 桌面 + `PresentFlipAfterCopy=1` + `DockDisplayedAddr` 有效 + `DockFlipCalls>0` 为准。

### 31.5 边界/未做

- A/B 的 Blt 后翻转使用最近 `Displayed`/`MpoAddrLast` 扫描地址，不是 Present 的 GPU VA（`PresentDstAddr` 记录 GPU VA 供判读）；若 DWM 的 Present 目标不是当前扫描主表面，翻转不会改变内容，需下一版对齐 `PresentDstAddr`→扫描地址/等待 copy 完成。
- C 可能让 DWM 完全停止；仅用于验证/回滚，不默认。
- 配置名 `PresentFlipCfg` 不在 trace/reset 名单；`PresentFlipMode` 仅 trace；旧 39.23 的 `PresentFlipMode` 配置值不再读取（需设 `PresentFlipCfg`）。
- 内屏：Present Flip/Blt 保持原语义（不额外翻转），避免内屏回归；如内屏也需 B/C 重定向，另行评估。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.24 未上机；以上为源码/编译验证与预期；**canary=3924，boot 前删除/预建 `KmdCanary*`**。

---

## 32. build39.25：Present dst 扫描地址解析 + 延后翻转 + queue 返回 1 修复（对齐/视频状态）（2026-12-18 19:0x）

### 32.1 39.24 上机结果

- child/外屏正常：`WaitMs=52/WaitResult=0`、`QChildConnected=1/Early=0`、`Sel=1/ActiveTarget=1/LinkTrained=1`、`VisSource1=1/DockVisible=1`、`Published=1`；`MpoCalls=10/MpoExternal=0/MpoPlane1=10/MpoEnabled1=9/MpoEnabled=0`（MPO 全在 external 之前/internal；external 后没走 MPO）。
- **A（Cfg=1）**：`PresentCalls=10`、`PresentBlt=1`、`PresentDma=1`、`PresentWindow=0`、`PresentFlipAfterCopy=1`、`PresentFlipHandled=1`、**`PresentFlipAddr=0xE91A0C00`**、`PresentFlipResult=0xC00000B5`、`PresentResultLast=0xC00000B5`；`PresentDstAddr=131072 (0x20000)`、`PresentSrcAddr=134283264 (0x8010000)`、`PresentDstPitch=5120`。
- **Video**：`QueueCalls=1`、**`QueueLast=1`**、`Pending=0`、`Displayed=0`、`Latched=0`、`VblankAck=1290`；`FlipCalls=1/ToDock=1/FlipEnter=10/Origin=2/Irql=0/Wait=0/Phase=1/Sync=0/VisOut=1/Last=0xC00000B5`、`Reject/Reason=0xDEAD`。
- **C（Cfg=3）**：`PresentFlipMode=3`、`PFHandled=0`、`PFAfter=0`、`PFResult=0xC00000BB`、`PresentBlt=1/PresentDma=1/PresentResult=0xC00000BB`；`MpoCalls=10/MpoExt=0/Prim=0`；`FlipCalls=2`；`DispAddr=0`——DWM 没回退，仍死磕 Present Blt。
- **root 1**：`QueueLast=1` 是 **`TG_DP_VIDEO_INVALID`**。`0xE91A0C00 & 0xFFF = 0xC00`（非 4K 对齐）；`tg_dp_video_queue` 的 `(address & 4095)` 检查直接 INVALID → `flip_action` Status=IO_DEVICE_ERROR (0xC00000B5) → Pending/Displayed 都为 0、`DispAddr=0`、TV 黑。
- **root 2**：A 的 Blt 后翻转用了 `Displayed/MpoAddr`（旧 MPO 扫描地址 0xE91A0C00），而 `PresentDstAddr` 记录的是 GDI shadow GPU VA 0x20000；没有把 Present 目标解析为扫描地址，也没有等 copy 完成。
- **C 为什么不回退**：C 只让 `DxgkDdiPresent` 返回 NOT_SUPPORTED；Dxgkrnl/DWM 仍继续 Present Blt，没落到 `SetVidPnSourceAddress`/MPO（`MpoExt=0/Prim=0`）。C 不可依赖；A 为主路径，B 供 Cfg=2 对照。

### 32.2 build39.25 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.24 基线；保留 Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child 等待、B15、2 sources/Clone 拒绝、link 重试）
- 构建脚本：`F:\switch-woa\build-kmd292.ps1` → `F:\switch-woa\build\kmd-dock-39.25\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.25\kit\tegragpurender\tegragpurender.sys`
  - size **459,680 B**
  - SHA-256 **`9CB3BE8AAD9E593880CF885007292FC689D146602DB4DAC9A0EE2400BC8006AC`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.25.patch`（196,853 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v262-dock-build3925.log`
- 11 个源文件 + `platform/t210_dp_video.c` 同步 `publish` 快照；`KmdBuild=3925`；canary **3925**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 32.3 改动（39.25 相对 39.24）

**1) `tg_dp_video_queue` 返回 1（INVALID）修复**

- `t210_dp_video.c` `queue()`：地址对齐从 **4095（4K）放宽到 255（256B）**；保留 `pitch`、`address<0x80000000`、`address>0x100000000-pitch*height` 检查。
- 依据：DWM 的 primary 是 256B 对齐但非 4K 对齐（0xE91A0C00）；`0xE91A0C00 & 0xFFF=0xC00` 原先被判 INVALID。放宽后 `QueueLast` 应回到 0（OK）。
- 新增视频状态 trace（IRQL-safe + poll flush）：`VideoReady`、`VideoModeW/H`、`VideoPitch`、`VideoAddrLow`（`Address&0xFFF`），配合 `QueueLast` 判读。

**2) Present dst 扫描地址解析（A 对齐 Present 目标）**

- `present.c` Blt 完成编码后：
  - `TgGpuGetScanoutSurface(&ad->Engine, dst->hDeviceSpecificAllocation, &dst_alloc)` 取 dst 布局；
  - `TgGpuResolveScanoutAddress(&ad->Tables, (UINT64)dst->AllocationVirtualAddress, dst_alloc.Buffer.bytes, &scan)` 解析扫描地址（`PresentDstAddr=0x20000` 是 GPU VA，通常不能直接解析）；
  - 若解析失败：**仅当 dst 布局与当前 dock mode（宽/高/pitch）匹配且 `MpoAddrLast` 存在**时，使用 `MpoAddrLast` 作 fallback（`PresentDstResolveFallback=1`）；否则 **不翻旧地址**，返回 `NOT_SUPPORTED`。
  - trace：`PresentDstScanAddr`、`PresentDstScanPitch`、`PresentDstResolveFallback`；与原 `PresentDstAddr/SrcAddr/DstPitch` 对照。
- **不再使用旧 `Displayed` 无条件翻转**；`PresentFlipAddr` 改为解析/匹配后的 dst 扫描地址（未来 `Displayed` 更新为新地址）。

**3) copy 完成后再翻（延后到 PASSIVE poll）**

- `Present` Blt 入队成功后不再立即 `TgGpuDockFlip`：设置 `PresentFlipPending=1`、`PresentFlipAddr=scan`、`PresentFlipPitch=scan_pitch`、`PresentFlipDeferred=1`、`PresentCopyDone=0`、`PresentFlipDue=now+100ms`、`PresentFlipAfterCopy=1`、`PresentFlipHandled=1`；返回 SUCCESS（copy 已入队）。
- `poll_port`（PASSIVE）在 `PresentFlipPending && now>=Due` 时调用 `TgGpuDockFlip(d->Adapter,&f,FALSE)`：成功则 `PresentCopyDone=1`、`PresentFlipDeferred=0`、`PresentFlipPending=0`；失败（BUSY/IO）则每 100ms 重试，最多 10 次（`PresentFlipTries`）。
- trace：`PresentCopyDone`（1=延后翻转已落地）、`PresentFlipDeferred`（1=等待中/0=完成或放弃）、`PresentFlipResult`、`PresentFlipAfterCopy`；`DockFlipCalls/FlipToDockCalls/FlipEnterCalls` 由 IRQL-safe 字段/poll flush。
- 说明：这是“入队后延迟 100ms 再翻”的软件完成近似，不是硬件 DMA fence；若 copy 仍未完成，下一 poll/下一帧继续；`PresentCopyDone=1` 表示 KMD 已发出翻转且视频层接受，不等于硬件逐像素完成。

**4) C 不依赖；B 可选；内屏不变**

- C（PresentFlipCfg=3）保留“Flip+Blt 都 NOT_SUPPORTED”，但 39.24 证明 OS 不回退，仅作对照；A 为主路径。
- B（PresentFlipCfg=2）仍为 Present Flip 直接 `TgGpuDockFlip`，Blt 走 A 的 dst 扫描地址+延后翻转；可无重启切 Cfg=2 对照。
- internal（`Dock.Selected=0`）：Present Flip/Blt 保持原逻辑（不额外翻转）。

**5) 保留**：39.24 全部（`PresentFlipCfg` 与 `PresentFlipMode` 分离、MPO 计数、IRQL-safe 字段/poll flush、300ms child 等待、B15、2 sources/固定 2 children/Clone 拒绝、link 重试、39.21 MPO/Present/visibility）；`KmdBuild=3925`；`KmdCanaryReset=3925`；`KmdCanary*` 3924→3925。

### 32.4 下个 boot 判读

- 加载：`KmdBuild=3925`；canary 全部 3925；`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`。
- **queue 修复**：`VideoReady` 应 1、`VideoModeW/H=1280/720`、`VideoPitch=5120`、`VideoAddrLow` 应为 0（若仍 0x?00 对齐放宽应放行）；`QueueLast` 应为 **0**（不再 1）；`QueueCalls` 增长；`Pending`/`Displayed`/`Latched` 应有值。
- **A（Cfg=0/1）Blt**：
  - `PresentBlt=1/PresentDma=1`；`PresentDstAddr=0x20000`（GPU VA）、`PresentSrcAddr`、`PresentDstPitch=5120`；
  - **`PresentDstScanAddr`**：解析成功时应为扫描地址（期望 0xE91A0C00 或新 dst 扫描地址）；`PresentDstResolveFallback=1` 表示走 MpoAddr fallback（dst 布局匹配）；若 `PresentDstScanAddr=0` 且 `PresentFlipAfterCopy=0/Result=NOT_SUPPORTED`：解析失败且布局不匹配，需看 `PresentDstAddr`/dst layout/`MpoAddr`；
  - 入队后：`PresentFlipAfterCopy=1`、**`PresentFlipDeferred=1`**、`PresentCopyDone=0`；随后 poll 翻转：**`PresentCopyDone=1`**、`PresentFlipDeferred=0`、`PresentFlipResult=0`、`PresentFlipAddr=PresentDstScanAddr`、`DockFlipCalls/FlipToDockCalls/FlipEnterCalls` 增长；
  - **`DispAddr`** 应变为 `PresentDstScanAddr`（新扫描地址）；`LatchAddr`/`Pending`/`Displayed` 更新；`VblankAck` 继续增长；**TV 出 1280×720**。
  - 若 `PresentDstScanAddr=0xE91A0C00`、`PresentCopyDone=1`、`QueueLast=0`、`Displayed`/`LatchAddr=0xE91A0C00` 且 `VblankAck` 增长但 TV 仍黑：视频层已接受该地址，查 DP 时序/内容（Present 写入的是否该 surface）；若 `PresentDstScanAddr` 是别的地址，`Displayed` 应等于它，TV 内容来自该地址。
- **B（Cfg=2）**：`PresentFlipMode=2`；Flip 走 `PresentFlipHandled=1/PresentFlipAddr=Displayed或MpoAddr`；Blt 走 dst 扫描地址+延后；对比 A/B 哪条出图。
- **C（Cfg=3）**：仍 NOT_SUPPORTED，OS 不回退（已知）；不作主路径。
- **MPO 29 vs 1**：`MpoExternalCalls/MpoPlane1Calls/MpoEnabled1Calls` 与 `MpoCalls` 对照；39.24 `MpoExt=0` 说明 external 后没走 MPO；若 A 出图，MPO 仅首帧/internal。
- **B15**：`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常；`PresentFlipCfg` 配置读回保持、`PresentFlipMode` 仅 trace。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 0xDEAD；以 TV 出 1280×720 + `PresentCopyDone=1` + `QueueLast=0` + `PresentDstScanAddr` 有效 + `DockDisplayedAddr`/`LatchAddr` 更新为准。

### 32.5 边界/未做

- **地址对齐**：`tg_dp_video_queue` 从 4K 放宽到 256B；若硬件实际要求 4K，`0xE91A0C00` 仍会被硬件拒绝（KMD 已放行，无法在 KMD 内验证）。备选：让 DWM primary 4K 对齐或翻 `aligned-down`（会移位，未做）。
- **`PresentDstScanAddr` 解析**：`PresentDstAddr` 是 GPU VA；`TgGpuResolveScanoutAddress` 期望系统物理/段偏移，直接传 VA 通常失败；失败时仅在 dst 布局与当前 mode 匹配时用 `MpoAddrLast` fallback（无身份绑定，存在“dst 非 Mpo 表面但布局相同”的风险；trace `PresentDstResolveFallback=1` 可见）。不匹配则返回 NOT_SUPPORTED、不翻旧地址。
- **copy 完成**：延迟 100ms 软件近似，无硬件 fence；若 copy 慢于 100ms，可能翻到未完成内容，下一帧/poll 重试；`PresentCopyDone` 仅表示翻转已发出并被视频层接受。
- **C** 不可依赖（OS 仍 Present Blt）；A 主路径；B 可对照；内屏保持原逻辑。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.25 未上机；以上为源码/编译验证与预期；**canary=3925，boot 前删除/预建 `KmdCanary*`**。

---

## 33. build39.26：Present dst 解析失败回退（Displayed/Mpo）+ A 不再 NOT_SUPPORTED + VideoReady 真实化（2026-12-18 19:1x）

### 33.1 39.25 上机结果

- 注：boot 后 `PresentFlipCfg=3`（之前 C 测试残留；后改回 1，PFM=1），A 下仍失败。
- 外屏：`Sel=1/ActiveTarget=1/LinkTrained=1`、`VisSource1=1/DockVisible=1`、`WaitMs=62/WaitResult=0`、`QChildConnected=1/Early=0`、`VblankAck=2217`。
- **A（Cfg=1）**：`PresentCalls=61`、`PresentBlt=1`、`PresentDma=1`、`PresentWindow=0`、**`PresentResultLast=0xC00000BB`**；`PresentDstAddr=0x20000`、`PresentDstPitch=5120`、`PresentSrcAddr=...`；**`PresentDstScanAddr=0`、`PresentDstScanPitch=0`、`PresentDstResolveFallback=0`**；`PresentFlipAfterCopy=0`、`PFHandled=0`、`PFAddr=0`、`PFResult=0xC00000BB`；`FlipCalls=0/ToDock=0/FlipEnter=56/Origin=2`；`VideoReady=0`、`VideoMode=0/0`、`VideoPitch=0`、`QueueCalls=0`、`QueueLast=0`、`Disp=0`、`Latch=0`；`MpoExternal=0`。
- **现象**：Present Blt copy **没有入队**（`After=0`），因为 dst 扫描地址解析失败且 fallback 未触发（`DstRb=0`）；DWM 收到 NOT_SUPPORTED 后一直重试 Present（Calls=61），DWM 卡死；`VideoReady=0/QueueCalls=0` 只是结果（flip 从未发生）。
- **原因**：
  - `TgGpuGetScanoutSurface` 对 Present 的 dst **GDI shadow**（`PresentWindow=0`，非 `DISPLAY_PRIMARY`）返回失败 → `dst_alloc` 全 0；
  - `TgGpuResolveScanoutAddress` 用 GPU VA `0x20000` 直接解析通常失败（期望系统物理/段地址）；
  - 39.25 fallback 条件要求 `dst_alloc.Width==mode->width && Height==... && Pitch==...`，而 `dst_alloc` 为 0 → 不触发（`DstRb=0`）；
  - 于是 `scan=0` → 返回 `NOT_SUPPORTED` → DWM 反复 Present Blt、copy 不入队、flip 不执行。
- **重要推测**：`PresentDstAddr=0x20000` 是 GPU VA，当前 `Displayed/MpoAddr=0xE91A0C00` 是同一/当前扫描主表面的物理/设备地址；DWM Present Blt 目标若就是该主表面，只需用 `Displayed` 翻即可；即使无法证明同一分配，也先让 Present 成功、翻 `Displayed/MpoAddr`，不让 DWM 卡死。

### 33.2 build39.26 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.25 基线；保留 Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child、B15、2 sources/Clone 拒绝、link 重试、queue 256B 对齐）
- 构建脚本：`F:\switch-woa\build-kmd294.ps1` → `F:\switch-woa\build\kmd-dock-39.26\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.26\kit\tegragpurender\tegragpurender.sys`
  - size **460,704 B**
  - SHA-256 **`CC97CEECF3317C773C097D1AE1A5EDAF67C891D1059E9678E117D9A351F78C3D`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.26.patch`（202,705 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v263-dock-build3926.log`
- 11 个源文件 + `platform/t210_dp_video.c` 同步 `publish` 快照；`KmdBuild=3926`；canary **3926**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 33.3 改动（39.26 相对 39.25）

**1) Present dst 解析全量 trace**

- `Present` Blt 完成编码后，对 dst 记录：
  - `PresentDstAllocSeg`（0；`DXGK_PRESENTALLOCATIONINFO` 无 segment 字段）、`PresentDstAllocOff`（`dst->AllocationVirtualAddress` = GPU VA）、`PresentDstAllocBytes`（`dst_alloc.Buffer.bytes`，获取失败时 0）、`PresentDstAllocWidth/Height/Pitch/Format`（`dst_alloc` 或 0）、`PresentDstGetStatus`（`TgGpuGetScanoutSurface` 返回）、`PresentDstResolveStatus`（`TgGpuResolveScanoutAddress` 返回）。
  - 用于区分：dst 是否是 GDI shadow（`GetStatus` 失败/宽度 0）、VA 能否解析（`ResolveStatus`）、是否走 fallback。

**2) fallback 放宽 + 不再返回 NOT_SUPPORTED（A/B Blt）**

- 解析失败（`scan=0`）时：
  - 若 `Displayed.Address` 非 0 → **用 Displayed 扫描地址**（`PresentDstResolveFallback=1`），pitch 取 `Displayed.Pitch`（否则 dst/destination pitch）；
  - 否则若 `MpoAddrLast` 非 0 → **用 MpoAddrLast**（`PresentDstResolveFallback=2`），pitch 取 dst/destination；
  - 两者都没有 → **仍返回 SUCCESS**（不返回 NOT_SUPPORTED），`PresentFlipPending=1`、`PresentFlipAddr=0`、`PresentFlipDeferred=1`、`PresentCopyDone=0`、`PresentFlipHandled=0`、`PresentFlipResult=STATUS_PENDING`、`PresentResultLast=SUCCESS`；poll 里重试解析（Displayed→MpoAddr）并延后翻转，最多 10 次；只有完全无地址时才最终 `Pending=0/CopyDone=0`，但 Present 本身已成功、DWM 不循环。
- 只有 **C（PresentFlipCfg=3）** 的 Blt 仍返回 NOT_SUPPORTED（对照用）；**A/B 的 Blt 绝不 NOT_SUPPORTED**。
- 翻 `Displayed/MpoAddr` 的语义：若 Present dst 就是当前扫描主表面（GPU VA 0x20000 映射到同一主表面），copy 已写入内容，翻 `Displayed` 即可显示；若 dst 实际是 GDI shadow 而非扫描主表面，则本版只保证 DWM 不卡死/翻转当前主表面，内容是否更新取决于 dst 是否主表面（trace `PresentDstGetStatus/AllocWidth/AllocOff` + `PresentDstScanAddr` 可判读）。

**3) `VideoReady` 真实化**

- 39.25 的 `VideoReady/VideoMode/Pitch` 只在 `flip_action` 里写，flip 未发生时永远 0。39.26 改为 **poll_port 每个 poll 从 `d->Video` 读取**：`VideoReady=d->Video.ready`、`VideoModeW/H=d->Video.mode->width/height`、`VideoPitch=Video.mode->width*4`；`QueueCalls/QueueLast` 由 `flip_action` 写。
- 因此即使 Present 暂未翻转，`VideoReady` 也能反映视频对象是否 start（39.25 现场 `VideoReady=0` 是“flip 从未执行”的表现，不一定是 video 未 start）。

**4) 保留**：39.25/39.24 全部（`PresentFlipCfg`/`PresentFlipMode` 分离、MPO 计数、IRQL-safe/poll flush、300ms child、B15、2 sources/固定 2 children/Clone 拒绝、link 重试、queue 256B 对齐、39.21 MPO/Present/visibility）；`KmdBuild=3926`；`KmdCanaryReset=3926`；`KmdCanary*` 3925→3926。

### 33.4 下个 boot 判读

- 加载：`KmdBuild=3926`；canary 全部 3926；`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`；确认 `PresentFlipCfg=1`（A）。
- **Present 解析**：
  - `PresentDstGetStatus`：若 dst 是 GDI shadow 预计失败（非 0）；`PresentDstAllocWidth/Height/Pitch` 反映 dst layout（若 GetStatus 失败则 0）；`PresentDstAllocOff=0x20000`、`PresentDstAllocBytes`、`PresentDstAllocFormat`；
  - `PresentDstResolveStatus`：预期非 0（GPU VA 不能直接解析）；`PresentDstScanAddr` 应= **`Displayed.Address`**（= `0xE91A0C00` 或当前值），`PresentDstResolveFallback=1`；若 Displayed=0 则 MpoAddrLast（fallback=2）；若仍 0 → `PresentFlipAddr=0`、`PresentFlipDeferred=1`、`PresentFlipResult=0x00000103`/PENDING、`PresentResult=0`，poll 会重试。
- **A/B Blt**：`PresentBlt=1/PresentDma=1`；`PresentResult`/`PresentResultLast` 应为 **0**（不再 0xC00000BB）；`PresentFlipAfterCopy=1`；`PresentFlipDeferred=1`→`PresentCopyDone=1`（poll 落地）、`PresentFlipDeferred=0`、`PresentFlipResult=0`、`PresentFlipAddr=PresentDstScanAddr`、`DockFlipCalls/FlipToDockCalls` 增长。
- **queue/video**：`VideoReady` 应=1（poll 直接读 `Video.ready`）；`VideoModeW/H=1280/720`、`VideoPitch=5120`、`VideoAddrLow` 0/0xC00（看是否放行）；**`QueueCalls>0`、`QueueLast=0`**；`DispAddr`/`LatchAddr` 应= `PresentDstScanAddr`（期望 0xE91A0C00）；`Pending` 清；`VblankAck` 增长；**TV 出 1280×720**。
- **若 PresentDstScanAddr=0xE91A0C00（fallback=1）、CopyDone=1、QueueLast=0、DispAddr/LatchAddr=0xE91A0C00、VblankAck 增长但 TV 仍黑**：说明视频层已接受该地址；问题在“Present copy 的目标（GDI shadow GPU VA 0x20000）是否真的写入了该主表面/内容”。下一步需在 Present 里把 shadow→当前主表面真正 copy（或确认 DWM 是否还应有 SetVidPnSourceAddress/MPO）；trace `PresentDstGetStatus/PresentDstAllocWidth/Height/Pitch`、`PresentDstScanAddr`、`DispAddr` 可判。
- **若 `PresentDstGetStatus` 成功且 `PresentDstResolveStatus=0` 且 `PresentDstScanAddr` 为新地址**（非 Displayed）：说明 dst 可解析且为不同主表面；flip 到新地址，`Displayed` 更新；TV 应显示。
- **若 `PresentDstScanAddr=0`、`DstRb=0`、`PresentFlipAddr=0` 持续**：Displayed 与 MpoAddr 都为 0（或 Present 在首帧前）；poll 会重试 10 次；看 `PresentFlipTries`/`PresentFlipDeferred`/`PresentFlipResult`；若 10 次后仍无地址，说明此时没有可翻的扫描主表面（需先有首帧 MPO/SetVid）。
- **C**：仍 NOT_SUPPORTED，OS 不回退；不作主路径（确认 Cfg=1）。
- **B（Cfg=2）**：`PresentFlipMode=2`；Flip 直接 `TgGpuDockFlip`；Blt 同样走 dst→Displayed/Mpo fallback + 延后翻转；可对照。
- **MPO 29 vs 1**：`MpoExternalCalls/MpoPlane1Calls/MpoEnabled1Calls` 与 `MpoCalls` 对照；39.25 external 后仍 `MpoExt=0`（MPO 全在 external 前/internal）。
- **B15**：`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常；`PresentFlipCfg` 配置读回保持、`PresentFlipMode` 仅 trace。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 0xDEAD；以 TV 出 1280×720 + `PresentResult=0` + `PresentCopyDone=1` + `QueueLast=0` + `PresentDstScanAddr` 有效 + `DispAddr/LatchAddr` 更新为准。

### 33.5 边界/未做

- dst 是 GDI shadow（`PresentWindow=0`，`TgGpuGetScanoutSurface` 失败）时无法从 KMD 侧拿到其物理扫描地址；本版用 `Displayed`（fallback=1）或 `MpoAddrLast`（fallback=2）翻当前主表面。**若 Present copy 实际写入 shadow 而非主表面，画面可能仍是旧帧/黑**；需要下一版在 Present 里追加 shadow→主表面 copy，或确认 DWM 的 Present dst 是否就是主表面（GPU VA 0x20000 映射关系）。trace 已可判读。
- 38.26 的 fallback 是“无条件优先 Displayed/Mpo”，不再要求 dst layout 匹配（39.25 的 `DstRb=0` 即因此）；因此存在翻错目标的风险；`PresentDstResolveFallback` 与 `PresentDstScanAddr`/`DispAddr` 可判。
- copy 完成仍是 100ms 软件近似（无硬件 fence）；`PresentCopyDone=1` 表示延后翻转被视频层接受。
- `PresentDstAllocSeg` 固定 0（`DXGK_PRESENTALLOCATIONINFO` 无 segment 字段）；`PresentDstAllocOff` 是 GPU VA（0x20000），不是物理地址。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.26 未上机；以上为源码/编译验证与预期；**canary=3926，boot 前删除/预建 `KmdCanary*`**。

---

## 34. build39.27：Present copy 目标重定向到扫描主表面（内容路径对齐）+ 格式/pitch trace（2026-12-18 19:2x）

### 34.1 39.26 上机结果（TV 出图但花）

- 外屏：`Sel=1/ActiveTarget=1/LinkTrained=1`、`VisSource1=1/DockVisible=1`、`WaitMs=62/WaitResult=0`、`QChildConnected=1/Early=0`。
- Present：`PresentCalls=12`、`Blt=1`、`Dma=1`、`PresResult=0`；`DstAddr=0x20000`、`DstGet=0xC000000D`、`DstResolve=0xC0000001`、`DstAllocW/H/P=0/0/0`；**`DstScan=0xE98E...`（=MpoAddr，DstRb=2）**；`After=1`、`CopyDone=1`、`Deferred=0`、`Tries=0`、`PFHandled=1`、`PFAddr=0xE98E...`、`PFResult=0`。
- 视频：`VideoReady=1`、`VMode=1280×720`、`VPitch=5120`、`QueueCalls=2`、**`QueueLast=0`**、`DispAddr=0xE98E...`、`LatchAddr=0xE98E...`、`VblankAck=920`；`FlipCalls=2/ToDock=2/Enter=13/Origin=2/VisOut=1/Last=0/Reject=0`；`MpoCalls=13/MpoExt=1`。
- **现象**：TV 有画面（顶部/底部 UI 和图标出现，中间大面积蓝色横纹、整屏花）；视频层已接受 0xE98E... 并 latch → 扫描/时序/对齐基本对。
- **根因**：Present Blt 的 copy 写的是 GDI shadow GPU VA **0x20000**；KMD 翻的是 `MpoAddr/Displayed` **0xE98E...**（扫描主表面）；copy 目标与扫描源不是同一块 → 扫描读到的内容损坏/错位；且 `DstGet/DstResolve` 失败，`DstRb=2`（仅翻 MpoAddr）。
- **补充线索**（用户照片）：非纯黑/旧帧，而是 UI 出现+中间蓝色横纹，像**帧内容/stride/format/MPO plane 格式或 copy 未完成**的混合；需同时核对 pipitch/format 与 copy 时机。

### 34.2 build39.27 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.26 基线；保留 fallback、Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child、B15、2 sources/Clone 拒绝、link 重试、queue 256B 对齐、39.21 MPO/Present/visibility）
- 构建脚本：`F:\switch-woa\build-kmd296.ps1` → `F:\switch-woa\build\kmd-dock-39.27\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.27\kit\tegragpurender\tegragpurender.sys`
  - size **461,728 B**
  - SHA-256 **`15E5BBD273C2D4A4D4A2ADC8163AF58048ED857C25580A667B889B6EA551A779`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.27.patch`（207,595 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v264-dock-build3927.log`
- 11 个源文件 + `platform/t210_dp_video.c` 同步 `publish` 快照；`KmdBuild=3927`；canary **3927**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 34.3 改动（39.27 相对 39.26）

**1) Present Blt copy 目标重定向（核心：内容写到扫描主表面）**

- 在 `tg_gpu_present_blit` 初始化**之前**解析/选择扫描地址：
  - `TgGpuGetScanoutSurface(dst)` + `TgGpuResolveScanoutAddress(VA)`；失败时按 39.26 fallback：`Displayed.Address`（1）→ `MpoAddrLast`（2）；
  - 若得到 `scan` 且 `surface_va(c, scan, destination.Buffer.bytes)` 通过（即该扫描地址可作为 GPU VA 使用），将 **`copy_dst_va = scan`**；否则 `copy_dst_va = dst->AllocationVirtualAddress`（shadow）且 `scan=0`（后续只走 pending/retry）。
- 之后的 **`surface_va` 校验、重叠校验、`tg_gpu_encode_present_copy` / halfturn 的 destination 全部改用 `copy_dst_va`** → external 时 GPU copy 直接 **src(backbuffer) → scan(MpoAddr/Displayed)**；不再写 shadow 后翻旧主表面。
- 说明/方向：**Present Blt 的 copy 由“src→shadow”改为“src→扫描主表面”**；不再做额外 shadow→primary 的第二次 copy（等价于“把 Present Blt 的 copy 目标直接改成主表面”）。若 `scan` 不可作为 GPU VA（`surface_va` 失败），退回写 shadow，并只 arm pending（不翻旧地址）；**不会返回 NOT_SUPPORTED**（A/B）。
- trace：`PresentShadowToPrimary`（1=copy 目标已重定向到扫描主表面/0=仍写 shadow）、`PresentCopySrc`（backbuffer VA）、`PresentCopyDst`（实际 GPU copy 目标 = scan 或 shadow VA）、`PresentCopyStatus`（copy 编码结果）；仍保留 `PresentDstAddr`（shadow VA）、`PresentDstScanAddr`（解析/falback 的扫描地址）、`PresentDstScanPitch`、`PresentDstResolveFallback`、`PresentDstGetStatus/ResolveStatus`、`PresentDstAlloc*`。
- `PresentFlipAddr=PresentDstScanAddr`；poll 延后翻转（100ms）不变，`PresentCopyDone=1` 表示翻转到该 scan 地址成功。

**2) 格式/pitch trace（核对花屏是否 format/stride 不一致）**

- 新增 trace（IRQL-safe/poll flush）：`DstFormat`（Present dst/shadow format）、`DisplayedFormat`（`Displayed.Format`）、`MpoFormat`（最近一次 MPO 的 `allocation.Format`）、`MpoPitch`（最近一次 MPO 的 `scanout.Storage.pitch`）；`PresentDstAllocPitch`、`PresentDstScanPitch`、`PresentDstPitch` 保留。
- `set_primary_mpo` 记录 `MpoFormatLast=allocation.Format`、`MpoPitchLast=scanout.Storage.pitch`；`present.c` 记录 `DstFormat=destination.Format`、`DisplayedFormat=Displayed.Format`。
- 判读用：若 `MpoPitch != PresentDstPitch`（当前应都 5120）或 `MpoFormat != DstFormat`，则 copy 的 stride/format 与 MPO plane 不一致，是花屏来源；若一致，花屏更可能是 copy 未完成/MPO 仍叠旧 plane/平面格式（X8 vs A8）等。

**3) copy 完成时机**

- 保留 39.25/39.26 的 100ms 延后 + poll `PresentFlipTries` 重试；copy 与 flip 现在在同一 DMA 包中（copy 先入队，flip 延迟 100ms），不额外加硬件 fence；`PresentCopyDone=1` 表示翻转被视频层接受。
- 若仍花：下一步可改为在 DMABUF/提交完成（fence/中断）后 flip，或把 `tg_dp_video` latch 与 Present copy 完成关联；trace `PresentFlipTries`/`PresentCopyDone`/`QueueLast`/`VblankAck` 可判。

**4) 保留**：39.26 全部（fallback、A/B Blt 不 NOT_SUPPORTED、VideoReady、Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child、B15、2 sources/固定 2 children/Clone 拒绝、link 重试、queue 256B 对齐）；`KmdBuild=3927`；`KmdCanaryReset=3927`；`KmdCanary*` 3926→3927。

### 34.4 下个 boot 判读

- 加载：`KmdBuild=3927`；canary 全部 3927；`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`；`PresentFlipCfg=1`（A）。
- **内容路径（关键）**：
  - `PresentShadowToPrimary` 应=**1**；`PresentCopySrc=0x8010000` 左右（backbuffer VA）；`PresentCopyDst`=**`PresentDstScanAddr`（0xE98E.../MpoAddr）**（不再是 0x20000）；`PresentCopyStatus=0`；`PresentResult/PresentResultLast=0`；
  - `PresentDstScanAddr`=0xE98E...（`DstRb=2` fallback 到 Mpo/Displayed）、`PresentDstAddr` 仍 0x20000（DWM 给的 shadow）；
  - `PresentCopyDone=1`、`PresentFlipDeferred=0`、`PresentFlipAddr=0xE98E...`、`DockFlipCalls/FlipToDockCalls` 增长；`QueueLast=0`；`DispAddr/LatchAddr=0xE98E...`；`VblankAck` 增长；
  - **TV 应显示清晰 1280×720 桌面**（若 copy 正确写到扫描主表面）。
- **若仍花**（UI+横纹）：核对
  - `MpoFormat` vs `DstFormat` vs `DisplayedFormat`；`MpoPitch` vs `PresentDstPitch` vs `PresentDstScanPitch`；若 pitch/format 不一致 → copy 按错误 stride/format 写主表面（下一版用 MPO 的 pitch/format 初始化 blit / 做颜色转换）；
  - `PresentShadowToPrimary=0`（surface_va 对 scan 失败）→ 仍写 shadow、翻旧主表面，会花/旧；需让 scan 可作为 GPU VA 或改用 shadow→primary 两段 copy；
  - `PresentCopyDone=1` 但 `PresentFlipTries/Fences` 未完成 → copy 尚未写完就翻（需硬件 fence/延后更多）；
  - DWM 是否在 Present 后仍用 MPO 旧 plane 叠加（`MpoCalls/MpoEnabled1/MpoAddr` 与 `PresentCopyDst`/`DispAddr` 对照）；若 MPO plane 仍指向旧地址/旧 format，需在 Present 后更新/禁用 MPO plane 或让 DWM 走 SetVid。
- **若黑屏/GPU 异常**：`PresentCopyDst` 若是 MpoAddr 物理地址而非 GPU VA（surface_va 只做范围检查，无法证明映射），直接 GPU copy 可能写错/触发异常；看 `PresentCopyStatus`、`PresentShadowToPrimary`、`FlipCalls`、`QueueLast`；必要时回退 39.26（写 shadow、翻 Mpo）或改为 shadow→primary 二次 copy。
- **C（Cfg=3）**：仍 NOT_SUPPORTED，OS 不回退；A 主路径；B（Cfg=2）Flip 直接翻，Blt 同走新 copy 目标。
- **MPO 29 vs 1**：`MpoExternalCalls/MpoPlane1Calls/MpoEnabled1Calls` 与 `MpoCalls`；39.26 `MpoExt=1`，external 后 MPO 仅少量；Present copy 重定向后 MPO 旧 plane 是否覆盖/叠加需看 `MpoFormat/Pitch/Addr` 与 `DispAddr`。
- **B15**：`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常；`PresentFlipCfg` 配置读回保持、`PresentFlipMode` 仅 trace。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 0xDEAD；以 TV 清晰 1280×720 + `PresentShadowToPrimary=1` + `PresentCopyDst=PresentDstScanAddr` + `PresentCopyDone=1` + `QueueLast=0` 为准。

### 34.5 边界/未做

- **copy 方向**：本版把单次 GPU copy 的 dst 从 shadow 改为扫描主表面（`copy_dst_va=scan`）；**不更新 GDI shadow**（DWM 的 shadow 可能仍是旧内容，通常不影响扫描；若 DWM 依赖 shadow 回读需另处理）。
- **MpoAddr 作为 GPU VA 的前提**：`surface_va` 仅检查范围（`<TG_GPU_VA_LIMIT`、非 internal），不能证明 MpoAddr 在 GPU VA 页表中映射；若物理地址与 GPU VA 不 1:1，GPU copy 会写错/fault。trace `PresentShadowToPrimary/PresentCopyDst/PresentCopyStatus` 可判；若异常需改为 shadow→primary 二次 copy（用同一引擎）或把 MPO primary 映射成已知 VA。
- **pitch/format**：当前 blit plan 仍用 `destination.Pitch`（shadow，5120）与 `destination.Width/Height`；若 `MpoPitch`/`MpoFormat` 与 shadow 不同，copy 到主表面时 stride/format 会不一致 → 花屏；本版只加 trace 未改 plan；下版按 `MpoPitch/MpoFormat`（或 `Displayed`）初始化目的面/做格式转换。
- **copy 完成**：仍 100ms 软件近似 + 无硬件 fence；`PresentCopyDone=1` 不代表逐像素完成；若 copy 慢于 100ms 仍可能花/半帧；下版可等提交 fence/完成中断。
- **MPO 旧 plane**：本版只改 Present copy 目标，不改 MPO plane 内容/格式；若 MPO 在 Present 后仍叠旧 plane，需在 Present 后更新 MPO 或让 DWM 走 SetVid。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.27 未上机；以上为源码/编译验证与预期；**canary=3927，boot 前删除/预建 `KmdCanary*`**。

---

## 35. build39.28：Present copy 用扫描主表面几何（pitch 5120）+ 默认 B/配置每调用读取 + A/B/C 独立 trace（2026-12-18 19:4x）

### 35.1 39.27 上机结果

- 第一次 V3 成功（external）：`ShadowToPrimary=1`、`CopySrc=0x8010000`、`CopyDst=0xE98E...`、`CopyStatus=0`、`DstScanP=5120`、**`DstP=2880`**、`DstFmt=21`、`MpoFmt=21`、**`MpoPitch=2880`**、`DispFmt=0`；`QueueCalls=1/QLast=0`、`CopyDone=1`、`PFResult=0`、`FlipCalls=1`、`DispAddr/LatchAddr=0xE98E...`；**TV 花**。
- 之后外屏被 OS 回退（`Sel=0/B15Target0=1`），再 V3 遇 `LinkFailures=1`；显示器重新上电后 V3 成功但这次 **DWM 走 Present Flip**（`PresentBlt=0/Dma=0`、`PresentFlip=1`、`PresResult=0`、`PFHandled=0`、`PFAddr=0`、`FlipCalls=0`）；A 对 NOT_SUPPORTED 不回退，几秒后 OS 又把外屏切回内屏。
- 切 B：`PresentFlipCfg=2`（读回 2），但 **`PresentFlipMode=1`、`PFHandled=0`、`PFResult=0`、`FlipCalls=0`、`PresentFlip=1`、`PresResult=0`**；B 分支没生效/没翻；`LinkFailures=2`、`Sel=1` 但 `DispAddr=0/VblankAck=742`。
- **根因**：
  1. **pitch 用错**：Present copy plan 用 shadow 的 `destination.Pitch=2880`（`DstP=2880`），而扫描主表面 `DstScanP=5120` → copy 按错误 stride 写入主表面 → 花屏；`MpoPitch=2880` 也提示 MPO 记录的 pitch 与扫描 5120 不一致（可能 stale/旧 plane；需 trace 对照）。
  2. **配置/默认**：`PresentFlipCfg` 默认 0 → A（回退到 NOT_SUPPORTED）；39.27 中 `PresentFlipCfg=2` 时仍出现 `PFM=1/PFHandled=0`，说明 B 未走到/配置读取路径不可靠；A 在 DWM 只走 Present Flip 时导致 OS 回退，B 应作为默认。
  3. `keep` 保不住是 OS 自己回退，不是 apply 自动回退；`B15Target0=1` 正常。

### 35.2 build39.28 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.27 基线；保留 fallback、Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child、B15、2 sources/Clone 拒绝、link 重试、queue 256B 对齐）
- 构建脚本：`F:\switch-woa\build-kmd298.ps1` → `F:\switch-woa\build\kmd-dock-39.28\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.28\kit\tegragpurender\tegragpurender.sys`
  - size **462,240 B**
  - SHA-256 **`32222CA9932CA00B998C12BA776D2942E7FAFDB687F4870AEC0F4D09621D661A`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.28.patch`（211,185 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v265-dock-build3928.log`
- 11 个源文件 + `platform/t210_dp_video.c` 同步 `publish` 快照；`KmdBuild=3928`；canary **3928**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 35.3 改动（39.28 相对 39.27）

**1) Present Blt copy 使用扫描主表面几何（pitch 5120）**

- `present.c` 新增 `dest_w/dest_h/dest_pitch/dest_format`（默认 shadow 的 `destination.*`）；当 copy 目标重定向到扫描主表面（`shadow_to_primary=1`）时：
  - `dest_w/dest_h` 取当前 dock `ActiveMode` 的宽/高（1280×720）；
  - `dest_pitch = scan_pitch`（= `Displayed.Pitch` / fallback 5120；不再用 shadow 的 2880）；
  - `dest_format = MpoFormatLast`（否则 `dst_alloc.Format`/`destination.Format`；当前 21）；
  - `tg_gpu_present_blit_init` 的 destination surface 用 `dest_w/h/pitch`，`opaque` 用 `source.Format` + `dest_format`；
  - `tg_gpu_encode_present_copy` 的 destination 仍是 `copy_dst_va`（scan），但 stride 用 `dest_pitch`（5120）；`destination.Buffer.bytes` 仍用于范围/重叠校验。
- 新增 trace（poll flush）：**`PresentCopyPitch`**（copy 实际目标 stride）、**`PresentCopyFormat`**；与 `PresentDstPitch`（shadow 2880）、`PresentDstScanPitch`（5120）、`MpoPitch`、`DstFormat/MpoFormat/DisplayedFormat` 对照。
- `DstFmt=21 / MpoFmt=21` 一致说明 format 相同；`DisplayedFmt=0` 是 `Displayed.Format` 未设置（trace 值，不是错误）；`MpoPitch=2880` 若在 39.28 仍出现，需看它是否 stale/来自其它 MPO phase（与 copy dst 5120 不一致会导致花）。

**2) A/B/C 与默认 B：配置每调用读 + 独立 trace + Flip 不返回 NOT_SUPPORTED（B）**

- `TgGpuQueryPresentFlipCfg`：
  - **默认 B**：`PresentFlipCfg` 缺失/0/2/其它 → **B**；`1` → **A**；`3` → **C**；
  - 每次 `Present` 调用 PASSIVE 读取（无缓存）；非 PASSIVE/读取失败 → **B**（默认，不再 A）；
  - 映射：`cfg=1 → mode 1(A)`、`cfg=3 → mode 3(C)`、其余 → `mode 2(B)`。
- 新增 trace：**`PFModeRead`**（本次读到的 cfg 值）、**`PFAction`**（1=A 拒绝 Flip、2=B 直接翻、3=C 拒绝、4=B 无地址 pending、0=internal/无外屏）；`PresentFlipMode`（1=A、2=B、3=C）保留。
- **B（默认）**：external Present Flip 直接用最近 `Displayed.Address`（否则 `MpoAddrLast`）和 pitch 调 `TgGpuDockFlip`；`PFAction=2`、`PFHandled=1`、`FlipCalls/FlipToDockCalls` 增长；若地址为 0，`PFAction=4`、`PresentFlipPending=1`（poll 重试），**返回 SUCCESS，不返回 NOT_SUPPORTED**。
- **A（仅 cfg=1，测试）**：external Present Flip 返回 `NOT_SUPPORTED`（`PFAction=1/PFHandled=0`）；Blt 仍走新 copy 目标 + 延后翻转；仅用于验证。
- **C（cfg=3）**：Flip 和 Blt 都 `NOT_SUPPORTED`（`PFAction=3`）；OS 不回退（已知），仅对照。
- Blt 的 cfg 映射也改为 `1=A、3=C、其余=B`（默认 B）；`PFModeRead/PFAction` 同步写。
- internal（`Dock.Selected=0`）：保持原 SUCCESS；`PFAction=0`。

**3) 保留**：39.27 全部（copy 目标重定向、fallback=2、A/B Blt 不 NOT_SUPPORTED、VideoReady、Cfg/PFM 分离、MPO 计数、IRQL-safe、300ms child、B15、2 sources/固定 2 children/Clone 拒绝、link 重试、queue 256B 对齐）；`KmdBuild=3928`；`KmdCanaryReset=3928`；`KmdCanary*` 3927→3928。

### 35.4 下个 boot 判读

- 加载：`KmdBuild=3928`；canary 全部 3928；`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`；`Sel=1/LinkTrained=1`。
- **配置**：默认（不设 `PresentFlipCfg` 或=0/2）→ **B**：`PresentFlipMode=2`、`PFModeRead=0/2`、`PFAction`=2（Flip 直接翻）或 4（无地址 pending）；`PresentFlipCfg=1` → A：`PFM=1/PFModeRead=1/PFAction=1`、`PFHandled=0/PFResult=0xC00000BB`；`3` → C。
- **B（默认）Present Flip**：`PresentFlip=1`；`PFModeRead=2`；`PresentFlipMode=2`；**`PFAction=2`**；**`PresentFlipHandled=1`**；`PresentFlipAddr=Displayed/MpoAddr`（0xE98E...）；`PresentFlipResult=0`；**`FlipCalls/FlipToDockCalls` 增长**；`DispAddr/LatchAddr` 更新；`VblankAck` 增长；TV 应显示。
- **B Blt**：`PresentBlt=1/PresentDma=1`；`PresentShadowToPrimary=1`；`PresentCopyDst=PresentDstScanAddr`（0xE98E...）；**`PresentCopyPitch=5120`**（不应是 2880）；`PresentCopyFormat=21`；`PresentDstPitch`（shadow，可能 2880）、`PresentDstScanPitch=5120`、`MpoPitch` 对照；`PresentCopyStatus=0`、`PresentCopyDone=1`、`PFResult=0`；TV 应清晰 1280×720。
- **若仍花**：
  - `PresentCopyPitch` 若仍 2880 → `shadow_to_primary` 未成立/`scan` 为 0（看 `PresentShadowToPrimary`/`PresentDstScanAddr`）；
  - `MpoPitch=2880` 而 `PresentCopyPitch=5120` → MPO plane 记录的 pitch 与扫描不一致（可能 stale/旧 plane）；需确认 MPO 实际 plane pitch/format，必要时在 Present 后更新/禁用 MPO 或让 DWM 走 SetVid；
  - `DstFormat/MpoFormat` 不一致 → 颜色/像素格式问题；`DisplayedFormat=0` 只是未记录；
  - copy 完成：`PresentCopyDone=1` 但可能 100ms 未等完；看 `PresentFlipTries`/`QueueLast`/`VblankAck`；必要时加 fence。
- **若 B Flip 仍 `PFM=1/PFHandled=0`**：看 `PFModeRead`（读到 1？）、`PFAction`、`PresentFlipCfg` 注册表实际值；`TgGpuQueryPresentFlipCfg` 现每调用读、非 PASSIVE 回 B；若 `PFModeRead=2` 但 `PFM=1` 则检查 trace/字段 flush；若 `PFModeRead=1` 则注册表值/路径不对（确认 `Parameters\PresentFlipCfg`）。
- **若 OS 回退外屏**：`Sel=0/B15Target0=1`；`keep` 保不住是 OS 行为；B 默认应减少因 A 拒绝 Flip 导致的回退。
- **A（cfg=1）**：仅测试；`PFAction=1/PFHandled=0/PFResult=0xC00000BB`，OS 可能回退；不要用于正常出图。
- **C（cfg=3）**：`PFAction=3`、Flip/Blt 均 NOT_SUPPORTED；OS 不回退（已知）。
- **MPO 29 vs 1**：`MpoExternalCalls/MpoPlane1Calls/MpoEnabled1Calls` 与 `MpoCalls`；`MpoFormat/Pitch/Addr` 与 `PresentCopyDst/DispAddr` 对照。
- **B15**：`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常；`PresentFlipCfg` 配置读回保持、`PresentFlipMode` 仅 trace。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`。
- `DockLinkFailures` 显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 0xDEAD；以 TV 清晰 1280×720 + `PFModeRead=2/PFM=2/PFAction=2/PFHandled=1/FlipCalls>0` + `PresentCopyPitch=5120` + `PresentCopyDone=1` 为准。

### 35.5 边界/未做

- **`MpoPitch=2880` 未改**：本版只让 copy 用扫描几何 5120；若 MPO plane 自身确实按 2880 扫描，则 copy 5120 与扫描 2880 仍不一致；需确认 MPO 实际 plane pitch/format（下一版按 Mpo 实际值/更新 MPO plane 或让 DWM 走 SetVid）。
- **A/B 配置**：B 默认；A 仅 cfg=1；C 仅 cfg=3；`TgGpuQueryPresentFlipCfg` 每调用 PASSIVE 读；非 PASSIVE/读取失败回 B；旧 39.27 的 `PresentFlipCfg=2` 现在明确映射 B（`PresentFlipMode=2`）。
- **copy 目标**：仍将单次 GPU copy dst 重定向到扫描地址（MpoAddr/Displayed）；不更新 shadow；MpoAddr 作为 GPU VA 仅靠 `surface_va` 范围检查（不证明页表映射）；format 用 `MpoFormatLast`，pitch 用 `scan_pitch`；若 `MpoFormatLast=0` 则用 dst_alloc/destination format。
- **copy 完成**：仍 100ms 软件近似，无硬件 fence；`PresentCopyDone=1` 表示翻转被视频层接受。
- **`DisplayedFormat=0`**：`Displayed.Format` 未设置；只作 trace，不代表实际扫描 format；实际 MPO format 看 `MpoFormat`/`DstFormat`。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.28 未上机；以上为源码/编译验证与预期；**canary=3928，boot 前删除/预建 `KmdCanary*`**。

---

## 36. build39.29：诊断 DWM 不 Present / 链路随后失败——PresentSource/Gdi/Pid + 链路快照 + poll 容错 + 激活后首帧保活（2026-12-18 19:5x）

### 36.1 39.28 上机结果（B/A 都试；external 后 DWM 不再 Present；几秒后 LinkFailures/OS 回退）

- boot：`WaitMs=62/WaitResult=0`、`QChildConnected=1/Early=0`、`Cfg=2`。
- V3 后：`Sel=1/ActiveTarget=1/LinkTrained=1`、`LinkFailures=0xDEAD`→后为 `1`；`PFModeRead=2/PFM=2`，**`PFAction=0`、`PFHandled=0`、`Blt=0`、`Dma=0`、`Flip=1`、`PresResult=0`、`PresCalls=137/140`（全是 external 前/internal）**；`FlipCalls=0`、`DispAddr=0`、`VblankAck=671`。
- 切 `Cfg=1` 后 V3：`Cfg=1`，`PFModeRead/PFM` 仍 2（外屏后无 Present 调用，trace 为旧值）；随后 `Sel=0/B15Target0=1`、`LinkFailures=1`、`PresCalls=3`。
- 重启 DWM 无效；`keep` 存在但 OS 自己回退；`B15Target0=1` 正常。
- 对比：**39.26 是唯一出过 TV 画面（花）的版本**（A 下 DWM 走 Present Blt）；39.27/28 把 copy 改对后 DWM 反而不再提交外屏 Present。
- **根因候选（本版重点判读/修复）**：
  1. **链路 poll 失败过早 retire**：`poll_port` 的 `failed:` 无条件 `cache_disconnected`+`retire`；V3 后 `LinkFailures=1` 即来自 poll 的 `tg_dp_link_step` 失败（或 online 失败）。DWM 尚未 present 外屏 → 显示器无有效视频/进入睡眠 → `tg_dp_link_step` 首次失败 → 立即 cache_disconnected/retire → OS 认为外屏掉线，自己回退到内屏（B15Target0=1）→ DWM 更不会 present。这是“DWM 不 Present → 链路失败 → OS 回退”的鸡生蛋循环，不是 pitch 问题。
  2. **激活后没有首帧**：`TgGpuDockSetTarget` publish 时清空 `Displayed/Pending`，DWM 未及时 present 时 `tg_dp_video` 没有任何有效帧；显示器可能休眠/链路 step 失败。
  3. `PFAction` 只在 Present 内写，外屏后没有 Present → 一直是 0（trace 为 internal 旧值）；需要 `PresentSource/Gdi/Pid` 与 `PresentExternalCalls` 判断 DWM 到底有没有在 source1 上 Present。
- **不是** `PresentFlipCfg/PFM` 或 A/B 分支本身的问题（外屏后根本没进 Present）；`B15Target0=1` 是 OS 回退，不是 apply 自动回退。

### 36.2 build39.29 产物

- 工作源：`F:\switch-woa\repos\mesa-switch-woa-b3910\`（39.28 基线；保留 B 默认、每调用读配置、copy pitch 5120、Cfg/PFM 分离、IRQL-safe、300ms child、B15、2 sources/Clone 拒绝、link 重试、39.21 MPO/Present/visibility）
- 构建脚本：`F:\switch-woa\build-kmd300.ps1` → `F:\switch-woa\build\kmd-dock-39.29\`
- 二进制：`F:\switch-woa\build\kmd-dock-39.29\kit\tegragpurender\tegragpurender.sys`
  - size **464,288 B**
  - SHA-256 **`CC1D55FF6D8B458F0DEF7A576E1BEEA56C93838CD229FF5E60E43C358C90D87B`**
  - `build rc=0`；无 error/warning；`signtool` 成功；`Get-AuthenticodeSignature=UnknownError`
- Patch：`F:\switch-woa\patches\dock-kmd-build39.29.patch`（217,680 B；已同步 `publish/patches/`）
- 日志：`F:\switch-woa\build\v266-dock-build3929.log`
- 11 个源文件 + `platform/t210_dp_video.c` 同步 `publish` 快照；`KmdBuild=3929`；canary **3929**；SB/swbatt 未改；未部署/未重启/未改卡/未 push。

### 36.3 改动（39.29 相对 39.28）

**1) 澄清 DWM 到底在哪个 source present（PresentSource/Gdi/Pid）**

- `present.c` 新增 trace/字段（IRQL-safe + poll flush）：
  - `PresentSource`：`pPresentMultiPlaneOverlayInfo->VidPnSourceId`（MPO Present 时 0/1）；Blt/普通 Flip 无 source 字段时为 **-1**；
  - `PresentGdi`：`c->Flags.GdiContext`（1=GDI 上下文/0=窗口/DWM 上下文）；
  - `PresentPid`：`PsGetCurrentProcessId()`（DWM 进程 PID）；
  - `PresentSource0Calls` / `PresentSource1Calls` / `PresentExternalCalls`：按 source/Present 时 `Dock.Selected` 累计。
- 结合已有 `PresentCalls/PresentBlt/PresentDma/PresentFlip/PresentFlags`、`PFModeRead/PFAction/PFHandled/FlipCalls`，可判：
  - DWM 是否在 source1 上 Present（`PresentSource=1` 或 `PresentExternalCalls` 增长）；
  - DWM 是否仍在 source0（`PresentSource=0`）或根本没 Present（`PresentSource=-1`、`PresentExternalCalls` 不增）；
  - `PresentPid` 是否 DWM；`PresentGdi` 是否 GDI/窗口路径。
- 已有 `PrimCalls/PrimSource/PrimAddr/PrimResult`（SetVidPnSourceAddress）、`VisSource/VisVisible/VisApplied/VisIgnoredSource/VisSource1`（Visibility）、`DockSetTarget* / DockActiveSource / ActiveTarget / ActiveSource`（SetTarget）继续保留；本版用来对照：若 `PresentSource` 不增而 `PrimCalls` 也为 0，则 OS/DWM 没把 source1 当主 surface；若 `PrimCalls` 增长而 `Present` 不增，则 DWM 停在 SetVid 阶段。

**2) 链路失败快照 + poll 容错（修“DWM 不 Present → 链路失败 → OS 回退”循环）**

- `poll_port` 的 `failed:` 增加快照（IRQL-safe + poll flush）：
  - `DockLinkStage`（1=poll 失败，2=SetTarget 失败）、`DockFailDesiredMode/ActiveMode/Published/Selected/Trained/Hpd/Edid`、`DockLinkPollFailures`；原有 `DockPollStage/DockLinkStep/DockLastStatus/DockLinkFailures/DockLinkRetryMs` 保留。
- **容错**：当 `Published && Selected && LinkFailures < 3` 时，`poll_port` 的 link-step/online 失败**不再立即 `cache_disconnected`/`retire`**：递增 `LinkFailures`、记录 `DockLinkPollFailures`、返回并等下一 poll 重试；第 4 次连续失败才走原 `cache_disconnected`+`retire`。目的：避免显示器短暂无视频/睡眠导致的首次 `tg_dp_link_step` 失败立刻被 OS 当成拔线 → 回退。
- HPD 真掉线/多次失败仍会正常 retire（原逻辑保留）。

**3) 激活后首帧保活（避免显示器在 DWM 首帧前休眠）**

- `TgGpuDockSetTarget` 成功激活 external（publish 之后）时，若 `MpoAddrLast` 非 0：用 `MpoAddrLast`、当前 mode pitch（`width*4`）、`Visible=TRUE` 调一次 `TgGpuDockFlip(a,&kf,FALSE)`，trace `DockKeepFrame=1`、`DockKeepFrameResult`。
- 目的：`publish` 清空 Displayed/Pending，DWM 未及时 present 时也给显示器一个有效帧，避免“无视频→显示器睡眠→link step 失败→poll retire→OS 回退”的循环；`MpoAddrLast=0` 时不发（trace 0）。
- 若该帧被 latch，`DockDisplayedAddr=0xE98E...`、`VblankAck` 增长；DWM 随后 Present 会覆盖为最新内容。

**4) 保留**：39.28 全部（B 默认、每调用读配置、copy pitch 5120、Cfg/PFM 分离、copy 目标重定向、`VideoReady`、MPO 计数、IRQL-safe、300ms child、B15、2 sources/固定 2 children/Clone 拒绝、link 重试、queue 256B 对齐）；`KmdBuild=3929`；`KmdCanaryReset=3929`；`KmdCanary*` 3928→3929。

### 36.4 下个 boot 判读

- 加载：`KmdBuild=3929`；canary 全部 3929；`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`；`Sel=1/ActiveTarget=1/LinkTrained=1`；`Cfg` 默认/2（B）。
- **激活后首帧保活**：`DockKeepFrame=1`、`DockKeepFrameResult=0`（若 `MpoAddrLast=0` 则 0）；`DockDisplayedAddr=0xE98E...`、`DockVideoLatchedAddr` 更新、`VblankAck` 增长、`QueueLast=0`；`FlipCalls` 应≥1。
- **DWM 是否 Present**：
  - `PresentSource`：MPO Present 时为 0/1；Blt/普通 Flip 为 -1；`PresentExternalCalls` 是否增长（external active 后）；`PresentPid` 是否 DWM；`PresentGdi` 是否 GDI/窗口；
  - 若 `PresentSource=1` 或 `PresentExternalCalls` 增长：DWM 已在 source1 Presentation；B 下 `PFModeRead=2/PFM=2/PFAction=2/PFHandled=1/FlipCalls>0` 或 Blt 下 `PresentBlt=1/ShadowToPrimary=1/PresentCopyPitch=5120/CopyDone=1`；TV 应显示。
  - 若 `PresentSource=0`：DWM 仍在 source0 Present；看 `PrimCalls/PrimSource/ActiveTarget/ActiveSource/VisSource1/SetTargetSource`，OS 是否把 source1 当主；可能需检查 `QDC`/SetTarget/Vis 时序。
  - 若 `PresentSource=-1` 且 `PresentExternalCalls` 不增：DWM 没在 source1 上 Present（也没走 MPO/Blt）；`PrimCalls` 是否为 0；看 `DockLinkFailures`/`DockFail*` 是否已经回退（若 `Sel=0/B15Target0=1` 则 OS 已回退）。
- **链路为什么失败**：
  - `DockLinkPollFailures` 增长、`DockLinkFailures` 增长但 `Sel=1/Published=1` 保持 → poll 容错生效（暂时 link-step 失败未 retire）；若 `DockLinkPollFailures>3` 后 `Sel=0/B15` → 连续失败退休（看 `DockFailDesiredMode/ActiveMode/Published/Selected/Trained/Hpd/Edid`、`DockLinkStep`、`DockPollStage`、`DockLastStatus`）。
  - 若 `DockFailPublished=1/Selected=1/Trained=1/HPD=1/EDID=1` 且 `DockLinkStage=1`：link-step 失败发生在已发布/选中/培训/有 EDID 状态 → 更像无视频/显示器睡眠的瞬时失败（容错/保活应对）；若 HPD=0/EDID=0 → 真掉线/显示器断电。
  - `DockLinkStage=2`：SetTarget 失败（link/video start/publish）；看 `B15`/`LinkFailures`/`DockKeepFrame`。
- **若 DWM 仍不 Present 且 `Sel=1` 保持、`DockKeepFrame=1`**：看 `PresentSource`/`PresentExternalCalls`/`PrimCalls`/`VisSource1`；可能需要 `QDC`/SetTarget/OS topology 侧进一步 trace（本版无 QDC DDI trace，只有 set target/source/vis）；确认 DWM 是否已把 source1 设为主、是否仍只画 source0。
- **若 OS 回退**：`Sel=0/B15Target0=1`；`keep` 保不住是 OS 行为；本版通过 poll 容错 + 首帧保活争取 DWM 先 present；若仍回退，看 `DockLinkFailures/DockFail*` 是否先到。
- **B（默认）**：`PFModeRead=2/PFM=2`；`PFAction=2/PFHandled=1/FlipCalls>0` 或 `PFAction=4`（无地址 pending）；A（Cfg=1）仅测试；C（cfg=3）对照。
- **Present/copy**：Blt 仍走 39.28 的 `ShadowToPrimary=1/PresentCopyPitch=5120/PresentCopyFormat/MpoFormat`、delay 100ms、`CopyDone=1`；TV 应清晰；若仍花，看 `MpoPitch` 是否 2880（与 copy 5120 不一致）。
- **MPO 29 vs 1**：`MpoExternalCalls/MpoPlane1Calls/MpoEnabled1Calls` 与 `MpoCalls`；`MpoFormat/Pitch/Addr` 与 `PresentCopyDst/DispAddr` 对照。
- **B15**：`B15Target0=1`、`VisSource0=1`、`DockActiveSource=0`、`B15Selected=0`、`B15PanelHidden=0`、`DockSelected=0`、`DockSetTargetExternal=0`、`Result=0`；内屏正常；`PresentFlipCfg` 配置读回保持、`PresentFlipMode` 仅 trace。
- **child**：`DockWaitMs/WaitResult` 正常；`QChildConnected=1/Early=0`。
- `DockLinkFailures` 在显示器断电/重启时可能先增后恢复；`DockRecFvp` 仍可能 0xDEAD；以 TV 清晰 1280×720 + DWM 在 source1 Present（`PresentSource=1`/`PresentExternalCalls` 增长）+ `DockKeepFrame=1` + `DockLinkPollFailures` 不再导致立即回退为准。

### 36.5 边界/未做

- `DXGKARG_PRESENT` 无 `VidPnSourceId` 字段；`PresentSource` 仅能从 MPO Present 的 `pPresentMultiPlaneOverlayInfo->VidPnSourceId` 读取，Blt/普通 Flip 时为 **-1**（无法直接知道 source）；此时用 `PresentExternalCalls`（Present 时 `Dock.Selected`）与 `PrimCalls`/`VisSource1` 间接判断。`PresentSource0Calls/1Calls` 只统计 MPO 有 source 的 Present。
- poll 容错只容忍 **3 次**连续失败；第 4 次仍 retire；若显示器真的长时间无视频/睡眠，仍可能回退；HPD 真掉线仍走 retire。
- 首帧保活只在 `MpoAddrLast` 非 0 且 external 激活时发一次；`MpoAddrLast=0` 时不发；`MpoAddrLast` 可能来自 internal 旧 MPO，帧内容/地址未必是 external 主表面（trace `DockKeepFrameResult`/`DispAddr` 可判）。
- 未新增 `QDC`（QueryDeviceConfig）DDI trace；仅 SetTarget/SetTimings/SetVidPnSourceAddress/Visibility/Present 链路。若需确认 OS 侧 QDC 是否 active=target1/source1，下版在 `QueryDeviceConfig`/`QueryChildRelations` 加 trace。
- 本版未改 pitch/format/copy 重定向；39.28 的 `MpoPitch=2880`（若仍）与 copy 5120 不一致问题仍待确认。
- 39.17 Extend 未实现；source1 外屏按任务书；B1 残留 SB `DpUp` 粘滞（B8）；39.8 Notified/discover 两次未引入；39.7 Commit target pinned/SetTimings fallback、shared source0 尺寸、boot 90、F9.3、`fill_timing_result` 前半段、自动切外屏、switchbattery/USB/I2C 均未改（SB 1.0.0.29/swbatt v6 不在本产物内）。
- 39.29 未上机；以上为源码/编译验证与预期；**canary=3929，boot 前删除/预建 `KmdCanary*`**。
