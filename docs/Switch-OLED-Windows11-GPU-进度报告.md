# Switch OLED 原生 Windows 11 —— GPU 攻坚进度报告

**日期**：2026-11-26
**硬件**：Nintendo Switch OLED（HEG-001 / Aula / T210B01 Mariko）+ 1TB SanDisk Extreme microSD
**系统**：Windows 11 ARM64 23H2（22631），CPU 4×Cortex-A57 1.0GHz，内存 4GB

---

## 一、引导链（已验证）

```
hekate（l4t=1）
  → wp11/bl31.bin        ATF（EL3）
  → wp11/bl33.bin        EL2 shim + 打过补丁的 NintendoSwitchPkg UEFI
  → UEFI（EL1）
  → FAT32:\EFI\Boot\BOOTAA64.EFI
  → BCD → Z:\Windows\system32\winload.efi
```

卡分区：
- p1 FAT32 679.7 GB（挂载 N:）—— wp11、EFI、agent
- p2 NTFS 274.9 GB（挂载 Z:）—— Windows

hekate 菜单里选 **“Windows 11 ARM64”**（`boot_prefixes=wp11/`）。
另有一项 “Windows 11 (WinX)”（`switchroot/woa-lite-home/`）不使用。

---

## 二、今日核心成果

### 1. GPU 首次真正上电（历史性）

设备管理器中显示为 **MCDM 计算加速器 / 运转正常**，注册表实测数据：

| 项目 | 值 | 含义 |
|---|---|---|
| Stage | 8 | 全部启动阶段完成 |
| HardwareStatus | 0 | GPU 上电成功 |
| BootGpuTargetKhz | 729600 | 目标频率 |
| BootGpuMeasuredKhz | **729600** | 实测频率，与目标完全一致 |
| BootGpuRailUv | **800000** | M1 供电轨 0.8V |
| pmic.log | 1048 行 | PMIC 桥接通信正常 |

### 2. 显示适配器注册成功

| 项目 | 值 |
|---|---|
| 设备类型 | Display（显示适配器） |
| 名称 | Tegra X1 (GM20B) |
| 驱动版本 | 0.1.0.205（实验版） |
| 状态 | CM_PROB_NONE |
| 分辨率 | 720 × 1280（竖屏） |

### 3. 显示资源已由固件完整提供

驱动内部实测（`Rsrc*` 系列）：

| 项目 | 值 | 含义 |
|---|---|---|
| RsrcIntrCount | **3** | 三个中断全到手（189 / 190 / 105） |
| RsrcMemCount | **2047 (0x7FF)** | 11 个内存窗口全部由固件提供 |
| RsrcLicFromFw | 1 | LIC 由固件提供 |
| RsrcPostFb | 1 | POST 帧缓冲由固件提供 |
| RsrcDcKernelMapped | 1 | 仅 Display A 走内核映射兜底 |

---

## 三、已定位并修复的问题（12 项）

| # | 问题 | 位置 | 修法 | 证据 |
|---|---|---|---|---|
| 1 | **swbatt 的 PnP 分发缺桥接判断** → 蓝屏 | swbatt.sys（第三方） | 驱动侧不注册 PnP 通知 | 崩溃消失，Stage 推进到 8 |
| 2 | AcquireResources 拒绝未分配窗口 | resources.c | MmMapIoSpace 兜底 | AcquireStatus 0xC000000D → 0 |
| 3 | Dxgk 结构体大小校验失败 | adapter.c | 放宽到所需字段 | DxgkSize=480 < sizeof |
| 4 | IoStatus 粘滞（重启路径） | adapter_reset.c | 重启前清零 | 重启不再被误判失败 |
| 5 | IoStatus 粘滞（启动路径） | platform_adapter.c | 冷启动前清零 | 同上 |
| 6 | worker 停止无限等待 | worker.c | 2 秒后放弃线程 | 不再挂死 |
| 7 | 调度门无限等待 | reset_backend.c | 超时后继续硬件隔离 | 同上 |
| 8 | 探针驱动缺窗口即拒绝启动 | probe.c | 合成缺失窗口 + 描述符 | 探针 Code 10 → OK |
| 9 | QueryChildRelations 依赖硬件状态（WDDM 不合规） | panel.c | 无条件报告子设备 | 监视器查询开始出现 |
| 10 | QueryDeviceDescriptor / RecommendMonitorModes 同样依赖硬件 | panel.c | 去掉 Dc.owned 门槛 | MonDescCalls 0 → 1 |
| 11 | **DRIVERCAPS 误报 ComputeOnly** | query.c | 显示构建固定 display=TRUE | 适配器被当作显示卡 |
| 12 | **PrePresentNeeded 死循环** | panel_scanout.c | 直接执行翻转，不再返回 STATUS_RETRY | 无 DxgkDdiPrePresent 可回调 |

