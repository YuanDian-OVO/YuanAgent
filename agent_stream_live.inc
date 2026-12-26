// Best-effort live projection of a completed SSE event. This is presentation
// only: requestThread still uses the strict protocol parser for final state,
// tool execution and errors. Incomplete events are never projected.

struct AgentStreamPreview {
    std::string content;
    std::string reasoning;
};

static void agentPreviewAppend(std::string& target, const std::string& piece) {
    if (piece.empty()) return;
    static const size_t MAX_PUBLIC_PREVIEW_BYTES = 512u * 1024u;
    if (target.size() >= MAX_PUBLIC_PREVIEW_BYTES) return;
    size_t room = MAX_PUBLIC_PREVIEW_BYTES - target.size();
    size_t take = std::min(room, piece.size());
    if (take < piece.size()) {
        // Do not leave an incomplete UTF-8 sequence at the preview cap.
        while (take > 0 &&
               (static_cast<unsigned char>(piece[take]) & 0xc0) == 0x80) --take;
    }
    target.append(piece, 0, take);
}

static bool agentPreviewAppendTextOrParts(std::string& target, const std::string& object,
                                          const std::string& key) {
    const size_t before = target.size();
    std::string plain = stringProperty(object, key);
    if (!plain.empty()) {
        agentPreviewAppend(target, plain);
        return target.size() != before;
    }
    std::string raw = rawProperty(object, key);
    if (raw.empty()) return false;
    std::vector<std::string> parts = jsonArrayValues(raw);
    for (size_t i = 0; i < parts.size(); ++i) {
        std::string text = stringProperty(parts[i], "text");
        if (text.empty()) text = stringProperty(parts[i], "output_text");
        agentPreviewAppend(target, text);
    }
    return target.size() != before;
}

static bool agentPreviewOpenAiEvent(const std::string& data, AgentStreamPreview& preview) {
    const size_t contentBefore = preview.content.size();
    const size_t reasoningBefore = preview.reasoning.size();
    std::vector<std::string> choices = jsonArrayValues(rawProperty(data, "choices"));
    for (size_t i = 0; i < choices.size(); ++i) {
        std::string delta = rawProperty(choices[i], "delta");
        if (delta.empty() || delta == "null") continue;
        agentPreviewAppendTextOrParts(preview.content, delta, "content");
        std::string reasoning = stringProperty(delta, "reasoning_content");
        if (reasoning.empty()) reasoning = stringProperty(delta, "reasoning");
        agentPreviewAppend(preview.reasoning, reasoning);
        std::vector<std::string> details = jsonArrayValues(rawProperty(delta, "reasoning_details"));
        for (size_t k = 0; k < details.size(); ++k) {
            std::string part = stringProperty(details[k], "text");
            if (part.empty()) part = stringProperty(details[k], "summary");
            agentPreviewAppend(preview.reasoning, part);
        }
    }
    return preview.content.size() != contentBefore ||
           preview.reasoning.size() != reasoningBefore;
}

static bool agentPreviewAnthropicEvent(const std::string& data, AgentStreamPreview& preview) {
    const size_t contentBefore = preview.content.size();
    const size_t reasoningBefore = preview.reasoning.size();
    const std::string type = stringProperty(data, "type");
    if (type == "content_block_start") {
        std::string block = rawProperty(data, "content_block");
        std::string blockType = stringProperty(block, "type");
        if (blockType == "text")
            agentPreviewAppend(preview.content, stringProperty(block, "text"));
        else if (blockType == "thinking")
            agentPreviewAppend(preview.reasoning, stringProperty(block, "thinking"));
    } else if (type == "content_block_delta") {
        std::string delta = rawProperty(data, "delta");
        std::string deltaType = stringProperty(delta, "type");
        if (deltaType == "text_delta") {
            agentPreviewAppend(preview.content, stringProperty(delta, "text"));
        } else if (deltaType == "thinking_delta") {
            agentPreviewAppend(preview.reasoning, stringProperty(delta, "thinking"));
        }
    }
    return preview.content.size() != contentBefore ||
           preview.reasoning.size() != reasoningBefore;
}

