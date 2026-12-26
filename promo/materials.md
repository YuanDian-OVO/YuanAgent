# YuanAgent 宣传片 · 界面素材清单（Orbital Spark 重制版）

> **最终交付状态（2026-12-26 19:59）：** 成片 [`YuanAgent_宣传片.mp4`](YuanAgent_宣传片.mp4)（44.3 秒，1920×1080/30fps，真实 API 演示、AI 男声旁白、原创程序配乐）与 [`cover.png`](cover.png) 已完成；[`发布文案.md`](发布文案.md) 与 [`desc.txt`](desc.txt) 为最终投放文案。 B 站投稿 **BV1tCS7z6EtR** 已通过审核并开放浏览，发布时间 2026-12-26 19:58:02（北京时间），AI 声明为「含AI生成内容」。
> **下文是 17:33 的静态界面素材包记录，属于历史状态。** 后续已用真实 API Key 在隔离演示配置中完成无害的本地文件任务，真实写入/读回/权限确认截图保存在 `captures/live/`，并据此完成成片；下文“仍缺素材 / 下一步”均已被此最终状态取代。真实 Key 未进入成片、截图或交付文件。

> 更新：2026-12-26 17:33　·　版本：当前工作区源码 + Orbital Spark 品牌构建
> 本版整体重整：用已嵌入新应用图标、并同步更新界面内品牌标的构建，重拍全部 5 张界面素材；预审联系表重制为 **1920×1256**；清理旧探针、废弃截图和旧版联系表。
> 采集方式：隔离演示实例的真实窗口截图（`PrintWindow`，物理像素 **1680×1140**，150% DPI），未对截图画面做任何修改；`captures/current/` 中的 01–05 与 `captures/demo_*.png` 逐字节一致。

## 预览

![Orbital Spark 界面素材联系表](captures/current/_contact_sheet.png)

（打开原图：[`captures/current/_contact_sheet.png`](captures/current/_contact_sheet.png)，1920×1256 PNG）

## 本版品牌更新

- **Orbital Spark**：深空靛蓝底、冰蓝星体与紫蓝轨道光晕，取代旧版蓝色四角星芒。
- 应用外壳：`YuanAgent.exe` 内嵌 Orbital Spark 多尺寸 ICO（16–256 px），资源管理器与运行窗口均显示新图标；文件名、产品名仍是 `YuanAgent.exe`。
- 界面内：侧栏左上角品牌标改为同一枚 Orbital Spark。程序从自身资源中读取 256 px PNG，由 GDI+ 高质量缩放绘制，无需随 exe 分发散图；旧矢量星芒仅保留为资源异常时的回退。
- 素材包：`00_app_icon.png` 升级为 **512×512 RGBA 透明底**品牌主标；联系表新增 Orbital Spark 品牌卡，整体改用深空底色、冰蓝标题与圆角卡片。
- 仓库预览图 `docs/screenshot.webp`、`docs/api-settings.webp` 以及 `promo/assets/` 中的同名旧预览均已替换为新品牌画面（WebP 仅作格式转换，未改动界面内容）。

## 本版演示配置（请先看这一段）

| 项 | 值 | 说明 |
|----|----|------|
| API 协议 | OpenAI Chat · 支持工具调用 | 界面显示 |
| API 地址 | `https://api.deepseek.com/chat/completions` | DeepSeek 官方 Chat Completions 地址，已在高级设置截图中核对 |
| 模型 | `deepseek-flash` | 演示配置使用的模型名，欢迎页、模型菜单与高级设置中一致 |
| 工作区 | `D:\YuanAgent-Demo` | 专用空演示目录，不是你的真实项目目录 |

