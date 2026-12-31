@echo off
rem Final hardware tests. Asks before every camera test.
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0final_tests.ps1" %*
pause
