# OSENUM：Windows 为何不枚举/不提交外接 target1（Switch OLED WoA，KMD 39.16，2026-12-18）

> 历史英文审计原文（2026-12-18）；中文进展见 `notes/os-display-39.16-39.29-20261219.md`，当前状态见 `STATUS.md`。

> 只读静态审计。依据：
> - 审计目录 `/root/audit-os-enum-20261218/` 中的 39.16 源码：`panel.c`、`panel_vidpn.c`、`render_miniport.c`、`dock.c`、`adapter.c`、`trace_compat.c`；SB 1.0.0.29 `switchbattery.c`；swbatt v6 `swbatt.c`。
> - 仓库 `beeb269` 中 39.x 未改动的文件：`windows/panel_scanout.c`、`allocation.c`、`query.c`、`adapter.c`，以及 `platform/t210_dp_video.c`、`t214_dc.c`。引用时标“仓库”。
> - 任务书和提示里的现场值（39.16，16:34，HPD=1，显示器开）。
>
> 未部署、未重启、未改卡/系统、未 push。报告中没有任何凭据或主机信息。
> 行号默认指审计目录中的 39.16 文件。
> 标记：
> - 【确定】源码加现场值可以直接证明。
> - 【高置信】WDDM/CCD 语义或文档。
> - 【推断】合理，但未验证。
> - 【不确定】必须做实验。

---

## 0. 结论摘要（先看这里）

1. **OS 从未尝试激活 target1【确定】。**
   - 本次 boot 的 10 次 `EnumVidPnCofuncModality` 都只有 t0 一条路径（`EnumCount=10, EnumPathsMax=1, EnumSawTarget1=0`）。
   - 唯一一次 `SetTimingsFromVidPn` 只激活了 t0（`SetTimingsPathCount=1, SetTimingsActiveTarget=0`）。
   - 外屏的 `TgGpuDockSetTarget` 一次都没调用（`DockSetTargetExternal=0`）。
   - 所以 KMD 的 acquire、validate、commit、SetTimings、链路训练代码根本没有被 t1 走到。
   - **问题在 KMD 的 VidPn 代码之前**：要么是 CCD 的拓扑决策，要么是调用上下文。

2. **OS（DMM）认识 t1，并已为它建了 monitor【确定】。**
   - 证据：`QChildRelationsCount=2`、`QChildUid1=1`、`QDevDescUid=1`、`RecModesTarget=1`，以及 57 次带 t1 的 `IsSupportedVidPn`（`IsSupExtCount=57`）。
   - “OS 不知道 t1” 可以排除。

3. **只有 1 个 source【确定】，2-path 就是“复制”【高置信】。**
   - `render_miniport.c:199` 设 `*sources=*children=1;`，OS 只有 source0，所以“扩展”不可能。
   - VidPn 拓扑里的每条路径都会被激活，没有“非活动路径”。所以 2-path {s0→t0, s0→t1} 就是**复制（Clone）**，不是任务书 §1.5 说的“external-only 形态”。
   - 最后一次 `IsSupportedVidPn` 的形态是“s0 钉在 720×1280（`IsSupExtSrc=2`=`PanelModeUnsupported`）、t1 不钉模式”。这是 CCD 在探测“能否复制”。
   - KMD 回答“支持”（`panel_vidpn.c:456-458`、`604-617`），这是**错误回答**：DC B 只能 identity 输出 1280×720/1920×1080，显示不了 720×1280 的竖屏源。

4. **`SDC_TOPOLOGY_EXTERNAL`、`DisplaySwitch /external`、Win+P 三者走同一条 CCD 拓扑路径**（拓扑库加默认策略）【推断】。rc=0，但请求从未到达 KMD。候选原因：
   - H-S：调用不在控制台会话。
   - H-T：CCD 认为 t1 不可用（`targetAvailable=0`，或 monitor 设备节点异常）。
   - H-I：CCD 没把 t0 识别为“内屏”。
   - H-D：持久化库条目异常。
   - H-P：Display Policy 服务被精简。

   **§3 的控制台会话 dump/validate/apply 工具一轮就能区分它们**；这是第一优先级，不改 KMD。

5. **AlwaysConnected（39.16）和 Interruptible（39.15）都不是根因【确定】**：两者失败完全一样。
   - 建议：固定报告 2 个 children，t1 用 **Interruptible**，`QueryChildStatus` 如实返回。
   - 撤掉 39.15/39.16 的 StartDevice 等待和动态 child 数。

6. **KMD 有几处会造成实际伤害的缺陷【确定】：**
   - **B1 “在线”判断是自己证明自己**：`TgGpuDockOnline`（`dock.c:877-887`）认三条证据，但其中两条是 KMD 自己造的：
     - `request()` 在回调模式下自己合成的 `Flags=3`（`dock.c:160-168`）；
     - 自己 claim 的 `RailClaimed`（`dock.c:432`）。

     结果：掌机/无底座时 t1 是幻影，还会周期性上下线。`StartDockWaitMs=62/Result=0` 不能证明底座在。
   - **B15 插着底座时切回内屏会失败**：外屏一旦激活成功，`notify()` 就隐藏面板。之后切回内屏会被 `dock.c:991-992` 以 NOT_READY 拒绝，“PC screen only” 和回退都失败。
   - **B2 child 数竞态**：StartDevice 报 1 个 child，`QueryChildRelations` 却按 2 个算，可能返回 `BUFFER_TOO_SMALL`，导致适配器启动失败。
   - 其余：在 `QueryChildRelations` 之前就调 `IndicateChildStatus`；对 AlwaysConnected 的 child 发指示；`QueryChildStatus` 返回 NOT_READY；`validate_external_modes` 放行非 dock 源。

7. **SB29 与 swbatt v6：**
   - SB 仍写 `DriverVersion=28`（`switchbattery.c:1962`）。
   - PD 退避期间 SB 一直报 DpUp=1（粘滞，`:1020-1027`）。
   - swbatt v6 已没有任何可执行的 I2C1 访问（W1 完成）。代价是 gauge、TMP451、ALC5639 全部失效。所以 `bat.txt` 里的 `gauge=FAIL / input=FFFFFFFF` 是预期假象，不再是 I2C 健康证据。风扇恒为 100%，swbatt 的软件过温关机和耳机切换也失效了。

8. **建议顺序：**
   - **C.1** 在控制台会话依次跑 `dump`、`validate`（都不改任何东西），再跑 `apply`（有自动回退，见风险）。
   - 若 `apply` 成功：先修 B1/B2/B15（39.17），再写入 CCD 库（`SDC_SAVE_TO_DATABASE`），或改用登录常驻小工具。
   - 若卡在 CCD 层：按 dump 分支修 child/monitor。
   - 兜底：KMD 隐藏镜像。DC B 直接按 720p 扫 source0 的 1280×720 横屏主表面，完全绕开 CCD（§6）。

---

## 1. 现场值逐项判读（39.16，16:34）

KMD trace 在 StartDevice 时被重置为 `0xDEAD`（`trace_compat.c` 的 `TgGpuResetTripwires`，由 `render_miniport.c:135`、`adapter.c:127` 调用）。内存计数器在 `TgGpuDockStart` 清零（`dock.c:845`）。所以下表的 KMD 值都只属于本次 boot。

| 值 | 来源 | 类别 | 判读 |
|---|---|---|---|
| `KmdBuild=3916` | canary | 本次 boot | 加载的是 39.16（服务文件 `tegragpurender_v232.sys`，有 g） |
| `StartDockWaitMs=62, Result=0` | `render_miniport.c:233-238`，`dock.c:904-938` | 本次 boot | 第一次 poll 后 `Online` 就为真。**Online 是自证的（§4 B1）**，掌机下同样约 62 ms/0，**不是底座存在的证据** |
| `DockChildren=2` | `render_miniport.c:245` | 本次 boot | StartDevice 报 2 个 children |
| `DockOnline=1` | `dock.c:703`（每次 poll 都写） | 实时 | 同上，不是独立证据 |
| `DockOpenStage=9, DockOpenStatus=0` | `dock.c:402-475` | 实时 | `open_port` 全部完成，AUX 就绪 |
| `DockHpd=1, DockHpdProbed=1` | `dock.c:733-735` | 变化时写 | 真实的 AUX HPD 为高 |
| `DockDpUp=1` | `dock.c:674` | 变化时写 | SB 报告 DP Alt 已配置。**真实证据** |
| `DockConnected=1, DockModes=3, DockEdidResult=0, DockModeFallback=0` | `dock.c:477-522`、`888-898` | 变化时写 | EDID 读取成功，720p 和 1080p 都可用 |
| `Poll=240` | `DockPollCount`（每 40 次写一次，`dock.c:809`） | 实时 | poll 线程活着。PDI2C 报告里的 S-1/S-2 停滞已不存在 |
| `QChildRelationsCount=2, Dock=1, Wake=1, QChildUid1=1` | `panel.c:313-349` | 本次 boot | OS 拿到 2 个 child，t1 的 UID 是 1 |
| `QDevDescUid=1` | `panel.c:422` | 最后一次调用 | OS 为 t1 读过描述符。**返回值没有 trace**（见 §2 A.6） |
| `RecModesTarget=1` | `panel.c:439` | 最后一次调用 | DMM 为 t1 建了 monitor 对象，并要推荐模式 |
| `ChildIndicated=3, ChildIndicatedCount=3, ConnectIndicated=1` | `dock.c:523-533`、`817-827` | 最后一次 | 最后一次指示是 t1 已连接（uid×2+1=3）。共 3 次：t1 连、t0 连、t1 二次连 |
| `QChildStatus*=0xDEAD` | `panel.c:353-413` | 本次 boot | AlwaysConnected 下 OS 不调 `QueryChildStatus`，符合 WDDM 语义【高置信】 |
| `IsSupVidPnPaths=2, Result=1, Reason=0` | `panel_vidpn.c:524-627` | 最后一次调用 | 最后一次 IsSupported 是 2 路径，并被接受 |
| `IsSupExtCount=57, IsSupExtResult1=1, IsSupExtStatus=0` | `panel_vidpn.c:416` | 本次 boot 计数 | 57 次带 t1 的 IsSupported，全部通过 |
| `IsSupExtSrc=2, IsSupExtSrcPinned=1` | `panel_vidpn.c:435`；枚举定义在 `:13-15`（0 Unpinned，1 Native，**2 Unsupported**，3 720p，4 1080p） | 最后一次调用 | s0 被钉在一个非 dock 模式上，也就是内屏的 720×1280（按 external 判读时，`source_layout` 返回 Unsupported，`:180-186`） |
| `IsSupExtTgt=0, IsSupExtTgtPinned=0, IsSupExtMask=3` | | 最后一次调用 | t1 目标模式没钉。这是典型的“在当前桌面上加一个复制目标是否可行”的探测 |
| `EnumCount=10` | `panel_vidpn.c:655`（入口处就 +1） | 本次 boot 计数 | 10 次 Enum |
| `EnumPaths=1, EnumPathsMax=1, EnumTarget=0` | `:661-666`、`:790` | 最后一次 / 本次 boot 最大值 | 没有任何一次 Enum 带 2 条路径 |
| `EnumTarget1=0xFFFFFFFF` | `:691` | 最后一次调用 | **名字有误导性**：它是最后一次 Enum 的 `paths[1]` 的目标，-1 表示没有第二条路径。它不是“针对 target1 的 Enum” |
| `EnumSawTarget1=0, EnumSawExternal=0` | `:681-688` | 本次 boot，置位后不清 | 成功 acquire 的 Enum 里从未出现过 t1 |
| `SetTargetSeen=1, SetTimingsSeen=1, SetTimingsPathCount=1, ActiveTarget=0, set_timings=0` | `:1044-1122`，`dock.c:972-` | | 开机时对 t0 做了一次 SetTimings |
| `ValidateSeen/CommitSeen/commit=0xDEAD` | | | 走的是 SetTimings 模型，不用 Commit，属于正常 |
| `DockSetTargetExternal=0, DockSelected=0, LinkTrained=0` | `dock.c:980` | | 外屏从未被激活 |

