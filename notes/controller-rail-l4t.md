# 掌机滑轨 Joy-Con 直插可用（OLED，参考 L4T joycon-serdev）

> 需求更正：Switch OLED **掌机模式**下左右 Joy-Con 直接插滑轨就能用，**不需要蓝牙配对**。  
> 只读研究；未改系统/驱动/卡，未重启、未热插拔、未 push。  
> 结论：**Windows 当前没有 OLED 滑轨驱动**。右滑轨的 ACPI 已有（`UAR2`/`NVDA0100`，UART-B `0x70006040`），**左滑轨在 DSDT 中缺失**（UART-C `0x70006200`，只在 Lite 的 `Sio.asl` 里）；`switchsio` 是 **Switch Lite HDH-001 专用**、当前未安装。最小方案不是写蓝牙，而是**复用 `switchsio` 的 SIO 协议/VHF 骨架，给 OLED 左右滑轨各建一个实例**（左 UART-C + 右 UART-B），再按 L4T `joycon-serdev` 补握手、detect/热插拔、校准、按键/摇杆/IMU/震动/LED/电量，最后用 VHF 合成“左右 Joy-Con”或两个手柄。

## 1. OLED 左右滑轨硬件 / ACPI / UART 资源

### 1.1 L4T 的总线分配（权威）

L4T `.ini` 的 `uart_port` 说明（Switchroot wiki；与 L4T `joycon-serdev` 的 `nintendo,sio` 节点一致）：

| 端口 | Tegra UART | 地址 | 用途 |
|---|---|---|---|
| 1 | UART-A | `0x70006000` | board serial log（不是 Joy-Con） |
| **2** | **UART-B** | **`0x70006040`** | **右 Joy-Con 滑轨**（= Windows DSDT `UAR2`） |
| **3** | **UART-C** | **`0x70006200`** | **左 Joy-Con 滑轨**；Switch Lite 也在这条 |
| 4 | UART-D | `0x70006300` | 蓝牙 BCM4356（`switchbt`） |

因此 **OLED 左右滑轨 = UART-C(左) + UART-B(右)**；**Lite = UART-C 单口**。L4T 里 `joycon-serdev` 由 **serdev** 绑定到这两条 UART，`nintendo,sio` 属性区分 SIO；左右由设备信息回应识别，不是靠 DTB（见 §2.3）。

### 1.2 Windows DSDT 现状（`repos/winx/AcpiTables/Dsdt/Dsdt.asl`）

- **右滑轨已有**：`Device (UAR2)`（100–115 行），`_HID "NVDA0100"`、`_UID 1`、`_STA 0x0F`；`_CRS = CRS3(0x70006040, 0x40, 0x45, 0x09, 0x02)`：  
  - memory `0x70006040` len `0x40`；  
  - IRQ `0x45`（69）；  
  - `CRSD(0x09, 0x02)` 两个 FixedDMA 项：第一项请求 `0x09`/通道 `0x02`，第二项 `REQ2 = 0x09|0x20 = 0x29`、通道 `0x02+1 = 0x03`（按 `CRSD` 定义 `REQ2=Arg0|0x20`、`CHN2=Arg1++`）；  
  - **没有 clock/pinmux/detect GPIO**；UEFI/L4T 侧如何配 UART-B 未在 DSDT 注释里说明。  
  - 当前 Windows：**无驱动绑定**，UAR2 是空的。
- **左滑轨没有**：DSDT 中只有 `UART 2: Right Joy-Con`；没有 UART-C 节点。`t214/Sio.asl` 的 `SIO0`（`_HID "SWOA0902"`）是 **Lite** 专用，且只在 `#ifdef SWITCH_LITE_SIO` 时包含（`Dsdt.asl` 779–780 行）。其资源：  
  - `Memory32Fixed 0x70006200, 0x40`、IRQ **78**、`GpioIo ... {171}`；  
  - ACPI 内用 `OperationRegion` 打开 UART-C 时钟/pinmux/reset（`SCAR` 0x60006000、`SMUX` 0x70003000、`SGIO` 0x6000D000 等），并处理 detect/home 引脚。  
  - **OLED 的左滑轨就是这条 UART-C**，但 OLED 没有这个 ACPI 节点，UEFI 是否已经上电/配 pinmux 也未验证。
