$out='F:\switch-woa\build\kmd-full-params.txt'
Set-Content $out '=== full KMD params ==='
& reg.exe load 'HKLM\OFFLINE_CARD' 'H:\Windows\System32\config\SYSTEM' 2>&1 | Out-Null
& reg.exe query 'HKLM\OFFLINE_CARD\ControlSet001\Services\tegragpurender\Parameters' 2>&1 | Out-File -Append -Encoding utf8 $out
& reg.exe unload 'HKLM\OFFLINE_CARD' 2>&1 | Out-Null
