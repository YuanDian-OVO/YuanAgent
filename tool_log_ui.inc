// A read-only, master-detail view of the current session's tool history.
// The underlying log is still the existing text format: "<name> <args>\r\n<result>".
// Nothing here writes to storage or sends tool output back to a model.

static int gToolLogSelected = -1;
static int gToolLogListScroll = 0;
static float gToolLogDetailScroll = 0;
static float gToolLogDetailMaxScroll = 0;

enum UiToolLogKind { TOOL_LOG_READ, TOOL_LOG_WRITE, TOOL_LOG_RUN,
                     TOOL_LOG_WEB, TOOL_LOG_DESKTOP, TOOL_LOG_OTHER };

struct UiToolLogEntry {
    std::string raw, name, args;
    std::wstring displayName, preview, result;
    std::vector<std::pair<std::wstring, std::wstring> > fields;
    UiToolLogKind kind;
    bool failed;
};
static std::vector<UiToolLogEntry> gToolLogEntries;

static std::wstring uiToolLogNumber(int number) {
    if (number < 0) number = 0;
    if (number < 10) return L"0" + std::to_wstring(number);
    return std::to_wstring(number);
}

static std::wstring uiToolLogTrim(const std::wstring& value) {
    size_t first = value.find_first_not_of(L" \t\r\n");
    if (first == std::wstring::npos) return L"";
    size_t last = value.find_last_not_of(L" \t\r\n");
    return value.substr(first, last - first + 1);
}

static bool uiToolLogStartsWith(const std::wstring& value, const wchar_t* prefix) {
    const size_t length = std::wstring(prefix).size();
    return value.size() >= length && value.compare(0, length, prefix) == 0;
}

static std::wstring uiToolLogCleanText(const std::wstring& input) {
    std::wstring out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size(); ++i) {
        wchar_t c = input[i];
        if (c == L'\r') continue;
        if (c == L'\n' || c == L'\t') out += c;
        else if (c < 32 || c == 127) out += L' ';
        else out += c;
    }
    return out;
}

static std::wstring uiToolLogOneLine(const std::wstring& input, size_t limit) {
    std::wstring out;
    out.reserve(std::min(limit + 1, input.size()));
    bool pendingSpace = false;
    for (size_t i = 0; i < input.size(); ++i) {
        const wchar_t c = input[i];
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n') {
            if (!out.empty()) pendingSpace = true;
            continue;
        }
        if (pendingSpace && out.size() < limit) out += L' ';
        pendingSpace = false;
        if (out.size() >= limit) {
            if (input.size() > i + 1) {
                // uiDrawText trims the line with its own ellipsis.  Leaving a
                // little unused room avoids a glyph being cut at the edge.
                while (!out.empty() && out[out.size() - 1] == L' ') out.erase(out.size() - 1);
            }
            break;
        }
        out += c;
    }
    return out;
}

