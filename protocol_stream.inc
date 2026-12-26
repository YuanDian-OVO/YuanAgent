// Reassemble protocol-native streaming events into the ordinary completion
// shape. Usage/arguments remain exactly what the provider sent; nothing is
// executed until the whole turn has arrived and passed the existing policy.
#include <map>

static void classifyResponseFailure(std::string response, bool modelList, AgentError& error);

static std::string psTrim(const std::string& value) {
    size_t a = value.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = value.find_last_not_of(" \t\r\n");
    return value.substr(a, b - a + 1);
}

static int psIndex(const std::string& object, const std::string& key, int fallback) {
    std::string raw = rawProperty(object, key);
    if (raw.empty()) return fallback;
    char* end = NULL;
    long value = strtol(raw.c_str(), &end, 10);
    if (end == raw.c_str()) return fallback;
    return static_cast<int>(value);
}

static bool psDeltaText(const std::string& delta, std::string& text) {
    std::string raw = rawProperty(delta, "content");
    if (raw.empty() || raw == "null") raw = rawProperty(delta, "text");
    if (raw.empty() || raw == "null") return false;
    if (raw[0] == '"') {
        text = stringProperty(delta, raw == rawProperty(delta, "text") ? "text" : "content");
        return true;
    }
    if (raw[0] == '[') {
        std::vector<std::string> parts = jsonArrayValues(raw);
        for (size_t i = 0; i < parts.size(); ++i) {
            std::string t = stringProperty(parts[i], "text");
            if (t.empty()) t = stringProperty(parts[i], "output_text");
            text += t;
        }
        return true;
    }
    return false;
}

struct PsOpenAiCall {
    std::string id, name, arguments;
};

struct PsOpenAiChoice {
    std::string content, reasoning, refusal, finish;
    std::map<int, PsOpenAiCall> calls;
};

