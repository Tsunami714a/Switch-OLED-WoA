# 一键刷机实机修复：GPU 许可闸门与 SD3 共享 1.8 V 轨（2026-12-26）

## 结论

1. **GPU Code 43**：payload 的 KMD `0.1.0.227`（`13EDD4DC…`）仍有 native start gate。删除 `AllowNativeBoot` 会让 `StartDevice` 在申请 GPU 资源前返回 `0xC0000034 → 0xC00000A3`。恢复空子键 `AllowNativeBoot` 后实机 GPU `Status=OK / Problem=0`，`ResourceStatus/HardwareStatus/PanelStatus/StartGateStatus=0`。
2. **WiFi 间歇性完全没有网卡 + XUSB 失败**：共同前置是 MAX77620 **SD3 共享 1.8 V I/O 轨**。失败启动的 UEFI `WpSupply()` 读到 `0x19=0x28`（约 1.1 V），而代码要求 `0x60`（1.8 V），于是 WiFi 在 Stage 2 直接退出，`WFI0/SWOA0D01` 不向 Windows 呈现。修复后同一轮里 WiFi/SSH 和 xHCI 都恢复。

## 现场证据

失败轮次（抓取脚本，开机约 150 s）：

- `ACPI\SWOA0D01\0` 为 `Present=False / CM_PROB_PHANTOM`；`switchwifi` Stopped；无无线接口。
- `sshd` Running，且已监听 `0.0.0.0:22` 与 `[::]:22`，证明 SSH 配置本身正常。

UEFI 直接画在屏幕上的 `WpDraw` 方块（读法：行 0 为结果字，白=1、灰=0；左端色标绿=成功、洋红=失败）解出：

| 阶段 | 解码 | 含义 |
|---|---|---|
| 第一阶段（WiFi，3 行） | 结果 `0x00000002` | `WifiProbe` 的 Stage 2 `WpSupply()` 失败 |
|  | 日志 1 `0x28CACBC0` | `Sd3=0x28`、`Cfg=0xCA`、`Cfg2=0xCB`、`Fps=0xC0` |
|  | 日志 2 `0x0000001E` | `Ame=0x1E` |
| 第二阶段（XUSB，7 行） | 结果 `0x00000302` | `XusbPrepare()` 的 `XuClocks()` 失败 |
|  | 日志 | `0x50000071`、`0x01011902`、`0x20000000`、`0x00190101`、`0x180150C0`、`0x0600000F`，与 `XuPlls()` 的初始寄存器记录一致 |

同一次启动中第二阶段会清空 `mWpRows` 并覆盖第一阶段的方块，所以只看到 XUSB `0x302` 不能说明 WiFi 成功。

## 根因

`WpSupply()` 原始逻辑只读 MAX77620 的 SD3/LDO1 状态，要求 SD3 必须已经是 `0x60`；它自己从不设置 SD3。代码注释假设 hekate 已把 SD3 配成 1.8 V，但实际启动链没有可靠地完成这一步：

- hekate 的 `hw_init.c` 只调用 `max77620_regulator_config_fps(REGULATOR_SD3)`，没有对 SD3 调 `set_voltage` / `enable`。
- UEFI `PmicDxeInitialize()` 配置了 LDO2/LDO4/LDO1，但没有配置 SD3。
- `WpSupply()` 读到 `0x28` 后，在 LDO1 使能、PCIe/UPHY、链路上电之前就返回失败。
- Windows 的 `swbatt` 在底座 DP 供电路径中反而会检查并把 `0x19` 写成 `0x60`。因此它可能在进入过 Windows 后把共享轨修复好，使下一次启动碰巧通过——表现为 WiFi 时有时无，而不是每次稳定可用。

MAX77620 SD3 电压档：`600 mV + code × 12.5 mV`。`0x28=40 → 1.1 V`，`0x60=96 → 1.8 V`，与 hekate `max7762x.c` 的 SD3 `uv_min=600000, uv_step=12500, uv_max=1800000` 一致。

## 修复

只改 `NintendoSwitchPkg/Drivers/SdMmcDxe/SdMmc.c` 的 `WpSupply()`：

