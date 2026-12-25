# 仓库清单（MANIFEST）

This repository is a curated text/source snapshot of the local `F:\switch-woa` workspace, published at `https://github.com/Tsunami714a/Switch-OLED-WoA`.

## 当前入口（先看这里）

- [`STATUS.md`](STATUS.md) — 当前功能、版本、限制与证据索引；与其他文档冲突时以它为准。
- [`flasher/README.md`](flasher/README.md) — 一键刷机 GUI/CLI、首次开机流程、最终 payload 口径和实机验收结果。
- [`notes/uefi-sd3-rail-20261226.md`](notes/uefi-sd3-rail-20261226.md) — GPU Code 43 / WiFi / XUSB 修复、构建哈希、回滚。
- [`DRIVER_SOURCES.md`](DRIVER_SOURCES.md) — 源码来源、最终实机二进制与历史开发版本的区别、许可证。
- [`REDACTION.md`](REDACTION.md) — 脱敏约定。

## 已纳入仓库

- [`flasher/`](flasher/) — WinForms Flasher 源码、构建说明、首次开机/APPX/osenum 脚本与证书信任注册表。
- [`src/`](src/) — 已纳入的驱动源码：`mesa-switch-woa/tegra-x1-wddm`、`switchbattery`、`swbatt`、`swhid`、`windows-switch` 基础版等。它是源码/补丁集，不是每个最终二进制的逐字节对应。
- [`patches/`](patches/) — KMD、UMD、UEFI、驱动的 diff；本轮 UEFI 修复见 `uefi-sd3-rail-20261226.patch`。
- [`scripts/`](scripts/)、[`host-tools/`](host-tools/)、[`tests/`](tests/) — 构建/部署辅助、主机工具、测试夹具。
- [`notes/`](notes/)、[`reports/`](reports/)、[`docs/`](docs/) — 按时间保留的排查、报告和早期交接。带日期的旧结论是历史证据；以 `STATUS.md` 与最新 note 为准。
- [`LICENSES/`](LICENSES/)、[`NOTICE.md`](NOTICE.md) — 第三方许可证、来源、归属与免责声明。

## 未纳入仓库（本地保留）

- 密钥/证书：`keys/`、`*.pfx`、`*.pem`、`*.key`、`*.cer`、SSH 私钥、known_hosts、凭据设置脚本。
- 构建/烧录产物：`build/`、`backup/`、`card/`、`card-files/`、`firmware/`、`dumps/`、`downloads/`、`uploads/`、`logs/`、`evidence/`。
- 大型上游树/工具：`tools/`、`win/`、`wsl/`、`switchroot/`、`repos/` 完整克隆、`mesa-build/`。
- 二进制：`*.sys`、`*.dll`、`*.exe`、`*.efi`、`*.zip`、`*.7z`、`*.img`、`*.iso`、`*.wim`、`*.bin` 等。仓库不提供可直接刷机的镜像或固件；可执行文件由本地源码/私有构建环境生成。

## 脱敏与发布边界

私密 IP、账户、密钥文件名、热点信息和本地草稿不进入公开仓库。参见 `REDACTION.md`。`F:\switch-woa\notes\交接_20261226_一键刷机首次开机_SSH.md` 等私有交接留在仓库外的本机 notes，不随发布。
