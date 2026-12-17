# Switch OLED 底座 DisplayPort 输出 —— 技术参考

> 整理时间：2026-12-06 凌晨
> 目标：Windows 下插底座 → 面板休眠 + 电视输出；取出 → 面板自动点亮
> 状态：DPAUX 通路已验证；PD 协商待 UEFI 驱动交付；SOR1 出画面待实现

---

## 1. 硬件地图（来自 L4T 设备树 tegra210b01-odin）

| 模块 | 地址 | 说明 |
|---|---|---|
| SOR1 | 0x54580000 (0x40000) | DisplayPort 输出，`nvidia,typec-port = [01]` |
| DPAUX1 | 0x54040000 (0x40000) | AUX 通道，interrupt 11 |
| GPIO 控制器 | 0x6000D000 (0x1000) | HPD = GPIO 225 (0xE1)，低有效 |
| XUSB padctl | 0x7009F000 (0x1000) | USB-C lane 复用 |
| BM92T (PD) | I2C0 0x7000C000，地址 0x18 | `rohm,dp-lanes = 2`，vconn-en GPIO 85 |
| PMC | 0x7000E400 | PWRGATE_STATUS = 0x38 |

DP 参数：
- `nvidia,xbar-ctrl = <2 1 0 3 4>`
- `nvidia,lanes = <2>`
- `nvidia,out-parent-clk = "pll_d2_out0"`
- 链路训练表：DTS 的 `lt-data`（tegra-dp-vs-regs / pe-regs / pc-regs）

---

## 2. CAR 时钟/复位（B01 与 T210 不同！）

**关键教训：T210 的时钟 ID 表不能直接用于 B01。**

| 资源 | 寄存器 | 位 | 初值（实测） |
|---|---|---|---|
| DPAUX1 时钟 | CLK_ENB_Y (0x298)，SET 别名 0x29C | bit15 | 0 → 需置 1 |
| SOR_SAFE 时钟 | 同上 | bit30 | 0 → 需置 1 |
| DPAUX1 复位 | RST_DEV_Y (0x2A4)，SET 0x2A8 / CLR 0x2AC | bit15 | 见下 |
| SOR1 时钟 | CLK_ENB_V (0x360) | bit23 | 0（未开） |
| SOR1 复位 | RST_DEV_V (0x358) | bit23 | 1（在复位） |

**复位协议（重要）**：Tegra 的 RST_DEV 寄存器 **bit=1 表示复位有效**，且需用 SET/CLR 别名：
```
RST_DEV_Y_SET = bit15   → 拉复位
stall 2ms
RST_DEV_Y_CLR = bit15   → 放复位
stall 1ms
```

**踩过的坑**：
- ❌ 用 `RST_DEV_W (0x35C)` / `ENB_W (0x364)` → 开错模块，DPAUX 仍无时钟 → **访问即总线挂死**
- ❌ 往 `0x304` 写值（以为它是 RST_DEV_W）→ 改了别的时钟源 → 系统冻死

---

## 3. DPAUX1 初始化（已实测通过）

```c
// 前置：PMC PWRGATE_STATUS bit17 (SOR 分区) 必须为 1，否则不要碰
Pg = READ(0x7000E400 + 0x38);
if (!(Pg & (1<<17))) return;

WRITE(CAR + 0x29C, (1<<30) | (1<<15));   // ENB_Y_SET: sor_safe + dpaux1
stall(10us);
WRITE(CAR + 0x2A8, 1<<15);               // RST_DEV_Y_SET
stall(2ms);
WRITE(CAR + 0x2AC, 1<<15);               // RST_DEV_Y_CLR
stall(1ms);
// 验证：ENB_Y bit15=1 且 RST_DEV_Y bit15=0 才继续

Pad = READ(DPAUX + 0x49*4);
Pad = (Pad & ~0x37FE) | 0x24C2;          // L4T 的 DP 模式值
Pad &= ~((1<<15)|(1<<14)|1);             // AUX 模式
WRITE(DPAUX + 0x49*4, Pad);
WRITE(DPAUX + 0x4D*4, 0);                // SPARE=0 上电
WRITE(DPAUX + 0x3D*4, 250 | (2000<<16)); // HPD_CONFIG
WRITE(DPAUX + 0x41*4, 250);              // HPD_IRQ_CONFIG
stall(10ms);
HPD = READ(DPAUX + 0x31*4) & (1<<28);    // AUXSTAT bit28
```

