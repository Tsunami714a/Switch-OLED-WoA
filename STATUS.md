# 状态快照 — 2026-12-26

> 当前状态以本文件为准；历史排查过程、旧版本数字与失败路径保留在 [`notes/`](notes/) 中。  
> 最近更新：底座 USB、直插 OTG、1080p 冷启动、Joy-Con 手柄滑轨已按用户确认解决；底座视频实时热插拔已完成；一键刷机工具最终版已由用户确认完成全新刷机，GPU Code 43 与 WiFi/XUSB 间歇失败均已修复并固化进 payload；首个公开版本 `v0.1.0` 已发布。

## 0. 一句话

- **掌机模式**：开机进桌面、GPU/TDR、60 FPS、电池/充电、触摸、音频、WiFi/蓝牙、Joy-Con 滑轨、风扇温控、SwitchCenter 中文面板均为可用状态。
- **底座模式**：HDMI 1920×1080@60、底座 USB（hub/键鼠/U盘）、直插 OTG、1080p 冷启动、视频实时热插拔/自动切屏均已解决（USB/OTG/冷启动按用户确认）。
- **收尾工作**：一键刷机工具（含 SD3 修复的 clean UEFI + 驱动 + 脚本 + 面板）已实机验收驱动/GPU/WiFi/XUSB；用户已用最终版完成全新刷机，`v0.1.0` 公开。公开发布包不含 Microsoft Windows ISO，需自备镜像。
- **暂缓/已知**：亮度调光（UEFI PWM0 修复已进最终 clean UEFI，未验证）、I2C5、电源键、RTC、传感器、Extend 双屏、新 HDMI 显示器整屏蓝（独立问题）；原版经典 NVCP 的完整功能已判定不可行，只有未实现的有限用户态兼容桥研究方向。

## 0.1 功能状态

