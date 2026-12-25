# 底座视频实时热插拔检测（常驻 auto_dock watcher）— 2026-12-25

> 状态：第一版已通过 SD 卡部署并上机，用户确认**热插拔能工作**；但反馈“检测时间太长”且“每次插入要重新开关显示器”。已按反馈做第二轮调整（0.5 s/1.5 s 去抖 + 250 ms 轮询 + `-Fast` + 底座在线/显示器休眠判定），12/26 已写入 SD 卡，待重启实测。

## 目标

把原来的登录一次性 `run_auto_dock.ps1` 改成常驻 watcher：

- 冷启动带底座 / 热插入：底座在线（`DockDpUp=1` 且 `DockHpd/DockOnline/DockConnected` 任一为 1）稳定 0.5 s → `osenum.ps1 apply -Variant 3 -Width 1920 -Fast`，创建 `keep`；
- 热拔出：底座离线（DpUp/online/connected 掉）持续 1.5 s → 删 `keep`、`osenum.ps1 revert` 回内屏；
- 显示器休眠（HPD=0 但 online/connected=1）：保持外屏；冷启动/插入时即使 HPD=0 也 apply，尝试用 DP 输出唤醒显示器，避免人工开关显示器；
- 手动切内屏：`DockSelected=0` 持续 5 s → 本次 dock 会话停止自动切回，等下一次 HPD 边沿；
- 失败：apply 失败按 4/8/16/30 s 退避，最多 4 次；之后等下一次 HPD 边沿；
- 不改 KMD，不改 UEFI，不改 `osenum.ps1` 的 apply/revert 逻辑。

## 文件改动

- `host-tools/osenum/run_auto_dock.ps1`：一次性脚本 → 常驻状态机（KMD 轮询 250 ms、0.5 s/1.5 s 去抖、边沿检测、apply/revert、keep、日志、命名 mutex 单实例、120 s 心跳）。
- `host-tools/osenum/osenum.ps1`：`apply` 新增 `-Fast`（跳过大型 trace/dump 与 3 s 稳定等待，保留 save/Submit/keep 逻辑）；不带 `-Fast` 的调试用法不变。
- `host-tools/osenum/install-autodock.ps1`：重装时先停旧任务/旧 watcher；任务执行时限设为无限（launcher 仍会退出）；`AtLogOn` + SYSTEM + `launch1.ps1` 入 console session 1。
- `host-tools/osenum/README.md`：更新为常驻行为说明。

## 关键实现点

- `osenum.ps1 apply` 会先删除 `keep`、再写 `active-before-apply.bin`；watcher 只在检测到该文件 mtime 变化后才创建 `keep`，避免“创建太早又被 apply 删掉”的竞态。
- watcher 在 apply 退出后校验 `DockSelected=1` 才算成功。
- 第一版（2 s/4 s 去抖 + 非 Fast apply）用户实测热插拔可用，但延迟长、且显示器休眠时 HPD=0 导致必须人工开关显示器；第二版改为 250 ms 轮询、0.5 s/1.5 s 去抖、`-Fast`，并把“底座在线”判定从 `HPD && DpUp` 放宽为 `DpUp && (HPD || Online || Connected)`。
- 手动切内屏用 `DockSelected=0` 持续 5 s 判定；如果有 HPD 边沿且返回时未选中外屏，则重新 arm apply（避免电视闪烁清掉 Selected 后不恢复）。
- KMD 对 HPD 拉低有 45 s 宽限；watcher 自己 4 s 去抖，因此不会等 KMD 45 s 才切回。
- watcher 通过 `launch1.ps1` 投到 session 1 后常驻；`launch1` 退出后子进程继续运行。
- 命名 mutex：`Global\SwitchWOA.AutoDock.Watcher`，防止重复实例。

## 本地验证（非实机）

在 PC 上用模拟 KMD 注册表 + 假 `osenum.ps1` 跑了状态机（见 `F:\switch-woa\build\autodock-sim\`）：

- T1 冷启动 docked（HPD/DpUp=1，Sel=0）→ apply，Sel=1（PASS）
- T2 手动切内屏（Sel=0）→ 5 s 后停止自动，不重新 apply（PASS）
- T3a 重新出现 HPD 边沿 → 再次 apply（PASS）
- T3b 拔出（HPD/DpUp=0）→ 4 s 后 revert，Sel=0（PASS）
- T4 重新插入 → 再次 apply（PASS）
- T5 外屏状态下 HPD 闪断 1 s 后恢复 → 不 revert（PASS）
- T6 外屏状态下显示器休眠（HPD=0，DpUp=1，Online=1，Connected=1）→ 保持外屏、不 revert（PASS）

## 首次上机日志（第一版，2026-12-26 凌晨）

第一版实测热插拔能工作，但延迟确实长，日志（`auto_dock.log`）：

- 插入：HPD 边沿 `02:26:54.48` → apply 请求 `02:26:56.94`（2.46 s）→ `keep` `02:26:58.27` → apply 退出 `02:27:02.88`（keep 后还等了 4.6 s，其中 osenum 固定 sleep 3 s + dump/trace）→ 总共约 **8.4 s**。
- 拔出：HPD 丢失 `02:31:07.25` → revert 开始 `02:31:11.91`（4.66 s）→ revert 退出 `02:31:13.33`（1.41 s）→ 总共约 **6.1 s**。
- 期间还观察到 `HPD=1/Sel=1 → 0.8 s 后 Sel=0 → 5 s 后被当作手动切内屏` 的抖动（可能是显示器开关/链路重训），新版已保留“HPD 边沿返回但未选中外屏则重新 apply”的处理。

这解释了“检测时间太长”的两个来源：旧版 2 s/4 s 去抖 + 非 Fast apply 的 3 s 固定等待与 4.6 s 收尾。第二轮就是针对这两点。

## 待上机验证

1. 部署：复制 `run_auto_dock.ps1`、`osenum.ps1`、`install-autodock.ps1` 到 `C:\Users\Public\osenum\`，管理员运行 `install-autodock.ps1`，`schtasks /run /tn OsEnumAutoDock`，确认 watcher 进程 + `auto_dock.log`。
2. 冷启动带底座：自动切 1920×1080 外屏。
3. 掌机启动 → 热插底座/HDMI：自动切外屏；拔出：自动回内屏；重复插拔。
4. 电视关闭/打开：显示器休眠时保持外屏（不 revert）；电视再开应直接显示外屏，无需开关显示器；若仍需开关显示器，说明仅靠 apply 不能唤醒，下一步需查 KMD DP 唤醒/链路训练。
5. 手动切内屏：确认不会被 5 s 后重新抢切；下一次插拔恢复自动。
6. 观察 `auto_dock.log`、KMD 状态、面板/自启/风扇正常，无黑屏/蓝屏/反复切屏。

## 回滚

- 恢复旧 `run_auto_dock.ps1`（一次性版本）并重新运行旧 `install-autodock.ps1`；或直接 `Unregister-ScheduledTask -TaskName OsEnumAutoDock` 并停止 `run_auto_dock.ps1` watcher。
- 手动切屏仍可用 `C:\Users\Public\osenum\osenum.ps1` / `OsEnumApply3`。