static std::wstring uiToolLogDisplayName(const std::string& raw) {
    static const struct { const char* raw; const wchar_t* label; } names[] = {
        {"read_file", L"读取文件"}, {"write_file", L"写入文件"},
        {"edit_file", L"编辑文件"}, {"copy_file", L"复制文件"},
        {"move_file", L"移动文件"}, {"delete_path", L"删除路径"},
        {"create_directory", L"创建目录"}, {"list_directory", L"列出目录"},
        {"search_files", L"搜索文件"}, {"run_command", L"执行命令"},
        {"start_process", L"后台运行"}, {"get_process", L"查看任务"},
        {"list_processes", L"列出任务"}, {"stop_process", L"停止任务"},
        {"launch_application", L"启动应用"}, {"list_windows", L"列出窗口"},
        {"activate_window", L"激活窗口"}, {"read_clipboard", L"读取剪贴板"},
        {"write_clipboard", L"写入剪贴板"}, {"screenshot", L"截取屏幕"},
        {"mouse_move", L"移动鼠标"}, {"mouse_click", L"鼠标点击"},
        {"mouse_drag", L"拖动鼠标"}, {"press_key", L"发送按键"},
        {"type_text", L"输入文本"}, {"fetch_url", L"获取网页"},
        {"download_file", L"下载文件"}
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (raw == names[i].raw) return names[i].label;
    return raw.empty() ? L"工具调用" : toWide(raw);
}

static UiToolLogKind uiToolLogKind(const std::string& raw) {
    if (raw == "read_file" || raw == "list_directory" || raw == "search_files" ||
        raw == "get_process" || raw == "list_processes" || raw == "list_windows" ||
        raw == "read_clipboard") return TOOL_LOG_READ;
    if (raw == "write_file" || raw == "edit_file" || raw == "copy_file" ||
        raw == "move_file" || raw == "delete_path" || raw == "create_directory" ||
        raw == "write_clipboard" || raw == "download_file") return TOOL_LOG_WRITE;
    if (raw == "run_command" || raw == "start_process" || raw == "stop_process")
        return TOOL_LOG_RUN;
    if (raw == "fetch_url") return TOOL_LOG_WEB;
    if (raw == "launch_application" || raw == "activate_window" ||
        raw == "screenshot" || raw == "mouse_move" || raw == "mouse_click" ||
        raw == "mouse_drag" || raw == "press_key" || raw == "type_text")
        return TOOL_LOG_DESKTOP;
    return TOOL_LOG_OTHER;
}

static const wchar_t* uiToolLogGlyph(UiToolLogKind kind) {
    switch (kind) {
        case TOOL_LOG_READ: return L"读";
        case TOOL_LOG_WRITE: return L"改";
        case TOOL_LOG_RUN: return L"令";
        case TOOL_LOG_WEB: return L"网";
        case TOOL_LOG_DESKTOP: return L"控";
        default: return L"工";
    }
}

static Color uiToolLogKindColor(UiToolLogKind kind) {
    switch (kind) {
        case TOOL_LOG_READ: return Color(255, 139, 184, 251);
        case TOOL_LOG_WRITE: return Color(255, 242, 183, 123);
        case TOOL_LOG_RUN: return Color(255, 109, 203, 188);
        case TOOL_LOG_WEB: return Color(255, 172, 158, 246);
        case TOOL_LOG_DESKTOP: return Color(255, 225, 154, 184);
        default: return Color(255, 169, 181, 199);
    }
}

static bool uiToolLogResultFailed(const std::wstring& result) {
    const std::wstring text = uiToolLogTrim(result);
    if (text.empty()) return false;
    static const wchar_t* errors[] = {
        L"Error:", L"Permission denied", L"Command timed out",
        L"Unknown tool", L"Invalid arguments", L"Failed:"
    };
    for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i)
        if (uiToolLogStartsWith(text, errors[i])) return true;
    const std::wstring marker = L"[exit code";
    const size_t pos = text.rfind(marker);
    if (pos != std::wstring::npos) {
        size_t p = pos + marker.size();
        if (p < text.size() && (text[p] == L':' || text[p] == L' ')) ++p;
        size_t begin = p;
        while (p < text.size() && text[p] >= L'0' && text[p] <= L'9') ++p;
        if (p > begin && p < text.size() && text[p] == L']') {
            int code = 0;
            for (size_t k = begin; k < p; ++k)
                code = std::min(1000000, code * 10 + (int)(text[k] - L'0'));
            return code != 0;
        }
    }
    return false;
}

static void uiToolLogReload() {
    gToolLogEntries.clear();
    if (gCurrentSession < 0 || gCurrentSession >= (int)gSessions.size()) return;
    const std::vector<std::string>& logs = gSessions[gCurrentSession].toolLog;
    for (size_t i = 0; i < logs.size(); ++i) {
        UiToolLogEntry entry;
        entry.raw = logs[i];
        size_t breakAt = entry.raw.find('\n');
        std::string head = breakAt == std::string::npos
            ? entry.raw : entry.raw.substr(0, breakAt);
        if (!head.empty() && head[head.size() - 1] == '\r') head.erase(head.size() - 1);
        entry.result = breakAt == std::string::npos
            ? std::wstring() : uiToolLogCleanText(toWide(entry.raw.substr(breakAt + 1)));
        size_t split = head.find(' ');
        entry.name = head.substr(0, split);
        entry.args = split == std::string::npos ? "" : head.substr(split + 1);
        entry.displayName = uiToolLogDisplayName(entry.name);
        entry.kind = uiToolLogKind(entry.name);
        entry.failed = uiToolLogResultFailed(entry.result);

        std::vector<std::pair<std::string, std::string> > parsed;
        if (parseStringObject(entry.args, parsed)) {
            for (size_t j = 0; j < parsed.size(); ++j) {
                std::wstring key = uiToolLogCleanText(toWide(parsed[j].first));
                std::wstring value = uiToolLogCleanText(toWide(parsed[j].second));
                entry.fields.push_back(std::make_pair(key, value));
            }
        } else if (!uiToolLogTrim(toWide(entry.args)).empty()) {
            entry.fields.push_back(std::make_pair(
                L"原始参数", uiToolLogCleanText(toWide(entry.args))));
        }

        // Prefer the path or command as a list preview.  Content-heavy
        // arguments (write_file.content, edit_file.old_text) stay in detail.
        static const char* preferred[] = {
            "path", "command", "query", "url", "source", "destination",
            "window_id", "title", "job_id", "key", "name"
        };
        std::wstring preview;
        for (size_t p = 0; p < sizeof(preferred) / sizeof(preferred[0]) && preview.empty(); ++p)
            for (size_t j = 0; j < parsed.size(); ++j)
                if (parsed[j].first == preferred[p] && !parsed[j].second.empty()) {
                    preview = toWide(parsed[j].second);
                    break;
                }
        if (preview.empty() && !entry.fields.empty()) preview = entry.fields[0].second;
        if (preview.empty()) preview = toWide(entry.args);
        entry.preview = uiToolLogOneLine(uiToolLogCleanText(preview), 88);
        if (entry.preview.empty()) entry.preview = L"无参数";
        gToolLogEntries.push_back(entry);
    }
}

