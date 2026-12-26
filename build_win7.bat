@echo off
setlocal
pushd "%~dp0"
rem Use a 32-bit MinGW-w64 MSVCRT compiler.  Set WIN7_GXX to its g++.exe
rem path when it is not the default g++ on PATH.  Do not build with UCRT:
rem api-ms-win-crt-*.dll is not part of an unmodified Windows 7 install.
if not defined WIN7_GXX set "WIN7_GXX=g++"

set "WIN7_TARGET="
for /f "delims=" %%A in ('""%WIN7_GXX%" -dumpmachine" 2^>nul') do set "WIN7_TARGET=%%A"
echo %WIN7_TARGET% | findstr /i /r "^i686-" >nul
if errorlevel 1 (
  echo Build stopped: expected an i686 32-bit compiler, found "%WIN7_TARGET%".
  echo Set WIN7_GXX to the i686-w64-mingw32 MSVCRT bin\g++.exe.
  popd
  exit /b 1
)
"%WIN7_GXX%" -dM -E -x c++ nul 2>nul | findstr /i /r "_UCRT" >nul
if not errorlevel 1 (
  echo Build stopped: this i686 compiler targets UCRT, which Win7 lacks.
  echo Use a MinGW-w64 MSVCRT toolchain instead.
  popd
  exit /b 1
)

for %%I in ("%WIN7_GXX%") do if exist "%%~dpIwindres.exe" set "WIN7_WINDRES=%%~dpIwindres.exe"
if not defined WIN7_WINDRES set "WIN7_WINDRES=windres"
"%WIN7_WINDRES%" --target=pe-i386 -i yuanagent.rc -o yuanagent-res.o
if errorlevel 1 (
  echo Resource build failed.
  popd
  exit /b 1
)

"%WIN7_GXX%" -std=c++11 -Os -fno-exceptions -fno-rtti ^
  -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables ^
  -s -static -static-libgcc -static-libstdc++ -mwindows ^
  -Wl,--gc-sections -Wl,--subsystem,windows:5.02 ^
  "%~dp0yuanagent.cpp" "%~dp0yuanagent-res.o" -o "%~dp0YuanAgent.exe" ^
  -lwinhttp -lshell32 -lole32 -lgdiplus -lgdi32 -lcomctl32 -lcrypt32 -lcomdlg32
if errorlevel 1 (
  echo Build failed.
  popd
  exit /b 1
)
echo Built YuanAgent.exe with %WIN7_TARGET% ^(MSVCRT^)
popd
endlocal
