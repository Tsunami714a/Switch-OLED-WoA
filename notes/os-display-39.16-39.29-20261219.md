# 外接显示进展 39.16 → 39.29（2026-12-19）

> 后续状态：当前运行 39.30；外接 **1920×1080@60 Hz** 已确认（见 `notes/os-display-39.30-20261219.md`、`STATUS.md`）。本文件记录 39.16–39.29 的历史阶段。

> 本文记录 OSENUM 审计（`notes/os-enum-audit-20261218.md`）之后，按审计结论实施并上机的 39.17–39.29。当前 C: 为 **39.29**，内屏正常；外屏**曾出图（39.26，花屏）**，但尚未稳定清晰。
> 关联：`notes/fix-kmd-dock.md` §18–§36、`notes/os-enum-audit-20261218.md`、`notes/os-display-audit-brief-20261218.md`、`host-tools/osenum/README.md`。

## 0. 结论摘要

1. **OS/CCD 外屏路径已打通**：`osenum.ps1` 的 **V3**（external-only，显式 1280×720）可让 OS 提交 external-only，KMD 收到 `SetTimingsActiveTarget=1`、`DockSetTargetExternal=1`、`DockSelected=1`、`LinkTrained=1`。`TOPOLOGY_EXTERNAL` 不稳，**用显式 V3**。
2. **链路、模式、视频层可工作**：39.26 `VideoReady=1`、`QueueLast=0`、`DispAddr/LatchAddr=0xE98E...`、`VblankAck` 增长，**TV 出画面（花）**。
3. **花屏原因已定位并修**：
   - 39.26：Present Blt copy 写 GDI shadow（GPU VA 0x20000），KMD flip 扫描主表面 0xE98E... → 内容不一致；且 queue 4K 对齐检查把 `0xE91A0C00`（低 12 位 0xC00）判 INVALID（`QueueLast=1`）。
   - 39.27：queue 对齐放宽到 256B；Present copy 目标改为扫描主表面（`ShadowToPrimary=1`、`CopyDst=0xE98E...`、`CopyStatus=0`）；但 copy plan 仍用 shadow pitch **2880**，扫描 pitch **5120** → 仍花。
   - 39.28：copy plan 改用扫描几何（`PresentCopyPitch=5120`、`Width/Height=1280×720`）；B 默认、每调用读 `PresentFlipCfg`。
4. **当前阻塞（39.29）**：
   - V3 后 **DWM 不向 source1 Present**：`PresentSource=-1`、`PresentExternalCalls=0`、`PFAction=0`、`PFHandled=0`、`Blt=0`；`KeepFrame=1`、`FlipCalls=1` 但 DWM 没来。
   - 随后 **`DockLinkStage=2`（SetTarget 失败）**、`LinkFailures=1`、`B15Target0=1` → OS 回退内屏；`keep` 挡不住（OS 行为，不是 apply 自动回退）。
   - 显示器断电重启后首次 V3 往往能成功（`LinkTrained=1`），之后 SetTarget/链路再失败；“无 Present → 无视频 → 链路失败 → OS 回退”可能互为因果。
5. **下一步（39.30）**只查两件事，不动 copy/pitch：
   - DWM 为什么不向 source1 Present（`PresentSource/PresentExternalCalls/PrimCalls/VisSource1`、QDC/OS 认领）；
   - SetTarget/链路为什么首次成功后再次失败（`DockLinkStage=2` 的 link/SOR/EDID/HPD/KeepFrame）。
6. **不要**：继续盲改 pitch/copy；自动重启；热插拔底座；回滚 SB29/swbatt v6；同时刷 UEFI/装 swrail。

## 1. 版本表

| 版本 | SHA-256 前缀 | 关键点 |
|---|---|---|
| 39.16 | `006083D4` | AlwaysConnected；OS 不 QueryChildStatus；仍不枚举 |
| 39.17 | `F7D1447A` | 2 sources/固定 2 children、Interruptible、撤 StartDevice 等待、Clone 拒绝、external-only `s1→t1`、B1/B2/B15 |
| 39.18 | `D1E36585` | per-source visibility；全局 SourceVisible 被 source0 FALSE 清 0 → 黑 |
| 39.19 | `6CFE092C` | active-source-only visibility + 切换 reset TRUE；首 flip wait@DISPATCH INVALID |
| 39.20 | `7636959F` | DISPATCH 下 `TgGpuDockFlip` 降级非阻塞；首 flip 成功；DWM 后续未 Present |
| 39.21 | `B40D30C7` | MPO source1/fallback/PlaneCount=0 + Present/MPO trace；DISPATCH trace 丢失 |
| 39.22 | `B40B3DB8` | IRQL-safe 字段 + poll flush；300ms 在线等待（child Early=0）；DWM 走 Present Flip |
| 39.23 | `438E0999` | Present Flip A=NOT_SUPPORTED / B=直接翻；`PresentFlipMode` 同名自锁 |
| 39.24 | `3CF6F2F9` | `PresentFlipCfg` 与 trace 分离；external Blt copy 后翻转；DWM 转 Blt |
| 39.25 | `9CB3BE8A` | 4K→256B 对齐；dst 扫描解析 + 延后翻转；DstGet/Resolve 失败、fallback=2 |
| 39.26 | `CC97CEEC` | fallback + Blt 不再 NOT_SUPPORTED；**TV 首次出画面（花）** |
| 39.27 | `15E5BBD2` | copy 目标重定向到扫描主表面；copy pitch=2880 vs 5120 仍花 |
| 39.28 | `32222CA9` | copy 用扫描几何 pitch 5120；B 默认 + 每调用读 Cfg；DWM 不 Present 外屏 |
| 39.29 | `CC1D55FF` | PresentSource/Gdi/Pid + 链路失败快照 + poll 容错 3 次 + KeepFrame；V3 成功但 DWM 不 Present，SetTarget 失败回退；**当前** |

