$v=@(
 '\??\C:\Windows\System32\drivers\switchbattery.sys',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.old7',
 '\??\C:\Windows\System32\drivers\switchbattery.sys.new9',
 '\??\C:\Windows\System32\drivers\switchbattery.sys',
 '\??\C:\Windows\System32\drivers\tegragpurender_v232.sys',
 '\??\C:\Windows\System32\drivers\tegragpurender_v232.sys.old9',
 '\??\C:\Windows\System32\drivers\tegragpurender_v232.sys.new10',
 '\??\C:\Windows\System32\drivers\tegragpurender_v232.sys'
)
Set-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations -Value $v -Type MultiString
(Get-ItemProperty -Path 'HKLM:\SYSTEM\CurrentControlSet\Control\Session Manager' -Name PendingFileRenameOperations).PendingFileRenameOperations