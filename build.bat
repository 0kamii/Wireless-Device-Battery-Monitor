@echo off
rem Builds BatteryHub.exe with MinGW-w64 (g++ and windres on PATH).
rem Every .cpp file in src\ and src\drivers\ is compiled, so a new driver needs no change here.
rem Usage: build.bat [--no-make] [version] [channel]
rem Uses make if available, otherwise plain g++ (or with --no-make).
setlocal enabledelayedexpansion
cd /d "%~dp0"
set "USE_MAKE=1"
if /i "%~1"=="--no-make" (
    set "USE_MAKE="
    shift
)
for %%t in (g++ windres) do where %%t >nul 2>&1 || (
    echo %%t was not found on PATH. Install MinGW-w64 and add its bin folder to PATH, e.g. C:\msys64\mingw64\bin.
    exit /b 1
)
rem Notify early if the exe is running
if exist BatteryHub.exe 2>nul (>>BatteryHub.exe echo off) || (
    echo Cannot write BatteryHub.exe. If it is running from this folder, quit it first.
    exit /b 1
)
if not exist build mkdir build
set "APP_VERSION=%~1"
if not defined APP_VERSION set "APP_VERSION=0.0.0"
set "APP_CHANNEL=%~2"
if not defined APP_CHANNEL set "APP_CHANNEL=dev"
if not defined USE_MAKE goto GCC
rem The Makefile needs sh too
for %%t in (make sh) do where %%t >nul 2>&1 || (
    echo %%t was not found on PATH, so building with plain g++. MSYS2 has it in C:\msys64\usr\bin.
    goto GCC
)
echo Building with make. Use --no-make for plain g++.
make -j%NUMBER_OF_PROCESSORS% "VERSION=%APP_VERSION%" "CHANNEL=%APP_CHANNEL%" || exit /b 1
echo Built BatteryHub.exe
exit /b 0

:GCC
powershell.exe -NoProfile -ExecutionPolicy Bypass -File scripts\generate-version.ps1 -Version "%APP_VERSION%" -Channel "%APP_CHANNEL%" || exit /b 1
rem Every lang\*.txt is a built-in UI language: joined into one resource, each after an "@file <name>" line.
(for %%f in (lang\*.txt) do (echo @file %%~nf& type "%%f"& echo.)) > build\languages.txt
windres -i res\app.rc -o build\app_res.o --include-dir res --include-dir build || exit /b 1
set SOURCES=
for %%f in (src\*.cpp src\drivers\*.cpp) do set SOURCES=!SOURCES! %%f
echo Compiling every source file, one at a time. This takes several minutes and prints nothing until it is done.
g++ -std=c++17 -Os -municode -mwindows -static -s -ffunction-sections -fdata-sections -Wl,--gc-sections ^
    -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -Wall -Wno-missing-field-initializers ^
    !SOURCES! ^
    build\app_res.o -o BatteryHub.exe ^
    -lhid -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lcomctl32 -lgdi32 -lruntimeobject -lws2_32 -lwinhttp -lbcrypt -lversion -lbluetoothapis -ld3d11 -ldxgi -ld2d1 -ldcomp -ldwmapi || exit /b 1
echo Built BatteryHub.exe
