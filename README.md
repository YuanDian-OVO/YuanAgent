# YuanAgent

面向 Windows 7 的最小化原生桌面 Agent。C++ 实现，调用系统自带的 WinHTTP 和 GDI+，不依赖 Python、Node.js 或额外的运行库 DLL。默认使用 DeepSeek，也可以接入支持工具调用的 OpenAI Chat、OpenAI Responses、Anthropic Messages 或 Gemini 原生 API。

![YuanAgent 主界面](docs/screenshot.webp)

## 工作区与 Agent 权限

每个会话单独保存工作区与权限；切换后只影响该会话后续的模型请求和工具调用。请求进行中不能切换，等本轮结束后再选择。设置只在本次运行期间保存，重启后恢复启动默认值。新会话继承启动默认值，不继承其他会话后来修改的值。

界面底部有三个选择器：

- **模型**：展开已保存的模型快捷列表，点击即可切换；也可在菜单中进入「管理模型…」手动填写。底部显示当前对话模型。
- **工作区**：点击后显示当前目录，可用「选择文件夹…」打开 Win7 原生文件夹选择框，或「恢复默认」返回启动目录。默认目录是进程当前目录；启动脚本和 `AGENT_DEFAULT_WORKSPACE` 环境变量可指定它。
- **权限**：三档限制，由程序在真正执行工具前校验，不只是写在提示词里。默认 `workspace-write`，可用 `AGENT_PERMISSION` 设置启动默认档。

| 界面选项 | API 名称 | 能做什么 |
| --- | --- | --- |
| 仅可查看 | `read-only` | 读取、列出目录、按名称搜索工作区内文件；拒绝写文件与 `run_command` |
| 工作区内修改 | `workspace-write` | 增加工作区内写文件；仍拒绝 `run_command` |
| 完全权限 | `danger-full-access` | 可读写任意本地路径，可用 `run_command` 执行 `cmd.exe` 命令 |

受限模式会规范化路径并检查是否仍在所选工作区内：阻止 `..`、前缀相似的兄弟目录、绝对外部路径、NTFS 备用数据流、UNC、盘符相对路径、保留设备名，以及工作区内的符号链接/目录联接（junction）穿越。工作区不存在或不可验证时默认拒绝访问。文件访问单次上限 256 KiB；目录搜索最多 12 层、最多返回 500 条；命令超时 60 秒、最多返回 256 KiB 输出。

**安全边界：** 这是程序级工具权限，不是操作系统沙箱或杀毒隔离。程序不会逐条弹确认框。`完全权限` 下命令直接用 `cmd.exe /c` 执行并继承启动程序的 Windows 账户权限（包括可用的管理员权限）。不要为了省事给不信任的模型输出开启完全权限。

## 界面与功能

- 对话模型可配置：默认 DeepSeek `deepseek-flash`，支持自定义地址、模型和四种 API 协议；最多连续 8 轮工具调用
- 多会话侧栏，可在运行期间新建和切换；每个会话独立选择工作区和权限
- 原生 DPI 感知：在 125%／150% 等系统缩放下按物理像素绘制文字和控件
- 启动默认最大化；标题栏有最小化、最大化／还原、关闭按钮；`F11` 进入／退出无边框全屏，`Esc` 退出全屏，`Ctrl+Enter` 发送
- 深紫色图形界面、回复区标题/列表/代码围栏轻量排版、复制上一条回复、清空对话
- 工具执行记录，本次运行最多保留 100 条
- 网络请求在后台线程运行，等待回复时窗口仍可操作
- 顶部文件名搜索可另选目录、填写关键词；文件工具本身仍受会话工作区和权限约束

## 其他 API / 模型

点击左下角的模型设置卡片，展开「高级设置」，选择 **API 协议**，填写 **API Key、API 地址、模型名称** 后保存。配置在下次请求生效；在当前 Windows 用户下加密保存，下次启动仍可使用。旧版保存的 OpenAI Chat 配置会继续工作。

