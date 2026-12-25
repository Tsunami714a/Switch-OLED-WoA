# notes 阅读指南

这里是按日期保留的排查与验证笔记。**文件名日期越新越接近当前口径**；当前功能/版本以根目录 [`STATUS.md`](../STATUS.md) 为准。早期笔记中的“当前版本、待验证、不可行”等表述是当日快照，不是今天的结论。

## 建议先读（当前闭环）

| 主题 | 笔记 | 口径 |
|---|---|---|
| GPU/WiFi/XUSB 最终修复 | [`uefi-sd3-rail-20261226.md`](uefi-sd3-rail-20261226.md) | **最终实机证据**：GPU 启动许可、SD3 1.8 V 前置、哈希与回滚 |
| ARM64EC / D3D11 x64 | [`arm64ec-umd-20261226.md`](arm64ec-umd-20261226.md) | 已进最终 payload；实现与测试记录 |
| 底座 USB hub / 直插 USB-C OTG | [`progress-report-20261222.md`](progress-report-20261222.md) | **均已按用户实机确认可用**；旧 `dock-usb-*` 等只是历史排查 |
| 底座实时热插拔 | [`realtime-autodock-20261225.md`](realtime-autodock-20261225.md) | 当前 osenum watcher、延迟数据 |
| 无 Debug UEFI 背景 | [`uefi-clean-20261226.md`](uefi-clean-20261226.md) | 已是历史前身：被 SD3 修复版取代，保留用于构建溯源 |
| 原版 NVCP 实验 | [`nvcp-20261226.md`](nvcp-20261226.md) | 原版完整功能不可行；有限用户态兼容桥仅研究方向、未实现 |
| 12/22 驱动/面板适配 | [`progress-report-20261222.md`](progress-report-20261222.md) | 12/22–12/25 开发基线；不代表 12/26 最终 payload |
| Joy-Con 滑轨 | [`swrail-merge-20261222.md`](swrail-merge-20261222.md) | 合并与热插拔记录 |
| 12/19 交接 | [`HANDOFF-20261219.md`](HANDOFF-20261219.md) | **历史草稿**：旧 UEFI、旧 KMD、旧路径，仅作追溯 |

## 历史专题

- **UEFI/Dock 排查**：`uefi-u14-*`、`uefi-garble-*`、`uefi-build-*`、`os-enum-audit-*`、`os-display-*`、`dock-*`。这些多为 12/17–12/22 的失败路径或阶段结论，已被后续 clean UEFI、SD3 修复、底座 USB hub/OTG 用户验收与实时热插拔结果覆盖；相关“未枚举/未通/待验证”仅作历史记录。
- **驱动适配**：`acpi-swoa-*`、`adapt-swoa-*`、`driver-gap-*`、`fix-*`、`tgd3d-*`、`controller-*`、`HANDOFF-*`。版本号与构建哈希在当日有效；最终版本见 `STATUS.md` 与 `DRIVER_SOURCES.md`。
- **最新功能状态与限制**：始终回到 [`STATUS.md`](../STATUS.md) 与 [`flasher/README.md`](../flasher/README.md)，不要从历史 note 推断当前能力。
