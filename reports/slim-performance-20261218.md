# 系统精简与性能排查报告（2026-12-18）

> **历史报告**：本报告记录 2026-12-18 当时的状态（KMD build37、switchbattery 1.0.0.25）；当前状态见 `STATUS.md`。

## 1. 现象

Switch OLED（Tegra X1+ / 4×Cortex-A57，Windows 11 ARM64）开机后明显卡顿：

- 4 个逻辑 CPU 全部 100%，CPU 频率停在 **998 MHz**（`PercentProcessorPerformance=100%`，不是降频/热节流）
- GPU Engine **0%**、DWM **0%**、PhysicalDisk **0%**、无换页（Pages/sec 0），可用内存 1.4–1.7 GB / 3.8 GB
- 单核占用最高的是 **`System`（PID 4）里的一个内核线程**：Thread 132/472/476，**93–132% 内核态**，起始地址 `ntoskrnl.exe+0x3976D0`（`EnumDeviceDrivers` 映射；不是 `tegragpurender.sys`）
- 用户态：`MsMpEng`（Defender）30–73%、`wuauserv`（Windows Update）47–52%、`services` 40–47%、`RuntimeBroker` 35%、`svchost` 20–30%、`explorer` 25–52%、`Widgets` 63%、`msedgewebview2` 49%、`OneDrive`、`TextInputHost`、`SearchHost` 等
- 当前 KMD 为 **build37/v232**（`E70078AB`），`switchbattery` 1.0.0.25（`BEF94C40`）；build38 尚未加载

## 2. 判断

**主因是系统/软件负载，不是 GPU/KMD 渲染驱动：**

- GPU 0%、DWM 0%、磁盘 0%、无换页；KMD `HardwareStatus=0`、`tegragpurender` RUNNING
- 高 CPU 内核线程映射到 `ntoskrnl.exe`，没有高占用的 `tegragpurender.sys` 线程（`swhid_b.sys` 线程仅约 3%）
- 大负载来自 **Defender / Windows Update / Widgets/WebView2 / OneDrive / Search / RuntimeBroker / explorer**
- 安全中心与 Defender 受 **Tamper Protection + 受保护服务** 限制，在线 `sc stop/config` 返回 `OpenService 失败 5`，`MsMpEng` 无法 kill；`Microsoft.SecHealthUI` 是系统组件，`Remove-AppxPackage` 报 0x80070032

## 3. 采取的措施

### 3.1 在线精简

- 关闭 Defender 实时/行为/IOAV/脚本扫描，写入 Defender 策略（`DisableAntiSpyware=1`、`DisableAntiVirus=1`、`DisableRealtimeMonitoring=1`）
- 停用/禁用：`wuauserv`、`UsoSvc`、`InstallService`、`BITS`、`WaaSMedicSvc`、`BITS`、`DiagTrack`、`SysMain`、`WSearch`、`DoSvc`
- 移除 Appx：`MicrosoftWindows.Client.WebExperience`（Widgets）、`Microsoft.WidgetsPlatformRuntime`、`BingNews`、`BingWeather`、`GetHelp`、`Getstarted`、`Solitaire`、`OutlookForWindows`、`People`、`WindowsFeedbackHub`、`WindowsMaps`、`Xbox*` 系列、`YourPhone`、`ZuneMusic`、`ZuneVideo` 等
- 清理启动项/计划任务：OneDrive 自启、Edge 自启、`SecurityHealth` 托盘、EdgeUpdate、Defender 计划任务、UpdateOrchestrator、InstallService、CEIP/遥测等
- 保留：触摸键盘（`TabletInputService`/`TextInputHost`）、Edge 浏览器本身（只关自启/后台）、Store、网络/SSH/KMD/switchbattery/swbatt/swhid/switchaudio/switchwifi/switchbt/USB

### 3.2 离线（SD 卡插 PC）修改 SYSTEM hive

在线状态下 `WinDefend`、`wscsvc`、`SecurityHealthService` 等受保护服务无法修改；改用离线 hive + SYSTEM 计划任务：

