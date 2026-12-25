$ErrorActionPreference = 'Continue'
$dir = 'C:\Users\Public\ec-suite'
$out = 'D:\wp11\ec-suite'
New-Item -ItemType Directory -Path $out -Force | Out-Null
$log = Join-Path $out 'all.log'
"=== EC suite start $(Get-Date -Format o) ===" | Set-Content $log -Encoding UTF8
$env:PATH = "$dir;$env:PATH"

function Run-One($exe, $argsList, $name) {
    "`n===== $name =====" | Add-Content $log
    $params = @{
        FilePath = (Join-Path $dir $exe)
        PassThru = $true
        Wait = $true
        NoNewWindow = $true
        RedirectStandardOutput = (Join-Path $out "$name.log")
        RedirectStandardError = (Join-Path $out "$name.err.log")
    }
    if ($argsList) { $params.ArgumentList = $argsList }
    $p = Start-Process @params
    "exit=$($p.ExitCode)" | Add-Content $log
    if (Test-Path (Join-Path $out "$name.log")) { Get-Content (Join-Path $out "$name.log") -Encoding UTF8 | Add-Content $log }
    if ((Test-Path (Join-Path $out "$name.err.log")) -and ((Get-Item (Join-Path $out "$name.err.log")).Length -gt 0)) {
        '--- stderr ---' | Add-Content $log
        Get-Content (Join-Path $out "$name.err.log") -Encoding UTF8 | Add-Content $log
    }
}

Run-One 'ec-d3d11-suite.exe' 'all' 'd3d11'
Run-One 'ec-d3d9-suite.exe' '' 'd3d9'
Run-One 'ec-d3d12-suite.exe' '' 'd3d12'

'===== multi-client (3x x64 stress) =====' | Add-Content $log
$procs = @()
for ($i = 1; $i -le 3; $i++) {
    $procs += Start-Process -FilePath (Join-Path $dir 'ec-d3d11-suite.exe') -ArgumentList 'stress' -PassThru -NoNewWindow -RedirectStandardOutput (Join-Path $out "multi$i.log")
}
$procs | Wait-Process -Timeout 60 -ErrorAction SilentlyContinue
for ($i = 1; $i -le 3; $i++) {
    $line = Get-Content (Join-Path $out "multi$i.log") -Encoding UTF8 -ErrorAction SilentlyContinue | Select-String -Pattern 'PASS  stress|FAIL  stress|SUMMARY' | ForEach-Object { $_.Line } | Select-Object -Last 2
    "multi${i}: $($line -join ' | ')" | Add-Content $log
}
"=== EC suite done $(Get-Date -Format o) ===" | Add-Content $log
