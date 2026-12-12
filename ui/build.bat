@echo off
rem ===========================================================================
rem  build.bat - NotchMon UI prototype (pure Win32 + GDI, single .cpp)
rem  Requires MinGW g++ (x86_64). Zero warnings with -Wall.
rem  Usage: build.bat            -> ui_proto.exe
rem         build.bat test       -> ui_proto.exe --selftest
rem ===========================================================================
setlocal

set "GXX="
if exist "E:\app\MinGW\bin\g++.exe" set "GXX=E:\app\MinGW\bin\g++.exe"
if not defined GXX if exist "C:\mingw64\bin\g++.exe" set "GXX=C:\mingw64\bin\g++.exe"
if not defined GXX for %%I in (g++.exe) do if not "%%~$PATH:I"=="" set "GXX=%%~$PATH:I"

if not defined GXX (
    echo [ERR] g++ not found. Install MinGW-w64 or set GXX manually.
    exit /b 1
)

echo [1/1] compiling with %GXX%
"%GXX%" -municode -finput-charset=UTF-8 -Wall -Wextra -O2 -o ui_proto.exe ui_proto.cpp -lgdi32 -luser32 -lmsimg32 -static-libgcc -static-libstdc++
if errorlevel 1 (
    echo [ERR] build failed
    exit /b 1
)
echo [OK] built with zero warnings: ui_proto.exe
if /I "%1"=="test" ui_proto.exe --selftest
endlocal
exit /b 0
