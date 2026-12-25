# Persistent dock display watcher.
# Runs in the active console session (launch1.ps1 from the OsEnumAutoDock task).
#
# The old version was a one-shot login script: it waited up to 120 s for the
# dock, applied the external-only CCD config, and exited. This version stays
# resident:
#   - plug / cold boot docked: wait for the dock to be online (DpUp plus HPD
#     or KMD's online/connected fallback), then apply the verified Variant 3
#     1920x1080 external-only config and hold it. The fallback matters when
#     the monitor is asleep and HPD is low: applying the external target makes
#     the GPU drive DP, which can wake the monitor without a power cycle.
#   - unplug: after a short debounce, remove keep and revert to the saved
#     internal config (or SDC_TOPOLOGY_INTERNAL);
#   - manual switch to the internal display while docked: stop auto-switching
#     for the rest of that dock session; re-arm only on the next HPD edge.
# KMD state is read-only here; all display changes still go through
# osenum.ps1 (user-mode CCD), never through the KMD dock state machine.
$ErrorActionPreference = 'Continue'
$dir = 'C:\Users\Public\osenum'
$log = Join-Path $dir 'auto_dock.log'
$kmd = 'HKLM:\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters'
$save = Join-Path $dir 'active-before-apply.bin'
$keep = Join-Path $dir 'keep'
$ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'

# Debounce/tuning. Kept simple so the state machine is easy to reason about.
$ReadyDebounce = 0.25    # seconds dock-online must stay stable before apply
$LostDebounce = 1.5      # seconds HPD/DpUp may stay down before revert
$UserSwitchDebounce = 5  # seconds Selected=0 while docked = manual switch
$LinkRetryDebounce = 1.0 # seconds selected=0 with untrained link before re-apply
$StableExternalSeconds = 10 # external must have been selected this long before selected=0 counts as manual
$MaxApplyAttempts = 4    # failed applies while ready before waiting for next edge
$PollMs = 150
$HeartbeatSeconds = 300

function L([string]$m) {
    try {
        Add-Content -Path $log -Value ("{0} {1}" -f (Get-Date -Format o), $m) -Encoding UTF8 -ErrorAction SilentlyContinue
    } catch { }
}

# Keep the log bounded; rotate at start only (the watcher restarts at logon).
if ((Test-Path $log) -and ((Get-Item $log).Length -gt 2MB)) {
    Move-Item -Path $log -Destination ($log + '.1') -Force -ErrorAction SilentlyContinue
}

function Invoke-Apply {
    # Run osenum.ps1 apply in this console session. osenum removes keep at the
    # start, saves active-before-apply.bin, submits CCD, waits for keep, then
    # exits. Create keep only after the save file timestamp changes, so we do
    # not create it too early and race osenum's Remove-Item.
    $before = $null
    if (Test-Path $save) { $before = (Get-Item $save).LastWriteTimeUtc }
    Remove-Item $keep -Force -ErrorAction SilentlyContinue

    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $dir 'osenum.ps1'),
                 '-Mode', 'apply', '-Variant', '3', '-Width', '1920', '-KeepSeconds', '60', '-Fast')
    $p = Start-Process -FilePath $ps -ArgumentList $argList -PassThru -WindowStyle Hidden
    if ($null -eq $p) { L 'apply: Start-Process failed'; return $false }

    $keepCreated = $false
    $deadline = (Get-Date).AddSeconds(20)
    while ((Get-Date) -lt $deadline) {
        if ($p.HasExited) { break }
        if (Test-Path $save) {
            $stamp = (Get-Item $save).LastWriteTimeUtc
            if ($null -eq $before -or $stamp -gt $before) {
                New-Item -ItemType File -Path $keep -Force | Out-Null
                $keepCreated = $true
                L 'apply: keep created after active-config save'
                break
            }
        }
        Start-Sleep -Milliseconds 50
    }

    if (-not $p.HasExited) { [void]$p.WaitForExit(20000) }
    $exit = -999
    if (-not $p.HasExited) {
        try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch { }
        L ("apply: process did not exit; killed pid={0}" -f $p.Id)
    } else {
        try { $p.Refresh(); $exit = $p.ExitCode } catch { }
    }

    # Verify the OS actually selected target 1 before reporting success.
    $sel = 0
    if ($exit -eq 0) {
        for ($i = 0; $i -lt 10; $i++) {
            $v = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
            if ($v -and $v.DockSelected -eq 1) { $sel = 1; break }
            Start-Sleep -Milliseconds 100
        }
    }
    L ("apply: exit={0} keep={1} selected={2}" -f $exit, $keepCreated, $sel)
    if ($exit -eq 0 -and $sel -eq 1) { return $true }
    Remove-Item $keep -Force -ErrorAction SilentlyContinue
    return $false
}

