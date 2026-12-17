$out='F:\switch-woa\build\offline-swap-swbatt.txt'
Set-Content $out 'start'
$src='F:\switch-woa\build\swbatt-noi2c1\swbatt_f.sys'
$dst='H:\Windows\System32\drivers\swbatt_f.sys'
$bak='F:\switch-woa\backup\card-20261217-0510\drivers\swbatt_f-I2C1-off-new.sys'
try { Copy-Item $dst 'F:\switch-woa\backup\drivers-live\swbatt_f-card-old2.sys' -Force -ErrorAction Stop; Add-Content $out ('card old backup ' + (Get-FileHash 'F:\switch-woa\backup\drivers-live\swbatt_f-card-old2.sys').Hash.Substring(0,16)) } catch { Add-Content $out ('old backup err ' + $_.Exception.Message) }
try { Copy-Item $src $dst -Force -ErrorAction Stop; Add-Content $out ('replaced ' + (Get-FileHash $dst).Hash.Substring(0,16) + ' size=' + (Get-Item $dst).Length) } catch { Add-Content $out ('replace err ' + $_.Exception.Message) }
Add-Content $out ('i2c hash=' + (Get-FileHash 'H:\Windows\System32\drivers\tegra210i2c.sys').Hash.Substring(0,16))
try { Copy-Item $dst $bak -Force -ErrorAction Stop; Add-Content $out 'new backup ok' } catch { Add-Content $out ('new backup err ' + $_.Exception.Message) }
& reg.exe load 'HKLM\OFFLINE_CARD' 'H:\Windows\System32\config\SYSTEM' 2>&1 | Out-Null
& reg.exe delete 'HKLM\OFFLINE_CARD\ControlSet001\Control\Session Manager' /v PendingFileRenameOperations /f 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe query 'HKLM\OFFLINE_CARD\ControlSet001\Control\Session Manager' /v PendingFileRenameOperations 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe query 'HKLM\OFFLINE_CARD\ControlSet001\Enum\ROOT\SWBATT\0000' /v ConfigFlags 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe query 'HKLM\OFFLINE_CARD\ControlSet001\Services\swbatt' /v ImagePath 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe unload 'HKLM\OFFLINE_CARD' 2>&1 | Out-Null
