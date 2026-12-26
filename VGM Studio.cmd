@echo off
setlocal
title VGM Studio
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0web\start.ps1" %*
if errorlevel 1 (
    echo.
    pause
    exit /b 1
)
exit /b 0
