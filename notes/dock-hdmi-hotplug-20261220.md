# 底座 HDMI/DP 热插入验证（2026-12-20）

> 结论：**Windows 11 已经启动后，把 Switch 放入接好 AC/HDMI 的原装底座，HDMI/DP 视频可以热插入并在无需重启的情况下切到外屏。**
>
> 此前文档中的“底座不能热插拔”是过于笼统的结论，来源是底座 USB hub 热插拔后不枚举；它不能推广到 HDMI/DP 视频输出。本次没有单独验证热拔出。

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

因此准确的结论是：

- **HDMI/DP 视频热插入：已验证可用**
- **底座 USB hub 热插拔：仍不支持/未通；USB hub 测试仍需带底座冷启动**
- **热拔出：未单独验证**

旧文档中“底座不能热插拔”的笼统表述应限定为 USB hub；本次结果与 `notes/dock-status-20261217.md` 当时的 USB 测试背景并不矛盾，但该报告不应再被用来否定视频热插入。
