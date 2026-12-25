# 来源与许可证说明（NOTICE）

本仓库是 Nintendo Switch OLED（Aula / Tegra X1+）Windows 11 ARM64 移植工作的**整理记录与补丁集**，不是完整操作系统镜像或完整上游仓库。

## 上游项目

| 项目 | 用途 | 来源/版本 |
|---|---|---|
| `mesa-switch-woa` | Mesa / Tegra X1 WDDM KMD（本仓库 `src/mesa-switch-woa` 与 `patches/dock-kmd-build39.30.patch` 的基础） | `https://github.com/ruje0504-2/mesa-switch-woa`，本地分支 `build25-dock`；上游 `main` 无 dock 代码 |
| `winx` | 上游参考：`SwitchBattery/bm92_dock.h`（底座协议）、`SwitchFan/dp_rail.h`、UEFI `DockHpd`/`GpuDockWindowsResources` | `https://github.com/ruje0504-2/winx`，commit `c029710` / `11f0045`；**无 KMD dock 实现** |
| `windows-switch` | UEFI、XUSB/USB、`usb-win11only.patch`、`swbatt`/`swhid` 基础 | `https://github.com/DanilKhmyrov/windows-switch`，本地分支 `main`；其 README 将 dock 列为待测 |
| `Windows-for-Switch-Drivers` / `drv-up1205` | HDH-001 `TegraXusb` + `switchbattery` port power 参考 | `https://github.com/ruje0504-2/Windows-for-Switch-Drivers`（`drv-up1205`，`switchbattery 1.0.0.7`） |
| `stdvga-win-for-qemu` | WDDM `RecommendFunctionalVidPn` / HPD 后推荐 functional VidPn 的参考实现 | `aliyun/stdvga-win-for-qemu`（仅作语义参考，未直接拷贝代码） |
| Microsoft WDK | `d3dkmddi.h`、KMDF/SPB/Battery 头文件与库（构建依赖，不随本仓库分发） | Windows Kits 10.0.26100 / KMDF 1.15 |

## 特别鸣谢

- **L4T / Linux for Tegra、Switchroot、CTCaer 与 hekate 社区**：为 Switch 上的引导、时钟/供电/PMIC、显示、输入与外设驱动提供了基础实现和实机验证路径。没有这些开源工作，本项目无法把 Windows on ARM 在这台设备上真正带起来。
- **骁龙 845 WoA 社区**：`MahanYTT/s23-windows-11`、`WOA-Project/windows_silicon_qcom_napali` 等先行项目在非标准 ARM 硬件上摸索 ACPI、设备枚举、固件与 Windows 驱动适配，为本项目提供了关键参考。没有 L4T 与骁龙 845 WoA 这些前人和社区的工作，就没有现在能启动的 Switch WoA。
- 特别感谢 **ruje0504-2**（[mesa-switch-woa](https://github.com/ruje0504-2/mesa-switch-woa) 的作者）开放 GM20B WDDM KMD、`tgd3d` 与 Mesa NVK。上游提供了起点与部分底层基础；当时拿到的 GPU 部分只是一个有基础但远不完善的雏形；**整套 GPU 驱动栈的 OLED bring-up 和深度改造由本项目主导完成**：GPU 的 ACPI/资源、供电/时钟/PMIC 桥接、WDDM 合规、TDR、KMD 39.30 高度重构、UMD ARM64 重新构建与关键兼容修复、60 FPS 桌面与底座显示等。

## 许可证

- **Mesa 部分**（KMD 源码及 diff 的基础）按 Mesa 的 MIT 许可证；`tegra-x1-wddm/LICENSE.md` 同时说明驱动 core/WDDM 按每文件 SPDX，T214 power 与 KMDF probe 为 GPL-2.0-only，KMDF shim/SwitchFan 为 GPL-2.0。
- **`winx`**（`switchbattery`/`bm92_dock.h` 基础）与 **`windows-switch`**（`swbatt`/`swhid` 基础）为 **GPL-2.0**；`bm92_dock.h` 为 **GPL-2.0-or-later**（源自 CTCaer `bm92txx.c` / Switchroot）。许可证全文见 `LICENSES/`。
- **本仓库已包含对应驱动源码**（`src/`）和许可证文本（`LICENSES/`），以满足 GPL 源码分发要求；各文件版权/许可证以文件内 SPDX/版权头和上游仓库为准。逐项来源见 `DRIVER_SOURCES.md`。
- **本仓库的文档、排查笔记、报告**（`docs/`、`notes/`、`reports/`、`README.md`、`STATUS.md` 等）的许可证**待定**；发布前请维护者确认（建议与上游兼容的 MIT 或 CC-BY-4.0）。
- 本仓库**不包含** WDK、固件、密钥、证书或任何第三方二进制。

## 参考与协作

- 底座根因分析由两份独立只读审计完成并与维护者交叉核对：
  - `dock-usb`：`notes/dock-usb-findings.md`
  - `dock-display`：`notes/dock-display-findings.md`
  - 汇总/审查报告：`notes/dock-status-20261217.md`
- 历史技术文档与报告保留原始表述；其中部分结论已被后续工作修正或推翻，请以 `STATUS.md` 和 `notes/` 的最新 findings 为准。

## 免责声明

本项目是硬件 bring-up 实验，包含未验证、失败和历史路径；按“现状”提供，不保证可启动、不保证稳定、不保证不损坏设备。操作者需自行承担刷机、驱动替换、注册表修改和硬件风险。