- 官方文档参考：<https://api-docs.deepseek.com/>（OpenAI 兼容 base_url `https://api.deepseek.com`；Anthropic 兼容 `https://api.deepseek.com/anthropic`）。
- **隔离方式**：演示实例由 `promo/demo/launch_demo.cmd` 启动，进程环境设置 `AGENT_CONFIG_DIR=promo\demo\data`、`AGENT_DEFAULT_WORKSPACE=D:\YuanAgent-Demo`，以及 `AGENT_BASE_URL` / `AGENT_MODEL` / `AGENT_API_PROTOCOL`（启动环境指向官方地址与 `deepseek-flash`）。独立配置目录在采集前后均没有保存任何文件；**你的真实配置 `%LOCALAPPDATA%\Win7DeepSeekAgent\settings.dat` 没有被修改**（仍为 409 字节，修改时间 2026-12-26 9:27:09，采集后复核）。
- **重要声明**：演示实例里的 API Key 是占位符（形如 `sk-demo-…`，不是真实凭据）。界面底部显示「API 已配置」只因为配置了非空占位 Key；本次只拍了界面，**没有发出任何真实 API 请求，也不能真正对话**。原真实配置含私有中转地址、无法在画面中出现，所以不能用它来实拍官方地址；真实对话/工具调用需要你的 DeepSeek 官方 Key。

## 素材（`promo/captures/current/`）

| # | 文件 | 内容（OCR 核对） | 状态 |
|---|------|------------------|------|
| 00 | `00_app_icon.png` | Orbital Spark 品牌主图标 512×512、RGBA 透明底，源自 `assets/app-icon/png/yuanagent-icon-512.png` | ✅ 新品牌，可用于片头 / 角标 |
| 01 | `01_welcome.png` | 欢迎页（新侧栏品牌标）：YuanAgent／WIN 7 AGENT、新建会话/搜索会话/导出会话、「今天，想完成什么？」、三张建议卡（整理工作区／编写小工具／分析项目）；底栏模型 `deepseek-flash`、工作区 `D:\YuanAgent-Demo`、权限「工作区内修改」、API 已配置 | ✅ 重拍，官方配置 |
| 02 | `02_model_menu.png` | 对话模型菜单：选择已保存的模型立即生效／当前服务 服务1 `deepseek-flash`／管理模型…／刷新当前服务 | ✅ 重拍，官方模型 |
| 03 | `03_permission_menu.png` | Agent 权限：仅可查看／工作区内修改／完全权限，三档及说明 | ✅ 重拍 |
| 04 | `04_api_settings.png` | 设置「模型与 API」：填入 API 密钥即可使用模型、多协议、已配置、协议 OpenAI Chat · 支持工具调用、Windows DPAPI 加密保存、密钥不会回显 | ✅ 重拍，无敏感地址/密钥 |
| 05 | `05_api_advanced_deepseek.png` | 展开高级设置：API 协议 OpenAI Chat、API 地址 `https://api.deepseek.com/chat/completions`、模型 `deepseek-flash` | ✅ 重拍，官方公开地址，无需脱敏 |

说明：`promo/captures/demo_*.png` 与对应的 `*.ocr.json` 是本次重拍的原始截图与文字核对记录；`promo/tools/make_material_sheet.py` 从原始截图重建 `current/`（01–05 直接复制，不重压缩、不修饰画面），并生成新的联系表。旧版 `ui_*.png`、旧协议轮播截图、旧联系表及废弃探针已从交付目录移出，仅在系统临时目录保留备份。

## 历史记录：当时仍缺的素材（后续已解决）

**动态过程画面**（真实对话 + 工具调用记录：输入需求 → 调工具 → 出结果）目前没有可用截图，因为需要真实 API Key 才能驱动一次真实调用。

- **A（推荐，真实）**：你提供 DeepSeek 官方 API Key（不要贴在聊天里；可在本机存入环境变量或告诉我一个本地保存位置）。我会只在隔离演示实例中使用，在 `D:\YuanAgent-Demo` 里跑一个极小、无害的本地任务并截真实的对话+工具记录；可能产生极少 API 用量，不会进入你的真实会话。成片不会展示 Key。
- **B（无 Key 也能做）**：不补真实对话画面，成片用以上真实界面静态图 + 动效/大字/旁白呈现。不会伪造对话记录。
- （如你另有偏好，例如接受明确标注「演示模拟」的本地演示画面，也可提。）

## 历史记录：当时计划的下一步（后续已完成）

确认这版 Orbital Spark 素材 + 告知动态画面选 A/B → 写 30–45 秒分镜脚本与旁白文案 → 配音（AI 男声）/自合成 BGM → 1920×1080@30fps 成片 → 预览确认 → B 站投稿（标题/简介/标签、AI 生成声明「是」）。成片制作与上传步骤沿用此前已确认的方案。
