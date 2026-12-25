# 底座 USB 审计 — Switch OLED（2026-12-19）

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG 后续均已按用户实机确认可用。下文是 2026-12-19 的历史审计与故障假设，不代表当前状态；当前以 [`STATUS.md`](../STATUS.md) 为准。

> 来源：VPS 上的一次英文只读审计，2026-12-19；65 轮，约 57 分钟。未触碰硬件；临时工作目录为 `/tmp/audit-dock-usb/`。本文是报告的中文翻译，代码块/命令保留原文；最新状态与 E1–E6 补做检查见 `notes/dock-usb-20261219.md`。

## 结论摘要

- **失败位置**：hub 能连接，端口重置也成功，紧接着的**第一次 descriptor 请求**失败。
  - 该失败在所有“不改变 USB2 链路本身”的操作后都仍然存在：冷启动、底座 AC 彻底断电、拔掉 HDMI、HubOn 重发，以及 PD 稳定几分钟后再重启根 hub。
  - 只剩两类原因：**(a)** UEFI 在 `XuPads()` 中设置的 Switch 侧 USB2 pad 参数；**(b)** D+/D− 通路上的硬件（底座插头、Switch USB-C 口，或底座 hub 的高速侧）。
  - PD/DP 时序、switchbattery、陈旧 Windows 状态、底座 MCU 状态现在都不太可能。
- **U14 是一个真实但范围很窄的测试**。我从机器码确认 U14 已在运行镜像中。它的 squelch 改动有没有效果，取决于一个从未记录的 fuse 字段，而主线规则在这颗芯片上很可能本来就会选 squelch 2。
  - 没有数据之前不要再重建 UEFI。
- **硬件从未被排除。** 还没有人证明这个底座/这台机器的 USB 在官方 Switch 系统（HOS）或 Linux（L4T）下正常。
  - 一次 L4T 启动就能判定；L4T 还能给出参考（“golden”）pad 值。
  - **L4T golden dump（U7）现在是正确的下一步**，同时做一次不需要编译的 UEFI Shell 寄存器 dump。
- **switchbattery v31**：当 `HubResend=0`、`HubResendForce=0` 时，它不会重发 HubOn，也不会重置 PD 芯片。
  - `DockHubResend*` 和 `PdResets` 是陈旧值；§3 有一个值得修复的潜在风险，但不是当前这个 bug。

## 已验证的事实

- **V1. U14 在运行镜像中。** 我从三张镜像中提取 SdMmcDxe（53,248 B），比较了 `XuPads` 代码：
  - 运行镜像使用 0x088 清除掩码 `0x2C00003F`、0x08C 掩码 `0x7C00007F` 和 0x284 设置值 `0x3A`。
  - no-U14 镜像和 v4 仍从 fuse bits [31:29] 读取 squelch。
- **V2. UEFI 不做 PD、DP 或 HubOn。** `DpAltModeDxe` 在 .fdf/.dsc 中被注释掉。
  - pad 0 上没有 legacy EHCI。
  - 端口 0 被设为 OTG（0x008=3），ID 强制接地（0xC60）。
  - 从未发送“Falcon messages enabled”命令。
  - 因此 dock hub 只在 switchbattery 的 HubOn 之后出现，作为根端口 5 上的热插拔。
- **V3. `XuPads` 与主线 `tegra210_usb2_phy_power_on`（xusb-tegra210.c:1952–2110）：**
  - **0x080 bit 0（PD_CHG，充电检测）**：UEFI 清除它（SdMmc.c:1779）；主线从不碰 0x080。
  - **USB2 tracking 时钟**：UEFI 让它保持开启（:1781）；主线在 tracking 后关闭（:2100）。
  - **HS 驱动电流**：UEFI 使用 fuse + 6；主线使用 fuse + 设备树中按板设置的偏移。
  - **Squelch**：UEFI 始终使用 2；主线只在芯片的小版本（HIDREV bits [19:16]）为 0 或 1 时使用 2。Mariko 的小版本未知，所以主线也可能选择 2。
  - fuse bit 布局在两者中都是初代 Switch（T210）布局；都没有在 Mariko（T210B01）上验证。
- **V4. U14 的 squelch 改动可能是空操作。** U14 之前，squelch 来自 fuse bits [31:29]，而这个值只有在 UEFI 失败时才会显示在屏幕上。
- **V5. 哪些 switchbattery 值是新鲜的：**
  - `DockHubResend`、`DockHubResendCount`、`DockHubResendForce` 只在 switchbattery.c:1113–1114 和 :1136–1138 写入。当开关为 0 时这些行不会运行，所以这些值来自之前的 boot。
  - `PdResets` 只在 :669–670 写入，需要 `PdReset=1`。陈旧。
  - `DockOldHub` 每个 poll 都会写（:1080）。新鲜。
  - `DockPhase`、`DockNintendo`、`DockHubReady` 只在 phase 变化时写（:1085–1091）。
  - `DockNintendo=1` 且 `DockHubReady=1` 意味着一次完整握手，并以成功 HubOn 结束；“adopt existing DP” 快捷路径会把两者都写为 0。
