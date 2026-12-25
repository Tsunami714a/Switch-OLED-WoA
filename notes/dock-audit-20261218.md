# Switch OLED (T210B01) Windows-on-ARM: dock bring-up code and evidence audit

> **状态更正（2026-12-26 复核）**：底座 USB hub（键鼠/U盘）与直插 USB-C OTG 后续均已按用户实机确认可用；下文的枚举失败与证据均为历史审计，不代表当前状态。当前以 [`STATUS.md`](../STATUS.md) 为准。

> 历史英文审计原文（2026-12-18）；对应中文记录见 `notes/dock-status-20261217.md`、`notes/dock-usb-findings.md` 等，当前状态见 `STATUS.md`。

- **Date:** 2026-12-18
- **Repo:** `Switch-OLED-WoA`, `main` @ `7773a4e` (clean). The tree contains the build38 KMD source and the switchbattery 1.0.0.25 source.
- **Nature:** read-only code/evidence audit. No device access. Nothing was modified except this file.

---

## 0. Scope, method, limits

**Code reviewed**
- KMD (`src/mesa-switch-woa/tegra-x1-wddm/`):
  - `windows/panel_vidpn.c`, `dock.c`, `panel.c`, `dock_modes.c`, `render_miniport.c`, `trace_compat.c`, `dispatch_wait.h`
  - `platform/t210_dp_video.c`, `platform/t210_dock_clock.c`
  - `patches/dock-kmd-build38.patch`
- USB/PD:
  - `src/switchbattery/switchbattery.c`, `src/switchbattery/bm92_dock.h`
  - `src/swbatt/swbatt.c` (DP rail provider)

**Evidence reviewed**
- `notes/dock-display-findings.md`, `notes/dock-usb-findings.md`, `notes/dock-status-20261217.md`
- `STATUS.md`, `DRIVER_SOURCES.md`, `reports/dock-merge-status-20261217.md`
- `docs/底座DP_技术参考.md`, `docs/Code43真因_20261130.md`

**WDDM semantics were checked against Microsoft Learn**
- `DXGKDDI_RECOMMENDFUNCTIONALVIDPN`, its argument struct, and `DXGK_RECOMMENDFUNCTIONALVIDPN_REASON`
- `DXGKDDI_SETTIMINGSFROMVIDPN`, `DXGKARG_SETTIMINGSFROMVIDPN`, `DXGK_SET_TIMING_PATH_INFO`, `DXGK_SET_TIMING_FLAGS`
- `pfnCreateNewSourceModeSet` / `pfnAssignSourceModeSet`
- `DXGKCB_INDICATE_CHILD_STATUS`, `DXGKDDI_SET_POWER_STATE`
- *Introduction to Video Present Networks*

Where the docs are silent, this report says so. Short quotes are marked "docs:".

**Not verifiable here**
- Live device state.
- The upstream WinX files cited by `notes/dock-usb-findings.md` are not in the repo.
- Whether `DisplaySwitch.exe` command-line switches changed in recent Windows 11 builds. Web search was unavailable.
- External facts (Tegra210 xHCI port map, usbhub3 placeholder IDs) are marked as such.

**Severity scale**
- **High:** likely blocks the goal, or can cause a black screen, data loss or BSOD.
- **Medium:** wrong behaviour on a realistic path, or misleading evidence.
- **Low:** hygiene.

---

## 1. Prioritized findings

| ID | Sev | Area | Where | One line |
|---|---|---|---|---|
| F1 | **High** | Display | `panel_vidpn.c:500-502` | `SetTimingsFromVidPn` rejects every call with `PathCount>1` before any trace. An internal→external switch is a 2-path change, so target 1 is never reached. This does not depend on build38. |
| F2 | **High** | Display (build38) | `panel_vidpn.c:424-432` | build38 ignores `RequestReason`. It answers FIRMWARE ("describe the inherited state") with the dock, and replaces build37's known-good `NO_RECOMMENDED` even when undocked. This is a boot/resume risk. |
| F3 | **High** | Display (build38) | `panel_vidpn.c:446-463` | The VidPN build38 recommends has no pinned modes. Mode sets are assigned before the path exists and path fields are unset, so by Microsoft's definition it is not functional. |
| F4 | **High** | USB (1.0.0.25) | `switchbattery.c:864-877`; `bm92_dock.h:232-243,253,259-261` | The HubOn resend reopens a failure window every ~6.5 s: `retries` is shared and never reset, an HPD/Attention VDM can be misparsed as the Hub reply, and stale alerts count. Fail drops DP through a KMD epoch bump and `retire()`, and the machine stays Failed until unplug. |
| F5 | **High (safety)** | USB (1.0.0.25) | same | Nothing establishes that HubOn is idempotent. If it resets the hub, every ~6.5 s all dock USB devices re-enumerate, causing data loss on dock storage and LAN flaps. |
| F6 | **High (diagnosis)** | Evidence, problem B | notes | "HubOn sent once" is not supported. The evidence shows a device attaching on root port 5 and failing its descriptor request, plus failed downstream devices even on the one good boot, which points to USB enumeration. The only good boot also had no KMD DP bring-up. |
| F7 | **High (diagnosis)** | Evidence, problem A | notes, traces | The root cause is unproven. Traces cannot tell "OS never tried" from "driver rejected". The tripwires are dead (always `0xDEAD`), values carry no boot stamp, the `DisplaySwitch` exit code proves nothing, and build38's premise is undocumented. |
| F8 | Med-High | Display | `render_miniport.c:217-218`; `dock.c:705-708,726-728,753` | `set_power(D0)` on the dock child can activate the dock, park the panel and publish without any VidPN commit. It also fails D0 for a disconnected child, which the docs say must not fail. |
| F9 | Med-High (latent) | Display | `dock.c:496-503,524-526,755-757,92-94,713-743`; `panel.c:337` | Once target 1 is active: the AlwaysConnected panel is reported disconnected while `QueryChildStatus` says connected; a link failure causes a 3 s hot-plug storm; gate and park waits happen inside the DDI; undock recovery also needs F1. |
| F10 | Medium (latent) | Power (1.0.0.25) | `switchbattery.c:1030-1037,894-899,461-478` | On a runtime attach, the Sink-time `SwBatConfigureSink` sets the input limit from the 5 V/0.5 A pre-RDO contract and suppresses the Ready-time policy. The charger then sits at about 7.5 W input at 15 V. |
| F11 | Medium | USB | `bm92_dock.h:125-127,164,249,253`; `switchbattery.c:850-852,856` | Unplug/replug cannot recover: the StopStep deadline hangs forever, Failed is sticky, `Begin` stays Busy while `DP_EN` is inherited, and `stop` is never used. This explains "not hot-pluggable"; the notes' "DockPhase=10 stale" contradicts the code. |
| F12 | Medium | Display | `render_miniport.c:192`; `panel_vidpn.c:48-49` | One source and a one-path limit mean Extend and Duplicate are impossible. CCD's default for a new monitor fails silently, so it stays internal-only. |
| F13 | Medium | Display/power | `dock.c:96-102,569-571`; `swbatt.c:1119-1129,1158-1185` | build37 forces `Flags=3`/`Lanes=2`, and the DP-up freshness check is dead. DP rail claim, PMIC preparation, LDO8, clocks and DPAUX come up on every boot, dock or not. This is the main confound for problem B. |
| F14 | Low-Med | Observability | `dock.c:542-595`; `switchbattery.c:850,857,1001-1017,1593`; `trace_compat.c:185-219` | Registry churn of ~70 writes/s from the KMD and ~12/s from switchbattery. Other issues: silent I2C-failure return, constant `DriverVersion=10`, no KMD build ID, no boot stamps. |

