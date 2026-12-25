# 底座 HDMI/DP 热插入观察（2026-12-20）

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG 均已按用户实机确认可用；底座视频实时热插拔也已实测完成。下文“USB hub 仍未枚举 / 热插拔仍不支持 / 未实现”等是 2026-12-20 当时状态，不是当前结论。当前以 [`STATUS.md`](../STATUS.md) 为准。

> 结论：**06:23 的一次热插入确实切到了外屏，但它发生在 `auto_dock` 任务的运行窗口内。** 任务在 06:22:52 启动，等待到 dock ready 后于 06:23:28 选中外屏。之后用户又插拔了两次；07:14 查询时 `DockSelected=0`、`DockLinkTrained=0`，`auto_dock.log` 没有新记录。
>
> 因此，**显示链路可以在脚本选中 target 后工作，但当前没有实现无脚本/常驻检测下的自动重切**。之前把“不能热插拔”简单改成“HDMI 热插拔可用”也不够准确；准确说法是“auto_dock 窗口内可切，重复热插拔自动切屏尚未实现”。

## 测试条件

- 同一 boot；开机时间 `2026-12-20 06:17:58`。
- 用户先不接底座进入 Windows，之后才把 Switch 放回接有 AC/HDMI 的底座；没有重启。
- 当次测试使用：UEFI pathmatch no-U14（bl33 `B336E9CE…`）、switchbattery 1.0.0.33 测试版、KMD 39.30。

## 证据

`C:\Users\Public\osenum\auto_dock.log`：

```
2026-12-20T06:22:52.3789037+08:00 auto_dock start user=<redacted> session=1
2026-12-20T06:23:18.2620539+08:00 dock ready at +24 s Hpd=1 DpUp=1 Sel=0
2026-12-20T06:23:24.0670363+08:00 apply3 started pid=584; keep created
2026-12-20T06:23:28.0344729+08:00 auto_dock done exit=0 Sel=1 Stage=0 Hpd=1 DpUp=1
```

`2026-12-20 07:08:31` 的只读 SSH 快照：

- KMD：`DockSelected=1`、`DockHpd=1`、`DockDpUp=1`、`DockLinkTrained=1`、`DockSetTargetExternal=1`、`DockSetTargetResult=0`
- 外屏模式：`ExtMpoW=1920`、`ExtMpoH=1080`、`ExtMpoPitch=7680`、`ExtMpoRejects=0`
- `DISPLAY\PHLC39E\3&1EF10C3B&0&UID1`（Generic Monitor 24E2G2200）Present/OK
- `auto_dock` 在 06:23:18 检测到 dock ready 时仍记录 `Sel=0`；06:23:28 完成时变成 `Sel=1`，期间没有重启

## 仍未通的 USB hub 热插拔

同一时刻底座 USB hub 仍未枚举：

- `USB\VID_057E&PID_200C\MSFT20FW1000` 仍为 PHANTOM
- root port 5 仍是 `USB\VID_0000&PID_0002\4&355858D2&0&5`，Problem 43 / `CM_PROB_FAILED_POST_START`

## 后续两次插拔（07:14 复核）

用户确认当前仍在底座上，但 `auto_dock` 任务已结束，没有新的日志：

- `DockSelected=0`
- `DockHpd=1`、`DockDpUp=1`
- `DockLinkStage=1`、`DockLinkTrained=0`
- `DockSetTargetExternal=0`、`ExtMpoW/H=720×1280`
- `Generic Monitor (24E2G2200)` 仍 Present/OK
- switchbattery 仍报告 `DockPhase=10`、`DockHubReady=1`、`UsbcPartnerPower=1`

结合用户说的“因为脚本检测显示器有时间限制”，当前问题不是显示链路彻底不能切，而是**一次性 `auto_dock` 任务在 120 s 窗口后结束，后续插拔没有常驻检测/重新触发**。

因此准确的结论是：

- **HDMI/DP 视频热插入（`auto_dock` 任务运行窗口内）：成功一次**
- **`auto_dock` 结束后重复插拔：不会自动重切（07:14 已观察到 Selected=0、LinkTrained=0）**
- **底座 USB hub 热插拔：仍不支持/未通；USB hub 测试仍需带底座冷启动**
- **热拔出：未单独验证**

旧文档中“底座不能热插拔”的笼统表述不准确，因为视频链路确实能在脚本触发后切外屏；但它又捕捉到了真实限制：当前自动热插拔/重复热插拔没有实现。下一步需要区分“脚本窗口内的一次成功”与“常驻/驱动级实时检测”。
