# SWOA 驱动适配（第二轮，2026-12-22）

保留全部 ACPI 节点/驱动，不采用“回滚/去掉设备”的做法。目标：GPU 冲突、风扇名称冲突、I2C5、传感器逐个适配。

## 第一轮重启后的实际结果（15:43 启动）

- 已出现：`GPI0`/`CPUC`/`RTC0`/`SENS`（设备 OK），`FAN0`/`PWRB` 设备存在但驱动报错。
- `switchcpu`、`switchrtc`、`switchsensor`、`tegra210gpio` 运行；`switchfan`、`switchpwrbtn` 停止。
- 故障：
  1. **GPU0 (`ACPI\SWOA0F01`) `CM_PROB_NORMAL_CONFLICT` / `0xC0000018`**：新 `CPUC` 的 CAR `_CRS` 占 `0x60006000-0x60006FFF`，与 GPU0 的 `0x60006280-6297`、`0x6000667C-667F` 重叠。
  2. **switchfan `CM_PROB_FAILED_ADD` / `0xC0000035`**：`swbatt` 已创建 `\Device\SwitchBacklight`，switchfan 也要同名。
  3. **switchpwrbtn `CM_PROB_FAILED_START` / `FirstReadStatus=0xC00000B5`**：I2C5 首读失败；RTC 同样 `FirstReadStatus=0xC00000B5` 但 Running。旧 1.0.0.9 也失败。
  4. **switchsensor Running 但 `AlsPartIdStatus=0xC000000E`、`ImuWhoAmI=0`、`ImuStartStatus=0xC0000182`**：I2C2/SPI4 无数据。
- 设备管理器原有 5 个 `CM_PROB_FAILED_INSTALL`（`SWOA0D02/0E01/0E11/0E12/0E13`）为历史遗留，不是本轮引入。

## 本轮适配（全部已构建/部署，待重启生效）

### 1. GPU 冲突：缩小 CPUC CAR 窗口

- `Dsdt.asl` CPUC：`Memory32Fixed(0x60006000, 0x1000)` → `0x100`。
  - switchcpu 1.0.0.6 只访问 `CCLK_BURST_POLICY(0x20)`、`PLLX_BASE(0xE0)`、`PLLX_MISC(0xE4)`；长度 0x100 足够。
  - 与 GPU0 的 `0x6280..6297`、`0x667C..667F` 不再重叠；FAN0 编译后只含 PWM `0x7000A000` + I2C1 TMP451，没有 CAR 资源。
- 编译后反汇编确认 CPUC 长度已变；`GPI0/I2C2/I2C5/SENS/CPUC/RTC0/PWRB/FAN0` 8 个设备都在。

### 2. 风扇：switchfan 改名，避开 swbatt 的 `\Device\SwitchBacklight`

- `swbatt` 继续提供 `\Device\SwitchBacklight` 给 KMD 的 PMIC 桥（不改 KMD）。
- switchfan 1.0.0.5 的 `switchfan.sys` 二进制中 2 处 `SwitchBacklight`（`\Device\...`、`\DosDevices\...`）等长替换为 `SwitchFanDriver`；INF DriverVer 提升到 `12/22/2026,1.0.0.35`；重新用 Wide 证书签名 + Inf2Cat 重签 cat。
- 面板 `Devices.cs` 的 `Backlight`/`FanControl` 设备名改为 `\\.\SwitchFanDriver`；重编译发布，`SwitchCenter.dll` SHA256 `A7355A4BB6E1C70A1942114D6587358FB99CE27EAD4D0BDCC84DE5325DAE2C53`。
- 第二次失败原因：设备名冲突解决后变成 `CM_PROB_FAILED_START`，`OpenSensorStatus=0x80000011 (STATUS_DEVICE_BUSY)`。推测 CPUC 已以 Shared 打开 TMP451 0x4C、而 FAN0 以 Exclusive 打开导致冲突。
  - 已在 DSDT 将 **FAN0 的 I2C1 0x4C 改为 Shared**（与 CPUC 一致），待重启验证。

