$ErrorActionPreference='Continue'
$src='F:\switch-woa\build\switchbatt-pkg\switchbattery.sys'
$dst='H:\Windows\System32\drivers\switchbattery.sys'
$bak='F:\switch-woa\backup\switchbattery-42AE-20261217.sys'
$log='F:\switch-woa\build\offline-copy.log'
$out=@()
try { Copy-Item $dst $bak -Force; $out+="backup ok" } catch { $out+="backup ERR $($_.Exception.Message)" }
$out+=(takeown /f $dst /a 2>&1 | Out-String)
$out+=(icacls $dst /grant '*S-1-5-32-544:(F)' /grant '*S-1-5-18:(F)' 2>&1 | Out-String)
try { Copy-Item $src $dst -Force; $out+="copy ok" } catch { $out+="copy ERR $($_.Exception.Message)" }
if(Test-Path $dst){ $out+="dst=$((Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) size=$((Get-Item $dst).Length)" }
$out | Set-Content $log -Encoding ASCII