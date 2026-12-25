# 状态快照 — 2026-12-26

> 当前状态以本文件为准；历史排查过程、旧版本数字与失败路径保留在 [`notes/`](notes/) 中。  
> 最近更新：底座 USB、直插 OTG、1080p 冷启动、Joy-Con 手柄滑轨已按用户确认解决；底座视频实时热插拔已完成；一键刷机工具已内置 clean UEFI、全部驱动、osenum 底座脚本、SwitchCenter 面板并做了 VHD 刷写验证（真实整卡首次开机仍待验收）。

## 0. 一句话

- **掌机模式**：开机进桌面、GPU/TDR、60 FPS、电池/充电、触摸、音频、WiFi/蓝牙、Joy-Con 滑轨、风扇温控、SwitchCenter 中文面板均为可用状态。
- **底座模式**：HDMI 1920×1080@60、底座 USB（hub/键鼠/U盘）、直插 OTG、1080p 冷启动、视频实时热插拔/自动切屏均已解决（USB/OTG/冷启动按用户确认）。
- **收尾工作**：一键刷机工具（clean UEFI + 驱动 + 脚本 + 面板 + 用户 ISO）已构建并完成 VHD 冒烟；clean UEFI 与整卡首次开机/自动部署尚未实机验收。
- **暂缓/已知**：亮度调光（UEFI PWM0 修复已进 clean UEFI，未验证）、I2C5、电源键、RTC、传感器、Extend 双屏、新 HDMI 显示器整屏蓝（独立问题）；经典 NVCP 已判定不可行。

## 0.1 功能状态

| 功能 | 状态 | 说明 / 证据 |
|---|---|---|
| 掌机开机 / 桌面 / GPU / TDR / 60 FPS | ✅ 可用 | KMD 39.30/v232 + ARM64 UMD；TDR 稳定；60 FPS |
| 电池图标 / 充电 / 息屏 | ✅ 可用 | switchbattery 1.0.0.31 + swbatt v6；图标/充电实时 |
| 风扇温控 / 面板调速 | ✅ 可用 | `switchfan` Running；`OpenSensorStatus=0`；43℃/Duty 55；面板调速用户确认可用 |
| 触摸 / 音频 / WiFi / 蓝牙 / 按键 | ✅ 可用 | 驱动已装；日常使用正常 |
| 手柄滑轨 / Joy-Con | ✅ 已解决 | `swrail 0.7.0`（合并 SwitchJOY 0.6.0，保留 swrail/swrailsvc 身份）；Joy-Con 热插拔用户确认；面板显示电量/连接状态；见 [`notes/swrail-merge-20261222.md`](notes/swrail-merge-20261222.md) |
| 底座 HDMI 视频 | ✅ 已解决 | 1920×1080@60Hz 用户目视确认；KMD 39.30 + ARM64 UMD |
| 底座视频实时热插拔 / 自动切屏 | ✅ 已解决 | 常驻 `run_auto_dock.ps1`；首次 2.93 s、重插恢复 4.41 s、拔出回内屏 5.33 s；显示器休眠用 Online/Connected 兜底；见 [`notes/realtime-autodock-20261226.md`](notes/realtime-autodock-20261226.md) |
| 底座 USB（hub / 键鼠 / U盘） | ✅ 按用户确认可用 | 已解决；用户确认（见 [`notes/progress-report-20261222.md`](notes/progress-report-20261222.md)）；历史排查见 `notes/dock-usb-*.md` |
| 直插 USB-C OTG（U盘） | ✅ 按用户确认可用 | 已解决；用户确认（同上） |
| 1080p 冷启动 | ✅ 按用户确认可用 | 底座带 HDMI 冷启动出图正常（用户确认） |
| SwitchCenter 控制面板 | ✅ 可用 | 0.19.0 中文；已移除“驱动”父级页；登录自启、桌面快捷方式、单实例唤醒、风扇调节均验证；当前工作机最新 DLL `AAFAD6F4…` |
| ARM64EC（x64 D3D11） | ✅ 可用 | ARM64X 转发器 + ARM64EC UMD；37 PASS；见 [`notes/arm64ec-umd-20261226.md`](notes/arm64ec-umd-20261226.md) |
| 无 Debug UEFI | ✅ 已构建，待实机重启验证 | FD `C91EAB8B…` / bl33 `6E8E1BD8…`；RELEASE + CLEAN_BOOT + GenFw -z；见 [`notes/uefi-clean-20261226.md`](notes/uefi-clean-20261226.md) |
| 一键刷机工具 | ✅ VHD 验证，待整卡首次开机验收 | 仅显示内存卡；全新/现有分区；ISO/WIM/ESD；clean UEFI + 驱动 + EC + osenum + SwitchCenter；VHD 完整 WIM apply 通过；见 `build/flasher/README.md` |
| 亮度调光 | ⏸ 暂缓 | 面板滑块可调但物理不调光；根因：旧 UEFI 未做背光 PWM0 路由；clean UEFI 已含 `BacklightPwmStart()`，未实机验证 |
| I2C5、电源键、RTC、传感器 | ⏸ 暂缓 | 12/25 决定先放放；I2C5 仍 1.0.0.8，电源键 FAILED_START，RTC 首读失败，ALS/IMU 无数据 |
| 新 HDMI 显示器整屏蓝 | ⏸ 独立遗留 | 换 720p/1080p 仍蓝；OS 截图正常；属显示器/EDID/线材/口独立问题 |
| Extend 双屏 | ❌ 不支持 | 单 source，仅推荐外接单屏 |
| 经典 NVIDIA 控制面板 | ❌ 不可行 | 需要真实 NVIDIA 显示驱动/COM/NVAPI 栈；见 [`notes/nvcp-20261226.md`](notes/nvcp-20261226.md) |

