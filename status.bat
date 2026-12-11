@echo off
chcp 65001 >nul
title NotchMon - status
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action status
if errorlevel 1 echo.
if /i "status" neq "tail" pause