- **`ACPI\SWOA0E01\0`**：当前设备树中不存在该 `_HID`（DSDT 的 SWOA 列表没有它）；实机为 **phantom**（`CM_PROB_PHANTOM`）。它可能是早期/其他 ACPI 表遗留的“左滑轨/检测”节点，**不能当作现有资源**；可作为将来左滑轨 ACPI 的候选 ID 或直接新建。
- **`SWOA0902`** 当前 OLED 上也不存在（无 Lite SIO 设备）；`switchsio.sys` 未安装（`System32\drivers` 无、服务无）。
- 相关：UART-D `BTH0`（`SWOA0B01`）是蓝牙；`switchbt` 已用，与滑轨无关。UART-A 是板级串口；不要和滑轨混用。

## 2. L4T `joycon-serdev` 参考实现要点

源码：`F:\switch-woa\build\l4t-src\joycon-serdev.c`（113,302 B，来自 `CTCaer/switch-l4t-kernel-4.9` `linux-dev`；GPL-2.0+）。L4T 根fs 根模块 `joycon-serdev.ko`，`CONFIG_JOYSTICK_JOYCON_SERDEV=m`、`CONFIG_JOYCON_SERDEV_FF=y`。

### 2.1 通道与资源

- `serdev_device_open` + `serdev_device_set_client_ops`；`is_sio = of_property_read_bool("nintendo,sio")`（3277 行）；**SIO 模式**使用 `sio_home/por/rst-gpio`、SIO 时钟（`sio_pclk_pll`/`sio_pclk`/`sio_pclk_mux`/`sio_clk`、`sio-clock-rate`）；非 SIO 模式用普通 serdev。
- 设备树属性（probe 3264–3375 行）：`sio-stick-cal-l` / `sio-stick-cal-r`、`sio-stick-cnt-off-l/r`、`sio-imu-cal`、`detect-gpios`、`detect-en-gpios`、`charger` regulator 等。  
  - **校准来自 DT 的 prodinfo/settings 值**（不是 SPI 读）：probe 直接 `of_property_read_u32_array` 填 `stick_cal_x/y` 和 `accel_cal/gyro_cal`；Windows 没有 DT，需改为 **SPI 0x10 读校准**（同 `hid-nintendo` 的 `0x603D/0x6046/0x6020–0x6037/0x8010/0x801B/0x8026`）或先内置默认值。
- **左右识别**：`joycon_get_ctlr_info`（831–862 行）发 `JC_SUBCMD_REQ_DEV_INFO (0x02)`，读回复 `report->reply.data[2]`：**1 = 左 Joy-Con，2 = 右 Joy-Con**；`JOYCON_TYPE_LEFT/RIGHT`。设备字符串 `Nintendo Switch Left/Right Joy-Con Serial`、`Nintendo Switch Lite Gamepad` 也在模块中。  
  - Windows 也可按端口直接区分（UART-C=左、UART-B=右），但设备信息回复仍应读取以确认类型/固件/MAC。
- **热插拔/检测**：`detect-gpios` + `detect-en-gpios`（3404、3495–3514 行），`joycon_detection_irq` 下降沿 + debounce 32 ms；插入后 `joycon_enter_detection` 设 **low baud**、使能充电 regulator、等待 detect settle，再 queue `detection_worker`；`joycon_detection_poller` 轮询；拔出/移除时 `ctlr_removed=true`、停 input/IMU、重新进入检测（1685–1769、1593–1605、1786 等）。  
  - L4T 同时支持**已插着开机**：先检查 `detect_gpio` 为低则直接 queue detection（1754 行）。
