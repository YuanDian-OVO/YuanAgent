// Session search and export surfaces.  This is deliberately kept in the UI
// layer: searching and exporting only take snapshots of in-memory sessions.

static HWND gSessionSearchEdit = NULL;
static AgentSessionSearchResult gSessionSearchResult;
static int gSessionSearchSelected = 0;
static int gSessionSearchScroll = 0;
static std::wstring gSessionExportError;

static bool uiSessionModalOpen() {
    return gSessionSearchOpen || gSessionExportOpen;
}

static bool uiSessionModalIdle() {
    return !gBusy && !gApiOpen && !gSessionSearchOpen && !gSessionExportOpen;
}

static float uiSessionMeasure(Graphics& g, const std::wstring& text, const Font* font) {
    float w = 0, h = 0;
    uiMeasureText(g, text, font, 100000.0f, w, h);
    return w;
}

// Move only on UTF-16 code point boundaries.  Search snippets may contain
// emoji or other supplementary-plane characters.
static std::vector<size_t> uiSessionWidthBounds(const std::wstring& text) {
    std::vector<size_t> bounds;
    size_t i = 0;
    while (i <= text.size()) {
        bounds.push_back(i);
        if (i == text.size()) break;
        if (text[i] >= 0xd800 && text[i] <= 0xdbff && i + 1 < text.size() &&
            text[i + 1] >= 0xdc00 && text[i + 1] <= 0xdfff) i += 2;
        else ++i;
    }
    return bounds;
}

static std::wstring uiSessionFitPrefix(Graphics& g, const std::wstring& source,
                                        float maxWidth, const std::wstring& suffix) {
    float suffixWidth = uiSessionMeasure(g, suffix, gFontSmall);
    if (maxWidth < suffixWidth) return L"";
    if (uiSessionMeasure(g, source, gFontSmall) + suffixWidth <= maxWidth)
        return source + suffix;
    std::vector<size_t> bounds = uiSessionWidthBounds(source);
    size_t lo = 0, hi = bounds.size() - 1;
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        std::wstring candidate = source.substr(0, bounds[mid]) + suffix;
        if (uiSessionMeasure(g, candidate, gFontSmall) <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    if (lo == 0) return L"";
    return source.substr(0, bounds[lo]) + suffix;
}

static std::wstring uiSessionFitSuffix(Graphics& g, const std::wstring& source, float maxWidth) {
    if (source.empty()) return L"";
    if (uiSessionMeasure(g, source, gFontSmall) <= maxWidth) return source;
    float markerWidth = uiSessionMeasure(g, L"…", gFontSmall);
    if (maxWidth < markerWidth) return L"";
    std::vector<size_t> bounds = uiSessionWidthBounds(source);
    // Find the earliest suffix that fits alongside a leading ellipsis.
    size_t lo = 1, hi = bounds.size();
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        std::wstring candidate = L"…" + source.substr(bounds[mid]);
        if (uiSessionMeasure(g, candidate, gFontSmall) <= maxWidth) hi = mid;
        else lo = mid + 1;
    }
    if (lo >= bounds.size()) return L"";
    std::wstring candidate = L"…" + source.substr(bounds[lo]);
    if (uiSessionMeasure(g, candidate, gFontSmall) <= maxWidth) return candidate;
    return L"";
}

struct UiSessionSnippetView {
    std::wstring prefix;
    std::wstring match;
    int matchHighlight;
    std::wstring suffix;
};

static UiSessionSnippetView uiSessionSnippetView(Graphics& g, const AgentSessionSearchHit& hit,
                                                  float maxWidth) {
    UiSessionSnippetView view;
    view.matchHighlight = 0;
    const std::wstring& source = hit.snippet;
    size_t begin = hit.matchOffset < 0 ? 0 : (size_t)hit.matchOffset;
    size_t length = hit.matchLength < 0 ? 0 : (size_t)hit.matchLength;
    if (begin > source.size()) begin = source.size();
    if (length > source.size() - begin) length = source.size() - begin;
    if (length == 0) {
        view.prefix = uiSessionFitPrefix(g, source, maxWidth, L"…");
        return view;
    }
    std::wstring match = source.substr(begin, length);
    bool matchClipped = false;
    if (uiSessionMeasure(g, match, gFontSmall) > maxWidth) {
        match = uiSessionFitPrefix(g, match, maxWidth, L"…");
        matchClipped = !match.empty();
        if (matchClipped) match.resize(match.size() - 1);
    }
    view.match = match;
    view.matchHighlight = (int)match.size();
    float matchWidth = uiSessionMeasure(g, match, gFontSmall);
    if (matchClipped && !match.empty()) {
        view.match += L"…";
        matchWidth = uiSessionMeasure(g, view.match, gFontSmall);
    }
    float remaining = std::max(0.0f, maxWidth - matchWidth);
    if (remaining > 8 && begin > 0) {
        std::wstring before = source.substr(0, begin);
        std::wstring left = uiSessionFitSuffix(g, before, remaining * 0.40f);
        view.prefix = left;
        remaining = std::max(0.0f, remaining - uiSessionMeasure(g, left, gFontSmall));
    }
    if (remaining > 8 && begin + length < source.size()) {
        std::wstring right = source.substr(begin + length);
        std::wstring visible = uiSessionFitPrefix(g, right, remaining, L"…");
        if (uiSessionMeasure(g, right, gFontSmall) <= remaining) visible = right;
        view.suffix = visible;
    }
    return view;
}

