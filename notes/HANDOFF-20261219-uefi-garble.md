# HANDOFF — 2026-12-19 UEFI U14 构建与内屏花屏排查

> **2026-12-19 更新：已解决。** 根因是构建路径长度（v4 用 `/root/uefi-work/edk2` 20 字符，本地用 `/home/builder/build/edk2` 24 字符）导致 DxeCore +4 KiB / SEC +96 B / FV 布局变化；用 20 字符路径 `/home/builder/edk2xx` 重建后内屏正常。当前 SD 运行 pathmatch U14 `D7BF6FF9…`。详见 `notes/uefi-build-path-hang-20261219.md`。以下内容为历史排查记录。

## 一句话现状

- UEFI U14 已可在本机（QEMU Ubuntu）编译，但**所有 U14 构建都在 Switch 内屏 UEFI 初始化阶段花屏**；旧可用 v4（`023E1015…`）正常。
- **U14、rail、RELEASE/DEBUG、bl33 shim 均已排除**；最大嫌疑是 **GCC 11 工具链** 或 **12/05 源码快照相对 12/17 v4 缺少显示初始化改动**。
- 旧 VPS `64.176.144.50:2222` **现在能连通**，但旧密钥被拒（Permission denied）；拿到新登录方式后，优先在 VPS 用原 `/root/swrail-build` + 新 GCC 重建 U14，这很可能直接解决。

## 当前 SD 卡状态

- `G:\wp11\bl33.bin` = **U14 no-rail DEBUG**，`28B72BCE…`（payload `7C1E3135…`），**内屏花屏**。
- 卡上备份：
  - `bl33-before-u14.bin` / `bl33-v4.bin` = `648AF1FD…`（v4，payload `023E1015…`，**内屏正常**）
  - `bl33-u14.bin` = `60860530…`（U14 release，花屏）
  - `bl33-u14-debug.bin` = `1E9884D2…`（U14 rail+debug，花屏）
  - `bl33-u14-norail-debug.bin` = `28B72BCE…`（当前）
- 恢复内屏：把 `bl33-before-u14.bin` 覆盖回 `G:\wp11\bl33.bin`（用户要求先不回滚，继续修）。
- `G:\wp11\bl31.bin` 未改；`H:` 是同一 USB 设备的 Windows 分区。
- 换新 HDMI 显示器在 Windows 下整屏蓝：独立问题，用户已暂缓；自动切外屏任务 `OsEnumAutoDock` 仍启用（固定 1280×720；新屏测试过 1920×1080 仍蓝）。

## 已验证构建（6064B WPSHIM 头新旧逐字节相同，payload 均核对）

| 构建 | 源码 | 模式 | 编译器 | UEFI SHA-256 | 结果 |
|---|---|---|---|---|---|
| v4（旧可用） | 12/17 旧工作区（未归档） | DEBUG | VPS 新 GCC（疑 15） | `023E1015…` | 内屏正常 |
| U14 release | local + rail + U14 | RELEASE | GCC 11.4 | `6CA62836…` | 花屏 |
| U14 debug | local + rail + U14 | DEBUG | GCC 11.4 | `EB943B8E…` | 花屏 |
| U14 no-rail debug | local + U14，v4 DSDT + 基线 Clock | DEBUG | GCC 11.4 | `7C1E3135…` | 花屏 |
| U14 no-rail GCC12 | 同上 | DEBUG | GCC 12.3 | 在 `UsbBusDxe` 失败 | 未测 |

- U14 仅改 `SdMmc.c` 的 `XuPads()` 3 处 USB2 pad；rail 仅 `clock_enable_uart(1/2)` + DSDT；去掉 rail 仍花屏。
- `DpAltModeDxe` 在源码 DSC 中已禁用；未参与。

## 源码与构建环境

- 当前源码：`F:\switch-woa\build\uefi-u14\local-edk2\root\uefi-work\edk2\NintendoSwitchPkg`
  - 从 WSL `ext4.vhdx` 解出，快照约 12/05；含 `XuPads`、`SdMmc.c` 96 KB、bl33-shim MemoryMap、Windows Boot Manager PlatformBm、EarlyMark/FbFont/Tegra8250；`DpAltModeDxe` disabled。
  - 当前 VM 内源码 = 该树 + U14，且 `ClockManagement.c` 换回基线、`Dsdt.asl` 换回 `build\upload\Dsdt.v4.asl`（无 rail）。
- `build\uefi-u14\pkg`：另一 git 树（base `6c31d86`），无 `XuPads`，未采用。
- 本机构建 VM：QEMU Ubuntu 22.04（TCG，不依赖 WSL2/Hyper-V），`F:\switch-woa\build\uefi-u14\vm`；SSH `builder@127.0.0.1:2222` 密钥 `vm\vm_ed25519`，QEMU 进程运行中。
- 构建脚本：`build\uefi-u14\vm\run-build-{debug,gcc12,detached}.sh`；`GCC5_AARCH64_PREFIX=aarch64-linux-gnu-`（GCC 11.4）；GCC 12 在 `~/gcc12/aarch64-linux-gnu-`。
- 构建记录：`notes/uefi-u14-build-20261219.md`、`notes/uefi-garble-review-20261219.md`。
- 给 Claude 的英文审查请求：`notes/claude-uefi-garble-review-prompt-20261219.md`（用户要求英语，且不要开子智能体）。

## 下一步（按优先级）

1. **拿到 VPS 新登录方式**（把 `F:\switch-woa\keys\id_ed25519.pub` 加进 `authorized_keys` 或临时密码）；在 VPS `/root/swrail-build` 用原工具链编 U14 → 生成 bl33 → 测试内屏。若正常，即证实 GCC 差异。
2. 若 VPS 不可用：装 GCC 14/15（或 Ubuntu 24.04/26.04 构建机）重编；GCC 12 先修 `UsbBusDxe` 错误后再测。
3. 若新 GCC 仍花屏：对比 v4（`build\dock-kit-20261217\TEGRA210_EFI.v4.fd`）与新构建的显示初始化模块；考虑 v4 UEFI 仅替换 `SdMmcDxe` 模块的混合方案。
4. 内屏修好后，再测底座 USB hub（U14 目标）；花屏期间不要继续改 USB/驱动。
5. 新 HDMI 显示器整屏蓝问题另查（EDID/HDMI 兼容/线材/口）。

## 用户偏好

- 中文沟通、简洁；不要开子智能体；给 Claude 的材料用英文。
- 不要自动重启 Switch/PC；不要热插拔底座；重要改动先备份。
- 凭据不打印、不写文件。
