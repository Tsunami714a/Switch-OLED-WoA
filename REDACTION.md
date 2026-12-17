# 脱敏与发布说明（REDACTION）

本目录用于准备公开 GitHub 仓库 `Switch-OLED-WoA`。生成方式：`F:\switch-woa\build\make-publish.py`（本地脚本，不随仓库发布）。

## 1. 已替换的占位符

| 原始信息 | 占位符 | 说明 |
|---|---|---|
| Switch 内网 IP | `<switch-ip>` | 局域网 SSH 地址 |
| Switch 本地用户名 | `<switch-user>` | 本机账户名 |
| PC 本地用户名 | `<pc-user>` | 本机账户/`C:\Users\...` 路径 |
| SSH 私钥文件名/路径 | `<ssh-key>` | `id_ed25519_switch` 等 |
| known_hosts 文件名 | `<known-hosts>` | `known_hosts_switch` |
| 本地签名证书口令 / 脚本账户口令 | `<REDACTED_PASSWORD>` | 测试证书 PFX 口令；不要在任何公开仓库使用同一口令 |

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

若需要复现构建，请从 `src/`、`patches/` 和 `scripts/` 出发，并自行准备 WDK/LLVM/证书；本仓库不提供可执行二进制。

## 3. 校验结果（2026-12-17 本地生成时）

对 staging 目录做正则扫描：

- 内网 IP：**0 命中**；
- 本地用户名（Switch/PC）：**0 命中**；
- `id_ed25519` / `known_hosts_switch`：**0 命中**；
- 私钥头 / GitHub token 前缀：**0 命中**；
- 本地签名证书口令与脚本账户口令：已替换为 `<REDACTED_PASSWORD>`；大写 `SwitchWOA` 作为项目/证书/回调名保留；
- `password` 命中仅剩占位符和“PFX 口令已脱敏”的说明。

> 注意：**公开前请再人工 diff 一次**，尤其是新加入的日志、截图、注册表导出和卡上文件。`F:\switch-woa` 原始工作区仍保留未脱敏资料，不要直接提交原始工作区。

## 4. 发布状态

- 本地 staging：`F:\switch-woa\publish\Switch-OLED-WoA`（git 仓库，`main` 分支，**无 remote、未 push**）；
- 目标 GitHub 仓库：`Switch-OLED-WoA`（新建公开仓库；建议 owner `ruje0504-2`，已查 404 未占用）；
- 推送前需要：确认 owner/仓库 URL、确认许可证（MIT/CC-BY-4.0 或其它）、确认 commit 作者身份。