1. 保留原读取与日志，读 `0x19`（SD3 电压）和 `0x20`（SD3_CFG）。
2. 仅当 `Sd3 != 0x60` 或 `(Sd3Cfg & 0x30) != 0x30` 时，覆盖默认的“只检查不修正”行为：
   - `CpuRegWrite(WP_PMIC, 0x19, 0x60)`；
   - 将 `0x20` 的 power-mode `[5:4]` 设为 `3`（NORMAL），保留其它位；
   - 延时并回读，要求 `0x19==0x60` 且 `0x20[5:4]==3`，否则照旧返回 FALSE。
3. 正常情况下不写入；继续原来的 LDO1 检查/使能、32 kHz 时钟流程。
4. 若走的修正分支，行诊断会额外记录：`D301` = 修改前 `(SD3_CFG<<24)|(SD3<<16)|0xD301`，`D302` = 回读值同格式。只在失败时会绘制。

补丁：`patches/uefi-sd3-rail-20261226.patch`。

## 构建与哈希

VM 源码（构建前）：`/home/builder/edk2xx/NintendoSwitchPkg/Drivers/SdMmcDxe/SdMmc.c`

- 修改前 SHA-256：`0CB9F93A3A21A68F9C55224FE67D466164AEAEF41C20FA7BED5930C71C00B600`
- 修改后 SHA-256：`5B39CE4F5FFC37EA7DA718C2357658E501C29743E283A330E55F0DA7BA06E2A9`
- 最终日志：`clean-build.log`，`RELEASE GCC5 -D CLEAN_BOOT`，`RC=0`，耗时 `00:10:37`。

| 产物 | SHA-256 | 大小 |
|---|---|---|
| 旧 clean FD | `C91EAB8BA6D18D0A8DFA855E693A8129E4A9A8402C9A2218068B2786CE81BFFB` | 917,504 B |
| 新 FD | `B61556B1FAC7EF58075C702BCC929164B006C78A90CB6649BD7227ACAE454AEB` | 917,504 B |
| 旧 clean bl33 | `6E8E1BD80891F08EAD05D20444F9B050290C92D5CDD96F98C82B03EC1F9301F3` | 923,568 B |
| 新 bl33 | `36851290888B007BB35E04F390DAB40C0A4441D12A5A0F8C9E1FDD831E231BCF` | 923,568 B |
| 新 SdMmcDxe PE | `67F6611456E31AFAA9F51F1C03E83DE4134AB409D409DDEC372CA012D42F3924` | 45,056 B |

静态核对：解包后 50 个命名模块中仅 `SdMmcDxe` 改变；6 个原始 ACPI 表全部逐字节相同；6064 B 的 WPSHIM 头与旧 bl33 完全一致；新 FD 已写入一键刷机 payload `payload/boot/wp11/bl33.bin`。

## 实机验收（2026-12-26 05:05 启动）

- WiFi：`ACPI\SWOA0D01\0` → `Present=True, Status=OK, ConfigManagerErrorCode=0, Service=switchwifi`；`switchwifi=Running`；WLAN 已连接并取得 DHCP 地址。
- SSH：公钥登录成功（同一配置仅此前因无网卡不可达）。
- XUSB：`标准 USB 3.0 可扩展主机控制器`（`ACPI\PNP0D10\0`）`Status=OK, ConfigManagerErrorCode=0`；`USB Root Hub (USB 3.0)` OK。
- GPU：`Tegra X1 (GM20B)` `Status=OK, ConfigManagerErrorCode=0`，驱动版本 `0.1.0.227`。
- 同一轮同时恢复 WiFi 和 xHCI，支持 SD3 是共同前置的结论。

## 回滚

- 卡内旧 clean：`Y:\wp11\bl33-clean-6E8E.bin`；覆盖回 `Y:\wp11\bl33.bin` 即可。
- 卡内新测试副本：`Y:\wp11\bl33-sd3fix-3685.bin`。
- 主机：`build\uefi-u14\bl33-clean-20261226.bin` 为旧版；构建 VM 源码备份 `/home/builder/SdMmc.c.pre-sd3-20261226.bak`（旧源），旧 clean 日志备份 `/home/builder/clean-build.before-sd3.log`。
