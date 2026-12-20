// Native API adapters. Included by yuanagent.cpp after the JSON helpers.
// Conversation history stays in the internal OpenAI-style canonical form;
// each adapter translates it to and from the selected wire protocol.

static const std::string PROTOCOL_AUTO = "auto";
static const std::string PROTOCOL_OPENAI = "openai";
static const std::string PROTOCOL_RESPONSES = "responses";
static const std::string PROTOCOL_ANTHROPIC = "anthropic";
static const std::string PROTOCOL_GEMINI = "gemini";
static int gSyntheticCallSerial = 0;

static std::string normalizeApiProtocolName(const std::string& value) {
    std::string p = asciiLower(value);
    size_t a = p.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return PROTOCOL_AUTO;
    size_t b = p.find_last_not_of(" \t\r\n");
    p = p.substr(a, b - a + 1);
    if (p == "auto" || p == "" || p == "detect") return PROTOCOL_AUTO;
    if (p == "openai" || p == "openai-chat" || p == "openai-compatible" ||
        p == "compatible" || p == "chat" || p == "chat-completions" ||
        p == "deepseek") return PROTOCOL_OPENAI;
    if (p == "responses" || p == "openai-responses" || p == "openai responses" ||
        p == "response") return PROTOCOL_RESPONSES;
    if (p == "anthropic" || p == "anthropic-messages" || p == "anthropic messages" ||
        p == "claude" || p == "claude-messages" || p == "claude messages" ||
        p == "messages") return PROTOCOL_ANTHROPIC;
    if (p == "gemini" || p == "google" || p == "google-gemini" ||
        p == "generate-content" || p == "generatecontent") return PROTOCOL_GEMINI;
    return "";
}

static std::string trimEndpointSlashes(const std::string& input) {
    std::string url = input;
    size_t scheme = url.find("://");
    size_t rootSlash = scheme == std::string::npos ? std::string::npos
                                                   : url.find('/', scheme + 3);
    while (!url.empty() && url[url.size() - 1] == '/' &&
           (rootSlash == std::string::npos || url.size() - 1 > rootSlash)) {
        url.erase(url.size() - 1);
    }
    return url;
}

static std::string joinEndpoint(std::string base, const std::string& suffix) {
    while (!base.empty() && base[base.size() - 1] == '/') base.erase(base.size() - 1);
    return base + suffix;
}

static bool inspectEndpointUrl(const std::string& input, std::string& hostLower,
                               std::string& pathLower) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool secure = false;
    std::string url = trimEndpointSlashes(input);
    if (!parseUrl(url, host, path, port, secure) &&
        !parseUrl(url + "/", host, path, port, secure)) return false;
    hostLower.clear();
    pathLower.clear();
    for (size_t i = 0; i < host.size(); ++i) {
        wchar_t c = host[i];
        hostLower += (c >= 0 && c < 0x80) ? (char)c : '?';
    }
    for (size_t i = 0; i < path.size(); ++i) {
        wchar_t c = path[i];
        pathLower += (c >= 0 && c < 0x80) ? (char)c : '?';
    }
    hostLower = asciiLower(hostLower);
    pathLower = asciiLower(pathLower);
    size_t query = pathLower.find_first_of("?#");
    if (query != std::string::npos) pathLower.erase(query);
    while (pathLower.size() > 1 && pathLower[pathLower.size() - 1] == '/')
        pathLower.erase(pathLower.size() - 1);
    return true;
}

static bool apiPathHasVersionSegment(const std::string& path) {
    size_t slash = path.find_last_of('/');
    std::string last = slash == std::string::npos ? path : path.substr(slash + 1);
    return last.size() >= 2 && last[0] == 'v' && last[1] >= '0' && last[1] <= '9';
}

static std::string resolveApiProtocol(const std::string& configured, const std::string& url) {
    std::string requested = normalizeApiProtocolName(configured);
    if (!requested.empty() && requested != PROTOCOL_AUTO) return requested;
    std::string host, path;
    if (!inspectEndpointUrl(url, host, path)) return PROTOCOL_OPENAI;
    if (endsWith(path, "/chat/completions")) return PROTOCOL_OPENAI;
    if (endsWith(path, "/responses")) return PROTOCOL_RESPONSES;
    if (endsWith(path, "/messages")) return PROTOCOL_ANTHROPIC;
    if (path.find(":generatecontent") != std::string::npos) return PROTOCOL_GEMINI;
    if (host == "api.anthropic.com") return PROTOCOL_ANTHROPIC;
    if (host == "generativelanguage.googleapis.com" &&
        path.find("/openai") == std::string::npos) return PROTOCOL_GEMINI;
    return PROTOCOL_OPENAI;
}

