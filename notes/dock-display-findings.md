# Dock 外接显示（PHLC39E / 24E2G2200）未被 Windows 激活：排查结论

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG 后续均已按用户实机确认可用；底座视频输出与实时热插拔也已解决。下文是当时的外接显示排查，不代表当前状态。当前以 [`STATUS.md`](../STATUS.md) 为准。

任务：task-2（dock-display 独立审计）。日期：2026-12-17。
运行环境：KMD build37 `E70078AB`（ImagePath `tegragpurender_v232.sys`），`switchbattery` 1.0.0.23。
约束：只读排查；未改源码/未改卡/未重启 Switch。本文只写结论与补丁方案。

## 1. 结论（根因判断）

**主因：`panel_vidpn.c` 的 `recommend_functional` 无条件返回 `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN`，从未填充 Windows 提供的空 functional VidPn，也没有为 target 1 创建 path；因此 HPD 后 target 1 从未进入活动/可用显示拓扑，OS 只会提交 target 0（集成面板），Win+P/DisplaySwitch 看不到外接选项，KMD 的 `TgGpuDockSetTarget` 也永远不会收到 target 1。**

不是 `open_port`、不是 EDID/descriptor/modes、不是 `TgGpuDockSetTarget` 的 mode 校验问题（这些环节的证据均为成功或正确；见第 3 节）。

## 2. 关键证据

### 2.1 KMD 注册表（build37）

- `DockConnected=1`、`DockModes=0x3`、`DockNotified=1`、`DockNotifyChildStatus=0`：dock child 已上报，模式掩码 3（720p=1、1080p=2）。
- `DockHpd=1`、`DockAuxReady=1`、`DockDiscoverMask=0x3`、`DockEdidResult=0`：HPD/AUX/EDID 成功。
- `DockOpenStatus=0`、`DockClaimStatus=0`、`DockDpEnable=0`、`DockClockResult=0`、`DockAuxResult=0`：v33+ `open_port` 全部成功（provider claim、DP rail、clock、AUX）。
- **`DockSetTargetActive=1`、`DockSetTargetTarget=0`、`DockSetTargetExternal=0`、`DockSetTargetMode=0`、`DockSetTargetResult=0`**：OS 最后一次 `TgGpuDockSetTarget` 是 **target 0（集成面板）active=1、mode=0**，从未对 target 1 调用。
- **`DockSelected=0`、`DockLinkTrained=0`**：`publish` 未执行、`Link.trained` 未置位（`dock.c` `publish` 第 689 行置 `Selected=TRUE`；target 1 未激活则不会进入 link/video）。
- `DockLastStatus=0xc0000185` 是**旧失败残留**：当前源码只在 `poll_port` 的 `failed:` 分支写 `DockLastStatus`（`dock.c:589`），成功路径不写；`DockOpenStatus=0`、`DockDiscoverMask=3`、`DockEdidResult=0` 证明本次 open/discover 成功。

### 2.2 Windows 侧

- `DISPLAY\PHLC39E\3&1ef10c3b&0&UID1` → `Generic Monitor (24E2G2200)` **Started**；`Integrated Monitor` 仍 Started。
- 用户 Win+P 被底座遮挡；SSH 交互式 session 1 执行 `DisplaySwitch /external`、`/extend`、`SetDisplayConfig`、`Win+P` SendKeys 均未使 KMD 收到 target 1。
- 这些行为与“target 1 不在可用 VidPn 拓扑里”完全一致：PnP monitor 设备启动 ≠ display target 进入拓扑。

### 2.3 代码静态证据（本 KMD）

1. **`recommend_functional` 返回 NO（`tegra-x1-wddm/windows/panel_vidpn.c:406-416`）**：
   ```c
   static NTSTATUS APIENTRY recommend_functional(HANDLE context,
       const DXGKARG_RECOMMENDFUNCTIONALVIDPN *args)
   {
       ...
       /* DxgKrnl builds the initial topology from the single panel ... */
       return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;
   }
   ```
   `recommend_functional` 只在 `panel_vidpn.c:576` 注册为 `DxgkDdiRecommendFunctionalVidPn`。它既不填 `args->hRecommendedFunctionalVidPn`，也不建 path。

