# fix-rail-uefi-acpi — OLED 滑轨 UART-B/UART-C 时钟/pinmux/detect + 左滑轨 ACPI（task-12）

日期：2026-12-18。状态：**只产补丁/代码；未部署、未刷机、未重启、未热插拔、未 push**。  
产物：更新 `patches/swrail-acpi-left.patch`、新增 `patches/swrail-uefi-uart.patch`、`src/swrail/swrail.c` 增加 ACPI `SPWR` 调用并重编（`F:\switch-woa\build\swrail\swrail.sys`，30,112 B，SHA-256 `115A31D304841D53...`）。  
**task-13 更新（2026-12-18）**：已在 VPS 上安装 `iasl`/交叉工具链并**实际编译 DSDT**（0 errors；AML 1,466 B，SHA-256 `367c5800...`）；补丁已改为 **valid unified diff**；UEFI 构建尝试见 `notes/fix-rail-build.md`（EDK2 BaseTools 与 Ubuntu 26.04 GCC 15 的 Pccts 兼容问题；结果以该 note 为准）。以下原文保留。

## 1. UEFI 项目与 ACPI/DSDT 更新流程（已定位）

| 项目 | 路径 | 用途 |
|---|---|---|
| **OLED UEFI** | `F:\switch-woa\repos\windows-switch` | `uefi/build.sh`（Docker）→ `uefi/container-build.sh`：EDK2 `edk2-stable202102` + 上游 `imbushuo/NintendoSwitchPkg` + `patches/*.patch`；输出 `uefi/out/NintendoSwitch.fd`。ACPI/DSDT 在 **NintendoSwitchPkg** 内；OLED 的 DSDT 改动以 `dl/patches/nintendoswitchpkg-*.patch` 形式维护（当前 `nintendoswitchpkg-zzzzzzzzzzzzzzzzzzzwifi-win11only.patch` 里有 `UAR2` 及其 `_STA=0` 的隐藏逻辑）。 |
| **WinX（Lite 参考）** | `F:\switch-woa\repos\winx` | `Tools/build.sh` / `build-woa.sh`（EDK2 + `NintendoSwitchPkg`，AARCH64）；`AcpiTables/Dsdt/Dsdt.asl` + `t214/Sio.asl`；`Drivers/PinMuxDxe`、`Drivers/ClockManagementDxe`。`Dsdt.asl` 中 `UAR2` 为 `_STA=0x0F`。 |
| **ACPI 编译/更新** | `AcpiTables/AcpiTables.inf` + `Dsdt/Dsdt.asl` | 由 EDK2 build 调用 iasl 生成 DSDT AML；WinX `Dsdt.asl` 的 `#include`/宏（`SWITCH_LITE_SIO`、`SWITCH_ACPI_*`）在构建时展开。`WOA-ACPI-NOTES.md` 提醒新版 iasl 可能生成 Windows 不认的 ACPI 6.x opcode；本项目当前用 EDK2 内 iasl。 |
| **关键发现** | `dl/patches/nintendoswitchpkg-...wifi-win11only.patch` | OLED 现有 win11 补丁把 `UAR2` 的 `_STA` 设为 `Zero`，注释：**"AArch64: UART B is not clocked; … touching it raised an SError. Hidden from the OS."** → **右滑轨必须先把 UART-B 时钟开了并取消隐藏**；这是 swrail 右滑轨的先决条件。 |

`iasl.exe`、Docker 在本机均不可用（WSL 也没有可用 iasl），所以本次**没有**编译 AML/UEFI；见 §5。

## 2. 已确认的硬件/UEFI 资源

- **UART-B（右）**：`0x70006040`、IRQ `0x45`、`UAR2`/`NVDA0100` UID1；`UAR2` 已在 DSDT（WinX 可见，OLED win11 补丁里隐藏）。
- **UART-C（左）**：`0x70006200`、IRQ `78`；WinX `t214/Sio.asl` 的 `SWOA0902` 是 **Lite** 节点；OLED 需要新节点（**不要**复用 `SWOA0902`）。
- **UEFI pinmux**：WinX `Include/Device/PinMux.h` 的板级表**已包含**：
  - UART2：`UART2_TX_PG0`/`RX_PG1`/`RTS_PG2`/`CTS_PG3` → `UARTB`（121–125 行）
  - UART3：`UART3_TX_PD1`/`RX_PD2`/`RTS_PD3`/`CTS_PD4` → `UARTC`（194–197 行）
  - UART1/UART4 也在表里。**pinmux 不是缺口**（OLED package 若缺 UART3 行，照抄这四行即可；见 UEFI patch 可选段）。