static std::string normalizeAnthropicEndpoint(const std::string& input) {
    std::string url = trimEndpointSlashes(input);
    std::string host, path;
    if (!inspectEndpointUrl(url, host, path)) return input;
    if (endsWith(path, "/messages")) return url;
    if (path.empty() || path == "/") return joinEndpoint(url, "/v1/messages");
    if (apiPathHasVersionSegment(path)) return joinEndpoint(url, "/messages");
    return url;
}

static std::string normalizeResponsesEndpoint(const std::string& input) {
    std::string url = trimEndpointSlashes(input);
    std::string host, path;
    if (!inspectEndpointUrl(url, host, path)) return input;
    if (endsWith(path, "/responses")) return url;
    if (path.empty() || path == "/") return joinEndpoint(url, "/v1/responses");
    if (apiPathHasVersionSegment(path) || endsWith(path, "/openai"))
        return joinEndpoint(url, "/responses");
    return url;
}

static std::string normalizeApiEndpointForProtocol(const std::string& input,
                                                   const std::string& configured) {
    std::string protocol = resolveApiProtocol(configured, input);
    if (protocol == PROTOCOL_ANTHROPIC) return normalizeAnthropicEndpoint(input);
    if (protocol == PROTOCOL_RESPONSES) return normalizeResponsesEndpoint(input);
    if (protocol == PROTOCOL_GEMINI) return trimEndpointSlashes(input);
    return normalizeChatEndpoint(input);
}

// Kept as the auto-detecting entry point used by callers and regression tests.
static std::string normalizeApiEndpoint(const std::string& input) {
    return normalizeApiEndpointForProtocol(input, PROTOCOL_AUTO);
}

// When the user cycles the protocol selector, carry the same gateway base over
// to the newly selected protocol. Unknown custom paths are left untouched.
static std::string adaptApiEndpointForProtocolSwitch(const std::string& input,
                                                      const std::string& configured) {
    std::string url = trimEndpointSlashes(input);
    if (url.empty()) return url;
    std::string lower = asciiLower(url);
    const char* knownSuffixes[] = {"/chat/completions", "/responses", "/messages"};
    bool recognized = false;
    for (size_t i = 0; i < sizeof(knownSuffixes) / sizeof(knownSuffixes[0]); ++i) {
        std::string suffix(knownSuffixes[i]);
        if (endsWith(lower, suffix)) {
            url.erase(url.size() - suffix.size());
            recognized = true;
            break;
        }
    }
    size_t generateMarker = lower.find(":generatecontent");
    if (generateMarker != std::string::npos) {
        size_t modelsMarker = url.rfind("/models/", generateMarker);
        if (modelsMarker != std::string::npos) {
            url.erase(modelsMarker);
            recognized = true;
        }
    }
    if (!recognized) return input;
    return normalizeApiEndpointForProtocol(url, normalizeApiProtocolName(configured));
}

static std::string urlEncodeComponent(const std::string& value) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < value.size(); ++i) {
        unsigned char c = (unsigned char)value[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out += (char)c;
        } else {
            out += '%';
            out += hex[(c >> 4) & 15];
            out += hex[c & 15];
        }
    }
    return out;
}

