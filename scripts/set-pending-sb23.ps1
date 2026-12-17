$v=@(
 '\??\C:\Windows\System32\drivers\switchbattery.sys',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.old6',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.new7',
 '\??\C:\Windows\System32\drivers\switchbattery.sys'
)
Set-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations -Value $v -Type MultiString
(Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations).PendingFileRenameOperations