2. **WDK 定义（`C:\Program Files (x86)\Windows Kits\10\Include\10.0.26100.0\shared\d3dkmddi.h:6113-6116,6161-6169`）**：
   - `hRecommendedFunctionalVidPn` 是 **“Handle of an empty VidPN object to be populated by miniport with the functional VidPN recommended for the current state of display adapter.”**
   - `RequestReason` 区分 `DXGK_RFVR_HOTKEY / USERMODE / FIRMWARE`（HPD/热插拔请求）。
   - 因此 HPD 后 OS 期望 miniport 在这个空 VidPn 里填 topology/mode set/path；当前实现直接返回 NO，等于**不推荐任何外部拓扑**。

3. **本 KMD 没有任何创建 target 1 path 的代码**：
   - 全仓 `tegra-x1-wddm` 搜索 `pfnAddPath` / `pfnCreateNewPathInfo`：**0 处**（只有 `panel_vidpn.c:40` 的 `pfnGetTopology`）。
   - `add_source`（`panel_vidpn.c:162-209`）与 `add_target`（`211-242`）只在 `enumerate_modes`（`299-367`）里被调用，且 `enumerate_modes` 只对**已存在的 path**补 mode set；`acquire_path`（`29-49`）还要求 `pfnGetNumPaths==1`。
   - 因此 target 1 path 只能来自 OS；OS 在 HPD 时主要依据 `RecommendFunctionalVidPn` 的推荐；返回 NO 时本次保持 target 0 拓扑。

4. **所有“已有 path”校验对外接是正确的**（排除其它主要嫌疑）：
   - `supported_path`（`52-63`）：`VidPnSourceId==0`，target 为 Boot target 或 `TgGpuDockTarget`，scaling/rotation 允许；external 只允许 identity rotation。
   - `is_supported`（`244-279`）：external 分支检查 `TgGpuDockModes(adapter)&dock_mode(source/target)` 且 `TgGpuDockModes` 非 0；`DockModes=3` 时可通过。
   - `enumerate_modes`（`299-367`）：external 用 `TgGpuDockModes`/`dock_mode` 过滤；`add_source`/`add_target` 添加 720/1080 模式；`TgGpuDockSignal` 提供 `VideoSignalInfo`（`dock_modes.c:4-13`）。
   - `validate_commit`（`369-404`）：external 需要 source/target 都 pinned 且 mode 匹配；OS 在 `CommitVidPn` 时 pin 后应通过。
   - `commit_vidpn_impl`（`418-439`）把 `mode_id` 传给 `TgGpuDockSetTarget`；`set_timings_impl`（`441-496`）同样。
   - `TgGpuDockSetTarget`（`dock.c:698-759`）：`cancelled||DisconnectPending||FailedEpoch||!TgGpuDockConnected||!(TgGpuDockModes&mode)||!tg_dp_mode(mode)` 检查（第 726 行）；`DockModes=3`，`TG_DP_720P60=1`、`TG_DP_1080P60=2`（`platform/t210_dp_video.h:10`），`dock_mode()`（`panel_vidpn.c:15-18`）映射一致；`DockConnected=1`、`FailedEpoch` 未置。**没有理由拒绝 target 1**，只是从未被调用。
   - `QueryChildStatus`（`panel.c:325-339`）对 target 1 返回 `TgGpuDockConnected`=TRUE；`TgGpuDockDescriptor`（`dock.c:665-677`）返回 EDID；`recommend_monitor_modes`（`panel.c:356-399`）对 target 1 添加 1080p（preferred）/720p。`Generic Monitor Started` 说明这些 DDI 至少已部分成功。

5. **Windows WDDM 语义与上游参考**：
   - Microsoft “Monitor Hot Plug Detection”：`HpdAwarenessInterruptible` 的 video output 由驱动调用 `DxgkCbIndicateChildStatus` 通知连接；OS 随后刷新显示设备/模式。
   - 可对照 `stdvga` WDDM 样例（aliyun/stdvga-win-for-qemu `device.cpp`）：其 hotplug worker 的注释明确写着 **“Calling DxgkCbIndicateChildStatus(StatusConnection, Connected=TRUE) forces dxgkrnl to re-run mode discovery and call DxgkDdiRecommendFunctionalVidPn.”**；其 `StdVgaRecommendFunctionalVidPn` 正是取 `hRecommendedFunctionalVidPn` → `DxgkCbQueryVidPnInterface` → `pfnGetTopology` → `pfnCreateNewPathInfo` → 设置 `source0→target` → `pfnAddPath` → 建/填 source/target mode set。
   - 本项目 `mesa` / `winx` 上游都没有 dock KMD / `recommend_functional` 实现可抄（`winx` `TegraGpu` 无 dock；`mesa upstream` 无 `dock.c`/`panel_vidpn.c`）；只能按 WDK/样例自行补。