### 另外两处关键配置修正

- **PagingOnly=TRUE**（render_miniport.c）：显示构建里会导致所有窗口呈现被拒 → 改为 FALSE。
- **VSync 定时器**（panel_scanout.c）：中断 105 不可用时，用 60Hz DPC 主动发 VSync 通知。

---

## 四、显示路径的当前状态（深夜进展）

### 已经打通的环节

```
✅ 资源获取（11 窗口 + 3 中断 + LIC + 帧缓冲）
✅ 面板接管（DC 所有权）
✅ 子设备 / 监视器查询被调用
✅ VidPN 通用查询：IsSupported / EnumModes / SetTimings / SourceVisibility
✅ MPO3 翻转被调用，且翻转返回 STATUS_SUCCESS
✅ Present 走 Blt 拷贝路径（带 DMA 缓冲，虚拟地址有效）
```

实测计数（最后一次开机）：

```
MpoCalls        = 1    翻转接口被调用 1 次
MpoFlipStatus   = 0    翻转返回成功
MpoW/H/Pitch    = 720 / 1280 / 2880    完全匹配面板参数
MpoRot          = 1    IDENTITY（不旋转），检查通过
DdiPresent      = 1    Present 被调用 1 次
PresentPath     = 302  Blt 路径
PresentDma      = 1    带 DMA 缓冲
PresentVA       = 1    虚拟地址有效
PresentRotate   = 0    无旋转
```

### 尚未解决的问题

**所有接口都只被调用了一次，之后系统停止提交。**

```
VidCommitCalls  = 0    ← CommitVidPn 从未被调用
FlipCalls       = 0    ← 老式 SetVidPnSourceAddress 从未被调用
MPO 只调用 1 次
Present 只调用 1 次
```

现象：开机 → 欢迎界面黑屏 → 桌面出现 → 画面冻结（触摸有点但无响应）。

### 当前最可能的瓶颈

第四节的证据把矛头指向 **GPU 命令提交/完成链路**：

```
Present 只是把拷贝命令编码进 DMA 缓冲就返回（present.c:178-182）
真正的执行发生在 DxgkDdiSubmitCommandVirtual
若 GPU 拷贝命令提交后永不完结 → DWM 等不到帧 → 只提交一次就停
```

下一次开机将读取新增的两个计数器验证：

| 计数器 | 含义 |
|---|---|
| SubmitCalls | `DxgkDdiSubmitCommandVirtual` 被调用次数 |
| WorkDone | 工作队列完成次数 |

判读：
- `SubmitCalls > 0` 且 `WorkDone = 0` → **GPU 命令执行/中断回路没通**
- `SubmitCalls = 0` → 命令根本没提交，问题在 VidMm/分段配置

---

## 五、构建产物清单

### 固件（H:\switch-woa\dw\）

| 文件 | SHA256 前缀 | 说明 |
|---|---|---|
| bl33-vsmall-confirmed.bin | FCBDF93A5D12 | **安全版**：GPU0 只有 3 窗口 + 2 中断，能正常开机 |
| bl33-gdisp.bin | B02ABF156BD7 | **显示版**：11 窗口 + 帧缓冲 + Display A + 中断 105 |
| bl33-gpu8.bin | 2C288F8484 | 11 窗口 + LIC + 189/190（无显示资源） |

### 驱动（H:\switch-woa\build\）

