# Switch OLED WoA

Nintendo Switch OLED（Tegra X1+ / T210B01，Aula）运行 **Windows 11 ARM64** 的整机驱动移植、实机验证记录与一键刷机工具。

## 下载：一键刷机 v0.1.0（实机验证版）

**[前往 GitHub Releases 下载](https://github.com/Tsunami714a/Switch-OLED-WoA/releases/tag/v0.1.0)**

- [SwitchWOAFlasher-v0.1.0.zip 直链](https://github.com/Tsunami714a/Switch-OLED-WoA/releases/download/v0.1.0/SwitchWOAFlasher-v0.1.0.zip)（123,306,621 B，SHA-256 `fa619b3ff88d6f74c2deb3fc92657639a78796c761aa9918c98c019d0e49392d`）
- [SHA256SUMS.txt](https://github.com/Tsunami714a/Switch-OLED-WoA/releases/download/v0.1.0/SHA256SUMS.txt)
- [发布说明](flasher/RELEASE-v0.1.0.md)

> 发布包包含 Flasher、完整驱动/脚本/依赖与许可证，**不包含 Microsoft Windows ISO**；请自备 Windows 11 ARM64 镜像，在 GUI 中点击“选择镜像…”。

> **先看状态**：当前版本、已验证能力和遗留项以 [`STATUS.md`](STATUS.md) 为准。
>
> **一键刷机**：用法和最终 payload 口径以 [`flasher/README.md`](flasher/README.md) 为准。
>
> **历史材料**：`docs/`、`reports/` 和带日期的 `notes/` 保留当时结论，不能当作当前状态；冲突时以 `STATUS.md` 和最新 note 为准。

## 当前实机基线（2026-12-26）

- 系统：Windows 11 专业版 ARM64，`22631.2861`，由精简版 ISO 手动 `wimlib apply` 首次部署；OOBE、账户、测试模式、驱动 staging/绑定、APPX、SwitchCenter 自启已完成实机验收。
- GPU：`tegragpurender` KMD `0.1.0.227`（39.30 pretrace，`13EDD4DC…`）+ ARM64X 转发器及 ARM64/ARM64EC UMD；`Status=OK / Problem=0`，`HardwareStatus=0`，实测频率 729,600 kHz。
- UEFI：带 **SD3 共享 1.8 V 轨修复**的 clean 固件，bl33 `36851290888B007BB35E04F390DAB40C0A4441D12A5A0F8C9E1FDD831E231BCF`（923,568 B）。
- 掌机：GPU/60 FPS 桌面、触摸、电池与充电、风扇、音频、蓝牙、WiFi、Joy-Con 滑轨、SwitchCenter 中文面板均可用。
- 底座：HDMI 1920×1080@60、USB hub/键鼠/U 盘、直插 OTG、1080p 冷启动、视频实时热插拔/自动切屏均已解决。
- 一键刷机工具：最终 payload 已由用户确认**完成一次全新刷机**；此前同一组合已实机验收驱动、GPU、WiFi 与 XUSB。首个公开发布为 [`v0.1.0`](https://github.com/Tsunami714a/Switch-OLED-WoA/releases/tag/v0.1.0)。

### 2026-12-26 两个关键修复

1. **GPU Code 43**：实际 payload KMD 仍带 native start gate；旧脚本却删除了 `AllowNativeBoot`，导致 `BootPermitStatus=0xC0000034 → StartGateStatus=0xC00000A3`。脚本已恢复创建该许可键，实机 GPU 正常。
2. **WiFi 间歇无网卡 + XUSB 失败**：失败启动时 PMIC SD3 读回 `0x28`（约 1.1 V）而非 `0x60`（1.8 V），`WpSupply()` 在 LDO1/PCIe 上电前退出。UEFI 现在需要时显式设 SD3 1.8 V / normal mode 并回读验证；实机 WiFi、SSH、xHCI 同时恢复。见 [`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md)。

## 开发投入：约两周多的高强度冲刺

根据本机历史会话中明确属于本项目的记录统计，把超过 30 分钟没有项目活动的间隔计为休息后：

- 最早的项目活动为 **2026-11-25**，最后一次收尾为 **2026-12-26**；日历跨约 **31 天**，中间有休息与空档。
- 实际主要有推进的 **16 个开发日**，累计约 **138 小时项目活跃时间**（按 10/60 分钟空档口径为 127–142 小时）。
- 第一冲刺 **11/25–12/07**：约 **75 小时 / 9 个主要开发日**，包含最耗时的 GPU bring-up；第二冲刺 **12/17–12/26**：约 **63 小时 / 7 个主要开发日**，集中完成显示、UEFI、ARM64EC、一键刷机与实机修复。

这里的“活跃”指会话中仍有项目事件的时间，包含模型推理、编译、工具执行与实机等待，**不是纯手工敲键盘或有效编码小时数**；纯人工投入只会更少。作为非科班开发者，我大量借助了 AI 辅助与上游开源成果；没有这些帮助，我不可能在这么短时间内完成这个项目。也就是说，这不是长期全职堆出来的项目，而是在约两周多、16 个主要开发日里高强度攻关完成的真实交付；其公开提交、Release、实机结果与上游署名均可复核。

### 已知限制与暂缓

- 亮度物理调光、I2C5、电源键、RTC、传感器：暂缓。
- Extend 双屏：single source，不支持；本人也更倾向插入底座后内屏休眠、只用外屏。

## 驱动归属：自研、深度改造与上游沿用

> 不是所有驱动都由本项目从零编写。下面的“自研”只指本项目实际写下的代码；“从上游拿到后大幅改造”单列为深度改造，不把社区驱动的功劳写成本项目原创。详细出处、许可证和逐版本改动见 [`DRIVER_SOURCES.md`](DRIVER_SOURCES.md) 与 [`NOTICE.md`](NOTICE.md)。

### 本项目主导编写 / 自有驱动

| 组件 | 归属与现状 |
|---|---|
| `swrail`（早期 OLED Joy-Con 滑轨驱动） | **本项目自研**：早期的 OLED 左右滑轨 UART/VHF 驱动由本项目编写，参考 L4T `joycon-serdev` 与已有 `switchsio` 的 SIO/CRC/VHF 辅助代码。0.7.0 为接入成熟上游实现，合并了 `hayato41200/Windows-for-Switch-Drivers` 的 **SwitchJOY 0.6.0 完整底座**，保留本地 `swrail`/`swrailsvc` 身份、参数 ABI 与构建。因此最终版是“**自研起点 + 上游完整底座合流**”，不是纯原创，也不是单纯上游现成版本。 |
| `TegraGpuD3DVk.dll` ARM64X 转发器 | **本项目编写**的薄转发层，把 DWM/x64 调用分别转发到 ARM64/ARM64EC UMD payload；实际 3D 后端仍基于上游 `tgd3d`/Mesa NVK。 |

驱动之外的配套软件（`SwitchWOAFlasher`、`SwitchWOAFirstBoot`、`osenum` 自动切屏脚本、SwitchCenter 中文化/适配）也是项目工作，但不计入内核驱动归属。

### 基于上游源码深度重构 / 大规模本地扩展

| 组件 | 上游基础 | 本项目做了什么 |
|---|---|---|
| **`tegragpurender` KMD**（WDDM 显示/渲染 miniport） | `ruje0504-2/mesa-switch-woa` 的 GM20B WDDM 基础 | **本项目最核心的深度改造**：OLED ACPI/资源与供电/时钟/PMIC 桥接、WDDM 合规与 TDR、ISR/MPO/Present、60 FPS 桌面、底座 DP/HDMI/热插拔。39.30 的本地 patch 覆盖 13 个文件、约 +2,894/-357 行；最终 pretrace 版本仍在 `AllowNativeBoot` 闸门下运行。**不是从零原创，也不是上游现成可用版本。** |
| **`TegraGpuD3DVk_arm64.dll` / `_arm64ec.dll` UMD** | `ruje0504-2/mesa-switch-woa` 的 `tgd3d`/Mesa NVK 基础 | 由本项目在 Windows ARM64 重新构建并做兼容修复（本地补丁约 3 个文件、+16/-7 行），后续完成 ARM64EC UMD、独立 `libvulkan_nouveau_ec.dll`、ARM64X 分发与 x64 D3D11 验证。GPU/NVK 主体沿用上游，不能称为整套自研 UMD。 |
| **`switchbattery`** | `ruje0504-2/winx`/hayato 的 SwitchBattery 基础，`bm92_dock.h` 源自 L4T/CTCaer | 本项目做了大量本地扩展：1.0.0.18 → 1.0.0.31，包含 dock/DP Alt 状态机、OTG port power、HubOn 重发与门控、PD 退避/恢复、I2C1 角色交接及与 `swbatt` 的分工。**深度定制的本地分支，不是原创电池驱动。** |
| **`swbatt`** | `DanilKhmyrov/windows-switch` 的 `drivers/swbatt` | 本项目本地变体到 v6：I2C1-off 所有权划分、DP rail supply 预置、GPU PMIC bridge、与 `switchbattery` 的电源/PD 分工及大量调试恢复。**深度改造，基础来自上游 GPL 驱动。** |
| **UEFI / DSDT 平台代码**（不是 Windows 驱动） | `DanilKhmyrov/windows-switch`、`imbushuo/NintendoSwitchPkg` 等上游 | 本项目做了大量 OLED/本地板级修改：WDDM 资源/时钟、背光 PWM0、dock/DP HPD、WiFi LDO1/UPHY、最终 clean UEFI 与 **SD3 共享 1.8 V 轨修复**、`AllowNativeBoot` 排查等。属于**基于上游固件的深度修改**，不称从零原创。 |

### 基于上游的本地改版（不属于深度重构或自研）

- **`tegra210i2c`**：从 NS 社区源码 `1.0.0.12` 构建本项目 `1.0.0.14`，改 I2C5 跨驱动 gate 名称并保留旧 gate 回退；基础与 I2C 串行化来自上游。
- **`switchfan`**：上游 `1.0.0.5` 的二进制设备名由 `SwitchBacklight` 改为 `SwitchFanDriver` 以避开 `swbatt` 冲突，重签并提升为本地 `1.0.0.35`；温控算法不是本项目原创。
- **`swhid`**：基于 `DanilKhmyrov/windows-switch`，仅本地加入与 `swbatt` 共享的 I2C5 内核对象锁等少量修改；触控 HID 本体是上游代码。

### 上游 / 社区驱动，本项目主要是使用、适配和验证

以下驱动**不是本项目从零编写**：`switchwifi`（驱动本体来自社区；本项目的贡献是 UEFI 的 SD3/LDO1/PCIe 前置供电修复、WiFi 固件部署、驱动部署与实机验证）、`switchaudio`、`switchbt`、`switchtouch`、`tegra210gpio`、`switchcpu`、`switchpwrbtn`、`switchrtc`、`switchsensor`。其中部分本地版本号高于某一上游快照，只表示打包/版本领先或本地调通，不等于原创；`switchtouch` 最终也不是 OLED 触控主路径（走 `swhid`）。完整的最终版本与状态见 [`STATUS.md`](STATUS.md)。

## 仓库导航

| 路径 | 内容 | 口径 |
|---|---|---|
| [`STATUS.md`](STATUS.md) | 当前功能状态、版本快照、证据入口 | **当前权威** |
| [`flasher/README.md`](flasher/README.md) | 一键刷机 GUI/CLI、首次开机、payload、实机结果 | **当前权威** |
| [`flasher/setup/`](flasher/setup/) | 首次开机脚本/注册表/证书信任/APPX/osenum 源 | 当前源文件 |
| [`notes/`](notes/) | 按日期命名的排查、验证与修复笔记 | 最新日期优先 |
| [`reports/`](reports/) | 12/17–12/18 的 GPU、TDR、dock、部署阶段性报告 | 历史报告 |
| [`docs/`](docs/) | 11 月的早期移植记录、交接和参考材料 | 历史材料 |
| [`DRIVER_SOURCES.md`](DRIVER_SOURCES.md) | 各驱动来源、改造与许可证 | 来源与版本口径 |
| [`patches/`](patches/) | KMD、UMD、UEFI、驱动补丁 | 对应源码的 diff |
| [`src/`](src/) | 已纳入仓库的驱动源码（不是完整上游树） | 源码见 `DRIVER_SOURCES.md` |
| [`scripts/`](scripts/)、[`host-tools/`](host-tools/)、[`tests/`](tests/) | 构建/部署脚本、主机端工具、测试夹具 | 以各目录说明为准 |
| [`LICENSES/`](LICENSES/)、[`NOTICE.md`](NOTICE.md) | 第三方许可证、来源与免责声明 | 法律/归属说明 |

### 推荐阅读顺序

1. [`STATUS.md`](STATUS.md) —— 先确认当前可用什么、什么仍暂缓。
2. [`flasher/README.md`](flasher/README.md) —— 一键刷机用法、已验证路径与边界。
3. [`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md) —— 本轮 GPU/WiFi/XUSB 实机修复的完整证据、哈希与回滚。
4. [`notes/uefi-clean-20261226.md`](notes/uefi-clean-20261226.md) —— 无 Debug clean UEFI 的构建背景（已被 SD3 修复更新）。
5. [`notes/nvcp-20261226.md`](notes/nvcp-20261226.md) —— 原版 NVIDIA 控制面板实验边界。
6. [`DRIVER_SOURCES.md`](DRIVER_SOURCES.md) 与 [`NOTICE.md`](NOTICE.md) —— 源码出处与许可证。

## 当前 UEFI / 一键刷机口径

- 最终 UEFI：bl33 `36851290888B007BB35E04F390DAB40C0A4441D12A5A0F8C9E1FDD831E231BCF` / FD `B61556B1FAC7EF58075C702BCC929164B006C78A90CB6649BD7227ACAE454AEB`。
- 旧 clean 回滚：bl33 `6E8E1BD80891F08EAD05D20444F9B050290C92D5CDD96F98C82B03EC1F9301F3` / FD `C91EAB8BA6D18D0A8DFA855E693A8129E4A9A8402C9A2218068B2786CE81BFFB`。旧 clean 可启动，但存在 SD3 前置未初始化导致的间歇 WiFi/XUSB 失败，不应用于生产刷机。
- `tegragpurender` 的 `AllowNativeBoot` **必须保留**；`WpSupply()` 的 SD3 初始化修复已进入最终 payload UEFI 和 [`patches/uefi-sd3-rail-20261226.patch`](patches/uefi-sd3-rail-20261226.patch)。
- CLI 未给 `--image-index` 时自动探测镜像版本，优先非 Enterprise 的 Pro；精简单版本 ISO 不会再去访问不存在的 index 2。

## 历史材料说明

早期 `docs/`、`reports/`、`notes/` 中出现的旧 KMD（如 `0.1.0.213` trace 构建）、旧 debug UEFI `DF3FAC40…`、早期 clean `6E8E…`、旧驱动版本、旧 WiFi/NVCP/调光结论，均为当时的开发快照。它们保留用于溯源与失败路径记录；当前版本和验证状态只看 `STATUS.md`、`flasher/README.md` 与本轮修复 note。

## 来源、致谢与许可证

- **没有 L4T 和骁龙 845 WoA 这些前人与社区铺的路，就没有现在能在 Switch 上启动的 Switch WoA。** 从引导链、ACPI/设备枚举、时钟与供电、显示/PMIC/输入驱动，到 WDDM/Windows on ARM 的调试经验，本项目大量受益于这些公开成果。相关线索见 `docs/参考_Snapdragon_WoA驱动要点.txt` 与 `notes/controller-l4t.md`。
- L4T / Switchroot / CTCaer 与 hekate 社区提供了 Linux for Tegra、L4T 内核及引导/硬件参考；骁龙 845 WoA 项目（如 `MahanYTT/s23-windows-11`、`WOA-Project/windows_silicon_qcom_napali`）提供了在非标准 ARM 硬件上移植 Windows 的先行实践与驱动参考。感谢所有早期的移植者、逆向分析者和测试者。
- GPU 驱动栈的基础来自 [`ruje0504-2/mesa-switch-woa`](https://github.com/ruje0504-2/mesa-switch-woa)，本项目完成 OLED bring-up、KMD 改造、UMD ARM64/ARM64EC 适配与底座/面板集成；其他上游来源见 `NOTICE.md`。
- 驱动源码许可证以各文件 SPDX/版权头及 `LICENSES/` 为准。本项目文档的许可证仍待维护者确认（建议 MIT 或 CC-BY-4.0）。
- 本项目是硬件 bring-up 实验，按“现状”提供；刷机、驱动替换、注册表或 UEFI 修改风险由操作者自行承担。
