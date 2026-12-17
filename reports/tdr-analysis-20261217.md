# GPU TDR / VIDEO_TDR_FAILURE notes — 2026-12-17

## Evidence collected on the card (before it was removed)

- v221: earlier 0x133 (DPC watchdog) at ~1:22 and 0x116 at ~1:27 / ~1:35.
  One old stack showed `KeAcquireInStackQueuedSpinLockAtDpcLevel` →
  `VidSchiProcessDpcDmaPacket` → ... → `tegragpurender3+0x1c740`.
- v224: display event 4101 TDR at 1:36:21, no BSOD, stuck Windows logo.
- v225: boot passed logo, black screen, then `VIDEO_TDR_FAILURE (0x116)`
  at 02:31:50, uptime 1:40. Dump `121126-28671-01.dmp`, bucket
  `0x116_IMAGE_tegragpurender_v225.sys`; args P1 `ffffbb041dfe3050`,
  P2 `fffff801323b5584`, P3 0, P4 `0xd`.
  - P2 maps to `collect_debug_info` in `adapter_reset.c` (TDR owner tag,
    not the hang point).
  - The minidump stack is only the TDR recovery thread
    (`TdrBugcheckOnTimeout`/`VidSchiReportHwHang`); the hung thread is not
    in the triage dump. Watchdog live dumps 0x117 were separate.
- v226 (baseline `505f983`): adds the DispatchGate release/reacquire around
  `TgGpuSignalContextWork` in `work_queue.c` (see below). This is the main
  candidate fix for the lock-inversion / DPC-stall class of TDR. **It has not
  been tested on hardware; the card was removed before a v226 TDR run.**
- TDR crash settings were set to kernel dump
  (`HKLM\SYSTEM\ControlSet001\Control\CrashControl\CrashDumpEnabled=2`,
  AutoReboot=1, MinidumpsCount=5); a future full dump should capture the
  other CPUs/threads, unlike the minidump.

## v226 change in `work_queue.c`

Before:
```
TgGpuSignalContextWork(...);   // dxgkrnl completion callback while holding
                               // q->DispatchGate
```
After:
```
(VOID)KeReleaseMutex(&q->DispatchGate, FALSE);
status = TgGpuSignalContextWork(...);
(VOID)KeWaitForSingleObject(&q->DispatchGate, ..., NULL);
```
Rationale: `dxgkrnl`'s completion path can enter a DPC that needs the same
gate; the scheduler/callback path can deadlock or starve the DPC. Releasing
the gate around the callback avoids holding it across a dxgkrnl lock.
`Servicing` stays TRUE so no other worker can dequeue; new submissions can
enqueue behind it.

## Current status / risks

- v226 is the best available fix hypothesis; no card test yet.
- The dock WIP (KMD build `kmd-dock-20`, commit `78fb416`) includes v226's
  DispatchGate release around the completion callback. Round-2/3 review
  caught a DIRQL `KeAcquireSpinLock` in an experimental timer fallback; that
  timer fallback and its lock were **removed** entirely. `TgGpuDockInterrupt`
  is lock-free and runs only from the display ISR; dock VBlank requires the
  UEFI DSDT v4 4th interrupt (GSI 106), which is compiled (bl33-v4.bin) but
  not flashed.
- `TgGpuDockStop()` still waits up to 10 s for the dock thread (P2-13: a dock
  teardown failure can add a TDR failure surface).
- TDR can also be caused by the dock ISR path itself; test first with the
  dock absent, then dock inserted, and only then with DSDT v4 flashed.
- Known previous mitigations kept: v222 panel VSync notifications suppressed
  in panel mode; v226 gate release around completion; dispatch gate 50 ms
  submit timeout/recovery.

## Next test plan when card returns

1. Install the v227 KMD alone (old swbatt / old switchbattery) and boot
   without the dock; verify no 0x116 for at least several hours; collect the
   start-step / `!analyze` data.
2. If TDR reproduces, use the kernel dump and `!analyze -v`, `!stacks 2`,
   `!locks`, and inspect dxgkrnl worker threads; map `P2` to the driver and
   disassemble the actual hang stack.
3. Then install the new `swbatt_f.sys` + SwitchBattery + SwitchAudio and
   test dock hotplug. If a TDR appears only with the dock, check the dock
   ISR path, `TgGpuDockStop` timeout, and the provider DP-rail path.
4. UEFI `Dsdt.v4` (4th interrupt 106) must be tested only after the old-UEFI
   path is stable; keep the old BL33 for rollback. With the timer removed,
   old 3-interrupt UEFI cannot complete dock Present/VSync.

No further TDR code changes are made in this unattended run pending hardware
evidence; the v226 fix is already included in the v227 KMD.
