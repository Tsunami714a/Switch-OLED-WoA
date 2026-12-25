# 外接显示 39.30 进展（2026-12-19）

> **状态更正（2026-12-26 复核）**：本文件中外接显示仍不稳定、底座 USB hub/鼠标仍未解决等，均为 2026-12-19 当日状态。后续底座 USB hub（键鼠/U盘）与直插 USB-C OTG 已按用户确认可用，显示/Dock 实时热插拔也已解决；当前以 [`STATUS.md`](../STATUS.md) 为准。

> 审计：本地 39.30 审计记录（未随仓库分发，约 57.6 KB，KMD 39.29 专项）。
> 后续状态：39.30 已部署并验证；外接 **1920×1080@60 Hz** 已确认（见 §10）。§0–§9 保留 39.30 初始实现与审计时的记录。

## 0. 审计推翻的关键前提（先看）

1. **外屏实际使用 source0，不是 source1【确定】**。V3 日志是 `src=0 → tgt=1`（apply-023512.txt:65,134,150）。KMD 39.29 把 dock 的 source 写死成 1，导致 `ActiveSource=1`、`PresentSource1Calls` 永远 0、s0 的 visibility 被忽略。39.30 改为传真实的 `VidPnSourceId`。
2. **`PresentSource=-1`/`PresentExternalCalls=0`/`PFAction=0` 不能证明 DWM 没翻页**。带 ctx 的 Present 才计数；DWM 的 MPO3 翻页走 NULL hContext，真正翻页在 `set_primary_mpo`/`set_primary` → `flip()` → `TgGpuDockFlip`。39.29 唯一能说明没帧的是 `DockFlipCalls=1`（只有 KeepFrame）。
3. **39.27–39.29 的 Blt 重定向把扫描物理地址当 GPU VA 用【严重】**。`Displayed.Address`/`MpoAddrLast`（0xE98E…）是 DC 扫描物理地址；GpuMmu 下 copy 写到了别的分配。39.30 删除该重定向，Blt 只拷贝源→目标 allocation。
4. **39.26 的花屏和 39.29 KeepFrame 都是扫描旧的内屏竖屏表面**（`MpoAddrLast`，720×1280@2880 按 1280×720@5120 读）。KeepFrame 既没必要也有害；`video_start` 后已有合法黑场。
5. **A/B/C 和 KeepFrame 删除**：DdiPresent 对所有 Flip 直通；真实翻页交给调度器；默认 B 会翻旧地址并返回 BUSY，A/C 会引出错误 Blt。
6. **Dock VSync ISR 与面板逻辑不一致**：MPO3 翻页只报 CRTC_VSYNC、不报 MPO2+PresentId，DWM 翻页队列永远不完成。39.30 ISR 与 `service_panel_interrupt` 一致，只发一种通知，并带 `Displayed.PresentId`。
7. **SetTarget Stage=2 的失败点在 SOR 或链路训练**（`FailTrained=0/FailActiveMode=0`；快照在 `stop_video` 后拍）。映射缺陷：
   - DPCD 0x600 写成保留值 0（`SinkPower&~3`），`link_begin` 读到 `(v&3)==0` 直接 BAD_PEER；写 D0 应为 001b，不是 000b；1 ms 等待太短。
   - 39.29 poll “容错 3 次”实际是失败一次后 `trained=false`，后续 poll 不再 `link_step`，死链路不会重训；HPD 低还会清计数。
   - `FailHpd`/`FailEdid` 只是 modes≠0，不能说明 HPD/EDID 正常。
   - 同模式 SetTarget 短路不检查链路是否还 trained。
8. **链路不重训才是“显示器休眠”的来源**；无 Present 本身不会导致休眠（`video_start` 后 SOR1 持续输出黑场）。

## 1. 39.30 实现（相对 39.29）