static bool psOpenAi(const std::vector<SseEvent>& events, Completion& result,
                     AgentError& error) {
    std::map<int, PsOpenAiChoice> choices;
    bool apiError = false, sawFinish = false, missing = false;
    std::string errorRaw, abnormalFinish;
    for (size_t i = 0; i < events.size(); ++i) {
        std::string data = psTrim(events[i].data);
        if (data.empty() || (events[i].event == "ping")) continue;
        if (data == "[DONE]") continue;
        if (!isCompleteJsonObject(data)) {
            apiError = true; errorRaw = data; break;
        }
        std::string apiErrorRaw = rawProperty(data, "error");
        if (!apiErrorRaw.empty() && apiErrorRaw != "null" && apiErrorRaw != "false") {
            errorRaw = data;
            apiError = true;
            break;
        }
        std::string choicesRaw = rawProperty(data, "choices");
        if (choicesRaw.empty() || choicesRaw == "null") continue;
        std::vector<std::string> items = jsonArrayValues(choicesRaw);
        for (size_t ci = 0; ci < items.size(); ++ci) {
            const std::string& choice = items[ci];
            if (choice.empty() || choice[0] != '{') { apiError = true; errorRaw = data; break; }
            PsOpenAiChoice& state = choices[psIndex(choice, "index", static_cast<int>(ci))];
            std::string delta = rawProperty(choice, "delta");
            if (delta == "null") delta.clear();
            if (delta.empty()) delta = rawProperty(choice, "message");
            if (!delta.empty() && delta != "null" && (delta[0] != '{' || !isCompleteJsonObject(delta))) {
                apiError = true; errorRaw = data; break;
            }
            if (!delta.empty() && delta != "null") {
                std::string text;
                if (psDeltaText(delta, text)) state.content += text;
                std::string r = stringProperty(delta, "reasoning_content");
                if (r.empty()) r = stringProperty(delta, "reasoning");
                state.reasoning += r;
                state.refusal += stringProperty(delta, "refusal");
                std::string callsRaw = rawProperty(delta, "tool_calls");
                std::vector<std::string> deltas = jsonArrayValues(callsRaw);
                for (size_t k = 0; k < deltas.size(); ++k) {
                    int index = psIndex(deltas[k], "index", static_cast<int>(k));
                    PsOpenAiCall& call = state.calls[index];
                    std::string id = stringProperty(deltas[k], "id");
                    if (call.id.empty()) call.id = id;
                    std::string fn = rawProperty(deltas[k], "function");
                    if (call.name.empty()) call.name = stringProperty(fn, "name");
                    std::string args = rawProperty(fn, "arguments");
                    if (args.size() >= 2 && args[0] == '"') call.arguments += stringProperty(fn, "arguments");
                    else if (!args.empty() && args != "null") call.arguments += args;
                }
                std::string legacyCall = rawProperty(delta, "function_call");
                if (legacyCall.size() > 1 && legacyCall[0] == '{') {
                    PsOpenAiCall& call = state.calls[0];
                    if (call.name.empty()) call.name = stringProperty(legacyCall, "name");
                    std::string args = rawProperty(legacyCall, "arguments");
                    if (args.size() >= 2 && args[0] == '"')
                        call.arguments += stringProperty(legacyCall, "arguments");
                    else if (!args.empty() && args != "null") call.arguments += args;
                }
            }
            std::string frRaw = rawProperty(choice, "finish_reason");
            if (!frRaw.empty() && frRaw != "null") {
                std::string fr = stringProperty(choice, "finish_reason");
                if (fr.empty()) { apiError = true; errorRaw = data; break; }
                state.finish = fr;
                if (fr == "stop" || fr == "tool_calls" || fr == "function_call") sawFinish = true;
                else abnormalFinish = fr;
            }
        }
        if (apiError) break;
    }
    if (apiError) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = errorRaw;
        return false;
    }
    if (!sawFinish) {
        missing = true;
        if (!abnormalFinish.empty()) {
            error.kind = AGENT_ERROR_API_RESPONSE;
            error.httpStatus = 200;
            error.rawResponse = "{\"finish_reason\":\"" + jsonEscape(abnormalFinish) + "\"}";
            return false;
        }
        (void)missing;
        return false;
    }
    const PsOpenAiChoice* chosen = NULL;
    int best = -1;
    for (std::map<int, PsOpenAiChoice>::const_iterator it = choices.begin(); it != choices.end(); ++it) {
        const PsOpenAiChoice& c = it->second;
        if (c.finish != "stop" && c.finish != "tool_calls" && c.finish != "function_call") continue;
        bool hasCalls = false;
        for (std::map<int, PsOpenAiCall>::const_iterator ck = c.calls.begin(); ck != c.calls.end(); ++ck)
            if (!ck->second.name.empty()) hasCalls = true;
        if (!c.refusal.empty()) hasCalls = false;
        if ((!hasCalls && c.finish != "stop") ||
            (hasCalls && c.finish == "stop")) continue;
        if (c.content.empty() && c.refusal.empty() && !hasCalls) continue;
        int score = (hasCalls ? 4 : 0) + (!c.refusal.empty() || !c.content.empty() ? 2 : 0) + (c.reasoning.empty() ? 0 : 1);
        if (score > best) { best = score; chosen = &c; }
    }
    if (!chosen) return false;
    std::string content = chosen->content;
    if (!chosen->refusal.empty() && content.empty()) content = chosen->refusal;
    std::map<int, PsOpenAiCall> calls = chosen->calls;
    std::ostringstream response;
    response << "{\"choices\":[{\"message\":{\"role\":\"assistant\",\"content\":\""
             << jsonEscape(content) << "\"";
    if (!chosen->reasoning.empty()) response << ",\"reasoning_content\":\"" << jsonEscape(chosen->reasoning) << "\"";
    if (!calls.empty() && chosen->refusal.empty()) {
        response << ",\"tool_calls\":[";
        bool first = true;
        for (std::map<int, PsOpenAiCall>::const_iterator it = calls.begin(); it != calls.end(); ++it) {
            const PsOpenAiCall& call = it->second;
            if (call.name.empty()) continue;
            if (!first) response << ',';
            first = false;
            response << "{\"id\":\"" << jsonEscape(call.id) << "\",\"type\":\"function\",\"function\":{\"name\":\""
                     << jsonEscape(call.name) << "\",\"arguments\":\"" << jsonEscape(call.arguments) << "\"}}";
        }
        response << "]";
    }
    response << "},\"finish_reason\":\"" << (calls.empty() || !chosen->refusal.empty() ? "stop" : chosen->finish) << "\"}]}";
    return parseCompletion(response.str(), result);
}

struct PsAnthropicBlock {
    std::string type, text, thinking, signature, data, id, name, arguments, initialInput;
    bool started = false, finished = false;
};