- **UEFI 时钟**：`Drivers/ClockManagementDxe/ClockManagement.c` 有 `EnableUart(DeviceIndex)` → `clock_enable_uart(idx)`；`Library/ClockLib/ClockLib.c` 的 `_clock_uart[]`：**0=UART A，1=UART B，2=UART C，3=UART D**（`ClockLibPrivate.h`）。`ClockManagementDxeInitialize` 目前**没有**调用 UART B/C 的使能 → 与 win11 补丁的“UART-B not clocked”一致。`clock_enable_uart` 走 `legacy_clock_enable`：reset、enable、写 `CLK_SOURCE_UARTB/C`（div=0/source=0=PLLP）、解 reset。
- **UART-C 时钟/引脚**：`t214/Sio.asl` 的 `SPWR` 给出 UART-C 16 MHz 配置（`USRC=0x01000031`、`VCNF=0x8000`、`UTXP/URXP/URTS/UCTS`、`ESRC=0x400000CA`、`CKEN/CKMX` 等）；OLED 左滑轨沿用 UART-C，`SWOA0E01` 的 `SPWR` 即按此裁剪（**去掉 Lite SIO 的 POR/BOT/RST/HOMP/MCLK/SIO flash boot**）。
- **Detect GPIO**：**未找到 OLED 左右滑轨的 detect 引脚映射**。L4T `joycon-serdev` 用 `detect-gpios`/`detect-en-gpios`（可选）；WinX `PinMux.h` 没有 Joy-Con detect 行；Lite `Sio.asl` 的 `GPIO 171` 被 `switchsio` 当 Home 使用，**不能直接当作 OLED detect**。当前：
  - `SWOA0E01` `_CRS` 里放 `GPIO 171` 作为**占位**（待 L4T DTS/实测确认）；
  - `swrail` v1 热插拔仍用 **UART 活性超时 1200 ms**，不依赖该 GPIO；
  - 右滑轨 `UAR2` 目前无 detect GPIO。

## 3. 补丁内容

### 3.1 `patches/swrail-acpi-left.patch`（已更新）

- `UAR2`：`_STA` `0` → `0x0F`（让 Windows/swrail 看到右滑轨；OLED win11 补丁里需去掉隐藏）。
- 新增 **`UAR3` / `SWOA0E01`**：
  - `_CRS`：`Memory32Fixed 0x70006200,0x40`、IRQ 78、`GpioIo ... {171}`（占位 detect/home）；
  - `OperationRegion` `SCAR/SCLK/SMUX/SGIO` + `SPWR(0/1)`：UART-C 16 MHz 时钟/pinmux（从 `Sio.asl` 裁剪；不做 Lite SIO flash boot）。
- `swrail` 的 `EnterD0` 调 `SPWR(1)`、`ExitD0` 调 `SPWR(0)`（新增 `RailPower`；若右 `UAR2` 没有 `SPWR`，调用失败被忽略，右路由 UEFI 时钟负责）。

### 3.2 `patches/swrail-uefi-uart.patch`（新增）

- 在 `ClockManagementDxeInitialize`（`UbInitialize()` 之后）调用 **`clock_enable_uart(1)`（UART-B）与 `clock_enable_uart(2)`（UART-C）**，使 UART-B/C 在 ExitBootServices 前有时钟/reset，避免 `UAR2` SError。
- 可选段：OLED package 的 `PinMux.h` 若缺 UART3（PD1/PD2/PD3/PD4）四行则补上（WinX 已有）。
- 明确标注：**UART-B 的时钟源/分频与 swrail 的 divisor 假设（右 3=48 MHz、左 1=16 MHz @1 Mbps）需实机对齐**；若 `clock_enable_uart` 的 PLLP 结果不是 48 MHz，要改 `CLK_SOURCE` 或 `swrail EnterD0` 的 divisor。也可选择在 ACPI 里为 UART-B 另写 `SPWR`（CAR UARTB + SMUX PG0/PG1），替换 UEFI 时钟路径。
- 未改 `PinMux.h` 的 UART2（已存在）；未改 detect（未确认引脚）。

### 3.3 `src/swrail/swrail.c` 更新

- 新增 `RailPower(D, On)`：调用设备 ACPI `SPWR(0/1)`（`IOCTL_ACPI_EVAL_METHOD`，1.5 s 超时，失败忽略）。
- `EnterD0` 在 UART 初始化前 `RailPower(D, 1)`；`ExitD0` 调 `RailPower(D, 0)`。
- 重新构建：`swrail.sys` **30,112 B**，SHA-256 **`115A31D304841D53...`**（`F:\switch-woa\build\swrail\swrail.sys`）；仍用 wide.pfx 签名为 test cert。

## 4. 验证步骤（待 UEFI/ACPI 构建并刷机后）