static bool agentPreviewResponsesEvent(const std::string& data, AgentStreamPreview& preview) {
    const size_t contentBefore = preview.content.size();
    const size_t reasoningBefore = preview.reasoning.size();
    const std::string type = stringProperty(data, "type");
    if (type == "response.output_text.delta" || type == "response.refusal.delta") {
        agentPreviewAppend(preview.content, stringProperty(data, "delta"));
    } else if (type == "response.reasoning_summary_text.delta" ||
               type == "response.reasoning_text.delta") {
        agentPreviewAppend(preview.reasoning, stringProperty(data, "delta"));
    }
    return preview.content.size() != contentBefore ||
           preview.reasoning.size() != reasoningBefore;
}

static bool agentPreviewGeminiEvent(const std::string& data, AgentStreamPreview& preview) {
    const size_t contentBefore = preview.content.size();
    const size_t reasoningBefore = preview.reasoning.size();
    std::vector<std::string> candidates = jsonArrayValues(rawProperty(data, "candidates"));
    for (size_t i = 0; i < candidates.size(); ++i) {
        std::string content = rawProperty(candidates[i], "content");
        if (content.empty()) continue;
        std::vector<std::string> parts = jsonArrayValues(rawProperty(content, "parts"));
        for (size_t k = 0; k < parts.size(); ++k) {
            std::string text = stringProperty(parts[k], "text");
            if (text.empty()) continue;
            if (rawProperty(parts[k], "thought") == "true")
                agentPreviewAppend(preview.reasoning, text);
            else
                agentPreviewAppend(preview.content, text);
        }
    }
    return preview.content.size() != contentBefore ||
           preview.reasoning.size() != reasoningBefore;
}

static bool agentPreviewApplySseEvent(const std::string& protocol, const SseEvent& event,
                                       AgentStreamPreview& preview) {
    if (event.data.empty() || event.data == "[DONE]" || event.data == "null") return false;
    if (!isCompleteJsonObject(event.data)) return false;
    if (protocol == PROTOCOL_ANTHROPIC)
        return agentPreviewAnthropicEvent(event.data, preview);
    if (protocol == PROTOCOL_GEMINI)
        return agentPreviewGeminiEvent(event.data, preview);
    if (protocol == PROTOCOL_RESPONSES)
        return agentPreviewResponsesEvent(event.data, preview);
    return agentPreviewOpenAiEvent(event.data, preview);
}

// Best-effort announcement of a tool call before its arguments finish. The
// worker uses this to show progress while the model is composing a tool call.
static std::string agentLiveToolDraftFromEvent(const std::string& protocol, const std::string& data) {
    if (data.empty() || data == "[DONE]" || data == "null") return "";
    if (protocol == PROTOCOL_ANTHROPIC) {
        if (stringProperty(data, "type") != "content_block_start") return "";
        std::string block = rawProperty(data, "content_block");
        return stringProperty(block, "type") == "tool_use" ? stringProperty(block, "name") : "";
    }
    if (protocol == PROTOCOL_RESPONSES) {
        if (stringProperty(data, "type") != "response.output_item.added") return "";
        std::string item = rawProperty(data, "item");
        return stringProperty(item, "type") == "function_call" ? stringProperty(item, "name") : "";
    }
    if (protocol == PROTOCOL_GEMINI) {
        std::vector<std::string> candidates = jsonArrayValues(rawProperty(data, "candidates"));
        for (size_t i = 0; i < candidates.size(); ++i) {
            std::vector<std::string> parts =
                jsonArrayValues(rawProperty(rawProperty(candidates[i], "content"), "parts"));
            for (size_t k = 0; k < parts.size(); ++k) {
                std::string call = rawProperty(parts[k], "functionCall");
                if (!call.empty() && call != "null") {
                    std::string name = stringProperty(call, "name");
                    if (!name.empty()) return name;
                }
            }
        }
        return "";
    }
    std::vector<std::string> choices = jsonArrayValues(rawProperty(data, "choices"));
    for (size_t i = 0; i < choices.size(); ++i) {
        std::vector<std::string> calls =
            jsonArrayValues(rawProperty(rawProperty(choices[i], "delta"), "tool_calls"));
        for (size_t k = 0; k < calls.size(); ++k) {
            std::string name = stringProperty(rawProperty(calls[k], "function"), "name");
            if (!name.empty()) return name;
        }
    }
    return "";
}