static bool psAnthropic(const std::vector<SseEvent>& events, Completion& result,
                        AgentError& error) {
    std::map<int, PsAnthropicBlock> blocks;
    std::string stopReason, errorRaw;
    bool stopped = false, errorSeen = false, badFrame = false, stopSeen = false;
    int sequence = -1;
    for (size_t i = 0; i < events.size(); ++i) {
        std::string data = psTrim(events[i].data);
        if (data.empty()) continue;
        if (!isCompleteJsonObject(data)) { badFrame = true; errorRaw = data; break; }
        std::string type = stringProperty(data, "type");
        if (type.empty()) type = events[i].event;
        if (type == "error" || (!rawProperty(data, "error").empty() && rawProperty(data, "error") != "null")) {
            errorSeen = true; errorRaw = data; break;
        }
        if (type == "ping") continue;
        if (type == "message_start") {
            if (sequence >= 0) { badFrame = true; errorRaw = data; break; }
            std::string message = rawProperty(data, "message");
            if (!message.empty() && message[0] == '{') {
                std::vector<std::string> initial = jsonArrayValues(rawProperty(message, "content"));
                for (size_t k = 0; k < initial.size(); ++k) {
                    PsAnthropicBlock& block = blocks[static_cast<int>(k)];
                    std::string t = stringProperty(initial[k], "type");
                    if (t != "text" && t != "thinking" && t != "redacted_thinking" && t != "tool_use") {
                        badFrame = true; errorRaw = data; break;
                    }
                    block.type = t;
                    block.text = stringProperty(initial[k], "text");
                    block.thinking = stringProperty(initial[k], "thinking");
                    block.signature = stringProperty(initial[k], "signature");
                    block.data = stringProperty(initial[k], "data");
                    block.id = stringProperty(initial[k], "id");
                    block.name = stringProperty(initial[k], "name");
                    block.initialInput = rawProperty(initial[k], "input");
                    block.started = true;
                }
            }
            if (badFrame) break;
            continue;
        }
        if (type == "content_block_start") {
            int index = psIndex(data, "index", static_cast<int>(blocks.size()));
            if (index < 0 || blocks.find(index) != blocks.end()) { badFrame = true; errorRaw = data; break; }
            PsAnthropicBlock& block = blocks[index];
            std::string cb = rawProperty(data, "content_block");
            if (!isCompleteJsonObject(cb)) { badFrame = true; errorRaw = data; break; }
            std::string bt = stringProperty(cb, "type");
            if (bt != "text" && bt != "thinking" && bt != "redacted_thinking" && bt != "tool_use") {
                badFrame = true; errorRaw = data; break;
            }
            block.type = bt;
            block.text = stringProperty(cb, "text");
            block.thinking = stringProperty(cb, "thinking");
            block.signature = stringProperty(cb, "signature");
            block.data = stringProperty(cb, "data");
            block.id = stringProperty(cb, "id");
            block.name = stringProperty(cb, "name");
            block.initialInput = rawProperty(cb, "input");
            block.started = true;
            if (index > sequence) sequence = index;
            continue;
        }
        if (type == "content_block_delta") {
            int index = psIndex(data, "index", 0);
            PsAnthropicBlock& block = blocks[index];
            if (!block.started) { badFrame = true; errorRaw = data; break; }
            std::string delta = rawProperty(data, "delta");
            if (!isCompleteJsonObject(delta)) { badFrame = true; errorRaw = data; break; }
            std::string dt = stringProperty(delta, "type");
            if (dt == "text_delta" && block.type == "text") block.text += stringProperty(delta, "text");
            else if (dt == "thinking_delta" && block.type == "thinking") block.thinking += stringProperty(delta, "thinking");
            else if (dt == "signature_delta" && block.type == "thinking") block.signature += stringProperty(delta, "signature");
            else if (dt == "input_json_delta" && block.type == "tool_use") block.arguments += stringProperty(delta, "partial_json");
            else if (dt == "citations_delta" && block.type == "text") {
                // Citation payloads are display metadata, not generated text.
            } else {
                badFrame = true; errorRaw = data; break;
            }
            continue;
        }
        if (type == "content_block_stop") {
            int index = psIndex(data, "index", 0);
            std::map<int, PsAnthropicBlock>::iterator it = blocks.find(index);
            if (it == blocks.end() || !it->second.started || it->second.finished) {
                badFrame = true; errorRaw = data; break;
            }
            it->second.finished = true;
            continue;
        }
        if (type == "message_delta") {
            std::string delta = rawProperty(data, "delta");
            if (!isCompleteJsonObject(delta)) { badFrame = true; errorRaw = data; break; }
            std::string sr = stringProperty(delta, "stop_reason");
            if (!sr.empty()) {
                if (stopSeen && stopReason != sr) { badFrame = true; errorRaw = data; break; }
                stopReason = sr; stopSeen = true;
            }
            continue;
        }
        if (type == "message_stop") { stopped = true; continue; }
        badFrame = true; errorRaw = data; break;
    }
    if (errorSeen || badFrame) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = errorRaw;
        return false;
    }
    if (!stopped || !stopSeen || stopReason.empty()) return false;
    if (stopReason != "end_turn" && stopReason != "stop_sequence" && stopReason != "tool_use") {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = "{\"stop_reason\":\"" + jsonEscape(stopReason) + "\"}";
        return false;
    }
    if (blocks.empty()) return false;
    std::ostringstream response;
    response << "{\"type\":\"message\",\"role\":\"assistant\",\"content\":[";
    bool first = true;
    bool hasTool = false, hasContent = false;
    for (std::map<int, PsAnthropicBlock>::const_iterator it = blocks.begin(); it != blocks.end(); ++it) {
        const PsAnthropicBlock& b = it->second;
        if (!b.started) return false;
        if (b.type == "redacted_thinking") {
            if (b.data.empty() || !first) { if (!first) response << ','; first = false; }
            else first = false;
            response << "{\"type\":\"redacted_thinking\",\"data\":\"" << jsonEscape(b.data) << "\"}";
            hasContent = true;
            continue;
        }
        if (!first) response << ',';
        first = false;
        if (b.type == "text") {
            if (b.text.empty()) return false;
            response << "{\"type\":\"text\",\"text\":\"" << jsonEscape(b.text) << "\"}";
            hasContent = true;
        } else if (b.type == "thinking") {
            response << "{\"type\":\"thinking\",\"thinking\":\"" << jsonEscape(b.thinking) << "\"";
            if (!b.signature.empty()) response << ",\"signature\":\"" << jsonEscape(b.signature) << "\"";
            response << "}";
            hasContent = true;
        } else if (b.type == "tool_use") {
            std::string args = b.arguments.empty() ? b.initialInput : b.arguments;
            if (args.empty() || args == "null") args = "{}";
            if (!isCompleteJsonObject(args) || b.id.empty() || b.name.empty()) {
                error.kind = AGENT_ERROR_INVALID_RESPONSE;
                error.httpStatus = 200;
                error.rawResponse = "{\"tool_use\":\"" + jsonEscape(b.name) + "\"}";
                return false;
            }
            response << "{\"type\":\"tool_use\",\"id\":\"" << jsonEscape(b.id) << "\",\"name\":\""
                     << jsonEscape(b.name) << "\",\"input\":";
            response << args;
            response << "}";
            hasTool = true;
            hasContent = true;
        }
    }
    response << "]}";
    if (!hasContent || (stopReason == "tool_use") != hasTool) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = "{\"stop_reason\":\"" + jsonEscape(stopReason) + "\"}";
        return false;
    }
    return parseAnthropicCompletion(response.str(), result);
}