### P1（恢复正确翻页路径）
- **P1-a** `dock.c TgGpuDockInterrupt`：与面板一致；`NotifyMpoVBlank || (NotifyVBlank && (Pending/Displayed PresentId) && SupportsDirectFlip)` 时发 MPO2+PresentId，否则发 CRTC_VSYNC；补 `VsyncMpo2Count/VsyncCrtcCount/VsyncPidLast`；`DockVblankAckCount` 真正写入内存。
- **P1-b** `present.c`：所有 `Flip` 直通返回 SUCCESS，删除 A/B/C 配置读取与 `TgGpuQueryPresentFlipCfg` 调用；外屏期间计 `PresentFlipPassExt`。
- **P1-c** `present.c`：删除 Blt 重定向（`copy_dst_va=scan`）和 copy 后翻页布置；`copy_dst_va` 始终是 destination VA，几何/格式取 destination。`dock.c` 删除 poll 中的延后翻页。
- **P1-d** `dock.c`：删除 KeepFrame（不再用 `MpoAddrLast`）。
- **P1-e** `panel_vidpn.c`：`validate_target_path` 输出真实 `VidPnSourceId`；`SetTimings` 把它传给 `TgGpuDockSetTarget`；停用传 0；`render_miniport.c set_power` 也用当前 `ActiveSource`/0，不再用 uid。

### P2（链路稳健性）
- **P2-f** `dock.c discover`/`t210_dp_link.c`：DPCD 0x600 读回 0（保留）按 D0 处理；只有不在 D0 才写 001b；写后轮询最多约 100 ms；retire/link_stop 不再写回保留值。`dock_bringup` 对 AUX/TRAINING/BAD_PEER 失败自动重试一次（200 ms 后）。
- **P2-g** `dock.c`：抽出 `dock_bringup`；新增 `dock_retrain`（保持 Selected/Published，stop_video → bringup → 重放 `Displayed`）。poll 中链路丢失且 HPD 高时原地重训；连续 5 次失败才走失败/回退；同模式 SetTarget 仅在 `Link.trained` 时短路；HPD 低不再清计数。
- **P2-h** `dock.c`：`cache_disconnected` 不再清 `ConnectIndicated`；`notify()` 是唯一连接/断开指示来源，真实断开时才清；删除 dock_thread 的重复“已连接”指示。
- **P2-i**：`PollLinkFails`/`DockLinkPollFailures` 与 SetTarget 的 `LinkFailures` 分离。

### P0 / P3（观测与小修）
- 新 trace：`ExtMpoCalls/Stage/Status/FirstStage/FirstStatus/Rejects/W/H/Pitch/Rot`、`ExtPrimCalls/ModeChange/HasAlloc/Stage/Status`、`Vsync*`、`PanelPendingPidAtPark/PanelDisplayedPidAtPark`、`Pre*`、`DockFailStep/LinkErr/AuxErr/Phase/CrMask/SinkPower/Rate/Lanes/HpdReal`、`PollFail*`、`DockRetrain*`、`DockDpcd005/SinkCount/Dfp0`、`DockEvt0..7/Idx`。
- 事件码：1=SetTarget begin，2=成功，3=失败，4=B15，5=停用，6=poll 链路失败，7=retire，8=cache_disconnected，9=报连接，10=报断开，11=publish，12=首个 flip，13=重训成功，14=重训失败。
- P3：`QChildOptimistic` 默认改回 0；`KmdBuild=3930`；`set_primary`/`set_primary_mpo` 空指针保护；`present.c` 重复条件修正。

## 2. 构建

- 源码：`F:\switch-woa\repos\mesa-switch-woa-b3910\tegra-x1-wddm`（工作区；39.29 备份在 `F:\switch-woa\backup\pre-39.30-src`）。
- 构建脚本：`F:\switch-woa\build-kmd302.ps1`（输出 `build\kmd-dock-39.30`）。
- 产物：`F:\switch-woa\build\kmd-dock-39.30\kit\tegragpurender\tegragpurender.sys`
  - 大小：467,360 B
  - SHA-256：`13EDD4DC285E5160A9005E758687C2AB65C81F8FF0EDB4AC2708A63DC0A04AA1`