Recommended order of work is in §7. What to check on the next docked boot is in §5.

---

## 2. Display findings (KMD `tegragpurender`)

### F1: High. `set_timings_impl` rejects multi-path calls (internal→external cannot happen)

**Where**
- `panel_vidpn.c:500-502`: `args->PathCount > 1` returns `STATUS_INVALID_PARAMETER`.
- `:506`: only `pSetTimingPathInfo[0]` is processed.
- `:538-548`: `OutputFlags`, `TargetState` and `DiagnosticInfo` are filled only for path 0.
- ETW wrapper `:616-618`: logs only `path[0].VidPnTargetId` and `SetFlags`, not `PathCount`.

**What**
- Docs: `pSetTimingPathInfo` is "an array of pointers" with `PathCount` entries.
- Docs: `Active` clear means "the path should be deactivated **or remain inactive**", so inactive paths can appear in the call.
- Switching *internal-only → external-only* changes two targets: target 0 becomes inactive and target 1 becomes active. If dxgkrnl sends both in one call, which is the natural reading of the docs, the driver returns `0xC000000D` before `TgGpuDockSetTarget` runs.
- That matches the observed `DockSetTargetTarget=0`, `DockSetTargetExternal=0`, `DockSelected=0`, `DockLinkTrained=0` exactly. build38 does not touch this path.
- Docs: for `SetFlags`, "currently no flags are defined", so rejecting a non-zero `SetFlags` is harmless.

**Why it matters**
- This is the most likely concrete blocker for problem A on the Win+P / DisplaySwitch / SetDisplayConfig path.
- The reverse switch has the same 2-path shape: undock gives "target 1 gone, target 0 active". Once external works, recovery after undock depends on this too. Until the OS commits again, the panel shows the parked POST framebuffer (see F9.4).

**Minimal fix** (keep the existing single-path logic, add a loop around it):
```c
if (!adapter || !args || !args->pResultsFlags || (args->PathCount && !args->pSetTimingPathInfo))
    return STATUS_INVALID_PARAMETER;
/* 1) validate every path: known target, no SyncLock; count Active paths */
/*    single source => more than one Active path is STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY */
/* 2) deactivations first: TgGpuDockSetTarget(a, p->VidPnTargetId, 0, FALSE) */
/* 3) then the (at most one) activation, exactly as today (wire format, validate_commit, ...) */
/* 4) fill OutputFlags / TargetState (unique ConnectionChangeId) / DiagnosticInfo for EVERY path */
```

Deactivating target 0 first only disables Window A and the backlight (`panel.c:235-243`). The DC keeps running, so the later `TgGpuPanelPark` call in the activation path (`dock.c:732`) still latches.

Also trace `PathCount` and each `(target, Active)`. The cheapest way is to reuse the per-boot tripwire name `set_timings` (see F7).

**Validate**
1. Before the fix: run an ETW session for provider `{c27c1f9b-62e8-4e21-b29b-6bb2d585c6d0}` (display event id 4) while pressing Win+P → "Second screen only". A `TgGpuDisplaySetTimings` exit event with `Status=0xC000000D` confirms F1.
2. After the fix: expect `DockSetTargetTarget=1`, `DockSetTargetResult=0` and `DockSelected=1`.

---

### F2: High. build38 `recommend_functional` ignores `RequestReason` and changes the baseline even when undocked

**Where:** `panel_vidpn.c:424-432`. `patches/dock-kmd-build38.patch:261-264` shows that build37 returned `STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN` unconditionally.

**What**
- The reason enum lists only `UNINITIALIZED`, `HOTKEY`, `USERMODE` and `FIRMWARE`. **There is no hot-plug reason.**
- Docs: for `FIRMWARE`, the OS asks the driver "to describe a functional VidPn which reflects the display topology and timings which are currently set, as inherited from firmware during boot or resume from hibernation".
- On this platform the firmware hand-off is the internal DSI panel (POST framebuffer). build38 answers "dock target 1" whenever `TgGpuDockConnected()` is true, for example on resume from hibernation while docked. Otherwise it answers "internal target, nothing pinned".
- The code comment "HPD forces dxgkrnl to … call this DDI" (`:424-428`) is not supported by the documentation.
- `dock` and `mask` are read separately (`:430-432`). Between the reads the dock can drop: `dock=TRUE`, `mask=0` would then recommend target 1 with the *panel's* DSI timing.

**Why it matters**
- build38 replaces a known-good answer on every path: boot, resume, hotkey, docked or not.
- Its expected benefit for problem A is uncertain. Win+P, DisplaySwitch and persisted CCD configurations need not call this DDI at all.
- Worst case: a failed or odd mode set at boot or resume, which means a black screen. See F3 for why the returned VidPN is not valid anyway.

**Minimal fix:** keep build37 behaviour except where it can help.
```c
if (args->RequestReason != DXGK_RFVR_HOTKEY && args->RequestReason != DXGK_RFVR_USERMODE)
    return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN;     /* FIRMWARE/UNINITIALIZED: as build37 */
mask = TgGpuDockModes(adapter);                                  /* read once; dock := mask != 0 */
if (!mask) return STATUS_GRAPHICS_NO_RECOMMENDED_FUNCTIONAL_VIDPN; /* undocked: as build37 */
```