static std::string psNormalizeObjectArguments(const std::string& args) {
    if (args.empty() || args == "null") return "{}";
    if (args[0] == '{' || args[0] == '[') return args;
    std::string decoded = args;
    if (args.size() >= 2 && args[0] == '"')
        decoded = stringProperty("{\"v\":" + args + "}", "v");
    decoded = psTrim(decoded);
    if (decoded.empty()) return "{}";
    if (decoded[0] == '{' || decoded[0] == '[') return decoded;
    return args;
}

struct PsResponseItem {
    std::string type, id, callId, name, arguments, text, role;
    std::vector<std::string> summary;
    bool finalItem = false;
};

static std::string psResponseItemJson(const PsResponseItem& item) {
    std::ostringstream out;
    if (item.type == "function_call") {
        out << "{\"type\":\"function_call\",\"call_id\":\"" << jsonEscape(item.callId)
            << "\",\"id\":\"" << jsonEscape(item.id) << "\",\"name\":\""
            << jsonEscape(item.name) << "\",\"arguments\":\""
            << jsonEscape(psNormalizeObjectArguments(item.arguments)) << "\"}";
    } else if (item.type == "reasoning") {
        out << "{\"type\":\"reasoning\",\"summary\":[";
        for (size_t i = 0; i < item.summary.size(); ++i) {
            if (i) out << ',';
            out << "{\"type\":\"summary_text\",\"text\":\"" << jsonEscape(item.summary[i]) << "\"}";
        }
        out << "]}";
    } else if (item.type == "message") {
        out << "{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\""
            << jsonEscape(item.text) << "\"}]}";
    } else {
        return "";
    }
    return out.str();
}

static bool psResponsesLegacy(const std::vector<SseEvent>& events, Completion& result,
                        AgentError& error) {
    std::map<int, PsResponseItem> items;
    std::string errorRaw, finalResponse, incomingText;
    bool failed = false, completed = false, sawAny = false;
    for (size_t i = 0; i < events.size(); ++i) {
        std::string data = psTrim(events[i].data);
        if (data.empty() || data[0] != '{') continue;
        std::string type = stringProperty(data, "type");
        if (type.empty()) type = events[i].event;
        std::string err = rawProperty(data, "error");
        if (type == "error" || type == "response.failed" ||
            (!err.empty() && err != "null")) {
            failed = true; errorRaw = data; continue;
        }
        if (type == "response.incomplete") {
            failed = true; errorRaw = data; continue;
        }
        if (type == "response.completed") {
            std::string r = rawProperty(data, "response");
            if (!r.empty() && r[0] == '{') finalResponse = r;
            completed = true;
            continue;
        }
        if (type == "response.output_text.delta") {
            int index = psIndex(data, "output_index", 0);
            PsResponseItem& item = items[index];
            if (item.type.empty()) item.type = "message";
            item.text += stringProperty(data, "delta");
            sawAny = true;
        } else if (type == "response.output_text.done") {
            int index = psIndex(data, "output_index", 0);
            PsResponseItem& item = items[index];
            item.type = "message";
            item.text = stringProperty(data, "text");
            sawAny = true;
        } else if (type == "response.function_call_arguments.delta") {
            int index = psIndex(data, "output_index", 0);
            PsResponseItem& item = items[index];
            item.type = "function_call";
            item.arguments += stringProperty(data, "delta");
            sawAny = true;
        } else if (type == "response.function_call_arguments.done") {
            int index = psIndex(data, "output_index", 0);
            PsResponseItem& item = items[index];
            item.type = "function_call";
            item.arguments = stringProperty(data, "arguments");
            sawAny = true;
        } else if (type == "response.reasoning_summary_text.delta" ||
                   type == "response.reasoning_text.delta") {
            int index = psIndex(data, "output_index", 0);
            int summaryIndex = psIndex(data, type == "response.reasoning_text.delta" ?
                                       "content_index" : "summary_index", 0);
            PsResponseItem& item = items[index];
            item.type = "reasoning";
            if (static_cast<int>(item.summary.size()) <= summaryIndex) item.summary.resize(summaryIndex + 1);
            item.summary[summaryIndex] += stringProperty(data, "delta");
            sawAny = true;
        } else if (type == "response.output_item.added" ||
                   type == "response.output_item.done") {
            int index = psIndex(data, "output_index", static_cast<int>(items.size()));
            std::string raw = rawProperty(data, "item");
            if (raw.empty() || raw[0] != '{') continue;
            PsResponseItem& item = items[index];
            item.type = stringProperty(raw, "type");
            item.id = stringProperty(raw, "id");
            std::string cid = stringProperty(raw, "call_id");
            if (!cid.empty()) item.callId = cid;
            std::string name = stringProperty(raw, "name");
            if (!name.empty()) item.name = name;
            std::string args = rawProperty(raw, "arguments");
            if (!args.empty() && args != "null") {
                std::string decoded = args;
                if (args.size() >= 2 && args[0] == '"') decoded = stringProperty(raw, "arguments");
                if (!decoded.empty() && type == "response.output_item.done")
                    item.arguments = psNormalizeObjectArguments(decoded);
                else if (!decoded.empty() && item.arguments.empty())
                    item.arguments = decoded;
            }
            if (item.type == "message") {
                std::vector<std::string> content = jsonArrayValues(rawProperty(raw, "content"));
                if (!content.empty()) {
                    std::string text;
                    for (size_t k = 0; k < content.size(); ++k) {
                        std::string t = stringProperty(content[k], "text");
                        if (t.empty()) t = stringProperty(content[k], "refusal");
                        text += t;
                    }
                    if (!text.empty() || type == "response.output_item.done") item.text = text;
                }
            }
            if (item.type == "reasoning") {
                std::vector<std::string> summary = jsonArrayValues(rawProperty(raw, "summary"));
                if (!summary.empty()) {
                    item.summary.clear();
                    for (size_t k = 0; k < summary.size(); ++k)
                        item.summary.push_back(stringProperty(summary[k], "text"));
                }
            }
            if (type == "response.output_item.done") { item.finalItem = true; sawAny = true; }
        }
    }
    if (failed) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = errorRaw;
        return false;
    }
    if (!finalResponse.empty() && parseResponsesCompletion(finalResponse, result)) return true;
    // Only response.completed proves that the provider finished the turn.
    // A clean socket close after a delta is still a truncated answer.
    if (!completed) return false;
    (void)sawAny;
    std::ostringstream output;
    output << "{\"output\":[";
    bool first = true;
    for (std::map<int, PsResponseItem>::const_iterator it = items.begin(); it != items.end(); ++it) {
        std::string json = psResponseItemJson(it->second);
        if (json.empty()) continue;
        if (!first) output << ',';
        first = false;
        output << json;
    }
    output << "]}";
    return parseResponsesCompletion(output.str(), result);
}