「API 协议」依次切换：**自动识别 → OpenAI Chat → Responses API → Anthropic → Gemini**。选择一个协议后，程序按该协议构造路径、认证头、请求体和响应解析，并在多轮工具调用之间保留该协议的推理与工具调用历史。切换协议时，已识别的协议路径会自动改写，未知的自定义网关路径保持不变。自动识别会看 URL 的特征路径（`/chat/completions`、`/responses`、`/messages`、`:generateContent`）及常见官方域名；自定义接口不能识别时请手动指定协议。

保存 API 配置后，程序会在后台请求当前服务的模型列表（OpenAI 兼容和 Anthropic 通常为 `/v1/models`，Gemini 原生为 `/v1beta/models`），并把前 8 个模型（含当前模型）保存到左下角的模型菜单；也可随时点菜单里的「检测模型」刷新。服务未开放模型列表或检测失败时，状态栏会提示原因，并保留当前模型和手动填写方式。更换 API 地址或协议时会清除上一服务的模型快捷项。

![YuanAgent 多协议 API 设置](docs/api-settings.webp)

| API 协议 | 传输方式 | API 地址示例 | 填写说明 |
| --- | --- | --- | --- |
| OpenAI Chat（含 DeepSeek 等兼容接口） | `POST .../chat/completions`，`Authorization: Bearer` | `https://api.openai.com/v1`、`https://api.deepseek.com`、`https://openrouter.ai/api/v1`、`http://127.0.0.1:11434/v1` | 可填根地址或完整地址，常见根地址会补全；自定义网关路径原样保留 |
| OpenAI Responses API | `POST .../responses`，`Authorization: Bearer` | `https://api.openai.com/v1` | 程序会补 `/responses`；使用独立 `instructions`、`function_call`、`function_call_output`，保留并回传不透明的推理/调用项 |
| Anthropic Messages | `POST .../messages`，`x-api-key` + `anthropic-version: 2023-06-01` | `https://api.anthropic.com` 或完整 `.../v1/messages` | 系统提示、`tool_use`、`tool_result`、thinking 块及签名会按对应协议处理 |
| Gemini 原生 API | `POST .../models/{model}:generateContent`，`x-goog-api-key` | `https://generativelanguage.googleapis.com/v1beta` 或 `.../v1beta/models` | 也可直接填写完整 `:generateContent` 地址或含 `{model}` 的模板；模型名同时用于请求 URL，工具声明转为 `functionDeclarations`，保留 thought signature |

- 所选模型必须支持相应的 **工具/函数调用**；纯聊天模型可以对话，但不能操作文件或执行命令。
- 当前只实现非流式的文本输入/输出与工具调用循环；不包含音频、视频、视觉上传、MCP、联网搜索、流式输出或远程服务商特有的全部参数。
- API Key 仍需填写。程序按当前协议使用 Bearer、`x-api-key` 或 `x-goog-api-key`；不会把一个服务的 Key 自动转换给另一个服务。
- OpenAI Chat 的 DeepSeek 官方域名保留其推理字段；其他兼容域名发送标准工具历史，不附带 DeepSeek 专用字段。其他三种原生协议分别使用自己的思考/推理记录格式。

### API 配置保存与启动

- 首次启动且未配置 Key 时，会自动打开模型设置卡片；填好保存后即可对话。
- Key 通过当前 Windows 账户的 DPAPI 加密保存到 `%LOCALAPPDATA%\Win7DeepSeekAgent\settings.dat`（为兼容旧版保留原配置目录名；可用 `AGENT_CONFIG_DIR` 指定其他目录）；对话记录不写入 Key。界面上可更换或清除已保存的 Key。
- 启动时的 `DEEPSEEK_API_KEY` / `AGENT_API_KEY`、`AGENT_BASE_URL`、`AGENT_MODEL` 仍可用于预配置；**如果已有保存的界面配置，它会覆盖这几个环境变量**。界面清除保存的配置后回到环境变量/默认值。
- 不要把真实 API Key 写进批处理脚本、文档或提交到 Git；仓库中的 `run_yuanagent.bat` 只提供注释掉的占位示例。

