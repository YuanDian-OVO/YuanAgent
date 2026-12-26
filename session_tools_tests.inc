// Offline checks for conversation search and Markdown/JSON export.
static void runSessionToolsTests() {
    std::printf("\nSession tools tests\n");
    ChatSession alpha;
    alpha.name = toUtf8(L"Alpha 项目");
    alpha.workspace = L"D:\\工作 区\\alpha";
    alpha.permission = PERM_WORKSPACE_WRITE;
    alpha.error = L"Alpha error shared";
    Message systemMessage = {"system", "SYSTEM_SECRET_42 shared alpha", "opaque-system", ""};
    Message userMessage = {"user", toUtf8(L"请检查 Alpha 编译错误\nshared shared"), "", ""};
    Message answerMessage = {"assistant", "已定位 alpha 的错因", "", ""};
    Message reasoningMessage = {"assistant", "", "", "先看 ALPHA 日志 shared"};
    Message toolMessage = {"tool", "shared tool payload", "", ""};
    alpha.messages.push_back(systemMessage);
    alpha.messages.push_back(userMessage);
    alpha.messages.push_back(answerMessage);
    alpha.messages.push_back(reasoningMessage);
    alpha.messages.push_back(toolMessage);
    alpha.messages[2].raw = "opaque-token\nline2\x01";
    alpha.toolLog.push_back("read_file args\r\nshared tool output\r\n```edge");

    ChatSession beta;
    beta.name = toUtf8(L"Beta 会话");
    beta.permission = PERM_READ_ONLY;
    Message betaUser = {"user", toUtf8(L"另一个 shared 问题"), "", ""};
    Message betaAnswer = {"assistant", toUtf8(L"无需修改"), "", ""};
    beta.messages.push_back(betaUser);
    beta.messages.push_back(betaAnswer);
    std::vector<ChatSession> sessions;
    sessions.push_back(alpha);
    sessions.push_back(beta);

    AgentSessionSearchResult shared = agentSearchSessions(sessions, "shared", 200);
    bool sharedShape = shared.hits.size() == 5 && shared.totalHits == 5 &&
                       shared.totalOccurrences == 6 && !shared.truncated;
    bool bothSessions = false, systemHit = false, toolPayloadHit = false;
    int contentHits = 0, reasoningHits = 0, logHits = 0, errorHits = 0;
    int firstSessionHits = 0, secondSessionHits = 0;
    for (size_t i = 0; i < shared.hits.size(); ++i) {
        const AgentSessionSearchHit& hit = shared.hits[i];
        if (hit.field == "content") ++contentHits;
        if (hit.field == "reasoning") ++reasoningHits;
        if (hit.field == "tool_log") ++logHits;
        if (hit.field == "error") ++errorHits;
        if (hit.sessionIndex == 0) ++firstSessionHits;
        if (hit.sessionIndex == 1) ++secondSessionHits;
        if (hit.sessionIndex == 0 || hit.sessionIndex == 1) bothSessions = true;
        if (hit.snippet.find(L"SYSTEM_SECRET_42") != std::wstring::npos) systemHit = true;
        if (hit.snippet.find(L"shared tool payload") != std::wstring::npos) toolPayloadHit = true;
        if (hit.matchOffset < 0 || hit.matchLength != 6 ||
            hit.matchOffset + hit.matchLength > (int)hit.snippet.size() ||
            hit.snippet.substr(hit.matchOffset, hit.matchLength) != L"shared") {
            sharedShape = false;
        }
    }
    policyCheck(sharedShape && bothSessions && !systemHit && !toolPayloadHit &&
                    contentHits == 2 && reasoningHits == 1 && logHits == 1 && errorHits == 1 &&
                    firstSessionHits == 4 && secondSessionHits == 1,
                "Session search covers titles, content, reasoning, tool log and error across sessions");
    policyCheck(shared.hits.size() > 0 && shared.hits[0].sessionIndex == 0 &&
                    shared.hits[0].field == "content" && shared.hits[0].occurrences == 2 &&
                    shared.totalOccurrences == shared.totalHits + 1,
                "Session search reports the total and keeps hits in session order");

    AgentSessionSearchResult caseFold = agentSearchSessions(sessions, "ALPHA", 200);
    bool fieldsOk = caseFold.hits.size() == 5 && caseFold.totalHits == 5 &&
                    caseFold.totalOccurrences == 5;
    int titleHits = 0, foldedContent = 0, foldedReasoning = 0, foldedError = 0;
    for (size_t i = 0; i < caseFold.hits.size(); ++i) {
        const AgentSessionSearchHit& hit = caseFold.hits[i];
        if (hit.sessionIndex != 0) fieldsOk = false;
        if (hit.field == "title") ++titleHits;
        else if (hit.field == "content") ++foldedContent;
        else if (hit.field == "reasoning") ++foldedReasoning;
        else if (hit.field == "error") ++foldedError;
    }
    policyCheck(fieldsOk && titleHits == 1 && foldedContent == 2 && foldedReasoning == 1 &&
                    foldedError == 1,
                "Session search folds case and excludes system prompts and raw tool messages");
    policyCheck(agentSearchSessions(sessions, " \t\r\n", 200).hits.empty() &&
                    agentSearchSessions(sessions, std::string(257, 'a'), 200).hits.empty(),
                "Session search ignores blank and overlong queries");

    AgentSessionSearchResult capped = agentSearchSessions(sessions, "shared", 2);
    policyCheck(capped.hits.size() == 2 && capped.totalHits == 5 &&
                    capped.totalOccurrences == 6 && capped.truncated,
                "Session search caps stored snippets without losing the full match count");

    ChatSession longSession;
    longSession.name = "Long snippet";
    Message longMessage = {"user", std::string(300, 'x') + "NeEdLe" + std::string(100, 'y'), "", ""};
    longSession.messages.push_back(longMessage);
    std::vector<ChatSession> longList(1, longSession);
    AgentSessionSearchResult longHit = agentSearchSessions(longList, "needle", 200);
    bool longOk = longHit.hits.size() == 1;
    if (longOk) {
        const AgentSessionSearchHit& hit = longHit.hits[0];
        longOk = hit.snippet.size() <= 222 && hit.snippet[0] == L'…' &&
                 hit.matchOffset > 0 && hit.matchLength == 6 &&
                 hit.matchOffset + hit.matchLength <= (int)hit.snippet.size() &&
                 hit.snippet.substr(hit.matchOffset, hit.matchLength) == L"NeEdLe";
    }
    policyCheck(longOk, "Long matching lines produce a bounded snippet with the original match offset");

    std::string json = agentSessionExportJson(alpha);
    policyCheck(protocolJsonComplete(json), "Session JSON export is complete and valid");
    policyCheck(json.find("\"format\": \"yuanagent-session\"") != std::string::npos &&
                    json.find("\"name\": \"" + jsonEscape(alpha.name) + "\"") != std::string::npos &&
                    json.find(jsonEscape("先看 ALPHA 日志 shared")) != std::string::npos &&
                    json.find("opaque-token\\nline2\\u0001") != std::string::npos &&
                    json.find(jsonEscape(alpha.toolLog[0])) != std::string::npos,
                "Session JSON export escapes and includes messages, reasoning, raw data and tool logs");
    ChatSession escaped = alpha;
    escaped.name = "Quote \" and slash \\ and line\nbreak";
    escaped.messages[1].content = "tab\there\x02";
    escaped.messages[1].raw = "raw \"quoted\"\r\n";
    policyCheck(protocolJsonComplete(agentSessionExportJson(escaped)),
                "Session JSON export remains valid with quotes, backslashes and control bytes");
    ChatSession empty;
    policyCheck(protocolJsonComplete(agentSessionExportJson(empty)),
                "Session JSON export handles an empty session");
    std::string md = agentSessionExportMarkdown(alpha);
    bool onlyCrlf = true;
    for (size_t i = 0; i < md.size(); ++i) {
        if (md[i] == '\n' && (i == 0 || md[i - 1] != '\r')) onlyCrlf = false;
        if (md[i] == '\r' && (i + 1 >= md.size() || md[i + 1] != '\n')) onlyCrlf = false;
    }
    policyCheck(onlyCrlf && md.find("# Alpha 项目\r\n\r\n") == 0 &&
                    md.find("请检查 Alpha 编译错误") != std::string::npos &&
                    md.find("已定位 alpha 的错因") != std::string::npos,
                "Session Markdown export starts with a title and contains questions and answers");
    policyCheck(md.find("先看 ALPHA 日志 shared") != std::string::npos &&
                    md.find("shared tool output") != std::string::npos &&
                    md.find("````text\r\n") != std::string::npos,
                "Session Markdown export keeps reasoning and tool records with safe fences");
    policyCheck(md.find("SYSTEM_SECRET_42") == std::string::npos &&
                    md.find("shared tool payload") == std::string::npos &&
                    md.find(utf8FromWide(alpha.workspace)) != std::string::npos &&
                    md.find("workspace-write") != std::string::npos,
                "Session Markdown export includes workspace and permission but skips hidden prompts");
    std::string emptyMd = agentSessionExportMarkdown(empty);
    policyCheck(emptyMd.find("# 未命名会话") == 0 &&
                    emptyMd.find("（暂无对话）") != std::string::npos &&
                    emptyMd.find("（无工具记录）") != std::string::npos,
                "Session Markdown export describes an empty conversation");
    (void)protocolJsonComplete;
}
