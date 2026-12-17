# Switch OLED Windows 11 — GPU 攻坚日志（2026-11-26）

## 一、今日成果

### 1. GPU 首次真正上电（历史性）

```
Stage              = 8            全部启动阶段完成
HardwareStatus     = 0            GPU 上电成功
BootGpuTargetKhz   = 729600
BootGpuMeasuredKhz = 729600       ← 实测频率与目标完全一致
BootGpuRailUv      = 800000       ← M1 供电轨 0.8V
pmic.log           = 1048 条      ← PMIC 桥接通信正常
```

设备管理器显示"MCDM 计算加速器 / 运转正常"，即 GM20B 已经在 OLED 上跑起来。

### 2. 定位并修掉的 8 个问题

| # | 问题 | 位置 | 修法 |
|---|---|---|---|
| 1 | **swbatt PnP 分发缺桥接判断** → 蓝屏 | swbatt.sys | 驱动侧不注册 PnP 通知 |
| 2 | AcquireResources 拒绝未分配窗口 | resources.c | MmMapIoSpace 兜底 |
| 3 | Dxgk 结构体大小校验失败 | adapter.c | 放宽到实际需要字段 |
| 4 | IoStatus 粘滞（重启路径） | adapter_reset.c | 重启前清零 |
| 5 | IoStatus 粘滞（启动路径） | platform_adapter.c | 冷启动前清零 |
| 6 | worker 停止无限等待 | worker.c | 2 秒后放弃线程 |
| 7 | 调度门无限等待 | reset_backend.c | 超时后继续硬件隔离 |
| 8 | 探针驱动缺失窗口即拒绝启动 | probe.c | 合成缺失窗口 + 描述符 |

### 3. 推翻"DSDT 大小天花板"

之前以为 DSDT 超过 ~1430 字节就开不了机（vsmall 1427 能过、v3irq 1437 崩）。
**这个结论是错的**——那是手工改 ASL 引入的问题。

用 windows-switch 正规补丁路径构建的固件，带完整 11 窗口 + LIC + 帧缓冲 + Display A + 中断 105，
AML 恰好也是 **1427 字节**，而且**能正常开机**。

## 二、关键发现：swbatt 的 PnP 崩溃

`swbatt.c` 的桥接设备用 0 字节扩展创建：

```c
IoCreateDevice(driver, 0, &name, ..., &g_bridge);
```

而 `DispatchPnp` / `DispatchPower` 没有桥接判断，直接解引用扩展指针：

```c
PDEVICE_EXTENSION ext = device->DeviceExtension;   // 越界
IoCallDriver(ext->lower, irp);                     // 垃圾指针 → 0xC0000005
```

任何驱动在该设备上调用 `IoRegisterPlugPlayNotification` 都会触发 PnP IRP → 蓝屏。
表现：`KMODE_EXCEPTION_NOT_HANDLED in swbatt.sys`，参数 1 恒为 0xC0000005，参数 2 每次不同。

**建议上游修复**（两行）：

```c
NTSTATUS DispatchPnp(PDEVICE_OBJECT device, PIRP irp) {
    if (device == g_bridge) return BridgeDispatch(irp);   // 加这行
    ...
}
NTSTATUS DispatchPower(PDEVICE_OBJECT device, PIRP irp) {
    if (device == g_bridge) return BridgeDispatch(irp);   // 加这行
    ...
}
```

## 三、当前阻塞：显示适配器需要第 3 个中断

驱动 `resources.c:301` 的判断：

```c
(interruptCount == 3 && (!hasPostFramebuffer || !display || ...))
```

显示路径要求 **3 个中断**（189 stall + 190 nonstall + **105 Display A**）。
我们的设备只分到 2 个 —— Windows 没有把 105 分配给 GPU0。

DSDT 里已声明：

```asl
Memory32Fixed (ReadWrite, 0xF5A00000, 0x00384000)   // POST 帧缓冲
Memory32Fixed (ReadWrite, 0x54200000, 0x00004000)   // Display A
Interrupt (ResourceConsumer, Level, ActiveHigh, Exclusive) { 105 }
```

但设备管理器"资源"页只显示 3 个内存范围 + 189/190。
同样的 3 个资源（帧缓冲、Display A、105）也都没有分配。

### 待查方向

1. Windows 是否因为帧缓冲属于"保留内存"而拒绝分配
2. IRQ 105 是否被其它设备（PCIe/ SD）占用
3. 是否与资源声明顺序、`_SRS` 实现有关

## 四、参考：windows-switch 的实测报告

`DanielKhmyrov/windows-switch` 的 `docs/notes-for-mesa-switch-woa.md` 记录了同款 OLED 的结果：