If build38 is staged but not yet loaded, the safer move is to ship **build37 + F1** first.

**Validate** (only if build38 is loaded; confirm with the hash, §5 step 1)
- Read `DockRecFvp`, `DockRecFvpReason`, `DockRecFvpDock`, `DockRecFvpTarget` and `DockRecFvpStatus`.
- The docs list the reasons in the order UNINITIALIZED, HOTKEY, USERMODE, FIRMWARE. The C enum order implies 0/1/2/3; the numeric values are inferred, not stated.
- If `DockRecFvp` is absent after a Win+P attempt, the DDI is not on the path, and F1/F12 are what matter.

---

### F3: High. The recommended VidPN is not "functional"

**Where:** `panel_vidpn.c:446-463` (helpers at `:163-243`).

**What**
- Docs: a VidPN is functional if "it has a topology that has at least one path" and "every source and target in the topology has a pinned mode".
- Docs (argument page): the function "must add a path … and must pin modes on the path's source and target".
- build38 never calls `pfnPinMode`. It assigns a source set with up to 4 modes (2 resolutions × 2 formats) and a target set with 2 modes, all unpinned.
- It creates and assigns the mode sets **before** the path exists (`:446-449` run before `:450-463`).
  - The docs for Create/AssignSourceModeSet do not forbid this order.
  - Reference implementations add the path first, and `..._SOURCE_NOT_IN_TOPOLOGY` / `..._TARGET_NOT_IN_TOPOLOGY` status codes exist.
  - Treat the order as a risk, not a proven failure.
- `Content`, `VidPnTargetColorBasis`, `VidPnTargetColorCoeffDynamicRanges` and `GammaRamp` keep their creation defaults.

**Resource handling (checked, OK)**
- `add_source`/`add_target` (`:200-209`, `:234-242`) match the documented rule. `Assign…ModeSet` releases the set itself except on the three argument-validation errors, where the caller releases it, which the code does.
- An `AddPath` failure releases the path info (`:464-465`).
- If the function fails after a set is assigned, that set belongs to the OS-owned VidPN. There is no leak.

**Minimal fix** (only in the HOTKEY/USERMODE + docked branch from F2):
1. Get the topology and create new path info. Fill the path as today, plus:
   - `Content = D3DKMDT_VPPC_GRAPHICS`
   - `VidPnTargetColorBasis = D3DKMDT_CB_SRGB`
   - `VidPnTargetColorCoeffDynamicRanges = {8,8,8,0}`
   - `GammaRamp.Type = D3DDDI_GAMMARAMP_DEFAULT`

   Then call `pfnAddPath`.
2. Create the source set with **one** mode: 1080p if `mask & 2`, else 720p, `A8R8G8B8`. Save `mode->Id` before `pfnAddMode`, call `pfnPinMode(set, id)`, then assign the set.
3. Do the same for the target set (same resolution).
4. Record the step number of any failure (e.g. `DockRecFvpStep`) as well as the status.

**Validate:** `DockRecFvpStatus=0`. Then ETW should show a SetTimings or Commit for target 1 following the recommendation.

---

### F8: Medium-High. `set_power` can drive the dock outside any VidPN commit

**Where**
- `render_miniport.c:217-218` routes any dock-child power request to `TgGpuDockSetTarget(a, uid, a->Dock.DesiredMode, state==PowerDeviceD0)`.
- `DesiredMode` is set only after a successful activation (`dock.c:753`) and is never cleared.
- build37 maps mode 0 to the lowest available mode (`dock.c:705-708`).
- D0 on a not-connected dock returns `STATUS_DEVICE_NOT_READY` (`dock.c:726-728`).

**What**
- Docs: `DxgkDdiSetPowerState` is called for child devices, and the OS "might call [it] on a child device … that is no longer connected"; the driver "must handle such situations without failing".
- A D0 request for the dock child while the OS topology is internal-only runs the full activation:
  1. `stop_video`
  2. `TgGpuPanelPark`: the panel shows the POST framebuffer, invisible, with the backlight off.
  3. Link training.
  4. `publish`: `Selected=TRUE`, and vblank moves to the dock head.
- After that, `notify()` hides the panel and reports the internal child disconnected.
- The OS still believes source 0 drives the panel, so the dock scans out a panel-shaped primary at dock timing (garbled image), with the panel dark.

**Why it matters**
- It changes display state behind dxgkrnl's back. That is the same class of behaviour that produced the build28/29 `VIDEO_SCHEDULER_INTERNAL_ERROR`.
- A bugcheck is less likely here because vblank keeps flowing from the dock head, but this is not proven safe.
- Failing a child power request is a documented contract violation.

**Minimal fix**
```c
if (a && TgGpuDockTarget(a, uid)) {
    BOOLEAN sel = InterlockedCompareExchange(&a->Dock.Selected, 0, 0) != 0;
    if (state != PowerDeviceD0) { if (sel) (VOID)TgGpuDockSetTarget(a, uid, a->Dock.DesiredMode, FALSE); return STATUS_SUCCESS; }
    if (sel && a->Dock.DesiredMode && TgGpuDockConnected(a)) (VOID)TgGpuDockSetTarget(a, uid, a->Dock.DesiredMode, TRUE);
    return STATUS_SUCCESS;          /* never activate an unselected dock from a power IRP; never fail it */
}
```

Also reset `DesiredMode` when the dock disconnects.

**Validate**
- `DockSetTargetMappedMode` is written only on the external + active + mode-0 path. Commit and SetTimings always pass a non-zero dock mode, so if this value appears in a boot where it was cleared beforehand, `set_power` activated the dock.
- Add a `DockSetPowerD0` counter.

---

### F9: Medium-High (latent; becomes live as soon as target 1 activates). Activation and teardown hazards