实测结果（P4/P6）：
```
CLK_ENB_Y 0x00040342 → 0x40048342   ✓
RST_DEV_Y 0x0FE9D09D → 0x0FE9509D   ✓
PADCTL    0x00002462 → 0x000024C2   ✓
SPARE     0x00000001 → 0x00000000   ✓
HPD       0
DPCD 读取  AUXSTAT=0x100（TIMEOUT）← 对面未应答，预期
```

---

## 4. DPAUX AUX 协议（寄存器均为"字偏移 ×4"）

```
INTR_AUX      0x05*4   bit3 = DONE
AUXDATA_WR(i) 0x09+4i  (×4)
AUXDATA_RD(i) 0x19+4i  (×4)
AUXADDR       0x29*4
AUXCTL        0x2D*4   bit16=TRANSACTREQ, bit8=ADDRESS_ONLY, bit12-15=命令, bit0-7=长度-1
AUXSTAT       0x31*4   bit28=HPD, bit8=TIMEOUT, bit9=RXERR, bit10=SINKSTAT, bit11=NOSTOP
```

命令：I2C_WR=0<<12，I2C_RD=1<<12，MOT_WR=4<<12，MOT_RD=5<<12，AUX_WR=8<<12，AUX_RD=9<<12

事务流程：写 AUXADDR → 写 AUXCTL →（写操作时填 FIFO）→ 置 TRANSACTREQ
→ 轮询 INTR_AUX bit3 → 读 AUXSTAT（清 0xF00）→（读操作时读 FIFO）

EDID 读法：I2C 写 0x50 偏移 0 → 8 次 16 字节读（前 7 次用 MOT_RD，最后一次 I2C_RD）

---

## 5. PD 协商（BM92T）

**L4T 官方流程**（`drivers/misc/bm92txx.c`）：
```
DISC_MODE:  检查 incoming VDM：
            vdm[3]=0x01, vdm[4]=0xFF（SVID DP）
            vdm[5] & VDO_DP_UFP_D && VDO_DP_SUPPORT
            → 发 DP_ENTER_MODE_CMD (0x3131)，等待 100ms
Nintendo:   ENTER_ND_ALT_MODE → 收 ACCEPT_VDM
```

**BM92T 寄存器**：
```
ALERT_STATUS 0x02   STATUS1 0x03   STATUS2 0x04
COMMAND      0x05   DP_STATUS 0x18   DP_ALERT_EN 0x19
INCOMING_VDM 0x50   OUTGOING_VDM 0x60
FW_TYPE 0x4B   FW_REV 0x4C
```
DP_STATUS 位：PIN_CFG_DONE(1) SIGNAL_ON(7) INSERT(14) DP_EN(15)
命令：DP_ENTER_MODE_CMD 0x3131，ALERT_CMD_DONE (1<<2)

**VDM 载荷**（hayato 实测）：
```
Discover ID    {0x60, 4, 0x01, 0x80, 0x00, 0xFF}
Enter Nintendo {0x60, 4, 0x04, 0x81, 0x7E, 0x05}
Hub On         {0x60, 8, 0x00,0x00, 0x7E,0x05, 0x01,0x01, 0x20,0x00}
LED            {0x60, 12, 0x00,0x00, 0x7E,0x05, 0x01,0x01, 0x01,0x00, 64,0,0,128}
```
Nintendo dock ID：VID 0x057E，PID 0x2003，product type 5（alternate mode adapter）

**I2C0 控制器寄存器**（Tegra）：
```
CNFG 0x00  TX_FIFO 0x14  RX_FIFO 0x15  FIFO_CONTROL 0x17  FIFO_STATUS 0x18
INT_MASK 0x19  INT_STATUS 0x1A  INT_EN 0x1B
HDR0 = 0x10010   REPEAT_START = 0x10000   READ_FLAG = 0x80000
ERR_MASK = 0x3C  ALL_COMPLETE = 0x40
```
I2C0 时钟：CLK_ENB_L_SET (0x320) bit12；复位 RST_DEV_L_SET/CLR (0x300/0x304) bit12。

**⚠️ Windows 侧不能裸访问 I2C0**：两次实测挂死整个系统。PD 必须放在 UEFI 阶段做。

---

## 6. SOR1 DP 输出（待实现）