## 2. 关键现场（39.26–39.29）

**39.26（出画面但花）**
- V3 成功；`PresentBlt=1/Dma=1`、`PresentFlipAfterCopy=1`、`PresentCopyDone=1`、`PresentDstGetStatus=0xC000000D`、`PresentDstResolveStatus=0xC0000001`、`DstScan=0xE98E...`、`DstRb=2`、`QueueLast=0`、`VideoReady=1`、`DispAddr=LatchAddr=0xE98E...`、`VblankAck` 增长；TV 花。

**39.27（copy 到主表面）**
- 首次 V3：`ShadowToPrimary=1`、`CopySrc=0x8010000`、`CopyDst=0xE98E...`、`CopyStatus=0`、`DstScanP=5120`、`DstP=2880`、`DstFmt=21`、`MpoFmt=21`、`MpoPitch=2880`、`QueueCalls=1/QLast=0`、`CopyDone=1`、`FlipCalls=1`、`DispAddr=LatchAddr=0xE98E...`；花屏因 copy pitch 2880 vs 扫描 5120。

**39.28（pitch 修复）**
- `PresentCopyPitch=5120`、`PresentCopyFormat=21`；但外屏激活后 DWM Present 没发生（`PFAction=0`、`PresExt=0`、`Blt=0`、`FlipCalls=0`），随后 `LinkFailures`/OS 回退；A/B 切换都试过；`PresentFlipMode` 曾为旧值（外屏后无 Present 调用）。

**39.29（当前）**
- V3 成功：`Sel=1/ActiveTarget=1/LinkTrained=1`、`KeepFrame=1/KeepResult=0`、`FlipCalls=1/ToDock=1`、`DispAddr/Latch=0xE98E...`、`VblankAck=668`、`keep=True`。
- 但 `PresentSource=-1/PresExt=0/PresS0=0/PresS1=0/PresGdi=0/PFAction=0/PFHandled=0/Blt=0/Flip=1`；随后 `DockLinkStage=2`、`LinkFailures=1`、`FailHpd=1/FailEdid=1`、`FailDesired=0/FailActive=0/FailPublished=0/FailSelected=0/FailTrained=0`、`B15Target0=1`、`Sel=0`。

## 3. 关键修复与坑

- **TgGpuRecordValue 只在 PASSIVE、first-occurrence**；DISPATCH/ISR 上的计数必须内存字段 + PASSIVE poll flush（39.22）。
- **配置/trace 不得同名**：`QChildOptimistic`（39.12 自锁）、`PresentFlipMode`（39.23 自锁）；39.24 起 `PresentFlipCfg` 独立只读、trace 为 `PresentFlipMode`。
- **queue 对齐**：`0xE91A0C00 & 0xFFF = 0xC00`，4K 检查判 INVALID；39.25 放宽 256B；硬件是否接受仍待清晰画面确认。
- **Present 内容路径**：DWM 的 GDI shadow（GPU VA 0x20000）≠ 扫描主表面（0xE98E...）；必须 copy 到扫描主表面/使用扫描几何（pitch 5120、format 21）。
- **A/B**：A=external Present Flip 返回 NOT_SUPPORTED（DWM 可回退到 Blt，但 39.28 下有时不回退/直接停）；B=Present Flip 直接 `TgGpuDockFlip`。默认 B（`PresentFlipCfg=2`）。
- **child**：39.22 的 300ms `TgGpuDockWaitOnline` 使 `QChildConnected=1/Early=0` 稳定；不影响固定 2 sources/2 children。
- **B15**：回内屏路径正常（`B15Target0=1/Selected=0/PanelHidden=0`）。

## 4. 工具（host-tools/osenum）

见 `host-tools/osenum/README.md`。摘要：`osenum.ps1`（dump/validate/apply/revert）、`launch1.ps1`（SYSTEM→console session 1 启动）、`run_apply3.ps1`（V3 + 120s 自动回退）、`run_ui.ps1`（触发 DWM Present）、`jiggle.ps1`、`shot.ps1`、`apply-osenum.cmd`、`run-osenum.cmd`、`keep.cmd`。

## 5. 机械/硬件状态

- KMD 39.29；SB 1.0.0.30；swbatt v6；当前 `Sel=0` 内屏正常。
- 注册表：`PdPoll=1/PdReset=0/DpAlt=1`、`QChildOptimistic=0`、`PresentFlipCfg=2`。
- I2C1 稳定（`I2C_C000_Timeouts=34928`、errors/nacks=0、gauge/charger 0 错误）。
- 滑轨：`swrail.sys`/UEFI rail FD 已构建但**未刷 UEFI、未装 swrail**；需单独窗口。
- 关机卡住/蓝屏：已知，用户要求暂不处理，只能强制断电。

## 6. 代码/仓库

- 源码：`src/mesa-switch-woa/tegra-x1-wddm/windows/*`、`platform/t210_dp_video.c`；SB `src/switchbattery/*`；swbatt `src/swbatt/swbatt.c`。
- 补丁：`patches/dock-kmd-build39.*.patch`、`patches/switchbattery-1.0.0.{29,30}.patch`、`patches/swbatt-v6.patch`。
- 审计：`notes/os-enum-audit-20261218.md`（OSENUM，78 KB）、`notes/dock-status-20261217.md`、`notes/dock-usb-findings.md`、`notes/dock-audit-20261218.md`、`notes/os-display-audit-brief-20261218.md`。
- 同步：2026-12-19 已提交并推送 `a686aea`、`04e1772` 到 `origin/main`（含 39.2–39.29 补丁、SB30/swbatt v6、notes、审计报告、`host-tools/osenum`）。
