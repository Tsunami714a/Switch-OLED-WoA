# Switch OLED WoA 项目进度报告

> **历史阶段报告（2026-12-26 整理）**：下方保留了 12/22–12/26 收尾阶段的原始进度口径，其中“下一个目标：一键刷机工具”等在当日晚些时候已完成。**底座 USB hub（键鼠/U盘）与直插 USB-C OTG 已按用户实机确认可用**；下方旧排查中的“未枚举/未通”均为历史。GPU Code 43、WiFi/XUSB SD3、最终 UEFI 与一键刷机实机结果见 [`uefi-sd3-rail-20261226.md`](uefi-sd3-rail-20261226.md) 和根目录 [`STATUS.md`](../STATUS.md)。

**日期**：2026-12-26（同步到仓库版；实时热插拔已完成并实测；经典 NVCP 实验结论已记录）  
**对象**：用户与仓库读者（已脱敏）  
**状态**：功能开发进入尾声，当前在“收尾 / 验收”阶段。

---

## 一、一句话结论

掌机日用基线（开机、GPU/60FPS、电池/充电、音频、WiFi、蓝牙、触控、Joy-Con 热插拔、风扇温控、CPU 配置、面板中文/自启）已基本达成；底座 HDMI 1080p、底座 USB、OTG 直插、冷启动按你的确认也已可用。

**已完成的主功能**：底座视频实时热插拔检测 / 自动切屏（12/26 已在 Switch 上实测，用户确认可用）。

**下一个目标**：一键刷机工具（内置 UEFI + 全部驱动、可设置 Windows 分区大小、选内存卡后自动刷系统与驱动）；之后做最终回归 / 发布。

**已验证不可行**：经典 NVIDIA 控制面板（391.35 旧版）需要 NVIDIA 显示驱动栈；仅靠安装 + 改设备标记无法让运行时正常工作。

**可放缓 / 暂缓**：亮度（12/25 用户决定先放放）、I2C5、电源键、RTC、传感器（传感器可有可无，电源键可放缓）。

之后就是一键刷机工具、全面回归、更新文档、提交发布。

---

## 二、当前实机状态（最新实机采样：2026-12-22 16:44；12/25 未做新采样）

> 说明：12/25 同步时 SSH 未能连上设备，因此未做新的实机采样；以下状态来自 12/22 最后一次验证。12/25 用户决定：亮度先放放，其余驱动收尾项继续放缓。

### 2.1 已正常

| 项目 | 当前状态 |
|---|---|
| GPU / 显示 | `ACPI\SWOA0F01` = OK；CPUC/GPU 资源冲突已消除；KMD 正常运行 |
| 风扇 / 温度 | `switchfan` Running；`OpenSensorStatus=0`；最新采样 43℃ / 42℃，`Duty=55`，`Runs=123`，`FanGuard=0`（此前 45–46℃ / 43–44℃、Duty 69） |
| CPU | `switchcpu` Running；`CurrentKhz=2400000` |
| GPIO | `tegra210gpio` Running，`ACPI\SWOA0101` OK |
| RTC | `switchrtc` Running；当前首读仍为 `0xC00000B5`（见未完成） |
| 传感器 | `switchsensor` Running；但 ALS/IMU 均无数据（见未完成） |
| Joy-Con | `swrail 0.7.0` Running；左右 Joy-Con 在线，热插拔已由你确认 |
| 面板 | SwitchCenter **0.19.0**，中文界面；桌面快捷方式、开机自启、单实例唤醒已做好并验证；最新开机 16:41 登录、**16:43:09 面板自动启动（PID 4528，session 1）**；**风扇转速调节按用户确认可用**；**亮度滑块可拖动但实际不调光（已放放，见 2.4）** |
| UEFI | 已部署待重启：`D:\wp11\bl33.bin` = `DF3FAC40…`（背光 PWM0 路由修复）；采样时运行中为 `4819D124…` |
| 底座 USB / OTG / 1080p 冷启动 | 按你的确认：可用 |

### 2.2 驱动版本快照