1. **Inconsistent child status.**
   - `notify()` reports the internal child disconnected (`dock.c:524-526`) after hiding the panel (`:496-503`). That child is declared `HpdAwarenessAlwaysConnected` (`panel.c:307`).
   - The IndicateChildStatus docs describe connect/disconnect only for `HpdAwarenessInterruptible`.
   - `query_child_status` always returns `Connected=TRUE` for the internal child (`panel.c:337`).
   - If dxgkrnl re-queries (resume, rescan), the panel comes back and CCD may commit target 0. That fails with `STATUS_DEVICE_NOT_READY` while `PanelHidden` is set (`dock.c:710-711`): a failed mode set and a possible black screen.
   - **Fix:** return `!PanelHidden` for the internal child at `panel.c:337`. Longer term, consider modelling "panel off when docked" as lid-closed, which CCD handles natively.
2. **Link-training failure turns into a hot-plug storm.**
   - The `failed:` path (`dock.c:755-757`) calls `cache_disconnected`, so the child is reported unplugged, and sets `FailedEpoch`.
   - `request()` bumps the epoch every 3 s while DP is up (`dock.c:92-94`, `30000000`×100 ns).
   - The cycle is: rediscover, connect, CCD re-applies the persisted "external only", training runs again and fails again. The monitor arrives and leaves, and the panel parks and restores, every ~3-4 s.
   - **Fix:** on training failure keep the child *connected* and fail only the mode set, so the OS reverts the topology. Add exponential backoff and a per-plug retry cap.
3. **Blocking work inside the DDI under `d->Gate`.**
   - `TgGpuDockSetTarget` holds the Gate (`dock.c:713`) across `TgGpuPanelPark` (up to 0.5 s, `panel.c:193`) and the link-training loop (`dock.c:739-743`).
   - In the other direction, if the dock thread holds the Gate in `open_port`/`discover` (AUX, and PMIC IOCTLs up to 1 s each), the DDI's `lock()` gives up after 1 s (`dispatch_wait.h`, `TG_GPU_WAIT_100NS`). SetTimings then fails with `STATUS_IO_TIMEOUT` (`0xC00000B5`).
   - **Validate:** look for `0xC00000B5` in the ETW display events.
4. **Undock recovery depends on F1.**
   - On undock, `notify()` restores Window A (`dock.c:456-487`), which shows the parked POST framebuffer, and reports the dock gone.
   - The OS must then activate target 0. If that arrives as a 2-path call, F1 rejects it and the panel keeps showing the stale POST framebuffer.

---

### F12: Medium. One source plus a one-path limit allows only "PC screen only" or "Second screen only"

**Where**
- `render_miniport.c:192`: `*sources=*children=1`; `children=2` once the dock starts (`:195-197`).
- `panel_vidpn.c:48-49`: a topology with more than one path returns `STATUS_GRAPHICS_INVALID_VIDPN_TOPOLOGY`.
  - `is_supported` turns that into `IsVidPnSupported=FALSE` (`:256-257`).
  - `enumerate_modes` returns it as an error (`:310-312`).

**What:** for a newly attached monitor, CCD picks Extend (needs 2 sources) or Duplicate (needs 1 source → 2 paths). Both are rejected, so CCD keeps the current internal-only topology. That alone explains "monitor Started, target 1 never used" on first dock, without any RecommendFunctionalVidPn involvement.

**Fix:** document that "Second screen only" is the only possible docked mode. It works only once F1 is fixed. Optionally, have `enumerate_modes` return success with no changes for multi-path VidPNs (cosmetic).

**Validate:** in Win+P, Duplicate and Extend do nothing. "Second screen only" produces SetTimings ETW events.

---

### F13: Medium. build37's forced `Flags=3`: DP rail, PMIC, clocks and AUX come up on every boot

**Where**
- `dock.c:96-102`: the 7 s freshness check on `up` (`:96`) is dead, and `Flags=3`/`Lanes=2` are hard-coded.
- `poll_port` therefore calls `open_port` (`dock.c:569-571`) on every boot.
- In `swbatt.c`, the rail claim and `DP_ENABLE` (`:1158-1185`) call `DpPrepareSupplies` (`:1119-1129`).
  - On this UEFI (per the comment at `:1116-1118`), that writes MAX77620 SD3 (`0x19`=0x60), register `0x14` bit4, GPIO3 (`0x39`) and AME (`0x40` bit3) when they are not already in the expected state.
  - `DP_ENABLE` then turns on LDO8 (`0x4E`/`0x33`).

**Why it matters**
- DP rails, PMIC changes, clocks and DPAUX come up with no dock attached, which costs power and adds side effects.
- The KMD's DP bring-up runs independently of switchbattery's alt-mode state.
- This is the main confound for problem B. The only boot where the dock hub enumerated used KMD build26, which never reached `open_port` (`notes/dock-display-findings.md:180`). Every later boot ran this bring-up.

**Fix:** gate `open_port` on a fresh `up` (the dead check), or on switchbattery reporting `configured`. Handle the callback-registration race by re-polling, not by forcing the flags.

**Validate:** the A/B boot in §5 step 6.

---

### Display: other checks

**Checked and consistent**
- `is_supported`, `enumerate_modes` and `validate_commit` (`panel_vidpn.c:245-405`):
  - External paths are limited to identity scaling and rotation.
  - When both source and target are pinned, they must match.
  - At commit, external paths require both modes pinned (`:398`).
  - The mode mask is intersected with `TgGpuDockModes`.
- The dock timings are CEA-correct: 1650×750 and 2200×1125 at exactly 60 Hz (`t210_dp_video.c`, `dock_modes.c`).
- vblank is handed over to the dock head when it publishes (`dock.c:686-689`) and back on `select_panel` (`:691-697`).

**Minor issues**
- `DockSetTarget*` values are written at function entry and are last-writer-wins (`dock.c:700-704`). A later call for target 0 hides an earlier call for target 1.
- `DesiredMode` is never reset (`dock.c:753`). This matters only through F8.

---

## 3. USB / PD findings (switchbattery 1.0.0.25, `bm92_dock.h`)

**Phase values** (`bm92_dock.h:14-19`): 0 Idle, 1 Contract, 2 PowerReady, 3 Swap, 4 Vdm, 5 Accept, 6 EnterDp, 7 ConfigureDp, 8 HubDelay, 9 HubRetry, **10 Ready**, **11 Failed**, 12 Abort, **13 ExitDp**.

**Units:** `Now = KeQueryInterruptTime()/10000` is in ms (`switchbattery.c:855`), and `deadline` / `not_before` are in ms throughout. The poll runs every 500 ms (`USBC_POLL_MS`).

### F4: High. The HubOn resend reopens a failure window in a state that used to be quiet