## 3. 排除项（为什么不是别处）

- **不是 open_port/DP rail**：`DockOpenStatus=0`、`Claim/DpEnable/Clock/Aux=0`、`DockHpd=1`、`DockDiscoverMask=3`、`DockEdidResult=0`。
- **不是 mode 检查/常量**：`dock_mode` 与 `TG_DP_720P60/1080P60` 一致；`DockModes=3`；`DockSetTarget` 从未被 target 1 调用，所以不是“调用后被拒”。
- **不是 descriptor/QueryChildStatus/recommend_monitor_modes**：monitor Started、`DockEdidResult=0`、`DockModes=3`；`recommend_monitor_modes` 对 target 1 正确生成两模式并 `AddMode`。
- **不是 HPD/AUX**：`DockHpd=1`、`DockDiscoverMask=3`；`DockLastStatus=0x185` 是旧失败残留（只在 failed 分支写）。
- **不是 KMD 的 `TgGpuDockSetTarget` 入口状态**：`Selected=0`、`LinkTrained=0` 是“未调用 target 1”的结果，不是原因。

## 4. 最小补丁方案

**只改 `tegra-x1-wddm/windows/panel_vidpn.c` 的 `recommend_functional`（406-416）**；不碰 `dock.c`/`switchbattery.c`（避免与 dock-usb 冲突，也避免 build28/29 那种在 `open_port` 里不当停面板导致 BSOD 的做法）。

### 4.1 推荐实现（外部/内部二选一，单 path）

`acquire_path` 强制 `count==1`，KMD 只有 source 0；因此只能推荐**单一** primary path（不能 Extend/Clone 双屏）。连接底座时推荐 target 1（外接），未连接时推荐 target 0（集成面板，保持现有行为）：

```c
static NTSTATUS APIENTRY recommend_functional(HANDLE context,
    const DXGKARG_RECOMMENDFUNCTIONALVIDPN *args)
{
    TG_GPU_ADAPTER *adapter = context;
    D3DKMDT_HVIDPN vidpn;
    const DXGK_VIDPN_INTERFACE *api = NULL;
    D3DKMDT_HVIDPNTOPOLOGY topo = NULL;
    const DXGK_VIDPNTOPOLOGY_INTERFACE *topoApi = NULL;
    D3DKMDT_VIDPN_PRESENT_PATH *path = NULL;
    BOOLEAN dock;
    ULONG target, mask;
    NTSTATUS s;

    if (!adapter || !args || !args->hRecommendedFunctionalVidPn)
        return STATUS_INVALID_PARAMETER;
    vidpn = args->hRecommendedFunctionalVidPn;
    dock = TgGpuDockConnected(adapter);
    target = dock ? adapter->Dock.Target : adapter->Panel.Boot.TargetId;
    mask = dock ? TgGpuDockModes(adapter) : 0;
    TgGpuRecordValue("DockRecFvp", 1);
    TgGpuRecordValue("DockRecFvpReason", (long)args->RequestReason);
    TgGpuRecordValue("DockRecFvpDock", dock ? 1 : 0);
    TgGpuRecordValue("DockRecFvpTarget", (long)target);
    TgGpuRecordValue("DockRecFvpMask", (long)mask);

    s = adapter->Engine.Dxgk.DxgkCbQueryVidPnInterface(vidpn,
        DXGK_VIDPN_INTERFACE_VERSION_V1, &api);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = add_source(api, vidpn, adapter->Panel.Boot.ColorFormat, mask);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = add_target(api, vidpn, target, mask);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = api->pfnGetTopology(vidpn, &topo, &topoApi);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    s = topoApi->pfnCreateNewPathInfo(topo, &path);
    if (!NT_SUCCESS(s)) { TgGpuRecordValue("DockRecFvpStatus", (long)s); return s; }
    path->VidPnSourceId = 0;
    path->VidPnTargetId = target;
    path->ImportanceOrdinal = D3DKMDT_VPPI_PRIMARY;
    path->ContentTransformation.Scaling = D3DKMDT_VPPS_IDENTITY;
    path->ContentTransformation.ScalingSupport.Identity = TRUE;
    path->ContentTransformation.Rotation = D3DKMDT_VPPR_IDENTITY;
    path->ContentTransformation.RotationSupport.Identity = TRUE;
    path->CopyProtection.CopyProtectionType = D3DKMDT_VPPMT_NOPROTECTION;
    path->CopyProtection.CopyProtectionSupport.NoProtection = TRUE;
    s = topoApi->pfnAddPath(topo, path);
    if (!NT_SUCCESS(s)) {
        (VOID)topoApi->pfnReleasePathInfo(topo, path);
        TgGpuRecordValue("DockRecFvpStatus", (long)s);
        return s;
    }
    TgGpuRecordValue("DockRecFvpStatus", 0);
    return STATUS_SUCCESS;
}
```

