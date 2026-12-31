@echo off
rem Module folders of PowerShell 7 would confuse Windows PowerShell 5.1, which then uses its own.
set "PSModulePath="
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0run_test.ps1" %*
echo.
pause