- **V6. UEFI 还有改动空间。** SdMmcDxe 的 .text 还剩 941 B，所以一行 `XuPads` 变体不会改变模块大小或固件布局。
- **V7. 镜像中有带 `mm` 寄存器读取命令的 UEFI Shell。**
  - 它注册为 “UEFI Shell” 启动项（PlatformBm.c:685–688）。
  - UEFI 在启动任何启动项之前（包括 Shell）都会运行 USB setup（`XusbPrepare`）。
  - 因此，不用编译就能读取 UEFI 写入的确切寄存器值。
- **V8. Windows 没有缺少已知的 Linux host 侧 workaround。** 主线对 T210 USB2 唯一的运行时 workaround（`tegra210_utmi_port_reset`，:3086）会设置 ID 浮动并 override VBUS，属于 device-mode 行为。

## 1. 根因排序

1. **Switch 侧 USB2 pad 0 设置（`XuPads`）与 HOS/L4T 不同。** 可能性：高。
   - **预测**：只在 Windows/UEFI 下失败；同一底座在 HOS/L4T 下工作；Windows trace 显示第一次 descriptor 读取的事务错误或超时；golden dump 至少有一个字段不同。
   - **支持**：reset 后立即失败；对 USB2 链路之外的所有改动都无效；早期模式（一个全速键盘能经 hub 工作，高速设备失败）；V3 的偏差；Mariko 不在主线调优范围内；U14 改动很小。
   - **反对**：同样设置（去掉 U14）在某些更早的 boot 中似乎枚举过。那说明这些设置只是边缘可用，而非明显错误；phantom hub 的日期会显示这一点。
2. **USB2 通路上的硬件：底座插头/Switch 端口 D+/D− 触点，或 hub 的高速侧（PHY、晶振、电源轨）。** 可能性：中高。这是最容易判定的。
   - **预测**：在 HOS/L4T 下也失败（HOS 下没有底座有线网络；L4T 下是 `error -71/-110` 或 12M 的 hub）。
   - **支持**：同样的症状；D+/D− 与 CC（PD 正常）和 SuperSpeed 通道（DP 正常）分开；“有时能用、现在从不能用”符合退化；高速设备在正常 hub 后面失败符合 hub 较弱。
   - **反对**：目前没有。它从未在 Windows 之外测试过。
3. **PD/DP 握手与 USB attach 之间的竞态（或 L4T 只在 HubOn 后才启用 host 模式）。** 可能性：低。
   - **反对**：稳态根 hub 重启失败；强制 HubOn 重发、拔 HDMI、底座断电都没有区别。
4. **Windows USB 栈缺少 Tegra 专用 glue（XFW0/固件 mailbox）。** 可能性：低。
   - **反对**：hub 以前在 Windows 下枚举过，且见 V8。
5. **switchbattery 干扰 hub。** 可能性：低。快照显示一次干净握手，重发路径无法运行，且失败在稳态下仍然存在。
6. **UEFI 控制器设置中除 pad 之外的部分（PLL、时钟、固件）。** 可能性：低。控制器和根 hub 都工作，连接和重置成功。
   - 只有 phantom hub 被证明曾以全速运行时，这一项才会上升。
7. **底座 MCU 固件状态。** 可能性：低。AC 断电没有帮助，且握手和 HubOn 都完成。
8. **陈旧的 Windows 每设备状态。** 可能性：非常低。失败发生在设备获得 ID 之前，所以任何每设备设置都不适用。

## 2. 实验（从最省事的开始）

**2A. Windows 只读检查：当前 boot，不重启（通过 SSH 的管理员 PowerShell）**

