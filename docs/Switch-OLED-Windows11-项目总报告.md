# Switch OLED 原生 Windows 11 —— 项目总报告

**报告日期**：2026-11-26
**硬件**：Nintendo Switch OLED（HEG-001 / Aula / T210B01 Mariko）
**存储**：SanDisk Extreme 1TB microSD（1,023,871,549,440 字节）
**系统**：Windows 11 ARM64 23H2（22631）
**目标**：让这台掌机原生运行 Windows 11，并尽可能把硬件驱动起来

---

## 一、项目是怎么起步的

起点是复现开源项目 ruje0504-2/mesa-switch-woa——一个在 Switch 上跑 Windows 的 GPU 驱动尝试。

但项目很快超出「复现」的范围，因为实际硬件上遇到的一连串问题在那些仓库里都没有记录：
引导链、ACPI 表、资源分配、驱动签名、WDDM 合规性……每一步都是自己趟出来的。

最终形成一个四层结构：

    用户态        NVK (Vulkan) / tgd3d                 未完成
    内核 GPU      tegra-x1-wddm                        已上电、已注册显示适配器
    平台驱动      swbatt / swhid / 触摸 / 音频 / 蓝牙    基本可用
    引导链        hekate -> ATF -> EL2 shim -> UEFI     稳定

---

## 二、第一阶段：引导链与系统安装

### 目标
让 Windows 从 microSD 卡启动。

### 架构

    hekate（l4t=1 模式）
      -> wp11/bl31.bin      ARM Trusted Firmware（EL3）
      -> wp11/bl33.bin      EL2 shim + 打过补丁的 NintendoSwitchPkg UEFI
      -> UEFI（EL1）
      -> FAT32:\EFI\Boot\BOOTAA64.EFI
      -> BCD
      -> Z:\Windows\system32\winload.efi

### 关键决策：SD 卡伪装成标准控制器

Switch 的 SD 控制器没有 Windows 驱动。解法是在 ACPI 里把它声明成标准的 PNP0D40（SD Host Controller），
让 Windows 直接加载内置的 sdbus / sdstor / sdport。

收益：不需要自己写 miniport，不需要签名，Windows 更新也不会破坏。

### 卡的分区布局

    MBR
      p1  FAT32  679.7 GB    wp11 / EFI / agent（引导与工具）
      p2  NTFS   274.9 GB    Windows 11

### 时钟问题

Switch 没有 RTC，开机时间从 2022 年附近开始且是垃圾值。这会导致驱动签名证书「未生效」、日志时间戳不可信。

解法：开机脚本以 SYSTEM 身份执行 Set-Date 把时间设到合法值，然后再做其它事。

---

## 三、第二阶段：平台外设

    触摸屏            touchread（SWTS0001）   可用
    电池 / 电源桥      swbatt                  可用（有坑，见第五节）
    手柄              swhid                   已适配
    音频              switchaudio             未验证
    蓝牙              switchbt                未验证
    WiFi              switchwifi              未验证

### 遗留的界面问题

开始菜单无法点击：AppX 包需要用登录用户身份安装，而开机脚本以 SYSTEM 运行，
Add-AppxPackage 装到了错误的用户上下文。已部署 per-user RunOnce 修复脚本，尚未验证。

---

## 四、第三阶段：GPU（本项目最核心的部分）

### 驱动选型

mesa-switch-woa 提供两套内核驱动：

    MCDM   Class=ComputeAccelerator   计算/渲染加速器（不进任务管理器 GPU 页）
    WDDM   Class=Display              真正的显示适配器（接管面板）

我们两条路都构建过：先走 MCDM 把硬件跑起来，再走 WDDM 做显示。

### 已达成：GPU 首次上电

    Stage              = 8         全部启动阶段完成
    HardwareStatus     = 0         GPU 上电成功
    BootGpuTargetKhz   = 729600
    BootGpuMeasuredKhz = 729600    实测频率，与目标完全一致
    BootGpuRailUv      = 800000    M1 供电轨 0.8V
    pmic.log           = 1048 行   PMIC 桥接通信正常

驱动通过 \Device\SwitchBacklight 桥接设备向 PMIC（MAX77812）写入电压，再读回校验——
说明 GPU 的供电、时钟、复位整条链路都通了。

### 已达成：显示适配器注册

    设备类型  Display（显示适配器）
    名称      Tegra X1 (GM20B)
    状态      CM_PROB_NONE
    分辨率    720 x 1280（竖屏）

