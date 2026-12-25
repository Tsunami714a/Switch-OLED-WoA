# 无 Debug UEFI 构建记录 — 2026-12-26

> **后续更新**：clean `6E8E…` 已在实机多次启动；随后发现其 `WpSupply()` 只检查、不初始化共享 SD3 1.8 V 轨，造成 WiFi/XUSB 间歇失败。最终修复与实机验收见 [`uefi-sd3-rail-20261226.md`](uefi-sd3-rail-20261226.md)。刷机 payload 已改为 `36851290…`。

## 结论

已从当前最新源码构建 **无调试输出、无调试路径/时间戳、RELEASE** 的 UEFI；构建成功、包体与 payload 校验通过，**尚未在实机重启验证**。

| 项 | 值 |
|---|---|
| 构建树 | `/home/builder/edk2xx`（保持 20 字符路径） |
| 源码 | 2026-12-22 最新（ACPI SWOA + U14 + backlight PWM0 修复等） |
| 构建 | EDK2 stable202102 / GCC 11.4 / `AARCH64 RELEASE GCC5` / `-D CLEAN_BOOT`，并加 `GENFW_FLAGS = -z` |
| 构建结果 | `Done`，RC=0，耗时 10:19 |
| FD | `F:\switch-woa\build\uefi-u14\TEGRA210_EFI-clean-20261226.fd`，917,504 B，SHA256 `C91EAB8BA6D18D0A8DFA855E693A8129E4A9A8402C9A2218068B2786CE81BFFB` |
| bl33 | `F:\switch-woa\build\uefi-u14\bl33-clean-20261226.bin`，923,568 B（6064 B 现有 `WPSHIM01` 头 + FD），SHA256 `6E8E1BD80891F08EAD05D20444F9B050290C92D5CDD96F98C82B03EC1F9301F3` |
| 验证 | offset 6064 处 payload 与 FD 逐字节一致；WPSHIM 头与现有工作版一致 |
| Switch SD | `D:\wp11\bl33-clean-20261226.bin`（未覆盖正在使用的 `D:\wp11\bl33.bin`） |

## 去掉的调试内容

1. **EarlyMark 进度方块**（`Include/Device/EarlyMark.h`）：`CLEAN_BOOT` 下函数直接返回，不再写 framebuffer；`Switch.c` 里对 0xDFB80000 的调试状态清零也跳过。
2. **SdMmc 诊断方块**（`Drivers/SdMmcDxe/SdMmc.c` 的 `SdDiag`）：`CLEAN_BOOT` 下不绘制（成功/失败方块都不画）。
3. **串口 Debug**：`DebugLib` 改为 `BaseDebugLibNull`；`SerialPortLib` 改为 `BaseSerialPortLibNull`；`PcdDebugPropertyMask`、`PcdDebugPrintErrorLevel`、`PcdReportStatusCodePropertyMask` 全部设为 0。
4. **调试信息/路径**：所有模块通过 `GenFw -z` 生成，清空 PE Debug Data（CodeView 路径）和时间戳；构建出的 `SimpleFbDxe.efi` / `DxeCore.efi` 中 `/home/builder/edk2xx` 字符串为 0 次。模块大小不变（仍为 16384 / 241664 B）。
5. 仍为 RELEASE 构建（无 DEBUG/ASSERT 字符串）。

## 修改文件（VM 内）

- `NintendoSwitchPkg/Include/Device/EarlyMark.h`
- `NintendoSwitchPkg/Drivers/SdMmcDxe/SdMmc.c`
- `NintendoSwitchPkg/Library/NintendoSwitchPlatformLib/Switch.c`
- `NintendoSwitchPkg/NintendoSwitch.dsc`
- 备份：`/home/builder/clean-backup/`

## 尚未验证 / 回滚

- **未重启实机验证**；当前 Switch 运行的仍是旧 UEFI（`D:\wp11\bl33.bin` = `DF3FAC40ED9B63EDDF308073CD0B37D746F2ED4BD44091329A1EEB1A2F56B3B2`）。
- 测试方法：备份 `D:\wp11\bl33.bin` 后，把 `D:\wp11\bl33-clean-20261226.bin` 复制为 `D:\wp11\bl33.bin`，重启 Switch；失败则把备份覆盖回去（或直接用旧版）。
- 一键刷机工具的 payload 已使用此 clean bl33（见 `build/flasher/payload/boot/wp11/bl33.bin`，哈希 `6E8E1BD8…`）。
- 建议先实机验证 clean UEFI 开机正常，再用刷机工具刷写新卡。
