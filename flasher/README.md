# Switch OLED · Windows 11 ARM64 一键刷机工具

位置：`F:\switch-woa\build\flasher\`

```
SwitchWOAFlasher.exe          # WinForms GUI，需管理员权限
Flasher.cs / app.manifest     # 源码/清单
payload/
  boot/                       # Hekate / EFI / wp11（含 clean bl33）/ Switch 启动文件
  windows/install.wim         # Windows 11 Pro 23H2 ARM64（index 2；win/23h2 的硬链接）
  setup/                      # 首次开机自动装驱动：SetupComplete.cmd + setup-drivers.ps1 + drivers/ + umd/ + certs/
  tools/                      # wimlib-imagex + libwim + fat32format
test-logs/                    # VHD 测试日志
```

## 用法（GUI）

1. 右键 `SwitchWOAFlasher.exe` → 以管理员身份运行。
2. 选择目标内存卡（自动排除系统盘）；设置 **Windows 分区大小（GB）**；FAT32 自动占剩余空间。
3. 勾选确认 → 开始刷机 → 二次确认。
4. 完成后重启 Switch，Hekate 选 `Windows 11 ARM64`。

命令行（测试/自动化）：

```
SwitchWOAFlasher.exe --cli --disk 2 --win-gb 96 --allow-fixed --yes
```

- `--skip-windows` 仅测试分区/引导/驱动脚本，不应用 WIM。
- 日志：`F:\switch-woa\build\flasher\flasher.log` 或 `flasher-cli.log`。

## 流程

1. `diskpart`：clean → MBR → 磁盘签名 `SWOA`（`uniqueid disk id=53574F41`）→ FAT32 第一分区（活动）→ Windows NTFS 分区（大小可设）→ 分配盘符 → 格式化 NTFS。
2. `fat32format`（-c128，64K 簇）格式化大 FAT32；`label` 设卷标 `SWITCH SD`。
3. 复制 `payload/boot` 到 FAT32（`bootloader`、`EFI`、`wp11/bl31.bin`、`wp11/bl33.bin` = clean UEFI、`win11.tag` 等）。
4. `bcdedit /store W:\EFI\Microsoft\Boot\BCD` 把 `{bootmgr}` 绑 FAT32、`{default}` device/osdevice 绑 Windows 分区；源 BCD 已带 testsigning/nointegritychecks。
5. `wimlib-imagex apply payload\windows\install.wim 2 X:\`（Windows 11 Pro 23H2，约 2–3 分钟）。
6. 复制 `payload/setup` 到 `X:\Windows\Setup\Scripts`，由 `SetupComplete.cmd` 首次开机自动执行：装证书、VC++ ARM64、驱动（I2C/GPIO/电池/风扇/CPU/RTC/传感器/电源键/触屏/音频/蓝牙/WiFi/GPU 等）+ EC UMD/ICD/ARM64X 转发器，设置 GPU `AllowNativeBoot` 和 `UserModeDriverName`。

## 已验证（2026-12-25/26，VHD 测试）

- 80 GB / 140 GB 动态 VHD 上完整跑通：分区、FAT32（40.7 GB）、NTFS（96 GB / 40 GB）、BCD 绑定、WIM apply（`Done applying WIM image`）、`winload.efi` 存在、setup 脚本与驱动/UMD 文件到位。
- `--skip-windows` 快速测试：clean bl33 正确写入 FAT32（SHA256 `6E8E1BD80891F08EAD05D20444F9B050290C92D5CDD96F98C82B03EC1F9301F3`），BCD 指向 W:/X:，testsigning/nointegritychecks 保持开启。
- 测试 VHD 已卸载/删除；日志在 `test-logs/`。

## 尚未验证 / 限制

- **未在真实 Switch 上整卡启动验证**：Windows OOBE、首次开机驱动安装脚本、GPU/EC 驱动启动仍需实机验收。
- **仅支持全新刷写**：会清空整张卡（不保留 emummc / Switch 游戏）；当前 payload 不带 Atmosphere/emuMMC，只带 Hekate/EFI/wp11 启动链；Switch 条目可能因缺少 `atmosphere/` 无法启动，Windows 条目可用。
- 需要 Windows 11 23H2（`install.wim` index 2 = Pro）；OOBE 需手动完成一次账号/区域设置。
- clean UEFI 尚未实机重启验证，见 `notes/uefi-clean-20261226.md`。
- 驱动首次开机安装脚本基于当前工作机的 `C:\Windows\Setup\Scripts` 改造；GPU `AllowNativeBoot`/`UserModeDriverName` 沿用当前工作机的设置方式；实机首次启动需观察 `C:\Windows\Setup\Scripts\install.log`。
- 磁盘选择会列出除系统盘外所有物理盘（含内置非系统盘）；请按型号/容量确认后再点开始。