```powershell
# E1 Phantom hub: speed at its last good enumeration and when that was
$hub='USB\VID_057E&PID_200C\MSFT20FW1000'
Get-PnpDeviceProperty -InstanceId $hub -KeyName DEVPKEY_Device_CompatibleIds,DEVPKEY_Device_LastArrivalDate,DEVPKEY_Device_LastRemovalDate,DEVPKEY_Device_FirstInstallDate | fl KeyName,Data
Get-PnpDevice | ? InstanceId -match 'VID_057E' | ft Status,FriendlyName,InstanceId -Auto   # any SuperSpeed half / other Nintendo nodes
# E2 Devices that ever enumerated behind the hub
Get-PnpDevice | ? InstanceId -like 'USB*' | % { $par=(Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent -EA 0).Data
  if ($par -eq $hub) { [pscustomobject]@{Id=$_.InstanceId;Status=$_.Status;Name=$_.FriendlyName;
    Last=(Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_LastArrivalDate).Data} } } | ft -Auto
# E3 The failing node
$err='USB\VID_0000&PID_0002\4&355858D2&0&5'
Get-PnpDeviceProperty -InstanceId $err -KeyName DEVPKEY_Device_ProblemCode,DEVPKEY_Device_ProblemStatus,DEVPKEY_Device_LastArrivalDate | fl KeyName,Data
# E4 Plug-and-play history (400/410 = configured/started, 411 = failed start)
Get-WinEvent -LogName 'Microsoft-Windows-Kernel-PnP/Configuration' -EA 0 | ? { $_.Message -match 'VID_057E&PID_200C|VID_0000&PID_000' } |
  select TimeCreated,Id,@{n='T';e={($_.Message -split "`r?`n")[0..3] -join ' | '}} | ft -Wrap
# E5 Boot type (0 = cold, 1 = fast startup/hybrid) and the XFW0 node
Get-WinEvent -FilterHashtable @{LogName='System';ProviderName='Microsoft-Windows-Kernel-Boot';Id=27} -MaxEvents 5 | ft TimeCreated,Message -Wrap
powercfg /a
Get-PnpDevice | ? { $_.InstanceId -match 'SWOA0D02|PNP0D10|ROOT_HUB30' } | ft Status,Problem,FriendlyName,InstanceId -Auto
# E6 Are the switchbattery values from this boot? (read twice, 60 s apart)
$p='HKLM:\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters'
$k='DockHeartbeat','LastPdOkTickLo','DockPhase','DockAdoptInherited','UsbcState','UsbcChanges','UsbcSinkToHost','DockI2cErrors','PdResetEnabled','DockProtocolStatus','UsbcDataRole','UsbcContractMv'
$a=gp $p; sleep 60; $b=gp $p; $k | % { '{0,-20} {1,12} {2,12}' -f $_,$a.$_,$b.$_ }
```

**如何解读结果：**

- **E1 兼容 ID**：
  - `Prot_00` 表示该 hub 上次以全速运行，意味着这条通路从未证明过高；这指向 chirp/squelch，或 PLL（假设 6）。
  - `Prot_01` 或 `Prot_02` 表示该 hub 至少达到过一次高速。
- **E1 `LastArrivalDate`**：把它与你记录的当时运行的 UEFI 镜像和 switchbattery 构建对照。
  - 如果它落在使用相同 `XuPads` 的镜像下，那些设置就能工作。假设 2（硬件/边缘）随后应排到最前：先做 HOS/L4T 测试（2D）。
- **E5**：如果启动类型是 1，则“冷启动”不会重启 switchbattery。使用 `shutdown /s /t 0`（始终完全关机）。
- **E6**：`DockHeartbeat` 和 `LastPdOkTickLo` 必须在两次读取之间增长。`UsbcChanges`、`UsbcSinkToHost` 和 `DockI2cErrors` 必须保持不变。

**2B. UEFI Shell 寄存器 dump：不编译，一次启动，可掌机完成（pad 设置不依赖底座）**

把下面内容放进 SD 卡 FAT 分区根目录的 `startup.nsh`（如果 Windows 启动分区在同一张卡上，也放一份）。从 UEFI 启动菜单选择 “UEFI Shell” 启动。完成后按住 POWER 关机，然后删除该文件。

```
@echo -off
mm 70000804 -w 4 -n >a fs0:\xu-uefi.txt
for %a in 004 008 014 020 024 028 080 084 088 08C 284 288 360 5A0 C60
  mm 7009F%a -w 4 -n >>a fs0:\xu-uefi.txt
endfor
for %a in 014 298 6CC 0C0 0CC 480 484 488 52C
  mm 60006%a -w 4 -n >>a fs0:\xu-uefi.txt
endfor
mm 7000F9F0 -w 4 -n >>a fs0:\xu-uefi.txt
mm 7000FB50 -w 4 -n >>a fs0:\xu-uefi.txt
```

- fuse 读取故意放在最后（此时 UEFI 已打开 fuse 时钟）。如果 Shell 不接受 `for`，就逐行写命令。
- `7000F9F0[31:29]` 显示 pre-U14 镜像使用的 squelch；如果它是 2，则 U14 的 squelch 改动没有效果。
- HIDREV bits [19:16] 显示主线会为 squelch 选择什么值。

**2C. 一次冷启动：带启动期 USB trace 和新鲜 switchbattery 值（不编译）**