- 另有 `sio` 侧 `detect`/`serdev` 错误处理、CRC8、流式组包（`sio_uart_packet`/`sio_input_report`，414/433 行）；最大帧 `JC_SIO_MAX_UART_PKT_SIZE`。

### 2.2 SIO 帧/握手/命令（L4T 数值）

- 串口命令：`JC_CMD_HANDSHAKE = 0xA5`（58 行）；`JC_INIT_HID_DISCONNECT = 0x11`；`JC_INIT_SET_BAUDRATE = 0x20`（66 行）；baud 低/高（`JC_UART_BAUD_LOW/HIGH`）在检测/初始化时切换（`joycon_set_baudrate`，1672–1682 行）。
- SIO 头：`JC_SIO_OUTPUT_RPT = 0x91`、`JC_SIO_INPUT_RPT = 0x92`、`ACK = 0x80`、`STATUS_OK = 0x00`（109–112 行）。  
- SIO CMD：`INIT = 0x01`、`VER_RPT = 0x03`、`INPUTREPORT = 0x41`、`IAP_VER = 0x42`（115–118 行）。
- CRC8：多项式 **0x8D**，初值 **0x00**（359–360 行）；SIO 输出帧有 header CRC 与 payload CRC（`sio_send_packet`，721–749 行）；握手包 `packet->crc = 0` 特例（695–698 行）。
- 输入/输出/子命令：与 `hid-nintendo` 同源；`sio_input_report` 包含报告/按键/摇杆/IMU；`JC_OUTPUT_RUMBLE_AND_SUBCMD 0x01`、`JC_OUTPUT_RUMBLE_ONLY 0x10`；子命令 `REQ_DEV_INFO 0x02`、`SET_REPORT_MODE 0x03`、`SPI_FLASH_READ 0x10`、`SET_PLAYER_LIGHTS 0x30`、`ENABLE_IMU 0x40`、`ENABLE_VIBRATION 0x48` 等（与 `hid-nintendo.c` 一致）。
- 初始化顺序参考：检测 → low baud → `0xA5` 握手/`0x11` 断开 HID → `0x20` 设 baud → 版本/设备信息（type）→ `0x03` report mode → `0x48` 震动 → `0x40` IMU → 输入创建/轮询；`joycon_serdev_probe` 末尾创建 input/IMU/led/power/rumble（2946 行等）。
- **输入报告**：`sio_input_report`；按键/摇杆/IMU/震动/电量与 `hid-nintendo` 同布局；IMU 3 样本、accel/gyro 校准；SIO 报告的 CRC/长度校验在 `SioPush`/`SioInputReport` 等实现（`switchsio` 的 `sio_protocol.h` 是同一 SIO 协议的 Windows 现成实现，见 §3.2）。  
- 震动/LED/电量：`led_worker`、`rumble_worker`、`power_supply`；4 个 player LED、home LED；`power_supply` 电量；L4T `joycon-serdev` 与 `hid-nintendo` 共用大部分定义。

### 2.3 `joycond`（滑轨也要合并）

- L4T 滑轨驱动输出**每个物理 Joy-Con 的 evdev**；`joycond` 再合成 Combined（`Nintendo Switch Combined Joy-Cons`，uinput；详见 `notes/controller-l4t.md` §2.3）。
- 滑轨路径上 L4T 的 `joycon-serdev` **不负责合并**；Windows 要“插上就能用”，要么：
  - 暴露**两个** HID gamepad（左/右），由游戏分别选；或
  - 在驱动/用户态做等价 `joycond` 的 **Combined VHF**（推荐，体验与 L4T/掌机一致）。
- 热插拔时 L4T `joycond` 会保持/重建 Combined；Windows 也应处理单侧插入/拔出。

## 3. 当前 Windows 侧（只读核对）

### 3.1 已有但**不是**滑轨手柄的驱动