static std::string buildGeminiEndpoint(const std::string& input, const std::string& model) {
    std::string modelForPath = model;
    if (modelForPath.compare(0, 7, "models/") == 0) modelForPath = modelForPath.substr(7);
    std::string encodedModel = urlEncodeComponent(modelForPath);
    std::string url = trimEndpointSlashes(input);
    size_t placeholder = 0;
    while ((placeholder = url.find("{model}", placeholder)) != std::string::npos) {
        url.replace(placeholder, 7, encodedModel);
        placeholder += encodedModel.size();
    }
    std::string host, path;
    if (!inspectEndpointUrl(url, host, path)) return url;
    if (path.find(":generatecontent") != std::string::npos) return url;
    if (endsWith(path, "/models")) return url + "/" + encodedModel + ":generateContent";
    size_t modelMarker = path.rfind("/models/");
    if (modelMarker != std::string::npos) {
        std::string supplied = path.substr(modelMarker + 8);
        if (!supplied.empty() && supplied.find(':') == std::string::npos)
            return url + ":generateContent";
        return url;
    }
    if (path.empty() || path == "/") return joinEndpoint(url, "/v1beta/models/" + encodedModel + ":generateContent");
    if (apiPathHasVersionSegment(path))
        return joinEndpoint(url, "/models/" + encodedModel + ":generateContent");
    return joinEndpoint(url, "/v1beta/models/" + encodedModel + ":generateContent");
}

static std::vector<std::string> jsonArrayValues(const std::string& arrayRaw) {
    std::vector<std::string> values;
    size_t p = 0;
    skipSpace(arrayRaw, p);
    if (p >= arrayRaw.size() || arrayRaw[p] != '[') return values;
    ++p;
    while (p < arrayRaw.size()) {
        skipSpace(arrayRaw, p);
        if (p >= arrayRaw.size() || arrayRaw[p] == ']') break;
        size_t start = p;
        if (!skipJsonValue(arrayRaw, p)) break;
        values.push_back(arrayRaw.substr(start, p - start));
        skipSpace(arrayRaw, p);
        if (p < arrayRaw.size() && arrayRaw[p] == ',') ++p;
    }
    return values;
}

static std::string canonicalAssistantText(const Message& message) {
    if (!message.raw.empty() && message.role == "assistant") {
        std::string rawContent = rawProperty(message.raw, "content");
        if (rawContent.size() >= 2 && rawContent[0] == '"')
            return stringProperty(message.raw, "content");
    }
    return message.content;
}

static std::vector<ToolCall> canonicalToolCalls(const Message& message) {
    std::vector<ToolCall> calls;
    if (message.raw.empty() || message.role != "assistant") return calls;
    std::vector<std::string> items = jsonArrayValues(rawProperty(message.raw, "tool_calls"));
    for (size_t i = 0; i < items.size(); ++i) {
        const std::string& item = items[i];
        ToolCall call;
        call.id = stringProperty(item, "id");
        std::string function = rawProperty(item, "function");
        call.name = stringProperty(function, "name");
        std::string args = rawProperty(function, "arguments");
        if (!args.empty() && args[0] == '"') call.arguments = stringProperty(function, "arguments");
        else if (!args.empty()) call.arguments = args;
        else call.arguments = "{}";
        if (call.name.empty()) continue;
        if (call.id.empty()) call.id = "canonical_call_" + std::to_string(i + 1);
        calls.push_back(call);
    }
    return calls;
}

static std::string canonicalToolId(const Message& message) {
    if (!message.raw.empty()) {
        std::string id = stringProperty(message.raw, "tool_call_id");
        if (!id.empty()) return id;
    }
    return "";
}

static std::string canonicalToolResult(const Message& message) {
    if (!message.raw.empty()) {
        std::string rawContent = rawProperty(message.raw, "content");
        if (rawContent.size() >= 2 && rawContent[0] == '"')
            return stringProperty(message.raw, "content");
    }
    return message.content;
}

static std::string joinTextParts(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].empty()) continue;
        if (!out.empty()) out += sep;
        out += parts[i];
    }
    return out;
}