struct StreamRespContent {
    std::string type, text, refusal;
};

struct StreamRespItem {
    std::string type, id, callId, name, arguments, raw;
    std::map<int, std::string> summary;
    std::map<int, StreamRespContent> content;
    bool added = false, done = false;
    StreamRespItem() {}
};

static void psCaptureResponseItem(const std::string& raw, StreamRespItem& item) {
    item.raw = raw;
    std::string t = stringProperty(raw, "type");
    if (!t.empty()) item.type = t;
    std::string v = stringProperty(raw, "id");
    if (!v.empty()) item.id = v;
    v = stringProperty(raw, "call_id");
    if (!v.empty()) item.callId = v;
    v = stringProperty(raw, "name");
    if (!v.empty()) item.name = v;
    v = rawProperty(raw, "arguments");
    if (!v.empty() && v != "null") item.arguments = v[0] == '"' ? stringProperty(raw, "arguments") : v;
    std::string contentRaw = rawProperty(raw, "content");
    if (contentRaw.size() >= 2 && contentRaw[0] == '[') {
        std::vector<std::string> parts = jsonArrayValues(contentRaw);
        if (item.type == "message") item.content.clear();
        for (size_t k = 0; k < parts.size(); ++k) {
            StreamRespContent& c = item.content[static_cast<int>(k)];
            c.type = stringProperty(parts[k], "type");
            c.text = stringProperty(parts[k], "text");
            c.refusal = stringProperty(parts[k], "refusal");
        }
    }
    std::string summaryRaw = rawProperty(raw, "summary");
    if (summaryRaw.size() >= 2 && summaryRaw[0] == '[') {
        std::vector<std::string> parts = jsonArrayValues(summaryRaw);
        if (item.type == "reasoning") item.summary.clear();
        for (size_t k = 0; k < parts.size(); ++k)
            item.summary[static_cast<int>(k)] = stringProperty(parts[k], "text");
    }
}

