

---

# 补充：显示适配器实验记录（22:00-23:00）

## 已达成

| 项目 | 状态 | 证据 |
|---|---|---|
| 显示驱动加载 | ✅ | Class: Display, CM_PROB_NONE |
| 面板资源合成 | ✅ | Display A / POST 帧缓冲 通过 MmMapIoSpace 映射 |
| 面板接管 | ✅ | DC 被获取，屏幕不再由固件控制 |
| 分辨率上报 | ✅ | 720 × 1280 竖屏 |
| 子设备上报 | ✅ | 修复：不再用 Dc.owned 当门槛 |
| 显示器连接通知 | ✅ | ChildIndicated = 1 |

## 关键阻点：CommitVidPn 从未被调用

```
VidIsSupportedCalls  = 1     ✅
VidEnumModesCalls    = 1     ✅
VidTimingsCalls      = 1     ✅
VidVisibleCalls      = 1     ✅
VidCommitCalls       = 0     ❌
FlipCalls            = 0     ❌
ChildIndicated       = 1     ✅
```

**推论**：Windows 从未真正把显示输出切到我们的适配器。
屏幕上看到的桌面是**基本显示驱动**画进 POST 帧缓冲的，
我们的驱动只是"扫描输出同一块内存"，所以看起来像成功了。

一旦 DWM 尝试在这块适配器上做硬件合成，就死锁（画面冻结、触摸有效）。

## 尝试过的修复（均未生效）

1. `QueryChildRelations` 不再依赖硬件状态 —— 已修，无变化
2. `QueryChildStatus` 永远返回已连接 —— 已修，无变化
3. `DxgkCbIndicateChildStatus` 主动通知 —— 已加，无变化
4. 60Hz 定时器模拟 VSync（`DxgkCbNotifyInterrupt`）—— 已加，无变化
5. 启动期挂起 Explorer/shell（作者的绕过方案）—— 已实现并验证执行，
   Explorer 被挂起 50 秒，仍冻结

## 下一步该查的（明天从这里开始）

**显示器描述符路径**。dxgkrnl 为一个目标建立 VidPN 的前提是它有"显示器"：

```c
ddis->DxgkDdiQueryDeviceDescriptor   // 提供 EDID
ddis->DxgkDdiRecommendMonitorModes   // 推荐显示器模式
```

如果 `QueryDeviceDescriptor` 返回 `STATUS_NOT_SUPPORTED`（当前可能就是），
dxgkrnl 认为该目标后面没有显示器 → 不建 VidPN → 不 Commit。

**验证方法**：在这两个函数里加打点，看 Windows 有没有调用、返回什么。

## 卡上的安全开关

```
agent\gpu\hold.flag      显示驱动开机加载（实验模式）
无 flag                   所有 GPU 驱动禁用（安全模式，当前状态）
```

当前为安全模式，机器可正常使用。
