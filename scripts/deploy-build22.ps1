$out='F:\switch-woa\build\deploy-build22.txt'
Set-Content $out 'start'
$src='F:\switch-woa\build\kmd-dock-22\kit\tegragpurender\tegragpurender.sys'
$dst='H:\Windows\System32\drivers\tegragpurender_v226.sys'
$bak='F:\switch-woa\backup\card-20261217-0510\drivers\tegragpurender_v226-build21.sys'
try { Copy-Item $dst $bak -Force -ErrorAction Stop; Add-Content $out ('backup ok ' + (Get-FileHash $bak -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out ('backup failed: ' + $_.Exception.Message) }
try { Copy-Item $src $dst -Force -ErrorAction Stop; Add-Content $out 'copy ok' } catch { Add-Content $out ('copy failed: ' + $_.Exception.Message) }
try { $i=Get-Item $dst; Add-Content $out ("dst size={0} hash={1}" -f $i.Length,(Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out 'hash err' }
& reg.exe load 'HKLM\OFFLINE_CARD' 'H:\Windows\System32\config\SYSTEM' 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe add 'HKLM\OFFLINE_CARD\ControlSet001\Services\tegragpurender\AllowNativeBoot' /f 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe query 'HKLM\OFFLINE_CARD\ControlSet001\Services\tegragpurender\AllowNativeBoot' 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe unload 'HKLM\OFFLINE_CARD' 2>&1 | Out-Null
