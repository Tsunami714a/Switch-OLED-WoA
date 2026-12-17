$ErrorActionPreference='Stop'
$src='F:\switch-woa\build\switchbatt-pkg\switchbattery.sys'
$dst='H:\Windows\System32\drivers\switchbattery.sys'
$bak='F:\switch-woa\backup\switchbattery-42AE-20261217.sys'
$log='F:\switch-woa\build\offline-copy.log'
try {
  Copy-Item $dst $bak -Force
  Copy-Item $src $dst -Force
  $h=(Get-FileHash $dst -Algorithm SHA256).Hash
  "OK src=$((Get-FileHash $src -Algorithm SHA256).Hash.Substring(0,16)) dst=$($h.Substring(0,16)) size=$((Get-Item $dst).Length)" | Set-Content $log -Encoding ASCII
} catch { "ERR $($_.Exception.Message)" | Set-Content $log -Encoding ASCII }