static bool psResponses(const std::vector<SseEvent>& events, Completion& result,
                        AgentError& error) {
    std::map<int, StreamRespItem> items;
    std::string errorRaw, finalResponse;
    bool failed = false, completed = false;
    for (size_t i = 0; i < events.size(); ++i) {
        std::string data = psTrim(events[i].data);
        if (data.empty()) continue;
        if (data == "[DONE]") continue;
        if (!isCompleteJsonObject(data)) { failed = true; errorRaw = data; break; }
        std::string type = stringProperty(data, "type");
        if (type.empty()) type = events[i].event;
        std::string err = rawProperty(data, "error");
        if (type == "error" || type == "response.failed" || type == "response.incomplete" ||
            (!err.empty() && err != "null")) {
            failed = true; errorRaw = data; break;
        }
        if (type == "response.completed") {
            std::string r = rawProperty(data, "response");
            if (!isCompleteJsonObject(r)) { failed = true; errorRaw = data; break; }
            std::string nestedError = rawProperty(r, "error");
            std::string status = stringProperty(r, "status");
            if ((!nestedError.empty() && nestedError != "null") ||
                (!status.empty() && status != "completed")) {
                failed = true; errorRaw = data; break;
            }
            finalResponse = r;
            completed = true;
            continue;
        }
        if (type == "response.output_item.added" || type == "response.output_item.done") {
            int index = psIndex(data, "output_index", static_cast<int>(items.size()));
            std::string raw = rawProperty(data, "item");
            if (!isCompleteJsonObject(raw)) { failed = true; errorRaw = data; break; }
            StreamRespItem& item = items[index];
            psCaptureResponseItem(raw, item);
            if (type == "response.output_item.added") item.added = true;
            else item.done = true;
            continue;
        }
        if (type == "response.output_text.delta" || type == "response.output_text.done" ||
            type == "response.refusal.delta" || type == "response.refusal.done") {
            int index = psIndex(data, "output_index", 0);
            int contentIndex = psIndex(data, "content_index", 0);
            StreamRespItem& item = items[index];
            if (item.type.empty()) item.type = "message";
            StreamRespContent& c = item.content[contentIndex];
            bool refusal = type.find("refusal") != std::string::npos;
            bool done = type.find(".done") != std::string::npos;
            if (refusal) {
                c.type = "refusal";
                if (done) c.refusal = stringProperty(data, "refusal");
                else c.refusal += stringProperty(data, "delta");
            } else {
                c.type = "output_text";
                if (done) c.text = stringProperty(data, "text");
                else c.text += stringProperty(data, "delta");
            }
            continue;
        }
        if (type == "response.function_call_arguments.delta" ||
            type == "response.function_call_arguments.done") {
            int index = psIndex(data, "output_index", 0);
            StreamRespItem& item = items[index];
            item.type = "function_call";
            if (type.find(".done") != std::string::npos)
                item.arguments = stringProperty(data, "arguments");
            else item.arguments += stringProperty(data, "delta");
            continue;
        }
        if (type == "response.reasoning_summary_text.delta" ||
            type == "response.reasoning_summary_text.done") {
            int index = psIndex(data, "output_index", 0);
            int summaryIndex = psIndex(data, "summary_index", 0);
            StreamRespItem& item = items[index];
            item.type = "reasoning";
            if (type.find(".done") != std::string::npos)
                item.summary[summaryIndex] = stringProperty(data, "text");
            else item.summary[summaryIndex] += stringProperty(data, "delta");
            continue;
        }
        if (type == "response.reasoning_text.delta" || type == "response.reasoning_text.done") {
            int index = psIndex(data, "output_index", 0);
            int contentIndex = psIndex(data, "content_index", 0);
            StreamRespItem& item = items[index];
            item.type = "reasoning";
            StreamRespContent& c = item.content[contentIndex];
            c.type = "reasoning_text";
            if (type.find(".done") != std::string::npos) c.text = stringProperty(data, "text");
            else c.text += stringProperty(data, "delta");
            continue;
        }
    }
    if (failed) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = errorRaw;
        return false;
    }
    if (!completed) return false;
    if (!finalResponse.empty()) {
        std::string outputRaw = rawProperty(finalResponse, "output");
        if (outputRaw.empty() || outputRaw[0] != '[' ||
            !jsonArrayValues(outputRaw).empty()) {
            if (parseResponsesCompletion(finalResponse, result)) return true;
            error.kind = AGENT_ERROR_INVALID_RESPONSE;
            error.httpStatus = 200;
            error.rawResponse = finalResponse.size() > 65536 ? finalResponse.substr(0, 65536) : finalResponse;
            return false;
        }
    }
    std::ostringstream output;
    output << "{\"status\":\"completed\",\"output\":[";
    bool first = true;
    for (std::map<int, StreamRespItem>::const_iterator it = items.begin(); it != items.end(); ++it) {
        const StreamRespItem& item = it->second;
        std::string json;
        if (item.done && !item.raw.empty()) {
            json = item.raw;
        } else if (item.type == "function_call") {
            std::string args = psNormalizeObjectArguments(item.arguments);
            if (item.name.empty() || item.callId.empty() || !isCompleteJsonObject(args)) {
                error.kind = AGENT_ERROR_INVALID_RESPONSE;
                error.httpStatus = 200;
                return false;
            }
            std::ostringstream out;
            out << "{\"type\":\"function_call\",\"call_id\":\"" << jsonEscape(item.callId)
                << "\",\"name\":\"" << jsonEscape(item.name) << "\",\"arguments\":\""
                << jsonEscape(args) << "\"";
            if (!item.id.empty()) out << ",\"id\":\"" << jsonEscape(item.id) << "\"";
            out << "}";
            json = out.str();
        } else if (item.type == "message") {
            std::ostringstream out;
            out << "{\"type\":\"message\",\"role\":\"assistant\",\"content\":[";
            bool partFirst = true, hasPart = false;
            for (std::map<int, StreamRespContent>::const_iterator cp = item.content.begin();
                 cp != item.content.end(); ++cp) {
                const StreamRespContent& c = cp->second;
                if (c.type == "output_text" && !c.text.empty()) {
                    if (!partFirst) out << ',';
                    partFirst = false; hasPart = true;
                    out << "{\"type\":\"output_text\",\"text\":\"" << jsonEscape(c.text) << "\"}";
                } else if (c.type == "refusal" && !c.refusal.empty()) {
                    if (!partFirst) out << ',';
                    partFirst = false; hasPart = true;
                    out << "{\"type\":\"refusal\",\"refusal\":\"" << jsonEscape(c.refusal) << "\"}";
                }
            }
            out << "]}";
            if (hasPart) json = out.str();
        } else if (item.type == "reasoning") {
            std::ostringstream out;
            out << "{\"type\":\"reasoning\",\"summary\":[";
            bool partFirst = true, hasPart = false;
            for (std::map<int, std::string>::const_iterator sp = item.summary.begin();
                 sp != item.summary.end(); ++sp) {
                if (sp->second.empty()) continue;
                if (!partFirst) out << ',';
                partFirst = false; hasPart = true;
                out << "{\"type\":\"summary_text\",\"text\":\"" << jsonEscape(sp->second) << "\"}";
            }
            out << "]";
            std::ostringstream text;
            bool hasText = false;
            for (std::map<int, StreamRespContent>::const_iterator cp = item.content.begin();
                 cp != item.content.end(); ++cp) {
                if (cp->second.type != "reasoning_text" || cp->second.text.empty()) continue;
                if (hasText) text << "\\n\\n";
                hasText = true;
                text << jsonEscape(cp->second.text);
            }
            if (hasText) out << ",\"content\":[{\"type\":\"reasoning_text\",\"text\":\"" << text.str() << "\"}]";
            out << "}";
            if (hasPart || hasText) json = out.str();
        }
        if (json.empty()) continue;
        if (!first) output << ',';
        first = false;
        output << json;
    }
    output << "]}";
    if (first) return false;
    if (parseResponsesCompletion(output.str(), result)) return true;
    error.kind = AGENT_ERROR_INVALID_RESPONSE;
    error.httpStatus = 200;
    return false;
}

