@echo off
chcp 65001 >nul
title NotchMon - setup task
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0tools\nm.ps1" -Action setup
if errorlevel 1 echo.
if /i "setup" neq "tail" pause
