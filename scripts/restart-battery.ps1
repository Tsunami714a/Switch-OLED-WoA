$ErrorActionPreference='Continue'
[Console]::OutputEncoding=[Text.Encoding]::UTF8
'  --- restart the battery device ---'
$d = Get-PnpDevice -InstanceId 'ACPI\SWOA0301\0'
Disable-PnpDevice -InstanceId 'ACPI\SWOA0301\0' -Confirm:$false -ErrorAction SilentlyContinue
Start-Sleep -Seconds 2
Enable-PnpDevice -InstanceId 'ACPI\SWOA0301\0' -Confirm:$false -ErrorAction SilentlyContinue
Start-Sleep -Seconds 5
'  --- usbc state after restart ---'
$k='HKLM:\SYSTEM\CurrentControlSet\Services\switchbattery\Parameters'
foreach($n in 'UsbcState','UsbcChanges','UsbcContractMv','UsbcContractMa','UsbcStatus1','LastCapacity','LastVoltage'){
  $v=(Get-ItemProperty $k -Name $n -ErrorAction SilentlyContinue).$n
  if($v -ne $null){ '    {0,-16} {1}' -f $n,$v }
}
'  --- device status ---'
Get-PnpDevice -InstanceId 'ACPI\SWOA0301\0' | ForEach-Object { '    ' + $_.Status + ' problem=' + $_.Problem }