- 签名：`wide.pfx`；PC 上 `Get-AuthenticodeSignature` 仍会 UnknownError（测试证书/无 WHQL，39.29 同样）；以 Switch 上 Valid 为准。
- 独立审查：`notes/audit-39.30-review.md`（audit-dock-display 审查，含第二轮复核）。首版 `B8CEED6D…` 被指出 F1（重训失败后卡死）/F2（断开不对称）等；修正后 `BC6F1785…` 复核通过；再补 F7 的 retrain 成功清快照，最终 `13EDD4DC…`。

### 首轮审查后的修正（已合入 `BC6F1785…`）
- **F1**：`dock_retrain` 失败时清理 `Published/Video/ActiveMode`，保留 `DesiredMode` 与 `RetrainKeep`；poll 入口条件改为 `Selected && (Published || DockRetrainFails>0 || PollLinkFails>0)`，`bad` 包含 `!Published || DockRetrainFails>0`；下次 poll 按退避继续重训，5 次失败后才 `failed/retire`。
- **F2**：`notify()` 的 connected 改为 `TgGpuDockConnected && !DisconnectPending`；兜底分支同样排除 `DisconnectPending`；最终失败路径由 `notify()` 发 `notify_child(FALSE)` 并清 `Notified/ConnectIndicated`，不再发假连接。
- **F3**：HPD 低 45 s 超时（T4 30 s 关屏仍不回退），超时后走失败/断开；`DockHpdLowMs` 可观测。
- **F4**：0x600 写 D0 成功即记录目标值，轮询超时也不会把旧 D3 写回；`link_stop`/`retire` 用同一规范化值。
- **F5**：新增 `DesiredSource`，`set_power` D0 使用它；D3 仍按 F8 语义清 Selected（D0 恢复由 OS SetTimings 驱动）。
- **F6**：`set_primary_mpo` 的 `PlaneCount=0` 不再由 KMD 自发 `TgGpuDockFlip`，避免占 Pending/翻旧帧。
- **F7-F11**：成功/健康时清失败/重训计数；`set_primary` 段号分支补 `PrimResultLast`；加 `PubNotifyVBlank/PubNotifyMpo`；`DockFailHpd` 用真实 HPD、`DockFailEdid` 用真实 EDID 字节；站点 canary 统一 3930。
- 复核（`audit-39.30-review.md` §6）：F1/F2/F3/F4/F6/F8-F11 均确认正确，未发现新阻塞；F5 D3→D0 仍按既有 F8 语义不自动恢复（需 OS SetTimings）；F7 retrain 成功清快照已补。
- 未做（可选/后续）：`Kmd3930Off` 位开关、R2 悬空 PresentId 续报、QDC trace、Present 路径 trace 降开销；`DockLinkPollFailures` 仍只在最终失败递增（`PollLinkFails` 是每次 bad poll）。

## 3. 待上机测试（未执行）

前提：显示器断电再开；不要热插拔底座；不自动重启；Switch 用电池时计划任务要放开 `DisallowStartIfOnBatteries`。
1. 备份 `C:\Windows\System32\drivers\tegragpurender_v232.sys`（39.29，`CC1D55FF…`）为 `.b3929`；复制 39.30 为 `tegragpurender_v232.sys`；强制断电重启（服务实际加载带 g 的 v232）。
2. 核对 `KmdBuild=3930`、驱动 hash、内屏正常（T8 可先看）。
3. 显示器断电重启 → `run_apply3`（V3）→ 15–20 s 内建 keep → `run_ui`；在 +3/+10/+30 s 用 SSH 导出 Parameters 全量 + DWM/4101 事件。
4. 判据（KEEP 期间）：
   - `DockFlipCalls` 持续增长（run_ui/动鼠标 5 s 内 >30）；`DockDisplayedAddr` 在多个地址间轮换、`DockDisplayedPitch=5120`；画面清晰。
   - `DockLinkStage=0`、`DockSelected=1`、`B15Target0=0`；`DockRetrainCount` 正常不涨，显示器关 30 s 再开应 ≤5 s 恢复。
   - `ExtMpoRejects=0`；`ExtMpoStage/Status` 若失败可定位阶段；`VsyncMpo2Count`/`VsyncPidLast` 每秒约 60 且 PresentId 变化。
   - `PresentCopyPitch/CopyDone` 外屏期间不变（旧路径已删）；`PresentSource/PresentExternalCalls/PFAction` 不再作判据。