static std::string makeAnthropicRequest(const std::string& model,
                                        const std::vector<Message>& messages,
                                        const std::string& permissionMode) {
    std::string systemText;
    std::vector<std::string> wireMessages;
    std::vector<std::string> pendingToolResults;
    for (size_t i = 0; i < messages.size(); ++i) {
        const Message& m = messages[i];
        if (m.role == "system") {
            if (!systemText.empty()) systemText += "\n\n";
            systemText += m.content;
            continue;
        }
        if (m.role == "tool") {
            std::string id = canonicalToolId(m);
            std::string result = canonicalToolResult(m);
            pendingToolResults.push_back("{\"type\":\"tool_result\",\"tool_use_id\":\"" +
                jsonEscape(id) + "\",\"content\":\"" + jsonEscape(result) + "\"}");
            continue;
        }
        if (!pendingToolResults.empty()) {
            wireMessages.push_back("{\"role\":\"user\",\"content\":[" +
                                   joinTextParts(pendingToolResults, ",") + "]}");
            pendingToolResults.clear();
        }
        std::vector<std::string> blocks;
        if (m.role == "assistant") {
            std::string nativeContent = m.raw.empty() ? "" : rawProperty(m.raw, "_anthropic_content");
            if (!nativeContent.empty() && nativeContent[0] == '[' && nativeContent != "[]") {
                wireMessages.push_back("{\"role\":\"assistant\",\"content\":" + nativeContent + "}");
                continue;
            }
            std::string text = canonicalAssistantText(m);
            if (!text.empty())
                blocks.push_back("{\"type\":\"text\",\"text\":\"" + jsonEscape(text) + "\"}");
            std::vector<ToolCall> calls = canonicalToolCalls(m);
            for (size_t c = 0; c < calls.size(); ++c) {
                std::string args = calls[c].arguments.empty() ? "{}" : calls[c].arguments;
                if (args[0] != '{' && args[0] != '[') args = "{}";
                blocks.push_back("{\"type\":\"tool_use\",\"id\":\"" + jsonEscape(calls[c].id) +
                    "\",\"name\":\"" + jsonEscape(calls[c].name) + "\",\"input\":" + args + "}");
            }
            if (blocks.empty()) continue;
            wireMessages.push_back("{\"role\":\"assistant\",\"content\":[" +
                                   joinTextParts(blocks, ",") + "]}");
        } else {
            wireMessages.push_back("{\"role\":\"user\",\"content\":[{\"type\":\"text\",\"text\":\"" +
                                   jsonEscape(m.content) + "\"}]}");
        }
    }
    if (!pendingToolResults.empty()) {
        wireMessages.push_back("{\"role\":\"user\",\"content\":[" +
                               joinTextParts(pendingToolResults, ",") + "]}");
    }
    std::ostringstream body;
    body << "{\"model\":\"" << jsonEscape(model) << "\",\"max_tokens\":4096";
    if (!systemText.empty()) body << ",\"system\":\"" << jsonEscape(systemText) << "\"";
    body << ",\"messages\":[";
    for (size_t i = 0; i < wireMessages.size(); ++i) {
        if (i) body << ',';
        body << wireMessages[i];
    }
    body << "],\"tools\":[";
    std::vector<ToolSpec> tools = availableToolSpecs(permissionMode);
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) body << ',';
        body << "{\"name\":\"" << jsonEscape(tools[i].name)
             << "\",\"description\":\"" << jsonEscape(tools[i].description)
             << "\",\"input_schema\":" << tools[i].parameters << "}";
    }
    body << "]}";
    return body.str();
}

static bool parseAnthropicCompletion(const std::string& response, Completion& result) {
    result.content.clear();
    result.reasoning.clear();
    result.calls.clear();
    result.providerData.clear();
    std::string contentRaw = rawProperty(response, "content");
    if (contentRaw.size() < 2 || contentRaw[0] != '[') return false;
    std::vector<std::string> blocks = jsonArrayValues(contentRaw);
    std::vector<std::string> texts, thoughts;
    for (size_t i = 0; i < blocks.size(); ++i) {
        std::string type = stringProperty(blocks[i], "type");
        if (type == "text") {
            std::string text = stringProperty(blocks[i], "text");
            if (!text.empty()) texts.push_back(text);
        } else if (type == "thinking") {
            std::string thought = stringProperty(blocks[i], "thinking");
            if (!thought.empty()) thoughts.push_back(thought);
        } else if (type == "tool_use") {
            ToolCall call;
            call.id = stringProperty(blocks[i], "id");
            call.name = stringProperty(blocks[i], "name");
            std::string input = rawProperty(blocks[i], "input");
            if (input.empty() || input == "null") call.arguments = "{}";
            else if (input[0] == '"') call.arguments = stringProperty(blocks[i], "input");
            else call.arguments = input;
            if (call.name.empty()) return false;
            if (call.id.empty()) call.id = "anthropic_call_" +
                std::to_string((unsigned long)(++gSyntheticCallSerial));
            result.calls.push_back(call);
        }
    }
    result.content = joinTextParts(texts, "\n");
    result.reasoning = joinTextParts(thoughts, "\n");
    result.providerData = ",\"_anthropic_content\":" + contentRaw;
    return true;
}