---

## 2. A 部分逐题回答

### A.1 OS 在什么条件下才会把 t1 放进 Enum/SetTimings/Commit？哪个条件没满足？

**答：** DMM 只在 CCD 已经决定（或在 `SDC_VALIDATE` 时尝试）**激活一个含 t1 路径的拓扑**时，才会构造含 t1 的 VidPn，并调用 `EnumVidPnCofuncModality`，再调 `SetTimingsFromVidPn`/`CommitVidPn`【高置信】。前提条件与现状：

| 条件 | 现状 | 是否根因 |
|---|---|---|
| 1. t1 是 child（`QueryChildRelations`） | 满足：`QChildRelationsCount=2`，`QChildUid1=1` | **否** |
| 2. t1 上有 monitor（AlwaysConnected，或 Interruptible 且已连接） | 满足：`QDevDescUid=1`，`RecModesTarget=1`；39.15 下 `QChildStatusConnected=1` | **否** |
| 3. CCD 认为 (s0, t1) 这条路径可用（`QDC_ALL_PATHS` 中 `targetAvailable=1`） | **未知**；KMD 对 57 次探测都答“支持” | **待测**（§3 的 dump） |
| 4. 有人提出含 t1 的拓扑：热插拔默认策略、拓扑库回忆、Win+P/DisplaySwitch/SetDisplayConfig | 默认策略：扩展不可能（1 个 source），复制在 CCD 看来至少不是首选，所以留在仅内屏（合理）。显式请求：rc=0，但没有任何下行调用 | **是**（见 A.5） |

下列因素都**不是**决定因素：

- `HpdAwareness`（AlwaysConnected 与 Interruptible）：39.15 和 39.16 失败完全相同。**否。**
- `ChildUid`/`AcpiUid`：符合规范，见 A.3。**否。**
- children 的数量和排序：84 字节等于 (2+1)×28。**否。**
- `ChildCapabilities`（`VOT_DISPLAYPORT_EXTERNAL`/`MOA_NONE`）：正确。**否。**
- `QueryDeviceDescriptor`/`RecModes` 的返回值：OS 已经据此建了 monitor，不构成阻断。**否**（细节见 A.6）。
- `DxgkCbIndicateChildStatus` 的时机：39.14、39.15、39.16 的时序都不同，结果一样。**否。**

57 次 2-path `IsSupportedVidPn` 是**探测，不是激活尝试**【推断，证据很强】。证据有两条：t1 的目标模式始终没被钉住（`IsSupExtTgtPinned=0`）；其后也没有任何 2 路径或含 t1 的 Enum。真正要提交的 VidPn 必须经过 Enum 把 t1 的目标模式钉住。

### A.2 `IsSupExtSrc=2/Tgt=0/SrcPinned=1/TgtPinned=0` 的影响；Commit 的要求；要不要改用独立 source1

- **语义【确定】：** `IsSupExtSrc=2` 是 `PanelModeUnsupported`（`panel_vidpn.c:13-15`），不是 Native。外部路径用 `pinned_source(...,TRUE)`（`:204-223`）判读 s0，把内屏的 720×1280 判成 Unsupported。`Tgt=0` 表示 t1 没钉模式。所以这些调用是“当前桌面（s0=720×1280）上加一个复制目标 t1”的探测。

- **在 IsSupported 里：** `validate_external_modes` 直接放行 Native/Unsupported 源（`:456-458`）。随后 `is_supported` 只校验外部路径（`:604-617`，39.11 去掉了 K7）。所以 OS 被告知“复制可行”。这是**错误声明**。

- **在 Commit/SetTimings 里会不会挡住 OS？答：不会挡，而放行本身就是 bug。**
  - `validate_commit` 对 2-path 选外部、关内屏（`:839-853`）。这会造成“OS 以为在复制，硬件只有外屏”的不一致状态。
  - `validate_commit` **要求 target 被钉住**（`require_pinned=!inherited`，`:849`，检查在 `:452`）。
  - SetTimings 路径**不要求钉住**（`validate_target_path` 传 FALSE，`:895`）。`mode_id=0` 时由 `TgGpuDockSetTarget` 映射成首选 dock 模式（`dock.c:981-984`）。
  - 无论哪条路径，源都不检查。如果真以 720×1280 主表面提交到 DC B，仓库 `panel_scanout.c:153-158` 的 `flip()` 会因为存储尺寸和 dock 模式不符，每帧返回 `STATUS_DEVICE_NOT_READY`：外屏黑，`SetVidPnSourceAddress` 连续失败，有 TDR 风险【推断】。

- **IsSupported 通过后，OS 会不会因为 source 状态放弃？** 没有证据：既没有 Enum，也没有 SetTimings。source 状态也解释不了 external-only 为什么从未被尝试，因为 external-only 的 VidPn 不会把 s0 钉在 720×1280，除非 CCD 想保留当前桌面分辨率。这种情况下 KMD 的 Enum 会拒绝（`:719-726` 中 `dock_mask &= dock_mode(Unsupported)=0`），CCD 会换模式。**答：否。**

- **要不要让外屏用独立的 source1（39.5 思路）？答：否（现阶段）。**
  - `*sources=1`（`render_miniport.c:199`），OS 永远不会产生 `VidPnSourceId=1` 的路径。KMD 中所有接受 source1 的代码都是死代码：`supported_path:139-141`、`is_supported:571-574`，以及 39.16 patch 中 allocation/scanout 对 source1 的放行。
  - 要用 source1，必须报告 `*sources=2`。那样 OS 会认为“扩展”可行，而 Windows 对新外接显示器的默认策略通常是扩展【推断】。扩展会带来 2 个活动路径，`set_timings_impl` 必然拒绝（`:1077`）。CCD 会回退，每次热插拔都可能有一次失败的模式设置。
  - 真正的扩展需要 DC A 和 DC B 同时扫描各自的主表面、各自的 VSync 和翻页队列，与 `dock.c` 头部的“单源二选一”设计相反，工作量大。
  - 结论：external-only 用 s0→t1 完全够用，不需要 source1。

### A.3 `QueryChildRelations` 字段是否合规；AlwaysConnected 与 Interruptible；推荐

- **字段合规性【高置信】**：
  - `ChildDeviceType=TypeVideoOutput`；t0 为 `VOT_INTERNAL` + `AlwaysConnected`；t1 为 `VOT_DISPLAYPORT_EXTERNAL` + `MOA_NONE`。
  - `ChildUid` 为 0/1，唯一，并且就是 VidPn target ID。
  - t1 的 `AcpiUid=0`，表示不关联 ACPI 设备，对非 ACPI 枚举的外接口是正常的。
  - 排序为先内屏后外屏，可以。
  - `sizeof(DXGK_CHILD_DESCRIPTOR)=28`（4 + 16 + 4 + 4），所以 `QChildRelationsBytes=84=(2+1)×28`，对应 2 个 child 加 1 个哨兵。OS 也确实记录了 2 个 child（之后有针对 uid=1 的 `QDevDesc`/`RecModes`）。**“OS 只记录 1 个 child”：否；UID/索引对齐问题：否。**

- **AlwaysConnected 会不会让 OS 不调 `QueryChildStatus`？是**，这是设计如此（`QChildStatus*=0xDEAD`）。**会不会导致不枚举？否**：39.15 的 Interruptible 同样失败。

- **推荐 t1 用 `HpdAwarenessInterruptible`**，理由：
  1. 外接 DP/HDMI 本来就是可插拔的。AlwaysConnected 的语义是“永不断开”（内屏）。对 AlwaysConnected 的 child 调 `DxgkCbIndicateChildStatus`，行为没有定义【高置信】，所以 KMD 现在发给 t0/t1 的指示（`dock.c:582,587-591,620-627,817-827`）在 39.16 下很可能被忽略。
  2. 掌机模式下 AlwaysConnected 加上 B1 的幻影会产生一个永久的“通用非 PnP 显示器”。如果用户把 external-only 存进库，掌机 boot 时就可能内屏黑。
  3. AlwaysConnected 的 t1 拔掉以后 OS 看不到断开，见 §3.4 的恢复风险。

- **推荐的 child 模型**：
  - 板子有 DP 口（`DockAvailable` 等）时**固定报 2 个 children**，不在 StartDevice 等待，也不在运行时改数量。
  - 存在与否只通过 Interruptible + `QueryChildStatus`（返回 `STATUS_SUCCESS` 和真实的 `Connected`）+ `IndicateChildStatus` 表达。
  - 39.16 的动态数量会造成 B2：StartDevice 报 1，而 `QueryChildRelations` 按 2 计，返回 `BUFFER_TOO_SMALL`。

### A.4 OS 会不会传了 t1、但 `acquire_all_paths` 失败（EnumCount 增加而 `EnumSawTarget1=0`）？

**答：实际上不会。**

- `acquire_all_paths`（`panel_vidpn.c:71-122`）只有两种失败：
  - 路径数大于 2（`:94-95`）。1 个 source 加 2 个 target 最多 2 条路径，不可能发生。
  - DMM 回调本身失败（`pfnGetTopology`/`pfnGetNumPaths`/`pfnAcquire*PathInfo`），属于 dxgkrnl 内部错误。
- `EnumPathsMax` 是本次 boot 的最大值（`:662-666`），`EnumSawTarget1` 置位后不清。

剩余盲区有两个：

- (a) `EnumCount` 在 `Dc.owned` 检查**之前**就 +1（`:655-657`）。如果 `Dc.owned` 为假时来了一次含 t1 的 Enum，不会留下任何痕迹。
- (b) 回调失败时 `EnumResult` 会被后面的调用覆盖。

建议补充以下 trace（都在 PASSIVE，可写注册表）：

| 新 trace | 位置 | 用途 |
|---|---|---|
| `EnumNotOwned`（计数） | `:656` 前 | 排除盲区 (a) |
| `EnumAcquireFail` / `EnumAcquireLastStatus` | `:667` 后 | 排除盲区 (b) |
| `EnumShape1Int / EnumShape1Ext / EnumShape2`（计数） | `:688` 后 | 按形态统计 |
| `IsSupShape1Int / 1Ext / 2Clone / 2Src1`（计数） | `is_supported` `:592` 后 | 区分“1 路径外屏探测”和“复制探测” |
| `DdiRing0..15` + `DdiRingPos`：`(ddi<<24)\|(paths<<16)\|(targetMask<<8)\|(status&0xff)` | Enum、IsSupported、SetTimings、QChildStatus、QDevDesc、Indicate | 最近 16 次调用的时序 |
| `QDevDescStatus` / `QDevDescCount` | `panel.c:425` | t1 拿到的是 EDID 还是 NO_DESCRIPTOR |
| 把 `EnumTarget1` 改名为 `EnumPath1Target`（或补一个说明） | `:691` | 避免误读 |

### A.5 为什么 `SetDisplayConfig(SDC_TOPOLOGY_EXTERNAL|SDC_APPLY)` 返回 0 却什么都没做？三者有何差异？

**已经确定的部分：** 这三次尝试都没有产生任何含 t1 的 IsSupported（1 路径）、Enum 或 SetTimings。CCD 在调用 DMM/KMD **之前**就结束了，或者调用根本没有发生在控制台会话里。

**三者的关系【推断】：** Win+P 浮层和 `DisplaySwitch.exe /internal|/clone|/extend|/external` 最终调用的都是 `SetDisplayConfig(0,NULL,0,NULL, SDC_APPLY|SDC_TOPOLOGY_xxx)`。CCD 按“当前已连接显示器集合”查持久化库（`HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Configuration`），查不到就按默认策略生成。三者失败一致，说明根因相同。**`SDC_USE_SUPPLIED_DISPLAY_CONFIG` 是另一条路**：调用方直接给出路径集（加可选模式），不查拓扑库、不走默认策略，直接让 DMM 构建这个 VidPn。

**候选原因（§3 的工具一轮即可区分）：**