### 3. I2C5 / 电源键 / RTC

- 从 NS `Tegra210I2c` 1.0.0.12 源码构建 **1.0.0.14**（NS 1.0.0.12 有 PASSIVE_LEVEL 串行化、高精度 FIFO 等待、I2C5 重试和请求 gate）。
- 适配：`tegra_i2c5_gate.h` 的 gate 名改为 `\KernelObjects\SwitchWoaI2c5`（与 `swbatt` 的 `EnsureI2c5Lock` 同名），并保留回退 `\Device\TegraI2c5GateV1`。
- 用 Wide 证书签名 + Inf2Cat；已 `pnputil /add-driver` 预入 DriverStore（`oem9.inf`, 1.0.0.14）；旧 1.0.0.8/1.0.0.13 保留。
- 重新加入 `switchpwrbtn 1.0.4.0`（`oem8.inf`）。

### 4. 传感器

- 在 `SdMmc.c` 的 `SensorPowerOn()` 中补 `I2C2 CNFG` packet mode（`0x400`），I2C2 控制器初始化与 SPI4 时钟/引脚不变。
- I2C 1.0.0.14 同时用于 I2C2；是否解决 Als/Imu 仍待重启验证；若仍失败，下一步需要 UEFI 变量/实测判断是传感器电源（LDO6）还是 I2C2/SPI4 引脚/时钟问题。

## 构建/部署清单

| 项目 | 值 |
|---|---|
| 新 UEFI FD | `TEGRA210_EFI-2400-swoa-adapt-20261222.fd` SHA256 `94E5F17CEFAD0823033FEE1C1F4A4A703A56CD85CA27736C023A347E748D0A1A` |
| 新 bl33 | `bl33-ACPI-SWOA-ADAPT-20261222.bin` SHA256 `4819D1242FD9866999F441C34FEE99F2B387947BEDE4F8F80C8417B581AC40C5`；已写 Switch `D:\wp11\bl33.bin` |
| bl33 备份 | `D:\wp11\bl33-backup-acpi-20261222.bin`（上一版 `8169953C…`）；`D:\wp11\bl33-backup-before-swoa-20261222.bin`（旧稳定 `B2678841…`） |
| switchfan | `D:\wp11\switchfan-adapt-20261222\`；DriverStore `oem4.inf` 1.0.0.35 |
| switchpwrbtn | DriverStore `oem8.inf` 1.0.4.0 |
| tegra210i2c | `D:\wp11\tegra210i2c-v14\`；DriverStore `oem9.inf` 1.0.0.14（旧 oem6 1.0.0.13、oem22 1.0.0.8 保留） |
| 面板 | `D:\wp11\SwitchCenter\SwitchCenter\` 0.19.0（`FileVersion 0.19.0.0`）；最新 DLL `AAFAD6F4…`；备份 `...-backup-20261222-160826`、`...-161231` |
| 桌面快捷方式 | `C:\Users\<user>\Desktop\Switch 控制中心.lnk` → `D:\wp11\SwitchCenter\SwitchCenter\SwitchCenter.exe --open` |
| 开机自启 | `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 的 `SwitchCenter` = `"D:\wp11\SwitchCenter\SwitchCenter\SwitchCenter.exe"`（托盘启动；应用自身“ログイン時に起動”同款） |
| 单实例唤醒 | 新增命名事件 `Local\SwitchWOA.SwitchCenter.Open` / `.QuickMenu`：桌面快捷方式/第二次启动会把请求交给已运行的托盘实例，打开窗口；已验证“隐藏到托盘 → 再次启动 → 窗口恢复，进程仍 1 个” |

## 重启后验证