### 显示资源的获取过程

这是耗时最长的部分。GPU0 的 ACPI _CRS 需要包含：

    Memory32Fixed (ReadWrite, 0x57000000, 0x01000000)   寄存器
    Memory32Fixed (ReadWrite, 0x58000000, 0x01000000)   BAR1
    Memory32Fixed (ReadWrite, 0x538F0000, 0x00001000)   aux
    ... 共 11 个窗口 ...
    Memory32Fixed (ReadWrite, 0x60004414, 0x0000001C)   LIC
    Memory32Fixed (ReadWrite, 0xF5A00000, 0x00384000)   POST 帧缓冲
    Memory32Fixed (ReadWrite, 0x54200000, 0x00004000)   Display A
    Interrupt { 189 }   stall
    Interrupt { 190 }   nonstall
    Interrupt { 105 }   Display A

固件侧最终做到了（驱动内部实测）：

    RsrcIntrCount  = 3      三个中断全部到手
    RsrcMemCount   = 2047   11 个内存窗口全部到手
    RsrcPostFb     = 1      帧缓冲由固件提供
    RsrcLicFromFw  = 1      LIC 由固件提供

中间曾误判「DSDT 超过 1430 字节就开不了机」，后来证明是手工改 ASL 引入的问题。
用正规补丁路径构建的固件，带完整显示资源的 AML 恰好是 1427 字节且能正常开机。

---

## 五、跨阶段的问题清单（共 15 项）

### A. 第三方驱动的坑（导致蓝屏）

    1  swbatt 的 PnP 分发缺桥接判断
       现象：KMODE_EXCEPTION_NOT_HANDLED in swbatt.sys
             参数 1 恒为 0xC0000005，参数 2 每次不同
       处理：驱动侧不注册 PnP 通知

    2  swbatt 的桥接设备用 0 字节扩展创建，任何 PnP 查询都会越界
       处理：同上（并已给出上游两行修复建议）

根因：DispatchPnp / DispatchPower 没有 if (device == g_bridge) 保护。

### B. GPU 驱动的资源与启动

    3  AcquireResources 拒绝未分配窗口        -> MmMapIoSpace 兜底
    4  Dxgk 结构体大小校验失败                -> 放宽到所需字段
    5  探针驱动缺窗口即拒绝启动              -> 合成缺失窗口 + 完整描述符

### C. 稳定性（TDR 相关）

    6  ZwWaitForSingleObject(..., NULL) 无限等待   -> worker 停止 2 秒后放弃线程
    7  调度门 KeWaitForSingleObject 无限等待       -> 超时后继续硬件隔离
    8  IoStatus 粘滞（重启路径）                   -> 重启前清零
    9  IoStatus 粘滞（启动路径）                   -> 冷启动前清零

第 8 项与 UP 后来提交的 wddm: fix TDR restart IoStatus poisoning 是同一天各自独立定位的同一个 bug。

### D. WDDM 合规性（显示路径）

    10  QueryChildRelations 用 Dc.owned 当门槛          Windows 认为适配器没有显示输出
    11  QueryDeviceDescriptor / RecommendMonitorModes    监视器查询被挡掉
    12  DRIVERCAPS 误报 ComputeOnly                     dxgkrnl 把它当纯计算卡
    13  PagingOnly = TRUE                               Present 拒绝所有窗口拷贝
    14  STATUS_RETRY + PrePresentNeeded 但没实现 PrePresent   dxgkrnl 无限重试 -> 死锁
    15  无 Display A 中断时的 VSync 通知                 用 60Hz 定时器模拟

---

## 六、调试基础设施（本项目自建）

### 1. 卡上 flag 机制

    agent\gpu\hold.flag      显示驱动开机加载
    agent\gpu\display.flag   运行时安装显示驱动
    agent\gpu\probe.flag     运行探针测试
    agent\gpu\try.flag       启用渲染驱动一次
    无任何 flag               所有 GPU 驱动禁用（安全模式）

价值：任何实验都不会把机器锁死。flag 用完即删，下次开机自动回到安全状态。

### 2. 开机包装器

agent\w64.cmd 由计划任务以 SYSTEM 身份执行：

    设时钟 -> 装最新驱动 -> 按 flag 决定行为 -> 拷日志到卡 -> 调用原开机脚本

### 3. 驱动内打点