| 编号 | 假设 | 区分方法（dump/validate 中看什么） |
|---|---|---|
| H-S | 调用来自 SSH（OpenSSH 子进程在 session 0），不在控制台会话。文档说此时应返回 `ERROR_ACCESS_DENIED(5)`，但 session 0 下 CCD 的行为【不确定】，rc=0 并不能排除这一点 | `session`/`consoleSession`/`inConsole` |
| H-T | CCD 认为 t1 不可用：`targetAvailable=0`，或 t1 的 monitor 设备节点未启动（例如 Code 28），或者 `QDC_ALL_PATHS` 里根本没有 t1 | (s0,t1) 路径的 `available`；`TARGET_NAME.path` 是否为空；`Get-PnpDevice -Class Monitor` 的错误码 |
| H-I | CCD 没把 t0 识别为“内屏”（输出技术或 ACPI 关联不对），于是“仅外屏”拓扑算不出来 | t0 的 `tech`/`baseTech` 是否为 `0x80000000`；`VALIDATE` 下各 `TOPOLOGY_*` 的 rc |
| H-D | 持久化库里已有本显示器集合的异常条目 | `QDC_DATABASE_CURRENT` 的 topologyId；`Configuration` 键内容 |
| H-P | Display Policy Service（`DispBrokerDesktopSvc`）被精简或禁用，影响热插拔和投影策略【不确定】 | 服务状态 |

**能否先用 `QueryDisplayConfig(QDC_ALL_PATHS)` 判断 OS 是否已有 t1，再显式提交？答：能，§3 的工具正是这样做的。** 预期返回码见 §3.4。

### A.6 其它 OS/固件/ACPI/EDID 因素与缺失的 DDI/字段

| 因素 | 结论 |
|---|---|
| `VOT_DISPLAYPORT_EXTERNAL` | 正确。底座内部做 DP→HDMI 转换，对 OS 透明。**不是根因** |
| t0 的 `VOT_INTERNAL` 和 `AcpiUid=Boot.AcpiId` | 输出技术正确。CCD 是否把 t0 当作“集成显示器”，可能还依赖 ACPI `_DOD` 中对应 `_ADR` 的“内置平板”类型【不确定】→ H-I；读 `BootAcpiId` 并做 dump |
| EDID/描述符 | KMD 已有 EDID（`DockEdidResult=0`）。但 39.16 的等待在 62 ms 就结束了，早于 `discover()`，所以 OS 第一次对 t1 调 `QueryDeviceDescriptor` 时很可能拿到 `STATUS_MONITOR_NO_DESCRIPTOR`（`dock.c:939-951`），建成“通用非 PnP 显示器”；AlwaysConnected 下 OS 永远不会重读【推断】。这不阻断 CCD，但影响持久化库的 monitor 身份和显示器名称。需要 `QDevDescStatus` trace，或看 dump 中 `TARGET_NAME.flags` 的 bit2（`edidIdsValid`） |
| DPCD/链路 | 从未训练过（`LinkTrained=0`），与“OS 不尝试”无关 |
| `RecommendMonitorModes` | 1080p 首选加 720p，SRGB，8bpc，`MCO_DRIVER`。与 `add_target` 一致。**不是根因** |
| 新连接模型 DDI（`QueryConnectionChange`/`IndicateConnectorChange`/`DisplayDetectControl`） | 未实现。OS 对 t0 照常走 SetTimings，对 t1 也照常建了 monitor，说明旧的 child-status 模型可用。**不是“未尝试”的原因**【推断】。如果显式 apply 在 SetTimings 之后出现链路配置类异常，再考虑实现 |
| `SetTargetGamma/ContentType/AnalogCopyProtection/AdjustedColorimetry` | 未注册。属于可选 DDI，与枚举无关【推断】 |
| `set_timings_impl` 的严格检查 | `SetFlags.Value!=0` 会返回 `INVALID_PARAMETER`（`:1048`）；wire format 必须是 RGB8 + G22_P709（`:1099-1101`）。如果外接 EDID 宣称支持 YCbCr 或 10bpc，OS 可能选别的格式，导致 SetTimings 失败【不确定】。**是潜在风险，不是当前根因**；建议加 `SetTimingsWireFormat` trace |
| DRIVERCAPS（仓库 `query.c`） | `NUMPOWERCOMPONENTS=0`（没有运行时 PM），无 MPO。与 t1 无关 |
| 底座固件/DP Alt | `DockDpUp=1`、`HPD=1`、EDID 正常 → 底座侧正常 |
| Display Policy Service、monitor PnP 节点 | 见 A.5 的 H-P/H-T【不确定】 |

---

## 3. C.1 OS 侧显式提交（不改 KMD）——第一优先级

### 3.1 原理

1. **dump（只读）。** 在控制台会话中执行：
   - `QueryDisplayConfig`，分别用 `QDC_ALL_PATHS`、`QDC_ONLY_ACTIVE_PATHS`、`QDC_DATABASE_CURRENT`。
   - 对每条路径调用 `DisplayConfigGetDeviceInfo`，取 `TARGET_NAME(2)`、`TARGET_PREFERRED_MODE(3)`、`TARGET_BASE_TYPE(6)`、`SOURCE_NAME(1)`。
   - 记录服务状态、monitor PnP 节点、`GraphicsDrivers\Configuration|Connectivity`，以及 KMD 的 trace。
2. **validate（不改变任何东西）。**
   - 先对 `SDC_TOPOLOGY_INTERNAL/CLONE/EXTEND/EXTERNAL` 各做一次 `SDC_VALIDATE`，看 CCD 如何解析每种拓扑。
   - 再以 `QDC_ALL_PATHS` 中 `tgt.id==1` 的路径为基础，构造只含 s0→t1 的路径集，用 4 种变体做 `SDC_VALIDATE`：
     - V1：`SDC_USE_SUPPLIED_DISPLAY_CONFIG|SDC_ALLOW_CHANGES`，模式索引为 INVALID，由 CCD 选模式。
     - V2：`SDC_TOPOLOGY_SUPPLIED|SDC_ALLOW_PATH_ORDER_CHANGES`，从拓扑库取模式（库中没有时，预期返回 87 或 1610）。
     - V3：显式模式，源为 1280×720（或 1920×1080）32bpp，位置 (0,0)；目标取 `PREFERRED`，或 CEA 时序（720p：74.25 MHz，1650×750；1080p：148.5 MHz，2200×1125；均为 60/1）。加 `ALLOW_CHANGES`。
     - V4：同 V3，但不加 `ALLOW_CHANGES`（严格模式）。
   - 做完后读 KMD trace。若 `EnumSawTarget1` 变成 1，说明 CCD 已经开始为 t1 构建 VidPn。
3. **apply（会改变显示，有自动回退）。**
   - 先保存当前活动配置。
   - 用验证通过的变体做 `SDC_APPLY`（**不**加 `SDC_SAVE_TO_DATABASE`）。
   - 3 秒后读 trace。
   - 在 `KeepSeconds` 秒内如果出现 `keep` 文件，就保留；否则恢复保存的配置，恢复失败再用 `SDC_TOPOLOGY_INTERNAL`。

外屏路径的固定参数：`rotation=IDENTITY(1)`、`scaling=IDENTITY(1)`（KMD 外屏只支持 identity，`panel_vidpn.c:133-148`）。V1 用 `refresh=0/0` + `scanLineOrdering=UNSPECIFIED(0)`；按 MSDN，0/0 时必须用 UNSPECIFIED。

结构体大小（已手算核对）：`PATH_INFO` 72、`MODE_INFO` 64、`TARGET_DEVICE_NAME` 420、`SOURCE_DEVICE_NAME` 84、`TARGET_PREFERRED_MODE` 80（signal 位于偏移 32）、`TARGET_BASE_TYPE` 24。

### 3.2 脚本 `osenum.ps1`（ASCII，Windows PowerShell 5.1 + Add-Type，C# 5 语法）

> 【不确定】未在目标机上编译。如果 `Add-Type` 报错，按报错行修正；结构体和常量都已核对。脚本放在 `C:\Users\Public\osenum\osenum.ps1`。