| 设备 | 当前绑定 | 备注 |
|---|---|---|
| `ACPI\SWOA0101` GPIO | `1.0.1.0`（oem5） | OK |
| `ACPI\SWOA0201\1` I2C1 | **`1.0.0.14`**（oem9） | OK |
| `ACPI\SWOA0201\2` I2C2 | **`1.0.0.14`**（oem9） | OK（已切新） |
| `ACPI\SWOA0201\5` I2C5 | **`1.0.0.8`**（oem22） | 仍是旧驱动，未切成功 |
| `ACPI\SWOA0401` FAN0 | `1.0.0.35`（oem4） | 正常；设备名 `SwitchFanDriver` |
| `ACPI\SWOA0601` PWRB | `1.0.4.0`（oem8） | 已绑定新包，但仍 `FAILED_START` |
| `ACPI\SWOA0701` CPUC | `1.0.0.6`（oem3） | OK |
| `ACPI\SWOA0801` RTC0 | `1.0.0.5`（oem19） | Running，首读失败待查 |
| `ACPI\SWOA0901` SENS | `1.0.0.2`（oem20） | Running，无数据 |
| `ACPI\SWOA0F01` GPU | `0.1.0.213`（oem26） | OK |
| `tegragpurender` KMD | `0.1.0.213` | 运行正常 |

### 2.3 未完成 / 当前问题（电源键、传感器、I2C5 已可放缓）

1. **I2C5 仍是 1.0.0.8**
   - I2C1、I2C2 已到 `1.0.0.14`；I2C5 没切成功。
   - 原因：I2C5 被 swbatt/PMIC、KMD、switchcpu/rtc/pwrbtn 等多方使用；`pnputil` / `devcon` 更新到 I2C5 时会卡在 PnP 删除请求超时，只能重启完成，但上次重启后 I2C5 仍回落到 1.0.0.8。
   - 这是**当前电源键/RTC 失败的直接原因**。

2. **电源键**：`ACPI\SWOA0601` 已是 `1.0.4.0`，但 `CM_PROB_FAILED_START`；`FirstReadStatus=0xC00000B5`（I2C5 读失败），`Suspended=1`。

3. **RTC**：`switchrtc` Running，但 `FirstReadStatus=0xC00000B5`；等 I2C5 更新后再验证。

4. **传感器**：`switchsensor` Running，但：
   - `AlsPartIdStatus=0xC000000E`（读不到 BH1730）
   - `ImuWhoAmI=0`、`ImuStartStatus=0xC0000182`
   - I2C2 已经切到 1.0.0.14，但 ALS 仍失败；SPI4 的 IMU 也失败。
   - 下一步需确认 UEFI 的 I2C2/SPI4 上电（LDO6 是否真的在、引脚/时钟是否正确），可能要做读回诊断。

5. **风扇用户态节点**
   - 驱动本身正常；但 `\DosDevices\SwitchFanDriver` 在用户会话里不可见，`\\.\SwitchFanDriver` 打不开。
   - 已在面板里用 `DefineDosDevice(DDD_RAW_TARGET_PATH, "SwitchFanDriver", "\\Device\\SwitchFanDriver")` 映射，实测可打开 `\Device\SwitchFanDriver`。
   - 面板最新 DLL 已部署（`355D02A1…`）；亮度/风扇滑块是否恢复，需你在面板里点一下确认。

6. **面板自启：已确认**
   - 本次启动（16:40:35）：16:41 登录，16:43:09 SwitchCenter 自动启动（PID 4528，session 1）；`HKCU\...\Run\SwitchCenter` 生效。
   - 此前 16:22 那轮也验证过自动启动；桌面快捷方式 + 单实例唤醒（隐藏到托盘后再次启动可恢复窗口，进程仍 1 个）已验证。
   - 风扇转速调节按用户确认可用；亮度滑块见 2.4（12/25 已决定先放放）。

### 2.4 亮度调节无效（用户更正）

- 现象：面板亮度滑块可以拖动，但屏幕亮度不变。
- 已确认：
  - 面板能打开 `\\.\SwitchFanDriver`（否则滑块会被禁用）；
  - 直接向 switchfan 发 brightness IOCTL 可以成功写入并更新 `Parameters\Brightness` / `BacklightDuty`（实测 set 128 / 200 / 255 均生效）。
- 根因：我们的自定义 UEFI 之前只初始化了风扇 PWM1，**没有做 R376 的背光 PWM 路由**：
  - `PWM_CSR_0` 未设；
  - `LCD_BL_PWM`（PV0）没有切到 PWM0（仍是 GPIO）。
  - switchfan 写 `PWM_CSR_0` 时，背光引脚不走 PWM0，所以屏幕亮度不变。
