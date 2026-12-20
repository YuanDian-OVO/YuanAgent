@echo off
setlocal
rem Configure an API key in YuanAgent's settings, or set AGENT_API_KEY below.
rem Do not put a real API key in a file that you share or commit to Git.
rem set "AGENT_API_KEY=your-api-key"
rem set "AGENT_BASE_URL=https://api.deepseek.com/chat/completions"
rem set "AGENT_MODEL=deepseek-flash"
start "" "%~dp0YuanAgent.exe"
endlocal