在驱动里写注册表计数器（带 ZwFlushKey 强制落盘，因为蓝屏不会刷 hive）：

    Stage / *Status             各启动阶段
    Rsrc*                       资源来源（中断数、内存位图、LIC、帧缓冲）
    Vid* / Mon* / Mpo* / Ddi*   显示接口调用计数
    Flip* / Present*            呈现路径状态

这套方法的坑：初期用注册表写面包屑但蓝屏没刷盘，看不到数据；改成文件（FILE_WRITE_THROUGH）才可靠。

### 4. 安全网

    - 从不手动清零注册表 hive 日志（早期一次操作把 SYSTEM hive 弄坏，导致重装）
    - 证书 SwitchWOA Dev 装在 Root + TrustedPublisher，testsigning 开在 {default}
    - 每次实验前备份当前固件/驱动到 dw\ 与 build\

---

## 七、当前状态一览

### 能用的

    从 microSD 启动 Windows 11          是
    桌面、窗口、应用                    是
    触摸屏                              是
    电池、充电                          是
    手柄（Joy-Con / Pro）               是
    SD 卡（内部存储）                   是
    GPU 上电运行（729.6MHz / 0.8V）     是
    显示适配器注册（720x1280）          是

### 不能用的

    GPU 渲染桌面            冻结（剩余瓶颈见下）
    开始菜单                AppX 未安装到用户上下文
    音频 / 蓝牙 / WiFi      未验证
    横屏（当前竖屏）        未做旋转
    硬件加速渲染            无 UMD

### 剩余瓶颈（已收敛）

所有显示接口只被调用一次，之后系统停止提交：

    VidCommitCalls = 0
    MPO 翻转调用 1 次（返回成功）
    Present 调用 1 次（Blt 路径，带 DMA 缓冲）

嫌疑：GPU 命令提交/完成链路。
Present 只把命令编码进 DMA 缓冲就返回，真正执行在 DxgkDdiSubmitCommandVirtual。
已加 SubmitCalls / WorkDone 两个计数器，下次开机判定。

---

## 八、产物清单

### 固件

    bl33-vsmall-confirmed.bin   FCBDF93A5D12   安全版（3 窗口 + 2 中断）
    bl33-gdisp.bin              B02ABF156BD7   显示版（11 窗口 + 帧缓冲 + Display A + 105）
    bl33-gpu8.bin               2C288F8484     11 窗口 + LIC（无显示资源）

### 驱动

    build\kmd-79\                 渲染驱动 0.1.0.79（已验证 GPU 上电）
    build\kmd-display2\           显示驱动（含全部显示补丁）
    build\kmd-probe-v101\         探针驱动 0.1.0.101
    build\perf\performance-check.exe  探针测试工具（自编译）

### 文档

    docs\Switch-OLED-Windows11-项目总报告.md      本文件
    docs\Switch-OLED-Windows11-GPU-进度报告.md    当日进度
    docs\2026-11-26-gpu-bringup.md                过程记录

---

## 九、下一步

### 短期

    1  读 SubmitCalls / WorkDone，判定是否为 GPU 命令完成回路问题
    2  若成立 -> 检查拷贝引擎（CE）初始化与中断提交
    3  若不成立 -> 重新审视 CommitVidPn 的触发条件

### 中期

    4  编译 NVK（Vulkan UMD）——没有用户态驱动，桌面永远是 WARP 软件渲染（10-20 FPS）
       已就绪：meson 1.12.1 / ninja / rustc 1.75 / mesa 源码（含 NVK + Rust wraps）
       待办：Vulkan-Headers / Vulkan-Loader（首次下载超时）、交叉编译配置
    5  修复开始菜单（AppX 装到正确用户上下文）

### 长期

    6  横竖屏旋转
    7  音频 / 蓝牙 / WiFi 验证
    8  TDR 稳定化收尾
    9  与上游同步：把独立发现的 WDDM 合规问题反馈给作者与 UP

---

## 十、经验总结

1. 「所有 API 都返回成功但整体挂死」是 WDDM 的常态——必须逐层验证每一环是否真的被调用。
2. 注册表面包屑在蓝屏场景下不可靠，要用 FILE_WRITE_THROUGH 直接写文件。
3. 第三方驱动的 PnP 分发缺陷会毒化整个系统，两行保护就能修好，但定位需要逐阶段二分。
4. 「合成」缺失的硬件资源只能绕过启动失败，不能凭空创造 OS 层的所有权——最终还是要固件正确声明。
5. flag + 一次性实验 + 自动回退，是真实硬件上调试的唯一安全方式。
