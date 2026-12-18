$log = "C:\Users\Public\osenum\tasklog.txt"
"start $(Get-Date -Format o) user=$env:USERNAME sid=$((Get-Process -Id $PID).SessionId)" | Out-File -Encoding ascii $log
try {
  & "C:\Users\Public\osenum\osenum.ps1" -Mode dump *>&1 | Out-File -Append -Encoding utf8 $log
} catch {
  "ERR: $($_.Exception.Message)" | Out-File -Append -Encoding utf8 $log
  "ERR: $($_.ScriptStackTrace)" | Out-File -Append -Encoding utf8 $log
}
"end $(Get-Date -Format o)" | Out-File -Append -Encoding ascii $log