static bool psGemini(const std::vector<SseEvent>& events, Completion& result,
                     AgentError& error) {
    struct PsGemPart {
        int kind; // 0 normal text, 1 thought text, 2 native function/other part
        std::string text, thoughtSignature, raw;
    };
    struct PsGemCandidate {
        std::vector<PsGemPart> parts;
        std::string finishReason;
        bool bad = false;
    };
    struct PsGemNormalized {
        std::string part;
        bool answer = false, call = false;
    };
    std::map<int, PsGemCandidate> candidates;
    std::string errorRaw;
    bool failed = false;
    for (size_t i = 0; i < events.size(); ++i) {
        std::string data = psTrim(events[i].data);
        if (data.empty()) continue;
        if (!isCompleteJsonObject(data)) { failed = true; errorRaw = data; break; }
        std::string err = rawProperty(data, "error");
        if (!err.empty() && err != "null") { failed = true; errorRaw = data; break; }
        std::string feedback = rawProperty(data, "promptFeedback");
        if (!feedback.empty() && feedback != "null") {
            if (!isCompleteJsonObject(feedback) || !stringProperty(feedback, "blockReason").empty()) {
                failed = true; errorRaw = data; break;
            }
        }
        std::string candidatesRaw = rawProperty(data, "candidates");
        if (candidatesRaw.empty() || candidatesRaw == "null") continue;
        std::vector<std::string> frames = jsonArrayValues(candidatesRaw);
        for (size_t ci = 0; ci < frames.size(); ++ci) {
            if (!isCompleteJsonObject(frames[ci])) { failed = true; errorRaw = data; break; }
            int index = psIndex(frames[ci], "index", static_cast<int>(ci));
            PsGemCandidate& candidate = candidates[index];
            std::string fr = stringProperty(frames[ci], "finishReason");
            if (!fr.empty()) {
                if (candidate.finishReason.empty()) candidate.finishReason = fr;
                else if (candidate.finishReason != fr) candidate.bad = true;
            }
            std::string content = rawProperty(frames[ci], "content");
            if (content.empty() || content == "null") continue;
            if (!isCompleteJsonObject(content)) { failed = true; errorRaw = data; break; }
            std::vector<std::string> parts = jsonArrayValues(rawProperty(content, "parts"));
            for (size_t k = 0; k < parts.size(); ++k) {
                if (!isCompleteJsonObject(parts[k])) { failed = true; errorRaw = data; break; }
                std::string fc = rawProperty(parts[k], "functionCall");
                std::string textRaw = rawProperty(parts[k], "text");
                if (!fc.empty() && fc != "null") {
                    if (!isCompleteJsonObject(fc) || !textRaw.empty()) { failed = true; errorRaw = data; break; }
                    std::string name = stringProperty(fc, "name");
                    std::string args = rawProperty(fc, "args");
                    if (name.empty() || (args.empty() || args == "null" ? false : !isCompleteJsonObject(args))) {
                        failed = true; errorRaw = data; break;
                    }
                    PsGemPart p; p.kind = 2; p.raw = parts[k]; candidate.parts.push_back(p);
                    continue;
                }
                if (textRaw.empty() || textRaw[0] != '"') {
                    // This client enables no media or executable-code response parts.
                    failed = true; errorRaw = data; break;
                }
                std::string text = stringProperty(parts[k], "text");
                int kind = rawProperty(parts[k], "thought") == "true" ? 1 : 0;
                std::string sig = stringProperty(parts[k], "thoughtSignature");
                if (!candidate.parts.empty() && candidate.parts.back().kind == kind &&
                    candidate.parts.back().raw.empty()) {
                    candidate.parts.back().text += text;
                    candidate.parts.back().thoughtSignature += sig;
                } else {
                    PsGemPart p; p.kind = kind; p.text = text; p.thoughtSignature = sig;
                    candidate.parts.push_back(p);
                }
            }
            if (failed) break;
        }
        if (failed) break;
    }
    if (failed) {
        error.kind = AGENT_ERROR_API_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = errorRaw;
        return false;
    }
    const PsGemCandidate* chosen = NULL;
    int best = -1;
    std::string abnormal;
    for (std::map<int, PsGemCandidate>::const_iterator it = candidates.begin(); it != candidates.end(); ++it) {
        const PsGemCandidate& c = it->second;
        if (c.bad || c.finishReason.empty()) continue;
        if (c.finishReason != "STOP" && c.finishReason != "FUNCTION_CALL") {
            abnormal = c.finishReason; continue;
        }
        bool hasAnswer = false, hasCall = false;
        int score = 0;
        for (size_t i = 0; i < c.parts.size(); ++i) {
            if (c.parts[i].kind == 0 && !c.parts[i].text.empty()) { hasAnswer = true; score += 2; }
            if (c.parts[i].kind == 1) score += 1;
            if (c.parts[i].kind == 2) { hasCall = true; score += 4; }
        }
        if (!hasAnswer && !hasCall) continue;
        if (c.finishReason == "FUNCTION_CALL" && !hasCall) continue;
        if (c.finishReason == "STOP" && hasCall && !hasAnswer) continue;
        if (score > best) { best = score; chosen = &c; }
    }
    if (!chosen) {
        if (!abnormal.empty()) {
            error.kind = AGENT_ERROR_API_RESPONSE;
            error.httpStatus = 200;
            error.rawResponse = "{\"finishReason\":\"" + jsonEscape(abnormal) + "\"}";
        }
        return false;
    }
    std::ostringstream response;
    response << "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[";
    for (size_t i = 0; i < chosen->parts.size(); ++i) {
        if (i) response << ',';
        const PsGemPart& p = chosen->parts[i];
        if (p.kind == 2) {
            response << p.raw;
        } else {
            response << "{\"text\":\"" << jsonEscape(p.text) << "\"";
            if (p.kind == 1) response << ",\"thought\":true";
            if (!p.thoughtSignature.empty())
                response << ",\"thoughtSignature\":\"" << jsonEscape(p.thoughtSignature) << "\"";
            response << "}";
        }
    }
    response << "]},\"finishReason\":\"" << jsonEscape(chosen->finishReason) << "\"}]}";
    return parseGeminiCompletion(response.str(), result);
}