L4T 参考 `drivers/gpu/drm/tegra/sor.c`：
- `tegra_sor_power_up`：SOR_PWR 置 TRIGGER|NORMAL_STATE_PU，轮询 TRIGGER 清零
- `tegra_sor_dp_train_fast`：设置 lane drive current / preemphasis / postcursor → LVDS=0
  → DP_PADCTL0 电源/共模 → 发 TRAIN1 图案 → 链路训练循环
- `tegra_sor_compute_config` / `tegra_sor_mode_set`：时序与时钟配置

CAR：SOR1 时钟 CLK_ENB_V bit23，复位 RST_DEV_V bit23。
SOR1 的父时钟：`pll_d2_out0`（DP 模式下为 PLL_DP）。

---



### DC 输出路由（阶段 B 的关键）

L4T \`drivers/video/tegra/dc/dc.h\`:

\`\`\`c
#define DC_DISP_DISP_WIN_OPTIONS  0x402
#define DSI_ENABLE    (1 << 29)   // 内置面板（KMD 当前使用）
#define SOR1_ENABLE   (1 << 26)   // 底座 DP 输出
#define SOR_ENABLE    (1 << 25)   // SOR0 / HDMI
\`\`\`

切换语义：
\`\`\`
面板模式：WIN_OPTIONS = DSI_ENABLE
底座模式：WIN_OPTIONS = SOR1_ENABLE（清 DSI 位）
\`\`\`

我们 KMD 里对应位置：\`platform/t214_dc.h\` 的 \`T214_DC_OUTPUT_OPTIONS (0x402)\` / \`T214_DC_DSI_ENABLE (1u << 29)\`。
阶段 B 只需新增 \`T214_DC_SOR1_ENABLE (1u << 26)\` 并在切换时改写这个寄存器。

## 7. Windows 侧设计（选定方案 B）

两个 VidPn 目标，**互斥存在**：
```
Target 0  内置面板  DSI 720×1280
Target 1  底座 DP   SOR1，时序来自 EDID

