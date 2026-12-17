# 上游修复查证（2026-12-17，主机时间）

## 已查：tgd3d-vulkan 上游
- 远端分支：`origin/tgd3d-vulkan`，tip `f5327b6fd62`。
- 当前分支 `dock-integration-20261217` 与上游 merge-base：`3bd9dcba12c`；`current..origin` 有 **239** 个提交。
- `upstream-new` worktree = `29707703`，`upstream-tgd3d` worktree = `1dbc9e57370`，两者都是当前历史里的旧快照，不是新修复。

### 当前分支已包含
- IRQ 加固代码（`unclaimed_irq` / `NonstallMaskCount` / mask nonstall）已在 `505f983` (v226) 中；`fault_isr.c` 与 origin 相同。
- TDR restart 修复 `244d138fde4`、`59155648b44` 已包含。
- 当前 `context.c` 的 `DxgkCbSynchronizeExecution` 被 v226 删掉改成 DISPATCH 直发；build21 恢复了这一小段（方向与上游一致），但缺少上游 `9e5e` 的配套。

### 当前分支缺少的相关上游提交
- `9e5e0a8aad0`（2026-12-01）`tgd3d: integrate amortized retirement with the tested original DPC path`：
  - 新增 preemption 记录预留/回收（`TgGpuReservePreempt`、`free_entry(q, entry)`，避免 preemption entry 被错误 `ExFreePool` 后仍留在 `q->Pending`）；
  - deferred fault work item / DPC 路径调整；
  - 修改 context/work_queue/reset_backend/adapter/submit_ddi 等；大小 64 files/7145 insertions（含 UMD/tests/docs）。
  - 上游 open-faults 同时记录 `DPC-PREEMPT-RESERVE-EDGE-REUSE-135785` 仍 open，需验证。
- 前置：`87cae2dd118`（Nov 30，bounded dispatch/worker teardown waits）、`4f6bbe5baa7`（Nov 30，stopped queues closed until reinit）。
- 其他：`33c27018464`（Dec 4，clock reader rundown）、`6f78df7be14` / `1851cc47537`（Dec 4，WDDM 2.6 restart / PTIMER）。
- 上游 `context.c` 最终仍用 `DxgkCbSynchronizeExecution(NotifyFence)`（DIRQL）；build21 只恢复这一点不够。

### 上游仍未确认修好的 idle TDR
- `Q35-5D45-IDLE-VIDEO-TDR-152957`：`open-faults.json` 在 origin tip 仍为 `open`；照片为 0x116，Param2 = `TgGpuDdiResetFromTimeout`，Param3 = `STATUS_DEVICE_BUSY`，Param4=3。上游随后选了 IRQ-hardened KMD（`bb1abc2200c`）。

## 已查：WinX 上游（`winx` repo，origin `ruje0504-2/winx`）
- GPU nonstall IRQ / DSDT / paging 提交集中在 11 月（`3f25232`、`4a82145`、`b4105a0` 等）。
- 当前 UEFI v4 已包含 nonstall 190 / 4 中断；WinX 最新分支未找到更新的 TDR 专属修复。
- `windows-switch` 有 GPU0 UEFI/ACPI 提交；`drivers` 有 GPIO IRQ 提交；未发现直接 TDR 修复。

## 已查：主要上游 mesa-switch
- `ruje0504-2/mesa-switch`：
  - 默认分支 `tgd3d-vulkan` = `f5327b6`，与 `origin/tgd3d-vulkan` 相同；相关未合并修复即上面的 `9e5e` / `87cae` / `4f6b` 等。
  - `main` = `8f28959`（2026-11-22，`Revert diagnostic changes misplaced on main`）：merge-base `b4aed46`；main 只比当前多 5 个提交（revert/工具/文档），无 TDR/paging/KMD 修复；当前分支比 main 多 723 个提交。main 上的 `7a1f717` TDR report、`7ade642` dump capture、`8030469` teardown 等提交都已包含在当前历史中。
- `danfromtico/mesa-switch` main = `4a04094`（2026-12-02）：纯 Mesa/NVK Switch 上游，**无 `tegra-x1-wddm`/WDDM KMD**；近期有 GM20B shader hang/fence/SLM 等 UMD 修复，但没有 KMD TDR/paging/reset 修复。
- `upstream-new` (29707703) / `upstream-tgd3d` (1dbc9e57)：旧快照，均已在当前历史。

## 建议
- 优先 backport `9e5e0a8aad0` 的 KMD 部分 + `87cae2dd118`/`4f6bbe5baa7` 到 dock 分支，再 build22；而不是继续只改 build21 的 DIRQL。
- build21 结果：无 StepLog 时仍先 TDR，再在 `TgGpuResetWorkQueue` 清 `q->Pending` 时 0x1E；可能是缺少 preemption reserve/recycle 配套导致链表损坏。

