# fix-rail-build — UEFI/ACPI 构建环境与 swrail 集成（task-13）

日期：2026-12-18。状态：**只产构建/补丁/文档；未刷机、未部署、未重启、未热插拔、未 push**。  
只使用 VPS 独立目录 `/root/swrail-build`；未触碰其他 Claude/代理会话。

## 1. 构建环境（已解决 iasl / ARM64 工具链）

本地：无 `iasl`、无 Docker；WSL 不可用。  
VPS：Ubuntu 26.04 x86_64（`64.176.144.50:2222`，root），已 `apt-get install`：

```
acpica-tools gcc-aarch64-linux-gnu build-essential uuid-dev nasm python3 git bison flex libssl-dev patch zip unzip dosfstools mtools gcc-12
```

- `iasl` = **20251212**；`aarch64-linux-gnu-gcc` 可用；`gcc-12` 备用。
- **EDK2/OLED UEFI 源**：`repos/windows-switch` 的 `uefi/container-build.sh` 流程（EDK2 `edk2-stable202102` + 上游 `imbushuo/NintendoSwitchPkg` + `windows-switch/patches/*.patch`），因无 Docker 改为在 VPS 直接执行相同步骤：`/root/swrail-build/edk2`（EDK2）、`NintendoSwitchPkg`（上游 clone）、`oled/windows-switch/patches`（27 个 `nintendoswitchpkg-*` 补丁）。
- **WinX（Lite 参考）**：`repos/winx`；`Tools/build.sh`/`build-woa.sh`；`ClockManagementDxe`/`PinMuxDxe`/`AcpiTables` 是本次 UEFI/ACPI 补丁的参考与路径依据。

## 2. ACPI/DSDT：**编译验证通过**

命令（VPS，`/root/swrail-build/acpi`）：

```
tar xzf acpi.tgz -C acpi; tar xzf wifi-hdr.tgz -C acpi
python3 ../fixbase.py            # WinX Dsdt 的 UAR2 _STA=0x0F -> base 0（模拟 OLED win11 隐藏），仅为验证补丁
patch -p1 < ../rail-valid.diff  # swrail-acpi-left.patch（valid unified diff）
cpp -P -I .. -I ../.. -I ../../WindowsDrivers/drivers/SwitchWifi/platform \
  -D 'SIGNATURE_64(...)=0' -D 'SIGNATURE_32(...)=0' -D 'SIGNATURE_16(...)=0' \
  Dsdt.asl > /tmp/Dsdt.pp.asl
iasl -p /tmp/Dsdt-out /tmp/Dsdt.pp.asl
```

结果：

- **0 Errors**，1 Warning（`ResourceTag larger than Field`，原有 `GCRS` 警告），4 Remarks（原有）。
- **AML**: `/tmp/Dsdt-out.aml`，**1466 bytes**，SHA-256 **`367c58002b7c35e3102510c7a392fce8152636b12fe46114aada92a0aa9a0b27`**（已下载到 `F:\switch-woa\build\ucefi\Dsdt-rail.aml`）。
- 预处理 `Dsdt.pp.asl` 中确认：`Device (UAR2)`、`Device (UAR3)`、`Name (_HID, "SWOA0E01")`、`Method (SPWR`；`UAR2` 的 `_STA` 为 `0x0F`（补丁后）。
- **关键修正**：`SWOA0E01` 的 `_DEP = Package(){ \_SB.GPI0 }` 在本 DSDT 中会报 `Object does not exist`（WinX 默认未定义 GPI0）。已从补丁移除 `_DEP`；`_CRS` 仍保留 `GpioIo ... "\\_SB.GPI0" ... {171}`（字符串引用，不触发该错误）。若 OLED 的 NintendoSwitchPkg DSDT 有 `GPI0`，可再按需加回 `_DEP`。
- 本次在 **WinX `Dsdt.asl`** 上验证；OLED 的 NintendoSwitchPkg DSDT 布局/`_STA=0` 上下文不同，需把同一 `UAR3`/`SPWR` 与 `UAR2 _STA` 改动移植到 OLED DSDT（`swrail-acpi-left.patch` 已是 valid diff，可直接用 `git apply`/`patch -p1` 应用，但需按 OLED 文件调整上下文；见 `notes/fix-rail-uefi-acpi.md`）。

## 3. UEFI（OLED）：构建尝试与当前状态

- 无 Docker；在 VPS 模拟 `container-build.sh`：EDK2 `edk2-stable202102` + 上游 `NintendoSwitchPkg` + 应用 `windows-switch/patches/*.patch`（按 a64only/win11only 规则）+ 生成 `FwReleaseInfo.h` + `GCC5`/AARCH64/RELEASE。
- **遇到的构建问题**：EDK2 2021 的 **BaseTools Pccts**（`VfrCompile/Pccts/antlr/bits.c`）在 Ubuntu 26.04 的 GCC 15 下失败：
  1. `-Werror` 触发旧告警；先对 `BaseTools/Source/C` 的 makefile 全部 `-Werror`→`-Wno-error`；
  2. 仍有 **真错误**：`fpReach[r->ntype]` 的 K&R 空参数函数指针在 gnu17 下报 `too many arguments`（expected 0, have 3）。改用 **`make -C BaseTools CC='gcc -std=gnu89'`** 重新构建 BaseTools（`gcc-12` 已装但错误性质相同，gnu89 是正确修法）。