```powershell
# osenum.ps1 -- CCD dump / validate / apply(external-only, auto-revert) / revert
# ASCII only. Must run in the ACTIVE CONSOLE session (see Run-InConsole, section 3.3).
param(
  [ValidateSet('dump','validate','apply','revert')][string]$Mode = 'dump',
  [int]$Variant = 1,        # 1 path-only USE_SUPPLIED|ALLOW_CHANGES, 2 TOPOLOGY_SUPPLIED, 3 path+modes ALLOW_CHANGES, 4 path+modes strict
  [int]$Target = 1,         # VidPn target id of the dock (= KMD Dock.Target / ChildUid 1)
  [int]$Width = 1280,       # source width for variants 3/4: 1280 or 1920
  [int]$KeepSeconds = 45,   # apply: auto-revert after N s unless $Dir\keep exists
  [string]$Dir = 'C:\Users\Public\osenum'
)
$ErrorActionPreference = 'Continue'
New-Item -ItemType Directory -Force -Path $Dir | Out-Null
$log = Join-Path $Dir ('{0}-{1:yyyyMMdd-HHmmss}.txt' -f $Mode, (Get-Date))
function W([string]$s) { Add-Content -Path $log -Value $s -Encoding UTF8 }

$src = @'
using System;
using System.IO;
using System.Text;
using System.Runtime.InteropServices;

public static class Ccd
{
    public const uint QDC_ALL_PATHS = 1, QDC_ONLY_ACTIVE_PATHS = 2, QDC_DATABASE_CURRENT = 4;
    public const uint SDC_TOPOLOGY_INTERNAL = 1, SDC_TOPOLOGY_CLONE = 2, SDC_TOPOLOGY_EXTEND = 4, SDC_TOPOLOGY_EXTERNAL = 8;
    public const uint SDC_TOPOLOGY_SUPPLIED = 0x10, SDC_USE_SUPPLIED_DISPLAY_CONFIG = 0x20, SDC_VALIDATE = 0x40, SDC_APPLY = 0x80;
    public const uint SDC_SAVE_TO_DATABASE = 0x200, SDC_ALLOW_CHANGES = 0x400, SDC_ALLOW_PATH_ORDER_CHANGES = 0x2000;
    public const uint PATH_ACTIVE = 1, IDX_INVALID = 0xFFFFFFFF;

    [StructLayout(LayoutKind.Sequential)] public struct LUID { public uint Low; public int High; }
    [StructLayout(LayoutKind.Sequential)] public struct RATIONAL { public uint Num; public uint Den; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_SOURCE { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint statusFlags; }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_TARGET
    {
        public LUID adapterId; public uint id; public uint modeInfoIdx; public uint outputTechnology;
        public uint rotation; public uint scaling; public RATIONAL refreshRate; public uint scanLineOrdering;
        public int targetAvailable; public uint statusFlags;
    }
    [StructLayout(LayoutKind.Sequential)] public struct PATH_INFO { public PATH_SOURCE src; public PATH_TARGET tgt; public uint flags; }
    [StructLayout(LayoutKind.Explicit, Size = 64)] public struct MODE_INFO
    {
        [FieldOffset(0)] public uint infoType; [FieldOffset(4)] public uint id; [FieldOffset(8)] public LUID adapterId;
        [FieldOffset(16)] public ulong pixelRate;
        [FieldOffset(24)] public uint hNum; [FieldOffset(28)] public uint hDen;
        [FieldOffset(32)] public uint vNum; [FieldOffset(36)] public uint vDen;
        [FieldOffset(40)] public uint activeCx; [FieldOffset(44)] public uint activeCy;
        [FieldOffset(48)] public uint totalCx; [FieldOffset(52)] public uint totalCy;
        [FieldOffset(56)] public uint videoStandard; [FieldOffset(60)] public uint scanLine;
        [FieldOffset(16)] public uint srcW; [FieldOffset(20)] public uint srcH;
        [FieldOffset(24)] public uint srcFmt; [FieldOffset(28)] public int srcX; [FieldOffset(32)] public int srcY;
    }
    [StructLayout(LayoutKind.Sequential)] public struct HEADER { public uint type; public uint size; public LUID adapterId; public uint id; }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct TARGET_NAME
    {
        public HEADER h; public uint flags; public uint tech; public ushort edidMfg; public ushort edidProd; public uint connector;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)] public string friendly;
        [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string path;
    }
    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)] public struct SOURCE_NAME
    {
        public HEADER h; [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 32)] public string gdi;
    }
    [StructLayout(LayoutKind.Sequential)] public struct BASE_TYPE { public HEADER h; public uint baseTech; }
    [StructLayout(LayoutKind.Explicit, Size = 80)] public struct PREFERRED
    {
        [FieldOffset(0)] public HEADER h; [FieldOffset(20)] public uint width; [FieldOffset(24)] public uint height;
        [FieldOffset(32)] public ulong pixelRate; [FieldOffset(40)] public uint hNum; [FieldOffset(44)] public uint hDen;
        [FieldOffset(48)] public uint vNum; [FieldOffset(52)] public uint vDen;
        [FieldOffset(56)] public uint activeCx; [FieldOffset(60)] public uint activeCy;
        [FieldOffset(64)] public uint totalCx; [FieldOffset(68)] public uint totalCy;
        [FieldOffset(72)] public uint videoStandard; [FieldOffset(76)] public uint scanLine;
    }

    [DllImport("user32.dll")] static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPath, out uint numMode);
    [DllImport("user32.dll")] static extern int QueryDisplayConfig(uint flags, ref uint numPath, [Out] PATH_INFO[] paths, ref uint numMode, [Out] MODE_INFO[] modes, IntPtr topology);
    [DllImport("user32.dll", EntryPoint = "QueryDisplayConfig")] static extern int QueryDisplayConfigDb(uint flags, ref uint numPath, [Out] PATH_INFO[] paths, ref uint numMode, [Out] MODE_INFO[] modes, out uint topology);
    [DllImport("user32.dll")] static extern int SetDisplayConfig(uint numPath, [In] PATH_INFO[] paths, uint numMode, [In] MODE_INFO[] modes, uint flags);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref TARGET_NAME r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref SOURCE_NAME r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref BASE_TYPE r);
    [DllImport("user32.dll")] static extern int DisplayConfigGetDeviceInfo(ref PREFERRED r);
    [DllImport("kernel32.dll")] static extern uint WTSGetActiveConsoleSessionId();
    [DllImport("kernel32.dll")] static extern uint GetCurrentProcessId();
    [DllImport("kernel32.dll")] static extern bool ProcessIdToSessionId(uint pid, out uint sid);
    [DllImport("user32.dll")] static extern IntPtr OpenInputDesktop(uint flags, bool inherit, uint access);
    [DllImport("user32.dll")] static extern bool CloseDesktop(IntPtr h);

    public static string Err(int rc)
    {
        switch (rc)
        {
            case 0: return "OK";
            case 5: return "ERROR_ACCESS_DENIED";
            case 31: return "ERROR_GEN_FAILURE";
            case 50: return "ERROR_NOT_SUPPORTED";
            case 87: return "ERROR_INVALID_PARAMETER";
            case 122: return "ERROR_INSUFFICIENT_BUFFER";
            case 1610: return "ERROR_BAD_CONFIGURATION";
            default: return "?";
        }
    }

    public static bool InConsole()
    {
        uint sid;
        if (!ProcessIdToSessionId(GetCurrentProcessId(), out sid)) return false;
        if (sid != WTSGetActiveConsoleSessionId()) return false;
        IntPtr d = OpenInputDesktop(0, false, 0x0100);
        if (d == IntPtr.Zero) return false;
        CloseDesktop(d);
        return true;
    }

    public static string Session()
    {
        uint sid;
        ProcessIdToSessionId(GetCurrentProcessId(), out sid);
        return string.Format("session={0} consoleSession={1} inConsole={2}", sid, WTSGetActiveConsoleSessionId(), InConsole());
    }

    static int Query(uint flags, out PATH_INFO[] p, out MODE_INFO[] m, out uint topo)
    {
        p = new PATH_INFO[0]; m = new MODE_INFO[0]; topo = 0;
        int rc = 122;
        for (int i = 0; i < 5 && rc == 122; i++)
        {
            uint np, nm;
            rc = GetDisplayConfigBufferSizes(flags, out np, out nm);
            if (rc != 0) return rc;
            p = new PATH_INFO[np]; m = new MODE_INFO[nm];
            if ((flags & QDC_DATABASE_CURRENT) != 0) rc = QueryDisplayConfigDb(flags, ref np, p, ref nm, m, out topo);
            else rc = QueryDisplayConfig(flags, ref np, p, ref nm, m, IntPtr.Zero);
            if (rc == 0) { Array.Resize(ref p, (int)np); Array.Resize(ref m, (int)nm); }
        }
        return rc;
    }

    static HEADER Hdr(uint type, Type t, LUID a, uint id)
    {
        HEADER h = new HEADER();
        h.type = type; h.size = (uint)Marshal.SizeOf(t); h.adapterId = a; h.id = id;
        return h;
    }

    static string TargetInfo(LUID a, uint id)
    {
        TARGET_NAME n = new TARGET_NAME(); n.h = Hdr(2, typeof(TARGET_NAME), a, id);
        int rc = DisplayConfigGetDeviceInfo(ref n);
        BASE_TYPE b = new BASE_TYPE(); b.h = Hdr(6, typeof(BASE_TYPE), a, id);
        int rcb = DisplayConfigGetDeviceInfo(ref b);
        PREFERRED pr = new PREFERRED(); pr.h = Hdr(3, typeof(PREFERRED), a, id);
        int rcp = DisplayConfigGetDeviceInfo(ref pr);
        return string.Format(
            "    TARGET_NAME rc={0} flags=0x{1:X} tech=0x{2:X} edid={3:X4}:{4:X4} conn={5} name='{6}' path='{7}'\r\n" +
            "    BASE_TYPE rc={8} baseTech=0x{9:X}\r\n" +
            "    PREFERRED rc={10} {11}x{12} active={13}x{14} total={15}x{16} pclk={17} v={18}/{19} vss=0x{20:X} scan={21}\r\n",
            rc, n.flags, n.tech, n.edidMfg, n.edidProd, n.connector, n.friendly, n.path,
            rcb, b.baseTech,
            rcp, pr.width, pr.height, pr.activeCx, pr.activeCy, pr.totalCx, pr.totalCy, pr.pixelRate, pr.vNum, pr.vDen, pr.videoStandard, pr.scanLine);
    }

    static string SourceInfo(LUID a, uint id)
    {
        SOURCE_NAME s = new SOURCE_NAME(); s.h = Hdr(1, typeof(SOURCE_NAME), a, id);
        int rc = DisplayConfigGetDeviceInfo(ref s);
        return string.Format("    SOURCE_NAME rc={0} gdi='{1}'\r\n", rc, s.gdi);
    }

    static string Describe(PATH_INFO[] p, MODE_INFO[] m)
    {
        StringBuilder sb = new StringBuilder();
        for (int i = 0; i < p.Length; i++)
        {
            PATH_INFO x = p[i];
            sb.AppendFormat("path[{0}] flags=0x{1:X} luid={2:X8}:{3:X8} src(id={4} modeIdx=0x{5:X} st=0x{6:X}) tgt(id={7} modeIdx=0x{8:X} tech=0x{9:X} rot={10} scale={11} refresh={12}/{13} scan={14} available={15} st=0x{16:X})\r\n",
                i, x.flags, x.tgt.adapterId.High, x.tgt.adapterId.Low, x.src.id, x.src.modeInfoIdx, x.src.statusFlags,
                x.tgt.id, x.tgt.modeInfoIdx, x.tgt.outputTechnology, x.tgt.rotation, x.tgt.scaling,
                x.tgt.refreshRate.Num, x.tgt.refreshRate.Den, x.tgt.scanLineOrdering, x.tgt.targetAvailable, x.tgt.statusFlags);
            sb.Append(TargetInfo(x.tgt.adapterId, x.tgt.id));
            sb.Append(SourceInfo(x.src.adapterId, x.src.id));
        }
        for (int i = 0; i < m.Length; i++)
        {
            MODE_INFO y = m[i];
            if (y.infoType == 1)
                sb.AppendFormat("mode[{0}] SOURCE id={1} {2}x{3} fmt={4} pos=({5},{6})\r\n", i, y.id, y.srcW, y.srcH, y.srcFmt, y.srcX, y.srcY);
            else if (y.infoType == 2)
                sb.AppendFormat("mode[{0}] TARGET id={1} active={2}x{3} total={4}x{5} pclk={6} h={7}/{8} v={9}/{10} vss=0x{11:X} scan={12}\r\n",
                    i, y.id, y.activeCx, y.activeCy, y.totalCx, y.totalCy, y.pixelRate, y.hNum, y.hDen, y.vNum, y.vDen, y.videoStandard, y.scanLine);
            else
                sb.AppendFormat("mode[{0}] type={1} id={2}\r\n", i, y.infoType, y.id);
        }
        return sb.ToString();
    }

    public static string Dump()
    {
        StringBuilder sb = new StringBuilder();
        sb.AppendLine(Session());
        uint[] fl = new uint[] { QDC_ALL_PATHS, QDC_ONLY_ACTIVE_PATHS, QDC_DATABASE_CURRENT };
        foreach (uint f in fl)
        {
            PATH_INFO[] p; MODE_INFO[] m; uint topo;
            int rc = Query(f, out p, out m, out topo);
            sb.AppendFormat("=== QDC flags=0x{0:X} rc={1} {2} paths={3} modes={4} topologyId=0x{5:X}\r\n", f, rc, Err(rc), p.Length, m.Length, topo);
            if (rc == 0) sb.Append(Describe(p, m));
        }
        return sb.ToString();
    }

    public static string TopologyProbe()
    {
        StringBuilder sb = new StringBuilder();
        uint[] t = new uint[] { SDC_TOPOLOGY_INTERNAL, SDC_TOPOLOGY_CLONE, SDC_TOPOLOGY_EXTEND, SDC_TOPOLOGY_EXTERNAL };
        foreach (uint f in t)
        {
            int rc = SetDisplayConfig(0, null, 0, null, f | SDC_VALIDATE);
            sb.AppendFormat("VALIDATE topology=0x{0:X} rc={1} {2}\r\n", f, rc, Err(rc));
        }
        return sb.ToString();
    }

    public static int Submit(int variant, uint targetId, uint width, bool apply, StringBuilder log)
    {
        PATH_INFO[] all; MODE_INFO[] am; uint topo;
        int rc = Query(QDC_ALL_PATHS, out all, out am, out topo);
        if (rc != 0) { log.AppendFormat("QDC_ALL_PATHS rc={0} {1}\r\n", rc, Err(rc)); return rc; }
        int k = -1;
        for (int i = 0; i < all.Length; i++) if (all[i].tgt.id == targetId) { k = i; break; }
        if (k < 0) { log.AppendLine("target id not present in QDC_ALL_PATHS: CCD does not expose this target"); return -1; }
        PATH_INFO x = all[k];
        log.AppendFormat("base path[{0}] src={1} tgt={2} available={3} tech=0x{4:X} flags=0x{5:X}\r\n",
            k, x.src.id, x.tgt.id, x.tgt.targetAvailable, x.tgt.outputTechnology, x.flags);
        x.flags = PATH_ACTIVE;
        x.src.statusFlags = 0; x.tgt.statusFlags = 0;
        x.src.modeInfoIdx = IDX_INVALID; x.tgt.modeInfoIdx = IDX_INVALID;
        x.tgt.rotation = 1;                 // IDENTITY: dock path supports identity only
        x.tgt.scaling = 1;                  // IDENTITY
        x.tgt.refreshRate.Num = 0; x.tgt.refreshRate.Den = 0;
        x.tgt.scanLineOrdering = 0;         // UNSPECIFIED (required with refresh 0/0)
        PATH_INFO[] p = new PATH_INFO[] { x };
        MODE_INFO[] m = null;
        uint flags = apply ? SDC_APPLY : SDC_VALIDATE;
        if (variant == 1) flags |= SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES;
        else if (variant == 2) flags |= SDC_TOPOLOGY_SUPPLIED | SDC_ALLOW_PATH_ORDER_CHANGES;
        else
        {
            uint w = width == 1920 ? 1920u : 1280u, h = w == 1920 ? 1080u : 720u;
            bool fhd = w == 1920;
            m = new MODE_INFO[2];
            m[0].infoType = 1; m[0].id = x.src.id; m[0].adapterId = x.src.adapterId;
            m[0].srcW = w; m[0].srcH = h; m[0].srcFmt = 4; m[0].srcX = 0; m[0].srcY = 0;   // 4 = DISPLAYCONFIG_PIXELFORMAT_32BPP
            m[1].infoType = 2; m[1].id = x.tgt.id; m[1].adapterId = x.tgt.adapterId;
            PREFERRED pr = new PREFERRED(); pr.h = Hdr(3, typeof(PREFERRED), x.tgt.adapterId, x.tgt.id);
            int rcp = DisplayConfigGetDeviceInfo(ref pr);
            bool usePreferred = rcp == 0 && pr.activeCx == w && pr.activeCy == h;
            if (usePreferred)
            {
                m[1].pixelRate = pr.pixelRate; m[1].hNum = pr.hNum; m[1].hDen = pr.hDen; m[1].vNum = pr.vNum; m[1].vDen = pr.vDen;
                m[1].activeCx = pr.activeCx; m[1].activeCy = pr.activeCy; m[1].totalCx = pr.totalCx; m[1].totalCy = pr.totalCy;
                m[1].videoStandard = pr.videoStandard; m[1].scanLine = pr.scanLine;
            }
            else
            {
                m[1].pixelRate = fhd ? 148500000UL : 74250000UL;
                m[1].hNum = fhd ? 67500u : 45000u; m[1].hDen = 1; m[1].vNum = 60; m[1].vDen = 1;
                m[1].activeCx = w; m[1].activeCy = h; m[1].totalCx = fhd ? 2200u : 1650u; m[1].totalCy = fhd ? 1125u : 750u;
                m[1].videoStandard = 255; m[1].scanLine = 1;    // D3DKMDT_VSS_OTHER, PROGRESSIVE
            }
            p[0].src.modeInfoIdx = 0; p[0].tgt.modeInfoIdx = 1;
            p[0].tgt.refreshRate.Num = m[1].vNum; p[0].tgt.refreshRate.Den = m[1].vDen; p[0].tgt.scanLineOrdering = m[1].scanLine;
            flags |= SDC_USE_SUPPLIED_DISPLAY_CONFIG;
            if (variant == 3) flags |= SDC_ALLOW_CHANGES;
            log.AppendFormat("explicit modes: source {0}x{1}, target from {2} (preferred rc={3} {4}x{5})\r\n",
                w, h, usePreferred ? "PREFERRED" : "CEA table", rcp, pr.activeCx, pr.activeCy);
        }
        rc = SetDisplayConfig(1, p, m == null ? 0u : (uint)m.Length, m, flags);
        log.AppendFormat("SetDisplayConfig variant={0} flags=0x{1:X} rc={2} {3}\r\n", variant, flags, rc, Err(rc));
        return rc;
    }

    static byte[] Raw(object o)
    {
        int n = Marshal.SizeOf(o); byte[] b = new byte[n]; IntPtr h = Marshal.AllocHGlobal(n);
        try { Marshal.StructureToPtr(o, h, false); Marshal.Copy(h, b, 0, n); } finally { Marshal.FreeHGlobal(h); }
        return b;
    }
    static object Cook(byte[] b, Type t)
    {
        IntPtr h = Marshal.AllocHGlobal(b.Length);
        try { Marshal.Copy(b, 0, h, b.Length); return Marshal.PtrToStructure(h, t); } finally { Marshal.FreeHGlobal(h); }
    }

    public static int Save(string file)
    {
        PATH_INFO[] p; MODE_INFO[] m; uint t;
        int rc = Query(QDC_ONLY_ACTIVE_PATHS, out p, out m, out t);
        if (rc != 0) return rc;
        using (BinaryWriter w = new BinaryWriter(File.Create(file)))
        {
            w.Write(p.Length); w.Write(m.Length);
            foreach (PATH_INFO x in p) w.Write(Raw(x));
            foreach (MODE_INFO y in m) w.Write(Raw(y));
        }
        return 0;
    }

    public static int Revert(string file, StringBuilder log)
    {
        int rc;
        if (File.Exists(file))
        {
            PATH_INFO[] p; MODE_INFO[] m;
            using (BinaryReader r = new BinaryReader(File.OpenRead(file)))
            {
                int np = r.ReadInt32(), nm = r.ReadInt32();
                int sp = Marshal.SizeOf(typeof(PATH_INFO)), sm = Marshal.SizeOf(typeof(MODE_INFO));
                p = new PATH_INFO[np]; m = new MODE_INFO[nm];
                for (int i = 0; i < np; i++) p[i] = (PATH_INFO)Cook(r.ReadBytes(sp), typeof(PATH_INFO));
                for (int i = 0; i < nm; i++) m[i] = (MODE_INFO)Cook(r.ReadBytes(sm), typeof(MODE_INFO));
            }
            rc = SetDisplayConfig((uint)p.Length, p, (uint)m.Length, m, SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES);
            log.AppendFormat("revert(saved active config) rc={0} {1}\r\n", rc, Err(rc));
            if (rc == 0) return 0;
        }
        rc = SetDisplayConfig(0, null, 0, null, SDC_APPLY | SDC_TOPOLOGY_INTERNAL);
        log.AppendFormat("revert(SDC_TOPOLOGY_INTERNAL) rc={0} {1}\r\n", rc, Err(rc));
        return rc;
    }
}
'@
Add-Type -TypeDefinition $src -Language CSharp

$kmd = 'HKLM:\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters'
$names = @('KmdBuild','BootId','BootTargetId','BootAcpiId','DockChildren','QChildRelationsCount','QChildRelationsDock','QChildUid1',
  'QChildStatusCalls','QChildStatusConnected','QDevDescUid','RecModesTarget','ChildIndicated','ChildIndicatedCount','ChildIndicateReturn','ConnectIndicated',
  'IsSupVidPnPaths','IsSupVidPnResult','IsSupVidPnReason','IsSupVidPnTarget0','IsSupVidPnTarget1','IsSupVidPnSrc0','IsSupVidPnSrc1',
  'IsSupVidPnRot0','IsSupVidPnRot1','IsSupVidPnScale0','IsSupVidPnScale1','IsSupExtCount','IsSupExtSrc','IsSupExtTgt','IsSupExtStatus',
  'EnumCount','EnumPaths','EnumPathsMax','EnumTarget','EnumTarget0','EnumTarget1','EnumPivot','EnumResult','EnumSawTarget1',
  'SetTimingsSeen','SetTimingsPathCount','SetTimingsActiveCount','SetTimingsActiveTarget','SetTimingsDeactivateStatus','set_timings',
  'DockSetTargetTarget','DockSetTargetExternal','DockSetTargetMode','DockSetTargetMappedMode','DockSetTargetResult','DockSetTargetOpenStatus',
  'DockLinkFailures','DockLinkRetryMs','DockLinkTrained','DockSelected','DockHpd','DockOnline','DockConnected','DockModes','DockEdidResult','DockModeFallback')
function Traces([string]$tag) {
  $p = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
  W ('--- KMD traces ({0}) {1:HH:mm:ss}' -f $tag, (Get-Date))
  foreach ($n in $names) {
    $v = $p.$n
    if ($null -ne $v) { W ('{0,-28} {1,12}  0x{1:X8}' -f $n, $v) } else { W ('{0,-28} (absent)' -f $n) }
  }
}

W ('mode={0} variant={1} target={2} width={3} user={4} {5}' -f $Mode, $Variant, $Target, $Width, [Environment]::UserName, [Ccd]::Session())
switch ($Mode) {
  'dump' {
    W ([Ccd]::Dump())
    W ((Get-Service DispBrokerDesktopSvc,DisplayEnhancementService,DeviceInstall,DsmSvc,PlugPlay -ErrorAction SilentlyContinue |
        Format-Table Name,Status,StartType -AutoSize | Out-String -Width 200))
    W ((Get-PnpDevice -Class Monitor -ErrorAction SilentlyContinue |
        Format-Table Status,ConfigManagerErrorCode,Present,FriendlyName,InstanceId -AutoSize | Out-String -Width 300))
    W ((Get-CimInstance -Namespace root\wmi -ClassName WmiMonitorConnectionParams -ErrorAction SilentlyContinue |
        Format-Table InstanceName,VideoOutputTechnology,Active -AutoSize | Out-String -Width 300))
    W ((reg.exe query 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Configuration' /s 2>&1) | Out-String)
    W ((reg.exe query 'HKLM\SYSTEM\CurrentControlSet\Control\GraphicsDrivers\Connectivity' /s 2>&1) | Out-String)
    Traces 'dump'
  }
  'validate' {
    Traces 'before'
    W ([Ccd]::TopologyProbe())
    foreach ($v in 1,2,3,4) {
      $sb = New-Object System.Text.StringBuilder
      [void][Ccd]::Submit($v, [uint32]$Target, [uint32]$Width, $false, $sb)
      W $sb.ToString()
    }
    Start-Sleep -Seconds 2
    Traces 'after-validate'
  }
  'apply' {
    if (-not [Ccd]::InConsole()) { W 'ABORT: not running in the active console session'; break }
    $save = Join-Path $Dir 'active-before-apply.bin'
    $keep = Join-Path $Dir 'keep'
    Remove-Item $keep -ErrorAction SilentlyContinue
    W ('save active config rc=' + [Ccd]::Save($save))
    Traces 'before'
    $sb = New-Object System.Text.StringBuilder
    $rc = [Ccd]::Submit($Variant, [uint32]$Target, [uint32]$Width, $true, $sb)
    W $sb.ToString()
    Start-Sleep -Seconds 3
    Traces 'after-apply+3s'
    W ([Ccd]::Dump())
    if ($rc -eq 0) { for ($i = 0; $i -lt $KeepSeconds -and -not (Test-Path $keep); $i++) { Start-Sleep -Seconds 1 } }
    if (Test-Path $keep) { W 'KEEP file found: external-only stays active (NOT saved to the CCD database)' }
    else {
      $sb2 = New-Object System.Text.StringBuilder
      [void][Ccd]::Revert($save, $sb2)
      W $sb2.ToString()
      Start-Sleep -Seconds 2
      Traces 'after-revert'
    }
  }
  'revert' {
    $sb = New-Object System.Text.StringBuilder
    [void][Ccd]::Revert((Join-Path $Dir 'active-before-apply.bin'), $sb)
    W $sb.ToString()
  }
}
```