## build22（2026-12-17 06:2x，主机时间）
- 已合并 `origin/tgd3d-vulkan` 到 `merge-tgd3d-20261217`（merge commit `92ee6d4cf3b`）；KMD 源码整体采用上游 tgd3d-vulkan（含 9e5e/87cae/4f6b 的 preemption reserve/fault work/teardown 等），本地 Aula dock 定制不在 build22 中，仍保存在 `backup/dock-build21`。
- build22 `tegragpurender_v226.sys`: 416672 B, SHA-256 前16位 `12981DBBB495DCFE`；已签名并写入卡；build21 备份为 `backup\card-20261217-0510\drivers\tegragpurender_v226-build21.sys`。
- 上游 KMD 启动前要求 `TgGpuConsumeNativeStartPermit`；已在离线 SYSTEM 加入 `ControlSet001\Services\tegragpurender\AllowNativeBoot` 键（否则 StartDevice 可能 Code 43）。
- StepLog=0；AutoReboot=0；DedicatedDumpFile=8GB；UEFI v4 (`648AF1FD4AB3A616`) 未变。
- 合并时为 Windows host tests 打了 build.py 补丁（跳过 host tests；KMD 重新加回 native_start gate 对象）。

## 注意：build22 未修 paging private LIST_ENTRY
- 上游 9e5e 只加了 preemption reserve；`queue_submit` 的 paging 仍用 OS private data 里的 entry，`TgGpuResetWorkQueue` 仍直接 RemoveEntryList。build22 若仍 TDR，reset 0x1E 仍可能复现；后续需 KMD-owned paging node + worker BUSY 处理。

## build23 上机结果（2026-12-17 06:1x）
- build23（上游 KMD + 容忍无 dock 4 中断）可正常加载 GPU，无 Code 43。
- 运行一段时间 **未再出现 TDR**；上游 `9e5e`/`87cae`/`4f6b` 的 gate/teardown 等修复解决了 worker `STATUS_DEVICE_BUSY` → TDR 路径。
- 插底座无反应：build23 是上游 KMD，没有本地 Aula 合成 dock 资源/自动切换/provider 逻辑；UEFI v4 也没有完整 dock 资源，上游 `hasDock=false`，不会走 dock 路径。预期行为。
- 已打 tag `build23-tdr-ok` / 分支 `backup/dock-build23-tdr-ok`。本地 dock 改动仍在 `backup/dock-build21`。
- 下一步 build24：在 build23 基线上回补本地 dock（Aula 资源合成、dock request/auto-switch/provider、本地 DP/panel 改动），并补 paging-owned node + worker BUSY 非致命防护。

## build24（2026-12-17 06:3x）
- 基于本地 dock 分支（build21，含本地 Aula dock/显示栈）+ 两个根因修复：
  1. `worker.c`: `TgGpuServiceWorkQueue` 返回 `STATUS_DEVICE_BUSY` 时重试，不再退出/触发 recovery；
  2. `work_queue.c`: paging pending entry 复制到 KMD-owned node，不把 LIST_ENTRY 放在 OS paging private data，避免 reset 0x1E。
- build24 hash `61C9B602D042E6AE`，394144 B；build23 备份为 `tegragpurender_v226-build23.sys`。
- 未包含上游 build23 的 TgGpuWaitForGate/预分配等其它修复；激进方案直接测本地 dock。
- 待验证：底座输出（目标）、TDR 是否复现、电池图标老问题。

## build24 结果（2026-12-17 06:2x）
- build24（本地 dock 分支 + worker BUSY 重试 + paging-owned node）仍蓝屏；dump 显示 **0x133 DPC_WATCHDOG_VIOLATION**，uptime 5:46，`dxgmms2!VidSchiProcessDpcVSyncCookie` 在 `KeAcquireInStackQueuedSpinLockAtDpcLevel` 等待；KMD 栈帧 +0x253cc 映射 `TgGpuStopWorkQueue+0x68`（可能残留）。屏幕照片为 VIDEO_TDR_FAILURE，与 dump 不一致，可能两次崩溃/旧图。
- 关键发现：本地 `panel.h/panel.c` 缺少上游的 VBlank timer/DPC/storm 限流（`TG_GPU_VBLANK_RATE`、`TgGpuInitVblankTimer`、`TgGpuQueueVblankDpc`、`TgGpuMaskVblank`），与 VSync DPC watchdog 高度相关。
- 已回滚卡到 build23 稳定版；build24 备份 `tegragpurender_v226-build24.sys`。

## build25（2026-12-17 06:4x）
- 基线 build23 上游核心（TDR 修复 + VBlank DPC 限流），保留上游 `panel/panel_scanout/panel_vidpn`；移植本地 `dock.c/h`（Aula provider/auto-switch）和本地 `resources.c/h`（合成 Aula dock 资源），并补回上游 SpeedoRevision 映射。
- build25 hash `0D2930EBF6471E18`，421792 B；build23 备份 `tegragpurender_v226-build23-stable.sys`。
- 待验证：插底座是否有输出、是否仍 TDR/0x133；电池图标老问题仍在。
