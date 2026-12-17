$v=@(
 '\??\C:\Windows\System32\drivers\switchbattery.sys',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.old4',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.new5',
 '\??\C:\Windows\System32\drivers\switchbattery.sys'
)
Set-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations -Value $v -Type MultiString
(Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations).PendingFileRenameOperations