| 目录 | 说明 |
|---|---|
| kmd-79\ | 渲染驱动 0.1.0.79（MCDM 计算加速器，已验证 GPU 上电） |
| kmd-display2\kit\tegragpurender | **显示驱动**（当前实验版本，含全部补丁） |
| kmd-probe-v101\ | 探针驱动 0.1.0.101 |
| perf\performance-check.exe | 探针测试工具（自行编译） |

### 文档

- `H:\switch-woa\docs\2026-11-26-gpu-bringup.md`（9.6 KB，过程记录）
- 本文件

---

## 六、卡上的控制文件（关键操作接口）

```
agent\gpu\hold.flag      显示驱动开机加载（实验模式）
agent\gpu\display.flag   运行时安装显示驱动
agent\gpu\probe.flag     运行探针测试
agent\gpu\try.flag       启用渲染驱动一次
无任何 flag               所有 GPU 驱动禁用（安全模式）
```

包装器：`agent\w64.cmd`（开机由计划任务以 SYSTEM 身份执行）
守护脚本：`C:\swagent\shellguard.ps1`（启动期挂起 shell 进程，作者的绕过方案实现）

---

## 七、注册表计数器参考

位置：`HKLM\SYSTEM\CCS\Services\tegragpurender\Parameters`

| 键 | 含义 |
|---|---|
| Stage | 启动阶段（8 = 全部完成） |
| AcquireStatus / ResourceStatus / TableStatus / EngineStatus / QueueStatus / HardwareStatus | 各阶段状态，0 = 成功 |
| BootGpuMeasuredKhz / BootGpuRailUv | 实测频率 / 供电电压 |
| Rsrc* | 资源来源（中断数、内存位图、LIC、帧缓冲、Display A） |
| Vid* | VidPN 各接口调用计数 |
| Mon* | 监视器查询计数 |
| Mpo* | MPO3 翻转路径状态 |
| Ddi* | 各显示 DDI 调用计数 |
| Flip*, Present* | 翻转 / 呈现路径状态 |
| SubmitCalls / WorkDone | GPU 命令提交与完成 |
| PanelStatus | 面板接管状态 |

---

## 八、下一步计划

### 短期（下一次开机即可判定）

1. 读 `SubmitCalls` / `WorkDone`，确认是否为 GPU 命令完成回路问题
2. 若确认：检查拷贝引擎（CE）通道初始化与中断提交路径
3. 若不成立：重新审视 VidPN 提交条件（CommitVidPn 从未被调用）

### 中期

4. **编译 NVK（Vulkan UMD）** —— 没有用户态驱动，桌面永远是 WARP 软件渲染（10-20 FPS）
   - 已完成：meson 1.12.1、ninja、rustc 1.75、mesa 源码（含 NVK + Rust wraps）
   - 待完成：Vulkan-Headers / Vulkan-Loader（首次下载超时）、交叉编译配置

5. 电源/散热：`zzfan` 补丁可提供风扇设备（当前固件未包含）

### 长期

6. 横竖屏旋转（当前竖屏桌面）
7. TDR 稳定化（已有基础补丁：bounded waits + IoStatus 清零）
8. 与上游同步：UP 已提交 `IoStatus poisoning` 修复（与我们独立定位的一致）

---

## 九、结论

**已经确凿达成的：**

- Switch OLED 上 GPU 被成功上电、初始化并稳定运行在 729.6 MHz / 0.8V
- 驱动被 Windows 识别为真正的显示适配器（Class: Display，720×1280）
- 面板由自编驱动接管，显示资源由固件完整提供
- 12 个驱动缺陷被定位并修复，其中 4 个属于 WDDM 合规性问题（上游未必全部覆盖）

**尚未达成的：**

- 桌面可用（当前冻结）。剩余瓶颈已收敛到 GPU 命令提交/完成链路或 VidPN 提交条件，范围比今早小得多。

**这部分工作没有公开记录可参考**——作者与 UP 的文档都止步于"能起来但不稳定"，本报告中的资源来源追踪、WDDM 合规性修正、PrePresent 死循环定位属于本次独立发现。
