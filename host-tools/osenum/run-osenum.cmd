@echo off
cd /d C:\Users\Public\osenum
echo === dump === > run_log.txt
powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\osenum.ps1 -Mode dump >> run_log.txt 2>&1
echo === validate === >> run_log.txt
powershell.exe -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\osenum.ps1 -Mode validate -Width 1280 >> run_log.txt 2>&1
echo === done === >> run_log.txt
type run_log.txt
pause
