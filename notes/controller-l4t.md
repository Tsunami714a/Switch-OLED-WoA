# 手柄驱动研究（以 L4T 为参考）

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG（U盘）均已按用户实机确认可用，hub 正常。下文涉及 xHCI/OTG“仍未打通”、直插 U 盘“仍未通”、底座 USB hub“不能热插拔”等说法，均为 2026-12-22 之前的历史记录，不代表当前结论。当前状态以 [`STATUS.md`](../STATUS.md) 为准。

> 范围：Switch OLED (Tegra X1+/T210B01, Aula) Windows 11 ARM64。  
> 只读研究；未改系统/驱动/卡，未重启、未热插拔、未 push。  
> 结论：**当前 Windows 没有 Joy-Con / Pro Controller 的游戏手柄 HID 支持**；蓝牙射频与 BthMini 传输已经打通，但配对/ACL 与 Nintendo HID 协议栈缺失；OLED 掌机滑轨（左/右 Joy-Con over SIO/UART）也没有驱动。L4T 4.9.140 的参考实现是 `hid-nintendo`（BT/USB，内建）+ `joycon-serdev`（滑轨/Lite，模块）+ `joycond`（uinput 合并左右 Joy-Con）。

## 1. L4T 安装包与源码定位

### 1.1 本机 L4T 安装包