function Invoke-Revert {
    Remove-Item $keep -Force -ErrorAction SilentlyContinue
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $dir 'osenum.ps1'), '-Mode', 'revert')
    $p = Start-Process -FilePath $ps -ArgumentList $argList -PassThru -WindowStyle Hidden
    if ($null -eq $p) { L 'revert: Start-Process failed'; return $false }
    if (-not $p.WaitForExit(25000)) {
        try { Stop-Process -Id $p.Id -Force -ErrorAction SilentlyContinue } catch { }
        L ("revert: timeout; killed pid={0}" -f $p.Id)
        return $false
    }
    $exit = -999
    try { $p.Refresh(); $exit = $p.ExitCode } catch { }
    L ("revert: exit={0}" -f $exit)
    return ($exit -eq 0)
}

# Single-instance guard. The mutex is released automatically if this process
# dies; the old script is stopped by install-autodock.ps1 before re-registering.
$mutex = $null
$owned = $false
try {
    try {
        $mutex = New-Object System.Threading.Mutex($false, 'Global\SwitchWOA.AutoDock.Watcher')
    } catch {
        L ("watcher start failed: {0}" -f $_.Exception.Message)
        exit 0
    }
    try { $owned = $mutex.WaitOne(0) } catch [System.Threading.AbandonedMutexException] { $owned = $true }
    if (-not $owned) {
        L 'watcher already running; exit'
        exit 0
    }

    $sid = 0
    try { $sid = (Get-Process -Id $PID).SessionId } catch { }
    L ("watcher start pid={0} session={1} user={2}" -f $PID, $sid, [Environment]::UserName)

    $mode = 'internal'      # 'internal' | 'external'
    $prevReady = $false     # previous HPD && DpUp
    $armed = $false         # ready edge seen, not yet applied / adopted
    $readySince = $null
    $lowSince = $null
    $notSelSince = $null
    $externalSince = $null
    $readyEdgeAt = $null
    $lostEdgeAt = $null
    $applyFails = 0
    $nextApplyAt = [datetime]::MinValue
    $lastBeat = [datetime]::UtcNow

    $v0 = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
    if ($v0 -and $v0.DockSelected -eq 1) {
        $mode = 'external'
        $externalSince = [datetime]::UtcNow
        L 'startup: external already selected; tracking'
    } else {
        Remove-Item $keep -Force -ErrorAction SilentlyContinue
        L 'startup: internal; waiting for dock'
    }

    while ($true) {
        try {
            $v = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
            $hpd = ($v -and $v.DockHpd -eq 1)
            $dpu = ($v -and $v.DockDpUp -eq 1)
            $online = ($v -and $v.DockOnline -eq 1)
            $connected = ($v -and $v.DockConnected -eq 1)
            $trained = ($v -and $v.DockLinkTrained -eq 1)
            $stage = 0
            if ($v -and $null -ne $v.DockLinkStage) { $stage = [int]$v.DockLinkStage }
            $sel = ($v -and $v.DockSelected -eq 1)
            # HPD can be low while the monitor sleeps; KMD 39.30 keeps target1
            # online/connected with fallback modes in that case. Treat DpUp +
            # (HPD or online/connected) as ready so we still apply and give the
            # monitor a DP signal instead of waiting for a manual power cycle.
            $ready = ($dpu -and ($hpd -or $online -or $connected))
            $now = [datetime]::UtcNow

            if ($ready) {
                if (-not $prevReady) {
                    $readySince = $now
                    $armed = $true
                    $lowSince = $null
                    $applyFails = 0
                    $nextApplyAt = [datetime]::MinValue
                    $readyEdgeAt = $now
                    L ("dock ready edge hpd={0} dpup={1} online={2} connected={3} sel={4}" -f ([int]$hpd), ([int]$dpu), ([int]$online), ([int]$connected), ([int]$sel))
                    if ($mode -eq 'external' -and (-not $sel)) {
                        # HPD returned but the OS no longer has target 1 selected
                        # (a TV blink can clear it). Re-arm apply for this edge;
                        # a manual internal switch without an HPD edge is still
                        # handled by the not-selected debounce below.
                        L 'ready edge without external selection; re-arm apply'
                        $mode = 'internal'
                        $notSelSince = $null
                        $externalSince = $null
                    }
                }
            } else {
                $readySince = $null
                if ($prevReady) {
                    $lowSince = $now
                    $lostEdgeAt = $now
                    L ("dock lost edge hpd={0} dpup={1} online={2} connected={3} sel={4}" -f ([int]$hpd), ([int]$dpu), ([int]$online), ([int]$connected), ([int]$sel))
                }
            }

            if ($mode -eq 'external') {
                if (-not $ready) {
                    if ($null -eq $lowSince) { $lowSince = $now }
                    $down = ($now - $lowSince).TotalSeconds
                    if ($down -ge $LostDebounce) {
                        L ("dock down {0:N1}s -> revert internal" -f $down)
                        [void](Invoke-Revert)
                        $doneNow = [datetime]::UtcNow
                        if ($lostEdgeAt) { L ("revert: internal restored ({0:N2}s from dock loss)" -f ($doneNow - $lostEdgeAt).TotalSeconds) }
                        $mode = 'internal'
                        $armed = $false
                        $notSelSince = $null
                        $externalSince = $null
                        $applyFails = 0
                        $nextApplyAt = [datetime]::MinValue
                        $lowSince = $null
                    }
                } else {
                    $lowSince = $null
                    if (-not $sel) {
                        if ($null -eq $notSelSince) {
                            $notSelSince = $now
                            $stableFor = 0
                            if ($externalSince) { $stableFor = ($now - $externalSince).TotalSeconds }
                            L ("external not selected (trained={0} stage={1} externalFor={2:N1}s); watching" -f ([int]$trained), $stage, $stableFor)
                        }
                        $notSel = ($now - $notSelSince).TotalSeconds
                        $stableFor = 0
                        if ($externalSince) { $stableFor = ($now - $externalSince).TotalSeconds }
                        if (($notSel -ge $LinkRetryDebounce) -and ($stableFor -lt $StableExternalSeconds)) {
                            # Replug/link retrain: target1 was selected only briefly
                            # (or this is the first selection after a replug), so do
                            # not latch "manual switch"; go back through apply.
                            L ("external not selected shortly after selection (trained={0} stage={1} stableFor={2:N1}s); re-arm apply" -f ([int]$trained), $stage, $stableFor)
                            Remove-Item $keep -Force -ErrorAction SilentlyContinue
                            $mode = 'internal'
                            $armed = $true
                            $readySince = $now
                            $notSelSince = $null
                            $externalSince = $null
                            $applyFails = 0
                            $nextApplyAt = [datetime]::MinValue
                        } elseif ($notSel -ge $UserSwitchDebounce) {
                            L 'external not selected for debounce -> treat as manual switch; stop auto'
                            Remove-Item $keep -Force -ErrorAction SilentlyContinue
                            $mode = 'internal'
                            $armed = $false
                            $notSelSince = $null
                            $externalSince = $null
                            $applyFails = 0
                            $nextApplyAt = [datetime]::MinValue
                        }
                    } else {
                        $notSelSince = $null
                    }
                }
            } else {
                if ($ready -and $sel) {
                    L 'external already selected; tracking'
                    $mode = 'external'
                    $armed = $false
                    $lowSince = $null
                    $notSelSince = $null
                    $externalSince = $now
                } elseif ($ready -and $armed -and (-not $sel) -and $readySince -and
                          (($now - $readySince).TotalSeconds -ge $ReadyDebounce) -and
                          ($now -ge $nextApplyAt)) {
                    $stable = ($now - $readySince).TotalSeconds
                    L ("apply: dock ready {0:N1}s -> request external" -f $stable)
                    $ok = Invoke-Apply
                    if ($ok) {
                        $doneNow = [datetime]::UtcNow
                        $lat = $null
                        if ($readyEdgeAt) { $lat = ($doneNow - $readyEdgeAt).TotalSeconds }
                        if ($null -ne $lat) { L ("apply: external selected; holding (HPD edge -> selected {0:N2}s)" -f $lat) }
                        else { L 'apply: external selected; holding' }
                        $mode = 'external'
                        $armed = $false
                        $externalSince = $doneNow
                        $now = $doneNow
                        $applyFails = 0
                        $nextApplyAt = [datetime]::MinValue
                        $lowSince = $null
                        $notSelSince = $null
                    } else {
                        $applyFails++
                        if ($applyFails -ge $MaxApplyAttempts) {
                            $armed = $false
                            L ("apply failed {0} times; wait for next dock edge" -f $applyFails)
                        } else {
                            $delay = [int][Math]::Min(30, [Math]::Pow(2, $applyFails) * 2)
                            $nextApplyAt = $now.AddSeconds($delay)
                            L ("apply failed; retry in {0}s" -f $delay)
                        }
                    }
                }
            }

            if (($now - $lastBeat).TotalSeconds -ge $HeartbeatSeconds) {
                L ("heartbeat mode={0} hpd={1} dpup={2} online={3} connected={4} sel={5} armed={6} fails={7}" -f
                   $mode, ([int]$hpd), ([int]$dpu), ([int]$online), ([int]$connected), ([int]$sel), ([int]$armed), $applyFails)
                $lastBeat = $now
            }

            $prevReady = $ready
        } catch {
            L ("watch error: {0}" -f $_.Exception.Message)
        }
        Start-Sleep -Milliseconds $PollMs
    }
} finally {
    if ($mutex) {
        if ($owned) { try { $mutex.ReleaseMutex() } catch { } }
        try { $mutex.Dispose() } catch { }
    }
}
