# 底座驱动合并状态 — 2026-12-17 03:10

> **2026-12-17 04:35 更新（以此为准）**：以下 03:10 内容已过时。
> - 当前 WIP HEAD：`f97814c0080a2a70bdf0ce4581204e4c8fb5594c`（`dock-integration-20261217`）。
> - 已按 round-1 审查修复 P0/P1：VBlank 标志、dock 选中后隐藏/恢复、Aula 门控、provider DP rail、DCB 16ms 兜底、回调状态年龄/重试。
> - 最新 KMD：`build\kmd-dock-20`（394144 B，签名，hash 前缀 `1C333FED1B078531`；HEAD `78fb416`）。
> - 自定义 `swbatt_f` 已移植 WinX DP rail：`build\swbatt-f3\swbatt_f.sys`（52128 B，hash 前缀 `FD5DD1FC18A16685`）；新版必须和新 KMD 一起部署。
> - hayato 最新 `switchbattery.sys`（带 `\Callback\SwitchWoaDpAlt`）与 `switchaudio.sys` 已构建签名。
> - 完整驱动包：`build\dock-kit-20261217\`；恢复/部署看 `resume-20261217.md` 和包内 README。
> - UEFI `Dsdt.v4.asl` 已加第 4 个中断（106/DCB）并编译打包：`bl33-v4.bin`（923568 B，`648AF1FD...`），仍**未刷写**。
> - TDR：v226 的 DispatchGate 修复仍是主假设，见 `tdr-analysis-20261217.md`；卡不在，未上机验证。

## 当前状态（未改卡、未部署新驱动）
- 主分支 `oled-bringup-wip` 保持在 v226：`505f98303cf09003b32a888dc6ba5bed26f03516`
- 卡上当前 KMD 仍是 v226（`tegragpurender_v226.sys`），v226 的 DispatchGate 修复尚未上机验证。
- 之前错误的全量上游 GPU 合并已经撤销；卡里没有上游 GPU 栈。
- 新的底座 WIP 分支：`dock-integration-20261217`，当前 tip `4e53a1d6ce0`（未构建、未部署）。

## WIP 分支已 cherry-pick 的上游底座/显示底层提交
1. `a0a0ae685b4` DPAUX transport（t210_dpaux.c/h）
2. `e9365130bf3` DisplayPort link training（t210_dp_link.c/h）
3. `501c8e46e19` SOR1 calibration（t210_sor.c/h）
4. `06461d1a62f` DP clocks/DISB（t210_dock_clock.c/h）
5. `9efa799fc40` EDID/DP video + DCB scanout（t210_dp_video.c/h）
6. `4e53a1d6ce0` dock resources + async request receipts（dock_request.c/h、resources.c/h）

这些提交的 `tools/build.py` 冲突一律先保留本地版本，新增源文件还没统一加进编译列表；这是下一步要做的事。
`resources.c` 已手工合并：保留本地 OLED 合成 Display/POST/LIC/aperture 回退，同时加入 dock 资源、ODM4/DSI 检测和 `DsiRegisters`/`BoardIdentity`/`AulaBrightness` 字段与清理路径。

## 关键阻塞（已实际验证，不是猜测）
### 1. 上游 dock target 不是纯底座代码
`770e4a9c`（exclusive dock target）的合并冲突涉及：
- `adapter.c/h`：需要 `TG_GPU_DOCK`、`TG_GPU_BRIGHTNESS`
- `render_miniport.c`：需要 `TgGpuBrightnessStart/Stop`、`TgGpuDockStart/Stop`
- `panel.c`、`panel_scanout.c`、`panel_vidpn.c`
- 还依赖上游更早的 Aula brightness（568836a7）和 column-scan/panel 模型提交

也就是说，不能只把 dock.c 塞进来；上游把 dock target 接在它自己的整套显示栈上。要合，就得同时把 Aula brightness、column-scan 等显示前置代码一起合进来（或手工改写成不使用它们）。

### 2. 上游 dock KMD 需要当前卡固件没有暴露的 ACPI 资源
上游 `resources.c` 只有在 firmware 给 GPU 分配 dock memory ranges、4 个中断和 ODM4 资源时才启用 dock（`DockAvailable`）。
当前 v226 读到的参数是 `RsrcIntcCount=3`、`RsrcMemCount=0x7ff`，没有 4 个中断；当前卡上的固件没有把 SOR1/DPAUX/CAR-Y/PMC/SMMU 作为 GPU dock 资源暴露出来。
我们已经在 `resources.c` 里保留本地合成回退；下一步要么：
- 在 KMD 里用固定地址合成 dock 资源（类似现有 Display/LIC 回退），并硬编码/推断 OLED 的 DockBoard；或
- 回 UEFI/ACPI 给 GPU `_CRS` 补 4 个中断和 dock 资源。
这两条都不是“合并驱动”本身能完成的，需要额外工作。

### 3. 电池/PD 接口不一致
- 上游 KMD dock 代码通过 SwitchBattery 的 dock 状态 IOCTL（`0x00226064`，`dock_ioctl.h` v1 ABI）获取 DP/PD 状态。
- 目前 hayato 最新版 SwitchBattery 通过 `\Callback\SwitchWoaDpAlt` 通知 SwitchDisplay；本地 `swbatt_f.sys` 源码也没有这个 IOCTL。
- 因此需要二选一：给 hayato SwitchBattery 增加 dock IOCTL 桥；或改 KMD 对接 `\Callback\SwitchWoaDpAlt`。
- hayato 的 SwitchDisplay 和我们的 `tegragpurender` 都是 WDDM 显示驱动，不能同时接管同一内置显示设备。

### 4. 自动休眠/唤醒策略
上游 KMD 有 exclusive dock target 基础，但目标仍由 Windows 拓扑选择；要“插入底座 → OLED 自动休眠、只输出外接屏；拔出自动恢复 OLED”，还要在 KMD 中加入：检测底座连接后隐藏/停用内屏 target、关面板/背光，只保留 dock target；拔出后反向恢复。
hayato 的 SwitchDisplay 目前只是把电视作为第二显示器，需要 Windows 设置里手动选 Extend/Duplicate/TV only，不能自动满足。

## 下一步可选路线
- A（保持我们的 GPU KMD 并实现自动切换，推荐但工程量大）：继续合上游显示前置提交 → 合 dock target → 用固定地址合成 dock 资源或补 UEFI ACPI → 电池 IOCTL/回调桥 → 加自动隐藏/恢复内屏策略。
- B（先验证底座硬件/更快出 TV）：先合 hayato SwitchBattery/SwitchAudio，评估是否使用 hayato SwitchDisplay；缺点是显示驱动归属要处理，且自动切换要额外改 hayato 驱动。
- C（先做电池/音频）：只合 hayato 的 SwitchBattery/SwitchAudio 更新并测试 PD/音频，KMD dock 代码留在 WIP 分支后再做。

## 备注
- 未触碰卡上 v226，也没有部署 WIP 分支。
- 旧备份：`backup/pre-upstream-merge-20261217`、`backup/pre-dock-cherry-20261217`。
- 不要运行旧的 one-click installer（里面是 v221）。

## 03:20 进展：KMD 底座侧已编译通过（未部署）
- WIP 分支 `dock-integration-20261217` 已合入：Aula/column-scan/POST 前置、DPAUX、DP link、SOR、dock clock、EDID/DP video、dock 资源/请求、dock target、dock IRQ、SOR 修复。
- 分支 tip：`419204c72bab1534afbb7342d76986c87d5047fd`（wip dock: build integrated dock KMD (compile milestone)）。
- 构建产物：`F:\switch-woa\build\kmd-dock-04\kit\tegragpurender\tegragpurender.sys`
  - 大小 389120 B；SHA-256 前 16 位 `EFA269DD52A680E2`；已用 wide.pfx 签名。
  - 构建日志：`F:\switch-woa\build\v227-dock-build4.log`；`build rc=0`。
- 为了保留 OLED 现有背光路径，未合 Aula DCS brightness 提交；dock 代码里对 `TG_GPU_BRIGHTNESS` 的调用已剥除。只补了 dock 资源识别需要的 DSIA/ODM4 常量。
- 卡上仍然是 v226，没有部署 v227，也没有刷 UEFI。

## 关键新发现：底座 provider 在 WinX，不在 hayato
- KMD dock 代码打开 `\Device\SwitchBattery`，发送 `IOCTL_SWBAT_GET_DOCK_STATUS=0x00226064`；PMIC dock claim（`0x110..0x115`）走 `\Device\SwitchBacklight` 的 `TG_GPU_IOCTL_PMIC`。
- WinX 提交 `11f0045824d0`（feat(battery): integrate BM92 dock negotiation with the shared SPB owner）里的 `WindowsDrivers/t214/Hoag/drivers/SwitchBattery` 已确认提供：
  - `dock_ioctl.h` / `IOCTL_SWBAT_GET_DOCK_STATUS 0x00226064`
  - `\Device\SwitchBattery` + `\DosDevices\SwitchBattery`
  - BM92 dock 协商（支持 `SwBatAula` board）
- WinX 后续提交：
  - `58f40da` feat(switchfan): own board-specific DP pad power and renew SPB targets on restart
  - `c029710` feat(board): hand off dock HPD and scoped Windows display resources（含 `GpuDockWindowsResources.asl`、Aula 的 ACPI Windows.asl、ClockManagementDxe DockHpd）
- 也就是说完整底座链路需要：
  1. WinX 版 SwitchBattery（dock status IOCTL）
  2. WinX 版 SwitchFan（DP rail + SPB/PMIC provider）
  3. UEFI/ACPI 的 dock HPD 与 GPU dock resources（4 个中断、ODM4、dock memory）
- 当前本机 `repos\winx` 停在旧提交 `b518089`（落后远端 354 个提交），当前 UEFI 树没有这些 dock 文件；远端 `origin/hdh001-hekate-sd` 最新 `5fd4994` 已包含上述提交。
- 现有 `swbatt_f` 只实现普通 PMIC bridge，未实现 `0x110..0x115`；hayato SwitchBattery 只走 `\Callback\SwitchWoaDpAlt`，不创建 `\Device\SwitchBattery`，也没有 dock IOCTL。

## 下一阶段待定
- 方案 1：合入 WinX 的 SwitchFan/SwitchBattery provider，并把 UEFI 更新到含 `58f40da`/`c029710` 的版本，刷写后测试；随后加自动内屏切换策略。
- 方案 2：不刷 UEFI，在 KMD 里用固定地址合成 dock 资源/ODM4，并自行补 provider/DP claim；更定制、风险更高。
- 方案 3：先部署当前 v227 基础（只含 dock 代码、无 provider/UEFI 支持）验证 OLED 启动不回归，再做 provider/UEFI。
- 自动内屏切换（插底座隐藏/停面板、拔出恢复）仍未实现。

## 03:25 决定：先不改 UEFI/BL31/BL33，改纯驱动侧
- 用户明确：BL31/BL33 与 WinX 官方不同，只能自己编，所以先不刷 UEFI，保留现有启动链。
- 不采用 WinX 新 UEFI（`GpuDockWindowsResources.asl` / `DockHpd`）路线；WinX provider 源仍可作为参考/移植材料。
- 现有自定义 DSDT 已暴露：
  - SOR1：`SWOA0E11`，MMIO 0x54580000
  - DPAUX1：`SWOA0E12`，MMIO 0x54040000
  - GPIO/HPD：`SWOA0E13`，GPIO 225 低有效
  - I2C1：`SWOA0201`；SwitchBattery：`SWOA0301`（MAX17050 / BQ24193 / BM92T）
- 纯驱动侧计划：
  1. KMD 在 `resources.c` 用固定地址合成 dock 内存/ODM4（必要时硬编码 Aula DockBoard=3），不依赖 GPU `_CRS` 里有这些资源。
  2. 现有 KMD 只读到 3 个中断；先放宽 dock 的 4 中断校验，用轮询/现有显示中断尝试；若确实需要 DCB IRQ，再请用户在自己的 BL33 里补资源。
  3. provider 侧复用现有 `switchbattery`（hayato，负责 PD/DP Alt）和 `swbatt`（自定义 PMIC bridge）；给电池加 dock 状态接口/回调桥，给 PMIC bridge 补 DP claim 或绕过不需要的 claim。
  4. 在 KMD 里加自动隐藏/恢复内屏策略（插底座停 OLED、只出外接屏；拔出恢复）。
- 备注：WinX 的 Hoag SwitchBattery 已实现 `\Device\SwitchBattery` + `0x00226064`，SwitchFan 已实现 DP rail/PMIC；仅作移植参考，不直接使用其新 UEFI。
