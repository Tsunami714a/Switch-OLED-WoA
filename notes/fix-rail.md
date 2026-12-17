# fix-rail — OLED 掌机滑轨 Joy-Con 驱动 swrail（task-11）

日期：2026-12-18。状态：**已实现并编译出 `swrail.sys`；未部署、未重启、未热插拔、未 push**。  
只新增：`src/swrail/`、`patches/swrail-acpi-left.patch`、本 note。未改 KMD/switchbattery/其它驱动。

## 0. 重要更正：OLED 滑轨是 UART，不是 switchsio 的 SIO

读 L4T `joycon-serdev.c` 后确认（之前 `controller-rail-l4t.md` 的“复用 switchsio SIO”只适用于 Lite）：

- **非 SIO（`is_sio=false`）= Joy-Con 滑轨 / OLED**：  
  - **UART 帧**：TX magic `19 01 03`，RX magic `19 81 03`；`struct joycon_uart_packet { magic[3]; size; pad; command; header[5]; crc; data[]; }`，`size=7+data_len`，总长 `size+5`；CRC8 poly `0x8D` init 0（`0xA5` 握手包 CRC=0）。
  - **命令**：`0x91` EXTSEND（握手/MAC/baud/HID connect/rate）、`0x92` EXTRET（**子命令** + **输入报告**）、`0x94` INITRET（握手/初始化回复）、**`0xA5` HANDSHAKE**。
  - **握手**：magic `A1 A2 A3 A4` → `0xA5`（header `02 01 7E`）→ MAC `0x91{01}` → HID disconnect `0x91{11}` → HID connect `0x91{10}` → HID rate `0x91{12 04 00 00 12}`/data `0F 00 00 00`；之后 `0x92` 子命令 `REQ_DEV_INFO 0x02` 等。
  - **输入报告**：外层 `0x92`，data[0] = `0x21`（子命令回复）或 `0x30`（按键/摇杆/IMU）/`0x31`；`0x30` 布局：`id, timer, bat_con, btn[3], lstick[3], rstick[3], vibrator[1], imu[3*12]`；按键 24-bit 位图与 `hid-nintendo` 相同；IMU 3 样本，accel ±8000mG/4096、gyro ±2000dps；`bat_con` 低 4 位 0–4、bit4 充电。
  - **`joycon_serdev.c`**：`joycon_handshake`（0xA5/0x91/0x94）、`joycon_post_handshake`（REQ_DEV_INFO/校准/震动/LED/电量/input）、`joycon_serdev_receive_buf`（0x92/0x94/0xA5）。`0x3F` = button event；`0x21` = subcmd reply。
- **SIO（`is_sio=true`）= Switch Lite / Hori**：`0x91/0x92` 是另一种 SIO 帧（`sio_uart_packet`：0x91 cmd/0x92 input、`0x01/0x03/0x41`）；`switchsio` 就是这个模式，**只适用于 Lite**，不是 OLED 滑轨。
- 因此 swrail 按 **UART** 实现；`switchsio` 只复用 **VHF/CRC8/axis** 这些 helper 和工程结构，不复用 SIO 帧。`0x91/0x92` 仍实现，但语义是 UART 的 EXTSEND/EXTRET。

## 1. 已实现（`src/swrail/swrail.c`）

| 项 | 实现 |
|---|---|
| 右滑轨 | ACPI `ACPI\NVDA0100`（`UAR2`，UART-B `0x70006040`，IRQ `0x45`）；`Prepare` 从 `_CRS` 取 memory；`swrail.inf` 绑定 |
| 左滑轨 | UART-C `0x70006200`；`ACPI\SWOA0E01` 节点提案在 `patches/swrail-acpi-left.patch`（**未应用**）；driver 同样可从 `_CRS` 取地址 |
| 帧/握手 | `19 01 03` TX / `19 81 03` RX；`0xA5`、`0x91`、`0x92`、`0x94`；CRC8 `0x8D`（`SioCrc8`） |
| 初始化 | `0xA5`→MAC→HID disc/conn→HID rate→`REQ_DEV_INFO`→`SET_REPORT_MODE 0x03`(0x30)→`ENABLE_VIBRATION 0x48`→`ENABLE_IMU 0x40`→LED `0x30`→READY |
| 左右识别 | `REQ_DEV_INFO` 回复 `data[2]`：1=左、2=右（`Data[17]`）；兜底按 UART 端口（UART-B 右、UART-C 左） |
| 输入 | `0x30` 按键/摇杆/IMU；`0x3F` 按键事件也按同一布局解析；24-bit 按键 → 16 个 HID 按钮；hat；12-bit 摇杆（默认 1024/2048/3072）；IMU 3 样本取最后样本 |
| 震动 | `ENABLE_VIBRATION`；VHF **output report 4**（8 字节）→ `0x92` 发 `0x10`+8 字节 rumble only；保存 `LastRumble` 供子命令复用 |
| LED | VHF **output report 5**（1 字节）→ 子命令 `0x30`；连接时按类型点亮 1（右）/2（左） |
| 电量 | `bat_con` → VHF **report 3**（level 0–100、charging），变化时上报 |
| IMU | VHF **report 2**（count + accel xyz + gyro xyz，int16）；`0x30` 解码 |
| 热插拔 | 无硬件 detect GPIO 时用 UART 活性：READY 后超过 **1200 ms** 无输入 → `ResetRail` 重新握手；握手/命令超时 **300 ms** 重试，4 次后回到 START |
| 插着开机 | D0 进入后立即 `ResetRail` 并从 START 发 `0xA5`；不依赖「先拔出再插入」 |
| VHF | gamepad report 1（16 按钮+hat+4 轴）、IMU 2、battery 3；output 4/5；`VhfAsyncOperationComplete` 在写回调中完成 |
| 异步/电源 | D0Entry 配 UART（LCR/DLL/FIFO/MCR）；D0ExitPre 停 timer、neutral；Release 删 VHF/unmap；Passive timer 8 ms |
| 调试 | 注册表 `RailPhase`；VHF 状态；未做 IOCTL/持久日志 |