static RectF uiToolLogRowRect(const UiLayout& L, int visibleIndex) {
    return RectF(L.toolLogListRows.X,
                 L.toolLogListRows.Y + visibleIndex * L.toolLogRowPitch,
                 L.toolLogListRows.Width, L.toolLogRowPitch - 8.0f);
}

static void uiToolLogClamp(const UiLayout& L) {
    const int count = (int)gToolLogEntries.size();
    const int visible = std::max(1, L.toolLogVisibleRows);
    gToolLogListScroll = std::max(0, std::min(gToolLogListScroll, std::max(0, count - visible)));
    if (count == 0) gToolLogSelected = -1;
    else gToolLogSelected = std::max(0, std::min(count - 1, gToolLogSelected));
    gToolLogDetailScroll = std::max(0.0f, std::min(gToolLogDetailScroll,
                                                   std::max(0.0f, gToolLogDetailMaxScroll)));
}

static void uiToolLogRevealSelected(const UiLayout& L) {
    if (gToolLogSelected < 0) return;
    const int visible = std::max(1, L.toolLogVisibleRows);
    if (gToolLogSelected < gToolLogListScroll) gToolLogListScroll = gToolLogSelected;
    if (gToolLogSelected >= gToolLogListScroll + visible)
        gToolLogListScroll = gToolLogSelected - visible + 1;
    uiToolLogClamp(L);
}

