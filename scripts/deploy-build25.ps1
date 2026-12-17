$out='F:\switch-woa\build\deploy-build25.txt'
Set-Content $out 'start'
$src='F:\switch-woa\build\kmd-dock-25\kit\tegragpurender\tegragpurender.sys'
$dst='H:\Windows\System32\drivers\tegragpurender_v226.sys'
$bak='F:\switch-woa\backup\card-20261217-0510\drivers\tegragpurender_v226-build23-stable.sys'
try { Copy-Item $dst $bak -Force -ErrorAction Stop; Add-Content $out ('backup ok ' + (Get-FileHash $bak -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out ('backup failed: ' + $_.Exception.Message) }
try { Copy-Item $src $dst -Force -ErrorAction Stop; Add-Content $out 'copy ok' } catch { Add-Content $out ('copy failed: ' + $_.Exception.Message) }
try { $i=Get-Item $dst; Add-Content $out ("dst size={0} hash={1}" -f $i.Length,(Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) } catch { Add-Content $out 'hash err' }