static std::string geminiParameters(const std::string& schema) {
    std::string out = schema;
    const std::string extra = ",\"additionalProperties\":false";
    size_t p = 0;
    while ((p = out.find(extra, p)) != std::string::npos) out.erase(p, extra.size());
    return out;
}

static std::string makeGeminiRequest(const std::string& model,
                                     const std::vector<Message>& messages,
                                     const std::string& permissionMode) {
    (void)model; // Gemini takes the model name in the request URL.
    std::vector<std::string> systemParts;
    std::vector<std::pair<std::string, std::string> > callNames;
    std::vector<std::string> entries;
    std::vector<std::string> pendingFunctionResponses;
    for (size_t i = 0; i < messages.size(); ++i) {
        const Message& m = messages[i];
        if (m.role == "system") {
            systemParts.push_back(m.content);
            continue;
        }
        if (m.role == "tool") {
            std::string id = canonicalToolId(m);
            std::string name;
            for (size_t k = callNames.size(); k > 0; --k) {
                if (callNames[k - 1].first == id) { name = callNames[k - 1].second; break; }
            }
            if (name.empty()) name = "tool";
            pendingFunctionResponses.push_back("{\"functionResponse\":{\"name\":\"" +
                jsonEscape(name) + "\",\"response\":{\"result\":\"" +
                jsonEscape(canonicalToolResult(m)) + "\"}}}");
            continue;
        }
        if (!pendingFunctionResponses.empty()) {
            entries.push_back("{\"role\":\"user\",\"parts\":[" +
                              joinTextParts(pendingFunctionResponses, ",") + "]}");
            pendingFunctionResponses.clear();
        }
        if (m.role == "assistant") {
            std::vector<ToolCall> calls = canonicalToolCalls(m);
            for (size_t c = 0; c < calls.size(); ++c)
                callNames.push_back(std::make_pair(calls[c].id, calls[c].name));
            std::string nativeParts = m.raw.empty() ? "" : rawProperty(m.raw, "_gemini_parts");
            if (!nativeParts.empty() && nativeParts[0] == '[' && nativeParts != "[]") {
                entries.push_back("{\"role\":\"model\",\"parts\":" + nativeParts + "}");
                continue;
            }
            std::vector<std::string> parts;
            std::string text = canonicalAssistantText(m);
            if (!text.empty()) parts.push_back("{\"text\":\"" + jsonEscape(text) + "\"}");
            for (size_t c = 0; c < calls.size(); ++c) {
                std::string args = calls[c].arguments.empty() ? "{}" : calls[c].arguments;
                if (args[0] != '{' && args[0] != '[') args = "{}";
                parts.push_back("{\"functionCall\":{\"name\":\"" + jsonEscape(calls[c].name) +
                                "\",\"args\":" + args + "}}");
            }
            if (!parts.empty())
                entries.push_back("{\"role\":\"model\",\"parts\":[" + joinTextParts(parts, ",") + "]}");
        } else {
            entries.push_back("{\"role\":\"user\",\"parts\":[{\"text\":\"" +
                              jsonEscape(m.content) + "\"}]}");
        }
    }
    if (!pendingFunctionResponses.empty()) {
        entries.push_back("{\"role\":\"user\",\"parts\":[" +
                          joinTextParts(pendingFunctionResponses, ",") + "]}");
    }
    std::ostringstream body;
    body << "{";
    if (!systemParts.empty()) body << "\"systemInstruction\":{\"parts\":[{\"text\":\"" <<
        jsonEscape(joinTextParts(systemParts, "\n\n")) << "\"}]},";
    body << "\"contents\":[";
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i) body << ',';
        body << entries[i];
    }
    body << "],\"tools\":[{\"functionDeclarations\":[";
    std::vector<ToolSpec> tools = availableToolSpecs(permissionMode);
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) body << ',';
        body << "{\"name\":\"" << jsonEscape(tools[i].name)
             << "\",\"description\":\"" << jsonEscape(tools[i].description)
             << "\",\"parameters\":" << geminiParameters(tools[i].parameters) << "}";
    }
    body << "]}]}";
    return body.str();
}