- **当前 UEFI 构建结果**：见本 note 末尾“构建结果”段（由 task-13 末尾追加）；**尚未 flash/验证**。
- **UEFI 补丁验证**：`patches/swrail-uefi-uart.patch` 已改为 **valid unified diff**（`ClockManagementDxe/ClockManagement.c`，`ClockManagementDxeInitialize` 中 `clock_enable_uart(1)`/`(2)`），针对 WinX 的 Lite 参考树；OLED 的 `NintendoSwitchPkg` 是否包含 `ClockManagementDxe`、路径是否一致需以实际构建为准（若没有该驱动，需在 PmicDxe/平台 Dxe 里使能 UART-B/C，或走 ACPI SPWR 给 UART-B）。**未把该补丁加入本次 OLED 构建**；基线构建成功后，需应用补丁再构建并比较 UAR2/BC 时钟路径。
- **UART-B 未 clocked** 的原始证据仍在 `dl/patches/nintendoswitchpkg-...wifi-win11only.patch`（`UAR2 _STA=0` 注释）；即使 UEFI 编译通过，**不应用 clock 补丁 + 取消隐藏** 右滑轨仍不可用。

## 4. swrail 安装 / test-signing 步骤（未执行）

产物：`F:\switch-woa\build\swrail\swrail.sys`，30,112 B，SHA-256 **`115A31D304841D53...`**（带 `wide.pfx` 的 test cert 签名；`Get-AuthenticodeSignature` 显示链不受信属预期）。缺 `swrail.cat`（需 Inf2Cat 生成）。

