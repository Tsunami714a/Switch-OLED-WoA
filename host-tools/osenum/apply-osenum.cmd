@echo off
cd /d C:\Users\Public\osenum
echo === apply V1 (auto-revert 180s) === > apply_log.txt
powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\osenum.ps1 -Mode apply -Variant 1 -Width 1280 -KeepSeconds 180 >> apply_log.txt 2>&1
echo === done === >> apply_log.txt
type apply_log.txt
pause