static bool parseGeminiCompletion(const std::string& response, Completion& result) {
    result.content.clear();
    result.reasoning.clear();
    result.calls.clear();
    result.providerData.clear();
    std::vector<std::string> candidates = jsonArrayValues(rawProperty(response, "candidates"));
    if (candidates.empty()) return false;
    std::string content = rawProperty(candidates[0], "content");
    std::string partsRaw = rawProperty(content, "parts");
    if (partsRaw.size() < 2 || partsRaw[0] != '[') return false;
    std::vector<std::string> parts = jsonArrayValues(partsRaw);
    std::vector<std::string> texts, thoughts;
    for (size_t i = 0; i < parts.size(); ++i) {
        const std::string& part = parts[i];
        std::string text = stringProperty(part, "text");
        bool thought = rawProperty(part, "thought") == "true";
        if (!text.empty()) {
            if (thought) thoughts.push_back(text);
            else texts.push_back(text);
        }
        std::string functionCall = rawProperty(part, "functionCall");
        if (!functionCall.empty() && functionCall[0] == '{') {
            ToolCall call;
            call.name = stringProperty(functionCall, "name");
            std::string args = rawProperty(functionCall, "args");
            if (args.empty() || args == "null") call.arguments = "{}";
            else if (args[0] == '"') call.arguments = stringProperty(functionCall, "args");
            else call.arguments = args;
            if (call.name.empty()) return false;
            call.id = "gemini_call_" + std::to_string((unsigned long)(++gSyntheticCallSerial));
            result.calls.push_back(call);
        }
    }
    result.content = joinTextParts(texts, "\n");
    result.reasoning = joinTextParts(thoughts, "\n");
    result.providerData = ",\"_gemini_parts\":" + partsRaw;
    return !result.content.empty() || !result.calls.empty();
}

static std::string makeResponsesRequest(const std::string& model,
                                        const std::vector<Message>& messages,
                                        const std::string& permissionMode) {
    std::vector<std::string> systemParts;
    std::vector<std::string> items;
    for (size_t i = 0; i < messages.size(); ++i) {
        const Message& m = messages[i];
        if (m.role == "system") {
            systemParts.push_back(m.content);
            continue;
        }
        if (m.role == "assistant" && !m.raw.empty()) {
            std::string nativeOutput = rawProperty(m.raw, "_response_output");
            if (!nativeOutput.empty() && nativeOutput[0] == '[' && nativeOutput != "[]") {
                items.push_back(nativeOutput.substr(1, nativeOutput.size() - 2));
                continue;
            }
            std::string text = canonicalAssistantText(m);
            if (!text.empty()) {
                items.push_back("{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"" +
                    jsonEscape(text) + "\"}]}");
            }
            std::vector<ToolCall> calls = canonicalToolCalls(m);
            for (size_t c = 0; c < calls.size(); ++c) {
                items.push_back("{\"type\":\"function_call\",\"call_id\":\"" +
                    jsonEscape(calls[c].id) + "\",\"name\":\"" + jsonEscape(calls[c].name) +
                    "\",\"arguments\":\"" + jsonEscape(calls[c].arguments) + "\"}");
            }
        } else if (m.role == "tool") {
            items.push_back("{\"type\":\"function_call_output\",\"call_id\":\"" +
                jsonEscape(canonicalToolId(m)) + "\",\"output\":\"" +
                jsonEscape(canonicalToolResult(m)) + "\"}");
        } else if (m.role == "user") {
            items.push_back("{\"role\":\"user\",\"content\":\"" + jsonEscape(m.content) + "\"}");
        }
    }
    std::ostringstream body;
    body << "{\"model\":\"" << jsonEscape(model) << "\",\"stream\":false";
    if (!systemParts.empty())
        body << ",\"instructions\":\"" << jsonEscape(joinTextParts(systemParts, "\n\n")) << "\"";
    body << ",\"input\":[";
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) body << ',';
        body << items[i];
    }
    body << "],\"tools\":[";
    std::vector<ToolSpec> tools = availableToolSpecs(permissionMode);
    for (size_t i = 0; i < tools.size(); ++i) {
        if (i) body << ',';
        body << "{\"type\":\"function\",\"name\":\"" << jsonEscape(tools[i].name)
             << "\",\"description\":\"" << jsonEscape(tools[i].description)
             << "\",\"parameters\":" << tools[i].parameters << "}";
    }
    body << "]}";
    return body.str();
}