## 构建

需要 **32 位 MinGW-w64 MSVCRT** 工具链（不能使用 UCRT 版，否则产物会依赖 Win7 通常缺少的 `api-ms-win-crt-*.dll`）。

```bat
set "WIN7_GXX=D:\path\to\mingw32\bin\g++.exe"
build_win7.bat
```

脚本输出同目录的 `YuanAgent.exe`。使用 `-std=c++11 -Os`、函数段回收、`-static`、`-s` 与 `-mwindows` 生成无控制台窗口的最小单文件。**不启用 LTO**：GCC 16.2.0 `-flto` 出现了 `lto-wrapper`／`symtab.cc:26` 相关编译失败，因此保留稳定的非 LTO 构建。

当前交付为 Win32 PE32（x86）GUI 程序，子系统版本 5.02，约 **1.21 MiB**。可运行于 32 位 Win7 和 64 位 Win7 的 WOW64。依赖系统 DLL：`KERNEL32`、`USER32`、`GDI32`、`gdiplus`、`msvcrt`、`ole32`、`SHELL32`、`COMCTL32`、`WINHTTP`、`CRYPT32`。没有需要随包分发的运行时 DLL。

## 离线权限测试

`test_policy.bat` 编译并运行 89 项离线检查，不需要 API key，不发起网络请求。覆盖三档工具广告、只读读写/列目录/搜索、工作区内外写入、路径穿越、前缀兄弟目录、NTFS ADS、设备名、目录联接越界、失效工作区默认拒绝、`run_command` 开关与实际落地结果，以及 API 地址规范化、非 DeepSeek 请求字段兼容、响应解析、四种原生协议的请求/响应/工具往返和模型列表地址/响应解析。测试使用可执行文件目录下的临时目录并在结束时清理。

```bat
set "WIN7_GXX=D:\path\to\mingw32\bin\g++.exe"
test_policy.bat
```

## 运行

双击 `run_yuanagent.bat`，或直接运行 `YuanAgent.exe` 后在界面里配置 API。启动脚本可用 `AGENT_DEFAULT_WORKSPACE` 指定默认可信工作区的绝对路径（不设置时为启动时的工作目录）。

```bat
set "AGENT_API_KEY=your-api-key"
set "AGENT_BASE_URL=https://api.openai.com/v1"
set "AGENT_MODEL=gpt-4.1-mini"
rem 可选：set "AGENT_API_PROTOCOL=auto|openai|responses|anthropic|gemini"
rem 可选：set "AGENT_PERMISSION=read-only" / workspace-write / danger-full-access
rem 可选：set "AGENT_DEFAULT_WORKSPACE=D:\projects\my-project"
YuanAgent.exe
```

也兼容 `DEEPSEEK_API_KEY` 环境变量。`AGENT_API_PROTOCOL` 可选 `auto`、`openai`、`responses`、`anthropic`、`gemini`；已保存的界面配置会覆盖这些环境变量，旧的无协议字段配置按自动识别处理。程序不会发起真实 API 收费请求做自测。

## Win7 注意事项

1. Win7 需安装支持 TLS 1.2 的系统更新；未更新时现代 HTTPS API 可能连接失败。
2. 已在构建环境检查 PE 架构、子系统版本、导入表与原生界面，并用本地模拟服务验证四种协议的实际 WinHTTP 请求、认证头、工具执行、结果回传和最终回答；尚未在独立 Win7 虚拟机或真实收费 API 上做端到端回归。首次在目标机使用仍应确认 TLS 1.2 更新和网络可达。
3. 工具由模型生成的结构化 function call 触发；受限操作的实际拦截在 C++ 工具执行层，权限切换后会重建该会话的工具列表和系统提示。
4. 会话列表、工具记录与各会话的工作区/权限选择仅保存在内存，重启不恢复。
5. 未接入 Harness 的登录插件、凭据库、联网搜索服务、桌面自动化、计划任务、图像/视频服务或 sub-agent 后端；独立的 DeepSeek API key 不能提供这些 Harness 服务。