- `swhid` 服务实际运行 **`swhid_b.sys`**（`89DD6933...`，32,160 B）；`swhid.sys` 为不同哈希旧文件；功能是 FTS4 触摸 + 音量/电源/RTC/背光（`HID\SWTS0001`，VID 057E/PID 2003）——**与 Joy-Con 滑轨无关**。`swhid` 不能被当作手柄驱动改。
- `switchsio`：**Switch Lite HDH-001** 专用，`ACPI\SWOA0902`；当前 OLED 上**未安装**（无 `switchsio.sys`/无 `SWOA0902`）。它是 **UART-C** 的 SIO 实现，**只支持 Lite 单个手柄**，报告描述符 = gamepad(report1)/mouse(2)/keyboard(3)，VHF 上报；**没有**左右 Joy-Con、没有 OLED、没有热插拔检测（仅 Home GPIO）、没有校准/震动/LED/电量。
- `UAR2`（`NVDA0100` UID1，right Joy-Con）：**ACPI 存在但无驱动**。
- 左滑轨：**无 ACPI 节点、无驱动**；`SWOA0E01` phantom。
- 当前 HIDClass 只有 `HID\SWTS0001` touch/consumer；没有 gamepad/joystick；蓝牙没配对手柄（本需求不走 BT）。

### 3.2 `switchsio` 里可复用的部分（重要）

`repos\drivers\drivers\SwitchSensor\src\sio_protocol.h` 已经实现了与 L4T `joycon-serdev` **同一套 SIO 协议**：

- `SioInit=0x01`、`SioVersion=0x03`、`SioInput=0x41`、`SioAck=0x80`、header 8 字节、`SioCrc8`（poly **0x8D**，init 0）、`SioCommand(0x91 头)`、`SioPush`（0x92 收包）、`SioInputReport`（解码为 `SIO_PAD`/`SIO_MOTION`）；`SIO_PAD` 按键/hat/4 轴；`SIO_MOTION` accel mg；`SioMouse`/`SioKeyboard`/`SioPointer`（Lite 专属的鼠标/OSK 逻辑，OLED 可不用）。
- `switchsio.c` 的 UART 轮询/组包（`PollMs=8`、`ResponseMs=300`、`Command` 状态机 `SioInit→SioVersion→SioInput` 0x252–0x360 行）、VHF HID 上报（`VhfReadReportSubmit`、`PAD_REPORT` 12 字节 = Id/Buttons/Hat/Axis[4]）、`SIO` 流解析、`SIO_MOTION` 传感器读取，都可直接搬到 OLED。
- **限制/需改**：
  - `Prepare()` **硬编码 UART 地址 `0x70006200`**（450–451 行），只会在 `_CRS` 里找这个地址；
  - 要求 `_CRS` 里必须有一个 **GPIO connection**（Home，454–461 行）；OLED Joy-Con 的 Home 在报告里，不需要该 GPIO，需改为可选；
  - 没有 detect/热插拔（Lite 固定）；
  - 没有 L4T 的 `0xA5`/`0x20` 握手（`switchsio` 从 `SioInit/SioVersion` 开始；需确认 OLED rail 是否必须先 `0xA5`/低 baud/`0x20`）；
  - `sio_protocol.h` 的 `SIO_PAD` 是 Lite 布局（含鼠标/OSK 键），OLED 左右 Joy-Con 的按键语义需按 L4T 的 `BUTTON_STATUS` 位图/左/右类型映射；
  - 单独 `switchsio` 只对应 UART-C；**右滑轨 UART-B `0x70006040` 需要第二实例/参数化**；
  - 没有 left/right 类型识别（按端口/设备信息补）。

## 4. OLED 滑轨最小实现方案 / 补丁点

### 4.1 总体路线（推荐）

**复用 `switchsio` 的 SIO 协议/VHF 代码 → 新驱动 `swrail`（或把 `SwitchSensor` 泛化为 `SwitchRail`）→ 左右各一个 UART 实例 → 可选 VHF Combined。** 不走蓝乐（`switchbt`/`BthMini`），不改 `swhid`/`swhid_b`。

### 4.2 最小可落地顺序

