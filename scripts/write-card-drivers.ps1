$out='F:\switch-woa\build\write-card-drivers.txt'
Set-Content $out '=== write drivers (elevated) ==='
$pairs=@(
 @('F:\switch-woa\build\dock-kit-20261217\tegragpurender\tegragpurender.sys','H:\Windows\System32\drivers\tegragpurender_v226.sys'),
 @('F:\switch-woa\build\dock-kit-20261217\drivers\swbatt_f.sys','H:\Windows\System32\drivers\swbatt_f.sys'),
 @('F:\switch-woa\build\dock-kit-20261217\drivers\switchbattery.sys','H:\Windows\System32\drivers\switchbattery.sys'),
 @('F:\switch-woa\build\dock-kit-20261217\drivers\switchaudio.sys','H:\Windows\System32\drivers\switchaudio.sys')
)
foreach($p in $pairs){
  $src=$p[0]; $dst=$p[1]
  Add-Content $out "--- $dst"
  & takeown.exe /f $dst /a 2>&1 | Out-File -Append -Encoding utf8 $out
  & icacls.exe $dst /grant 'Administrators:(F)' 2>&1 | Out-File -Append -Encoding utf8 $out
  try { Copy-Item $src $dst -Force -ErrorAction Stop; Add-Content $out "copied" } catch { Add-Content $out ("copy failed: " + $_.Exception.Message) }
  if(Test-Path $dst){ $h=(Get-FileHash $dst -Algorithm SHA256).Hash; Add-Content $out ("final {0} {1}" -f $h,(Get-Item $dst).Length) }
}
Add-Content $out '=== backup SYSTEM hive ==='
try { Copy-Item 'H:\Windows\System32\config\SYSTEM' 'F:\switch-woa\backup\card-20261217-0510\config\SYSTEM' -Force -ErrorAction Stop; Add-Content $out 'SYSTEM copied' } catch { Add-Content $out ("SYSTEM copy failed: " + $_.Exception.Message) }
foreach($d in 'H','G'){ try { Write-VolumeCache -DriveLetter $d -ErrorAction Stop; Add-Content $out "flushed $d" } catch { Add-Content $out ("flush $d failed: " + $_.Exception.Message) } }
