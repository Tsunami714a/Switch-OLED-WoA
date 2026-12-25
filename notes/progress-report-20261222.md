# Switch OLED WoA 项目进度报告

**日期**：2026-12-25（同步到仓库版；实机状态以 2026-12-22 16:44 采样为准，12/25 未做新采样）  
**对象**：用户与仓库读者（已脱敏）  
**状态**：功能开发进入尾声，当前在“收尾 / 验收”阶段。

---

## 一、一句话结论

掌机日用基线（开机、GPU/60FPS、电池/充电、音频、WiFi、蓝牙、触控、Joy-Con 热插拔、风扇温控、CPU 配置、面板中文/自启）已基本达成；底座 HDMI 1080p、底座 USB、OTG 直插、冷启动按你的确认也已可用。

现在主要剩两块：

1. **底座视频实时热插拔检测 / 自动切屏**（唯一功能主线）；
2. **最终回归 / 文档 / 发布**。

**可放缓 / 暂缓**：亮度（12/25 用户决定先放放）、I2C5、电源键、RTC、传感器（传感器可有可无，电源键可放缓）。

之后就是全面回归、更新文档、提交发布。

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

### 4.2 唯一剩余主功能：底座视频实时热插拔检测

现状：`OsEnumAutoDock` 只在登录时跑一次，任务窗口外重复插拔不会自动重切。

目标：
- 常驻检测 `DockHpd / DockDpUp / DockLinkTrained / DockSelected`；
- 插入底座/HDMI → 自动切外屏（当前 1920×1080@60）；
- 拔出 → 自动切回内屏；
- 处理电视开关、重复插拔、底座进出、冷启动；
- 用 SwitchCenter 托盘常驻或独立常驻进程，替代一次性脚本；
- 验收：热插拔、热拔出、冷启动带底座、电视关开。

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
- `notes/progress-report-20261222.md` — 本报告（2026-12-25 同步版）
