# Switch OLED WoA

Nintendo Switch OLED（Tegra X1+ / T210B01，Aula）运行 **Windows 11 ARM64** 的整机驱动移植、实机验证记录与一键刷机工具。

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
- 一键刷机工具：实机验收了驱动、GPU、WiFi、XUSB；最终 payload 已同步同一组合，**尚未再用一张空卡从零完整刷写复测**。

### 2026-12-26 两个关键修复

1. **GPU Code 43**：实际 payload KMD 仍带 native start gate；旧脚本却删除了 `AllowNativeBoot`，导致 `BootPermitStatus=0xC0000034 → StartGateStatus=0xC00000A3`。脚本已恢复创建该许可键，实机 GPU 正常。
2. **WiFi 间歇无网卡 + XUSB 失败**：失败启动时 PMIC SD3 读回 `0x28`（约 1.1 V）而非 `0x60`（1.8 V），`WpSupply()` 在 LDO1/PCIe 上电前退出。UEFI 现在需要时显式设 SD3 1.8 V / normal mode 并回读验证；实机 WiFi、SSH、xHCI 同时恢复。见 [`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md)。

### 已知限制与暂缓

- 亮度物理调光、I2C5、电源键、RTC、传感器：暂缓。
- Extend 双屏：单 source，不支持。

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