- 显示接管**成功**（竖屏桌面，任务管理器显示 Tegra X1 GM20B）
- 启动晚于 1-2 分钟会 `STATUS_NO_MEMORY`（16MB 连续页表）
- **重载挂死**：DWM + Explorer 同时提交时 3/5 次在 2.5 秒内硬挂
- **绕过办法**：切换期间挂起 Explorer/StartMenuExperienceHost/SearchHost/TextInputHost/Widgets，
  让 DWM 独占 GPU 约 10 秒，再恢复 → 5/5 成功

这个"重载挂死"正是 UP 说的"重载会死机"。

## 五、文件位置

```
H:\switch-woa\dw\bl33-gdisp.bin        显示版固件（11 窗口 + 帧缓冲 + Display A + 105）
H:\switch-woa\dw\bl33-vsmall-confirmed.bin  安全版固件（3 窗口）
H:\switch-woa\build\kmd-79\            渲染驱动 0.1.0.79
H:\switch-woa\build\kmd-display200\    显示驱动 0.1.0.200
H:\switch-woa\build\kmd-probe-v101\    探针驱动 0.1.0.101
```

## 六、卡上的控制文件

```
agent\gpu\try.flag        启用渲染驱动一次
agent\gpu\probe.flag      运行探针测试
agent\gpu\display.flag    安装显示驱动
无任何 flag               两个 GPU 驱动都禁用（安全开机）
```


## 涓冦€佹樉绀洪€傞厤鍣ㄧ殑鐪熸闂ㄦ锛堟柊鍙戠幇锛?
`resources.h` 閲岋細

```c
CM_PARTIAL_RESOURCE_DESCRIPTOR Interrupt[2]; /* stall, nonstall */
BOOLEAN PanelAvailable; /* POST range, writable registers and display IRQ. */
```

`resources.c` 閲岋細

```c
Resources->PanelAvailable = interruptCount == 3;
```

**缁撴瀯浣撳彧瀛?2 涓腑鏂紝浣嗛潰鏉胯矾寰勮姹?3 涓?*锛坰tall 189 + nonstall 190 + Display A 105锛夈€?
鎵€浠ヨ鍚敤闈㈡澘鎺ョ锛屽繀椤绘敼浠ｇ爜锛?
1. `Interrupt[2]` 鈫?`Interrupt[3]`
2. 閲囬泦鏃舵帴鍙楃 3 涓腑鏂紙GSI 105锛?3. 杩炴帴璇ヤ腑鏂殑 ISR
4. 鍚堟垚 Display A锛?x54200000/0x4000锛変笌 POST 甯х紦鍐诧紙0xF5A00000/0x384000锛夌殑鏄犲皠
   锛圵indows 鍙兘鍥犱负瀹冧滑鏄繚鐣欏唴瀛樿€屾嫆缁濆垎閰嶏級

杩欐槸涓€澶勭湡姝ｇ殑椹卞姩鏀瑰姩锛屼笉鏄?ACPI 閰嶇疆鑳借В鍐崇殑銆?
## 鍏€佷笅涓€姝ヨ鍒?
### A. 楠岃瘉鏄剧ず椹卞姩鑳借蛋澶氳繙锛堝凡閮ㄧ讲寰呮祴锛?
鍗′笂宸叉斁缃?`display.flag`锛屼笅娆″紑鏈轰細锛?1. 瀹夎鏄剧ず椹卞姩 0.1.0.200
2. 閲嶅惎璁惧
3. 璁板綍璁惧鐘舵€佷笌鏄惧崱鍒楄〃

鐒跺悗璇绘敞鍐岃〃 `Stage` / `ResourceStatus` 灏辫兘鐭ラ亾鍚姩鍒颁簡鍝竴姝ャ€?
### B. 瀹炵幇闈㈡澘鏀寔锛堜唬鐮佹敼鍔級

鎸夌涓冭妭鐨?4 姝ユ敼 `resources.h` / `resources.c` / 涓柇杩炴帴璺緞銆?
### C. 閫夎锛氶噸杞芥寕姝荤粫杩?
鐓?windows-switch 鐨勫仛娉曪紝鍦ㄩ┍鍔ㄥ垏鎹㈡湡闂存寕璧?Explorer 绛?shell 杩涚▼銆?


---