- 备份：`F:\switch-woa\backup\slim-offline-20261218\SYSTEM`（原始 9,437,184 B）
- `Start=4`：`WinDefend`、`WdNisSvc`、`MDCoreSvc`、`SecurityHealthService`、`wscsvc`、`Sense`、`WaaSMedicSvc`、`DoSvc`、`WSearch`、`DiagTrack`、`SysMain`、`BITS`、`UsoSvc`、`InstallService`、`wuauserv`
- 追加禁用：`Spooler`、`Fax`、`MapsBroker`、`WMPNetworkSvc`、`SSDPSRV`、`upnphost`、`RemoteRegistry`、`WinRM`、`WebClient`、`PcaSvc`、`DPS`、`WdiServiceHost`、`WdiSystemHost`、`WerSvc`、`XblAuthManager`、`XblGameSave`、`XboxGipSvc`、`XboxNetApiSvc`、`WpcMonSvc`、`WalletService`、`RetailDemo`、`SensorService`、`SensrSvc`、`WbioSrvc`、`lfsvc`、`CDPSvc`、`WSDPrintDevice`、`WSDScan`、`SNMPTRAP`、`TrkWks`、`W32Time`、`TermService`、`dmwappushservice`
- 保留 `WdBoot`/`WdFilter` 启动驱动不动，避免开机风险

### 3.3 后续卸载

- Edge：`Microsoft.MicrosoftEdge.Stable` Appx 移除 + Edge setup 卸载，`msedge.exe` 不存在（`MicrosoftEdgeDevToolsClient` 为系统 Appx 保留）
- Outlook：`Microsoft.OutlookForWindows` Appx 移除（仍有一条 provisioned 残留记录）
- OneDrive：未找到 `OneDriveSetup.exe`，二进制保留，但启动项/计划任务/进程均已清空
- `SecurityHealthService.exe`/`SecurityHealthSystray.exe`/`Microsoft.SecHealthUI` 文件保留（系统组件），服务/启动已禁用

## 4. 结果（重启后 2026-12-18 01:31 验证）

| 指标 | 精简前 | 精简后 |
|---|---|---|
| CPU 总占用 | **100%** | **12%** |
| CPU 频率 | 998 MHz | **1786 MHz** |
| `System` 内核线程 | 93–132%（ntoskrnl） | **2%** |
| `MsMpEng` | 30–73% | **无进程** |
| `wuauserv`/BITS/DoSvc/UsoSvc | 运行/占 CPU | Stopped/Disabled |
| `WinDefend` | Running/Automatic | **Stopped/Manual**（MsMpEng 不启动） |
| `wscsvc`/`SecurityHealthService`/`MDCoreSvc`/`WdNisSvc`/`Sense` | Running | **Stopped/Disabled** |
| Widgets/OneDrive/SearchIndexer | 运行 | **无进程** |
| 触摸键盘 | 正常 | **保留正常**（`TextInputHost` 在运行） |
| SSH/WiFi/音频/HID | 正常 | 正常（`sshd`/`WlanSvc`/`AudioSrv`/`swhid`/`switchaudio` Running） |
| 驱动 | KMD build37/v232、sb 1.0.0.25、swbatt v5 | **完全不变、全部 Running** |

**结论：性能问题由系统服务（Defender/Windows Update/Widgets/OneDrive/Search/RuntimeBroker）导致，不是 GPU/KMD 驱动。** KMD build38 仍未加载，与本次性能问题无关。

## 5. 风险与回滚

- 已关闭 **Windows Defender / 安全中心 / Windows Update / 遥测 / 诊断 / 搜索索引**；系统不再自动打补丁、无实时防病毒——仅适合离线/受控测试环境。
- `WinDefend` 目前是 `Stopped/Manual`（不是 Disabled），若被安全中心组件拉起过需再检查；`wscsvc`/`SecurityHealthService` 已 Disabled。
- 回滚：离线把 `F:\switch-woa\backup\slim-offline-20261218\SYSTEM` 覆盖回 `H:\Windows\System32\config\SYSTEM`（需要管理员/取得 ACL），即可恢复服务启动类型；Appx/Edge/OneDrive 需从 Store/官网重装。
- 日志：`F:\switch-woa\build\offline-slim-log.txt`、`F:\switch-woa\build\slim-apply-out.txt`、`F:\switch-woa\build\slim-boot-check-out.txt`；备份：`F:\switch-woa\backup\slim-offline-20261218\`。

## 6. 附：关键命令/路径

- 性能采样脚本：`perfdiag.ps1`、`perfdiag2.ps1`、`perfdiag3.ps1`、`perfdiag4.ps1`、`perfdiag5.ps1`
- 精简脚本：`slim-precheck.ps1`、`slim-apply.ps1`、`slim-defender-off.ps1`、`slim-wu.ps1`、`slim-uninstall.ps1`、`slim-boot-check.ps1`
- 离线脚本：`offline-slim-defender.ps1`、`offline-slim-finish.ps1`、`offline-slim-fix2.ps1`、`offline-run-sys-task.ps1`、`offline-slim-unload.ps1`
- 回滚/恢复：SYSTEM hive 备份 + 原服务启动类型（`services.csv` 在 `slim-backup-20261218`）
