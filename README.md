# YuanAgent

面向 Windows 7 的原生桌面 Agent。C++ 实现，调用系统自带的 WinHTTP、Win32 和 GDI+，不依赖 Python、Node.js 或额外的运行库 DLL。默认使用 DeepSeek，也可以接入支持工具调用的 OpenAI Chat、OpenAI Responses、Anthropic Messages 或 Gemini 原生 API。除文件操作外，完全权限下可以使用后台任务、桌面应用与鼠标键盘、剪贴板、截图、网页读取和文件下载工具。

![YuanAgent UI-v2 界面](docs/validation-2027-01-01-ui-v2-copy.png)

当前发布：[YuanAgent v1.3.0](https://github.com/YuanDian-OVO/YuanAgent/releases/tag/v1.3.0)。下载主程序、便携 ZIP、环境检测程序和 SHA-256 校验文件。本版以 UI-v2 更新界面与交互，保留 `v1.2.0` 的文件备份与撤销；上一版及更早的发布成品保持不变。

## 工作区与 Agent 权限

每个会话单独保存工作区与权限；切换后只影响该会话后续的模型请求和工具调用。请求进行中不能切换，等本轮结束后再选择。会话、消息、工具记录和各会话的工作区/权限会自动保存到本机，下次启动继续读取。新会话继承启动默认值，不继承其他会话后来修改的值。

界面底部有三个选择器：

- **模型**：模型按 API 服务分组显示；点击任一服务的模型即可切换到该服务及其模型，也保留「管理模型…」入口。底部显示当前生效服务的模型。
- **工作区**：点击后显示当前目录，可用「选择文件夹…」打开 Win7 原生文件夹选择框，或「恢复默认」返回启动目录。默认目录是进程当前目录；启动脚本和 `AGENT_DEFAULT_WORKSPACE` 环境变量可指定它。
- **权限**：三档限制，由程序在真正执行工具前校验，不只是写在提示词里。默认 `workspace-write`，可用 `AGENT_PERMISSION` 设置启动默认档。

| 界面选项 | API 名称 | 能做什么 |
| --- | --- | --- |
| 仅可查看 | `read-only` | 读取、列出目录、按名称搜索工作区内文件；拒绝写文件与 `run_command` |
| 工作区内修改 | `workspace-write` | 增加工作区内写文件；仍拒绝 `run_command` |
| 完全权限 | `danger-full-access` | 可读写任意本地路径，可用 `run_command` 执行命令，以及使用后台任务、桌面、剪贴板和联网工具 |

受限模式会规范化路径并检查是否仍在所选工作区内：阻止 `..`、前缀相似的兄弟目录、绝对外部路径、NTFS 备用数据流、UNC、盘符相对路径、保留设备名，以及工作区内的符号链接/目录联接（junction）穿越。工作区不存在或不可验证时默认拒绝访问。`read_file` / `write_file` 单次上限 256 KiB，`edit_file` 上限 8 MiB；目录搜索最多 12 层、最多返回 500 条；`run_command` 超时 60 秒、最多返回 256 KiB 输出。

**安全边界：** 这是程序级工具权限，不是操作系统沙箱或杀毒隔离。程序不会逐条弹确认框。`完全权限` 下由 `cmd.exe /D /S /C` 执行；UTF-8 代码页由批处理外层设置，外层引号保护整条命令中的 `&`、`|`、`>` 和嵌套引号。命令、桌面输入和文件操作继承启动程序的 Windows 账户权限；UIPI 仍会阻止向更高完整性级别窗口发送模拟输入。网络工具可访问内外网主机，使用系统 HTTP 代理规则。不要给不信任的模型输出开启完全权限。

## 工具与结果

模型通过各协议原生的函数调用格式使用工具；程序按当前会话权限动态生成工具声明，并在执行前再次校验权限、字段和路径。工具参数使用 JSON 对象；其中数字、坐标、布尔值和枚举也按声明的字符串类型填写（如 `"true"`、`"500"`）。

| 工具组 | 权限 | 功能与边界 |
| --- | --- | --- |
| 读取与搜索 | 三档均可用，受工作区约束 | `read_file`：读取 UTF-8、带 BOM 的 UTF-16 或按系统 ANSI 代码页回退的文本，识别二进制/过大的文件；`list_directory`；`search_files` |
| 写入、编辑与删除 | `workspace-write` / `danger-full-access` | `write_file`（覆盖写）、`edit_file`（按字面文本替换，多处匹配需 `replace_all:"true"`）、`create_directory`、`copy_file`、`move_file`、`delete_path`（永久删除，非空目录递归需明确开启） |
| 命令与后台任务 | `danger-full-access` | `run_command` 同步等待；`start_process` 启动无终端输入的后台任务；`get_process` 查看状态、退出码与最近 stdout/stderr；`list_processes`；`stop_process` 结束任务及其子进程 |
| 桌面应用与控制 | `danger-full-access` | `launch_application` 启动可执行文件或系统关联的应用；`list_windows` / `activate_window` 查找并尝试置前；`read_clipboard` / `write_clipboard`；`screenshot` 保存整个虚拟桌面为 PNG；`mouse_move`、`mouse_click`、`mouse_drag`、`press_key`、`type_text` 向桌面发送输入 |
| 网络读取 | `danger-full-access` | `fetch_url`：原生 WinHTTP GET，跟随重定向，返回按 UTF-8 边界安全截断的文本；`download_file`：下载到当前会话可写路径，默认不覆盖已有文件，失败删除临时文件 |

- 后台任务在本次应用进程中跟踪，最多 64 个（包含已退出的任务），不是 Windows 服务。输出写入临时目录，`get_process` 每路最多取最近 32 KiB；应用关闭时不会强制结束仍在运行的独立后台任务。
- 截图是 GDI+ 生成的位图文件，不含语义化的控件树；鼠标键盘工具不会自动确认目标窗口，模型需要先列出/激活窗口并核对坐标或截图。受保护窗口、锁屏、UAC 安全桌面或远程桌面断开时，系统可能拒绝激活、截图或模拟输入。
- `download_file` 默认上限 64 MiB，可用 `max_bytes` 设为 1 至 512 MiB；有 `Content-Length` 时先检查，流式响应在超过上限时中止并清理未完成文件。`fetch_url` 默认返回最多 256 KiB，可设为 1 至 4 MiB；底层桌面 GET 响应体最多接收 4 MiB，更大内容应下载到文件。
- **文件改动可撤销**：同一轮任务中的 `write_file`、`edit_file`、`copy_file`、`move_file`、`delete_path`、`create_directory` 会先保存原文件／目录到 `%LOCALAPPDATA%\Win7DeepSeekAgent\file-history`（可用 `AGENT_FILE_HISTORY_DIR` 指定另一个根目录）。任务完成后，顶部会显示可撤销的改动数，点击打开应用内的「撤销本次文件改动」对话框：列出受影响路径，默认不撤销；确认时由历史层重新核对当前文件和目录，发现之后又被修改便整体停止并保留现场。成功后顶部显示「文件改动已撤销」并刷新状态，冲突或恢复失败会在对话框中说明且不改文件。备份单次最多 64 MiB／50,000 项，含重解析点或不支持的项会使对应工具在改动前失败。只覆盖这些本机文件工具，不包括命令、桌面工具、下载、用户手工操作、其他程序或 Git；多个已完成事务的备份会保留，目前界面只提供最近一次撤销。内部格式可能随版本变化，不应把历史目录当作长期备份；重要文件仍应使用版本控制。
- 文件修改仍按原工具的原子替换／写入路径执行，备份硬链接优化只影响备份副本，不是对 NTFS 硬链接或元数据（ACL、时间戳等）的完整快照；回退能力以受支持的文件和目录内容为准。

## 界面与功能

- 多个 API 服务可分别配置：每个服务有自己的名称、Key、地址、协议、当前模型和可用模型列表，最多保存 8 个服务；默认 DeepSeek `deepseek-flash`，支持自定义地址、模型和四种 API 协议；最多连续 8 轮工具调用
- 思考与回答分开显示：模型返回的推理文本会保留在会话中，最终回答下方提供「查看思考过程／收起思考过程」；多轮工具调用的思考按轮次归到该回答下，出错前的思考也有入口。思考展示最多 60,000 个字符，超出会明确提示；没有展示未被服务返回的隐藏推理，也不会在本地伪造思考内容
- 多会话侧栏，可新建、切换并恢复已保存的会话；每个会话独立选择工作区和权限
- 会话检索与备份：侧栏 **「搜索会话」**（`Ctrl+Shift+F`）在全部会话的标题、消息正文、思考过程、工具记录和错误信息中实时查找，显示带上下文的匹配和来源；用 ↑/↓ 选择、Enter 切换并打开对应会话。查询最多 256 个字符，最多保留前 200 条匹配，匹配总数和出现次数仍完整统计，界面会标明是否截断
- 侧栏 **「导出会话」**（`Ctrl+Shift+E`）只导出当前会话：**Markdown** 便于阅读与归档，保留正文、思考过程和工具记录，不写入隐藏系统提示、内部工具消息或原始响应；**JSON**（`format: yuanagent-session`，`version: 1`）另外包含会话元数据、错误信息及消息的原始响应字段。导出只使用会话白名单字段，不读取 API 配置，不序列化界面保存的 API 密钥；不会修改当前会话或保存的会话文件。它不会自动脱敏你在对话中自行写入的敏感文本，请妥善保管导出文件。内容上限为 32 MiB，通过系统保存对话框选择路径，覆盖已有文件前会确认
- 原生 DPI 感知：在 125%／150% 等系统缩放下按物理像素绘制文字和控件
- 启动默认最大化；标题栏有最小化、最大化／还原、关闭按钮；`F11` 进入／退出无边框全屏，`Esc` 退出全屏；`Enter` 发送、`Shift+Enter` 换行，`Ctrl+Enter` 也可发送。输入框固定显示两行，较长草稿可用滚轮查看上下内容，发送/换行键仍作用于整份草稿
- 中性炭黑工作台与蓝色强调；左侧最近会话，中间为对话，底部为工作区/模型/权限选择器；回复区保留标题、列表和代码围栏的轻量排版，仍可清空对话
- 逐条复制：每条用户消息、助手回答和失败请求卡都有自己的「复制」入口。消息复制未经渲染的原文（助手保留原始 Markdown 源文），失败卡复制完整错误文本；不复制隐藏系统提示或其他消息
- 工具执行记录随会话保存，每个会话保留最近 100 条。点击顶部「工具」打开只读的当前会话执行记录：左侧是调用列表和成功/失败状态，右侧按字段显示调用参数与返回结果；支持 ↑/↓ 选择、PgUp/PgDn 和滚轮滚动、Esc 关闭，过长记录会标注截断
- 顶部文件改动入口在最近一次任务留下可恢复的文件改动时显示路径改动数与箭头；点击后显示受影响路径和说明，默认选项为「暂不撤销」。成功后恢复原内容并刷新状态；若文件已有新改动，则显示冲突并保持不变。历史位于当前 Windows 用户的本机应用数据中，不随会话导出
- 网络请求在后台线程运行，等待回复时窗口仍可操作
- 顶部文件名搜索可另选目录、填写关键词；文件工具本身仍受会话工作区和权限约束
- 长对话发送前会自动压缩请求上下文：完整对话仍保存在本地会话中，发送给模型的早期历史变为有界摘要，优先保留系统指令、最新消息和成对的工具调用/结果；当前请求的文本预算为 96 KiB，历史摘要不超过 2 KiB
- 输入 `@` 可按名称搜索并引用工作区文件或文件夹：继续输入筛选，↑/↓ 选择，Enter/Tab 插入，Esc 关闭；也可以把文件或文件夹拖进窗口加入引用。引用以 `@"路径"` 的形式插入（工作区内的项目用相对路径），但只传递路径，不自动把文件全文放进上下文；模型需要时再通过文件工具读取，并继续受工作区和权限约束
- 请求使用流式响应并兼容非流式回退：逐步累积回答、工具调用参数和协议特定的推理字段，完成后再按最终文本渲染，不做逐字增量显示。SSE 数据不完整、被截断或只有错误事件时，不会把半截内容当成功回答
- 请求失败按真实原因显示：HTTP 状态与服务端原始错误、WinHTTP 连接/超时错误、TLS 1.2 启用失败、空响应、不可解析的响应或体积保护，不再统一显示为「错误码 13」。普通请求最多读取 4 MiB，兼容接收 SSE 事件流时最多读取 16 MiB。聊天中的原始错误响应默认显示前 8000 个字符，并注明总长度和是否截断；流式请求中途报错时保留并展示完整原始响应（包括已收到的事件和帧头），不只显示触发错误的最后一个事件。模型检测失败的摘要最多在模型菜单内显示 7 行、每行最多 60 列，并提示是否还有更多内容

## 其他 API / 模型

点击 **API 设置**，可在卡片左侧用「添加」建立最多 8 个命名服务，并分别填写该服务的 **API 协议、API Key、API 地址和模型名称**。点击「保存」后生效；每个服务的配置独立保存，在当前 Windows 用户下加密保存，下次启动仍可使用。旧版保存的单个 API 配置会继续工作。

「API 协议」依次切换：**自动识别 → OpenAI Chat → Responses API → Anthropic → Gemini**。每个服务保存并使用自己的协议、地址和密钥；选择一个协议后，程序按该协议构造路径、认证头、请求体和响应解析，并在多轮工具调用之间保留该协议的推理与工具调用历史。切换协议时，已识别的协议路径会自动改写，未知的自定义网关路径保持不变。自动识别会看 URL 的特征路径（`/chat/completions`、`/responses`、`/messages`、`:generateContent`）及常见官方域名；自定义接口不能识别时请手动指定协议。

编辑某张服务卡片时，点击 **「获取可用模型」** 会使用该卡片当前填写的密钥、地址和协议请求模型列表（OpenAI 兼容和 Anthropic 通常为 `/v1/models`，Gemini 原生为 `/v1beta/models`），并把最多 8 个模型（含当前模型）加入该服务的模型列表。**「测试连接」** 检查同一服务的列表接口是否可用；也可随时点模型菜单里的「检测模型」刷新当前服务。请求在后台运行，不会自动假定原协议或借用另一个服务的密钥。服务未开放模型列表或检测失败时，会显示原因并保留当前模型和手动填写方式；获取或测试期间可取消，取消不会替换已经生效的配置。

每个服务可独立更换地址、协议和模型；在模型菜单选择另一个服务的模型时，会同时切换之后实际请求使用的服务、密钥、地址和协议。服务卡片的添加、删除和选择属于草稿操作，点击「保存」才提交；「取消」丢弃草稿，不改变已生效的服务。保存失败时保留原有有效配置。

| API 协议 | 传输方式 | API 地址示例 | 填写说明 |
| --- | --- | --- | --- |
| OpenAI Chat（含 DeepSeek 等兼容接口） | `POST .../chat/completions`，`Authorization: Bearer` | `https://api.openai.com/v1`、`https://api.deepseek.com`、`https://openrouter.ai/api/v1`、`http://127.0.0.1:11434/v1` | 可填根地址或完整地址，常见根地址会补全；自定义网关路径原样保留 |
| OpenAI Responses API | `POST .../responses`，`Authorization: Bearer` | `https://api.openai.com/v1` | 程序会补 `/responses`；使用独立 `instructions`、`function_call`、`function_call_output`，保留并回传不透明的推理/调用项 |
| Anthropic Messages | `POST .../messages`，`x-api-key` + `anthropic-version: 2023-06-01` | `https://api.anthropic.com` 或完整 `.../v1/messages` | 系统提示、`tool_use`、`tool_result`、thinking 块及签名会按对应协议处理 |
| Gemini 原生 API | `POST .../models/{model}:generateContent`，`x-goog-api-key` | `https://generativelanguage.googleapis.com/v1beta` 或 `.../v1beta/models` | 也可直接填写完整 `:generateContent` 地址或含 `{model}` 的模板；模型名同时用于请求 URL，工具声明转为 `functionDeclarations`，保留 thought signature |

- 所选模型必须支持相应的 **工具/函数调用**；纯聊天模型可以对话，但不能操作文件或执行命令。
- 请求使用各协议对应的流式格式；网关忽略流式参数而返回普通 JSON 时仍能解析。界面在单轮完成后显示最终文本，不逐字回放；工具调用期间保留收到的推理及协议签名，用于后续轮次。不包含音频、视频、视觉上传、MCP、远程服务商搜索或全部可选参数；`fetch_url` 是独立工具，不等同于让模型服务执行联网搜索。
- API Key 仍需为正在使用的服务填写。程序按该服务的协议使用 Bearer、`x-api-key` 或 `x-goog-api-key`；不会把一个服务的 Key 自动转换给另一个服务。
- OpenAI Chat 的 DeepSeek 官方域名保留其推理字段；其他兼容域名发送标准工具历史，不附带 DeepSeek 专用字段。其他三种原生协议分别使用自己的思考/推理记录格式。

### API 配置保存与启动

- 首次启动且没有可用服务时，会自动打开 API 设置卡片；可用「添加」建立服务，或在旧版升级后继续编辑原有服务，填好保存后即可对话。
- 每个服务的 Key 都通过当前 Windows 账户的 DPAPI 加密保存到 `%LOCALAPPDATA%\Win7DeepSeekAgent\settings.dat`（为兼容旧版保留原配置目录名；可用 `AGENT_CONFIG_DIR` 指定其他目录）；标准目录不可写时，程序最后尝试可执行文件旁的 `.yuanagent-data\settings.dat`，便于受限账户和便携使用。文件仍用当前 Windows 账户的 DPAPI 加密，不保存明文 Key；对话记录不写入 Key。界面上可分别更换或清除每个服务的 Key。旧版单服务配置会迁移为兼容的服务卡片；损坏或被拒绝的更新不会覆盖原有有效文件。
- 会话保存在同一目录下的 `sessions.dat`（可用 `AGENT_SESSIONS_FILE` 指定完整路径）。文件含会话列表、对话文字、各会话工作区/权限和工具记录，**不是 DPAPI 加密文件**，依靠当前 Windows 账户的文件权限保护；与设置文件分开，不写入配置中的 API Key。写入带长度、版本与 CRC-32 校验，使用临时文件替换；保存失败时保留原文件并提示，损坏的会话文件不会被静默覆盖。
- 启动时的 `DEEPSEEK_API_KEY` / `AGENT_API_KEY`、`AGENT_BASE_URL`、`AGENT_MODEL` 仍可用于预配置；**如果已有保存的界面服务配置，它会覆盖这几个环境变量**。界面删除全部服务并保存后回到环境变量/默认值。
- 不要把真实 API Key 写进批处理脚本、文档或提交到 Git；仓库中的 `run_yuanagent.bat` 只提供注释掉的占位示例。

## 构建

需要 **32 位 MinGW-w64 MSVCRT** 工具链（不能使用 UCRT 版，否则产物会依赖 Win7 通常缺少的 `api-ms-win-crt-*.dll`）。

```bat
set "WIN7_GXX=D:\path\to\mingw32\bin\g++.exe"
build_win7.bat
```

脚本输出同目录的 `YuanAgent.exe`。使用 `-std=c++11 -Os`、函数段回收、`-static`、`-s` 与 `-mwindows` 生成无控制台窗口的最小单文件。**不启用 LTO**：GCC 16.2.0 `-flto` 出现了 `lto-wrapper`／`symtab.cc:26` 相关编译失败，因此保留稳定的非 LTO 构建。

构建脚本会检查编译器目标是否为 `i686-*` 且不是 UCRT；不满足时在编译前停止，避免误把 64 位/UCRT 产物当作 Win7 交付。`v1.3.0` 的 `YuanAgent.exe` 已用 **MinGW-W64 i686 MSVCRT GCC 16.2.0** 静态构建并核对：它是 **Win32 PE32（x86）GUI 程序，子系统版本 5.02，1,988,096 字节（约 1.90 MiB）**，SHA-256 `AD340C9AB94D27092C160CB981E189E774B38E95D1ADA3E29EB04423C5BEEB3D`。导入表为 `COMCTL32`、`COMDLG32`、`CRYPT32`、`GDI32`、`gdiplus`、`KERNEL32`、`msvcrt`、`ole32`、`SHELL32`、`USER32`、`WINHTTP`，没有 `api-ms-win-crt-*.dll`，不需要随包分发 GCC 运行时 DLL。

## 环境检测与修复

`YuanAgentEnvCheck.exe` 是配套的 Win7 兼容环境检测/修复程序（源码 `env_check.cpp`，构建 `build_env_check.bat` 用 `WIN7_GXX` 静态编译为 PE32 x86、控制台子系统 5.02、MSVCRT）。与 `YuanAgent.exe` 放在同一目录运行；它只依赖 Win7 自带的 `KERNEL32.dll`、`ADVAPI32.dll`、`msvcrt.dll`、`WINHTTP.dll`，不需额外运行库或配置文件，双击即可看到结果：

```bat
YuanAgentEnvCheck.exe                  :: 默认检测运行环境 + 构建环境，仅报告
YuanAgentEnvCheck.exe --runtime        :: 只查 Win7 运行环境
YuanAgentEnvCheck.exe --build          :: 只查 32 位 MSVCRT 构建环境
YuanAgentEnvCheck.exe --all --fix      :: 检测并自动修复可安全修复项
```

- **运行环境**：操作系统版本；Win7/Schannel 与 WinHTTP 的 TLS 1.2 开关（Win7 需 KB3140245）；环境变量 / IE / 机器级 WinHTTP 代理来源；`%LOCALAPPDATA%\Win7DeepSeekAgent`、便携降级目录 `.yuanagent-data`、`AGENT_CONFIG_DIR` / `AGENT_SESSIONS_FILE` / `AGENT_DEFAULT_WORKSPACE` 的可写性；`YuanAgent.exe` 的 PE32/x86/子系统 5.02/导入表（拒绝 UCRT、`api-ms-win-crt-*` 与额外运行库）。
- **构建环境**：`build_win7.bat` / `test_policy.bat` / `YuanAgent.exe` 是否齐全；按 `WIN7_GXX` → 已知工具链目录 → `PATH` 定位 `g++.exe`，实际编译并链接一个静态探针，验证产物为 `i686-w64-mingw32` 且导入 `msvcrt.dll`（排除 UCRT 版编译器）。
- **`--fix` 可自动完成**：以管理员身份写入 TLS 1.2 注册表（Schannel Client `Enabled=1`、`DisabledByDefault=0`；WinHTTP `DefaultSecureProtocols |= 0x800`）；主配置目录不可写时生成 `run_env.bat` 将 `AGENT_CONFIG_DIR` 指向便携目录；未设置 `WIN7_GXX` 时生成 `build_env.bat` 固化已验证的编译器路径。不自动修改系统代理，也不下载大型工具链；需管理员权限或 KB3140245 时给出确切命令。退出码 `0` 表示无失败项，`1` 表示仍有失败项，`2` 表示参数错误。

## 离线权限测试

`test_policy.bat` 编译并运行 **234 项离线检查**，不需要 API key；未设置额外测试变量时不发起网络请求。最终 i686 构建下实测 **234 项通过、0 失败**。覆盖三档工具声明与实际权限、读写/列目录/搜索、工作区内外写入、路径穿越、前缀兄弟目录、NTFS ADS、设备名、目录联接越界、失效工作区默认拒绝、`run_command` 开关与实际落地结果、带引号/管道/重定向的命令和 UTF-8 输出回退、编辑/复制/移动/删除/目录操作、后台任务启动/读取/停止、应用启动；还覆盖 API 地址规范化、非 DeepSeek 请求字段兼容、四种原生协议的请求/响应/工具往返、SSE 流式重组与错误回退、模型列表地址/响应解析、错误分类、原始错误展示（含完整流而非仅单事件）、成功/失败分类时不丢失同一底层缓冲区中的响应、截断、短窗口布局、模型诊断、长会话请求上下文压缩与工具调用/结果配对保护，以及文件引用的工作区边界、候选筛选、`@` 片段替换和拖放路径格式。会话搜索与导出另有 14 项检查：跨会话检索标题、正文、思考、工具记录和错误；排除隐藏系统提示及原始工具消息；大小写折叠、空查询、超长查询、匹配上限、长行的有界摘要与原匹配偏移；Markdown/JSON 转义、控制字节、空会话、安全代码围栏、保留思考与工具记录，以及 Markdown 不泄露隐藏系统提示。文件撤销回归覆盖首次创建、编辑、覆盖、复制、移动、递归删除、空目录、冲突时零改动、备份失败不改文件、大文件与条目上限、路径穿越拒绝，以及多步任务的整组恢复；`v1.2.0` 旧界面的真实窗口与本地模拟服务验收见历史记录 [文件撤销回归记录](docs/validation-2026-12-27-file-undo.md)。UI-v2 回归覆盖模型诊断在短窗中收缩、两行输入视口、滚轮查看的行边界，以及用户原文、助手 Markdown 源文、失败请求完整错误和无效复制索引的保护。测试使用可执行文件目录下的临时目录并在结束时清理测试程序。

设置 `YUANAGENT_MODEL_FETCH_TEST_URL` 指向受控的本地模拟接口时，同一测试套件还会运行 6 项真实 WinHTTP 检查（共 **240 项通过、0 失败**），覆盖两个服务各自使用不同密钥、成功获取模型、401 原始错误保留、空列表、损坏 JSON 与 HTTP 200 错误对象的分类；不会连接真实收费服务。

**UI-v2 实测（2027-01-01，`v1.3.0` 发布基线，不属于离线套件的自动发现检查）：** 当前 Windows 11、144 DPI 下运行最终 i686 构建，在隔离配置和本地无密钥会话夹具上通过真实窗口操作核对了逐条复制与剪贴板原文、失败卡完整文本及复制、两行输入框滚轮滚动，并实际打开工具记录列表/详情；最终程序大小、哈希、截图、操作与范围见 [UI-v2 发布基线验收记录](docs/validation-2027-01-01-ui-v2.md)。这是当前 Windows 的验收，不是独立 Win7 或真实收费模型验收；UI-v2 的自绘撤销对话框没有在本次重新跑通整条真实文件恢复流程，后端与回归沿用 `v1.2.0` 的验证基础。

另保留了独立的本地存储回归测试：`session_store_tests.cpp`（历史 i686 静态构建下 **64 项通过、0 失败**；覆盖会话文件往返、思考原文及非法 UTF-8/超大字段拒绝、v1 旧会话读取与升级保存、CRC/截断/边界与写入失败保留旧文件）和 `api_store_test.cpp`（旧版迁移、多服务独立字段 DPAPI 加解密、篡改拒绝、名称与模型列表规范化、拒绝保存不破坏原文件等）。运行 API 存储测试前需将 `AGENT_CONFIG_DIR` 指向独立的可用临时目录；它不会访问真实 API。`test_sse.cpp` 用于检查 SSE 增量解码。这些独立测试不属于 `test_policy.bat` 的项数计数；本轮 **234／240** 的数字仅来自该套件，未把它们计入本轮复跑结果。

**真实服务最小回归（2026-12-27，不属于离线套件）：** 在当前 Windows 11 上用隔离只读工作区和测试凭据，以项目自身的 `requestThread` 请求真实 DeepSeek `deepseek-flash`。`read_file` 工具被模型选择并实际读取种子文件，第二轮回答原样回传了文件中的值；共 2 次 HTTP 200、1,046 tokens，约 CNY 0.0013（按 usage 保守估算，余额显示未分辨出该次扣费）。临时探针不是已发布的 GUI 成品，费用保护显式关闭了该次 thinking 并限制 `max_tokens`；独立 Win7、发布版默认推理字段及真实服务下的完整 GUI 流程仍未验收。范围、预算上限和脱敏原始证据见 [validation-2026-12-27-deepseek.md](docs/validation-2026-12-27-deepseek.md)。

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

## 代理环境

在只允许经代理出网的电脑上（机房、公司内网等），程序按下面的优先级自动发现代理，无需任何专门配置：

1. **环境变量**：`HTTPS_PROXY` / `HTTP_PROXY` / `ALL_PROXY`（各自的小写形式同样识别，仅接受 `http://` 代理），`NO_PROXY` 支持主机后缀、IP 字面量和 IPv4 CIDR 排除。设置后优先级最高。
2. **用户级 IE/系统代理**（Windows「Internet 选项 → 连接 → 局域网设置」）：手动填写的代理服务器（含 `https=` 等分协议写法）直接生效，其例外列表也一并生效；勾选「自动检测设置」或「使用自动配置脚本」时通过 PAC 解析（PAC 未命中则回落）。
3. **机器级 WinHTTP 代理**：`netsh winhttp set proxy` 的配置作为最终兜底。

以上都未配置时直连。用户级代理按目标主机缓存解析结果，PAC 探测不会在每个请求上重复开销。限制：SOCKS 代理（IE 里只填 `socks=` 一项）不受支持，请改用混合端口（如 Clash 的 `7890` 同时提供 HTTP 代理）。

## Win7 注意事项

1. Win7 需安装支持 TLS 1.2 的系统更新；未更新时现代 HTTPS API 可能连接失败。
2. 最终产物已核对为 32 位 PE32/i386、子系统 5.02、MSVCRT 导入，并在当前 Windows 上启动出窗口；本地模拟 HTTP 服务验证了重定向、UTF-8 截断、下载写盘、已有文件保护和大小超限清理。当前 Windows 上另以项目核心请求与工具循环完成了一次真实 DeepSeek 最小回归（一条工具调用与最终回答）；它不替代独立 Win7 或发布版 GUI 的完整端到端验收。首次在目标机使用仍应确认 TLS 1.2 更新和网络可达；桌面控制、截图及剪贴板需在目标交互会话中验证。
3. 工具由模型生成的结构化 function call 触发；受限操作的实际拦截在 C++ 工具执行层，权限切换后会重建该会话的工具列表和系统提示。
4. 在现代 Windows 上通过界面和本地模拟服务验证功能，不等于已在 Win7 实机完成兼容性认证；本程序的 Win7 目标是基于目标工具链、PE 导入与所用系统 API。
5. 未接入 Harness 的登录插件、凭据库、联网搜索服务、桌面自动化、计划任务、图像/视频服务或 sub-agent 后端；独立的 DeepSeek API key 不能提供这些 Harness 服务。

## 开源协议

本项目采用 [MIT License](LICENSE) 开源。你可以使用、复制、修改、合并、发布、分发、再许可或销售本软件，包括用于商业用途；分发软件或其重要部分时，请保留版权声明和许可声明。软件按「原样」提供，不附带任何明示或默示担保。