5. 回退：强制断电，把 `.b3929` 恢复为 `tegragpurender_v232.sys`；或直接使用 `build\kmd-dock-39.29` 产物（`CC1D55FF…`）。

## 4. 仍未确认/后续

- OS 是否真的会对外屏调 `set_primary_mpo`/`set_primary`：39.30 P0 的 `ExtMpo*/ExtPrim*` 直接区分“没来”与“来了被拒”。
- R2：Park 前是否有悬空内屏 PresentId（`PanelPendingPidAtPark`）；若需续报，按审计 P1-a 可选 carry 方案再加。
- 转换器下游状态（DockSinkCount 等）的实际含义。
- 外屏稳定出图前不要 `SDC_SAVE_TO_DATABASE` 存库。

## 5. 2026-12-19 上机结果（实际执行）

### 5.1 ARM64EC UMD 冷启动黑屏（已确认，先回退旧 UMD）
- 39.30 KMD + 新 ARM64EC UMD（`176E06F2…`）重启后：DWM 每 ~2 s 重启，`Dwminit` 退出码 **0x8898008D = MILERR_NO_HARDWARE_DEVICE**；DWM/explorer 只加载 `d3d11.dll` + `D3D10Warp.dll`，没有 `TegraGpuD3DVk.dll`；截图全黑。
- 换回旧 UMD `40F9AFDAC6846418F3F9DD3E84541CAF4465F4D05C3F3D4550A056ECD6980BBB`（1,782,688 B）后，DWM 立即加载 `TegraGpuD3DVk.dll`，桌面恢复、DWM 稳定（事件 9027 停止）。**结论：冷启动黑屏是 ARM64EC UMD 导致，不是 39.30 KMD。**
- 当前 UMD：旧版生效；ARM64EC 版备份在 `C:\Windows\System32\TegraGpuD3DVk.dll.arm64ec`，暂不使用。

### 5.2 39.30 KMD + 旧 UMD 的 V3 外屏结果
- 显示器上电后 HPD=1/DpUp=1；V3（`apply-20261219-045648.txt`，s0→t1）成功：
  - `DockSelected=1`、`DockPublished=1`、`DockLinkStage=0`、`B15Target0=0`
  - **DWM 首次对外屏 MPO 成功**：`ExtMpoCalls=1`、`ExtMpoStage=11`、`ExtMpoStatus=0`、`ExtMpoRejects=0`、`MpoPlaneCount=1`、`DockFlipCalls=2`、`DockDisplayedAddr=0xE9200000`（3911188480）、`DockDisplayedPitch=5120`、`ExtMpoW/H/Pitch=1280/720/5120`
  - `VsyncCrtcCount` 持续增长、`VsyncMpo2Count=0`、`VsyncPidLast=0`（本次外屏 MPO 的 PresentId=0，走 CRTC_VSYNC）
- **但约 19 s 后 DWM 崩溃循环**：`Dwminit` 退出码 **0x887B0002 = DXGI_DDI_ERR_UNSUPPORTED**（驱动拒绝创建资源），重启计数 1→10+；外屏只出现部分/不完整画面，最终未稳定。
- 已撤回 V3（`run_revert.ps1`），`DockSelected=0`、`B15Target0=1`，内屏桌面恢复；当前 KMD 仍是 39.30。
- 结论：39.30 让 DWM 首次真正发起了外屏 MPO 翻页（审计预期方向正确），但旧 UMD 在外部 1280×720 资源创建上返回 `DXGI_DDI_ERR_UNSUPPORTED`（或 KMD 拒绝资源），导致 DWM 退出循环；需要下一步区分是旧 UMD 不支持外屏，还是 KMD 资源创建被拒。