1. **右滑轨（UART-B，ACPI 已有）**：
   - 新 INF 匹配 **`ACPI\NVDA0100`（UID 1 / `UAR2`）**；或按实例 ID 区分。
   - 复用 `switchsio.c` 的 SIO 站机/VHF/PAD 解码，但把 UART 地址做成 `0x70006040`/从 `_CRS` 读取；Home GPIO 可选；加 **detect/热插拔**。
   - 关键补：**UART-B 的时钟/pinmux/reset**（DSDT 的 `UAR2` 只有 base/IRQ/DMA，无 `Sio.asl` 那种 `OperationRegion`；需在 driver 或 ACPI/UEFI 补，参考 `Sio.asl` 的 UART-C 配置）；**detect GPIO**（当前 DSDT 无，L4T 用 `detect-gpios`/`detect-en-gpios`；需加 ACPI 或先轮询/假设常插）。
   - 先验证右 Joy-Con 插上：`UAR2` 绑定 → 设备信息 type=2 → 按键/摇杆/IMU/震动/LED/电量。
2. **左滑轨（UART-C，ACPI 缺失）**：
   - 在 `Dsdt.asl` 增加 OLED 左滑轨节点（可复用 `Sio.asl` 的资源/时钟/引脚，但 **不要只在 `SWITCH_LITE_SIO` 下**）：`0x70006200`、IRQ **78**、detect GPIO（Lite 用 GPIO 171；OLED 左右 detect 需按硬件确认）、Home/por/rst 等；`_HID` 建议新用 `SWOA0E01`（若确认 phantom 可复用）或 OLED 专用的新 ID；或把 `SWOA0902`/`switchsio` 扩展为 OLED 兼容（不推荐直接改 Lite 语义）。
   - **UEFI** 必须给 UART-C 上时钟/pinmux（`Sio.asl` 的 `SCAR/SMUX/SGIO` 可作为模板）；否则 UART 无输出，驱动无法通信。
   - 驱动实例：UART-C 地址 `0x70006200`，设备信息 type=1（左）；同样加 detect/热插拔。
3. **左右合并**：
   - 最小可先暴露**两个 HID gamepad**（`UART-C` 左、`UART-B` 右）；若要求“插上就是一个手柄”，在驱动/用户态做 **`joycond` 等价 Combined VHF**（左右 evdev/报告合并；水平/分离；`BTN_TRIGGER_HAPPY` 映射可参考 `virt_ctlr_combined.cpp`）。
   - 左右识别：端口（C=左/B=右）+ `REQ_DEV_INFO` 回复 `data[2]`（1 左/2 右）。L4T `joycon-serdev` 的 `joycon_get_ctlr_info` 831–862 行。
4. **按键/摇杆/IMU/震动/LED/电量**（与 L4T 对齐）：
   - 报告格式/位图/12-bit 摇杆/`bat_con`/IMU 3 样本/校准沿用 L4T `joycon-serdev`（与 `hid-nintendo` 同源）；`sio_protocol.h` 已能解 PAD/MOTION，需补按键位图到 HID 的映射、左右手柄类型差异（S/L/R 等）。
   - **校准**：L4T 走 DT `sio-stick-cal-*`/`sio-imu-cal`（prodinfo/settings）；Windows 无 DT → 读 **SPI 0x10**（`0x603D/0x6046`、`0x6020–0x6037`、`0x8010/0x801B/0x8026`）或先用默认值（center 2048/min1024/max3072；IMU 默认同上）；否则摇杆边缘/中点不准。
   - **震动/LED**：L4T `joycon-serdev` 有 rumble/LED worker 和 4 player LED/home LED；`switchsio` 目前没有，需补子命令 `0x48`/`0x30`/`0x38` 与 8 字节震动表；电量可用 `bat_con` 上报 battery collection 或只在 HID 上报。
   - **热插拔**：检测 GPIO 下降沿 + 去抖 + 检测线程（L4T 1685–1769、3495–3514 行）；插入后 low baud/`0xA5`/`0x20` 重初始化；拔出停止输入、LED、IMU；重插重建。`switchsio` 目前没有，需要新增。
   - **握手**：L4T `0xA5`（`JC_CMD_HANDSHAKE`）+ `0x11`/`0x20`；`switchsio` 目前只 `0x91/0x92` + `SioInit/Version/Input`。在 OLED rail 上先抓一次 L4T/逻辑分析确认是否必须 `0xA5`/低 baud；若必须，按 L4T 加握手/波特率切换（`joycon_serdev` 的 `JC_UART_BAUD_LOW/HIGH`）。
