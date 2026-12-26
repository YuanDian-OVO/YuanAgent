@echo off
rem Isolated promo demo instance: DeepSeek official API, model deepseek-flash.
rem Uses its own config dir so the user's real settings are never touched.
set "AGENT_CONFIG_DIR=D:\deepseek hardness\win7agent\promo\demo\data"
set "AGENT_DEFAULT_WORKSPACE=D:\YuanAgent-Demo"
set "DEEPSEEK_API_KEY=sk-demo-official-endpoint-placeholder-000000"
set "AGENT_BASE_URL=https://api.deepseek.com/chat/completions"
set "AGENT_MODEL=deepseek-flash"
set "AGENT_API_PROTOCOL=openai"
start "" /D "D:\YuanAgent-Demo" "D:\deepseek hardness\win7agent\YuanAgent.exe"
