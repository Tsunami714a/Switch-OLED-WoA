# Switch OLED · Windows 11 ARM64 一键刷机工具

本目录是 Flasher 源码与说明；完整可执行产物和 payload 在本地 `F:\switch-woa\build\flasher\`。首个公开版本 **v0.1.0** 可从 [GitHub Releases](https://github.com/Tsunami714a/Switch-OLED-WoA/releases/tag/v0.1.0) 下载。当前版本与总体状态以仓库根目录 [`STATUS.md`](../STATUS.md) 为准。

```text
SwitchWOAFlasher.exe           WinForms GUI，需要管理员权限
Flasher.cs / app.manifest      源码与清单
flasher/setup/                 首次开机脚本源文件
本地 payload/
  boot/                        Hekate / EFI / wp11（含 SD3 修复的 clean bl33）
  windows/Windows11-arm64.iso  用户提供的 23H2 ARM64 中文精简 ISO（install.esd）
  setup/                       drivers / umd / wifi-fw / swbatt / osenum / SwitchCenter / certs / firstboot 等
  tools/                       wimlib-imagex + libwim + fat32format
```

## 用法（GUI）

1. 右键 `SwitchWOAFlasher.exe` → 以管理员身份运行。
2. 列表只显示内存卡（Removable Media）；选择目标卡。
3. 选择刷机方式：
   - **全新刷机**：设置 Windows 分区大小，其余空间给 FAT32；会清空整张卡并重新分区。
   - **使用现有分区**：分别选择已有的 FAT32 启动分区和 NTFS Windows 分区；不重新分区，只格式化 Windows 分区，保留启动分区大小。
4. 选择镜像：默认用 payload 内的精简 ISO，也可另选 `.iso` / `.wim` / `.esd`。GUI 枚举实际版本；CLI 省略 `--image-index` 时自动选择，优先名称含 `Pro` 且不含 `Enterprise` 的版本，否则取第一个。
5. 确认目标卡 → 开始 → 二次确认。完成后重启 Switch，在 Hekate 选 `Windows 11 ARM64`。

> **测试模式默认开启**：写 BCD 的 `testsigning=Yes` 与 `nointegritychecks=Yes`。取消勾选或 `--no-test-mode` 会设为 No；首次开机脚本也会确认并留下 `testmode.on/off` 标记。

### 首次开机实际流程（最终 payload）

1. `SwitchWOAFirstBoot` 一次性 SYSTEM 服务运行 `firstboot.cmd`；它先安装测试证书，再调用 `firstboot-wait.ps1` 等待 OOBE 完成（最多约 10 分钟，超时则不改账户/不重启）。
2. 关闭 UAC，以 SYSTEM 运行 `setup-drivers.ps1`：确认测试模式、安装 VC 运行库、复制 WiFi 固件到 `System32\drivers\SwitchWOA`、按设备前缀只选最高版本 staging 15 个驱动包、安装 `swbatt`（`ROOT\SWBATT`），并创建 GPU KMD 所需的 `AllowNativeBoot` 授权。
3. 同一脚本配置 osenum 热插拔任务与 SwitchCenter 登录自启；随后 `firstboot.cmd` 启用内置 Administrator、写自动登录、禁用一次性服务并计划重启。
4. 第二次启动由 PnP 绑定已 staging 的驱动；自动登录后 `RunOnce` 注册所有 APPX，`OsEnumAutoDock` 与 SwitchCenter 按任务/登录项自动拉起。
5. 固定默认 Administrator 口令为 `SwitchWOA2026`（公开默认值，只用于测试/自动登录，刷完请修改）。日志在 `C:\Windows\Setup\Scripts` 的 `firstboot*.log`、`install.log`、`appx.log` 等。

> **已放弃的离线驱动注入**：主机 x64 DISM 没有 `/Add-Driver`，`Add-WindowsDriver` 对 ARM64 镜像失败。最终采用“首次开机 SYSTEM staging → 自动重启 PnP 绑定”。`InjectOffline` 仅 best-effort，不阻塞主流程。
>
> **实验性 `--iso-setup`**：让 WinPE Windows Setup 安装。实机 WinPE 报“缺少介质驱动程序”且看不到 SD 卡，当前不可用；默认与推荐路径是 `wimlib apply` + 首次开机服务（`--manual` 是默认值）。
>
> **保留的 SetupComplete 路径**：用于旧/实验性 ISO Setup；当前实机主路径不依赖它。不要同时手动运行两套首次开机脚本。

## 命令行

```powershell
SwitchWOAFlasher.exe --cli --disk 2 --win-gb 96 --allow-fixed --yes
SwitchWOAFlasher.exe --cli --disk 2 --existing --boot-letter W --win-letter X --allow-fixed --yes --skip-windows
SwitchWOAFlasher.exe --cli --disk 2 --allow-fixed --yes --image F:\path\install.wim --image-index 1
SwitchWOAFlasher.exe --cli --disk 2 --existing --boot-letter W --win-letter X --allow-fixed --yes --no-test-mode
```

- `--image <wim/esd/iso>`、`--image-index N`：指定镜像/版本；显式 index 优先，省略时自动探测。
- `--existing --boot-letter W --win-letter X`：使用现有分区；`--skip-windows`：跳过 WIM apply，只做分区/引导/payload 测试。
- `--allow-fixed`：VHD 等固定磁盘测试用；GUI 默认只列可移动卡。
- `--test-mode` / `--no-test-mode`：默认开启。
- `--manual`（默认）/ `--iso-setup`：手动 apply 或实验性 WinPE Setup。
- 日志：`F:\switch-woa\build\flasher\flasher.log` 或 `flasher-cli.log`。

## 流程（手动 apply 主路径）

1. diskpart 清盘、MBR、磁盘签名 `SWOA`、FAT32 活动分区 + NTFS Windows 分区并分配盘符。
2. `fat32format` 格式化大 FAT32，卷标 `SWITCH SD`；复制 `payload/boot`（Hekate、EFI、`wp11/bl31.bin`、带 SD3 修复的 `wp11/bl33.bin`、`win11.tag` 等）。
3. 写 BCD：`{bootmgr}` 指向 FAT32，`{default}` device/osdevice 指向 Windows 分区；设置 testsigning/nointegritychecks。
4. `wimlib-imagex apply <所选镜像版本> X:\`；版本由 GUI/CLI 解析，不再写死 index 2。
5. 复制 `payload/setup` 到 Windows 的 `C:\Windows\Setup\Scripts` 并注册首次开机服务；随后按上一节流程部署驱动、APPX、底座的 `OsEnumAutoDock` 与 SwitchCenter。

## 已验证结果

### 真实 Switch（2026-12-26）

- **最终版全新刷机**：用户确认已用最终发布版执行全新刷机（非旧快照），据此发布 `v0.1.0`。
- **驱动清单**：用户实机确认清单内驱动均正常，包括触摸、USB、GPU、WiFi、蓝牙、音频、电池、风扇、SwitchCenter 等。
- **GPU Code 43**：最终 payload KMD `0.1.0.227` 仍带 native start gate；恢复 `AllowNativeBoot` 后实测 `Status=OK / Problem=0`，`ResourceStatus/HardwareStatus/PanelStatus/StartGateStatus=0`，频率 729,600 kHz。
- **WiFi/XUSB**：间歇失败根因是 UEFI `WpSupply()` 假定 SD3 已配成 1.8 V。最终 UEFI 在需要时显式设 `0x19=0x60`、normal mode 回读验证；实机 `SWOA0D01` OK、`switchwifi=Running`、取得 DHCP，`ACPI\PNP0D10\0` USB3 主机控制器与 Root Hub 均 OK。详见 [`../notes/uefi-sd3-rail-20261226.md`](../notes/uefi-sd3-rail-20261226.md)。
- **最终 UEFI**：bl33 `36851290888B007BB35E04F390DAB40C0A4441D12A5A0F8C9E1FDD831E231BCF`（923,568 B）；旧 clean `6E8E…` 仅回滚。
- **验证记录**：在同一实机验证最终驱动/脚本/UEFI 组合后，用户又用最终发布版完成了一次全新刷机；发布前建议保留 `install.log`、`firstboot*.log`、`appx.log` 便于复查。

### VHD / 静态验证（12/25–12/26）

- 80/140 GB 动态 VHD 跑通分区、FAT32、NTFS、BCD、WIM apply、`winload.efi`、payload 文件到位与测试模式开关。
- `--skip-windows`、现有分区模式、WIM/ESD 枚举与 `--image-index` 选择已验证；单版本精简 ISO 自动选 index 1。
- `setup-drivers.ps1`、`firstboot-wait.ps1` 等通过 PowerShell 语法检查；`Flasher.cs` 的镜像选择 helper 通过单元测试。最终 `SwitchWOAFlasher.exe` 哈希 `EA68655460FE98B5CC81A59C058ADC09943A7B6CE28B35ADAC6B840B7215C72B`。

## 限制与安全提醒

- 全新刷机会清空整卡（包括 Switch 游戏/emuMMC）；先备份。当前 payload 不带 Atmosphere/emuMMC，只带 Hekate/EFI/wp11 启动链。
- **公开发布包不包含 Microsoft Windows ISO**（避免再分发微软镜像）：请自备合法的 Windows 11 ARM64 镜像，在 GUI 点“选择镜像…”；精简 ISO 通常只有一个 Pro 版本，Flasher 会自动选择 index。
- 磁盘列表按物理盘显示；务必按型号/容量确认。避免把内置非系统盘当目标。
- 精简 ISO 只有 index 1；显式 `--image-index` 必须是镜像中存在的版本。
- 当前 UEFI 已含 SD3 修复；不要把旧 clean `6E8E…` 当 WiFi 稳定版用于生产。
- GPU 的 `AllowNativeBoot` 必须保留；payload KMD `0.1.0.227` 不是“无许可版本”。
- 亮度物理调光、I2C5、电源键、RTC、传感器、Extend 双屏等限制独立于一键刷机，见 `STATUS.md`。
