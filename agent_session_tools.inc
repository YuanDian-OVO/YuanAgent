// Offline session search and export.  These helpers only read the in-memory
// session snapshot; they never change a saved conversation or API settings.

static const int AGENT_SESSION_SEARCH_MAX_HITS = 200;
static const size_t AGENT_SESSION_SEARCH_MAX_QUERY = 256;
static const size_t AGENT_SESSION_EXPORT_MAX_BYTES = 32u * 1024u * 1024u;

struct AgentSessionSearchHit {
    int sessionIndex;
    int messageIndex;
    int recordIndex;
    std::string field;       // title, content, reasoning, tool, tool_log, error
    std::string role;
    std::wstring snippet;
    int matchOffset;
    int matchLength;
    int occurrences;
};

struct AgentSessionSearchResult {
    std::vector<AgentSessionSearchHit> hits;
    int totalHits;
    int totalOccurrences;
    bool truncated;
    AgentSessionSearchResult() : totalHits(0), totalOccurrences(0), truncated(false) {}
};

static wchar_t agentSessionFoldWide(wchar_t c) {
    // Match ordinary Latin, Greek and Cyrillic letters without depending on
    // the process locale.  Chinese and other caseless scripts pass through.
    if (c >= L'A' && c <= L'Z') return c + 32;
    if (c >= 0x00c0 && c <= 0x00de && c != 0x00d7) return c + 32;
    if (c >= 0x0410 && c <= 0x042f) return c + 32;
    if (c >= 0x0400 && c <= 0x040f) return c + 0x50;
    if (c == 0x0401) return 0x0451;
    if (c >= 0x0391 && c <= 0x03a1) return c + 0x20;
    if (c >= 0x03a3 && c <= 0x03ab) return c + 0x20;
    return c;
}

static std::wstring agentSessionFoldString(const std::wstring& s) {
    std::wstring out(s.size(), L'\0');
    for (size_t i = 0; i < s.size(); ++i) out[i] = agentSessionFoldWide(s[i]);
    return out;
}

static bool agentSessionSpace(wchar_t c) {
    return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' ||
           c == 0x3000 || c == 0x00a0;
}

static std::wstring agentSessionTrim(const std::wstring& s) {
    size_t first = 0, last = s.size();
    while (first < last && agentSessionSpace(s[first])) ++first;
    while (last > first && agentSessionSpace(s[last - 1])) --last;
    return s.substr(first, last - first);
}

static std::wstring agentSessionSnippet(const std::wstring& source, size_t at, size_t length,
                                         size_t& begin) {
    const size_t budget = 220;
    begin = at > 64 ? at - 64 : 0;
    size_t end = std::min(source.size(), std::max(begin + budget, at + length));
    if (end < at + length) {
        end = std::min(source.size(), at + length);
        begin = end > budget ? end - budget : 0;
    }
    std::wstring snippet;
    if (begin > 0) snippet += L'…';
    for (size_t i = begin; i < end; ++i) {
        wchar_t c = source[i];
        if (c == L'\r' || c == L'\n' || c == L'\t' || c < L' ') c = L' ';
        snippet += c;
    }
    if (end < source.size()) snippet += L'…';
    return snippet;
}

static void agentSessionSearchField(int sessionIndex, const std::string& field, int messageIndex,
                                    int recordIndex, const std::string& role,
                                    const std::wstring& source, const std::wstring& needle,
                                    const std::wstring& foldedNeedle, int maxHits,
                                    AgentSessionSearchResult& result) {
    if (source.empty() || needle.empty()) return;
    std::wstring folded = agentSessionFoldString(source);
    size_t pos = 0, first = std::wstring::npos;
    int occurrences = 0;
    while (pos <= folded.size()) {
        size_t found = folded.find(foldedNeedle, pos);
        if (found == std::wstring::npos) break;
        if (first == std::wstring::npos) first = found;
        ++occurrences;
        pos = found + std::max<size_t>(1, needle.size());
    }
    if (occurrences == 0) return;
    // Keep one result row per field so both counts stay accurate when a long
    // message repeats the query several times.
    ++result.totalHits;
    result.totalOccurrences += occurrences;
    if (result.hits.size() >= (size_t)maxHits) return;
    AgentSessionSearchHit hit;
    hit.sessionIndex = sessionIndex;
    hit.messageIndex = messageIndex;
    hit.recordIndex = recordIndex;
    hit.field = field;
    hit.role = role;
    size_t begin = 0;
    size_t length = std::min(needle.size(), source.size() - first);
    hit.snippet = agentSessionSnippet(source, first, length, begin);
    hit.matchOffset = (int)(first - begin + (begin > 0 ? 1 : 0));
    hit.matchLength = (int)std::min(needle.size(), source.size() - first);
    hit.occurrences = occurrences;
    result.hits.push_back(hit);
}

