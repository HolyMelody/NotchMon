@echo off
chcp 65001 >nul
title NotchMon - tail log
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action tail
if errorlevel 1 echo.
if /i "tail" neq "tail" pause