# 琛ュ厖锛氭樉绀洪€傞厤鍣ㄥ疄楠岃褰曪紙22:00-23:00锛?
## 宸茶揪鎴?
| 椤圭洰 | 鐘舵€?| 璇佹嵁 |
|---|---|---|
| 鏄剧ず椹卞姩鍔犺浇 | 鉁?| Class: Display, CM_PROB_NONE |
| 闈㈡澘璧勬簮鍚堟垚 | 鉁?| Display A / POST 甯х紦鍐?閫氳繃 MmMapIoSpace 鏄犲皠 |
| 闈㈡澘鎺ョ | 鉁?| DC 琚幏鍙栵紝灞忓箷涓嶅啀鐢卞浐浠舵帶鍒?|
| 鍒嗚鲸鐜囦笂鎶?| 鉁?| 720 脳 1280 绔栧睆 |
| 瀛愯澶囦笂鎶?| 鉁?| 淇锛氫笉鍐嶇敤 Dc.owned 褰撻棬妲?|
| 鏄剧ず鍣ㄨ繛鎺ラ€氱煡 | 鉁?| ChildIndicated = 1 |

## 鍏抽敭闃荤偣锛欳ommitVidPn 浠庢湭琚皟鐢?
```
VidIsSupportedCalls  = 1     鉁?VidEnumModesCalls    = 1     鉁?VidTimingsCalls      = 1     鉁?VidVisibleCalls      = 1     鉁?VidCommitCalls       = 0     鉂?FlipCalls            = 0     鉂?ChildIndicated       = 1     鉁?```

**鎺ㄨ**锛歐indows 浠庢湭鐪熸鎶婃樉绀鸿緭鍑哄垏鍒版垜浠殑閫傞厤鍣ㄣ€?灞忓箷涓婄湅鍒扮殑妗岄潰鏄?*鍩烘湰鏄剧ず椹卞姩**鐢昏繘 POST 甯х紦鍐茬殑锛?鎴戜滑鐨勯┍鍔ㄥ彧鏄?鎵弿杈撳嚭鍚屼竴鍧楀唴瀛?锛屾墍浠ョ湅璧锋潵鍍忔垚鍔熶簡銆?
涓€鏃?DWM 灏濊瘯鍦ㄨ繖鍧楅€傞厤鍣ㄤ笂鍋氱‖浠跺悎鎴愶紝灏辨閿侊紙鐢婚潰鍐荤粨銆佽Е鎽告湁鏁堬級銆?
## 灏濊瘯杩囩殑淇锛堝潎鏈敓鏁堬級

1. `QueryChildRelations` 涓嶅啀渚濊禆纭欢鐘舵€?鈥斺€?宸蹭慨锛屾棤鍙樺寲
2. `QueryChildStatus` 姘歌繙杩斿洖宸茶繛鎺?鈥斺€?宸蹭慨锛屾棤鍙樺寲
3. `DxgkCbIndicateChildStatus` 涓诲姩閫氱煡 鈥斺€?宸插姞锛屾棤鍙樺寲
4. 60Hz 瀹氭椂鍣ㄦā鎷?VSync锛坄DxgkCbNotifyInterrupt`锛夆€斺€?宸插姞锛屾棤鍙樺寲
5. 鍚姩鏈熸寕璧?Explorer/shell锛堜綔鑰呯殑缁曡繃鏂规锛夆€斺€?宸插疄鐜板苟楠岃瘉鎵ц锛?   Explorer 琚寕璧?50 绉掞紝浠嶅喕缁?
## 涓嬩竴姝ヨ鏌ョ殑锛堟槑澶╀粠杩欓噷寮€濮嬶級

**鏄剧ず鍣ㄦ弿杩扮璺緞**銆俤xgkrnl 涓轰竴涓洰鏍囧缓绔?VidPN 鐨勫墠鎻愭槸瀹冩湁"鏄剧ず鍣?锛?
```c
ddis->DxgkDdiQueryDeviceDescriptor   // 鎻愪緵 EDID
ddis->DxgkDdiRecommendMonitorModes   // 鎺ㄨ崘鏄剧ず鍣ㄦā寮?```

濡傛灉 `QueryDeviceDescriptor` 杩斿洖 `STATUS_NOT_SUPPORTED`锛堝綋鍓嶅彲鑳藉氨鏄級锛?dxgkrnl 璁や负璇ョ洰鏍囧悗闈㈡病鏈夋樉绀哄櫒 鈫?涓嶅缓 VidPN 鈫?涓?Commit銆?
**楠岃瘉鏂规硶**锛氬湪杩欎袱涓嚱鏁伴噷鍔犳墦鐐癸紝鐪?Windows 鏈夋病鏈夎皟鐢ㄣ€佽繑鍥炰粈涔堛€?
## 鍗′笂鐨勫畨鍏ㄥ紑鍏?
```
agent\gpu\hold.flag      鏄剧ず椹卞姩寮€鏈哄姞杞斤紙瀹為獙妯″紡锛?鏃?flag                   鎵€鏈?GPU 椹卞姩绂佺敤锛堝畨鍏ㄦā寮忥紝褰撳墠鐘舵€侊級
```

褰撳墠涓哄畨鍏ㄦā寮忥紝鏈哄櫒鍙甯镐娇鐢ㄣ€?