static bool parseResponsesCompletion(const std::string& response, Completion& result) {
    result.content.clear();
    result.reasoning.clear();
    result.calls.clear();
    result.providerData.clear();
    std::string outputRaw = rawProperty(response, "output");
    if (outputRaw.size() < 2 || outputRaw[0] != '[') return false;
    std::vector<std::string> outputItems = jsonArrayValues(outputRaw);
    std::vector<std::string> texts, thoughts;
    for (size_t i = 0; i < outputItems.size(); ++i) {
        const std::string& item = outputItems[i];
        std::string type = stringProperty(item, "type");
        if (type == "message") {
            std::vector<std::string> parts = jsonArrayValues(rawProperty(item, "content"));
            for (size_t k = 0; k < parts.size(); ++k) {
                std::string text = stringProperty(parts[k], "text");
                if (text.empty()) text = stringProperty(parts[k], "refusal");
                if (!text.empty()) texts.push_back(text);
            }
        } else if (type == "function_call") {
            ToolCall call;
            call.id = stringProperty(item, "call_id");
            if (call.id.empty()) call.id = stringProperty(item, "id");
            call.name = stringProperty(item, "name");
            std::string args = rawProperty(item, "arguments");
            if (args.empty() || args == "null") call.arguments = "{}";
            else if (args[0] == '"') call.arguments = stringProperty(item, "arguments");
            else call.arguments = args;
            if (call.name.empty()) return false;
            if (call.id.empty()) call.id = "responses_call_" +
                std::to_string((unsigned long)(++gSyntheticCallSerial));
            result.calls.push_back(call);
        } else if (type == "reasoning") {
            std::vector<std::string> summaries = jsonArrayValues(rawProperty(item, "summary"));
            for (size_t k = 0; k < summaries.size(); ++k) {
                std::string text = stringProperty(summaries[k], "text");
                if (!text.empty()) thoughts.push_back(text);
            }
        }
    }
    result.content = joinTextParts(texts, "\n");
    if (result.content.empty()) result.content = stringProperty(response, "output_text");
    result.reasoning = joinTextParts(thoughts, "\n");
    result.providerData = ",\"_response_output\":" + outputRaw;
    return !result.content.empty() || !result.calls.empty();
}

static std::string makeProtocolRequest(const std::string& protocol, const std::string& url,
                                       const std::string& model,
                                       const std::vector<Message>& messages,
                                       const std::string& permissionMode) {
    if (protocol == PROTOCOL_ANTHROPIC)
        return makeAnthropicRequest(model, messages, permissionMode);
    if (protocol == PROTOCOL_GEMINI)
        return makeGeminiRequest(model, messages, permissionMode);
    if (protocol == PROTOCOL_RESPONSES)
        return makeResponsesRequest(model, messages, permissionMode);
    return makeRequest(model, messages, permissionMode, isOfficialDeepSeekEndpoint(url));
}

static bool parseProtocolCompletion(const std::string& protocol, const std::string& response,
                                    Completion& result) {
    if (protocol == PROTOCOL_ANTHROPIC) return parseAnthropicCompletion(response, result);
    if (protocol == PROTOCOL_GEMINI) return parseGeminiCompletion(response, result);
    if (protocol == PROTOCOL_RESPONSES) return parseResponsesCompletion(response, result);
    return parseCompletion(response, result);
}

static std::string protocolRequestUrl(const std::string& protocol, const std::string& baseUrl,
                                      const std::string& model) {
    if (protocol == PROTOCOL_GEMINI) return buildGeminiEndpoint(baseUrl, model);
    if (protocol == PROTOCOL_ANTHROPIC) return normalizeAnthropicEndpoint(baseUrl);
    if (protocol == PROTOCOL_RESPONSES) return normalizeResponsesEndpoint(baseUrl);
    return normalizeChatEndpoint(baseUrl);
}

