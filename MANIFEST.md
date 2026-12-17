# Publish manifest

This repository is a curated text/source snapshot of the local `F:\switch-woa` workspace.
It was generated locally and published to `https://github.com/Tsunami714a/Switch-OLED-WoA`.

Included:
- `docs/` — historical project reports and technical notes (markdown/text)
- `reports/` — 2026-12-17 docking, TDR, deployment and upstream-fix reports
- `notes/` — dock USB/display findings and the Gemini review report, plus small helper scripts
- `patches/` — current uncommitted diffs for the dock KMD and Windows-for-Switch drivers
- `src/` — driver sources: KMD `tegra-x1-wddm` (`core/`, `platform/`, `windows/`, `integration/`), `switchbattery`, `swbatt`, `swhid` (plus `windows-switch` base versions)
- `LICENSES/`, `DRIVER_SOURCES.md` — license texts and per-driver provenance/attribution
- `scripts/` — KMD build scripts and offline/pending deployment helpers

Intentionally excluded (sensitive or large):
- `keys/`, `*.pfx`, `*.pem`, `*.key`, SSH keys, credential setup scripts
- `backup/`, `card/`, `card-files/`, `firmware/`, `dumps/`, `downloads/`, `uploads/`
- `evidence/`, `logs/` (multi-GB raw logs and crash dumps)
- `tools/`, `win/`, `wsl/`, `switchroot/`, `upstream*/`, `repos/` full clones, `build/` artifacts
- all binaries (`*.sys`, `*.dll`, `*.exe`, `*.efi`, `*.zip`, `*.img`, `*.bin`, ...)

Redaction: see `REDACTION.md`. Placeholders such as `<switch-ip>`, `<switch-user>`,
`<pc-user>`, `<ssh-key>`, `<known-hosts>` and `<REDACTED_PASSWORD>` replace private values.
