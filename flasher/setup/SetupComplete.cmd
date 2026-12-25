@echo off
rem Schedule Appx registration for the first interactive logon (user context).
reg add "HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\RunOnce" /v SwitchWOAAppx /t REG_SZ /d "powershell -NoProfile -ExecutionPolicy Bypass -WindowStyle Hidden -File C:\Windows\Setup\Scripts\register-appx.ps1" /f >nul 2>&1
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0setup-drivers.ps1"
exit /b 0