5. **ACPI/UEFI 补丁点**（最高风险/最先阻塞）：
   - `repos/winx/AcpiTables/Dsdt/Dsdt.asl`：新增左滑轨 UART-C 节点；给 `UAR2` 补 UART-B 时钟/pinmux/detect（或改由 UEFI 做）；把 `Sio.asl` 的 UART-C 时钟/引脚/检测逻辑用于 OLED 左滑轨，而不是只 `SWITCH_LITE_SIO`。
   - `t214/Sio.asl`：可 refactor 出 UART-C/UART-B 公共资源片段；保留 Lite `SWOA0902` 语义，另建 OLED 节点（`SWOA0E01` 或新 ID）。
   - `UEFI`（edk2 / NintendoSwitchPkg）：上电 UART-C/UART-B 时钟、pinmux、reset/detect；否则 driver 写了也没数据。
   - 驱动 INF：`NVDA0100` UID1（右）+ 新左节点；不要用 `SWOA0902` 直接覆盖 Lite。
6. **驱动代码补丁点**（若以 `switchsio` 为底）：
   - `Prepare()` 读取/参数化 UART base（0x70006200 / 0x70006040），不要把 0x70006200 写死；Home GPIO 改为可选（OLED）；
   - 新增 `detect`/热插拔状态机、`0xA5`/`0x20` 握手（若实测需要）、左右类型（`data[2]` / 端口）、SPI 校准、震动/LED/电量、Combined VHF；
   - `SIO_PAD`/报告映射按左右 Joy-Con 的按键位重排；`switchsio` 的鼠标/OSK 逻辑 OLED 可保留但默认不启用；
   - `switchsio.inf` 复制为 `swrail.inf`/`switchrail.inf` 或泛化，绑定 UAR2/UART-C 两个实例（每实例一个小型 `SIO_DEVICE`）。
7. **验证**（见 §5）；**不要**把 `UAR2` 当作已经能工作；当前没有 `switchsio`/rail 驱动。

## 5. 验证方法

### 5.1 右滑轨（UART-B）
1. 插入右 Joy-Con（掌机）；`Get-PnpDevice | ? InstanceId -match 'NVDA0100|UAR2|SWOA'` 应看到 `UAR2` 驱动绑定。
2. 设备信息：type=2（右）；`Get-PnpDevice -Class HIDClass` 应出现 gamepad（或新 HID）；`joy.cpl` 按键/摇杆。
3. 硬件：A/B/X/Y、L/R、ZL/ZR、+/-、Home/Capture、L3/R3、方向键、摇杆（左/右）；IMU；震动；LED；电量。
4. 热插拔：拔出→设备移除/输入停止；插入→重新初始化/恢复；插着开机也应工作（L4T 1754 行逻辑）。
5. 若完全没有 UART 数据：优先查 **UART-B 时钟/pinmux/reset** 与 **detect**，再看 `0xA5`/`0x20` 握手/波特率。

### 5.2 左滑轨（UART-C）
1. 先确认 ACPI 新节点（`SWOA0E01`/新 ID）出现、资源 `0x70006200`/IRQ78/GPIO；`SWOA0902`（Lite）不应在 OLED 上误绑。
2. 插入左 Joy-Con：type=1；按键/摇杆/IMU/震动/LED/电量；`joy.cpl`。
3. 左右同时：两个 HID 或 Combined VHF；掉一侧/双侧；水平/分离（若做 Combined）；L4T `joycond` 行为对照。
4. 热插拔：左右各自插拔、插着开机、睡眠恢复；L4T `joycon-detection` 逻辑对照（detect 下降沿/debounce/低波特率回归）。
5. 若左 UART 无数据：查 **UEFI 是否给 UART-C 上时钟/pinmux**（`Sio.asl` 的 clock/pinmux 区域）以及 detect GPIO。