### 5.3 下一步候选
1. **仅开机后切 ARM64EC UMD**：冷启动先用旧 UMD 让 DWM 起来，再在桌面就绪后换回 ARM64EC 并重启 DWM（此前这样做过、桌面正常），然后 V3，看外屏是否不再 `887B0002`。需用户同意暂时再用一次 EC。
2. 若必须旧 UMD：加 KMD `CreateAllocation`/`DxgkDdiCreateAllocation` 失败 trace，或对比 39.29 KMD + 旧 UMD 的 V3（确认是否 39.30 引入 `DXGI_DDI_ERR_UNSUPPORTED`）。
3. 冷启动 EC 问题另立：DWM 启动时 UMD 未就绪 → `MILERR_NO_HARDWARE_DEVICE`；可考虑延迟/重启 DWM、或修 ARM64EC UMD 初始化。

### 5.4 EC UMD 架构结论（已实测）
- **旧 UMD 是 ARM64（`0xAA64`）**：`40F9AFDA…`，1,782,688 B；**新 UMD 是 ARM64EC（`0xA641`）**：`176E06F2…`，2,364,320 B。
- 在旧 UMD 已让桌面正常的情况下，开机后把 EC UMD 换回并仅重启 DWM：DWM 仍然退出 **0x8898008D = MILERR_NO_HARDWARE_DEVICE**（重启计数 7..10），加载 `D3D10Warp.dll` 而不加载 `TegraGpuD3DVk.dll`；换回旧 ARM64 UMD 后 DWM 立即恢复。
- 结论：**DWM/桌面是 ARM64，必须使用 ARM64 UMD；ARM64EC UMD 不能作为系统 DWM UMD**。之前“DWM 加载新版 EC UMD 且桌面正常”的观察应视为旧映射/旧进程造成的误判。EC UMD 只能用于 x64/ARM64EC 应用（需另行验证，且不能同时替代 ARM64 桌面 UMD）。
- 因此 39.30 外屏测试只能用旧 ARM64 UMD；它对外屏 MPO 返回 `DXGI_DDI_ERR_UNSUPPORTED`（DWM 退出 `0x887B0002`）。后续要么构建新的 **ARM64** UMD，要么让旧 ARM64 UMD 走兼容路径/改进 KMD 资源创建。
- 当前最终状态：旧 ARM64 UMD（`40F9AFDA…`）生效；EC 备份 `.arm64ec`/`.ecactive`；KMD 39.30（`13EDD4DC…`）；内屏正常，`DockSelected=0`、`B15Target0=1`、`DockHpd=1`。

## 6. ARM64（非 EC）UMD 构建 + 外屏成功（2026-12-19 05:0x）

### 6.1 构建
- 交叉文件：`mesa-build\arm64-windows-f.txt`（`clang-cl --target=aarch64-pc-windows-msvc`，`/MACHINE:arm64`，ARM64 SDK libs）。
- 构建脚本：`mesa-build\build-tgd3d-arm64.ps1`；输出 `build\tgd3d-arm64-3930\src\nouveau\tgd3d\TegraGpuD3DVk.dll`。
- 产物：**2,245,024 B**，ARM64 (`0xAA64`)，签名有效，SHA-256 **`561431299C52EC98A6338BC7240D67F04E60452D26E4F1B022DC311F8E4F1453`**（未签名 2,243,584 B `28C68722…`）。

### 6.2 部署 + 桌面验证
- 旧 ARM64 UMD 备份为 `C:\Windows\System32\TegraGpuD3DVk.dll.arm64-40F9`；新 ARM64 UMD 生效；重启 DWM。
- DWM 加载 `TegraGpuD3DVk.dll`，PID 稳定（7040），`dwminit` 无重启；桌面截图正常（`build\shot-arm64-new-umd.png`）。
- ARM64EC UMD 仍备份为 `.arm64ec`/`.ecactive`，未使用。

