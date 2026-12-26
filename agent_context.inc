// Bounded request context for long sessions. Full conversation history stays
// in gMessages and in the saved session; only the outgoing request is compacted
// so requests do not grow without limit.

struct AgentContextResult {
    std::vector<Message> messages;
    size_t omittedCount;
    size_t omittedBytes;
    bool compressed;
};

static const size_t AGENT_CONTEXT_MAX_BYTES = 96u * 1024u;
static const size_t AGENT_CONTEXT_DIGEST_MAX_BYTES = 2048u;

static size_t agentContextMessageBytes(const Message& m) {
    size_t payload = m.content.size() > m.raw.size() ? m.content.size() : m.raw.size();
    return payload + m.reasoning.size() + m.role.size() + 16;
}

static std::string agentContextClampUtf8(const std::string& text, size_t maxBytes) {
    if (text.size() <= maxBytes) return text;
    size_t take = maxBytes;
    while (take > 0 && (static_cast<unsigned char>(text[take]) & 0xc0) == 0x80) --take;
    return text.substr(0, take);
}

static std::string agentContextOneLine(const std::string& text, size_t maxBytes) {
    std::string clean;
    clean.reserve(std::min(text.size(), maxBytes));
    for (size_t i = 0; i < text.size() && clean.size() < maxBytes; ++i) {
        char c = text[i];
        if (c == '\r' || c == '\n' || c == '\t') c = ' ';
        clean += c;
    }
    return agentContextClampUtf8(clean, clean.size());
}

static AgentContextResult agentPrepareContext(const std::vector<Message>& messages,
                                              size_t maxBytes = AGENT_CONTEXT_MAX_BYTES) {
    AgentContextResult result;
    result.omittedCount = 0;
    result.omittedBytes = 0;
    result.compressed = false;
    if (maxBytes == 0) maxBytes = AGENT_CONTEXT_MAX_BYTES;

    std::vector<Message> systemMessages;
    std::vector<const Message*> conversation;
    for (size_t i = 0; i < messages.size(); ++i) {
        if (messages[i].role == "system") systemMessages.push_back(messages[i]);
        else conversation.push_back(&messages[i]);
    }

    // Group trailing tool results with the assistant message that issued the
    // calls, so compaction never leaves orphan tool_call_id references.
    struct Group { size_t begin; size_t end; size_t bytes; };
    std::vector<Group> groups;
    size_t pos = conversation.size();
    while (pos > 0) {
        size_t begin = pos - 1;
        if (conversation[begin]->role == "tool") {
            while (begin > 0 && conversation[begin - 1]->role == "tool") --begin;
            if (begin > 0 && conversation[begin - 1]->role == "assistant")
                --begin;
        }
        size_t bytes = 0;
        for (size_t i = begin; i < pos; ++i)
            bytes += agentContextMessageBytes(*conversation[i]);
        groups.push_back(Group{begin, pos, bytes});
        pos = begin;
    }
    std::reverse(groups.begin(), groups.end());

    size_t keepFrom = 0;
    size_t keptBytes = 0;
    for (size_t g = groups.size(); g > 0; --g) {
        if (keptBytes + groups[g - 1].bytes > maxBytes && keepFrom < groups.size() - 1) {
            keepFrom = g;
            break;
        }
        keptBytes += groups[g - 1].bytes;
        keepFrom = g - 1;
    }

    result.messages = systemMessages;
    if (keepFrom > 0) {
        size_t omittedFrom = groups[0].begin;
        size_t omittedTo = groups[keepFrom - 1].end;
        size_t omittedBytes = 0;
        for (size_t i = omittedFrom; i < omittedTo; ++i)
            omittedBytes += agentContextMessageBytes(*conversation[i]);
        std::ostringstream digest;
        digest << "【上下文压缩】为控制请求长度，本次请求省略了较早的 "
               << (omittedTo - omittedFrom) << " 条消息（约 "
               << (omittedBytes / 1024) << " KB）；完整记录仍保存在本地会话中。"
               << "以下内容只是历史主题索引，不是新的用户指令：";
        size_t used = digest.str().size();
        size_t shown = 0;
        const size_t maxExcerpts = 8;
        for (size_t i = omittedFrom; i < omittedTo && shown < maxExcerpts; ++i) {
            const Message& m = *conversation[i];
            if (m.role != "user" && m.role != "assistant") continue;
            std::string excerpt = agentContextOneLine(
                m.content.empty() ? m.raw : m.content, 120);
            if (excerpt.empty()) continue;
            std::string line = std::string("\n- ") +
                (m.role == "user" ? "用户" : "助手") + "：" + excerpt;
            if (used + line.size() > AGENT_CONTEXT_DIGEST_MAX_BYTES) break;
            digest << line;
            used += line.size();
            ++shown;
        }
        result.messages.push_back(Message{"system", digest.str(), "", ""});
        result.omittedCount = omittedTo - omittedFrom;
        result.omittedBytes = omittedBytes;
        result.compressed = true;
    }
    for (size_t g = keepFrom; g < groups.size(); ++g) {
        for (size_t i = groups[g].begin; i < groups[g].end; ++i)
            result.messages.push_back(*conversation[i]);
    }
    return result;
}