## 0.2 当前版本快照

| 组件 | 版本 / 标识 | 备注 |
|---|---|---|
| KMD `tegragpurender` | 39.30 / v232、0.1.0.213 | 当前运行；`HardwareStatus=0` |
| UMD | ARM64X 转发器 + ARM64/ARM64EC payload | DWM 用 ARM64；x64 用 ARM64EC |
| `swrail` / `swrailsvc` | 0.7.0.0 | 合并 SwitchJOY 0.6.0；Joy-Con 热插拔确认 |
| `switchbattery` | 1.0.0.31 测试版 | + swbatt v6 |
| `switchfan` | 1.0.0.35 | 温控正常；面板调速可用 |
| I2C1 / I2C2 | 1.0.0.14 | I2C5 暂缓，仍 1.0.0.8 |
| SwitchCenter | 0.19.0（`AAFAD6F4…`） | 中文、自启、快捷方式、单实例；已内置进刷机 payload |
| UEFI（当前工作机） | `DF3FAC40…`（旧 UEFI，带调试输出/背光 PWM0 修复） | 活动 bl33 未替换；clean bl33 在 Switch `D:\wp11\bl33-clean-20261226.bin` |
| clean UEFI | `6E8E1BD8…`（FD `C91EAB8B…`） | 已进刷机 payload；未实机重启验证 |
| 一键刷机工具 | `F:\switch-woa\build\flasher\` | payload 含 clean UEFI、用户 ISO、驱动、EC、osenum、SwitchCenter |

## 1. 证据与详细记录

- 实时热插拔：[`notes/realtime-autodock-20261225.md`](notes/realtime-autodock-20261225.md)
- 底座 HDMI 热插拔历史：[`notes/dock-hdmi-hotplug-20261220.md`](notes/dock-hdmi-hotplug-20261220.md)
- 底座 USB 历史：[`notes/dock-usb-audit-20261219.md`](notes/dock-usb-audit-20261219.md)、[`notes/dock-usb-20261219.md`](notes/dock-usb-20261219.md)、[`notes/dock-usb-findings.md`](notes/dock-usb-findings.md)
- Joy-Con 滑轨：[`notes/swrail-merge-20261222.md`](notes/swrail-merge-20261222.md)
- 适配/驱动/面板：[`notes/adapt-swoa-20261222.md`](notes/adapt-swoa-20261222.md)
- 进度报告：[`notes/progress-report-20261222.md`](notes/progress-report-20261222.md)
- ARM64EC：[`notes/arm64ec-umd-20261226.md`](notes/arm64ec-umd-20261226.md)、[`tests/ec-suite/README.md`](tests/ec-suite/README.md)
- clean UEFI：[`notes/uefi-clean-20261226.md`](notes/uefi-clean-20261226.md)
- NVCP 实验：[`notes/nvcp-20261226.md`](notes/nvcp-20261226.md)

> 2026-12-19 的旧状态快照（风扇 100%、Joy-Con 未部署、底座 USB/OTG 未通、热插拔仅在脚本窗口内等）已被上述 12/22–12/26 的结果覆盖，历史细节保留在对应 notes 中。
