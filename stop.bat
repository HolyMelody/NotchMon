@echo off
chcp 65001 >nul
title NotchMon - stop
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action stop
if errorlevel 1 echo.
if /i "stop" neq "tail" pause
