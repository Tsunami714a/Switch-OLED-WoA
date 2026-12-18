$log = "C:\Users\Public\osenum\ui_tasklog.txt"
"start $(Get-Date -Format o) sid=$((Get-Process -Id $PID).SessionId)" | Out-File -Encoding ascii $log
try {
  Start-Process notepad.exe
  Start-Sleep -Milliseconds 800
  Add-Type -AssemblyName System.Windows.Forms
  [System.Windows.Forms.SendKeys]::SendWait("hello")
  "sent" | Out-File -Append -Encoding ascii $log
} catch { "ERR: $($_.Exception.Message)" | Out-File -Append -Encoding ascii $log }
"end $(Get-Date -Format o)" | Out-File -Append -Encoding ascii $log
