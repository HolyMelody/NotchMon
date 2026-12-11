@echo off
chcp 65001 >nul
title NotchMon - start
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action start
if errorlevel 1 echo.
if /i "start" neq "tail" pause
