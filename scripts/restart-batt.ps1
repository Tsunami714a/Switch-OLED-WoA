$ErrorActionPreference='Continue'
$log='C:\Windows\Temp\restart-batt.log'
"start $(Get-Date -Format o)" | Out-File $log -Encoding ascii
$b=Get-PnpDevice -Class Battery -ErrorAction SilentlyContinue
$b | ForEach-Object { "BAT $($_.Status) $($_.InstanceId) $($_.FriendlyName)" } | Out-File $log -Append -Encoding ascii
foreach($d in $b){
  try { Restart-PnpDevice -InstanceId $d.InstanceId -Confirm:$false -ErrorAction Stop; "restarted $($d.InstanceId)" | Out-File $log -Append -Encoding ascii }
  catch { "ERR $($d.InstanceId) $($_.Exception.Message)" | Out-File $log -Append -Encoding ascii }
}
Start-Sleep -Seconds 5
Get-PnpDevice -Class USB -ErrorAction SilentlyContinue | ForEach-Object { "USB $($_.Status) $($_.InstanceId) $($_.FriendlyName)" } | Out-File $log -Append -Encoding ascii