### 6.3 V3 外屏结果（成功）
- `apply-20261219-050727.txt`：V3 s0→t1，rc=0；`DockSelected=1`、`DockPublished=1`、`DockLinkStage=0`、`B15Target0=0`、`DockHpd=1`、`DockDpUp=1`。
- 外屏 MPO 持续成功：
  - `ExtMpoCalls` 65 → 292；`ExtMpoStage=11`；`ExtMpoStatus=0`；`ExtMpoRejects=0`；`MpoExternalCalls` 65 → 292。
  - `DockFlipCalls` 67 → 294；`DockDisplayedPitch=5120`；地址在 `0xE9584000` / `0xE9200000` 之间轮换；`DockPendingAddr=0`。
  - `VsyncMpo2Count` 321 → 1227；`VsyncPidLast` 6003 → 6230；`VsyncCrtcCount` 8536 不涨（外屏已走 MPO2+PresentId）。
  - `PresentCalls` 6131 → 6361；`PresentFlip=1`；`PresentBlt=0`；`PresentExternalCalls` 152 → 382。
  - `DockRetrainCount=0`；`DockLinkFailures=0xDEAD`；DWM PID 7040 稳定，`dwminit` 30 s 内 0 次；`run_ui` 触发 Notepad 正常。
- 截图 `build\shot-arm64-external-3930.png`：完整桌面（Notepad/Steam/壁纸/任务栏），无花屏、无黑屏；**待用户目视确认外屏**。

### 6.4 当前状态与后续
- 当前：V3 外屏选中（`keep` 存在），KMD 39.30 + 新 ARM64 UMD `56143129…`；旧 ARM64 UMD、EC UMD 均已备份。
- 待做：用户确认外屏清晰后，测 T3（回退再 V3）、T4（显示器关 30 s 再开）、T5（10 min）、拔线/重连、D3→D0；最后决定是否存 CCD 数据库（画面稳定前不存）。

## 7. 最终确认（2026-12-19 05:30–05:40）

- **用户已确认外接 HDMI 显示器正常出图**：39.30 KMD + 新 ARM64 UMD 下，V3（source0→target1）后外屏显示完整 Windows 桌面；内屏已 park（黑）。
- 当前运行的 KMD 为 **`AA6ABA7D5E424B1AF0DB4D0DB04559FBAD49DB10E4994BDE8460C7E44B657433`**（468,384 B，39.30 + 只读像素采样/DC B 寄存器 trace）：
  - `RegFetch=0x04000000`（fetch 开）、`Reg40=0`、`Reg41=0`、`RegSor16=0x00802600` 附近值、`VideoReady=1`；
  - `DispNz=256`、`DispPix0=0xFF020C18`：当前扫描缓冲区有桌面内容；
  - `ExtMpoCalls` 持续增长、`ExtMpoRejects=0`、DWM PID 稳定、`dwminit` 无重启。
- 之前的问题分层：
  1. ARM64EC UMD 不能给 ARM64 DWM 用 → DWM `0x8898008D`；
  2. 旧 ARM64 UMD + 39.30 外屏 MPO → DWM `0x887B0002`、外屏黑；
  3. 新 ARM64 UMD 解决外屏 MPO；此后曾出现外屏黑、内屏黑：`RegFetch` 证明 DC B fetch 开、`DispNz` 证明缓冲区非黑，最终确认外屏工作；**此前黑屏的确切触发未能完全复现/确认**（可能与 TV/HDMI 状态或切换时机有关）。
- **底座 USB hub / 外接鼠标仍未解决**：`VID_057E&PID_200C` Phantom，`USB\VID_0000&PID_0002` `CM_PROB_FAILED_POST_START`，鼠标 HID 不在；`HubResend=1` 已设置且 `HubResendEnabled=1`，但 `DockResendCount` 仍为空（无 HPD 上升沿；audit 已指出 root port 5 GET_DESCRIPTOR 失败在 HubOn 之后，HubResend 不可靠）。这与显示/KMD/UMD 独立。
- **尚未做**：T3 回退再 V3、T4 显示器关 30 s 再开、T5 10 min、D3→D0、拔线/重连、CCD 存库；外屏稳定性压力测试。

