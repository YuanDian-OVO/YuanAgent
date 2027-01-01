@echo off
setlocal
pushd "%~dp0"
rem Standalone UI preview only. This does not rebuild or replace YuanAgent.exe.
if not defined WIN7_GXX set "WIN7_GXX=D:\yuanagent-toolchain\mingw32\mingw32\bin\g++.exe"
if not exist "%WIN7_GXX%" set "WIN7_GXX=g++"

set "WIN7_TARGET="
for /f "delims=" %%A in ('""%WIN7_GXX%" -dumpmachine" 2^>nul') do set "WIN7_TARGET=%%A"
echo %WIN7_TARGET% | findstr /i /r "^i686-" >nul
if errorlevel 1 (
  echo Build stopped: expected an i686 32-bit compiler, found "%WIN7_TARGET%".
  popd
  exit /b 1
)
"%WIN7_GXX%" -dM -E -x c++ nul 2>nul | findstr /i /r "_UCRT" >nul
if not errorlevel 1 (
  echo Build stopped: UCRT is not part of an unmodified Windows 7 install.
  popd
  exit /b 1
)

"%WIN7_GXX%" -std=c++11 -Os -fno-exceptions -fno-rtti ^
  -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables ^
  -finput-charset=UTF-8 -s -static -static-libgcc -static-libstdc++ -mwindows -municode ^
  -Wl,--gc-sections -Wl,--subsystem,windows:5.02 ^
  "%~dp0demo_main.cpp" -o "%~dp0YuanAgent-UI-Demo.exe" ^
  -lgdiplus -lgdi32 -luser32 -lole32 -luuid
if errorlevel 1 (
  echo UI demo build failed.
  popd
  exit /b 1
)
echo Built YuanAgent-UI-Demo.exe with %WIN7_TARGET% ^(MSVCRT^)
popd
endlocal
