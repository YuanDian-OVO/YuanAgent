// Offline contract tests for the native protocol adapters. No network calls.
#ifdef AGENT_POLICY_TESTS
static bool protocolJsonComplete(const std::string& body) {
    size_t pos = 0;
    skipSpace(body, pos);
    if (!skipJsonValue(body, pos)) return false;
    skipSpace(body, pos);
    return pos == body.size();
}

static void runProtocolTests() {
    std::printf("\nProtocol adapter tests\n");
    policyCheck(normalizeApiProtocolName(" Claude Messages ") == PROTOCOL_ANTHROPIC &&
                    normalizeApiProtocolName("openai-responses") == PROTOCOL_RESPONSES &&
                    normalizeApiProtocolName("google-gemini") == PROTOCOL_GEMINI,
                "protocol aliases normalize");
    policyCheck(normalizeApiEndpointForProtocol("http://127.0.0.1:18765", PROTOCOL_OPENAI) ==
                    "http://127.0.0.1:18765/v1/chat/completions" &&
                    normalizeApiEndpointForProtocol("http://127.0.0.1:18765/", PROTOCOL_OPENAI) ==
                        "http://127.0.0.1:18765/v1/chat/completions",
                "bare localhost and custom gateway bases normalize for Chat Completions");
    policyCheck(resolveApiProtocol(PROTOCOL_AUTO,
                                   "https://gateway.example/v1/chat/completions") == PROTOCOL_OPENAI &&
                    resolveApiProtocol(PROTOCOL_AUTO, "https://gateway.example/v1/responses") == PROTOCOL_RESPONSES &&
                    resolveApiProtocol(PROTOCOL_AUTO, "https://api.anthropic.com") == PROTOCOL_ANTHROPIC &&
                    resolveApiProtocol(PROTOCOL_AUTO,
                                       "https://generativelanguage.googleapis.com") == PROTOCOL_GEMINI,
                "auto detection covers all four wire protocols");
    policyCheck(protocolRequestUrl(PROTOCOL_ANTHROPIC, "https://api.anthropic.com", "claude-test") ==
                    "https://api.anthropic.com/v1/messages" &&
                    protocolRequestUrl(PROTOCOL_RESPONSES, "https://api.openai.com/v1", "gpt-test") ==
                        "https://api.openai.com/v1/responses" &&
                    protocolRequestUrl(PROTOCOL_GEMINI, "https://generativelanguage.googleapis.com",
                                       "gemini-test") ==
                        "https://generativelanguage.googleapis.com/v1beta/models/gemini-test:generateContent" &&
                    protocolRequestUrl(PROTOCOL_OPENAI, "https://gateway.example/custom/chat", "m") ==
                        "https://gateway.example/custom/chat",
                "endpoint builders preserve custom Chat paths and populate native paths");
    policyCheck(adaptApiEndpointForProtocolSwitch(
                    "https://gateway.example/v1/chat/completions", PROTOCOL_ANTHROPIC) ==
                    "https://gateway.example/v1/messages" &&
                    adaptApiEndpointForProtocolSwitch(
                        "https://gateway.example/v1/messages", PROTOCOL_RESPONSES) ==
                        "https://gateway.example/v1/responses" &&
                    adaptApiEndpointForProtocolSwitch(
                        "https://gateway.example/v1/responses", PROTOCOL_OPENAI) ==
                        "https://gateway.example/v1/chat/completions" &&
                    adaptApiEndpointForProtocolSwitch(
                        "https://gateway.example/my-route", PROTOCOL_ANTHROPIC) ==
                        "https://gateway.example/my-route",
                "switching protocols rewrites known endpoints without touching custom paths");
    std::string anthropicHeaders = protocolExtraHeaders(PROTOCOL_ANTHROPIC, "test-token");
    std::string geminiHeaders = protocolExtraHeaders(PROTOCOL_GEMINI, "test-token");
    policyCheck(hasText(anthropicHeaders, "x-api-key: test-token\r\n") &&
                    hasText(anthropicHeaders, "anthropic-version: 2023-06-01\r\n") &&
                    hasText(geminiHeaders, "x-goog-api-key: test-token\r\n") &&
                    protocolExtraHeaders(PROTOCOL_RESPONSES, "test-token").empty(),
                "native authentication headers are emitted for the right protocols");

    ToolCall call;
    call.id = "call_1";
    call.name = "read_file";
    call.arguments = "{\"path\":\"seed.txt\"}";
    std::vector<ToolCall> calls(1, call);
    Message systemMessage;
    systemMessage.role = "system";
    systemMessage.content = "Follow the workspace policy.";
    Message userMessage;
    userMessage.role = "user";
    userMessage.content = "Read seed.txt";
    std::vector<Message> canonical;
    canonical.push_back(systemMessage);
    canonical.push_back(userMessage);
    canonical.push_back(Message{"assistant", "", assistantToolMessage(calls, "", "thinking")});
    canonical.push_back(Message{"tool", "file body",
        "{\"role\":\"tool\",\"tool_call_id\":\"call_1\",\"content\":\"file body\"}"});

    std::string anthropicBody = makeAnthropicRequest("claude-test", canonical, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(anthropicBody) &&
                    hasText(anthropicBody, "\"system\":\"Follow the workspace policy.\"") &&
                    hasText(anthropicBody, "\"type\":\"tool_use\"") &&
                    hasText(anthropicBody, "\"input_schema\":") &&
                    hasText(anthropicBody, "\"type\":\"tool_result\"") &&
                    hasText(anthropicBody, "\"tool_use_id\":\"call_1\"") &&
                    !hasText(anthropicBody, "\"role\":\"system\""),
                "Anthropic request emits system, JSON-schema tools, tool_use and tool_result");
    std::string anthropicResponse =
        "{\"id\":\"msg_test\",\"type\":\"message\",\"role\":\"assistant\",\"content\":["
        "{\"type\":\"thinking\",\"thinking\":\"plan\",\"signature\":\"sig-abc\"},"
        "{\"type\":\"text\",\"text\":\"Checking file\"},"
        "{\"type\":\"tool_use\",\"id\":\"toolu_1\",\"name\":\"read_file\",\"input\":{\"path\":\"seed.txt\"}}]}";
    Completion anthropicResult;
    bool anthropicParsed = parseProtocolCompletion(PROTOCOL_ANTHROPIC, anthropicResponse, anthropicResult);
    policyCheck(anthropicParsed && anthropicResult.content == "Checking file" &&
                    anthropicResult.reasoning == "plan" && anthropicResult.calls.size() == 1 &&
                    anthropicResult.calls[0].id == "toolu_1" &&
                    anthropicResult.calls[0].arguments == "{\"path\":\"seed.txt\"}",
                "Anthropic response parses thinking, text and tool input");
    std::vector<Message> anthropicFollowup = canonical;
    anthropicFollowup[2].raw = assistantToolMessage(anthropicResult.calls, anthropicResult.content,
                                                     anthropicResult.reasoning,
                                                     anthropicResult.providerData);
    anthropicFollowup[3].raw = "{\"role\":\"tool\",\"tool_call_id\":\"toolu_1\",\"content\":\"file body\"}";
    std::string anthropicNext =
        makeAnthropicRequest("claude-test", anthropicFollowup, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(anthropicNext) &&
                    hasText(anthropicNext, "\"signature\":\"sig-abc\"") &&
                    hasText(anthropicNext, "\"id\":\"toolu_1\"") &&
                    hasText(anthropicNext, "\"tool_use_id\":\"toolu_1\""),
                "Anthropic native blocks, including thinking signature, survive a tool loop");

    std::string responsesBody = makeResponsesRequest("gpt-test", canonical, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(responsesBody) &&
                    hasText(responsesBody, "\"instructions\":\"Follow the workspace policy.\"") &&
                    hasText(responsesBody, "\"type\":\"function_call\"") &&
                    hasText(responsesBody, "\"call_id\":\"call_1\"") &&
                    hasText(responsesBody, "\"type\":\"function_call_output\"") &&
                    hasText(responsesBody, "\"output\":\"file body\""),
                "Responses request emits instructions, function_call and function_call_output");
    std::string responsesResponse =
        "{\"id\":\"resp_test\",\"output\":["
        "{\"type\":\"reasoning\",\"id\":\"rs_1\",\"encrypted_content\":\"opaque==\","
        "\"summary\":[{\"type\":\"summary_text\",\"text\":\"plan\"}]},"
        "{\"type\":\"function_call\",\"id\":\"fc_1\",\"call_id\":\"call_resp_1\","
        "\"name\":\"read_file\",\"arguments\":\"{\\\"path\\\":\\\"seed.txt\\\"}\",\"status\":\"completed\"},"
        "{\"type\":\"message\",\"id\":\"msg_1\",\"role\":\"assistant\","
        "\"content\":[{\"type\":\"output_text\",\"text\":\"working\"}]}]}";
    Completion responsesResult;
    bool responsesParsed = parseProtocolCompletion(PROTOCOL_RESPONSES, responsesResponse, responsesResult);
    policyCheck(responsesParsed && responsesResult.content == "working" &&
                    responsesResult.reasoning == "plan" && responsesResult.calls.size() == 1 &&
                    responsesResult.calls[0].id == "call_resp_1" &&
                    responsesResult.calls[0].arguments == "{\"path\":\"seed.txt\"}",
                "Responses output parses reasoning, text and function call");
    std::vector<Message> responsesFollowup = canonical;
    responsesFollowup[2].raw = assistantToolMessage(responsesResult.calls, responsesResult.content,
                                                    responsesResult.reasoning,
                                                    responsesResult.providerData);
    responsesFollowup[3].raw = "{\"role\":\"tool\",\"tool_call_id\":\"call_resp_1\",\"content\":\"file body\"}";
    std::string responsesNext =
        makeResponsesRequest("gpt-test", responsesFollowup, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(responsesNext) &&
                    hasText(responsesNext, "\"encrypted_content\":\"opaque==\"") &&
                    hasText(responsesNext, "\"id\":\"fc_1\"") &&
                    hasText(responsesNext, "\"call_id\":\"call_resp_1\"") &&
                    hasText(responsesNext, "\"type\":\"function_call_output\""),
                "Responses opaque reasoning and call items are replayed verbatim");

    std::string geminiBody = makeGeminiRequest("gemini-test", canonical, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(geminiBody) &&
                    hasText(geminiBody, "\"systemInstruction\"") &&
                    hasText(geminiBody, "\"functionDeclarations\"") &&
                    hasText(geminiBody, "\"functionCall\"") &&
                    hasText(geminiBody, "\"functionResponse\"") &&
                    hasText(geminiBody, "\"name\":\"read_file\"") &&
                    !hasText(geminiBody, "additionalProperties"),
                "Gemini request emits system instruction, sanitized schemas and function turns");
    std::string geminiResponse =
        "{\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":["
        "{\"text\":\"plan\",\"thought\":true,\"thoughtSignature\":\"sig-thought\"},"
        "{\"text\":\"Checking file\"},"
        "{\"functionCall\":{\"name\":\"read_file\",\"args\":{\"path\":\"seed.txt\"}},"
        "\"thoughtSignature\":\"sig-call\"}]},\"finishReason\":\"STOP\"}]}";
    Completion geminiResult;
    bool geminiParsed = parseProtocolCompletion(PROTOCOL_GEMINI, geminiResponse, geminiResult);
    Completion geminiBad;
    policyCheck(geminiParsed && geminiResult.content == "Checking file" &&
                    geminiResult.reasoning == "plan" && geminiResult.calls.size() == 1 &&
                    geminiResult.calls[0].name == "read_file" &&
                    geminiResult.calls[0].arguments == "{\"path\":\"seed.txt\"}" &&
                    !geminiResult.calls[0].id.empty() &&
                    !parseProtocolCompletion(PROTOCOL_GEMINI, "{\"candidates\":[]}", geminiBad),
                "Gemini response parses thought/text/functionCall and rejects empty candidates");
    std::vector<Message> geminiFollowup = canonical;
    geminiFollowup[2].raw = assistantToolMessage(geminiResult.calls, geminiResult.content,
                                                geminiResult.reasoning,
                                                geminiResult.providerData);
    geminiFollowup[3].raw = "{\"role\":\"tool\",\"tool_call_id\":\"" +
        geminiResult.calls[0].id + "\",\"content\":\"file body\"}";
    std::string geminiNext = makeGeminiRequest("gemini-test", geminiFollowup, PERM_READ_ONLY);
    policyCheck(protocolJsonComplete(geminiNext) &&
                    hasText(geminiNext, "\"thoughtSignature\":\"sig-thought\"") &&
                    hasText(geminiNext, "\"thoughtSignature\":\"sig-call\"") &&
                    hasText(geminiNext, "\"functionResponse\"") &&
                    hasText(geminiNext, "\"name\":\"read_file\"") &&
                    hasText(geminiNext, "\"result\":\"file body\""),
                "Gemini native parts and thought signatures survive a tool loop");

    std::string deepSeekBody = makeRequest("deepseek-flash", canonical, PERM_READ_ONLY, true);
    std::string genericBody = makeRequest("other-model", canonical, PERM_READ_ONLY, false);
    policyCheck(hasText(deepSeekBody, "\"reasoning_content\":\"thinking\"") &&
                    hasText(deepSeekBody, "\"tool_calls\"") &&
                    !hasText(genericBody, "reasoning_content") &&
                    hasText(genericBody, "\"tool_calls\""),
                "DeepSeek keeps reasoning_content while generic Chat sanitizes it");

    policyCheck(protocolModelsUrl(PROTOCOL_OPENAI,
                                  "https://api.openai.com/v1/chat/completions") ==
                    "https://api.openai.com/v1/models" &&
                    protocolModelsUrl(PROTOCOL_RESPONSES, "https://api.openai.com/v1") ==
                        "https://api.openai.com/v1/models" &&
                    protocolModelsUrl(PROTOCOL_ANTHROPIC, "https://api.anthropic.com/v1/messages") ==
                        "https://api.anthropic.com/v1/models" &&
                    protocolModelsUrl(PROTOCOL_OPENAI, "https://api.deepseek.com") ==
                        "https://api.deepseek.com/models" &&
                    protocolModelsUrl(PROTOCOL_GEMINI, "https://generativelanguage.googleapis.com") ==
                        "https://generativelanguage.googleapis.com/v1beta/models" &&
                    protocolModelsUrl(PROTOCOL_GEMINI,
                                      "https://generativelanguage.googleapis.com/v1beta/models/"
                                      "gemini-test:generateContent") ==
                        "https://generativelanguage.googleapis.com/v1beta/models" &&
                    protocolModelsUrl(PROTOCOL_OPENAI,
                                      "http://127.0.0.1:18765/custom/v1/chat/completions") ==
                        "http://127.0.0.1:18765/custom/v1/models" &&
                    protocolModelsUrl(PROTOCOL_OPENAI, "http://127.0.0.1:18765") ==
                        "http://127.0.0.1:18765/v1/models" &&
                    protocolModelsUrl(PROTOCOL_OPENAI,
                                      "https://gateway.example/api/v1/models") ==
                        "https://gateway.example/api/v1/models",
                "model discovery derives provider endpoints without losing custom base paths");

    std::vector<std::string> discovered;
    policyCheck(parseModelsResponse(
                    "{\"object\":\"list\",\"data\":[{\"id\":\"deepseek-chat\"},"
                    "{\"id\":\"deepseek-reasoner\"},{\"id\":\"deepseek-chat\"}]}",
                    discovered) &&
                    discovered.size() == 2 && discovered[0] == "deepseek-chat" &&
                    discovered[1] == "deepseek-reasoner",
                "OpenAI-compatible model lists are parsed and deduplicated in order");
    policyCheck(parseModelsResponse(
                    "{\"data\":[{\"type\":\"model\",\"id\":\"claude-test\"}],"
                    "\"has_more\":false}",
                    discovered) &&
                    discovered.size() == 1 && discovered[0] == "claude-test",
                "Anthropic model lists are parsed");
    policyCheck(parseModelsResponse(
                    "{\"models\":[{\"name\":\"models/gemini-2.5-flash\","
                    "\"displayName\":\"Gemini 2.5 Flash\"},"
                    "{\"name\":\"models/gemini-2.5-pro\"},"
                    "{\"name\":\"models/gemini-2.5-flash\"}]}",
                    discovered) &&
                    discovered.size() == 2 && discovered[0] == "gemini-2.5-flash" &&
                    discovered[1] == "gemini-2.5-pro",
                "Gemini model lists strip the resource prefix and keep model IDs");
    policyCheck(parseModelsResponse(
                    "[{\"id\":\"local-a\"},{\"name\":\"local-b\"},{\"id\":\"local-a\"}]",
                    discovered) &&
                    discovered.size() == 2 && discovered[0] == "local-a" &&
                    discovered[1] == "local-b",
                "bare model arrays from small compatible gateways are parsed");
    policyCheck(!parseModelsResponse("{\"error\":{\"message\":\"not found\"}}", discovered) &&
                    discovered.empty() &&
                    !parseModelsResponse("{\"data\":[]}", discovered),
                "unsupported or empty model-list responses fail without stale entries");

    std::vector<std::string> modelShortcuts;
    for (int i = 0; i < 10; ++i)
        modelShortcuts.push_back("model-" + std::to_string(900 + i));
    modelShortcuts.push_back("model-900");
    agentNormalizeModels(modelShortcuts, "chosen-model");
    policyCheck(modelShortcuts.size() == AGENT_CONFIG_MAX_MODELS &&
                    modelShortcuts[0] == "chosen-model" &&
                    modelShortcuts[1] == "model-900" &&
                    modelShortcuts[7] == "model-906",
                "discovered shortcuts keep the chosen model and cap the saved menu at eight");
}
#endif