未插底座 → 面板存在、DP 不存在
插入底座 → DP 存在、面板不存在（面板断电 + 背光关）
拔出     → 反向
```
通过 `DxgkCbIndicateChildStatus` 上报热插拔，让 Windows 自动切换拓扑。

背光/面板断电走 `\Device\SwitchBacklight`（swbatt 提供）。

---

## 8. 已知风险与待办

1. **运行中插拔**：UEFI 只在开机做一次 PD，拔出再插需要重新协商 → 最终需要 Windows 侧 PD（阶段 C）
2. **I2C 协议**：Windows 侧裸访问挂死原因未完全确认（怀疑 FIFO 协议写错，非总线竞争）
3. **DC 切换**：从 DSI 切到 SOR1 时需正确处理 VidPn 热插拔，否则 DWM 可能黑屏
4. **EDID 模式**：电视通常 1080p/4K，DC 需要重新配置时序（面板是竖屏 720×1280）

---


---

## 10. 底座 USB Hub / 以太网口（网口的关键）

**底座网口不是 USB-C 自带的功能，而是底座内部的一颗 USB 网卡**（AX88179 或 RTL8153，Windows 两者都有驱动）。
它挂在底座的 USB Hub 上，而 **Hub 必须由主机发 Nintendo 专用 VDM 才会开启**。

### Hub 使能协议（L4T bm92txx.c 与 hayato UEFI 一致）

\`\`\`c
// VDM 载荷（第一字节 0x60 = BM_OUTGOING_VDM 寄存器）
Query[10] = { 0x60, 8, 0x00,0x00, 0x7E,0x05, 0x00,0x01, 0x16,0x00 };  // 设备状态
Led[14]   = { 0x60, 12, 0x00,0x00, 0x7E,0x05, 0x01,0x01, 0x01,0x00, 64,0,0,128 };
HubOn[10] = { 0x60, 8, 0x00,0x00, 0x7E,0x05, 0x01,0x01, 0x20,0x00 };  // ← Hub 使能
\`\`\`

流程：
\`\`\`
msleep(500)                       // 等 Hub 上电
send_vdm(HubOn, 10)
收到 VDM → 回 ACCEPT_VDM_CMD (0x1616)
读 INCOMING_VDM：
    vdm[6]==2 && vdm[7]==0x21    // Hub Control 回复
    且 vdm[5] & VDM_ND_BUSY      // 忙 → 250ms 后重发（最多 10 次）
成功 → 底座 Hub 上电 → Hub 内的网卡出现在 Windows
\`\`\`

### 依赖链

\`\`\`
PD 协商 → dock 模式
   ├── 2 lane DP（HPD → EDID → 画面）
   └── Hub 使能 VDM → USB Hub 上电
          ├── 底座 USB 口
          └── 底座以太网口（AX88179 / RTL8153）
\`\`\`

### 现状与替代方案

- 我们设备的 xHCI 已可用（OTG 实测通过），**USB-C 转网口可以立刻用**
- 底座网口的阻塞点是 PD + Hub 使能，正在由 UEFI 驱动实现


---

## 11. Windows 侧完整方案（hayato 已实现，可直接移植）

### 架构

\`\`\`
上下层：
  Tegra210I2c.sys      SpbCx I2C 驱动，绑定 ACPI\SWOA0201
  SwitchBattery.sys    PD 协商 + Hub 使能，通过 IOCTL_SPB_EXECUTE_SEQUENCE 访问 BM92T
  SwitchDisplay.sys    WDDM 显示驱动，第二 DC (TvDc) + SOR1 + 链路训练

流程：
  SwitchBattery 检测到底座
    → dock 状态 VDM / LED / HubOn / DP_ENTER_MODE / DP 配置
    → ExNotifyCallback(\Callback\SwitchWoaDpAlt, 1, NULL)
  SwitchDisplay 收到回调
    → MmMapIoSpaceEx 映射 DPAUX1 / SOR1 / DPAUX / PMC
    → 读 EDID → 解析 → PLL_DP → SOR1 焊盘上电 → 链路训练 → DC-B 窗口输出
\`\`\`

### 关键 API

\`\`\`c
// SPB（正规 I2C 栈）访问 BM92T —— 替代裸 MMIO
SPB_TRANSFER_LIST_AND_ENTRIES(2) Sequence;
Entries[0] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionToDevice, 0, &Register, 1);
Entries[1] = SPB_TRANSFER_LIST_ENTRY_INIT_SIMPLE(SpbTransferDirectionFromDevice, 0, Data, Length);
WdfIoTargetSendIoctlSynchronously(Target, NULL, IOCTL_SPB_EXECUTE_SEQUENCE, &Input, NULL, &Options, NULL);

// 通知显示驱动
ExCreateCallback(&DpCbObject, &oa, TRUE, TRUE);
ExNotifyCallback(DpCbObject, (PVOID)1, NULL);   // 1 = up, 0 = down
\`\`\`

### 我们要补的三件事

1. **DSDT 加 I2C 节点**：给 I2C0 加 \`ACPI\SWOA0201\`（和 hayato 的编号一致）
2. **编译 Tegra210I2c 驱动**：源码在 hayato 仓库 \`drivers/Tegra210I2c/src/\`
3. **移植 PD 逻辑**：\`drivers/SwitchBattery/src/switchbattery.c\` 里的 DP 部分
   （BM_CMD_DP_ENTER_MODE 0x3131、HubOn VDM、dock 状态查询、\`\Callback\SwitchWoaDpAlt\` 通知）

### 显示侧参考

\`drivers/SwitchDisplay/src/\`：
- \`switchdisplay.c\` — WDDM 驱动主体（DC0 面板 + DC-B 电视双路）
- \`dpalt_port.inc\` — DPAUX/DPCD/EDID/PLL_DP/SOR1/链路训练（46 KB，从 UEFI 源码生成）

参考函数：\`R426DpAuxStage2a\`（DPAUX+EDID）、\`R427PllDp\`、\`R427SorOut\`、\`R427Train\`、\`R427SetLinkRate\`。

## 9. 本地资料索引

| 文件 | 内容 |
|---|---|
| `build/l4t-dp/dpaux.c` | L4T DPAUX 驱动（AUX 协议、probe 顺序） |
| `build/l4t-dp/sor.c` | L4T SOR 驱动（DP 链路训练、模式设置） |
| `build/l4t-dp/dc.c` | L4T 显示控制器驱动 |
| `build/l4t-dp/bm92txx.c` | L4T BM92T PD 驱动（权威状态机） |
| `build/l4t-dp/dpaux.h` `sor.h` | 寄存器定义 |
| `build/hayato-usbpower.c` | hayato 的 UEFI 实现（R424 PD + R426 DPAUX） |
| `build/dt/plat1.dts` | 反编译的设备树（SOR1/DPAUX1/HPD/lt-data） |
| `dp/dpprobe4.sys` | P4：DPAUX 初始化（已验证） |
| `dp/dpprobe6.sys` | P6：DPAUX + AUX（DPCD/EDID 读取） |
