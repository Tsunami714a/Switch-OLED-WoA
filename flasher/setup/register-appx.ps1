# Register all built-in "all users" Appx packages for the first logged-in user.
# Runs at first logon (RunOnce, Administrator) after OOBE is skipped.
$ErrorActionPreference = 'Continue'
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$log = Join-Path $here 'appx.log'
function Log($m) { ((Get-Date -Format 'HH:mm:ss') + ' ' + $m) | Out-File -Append -Encoding utf8 $log }

if (Test-Path (Join-Path $here 'appx.done')) { exit }
'start ' + (Get-Date -Format o) | Out-File -Encoding utf8 $log
try {
    $all = @(Get-AppxPackage -AllUsers -ErrorAction SilentlyContinue)
    $ok = 0; $fail = 0; $seen = @{}
    foreach ($a in $all) {
        if (-not $a.InstallLocation) { continue }
        if ($seen.ContainsKey($a.PackageFullName)) { continue }
        $seen[$a.PackageFullName] = $true
        $m = Join-Path $a.InstallLocation 'AppXManifest.xml'
        if (-not (Test-Path $m)) { continue }
        try {
            Add-AppxPackage -DisableDevelopmentMode -Register $m -ErrorAction Stop
            $ok++
        } catch {
            $fail++
            Log ('FAIL ' + $a.Name + ' : ' + $_.Exception.Message)
        }
    }
    Log ('registered ' + $ok + '/' + $all.Count + ' fail=' + $fail)
    'ok' | Set-Content -Encoding ascii (Join-Path $here 'appx.done')
} catch {
    Log ('ERROR: ' + $_.Exception.Message)
}
Log 'done ' + (Get-Date -Format o)
