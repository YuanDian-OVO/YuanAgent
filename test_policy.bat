@echo off
setlocal

REM Build and run the offline policy checks. This never calls the API.
if not defined WIN7_GXX set "WIN7_GXX=g++"
set "AGENT_TEST_EXE=%~dp0YuanAgent-policy-tests.exe"

"%WIN7_GXX%" -std=c++11 -Os -DAGENT_POLICY_TESTS -mconsole -fno-exceptions -fno-rtti ^
  -ffunction-sections -fdata-sections -fno-asynchronous-unwind-tables -fno-unwind-tables ^
  -static -static-libgcc -static-libstdc++ -Wl,--gc-sections "%~dp0yuanagent.cpp" ^
  -o "%AGENT_TEST_EXE%" -lwinhttp -lshell32 -lole32 -lgdiplus -lgdi32 -lcomctl32 -lcrypt32 -lcomdlg32
if errorlevel 1 exit /b 1

"%AGENT_TEST_EXE%"
set "TEST_EXIT=%ERRORLEVEL%"
del /q "%AGENT_TEST_EXE%" 2>nul
exit /b %TEST_EXIT%