| 功能 | 状态 | 说明 / 证据 |
|---|---|---|
| 掌机开机 / 桌面 / GPU / TDR / 60 FPS | ✅ 可用 | KMD 39.30/v232 + ARM64 UMD；TDR 稳定；60 FPS |
| 电池图标 / 充电 / 息屏 | ✅ 可用 | switchbattery 1.0.0.31 + swbatt v6；图标/充电实时 |
| 风扇温控 / 面板调速 | ✅ 可用 | `switchfan` Running；`OpenSensorStatus=0`；43℃/Duty 55；面板调速用户确认可用 |
| 触摸 / 音频 / WiFi / 蓝牙 / 按键 | ✅ 可用 | 驱动已装；一键首次开后 WiFi 间歇无网卡的问题已由 UEFI SD3 1.8 V 前置修复，实机复测 WiFi/SSH 与 XUSB 同时恢复 |
| 手柄滑轨 / Joy-Con | ✅ 已解决 | `swrail 0.7.0`（合并 SwitchJOY 0.6.0，保留 swrail/swrailsvc 身份）；Joy-Con 热插拔用户确认；面板显示电量/连接状态；见 [`notes/swrail-merge-20261222.md`](notes/swrail-merge-20261222.md) |
| 底座 HDMI 视频 | ✅ 已解决 | 1920×1080@60Hz 用户目视确认；KMD 39.30 + ARM64 UMD |
| 底座视频实时热插拔 / 自动切屏 | ✅ 已解决 | 常驻 `run_auto_dock.ps1`；首次 2.93 s、重插恢复 4.41 s、拔出回内屏 5.33 s；显示器休眠用 Online/Connected 兜底；见 [`notes/realtime-autodock-20261225.md`](notes/realtime-autodock-20261225.md) |
| 底座 USB（hub / 键鼠 / U盘） | ✅ 按用户确认可用 | 已解决；用户确认（见 [`notes/progress-report-20261222.md`](notes/progress-report-20261222.md)）；历史排查见 `notes/dock-usb-*.md` |
| 直插 USB-C OTG（U盘） | ✅ 按用户确认可用 | 已解决；用户确认（同上） |
| 1080p 冷启动 | ✅ 按用户确认可用 | 底座带 HDMI 冷启动出图正常（用户确认） |
| SwitchCenter 控制面板 | ✅ 可用 | 0.19.0 中文；已移除“驱动”父级页；登录自启、桌面快捷方式、单实例唤醒、风扇调节均验证；最终实机验证版本 DLL `AAFAD6F4…` |
| ARM64EC（x64 D3D11） | ✅ 可用 | ARM64X 转发器 + ARM64EC UMD；37 PASS；见 [`notes/arm64ec-umd-20261226.md`](notes/arm64ec-umd-20261226.md) |
| 无 Debug UEFI + SD3 修复 | ✅ 实机通过 | FD `B61556B1…` / bl33 `36851290…`；在原 clean `6E8E…` 上仅改 `WpSupply()`：需要时初始化并回读 SD3 1.8 V/normal；修复 WiFi 与 XUSB；见 [`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md) |
| 一键刷机工具 | ✅ 实机验证，`v0.1.0` 已发布 | 用户确认最终版全新刷机；真实 Switch 已验收驱动、GPU、WiFi、XUSB；payload 含 SD3 修复 UEFI、AllowNativeBoot、WiFi 固件、swbatt v6、firstboot-wait、完整 UMD；VHD 完整 WIM apply 通过；见 `flasher/README.md` |
| 亮度调光 | ⏸ 暂缓 | 面板滑块可调但物理不调光；根因：旧 UEFI 未做背光 PWM0 路由；clean UEFI 已含 `BacklightPwmStart()`，未实机验证 |
| I2C5、电源键、RTC、传感器 | ⏸ 暂缓 | 12/25 决定先放放；I2C5 仍 1.0.0.8，电源键 FAILED_START，RTC 首读失败，ALS/IMU 无数据 |
| 新 HDMI 显示器整屏蓝 | ⏸ 独立遗留 | 换 720p/1080p 仍蓝；OS 截图正常；属显示器/EDID/线材/口独立问题 |
| Extend 双屏 | ❌ 不支持 | 单 source，仅推荐外接单屏 |
| 经典 NVIDIA 控制面板 | ❌ 原版完整功能不可行 | 依赖真实 NVIDIA 显示驱动/私有 COM/NVAPI 栈；用户态兼容桥只具备有限识别/映射的研究价值且未实现；见 [`notes/nvcp-20261226.md`](notes/nvcp-20261226.md) |

## 0.2 当前版本快照

| 组件 | 版本 / 标识 | 备注 |
|---|---|---|
| KMD `tegragpurender` | 39.30 pretrace、`0.1.0.227`（`13EDD4DC…`） | 2026-12-26 实机验收的最终 payload 版本；`HardwareStatus=0`、实测 729,600 kHz；早期开发机 trace `0.1.0.213`（`AA6ABA7D…`）见 `DRIVER_SOURCES.md` |
| UMD | ARM64X 转发器 `C28D14FA…` + ARM64 `56143129…` / ARM64EC `2455B002…` | DWM 用 ARM64；x64 用 ARM64EC；另带 `libvulkan_nouveau.dll` 与 `_ec` ICD |
| `swrail` / `swrailsvc` | 0.7.0.0 | 合并 SwitchJOY 0.6.0；Joy-Con 热插拔确认 |
| `switchbattery` | 1.0.0.31 测试版 | + swbatt v6 |
| `switchfan` | 1.0.0.35 | 温控正常；面板调速可用 |
| I2C1 / I2C2 | 1.0.0.14 | I2C5 暂缓，仍 1.0.0.8 |
| SwitchCenter | 0.19.0（`AAFAD6F4…`） | 中文、自启、快捷方式、单实例；已内置进刷机 payload |
| 历史开发 UEFI | `DF3FAC40…`（旧 debug，带调试输出） | 12/22 及更早使用；已被 clean UEFI 取代，不再是当前或生产口径 |
| clean UEFI + SD3 修复 | bl33 `36851290…` / FD `B61556B1…` | 已进刷机 payload；实机通过 WiFi/SSH/XUSB；旧 clean `6E8E…` 与 `C91EAB8B…` 保留回滚 |
| 一键刷机工具 | `F:\switch-woa\build\flasher\` | payload 含 SD3 修复 UEFI、用户 ISO、驱动、EC、osenum、SwitchCenter；Flasher CLI 自动探测镜像索引 |

## 1. 证据与详细记录

- 实时热插拔：[`notes/realtime-autodock-20261225.md`](notes/realtime-autodock-20261225.md)
- 底座 HDMI 热插拔历史：[`notes/dock-hdmi-hotplug-20261220.md`](notes/dock-hdmi-hotplug-20261220.md)
- 底座 USB 历史：[`notes/dock-usb-audit-20261219.md`](notes/dock-usb-audit-20261219.md)、[`notes/dock-usb-20261219.md`](notes/dock-usb-20261219.md)、[`notes/dock-usb-findings.md`](notes/dock-usb-findings.md)
- Joy-Con 滑轨：[`notes/swrail-merge-20261222.md`](notes/swrail-merge-20261222.md)
- 适配/驱动/面板：[`notes/adapt-swoa-20261222.md`](notes/adapt-swoa-20261222.md)
- 进度报告：[`notes/progress-report-20261222.md`](notes/progress-report-20261222.md)
- ARM64EC：[`notes/arm64ec-umd-20261226.md`](notes/arm64ec-umd-20261226.md)、[`tests/ec-suite/README.md`](tests/ec-suite/README.md)
- clean UEFI：[`notes/uefi-clean-20261226.md`](notes/uefi-clean-20261226.md)
- SD3 共享轨修复与实机闭环：[`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md)
- NVCP 实验：[`notes/nvcp-20261226.md`](notes/nvcp-20261226.md)

> 2026-12-19 的旧状态快照（风扇 100%、Joy-Con 未部署、底座 USB/OTG 未通、热插拔仅在脚本窗口内等）已被上述 12/22–12/26 的结果覆盖，历史细节保留在对应 notes 中。