**Where**
- `switchbattery.c:864-877`
- `bm92_dock.h`: `:232-240` (Hub reply), `:243` (protocol fail), `:259-261` (deadline/alert checks), `:44` (`SwDockFail`), `:253` (Failed is sticky)

**What**
- In Ready, `SwDockTick` checks only INSERT, faults, data role and side, and then returns (`:250-258`).
- Every ~6.5 s (10 Ready polls plus about 3 polls of exchange), the resend sends the machine back through HubDelay → Vdm → Accept → Reply. That re-exposes these failure modes:
  - **(a) Shared `retries` that is never reset.** Only the `memset` in `SwDockBegin`/`SwDockStopped` clears it. The 11th "busy" Hub reply of the whole session fails the machine (`:235`). If the dock answers busy to a HubOn for an already-enabled hub (unknown), that takes only a few cycles.
  - **(b) Any incoming VDM in the window is parsed as the Hub reply.** If the BM92T reports a DP Attention/HPD change as a received VDM (ALERT bit 11) during the window, it fails `SwDockNintendoReply(v,8,0x20)`, which leads to `SwDockFail(Protocol)`. TV power, standby and input switching all toggle HPD.
  - **(c) Deadline and alert checks apply again.** A stale `alerts&4` combined with `status&0x70`, or a reply later than 5 s, also fails (`:259-261`).

**Consequence chain**
1. `SwDockFail` clears `configured`.
2. That triggers `SwBatDpSetUp(FALSE)` (`switchbattery.c:891-892`).
3. The KMD's `dp_callback` increments `DpEpoch` (`dock.c:274`).
4. `poll_port` sees the epoch mismatch and runs `cache_disconnected` + `retire` (`dock.c:559-560`).
5. The dock monitor is removed and re-added, and any active external output drops.
6. switchbattery then stays Failed (`:253`) until a physical unplug. With `DpUp=0`, the KMD's 3 s link-retry also stops (`dock.c:92`).

The notes' statement that the resend has "no side effects" (`notes/dock-usb-findings.md:116`) is incorrect.

**Minimal fix** (if the resend is kept at all; see F6 for why it probably targets the wrong layer)
- Gate it with a registry value, **default off**.
- Reset `retries=0` before each resend.
- Skip it when `old_hub`.
- Cap it at a few resends per plug.
- Trigger it on an HPD rising edge in `dp_status`, not on a timer.
- Treat any failure during a resend as "return to Ready and keep `configured`", not `SwDockFail`.

**Validate**
- Docked, for at least 2 minutes:
  - `DockHubResend` should increase by about 1 every 6.5 s.
  - `DockPhase` should be 10 between resends and never 11.
  - `DockProtocolStatus` should stay 0 (−2 = Protocol, −3 = Timeout).
- Then toggle TV power a few times and check again.

### F5: High (safety). The resend may reset the dock hub every ~6.5 s

**What**
- Nothing in the repo establishes that HubOn (Nintendo VDM `0x20`) is idempotent for a hub that is already on.
- If the dock firmware power-cycles or resets the hub on each HubOn, every device behind the dock (storage, LAN, HID) re-enumerates every ~6.5 s:
  - Writes in flight to dock storage are lost or corrupted.
  - The LAN link flaps.
  - This can itself *produce* the Problem 43 symptoms under investigation.

**Fix:** as F4. Keep the resend off by default until one manual resend has been shown to be harmless.

**Validate**
- Do **not** write to dock-attached storage until this test is done. Use a USB keyboard on the dock as the probe.
- Compare Kernel-PnP Configuration events (400/410/420/430), or a USB ETW trace for `VID_057E&PID_200C` and its children, against `DockHubResend` increments.
- Watch whether keystrokes drop every ~6.5 s.

### F10: Medium (latent; runtime-attach path). Sink-time `SwBatConfigureSink` freezes the charger input limit

**Where**
- `switchbattery.c:1030-1037` sets `DockInputDone=TRUE` when the Sink-time call succeeds.
- The Ready-time policy at `:894-899` is then skipped.
- `:461-478` caps the limit at the *current* contract's mA.

**What**
- The Nintendo dock's first PDO is 5 V/500 mA (`bm92_dock.h:96`).
- On a runtime attach (Idle→Sink), the contract seen is that 5 V/0.5 A, or none within 5 s. Either way `LimitMa=500`.
- The dock state machine later negotiates 15 V / 2.6 A, but the Ready-time call is skipped. The BQ24193 stays at a **500 mA input limit at 15 V (about 7.5 W)**.
- The boot-docked path is not affected: `SwBatUsbcStart` sets `DockInputDone=FALSE` (`:1120-1122`).
- The call also blocks the poll for up to about 7 s under `Dev->Lock` (10×500 ms contract wait plus 20×100 ms DR-swap wait), and issues a `DR_SWAP` outside the state machine.
- The notes' claim that upstream "sets 3000 mA at Sink" (`notes/dock-usb-findings.md:12,55`) cannot be verified: the cited file is not in the repo. It is also not what the local function does with a 5 V contract.

**Why it matters:** the battery drains while docked under GPU load, with a brownout risk when the battery is low. This becomes live once hot-plug works (F11) or after any transient INSERT drop of 2 or more polls.

**Fix:** at Sink, keep `DockInputDone=FALSE` so the policy is re-applied at Ready, after PS_RDY. Alternatively, re-run the policy on the PowerReady→Identity transition, using `d->input_ma` (computed in `SwDockSelectPdo`, `bm92_dock.h:116`, currently unused).

**Validate:** after a runtime attach, check `UsbcContractMv/Ma`, `UsbcInputLimitMa` and `DockInputPolicyStatus`, and confirm the battery current is positive under load.

### F11: Medium. Unplug/replug cannot recover; this is the code-level reason for "not hot-pluggable"

**Where:** `bm92_dock.h:164`, `:249`, `:253`, `:125-127`; `switchbattery.c:850-852`, `:856`.

