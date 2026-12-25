# osenum — Switch OLED WoA 外屏/CCD 工具

来源：OSENUM 审计（`notes/os-enum-audit-20261218.md`，C.1）的 `osenum.ps1` + 本轮上机用的 SYSTEM 启动器/包装。用于在不改 KMD 的前提下，用 Windows CCD API 查询/校验/显式提交 external-only 拓扑。

> 这些脚本在 Switch 上运行（Win11 ARM64 PowerShell 5.1 + Add-Type C# 5）。**不要**在 PC 上跑。凭据/SSH 不在脚本里。

## 文件
- `osenum.ps1` — `-Mode dump|validate|apply|revert`；`-Variant 3 -Width 1280` 为 external-only 1280×720。
- `launch1.ps1` — SYSTEM 计划任务里运行，用 `WTSQueryUserToken` + `CreateProcessAsUser` 把目标脚本投到 **console session 1**。SSH 是 session 0，直接跑 `QueryDisplayConfig` 会 rc=87。
- `run_apply3.ps1` — `-Mode apply -Variant 3 -Width 1280 -KeepSeconds 120`。
- `run_auto_dock.ps1` — **常驻底座监听**：在 console session 1 里每 250 ms 轮询 KMD 的 `DockHpd/DockDpUp/DockOnline/DockConnected/DockSelected`；底座在线（`DockDpUp=1` 且 `DockHpd/DockOnline/DockConnected` 任一为 1）稳定 0.5 s 后自动跑 V3（`-Width 1920`，1920×1080@60）并创建 `keep`；底座离线持续 1.5 s 后删除 `keep` 并 `revert` 回内屏。显示器休眠（HPD=0 但 online/connected=1）时保持外屏/仍会 apply，不再等人工开关显示器。手动切内屏后本次 dock 会话不再抢切，直到下一次边沿。日志 `auto_dock.log`。
- `install-autodock.ps1` — 注册/更新 `OsEnumAutoDock` 计划任务（AtLogOn，SYSTEM，经 `launch1.ps1` 投到 console session 1）；会先停掉旧的 watcher 和旧任务，再启动新的常驻 watcher。
- `run_validate.ps1` / `run_dump.ps1` — 只读；`run_ui.ps1` 在 session 1 开记事本触发 DWM Present；`jiggle.ps1` 移鼠标。
- `apply-osenum.cmd` / `run-osenum.cmd` / `keep.cmd` — 人工双击兜底；`keep.cmd` 创建 `keep` 文件阻止 apply 120s 自动回退。

## 部署到 Switch
```powershell
# PC 上（key 路径按实际）
scp osenum.ps1 launch1.ps1 run_apply3.ps1 run_ui.ps1 ... Tsunami714@192.168.137.123:C:/Users/Public/osenum/
# Switch 上目录：C:\Users\Public\osenum\
```

## 运行（无需按键，SYSTEM 启动器）
```powershell
# Switch 管理员 PowerShell / SSH
schtasks /create /tn "OsEnumApply3" /tr "powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\launch1.ps1 -Script run_apply3.ps1" /sc once /st 23:59 /ru "NT AUTHORITY\SYSTEM" /rl HIGHEST /f
schtasks /run /tn "OsEnumApply3"
# 任务可能延迟 10-20s；看 C:\Users\Public\osenum\launchlog.txt 的 "launch: OK"
# 120s 内创建 keep（否则自动 revert）：
# New-Item -ItemType File -Path C:\Users\Public\osenum\keep -Force
# 触发 DWM 后续 Present：
schtasks /create /tn "UiForce" /tr "powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\launch1.ps1 -Script run_ui.ps1" /sc once /st 23:59 /ru "NT AUTHORITY\SYSTEM" /rl HIGHEST /f
schtasks /run /tn "UiForce"
```
判读：`HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters` 的 trace（`Sel`、`ActiveTarget`、`LinkTrained`、`PresentSource`、`PresExt`、`PFAction`、`PresentShadowToPrimary`、`PresentCopyPitch`、`DockFlipCalls`、`DispAddr`、`VblankAck`、`DockLinkStage` 等）。