static std::wstring uiSessionSearchFieldLabel(const AgentSessionSearchHit& hit) {
    std::wstring label;
    if (hit.field == "title") label = L"会话标题";
    else if (hit.field == "content") {
        if (hit.role == "user") label = L"消息 · 你";
        else if (hit.role == "assistant") label = L"消息 · 助手";
        else label = L"消息";
    } else if (hit.field == "reasoning") label = L"思考过程";
    else if (hit.field == "tool" || hit.field == "tool_log") label = L"工具记录";
    else if (hit.field == "error") label = L"错误信息";
    else label = toWide(hit.field);
    if (hit.occurrences > 1) label += L" · " + std::to_wstring(hit.occurrences) + L" 处";
    return label;
}

static void uiSessionCloseSearch(bool restoreFocus) {
    if (!gSessionSearchOpen) return;
    gSessionSearchOpen = false;
    gSessionSearchResult = AgentSessionSearchResult();
    gSessionSearchSelected = 0;
    gSessionSearchScroll = 0;
    if (gSessionSearchEdit) SetWindowTextW(gSessionSearchEdit, L"");
    if (gWindow) {
        uiLayoutControls(gWindow);
        if (restoreFocus && gInput) SetFocus(gInput);
        InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiSessionCloseExport(bool restoreFocus) {
    if (!gSessionExportOpen) return;
    gSessionExportOpen = false;
    gSessionExportError.clear();
    if (gWindow) {
        uiLayoutControls(gWindow);
        if (restoreFocus && gInput) SetFocus(gInput);
        InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiSessionOpenSearch() {
    if (gBusy || gApiOpen) return;
    if (gSessionExportOpen) uiSessionCloseExport(false);
    gOpenPolicyMenu = UI_MENU_NONE;
    uiFileRefClose();
    gSessionSearchOpen = true;
    gSessionSearchResult = AgentSessionSearchResult();
    gSessionSearchSelected = 0;
    gSessionSearchScroll = 0;
    if (gSessionSearchEdit) SetWindowTextW(gSessionSearchEdit, L"");
    if (gWindow) {
        uiLayoutControls(gWindow);
        if (gSessionSearchEdit) SetFocus(gSessionSearchEdit);
        InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiSessionOpenExport() {
    if (gBusy || gApiOpen || gCurrentSession < 0 || gCurrentSession >= (int)gSessions.size()) return;
    if (gSessionSearchOpen) uiSessionCloseSearch(false);
    gOpenPolicyMenu = UI_MENU_NONE;
    uiFileRefClose();
    gSessionExportOpen = true;
    gSessionExportError.clear();
    if (gWindow) {
        uiLayoutControls(gWindow);
        SetFocus(gWindow);
        InvalidateRect(gWindow, NULL, FALSE);
    }
}

static void uiSessionSearchChanged() {
    if (!gSessionSearchOpen || !gSessionSearchEdit) return;
    std::wstring query = uiControlText(gSessionSearchEdit);
    const std::wstring trimmed = agentSessionTrim(query);
    if (trimmed.empty() || trimmed.size() > AGENT_SESSION_SEARCH_MAX_QUERY)
        gSessionSearchResult = AgentSessionSearchResult();
    else
        gSessionSearchResult = agentSearchSessions(gSessions, toUtf8(trimmed),
                                                   AGENT_SESSION_SEARCH_MAX_HITS);
    gSessionSearchSelected = 0;
    gSessionSearchScroll = 0;
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static void uiSessionSearchEnsureVisible(const UiLayout& L) {
    int count = (int)gSessionSearchResult.hits.size();
    int rows = std::max(1, L.sessionSearchRowCount);
    gSessionSearchScroll = std::max(0, std::min(gSessionSearchScroll, std::max(0, count - rows)));
    if (gSessionSearchSelected < 0) gSessionSearchSelected = 0;
    if (count > 0 && gSessionSearchSelected >= count) gSessionSearchSelected = count - 1;
    if (gSessionSearchSelected < gSessionSearchScroll)
        gSessionSearchScroll = gSessionSearchSelected;
    if (gSessionSearchSelected >= gSessionSearchScroll + rows)
        gSessionSearchScroll = gSessionSearchSelected - rows + 1;
    gSessionSearchScroll = std::max(0, std::min(gSessionSearchScroll, std::max(0, count - rows)));
}

static void uiSessionSearchMove(int delta) {
    int count = (int)gSessionSearchResult.hits.size();
    if (count <= 0) return;
    gSessionSearchSelected = std::max(0, std::min(count - 1, gSessionSearchSelected + delta));
    uiSessionSearchEnsureVisible(uiCurrentLayout());
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static void uiSessionSearchScrollBy(int delta) {
    int count = (int)gSessionSearchResult.hits.size();
    if (count <= 0) return;
    UiLayout L = uiCurrentLayout();
    int rows = std::max(1, L.sessionSearchRowCount);
    int next = gSessionSearchScroll + delta;
    next = std::max(0, std::min(next, std::max(0, count - rows)));
    if (next == gSessionSearchScroll) return;
    gSessionSearchScroll = next;
    if (gSessionSearchSelected < next) gSessionSearchSelected = next;
    if (gSessionSearchSelected >= next + rows)
        gSessionSearchSelected = std::min(count - 1, next + rows - 1);
    if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
}

static void uiSessionOpenHit(int hitIndex) {
    if (hitIndex < 0 || hitIndex >= (int)gSessionSearchResult.hits.size()) return;
    const AgentSessionSearchHit hit = gSessionSearchResult.hits[hitIndex];
    if (hit.sessionIndex < 0 || hit.sessionIndex >= (int)gSessions.size()) return;
    if (gBusy) return;
    selectSession(hit.sessionIndex);
    uiSessionCloseSearch(true);
    std::wstring where = L"会话";
    if (hit.field == "title") where = L"标题";
    else if (hit.field == "content") where = L"消息";
    else if (hit.field == "reasoning") where = L"思考过程";
    else if (hit.field == "tool" || hit.field == "tool_log") where = L"工具记录";
    else if (hit.field == "error") where = L"错误信息";
    setStatus(L"已打开会话 · 匹配在「" + where + L"」 · " + toWide(gSessions[hit.sessionIndex].name));
    if (gInput) SetFocus(gInput);
}

static std::wstring uiSessionSafeFileName(const std::wstring& title) {
    std::wstring safe;
    for (size_t i = 0; i < title.size(); ++i) {
        wchar_t c = title[i];
        if (c < 32 || wcschr(L"<>:\"/\\|?*", c)) safe += L'_';
        else safe += c;
    }
    while (!safe.empty() && (safe[safe.size() - 1] == L' ' || safe[safe.size() - 1] == L'.'))
        safe.erase(safe.size() - 1);
    if (safe.empty()) safe = L"未命名会话";
    if (safe.size() > 64) {
        size_t cut = 64;
        if (safe[cut - 1] >= 0xd800 && safe[cut - 1] <= 0xdbff) --cut;
        safe.resize(cut);
    }
    return safe;
}

static bool uiSessionWriteExportFile(const std::wstring& path, const std::string& content,
                                     std::wstring& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法创建导出文件（Windows 错误 " + std::to_wstring(GetLastError()) +
                L"）。请检查保存位置和磁盘空间。";
        return false;
    }
    static const unsigned char bom[3] = { 0xef, 0xbb, 0xbf };
    DWORD written = 0;
    bool ok = WriteFile(file, bom, sizeof(bom), &written, NULL) != FALSE &&
              written == sizeof(bom);
    DWORD errorCode = ok ? 0 : GetLastError();
    size_t offset = 0;
    while (ok && offset < content.size()) {
        size_t remaining = content.size() - offset;
        DWORD chunk = (DWORD)std::min<size_t>(remaining, 1024u * 1024u);
        written = 0;
        ok = WriteFile(file, content.data() + offset, chunk, &written, NULL) != FALSE &&
             written == chunk && written > 0;
        if (!ok) errorCode = GetLastError();
        offset += written;
        if (!written) ok = false;
    }
    if (ok && FlushFileBuffers(file) == FALSE) {
        ok = false;
        errorCode = GetLastError();
    }
    CloseHandle(file);
    if (!ok) {
        error = L"写入导出文件失败（Windows 错误 " + std::to_wstring(errorCode) +
                L"）。文件可能不完整，请检查磁盘空间后重试。";
        return false;
    }
    return true;
}

static void uiSessionExportCurrent(bool json) {
    if (!gSessionExportOpen || gCurrentSession < 0 ||
        gCurrentSession >= (int)gSessions.size()) return;
    const ChatSession& session = gSessions[gCurrentSession];
    const std::string content = json ? agentSessionExportJson(session)
                                     : agentSessionExportMarkdown(session);
    gSessionExportError.clear();
    if (content.size() > AGENT_SESSION_EXPORT_MAX_BYTES) {
        gSessionExportError = L"会话内容超过 32 MiB 的导出上限，未写入文件。";
        if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
        return;
    }
    std::vector<wchar_t> path(32768, L'\0');
    std::wstring suggested = L"YuanAgent - " + uiSessionSafeFileName(toWide(session.name)) +
                             (json ? L".json" : L".md");
    if (suggested.size() + 1 > path.size()) suggested.resize(path.size() - 1);
    std::copy(suggested.begin(), suggested.end(), path.begin());
    OPENFILENAMEW dialog;
    ZeroMemory(&dialog, sizeof(dialog));
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = gWindow;
    dialog.lpstrFilter = json
        ? L"JSON 文件 (*.json)\0*.json\0所有文件 (*.*)\0*.*\0\0"
        : L"Markdown 文档 (*.md)\0*.md\0所有文件 (*.*)\0*.*\0\0";
    dialog.nFilterIndex = 1;
    dialog.lpstrFile = &path[0];
    dialog.nMaxFile = (DWORD)path.size();
    dialog.lpstrTitle = json ? L"导出当前会话为 JSON" : L"导出当前会话为 Markdown";
    dialog.lpstrDefExt = json ? L"json" : L"md";
    dialog.Flags = OFN_EXPLORER | OFN_HIDEREADONLY | OFN_NOCHANGEDIR |
                   OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
    if (!GetSaveFileNameW(&dialog)) {
        DWORD code = CommDlgExtendedError();
        if (code) {
            gSessionExportError = L"无法打开保存对话框（Windows 错误 " +
                                  std::to_wstring(code) + L"）。";
            if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
        }
        if (gWindow) SetFocus(gWindow);
        return;
    }
    std::wstring exportedPath(&path[0]);
    std::wstring writeError;
    if (!uiSessionWriteExportFile(exportedPath, content, writeError)) {
        gSessionExportError = writeError;
        if (gWindow) {
            SetFocus(gWindow);
            InvalidateRect(gWindow, NULL, FALSE);
        }
        return;
    }
    const std::wstring format = json ? L"JSON" : L"Markdown";
    uiSessionCloseExport(true);
    setStatus(L"已导出 " + format + L" · " + exportedPath);
}

static void uiSessionPaintClose(Graphics& g, const RectF& r, int id) {
    bool hot = gHotId == id;
    if (hot) uiFillRound(g, r, 8, U_SURFACE_HOVER);
    Color c = hot ? U_TEXT_C : U_MUTED;
    float cx = r.X + r.Width * 0.5f, cy = r.Y + r.Height * 0.5f;
    uiStrokeLine(g, cx - 5, cy - 5, cx + 5, cy + 5, c, 1.55f);
    uiStrokeLine(g, cx + 5, cy - 5, cx - 5, cy + 5, c, 1.55f);
}

static void uiSessionPaintSearch(Graphics& g, const UiLayout& L) {
    const RectF& m = L.sessionSearchModal;
    bool focused = gSessionSearchEdit && GetFocus() == gSessionSearchEdit;
    RectF title(m.X + 28, m.Y + 22, m.Width - 90, 30);
    uiDrawText(g, L"搜索全部会话", gFontTitle, U_TEXT_C, title,
               StringAlignmentNear, StringAlignmentCenter);
    uiDrawText(g, L"在标题、消息、思考过程和工具记录中查找 · 不区分大小写", gFontSmall,
               U_MUTED, RectF(m.X + 28, m.Y + 56, m.Width - 56, 20),
               StringAlignmentNear, StringAlignmentCenter);
    uiSessionPaintClose(g, L.sessionSearchClose, ID_SESSION_SEARCH_CLOSE);

    uiFillRound(g, L.sessionSearchBox, 10, UI_INPUT_BG);
    uiStrokeRound(g, L.sessionSearchBox, 10, focused ? Color(190, 110, 168, 254) : U_BORDER_STRONG,
                  focused ? 1.3f : 1.0f);
    float sx = L.sessionSearchBox.X + 12, sy = L.sessionSearchBox.Y + 11;
    Pen searchPen(focused ? U_ACCENT_SOFT : U_MUTED, 1.5f);
    g.DrawEllipse(&searchPen, sx, sy, 10.0f, 10.0f);
    g.DrawLine(&searchPen, sx + 8.5f, sy + 8.5f, sx + 15, sy + 15);

    std::wstring query = gSessionSearchEdit ? uiControlText(gSessionSearchEdit) : L"";
    if (!query.empty()) {
        uiSessionPaintClose(g, L.sessionSearchClear, ID_SESSION_SEARCH_CLEAR);
    }

    const std::wstring trimmed = agentSessionTrim(query);
    const int hitCount = (int)gSessionSearchResult.hits.size();
    std::wstring summary;
    Color summaryColor = U_MUTED;
    bool tooLong = trimmed.size() > AGENT_SESSION_SEARCH_MAX_QUERY;
    if (trimmed.empty()) {
        summary = L"输入关键词开始搜索";
    } else if (tooLong) {
        summary = L"关键词过长 · 请缩短到 256 个字符以内";
        summaryColor = U_DANGER;
    } else if (hitCount == 0) {
        summary = L"没有找到匹配";
    } else {
        int sessionCount = 0;
        for (size_t i = 0; i < gSessionSearchResult.hits.size(); ++i) {
            int si = gSessionSearchResult.hits[i].sessionIndex;
            bool seen = false;
            for (size_t j = 0; j < i; ++j)
                if (gSessionSearchResult.hits[j].sessionIndex == si) { seen = true; break; }
            if (!seen) ++sessionCount;
        }
        summary = L"找到 " + std::to_wstring(gSessionSearchResult.totalHits) + L" 条匹配";
        if (gSessionSearchResult.truncated)
            summary += L"（显示前 " + std::to_wstring(hitCount) + L" 条）";
        summary += L" · 共 " + std::to_wstring(gSessionSearchResult.totalOccurrences) +
                   L" 处 · " + std::to_wstring(sessionCount) + L" 个会话";
        summaryColor = U_TEXT_SOFT;
    }
    uiDrawText(g, summary, gFontSmall, summaryColor,
               RectF(m.X + 30, m.Y + 136, m.Width - 60, 20),
               StringAlignmentNear, StringAlignmentCenter, true);

    RectF rowsArea(m.X + 20, m.Y + 158, m.Width - 40,
                   m.Height - 158 - 58);
    if (hitCount == 0) {
        float cx = m.X + m.Width * 0.5f;
        float iy = m.Y + 242;
        Pen emptyPen(U_FAINT, 1.8f);
        g.DrawEllipse(&emptyPen, cx - 20, iy - 20, 30.0f, 30.0f);
        g.DrawLine(&emptyPen, cx + 8, iy + 8, cx + 21, iy + 21);
        if (trimmed.empty()) {
            uiDrawText(g, L"找回之前聊过什么", gFontButton, U_TEXT_SOFT,
                       RectF(m.X + 40, m.Y + 302, m.Width - 80, 28),
                       StringAlignmentCenter, StringAlignmentCenter);
            uiDrawText(g, L"输入关键词，结果会随着输入实时更新", gFontSmall, U_MUTED,
                       RectF(m.X + 40, m.Y + 332, m.Width - 80, 22),
                       StringAlignmentCenter, StringAlignmentCenter);
        } else if (tooLong) {
            uiDrawText(g, L"请输入更短的关键词", gFontButton, U_TEXT_SOFT,
                       RectF(m.X + 40, m.Y + 302, m.Width - 80, 28),
                       StringAlignmentCenter, StringAlignmentCenter);
            uiDrawText(g, L"最多支持 256 个字符", gFontSmall, U_MUTED,
                       RectF(m.X + 40, m.Y + 332, m.Width - 80, 22),
                       StringAlignmentCenter, StringAlignmentCenter);
        } else {
            uiDrawText(g, L"换个关键词试试", gFontButton, U_TEXT_SOFT,
                       RectF(m.X + 40, m.Y + 302, m.Width - 80, 28),
                       StringAlignmentCenter, StringAlignmentCenter);
            uiDrawText(g, L"可以搜索标题、消息正文、思考过程、工具记录和错误信息", gFontSmall, U_MUTED,
                       RectF(m.X + 40, m.Y + 332, m.Width - 80, 22),
                       StringAlignmentCenter, StringAlignmentCenter);
        }
    } else {
        uiSessionSearchEnsureVisible(L);
        float pitch = 68.0f;
        float rowH = 62.0f;
        float maxSnippetWidth = m.Width - 56 - 30;
        for (int i = 0; i < L.sessionSearchRowCount; ++i) {
            int index = gSessionSearchScroll + i;
            if (index >= hitCount) break;
            const AgentSessionSearchHit& hit = gSessionSearchResult.hits[index];
            if (hit.sessionIndex < 0 || hit.sessionIndex >= (int)gSessions.size()) continue;
            const RectF& row = L.sessionSearchRows[i];
            bool selected = index == gSessionSearchSelected;
            bool hot = gHotId == ID_SESSION_SEARCH_RESULT_BASE + i;
            Color fill = selected ? Color(255, 37, 50, 69) : hot ? U_SURFACE_HOVER : Color(0, 0, 0, 0);
            if (fill.GetA() > 0) uiFillRound(g, row, 9, fill);
            if (selected) {
                uiStrokeRound(g, row, 9, Color(140, 110, 168, 254), 1.0f);
                uiFillRound(g, RectF(row.X + 1, row.Y + 17, 3, 28), 1.5f, U_ACCENT);
            }
            std::wstring name = toWide(gSessions[hit.sessionIndex].name);
            Color nameColor = selected ? U_ACCENT_SOFT : (hot ? U_TEXT_C : U_TEXT_SOFT);
            uiDrawText(g, name, gFontBody, nameColor,
                       RectF(row.X + 16, row.Y + 7, row.Width - 210, 21),
                       StringAlignmentNear, StringAlignmentCenter, true);
            std::wstring label = uiSessionSearchFieldLabel(hit);
            uiDrawText(g, label, gFontTiny, selected ? Color(255, 153, 190, 238) : U_MUTED,
                       RectF(row.X + row.Width - 198, row.Y + 7, 184, 21),
                       StringAlignmentFar, StringAlignmentCenter, true);

            UiSessionSnippetView view = uiSessionSnippetView(g, hit,
                std::max(40.0f, row.Width - 32.0f));
            float tx = row.X + 16, ty = row.Y + 32;
            float prefixW = uiSessionMeasure(g, view.prefix, gFontSmall);
            float matchW = uiSessionMeasure(g, view.match, gFontSmall);
            uiDrawText(g, view.prefix, gFontSmall, U_TEXT_SOFT,
                       RectF(tx, ty, std::max(1.0f, prefixW + 2), 22),
                       StringAlignmentNear, StringAlignmentCenter);
            if (view.matchHighlight > 0) {
                std::wstring lit = view.match.substr(0, (size_t)view.matchHighlight);
                float litW = uiSessionMeasure(g, lit, gFontSmall);
                Color highlightBg(255, 44, 60, 84);
                uiFillRound(g, RectF(tx + prefixW - 1, ty + 1, litW + 2, 19), 3, highlightBg);
                uiDrawText(g, lit, gFontSmall, Color(255, 226, 236, 255),
                           RectF(tx + prefixW, ty, litW + 2, 22),
                           StringAlignmentNear, StringAlignmentCenter);
                std::wstring tail = view.match.substr((size_t)view.matchHighlight);
                if (!tail.empty()) {
                    float litTail = uiSessionMeasure(g, tail, gFontSmall);
                    uiDrawText(g, tail, gFontSmall, Color(226, 236, 255),
                               RectF(tx + prefixW + litW, ty, litTail + 2, 22),
                               StringAlignmentNear, StringAlignmentCenter);
                }
            }
            if (!view.suffix.empty()) {
                uiDrawText(g, view.suffix, gFontSmall, U_MUTED,
                           RectF(tx + prefixW + matchW, ty, row.Width, 22),
                           StringAlignmentNear, StringAlignmentCenter);
            }
        }
        if (hitCount > L.sessionSearchRowCount) {
            float trackX = m.X + m.Width - 16;
            float trackY = L.sessionSearchRows[0].Y + 4;
            float trackH = L.sessionSearchRows[L.sessionSearchRowCount - 1].Y +
                           L.sessionSearchRows[L.sessionSearchRowCount - 1].Height - 4 - trackY;
            float thumbH = std::max(24.0f, trackH * L.sessionSearchRowCount / (float)hitCount);
            int maxFirst = hitCount - L.sessionSearchRowCount;
            float thumbY = trackY + (trackH - thumbH) * gSessionSearchScroll /
                                   (float)std::max(1, maxFirst);
            uiFillRound(g, RectF(trackX, trackY, 3, trackH), 1.5f, Color(120, 55, 61, 74));
            uiFillRound(g, RectF(trackX, thumbY, 3, thumbH), 1.5f, U_MUTED);
        }
    }
    uiStrokeLine(g, m.X + 28, m.Y + m.Height - 50, m.X + m.Width - 28,
                 m.Y + m.Height - 50, Color(255, 43, 48, 59));
    std::wstring hints = L"↑ ↓ 选择    Enter 打开    Esc 关闭";
    if (hitCount > L.sessionSearchRowCount) hints += L"    滚轮浏览";
    uiDrawText(g, hints, gFontTiny, U_FAINT,
               RectF(m.X + 30, m.Y + m.Height - 43, m.Width - 150, 24),
               StringAlignmentNear, StringAlignmentCenter);
    if (!trimmed.empty() && !tooLong && hitCount > 0)
        uiDrawText(g, toWide(std::to_string(gSessionSearchResult.totalHits) + " hits"),
                   gFontTiny, U_FAINT,
                   RectF(m.X + m.Width - 160, m.Y + m.Height - 43, 130, 24),
                   StringAlignmentFar, StringAlignmentCenter);
}

static void uiSessionPaintExport(Graphics& g, const UiLayout& L) {
    const RectF& m = L.sessionExportModal;
    uiDrawText(g, L"导出当前会话", gFontTitle, U_TEXT_C,
               RectF(m.X + 30, m.Y + 22, m.Width - 90, 30),
               StringAlignmentNear, StringAlignmentCenter);
    uiDrawText(g, L"保存为便于阅读的文档，或保留完整数据的结构化文件。", gFontSmall, U_MUTED,
               RectF(m.X + 30, m.Y + 60, m.Width - 60, 24),
               StringAlignmentNear, StringAlignmentCenter, true);
    uiSessionPaintClose(g, L.sessionExportClose, ID_SESSION_EXPORT_CLOSE);
    if (gCurrentSession < 0 || gCurrentSession >= (int)gSessions.size()) return;
    const ChatSession& session = gSessions[gCurrentSession];
    uiFillRound(g, L.sessionExportSummary, 9, U_SURFACE_HOVER);
    uiFillRound(g, RectF(m.X + 30, m.Y + 104, 3, 28), 1.5f, U_ACCENT);
    uiDrawText(g, toWide(session.name), gFontBody, U_TEXT_SOFT,
               RectF(m.X + 47, m.Y + 98, m.Width - 247, 24),
               StringAlignmentNear, StringAlignmentCenter, true);
    std::wstring stats = std::to_wstring(session.messages.size()) + L" 条消息 · " +
                         std::to_wstring(session.toolLog.size()) + L" 条工具记录";
    uiDrawText(g, stats, gFontTiny, U_MUTED,
               RectF(m.X + m.Width - 190, m.Y + 100, 160, 20),
               StringAlignmentFar, StringAlignmentCenter, true);

    struct ExportChoice { RectF rect; const wchar_t* badge; std::wstring title, body, foot; };
    bool mdHot = gHotId == ID_SESSION_EXPORT_MD;
    bool jsonHot = gHotId == ID_SESSION_EXPORT_JSON;
    bool mdPressed = gPressedId == ID_SESSION_EXPORT_MD;
    bool jsonPressed = gPressedId == ID_SESSION_EXPORT_JSON;
    UiLayout* unused = NULL; (void)unused;
    const RectF choices[2] = { L.sessionExportMarkdown, L.sessionExportJson };
    const wchar_t* badges[2] = { L"MD", L"{ }" };
    const std::wstring titles[2] = { L"Markdown 文档", L"JSON 数据" };
    const std::wstring bodies[2] = {
        L"适合阅读、分享和归档。\n保留会话标题、消息正文和思考过程。\n不包含系统消息与原始响应。",
        L"适合备份和程序读取。\n包含会话元数据、完整消息字段，\n以及原始响应和其他结构化信息。"
    };
    const std::wstring foots[2] = { L"保存为 .md", L"保存为 .json" };
    for (int i = 0; i < 2; ++i) {
        bool hot = i == 0 ? mdHot : jsonHot;
        bool pressed = i == 0 ? mdPressed : jsonPressed;
        Color fill = pressed ? Color(255, 39, 52, 69) : hot ? Color(255, 37, 45, 59)
                                                             : Color(255, 32, 36, 45);
        Color border = hot || pressed ? Color(160, 110, 168, 254) : Color(255, 52, 58, 71);
        uiFillRound(g, choices[i], 12, fill);
        uiStrokeRound(g, choices[i], 12, border, hot || pressed ? 1.2f : 1.0f);
        Color badgeBg = i == 0 ? Color(64, 110, 168, 254) : Color(58, 239, 178, 91);
        Color badgeText = i == 0 ? U_ACCENT_SOFT : Color(255, 245, 202, 143);
        RectF badge(choices[i].X + 18, choices[i].Y + 17, 48, 30);
        uiFillRound(g, badge, 7, badgeBg);
        uiDrawText(g, badges[i], i == 0 ? gFontTiny : gFontButton, badgeText, badge,
                   StringAlignmentCenter, StringAlignmentCenter);
        uiDrawText(g, titles[i], gFontButton, U_TEXT_C,
                   RectF(choices[i].X + 78, choices[i].Y + 16, choices[i].Width - 92, 30),
                   StringAlignmentNear, StringAlignmentCenter, true);
        uiDrawText(g, bodies[i], gFontSmall, U_MUTED,
                   RectF(choices[i].X + 20, choices[i].Y + 59, choices[i].Width - 40, 62),
                   StringAlignmentNear, StringAlignmentNear, false, true);
        uiDrawText(g, foots[i], gFontTiny, hot || pressed ? U_ACCENT_SOFT : Color(255,147,182,225),
                   RectF(choices[i].X + 20, choices[i].Y + choices[i].Height - 32,
                         choices[i].Width - 40, 20),
                   StringAlignmentNear, StringAlignmentCenter);
    }

    if (!gSessionExportError.empty()) {
        uiDrawText(g, gSessionExportError, gFontSmall, U_DANGER,
                   RectF(m.X + 30, m.Y + m.Height - 82, m.Width - 150, 22),
                   StringAlignmentNear, StringAlignmentCenter, true);
    } else {
        uiDrawText(g, L"只导出当前会话，不会修改或删除原始记录。", gFontTiny, U_FAINT,
                   RectF(m.X + 30, m.Y + m.Height - 82, m.Width - 150, 22),
                   StringAlignmentNear, StringAlignmentCenter);
    }
    bool cancelHot = gHotId == ID_SESSION_EXPORT_CANCEL;
    uiFillRound(g, L.sessionExportCancel, 8, cancelHot ? U_SURFACE_HOVER : Color(0, 0, 0, 0));
    uiStrokeRound(g, L.sessionExportCancel, 8, cancelHot ? U_BORDER_STRONG : U_BORDER);
    uiDrawText(g, L"取消", gFontSmall, cancelHot ? U_TEXT_C : U_TEXT_SOFT,
               L.sessionExportCancel, StringAlignmentCenter, StringAlignmentCenter);
}

static void uiPaintSessionModals(Graphics& g, const UiLayout& L) {
    if (!gSessionSearchOpen && !gSessionExportOpen) return;
    SolidBrush dim(Color(202, 4, 7, 11));
    g.FillRectangle(&dim, RectF(0, 0, (float)L.w, (float)L.h));
    const RectF& panel = gSessionSearchOpen ? L.sessionSearchModal : L.sessionExportModal;
    uiFillRound(g, RectF(panel.X + 2, panel.Y + 5, panel.Width, panel.Height), 17,
                Color(105, 0, 0, 0));
    uiFillRound(g, panel, 16, Color(255, 25, 28, 34));
    uiStrokeRound(g, panel, 16, Color(255, 65, 73, 90), 1.15f);
    if (gSessionSearchOpen) uiSessionPaintSearch(g, L);
    else uiSessionPaintExport(g, L);
}

static int uiSessionHitTest(const UiLayout& L, float fx, float fy) {
    if (gSessionSearchOpen) {
        if (uiInRect(L.sessionSearchClose, fx, fy)) return ID_SESSION_SEARCH_CLOSE;
        if (gSessionSearchEdit && GetWindowTextLengthW(gSessionSearchEdit) > 0 &&
            uiInRect(L.sessionSearchClear, fx, fy)) return ID_SESSION_SEARCH_CLEAR;
        for (int i = 0; i < L.sessionSearchRowCount; ++i) {
            if (uiInRect(L.sessionSearchRows[i], fx, fy))
                return gSessionSearchScroll + i < (int)gSessionSearchResult.hits.size()
                    ? ID_SESSION_SEARCH_RESULT_BASE + i : 0;
        }
        return 0;
    }
    if (gSessionExportOpen) {
        if (uiInRect(L.sessionExportClose, fx, fy)) return ID_SESSION_EXPORT_CLOSE;
        if (uiInRect(L.sessionExportMarkdown, fx, fy)) return ID_SESSION_EXPORT_MD;
        if (uiInRect(L.sessionExportJson, fx, fy)) return ID_SESSION_EXPORT_JSON;
        if (uiInRect(L.sessionExportCancel, fx, fy)) return ID_SESSION_EXPORT_CANCEL;
        return 0;
    }
    return -1;
}

static bool uiSessionAction(int id) {
    if (!uiSessionModalOpen()) return false;
    if (gSessionSearchOpen) {
        if (id == ID_SESSION_SEARCH_CLOSE) uiSessionCloseSearch(true);
        else if (id == ID_SESSION_SEARCH_CLEAR) {
            if (gSessionSearchEdit) {
                SetWindowTextW(gSessionSearchEdit, L"");
                SetFocus(gSessionSearchEdit);
            }
            uiSessionSearchChanged();
        } else if (id >= ID_SESSION_SEARCH_RESULT_BASE &&
                   id < ID_SESSION_SEARCH_RESULT_BASE + 32) {
            uiSessionOpenHit(gSessionSearchScroll + id - ID_SESSION_SEARCH_RESULT_BASE);
        }
        return true;
    }
    if (id == ID_SESSION_EXPORT_CLOSE || id == ID_SESSION_EXPORT_CANCEL) uiSessionCloseExport(true);
    else if (id == ID_SESSION_EXPORT_MD) uiSessionExportCurrent(false);
    else if (id == ID_SESSION_EXPORT_JSON) uiSessionExportCurrent(true);
    return true;
}

static LRESULT CALLBACK uiSessionSearchSubclass(HWND hwnd, UINT message, WPARAM wParam,
                                                LPARAM lParam, UINT_PTR, DWORD_PTR) {
    if (message == WM_KEYDOWN) {
        if (wParam == VK_DOWN) {
            uiSessionSearchMove(1);
            return 0;
        }
        if (wParam == VK_UP) {
            uiSessionSearchMove(-1);
            return 0;
        }
        if (wParam == VK_NEXT) {
            uiSessionSearchMove(std::max(1, uiCurrentLayout().sessionSearchRowCount));
            return 0;
        }
        if (wParam == VK_PRIOR) {
            uiSessionSearchMove(-std::max(1, uiCurrentLayout().sessionSearchRowCount));
            return 0;
        }
        if (wParam == VK_RETURN && !(GetKeyState(VK_CONTROL) & 0x8000)) {
            uiSessionOpenHit(gSessionSearchSelected);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            uiSessionCloseSearch(true);
            return 0;
        }
    }
    if (message == WM_CHAR && (wParam == L'\r' || wParam == L'\n' || wParam == 27)) return 0;
    if (message == WM_MOUSEWHEEL) {
        return SendMessageW(gWindow, message, wParam, lParam);
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS) {
        LRESULT result = DefSubclassProc(hwnd, message, wParam, lParam);
        if (gWindow) InvalidateRect(gWindow, NULL, FALSE);
        return result;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}