**未实现/延后**（见 §4）：硬件 detect GPIO、SPI 校准（用默认 1024/2048/3072）、3 Mbps 高波特率（停在 1 Mbps）、Combined L+R 单手柄、UART-B/C 时钟/pinmux（UEFI/ACPI）、VHF 输出/IMU 在实机验证。

## 2. 构建（已执行）

```
powershell -ExecutionPolicy Bypass -File src\swrail\build-swrail.ps1 -OutDir F:\switch-woa\build\swrail
```

- 工具：`F:\switch-woa\tools\llvm-full\LLVM\bin\clang-cl.exe` / `lld-link.exe`；WDK `10.0.26100.0` KMDF 1.15；`vhfkm.lib`、`libcntpr.lib`、`kmdf_support.c`。
- 产物：`F:\switch-woa\build\swrail\swrail.sys`，**29,088 B**，SHA-256 **`42CBFCB72BF9A299C4A2F8C064B686C762981ABD34B52C25DA4092A7DE6CD093`**；同目录 `swrail.inf`、`swrail.cdf`。
- 已用 `wide.pfx` 签名（test cert，同其它 SwitchWOA 驱动）；**没有生成 `.cat`**，设备安装前仍需 test-signing/Inf2Cat（未执行）。
- 编译中间曾修：timer 返回类型、`bufferoverflowfastfailk.lib` 拼写、`_InterlockedCompareExchange`（加 `libcntpr.lib`）、`PhaseTick/LastSend/LastInput` 必须用 `ULONGLONG`（100ns tick；否则 32 位截断导致超时逻辑错误）。

## 3. 协议/设计依据（L4T 行号，`build\l4t-src\joycon-serdev.c`）

- 帧/命令：`joycon_uart_packet` 368–382；`JC_CMD_*` 54–74；`JC_OUTPUT_*` 76–80；子命令 82–106；`JC_UART_MAGIC_*` 368–373。
- 握手：`joycon_handshake` 2739–2813（`0xA1..A4`、`0xA5`、MAC、0x20 波特率、0x11/0x10、0x12）；`joycon_read_mac` 2583–2642；`joycon_change_baud` 2645–2679；`joycon_init_handshake` 2683–2708；`joycon_init_hid_rate` 2711–2736；`joycon_post_handshake` 2891–2968。
- 命令/子命令：`joycon_send_packet` 667–718（`size=7+data`、CRC 范围、0xA5 CRC=0）；`sio_send_packet` 721–768（SIO 专用，不适用 OLED）；`joycon_send_command` 771–783；`joycon_send_subcmd` 785–815（be16 size、`0x92`、out report 0x01）。
- 接收：`joycon_serdev_receive_buf` 3014–3139（0x92/0x94/0xA5；0x21/0x30/0x31 进 `joycon_parse_report`）；`joycon_get_ctlr_info` 831–862（`data[2]` 1/2）；`joycon_parse_report` 1106+；`joycon_parse_imu_report` 1025+。
- 检测/热插拔：`joycon_detection_poller` 2970–3012；`joycon_detection_irq` 1685–1707；`joycon_enter_detection` 1711–1770；`detect-gpios`/`detect-en-gpios` 3404–3405、3495–3514；`ctlr_removed` 1593–1605。
- 校准：L4T `joycon_request_calibration` 778+ / `joycon_request_imu_calibration` 880+（SPI 0x10；SIO 模式则从 DT `sio-stick-cal-*`/`sio-imu-cal`，3322–3375）——**swrail v1 未做，默认 1024/2048/3072**。
- 参考实现：`hid-nintendo.c` 报告/校准/按键位/IMU/震动表（`build\l4t-src\hid-nintendo.c`）；`controller-rail-l4t.md`、`controller-l4t.md`。

## 4. 明确未做 / 阻塞（重要）