```powershell
ni C:\Traces -ItemType Directory -Force | Out-Null
@'
"Microsoft-Windows-USB-USBXHCI" 0xFFFFFFFFFFFFFFFF 0x5
"Microsoft-Windows-USB-UCX" 0xFFFFFFFFFFFFFFFF 0x5
"Microsoft-Windows-USB-USBHUB3" 0xFFFFFFFFFFFFFFFF 0x5
'@ | Set-Content -Encoding Ascii C:\Traces\usbprov.txt
logman create trace autosession\UsbBoot -pf C:\Traces\usbprov.txt -o C:\Traces\UsbBoot.etl -nb 128 640 -bs 128 -max 512
reg export 'HKLM\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters' C:\Traces\sb-before.reg /y
'DockPhase','DockNintendo','DockHubReady','DockConfigured','DockProtocolStatus','DockAdoptInherited','DockHubResend','DockHubResendCount','DockHubResendForce','DockHubResendFailed','DockHpdEdge','DockI2cErrors','DockAlertLost','DockInputPolicyStatus','PdResets','PdResetSkipped','UsbcSinkToHost','UsbcChanges','UsbcHostBranch','UsbcSinkStatus','UsbcDataRole','UsbcContractMv','DpAltUps' |
  % { Set-ItemProperty -Path $p -Name $_ -Value 0xFFFFFFFF -Type DWord }   # 0xFFFFFFFF / -1 = "not written this boot"
shutdown /s /t 0
# --- power on docked, wait 2 minutes after the desktop appears, then:
logman stop UsbBoot -ets; logman delete autosession\UsbBoot
gci C:\Traces\UsbBoot*.etl | % { Get-WinEvent -Path $_.FullName -Oldest } | select TimeCreated,ProviderName,Id,Message | Export-Csv C:\Traces\UsbBoot.csv -NoTypeInformation
gp $p | fl
```

8 个开关（`DpAlt`、`PdPoll`、`PdReset`、`AdoptInheritedDp`、`HubResend`、`HubResendMax`、`HubResendForce`、`HubResendForceMax`）保持不变。

在 trace 中要观察根端口 5 的以下内容：

- **重置后的链路速度**：高速还是全速。
- **descriptor 读取如何结束**：
  - 事务错误或超时意味着信号/PHY 问题（假设 1/2）。
  - Stall 意味着设备应答但拒绝（底座/协议状态）。
  - Babble 意味着噪声。
- **重试之间是否有断开**：这意味着 hub 掉电，指向 switchbattery 或底座供电。

然后，仍在同一个 boot 中，强制一次稳态重新枚举。这是端口级操作，不是热插拔底座：

```powershell
logman start UsbNow -ets -pf C:\Traces\usbprov.txt -o C:\Traces\UsbNow.etl -nb 128 640 -bs 128
pnputil /remove-device "USB\VID_0000&PID_0002\4&355858D2&0&5"; pnputil /scan-devices; sleep 20
logman stop UsbNow -ets
```

对照 boot，每个一次冷启动，每次只改一个变量：

- **C1，不 HubOn（`DpAlt=0`）**：预期端口 5 上什么也没有。如果仍出现错误设备，说明有 HubOn 之外的别的对象在拉高 D+，这会让假设 3 重新成立。此 boot 中充电和 TV 输出受限；之后要设回 1。
- **C2，仅底座**：关机时拔掉底座上的每个 USB 设备、网线和 HDMI。在假设 1/2 下它仍会失败。如果这时能工作，问题就是某个下游设备或线缆。

**2D. 硬件判定 + L4T golden dump（不编译）。HOS 见 §4。** 插着底座启动 L4T：关机状态下插入 Switch，并用 Hekate `autoboot`，因为底座插入后屏幕不可见。

```bash
sudo -s
lsusb -t; lsusb; cat /sys/devices/soc0/revision 2>/dev/null
dmesg | grep -iE 'bm92|xusb|xhci|usb [0-9]-|descriptor|error -(71|110)' | tail -n 80
command -v busybox >/dev/null || apt-get install -y busybox
r(){ for a in "$@"; do printf '%s %s\n' "$a" "$(busybox devmem "$a" 32)"; done; }
r 0x70000804 0x60006014 0x60006298 0x600066CC 0x600060C0 0x600060CC 0x60006480 0x60006484 0x60006488 0x6000652C
for o in 004 008 014 020 024 028 080 084 088 08C 284 288 360 5A0 C60; do r 0x7009F$o; done
[ $(( $(busybox devmem 0x60006014 32) & 0x80 )) -ne 0 ] && r 0x7000F9F0 0x7000FB50   # fuses only if their clock is on
st=$(cat /sys/bus/platform/devices/70090000.xusb/power/runtime_status 2>/dev/null); echo "xusb=$st"
[ "$st" = active ] && { cl=$(( $(busybox devmem 0x70090000 32) & 0xFF ))
  for n in 1 2 3 4 5 6 7 8 9; do r $(printf '0x%X' $((0x70090000+cl+0x400+0x10*(n-1)))); done; }
```

