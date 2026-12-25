# 脱敏与发布说明（REDACTION）

本目录用于准备公开 GitHub 仓库 `Switch-OLED-WoA`。生成方式：`F:\switch-woa\build\make-publish.py`（本地脚本，不随仓库发布）。

## 1. 已替换的占位符

| 原始信息 | 占位符 | 说明 |
|---|---|---|
| Switch 内网 IP | `<switch-ip>` | 局域网 SSH 地址 |
| Switch 本地用户名 | `<switch-user>` | 本机账户名 |
| PC 本地用户名 | `<pc-user>` | 本机账户/`C:\Users\...` 路径 |
| SSH 私钥文件名/路径 | `<ssh-key>` | 本地私钥文件名与路径不公开 |
| known_hosts 文件名 | `<known-hosts>` | `known_hosts_switch` |
| 本地签名证书口令 / 个人账户口令 | `<REDACTED_PASSWORD>` | 测试证书 PFX 口令；不要在任何公开仓库使用同一口令 |

保留的公开信息：
- 上游 GitHub 仓库名/owner（`ruje0504-2`、`DanilKhmyrov`）用于署名与溯源；
- 硬件型号/显示器型号/EDID（`PHLC39E`、`24E2G2200`、`MSFT20FW1000`、`RsrcDockChip=0x2120` 等）；
- `SwitchWOA` 作为产品名、证书名、回调 `\Callback\SwitchWoaDpAlt` 的名称；
- 本地项目路径 `F:\switch-woa`（不含个人用户名）；
- 构建脚本中的一般路径（`C:\Program Files (x86)\Windows Kits\...` 等）。

## 2. 已排除的内容

- `keys/`、`*.pfx`、`*.pem`、`*.key`、`id_ed25519*`、`known_hosts*`、`ssh-setup.ps1`、`install-ssh-key.ps1`；
- `backup/`（含 KMD/switchbattery/swbatt 二进制、坏 build、卡备份）；
- `card/`、`card-files/`、`firmware/`、`dumps/`、`downloads/`、`uploads/`；
- `evidence/`、`logs/`（多 GB 原始日志与内存转储）；
- `tools/`、`win/`、`wsl/`、`switchroot/`、`upstream*/`、`repos/` 完整克隆、`build/` 产物；
- 所有二进制（`*.sys`、`*.dll`、`*.exe`、`*.efi`、`*.zip`、`*.img`、`*.bin` 等）。

> 例外（公开的产品默认值，不是私密凭据）：`flasher/setup/firstboot.cmd` 与 `flasher/README.md` 里的 `SwitchWOA2026` 是一键刷机临时 Administrator 的固定默认口令，用于首次自动登录。它已经公开，不能当作安全密码；刷写后建议立即修改。

若需要复现构建，请从 `src/`、`patches/` 和 `scripts/` 出发，并自行准备 WDK/LLVM/证书；本仓库不提供可执行二进制。

## 3. 校验结果（2026-12-26 复核）

对当前工作树做正则扫描：

- 内网 IP：**0 命中**；
- 本地用户名（Switch/PC）：**0 命中**；
- `id_ed25519` / `known_hosts_switch`：**0 命中**；
- 私钥头 / GitHub token 前缀：**0 命中**；
- 本地签名证书口令与个人账户口令：已替换为 `<REDACTED_PASSWORD>`；大写 `SwitchWOA` 作为项目/证书/回调名保留；
- `password` 命中仅剩占位符、公开的刷机默认口令说明与通用文档文字。

2026-12-26 复核时发现早期跟踪文档仍残留旧内网地址、本地用户名和脚本硬编码的 Python 路径；当前提交已改成 `<switch-ip>` / `<pc-user>` / 环境变量。**历史 Git 提交中仍可能保留旧值**；这些历史值早已随早期提交公开，不应继续作为私密信息使用。

> 注意：**公开前请再人工 diff 一次**，尤其是新加入的日志、截图、注册表导出和卡上文件。`F:\switch-woa` 原始工作区仍保留未脱敏资料，不要直接提交原始工作区。

## 4. 发布状态

- 本地 staging：`F:\switch-woa\publish\Switch-OLED-WoA`（git 仓库，`main` 分支）；
- 已发布 GitHub 仓库：`https://github.com/Tsunami714a/Switch-OLED-WoA`（Public；remote 指向该地址）；
- 仍需确认：许可证（MIT/CC-BY-4.0 或其它）与 commit 作者身份。