- 修复：已向 `SdMmc.c` 加入 `BacklightPwmStart()`（按 winx R376：PWM0 duty 255、PV0 → PWM0、PV0 设为 SPIO），重新构建并部署：
  - 新 bl33 `DF3FAC40…`；旧 `4819D124…` 备份在 `bl33-backup-adapt-20261222.bin`。
  - 原计划重启后确认亮度滑块实际调光；**12/25 用户决定先放放**，此项暂缓，UEFI 修复已部署但未做重启验证。

7. **历史遗留黄叹号**（不是这次引入）：`SWOA0D02/0E01/0E11/0E12/0E13`，属于早期设备节点，不影响当前功能。

---

## 二·续、2026-12-26 更新

### 实时热插拔（已上线 / 实测）

- `run_auto_dock.ps1` 改为常驻 watcher；`osenum.ps1` 增加 `-Fast`；`install-autodock.ps1` 重装时清理旧 watcher。
- 插入/重插：底座在线（`DockDpUp=1` 且 `DockHpd/DockOnline/DockConnected` 任一为 1）稳定 0.25 s → apply；显示器休眠（HPD=0，online/connected=1）也会 apply，不再强制开关显示器。
- 拔出：DpUp/online/connected 掉 1.5 s → revert。
- 实测日志（2026-12-26 02:45–02:47）：首次切换 2.93 s；拔出后 revert 5.33 s（含 KMD 残留/保存配置恢复）；重插后 HPD 边沿 → selected 4.41 s。
- 用户确认热插拔可用；`auto_dock.log` 保留在 Switch `C:\Users\Public\osenum\`。

### 经典 NVIDIA 控制面板实验（A 路线，已判定不可行）

- 使用 NVIDIA 391.35 官方包内的 NVCP 8.1.940（x64，NVIDIA 有效签名）；直接运行在 `NVCPL.DLL` 0x6f8af 崩溃（0xC0000005）。
- 给 GPU 加假 `PCI\VEN_10DE&CC_0300/0302`（HardwareID/CompatibleIDs）：安装器遥测能看到 GPU，但 `BuildSelectedItemsFromDrivers` 仍跳过 `ACPI\SWOA0F01\0`，安装失败 0xe0e00052。
- 进一步绕过安装器：删除 `!INSTALL`/决定文件列表/依赖驱动的 NVI 阶段，手工补齐 Display/System32 DLL，安装器最终 `exit 0`、`Display.ControlPanel installResult=1`；NVCP 客户端、Display DLL、System32 DLL、部分注册表已装入。
- 运行时崩溃链：0x6f8af（日志全局空）→ 补丁绕过 → 0x1ee432（COM 接口空）→ 补丁绕过 → 0x2252ae（`NvCpl`/`NvXDBat` 接口空）。加载了 `nvxdbat.dll`/`nvxdplcy.dll`，但没有 `nvapi64`/`nvsvc`/`nvlddmkm`。
- 结论：**安装器和前两个空指针可以骗过；第三个开始需要真实 NVIDIA 显示驱动/COM/NVAPI 对象**。继续只能伪造整层驱动接口，性价比低。
- 现场已清理：`Program Files\NVIDIA Corporation`、`HKLM\SOFTWARE\NVIDIA Corporation`、CLSID、`System32` 新增 nv* 文件、打过补丁的 `NVCPL.DLL` 全部删除；GPU `HardwareID/CompatibleIDs` 已还原，`ACPI\SWOA0F01` 为 OK。

### 其他

- 热插拔后出现“未知 USB 设备”：定位为底座内部 `USB 10/100/1000 LAN`（057E:201B，无驱动）与 `Billboard Device`（057E:200A，WINUSB 启动失败）；hub `057E:200C` 正常。按用户决定不处理网口。
- 测试文件：`C:\Users\Public\nvcp391`（247 MB）和 `D:\wp11\nvcp-*` / `nvcp-installed-*` 日志保留，可后续清理。

### ARM64EC UMD（打通，2026-12-26 03:54 实测）

- 方案：**ARM64X 纯转发器**（`TegraGpuD3DVk.dll`）按调用方架构转发到 `TegraGpuD3DVk_arm64.dll`（DWM/桌面）或 `TegraGpuD3DVk_arm64ec.dll`（x64 程序）。
- 关键修复：EC UMD 之前 `/MT` 静态链接了 ARM64 的 libcmt（在 x64 进程 DllMain 崩溃）；改为 `/MD` + 安装 ARM64 VC++ Redistributable（提供 ARM64X `vcruntime140`/`msvcp140`）；`tgd3d_trace.cpp` 在 ARM64EC 下禁用 ETW trace；EC UMD 加载独立 `libvulkan_nouveau_ec.dll`（x64 ICD）。
- 实测：x64 `d3d11-probe-x64.exe` 成功枚举 Tegra 适配器、`D3D11CreateDevice`（feature 0xb000）、创建 RT、Clear、Copy、Map 回读（`pixel 0000ffff`），退出 0；加载模块为转发器 + `TegraGpuD3DVk_arm64ec.DLL`；DWM 仍稳定加载转发器 + `TegraGpuD3DVk_arm64.DLL` + ARM64 `libvulkan_nouveau.dll`。
- 尚未做：重启/冷启动验证、清理调试日志、固化进驱动 INF/安装器/一键刷机包。详见 `notes/arm64ec-umd-20261226.md`。

### 无 Debug UEFI（已构建，2026-12-26）

- 基于当前最新源码（ACPI SWOA/U14/backlight）在 `/home/builder/edk2xx` 重建 **RELEASE + `-D CLEAN_BOOT` + `GENFW_FLAGS=-z`**。
- 去掉：EarlyMark 方块、SdMmc 诊断方块、串口 Debug（DebugLib/SerialPortLib 均 Null）、Debug PCD、PE Debug Data/路径/时间戳；模块大小不变。
- FD `C91EAB8B…`，bl33 `6E8E1BD8…`；已放入刷机工具 payload 和 Switch `D:\wp11\bl33-clean-20261226.bin`；**未实机重启验证**，当前活动 bl33 未改。详见 `notes/uefi-clean-20261226.md`。

### 一键刷机工具（VHD 冒烟通过，2026-12-26）

- 位置：`F:\switch-woa\build\flasher\`（`SwitchWOAFlasher.exe` + `payload/`：clean UEFI、Hekate/EFI/wp11、Windows 11 Pro 23H2 WIM、全部当前驱动/EC UMD/VC 运行库、wimlib/fat32format、首次开机 SetupComplete 驱动安装脚本）。
- 已实现：选盘、设置 Windows 分区大小、MBR `SWOA`、FAT32（fat32format 大分区）+ NTFS、复制启动文件、bcdedit 绑定、WIM apply、驱动/Setup 复制；GUI + CLI。
- 2026-12-26 追加：GUI **只显示内存卡**（排除内置盘/移动硬盘）；新增 **使用现有分区（不重新分区）** 模式（选 FAT32 启动分区 + NTFS Windows 分区，只格式化 Windows 分区）；新增 **镜像选择**（WIM/ESD + 版本列表，默认自带 23H2 Pro）。
- 2026-12-26 追加：镜像支持 **ISO**（自动挂载、读取 sources\install.wim/esd、复制 autounattend.xml）；默认镜像改用用户提供的 `Windows11-arm64.iso`；映射 `autounattend.xml` 到 Windows\Panther；增加首次登录 `RunOnce` 兜底 + `install.done` 幂等；**内置全部 osenum 底座脚本**（13 文件）到 `payload/setup/osenum/`，首次开机复制到 `C:\Users\Public\osenum` 并注册/启动 `OsEnumAutoDock`。
- 2026-12-26 追加：**内置 SwitchCenter 控制面板**（已替换为卡上最新工作版 `AAFAD6F4…`，含中文/swrail/风扇设备修复；222.7 MB）到 `payload/setup/SwitchCenter/`；首次开机复制到 `C:\SwitchWOA\SwitchCenter`、HKLM Run 登录自启、公共桌面快捷方式、默认用户 Language=zh。
- 2026-12-26 追加：刷机工具新增**默认开启测试模式**选项（GUI 复选框默认勾选；后端部署完镜像后显式写 BCD `testsigning`/`nointegritychecks`；`testmode.on/off` 标记；`--no-test-mode` 可关闭）；VHD 实测默认 `Yes/Yes`、关闭后 `No/No`。
- 2026-12-26 追加：**跳过 OOBE + 自动注册全部 APPX**：`autounattend.xml` 同时放 `Windows\Panther` 与 `Windows\System32\Sysprep`；离线写 `AutoAdminLogon`/`DefaultUserName=Administrator` 兜底；首次登录 `RunOnce` 执行 `register-appx.ps1`（`Get-AppxPackage -AllUsers` 逐个 Register，日志 `appx.log`、标记 `appx.done`）。
- VHD 验证：140 GB/80 GB VHD 上分区/格式化/BCD/WIM apply 全部成功；现有分区模式（20 GB FAT32 + 40 GB NTFS）不重新分区、仅格式化 Windows 分区并成功 apply Enterprise 镜像（`--image-index 1`）；`--skip-windows` 校验 clean bl33、BCD、setup payload；测试 VHD 已清理。
- 未验证/限制：未在真实 Switch 整卡启动；首次开机 OOBE 与驱动安装脚本、clean UEFI 需实机验收；当前为全新刷写（会清空 emummc/Switch 数据），不含 Atmosphere/emuMMC。详见 `build/flasher/README.md`。

---

## 三、今天完成的工作

1. **SwitchCenter 汉化**：日/英/中三语，注册表 `Language=zh`；335 条中文词典，全部动态文案已补齐。
2. **删除“驱动”父级页**：左侧导航不再有“驱动”；更新卡片、驱动表、GitHub 登录、固件导入、UEFI/SD loader 入口一并移除；其他页面中“去驱动页安装”的提示也改掉了。
3. **swrail 合并**：从上游 SwitchJOY 0.6.0 完整底座合并到我们的 `swrail 0.7.0`；GPIO 热插拔实测通过；旧 switchjoy 服务/包已移除。
4. **驱动差距审计**：按上游 `2026.12.21.1` + NS 仓库对比本机，确认缺失/未启用/版本落后清单。
5. **ACPI 节点补齐**：新增 `GPI0 / I2C2 / I2C5 / FAN0 / CPUC / RTC0 / PWRB / SENS`，保留触控 `swhid`，不动显示/GPU 栈。
6. **第一轮适配**：GPU 与 CPUC 资源冲突、风扇与 swbatt 的 `\Device\SwitchBacklight` 名称冲突、I2C5、传感器等问题定位。
7. **第二轮适配**：
   - CPUC CAR 窗口由 `0x1000` 缩到 `0x100`，解决 GPU `CM_PROB_NORMAL_CONFLICT`；
   - FAN0 I2C1 改为 `Shared`，解决 TMP451 `STATUS_DEVICE_BUSY`；
   - switchfan 二进制等长改名 `SwitchFanDriver`，重新签名 + Inf2Cat；面板相应改名；
   - 从 NS `tegra210i2c 1.0.0.12` 源码构建 `1.0.0.14`，加入 `\KernelObjects\SwitchWoaI2c5` gate（带 fallback）；
   - 面板单实例 IPC + 开机自启；桌面快捷方式；
   - `DefineDosDevice` 风扇设备映射。
8. **验证进展**：
   - 适配第 2 次重启（16:22）后：GPU 恢复、风扇正常（含温度）、I2C1 到 1.0.0.13/1.0.0.14、I2C2 到 1.0.0.14、开机自启成功；
   - 最新一次重启（16:40）后：I2C2 已切到 1.0.0.14，I2C5 仍 1.0.0.8；电源键新 1.0.4.0 已绑定但仍失败；传感器仍无数据；16:41 登录后面板 16:43:09 自动启动成功。
   - 亮度问题修正：用户最初反馈亮度/风扇可用，随后更正为“亮度滑块可拖但无效果”；已定位为 UEFI 缺 PWM0 背光路由，新 UEFI 已部署待重启。

---

## 四、剩余计划

### 4.1 驱动适配收尾（可放缓，不再是阻塞项）

1. 让 I2C5 真正切到 1.0.0.14（可能需要禁用/移除设备再重扫，或重启时去掉旧包）；之后验证：
   - 电源键 `1.0.4.0` 是否启动成功、动作是否可用；
   - RTC 首读是否正常；
   - 传感器 ALS 是否恢复（I2C2 已新）。
2. 若传感器仍失败：专门查 UEFI 的 LDO6 是否真的打开、I2C2/SPI4 引脚与时钟是否生效；必要时加读回诊断。
3. 面板亮度：**12/25 用户决定先放放**；UEFI 背光 PWM0 修复已部署，但未做重启验证；风扇转速调节按用户确认可用。
4. 文档同步：本报告与 12/22 的 notes 已写入仓库；`README.md` / `STATUS.md` 顶部已加最新进度入口（详细历史快照保留）。

### 4.2 已完成：底座视频实时热插拔检测

现状：`OsEnumAutoDock` 只在登录时跑一次，任务窗口外重复插拔不会自动重切。

目标：
- 常驻检测 `DockHpd / DockDpUp / DockLinkTrained / DockSelected`；
- 插入底座/HDMI → 自动切外屏（当前 1920×1080@60）；
- 拔出 → 自动切回内屏；
- 处理电视开关、重复插拔、底座进出、冷启动；
- 已用常驻 `run_auto_dock.ps1` + `osenum.ps1 -Fast` 实现；用户实测可用；
- 显示器休眠（HPD=0）时靠 `Online/Connected` 保持外屏并尝试 apply 唤醒，不再强制开关显示器。

### 4.5 下一目标：一键刷机工具

- 内置 UEFI（`bl33`/引导文件）和我们的全部驱动包；
- 可设置 Windows 分区大小；
- 点选目标 SD 卡后，自动完成分区、写入 Windows 系统、写入 UEFI/驱动/工具；
- 需要防误刷（只允许可移动磁盘、二次确认、显示容量/型号）；
- 完成后进入最终回归与发布。

### 4.3 最终验收与发布

- 掌机冷启动、带底座冷启动、Joy-Con 热插拔、风扇温度、CPU 配置、面板自启/快捷方式、外屏 1080p 全回归；
- 电源键 / 自动亮度/旋转 / RTC 作为可选项，若已修复再纳入验收；
- 更新 README/STATUS/notes，提交 Git，整理发布与回滚文档。

### 4.4 不在本次范围（按你的决定）

- 底座 USB hub（已确认可用，不再投入）
- OTG 直插 U 盘（已确认可用）
- 音量键 / 睡眠 / 看门狗
- 音频、WiFi、SD 驱动升级
- `switchdisplay` + `switchgpu` 显示栈替换
- 传感器（可有可无）、电源键（可放缓）、I2C5 旧驱动（仅影响上述两项）
- 亮度调节（12/25 用户决定先放放；UEFI PWM0 修复待以后需要时再验证）
- 新 HDMI 显示器整屏蓝：独立遗留，暂缓

---

## 五、风险与回滚

| 项目 | 备份 / 回滚 |
|---|---|
| UEFI 当前（待重启） | `D:\wp11\bl33.bin` = `DF3FAC40…`（背光 PWM0 修复） |
| UEFI 运行中（旧） | `4819D124…`；备份 `D:\wp11\bl33-backup-adapt-20261222.bin` |
| UEFI 上一版（ACPI 首版） | `D:\wp11\bl33-backup-acpi-20261222.bin` = `8169953C…` |
| UEFI 旧稳定版 | `D:\wp11\bl33-backup-before-swoa-20261222.bin` = `B2678841…` |
| 面板 | 最新备份 `...\SwitchCenter-backup-20261222-162959`；另有 `161231`、`160826` |
| 旧驱动包 | `D:\wp11\backup-drivers-20261222\`（I2C 1.0.0.8/1.0.0.13、pwrbtn 1.0.0.9、fan 1.0.0.34） |
| 旧 UEFI 源 | VM 中 `/home/builder/Dsdt.asl.pre-*`、`SdMmc.c.pre-*` |

主要风险：
- I2C5 的切换可能还需要 1–2 次重启/设备重扫；
- 传感器是否能修好存在不确定性（I2C2 已新但仍无 ACK，SPI4 也失败）；
- 亮度 UEFI 修复尚未经过重启验证（已按用户决定暂缓）；
- 实时热插拔检测要避免干扰现有 KMD 的 dock 状态机，必须用户态做 CCD 切换、不能改 KMD 的 gate/port 逻辑。

---

## 六、附：关键记录

- `notes/adapt-swoa-20261222.md` — 本轮适配全过程
- `notes/acpi-swoa-enable-20261222.md` — ACPI 节点补齐
- `notes/driver-gap-20261222.md` — 驱动差距对比
- `notes/swrail-merge-20261222.md` — swrail 合并与验证
- `notes/realtime-autodock-20261225.md` — 实时热插拔实现/实测记录
- `notes/nvcp-20261226.md` — 经典 NVCP 391.35 实验记录（不可行结论）
- `notes/progress-report-20261222.md` — 本报告（2026-12-26 同步版）
