# swrail 合并 SwitchJOY 0.6.0 完整底座（2026-12-22）

## 结论

- 我们的 `swrail` 已并入上游 **SwitchJOY 0.6.0** 完整源码（`hayato41200/Windows-for-Switch-Drivers` 的 `drivers/SwitchJoy`），升级为 **0.7.0.0**。
- 保留 `swrail` / `swrailsvc` 身份；SwitchCenter 已同步改为读取 `Services\swrail\Parameters`、`swrailsvc`，面板的 Joy-Con 状态、电池、颜色、通知、自动配对、快捷菜单独占输入都按上游 ABI 调用。
- 上游的 **GPIO 实时插拔检测** 是本次合并的核心：`Detect()` 读 PE6（左）/PH6（右）TX 线电平，未连接时每 500 ms 检测，连接后 100 ms 无应答再检测；`Detected/Connected/Attaches` 写入 `Parameters`。
- 旧 `swrail` 鼠标 HID 版本保留在 `src/swrail/pre-merge-20261222/`；面板的鼠标模式仍走 XInput（`PadMouse`），不需要驱动级鼠标。

## 源码/构建

- 源码：`publish/Switch-OLED-WoA/src/swrail/`
  - `swrail.c` ← 上游 `SwitchJoy/src/switchjoy.c`（改 service/registry 身份为 swrail，版本 0.7.0，其余底座逻辑保留）
  - `swrailsvc.c` + `pattern.h` + `wireless.h` ← 上游 `service/`
  - `swrail.inf` ← 上游 `switchjoy.inf`（`ACPI\NVDA0100`，服务 `swrail` + `swrailsvc`）
  - `build-swrail.ps1`：clang-cl/lld + WDK 10.0.26100 + MSVC ARM64 库，wide.pfx 签名
- 产物：`F:\switch-woa\build\swrail-merge-20261222`
  - `swrail.sys` 57,248 B SHA256 `7B19E362454321C5C87746AD4DAD36DED2BA1E37D0E5D222BA946DC79C13053B`
  - `swrailsvc.exe` 172,960 B SHA256 `AE03F8069D92F4C8DB649BC707EF11B492246EDCD4BD5C84F1C25BE678761339`
  - `swrail.cat` 2,834 B SHA256 `CB91C4C01518220B66D6D79B4952A5193EAEB5DF3BFDAF8F3520FE6D8BC59301`
- 构建：`powershell -File src\swrail\build-swrail.ps1`，退出码 0。

## 面板改动

`app/SwitchCenter/src`：
- `Notices.cs`：`DriverTrace.Get("switchjoy",…)`→`"swrail"`；`DriverKey`/`Available`→`swrail\Parameters` / `swrailsvc`；`StateKey` 保持 `SOFTWARE\SwitchWOA\JoyCon`。
- `QuickMenu.cs`：Joy-Con 电池/无线读取改 `swrail`；PadHold 的 GUID/IOCTL 不变。
- `MainForm.cs` / `LangZh.cs`：帮助文案改为 `swrail 0.7.0`，中文词典同步。
- 构建 0 警告 0 错误；新面板发布到 `F:\switch-woa\build\upstream-20261221\publish-swrail`。

## 部署状态（需要重启 Switch 完成）