static AgentSessionSearchResult agentSearchSessions(const std::vector<ChatSession>& sessions,
                                                     const std::string& query, int maxHits) {
    AgentSessionSearchResult result;
    if (maxHits < 0) maxHits = 0;
    std::wstring needle = agentSessionTrim(toWide(query));
    if (needle.empty() || needle.size() > AGENT_SESSION_SEARCH_MAX_QUERY) return result;
    const std::wstring foldedNeedle = agentSessionFoldString(needle);
    for (size_t si = 0; si < sessions.size(); ++si) {
        const ChatSession& session = sessions[si];
        const int index = (int)si;
        agentSessionSearchField(index, "title", -1, -1, "", toWide(session.name),
                                needle, foldedNeedle, maxHits, result);
        for (size_t mi = 0; mi < session.messages.size(); ++mi) {
            const Message& msg = session.messages[mi];
            if (msg.role == "system") continue;
            if (msg.role.empty() || msg.role == "tool") continue;
            if (!msg.content.empty())
                agentSessionSearchField(index, "content", (int)mi, -1, msg.role,
                                        toWide(msg.content), needle, foldedNeedle, maxHits, result);
            if (!msg.reasoning.empty())
                agentSessionSearchField(index, "reasoning", (int)mi, -1, msg.role,
                                        toWide(msg.reasoning), needle, foldedNeedle, maxHits, result);
        }
        for (size_t ti = 0; ti < session.toolLog.size(); ++ti) {
            if (!session.toolLog[ti].empty())
                agentSessionSearchField(index, "tool_log", -1, (int)ti, "tool",
                                        toWide(session.toolLog[ti]), needle, foldedNeedle,
                                        maxHits, result);
        }
        if (!session.error.empty())
            agentSessionSearchField(index, "error", -1, -1, "",
                                    session.error, needle, foldedNeedle, maxHits, result);
    }
    result.truncated = result.totalHits > (int)result.hits.size();
    return result;
}

static std::string agentSessionPermissionLabel(const std::string& permission) {
    if (permission == PERM_READ_ONLY) return utf8FromWide(L"只读（read-only）");
    if (permission == PERM_WORKSPACE_WRITE) return utf8FromWide(L"工作区可写（workspace-write）");
    if (permission == PERM_FULL_ACCESS) return utf8FromWide(L"完全访问（danger-full-access）");
    return permission.empty() ? utf8FromWide(L"未记录") : permission;
}

static std::string agentSessionJsonString(const std::string& text) {
    return "\"" + jsonEscape(text) + "\"";
}

static std::string agentSessionExportJson(const ChatSession& session) {
    std::string out;
    out += "{\r\n";
    out += "  \"format\": \"yuanagent-session\",\r\n";
    out += "  \"version\": 1,\r\n";
    out += "  \"name\": " + agentSessionJsonString(session.name) + ",\r\n";
    out += "  \"workspace\": " + agentSessionJsonString(utf8FromWide(session.workspace)) + ",\r\n";
    out += "  \"permission\": " + agentSessionJsonString(session.permission) + ",\r\n";
    out += "  \"error\": " + agentSessionJsonString(utf8FromWide(session.error)) + ",\r\n";
    out += "  \"messages\": [";
    for (size_t i = 0; i < session.messages.size(); ++i) {
        const Message& msg = session.messages[i];
        out += i == 0 ? "\r\n" : ",\r\n";
        out += "    {\r\n";
        out += "      \"role\": " + agentSessionJsonString(msg.role) + ",\r\n";
        out += "      \"content\": " + agentSessionJsonString(msg.content) + ",\r\n";
        out += "      \"reasoning\": " + agentSessionJsonString(msg.reasoning) + ",\r\n";
        out += "      \"raw\": " + agentSessionJsonString(msg.raw) + "\r\n";
        out += "    }";
    }
    if (!session.messages.empty()) out += "\r\n  ";
    out += "],\r\n";
    out += "  \"tool_log\": [";
    for (size_t i = 0; i < session.toolLog.size(); ++i) {
        out += i == 0 ? "\r\n" : ",\r\n";
        out += "    " + agentSessionJsonString(session.toolLog[i]);
    }
    if (!session.toolLog.empty()) out += "\r\n  ";
    out += "]\r\n";
    out += "}\r\n";
    return out;
}