// raw may contain ordinary JSON (gateway ignored stream=true) or SSE events.
// decoderFinished must be true only after a clean EOF / final event parsing.
static bool parseProtocolStream(const std::string& protocol, const std::string& raw,
                                const std::vector<SseEvent>& events, bool decoderFinished,
                                Completion& result, AgentError& error) {
    error.clear();
    std::string trimmed = psTrim(raw);
    if (!trimmed.empty() && trimmed[0] == '{') {
        if (!parseProtocolCompletion(protocol, trimmed, result)) {
            classifyResponseFailure(trimmed, false, error);
            return false;
        }
        return true;
    }
    if (!decoderFinished) {
        error.kind = AGENT_ERROR_INVALID_RESPONSE;
        error.httpStatus = 200;
        error.rawResponse = raw.size() > 65536 ? raw.substr(0, 65536) : raw;
        return false;
    }
    bool parsed = false;
    if (protocol == PROTOCOL_ANTHROPIC) parsed = psAnthropic(events, result, error);
    else if (protocol == PROTOCOL_GEMINI) parsed = psGemini(events, result, error);
    else if (protocol == PROTOCOL_RESPONSES) parsed = psResponses(events, result, error);
    else parsed = psOpenAi(events, result, error);
    if (!parsed) {
        if (error.empty()) {
            error.kind = AGENT_ERROR_INVALID_RESPONSE;
            error.httpStatus = 200;
        }
        // Keep the complete wire body for diagnostics. A protocol parser can
        // identify an API error from one SSE event, but showing only that
        // event would hide earlier partial output and event framing.
        if (!error.empty() && !raw.empty())
            error.rawResponse = raw.size() > 65536 ? raw.substr(0, 65536) : raw;
    }
    return parsed;
}