static std::string protocolExtraHeaders(const std::string& protocol, const std::string& apiKey) {
    if (protocol == PROTOCOL_ANTHROPIC)
        return "x-api-key: " + apiKey + "\r\nanthropic-version: 2023-06-01\r\n";
    if (protocol == PROTOCOL_GEMINI)
        return "x-goog-api-key: " + apiKey + "\r\n";
    return "";
}

// Builds the model-listing URL for each protocol so the UI can discover the
// models a service actually offers. A custom gateway path is retained and
// receives /models; a bare host receives the provider's usual version prefix.
static std::string protocolModelsUrl(const std::string& protocol, const std::string& baseUrl) {
    std::string url = trimEndpointSlashes(baseUrl);
    if (url.empty()) return url;
    std::string host, path;
    if (!inspectEndpointUrl(url, host, path)) return url;
    // Strip a full action endpoint back to its resource base.
    std::string lookup = asciiLower(url);
    const char* actionSuffix = endsWith(path, "/chat/completions") ? "/chat/completions" :
        (endsWith(path, "/responses") ? "/responses" :
         (endsWith(path, "/messages") ? "/messages" : ""));
    if (actionSuffix[0]) {
        size_t action = lookup.rfind(actionSuffix);
        if (action != std::string::npos) url.erase(action);
    } else {
        size_t generateMarker = lookup.find(":generatecontent");
        if (generateMarker != std::string::npos) {
            size_t modelsMarker = lookup.rfind("/models/", generateMarker);
            if (modelsMarker != std::string::npos) url.erase(modelsMarker);
        }
    }
    std::string host2, path2;
    if (!inspectEndpointUrl(url, host2, path2)) return url;
    if (endsWith(path2, "/models")) return url;
    if (path2.empty() || path2 == "/") {
        if (protocol == PROTOCOL_GEMINI)
            return joinEndpoint(url, "/v1beta/models");
        if (host2 == "api.deepseek.com" || endsWith(host2, ".api.deepseek.com"))
            return joinEndpoint(url, "/models");
        return joinEndpoint(url, "/v1/models");
    }
    return joinEndpoint(url, "/models");
}

// Accept the common list shapes: OpenAI-style {"data":[{"id":...}]},
// Anthropic's data array, and Gemini's {"models":[{"name":"models/..."}]}.
// Some compatible gateways also return a bare array or include both fields.
static void appendDiscoveredModel(std::vector<std::string>& models, const std::string& value,
                                  bool stripModelsPrefix) {
    std::string item = agentConfigTrim(value);
    if (stripModelsPrefix && item.compare(0, 7, "models/") == 0) item = item.substr(7);
    if (item.empty() || item.size() > 256 ||
        models.size() >= 256 ||
        std::find(models.begin(), models.end(), item) != models.end()) return;
    for (size_t i = 0; i < item.size(); ++i) {
        unsigned char c = (unsigned char)item[i];
        if (c < 0x20 || c == 0x7f) return;
    }
    models.push_back(item);
}

static bool parseModelsResponse(const std::string& response,
                                std::vector<std::string>& models) {
    models.clear();
    std::vector<std::string> items = jsonArrayValues(rawProperty(response, "data"));
    for (size_t i = 0; i < items.size(); ++i) {
        std::string id = stringProperty(items[i], "id");
        if (id.empty()) id = stringProperty(items[i], "name");
        appendDiscoveredModel(models, id, false);
    }
    items = jsonArrayValues(rawProperty(response, "models"));
    for (size_t i = 0; i < items.size(); ++i) {
        std::string name = stringProperty(items[i], "name");
        if (name.empty()) name = stringProperty(items[i], "id");
        appendDiscoveredModel(models, name, true);
    }
    if (models.empty()) {
        size_t start = 0;
        skipSpace(response, start);
        if (start < response.size() && response[start] == '[') {
            items = jsonArrayValues(response.substr(start));
            for (size_t i = 0; i < items.size(); ++i) {
                std::string id = stringProperty(items[i], "id");
                if (id.empty()) id = stringProperty(items[i], "name");
                appendDiscoveredModel(models, id, false);
            }
        }
    }
    return !models.empty();
}
