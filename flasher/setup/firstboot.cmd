@echo off
if exist C:\Windows\Setup\Scripts\firstboot.done exit /b 0
net user Administrator /active:yes >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
net user Administrator SwitchWOA2026 >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v AutoAdminLogon /t REG_SZ /d 1 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v DefaultUserName /t REG_SZ /d Administrator /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v DefaultPassword /t REG_SZ /d SwitchWOA2026 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SwitchWOAFirstBoot" /v Start /t REG_DWORD /d 4 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
echo done > C:\Windows\Setup\Scripts\firstboot.done
shutdown /r /t 5 /c "SwitchWOA first-boot account setup" >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
