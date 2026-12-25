# Switch OLED · Windows 11 ARM64 一键刷机工具

位置：`F:\switch-woa\build\flasher\`

```
SwitchWOAFlasher.exe          # WinForms GUI，需管理员权限
Flasher.cs / app.manifest     # 源码/清单
payload/
  boot/                       # Hekate / EFI / wp11（含 SD3 修复的 clean bl33）/ Switch 启动文件
  windows/Windows11-arm64.iso # 默认 Windows 镜像（用户提供的 23H2 ARM64 中文 ISO，sources/install.esd index 1，含 autounattend.xml）
  setup/                      # 首次开机自动装驱动/脚本：SetupComplete.cmd + setup-drivers.ps1 + drivers/ + umd/ + certs/ + osenum/ + SwitchCenter/
  tools/                      # wimlib-imagex + libwim + fat32format
test-logs/                    # VHD 测试日志
```

## 用法（GUI）

1. 右键 `SwitchWOAFlasher.exe` → 以管理员身份运行。
2. 列表**只显示内存卡（Removable Media）**，不显示内置硬盘/移动硬盘；选择目标卡。
3. 选择刷机方式：
   - **全新刷机**：设置 **Windows 分区大小（GB）**，FAT32 自动占剩余空间；会清空整卡并重新分区。
   - **使用现有分区（不重新分区）**：在已手动分区的卡上分别选择 **FAT32 启动分区**和 **NTFS Windows 分区**；不会改分区表，只格式化 Windows 分区并写入启动文件/系统/驱动。
4. 选择 Windows 镜像：默认用自带 `payload/windows/Windows11-arm64.iso`（23H2 ARM64 中文 ISO，含 `autounattend.xml`），也可点 **选择镜像…** 选其他 `.iso`/`.wim`/`.esd`，并在右侧选择版本。
5. 勾选确认 → 开始刷机 → 二次确认。
6. 完成后重启 Switch，Hekate 选 `Windows 11 ARM64`。

> **测试模式（默认开启）**：界面“部署完成后开启测试模式（testsigning + nointegritychecks，默认开启）”默认勾选；部署完镜像后后端会显式写 BCD 的 `{bootmgr}` 与 `{default}` 的 `testsigning=Yes` / `nointegritychecks=Yes`，并写 `testmode.on` 标记；首次开机 `setup-drivers.ps1` 也会再次确认开启。需要关闭时取消勾选或加 `--no-test-mode`，会写 `testmode.off` 并把两项设为 No。

> **跳过 OOBE / 自动注册 APPX（默认）**：ISO 的 `autounattend.xml` 会同时复制到 `Windows\Panther\unattend.xml` 和 `Windows\System32\Sysprep\unattend.xml`（跳过 OOBE、自动登录 Administrator、关闭 UAC）；离线写 `AutoAdminLogon=1` / `DefaultUserName=Administrator` 兜底；并在首次登录 `RunOnce` 注册 `register-appx.ps1`，对 `Get-AppxPackage -AllUsers` 的全部内置包逐个 `Add-AppxPackage -Register`，日志 `C:\Windows\Setup\Scripts\appx.log`，完成标记 `appx.done`。

> **一键全自动（默认，手动 apply + 首次开机服务）**：默认选择 ISO 时走 `wimlib apply`，并离线放入 **`SwitchWOAFirstBoot` 一次性 SYSTEM 服务**。服务先提前信任测试证书，等 OOBE 结束，再关闭 UAC、以 SYSTEM staging 驱动、安装 `swbatt`、复制 WiFi 固件并创建 GPU 的 `AllowNativeBoot` 授权；之后启用内置 Administrator、写自动登录并自禁用，自动重启让 PnP 绑定驱动。第二次启动自动登录后注册 APPX。**不需要第二次把卡插回电脑**，也不需要登录/OOBE/Setup 交互。
>
> **离线驱动注入（尝试结果，2026-12-26）**：主机 x64 的 `dism.exe` 没有 `/Add-Driver` 选项（错误 87），ADK 的 x64 DISM 同样；PowerShell `Add-WindowsDriver` 对 ARM64 镜像返回 0x80004005。即“在 x64 PC 上给 ARM64 镜像做离线驱动注入”这条路径目前不可用（可能需要 ARM64 主机/ARM64 ADK）。当前采用的等价替代：首次开机服务以 SYSTEM 执行 `pnputil /add-driver <inf>` **只 staging 不 `/install`**（快速、不会卡在 switchbattery），随后自动重启；第二次启动由 PnP 从 DriverStore 绑定驱动（证书已离线信任 + 测试模式已开，不弹发布者确认），再自动登录、注册 APPX。这不再要求登录/点击，但严格说不是“刷机时就已绑定”，而是“首启前阶段 staging、自动重启后绑定”。
>
> **ISO Windows Setup（实验，`--iso-setup`）**：可选把 ISO 的 `boot.wim`/`install.esd`/`boot`/`efi`/`$OEM$`/改过的 `autounattend.xml` 部署到 FAT32，让 Switch 进入 Windows Setup 自动安装。实机测试 WinPE 启动后报“缺少介质驱动程序”、看不到 SD 卡（boot.wim 本身已含默认 SD 驱动栈），Setup 路径在 Switch 上暂不可用；因此默认已改回手动 apply + 首次开机服务。

命令行（测试/自动化）：

```
SwitchWOAFlasher.exe --cli --disk 2 --win-gb 96 --allow-fixed --yes
SwitchWOAFlasher.exe --cli --disk 2 --existing --boot-letter W --win-letter X --allow-fixed --yes --skip-windows
SwitchWOAFlasher.exe --cli --disk 2 --allow-fixed --yes --image F:\path\install.wim --image-index 1
SwitchWOAFlasher.exe --cli --disk 2 --existing --boot-letter W --win-letter X --allow-fixed --yes --no-test-mode
```

- `--skip-windows` 仅测试分区/引导/驱动脚本，不应用 WIM。
- `--existing --boot-letter W --win-letter X`：使用现有分区（不重新分区）。
- `--image <wim/esd> --image-index N`：指定镜像和版本。**省略 `--image-index` 时会从镜像元数据自动选择**：优先名称含 `Pro` 且不含 `Enterprise` 的版本，否则取第一个；只有一个版本的精简 ISO 也能直接刷。GUI 同样从枚举结果选择，不再写死 index 2。
- `--allow-fixed`：允许非内存卡（仅 VHD/测试用；GUI 不会显示）。
- `--no-test-mode`：关闭 testsigning/nointegritychecks（默认开启；`--test-mode` 可显式开启）。
- `--manual`：ISO 走手动 `wimlib apply`（当前默认；WinPE 在 Switch 上看不到 SD 卡）。`--iso-setup` 可切回实验性 Windows Setup 路径。
- `--iso-setup`：强制 ISO 走 WinPE Windows Setup 实验路径（默认不走）。
- 日志：`F:\switch-woa\build\flasher\flasher.log` 或 `flasher-cli.log`。

## 流程

1. `diskpart`：clean → MBR → 磁盘签名 `SWOA`（`uniqueid disk id=53574F41`）→ FAT32 第一分区（活动）→ Windows NTFS 分区（大小可设）→ 分配盘符 → 格式化 NTFS。
2. `fat32format`（-c128，64K 簇）格式化大 FAT32；`label` 设卷标 `SWITCH SD`。
3. 复制 `payload/boot` 到 FAT32（`bootloader`、`EFI`、`wp11/bl31.bin`、`wp11/bl33.bin` = clean UEFI + SD3 1.8 V 前置修复、`win11.tag` 等）。
4. `bcdedit /store W:\EFI\Microsoft\Boot\BCD` 把 `{bootmgr}` 绑 FAT32、`{default}` device/osdevice 绑 Windows 分区；源 BCD 已带 testsigning/nointegritychecks。
5. `wimlib-imagex apply payload\windows\install.wim 2 X:\`（Windows 11 Pro 23H2，约 2–3 分钟）。
6. 复制 `payload/setup` 到 `X:\Windows\Setup\Scripts`，由 `SetupComplete.cmd` 首次开机自动执行：装证书、VC++ ARM64、驱动（I2C/GPIO/电池/风扇/CPU/RTC/传感器/电源键/触屏/音频/蓝牙/WiFi/GPU 等）+ EC UMD/ICD/ARM64X 转发器，设置 GPU `AllowNativeBoot` 和 `UserModeDriverName`。
7. 自动安装底座热插拔脚本：把 `payload/setup/osenum/` 全部复制到 `C:\Users\Public\osenum\`，执行 `install-autodock.ps1` 注册 `OsEnumAutoDock`（AtLogOn，SYSTEM，经 `launch1.ps1` 进入 console session）并尝试立即启动；之后插拔底座会自动切 1920×1080 外屏/回内屏，日志 `C:\Users\Public\osenum\auto_dock.log`。
8. 自动安装 SwitchCenter 控制面板：把 `payload/setup/SwitchCenter/` 复制到 `C:\SwitchWOA\SwitchCenter\`，写 `HKLM\...\Run\SwitchCenter` 实现登录自启，创建公共桌面快捷方式“Switch 控制中心”，并给默认用户写入 `Language=zh`（应用首次运行也会跟随系统显示语言）。

## 已验证（2026-12-25/26）

### 真实 Switch 实机（2026-12-26）

- **驱动清单**：用户实机确认清单内驱动均正常（触摸、USB、GPU、WiFi、蓝牙、音频、电池、风扇、SwitchCenter 等）。
- **GPU**：Code 43 的直接原因是 payload KMD `0.1.0.227` 仍带 native start gate，而旧脚本删除了 `AllowNativeBoot`。恢复该空子键后实测 `Status=OK / Problem=0`，`ResourceStatus/HardwareStatus/PanelStatus/StartGateStatus=0`。
- **WiFi 间歇完全没有网卡**：定位为 UEFI `WpSupply()` 假定 SD3 已由 hekate 配成 1.8 V，但失败启动读回 `0x19=0x28`（1.1 V），在 LDO1/PCIe 上电前退出。UEFI 现在需要时显式设 SD3=`0x60`、normal mode 并回读验证；实机后 `SWOA0D01 Present=True/OK/Problem=0`、`switchwifi=Running`，WLAN 连接并取得 DHCP。
- **XUSB**：同一 SD3 修复后 `ACPI\PNP0D10\0` 标准 USB 3.0 可扩展主机控制器 `Status=OK / Problem=0`，USB Root Hub 正常。
- **SSH**：WiFi 正常后已用公钥端到端登录成功；sshd 在 0.0.0.0:22 与 [::]:22 监听。SSH 服务不是一键刷机 payload 的一部分，本次是实机验证时的排查配置。
- **UEFI 最终产物**：bl33 `36851290888B007BB35E04F390DAB40C0A4441D12A5A0F8C9E1FDD831E231BCF`（923,568 B）；旧 clean `6E8E…` 保留为回滚。详见 `notes/uefi-sd3-rail-20261226.md`。
- **尚未重新从零整卡刷写验证最终 payload**：已在实际卡上验证最终驱动/脚本/固件组合；最终快照已同步到本仓库和 payload，但未再额外做一次完整 GUI 全新刷写（避免再次清空用户卡）。

### VHD / 静态验证（2026-12-25/26）

- 80 GB / 140 GB 动态 VHD 上完整跑通：分区、FAT32（40.7 GB）、NTFS（96 GB / 40 GB）、BCD 绑定、WIM apply（`Done applying WIM image`）、`winload.efi` 存在、setup 脚本与驱动/UMD 文件到位。
- `--skip-windows` 快速测试：clean bl33 正确写入 FAT32，BCD 指向 W:/X:，testsigning/nointegritychecks 保持开启。
- **现有分区模式**（手动建 20 GB FAT32 + 40 GB NTFS）：不重新分区、不格式化启动分区，只格式化 Windows 分区；启动文件/BCD/clean bl33/setup 全部到位，分区大小与盘符保持不变。
- **镜像选择**：`--image` 指定自带 WIM、`--image-index 1`（Enterprise）可正常 apply；GUI 通过 `wimlib info` 列出所有版本供选择。
- **测试模式**：VHD 实测默认部署后 BCD `testsigning=Yes`、`nointegritychecks=Yes`；`--no-test-mode` 后两项为 `No`，`testmode.on/off` 标记与首次开机脚本逻辑一致。
- **跳过 OOBE / APPX**：`autounattend.xml`（Panther + Sysprep）、`AutoAdminLogon`、`RunOnce SwitchWOAAppx` → `register-appx.ps1` 已实现；脚本通过 PowerShell 语法检查，未实机验证首次登录注册结果。
- **ISO Windows Setup 流程**：VHD 现有分区模式已验证 staging（`autounattend.xml` XML 合法、InstallTo=disk0/part2、FirstLogon 驱动/Appx、specialize 测试模式、ISO BCD ramdisk=`boot.wim`、`$OEM$` 完整、clean bl33 在 `wp11`）；**尚未在 Switch 实机跑过 Windows Setup，也未验证 WinPE 对 SD 卡的识别**。若 WinPE 看不到 SD 卡或 Setup 不自动安装，需要回退到手动 apply/账户修复方案。
- **实机 WinPE 结果**：Switch 上 WinPE 启动到了“选择要安装的驱动程序/缺少介质驱动程序”，看不到 SD 卡；检查 ISO 的 `boot.wim` 已包含默认 SD 驱动栈（`sdbus/sdport/sdstor`、`c_sdhost.inf`、`sdbus.inf`、`sdstor.inf` 及 DriverStore），所以不是缺默认驱动文件；是否因 Setup 不把 SD/可移动盘当安装目标或 WinPE PnP 未绑定，尚未确认。当前回退：`--manual` 手动 apply + 离线启用 Administrator/自动登录。
- **首次开机服务**：`payload/setup/SwitchWOAFirstBoot.exe`（ARM64 原生服务）+ `firstboot.cmd`；手动应用时离线注册为 auto-start SYSTEM 服务。首次开机后 SAM 初始化，服务依次：**关 UAC（EnableLUA=0）→ 以 SYSTEM 运行 `setup-drivers.ps1`（装证书/驱动/osenum/SwitchCenter/测试模式）→ 启用 Administrator 并设密码 `SwitchWOA2026` → 写 AutoAdminLogon/DefaultPassword → 自禁用 + `firstboot.done` → 自动重启**；第二次启动自动登录，`RunOnce` 只跑 APPX 注册。**离线不再预写 AutoAdminLogon**（避免 Winlogon 在 setup-drivers 运行中途就自动登录桌面，导致驱动只装了一半）；第一次开机期间会看到登录界面/黑屏，**不要拔卡**，等待自动重启。驱动安装按设备前缀只选最高版本（29 个包去重到 16 个，避免 10 个 switchbattery 旧包互相拖延/卡住）。
- **驱动 staging**：`setup-drivers.ps1` 用 `pnputil /add-driver`（去掉 `/install`）只入 DriverStore，配合首次开机服务自动重启；原因：`pnputil /install` 在 switchbattery 上会卡 2–3 分钟以上。工具里的 DISM 离线注入仅作 best-effort/证书导入，失败不阻塞（不写 `drivers.offline`）。
- **ISO 支持**：`--image <iso>` 自动挂载 ISO，读取 `sources\install.wim`/`install.esd` 并用 `wimlib info` 列版本；若 ISO 根目录有 `autounattend.xml`，会复制到 Windows\Panther\unattend.xml。
- **首次开机驱动/脚本自动安装**：`SetupComplete.cmd` + `setup-drivers.ps1`（含 `install.done` 幂等标记）；另在离线 SOFTWARE hive 注册首次登录 `RunOnce` 兜底，确保 unattend 跳过 OOBE 时仍会执行驱动脚本。
- **底座脚本内置**：`osenum` 全部 13 个文件已进 `payload/setup/osenum/`；`setup-drivers.ps1` 会复制到 `C:\Users\Public\osenum`、注册并启动 `OsEnumAutoDock`。脚本已通过 PowerShell 语法解析检查，未实机验证首次登录自动注册/拉起。
- **SwitchCenter 内置**：`payload/setup/SwitchCenter/`（222.7 MB，261 文件）已更新为卡上最新工作版（`SwitchCenter-backup-20261222-162959`，DLL `AAFAD6F4…`，含 `LangZh.cs` 中文、`swrail`、`Devices.cs` 的 `\\.\SwitchFanDriver` 修复）；首次开机复制到 `C:\SwitchWOA\SwitchCenter\`、注册 `HKLM\...\Run` 开机自启、创建公共桌面快捷方式；未实机验证。
- 测试 VHD 已卸载/删除；日志在 `test-logs/`。

## 尚未验证 / 限制

- **最终快照未再次整卡从零刷写**：真实卡上验证的是相同的驱动/脚本/UEFI 组合；如果要对新卡一键刷机，建议先备份再用 GUI 完整刷写一次并查看 `C:\Windows\Setup\Scripts\install.log` 与 `firstboot*.log`。
- **仅支持全新刷写**（使用现有分区模式则不重分区）：全新模式会清空整张卡（不保留 emummc / Switch 游戏）；当前 payload 不带 Atmosphere/emuMMC，只带 Hekate/EFI/wp11 启动链；Switch 条目可能因缺少 `atmosphere/` 无法启动，Windows 条目可用。
- 精简 ISO 只有 index 1；CLI 未给 `--image-index` 时自动探测，显式 index 仍以用户参数为准。
- 当前 UEFI 已实机验证（含 SD3 1.8 V 修复）；旧的 clean `6E8E…` 仅作回滚，不能当作 WiFi 稳定版本，详见 `notes/uefi-sd3-rail-20261226.md`。
- GPU 的 `AllowNativeBoot` 必须存在；payload KMD `0.1.0.227` 仍编译了启动闸门，不能按旧文档当作“无许可版本”而清除它。
- 磁盘选择会列出除系统盘外所有物理盘（含内置非系统盘）；请按型号/容量确认后再点开始。