1. **构建 UEFI**：
   - OLED：`repos\windows-switch\uefi\build.sh`（Docker；EDK2 `edk2-stable202102`；`NintendoSwitchPkg` + `patches/*.patch`；把 `swrail-uefi-uart.patch` 作为 `nintendoswitchpkg-zzzz...` 补丁放入 `patches/`，确保在 `wifi-win11only` **之后**应用；把 `swrail-acpi-left.patch` 的 `Dsdt.asl` hunk 合入 OLED 的 `Dsdt.asl`/对应补丁；若 OLED `NintendoSwitchPkg` 没有 `ClockManagementDxe`，改用 ACPI `SPWR` 给 UART-B 或参考 WinX 加该驱动）。
   - 参考：`repos\winx\Tools\build.sh`（Lite）可用来验证 `ClockManagementDxe`/`PinMuxDxe` 改动可编译；`WOA-ACPI-NOTES.md` 提醒检查 iasl 输出 opcode。
2. **AML 检查**：反汇编 DSDT，确认 `UAR2` `_STA=0x0F`、`UAR3`/`SWOA0E01` 及 `SPWR` 存在；`UART-B/C` 在 UEFI 里有 clock enable。
3. **Windows**：安装 swrail（`swrail.inf` + test signing/cat）；右 Joy-Con 插上 → `Get-PnpDevice` 出现 `NVDA0100`、`swrail`；`RailPhase` 到 READY（VHF gamepad）。
4. **左滑轨**：插左 Joy-Con → `SWOA0E01` 绑定；`REQ_DEV_INFO` 报 type=1；按键/摇杆/IMU。
5. **热插拔/插着开机**：插着开机应直接 READY；拔出后 1200 ms 内 neutral/重握手；重插恢复。
6. **失败定位**：无 UART 数据先查 UART-B/C CAR clock（`CLK_OUT_ENB`/`CLK_SOURCE`）、pinmux、reset；`UAR2` SError → 说明 UART-B 仍未 clocked；`SPWR` 失败 → 左 ACPI 未生效。
7. **detect**：若后续确认 OLED detect 引脚，按 L4T `detect-gpios`/`detect-en-gpios` 加到 PinMux/GPIO + `SWOA0E01`/`UAR2` `_CRS`，再把 swrail 的 UART 活性判断换成/叠加 GPIO detect。

## 5. 未完成/阻塞（如实）

- **没有编译/验证 ASL 与 UEFI**：本机无 `iasl`、无 Docker/UEFI 构建环境；补丁只是提案。**“可编译”未验证**。
- **没有刷机/重启/热插拔**；没有实机确认 UART-B/C 时钟频率、divisor、pinmux、`SWOA0E01` 绑定、`SPWR` 行为。
- **OLED UEFI 项目是 `windows-switch`（上游 NintendoSwitchPkg）**，与 WinX（Lite）的 `ClockManagementDxe`/`PinMux.h` 可能不同；patch 路径需按实际 OLED 包调整；若 OLED 包无 `ClockManagementDxe`，需要新增或在 `PmicDxe`/平台初始化里使能 UART-B/C。
- **UART-B 时钟源未确定**：`clock_enable_uart(1)` 用 `legacy_clock_enable` 的 PLLP/div0；swrail 假设 48 MHz。要么实测后调整 `CLK_SOURCE`/divisor，要么给 UART-B 写 ACPI SPWR（如 Sio.asl 的 UART-C 方式）。
- **detect GPIO 未确认**：GPIO171 是 Lite Sio.asl 的 Home/占位，不是 OLED 已确认的 detect；swrail v1 用地线活性超时，右滑轨无 detect。
- `swrail` 仍停在 1 Mbps（未做 L4T 3 Mbps 切换）、未做 SPI 校准、未做左右 Combined（见 `notes/fix-rail.md`）；这些不阻塞右/左单手柄的首次验证。
- 未 push；未改 KMD/switchbattery；仅动 `src/swrail`、`patches`、本 note。

## 6. 关键文件

- OLED UEFI：`F:\switch-woa\repos\windows-switch\uefi\build.sh`、`uefi\container-build.sh`、`README.md`（UEFI/patches 章节）
- WinX（Lite 参考）：`F:\switch-woa\repos\winx\Tools\build.sh` / `build-woa.sh`；`AcpiTables\Dsdt\Dsdt.asl`、`t214\Sio.asl`；`Drivers\PinMuxDxe\PinMux.c`、`Include\Device\PinMux.h`；`Drivers\ClockManagementDxe\ClockManagement.c`、`Library\ClockLib\ClockLib.c`、`ClockLibPrivate.h`；`docs\WOA-ACPI-NOTES.md`
- OLED 现有 DSDT/补丁：`F:\switch-woa\dl\patches\nintendoswitchpkg-zzzzzzzzzzzzzzzzzzzwifi-win11only.patch`（`UAR2` `_STA=0` 的隐藏/取消隐藏）
- 本次补丁：`patches\swrail-acpi-left.patch`、`patches\swrail-uefi-uart.patch`
- swrail：`src\swrail\swrail.c`、`build\swrail\swrail.sys`（`115A31D3...`，30,112 B）
- 前序：`notes\fix-rail.md`、`notes\controller-rail-l4t.md`、`notes\controller-l4t.md`