这些都是只读操作。xHCI 寄存器只在控制器 active 时读取。

逐字段比较：一边是 L4T，另一边是 2B 的 Shell dump，或由 fuse 计算出的值。

| 寄存器 | 字段 | UEFI U14 值 | 比较内容 / 原因 |
|---|---|---|---|
| 0x284 | [2:0] squelch，[5:3] disconnect | 2、7 | 最可能的罪魁 |
| 0x088 | [5:0] HS 驱动电流；bits 26/27/29 掉电 | fuse[5:0]+6；0 | L4T 值 − fuse = L4T 使用的偏移 |
| 0x08C | [6:3] 端接，[30:26] 下拉，[2:0] | fuse[10:7]、fuse-ext[4:0]、0 | 不一致意味着 Mariko 的 fuse 布局不同 |
| 0x084 | [8:6] VREG | 0b010 |  |
| 0x080 | bit 0 PD_CHG；bits 18/22 状态 | 0 | L4T = 1 会确认 UEFI 偏差 |
| 0x008 | [1:0] 端口角色 | 3（OTG） |  |
| 0xC60 | [21:18] ID，[17:16]，bit 14 | 0、1、0 |  |
| CAR 0x298 | bit 18 tracking 时钟 | 1 |  |
| CAR 0x6CC | [7:0] tracking 时钟分频 | 6 |  |
| xHCI 端口 5 状态 | [13:10] 速度 | — | 高速时 hub 工作应为 3 |

可选的 L4T A/B 测试。它会改一个寄存器，由你决定；重启会恢复。只对不一致的字段做：

```bash
v=$(busybox devmem 0x7009F284 32); busybox devmem 0x7009F284 32 $(( (v & ~7) | 2 ))   # inject the UEFI value
usbreset 057e:200c; sleep 3; lsusb -t; dmesg | tail -20; busybox devmem 0x7009F284 32 $v   # then restore
```

如果在 L4T 中注入 UEFI 值后 hub 失效，就证明该字段是原因。

**2E. UEFI 变体：只在 2B、2D 和 HOS 测试之后。** 不要盲编一个 “squelch 0” 镜像：

- 主线在这颗芯片上很可能本来就用 2；
- pre-U14 的 fuse 值未知；
- L4T 值只差一次 boot 就能拿到。

拿到数据后，在 SdMmc.c（U14）的 `XuPads` 上方加这些 define。默认值复现 U14。每个镜像只改一个开关，取值来自 dump：

```c
#define XU_HS_OFFSET     6U  // 0x088[5:0] = fuse[5:0] + offset
#define XU_SQUELCH       2U  // 0x284[2:0]
#define XU_DISCON        7U  // 0x284[5:3]
#define XU_PORT_CAP      3U  // 0x008[1:0]: 3 = OTG (U14), 1 = host-only
#define XU_PD_CHG_CLEAR  1   // 1 = U14; 0 = leave PD_CHG at its reset value, like Linux
#define XU_TRK_CLK_OFF   0   // 1 = turn the tracking clock off after tracking, like Linux
```

然后把 1771–1787 行替换为：

```c
    Hs = ((Cal & 0x3F) + XU_HS_OFFSET) & 0x3F;
    WpRm(XU_PAD, 0x004, 3U | (3U << 18), 1U | BIT18);
    WpRm(XU_PAD, 0x008, 3U, XU_PORT_CAP);
    WpRm(XU_PAD, 0x088, 0x3FU | BIT26 | BIT27 | BIT29, Hs);
    WpRm(XU_PAD, 0x08C, BIT2 | 3U | (0xFU << 3) | (0x1FU << 26), ((Cal >> 7) & 0xF) << 3 | ((Ext & 0x1F) << 26));
#if XU_PORT_CAP == 1
    WpRm(XU_PAD, 0x084, 7U << 6, BIT6);             // Linux host: VREG_FIX18=1, VREG_LEV=0
#else
    WpRm(XU_PAD, 0x084, 7U << 6, BIT7);             // Linux OTG: VREG_LEV=1 (U14)
#endif
#if XU_PD_CHG_CLEAR
    WpRm(XU_PAD, 0x080, BIT0, 0);
#endif
    WpRm(XU_CAR, 0x6CC, 0xE00000FFU, 6);
    WpWr(XU_CAR, 0x29C, BIT18);
    WpRm(XU_PAD, 0x288, (0x7FU << 12) | (0x7FU << 19), (0x1EU << 12) | (0xAU << 19));
    WpRm(XU_PAD, 0x284, BIT11 | 0x3FU, (XU_DISCON << 3) | XU_SQUELCH);
    RamUs(1);
    WpRm(XU_PAD, 0x288, BIT26, 0);
    RamUs(100);
#if XU_TRK_CLK_OFF
    WpWr(XU_CAR, 0x2A0, BIT18);                     // tracking clock off, as Linux does after tracking
#endif
```