1. **准备测试证书**
   - `wide.pfx`/`wide.cer` 在 `F:\switch-woa\build\cert-wide\`；`Switch-WOA` 测试证书 `CN=SwitchWOA Wide Test Signing` 已用于其它驱动。
   - 在 Switch（管理员）：`certutil -addstore Root wide.cer`；`certutil -addstore TrustedPublisher wide.cer`（如果驱动签名是 test cert）。
2. **test-signing**：`bcdedit /set testsigning on`（若未开启）→ 重启；`bcdedit /enum {current}` 看 `testsigning Yes`。
3. **生成 catalog**（在 PC 上）：`Inf2Cat /driver:F:\switch-woa\build\swrail /os:10_ARM64`（或按系统版本）；用 `signtool sign /f wide.pfx /p switchwoa /fd sha256 /tr ... swrail.cat`（test 环境可不带时间戳；签名 sys + cat）。
4. **复制/安装**（仅测试机；本次未做）：把 `swrail.sys`/`swrail.inf`/`swrail.cat` 放 `C:\Windows\Temp\swrail\`；管理员 `pnputil /add-driver swrail.inf /install`；或设备管理器更新驱动。
5. **验证**：`Get-PnpDevice | ? InstanceId -match 'NVDA0100|SWOA0E01'`；`Get-PnpDevice -Class HIDClass`（gamepad）；`joy.cpl`；注册表 `RailPhase` 应到 READY（7/READY 阶段对应代码枚举，实际值以 `swrail.c` 的 `PH_READY` 为准）；IMU/Battery 报告。
6. **先决条件**：右滑轨需 UEFI 已使能 UART-B 时钟并取消 `UAR2 _STA=0`；左滑轨需 OLED DSDT 加 `UAR3/SWOA0E01` 且 UEFI 配置 UART-C。否则安装后 `RailPhase` 会停在 START/握手超时。
7. **回滚**：`pnputil /remove-device`/`pnputil /delete-driver swrail.inf /uninstall /force`；不刷机情况下的驱动回滚只影响 swrail，不动 KMD/switchbattery。

## 5. 未完成/阻塞

- **OLED UEFI 本次未确认编译成功**（BaseTools/GCC 问题处理中；见末尾结果）。即使成功，仍需把 `swrail-uefi-uart.patch` 应用到 OLED 的 ClockManagement（或其替代）并重新构建，才能验证 `UART-B/C` enable。
- **未把 ACPI 补丁编进 OLED UEFI**：当前 DSDT 编译验证是在 WinX `Dsdt.asl` 上；OLED 的 NintendoSwitchPkg DSDT 需移植 hunk（补丁已 valid；上下文按实际文件调整）。
- **detect GPIO** 未确认（GPIO171 是 Lite `Sio.asl` 的占位/Home；OLED detect 引脚未从 L4T DTS/UEFI 找到）；swrail 仍用 UART 活性超时。
- **UART-B 时钟/分频**：若 UEFI `clock_enable_uart(1)` 的输出不是 48 MHz，swrail EnterD0 的 divisor 3 需调整（左 UART-C 假设 16 MHz/divisor 1）；需实测/逻辑分析。
- **未刷机/未安装 swrail/未热插拔/未实机验证**；未 push；未改 KMD/switchbattery/其他会话。
- `swrail` 功能仍未做：SPI 校准（默认 1024/2048/3072）、3 Mbps、Combined；见 `notes/fix-rail.md`。

## 6. 文件

- 补丁：`patches/swrail-acpi-left.patch`（valid diff；UAR2 `_STA` + UAR3/SWOA0E01/SPWR）、`patches/swrail-uefi-uart.patch`（valid diff；ClockManagement UART B/C enable）
- swrail：`src/swrail/swrail.c`（`RailPower`/`SPWR`）、`build/swrail/swrail.sys`（30,112 B，`115A31D3...`）
- DSDT 验证产物：`F:\switch-woa\build\ucefi\Dsdt-rail.aml`（1,466 B，`367c5800...`）、`rail-valid.diff`、`oled-build3.sh`
- 记录：`notes/fix-rail-uefi-acpi.md`、`notes/fix-rail.md`、`notes/controller-rail-l4t.md`、`notes/controller-l4t.md`
- 构建 VPS 目录：`/root/swrail-build`（未触碰其他会话）；UEFI 输出（若有）：`/root/swrail-build/out/`

## 构建结果（task-13 末尾追加）

### ACPI/DSDT：成功
- `iasl` 20251212：**Compilation successful. 0 Errors, 1 Warning, 4 Remarks**。
- AML 1,466 B，SHA-256 `367c58002b7c35e3102510c7a392fce8152636b12fe46114aada92a0aa9a0b27`；已下载 `F:\switch-woa\build\ucefi\Dsdt-rail.aml`。
- 预处理文件确认 `UAR2`、`UAR3`、`SWOA0E01`、`SPWR`；`UAR2 _STA=0x0F`（补丁后）。
- 说明：本验证基于 WinX `Dsdt.asl` + 把 `UAR2 _STA` 设为 0 的 base（模拟 OLED 隐藏），补丁为 valid unified diff；OLED 的 NintendoSwitchPkg DSDT 需按实际上下文移植。

### UEFI：未产出 artifact（构建环境阻塞，未刷机/未部署）
- 在 VPS 上按 `windows-switch/uefi/container-build.sh` 步骤准备：EDK2 `edk2-stable202102`、上游 `imbushuo/NintendoSwitchPkg`、应用 `windows-switch/patches/*.patch`（WIN11=1、TARGET=RELEASE、ARCH=AARCH64）。
- 失败点：EDK2 2021 `BaseTools` 的 `VfrCompile/Pccts`（antlr/dlg）在 Ubuntu 26.04 GCC 15 下不兼容：
  - 先去掉 `-Werror` 仍报 **真错误**：`main.c:163/168 p->process`、`syn.h:173 / bits.c:224 fpReach[...]` 的 K&R 空参数函数指针在 gnu17 下被拒绝（expected 0 args, have N）。
  - 尝试 `make -C BaseTools CC='gcc -std=gnu89'` 和改 Pccts makefile 的 `CC` 都未生效（日志仍是裸 `gcc`，Pccts 把 `CC` 写死/默认）；未再改写 Pccts 源/全部 makefile。
- **结论**：本次 **没有产出 OLED UEFI `.fd` / artifact hash**；`patches/swrail-uefi-uart.patch` 仍是未编译的 valid diff。`ClockManagementDxe` 的 UART-B/C enable 也**未在构建中验证**（WinX `PinMux.h` 已有 UART2/UART3 pinmux；`_clock_uart` 索引 1=UART B、2=UART C）。
- 后续可行路径：
  1. 在 Pccts `antlr`/`dlg` 的 makefile/源码里强制 `CC=gcc-12 -std=gnu89`（或安装旧 GCC/在 Ubuntu 20.04/22.04 容器里构建；Docker 在 VPS 上可用后直接跑 `uefi/build.sh`）；
  2. 或先构建 WinX（`repos/winx`，Lite；`Tools/build.sh`/`build-woa.sh`）验证 `ClockManagement` 补丁与 UART-B/C 时钟路径，再移植到 OLED；
  3. 构建成功后再：应用 `swrail-uefi-uart.patch` + 取消 `UAR2 _STA=0` + OLED `UAR3` DSDT，产出 `.fd` 并记录 hash；刷机验证（本次未做）。
- 未应用 `swrail-uefi-uart.patch` 到 OLED 构建（无法确定上游 NintendoSwitchPkg 是否有 `ClockManagementDxe`/路径是否一致）；未刷机/未部署/未重启/未热插拔/未 push。

