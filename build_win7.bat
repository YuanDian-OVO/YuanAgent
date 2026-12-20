@echo off
setlocal
rem Use a 32-bit MinGW-w64 MSVCRT compiler.  Set WIN7_GXX to its g++.exe
rem path when it is not the default g++ on PATH.  Do not build with UCRT:
rem api-ms-win-crt-*.dll is not part of an unmodified Windows 7 install.
if not defined WIN7_GXX set "WIN7_GXX=g++"

"%WIN7_GXX%" -std=c++11 -Os -fno-exceptions -fno-rtti ^
  -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables ^
  -s -static -static-libgcc -static-libstdc++ -mwindows ^
  -Wl,--gc-sections -Wl,--subsystem,windows:5.02 ^
  "%~dp0yuanagent.cpp" -o "%~dp0YuanAgent.exe" ^
  -lwinhttp -lshell32 -lole32 -lgdiplus -lgdi32 -lcomctl32 -lcrypt32
if errorlevel 1 (
  echo Build failed.
  echo Set WIN7_GXX to an i686-w64-mingw32 MSVCRT g++.exe and try again.
  exit /b 1
)
echo Built YuanAgent.exe (Win7 x86, MSVCRT, no runtime DLLs)
endlocal