static std::string agentSessionNormalizeCrlf(const std::string& input) {
    std::string out;
    for (size_t i = 0; i < input.size(); ++i) {
        char c = input[i];
        if (c == '\r') {
            out += "\r\n";
            if (i + 1 < input.size() && input[i + 1] == '\n') ++i;
        } else if (c == '\n') {
            out += "\r\n";
        } else {
            out += c;
        }
    }
    return out;
}

static std::string agentSessionInline(const std::string& input) {
    std::string out = input;
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = (unsigned char)out[i];
        if (c == '\r' || c == '\n' || c == '\t' || c < 0x20) out[i] = ' ';
    }
    return out;
}

static void agentSessionAppendFence(std::string& out, const std::string& text,
                                     const std::string& language) {
    size_t longest = 0, run = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '`') {
            ++run;
            if (run > longest) longest = run;
        } else {
            run = 0;
        }
    }
    std::string fence(std::max<size_t>(3, longest + 1), '`');
    out += fence + language + "\r\n";
    out += text;
    if (!text.empty() && text[text.size() - 1] != '\n') out += "\r\n";
    out += fence + "\r\n";
}

static std::string agentSessionRoleLabel(const std::string& role) {
    if (role == "user") return utf8FromWide(L"用户");
    if (role == "assistant") return utf8FromWide(L"助手");
    if (role == "developer") return utf8FromWide(L"开发者");
    return role.empty() ? utf8FromWide(L"消息") : role;
}

static std::string agentSessionExportMarkdown(const ChatSession& session) {
    std::string out;
    out += "# " + agentSessionInline(session.name.empty() ? utf8FromWide(L"未命名会话") : session.name) + "\r\n\r\n";
    out += utf8FromWide(L"- 工作区：") +
           (session.workspace.empty() ? utf8FromWide(L"（未设置）")
                                      : agentSessionInline(utf8FromWide(session.workspace))) + "\r\n";
    out += utf8FromWide(L"- 权限：") + agentSessionPermissionLabel(session.permission) + "\r\n";
    if (!session.error.empty()) {
        out += utf8FromWide(L"- 错误：") + agentSessionInline(utf8FromWide(session.error)) + "\r\n";
    }
    out += "\r\n";
    out += utf8FromWide(L"## 对话") + "\r\n\r\n";
    bool any = false;
    for (size_t i = 0; i < session.messages.size(); ++i) {
        const Message& msg = session.messages[i];
        if (msg.role == "system" || msg.role == "tool") continue;
        if (msg.role == "assistant" && msg.content.empty() && msg.reasoning.empty()) continue;
        any = true;
        out += "### " + agentSessionRoleLabel(msg.role) + "\r\n\r\n";
        if (!msg.reasoning.empty()) {
            out += utf8FromWide(L"**思考过程**") + "\r\n\r\n";
            agentSessionAppendFence(out, agentSessionNormalizeCrlf(msg.reasoning),
                                    "text");
            out += "\r\n";
        }
        if (!msg.content.empty()) {
            out += agentSessionNormalizeCrlf(msg.content);
            if (out[out.size() - 1] != '\n') out += "\r\n";
            out += "\r\n";
        } else if (msg.reasoning.empty()) {
            out += utf8FromWide(L"（空消息）") + "\r\n\r\n";
        }
    }
    if (!any) out += utf8FromWide(L"（暂无对话）") + "\r\n\r\n";
    out += utf8FromWide(L"## 工具记录") + "\r\n\r\n";
    if (session.toolLog.empty()) {
        out += utf8FromWide(L"（无工具记录）") + "\r\n";
    } else {
        for (size_t i = 0; i < session.toolLog.size(); ++i) {
            out += "### " + utf8FromWide(L"记录 ") + std::to_string(i + 1) + "\r\n\r\n";
            agentSessionAppendFence(out, agentSessionNormalizeCrlf(session.toolLog[i]), "text");
            out += "\r\n";
        }
    }
    return out;
}
