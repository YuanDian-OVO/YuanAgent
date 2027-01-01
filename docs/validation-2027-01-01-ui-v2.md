# 2027-01-01 UI-v2 发布基线验收

> 发布后说明：本记录中的“候选”是验收时的称呼。其最终产物随后以 [`v1.3.0`](https://github.com/YuanDian-OVO/YuanAgent/releases/tag/v1.3.0) 发布，主程序字节数和 SHA-256 未变；以下保留验收时的原始记录。

## 范围与产物

- 主分支基线为 `58f9346`（公开 `v1.2.0` 文档提交）；本记录验收的是其后的主分支候选。公开 `v1.2.0` 标签、Release 与成品未动；候选尚未发布。
- 环境为当前 Windows 11 家庭版中文版（内部版本 26300，x64）、144 DPI。不是独立 Windows 7 x86 验收，也没有调用真实收费模型或消耗 API 额度。
- 最终 `YuanAgent.exe`：**1,988,096 字节（约 1.90 MiB）**，i686-w64-mingw32 / MSVCRT 静态构建，Win32 PE32（x86）GUI，子系统 5.02；导入表包含 `msvcrt.dll`，没有 `api-ms-win-crt-*.dll`。SHA-256：`AD340C9AB94D27092C160CB981E189E774B38E95D1ADA3E29EB04423C5BEEB3D`（文档修改前后均核对）。
- 候选改动包括中性炭黑/蓝色工作台、模型/工作区/权限菜单裁切修复、逐条复制、两行可滚动输入框、工具调用列表/详情，以及保持真实文件历史后端的自绘撤销对话框。

## 构建与自动回归

1. 最终干净构建成功：`Built YuanAgent.exe with i686-w64-mingw32 (MSVCRT)`。目标产物由项目 `build_win7.bat` 生成，未含诊断插桩。
2. 运行 `test_policy.bat`：**234 checks, 0 failed**，不需要 API key，未设置额外测试变量时不发网络请求。
3. 启动本机受控 `127.0.0.1` 模拟模型列表服务，令 `YUANAGENT_MODEL_FETCH_TEST_URL` 指向它后重跑：**240 checks, 0 failed**，即 234 项基础回归 + 6 项真实 WinHTTP 本地发现检查。模拟服务不连接外网，不保存真实密钥。
4. 本轮新增或更新的界面回归核对：模型诊断在短窗中收缩、足够高度时显示 7 行；输入框为两行视口，滚轮变化按行计数并限制上下界；用户复制保留原文和空白，助手复制取原始 Markdown 源文，失败请求复制完整错误文本，无效消息索引不复制无关内容。文件撤销的基础回归仍继续运行。

## 隔离环境中的真实窗口验收

启动最终 `YuanAgent.exe`，以 `AGENT_CONFIG_DIR`／`AGENT_SESSIONS_FILE` 指向隔离目录和本地无密钥会话夹具；没有读取或改写用户的真实设置、会话与工作区，也没有连接真实模型。用于测试的会话文件内容在结束后与原始副本哈希一致；剪贴板已在测试前保存，随后恢复。输入由项目测试窗口的 Win32 消息（按 DPI 换算坐标）及对真实子 EDIT 的 `WM_SETTEXT`／`WM_GETTEXT`／`WM_MOUSEWHEEL` 完成，不是物理鼠标或 CUA 输入；每次判断以最终程序的截图、实际剪贴板与控件状态交叉核对。

- **逐条复制：**在最终窗口点助手第一条回答旁的「复制」。剪贴板得到 36 个字符（包括换行），与原始消息一致：

  ```text
  已检查当前工作区，正准备修复工具记录。

  页面将分成调用列表与调用详情。
  ```

  窗口显示「已复制这条对话」，见[复制确认截图](validation-2027-01-01-ui-v2-copy.png)。

- **失败卡复制：**实际渲染的失败请求卡显示完整错误 `请求失败 · 示例服务暂时不可用：连接超时，请稍后重试。`。点卡上的「复制」后，剪贴板为 28 个字符的同一完整文本；见[失败卡截图](validation-2027-01-01-ui-v2-error.png)。
- **两行输入与滚动：**向真实 EDIT 写入 414 个字符、8 行的草稿并立即回读，414／414 字符一致、行数 8。最终窗口只画两行，带滚动指示；向下滚一格后首个可见行从 0 到 2，向上滚一格回到 0。见[滚动至第 3–4 行时的截图](validation-2027-01-01-ui-v2-composer-scroll.png)。这只是控件消息与窗口显示核对，不宣称已验证完整输入法或物理滚轮。
- **工具记录：**在最终窗口点顶部「工具」，实际打开只读对话框：当前会话 14 次调用、成功 13、失败 1；左侧为调用列表，右侧为所选「停止任务」的参数 `job_id=pwsh-preview-001` 与返回结果 `Stopped background job pswh-preview-001.`。见[最终程序工具记录截图](validation-2027-01-01-ui-v2-tool-log.png)。本次实际验收覆盖打开、快照内容和选中项；键盘与滚轮分支有实现和布局回归，但未逐一做真实窗口自动化。
- **菜单修复的过程截图：**模型、工作区、权限菜单在候选迭代构建的实际窗口中展开并截图核对，分别为[模型菜单](validation-2027-01-01-ui-v2-model-menu.png)、[工作区菜单](validation-2027-01-01-ui-v2-workspace-menu.png)、[权限菜单](validation-2027-01-01-ui-v2-permission-menu.png)。这些确认为实际窗口证据，但不是最终哈希二进制上的单独重测。

## 证据文件（SHA-256）

| 文件 | 截图内容 | SHA-256 |
| --- | --- | --- |
| [validation-2027-01-01-ui-v2-copy.png](validation-2027-01-01-ui-v2-copy.png) | 逐条复制确认，两行输入区 | `C2CE9BEE5AB771661380305A855EF3B715488933D765DCF2FAA8FD507934CE3C` |
| [validation-2027-01-01-ui-v2-error.png](validation-2027-01-01-ui-v2-error.png) | 完整失败请求卡及失败文案 | `A6D8F54D37ABB7681AE69DBE9F5EEA399EF9BBB540BB87C1438A26E72611C728` |
| [validation-2027-01-01-ui-v2-composer-scroll.png](validation-2027-01-01-ui-v2-composer-scroll.png) | 长草稿两行滚动窗口 | `6C3D07B1AA8CF81D4819A31BE82037A95D3A51B08C06E4F4006E9FD1119F2484` |
| [validation-2027-01-01-ui-v2-tool-log.png](validation-2027-01-01-ui-v2-tool-log.png) | 最终候选工具列表与详情 | `785E737E2385B8CE1E5753E57FBA91658DD99EC49EFB32648302156D01157663` |
| [validation-2027-01-01-ui-v2-model-menu.png](validation-2027-01-01-ui-v2-model-menu.png) | 迭代构建的模型菜单 | `A0DFD61D814FB37A187206DFBED46F3F5A9D5E0F88298D6A531B7F51DFC41C3F` |
| [validation-2027-01-01-ui-v2-workspace-menu.png](validation-2027-01-01-ui-v2-workspace-menu.png) | 迭代构建的工作区菜单 | `58DD16F471C5B63D67860CD414F9548643E3C6A90D48A42826974E2D0EEF3F15` |
| [validation-2027-01-01-ui-v2-permission-menu.png](validation-2027-01-01-ui-v2-permission-menu.png) | 迭代构建的权限菜单 | `63D46891E9BD335D11B92EE2000F33F1320FADC94C2E00245EB76878A7FE0764` |

## 未覆盖与既有证据

- 最终 UI-v2 候选的自绘撤销对话框没有在本次重跑完整的「真实文件工具写入 → 历史提交 → 确认撤销 → 冲突/失败反馈」流程。文件历史后端及文件撤销回归仍包含在 234 项中；旧界面与旧候选的真实闭环见 [文件撤销回归记录](validation-2026-12-27-file-undo.md)。这里不把旧证据冒充最终 UI-v2 的端到端验收。
- 未验证独立 Win7 SP1 x86、真实收费 API 的完整 GUI、不同 DPI/输入法、物理鼠标、窗口缩放及所有键盘导航分支。工具记录滚动和更多负路径需在目标环境或后续专项测试补证。