**What**
- **StopStep can hang forever.** On unplug with `dp_owned`, it sends ExitDp (`0x3b3b`). If CMD_DONE never arrives, or `DP_EN` stays set (`:173`), then once the deadline passes `return SwDockTimeout; /* keep the owner for retry */` runs on every poll. Nothing retries, and nothing resets the deadline. Because `stopping` sends every later tick to StopStep (`:249`), a re-insert never restarts the machine.
- **Failed is sticky while inserted** (`:253`).
- **`SwDockBegin` can stay Busy forever.** It returns Busy for as long as the BM92T reports `DP_EN` (`:127`), which happens after a driver restart or update while docked. It writes no trace because the phase never changes.
- **`stop` is never asserted.** `switchbattery.c:856` always passes `FALSE`, so unload and D0Exit leave the BM92T in DP mode, which then triggers the Busy case above.
- **"DockPhase=10 stale after re-plug" (`notes/dock-status-20261217.md:37`) contradicts the code.** An unplug the poll sees writes 13 and then 0. One it misses writes 11, because the data role is not DFP after re-attach (`:256`). An unchanged 10 means the tick was not running: either the I2C reads failed and `SwBatDockPoll` returned silently (`:850-852`), or the values came from an earlier boot.

**Fix**
- In StopStep, when `now>=deadline`:
  - not inserted: call `SwDockStopped()`;
  - inserted: send Abort/ExitDp once more, then force `SwDockStopped()`.
- In Failed: wait 5 s, then call `SwDockStopped()` and restart with Begin.
- Add a per-poll heartbeat counter and an I2C error counter.

**Validate:** unplug, wait 5 s, then re-plug. Expect `DockPhase` to go 13 → 0 → 1 … 10 while the heartbeat counter keeps increasing.

### USB: other checks

- **`old_hub`**: `hub_ready=!old_hub` (`:240`). `DockOldHub=1` would mean the dock needs a USB device-role connection this host-only setup cannot provide; in that case the resend is pointless.
- **HubRetry timing**: 250 ms between retries, 10 retries, 5 s deadline. This matches the protocol notes in `docs/底座DP_技术参考.md`.
- **`not_before=Now+100`** (`switchbattery.c:870`) is shorter than the 500 ms poll, so it has no effect.
- **`dp_status`** is not refreshed during the resend phases. This is harmless today because the KMD ignores it (F13).
- **Function-static `HubResendPolls`/`HubResends`** (`:865`) are per driver image, not per device or per plug. That is acceptable with one device, but the counter does not identify plugs.
- **The `DpAlt` registry value** gates only the old Host-path `SwBatDpAltCheck`. The dock path has no kill switch.
- **Aula is forced to 2 lanes / pin D** (`bm92_dock.h:42`; upstream uses 4). This matches the KMD's `Lanes=2` and leaves the USB3 lanes available. It is not a defect.

---

## 4. Evidence review

### F6: High. Problem B is misdiagnosed

**Claim under review:** "HubOn sent once before Ready; after DP unplug the hub never returns" (`notes/dock-usb-findings.md:10,68`; implemented as the 1.0.0.25 resend).

