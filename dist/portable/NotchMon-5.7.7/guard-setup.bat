@echo off
chcp 65001 >nul
title NotchMon - 安装守护清理任务
echo.
echo  这一步要管理员权限（会弹一次 UAC）。它只注册一条计划任务 NotchMonPurge，
echo  指向 NotchMonGuard.exe：内存极紧时由顶部条调起，清“低优先级待机”。
echo  装完不用再跑；以后重装/换目录再跑一次即可。
echo.
powershell.exe -NoProfile -ExecutionPolicy Bypass -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile','-ExecutionPolicy','Bypass','-File','%~dp0tools\setup-guard-task.ps1'"
echo.
pause
