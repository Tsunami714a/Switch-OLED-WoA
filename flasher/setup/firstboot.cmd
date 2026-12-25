@echo off
if exist C:\Windows\Setup\Scripts\firstboot.done exit /b 0
rem Install test certs immediately, before OOBE/PnP can show a publisher prompt.
for %%C in (C:\Windows\Setup\Scripts\certs\*.cer) do (
  certutil -addstore -f Root "%%C" >nul 2>&1
  certutil -addstore -f TrustedPublisher "%%C" >nul 2>&1
)
rem Wait for Windows OOBE to finish before touching accounts or rebooting.
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Setup\Scripts\firstboot-wait.ps1 >> C:\Windows\Setup\Scripts\firstboot-wait.log 2>&1
if errorlevel 2 exit /b 0
rem Disable UAC so RunOnce / driver install runs with a full administrator token.
reg add "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Policies\System" /v EnableLUA /t REG_DWORD /d 0 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
rem Install certs + drivers + swbatt + WiFi firmware + osenum + SwitchCenter as SYSTEM.
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Windows\Setup\Scripts\setup-drivers.ps1 >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
net user Administrator /active:yes >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
net user Administrator SwitchWOA2026 >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v AutoAdminLogon /t REG_SZ /d 1 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v DefaultUserName /t REG_SZ /d Administrator /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Winlogon" /v DefaultPassword /t REG_SZ /d SwitchWOA2026 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SwitchWOAFirstBoot" /v Start /t REG_DWORD /d 4 /f >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
echo done > C:\Windows\Setup\Scripts\firstboot.done
shutdown /r /t 5 /c "SwitchWOA first-boot setup" >> C:\Windows\Setup\Scripts\firstboot.log 2>&1
