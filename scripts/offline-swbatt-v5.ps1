$ErrorActionPreference='Continue'
$log='F:\switch-woa\build\offline-swbatt-v5.log'
$out=@()
$src='F:\switch-woa\build\swbatt-noi2c1\swbatt_f.sys'
$dst='H:\Windows\System32\drivers\swbatt_f.sys'
$bak='F:\switch-woa\backup\swbatt_f-5F50-v4-20261217.sys'
try { $out+="src=$((Get-FileHash $src -Algorithm SHA256).Hash.Substring(0,16))"; $out+="old=$((Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16))"; Copy-Item $dst $bak -Force } catch { $out+="backup ERR $($_.Exception.Message)" }
$out+=(takeown /f $dst /a 2>&1 | Out-String)
$out+=(icacls $dst /grant '*S-1-5-32-544:(F)' /grant '*S-1-5-18:(F)' 2>&1 | Out-String)
try { Copy-Item $src $dst -Force; $out+="copy ok dst=$((Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) size=$((Get-Item $dst).Length)" } catch { $out+="copy ERR $($_.Exception.Message)" }
$out | Set-Content $log -Encoding ASCII