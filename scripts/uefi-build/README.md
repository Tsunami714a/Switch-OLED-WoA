# UEFI（NintendoSwitchPkg）Linux 构建脚本

本目录是 2026-12-19 在本机 WSL2/Hyper-V 不可用后，用 QEMU 运行 Ubuntu 22.04 编译 UEFI 时使用的脚本快照（脚本内路径为 Ubuntu 虚拟机路径）。

## 环境

- 构建机：QEMU TCG（纯软件模拟）+ Ubuntu 22.04.5 云镜像，不依赖 WSL2/Hyper-V
- 包：`build-essential`、`gcc-aarch64-linux-gnu`、`acpica-tools`、`uuid-dev`、`nasm`、`bison`、`flex`、`libssl-dev`、`python3`
- 源码：EDK2 `edk2-stable202102`（full tree with submodules）+ `NintendoSwitchPkg`（本地工作树）
- 工具链：`GCC5_AARCH64_PREFIX=aarch64-linux-gnu-`（Ubuntu 22.04 为 GCC 11.4）
- **WORKSPACE 路径长度**：必须与 v4 一致为 20 字符（当前用 `/home/builder/edk2xx`）。若使用更长的 `/home/builder/build/edk2`（24 字符），内嵌路径字符串会让 DxeCore 增加 4 KiB、SEC 增加 96 B、FV 布局变化，UEFI 会在 `SimpleFbDxe` 之前卡死（内屏只出现 5 个 EarlyMark 绿块）。详见 `notes/uefi-build-path-hang-20261219.md`。

## 脚本

| 脚本 | 用途 |
|---|---|
| `build-uefi.sh` | 前台构建（RELEASE，旧版脚本） |
| `run-build-debug.sh` | DEBUG 构建（当前排障用；clean build） |
| `run-build-gcc12.sh` | 用 `~/gcc12/aarch64-linux-gnu-`（GCC 12.3）构建 DEBUG |
| `run-build-detached.sh` | RELEASE 构建；`nohup setsid` 脱离 SSH 用 |

输出：`Build/NintendoSwitch-AARCH64/{DEBUG,RELEASE}_GCC5/FV/TEGRA210_EFI.fd`（917,504 B）。

## 生成 bl33（Hekate `l4t=1` 加载）

```bash
python3 shim/build.py chain TEGRA210_EFI.fd --clean --delay-ms 10000 -o bl33.bin
```

- 结果：6064 B `WPSHIM01` 头 + 917,504 B UEFI = 923,568 B。
- `shim` 源码：`F:\switch-woa\repos\windows-switch\shim`（Windows 上可用 `clang` 运行；或 Linux clang）。
- 部署：`G:\wp11\bl33.bin`；Hekate `[Windows 11 ARM64]` 使用 `l4t=1`、`boot_prefixes=wp11/`。

## 记录

- `notes/uefi-u14-build-20261219.md`
- `notes/uefi-garble-review-20261219.md`
- `notes/HANDOFF-20261219-uefi-garble.md`
- `notes/uefi-build-path-hang-20261219.md`（根因与修复）
- 当前状态：内屏 UEFI 初始化卡死已修复（构建路径长度）；当前 SD `bl33.bin` = pathmatch U14 DEBUG `D7BF6FF9…`，内屏正常。旧 v4 `023E1015…` / pathmatch no-U14 `B336E9CE…` 均备份。