### 3.3 在控制台会话里运行（由人手动执行；从 SSH 管理员 shell 注册“仅在用户登录时运行”的交互任务）

```powershell
# 1) 先把 osenum.ps1 拷到 C:\Users\Public\osenum\
$u = (Get-CimInstance Win32_ComputerSystem).UserName          # 控制台登录用户（DOMAIN\user）
if (-not $u) { throw 'nobody is logged on at the console' }
function Run-InConsole([string]$name, [string]$arg) {
  $a = New-ScheduledTaskAction -Execute 'powershell.exe' `
       -Argument ('-NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\Users\Public\osenum\osenum.ps1 ' + $arg)
  $p = New-ScheduledTaskPrincipal -UserId $u -LogonType Interactive -RunLevel Limited
  Register-ScheduledTask -TaskName $name -Action $a -Principal $p -Force | Out-Null
  Start-ScheduledTask -TaskName $name
}
# 2) 只读：dump
Run-InConsole 'OsEnumDump' '-Mode dump'
Start-Sleep 15; Get-ChildItem C:\Users\Public\osenum\dump-*.txt | Sort-Object LastWriteTime | Select-Object -Last 1 | Get-Content
# 3) 不改变任何东西：validate
Run-InConsole 'OsEnumValidate' '-Mode validate -Width 1280'
# 4) 改变显示（有自动回退；先读 §3.4 的风险）：apply
Run-InConsole 'OsEnumApply' '-Mode apply -Variant 1 -KeepSeconds 45'
#    电视出图后，在 45 s 内执行：New-Item C:\Users\Public\osenum\keep -ItemType File
# 5) 手动回退：Run-InConsole 'OsEnumRevert' '-Mode revert'
# 6) 清理：Get-ScheduledTask -TaskName 'OsEnum*' | Unregister-ScheduledTask -Confirm:$false
```

- `-LogonType Interactive` 表示任务在已登录用户的交互会话中运行，不需要保存密码。如果 dump 的第一行是 `inConsole=False`，说明任务方式无效，请在设备上手动运行脚本。
- **全部测试请插着底座（充电）进行。** 只有 `apply` 那一步需要电视开着来目视确认，这是测试要求，不是方案要求；KMD trace（`DockSelected`/`LinkTrained`）本身也能判定成败。dump 和 validate 不要求显示器亮着。

### 3.4 预期结果与决策树

**dump：**

| 现象 | 结论 → 下一步 |
|---|---|
| `inConsole=False` | 以前的 SSH 测试结果无效（H-S），改用任务或本机运行后重测 |
| `QDC_ALL_PATHS` 中没有 `tgt.id=1` 的路径 | CCD 不认识 t1 → 查 KMD 的 child/monitor 节点（§5 中的 P1/P2） |
| 有这条路径，但 `available=0` | CCD 认为 t1 上没有可用显示器（H-T）→ 看 `Get-PnpDevice` 的错误码（例如 28）、`TARGET_NAME.path` 是否为空；改用 Interruptible + 真实状态（§5） |
| t0 的 `tech/baseTech` 不等于 `0x80000000` | H-I：CCD 不把 t0 当内屏 → 查 `BootAcpiId` 与 ACPI `_DOD` |
| `topologyId` 异常，或 `Configuration` 中有本集合的旧条目 | H-D → 记录下来。是否清库由人决定，必须先 `reg export` 备份 |
| `DispBrokerDesktopSvc` 被禁用 | H-P【不确定】→ 记录，可作 A/B |

**validate：**

| 现象 | 结论 |
|---|---|
| `TOPOLOGY_EXTERNAL` 返回 0，V1/V3 也返回 0 | CCD 能构建 external-only → 做 apply |
| `TOPOLOGY_EXTERNAL` 返回 0 但 V1 失败 | CCD 的拓扑库或策略层有问题，显式路径层没问题 → 用 V3 |
| V1 返回 1610（`BAD_CONFIGURATION`），之后 `EnumSawTarget1=1` | KMD 的 Enum 没给出协调的模式集 → 修 `enumerate_modes` 的外部分支（看 `EnumResult`/`EnumPivot`） |
| V1 返回 1610，`EnumSawTarget1` 仍为 0 | CCD 根本没问 KMD（monitor/源模式层）→ 回到 dump 的 H-T |
| 全部返回 87 | 参数问题 → 换变体，把日志发回分析 |
| 全部返回 5 | 不在控制台会话 |

**apply（V1，或 validate 通过的那个变体）：**

- **成功判据：** rc=0，并且 trace 中依次出现：
  - `IsSupVidPnPaths=1` 且 `IsSupVidPnTarget0=1`；
  - `EnumSawTarget1=1`，`EnumTarget=1`；
  - `SetTimingsActiveTarget=1`（`SetTimingsPathCount=2`：t0 停用、t1 激活）；
  - `DockSetTargetExternal=1`，`DockSetTargetResult=0`；
  - `DockLinkTrained=1`，`DockSelected=1`；`set_timings=0`。

  现象：内屏黑，电视显示 1920×1080（或 1280×720）的桌面。
- rc=31 且 `DockSetTargetResult≠0`：链路、SOR 或视频启动失败（看 `DockLinkFailures`/`DockSetTargetOpenStatus`）。OS 会自动回到内屏。
- rc=0、`DockSelected=1`，但电视黑：翻页路径问题（仓库 `panel_scanout.c:153-158` 的尺寸校验，或地址）。需要补 `DockFlipReject` trace。

> ⚠️ **apply 的已知风险（B15，见 §4）**：外屏激活成功后，约 250 ms 内 `notify()` 会隐藏面板（`dock.c:594-603`）。之后再激活 t0 会被 `dock.c:991-992` 以 NOT_READY 拒绝，而停用外屏时又把 `Selected` 设回 TRUE（`dock.c:1005`）。所以**插着底座时自动回退很可能失败**。日志会显示 `revert rc=31` 之类。OS 通常会重新激活外屏，电视继续显示。
>
> 恢复办法：**由人手动拔出底座**。KMD 的 `notify()` 在 `!connected` 分支会恢复面板（`dock.c:554-575`）。
> - 在 39.15（Interruptible）上，OS 能看到 t1 断开，会自动回到内屏。
> - 在 39.16（AlwaysConnected）上，OS 可能看不到断开（指示被忽略【推断】），也许只能由人手动重启。
>
> **所以 apply 最好在 39.15 上做**，或者等 39.17 修好 B15 再做。dump 和 validate 在 39.16 上做没有问题。
>
> 另外：如果出现 TDR 或蓝屏，系统是否自动重启取决于 `CrashControl\AutoReboot`。测试前可以只读查看这个值，不要改。

### 3.5 apply 成功之后如何固化

1. **先修 B1、B2、B15（39.17）**，消除幻影 t1 和“切回内屏失败”。否则把 external-only 存进库以后，掌机 boot 可能黑屏。
2. 方案 A（零常驻）：用成功的变体加 `SDC_SAVE_TO_DATABASE` 再提交一次。此后同一台电视或底座接入时，CCD 会自动回忆 external-only，Win+P 也会恢复正常。存库前先 `reg export` 备份 `GraphicsDrivers\Configuration` 和 `Connectivity`。
3. 方案 B（常驻）：做一个登录任务，内容是轮询 `QDC_ALL_PATHS`：当 t1 可用但未激活时执行 `Submit(V1, apply)`；底座拔出时 CCD 会自动回到内屏。
4. 方案 C（KMD 自动切）：见 §6.2，有风险，需要开关。

---

## 4. B 部分：代码审查（39.14–39.16，加上 SB29 和 swbatt v6）

| ID | 严重度 | 位置 | 触发条件 → 后果 | 建议 |
|---|---|---|---|---|
| **B1** | **高** | `dock.c:877-887`；`:160-168`；`:432`；`render_miniport.c:233-238`；`panel.c:313-314` | `TgGpuDockOnline` 认三种证据，其中两种是 KMD 自己造的：回调模式下 `request()` 在 `!HpdProbed` 或 reprobe 时**自己合成** `Flags=3` 的 `BatteryReply`；`open_port` 自己 claim 得到 `Provider&&RailClaimed`。因为 `register_dp_callback` 用 `ExCreateCallback(...,TRUE,TRUE)`（`dock.c:357`）总能创建对象，回调模式等于常开。**掌机/无底座 boot 时**：第一次 poll 就“在线”，等待在约 62 ms 返回 0，children=2，t1 以 AlwaysConnected 报给 OS（幻影“通用非 PnP 显示器”）。之后每次 reprobe（5→10→20→30 s，`:736-742`）：打开端口、claim DP 轨、`discover` 失败、兜底 `connected`；下一次 poll 门关闭、`valid=FALSE`、retire、离线。结果是 t1 反复连上又断开（Interruptible 下 OS 会看到 monitor 反复到达/离开），DP 供电反复开关，耗电 | `Online` 只认外部证据：**新鲜的 SB `DpUp`**（7 s 规则，与 `request()` 相同）、**已锁存的 AUX HPD**、**EDID 已读**（§5 中的 P1）。`request()` 的门可以保留，但它只决定“是否去探测”，**不能当作存在证据** |
| **B15** | **高** | `dock.c:594-603`（选中外屏后隐藏面板并指示 t0 断开）、`:991-992`（`PanelHidden` 时拒绝激活 t0）、`:1002-1008`（停用外屏仍置 `Selected=TRUE`）、`:620-627` | 外屏激活成功后，Win+P“仅电脑屏幕”或任何回退都失败：SetTimings 返回 NOT_READY。插着底座时面板回不来；只有拔掉底座才会走 `:554-575` 恢复。t0 是 AlwaysConnected，对它的断开指示很可能被 OS 忽略，OS 仍会去激活 t0，必然撞上这个保护 | 激活 t0 时：停视频、`select_panel`、`SetTargetActive(TRUE)`、清 `PanelHidden`/`PanelRestorePending`，不再返回 NOT_READY。停用外屏时 `Selected=FALSE`。不再给 AlwaysConnected 的 t0 发状态指示（§5 中的 P6） |
| **B2** | **高** | `render_miniport.c:238`（降为 1，但 `Dock.Reported` 在 `:217` 仍为 TRUE）+ `panel.c:313-319`（按实时 `dock_ready` 重新计算 count） | StartDevice 因超时（`wr=1`，例如 SB 晚于 GPU 启动、`files()` 失败 3 s）报 1 个 child；随后 `Online` 变真，`QueryChildRelations` 算出 count=2，而 OS 的缓冲区只有 56 字节，返回 `BUFFER_TOO_SMALL`，**适配器启动失败**（黑屏或 Basic Display）。OS 在恢复、重启设备时是否会再调 `QueryChildRelations`【不确定】，若会，风险更大 | 在 StartDevice 中固定数量，记入 `a->Panel.ReportedChildren`，`QueryChildRelations` 只按这个数填写（§5 中的 P2/P3） |
| B3 | 中 | `dock.c:537-539`、`795`；`render_miniport.c:200-202` | `notify()` 只要 `Reported&&ChildReported` 成立就会运行，而 `ChildReported` 在 StartDevice 返回**之前**就置位，dock 线程一启动就调 `notify`，所以 `DxgkCbIndicateChildStatus` 可能早于 `QueryChildRelations`，行为未定义。另外对 AlwaysConnected 的 t0（和 39.16 的 t1）发指示也是未定义行为【高置信】 | `notify()` 要求 `NotifyReady`（只在 `QueryChildRelations` 里置位）；不再给 AlwaysConnected 的 child 发指示 |
| B4 | 中 | `panel.c:391-400` | Interruptible 配置下，t1 未连接时 `QueryChildStatus` 返回 `STATUS_DEVICE_NOT_READY`，而不是 `SUCCESS` + `Connected=FALSE`。OS 如何处理失败没有定义【推断】 | 返回 `SUCCESS` 和真实的 `Connected` |
| B5 | 中 | `panel_vidpn.c:456-458`、`604-617`、`839-853`、`887-895` | 外部路径放行 Native/Unsupported 源，导致复制探测被回答为支持；`validate_commit` 对 2-path 只开外屏，OS 以为在复制，状态不一致；如果真的提交了 720×1280 源，DC B 的翻页会被拒绝 | 1 路径时只接受 Unpinned 或与目标一致的 dock 源；2-path 采用 K7 A/B（§5 中的 P8） |
| B6 | 中 | `panel_vidpn.c:735-752` | 2-path 的 Enum 先为 s0 建了“native + dock”源集，随后内屏分支用 `add_source(...,0,TRUE)` 覆盖成只有 native；外屏目标只有 dock 模式，identity 缩放下没有交集，协同模式集合是假的 | 采用 K7 后不再触发；否则 2-path 直接返回 `INVALID_VIDPN_TOPOLOGY` |
| B7 | 中 | `dock.c:459-465` | `DP_ENABLE` 失败（0xB5）被忽略。0xB5=`STATUS_IO_TIMEOUT`，来源是 swbatt 的 I2C5/MAX77620 LDO8 桥：`I2c5Lock` 等待 200 ms 超时（`swbatt.c:725-738`、`1173-1184`），**与 39.9 的 I2C1 0xB5 不是同一来源**【推断】。如果 LDO8 不是 UEFI 遗留开着的，之后 AUX 或训练会失败；兜底在线又让 t1 看起来可用，要到 SetTimings 才失败（OS 回退，有 1→30 s 退避） | 记录 `DockDpEnable`；失败时重试几次再放弃；把“可训练”和“可读 HPD/EDID”分开 |
| B8 | 中 | `switchbattery.c:1020-1027`、`633-662` | PD 退避期间（`PdReset=0` 时，3 次失败后退避 30 s）SB 每次 poll 都 `SwBatDpSetUp(TRUE)`，KMD 的 7 s 新鲜度检查永远满足。拔掉底座后最多约 30 s（I2C 一直坏则无限）仍算在线，B1 修好后仍有短暂幻影 | 只有最近一次成功 PD 读在 10 s 以内才刷新 Up（与 `LastPdOkTickLo` 比较） |
| B9 | 低 | `switchbattery.c:1962` | SB 1.0.0.29 仍写 `DriverVersion=28`，无法用 trace 区分 28 和 29。（SB 的 trace 是粘滞的，不会被清掉，这一点在这里尤其不利） | 改成 29。INF 的 `DriverVer` 也一并核对 |
| B10 | 低 | `render_miniport.c:225-244` | 3 s StartDevice 等待：在 PASSIVE，**本文件范围内不持** `DispatchGate`（dock 线程在 `dock.c:468` 拿这个锁，StartDevice 包装没有持有），所以**不会死锁**【确定（限于所读代码）】。最坏拖慢 3 s。由于 B1，几乎从不真的等待，形同无用。dock 线程在 StartDevice 期间调 `DxgkCbSynchronizeExecution`/`IndicateChildStatus` 是否安全【不确定】 | 删除等待（P2）；B3 修好后不会在启动阶段发指示 |
| B11 | 低 | `adapter.c:127/129/130/161`；`render_miniport.c:135/137/199/219/222/238`；`dock.c:72` | children 在两处决定；`ResetTripwires` 调两次，`TraceReset` 调三次 | 只保留 `render_miniport.c` 一处决定 |
| B12 | 低 | `panel_vidpn.c:691`；`panel.c:415-430`；`dock.c:529` | `EnumTarget1` 命名误导；`QDevDesc` 的返回值没记录；`ChildIndicateReturn` 只记最后一次 | 见 A.4 的新 trace |
| B13 | 低 | `check3910.ps1:19`；任务书 §1 表第 18 行 | 哈希校验用的是**诱饵** `tegrapurender_v232.sys`（无 g）。`KmdBuild` canary 证明加载的文件是对的，但这个哈希校验无效 | 改成从服务 `tegragpurender` 的 `ImagePath` 取路径再算哈希 |
| B14 | 信息 | `panel.c:425`，`dock.c:939-951` | AlwaysConnected 加上 62 ms 等待：OS 第一次读 t1 的 EDID 很可能拿到 NO_DESCRIPTOR，之后永不重读【推断】 | Interruptible：EDID 读到之后才报 `Connected`；HPD 低但有 `DpUp` 时，用兜底模式报已连接；EDID 从无到有时，若 t1 未激活，可以“断开→连接”一次 |

**`QChildRelationsWake` 中的 `KeSetEvent`（`panel.c:343-349`）：** PASSIVE 下对同步事件调 `KeSetEvent` 是安全的，没有重入问题【确定】。改成 Interruptible 后 OS 本来就会调 `QueryChildStatus`，这个唤醒可以去掉。

**39.16 trace 复核：**
- `QChildOptimistic` 现在只读（`panel.c:380-385` 写的是另一个名字 `QChildOptActive`），没有同名写入，修复成立。
- 持久化计数器（`EnumSawTarget1`/`EnumPathsMax`/`EnumCount`/`IsSupExt*`/`*Seen`）在 `dock.c:68`、`845` 清零。启动后只在 KMD 内部被调用时更新，内屏调用不会把它们清掉，含义正确。
- `trace_change` 的缓存哨兵是 `0x7fffffff`（`dock.c:51-56`），所以值 0 也会写出。
- `TgGpuRecordValue` 有 IRQL 保护（`trace_compat.c:331`）。

**SB 1.0.0.29（D 部分）：**
- S1（`:1244-1250`）：充电器读失败时不切角色、不退 DP，正确。
- S3（`:1031-1047`）：ALERT 在读失败时保留到下次。正确，但 trace 名 `DockAlertLost` 有误导性，实际是“保留中”。
- S4：`PdReset` 默认 0（`:1410-1412`），正确。
- S2：`AdoptInheritedDp` 默认 1（`:1413`），正确。
- `DpUp` 在 `Dock.configured` 期间每次 poll 都重发（`:1085-1092`），解决了 KMD 晚注册收不到的问题。
- 粘滞问题见 B8；版本号见 B9。

**swbatt v6：**
- `Transfer()`、`PdRead()`、`PdReadBytes()` 开头就 `return FALSE`（`swbatt.c:180-184`、`1463-1471`、`1601-1609`）。其余对 `g_i2c[...]` 的访问都在 return 之后，不可达；`:2089` 只做了映射。**没有可执行的 I2C1 访问，W1 完成【确定】。**
- 副作用：
  - gauge、TMP451、ALC5639 全部读写失败；
  - 风扇恒为 100%（`:1866-1871`）；
  - 软件过温关机失效（`:1936`，`soc_dC=-1` 永远达不到 85 ℃），只能靠硬件 SOC_THERM（是否由 UEFI 配置【不确定】）；
  - 耳机切换失效；
  - `UsbStart` 不再为 OTG 供电（由 SB v4+ 的 BQ OTG 承担）。
- `bat.txt` 中 `gauge=FAIL pct100=0 … soc_dC=-1 pcb_C=-1 fan=100`、`charge: input=FFFFFFFF` **都是预期假象，不再能作为 I2C1 健康的证据。**
- swbatt 不注册电池（`:2147-2151`），所以不会出现第二块“永远接 AC”的假电池。
- 建议：v7 把温度、风扇、耳机改经 SPB（tegra210i2c）或 SB 的 IOCTL 访问，至少恢复过温保护。

**I2C1 恢复的因果：**
- T2（`PdPoll=0`/`PdReset=0`）关不掉 swbatt v5 在 `UsbStart` 中直接操作 I2C1 控制器（packet 模式、FIFO flush、改 CNFG）；v6 去掉了这些，随后 I2C1 恢复。这与 **H2（swbatt 抢占控制器）** 一致，可能性最高；H4 已被 S4 缓解；H3/H5 不能排除。
- **因果还不确凿**：需要多次冷启动后 `I2C_C000_Timeouts` 仍不增长。**建议保留 SB29 + v6，不要为了验证而回滚到 v5。**

---

## 5. C.2 KMD 最小改动（39.17 草案，可逐项回滚）

**P1 `TgGpuDockOnline` 只认外部证据**（`dock.c:877-887`）：

```c
static BOOLEAN dp_up_fresh(TG_GPU_DOCK *d)          /* 与 request() 的 7 s 规则一致 */
{
    KIRQL irql; BOOLEAN up; ULONGLONG now=KeQueryInterruptTime();
    KeAcquireSpinLock(&d->DpLock,&irql);
    up=d->DpUp&&d->DpTime&&now>=d->DpTime&&now-d->DpTime<=70000000ULL;
    KeReleaseSpinLock(&d->DpLock,irql);
    return up;
}
BOOLEAN TgGpuDockOnline(TG_GPU_ADAPTER *a)
{
    TG_GPU_DOCK *d=&a->Dock;
    if(!d->Initialized||!a->Resources.DockAvailable||!d->Reported||
       !a->Panel.ChildReported||!d->Target)return FALSE;
    if(dp_up_fresh(d))return TRUE;      /* switchbattery: DP Alt configured */
    if(d->DockHpd)return TRUE;          /* AUX HPD latched high */
    KIRQL irql;KeAcquireSpinLock(&d->CacheLock,&irql);
    BOOLEAN c=d->Connected;             /* EDID read */
    KeReleaseSpinLock(&d->CacheLock,irql);
    return c;
    /* removed: Provider&&RailClaimed (self-claimed), synthesized BatteryReply Flags=3 */
}
```

- `request()` 的门（`dock.c:160`）保留，用于决定是否去探测。
- 可选：SB 至少通知过一次之后（`DpCbCount>0`），把门收紧为 `up||DockHpd`。这需要 SB29：它的 DpUp 不依赖 KMD，F13.1 描述的死锁前提已不存在。
- 掌机下仍会有一次探测，以及每 5→30 s 的 reprobe，但不再产生对 OS 可见的幻影。

**P2 children 固定，删除等待**（`render_miniport.c:225-244`）：保留 `:215-224` 的判定，删除 `:225-244`，并加一行：

```c
a->Panel.ReportedChildren=*children;   /* 新字段；QueryChildRelations 只按它填写 */
```

**P3 `query_children`**（`panel.c:313-339`）：

```c
const ULONG count = adapter->Panel.ReportedChildren==2 ? 2 : 1;   /* 不再看 dock_ready */
if (bytes < (count+1)*sizeof(*children)) return STATUS_BUFFER_TOO_SMALL; /* 理论上不再发生 */
...
children[1].ChildCapabilities.HpdAwareness = HpdAwarenessInterruptible;   /* 替换 :334 */
```

**P4 `query_child_status`**（`panel.c:391-401`）：dock 目标一律 `status->HotPlug.Connected = dock_connected; return STATUS_SUCCESS;`，不再返回 NOT_READY。

**P5 `notify()` 门控**（`dock.c:539`）：`if(!ready) return;`。只有 `QueryChildRelations` 完成后（`NotifyReady`）才发指示。

**P6 修 B15**（`dock.c:991-1008`、`594-603`、`620-627`）：

```c
if(!external&&active) {                       /* OS 要内屏：总是允许 */
    d->Retiring=TRUE;s=stop_video(d);d->Retiring=FALSE;
    if(s==STATUS_SUCCESS)s=TgGpuPanelSynchronize(a,select_panel,d);     /* Selected=FALSE */
    if(s==STATUS_SUCCESS)s=TgGpuPanelSetTargetActive(a,TRUE);
    if(s==STATUS_SUCCESS){InterlockedExchange(&d->PanelHidden,FALSE);d->PanelRestorePending=FALSE;}
    goto done;
}
/* 停用外屏：stop_video 后 InterlockedExchange(&d->Selected,FALSE)（替换 :1005 的 TRUE） */
/* notify(): 删除对 t0（AlwaysConnected）的 notify_child 调用 :580-583、:620-627；
   选中外屏后可以只关背光（SetTargetActive(FALSE)），但不要再用 PanelHidden 阻止 OS 激活 t0 */
