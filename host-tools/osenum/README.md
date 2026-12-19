# osenum — Switch OLED WoA 外屏/CCD 工具

来源：OSENUM 审计（`notes/os-enum-audit-20261218.md`，C.1）的 `osenum.ps1` + 本轮上机用的 SYSTEM 启动器/包装。用于在不改 KMD 的前提下，用 Windows CCD API 查询/校验/显式提交 external-only 拓扑。

> 这些脚本在 Switch 上运行（Win11 ARM64 PowerShell 5.1 + Add-Type C# 5）。**不要**在 PC 上跑。凭据/SSH 不在脚本里。

## 文件
- `osenum.ps1` — `-Mode dump|validate|apply|revert`；`-Variant 3 -Width 1280` 为 external-only 1280×720。
- `launch1.ps1` — SYSTEM 计划任务里运行，用 `WTSQueryUserToken` + `CreateProcessAsUser` 把目标脚本投到 **console session 1**。SSH 是 session 0，直接跑 `QueryDisplayConfig` 会 rc=87。
- `run_apply3.ps1` — `-Mode apply -Variant 3 -Width 1280 -KeepSeconds 120`。
- `run_auto_dock.ps1` — 开机自动切外屏：等待 `DockHpd=1` + `DockDpUp=1`（最多 120 s），自动跑 V3（当前 `-Width 1920`，即 1920×1080@60）并创建 `keep`，之后保持 external-only；无底座/无 TV 时跳过。日志 `auto_dock.log`。
- `install-autodock.ps1` — 注册 `OsEnumAutoDock` 计划任务（AtLogOn，SYSTEM，经 `launch1.ps1` 投到 console session 1）。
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

## 自动切外屏（开机底座）
```powershell
# Switch 上（管理员）：
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\install-autodock.ps1
# 手动验证一次（当前 boot 已 docked 且 HPD/DpUp=1）：
schtasks /run /tn "OsEnumAutoDock"
# 看 C:\Users\Public\osenum\auto_dock.log 与 apply-*.txt
```
行为：AtLogOn 触发；最多等 120 s 的 `DockHpd=1`+`DockDpUp=1`；若 `DockSelected` 已为 1 则跳过；否则 `apply -Variant 3 -Width 1920` 并创建 `keep`。1920×1080@60 外接输出已由用户目视确认；冷启动自动切 1080p 待复测。开机时 TV 未开/未接则不做切换；之后需要手动 `OsEnumApply3`。`keep` 会一直保留 external-only，不写 CCD 数据库。

## 重要注意
- **用电池时任务会 `Queued`**：Switch 未接充电器（`BatteryStatus=1`）时，`schtasks` 新建任务默认 `DisallowStartIfOnBatteries=true`，`launchlog` 没有 `launch: OK` 就是这个原因。先用 `Set-ScheduledTask` 把 `DisallowStartIfOnBatteries`/`StopIfGoingOnBatteries` 设 `false`（`StartWhenAvailable=true`）再 `Start-ScheduledTask`，或接 AC。
- `apply` 的 `KeepSeconds=120`；任务慢时 `keep` 要在 apply 开始后（apply 开头会删 keep）且 120s 内创建。**先看 launchlog/文件时间**，不要过早判失败。
- `PFAction`/`PresentSource` 只在 Present 内写；外屏激活后若 DWM 不 Present，它们会保持旧值/0。
- `PresentFlipCfg` 是独立配置（默认 B；1=A、2=B、3=C）；trace 是 `PresentFlipMode`（曾同名自锁，39.24 起分离）。
- 显示器无画面会自动休眠/链路异常；测试前**显示器断电重启**；HDMI/DP 热插入目前只在 `auto_dock` 任务窗口内成功过，任务结束后重复插拔不会自动重切；USB hub 测试仍不要热插拔底座。
- 仅调试用；不要把运行结果/凭据写进公开仓库。
