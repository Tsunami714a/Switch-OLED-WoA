# UEFI 内屏卡死根因：构建路径长度（2026-12-19）

> **状态更正（2026-12-26 复核）**：文中“U14 没有解决底座 hub 枚举”是 2026-12-19 当时结果；后续底座 USB hub（键鼠/U盘）与直插 USB-C OTG 均已按用户实机确认可用。当前以 [`STATUS.md`](../STATUS.md) 为准。

## 结论

UEFI 内屏“花屏/卡死”不是 U14、不是 GCC 版本、也不是 DSDT/显示代码的问题，而是**构建 WORKSPACE 路径长度不同**导致镜像内嵌路径字符串变长、模块体积和 FV 布局变化：

- v4 可用版本构建于 `/root/uefi-work/edk2`（20 字符）；
- 本地 QEMU Ubuntu 22.04 的构建树是 `/home/builder/build/edk2`（24 字符）；
- 内嵌 debug 路径字符串变长后，`DxeCore` 由 294,936 B 增至 299,032 B（+4 KiB），`SEC/PrePi` 由 35,744 B 增至 35,840 B（+96 B），解压后的 FVMAIN 由 4,452,936 B 增至 4,457,032 B；
- 结果 UEFI 在 `SimpleFbDxe`（EarlyMark stage 7）之前就卡住。

## 现象

- 卡死时内屏显示 5 个绿色方块，对应 `EarlyMark` 的 stage 6/2/3/4/5；没有 stage 7（`SimpleFbDxe`）。
- 背景白色乱码不是 UEFI 控制台文字，而是 UEFI 尚未覆盖的 Hekate 旧 framebuffer 内容。
- 旧 v4（`023E1015…`）从 SD 经 Hekate 启动时，绿块逐步到 8 个后进入 Windows。
- 去掉 U14 的普通构建（`/home/builder/build/edk2`，bl33 `B41A153C…`）仍然同样卡死，说明与 U14 无关。

## 修复与验证

- 把 VM 中的构建树改名为 20 字符路径：`/home/builder/build/edk2` → `/home/builder/edk2xx`；
- 在 `/home/builder/edk2xx` 用 GCC 11.4、DEBUG 重新构建（build path 长度与 v4 相同）；
- 路径对齐 no-U14：
  - FD `TEGRA210_EFI-pathmatch-debug.fd` SHA-256 `DA024090C8B70DE851BD20059B32BA9051DB57B0A16BBEC4BF0FF9396B23F3AF`
  - bl33 `B336E9CE03DB8169BFCB757E34E1866BFD9F3474B3FBB1B9E68B6CA490838116`
  - 用户实测：可正常开机进入 Windows。
- 路径对齐 U14：
  - FD `TEGRA210_EFI-pathmatch-u14-debug.fd` SHA-256 `33B8ED366B9C92CC0DDFBC1C807516876C5EF84FCD94CA8B7890B5780B123FBF`
  - bl33 `bl33-pathmatch-u14-debug.bin` SHA-256 `D7BF6FF974168B4204D6ABCAD80142E9A85ADFCF86A34F0F56E925D7634B2A4C`
  - 用户实测：内屏正常开机。
- 路径对齐构建的 `DxeCore` 294,936 B、`SEC/PrePi` 35,744 B、其余 53 个模块大小与 v4 相同；`.text/.data` 仅差内嵌路径字符串，`.reloc` 相同。

## 当前 SD 卡

- `G:\wp11\bl33.bin` = 路径对齐 U14 DEBUG，`D7BF6FF9…`。
- 备份：`bl33-pathmatch-debug.bin`（`B336E9CE…`）、`bl33-v4-control.bin` / `bl33-v4.bin`（`648AF1FD…`）、其它 U14 及旧版本仍在 `G:\wp11\bl33*.bin`。

## 后续构建注意

- 重建 UEFI 时 WORKSPACE 路径必须保持与 v4 相同的 20 字符长度（例如 `/home/builder/edk2xx`）；路径内容可以不同。
- 工具链为 GCC 11.4（`aarch64-linux-gnu-`），DEBUG；不要用导致 DxeCore/FV 重新跨页的长路径。
- 若将来需要把构建树放回 `/home/builder/build/edk2`，需同时处理路径长度问题，否则会重新出现早期卡死。

## 与底座 USB 的关系

- U14 的 `XuPads` 修改在路径对齐版本中已实际运行，但底座 hub 仍停在根端口 5 `VID_0000&PID_0002` Problem 43；U14 本身没有解决 hub 枚举。详见 `notes/dock-usb-20261219.md`。