- `F:\switch-woa\switchroot\switchroot\install\l4t.00`（4,290,772,992 B）与 `l4t.01`（1,761,607,680 B）。
- 7-Zip 识别为 **Split**，合并 6,052,380,672 B 后是 **Ext4** 镜像（卷名 `l4t`）；只读列出/选择性解包即可，无需整盘挂载。
- 根文件系统：**Ubuntu 22.04 (jammy) + Linux 4.9.140-l4t**（Switchroot L4T）。
- 启动栈：`F:\switch-woa\switchroot\switchroot\ubuntu-jammy\{uImage,initramfs,nx-plat.dtimg}` 与 `bootloader\ini\L4T-jammy.ini`；根fs 内 `/opt/switchroot/bootstack/uImage` 同为 4.9.140。
- 已解出的 L4T 控制器相关文件在 `F:\switch-woa\build\l4t-extract\`（`usr\bin\joycond`、`usr\lib\modules\4.9.140-l4t\kernel\drivers\input\joystick\joycon-serdev.ko`、`usr\lib\udev\rules.d\{72,89}-joycond.rules`、`.config`、`modules.*`）；L4T 列表在 `F:\switch-woa\build\l4t-list.txt`。

### 1.2 L4T 内核配置（`build\l4t-extract\usr\src\linux-headers-4.9.140-l4t\.config`）

| 配置 | 值 | 含义 |
|---|---|---|
| `CONFIG_HID_NINTENDO` | `y` | **内建**；Joy-Con/Pro 的 HID 驱动（BT/USB） |
| `CONFIG_NINTENDO_FF` | `y` | Nintendo 震动（FF）支持 |
| `CONFIG_JOYSTICK_JOYCON_SERDEV` | `m` | Joy-Con 串口（掌机滑轨 / Lite）模块 |
| `CONFIG_JOYCON_SERDEV_FF` | `y` | 串口 Joy-Con 震动 |
| `CONFIG_INPUT_UINPUT` | `y` | 用户态虚拟输入设备（joycond 用） |
| `CONFIG_HIDRAW` / `CONFIG_HID_GENERIC` | `y` | raw HID / 通用 HID |
| `CONFIG_BT_HIDP` | `y` | 蓝牙 HIDP（HID over Bluetooth） |
| `CONFIG_BT_HCIUART_SERDEV` / `CONFIG_BT_HCIUART_BCM` | `y` | UART H4 / Broadcom 蓝牙（= switchbt 的 L4T 对应） |
| `CONFIG_USB_HID` / `CONFIG_USB_HIDDEV` | `y` | USB HID（Pro 有线） |

`modules.builtin` 中包含 `kernel/drivers/hid/hid-nintendo.ko`（内建）；`modules.tar.gz` 仅含 `joycon-serdev.ko` 与 `hid-xpadneo.ko`，进一步确认 **没有独立 hid-nintendo.ko**。`modules.alias` 有 `of:N*T*Cnintendo,joycon-serdev` → `joycon_serdev`。

### 1.3 L4T 源码（已拉取到 `F:\switch-woa\build\l4t-src\`）

L4T 根fs 只带二进制/头文件；源码取自与 4.9.140-l4t 对应的 CTCaer L4T 内核树（GitHub `CTCaer/switch-l4t-kernel-4.9`，分支 `linux-dev`；上游 GitLab `switchroot/kernel/l4t-kernel-4.9`）：

- `hid-nintendo.c`（77,693 B；GPL-2.0+；Daniel J. Ogorchock / CTCaer；含 4.9 backport）
- `joycon-serdev.c`（113,302 B；GPL-2.0+；滑轨/Lite 串口）
- `joycond`：`DanielOgorchock/joycond`（`joycond-main.cpp`、`joycond-virt_ctlr_combined.cpp`、`joycond-phys_ctlr.cpp`、`joycond-ctlr_mgr.h`、`joycond-virt_ctlr_combined.h`）

参考文档：`dekuNukem/Nintendo_Switch_Reverse_Engineering`（报告/震动表/SPI 地址的权威）。

## 2. L4T 参考实现要点

### 2.1 `hid-nintendo.c`（BT / USB 的 Joy-Con、Pro、充电握把）

**支持对象**：左右 Joy-Con、Pro Controller（USB 或 Bluetooth）、Charging Grip；`joycon_ctlr_type` 为 `0x01 JCL / 0x02 JCR / 0x03 PRO`。udev 规则对应 `057e:2006`（L）、`057e:2007`（R）、`057e:2009`（Pro）、`057e:200e`（Charging Grip）；`057e:2017` / `f123` 等也在 L4T 的 IMU uaccess 列表中。驱动从控制器读取**出厂校准**（用户校准可选），所以几乎不需要手调。

**初始化/探测顺序（`nintendo_hid_probe`，2200 行起）**：

1. 分配 `joycon_ctlr`、`mutex_init`、`hid_set_drvdata`、rumble/led ordered workqueue。
2. `hid_parse(hdev)` → `hid_hw_start(hdev, HID_CONNECT_HIDRAW)` → `hid_hw_open(hdev)` → `hid_device_io_start(hdev)`；**只用 HIDRAW，不走 hidinput 通用解析**（这点对 Windows 很重要：不能假设 inbox 的 HID gamepad 解析能覆盖 Nintendo 报告）。
3. **USB 传输识别**：`joycon_send_usb(JC_USB_CMD_HANDSHAKE=0x02)`；成功则设 `JC_USB_CMD_BAUDRATE_3M=0x03`；再 handshake；`JC_USB_PRE_HANDSHAKE=0x91`、`JC_USB_CMD_NO_TIMEOUT=0x04`；Charging Grip 还有独立握手。`JC_OUTPUT_USB_CMD=0x80`；USB 响应 `0x81`。
4. `JC_SUBCMD_REQ_DEV_INFO=0x02` 取设备信息（固件版本、类型、MAC、颜色）。
5. **摇杆校准**：`joycon_request_calibration`（778 行）：SPI 读 `0x10`；先查用户校准 magic `0xB2 0xA1`（左 `0x8010`/数据 `0x8012`，右 `0x801B`/`0x801D`）；否则出厂（左 `0x603D`、右 `0x6046`）；默认 center 2048 / max 3072 / min 1024。12 位原始值映射到 `±32767`（fuzz 250 / flat 500）。
6. **IMU 校准**：`joycon_request_imu_calibration`（880 行）：SPI `0x6020–0x6037`（出厂）/ `0x8026`（用户 magic）；默认 accel scale 16384、gyro scale 13371、offset 0；算出每轴 divisor。
7. `JC_SUBCMD_ENABLE_VIBRATION=0x48` 开启震动。
8. `JC_SUBCMD_ENABLE_IMU=0x40` 开启陀螺仪/加速度计。
9. `JC_SUBCMD_SET_REPORT_MODE=0x03` 设为 **0x30**（完整输入报告）。
10. `joycon_leds_create`（4 个 player LED）、`joycon_power_supply_create`（电量）、`joycon_input_create`（input_dev：按键/摇杆/IMU）。

**报告格式（L4T 结构体，398–412 行）**：

```c
struct joycon_input_report {
    u8 id; u8 timer; u8 bat_con;
    u8 button_status[3];
    u8 left_stick[3];
    u8 right_stick[3];
    u8 vibrator_report;
    union { struct joycon_subcmd_reply subcmd_reply;
            u8 imu_raw_bytes[sizeof(struct joycon_imu_data)*3]; };
} __packed;
```

- 输入报告：**`0x30`** = 按键/摇杆 + 3 组 IMU 样本（`JC_INPUT_IMU_DATA`）；**`0x3F`** = 按键事件（`JC_INPUT_BUTTON_EVENT`）；**`0x21`** = 子命令回复（`JC_INPUT_SUBCMD_REPLY`）；`0x31` MCU；`0x81` USB 响应。
- 按键：`hid_field_extract(button_status, 0, 24)` 取 24 bit；L4T 位定义（331–352 行）：  
  `Y=0, X=1, B=2, A=3, SR_R=4, SL_R=5, R=6, ZR=7, MINUS=8, PLUS=9, RSTICK=10, LSTICK=11, HOME=12, CAP=13, DOWN=16, UP=17, RIGHT=18, LEFT=19, SR_L=20, SL_L=21, L=22, ZL=23`。
- 摇杆：左/右各 3 字节，低 12 位 X、接着 12 位 Y；经校准映射后上报 `ABS_X/Y`、`ABS_RX/RY`；Y 取反。
- 电量：`bat_con` 低 4 位 0–4（empty/low/medium/high/full）+ 充电位（`BIT(4)`）；`joycon_battery_get_property` / `power_supply`。
- IMU：`struct joycon_imu_data` 为 3 轴 accel + 3 轴 gyro，各 `s16`；每份 0x30 报告有 **3 个样本**；accel 量程 ±8000 mG（4096 counts/G），gyro ±2000 dps（14247/1000 dps，即 14.247 counts/dps）；默认 15 ms 一包；`joycon_parse_imu_report` 按校准算 offset/scale；振动/IMU 包丢失补偿也在其中。
- 子命令输出：`struct joycon_subcmd_request { u8 output_id (0x01 带子命令 / 0x10 仅震动); u8 packet_num; u8 rumble_data[8]; u8 subcmd_id; u8 data[]; }`。
- 重要子命令：`0x00 STATE`、`0x01 MANUAL_BT_PAIRING`、`0x02 REQ_DEV_INFO`、`0x03 SET_REPORT_MODE`、`0x07 RESET_PAIRING_INFO`、`0x10 SPI_FLASH_READ`、`0x30 SET_PLAYER_LIGHTS`、`0x38 SET_HOME_LIGHT`、`0x40 ENABLE_IMU`、`0x48 ENABLE_VIBRATION`、`0x50 GET_REGULATED_VOLTAGE`；完整列表见 `hid-nintendo.c` 47–85 行。
- 震动：8 字节 `rumble_data`；`JC_RUMBLE_MASK=0xFF80FE00`、`JC_RUMBLE_ZERO_AMP=0x40000000`；频率/幅度查表（`joycon_rumble_frequencies/amplitudes`，160/320 Hz 默认、50 ms 周期）；`joycon_encode_rumble` 编码后作为 0x01/0x10 输出报告的 `rumble_data`。FF 通过 `joycon_play_effect`。
- LED：`joycon_set_player_leds(ctlr, flash, on)` → 子命令 `0x30`；4 个 player LED + home LED `0x38`；`joycon_led_worker` 处理队列。
- 配对相关：`JC_SUBCMD_MANUAL_BT_PAIRING=0x01`（手动进入蓝牙配对）、`JC_SUBCMD_RESET_PAIRING_INFO=0x07`；Linux 侧实际蓝牙配对由 BlueZ 完成，`hid-nintendo` 负责 HID 连接后的初始化/输入；L4T 的 `joycond` 不负责蓝牙配对。
- 移除/挂起：`JOYCON_CTLR_STATE_REMOVED`、IMU device unregister 等（L4T 有 `hid: nintendo: unregister imu device on remove` 提交）。

### 2.2 `joycon-serdev.c`（掌机滑轨 / Switch Lite，串口 SIO）

- 文件头（1–26 行）："serial driver for Nintendo Switch Joy-Cons … supports the Nintendo Switch Joy-Cons and Lite gamepad over uart … Much ported from hid-nintendo"；支持震动、LED、power supply；**左右合并由用户态负责**。
- 通道：Tegra **SIO/UART** + serdev；GPIO `jc-sio-home`、`jc-por-home`、`jc-rst-home`、detect pin、SIO clock parent；`nintendo,sio` / `nintendo,joycon-serdev`。
- SIO 串口头：`JC_SIO_OUTPUT_RPT=0x91`、`JC_SIO_INPUT_RPT=0x92`、ACK=0x80、STATUS_OK=0x00；SIO CMD：`INIT=0x01`、`VER_RPT=0x03`、`INPUTREPORT=0x41`、`IAP_VER=0x42`；握手 `JC_CMD_HANDSHAKE=0xA5`、`JC_INIT_SET_BAUDRATE=0x20`；CRC8 校验。
- 初始化：detect 引脚 → SIO 时钟 → 握手/版本 → 设置 baud → 读 SPI 校准 → 使能震动/IMU → 输入报告；报告/子命令/震动/校准与 `hid-nintendo` 相同（同源 port）。
- 设备名（strings）：`Nintendo Switch Left Joy-Con Serial`、`Nintendo Switch Right Joy-Con Serial`、`Nintendo Switch Lite Gamepad`；L4T 模块 `joycon-serdev.ko`。
- Windows 侧对应现状：`switchsio` 只做 **Switch Lite (HDH-001, ACPI\SWOA0902, UART-C)**；OLED 的滑轨没有等价驱动（见 §4）。

### 2.3 `joycond` + uinput（合并左右 Joy-Con）

- udev 规则（L4T `72-joycond.rules` / `89-joycond.rules`）：`057e:2006/2007/200e`（以及 2009 等）的 evdev 节点按名称区分，`TAG+="joycond"`；IMU 节点单独 `TAG+="uaccess"`；非 Combined/IMU 节点 `MODE="0600"`。
- `joycond`（`src/main.cpp`）：epoll + `ctlr_detector_udev` + `ctlr_mgr`；`phys_ctlr` 打开每个物理手柄 evdev；`virt_ctlr_combined` 用 **libevdev-uinput** 建虚拟设备，名为 **"Nintendo Switch Combined Joy-Cons"**（strings 还包含 "Joy-Con paired in horizontal mode"、"Removing left/right joy-con from virtual combined controller"、"Both serial joy-cons disconnected; keep ctlr alive"）。
- 合并逻辑（`virt_ctlr_combined.cpp`）：逐事件转发左右 evdev；`BTN_TR/TL` 映射为 `BTN_TRIGGER_HAPPY1..4`；`ABS_Z/RZ`、`ABS_HAT0X/Y`（D-pad）等按 joycond 约定映射；水平握持/分离；两个 Joy-Con 都掉线时保留虚拟设备；uinput FF upload/erase 转发震动。
- 即：**L4T 的方案 = 内核 `hid-nintendo`/`joycon-serdev` 提供每个物理手柄的 evdev + 震动/LED/电量，用户态 `joycond` 用 uinput 合成一个「Combined」手柄**。Windows 没有 uinput；等价物是 **VHF 虚拟 HID** 或用户态 + 虚拟手柄驱动。

## 3. 当前 Windows 侧状态（实机只读核对，2026-12-18 02:31）

### 3.1 HID / 触摸（`swhid`，不是手柄）

- 服务 `swhid` RUNNING；**`ImagePath = swhid_b.sys`**（service 指向 `swhid_b.sys`，32,160 B，SHA-256 前缀 `89DD6933A74BB8E8`）；`swhid.sys`（32,160 B，`CEB9DF69CB50006C`）是不同的旧文件；两者都是同一类触摸 HID 构建，**均不是手柄驱动**。
- 设备：`ACPI\SWTS0001\0` → HID `HID\SWTS0001&COL01`（HID-compliant touch screen）、`COL02`（consumer control）；VID `0x057E`、PID `0x2003`、report IDs 1/2/3/5。
- `swhid` 功能（`repos/windows-switch/drivers/swhid/swhid.c` 头注释）：FTS4 触摸（I2C3 0x49）、音量键（PX6/PX7 → Consumer Control）、电源键（I2C5 MAX77620）、4s 长按 Ctrl+Alt+Del、RTC 偏移、背光。**没有游戏手柄 collection、没有 Joy-Con/Pro 报告解析**。
- `HID\SWTS0001` 当前只产生触摸/音量/电源 HID，不是 gamepad。

### 3.2 蓝牙（`switchbt` / BthMini / WifiBt）

- `switchbt` RUNNING；`switchbt.sys` 47,008 B；INF `ACPI\SWOA0B01`；注释：**"Nintendo Switch Bluetooth driver, KMDF. Stage 2: Windows Bluetooth over BthMini."**；`BCM4356A3` on **UART-D**；作为 `bthxddi.h` 传输，创建 `MS_BTHX_BTHMINI` 子设备给 inbox `BthMini`/`bthport`；HCI ACL 队列、Read/Write HCI、ACL credits 等已实现。
- 实机：`SWOA\BTH_UART_H4\0` → **Bluetooth Radio**（Service `BthMini`，OK）；`Microsoft Bluetooth Enumerator`、`Microsoft Bluetooth LE Enumerator`、`RFCOMM Protocol TDI` 正常；`bthserv` RUNNING；`BthAvctpSvc` RUNNING；**`BluetoothUserService` Stopped (Manual)**。
- **没有任何已配对/绑定的手柄**：`BTHENUM`/`BTHLE` 下只有枚举器；没有 `VID_057E&PID_2006/2007/2009/200E` 的 HID 或蓝牙设备；HIDClass 下没有 gamepad；`Get-PnpDevice` 也无 joystick/gamepad。
- `WifiBt`（`repos/winx/Drivers/WifiBtApp/WifiBt.c`）只有原始 HCI 诊断：`btscan` 经典 Inquiry + LE 扫描；注释明确 **"pairing/ACL are NOT implemented"**（631–632 行），仅用于证明 RF/固件/HCI 通路。**Windows 原生配对 UI 走 BthMini**，但未验证 Joy-Con/Pro 配对。
- 结论：**蓝牙底层（射频+HCI+BthMini）已经可用；缺的是实际配对/ACL + Nintendo HID 协议/设备**，而不是换蓝牙驱动。

### 3.3 滑轨 / 掌机内置手柄（OLED）

- WinX 有 `switchsio`（`repos\winx\WindowsDrivers\drivers\SwitchSensor\src\switchsio.c`，INF `ACPI\SWOA0902`，HIDClass + VHF）：**Switch Lite (HDH-001) 的 UART-C SIO** 手柄/加速度计；HID gamepad report 1（12 字节 `PAD_REPORT`）、mouse report 2、keyboard report 3；VHF 下发。
- 当前 OLED 实机：**没有 `switchsio.sys`，没有 `ACPI\SWOA0902`**；`switchsio` 对 OLED 不适用（Lite 专用）。`Get-PnpDevice` 无 gamepad；`ACPI\SWOA0E01\0` 是 **phantom**（`CM_PROB_PHANTOM`），不是活动的 OLED 滑轨设备。
- DSDT（`repos/winx/AcpiTables/Dsdt/Dsdt.asl`）：`UAR2` = **"UART 2: Right Joy-Con"**，`_HID "NVDA0100"`，`_UID 1`；**没有绑定驱动**。左 Joy-Con 侧未在 DSDT 中看到等价节点（L4T 用 SIO 串口，左右由 `joycon-serdev` + `joycond` 处理）。
- 结论：**OLED 掌机滑轨（左右 Joy-Con）没有 Windows 驱动**；`switchsio` 只覆盖 Lite，不是 OLED 方案；`switchbt` 不涉及滑轨。

### 3.4 当前缺口汇总

| 能力 | L4T | Windows 现状 | 缺口 |
|---|---|---|---|
| BT 射频 / HCI | BCM4356 + BlueZ | `switchbt` + `BthMini`；Bluetooth Radio OK | 底层已通；**配对/ACL 未在应用层实现**，未见已配对手柄 |
| Joy-Con/Pro HID 协议 | `hid-nintendo`（内建） | 无 | **缺**：报告 0x30/0x3F/0x21 解析、初始化、校准、IMU、震动、LED、电量 |
| 配对/手动配对 | BlueZ + `0x01`/`0x07` 子命令 | `WifiBt` 只 Inquiry | 需 Windows 配对 UI/流程（或配对服务）；无 `hid-nintendo` 等价物 |
| 左右 Joy-Con 合并 | `joycond` + uinput | 无 | **缺** Combined 虚拟手柄（水平/分离、LED、震动） |
| OLED 掌机滑轨 | `joycon-serdev`（SIO/UART）+ `joycond` | 无；仅有 Lite `switchsio`；`UAR2` 无驱动 | **缺** OLED 滑轨驱动（UART2/SIO + 校准/震动/LED） |
| Pro USB 有线 | `hid-nintendo`（USB HID） | xHCI/OTG 仍未打通；无 USB HID 手柄 | 先解决 USB host；之后同一 HID 驱动可复用 |
| 电池/电量 | `power_supply` | 无 | 需随手柄 HID 提供 battery collection/状态 |
| 触摸/音量/电源 | L4T 对应 Other | **`swhid`（HID\SWTS0001）已正常** | 不是手柄，不要误当 controller；`swhid_b.sys` 是当前 `swhid` 服务实际镜像 |

## 4. 最小实现方案 / 补丁点

### P0（先做，零代码验证，30 分钟）

1. 在 Switch 上进入 Windows 设置 → 蓝牙和设备 → 添加设备；Joy-Con 按 **SYNC**（滑轨侧面圆键）/ Pro Controller 按 **SYNC**；让 Windows 原生 Bluetooth（`switchbt`+`BthMini`+`bthserv`）尝试配对。
2. 配对后查：`Get-PnpDevice -Class HIDClass`、`Get-PnpDevice | ? InstanceId -match 'VID_057E|PID_2006|PID_2007|PID_2009'`、`joy.cpl`、`Get-PnpDevice -Class Bluetooth`。
3. 结果判定：
   - 若出现 `HID\VID_057E&PID_200x` 且按键/摇杆有数据：说明 inbox 的 HID/generic 能吃到报告 0x30；下一步只需补初始化/校准/IMU/震动/LED/合并（P1/P2 可复用已有 HID 通道，工作量显著降低）。
   - 若配对失败或没有 HID 设备：需要补配对/ACL 或做 UMD/HID minidriver（P1）。
   - 注意 `BluetoothUserService` 当前 Stopped；若设置页配对异常，先 `Start-Service BluetoothUserService` 再试。

### P1（推荐主路径）：新增 `swjoy` —— 移植 `hid-nintendo` 的 Windows KMDF HID 驱动

- **不要**改 `swhid`（触摸/电源）或把 `switchsio`（Lite）当 OLED 方案；新增独立驱动，建议名 `swjoy.sys`（或 `switchcontroller`），INF 绑定 `HID\VID_057E&PID_2006`（L）、`2007`（R）、`2009`（Pro）、`200E`（Charging Grip）；若 BT 枚举出的硬件 ID 不同，按实际 `HID\...` 调整。
- 采用 **HID minidriver** 还是 **HID filter + VHF**：
  - 若 Windows `bthhid` 已把 Joy-Con/Pro 暴露为 HID 设备（P0 验证），最省事的是 **HID filter/minidriver**，在 `IOCTL_HID_READ_REPORT` 侧拿到原始 0x30/0x3F/0x21 报告；输出走 `IOCTL_HID_WRITE_REPORT` 发 0x01/0x10。
  - 若 inbox HID 不能解析 Nintendo 报告，写 **HID minidriver**（参考 `switchsio` 的 VHF + HID 做法 / WDK `hidusbfx2`/`hidkbd` 示例）直接构造 gamepad+IMU+battery HID 集合；**不要依赖 hid-generic 的 report descriptor 猜测**。
- 移植范围（对照 §2.1）：
  1. 报告层：0x30 / 0x3F / 0x21 / 0x31 / 0x81；按键位图、12-bit 摇杆、`bat_con`、IMU 3 样本。
  2. 初始化：`SET_REPORT_MODE 0x03`（0x30）、`ENABLE_VIBRATION 0x48`、`ENABLE_IMU 0x40`（BT 无需 USB 0x80 握手；USB 需 0x02/0x03/0x04/0x91）。
  3. 校准：SPI 0x10 读 0x603D/0x6046（摇杆出厂）、0x6020–0x6037（IMU 出厂）、0x8010/0x801B/0x8026（用户校准 magic 0xB2A1）；默认值同 L4T。
  4. 输出：震动 8 字节表（0x01/0x10）、player LED `0x30`、home LED `0x38`、电量（battery collection）。
  5. 电源/移除：DC power、surprise remove、IMU 停流；按 L4T `JOYCON_CTLR_STATE_*`。
- **配对问题**：`switchbt`+`BthMini` 已经提供 Windows 蓝牙栈；先依赖 Windows 原生配对。如果配对不稳定，再在 `WifiBt`/`switchbt` 侧加 HCI ACL/配对（`WifiBt` 明确未实现）；**不建议**重写蓝牙驱动，除非 P0 证明 BthMini 配对不可用。
- **参考代码**：`build\l4t-src\hid-nintendo.c`（协议/初始化/校准/IMU/震动/LED/电量）；`build\l4t-src\joycon-serdev.c` 仅用于滑轨；`repos\drivers\drivers\SwitchSensor\src\switchsio.c` 作为 Windows VHF/HID 上报骨架；`hid-nintendo` 使用 `hidraw` 而不是 `hidinput`，Windows 侧也要避免依赖通用 report descriptor。

### P2：左右 Joy-Con 合并（`joycond` 等价物）

- L4T 用用户态 `joycond` + libevdev/uinput 合并；Windows 无 uinput。
- 最直接：`swjoy` 内维护 L/R 配对状态，用**第二个 VHF 虚拟 HID 设备**暴露 "Combined Joy-Cons"（或一个 `swjoyctl` 用户态服务通过 IOCTL 通知内核驱动切换）；水平/分离、按键映射、LED、震动可参考 `virt_ctlr_combined.cpp`。
- 若只做单手柄（Pro/单个 Joy-Con），P1 即可交付；左右合并作为 P2。
- 若以后允许引入第三方虚拟手柄总线（如 ViGEmBus），可做用户态 `joycond` 移植；否则 VHF 是 Windows 原生无依赖路径。

### P3：OLED 掌机滑轨（UART2/SIO）

- 复用 `switchsio` 的 UART/VHF 结构，但按 L4T `joycon-serdev` 做 **OLED 滑轨协议**：UART2（`UAR2`，`NVDA0100`）/SIO、detect 引脚、`JC_SIO_OUTPUT_RPT 0x91` / `INPUT 0x92`、`INIT 0x01`/`VER 0x03`/`INPUTREPORT 0x41`、握手 `0xA5`、CRC8、左右 Joy-Con 串口/Lite；再接入 P1 的报告/校准/震动/LED。
- 需先确认 OLED 左 Joy-Con 的 ACPI/UART 资源（DSDT 里只看到 `UAR2` Right Joy-Con；`ACPI\SWOA0E01` 是 phantom）；可能需要在 ACPI/UEFI 上补充左滑轨节点。
- 这是最大工作量项；**建议 BT 方案先落地**，滑轨后置。

### P4：Pro USB 有线 / 充电握把

- 统一由 `swjoy` 的 HID 路径覆盖；前提是 xHCI/OTG 可用（当前直插 U 盘仍未通）；在此之前只支持 BT。
- 充电握把（0x200E）需 USB 握手/充电状态；可后置。

## 5. 验证步骤

### 5.1 蓝牙 Joy-Con / Pro（P0/P1）

1. 配对：Joy-Con SYNC / Pro SYNC → Windows 蓝牙设置配对；`bthserv`、`BthMini`、`Bluetooth Radio` 已 OK；必要时 `Start-Service BluetoothUserService`。
2. 设备：`Get-PnpDevice -Class HIDClass`；`Get-PnpDevice | ? InstanceId -match '057E|2006|2007|2009|200E'`；应出现 gamepad/HID 与 battery/IMU（按驱动实现）。
3. 输入：`joy.cpl`（Game Controllers）或 `Get-CimInstance Win32_PnPEntity`；验证 A/B/X/Y、L/R、ZL/ZR、+/-、Home/Capture、L3/R3、方向键、左/右摇杆、SL/SR（滑轨/横握）。
4. IMU：倾斜/旋转手柄，读 gyro/accel（P1 提供 HID/传感器集合）；检查静止时重力约 1G、方向正确。
5. 震动：`joy.cpl` 测试或 FF effect（弱/强）；确认 8 字节表、50 ms、无持续响。
6. LED：4 个 player LED 按连接顺序/玩家号点亮；`flash`；home LED（Pro）。
7. 电量：`bat_con` 0–4 + 充电位；USB/充电握把插入时显示充电。
8. 双 Joy-Con：左右各自连接 → Combined 虚拟手柄；水平/分离；掉一个/全掉行为（L4T 保留虚拟设备）；两套按键映射（`BTN_TRIGGER_HAPPY` vs L4T）。
9. 断连/重连：休眠恢复、蓝牙范围外→回来、移除/重插；看 `JOYCON_CTLR_STATE_REMOVED` 等价逻辑与 LED/IMU 停流。
10. 配对异常：`WifiBt btscan` 只证明 Inquiry；若 Windows 配对失败，收集 `bthserv`/`BthMini` 日志与 HCI 记录再决定补配对或 HCI ACL。

### 5.2 OLED 滑轨（P3）

1. 掌机模式左右 Joy-Con 插入；`Get-PnpDevice` 应有 UART2/SIO 设备绑定；`ACPI\SWOA0E01` 若仍 phantom 需先补 ACPI。
2. 按键/摇杆/IMU/震动/LED/电量同 5.1；拔出/插入（注意 Switch 底座 USB hub 热插拔不工作，HDMI 视频热插入仅在 auto_dock 窗口内成功、重复插拔不自动重切；Joy-Con 滑轨支持热插拔，但先小步测试）。
3. L4T 对照：`evtest` / `joycond` / `libevdev`；L4T 左右串口设备名 `Nintendo Switch Left/Right Joy-Con Serial`。

### 5.3 USB（P4）

- 先确认 xHCI/OTG 能枚举 U 盘/键盘；Pro 有线插底座/直连；`USB\VID_057E&PID_2009`；HID 报告同 5.1；没有 xHCI 前不测。

## 6. 风险 / 未验证

- **未在本次研究中对 Joy-Con/Pro 做任何实机配对/输入测试**（当前无控制器在手，只读）；P0 的结论需实测。 
- L4T 根fs 只有二进制/配置；源码来自 `CTCaer/switch-l4t-kernel-4.9` `linux-dev`（与 4.9.140-l4t 配置/模块吻合），不是从 `l4t.00` 里直接解出的源码；引用行号对应该源码副本。 
- Windows `bthhid`/`hidclass` 对 Joy-Con 报告描述符的通用解析能力未知；`hid-nintendo` 显式只用 `HIDRAW`，所以 P1 不能假设通用 HID 能开箱即用。 
- `WifiBt` 当前明确没有配对/ACL；Windows 原生配对是否足够需 P0 验证；`BluetoothUserService` 当前 Stopped。 
- `switchsio` 是 **Switch Lite HDH-001** 专用（ACPI `SWOA0902`、UART-C）；不能直接用于 OLED 滑轨；`ACPI\SWOA0E01` 当前为 phantom。 
- 直插 USB host（xHCI/OTG）仍未打通；Pro 有线/充电握把现阶段不可用。 
- 底座 USB hub 不能热插拔、`switchbt`/BthMini 稳定性等已知限制仍适用；HDMI/DP 热插入只在 `auto_dock` 任务窗口内成功过，无脚本实时检测未实现；任何 reg 修改都应保留备份、不要自动重启。

## 7. 关键文件/参考

- L4T 安装包：`F:\switch-woa\switchroot\switchroot\install\l4t.00`、`l4t.01`
- L4T 控制器文件：`F:\switch-woa\build\l4t-extract\`（`usr\bin\joycond`、`joycon-serdev.ko`、`72/89-joycond.rules`、`.config`、`modules.*`）
- L4T 源码：`F:\switch-woa\build\l4t-src\hid-nintendo.c`、`joycon-serdev.c`、`joycond-*.cpp`
- 上游：
  - L4T kernel：https://gitlab.com/switchroot/kernel/l4t-kernel-4.9 ；源码镜像 https://github.com/CTCaer/switch-l4t-kernel-4.9 （`linux-dev`）
  - joycond：https://github.com/DanielOgorchock/joycond
  - 协议参考：https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering
- Windows 现有：
  - `F:\switch-woa\repos\windows-switch\drivers\swhid\swhid.c`（HID\SWTS0001 触摸/音量/电源，非手柄）
  - `F:\switch-woa\repos\drivers\drivers\SwitchBluetooth\src\switchbt.c` + `switchbt.inf`（BCM4356A3 UART-D → BthMini）
  - `F:\switch-woa\repos\drivers\drivers\SwitchSensor\src\switchsio.c` + `switchsio.inf`（Switch Lite HDH-001，ACPI\SWOA0902，UART-C；OLED 未安装）
  - `F:\switch-woa\repos\winx\Drivers\WifiBtApp\WifiBt.c`（只做 BT Inquiry，未做配对/ACL）
  - `F:\switch-woa\repos\winx\AcpiTables\Dsdt\Dsdt.asl`（`UAR2` = "UART 2: Right Joy-Con"，`NVDA0100`，无驱动）
- 实机状态：`HID\SWTS0001`（touch/consumer）OK；`SWOA\BTH_UART_H4\0`（Bluetooth Radio/BthMini）OK；无 controller/gamepad；无已配对 BT 手柄；`swhid` 服务实际镜像 `swhid_b.sys`（`89DD6933...`）；`swhid.sys` 为不同哈希；`ACPI\SWOA0E01\0` phantom。
