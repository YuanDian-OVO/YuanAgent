@echo off
setlocal
cd /d "%~dp0"
if "%WIN7_GXX%"=="" (
  if exist "D:\yuanagent-toolchain\mingw32\mingw32\bin\g++.exe" set "WIN7_GXX=D:\yuanagent-toolchain\mingw32\mingw32\bin\g++.exe"
)
if "%WIN7_GXX%"=="" (
  echo [env_check] Set WIN7_GXX to an i686-w64-mingw32 MSVCRT g++.exe first.
  echo [env_check] Example: set "WIN7_GXX=D:\yuanagent-toolchain\mingw32\mingw32\bin\g++.exe"
  exit /b 2
)
"%WIN7_GXX%" -std=c++11 -Os -static -s -mconsole -Wl,--major-subsystem-version=5 -Wl,--minor-subsystem-version=2 -o YuanAgentEnvCheck.exe env_check.cpp -lwinhttp
if errorlevel 1 (
  echo [env_check] Build failed.
  exit /b 1
)
echo Built YuanAgentEnvCheck.exe
endlocal