要点：
- `TgGpuRecordValue` 当前在 `dock.c` 里是用 `extern` 本地声明的（`panel_vidpn.c` 未包含声明头）；补丁需在 `panel_vidpn.c` 顶部加
  `extern void TgGpuRecordValue(const char *, long);`（或只保留 `DockRecFvp*` 之外的代码、不加 trace）。
- `add_source`/`add_target` 已存在于同文件（`162-209`/`211-242`），直接复用；external 用 `mask=3` 会生成 source 720/1080 与 target 1 的 720/1080 模式，`DockModes=3` 合法。
- `hRecommendedFunctionalVidPn` 是空 VidPn；`DxgkCbQueryVidPnInterface` 的用法与 `acquire_path`（`panel_vidpn.c:33-37`）一致，field 为 `adapter->Engine.Dxgk`。
- **不**在 `open_port`/`TgGpuDockSetTarget` 里强制停集成面板（build28/29 的 BSOD 根因）；`TgGpuDockSetTarget` 失败路径本身已有恢复面板逻辑（`dock.c:748-758`），所以即使 link 失败也不应黑屏。
- 未连接底座时推荐内部 target 0、`mask=0`，保持现有单面板行为；外接/拔出都由 PnP HPD 事件重新触发 `RecommendFunctionalVidPn`。

### 4.2 可能需要追加的 pin（若 OS 拒绝未 pinned 的推荐）

`add_source`/`add_target` 只 `AddMode`，不 `PinMode`。若 `DockRecFvp=1` 但随后 OS 没有提交 target 1（`DockSetTargetTarget` 仍为 0），则在 `add_source`/`add_target` 增加可选 `pin` 参数：`recommend_functional` 传 `TRUE`，`enumerate_modes` 传 `FALSE`；在 `pfnAddMode` 后对符合 `selection==(mask&2?2:1)`（external）或 `selection==0`（internal）的 mode 调 `pfnPinMode(set, mode->Id)`。建议先按 4.1 不加 pin 试一次，避免改动 `enumerate_modes` 语义。

### 4.3 不建议作为首选的方案

- **在 `notify()` 里把集成 child 报 disconnected / 隐藏集成面板**：可能让 OS 无目标可切，且 `recommend_functional` 仍 NO 时 target 1 仍不在拓扑；有黑屏/回退不可控风险。建议只在 4.1 验证“Recommend 已调用但 OS 仍不接受”后作为二线实验，并保留 `TgGpuPanelSetTargetActive(TRUE)` 恢复路径。
- **改 `TgGpuDockSetTarget` mode 判定/放宽 mode=0**：trace 已证明 OS 只提交 target 0；target 1 根本没来，改这里无效。
- **在 `open_port` 停面板**：build28/29 已证明会 BSOD（`VIDEO_SCHEDULER_INTERNAL_ERROR`），禁止重复。

## 5. 验证方式

构建只含 `recommend_functional` 补丁的 KMD（build38+），带底座 AC + HDMI 显示器重启（不要热插拔；KMD 是早期加载，建议离线换卡或 pending+GPU 重启确保新镜像生效）：

1. `DockRecFvp=1`、`DockRecFvpDock=1`、`DockRecFvpTarget=1`、`DockRecFvpMask=3`、`DockRecFvpStatus=0`；
2. `DockSetTargetExternal=1`、`DockSetTargetTarget=1`、`DockSetTargetMode` 为 1 或 2、`DockSetTargetResult=0`；
3. `DockSelected=1`、`DockLinkTrained=1`、`DockLinkStep=0`；`DockHpd=1`；
4. Philips 24E2G2200 出图（HDMI），`Generic Monitor` Started；Win+P 能看到外接目标（仅“仅第二屏幕/仅电脑”类，Extend 因单 source 不支持）；
5. 拔掉/重插底座后：未连接时 `DockRecFvpDock=0/Target=0`，集成面板恢复，不应黑屏。

