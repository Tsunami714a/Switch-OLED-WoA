# Dual Battery cleanup: ROOT\SWBATT (Class Battery -> System)

状态（2026-12-18，只读查询）：

- `ROOT\SWBATT\0000`：DeviceDesc=`Switch battery`，Mfg=`windows-10-switch`，`Class=Battery`，`ClassGUID={72631e54-...}`，`Service=swbatt`，Started。
- `swbatt` 服务：`C:\Windows\System32\drivers\swbatt_f.sys`（`EDD739D9`），Boot start；源码 `StartDevice()` 已传 `classData=NULL`（不再注册 BatteryClass miniport），但 PnP 设备类仍是 Battery，导致“双 Battery”观感/枚举。
- 当前系统上 `C:\Windows\INF\oem*.inf` 没有 `SWBATT`/`swbatt` 的引用，`C:\Windows\Temp\swbattfix` 也不存在；即原安装 INF 已不在，设备类来自历史安装记录。

## 方案 A（推荐，重新安装为 System 类）

本目录的 `swbatt-fix.inf` 是同一 `swbatt_f.sys` 的新的 root-device INF：`Class=System`、`ClassGuid={4d36e97d-e325-11ce-bfc1-08002be10318}`，其余（ROOT\SWBATT、swbatt 服务、boot start、swbatt_f.sys）不变。**不需要重新编译 swbatt**；现有 `swbatt_f.sys EDD739D9` 可继续使用。

本次未部署、未改卡/系统；以下为后续手动步骤（建议在可回滚的维护窗口，先备份）：

1. 备份：`C:\Windows\System32\drivers\swbatt_f.sys`；导出 `HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\SWBATT` 与 `...\Services\swbatt`；保存 `pnputil /enum-devices /instanceid "ROOT\SWBATT\0000"` 输出。
2. 把 `swbatt-fix.inf` 和现有 `swbatt_f.sys` 放到同一临时目录（如 `C:\Windows\Temp\swbatt-classfix\`）。
3. 删除旧 root 设备：`devcon remove "ROOT\SWBATT\0000"`（或 `pnputil /remove-device /instanceid "ROOT\SWBATT\0000"`；若设备被占用，先 `pnputil /disable-device`）。
4. 安装新 INF：`devcon install <dir>\swbatt-fix.inf ROOT\SWBATT`（管理员；`devcon` 可用 `build` 里已有副本或从 Windows SDK 取）。
5. 重启；验证：
   - `pnputil /enum-devices /instanceid "ROOT\SWBATT\0000"` → `Class Name: System`；
   - `sc query swbatt` → RUNNING；`C:\Windows\System32\drivers\swbatt_f.sys` 未变（`EDD739D9`）；
   - 风扇/PD rail 桥接正常（`swbatt` 的 fan/PD 功能不依赖 BatteryClass）；
   - `Get-CimInstance Win32_Battery` 只看到 `ACPI\SWOA0301` 的 `Nintendo Switch Battery`，不再出现 `ROOT\SWBATT`。

风险：删除/重装 root 设备期间 `swbatt` 的 fan/PD 桥接会短暂不可用；若失败，回滚：恢复 `Enum\ROOT\SWBATT` 备份、`devcon install` 旧 INF 或恢复 `Services\swbatt`；不要同时改 `switchbattery` 验证。

## 方案 B（不推荐，仅注册表改 Class）

备份后把 `HKLM\SYSTEM\CurrentControlSet\Enum\ROOT\SWBATT\0000` 的 `Class` 改为 `System`、`ClassGUID` 改为 `{4d36e97d-e325-11ce-bfc1-08002be10318}`，并处理 `Driver` 映射；需要重启，且 PnP 可能按旧 `Driver` 记录回写。此方式绕过 INF/数字签名，属于未支持改动；**本次未执行**。

## 方案 C（临时/不推荐）

`pnputil /disable-device /instanceid "ROOT\SWBATT\0000"` 可让 Battery 类枚举消失，但会同时停掉 swbatt 的 fan/PD 桥接，不适合作为最终方案。

## 本次实际改动

- 没有修改 `swbatt.c` 或 `swbatt_f.sys`：`FILE_DEVICE_BATTERY` 只影响设备类型，PnP `Class` 来自 INF；改源码不能单独把 Class 从 Battery 变 System，反而需要重编/签名。
- 新增 `build/swbatt-classfix/swbatt-fix.inf` 与本文档；**未部署**。