1. 已上传并安装 `swrail.inf`（DriverStore `swrail.inf_arm64_b89f18aec5b2eccb`，版本 0.7.0.0）。
2. 删除旧 `switchjoy` 设备/驱动包时，`pnputil /remove-device 'ACPI\NVDA0100\1'` 返回 **3010（需重启）**；设备节点已不可见，ACPI 重新扫描未恢复。**重启 Switch 后 ACPI 会重新枚举 `NVDA0100`，届时应绑定 swrail。**
3. 旧 `switchjoy`/`switchjoysvc` 服务已删除（启用待重启清理）；已预创建 `HKLM\SYSTEM\CurrentControlSet\Services\swrail\Parameters` 的 `AutoPair=0`、`WirelessPad=0`。
4. 新面板已部署到 `D:\wp11\SwitchCenter\SwitchCenter\`，`Language=zh`；旧面板备份 `D:\wp11\SwitchCenter\SwitchCenter-backup-20261222-151459`；旧驱动与参数备份 `D:\wp11\backup\switchjoy-20261222-1535`。
5. **重启前 Joy-Con 输入不可用**（旧设备节点已移除，新驱动待重新枚举）。

## 重启后验证

```powershell
Get-PnpDevice -InstanceId 'ACPI\NVDA0100\1' | fl Status,Problem,FriendlyName
Get-CimInstance Win32_PnPSignedDriver | ? DeviceID -match 'NVDA0100' | fl DeviceName,DriverVersion,InfName
Get-Service swrail,swrailsvc | ft Name,Status,StartType
Get-ItemProperty 'HKLM:\SYSTEM\CurrentControlSet\Services\swrail\Parameters' | fl Version,L_Detected,L_Connected,R_Detected,R_Connected,L_Battery,R_Battery,Attaches,Stage,Gamepad,XInput
```

- 预期：设备 `OK`、`DriverVersion=0.7.0.0`；`swrail`/`swrailsvc` Running；`L_Detected=1,R_Detected=1,L_Connected=1,R_Connected=1`（两边 Joy-Con 插着时）。
- 打开 SwitchCenter → 控制器页应显示两只 Joy-Con 电量；快捷菜单（长按 HOME）应能打开并独占输入；拆/装 Joy-Con 时 `Detected/Connected/Attaches` 变化，面板通知/状态更新。
- 若重启后设备仍未绑定：`pnputil /add-driver C:\Windows\Temp\swrail\swrail.inf /install`，必要时 `pnputil /scan-devices`。

## 回滚

- 面板：把 `D:\wp11\SwitchCenter\SwitchCenter` 改名，还原 `SwitchCenter-backup-20261222-151459`。
- 驱动：卸载 swrail（`pnputil /delete-driver oem1.inf /uninstall /force`），用备份 `D:\wp11\backup\switchjoy-20261222-1535` 或上游 `SwitchJoy` 包重装 `switchjoy`，需要重启重新枚举。
- 旧面板（switchjoy 版本）备份对应的驱动是 `switchjoy 0.6.0`；只回滚面板而不回滚驱动会读不到 Joy-Con。

## 待做

- 重启后按上面清单验证；用户拆装 Joy-Con 验证热插拔实时检测和面板通知。
- 如需驱动级鼠标模式，可把 `pre-merge-20261222/swrail.c` 的鼠标/键盘 HID 逻辑再移植到合并版（面板当前已用 XInput 鼠标模式，非必需）。

## 重启后验证结果（2026-12-22 15:22）

- 用户 15:18 重启；`ACPI\NVDA0100\1` = `OK / CM_PROB_NONE`，`DriverVersion=0.7.0.0`，`InfName=oem1.inf`。
- `swrail` Running/Manual，`swrailsvc` Running/Automatic；旧 `switchjoy`/`switchjoysvc` 已不在服务列表。
- `swrail\Parameters`：`Version=1792 (0x700)`、`AutoPair=0`、`WirelessPad=0`、`XInput=1`、`L_Detected=1`、`L_Connected=1`、`R_Detected=1`、`R_Connected=1`、`L_Battery=8`、`R_Battery=8`、`L_Attaches=2`、`R_Attaches=1`、`L_Inits=10`、`R_Inits=11`。
- 面板已启动，中文界面；最终版左侧导航为 概览 / 性能 / 显示 / 控制器 / 快捷菜单 / 电源 / 日志，**“驱动”父级页已整体删除**。截图：`F:\switch-woa\build\upstream-20261221\screenshot-swrail-panel-2.png`。
- 新面板备份：`...\SwitchCenter-backup-20261222-152550`（上一版仍含驱动页），`...151956` 为 swrail 首版，`...151459` 为旧 switchjoy 版。

### 删除整个“驱动”父级页（用户要求）

- `MainForm.cs`：不再把 `BuildDrivers()` 加入 `pages`/导航，导航项“驱动”及整页（更新卡片、驱动表、GitHub 登录、固件导入、发布链接、UEFI/SD loader 更新入口）全部不可见；`LoadDrivers` 的页面切换分支一并移除。
- 同时清理其余页面里“去驱动选项卡安装/更新”的提示：GPU 驱动/固件、电源键驱动的提示不再引用已删除的页面；`GpuAccel.cs`、`GpuDesktop.cs`、`MainForm.cs`、`LangZh.cs` 同步修改，并去掉因此产生的重复中文词典键。
- 构建 0 警告 0 错误；`SwitchCenter.dll` SHA256 `FA06C3F3911036425D3A916B17BE3277E489A9365F95D81129C009168B0B186F`（Switch 上一致）。
- 旧 `BuildDrivers` 等构造代码暂时保留为不可达代码，方便以后恢复；UI 上已完全移除。