失败分支：
- 无 `DockRecFvp`：OS 未在 HPD 后调用 `RecommendFunctionalVidPn`（需要查 `notify`/`DxgkCbIndicateChildStatus` 时序，或 `QueryChildStatus` HPD awareness）。
- 有 `DockRecFvp=1` 但 `DockSetTargetTarget` 仍 0：OS 可能拒绝 unpinned functional VidPn（按 4.2 加 pin），或 `is_supported`/`enumerate_modes` 返回错误（需加 trace 看 `DockRecFvpStatus` 与 `TgGpuDockSetTarget` 调用）。
- `DockSetTargetExternal=1` 但 `DockSetTargetResult!=0`/`LinkTrained=0`：转查 `TgGpuDockSetTarget` 的 link/video 阶段（`DockLinkStep`/`DockClockResult`/`DockAuxResult`），与拓扑问题分开。

## 6. 与 dock-usb 的协调/时间线证据

display 修复只落在 `panel_vidpn.c`；USB/hub 修复在 `switchbattery`/`bm92_dock`；两者不重叠。

从本会话历史提取的与 hub/HPD 相关时间线（供 dock-usb 参考）：

- **20:13:30**：`Generic USB Hub (VID_057E&PID_200C)` **Started**；当时是 `switchbattery 1.0.0.19` + KMD build26（`DockOpenStatus` 尚未落地）；KMD 状态为 `DockStatus=0`、`Generic Monitor Disconnected`、`DpAltUp=1`、`DockPhase=10`、`DockHubReady=1`、`DockHpdPin=0x170`。**没有 KMD 成功的 open_port/link**，因此 hub Started **不是** KMD open_port/DP link 的结果；hub 是 switchbattery/HubOn 路径起来的。
- **20:17:57**：用户“我拔掉了DP线缆，HDMI还是没有”；**20:19:36** 同一驱动下 `Generic USB Hub` 变 **Disconnected**。
- `DockHpdPin=0x170`（`&0x45f==0x50`）在拔线前后都出现；它是 `SwBatDockPrepareHpd` 写入的 PAD 配置，**不是实时 HPD 电平**（bit7=0 不能当 HPD 低）。实时 HPD 应看 KMD `DockHpd`（AUX）或 `DockHpdPin` 原始 pad；build26 时没有 `DockHpd` trace，不能据此断言 20:13 HPD 高。
- 结论：**20:13 hub Started 时 KMD DP 未打开**；20:19 hub 掉线发生在 DP 线缆被拔之后。支持 dock-usb 的假设：**HubOn 只在握手时发一次，HPD/DP 丢失后 dock 固件关闭 hub，之后无重发**；至少可以排除“KMD open_port 成功后才让 hub 起来”。

## 7. 相关文件/行号

- `F:\switch-woa\repos\mesa-switch-woa\tegra-x1-wddm\windows\panel_vidpn.c`
  - `29-49` acquire_path；`52-63` supported_path；`162-209` add_source；`211-242` add_target；`244-279` is_supported；`299-367` enumerate_modes；`369-404` validate_commit；`406-416` recommend_functional；`418-439` commit_vidpn_impl；`441-496` set_timings_impl；`576` DDI 注册。
- `...\windows\panel.c`：`295-323` query_children；`325-339` query_child_status；`341-354` descriptor；`356-399` recommend_monitor_modes。
- `...\windows\dock.c`：`442-...` notify；`655-677` target/modes/descriptor；`698-759` TgGpuDockSetTarget；`726` mode 检查；`748-758` failed 恢复面板；`589` DockLastStatus 只在 failed 写。
- `...\platform\t210_dp_video.h:10`：`TG_DP_720P60=1, TG_DP_1080P60=2`。
- WDK `shared\d3dkmddi.h:6113-6116,6161-6169`：`hRecommendedFunctionalVidPn` 语义与 `RequestReason`。
- 参考：Microsoft “Monitor Hot Plug Detection”；`aliyun/stdvga-win-for-qemu` `device.cpp`（HotPlugWorker 注释 + StdVgaRecommendFunctionalVidPn 路径创建示例）。
