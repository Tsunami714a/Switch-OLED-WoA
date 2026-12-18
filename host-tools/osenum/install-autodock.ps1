# Register the logon auto-switch task on the Switch.
# Run as Administrator on the Switch:
#   powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\install-autodock.ps1
$ErrorActionPreference = 'Stop'
$action = New-ScheduledTaskAction -Execute 'powershell.exe' `
    -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\launch1.ps1 -Script run_auto_dock.ps1'
$trigger = New-ScheduledTaskTrigger -AtLogOn
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Minutes 5)
$principal = New-ScheduledTaskPrincipal -UserId 'NT AUTHORITY\SYSTEM' -LogonType ServiceAccount -RunLevel Highest
Register-ScheduledTask -TaskName 'OsEnumAutoDock' -Action $action -Trigger $trigger `
    -Settings $settings -Principal $principal -Force | Out-Null
'OsEnumAutoDock registered.'
