@echo off
chcp 65001 >nul
title NotchMon - status
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action status
if errorlevel 1 echo.
echo [守护] 任务 NotchMonPurge：
schtasks /query /tn NotchMonPurge /fo LIST 2>nul | findstr /i "Status TaskName"
if errorlevel 1 echo         未注册（跑一次 guard-setup.bat 即可）
echo [守护] 最近两次清理回执：
if exist "%~dp0diag\guard_ack.log" powershell.exe -NoProfile -Command "Get-Content -LiteralPath '%~dp0diag\guard_ack.log' -Tail 2"
if /i "status" neq "tail" pause
