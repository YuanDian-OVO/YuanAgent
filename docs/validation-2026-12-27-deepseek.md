# 2026-12-27 DeepSeek 真实服务最小回归

## 范围与基线

- 代码基线：`main` 的 `d4d4e35`；发布标签 `v1.1.0` / 成品保持不变。
- 环境：Windows 11 家庭版中文版，内部版本 26300，x64；使用隔离的临时工作区和 `read-only` 权限。未修改用户日常配置或会话。
- 端点：`https://api.deepseek.com/chat/completions`，模型 `deepseek-flash`，`openai` 兼容流式工具调用协议。
- 这是**当前 Windows 上的真实服务核心链路**证据：临时探针直接编译项目源码，并调用原有 `requestThread`、`makeProtocolRequest`、WinHTTP 传输、SSE 解析及 `executeTool`。它不是独立 Windows 7 实机认证，也不是已发布 GUI 成品的完整操作录像；本轮 CUA 文本输入被 Windows 前台保护拦截（`USER_ACTIVE` / `FOREGROUND_DENIED`），未算通过。

## 最小操作与结果

1. 隔离工作区只放一份 `seed.txt`，内容为 `YUAN_AGENT_REAL_OK_7f3a`；探针设权限 `read-only`。
2. 用测试凭据经 `127.0.0.1` 临时预算保护代理请求真实 DeepSeek。提示要求模型调用 `read_file` 读取 `seed.txt`，只回复该文件里的完整字符串。
3. 第一次 HTTP 200 返回工具调用 `read_file`；项目工具层读取文件，`toolCount=1`，工具日志为 `read_file {"path": "seed.txt"}`，随后结果包含种子值。
4. 第二次 HTTP 200 返回最终回答 `YUAN_AGENT_REAL_OK_7f3a`（17 字符）。项目循环共 1,078 ms 完成；`ok=true`、`errorKind=0`、`messageCount=4`，没有权限拒绝或工具错误。
5. 账户余额调用前记录为 CNY 9.38，结束后仍显示 CNY 9.38；余额只保留两位小数，未观察到可分辨扣款。费用由返回的 usage 估算，见下。

## 费用与保护上限

- 预算保护在请求前设置：最多 4 次上游请求、每次 `max_tokens=768`、累计序列化输入上限 120,000 字节、`thinking: disabled`。最多 4 次请求均达上限时，按 1 USD≈7.2 CNY、DeepSeek Flash 周日 off-peak 的输入 miss 0.15 USD/M 与输出 0.60 USD/M 保守估算约 **CNY 0.143**，低于用户给的 0.2；其中输出总上限 4×768=3,072 tokens。将输入按 token≤UTF-8 字节数上界估计，缓存命中另计。
- 实际：仅 **2 次**上游请求，均 HTTP 200；输入合计 **995** tokens（第一次 466 全 miss；第二次 529 = 384 hit + 145 miss），输出合计 **51** tokens（38 + 13），总计 **1,046** tokens；没有触发保护拒绝。
- 按上述 off-peak 费率把全部 995 个输入 token 都按未命中计：`995×0.15/1,000,000 + 51×0.60/1,000,000 = 0.00017985 USD`，约 **CNY 0.0013**。即使按更高标准费率估算也远低于 0.2。因为余额只显示两位小数，不能据此宣称精确账单。
- 为了费用保护，代理覆盖了 `max_tokens` 并显式关闭该次 thinking；因此本证据验证的是真实服务下的工具选择、调用、结果回传和最终回答，没有覆盖发布版默认推理字段配置或推理显示。

## 原始脱敏证据（手写于临时文件，删除前转存）

`live-evidence.json`：

```json
{
  "ok": true,
  "toolCount": 1,
  "toolReadSeed": true,
  "answerHasSeed": true,
  "elapsedMs": 1078,
  "messageCount": 4,
  "errorKind": 0,
  "httpStatus": 0,
  "reasoningCharacters": 0,
  "answer": "YUAN_AGENT_REAL_OK_7f3a",
  "toolLog": ["read_file {\"path\": \"seed.txt\"}\r\nYUAN_AGENT_REAL_OK_7f3a"]
}
```

`guard-state` 摘要（只含时间、状态、计数、usage，不含请求正文、响应正文、授权头或密钥）：

```json
{
  "policy": {
    "maxRequests": 4,
    "maxOutputTokensPerRequest": 768,
    "maxTotalSerializedInputBytes": 120000,
    "thinking": "disabled",
    "upstream": "https://api.deepseek.com/chat/completions"
  },
  "requests": [
    {"n":1,"model":"deepseek-flash","inputBytes":1313,"messageCount":1,"toolNames":["read_file","list_directory","search_files"],"upstreamStatus":200,"usage":{"prompt_tokens":466,"completion_tokens":38,"total_tokens":504,"prompt_cache_hit_tokens":0,"prompt_cache_miss_tokens":466},"outcome":"completed"},
    {"n":2,"model":"deepseek-flash","inputBytes":1595,"messageCount":3,"toolNames":["read_file","list_directory","search_files"],"upstreamStatus":200,"usage":{"prompt_tokens":529,"completion_tokens":13,"total_tokens":542,"prompt_cache_hit_tokens":384,"prompt_cache_miss_tokens":145},"outcome":"completed"}
  ],
  "denials": []
}
```

开始于 2026-12-27 11:06:49（Asia/Shanghai），第二次响应结束于 11:06:50.099（Asia/Shanghai）。临时探针、代理、密钥环境变量、隔离工作区和日志都是未入库的验证材料，验证后清理；测试密钥没有写入项目文件、会话记录或证据。密钥曾用于本次测试并提供给助手，建议验证完成后在服务商控制台撤销或轮换。

## 仍未验证

- 合法隔离 Windows 7 SP1 x86 环境中的适用 TLS 更新、从公开 Release 启动、完整 GUI 交互、Win7 桌面输入/截图/剪贴板。
- 发布 GUI 成品在真实收费服务上的完整交互链路，以及默认推理配置/真实 reasoning 字段和显示。
- 真实服务的所有协议、异常网络、长对话、费用上限与长期稳定性；离线回归、本地模拟和本次单次真实验证不等于覆盖这些范围。