## 8. 已同步到发布仓库

- KMD 39.30 源码快照与 `patches/dock-kmd-build39.30.patch`（含 pixel/Reg trace）已同步到 `Switch-OLED-WoA`；
- `patches/tgd3d-arm64-build25-20261219.patch`、`scripts/build-tgd3d-arm64.ps1`、`scripts/arm64-windows-f.txt`、`scripts/build-kmd302.ps1` 已同步；
- 新增 `notes/tgd3d-arm64-20261219.md`；更正 `notes/tgd3d-arm64ec-20261219.md` 中“DWM 加载 EC UMD”的旧结论。

## 9. 开机自动切外屏（2026-12-19 06:02）

- 新增 `C:\Users\Public\osenum\run_auto_dock.ps1` + 计划任务 `OsEnumAutoDock`（AtLogOn，SYSTEM，经 `launch1.ps1` 投到 console session 1）。
- 逻辑：等待 `DockHpd=1` 且 `DockDpUp=1`（最多 120 s）；若 `DockSelected=1` 跳过；否则执行 `osenum.ps1 -Mode apply -Variant 3 -Width 1280 -KeepSeconds 60`，apply 开始约 5 s 后创建 `keep`，保持 external-only（不存 CCD 数据库）。无底座/TV 未开时不动作。
- 当前 boot 手动触发一次成功：`auto_dock.log` 显示 `dock ready at +0 s` → `apply3 started` → `exit=0 Sel=1 Stage=0`；`DockSelected=1`、`B15Target0=0`、`ExtMpoCalls=68`、`DispNz=256`、`RegFetch=0x04000000`、DWM 稳定；apply 日志 `apply-20261219-060208.txt`。
- 待下次冷启动验证 AtLogOn 自动触发；若 TV 未开，需手动 `OsEnumApply3` 或再开 TV 后触发。
- 底座 USB hub/鼠标仍未解决（根端口 5 `VID_0000&PID_0002` Problem 43）；与自动切外屏独立。

## 10. 外接显示器 1080p60 验证（2026-12-19 11:39 Switch 本地时间）

- 触发 `OsEnumApply1080` 任务（`run_apply1080.ps1` → `osenum.ps1 -Mode apply -Variant 3 -Width 1920 -KeepSeconds 120`）；apply 开始约 12 s 后手动创建 `keep`，保持 external-only；日志 `apply-20261219-113936.txt`。
- CCD：active path 为 source0 1920×1080 → target1 1920×1080；target preferred 1920×1080、total 2200×1125、pclk 148,500,000、60 Hz。
- KMD：`DockSetTargetMode=2`、`DockSetTargetTarget=1`、`DockSetTargetExternal=1`、`DockSetTargetResult=0`、`DockSelected=1`、`DockLinkStage=0`、`DockLinkTrained=1`；`ExtMpoW/H=1920/1080`、`ExtMpoPitch=7680`、`ExtMpoCalls` 持续增长、`ExtMpoRejects=0`、`ExtMpoStage=11`、`ExtMpoStatus=0`、`DockFlipCalls` 持续增长；DWM PID 稳定。
- 用户目视确认外接显示器 **1920×1080@60 Hz 正常显示**。
- 开机自动切外屏脚本 `C:\Users\Public\osenum\run_auto_dock.ps1` 已把 `-Width` 由 `1280` 改为 `1920`（Switch 上原文件备份 `run_auto_dock.ps1.bak1280`；仓库 `host-tools/osenum/run_auto_dock.ps1` 已同步）。冷启动自动切 1080p 仍需再验证一次；当前 1080p 是手动 apply + `keep` 保持。
- 新 HDMI 显示器整屏蓝仍是独立未解决问题；如果换到那台显示器，自动 1080p 可能也会蓝。
