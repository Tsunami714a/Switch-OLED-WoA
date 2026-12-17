$ErrorActionPreference='Continue'
$log='F:\switch-woa\build\offline-kmd-recover.log'
$out=@()
$src='F:\switch-woa\build\kmd-dock-27\kit\tegragpurender\tegragpurender.sys'
$dst='H:\Windows\System32\drivers\tegragpurender_v226.sys'
$bak='F:\switch-woa\backup\tegragpurender_v226-build29-or-bad-20261217.sys'
try { $out+="src=$((Get-FileHash $src -Algorithm SHA256).Hash.Substring(0,16))"; Copy-Item $dst $bak -Force; $out+="backup bad=$((Get-FileHash $bak -Algorithm SHA256).Hash.Substring(0,16))" } catch { $out+="backup ERR $($_.Exception.Message)" }
$out+=(takeown /f $dst /a 2>&1 | Out-String)
$out+=(icacls $dst /grant '*S-1-5-32-544:(F)' /grant '*S-1-5-18:(F)' 2>&1 | Out-String)
try { Copy-Item $src $dst -Force; $out+="copy ok dst=$((Get-FileHash $dst -Algorithm SHA256).Hash.Substring(0,16)) size=$((Get-Item $dst).Length)" } catch { $out+="copy ERR $($_.Exception.Message)" }
# offline SYSTEM hive: clear pending rename
$hive='H:\Windows\System32\config\SYSTEM'
try {
  & reg unload HKLM\OFFLINE_SYS 2>&1 | Out-Null
  $r=& reg load HKLM\OFFLINE_SYS $hive 2>&1; $out+="reg load: $r"
  $p=& reg query 'HKLM\OFFLINE_SYS\Control\Session Manager' /v PendingFileRenameOperations 2>&1; $out+="pending before: $($p -join ' | ')"
  & reg delete 'HKLM\OFFLINE_SYS\Control\Session Manager' /v PendingFileRenameOperations /f 2>&1 | Out-Null; $out+="pending deleted"
  & reg unload HKLM\OFFLINE_SYS 2>&1 | Out-Null
} catch { $out+="pending ERR $($_.Exception.Message)" }
$out | Set-Content $log -Encoding ASCII