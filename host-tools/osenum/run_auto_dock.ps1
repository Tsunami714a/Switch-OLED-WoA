# Auto-switch to the dock external display when booting docked.
# Run in the active console session (launch1.ps1 from the OsEnumAutoDock task).
$ErrorActionPreference = 'Stop'
$dir = 'C:\Users\Public\osenum'
$log = Join-Path $dir 'auto_dock.log'
$kmd = 'HKLM:\SYSTEM\CurrentControlSet\Services\tegragpurender\Parameters'
function L($m) { "$(Get-Date -Format o) $m" | Out-File -Append -Encoding utf8 $log }

L "auto_dock start user=$([Environment]::UserName) session=$((Get-Process -Id $PID).SessionId)"
$ready = $false
for ($i = 0; $i -lt 120; $i++) {
    $v = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
    if ($v.DockSelected -eq 1) { L "already external selected at +$i s"; exit 0 }
    if ($v.DockHpd -eq 1 -and $v.DockDpUp -eq 1) {
        $ready = $true
        L "dock ready at +$i s Hpd=$($v.DockHpd) DpUp=$($v.DockDpUp) Sel=$($v.DockSelected)"
        break
    }
    Start-Sleep -Seconds 1
}
if (-not $ready) { L 'dock HPD/DpUp not ready after 120 s; skip (handheld or TV off)'; exit 0 }
if (!(Test-Path (Join-Path $dir 'osenum.ps1'))) { L 'osenum.ps1 missing'; exit 1 }

Remove-Item (Join-Path $dir 'keep') -ErrorAction SilentlyContinue
$ps = Join-Path $env:SystemRoot 'System32\WindowsPowerShell\v1.0\powershell.exe'
$argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', (Join-Path $dir 'osenum.ps1'),
             '-Mode', 'apply', '-Variant', '3', '-Width', '1920', '-KeepSeconds', '60')
$p = Start-Process -FilePath $ps -ArgumentList $argList -PassThru -WindowStyle Hidden
# osenum.ps1 removes keep at the start of apply; create it after apply begins so
# it keeps external-only active instead of auto-reverting.
Start-Sleep -Seconds 5
New-Item -ItemType File -Path (Join-Path $dir 'keep') -Force | Out-Null
L "apply3 started pid=$($p.Id); keep created"
[void]$p.WaitForExit(120000)
$v = Get-ItemProperty $kmd -ErrorAction SilentlyContinue
L "auto_dock done exit=$($p.ExitCode) Sel=$($v.DockSelected) Stage=$($v.DockLinkStage) Hpd=$($v.DockHpd) DpUp=$($v.DockDpUp)"
