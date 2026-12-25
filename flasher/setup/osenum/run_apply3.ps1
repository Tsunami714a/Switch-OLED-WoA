$log = "C:\Users\Public\osenum\apply3_tasklog.txt"
"start $(Get-Date -Format o) sid=$((Get-Process -Id $PID).SessionId)" | Out-File -Encoding ascii $log
try { & "C:\Users\Public\osenum\osenum.ps1" -Mode apply -Variant 3 -Width 1280 -KeepSeconds 120 *>&1 | Out-File -Append -Encoding utf8 $log } catch { "ERR: $($_.Exception.Message)" | Out-File -Append -Encoding utf8 $log }
"end $(Get-Date -Format o)" | Out-File -Append -Encoding ascii $log