## 自动切外屏（常驻实时检测）
```powershell
# Switch 上（管理员）：
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\install-autodock.ps1
# 手动验证一次（当前 boot 已 docked 且 HPD/DpUp=1）：
schtasks /run /tn "OsEnumAutoDock"
# 看 C:\Users\Public\osenum\auto_dock.log 与 apply-*.txt
```
行为：AtLogOn 触发，`launch1.ps1` 把 watcher 投到 console session 1 后退出，watcher 常驻（用命名 mutex 防止重复实例）：

- 冷启动带底座 / 热插入：按“底座在线”判定（`DockDpUp=1` 且 `DockHpd/DockOnline/DockConnected` 任一为 1）稳定 0.5 s 后 `apply -Variant 3 -Width 1920 -Fast`，创建 `keep` 保持 external-only；
- 显示器休眠：HPD 低但 KMD 仍报 online/connected 时，watcher 认为底座仍在线，保持外屏；冷启动/插入时即使 HPD=0 也会 apply，让 GPU 输出 DP 信号尝试唤醒显示器，不必人工开关显示器；
- 热拔出：底座离线（`DpUp`/online/connected 都掉）持续 1.5 s 后回调 `revert`；
- 手动切内屏：`DockSelected=0` 持续 5 s 视为用户主动切回内屏，本次 dock 会话不再自动切回；下一次插拔（HPD 边沿）重新生效；
- 失败处理：apply 失败后按 4/8/16/30 s 退避重试，连续 4 次失败则等到下一次 HPD 边沿；
- 日志：`C:\Users\Public\osenum\auto_dock.log`（启动、边沿、apply/revert 结果、120 s 心跳；>2 MB 时启动轮转 `.1`）。

`osenum.ps1` 的 `apply` 增加 `-Fast`：跳过大型 trace/dump 和 3 s 稳定等待（仍会保存 `active-before-apply.bin`、提交 CCD、等待 `keep`），供 watcher 缩短切屏延迟；手动/调试运行不带 `-Fast`，行为不变。常驻 watcher 实测后我会再更新延迟数字。

说明：这是用户态 CCD 切换，不改 KMD dock 状态机。旧的一次性 `auto_dock` 已验证 1920×1080@60 和冷启动自动切 1080p；**常驻版本（0.5 s/1.5 s 去抖 + Fast apply）仍待上机实测**。

## 重要注意
- **用电池时任务会 `Queued`**：Switch 未接充电器（`BatteryStatus=1`）时，`schtasks` 新建任务默认 `DisallowStartIfOnBatteries=true`，`launchlog` 没有 `launch: OK` 就是这个原因。先用 `Set-ScheduledTask` 把 `DisallowStartIfOnBatteries`/`StopIfGoingOnBatteries` 设 `false`（`StartWhenAvailable=true`）再 `Start-ScheduledTask`，或接 AC。
- `apply` 的 `KeepSeconds=120`；任务慢时 `keep` 要在 apply 开始后（apply 开头会删 keep）且 120s 内创建。**先看 launchlog/文件时间**，不要过早判失败。
- `PFAction`/`PresentSource` 只在 Present 内写；外屏激活后若 DWM 不 Present，它们会保持旧值/0。
- `PresentFlipCfg` 是独立配置（默认 B；1=A、2=B、3=C）；trace 是 `PresentFlipMode`（曾同名自锁，39.24 起分离）。
- 显示器无画面会自动休眠/链路异常；测试前**显示器断电重启**；常驻 watcher 已实现热插拔/热拔出逻辑，但**热拔出回归和重复插拔仍需上机确认**；USB hub 测试仍不要热插拔底座。
- KMD 对 HPD 拉低有 45 s 宽限（区分电视休眠与拔出），watcher 自己的 4 s 去抖会先触发 revert；如果电视关掉后不想切回内屏，属于行为偏好问题，先按当前策略测试再调。
- 仅调试用；不要把运行结果/凭据写进公开仓库。