各开关的预期效果：

- **Squelch、disconnect level、驱动电流**：如果 L4T 值不同，这最可能是修复点。预期结果：hub 以高速枚举。
- **端接/下拉不一致**：如果这些值不同，说明 Mariko 的 fuse 布局不同，需要修正公式本身。
- **PD_CHG 和 tracking 时钟**：影响低到未知；只需要匹配 L4T。
- **Host-only 端口角色**：只有 L4T 显示端口角色为 1 时才需要；预期影响很小。

刷任何变体前：

- 使用 20 字符 WORKSPACE 路径、GCC 11.4、DEBUG 构建。
- 提取出的 SdMmcDxe 仍须为 53,248 B。只有 DEBUG 构建中的行号常量可能不同。
- 其余每个固件模块必须与 U14 镜像逐字节相同。
- 反汇编 `XuPads` 并检查新常量，如 V1。
- 在 Hekate 中保留 U14 作为回退启动项。

**2F. 可选的 switchbattery 小型诊断构建（无 UEFI 风险）。** 它做两件事：

- 在启动时、Ready 时、Ready 后 10 秒快照 pad 寄存器和端口状态（失败时端口 5 的速度和状态）。
- 在 HubOn 之前或运行时应用 pad override，这样不用重启就能用 `pnputil /remove-device` + `/scan-devices` 扫描值。

所有 override 默认关闭。

```c
static VOID SwBatXuSnap(WCHAR Tag)   /* read-only */
{
    static const USHORT PadO[] = {0x004,0x008,0x014,0x020,0x024,0x028,0x080,0x084,0x088,0x08C,0x284,0x288,0x360,0x5A0,0xC60};
    static const USHORT CarO[] = {0x00C,0x014,0x018,0x0C0,0x0CC,0x298,0x480,0x484,0x488,0x52C,0x6CC};
    PHYSICAL_ADDRESS Pa; volatile ULONG *Car, *Pad, *Hc; WCHAR N[16]; ULONG I;
    Pa.QuadPart = 0x60006000ULL; Car = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    Pa.QuadPart = 0x7009F000ULL; Pad = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    if (Car && Pad) {
        for (I = 0; I < ARRAYSIZE(CarO); ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cC%03X", Tag, CarO[I]); SwBatTrace(N, Car[CarO[I] / 4]); }
        for (I = 0; I < ARRAYSIZE(PadO); ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cP%03X", Tag, PadO[I]); SwBatTrace(N, Pad[PadO[I] / 4]); }
        if (!(Car[USBP_CAR_RST_U] & USBP_CAR_XUSB) && (Car[USBP_CAR_ENB_U] & USBP_CAR_XUSB)) {
            Pa.QuadPart = 0x70090000ULL; Hc = MmMapIoSpace(Pa, 0x1000, MmNonCached);
            if (Hc) { ULONG Cap = Hc[0] & 0xFF, Ports = Hc[1] >> 24;
                for (I = 1; I <= Ports && I <= 9; ++I) { RtlStringCbPrintfW(N, sizeof(N), L"Xu%cS%u", Tag, I);
                    SwBatTrace(N, Hc[(Cap + 0x400 + 0x10 * (I - 1)) / 4]); }
                MmUnmapIoSpace((PVOID)Hc, 0x1000); }
        }
    }
    if (Pad) MmUnmapIoSpace((PVOID)Pad, 0x1000);
    if (Car) MmUnmapIoSpace((PVOID)Car, 0x1000);
}
static VOID SwBatXuOverride(VOID)    /* opt-in; pad 0 analog fields only */
{
    ULONG Sq = SwBatRegGet(L"PadSquelch", MAXULONG), Dc = SwBatRegGet(L"PadDiscon", MAXULONG);
    ULONG Hs = SwBatRegGet(L"PadHsCurr", MAXULONG), Chg = SwBatRegGet(L"PadChgPd", MAXULONG);
    ULONG Trk = SwBatRegGet(L"PadTrkClkOff", 0), Done = 0, V;
    PHYSICAL_ADDRESS Pa; volatile ULONG *Pad, *Car;
    Pa.QuadPart = 0x7009F000ULL; Pad = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    Pa.QuadPart = 0x60006000ULL; Car = MmMapIoSpace(Pa, 0x1000, MmNonCached);
    if (Pad && Car) {
        V = Pad[0x284 / 4];
        if (Sq <= 7) { V = (V & ~7u) | Sq; Done |= 1; }
        if (Dc <= 7) { V = (V & ~(7u << 3)) | (Dc << 3); Done |= 2; }
        if (Done) Pad[0x284 / 4] = V;
        if (Hs <= 63) { Pad[0x088 / 4] = (Pad[0x088 / 4] & ~0x3Fu) | Hs; Done |= 4; }
        if (Chg <= 1) { Pad[0x080 / 4] = (Pad[0x080 / 4] & ~1u) | Chg; Done |= 8; }
        if (Trk == 1) { Car[0x2A0 / 4] = 1u << 18; Done |= 16; }
    }
    if (Car) MmUnmapIoSpace((PVOID)Car, 0x1000);
    if (Pad) MmUnmapIoSpace((PVOID)Pad, 0x1000);
    SwBatTrace(L"PadOverrideDone", Done);
}
```