1. **UART-B / UART-C 时钟、pinmux、reset 未在 DSDT/驱动里显式配置**。  
   - `UAR2` 只有 `_CRS`（base 0x70006040、IRQ 0x45、DMA）；没有 UART-B clock/pinmux。UEFI 是否已经使能 UART-B 未知。  
   - 左滑轨 UART-C 节点缺失；`Sio.asl` 的 UART-C 时钟/pinmux 只在 `SWITCH_LITE_SIO` 下。  
   - **这是上机前最重要的阻塞**：没有时钟/pinmux，UART 无数据。需要 UEFI/ACPI 补丁（参考 `repos\winx\AcpiTables\Dsdt\t214\Sio.asl` 的 CAR/SMUX/SGIO），或 driver 里加 CAR/clock 配置（需硬件验证）。  
   - 本次只提供 `patches/swrail-acpi-left.patch` 提案，**未应用**。
2. **波特率假设**：右 UART-B 用 divisor 3（48 MHz→1 Mbps），左 UART-C divisor 1（16 MHz→1 Mbps）。**未实机确认**；如果 UEFI/时钟不同，需要改 `EnterD0`。
3. **高波特率 3 Mbps 未实现**：L4T 在握手后 `0x20` 切 3M；swrail 停在 1M。可能影响输入率/握手兼容性，需实测；若控制器/固件要求高波特率，再补 `0x20` + host divisor 切换。
4. **detect GPIO**：v1 没有硬件 detect，只有 UART 活性超时（1200 ms）。右 UAR2 没有 detect GPIO；左 ACPI 提案也没加。真正“拔出检测”应加 detect/detect-en GPIO 或复用 L4T 方案。
5. **校准**：默认 1024/2048/3072；未读 SPI 校准（摇杆/IMU）。实机摇杆边缘可能偏；下一步可加 SPI 0x10 读 0x603D/0x6046、0x6020–0x6037。
6. **VHF 输出/IMU/电量未实机验证**；`WriteReport` 取 reportBuffer[0] 作为 report ID（与 switchsio 一致）；VHF/HID 是否把输出报告按预期送到回调需测。Windows 是否显示 battery collection 也未知。
7. **左右合并**：v1 每个滑轨实例是一个 gamepad（右/左各一个），未做 `joycond` 的 Combined；若要求“左右插上=一个手柄”，需 VHF 第二实例/合并逻辑（后续）。
8. **左滑轨**：除 ACPI/UEFI 外，driver 走同一 UART 实现；`ACPI\SWOA0E01` 当前 phantom，需确认 HID 唯一性。
9. **未部署**：没有把 `swrail.sys` 放到 Switch、没有 `pnputil`、没有 test-signing/重启/热插拔；也没有真实 Joy-Con 输入测试。所有协议结论来自 L4T 源码与静态审查。
10. **SIO 误判修正**：OLED 走 UART；`switchsio` 的 SIO 帧（0x91/0x92 + 0x01/0x03/0x41）是 Lite 专用，**不要**把 `switchsio` 直接当 OLED 驱动；本 driver 仅在 helper 层复用其 VHF/CRC/axis 思路。

## 5. 上机验证步骤（待 UEFI/ACPI 与签名之后）

1. 构建/签名：`build-swrail.ps1`；Inf2Cat 生成 `swrail.cat`（或测试模式下直接 `pnputil /add-driver swrail.inf /install`）。
2. 右滑轨：插右 Joy-Con；`Get-PnpDevice | ? InstanceId -match 'NVDA0100'` 应显示 `swrail`；`Get-PnpDevice -Class HIDClass` 出现 gamepad；`joy.cpl` 验 A/B/X/Y、R/ZR、+、R3、Home/Capture、摇杆；IMU 报告/电量变化。
3. 插着开机：开机前右 Joy-Con 在滑轨；应直接完成握手（D0 即 START），不需要拔插。
4. 热插拔：READY 后拔出 → 1200 ms 无输入归零；再插入 → 重新握手；检查 `RailPhase` 是否回到 7/READY。
5. 左滑轨：应用 ACPI/UEFI 补丁后，插左 Joy-Con；`SWOA0E01` 绑定；`REQ_DEV_INFO` 应报 type=1；按键/摇杆/IMU/LED。
6. 输出：从 HID 测试工具发 output report 4（8 字节 rumble）/5（LED）；确认控制器响应（未验证，先看 `RailPhase`/日志）。
7. 不配对蓝牙：验证时 `switchbt`/BthMini 不参与；不要用蓝牙连接 Joy-Con。

## 6. 文件

- 新驱动：`src/swrail/swrail.c`、`sio_protocol.h`、`kmdf_support.c`、`swrail.inf`、`swrail.cdf`、`build-swrail.ps1`、`README.md`
- ACPI/UEFI 提案：`patches/swrail-acpi-left.patch`（**未应用**）
- 构建产物：`F:\switch-woa\build\swrail\swrail.sys`（`42CBFCB7...`，29,088 B）
- 参考：`notes/controller-rail-l4t.md`、`notes/controller-l4t.md`；L4T 源码 `F:\switch-woa\build\l4t-src\joycon-serdev.c`
- 未部署/未重启/未热插拔/未 push；与 KMD/switchbattery 文件不重叠。