1. **Something is attaching electrically.**
   - `USB\VID_0000&PID_0002\4&355858d2&0&5` is listed as "Unknown USB Device (Device Descriptor Request Failed)", Problem 43 (`notes/dock-status-20261217.md:192`).
   - The `4&…&5` instance places it on root-hub port 5. The hub's own children are one level deeper (`5&…&1/3/4`, `:193`).
   - With Tegra210's xHCI port map (ports 1-4 SuperSpeed, 5-8 USB2 UTMI pads 0-3, 9 HSIC; from the Linux `xhci-tegra` T210 data, not from this repo), port 5 is UTMI pad 0, most likely the USB-C port's USB2 pair.
   - So when docked, a device (most plausibly the dock hub's USB2 upstream port) is powered and attaching, but fails the first descriptor read. A hub that is "off" because HubOn was never sent would not attach at all.
2. **Downstream devices failed even on the one good boot.** At 20:13, with the hub Started, "U盘未进 DiskDrive, VID_0000 Problem 43 已存在" (`notes/dock-usb-findings.md:27`). That pattern fits signal integrity, PHY/pad configuration or port power better than "hub not enabled". The notes treat Problem 43 as secondary (`:13`), which is backwards.
3. **The "DP unplug killed the hub" link is weak.**
   - It rests on one observation, two status queries about 1.5 min apart.
   - The script timestamps are query or tool times, not device-event times, and two of the scripts print no timestamps at all (see the table below).
4. **There is a major confound.**
   - The only enumeration happened with KMD build26 + switchbattery 1.0.0.19, when the KMD did not run `open_port`: no `DpPrepareSupplies` PMIC writes, no LDO8, no DP clocks or DPAUX (`notes/dock-display-findings.md:180`).
   - Every later boot ran that bring-up (F13).
5. **`DockHubReady=1` proves less than assumed.**
   - It only shows that the dock acknowledged HubOn without the busy bit, at some point, possibly on an earlier boot (F7).
   - It says nothing about USB enumeration.

**Recommendation**
- Stop iterating on HubOn timing.
- Run the A/B in §5 step 6.
- Capture USB ETW (USBXHCI, UCX, USBHUB3) during a docked boot.
- Check UEFI `XusbPrepare` for UTMI pad calibration (fuse-based HS current and termination), port-0 role/VBUS-ID override, and port power (`notes/dock-status-20261217.md:212` says UEFI sets up UTMI pads).
- Note that the 1.0.0.25 resend may now *add* hub resets to the picture (F5).

### F7: High. Problem A's root cause is unproven, and the instrumentation cannot prove it

- **Reject paths leave no trace.**
  - `DockSetTarget*` values are written only inside `TgGpuDockSetTarget` and are last-writer-wins.
  - Every reject path before it is silent: `set_timings_impl` (`panel_vidpn.c:500-529`), `validate_commit`, `is_supported`, `enumerate_modes`.
  - So `DockSetTargetTarget=0` cannot separate "OS never tried target 1" from "driver rejected it" (F1).
- **Dead tripwires.**
  - `TgGpuResetTripwires` (`trace_compat.c:185-204`) stamps `IsSupVidPn`, `IsSupVidPnResult`, `EnumCofunc`, `set_timings`, `commit_vidpn`, `QChildStatus`, `RecModes` and others to `0xDEAD` at every start.
  - **No code in `src/` writes them any more.** They always read `0xDEAD`, which looks like "DDI never called".
  - `docs/Code43真因_20261130.md:18-40` used exactly these values as evidence.
- **Stale values and no build identity.**
  - switchbattery writes phase values only when they change, never clears them at start, and reports a constant `DriverVersion=10` (`switchbattery.c:1593`), which does not identify 1.0.0.25.
  - The KMD records no build ID.
  - `DockLastStatus=0xC0000185` is written only on failure (`dock.c:595`).
  - The notes acknowledge stale values (`notes/dock-status-20261217.md:37,314`), but their conclusions still rely on them.
- **Attempts that prove nothing.**
  - `DisplaySwitch` returning `LastTaskResult=0` only means the process exited.
  - `267009` = `0x41301` = `SCHED_S_TASK_RUNNING`: the SetDisplayConfig task was still running, which is not by itself a hang inside SetDisplayConfig. A stack dump of that process, or the ETW display events, would show whether it is blocked in a DDI (F9.3).
- **build38's premise is undocumented.** The premise is that HPD makes dxgkrnl call `RecommendFunctionalVidPn` and that `NO_RECOMMENDED` keeps target 1 out. The reason enum has no hot-plug value, and the stdvga comment cited for it is anecdotal. F1 and F12 explain the observations without this DDI.

**Minimal fix (observability only, low risk)**
- Give the per-boot tripwire names real writers:
  - `IsSupVidPn` = status
  - `IsSupVidPnResult` = `(target<<8)|supported`
  - `EnumCofunc` = status
  - `set_timings` = `(PathCount<<24)|(path0.target<<8)|activeMask`, plus a status value
- Add `KmdBuild` and `SwBatBuild` values.
- Add a per-boot `BootId` next to every trace group in both drivers.

### Other notes claims

| Claim (source) | Verdict |
|---|---|
| "Generic Monitor Started ≠ target in topology" (display notes) | **Supported.** |
| `DockLastStatus` is stale (status doc) | **Supported** (`dock.c:595`). |
| Never switch the panel inside `open_port`/`d->Gate` (build28/29 0x119) | **Supported** as a caution. F8 brings back a similar risk through `set_power`. |
| RequestReason values HOTKEY/USERMODE/FIRMWARE (`notes/dock-display-findings.md:46`, "HPD/热插拔请求") | **The enum values are correct** (plus UNINITIALIZED). **The interpretation is wrong:** none of them is a hot-plug reason, and FIRMWARE means "describe the inherited state" (F2). |
| "DockDpEnable = BQ OTG / LDO8 成功" (`notes/dock-status-20261217.md:64`) | **Incorrect.** `DP_ENABLE` writes only MAX77620 `FPS_LDO8`/`LDO8` (`swbatt.c:1172-1185`); there is no BQ OTG. The relevant side effect is `DpPrepareSupplies` (F13). |
| "upstream/main has no dock code; the dock KMD is entirely local" (status doc `:155`; display notes `:66`) | **Contradicted** by `DRIVER_SOURCES.md:29` and `reports/dock-merge-status-20261217.md:32,55`: the exclusive dock target came from upstream WIP `770e4a9c`. |
| Local `bm92_dock.h` differs from WinX `11f0045` only in lanes; the upstream Sink path calls `SwBatConfigureSink` (status doc `:202`; USB notes `:55`) | **Unverifiable here.** The cited upstream copies are not in the repo. |
| "Resend has no side effects" (USB notes `:116`) | **Incorrect** (F4, F5). |
| "HubOn once → hub never returns after DP unplug" (USB notes `:10,68`) | **Not supported** (F6). |
| "Dock not hot-pluggable; DockPhase=10 stale after re-plug" | **The symptom is real, but the stated mechanism contradicts the code** (F11). |
| Timeline scripts | **Buggy.** `hub-timeline.py:27-30` and `version19-20.py:27-30` reuse `t` (the loop string) as the timestamp, so every row prints `?`. `hub-events.py:26` prints tool-result recording time, not device-event time. All of it is second-hand session-log text. |

---

## 5. What to verify first on the next docked boot (in order)

**Prerequisites:** AC power and HDMI connected; cold boot already in the dock; no hot-plug. Do not write to dock-attached storage until step 4 is done.

0. **Remove stale values before the boot.**
   - Export both `Parameters` keys: `HKLM\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters` and switchbattery's service `Parameters` key.
   - Then delete only the trace names this report relies on: `Dock*`, `Usbc*`, `DockRecFvp*`, `DockSetTarget*`, `DockLastStatus`, `DockHubResend`, `DockOldHub`, `DockInputPolicyStatus`.
   - Do not delete configuration values such as `DpAlt`.
   - Every value read afterwards then belongs to this boot.
1. **Confirm what is actually loaded.**
   - Hash the image the service really loads (`Win32_SystemDriver.PathName`) and check `PendingFileRenameOperations`. The KMD loads early (see `STATUS.md`).
   - Expect KMD `BF6CC706` (build38) or `E70078AB` (build37), and switchbattery `BEF94C40`. `DriverVersion=10` says nothing.
   - The only runtime proof that 1.0.0.25 is running is an increasing `DockHubResend`.
2. **State machine stability, over at least 2 minutes.**
   - `DockPhase` should be 10 between resends, `DockProtocolStatus` 0 and `DockOldHub` 0.
   - `DockHubResend` should step up about every 6.5 s.
   - Any `DockPhase=11` is F4.
3. **Power.**
   - Read `UsbcContractMv/Ma`, `UsbcInputLimitMa` and `DockInputPolicyStatus`.
   - Watch the battery charge trend under GPU load. A discharge while on a 15 V contract points to F10 or a policy gap.
4. **USB.**
   - Kernel-PnP Configuration events, or `pnputil /enum-devices /connected` polled every second for 60 s: do arrivals and removals line up with `DockHubResend` steps (F5)?
   - For the Problem 43 device, record the problem text, `LocationInformation` (expect `Port_#0005.Hub_#0001`), and whether any SuperSpeed root port shows a device.
5. **Display.**
   - Start an ETW session for `{c27c1f9b-62e8-4e21-b29b-6bb2d585c6d0}`. For example: `logman start tgdisp -p "{c27c1f9b-62e8-4e21-b29b-6bb2d585c6d0}" 0xffffffffffffffff 0xff -o tgdisp.etl -ets`.
   - Press Win+P → "Second screen only", then `logman stop tgdisp -ets`.
   - In the event id 4 exits, read Operation, Status and PathId:

     | Status | Meaning |
     |---|---|
     | `0xC000000D` | F1 |
     | `0xC00000B5` | F9.3 |
     | `0xC01E…` | VidPN validation errors |
     | no SetTimings at all | F12 |

   - Then read `DockRecFvp*` (F2/F3) and `DockSetTargetMappedMode` (F8).
6. **USB A/B: two boots, same switchbattery.**
   - (a) A KMD with the dock path disabled (build26-like, no `open_port`).
   - (b) The current KMD.
   - If the hub enumerates only in (a), the KMD's DP rail, PMIC and clock bring-up is implicated (F13/F6). If it fails in both, look at the XUSB UTMI pad and port configuration.
7. **Only after steps 1-6, test hot-plug.** Unplug, wait 5 s, re-plug. Expect `DockPhase` 13 → 0 → … → 10. Anything else is F11.

---

## 6. Risks

| Risk | Trigger | Ref | Mitigation |
|---|---|---|---|
| **Black screen at boot or resume** | build38 answers a FIRMWARE-reason or undocked call with a wrong or non-functional VidPN | F2, F3 | Gate by reason, or ship build37 + F1. Keep the build37 binary available for an offline swap. |
| **Black or stale screen while docked** | External selected and panel hidden, but the sink shows nothing; or the revert after undock is rejected by F1 | F1, F9 | Recovery is to undock (`dock.c:456-487`), which works only once F1 is fixed for the reverse direction. |
| **BSOD (0x119 class)** | Panel scan-out changed while dxgkrnl still presents to it: `set_power` D0 activation, or inconsistent child status | F8, F9.1 | Fix F8/F9.1 before enabling target 1. Never toggle the panel outside an OS commit except on the existing `Selected`-guarded `notify()` path. |
| **Hot-plug storm and panel flicker** | Link training fails, then the 3 s retry | F9.2 | Keep the child connected; add backoff. |
| **Data loss on dock storage, LAN flaps** | HubOn every ~6.5 s resets the hub (if not idempotent) | F5 | Resend off by default. No dock-storage writes until verified. |
| **DP drop; switchbattery stuck Failed** | Busy, HPD or alert during the resend window | F4 | Reset `retries`; on a resend failure return to Ready. |
| **Battery drain or brownout while docked** | Runtime attach leaves a 500 mA limit at 15 V | F10 | Re-apply the input policy after PS_RDY. |
| **SD wear and CPU overhead** | About 17-18 `RtlWriteRegistryValue` calls per 250 ms in `poll_port` (`dock.c:542-588`) plus about 6 per 500 ms in switchbattery (`switchbattery.c:1001-1017,857`). Changing values dirty the SYSTEM hive. Not shown to cause the "System 93-132 %" observation. | F14 | Write only on change; send the rest to the ring buffer or ETW. |

---

## 7. Suggested order of change (smallest, safest first)

1. **KMD: F1.** Accept multi-path SetTimings and trace `PathCount`. This is the smallest change with the best chance of unblocking problem A through Win+P.
2. **KMD: F2/F3.** Either limit build38 to HOTKEY/USERMODE + docked + pinned modes, or keep build37's `NO_RECOMMENDED` until F1 is validated.
3. **KMD: F8 and F9.1.** Make `set_power` safe and keep `QueryChildStatus` consistent with `notify()`. Do this before relying on an external-only topology. Then F9.2: keep the child connected on link failure and add backoff.
4. **switchbattery:**
   - F4/F5: resend off by default, reset `retries`, never `Fail` from a resend.
   - F10: `DockInputDone=FALSE` at Sink.
   - F11: StopStep/Failed recovery and a heartbeat.
5. **Both drivers: observability (F7/F14).** Real tripwire writers, build IDs and BootId, I2C error counters, change-only registry writes.
6. **Then** run the USB A/B (§5 step 6) before any further HubOn work.

---

## 8. Summary

- **The likely real blocker for problem A is in KMD code that build38 does not touch.** `set_timings_impl` rejects every multi-path SetTimings call (`panel_vidpn.c:500-502`) before any trace, and switching internal→external changes two paths. Fix F1 first and confirm with the driver's own ETW display event.
- **build38 is unsafe as written.** It ignores `RequestReason` (FIRMWARE means "describe the inherited state"), changes the verified build37 behaviour even when undocked, and returns an unpinned VidPN, which is not "functional" by Microsoft's definition. Gate it to HOTKEY/USERMODE + docked + pinned modes, or don't ship it.
- **F12 alone explains first-dock behaviour.** With one source and a one-path limit, Extend and Duplicate are impossible, so CCD's default for a new monitor silently stays internal-only. "Second screen only" is the only docked mode, and it needs F1.
- **`set_power(D0)` on the dock child can activate the dock and park the panel without any OS commit**, and it fails D0 for an unplugged child. Fix this (F8), and the `QueryChildStatus`/`notify` mismatch (F9), before target 1 goes live.
- **Problem B is very likely misdiagnosed.** The evidence shows a device attaching on root port 5 and failing its descriptor request, plus failed downstream devices even on the one good boot. That points to USB enumeration (PHY, pads, power, or interference from the KMD's DP bring-up), not a missing HubOn. The only good boot never ran the KMD's DP rail and PMIC bring-up.
- **The 1.0.0.25 HubOn resend is risky.** It never resets `retries`, can misparse HPD VDMs, and can drop DP and leave the dock machine Failed. If HubOn is not idempotent, it may reset the hub every ~6.5 s, which means data loss on dock storage. Default it off and do not write to dock storage until checked.
- **1.0.0.25's Sink-time `SwBatConfigureSink` can pin the charger at 500 mA on 15 V** (about 7.5 W) on a runtime attach. Re-apply the policy after the 15 V contract.
- **Unplug/replug cannot recover in the switchbattery state machine** (StopStep deadline hangs, Failed and Busy are sticky, `stop` is never used). That is the code-level reason the dock is not hot-pluggable; the notes' "DockPhase=10 stale" contradicts the code.
- **The evidence base is weak.** Values are last-writer-wins, carry no boot stamps and are never cleared. The tripwires always read `0xDEAD`, `DriverVersion` is constant, and the timeline scripts print no timestamps. Several notes claims are wrong: "BQ OTG", "no upstream dock code", "resend has no side effects".
- **Next docked boot:** clear the stale values, confirm the loaded hashes, then watch `DockPhase`, `DockHubResend`, the input limit, PnP arrivals and ETW SetTimings status during Win+P → "Second screen only". Then run the KMD-dock-path-off USB A/B.