挂接位置：

- **在 `SwBatUsbcStart` 调用处的 :1911 之前**：调用 `SwBatXuSnap(L'S'); SwBatXuOverride(); SwBatXuSnap(L'O');`。
- **在 `SwBatDockPoll` 的 :1116 处**：第一次 Ready 时快照 `'R'`，10 秒后再快照 `'T'`。
- **在 `SwBatEvtUsbcTimer` 中，每第 4 个 tick**：如果 `PadApplySeq` 变了，调用 `SwBatXuOverride(); SwBatXuSnap(L'A');`。
- **绝对不要**在运行时改端口角色、ID 或 VBUS。
- **撤销方法**：删除这些开关并冷启动。

## 3. switchbattery v31 审查

**相对 v30 改了什么。** 只有强制重发新增项：`HUB_FORCE_DELAY_MS`、两个开关、`DockReadyAt`、:1121–1139 的代码块、其 trace 和版本号。`bm92_dock.h` 相同。

**HubOn/PD/DP 序列（开关为 0）。** 这个序列中没有任何一步会碰 USB pad。

1. 选择 15 V PDO 并请求它（`0x0707`）。
2. 建立 contract。
3. 只有当 Switch 是 UFP 时才做 data-role swap（`0x1818`）。
4. Discover Identity。
5. 进入 Nintendo mode。
6. DP enter（`0x3131` + 100 ms）。
7. DP configure（`0x3636`）。
8. 查询。
9. LED。
10. 等 500 ms，然后 HubOn（如果 busy，每 250 ms 重试，最多 10 次）。
11. Ready，要求 Switch 是 DFP（bm92_dock.h:296–297）。在 Ready 时，`SwBatConfigureSink` 只配置充电器；它的 role swap（:474–493）不可能发生，因为 Ready 已经要求 DFP。

500 ms 轮询增加了延迟，但没有风险。与 L4T 的唯一区别是：L4T 在 HubOn 之后才打开 host mode；稳态根 hub 重启失败表明这一点不重要。

**两个开关都为 0 时，仍可能关闭 hub 的路径。** 当前快照没有指向其中任何一条。

- **Sink→host 翻转，:1421–1433**：一次错误的 charger-status 采样就会拆掉底座（ExitDp → 退出 Nintendo mode → hub 关闭）。注释说这是防抖的；代码并没有。
  - 如果错误状态持续 3 个 poll，host 分支（:1345–1359）会打开 Switch 自己的 5 V boost 和 VBUS 开关，而此时底座可能仍在提供 15 V。这是硬件危险。
- **Ready 时的故障，bm92_dock.h:288/295/297**：Failed → 5 s → stop → restart。如果 restart 时 DP 仍启用，adopt 路径（:136–147）会直接宣布 Ready，而不发送 HubOn。
- **驱动 cleanup，:1948–1961**：插着底座更新、禁用或重启驱动会拆掉底座。这相当于一次软件底座热插拔，所以先安装驱动再冷启动。
- **Charger 输入丢失 2 个以上 poll，:1364–1376**：拆掉底座；这一条是合理的。

**Trace 值。** `DockHubResend=2`、`DockHubResendCount=2`、`DockHubResendForce=1` 和 `PdResets=1` 是陈旧的（V5）。`DockPhase=10` 且 `DockNintendo=1`、`DockHubReady=1` 如果新鲜，意味着一次干净握手；2C 会证明是哪种情况。

**建议的按行修复：**

- **F1.** 在 `SwBatUsbcStart` 的 :1484 之后，把每个 per-boot trace 设为 `0xFFFFFFFF`，增加 `BootSeq` 计数器，并记录开始时间（ms）。
- **F2.** 在 :1085 的 phase 变化块中，增加 `DockPhaseMs`。在 Ready 时写入系统时间（`KeQuerySystemTimePrecise`，低/高半），以便与 USB trace 对齐。
- **F3.**
  - :1313 改成 `HostSeen = Inserted && !PartnerPower && !(S1 & BM_SPDSNK);`（一个活动的 sink contract 意味着底座在供电）。
  - :1422 改成真正的防抖：`Dev->HostStreak = HostSeen ? Dev->HostStreak + 1 : 0; if (Inserted && Dev->HostStreak >= USBC_STREAK) {`。
