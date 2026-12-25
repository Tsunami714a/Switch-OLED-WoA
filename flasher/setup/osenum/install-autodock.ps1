# Register/update the persistent logon dock watcher on the Switch.
# Run as Administrator on the Switch:
#   powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\install-autodock.ps1
#
# The task launches launch1.ps1 -> run_auto_dock.ps1 in the active console
# session. launch1 exits after spawning the watcher, so the task itself is
# short-lived; the watcher holds a named mutex and stays resident until logoff.
$ErrorActionPreference = 'Stop'

# Stop an old watcher left by a previous install, then let it release the
# named mutex before the task starts a new one.
try { Stop-ScheduledTask -TaskName 'OsEnumAutoDock' -ErrorAction SilentlyContinue } catch { }
Get-CimInstance Win32_Process -Filter "Name='powershell.exe'" -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -match 'run_auto_dock\.ps1' -and $_.ProcessId -ne $PID } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 1

$action = New-ScheduledTaskAction -Execute 'powershell.exe' `
    -Argument '-NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\osenum\launch1.ps1 -Script run_auto_dock.ps1'
$trigger = New-ScheduledTaskTrigger -AtLogOn
# The watcher is detached from the task by launch1, so the launcher itself has
# no useful time limit; zero disables the default limit.
$settings = New-ScheduledTaskSettingsSet -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
    -StartWhenAvailable -ExecutionTimeLimit (New-TimeSpan -Seconds 0) -MultipleInstances IgnoreNew
$principal = New-ScheduledTaskPrincipal -UserId 'NT AUTHORITY\SYSTEM' -LogonType ServiceAccount -RunLevel Highest
Register-ScheduledTask -TaskName 'OsEnumAutoDock' -Action $action -Trigger $trigger `
    -Settings $settings -Principal $principal -Force | Out-Null
'OsEnumAutoDock registered (persistent watcher).'
