# Switch OLED WoA 一键刷机 v0.1.0

2026-12-26 · 首个公开版本 · **真实 Switch OLED 实机验证**

这是面向 Nintendo Switch OLED（Tegra X1+ / T210B01，Aula）的 Windows 11 ARM64 一键刷入工具。最终版已由用户确认在真实设备上完成一次**全新刷机**；此前同一最终驱动/脚本/UEFI 组合也完成了 GPU、WiFi、XUSB 与 SSH 的实机验收。

## 下载

- `SwitchWOAFlasher-v0.1.0.zip` —— Flasher、完整 boot payload、首次开机/驱动/UMD/工具/许可证与说明。
- `SHA256SUMS.txt` —— Release 资产校验值。

**发布包不包含 Microsoft Windows ISO。** 请自备合法的 Windows 11 ARM64 23H2 精简/安装 ISO，在 Flasher GUI 点“选择镜像…”选择它。Flasher 会读取镜像版本，默认自动选非 Enterprise 的 Pro；只有一个版本的精简 ISO 也可以直接选。Windows ISO、系统激活与许可证由使用者自行负责。

## 包内已核对齐全的内容

- `SwitchWOAFlasher.exe`：SHA-256 `EA68655460FE98B5CC81A59C058ADC09943A7B6CE28B35ADAC6B840B7215C72B`。
- `payload/boot/`：Hekate/EFI/wp11、31/33 启动固件与最终 SD3 修复 clean UEFI（bl33 `36851290…`，923,568 B）。
- `payload/setup/drivers/`：30 个候选包；首次开机按前缀选最高版本 staging 的 15 个驱动均有对应目录。
- `payload/setup/swbatt/`：`swbatt_f.sys` + INF/CAT，用于 `ROOT\SWBATT`。
- `payload/setup/umd/`：ARM64X 转发器、ARM64/ARM64EC UMD、`libvulkan_nouveau` 与 `_ec` ICD、全部所需 VC 运行库与 `vc_redist.arm64.exe`。
- `payload/setup/wifi-fw/`：BCM4356A3 固件的 `.bin` 与 `.txt`。
- `payload/setup/certs/`、`certreg/`：3 个公开测试证书及注册表信任。发布包不含私钥/PFX。
- `payload/setup/`：`SwitchWOAFirstBoot.exe`、`firstboot.cmd`、`firstboot-wait.ps1`、`setup-drivers.ps1`、`register-appx.ps1`、`SetupComplete.cmd`、osenum 13 个文件、SwitchCenter 完整运行文件。
- `payload/tools/`：wimlib、libwim、fat32format；`payload/setup/tools/devcon.exe`。
- `docs/`：README、NOTICE、DRIVER_SOURCES、LICENSES、UEFI 修复与 12-26 状态记录。

不打包：Microsoft Windows ISO、SwitchCenter 的 PDB 调试符号、构建日志、诊断日志、系统 hive 备份、签名私钥、个人热点/SSH 信息。

## 使用前必须知道

1. **会清空整张存储卡**（包括 Switch 游戏/emuMMC，如适用）。先备份重要数据；不要在含重要数据的卡上试用。
2. 在 Windows x64 电脑上把 ZIP 完整解压到普通可写目录，右键 `SwitchWOAFlasher.exe` 以管理员身份运行。它是 .NET Framework 程序；Windows 11 自带所需 Framework。
3. 默认镜像文件不在包内：点击“选择镜像…”选择自己的 Windows 11 ARM64 ISO。源码里保留的默认查找位置是 `payload/windows/Windows11-arm64.iso`；你也可以把自己的 ISO 放到该位置并使用该文件名。
4. 确认目标盘是 Switch 的 microSD，不是电脑系统盘或普通移动硬盘；GUI 只列可移动介质，CLI 测试固定盘需显式 `--allow-fixed`。
5. 全新刷机需要几分钟；完成后安全弹出、插回 Switch，Hekate 选 `Windows 11 ARM64`。首次开机由一次性 SYSTEM 服务安装证书/驱动/固件、自动重启，可能需要等待，期间不要拔卡。
6. 为了自动首次开机，临时 Administrator 默认口令是公开的 `SwitchWOA2026`；包内会开启 testsigning/nointegritychecks、关闭 UAC。**刷完后请修改密码，并按需要关闭测试模式**；这是受控实验设备基线，不是面向不可信环境的加固系统。
7. 仅针对 Switch OLED/Aula（T210B01）；不是 Switch Lite 或其他机型固件。硬件/刷机风险由操作者承担。

## 已验证的实机结果

- 用户确认最终版完成全新刷机；同一最终组合实机启动 Windows 11 Pro ARM64 22631.2861。
- GPU：`tegragpurender` `0.1.0.227`，`Status=OK / Problem=0`，`HardwareStatus=0`，729,600 kHz；`AllowNativeBoot` 空子键必须保留。
- WiFi：`ACPI\SWOA0D01` `OK/0`、`switchwifi` Running、取得 DHCP；SSH 公钥登录成功（SSH 服务是验证环境配置，不在官方 payload）。
- XUSB：`ACPI\PNP0D10\0` USB3 主机控制器与 Root Hub `OK/0`。
- 驱动清单、触摸、蓝牙、音频、电池、风扇、SwitchCenter 等已由用户实机确认。
- 维护说明、详细根因与回滚见仓库 `notes/uefi-sd3-rail-20261226.md` 与 `STATUS.md`。

## 许可与来源

这不是从零原创整套驱动的项目。GPU KMD/UMD 基础来自 ruje0504-2/mesa-switch-woa；L4T/Switchroot/CTCaer/hekate、骁龙 845 WoA 社区，以及 winx、windows-switch、Windows-for-Switch-Drivers 等提供上游代码与参考。逐项归属、修改和许可证见包内 `docs/DRIVER_SOURCES.md`、`docs/NOTICE.md` 与 `docs/LICENSES/`；完整源码/补丁在 https://github.com/Tsunami714a/Switch-OLED-WoA 。驱动源码按原许可证分发，NVIDIA/微软 ISO 等专有内容不包含。