- **F4.** 做 hub 测试时用 `AdoptInheritedDp=0`。一个显示 `DockAdoptInherited=1` 的失败 boot 从未发送过 HubOn。
- **F5.** 从下一版中移除 :1102–1115 和 :1121–1139 的重发代码块。它们关闭时无害。

**强制的 HubResend 测试会不会把 hub 留在一个跨 boot 的坏状态？不会：**

- HubOn 和每个正常 boot 发送的是同一个 VDM。
- 这些测试之后底座做过完整 AC 断电。
- Windows 不保留跨 boot 的每端口失败状态。
- 注册表只保留开关（现在为 0）和 trace 值。

## 4. 底座硬件 vs. Switch/Windows

下面每个测试都是关机插入后再冷启动。不要热插拔，不要用 OTG 或蓝牙。

| 测试 | 如果底座的 USB 工作 | 如果失败 |
|---|---|---|
| HOS 底座：System Settings → Internet 下出现 “Wired connection”（OLED 底座的有线网在 hub 后面；不需要真的上网），或有线 Pro 手柄/USB 键盘可用 | 底座 hub、插头、Switch 端口和 D+/D− 线都正常。原因是 UEFI/Windows 配置（假设 1） | 硬件（假设 2）。停止软件工作。 |
| L4T 底座：`lsusb -t` 显示 057e hub 在 480M，后面有设备 | 同上，并拿到 golden 值（2D） | `error -71/-110` 或 12M hub 意味着边际通道或硬件 |
| 另一台原装底座 + Windows | 原底座或其通道是边缘可用 | Switch 侧（配置或 Switch 端口） |

**安全注意：**

- 只用原装 Nintendo 底座和 AC 适配器；第三方底座会损坏 Switch PD/充电芯片。
- HOS 下关闭自动更新，不要接受系统更新。如果出现底座更新提示，记录下来，因为它会改变底座、混淆比较。
- L4T 下只做读取，除非你选择做 A/B 测试。
- HOS/L4T 测试后，回到 Windows 测试前要做一次完整底座断电，或检查 `DockAdoptInherited`。

## 5. 证据缺口（按价值排序）

1. 该底座的 USB 在这台机器上、Windows 之外是否工作？（§4）
2. L4T 参考 pad 值与 UEFI 的对比，以及这颗芯片的 fuse 和 HIDREV 值。（2D、2B）
3. 失败 attach 的速度和失败模式。（2C trace；2F 端口 5 状态；E1 的 past `Prot_xx`）
4. hub 上次枚举是什么时候、在哪个构建下。（E1、E2、E4）
5. 本次 boot 的 switchbattery 时间线。（E6、2C、F1/F2）
6. 启动类型和 XFW0 驱动状态。（E5）

## 6. 计划

1. **今天，不重启：跑 E1–E6。**
   - 如果 phantom hub 的上次到达到达时间对应当前 `XuPads`，下一步做第 4 步。
2. **一次掌机 boot：UEFI Shell dump（2B）。**
   - **成功**：文件包含 fuse、HIDREV 和 pad 值。
3. **一次带底座冷启动：trace 加新鲜值（2C），然后做稳态重新枚举。**
   - **分支**：如果 trace 显示枚举中间断开，或 `UsbcChanges`/`UsbcSinkToHost` 变化，先修 F3。
4. **一次带底座 boot：HOS 检查。**
   - **失败就停止所有软件工作**：换第二台原装底座，并关机清洁/检查连接器。
5. **一次带底座 boot：L4T golden dump（2D），加可选 A/B 测试。**
   - 如果值不同，进入第 6 步。
   - **如果值相同且 hub 在 L4T 下工作，停止 pad 工作**。然后在 Windows 上测试 L4T 的顺序：保持在 HubOn 之前让 ID override 浮动，收到 HubOn ACK 后再接地。这需要一个小 switchbattery 改动，改 0xC60。
6. **修复**：用 2F 运行时 override 确认，或直接做一版 U15 镜像，带上 L4T 值（2E）。
   - **成功**：hub 以高速枚举（`Prot_01/02`，端口 5 速度 = 3）；经它连接的鼠标、U 盘和网口工作；连续 3 次冷启动加一次稳态重新枚举通过；显示、SD、Wi-Fi 不变。
   - **两次有数据依据的变体都失败后，停止 pad 工作。**
7. **无论上述结果如何，下一版 switchbattery 都做 F1–F3。**

**死路，不要再花时间：**

- 更多 HubOn 重发变体或延迟；
- 反复重启根 hub；
- selective-suspend、usbflags 或电源策略调整；
- PD 芯片复位实验；
- 更多底座断电或 HDMI 排列组合；
- 盲目的 UEFI squelch 重建；
- 重新启用 `DpAltModeDxe`。