```

**P7 EDID 与连接的先后：**
- Interruptible 下，`TgGpuDockConnected` 定义为“EDID 已读”，或“`DpUp` 新鲜但 HPD 低或读不到 EDID”（显示器休眠时用兜底模式 3）。
- 如果 EDID 后来出现，且 t1 当前未被选中，就发一次“断开→连接”，让 OS 重读描述符。这一项可选，【推断】可行。

**P8 `validate_external_modes` 与 K7：**
- `panel_vidpn.c:456-458` 改为：只有 `count==2` 时才放行 Native/Unsupported 源；1 路径时必须是 Unpinned 或 dock 模式。
- K7 做成只读开关 `RejectClone`，读法与 `QChildOptimistic` 相同，默认 0，做 A/B 用。开启时 `is_supported` 对 `count==2` 返回不支持，`reason=10`（`:604-617`）。
- **在 C.1 证明 external-only 能走通之后，再测 K7=1**。预期：Win+P 的“复制”会失败并被 OS 自动回退，“仅第二屏幕”不受影响。

**P9 trace：** A.4 表中的全部项，加 `QDevDescStatus`、`SetTimingsWireFormat`、`DockFlipReject`、`DockDpEnable`。

**P10 SB：** `DriverVersion=29`（B9）；退避期间 DpUp 刷新加时限（B8）。

不建议做的：source1 外屏、延迟 children、在 `QueryChildRelations` 里直接 `IndicateChildStatus`、保留 AlwaysConnected 的 t1、实现新连接模型 DDI（等有证据再说）。

---

## 6. C.3 兜底与“自动切外屏”

### 6.1 KMD 隐藏镜像（完全绕开 CCD）——推荐的兜底

可行性依据【确定，源码】：
- 横屏桌面时（`PathRotation=90/270`），source0 的主分配本身就是 **1280×720、pitch 5120 的横屏表面**，由 DC A 用 column scan 旋转后送到面板：仓库 `panel_scanout.c:235-246`；`t214_dc.c` 的 `tg_t214_dc_get_layout` 在 CCW90/270 时宽 1280、高 720、pitch=宽×4。
- `tg_dp_video_queue(v,address,pitch,visible)`（仓库 `t210_dp_video.c:139-156`）在 720p 模式下要求 `pitch>=1280*4`、4K 对齐、地址在 0x8000_0000 到 4 GB 之间，与现有外屏翻页（`TgGpuDockFlip`）的地址语义相同。
- 因此 DC B 可以**不旋转、不缩放**，以 720p 直接扫描与 DC A 相同的地址。

做法：
- 新增只读开关 `DockMirror=1`。
- dock 线程在“在线、HPD 高、`DockModes&1`、未 `Selected`、横屏”时：打开 SOR、链路训练（720p）、`tg_dp_video_start(720p)`，置 `Mirror=TRUE`。不 publish 为 `Selected`，不发任何 child 指示，面板保持开启。
- 仓库 `panel_scanout.c` 的 `flip()`：DC A 翻页入队以后，若 `Mirror` 为真且存储是 1280×720、pitch 5120，就额外调用 `TgGpuDockFlip(a,&{Address,Pitch=5120,Visible},FALSE)`。这一步尽力而为，**永远不让 OS 的翻页失败**。
- VSync 仍由 DC A 提供；DC B 关闭 VBlank 中断。

限制：
- 只有 720p，竖屏桌面时不镜像（DC B 需要 column scan 加缩放，【不确定】）；
- 两个 DC 不同步，偶尔撕裂；
- 没有音频（本来也没有）；
- 主表面释放的时机与 DC A 相同，DC B 总是跟着 DC A 的当前地址走，生命周期安全【推断】。

做了镜像以后，OS 甚至可以只报 1 个 child，从根本上避免 CCD 相关的问题。

### 6.2 KMD 自动切外屏（“Switch 式”：插上底座只显示电视）【不确定，有风险，默认关】

- t0 改为 Interruptible。当 t1 确认可用（EDID 已读、HPD 高）且开关 `DockedPanelOff=1` 时，指示 t0 断开。CCD 只剩下 t1，会自动 external-only。拔掉底座时指示 t0 连接。
- 风险：
  - `VOT_INTERNAL` 的 child 被报断开时 dxgkrnl/CCD 怎么处理，未知；
  - 如果 t1 激活失败，两块屏都会黑。必须加看门狗：指示 t0 断开后 N 秒内没有成功的外屏 SetTimings，就恢复 t0 已连接。
- 只在 6.1 或 C.1 不可行时考虑。

### 6.3 用户态（若 C.1 成功）

见 §3.5 的方案 A/B。这是改动最小、最符合 Windows 习惯的结局。

---

## 7. 追加 trace 与实验（不要求显示器常亮）

- KMD：A.4 表中的全部项，加 §5 P9。
- OS：
  - §3 工具的 dump、validate、apply 日志；
  - 可选 ETW：`wpr -start GPU -filemode`，然后做 validate 或 apply，再 `wpr -stop C:\Users\Public\osenum\ccd.etl`，在 PC 上用 WPA 看 DxgKrnl 的 VidPN/DMM 事件。【不确定】ARM64 上 `GPU` 配置文件是否可用，先用 `wpr -profiles` 确认。
- 不要求显示器常亮：
  - dump 和 validate 与显示器状态无关；
  - apply 的成败可以只看 `DockLinkTrained`/`DockSelected`/`SetTimingsActiveTarget` 判断；
  - 底座的 DP→HDMI 转换芯片就是 DP sink，电视待机时 AUX 很可能仍有应答【推断】。

---

## 8. 测试矩阵与判据

**判据（成功）：**
- `EnumSawTarget1=1`；
- `EnumTarget=1`，或 `EnumPathsMax>=1` 且其中有含 t1 的 Enum；
- `SetTimingsActiveTarget=1`，`SetTimingsPathCount=2`；
- `DockSetTargetExternal=1`，`DockSetTargetResult=0`；
- `DockLinkTrained=1`，`DockSelected=1`；
- `set_timings=0`；
- 电视出图；回到内屏也成功（39.17 之后）。

| # | 场景 | 构建 | 操作 | 期望 |
|---|---|---|---|---|
| T1 | 插着底座开机，电视开 | 39.16（当前） | C.1 dump、validate | 拿到 `available`/rc 数据，决定走哪个分支 |
| T2 | 同上 | 39.15（Interruptible） | C.1 apply V1（或 V3） | 满足成功判据；自动回退可能失败（B15）→ 手动拔底座恢复 |
| T3 | 插着底座开机，电视待机或无信号 | 39.15/39.17 | dump、validate、apply | t1 用兜底模式可用；链路是否可训练【不确定】 |
| T4 | 掌机开机（无底座） | 39.17 | 只读 trace | `QChildRelationsCount=2`（固定）、`QChildStatusConnected=0`、`DockOnline=0`、`ChildIndicatedCount=0`、`DockPollStage` 稳定（不再上下线）、面板正常 |
| T5 | 掌机开机后人工插入底座 | 39.17 | 观察，然后 C.1 apply | OS 收到 t1 连接（`ChildIndicated=3`）；apply 成功；拔掉后自动回内屏 |
| T6 | 外屏激活中，Win+P 选“仅电脑屏幕” | 39.17（含 P6） | Win+P | 回到内屏，`SetTimingsActiveTarget=0`，`DockSelected=0` |
| T7 | 外屏激活中，电视休眠后唤醒 | 39.17 | 无 | t1 保持连接（`DpUp`），唤醒后有图 |
| T8 | K7 A/B | 39.17 `RejectClone=0/1` | Win+P 复制、仅第二屏幕 | `RejectClone=1` 时复制被拒（`IsSupVidPnReason=10`），仅第二屏幕正常 |
| T9 | AlwaysConnected 与 Interruptible | 39.16 与 39.15/39.17 | C.1 | 预期两者在 apply 上一致；差别只在拔出后的恢复和掌机幻影 |
| T10 | source0 与 source1 | — | 不测 | 只有 1 个 source，没有意义（A.2） |

---

## 9. 对既有结论的纠错

1. **任务书 §1.5 与 39.7/39.11 的注释“2-path（s0→t0 + s0→t1）是 external-only 形态”是错的。** VidPn 拓扑里的路径都是活动路径，所以那是复制（`panel_vidpn.c:604-606` 的注释也需要改）。
2. **K7 的原始定义**（PDI2C 报告 §5.2）就是“`is_supported` 对 `count==2` 返回不支持”。**39.10 的实现与它一致，并非“误加”。** 39.11 的撤回基于第 1 条的错误前提。不过当前问题与 K7 无关：OS 从未尝试复制或外屏提交。K7 应当作为 A/B 在 C.1 之后测（§5 P8）。
3. AUDIT2 预期“Win+P 仅第二屏幕可用、复制和扩展失败”：前半句没成立，因为 `SDC_TOPOLOGY_EXTERNAL` 本身就没生效，原因待 C.1 查明。“扩展”无法实现的根本原因是 `sources=1`，不只是 SetTimings 的限制。
4. `StartDockWaitMs=62/Result=0` 与 `DockOnline=1` 被当成“底座在线的证据”：**它们不是**（B1）。掌机下也会得到同样的值。
5. “39.14 的 `open_port=0xB5` 与 39.9 同因”：**多半不是。** 前者来自 I2C5/PMIC 桥的超时（B7），后者是 I2C1【推断】。
6. `DockHpdValue=368`：368=0x170，`&0x45F` 后等于 0x50，与 SB `SwBatDockPrepareHpd` 设定的目标值一致（`switchbattery.c` 中 `Pin=(p&~0x45F)|0x50`），也满足 `dock.c:442` 的检查。**这个解读正确，PCC1 已处于 DP HPD 输入模式。**
7. 用 `bat.txt` 的 `gauge=FAIL` 判断 I2C1 坏了：**v6 之后无效**，那是 swbatt 主动禁用 I2C1 的结果。
8. PDI2C 的 S-1/S-2（poll 线程停滞）：39.16 下 `Poll=240`，**已不成立（已修）**。H1–H5 的现状见 §4 的 SB/swbatt 小节。
9. `check3910.ps1` 的哈希、任务书 §1 表第 18 行的文件名写成了诱饵名（B13）。

---

## 10. 风险与回滚

- **KMD：** 保留 39.16、39.15、39.14、39.11 的 sys 文件和哈希。39.17 的 P1–P10 每项都能单独回退。P6（B15）和 P1（B1）的收益最大、风险最低，建议优先做。替换文件时注意服务实际加载的是 `tegragpurender_v232.sys`（有 g）。
- **OS 工具：**
  - dump 和 validate 不改变系统（只读和 `SDC_VALIDATE`）；
  - apply 默认不存库，并且会自动回退。若回退失败（B15），由人手动拔掉底座；39.16 下可能需要手动重启；
  - 清理：`Get-ScheduledTask -TaskName 'OsEnum*' | Unregister-ScheduledTask -Confirm:$false`；
  - 任何 `SDC_SAVE_TO_DATABASE` 或清库操作之前，先 `reg export` 备份 `GraphicsDrivers\Configuration` 和 `Connectivity`，并且**必须等 39.17 修好 B1、B2、B15 之后**再做。
- **不要做：** 自动重启或热插拔脚本；`pnputil /restart-device` I2C/SB 设备；重启 `tegra210i2c`；回滚 SB 到 27；回滚 swbatt 到 v5。
- **swbatt v6** 带来的风扇常转、过温软件保护缺失，是已知的取舍，在 v7 中修。

---

## 11. 不确定项清单（需要实验）

1. CCD 不执行 `SDC_TOPOLOGY_EXTERNAL` 的确切原因（H-S/H-T/H-I/H-D/H-P）→ C.1 的 dump 和 validate。
2. 以前的 SetDisplayConfig、DisplaySwitch 测试是否在控制台会话里执行 → dump 第一行。
3. `SDC_USE_SUPPLIED_DISPLAY_CONFIG` 在模式索引为 INVALID 时，是否必须带 `ALLOW_CHANGES`，在 22631 上返回什么 → validate 的 V1–V4。
4. OS 第一次拿到的 t1 描述符是 EDID 还是 NO_DESCRIPTOR → `QDevDescStatus`，以及 dump 中 `TARGET_NAME.flags` 的 bit2。
5. 对 AlwaysConnected 的 child 调 `IndicateChildStatus`，以及对 `VOT_INTERNAL` 的 child 报断开，dxgkrnl 如何处理 → 39.17 的 T4–T6、§6.2。
6. 新连接模型 DDI 是否被需要 → 只有 apply 在 SetTimings 之后出现链路配置类异常时才需要查。
7. 隐藏镜像中 DC B 与 DC A 共用地址的实际效果（SMMU/MC 带宽、撕裂）→ 原型验证。
8. swbatt v6 之后的硬件过温保护是否由 UEFI 配置 → 查 SOC_THERM 寄存器（只读）。
9. I2C1 恢复是否稳定（H2 的因果）→ 多次冷启动后的 `I2C_C000_Timeouts`。
