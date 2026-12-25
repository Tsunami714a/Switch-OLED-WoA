# 补齐 SWOA ACPI 节点 / 启用已有驱动（2026-12-22）

目标：启用 `switchfan / switchcpu / switchpwrbtn / switchrtc / switchsensor / tegra210gpio`，不做 `switchdisplay / switchgpu` 二选一显示栈。

## 做了什么

### 1. DSDT 增加 ACPI 设备（`NintendoSwitchPkg/AcpiTables/Dsdt/Dsdt.asl`）

从 `F:\switch-woa\repos\winx\AcpiTables\Dsdt\Dsdt.asl` 移植设备块，追加到当前 DSDT 的 `Scope(_SB)` 末尾：

| ACPI 设备 | HID | 资源 | 对应驱动 |
|---|---|---|---|
| `GPI0` | `SWOA0101` | GPIO 0x6000D000 + 8 个 GIC SPI | tegra210gpio 1.0.1.0 |
| `I2C2` | `SWOA0201` UID 2 | 0x7000C400, GSI 0x74 | 光线传感器 I2C 通道 |
| `I2C5` | `SWOA0201` UID 5 | 0x7000D000, GSI 0x55 | CPU / RTC / 电源键 |
| `FAN0` | `SWOA0401` | PWM 0x7000A000 + TMP451 I2C1 0x4C | switchfan |
| `CPUC` | `SWOA0701` | CAR 0x60006000 + MAX77621 I2C5 0x1B + TMP451 I2C1 0x4C | switchcpu |
| `RTC0` | `SWOA0801` | MAX77620 RTC I2C5 0x68 | switchrtc |
| `PWRB` | `SWOA0601` | MAX77620 I2C5 0x3C | switchpwrbtn |
| `SENS` | `SWOA0901` | SPI4 0x7000DA00 + BH1730 I2C2 0x29 | switchsensor |

- 触控保持原样：`TCH1`（`SWTS0001`）+ `swhid`，**没有**添加 `SWOA0501`/`TCH0`，避免和现有触控驱动冲突。
- 原有 `GPIO`（`SWOA0E13`，KMD 的 HPD 引脚信息）保留，与新 `GPI0` 并存。
- 编译结果：`iasl` 0 错误；反汇编确认 8 个新 Device 和 HID 都在 AML 里。

### 2. UEFI 传感器上电（`NintendoSwitchPkg/Drivers/SdMmcDxe/SdMmc.c`）

- 新增 `SensorPowerOn()`，在 `TouchPowerOn()` 之后调用（winx UEFI R379 的等价最小实现）：
  - GEN2_I2C（PJ2/PJ3）→ I2C2，SPI4（PC5/PC6/PC7/PD0）→ 控制器；
  - 打开 I2C2（CLK_M）和 SBC4/SPI4（PLLP/100）时钟；
  - I2C2 控制器基础初始化；LDO6 已由 `TouchPowerOn()` 打开。
- 没有改显示/GPU/KMD/UMD 相关代码。

### 3. 构建与部署

- 构建 VM：`/home/builder/edk2xx`（QEMU Ubuntu 22.04，GCC 11.4，`run-aggressive.sh`）。
- 构建日志：`/home/builder/aggressive.log`，`RC=0`，DSDT AML 3261 B / 166 named objects / 863 ASL lines。
- 新 FD：`F:\switch-woa\build\uefi-u14\TEGRA210_EFI-2400-swoa-20261222.fd`
  - SHA256 `284E6FE052CC3D6F13F4697A1C9AA43C982C80574D003EC7B27BCF970E3A2AB9`
- 新 bl33：`F:\switch-woa\build\uefi-u14\bl33-ACPI-SWOA-20261222.bin`
  - 923568 B（6064 B 原 WPSHIM01 头 + 917504 B 新 FD），SHA256 `8169953C50F66276C766B661AF208A43AE5DF93B6E84EED0952C93599845DF83`
  - 已部署到 Switch `D:\wp11\bl33.bin`，并核对了哈希。
- 旧 bl33 备份：`D:\wp11\bl33-backup-before-swoa-20261222.bin`（SHA256 `B267884125350EDC65B36CA0C140FB37FCB7E9829BF8F0867DE953929FFCC95D`）。

### 4. 驱动包

- 已通过 `pnputil /add-driver ... /install` 加入 DriverStore（旧包仍保留作回退）：
  - `switchcpu 1.0.0.6`（上游）→ `oem3.inf`
  - `switchfan 1.0.0.5`（上游）→ `oem4.inf`（注意：现有 `1.0.0.34` 版本号更高，Windows 仍会优先选 1.0.0.34；1.0.0.5 作为回退备选）
  - `tegra210gpio 1.0.1.0`（上游）→ `oem5.inf`
  - `switchpwrbtn 1.0.4.0`（上游）→ `oem6.inf`
- 不动的驱动：`switchrtc 1.0.0.5`、`switchsensor 1.0.0.2`（我们的版本已高于上游）、`switchfan 1.0.0.34`（首次启用先用它）、`swhid` 触控、`swrail 0.7.0`。
- 没采用 NS 的 `switchfan 1.0.0.39`：其 `.sys` 未签名（NS 目录里也没有 `.cat`），Windows 不会加载。
- 驱动包暂存路径：Switch `D:\wp11\drivers-swoa-20261222\`。

## 重启后验证清单

```powershell
# ACPI 设备/驱动
Get-PnpDevice -PresentOnly | ? InstanceId -match 'SWOA|NVDA0100' | sort InstanceId | ft Status,Class,FriendlyName,InstanceId
Get-CimInstance Win32_PnPSignedDriver | ? DeviceID -match 'SWOA0(101|401|601|701|801|901)|NVDA0100' | ft DeviceName,DriverVersion,InfName,DeviceID

# 服务与参数
Get-Service switchfan,switchcpu,switchpwrbtn,switchrtc,switchsensor,tegra210gpio,swrail,swrailsvc | ft Name,Status,StartType
$k='HKLM:\SYSTEM\CurrentControlSet\Services'
foreach($s in 'switchfan','switchcpu','switchpwrbtn','switchrtc','switchsensor'){ if(Test-Path "$k\$s\Parameters"){ "--- $s"; Get-ItemProperty "$k\$s\Parameters" | Select-Object * -ExcludeProperty PS* } }

# 面板/功能
# - 性能页：CPU 频率/曲线；风扇转速/温度
# - 电源页：电源键动作、重启到 hekate/Windows
# - 传感器：自动亮度/自动旋转
# - 插拔 Joy-Con 仍正常；dock 显示仍正常
```

## 回滚

- UEFI：把 `D:\wp11\bl33-backup-before-swoa-20261222.bin` 覆盖回 `D:\wp11\bl33.bin`，重启。
- 驱动：新包 `oem3..6.inf` 可在设备管理器中回退/卸载；旧版本仍在 DriverStore。未改动现有 `switchfan 1.0.0.34` / `switchrtc` / `switchsensor` / `swhid` / `swrail` 的部署文件。
- 改 DSDT 前备份在 VM：`/home/builder/Dsdt.asl.pre-swoa-20261222.bak`；`SdMmc.c` 备份 `/home/builder/SdMmc.c.pre-sensor-20261222.bak`。
