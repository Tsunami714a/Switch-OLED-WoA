$ErrorActionPreference = 'Continue'
$dir = 'C:\Users\Public\ec-suite'
$log = 'D:\wp11\ec-suite\d3d11.log'
New-Item -ItemType Directory -Path 'D:\wp11\ec-suite' -Force | Out-Null
"=== EC D3D11 suite start $(Get-Date -Format o) ===" | Set-Content $log -Encoding UTF8
$env:PATH = "$dir;$env:PATH"
& "$dir\ec-d3d11-suite.exe" all 2>&1 | ForEach-Object { $_.ToString() } | Out-File -FilePath $log -Encoding utf8 -Append
"exit=$LASTEXITCODE" | Add-Content $log
"=== done $(Get-Date -Format o) ===" | Add-Content $log