```powershell
# GPU 必须恢复 OK（不应再有 Problem 12 / 0xC0000018）
Get-PnpDevice -PresentOnly | ? InstanceId -match 'SWOA0(101|201|401|601|701|801|901)|SWOA0F01' | sort InstanceId | ft Status,Problem,FriendlyName,InstanceId
# I2C 全部 1.0.0.14
Get-CimInstance Win32_PnPSignedDriver | ? DeviceID -match 'SWOA0201' | ft DeviceID,DriverVersion,InfName
# fan / pwrbtn / rtc / sensor
Get-Service switchfan,switchpwrbtn,switchcpu,switchrtc,switchsensor | ft Name,Status
foreach($s in 'switchfan','switchpwrbtn','switchrtc','switchsensor'){ "--- $s"; Get-ItemProperty "HKLM:\SYSTEM\CurrentControlSet\Services\$s\Parameters" -ErrorAction SilentlyContinue | Select-Object * -ExcludeProperty PS* | fl }
# fan 设备名
Get-PnpDeviceProperty -InstanceId 'ACPI\SWOA0401\0' -KeyName DEVPKEY_Device_DriverVersion
# panel: 亮度/风扇应能打开 \\.\SwitchFanDriver（桌面快捷方式）
```

## 回滚

- UEFI：`bl33-backup-acpi-20261222.bin`（保留 GPIO/CPU/RTC 等节点但 GPU 冲突版）或 `bl33-backup-before-swoa-20261222.bin`（完整旧稳定版）。
- 面板/驱动：旧包仍在 DriverStore；面板备份 `...-160826`。

## 第二轮重启验证（16:22 启动，bl33 `4819D124…`）

### 已恢复/已正常

- **GPU**：`ACPI\SWOA0F01\0` = OK（`CM_PROB_NONE`），资源冲突消失；`Dock` 链路工作。
- **风扇**：`switchfan` Running，`OpenSensorStatus=0`、`TempSoC=43`、`TempBoard=36`、`Duty=55`、`FanGuard=0`、`Runs=50`；TMP451 可读，FAN0 Shared 生效。
- **开机自启**：SwitchCenter 16:24:33 自动启动（PID 6424）；`HKCU\...\Run\SwitchCenter` 已生效；桌面快捷方式 + 单实例 IPC 已验证“隐藏 → 再次启动 → 窗口恢复且仍 1 个进程”。
- CPU/GPIO/RTC/sensor 服务均 Running（RTC/sensor 功能见下）。

### 尚未完成

- **I2C**：`SWOA0201\1` = 1.0.0.13；`\2` 已更新到 1.0.0.14 但处于 `CM_PROB_WILL_BE_REMOVED`（等待重启完成）；`\5` 仍是 1.0.0.8。`pnputil /delete-driver` 与 `devcon update` 在 I2C5 上都会挂起（PnP 删除请求超时），必须重启完成。
- **电源键**：仍绑定旧 `1.0.0.9`（oem18），`CM_PROB_FAILED_START`、`FirstReadStatus=0xC00000B5`；新 1.0.4.0（oem8）已在库，待 I2C5 更新后切换。
- **RTC**：Running，但 `FirstReadStatus=0xC00000B5`（I2C5 旧驱动）。`switchcpu` 同样 `CurrentMv=0`。
- **传感器**：Running 但 `AlsPartIdStatus=0xC000000E`、`ImuWhoAmI=0`；I2C2 尚未真正切到 1.0.0.14，SPI4 供电/时钟仍待验证。
- **风扇用户态节点**：`\Device\SwitchFanDriver` 存在，但驱动的 `\DosDevices\SwitchFanDriver` 在会话内不可见；已验证可在进程内 `DefineDosDevice(DDD_RAW_TARGET_PATH, "SwitchFanDriver", "\\Device\\SwitchFanDriver")` 后打开。面板 `Devices.Native` 已加该映射并部署（DLL `355D02A1…`，PID 5336），亮度/风扇按钮应可用。

### 下一步

1. 重启一次，完成 I2C2 的 pending 删除和 I2C5 的 1.0.0.14 切换；再验证 RTC/电源键/ALS。
2. 若 I2C5 切换后电源键仍失败，用 `devcon update` 显式切到 `switchpwrbtn 1.0.4.0`（必要时先清旧包）。
3. 若传感器仍失败，再单独排查 I2C2/SPI4 的 UEFI 上电（可能需要 UEFI 变量/读回诊断）。
