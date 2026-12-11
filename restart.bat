@echo off
chcp 65001 >nul
title NotchMon - restart
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action restart
if errorlevel 1 echo.
if /i "restart" neq "tail" pause