### 5.3 对照/调试
- L4T 参考：`evtest`、`joycond`、`hidraw`；L4T 设备名 `Nintendo Switch Left/Right Joy-Con Serial`。
- Windows：`joy.cpl`、`Get-PnpDevice -Class HIDClass`、`Get-PnpDeviceProperty`；必要时用逻辑分析仪/串口抓 `0x91/0x92`、`0xA5`、`0x41`。
- 不要用蓝牙配对作为滑轨验证；滑轨验证应完全无 `switchbt`/`BthMini` 参与。

## 6. 风险 / 未验证

- **未做硬件验证**：没有实操插滑轨/改 ACPI/UEFI；上述资源来自 DSDT/`Sio.asl`/L4T `.ini`/L4T 源码。
- **左滑轨 ACPI 缺失**是最先阻塞项；`SWOA0E01` 当前是 phantom，不能直接假设可用；需要新增/启用节点与 UEFI 时钟/pinmux/detect。
- **右 UAR2** 只有 base/IRQ/DMA，无 clock/pinmux/detect；UEFI 是否已配 UART-B 未知；`CRS3` 的 IRQ `0x45` 需实机确认。
- `switchsio` 硬编码 0x70006200、强依赖 Home GPIO、无 detect/校准/震动/LED/电量/Combined；只能复用协议/VHF，不是“装上就支持 OLED”。
- L4T `joycon-serdev` 校准来自 **DT prodinfo/settings**；Windows 需 SPI/默认值，否则摇杆不准确。
- 蓝牙 `switchbt` 已通与本任务无关；不要为滑轨引入 BT 配对。
- `Sio.asl` 的 GPIO 171 在 Lite 上是 Home/检测；OLED 左右滑轨的 detect/Home 引脚需按硬件确认，不能照搬。
- 需要改 DSDT/UEFI/驱动并重启才能验证；本次只读、未改任何文件（除本 note）。

## 7. 关键参考/文件

- L4T `.ini`/uart_port 映射：Switchroot wiki `Linux Boot Configuration`（`uart_port`: 1 UART-A board、2 UART-B right Joy-Con、3 UART-C left Joy-Con、4 USB）  
  https://wiki.switchroot.org/wiki/linux/linux-boot-configuration
- L4T `joycon-serdev` 源码：`F:\switch-woa\build\l4t-src\joycon-serdev.c`（`CTCaer/switch-l4t-kernel-4.9` `linux-dev`；上游 `https://gitlab.com/switchroot/kernel/l4t-kernel-4.9`）
- L4T rootfs/模块/udev：`F:\switch-woa\build\l4t-extract\`（`joycon-serdev.ko`、`joycond`、`.config`、`modules.*`）
- L4T Joy-Con 反向资料：`https://github.com/dekuNukem/Nintendo_Switch_Reverse_Engineering`
- Windows DSDT/UAR2/Lite Sio：`F:\switch-woa\repos\winx\AcpiTables\Dsdt\Dsdt.asl`（`UAR2` 100–115 行；`SWITCH_LITE_SIO` 779–780 行）、`...\t214\Sio.asl`
- Windows 现有 SIO/VHF：`F:\switch-woa\repos\drivers\drivers\SwitchSensor\src\switchsio.c`、`sio_protocol.h`、`switchsio.inf`（ACPI\SWOA0902；当前 OLED 未装）
- 蓝牙/触摸现状见 `F:\switch-woa\notes\controller-l4t.md`（本需求不使用）
- 实机现状（2026-12-18）：`UAR2` 无驱动；无 gamepad；`SWOA0E01` phantom；`swhid_b` 仅触摸；`switchsio` 未安装；无已配对手柄。