static void uiCloseToolLogDialog() {
    if (!gToolLogOpen) return;
    gToolLogOpen = false;
    gToolLogEntries.clear();
    gToolLogSelected = -1;
    gToolLogListScroll = 0;
    gToolLogDetailScroll = 0;
    gToolLogDetailMaxScroll = 0;
    gHotId = 0;
    gPressedId = 0;
    if (gWindow) {
        uiLayoutControls(gWindow);
        if (gInput) SetFocus(gInput);
        InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiOpenToolLogDialog() {
    if (!gWindow || gApiOpen || gSessionSearchOpen || gSessionExportOpen ||
        gUndoModalOpen) return;
    gOpenPolicyMenu = UI_MENU_NONE;
    uiFileRefClose();
    uiToolLogReload();
    gToolLogOpen = true;
    gToolLogSelected = (int)gToolLogEntries.size() - 1;
    gToolLogListScroll = 0;
    gToolLogDetailScroll = 0;
    gToolLogDetailMaxScroll = 0;
    gHotId = 0;
    gPressedId = 0;
    uiLayoutControls(gWindow);
    uiToolLogRevealSelected(uiCurrentLayout());
    SetFocus(gWindow);
    InvalidateRect(gWindow, NULL, FALSE);
}

static void uiToolLogSelect(int index) {
    if (index < 0 || index >= (int)gToolLogEntries.size()) return;
    if (index == gToolLogSelected) return;
    gToolLogSelected = index;
    gToolLogDetailScroll = 0;
    uiToolLogRevealSelected(uiCurrentLayout());
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static void uiToolLogMove(int delta) {
    const int count = (int)gToolLogEntries.size();
    if (count <= 0) return;
    int next = gToolLogSelected < 0 ? count - 1 : gToolLogSelected + delta;
    next = std::max(0, std::min(count - 1, next));
    if (next == gToolLogSelected) return;
    gToolLogSelected = next;
    gToolLogDetailScroll = 0;
    uiToolLogRevealSelected(uiCurrentLayout());
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static void uiToolLogScrollDetail(float delta) {
    const float next = std::max(0.0f, std::min(gToolLogDetailMaxScroll,
                                               gToolLogDetailScroll + delta));
    if (next == gToolLogDetailScroll) return;
    gToolLogDetailScroll = next;
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static bool uiToolLogKey(WPARAM key) {
    if (key == VK_ESCAPE) {
        uiCloseToolLogDialog();
        return true;
    }
    if ((int)gToolLogEntries.size() <= 0) return false;
    if (key == VK_UP) {
        uiToolLogMove(-1);
        return true;
    }
    if (key == VK_DOWN) {
        uiToolLogMove(1);
        return true;
    }
    if (key == VK_PRIOR || key == VK_NEXT) {
        const float step = std::max(60.0f, uiCurrentLayout().toolLogDetailBody.Height * 0.82f);
        uiToolLogScrollDetail(key == VK_PRIOR ? -step : step);
        return true;
    }
    if (key == VK_HOME) {
        uiToolLogScrollDetail(-1000000.0f);
        return true;
    }
    if (key == VK_END) {
        uiToolLogScrollDetail(1000000.0f);
        return true;
    }
    return false;
}

static void uiToolLogWheel(int delta, float fx, float fy) {
    if (!gToolLogOpen || delta == 0) return;
    UiLayout L = uiCurrentLayout();
    if (uiInRect(L.toolLogList, fx, fy)) {
        if (uiInRect(L.toolLogListRows, fx, fy)) {
            gToolLogListScroll -= delta * 2;
            uiToolLogClamp(L);
            if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
        }
        return;
    }
    if (uiInRect(L.toolLogDetail, fx, fy)) {
        uiToolLogScrollDetail(-delta * 72.0f);
    }
}

static int uiToolLogHitTest(const UiLayout& L, float fx, float fy) {
    if (!gToolLogOpen) return 0;
    if (uiInRect(L.toolLogClose, fx, fy)) return ID_TOOL_LOG_CLOSE;
    for (int i = 0; i < L.toolLogVisibleRows; ++i) {
        if (!uiInRect(uiToolLogRowRect(L, i), fx, fy)) continue;
        int index = gToolLogListScroll + i;
        if (index >= 0 && index < (int)gToolLogEntries.size())
            return ID_TOOL_LOG_ROW_BASE + i;
    }
    return 0;
}

static void uiToolLogAction(int id) {
    if (!gToolLogOpen) return;
    if (id == ID_TOOL_LOG_CLOSE) {
        uiCloseToolLogDialog();
        return;
    }
    if (id >= ID_TOOL_LOG_ROW_BASE && id < ID_TOOL_LOG_ROW_BASE + 64) {
        int index = gToolLogListScroll + id - ID_TOOL_LOG_ROW_BASE;
        uiToolLogSelect(index);
        if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiToolLogPaintBadge(Graphics& g, const RectF& box, const std::wstring& glyph,
                                UiToolLogKind kind) {
    const Color color = uiToolLogKindColor(kind);
    uiFillRound(g, box, 8, Color(48, color.GetR(), color.GetG(), color.GetB()));
    uiDrawText(g, glyph, gFontButton, color, box,
               StringAlignmentCenter, StringAlignmentCenter);
}

static void uiToolLogPaintClose(Graphics& g, const RectF& r, int id) {
    const bool hot = gHotId == id;
    if (hot) uiFillRound(g, r, 8, U_SURFACE_HOVER);
    const Color ink = hot ? U_TEXT_C : U_MUTED;
    const float x = r.X + (r.Width - 10.0f) * 0.5f;
    const float y = r.Y + (r.Height - 10.0f) * 0.5f;
    uiStrokeLine(g, x, y, x + 10, y + 10, ink, 1.4f);
    uiStrokeLine(g, x + 10, y, x, y + 10, ink, 1.4f);
}

static void uiToolLogPaintStatus(Graphics& g, const RectF& r, bool failed) {
    const Color ink = failed ? U_DANGER : U_SUCCESS;
    const bool hotBg = false; (void)hotBg;
    uiFillRound(g, r, 12, failed ? Color(255, 50, 31, 38) : Color(255, 24, 48, 44));
    uiStrokeRound(g, r, 12, failed ? Color(255, 92, 51, 61) : Color(255, 37, 77, 67));
    RectF dot(r.X + 11, r.Y + r.Height * 0.5f - 2.5f, 5, 5);
    uiFillRound(g, dot, 2.5f, ink);
    uiDrawText(g, failed ? L"失败" : L"成功", gFontTiny, ink,
               RectF(r.X + 21, r.Y, r.Width - 25, r.Height),
               StringAlignmentNear, StringAlignmentCenter);
}

static float uiToolLogDetailTextHeight(Graphics& g, const std::wstring& text,
                                       const Font* font, float width) {
    if (text.empty()) return 0;
    float measuredW = 0, measuredH = 0;
    uiMeasureText(g, text, font, width, measuredW, measuredH);
    // MeasureString includes a small font-dependent bottom overhang.  Keep a
    // full extra line so clipped descenders are never possible on Win7.
    return std::max(gFontSmall->GetHeight(&g), measuredH) + 4.0f;
}

static void uiToolLogPaintDetail(Graphics& g, const UiLayout& L) {
    const RectF& area = L.toolLogDetail;
    const float pad = 26.0f;
    const float contentX = area.X + pad;
    const float contentW = std::max(80.0f, area.Width - pad * 2.0f);

    if (gToolLogSelected < 0 || gToolLogSelected >= (int)gToolLogEntries.size()) {
        const float cx = area.X + area.Width * 0.5f;
        RectF mark(cx - 27, area.Y + area.Height * 0.35f - 27, 54, 54);
        uiFillRound(g, mark, 16, U_SURFACE_HOVER);
        uiStrokeRound(g, mark, 16, U_BORDER_STRONG);
        uiDrawText(g, L"工", gFontTitle, U_MUTED, mark,
                   StringAlignmentCenter, StringAlignmentCenter);
        uiDrawText(g, L"还没有工具记录", gFontTitle, U_TEXT_SOFT,
                   RectF(area.X + 30, mark.Y + 79, area.Width - 60, 30),
                   StringAlignmentCenter, StringAlignmentCenter);
        uiDrawText(g, L"助手执行文件、命令或桌面操作后，调用会显示在这里。",
                   gFontSmall, U_MUTED,
                   RectF(area.X + 40, mark.Y + 115, area.Width - 80, 24),
                   StringAlignmentCenter, StringAlignmentCenter, true);
        return;
    }

    const UiToolLogEntry& entry = gToolLogEntries[gToolLogSelected];
    const Color accent = entry.failed ? U_DANGER : uiToolLogKindColor(entry.kind);
    RectF mark(contentX, area.Y + 19, 38, 38);
    uiToolLogPaintBadge(g, mark, uiToolLogGlyph(entry.kind), entry.kind);
    const float statusW = 67.0f;
    RectF status(area.X + area.Width - pad - statusW, area.Y + 25, statusW, 26);
    uiToolLogPaintStatus(g, status, entry.failed);
    uiDrawText(g, entry.displayName, gFontTitle,
               entry.failed ? Color(255, 246, 190, 194) : U_TEXT_C,
               RectF(contentX + 50, area.Y + 13, contentW - 50 - statusW - 12, 32),
               StringAlignmentNear, StringAlignmentCenter, true);
    std::wstring meta = L"#" + uiToolLogNumber(gToolLogSelected + 1) +
                        L" / " + uiToolLogNumber((int)gToolLogEntries.size()) +
                        L"   " + toWide(entry.name);
    uiDrawText(g, meta, gFontTiny, U_FAINT,
               RectF(contentX + 51, area.Y + 44, contentW - 51 - statusW - 12, 20),
               StringAlignmentNear, StringAlignmentCenter, true);
    uiStrokeLine(g, area.X + 1, area.Y + 75, area.X + area.Width - 1, area.Y + 75,
                 U_BORDER);

    const RectF view = L.toolLogDetailBody;
    if (view.Width < 40 || view.Height < 20) return;
    const float textWidth = std::max(40.0f, view.Width - 26.0f);
    const float lineH = gFontSmall->GetHeight(&g);
    const float padX = 14.0f;
    const float keyTop = 11.0f;
    const float valueTop = 31.0f;

    // First measure so scroll bounds are exact before painting any clipped
    // content.  The measurement uses the same width/font as the draw pass.
    float y = view.Y - gToolLogDetailScroll;
    y += 20.0f;
    if (entry.fields.empty()) {
        std::wstring noArgs = uiToolLogTrim(toWide(entry.args)).empty()
            ? L"这次调用没有参数。" : uiToolLogCleanText(toWide(entry.args));
        float h = uiToolLogDetailTextHeight(g, noArgs, gFontSmall, textWidth - padX * 2) + 44.0f;
        y += h + 10.0f;
    } else {
        for (size_t i = 0; i < entry.fields.size(); ++i) {
            std::wstring value = entry.fields[i].second;
            if (value.empty()) value = L"（空）";
            float h = uiToolLogDetailTextHeight(g, value, gFontSmall,
                                                textWidth - padX * 2);
            y += valueTop + h + 11.0f + 10.0f;
        }
    }
    y += 12.0f;
    std::wstring shownResult = entry.result;
    if (uiToolLogTrim(shownResult).empty()) shownResult = L"（无返回内容）";
    float resultH = uiToolLogDetailTextHeight(g, shownResult, gFontSmall,
                                              textWidth - padX * 2);
    y += 26.0f + valueTop + resultH + 14.0f + 10.0f;
    const float totalHeight = std::max(0.0f, y - view.Y + gToolLogDetailScroll);
    gToolLogDetailMaxScroll = std::max(0.0f, totalHeight - view.Height);
    gToolLogDetailScroll = std::max(0.0f, std::min(gToolLogDetailScroll,
                                                   gToolLogDetailMaxScroll));

    GraphicsState clipState = g.Save();
    g.SetClip(view, CombineModeIntersect);
    y = view.Y - gToolLogDetailScroll + 20.0f;
    uiDrawText(g, L"调用参数", gFontTiny, U_MUTED,
               RectF(view.X, y - 17, view.Width - 22, 18),
               StringAlignmentNear, StringAlignmentCenter);
    if (entry.fields.empty()) {
        std::wstring noArgs = uiToolLogTrim(toWide(entry.args)).empty()
            ? L"这次调用没有参数。" : uiToolLogCleanText(toWide(entry.args));
        float h = uiToolLogDetailTextHeight(g, noArgs, gFontSmall, textWidth - padX * 2);
        RectF card(view.X, y, textWidth, valueTop + h + 11.0f);
        uiFillRound(g, card, 9, Color(255, 23, 27, 34));
        uiStrokeRound(g, card, 9, U_BORDER);
        uiDrawText(g, noArgs, gFontSmall, entry.fields.empty() &&
                   uiToolLogTrim(toWide(entry.args)).empty() ? U_MUTED : U_TEXT_SOFT,
                   RectF(card.X + padX, card.Y + 8, card.Width - padX * 2, h),
                   StringAlignmentNear, StringAlignmentNear, false, true);
        y += card.Height + 10.0f;
    } else {
        for (size_t i = 0; i < entry.fields.size(); ++i) {
            std::wstring value = entry.fields[i].second;
            if (value.empty()) value = L"（空）";
            float h = uiToolLogDetailTextHeight(g, value, gFontSmall,
                                                textWidth - padX * 2);
            RectF card(view.X, y, textWidth, valueTop + h + 11.0f);
            if (card.Y + card.Height >= view.Y - 10 && card.Y <= view.Y + view.Height + 10) {
                uiFillRound(g, card, 9, Color(255, 23, 27, 34));
                uiStrokeRound(g, card, 9, Color(255, 43, 50, 62));
                uiFillRound(g, RectF(card.X + padX, card.Y + 10, 3, 11), 1.5f,
                            Color(190, accent.GetR(), accent.GetG(), accent.GetB()));
                uiDrawText(g, entry.fields[i].first, gFontTiny,
                           Color(255, 140, 177, 232),
                           RectF(card.X + padX + 10, card.Y + 5, card.Width - padX * 2 - 10, 20),
                           StringAlignmentNear, StringAlignmentCenter, true);
                uiDrawText(g, value, gFontSmall, U_TEXT_SOFT,
                           RectF(card.X + padX, card.Y + valueTop, card.Width - padX * 2, h),
                           StringAlignmentNear, StringAlignmentNear, false, true);
            }
            y += card.Height + 10.0f;
        }
    }
    y += 12.0f;
    uiDrawText(g, L"返回结果", gFontTiny, U_MUTED,
               RectF(view.X, y - 17, view.Width - 22, 18),
               StringAlignmentNear, StringAlignmentCenter);
    RectF resultBox(view.X, y, textWidth, valueTop + resultH + 14.0f);
    if (resultBox.Y + resultBox.Height >= view.Y - 10 &&
        resultBox.Y <= view.Y + view.Height + 10) {
        uiFillRound(g, resultBox, 9, entry.failed
                    ? Color(255, 39, 27, 33) : Color(255, 23, 33, 35));
        uiStrokeRound(g, resultBox, 9, entry.failed
                      ? Color(255, 83, 48, 58) : Color(255, 38, 65, 60));
        uiDrawText(g, shownResult, gFontSmall,
                   uiToolLogTrim(entry.result).empty() ? U_MUTED :
                   (entry.failed ? Color(255, 240, 185, 190) : U_TEXT_SOFT),
                   RectF(resultBox.X + padX, resultBox.Y + 10,
                         resultBox.Width - padX * 2, resultH),
                   StringAlignmentNear, StringAlignmentNear, false, true);
    }
    g.Restore(clipState);

    if (gToolLogDetailMaxScroll > 0.5f) {
        const float trackX = area.X + area.Width - 13.0f;
        const float trackH = view.Height;
        const float thumbH = std::max(28.0f, trackH * view.Height /
                                             std::max(view.Height, totalHeight));
        const float travel = trackH - thumbH;
        const float thumbY = view.Y + travel * gToolLogDetailScroll /
                                       std::max(1.0f, gToolLogDetailMaxScroll);
        uiFillRound(g, RectF(trackX, view.Y, 3, trackH), 1.5f, Color(100, 64, 72, 88));
        uiFillRound(g, RectF(trackX, thumbY, 3, thumbH), 1.5f, U_MUTED);
    }
}

static void uiPaintToolLogModal(Graphics& g, const UiLayout& L) {
    if (!gToolLogOpen) return;
    const RectF& m = L.toolLogModal;
    const int count = (int)gToolLogEntries.size();
    int failed = 0;
    for (int i = 0; i < count; ++i) if (gToolLogEntries[i].failed) ++failed;

    SolidBrush dim(Color(202, 4, 7, 11));
    g.FillRectangle(&dim, RectF(0, 0, (float)L.w, (float)L.h));
    uiFillRound(g, RectF(m.X + 3, m.Y + 8, m.Width, m.Height), 18,
                Color(90, 0, 0, 0));
    uiFillRound(g, m, 17, Color(255, 24, 27, 33));
    uiStrokeRound(g, m, 17, Color(255, 63, 71, 87), 1.1f);

    // Header: compact brand mark, title and live-at-open summary.  The log is
    // a snapshot, so it says "当前会话" instead of implying process history.
    uiPaintBrandMark(g, RectF(m.X + 28, m.Y + 20, 23, 23), L"记", U_ACCENT);
    uiDrawText(g, L"YUANAGENT  /  CALL LOG", gFontBrandSub, U_ACCENT,
               RectF(m.X + 61, m.Y + 19.5f, m.Width - 130, 24),
               StringAlignmentNear, StringAlignmentCenter);
    uiDrawText(g, L"工具执行记录", gFontTitle, U_TEXT_C,
               RectF(m.X + 27, m.Y + 45, m.Width - 100, 32),
               StringAlignmentNear, StringAlignmentCenter);
    std::wstring stats = L"当前会话  ·  " + std::to_wstring(count) +
        L" 次调用   ·   成功 " + std::to_wstring(count - failed) +
        L"   ·   失败 " + std::to_wstring(failed);
    uiDrawText(g, stats, gFontTiny, U_MUTED,
               RectF(m.X + 28, m.Y + 78, m.Width - 120, 20),
               StringAlignmentNear, StringAlignmentCenter);
    uiToolLogPaintClose(g, L.toolLogClose, ID_TOOL_LOG_CLOSE);
    uiStrokeLine(g, m.X, m.Y + 108, m.X + m.Width, m.Y + 108, U_BORDER);

    // Keep the pane fills inside the rounded frame.  Without this clip the
    // square bottom corners would paint over the modal's rounded border.
    GraphicsState frameClip = g.Save();
    GraphicsPath framePath;
    uiRoundPath(framePath, m, 17);
    g.SetClip(&framePath, CombineModeIntersect);
    SolidBrush listFill(Color(255, 20, 23, 28));
    SolidBrush detailFill(Color(255, 26, 29, 35));
    g.FillRectangle(&listFill, L.toolLogList);
    g.FillRectangle(&detailFill, L.toolLogDetail);
    g.Restore(frameClip);
    uiStrokeLine(g, L.toolLogList.X + L.toolLogList.Width,
                 L.toolLogList.Y, L.toolLogList.X + L.toolLogList.Width,
                 L.toolLogList.Y + L.toolLogList.Height, U_BORDER);

    uiToolLogClamp(L);
    uiDrawText(g, L"调用列表", gFontSmall, U_TEXT_SOFT,
               RectF(L.toolLogList.X + 22, L.toolLogList.Y + 13, 130, 22),
               StringAlignmentNear, StringAlignmentCenter);
    uiDrawText(g, std::to_wstring(count) + L" 条", gFontTiny, U_FAINT,
               RectF(L.toolLogList.X + L.toolLogList.Width - 92,
                     L.toolLogList.Y + 14, 70, 20),
               StringAlignmentFar, StringAlignmentCenter);

    const int visible = std::max(1, L.toolLogVisibleRows);
    for (int i = 0; i < visible; ++i) {
        const int index = gToolLogListScroll + i;
        if (index < 0 || index >= count) break;
        const UiToolLogEntry& entry = gToolLogEntries[index];
        const RectF row = uiToolLogRowRect(L, i);
        const bool selected = index == gToolLogSelected;
        const bool hot = gHotId == ID_TOOL_LOG_ROW_BASE + i;
        Color fill = selected ? Color(255, 34, 47, 67)
                              : hot ? Color(255, 34, 39, 47) : Color(0, 0, 0, 0);
        if (fill.GetA() > 0) uiFillRound(g, row, 10, fill);
        if (selected) {
            uiStrokeRound(g, row, 10, Color(165, 106, 160, 245), 1.0f);
            uiFillRound(g, RectF(row.X + 1, row.Y + 17, 3, 36), 1.5f, U_ACCENT);
        }
        RectF badge(row.X + 13, row.Y + 19, 32, 32);
        uiToolLogPaintBadge(g, badge, uiToolLogGlyph(entry.kind), entry.kind);
        Color titleColor = selected ? U_TEXT_C : U_TEXT_SOFT;
        Color statusColor = entry.failed ? U_DANGER : U_SUCCESS;
        uiDrawText(g, entry.displayName, gFontButton, titleColor,
                   RectF(row.X + 54, row.Y + 10, row.Width - 54 - 51, 22),
                   StringAlignmentNear, StringAlignmentCenter, true);
        uiDrawText(g, entry.failed ? L"失败" : L"成功", gFontTiny, statusColor,
                   RectF(row.X + row.Width - 44, row.Y + 11, 34, 20),
                   StringAlignmentFar, StringAlignmentCenter);
        std::wstring preview = L"#" + uiToolLogNumber(index + 1) + L"  " + entry.preview;
        uiDrawText(g, preview, gFontTiny,
                   selected ? Color(255, 175, 193, 219) : U_MUTED,
                   RectF(row.X + 54, row.Y + 36, row.Width - 54 - 12, 20),
                   StringAlignmentNear, StringAlignmentCenter, true);
    }
    if (count > visible) {
        const float trackX = L.toolLogList.X + L.toolLogList.Width - 5.0f;
        const float trackY = L.toolLogListRows.Y + 4;
        const float trackH = std::max(20.0f, L.toolLogListRows.Height - 10);
        const float thumbH = std::max(26.0f, trackH * visible / (float)count);
        const float travel = trackH - thumbH;
        const int maxFirst = count - visible;
        const float thumbY = trackY + travel * gToolLogListScroll /
                                      (float)std::max(1, maxFirst);
        uiFillRound(g, RectF(trackX, trackY, 3, trackH), 1.5f,
                    Color(115, 64, 72, 88));
        uiFillRound(g, RectF(trackX, thumbY, 3, thumbH), 1.5f, U_MUTED);
    }

    uiToolLogPaintDetail(g, L);

    const float footerY = m.Y + m.Height - 45;
    uiStrokeLine(g, m.X + 1, footerY, m.X + m.Width - 1, footerY, U_BORDER);
    std::wstring hints = L"↑ ↓ 选择记录    PgUp PgDn 滚动    Esc 关闭";
    if (count > visible) hints += L"    滚轮浏览";
    uiDrawText(g, hints, gFontTiny, U_FAINT,
               RectF(m.X + 29, footerY + 10, m.Width - 310, 24),
               StringAlignmentNear, StringAlignmentCenter);
    uiDrawText(g, L"仅当前会话 · 长记录可能已截断", gFontTiny, U_FAINT,
               RectF(m.X + m.Width - 300, footerY + 10, 272, 24),
               StringAlignmentFar, StringAlignmentCenter);
}
