// Offline contract tests for the native protocol adapters. No network calls.
#ifdef AGENT_POLICY_TESTS
static bool protocolJsonComplete(const std::string& body) {
    size_t pos = 0;
    skipSpace(body, pos);
    if (!skipJsonValue(body, pos)) return false;
    skipSpace(body, pos);
    return pos == body.size();
}

#include "session_tools_tests.inc"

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
    Completion responsesRawReasoning;
    const std::string responsesWithRawReasoning =
        "{\"status\":\"completed\",\"output\":["
        "{\"type\":\"reasoning\",\"id\":\"rs_raw\",\"content\":["
        "{\"type\":\"reasoning_text\",\"text\":\"raw thought\"}]},"
        "{\"type\":\"message\",\"role\":\"assistant\",\"content\":["
        "{\"type\":\"output_text\",\"text\":\"answer\"}]}]}";
    policyCheck(parseProtocolCompletion(PROTOCOL_RESPONSES, responsesWithRawReasoning,
                                        responsesRawReasoning) &&
                    responsesRawReasoning.reasoning == "raw thought" &&
                    responsesRawReasoning.content == "answer",
                "Responses parses reasoning_text content without requiring a summary");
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

    // Fed one byte at a time so CRLF, UTF-8 and JSON tokens all cross chunks.
    struct StreamFixture {
        static bool parse(const std::string& protocol, const std::string& raw,
                          Completion& out, AgentError& error, bool complete = true) {
            SseDecoder decoder;
            bool ok = true;
            for (size_t i = 0; i < raw.size() && ok; ++i) ok = decoder.feed(raw.data() + i, 1);
            if (ok && complete) ok = decoder.finish();
            std::vector<SseEvent> events;
            decoder.takeEvents(events);
            if (!complete) return false;
            return parseProtocolStream(protocol, raw, events, ok, out, error);
        }
    };
    Completion streamResult;
    AgentError streamError;
    std::vector<ToolCall> parsedCalls;
    size_t apiStreamStart = 0, apiStreamEnd = 0;

    const std::string openAiStream =
        "data: {\"choices\":[{\"delta\":{\"role\":\"assistant\",\"reasoning_content\":\"想\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"reasoning\":\"法\",\"content\":\"你\"},\"finish_reason\":null}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"content\":\"好\"}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"call_a\",\"type\":\"function\","
            "\"function\":{\"name\":\"read_file\",\"arguments\":\"{\\\"pa\"}}]}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"function\":"
            "{\"arguments\":\"th\\\":\\\"a.txt\\\"}\"}}]}}]}\n\n"
        "data: {\"choices\":[{\"delta\":{},\"finish_reason\":\"tool_calls\"}]}\n\n"
        "data: [DONE]\n\n";
    policyCheck(StreamFixture::parse(PROTOCOL_OPENAI, openAiStream, streamResult, streamError) &&
                    streamResult.content == "你好" && streamResult.reasoning == "想法" &&
                    streamResult.calls.size() == 1 && streamResult.calls[0].id == "call_a" &&
                    streamResult.calls[0].name == "read_file" &&
                    streamResult.calls[0].arguments == "{\"path\":\"a.txt\"}",
                "OpenAI streaming reassembles UTF-8 text, reasoning and fragmented tool calls");
    ErrorCheck: (void)apiStreamEnd;
    policyCheck(!StreamFixture::parse(PROTOCOL_OPENAI, "data: {\"choices\":[{\"delta\":{\"content\":\"x\"}}]}\n",
                                      streamResult, streamError),
                "OpenAI streaming rejects a truncated event");
    policyCheck(!StreamFixture::parse(PROTOCOL_OPENAI,
                                      "data: {\"choices\":[{\"delta\":{\"content\":\"x\"},\"finish_reason\":\"content_filter\"}]}\n\n",
                                      streamResult, streamError) && streamError.kind == AGENT_ERROR_API_RESPONSE,
                "OpenAI streaming rejects filtered finish states");
    policyCheck(!StreamFixture::parse(PROTOCOL_OPENAI,
                                      "data: {\"error\":{\"message\":\"quota exceeded\"}}\n\n",
                                      streamResult, streamError) && streamError.kind == AGENT_ERROR_API_RESPONSE &&
                    streamError.rawResponse.find("quota exceeded") != std::string::npos,
                "OpenAI SSE error object is preserved");
    const std::string openAiPartialError =
        "data: {\"choices\":[{\"delta\":{\"content\":\"partial answer\"}}]}\n\n"
        "event: error\n"
        "data: {\"error\":{\"message\":\"quota exceeded\"}}\n\n";
    policyCheck(!StreamFixture::parse(PROTOCOL_OPENAI, openAiPartialError,
                                      streamResult, streamError) &&
                    streamError.kind == AGENT_ERROR_API_RESPONSE &&
                    streamError.rawResponse == openAiPartialError,
                "API error reports the complete original stream, not only one SSE event");

    const std::string anthropicStream =
        "event: message_start\ndata: {\"type\":\"message_start\",\"message\":{\"role\":\"assistant\",\"content\":[]}}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":0,\"content_block\":{\"type\":\"thinking\",\"thinking\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"step\"}}\n\n"
        "event: ping\ndata: {\"type\":\"ping\"}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":1,\"content_block\":{\"type\":\"text\",\"text\":\"\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"答\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":1,\"delta\":{\"type\":\"text_delta\",\"text\":\"案\"}}\n\n"
        "event: content_block_start\ndata: {\"type\":\"content_block_start\",\"index\":2,\"content_block\":{\"type\":\"tool_use\",\"id\":\"tu_1\",\"name\":\"read_file\",\"input\":{}}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"{\\\"path\\\":\"}}\n\n"
        "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":2,\"delta\":{\"type\":\"input_json_delta\",\"partial_json\":\"\\\"x.txt\\\"}\"}}\n\n"
        "event: content_block_stop\ndata: {\"type\":\"content_block_stop\",\"index\":2}\n\n"
        "event: message_delta\ndata: {\"type\":\"message_delta\",\"delta\":{\"stop_reason\":\"tool_use\"}}\n\n"
        "event: message_stop\ndata: {\"type\":\"message_stop\"}\n\n";
    policyCheck(StreamFixture::parse(PROTOCOL_ANTHROPIC, anthropicStream, streamResult, streamError) &&
                    streamResult.content == "答案" && streamResult.reasoning == "step" &&
                    streamResult.calls.size() == 1 && streamResult.calls[0].id == "tu_1" &&
                    streamResult.calls[0].name == "read_file" &&
                    streamResult.calls[0].arguments == "{\"path\":\"x.txt\"}",
                "Anthropic streaming reassembles thinking, text and tool JSON fragments");
    policyCheck(!StreamFixture::parse(PROTOCOL_ANTHROPIC,
                                      "event: error\ndata: {\"type\":\"error\",\"error\":{\"type\":\"overloaded_error\",\"message\":\"try later\"}}\n\n",
                                      streamResult, streamError) && streamError.kind == AGENT_ERROR_API_RESPONSE &&
                    streamError.rawResponse.find("overloaded_error") != std::string::npos,
                "Anthropic SSE error event is preserved");
    policyCheck(!StreamFixture::parse(PROTOCOL_ANTHROPIC,
                                      "event: content_block_delta\ndata: {\"type\":\"content_block_delta\",\"index\":0,\"delta\":{\"type\":\"text_delta\",\"text\":\"partial\"}}\n\n",
                                      streamResult, streamError),
                "Anthropic streaming requires a stop reason or message_stop");

    const std::string responsesStream =
        "event: response.output_item.added\ndata: {\"type\":\"response.output_item.added\",\"output_index\":0,\"item\":{\"type\":\"reasoning\",\"summary\":[]}}\n\n"
        "event: response.reasoning_summary_text.delta\ndata: {\"type\":\"response.reasoning_summary_text.delta\",\"output_index\":0,\"summary_index\":0,\"delta\":\"plan \"}\n\n"
        "event: response.reasoning_summary_text.delta\ndata: {\"type\":\"response.reasoning_summary_text.delta\",\"output_index\":0,\"summary_index\":0,\"delta\":\"detail\"}\n\n"
        "event: response.output_item.added\ndata: {\"type\":\"response.output_item.added\",\"output_index\":1,\"item\":{\"type\":\"message\",\"content\":[]}}\n\n"
        "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\"output_index\":1,\"content_index\":0,\"delta\":\"Hello \"}\n\n"
        "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\"output_index\":1,\"content_index\":0,\"delta\":\"world\"}\n\n"
        "event: response.output_item.added\ndata: {\"type\":\"response.output_item.added\",\"output_index\":2,\"item\":{\"type\":\"function_call\",\"id\":\"fc_1\",\"call_id\":\"call_1\",\"name\":\"read_file\",\"arguments\":\"\"}}\n\n"
        "event: response.function_call_arguments.delta\ndata: {\"type\":\"response.function_call_arguments.delta\",\"output_index\":2,\"delta\":\"{\\\"path\\\":\"}\n\n"
        "event: response.function_call_arguments.delta\ndata: {\"type\":\"response.function_call_arguments.delta\",\"output_index\":2,\"delta\":\"\\\"z.txt\\\"}\"}\n\n"
        "event: response.function_call_arguments.done\ndata: {\"type\":\"response.function_call_arguments.done\",\"output_index\":2,\"arguments\":\"{\\\"path\\\":\\\"z.txt\\\"}\"}\n\n"
        "event: response.output_item.done\ndata: {\"type\":\"response.output_item.done\",\"output_index\":2,\"item\":{\"type\":\"function_call\",\"id\":\"fc_1\",\"call_id\":\"call_1\",\"name\":\"read_file\",\"arguments\":\"{\\\"path\\\":\\\"z.txt\\\"}\"}}\n\n"
        "event: response.completed\ndata: {\"type\":\"response.completed\",\"response\":{\"output\":[]}}\n\n";
    policyCheck(StreamFixture::parse(PROTOCOL_RESPONSES, responsesStream, streamResult, streamError) &&
                    streamResult.content == "Hello world" && streamResult.reasoning == "plan detail" &&
                    streamResult.calls.size() == 1 && streamResult.calls[0].id == "call_1" &&
                    streamResult.calls[0].name == "read_file" &&
                    streamResult.calls[0].arguments == "{\"path\":\"z.txt\"}",
                "Responses streaming reassembles reasoning, text and function arguments");
    const std::string responsesRawReasoningStream =
        "event: response.output_item.added\ndata: {\"type\":\"response.output_item.added\",\"output_index\":0,\"item\":{\"type\":\"reasoning\",\"summary\":[]}}\n\n"
        "event: response.reasoning_text.delta\ndata: {\"type\":\"response.reasoning_text.delta\",\"output_index\":0,\"content_index\":0,\"delta\":\"raw \"}\n\n"
        "event: response.reasoning_text.delta\ndata: {\"type\":\"response.reasoning_text.delta\",\"output_index\":0,\"content_index\":0,\"delta\":\"thought\"}\n\n"
        "event: response.output_item.done\ndata: {\"type\":\"response.output_item.done\",\"output_index\":0,\"item\":{\"type\":\"reasoning\",\"content\":[{\"type\":\"reasoning_text\",\"text\":\"raw thought\"}]}}\n\n"
        "event: response.output_item.done\ndata: {\"type\":\"response.output_item.done\",\"output_index\":1,\"item\":{\"type\":\"message\",\"role\":\"assistant\",\"content\":[{\"type\":\"output_text\",\"text\":\"answer\"}]}}\n\n"
        "event: response.completed\ndata: {\"type\":\"response.completed\",\"response\":{\"status\":\"completed\",\"output\":[]}}\n\n";
    policyCheck(StreamFixture::parse(PROTOCOL_RESPONSES, responsesRawReasoningStream,
                                      streamResult, streamError) &&
                    streamResult.content == "answer" &&
                    streamResult.reasoning == "raw thought",
                "Responses streaming fallback preserves reasoning_text without a summary");
    std::string responsesNoFinal = responsesStream.substr(0, responsesStream.rfind("event: response.completed"));
    policyCheck(!StreamFixture::parse(PROTOCOL_RESPONSES, responsesNoFinal.substr(0, responsesNoFinal.rfind("\n\n") + 2),
                                      streamResult, streamError),
                "Responses streaming without response.completed is rejected");
    policyCheck(!StreamFixture::parse(PROTOCOL_RESPONSES,
                                      "event: response.failed\ndata: {\"type\":\"response.failed\",\"response\":{\"error\":{\"message\":\"server failed\"}}}\n\n",
                                      streamResult, streamError) && streamError.kind == AGENT_ERROR_API_RESPONSE &&
                    streamError.rawResponse.find("server failed") != std::string::npos,
                "Responses failed event is preserved");

    const std::string geminiStream =
        "data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"text\":\"想\",\"thought\":true},{\"text\":\"答\"}]}}]}\r\n\r\n"
        "data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"text\":\"案\"},{\"functionCall\":{\"name\":\"read_file\",\"args\":{\"path\":\"g.txt\"}}}]},\"finishReason\":\"STOP\"}]}\r\n\r\n";
    policyCheck(StreamFixture::parse(PROTOCOL_GEMINI, geminiStream, streamResult, streamError) &&
                    streamResult.content == "答案" && streamResult.reasoning == "想" &&
                    streamResult.calls.size() == 1 && streamResult.calls[0].name == "read_file" &&
                    streamResult.calls[0].arguments == "{\"path\":\"g.txt\"}",
                "Gemini streaming reassembles thought, answer and functionCall parts");
    policyCheck(!StreamFixture::parse(PROTOCOL_GEMINI,
                                      "data: {\"candidates\":[{\"content\":{\"role\":\"model\",\"parts\":[{\"text\":\"partial\"}]}}]}\n\n",
                                      streamResult, streamError),
                "Gemini streaming without finishReason is rejected");
    policyCheck(!StreamFixture::parse(PROTOCOL_GEMINI,
                                      "data: {\"error\":{\"code\":429,\"message\":\"quota exceeded\"}}\n\n",
                                      streamResult, streamError) && streamError.kind == AGENT_ERROR_API_RESPONSE,
                "Gemini SSE error object is rejected");
    policyCheck(StreamFixture::parse(PROTOCOL_GEMINI,
                                     "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"plain JSON\"}]}}]}",
                                     streamResult, streamError) && streamResult.content == "plain JSON",
                "plain JSON fallback still parses when a gateway ignores streaming");

    // Live previews consume only complete SSE events and project decoded text;
    // they never become the source of truth for the committed response.
    SseEvent previewEvent;
    AgentStreamPreview preview;
    previewEvent.data = "{\"choices\":[{\"delta\":{\"reasoning_content\":\"先检查\",\"content\":\"\"}}]}";
    policyCheck(agentPreviewApplySseEvent(PROTOCOL_OPENAI, previewEvent, preview) &&
                    preview.reasoning == "先检查" && preview.content.empty(),
                "OpenAI preview exposes reasoning before answer text arrives");
    previewEvent.data = "{\"choices\":[{\"delta\":{\"content\":\"\\u7b54\\u6848\"}}]}";
    policyCheck(agentPreviewApplySseEvent(PROTOCOL_OPENAI, previewEvent, preview) &&
                    preview.reasoning == "先检查" && preview.content == "答案",
                "OpenAI preview appends decoded answer text incrementally");
    previewEvent.data = "{\"choices\":[{\"delta\":{\"reasoning_content\":\"想\"}}]";
    const AgentStreamPreview beforeBadEvent = preview;
    policyCheck(!agentPreviewApplySseEvent(PROTOCOL_OPENAI, previewEvent, preview) &&
                    preview.content == beforeBadEvent.content &&
                    preview.reasoning == beforeBadEvent.reasoning,
                "Preview ignores incomplete JSON instead of leaking half a token");
    previewEvent.data = "[DONE]";
    policyCheck(!agentPreviewApplySseEvent(PROTOCOL_OPENAI, previewEvent, preview),
                "SSE sentinel is not projected as text");

    preview = AgentStreamPreview();
    previewEvent.data = "{\"type\":\"content_block_delta\",\"delta\":{\"type\":\"thinking_delta\",\"thinking\":\"推理\"}}";
    agentPreviewApplySseEvent(PROTOCOL_ANTHROPIC, previewEvent, preview);
    previewEvent.data = "{\"type\":\"content_block_delta\",\"delta\":{\"type\":\"text_delta\",\"text\":\"完成\"}}";
    policyCheck(agentPreviewApplySseEvent(PROTOCOL_ANTHROPIC, previewEvent, preview) &&
                    preview.reasoning == "推理" && preview.content == "完成",
                "Anthropic preview separates thinking deltas from answer deltas");
    preview = AgentStreamPreview();
    previewEvent.data = "{\"type\":\"response.reasoning_summary_text.delta\",\"delta\":\"计划\"}";
    agentPreviewApplySseEvent(PROTOCOL_RESPONSES, previewEvent, preview);
    previewEvent.data = "{\"type\":\"response.output_text.delta\",\"delta\":\"结果\"}";
    policyCheck(agentPreviewApplySseEvent(PROTOCOL_RESPONSES, previewEvent, preview) &&
                    preview.reasoning == "计划" && preview.content == "结果",
                "Responses preview projects reasoning-summary and output-text deltas");
    preview = AgentStreamPreview();
    previewEvent.data = "{\"candidates\":[{\"content\":{\"parts\":[{\"text\":\"思考\",\"thought\":true},{\"text\":\"正文\"}]}}]}";
    policyCheck(agentPreviewApplySseEvent(PROTOCOL_GEMINI, previewEvent, preview) &&
                    preview.reasoning == "思考" && preview.content == "正文",
                "Gemini preview projects thought parts separately from visible text");

    preview = AgentStreamPreview();
    const size_t previewCap = 512u * 1024u;
    agentPreviewAppend(preview.content, std::string(previewCap - 1, 'a'));
    agentPreviewAppend(preview.content, "\xe4\xbd\xa0\xe5\xa5\xbd");
    agentPreviewAppend(preview.content, "tail");
    policyCheck(preview.content.size() == previewCap &&
                    isValidUtf8(preview.content),
                "Preview byte cap never emits a torn UTF-8 sequence");

    // A successful streaming response used to be assigned to error.rawResponse
    // and then erased by error.clear(). Classification must not erase the body
    // even when the output and error storage alias.
    AgentError aliasedStreamError;
    aliasedStreamError.kind = AGENT_ERROR_API_RESPONSE;
    aliasedStreamError.rawResponse = "stale error";
    HttpResult streamedOk;
    streamedOk.status = 200;
    streamedOk.body = "event: response.output_text.delta\ndata: {\"type\":\"response.output_text.delta\",\"delta\":\"OK\"}\n\n";
    bool retained = finishHttpPostStream(streamedOk, aliasedStreamError.rawResponse,
                                         aliasedStreamError);
    policyCheck(retained && aliasedStreamError.empty() &&
                    aliasedStreamError.rawResponse == streamedOk.body,
                "Successful HTTP classification preserves an aliased raw stream");
    HttpResult streamedFailure;
    streamedFailure.status = 429;
    streamedFailure.body = "{\"error\":{\"message\":\"rate limited\"}}";
    retained = finishHttpPostStream(streamedFailure, aliasedStreamError.rawResponse,
                                    aliasedStreamError);
    policyCheck(!retained && aliasedStreamError.kind == AGENT_ERROR_HTTP_STATUS &&
                    aliasedStreamError.rawResponse == streamedFailure.body,
                "Failed HTTP classification preserves the complete raw error body");
    aliasedStreamError.rawResponse = "event: response.incomplete\ndata: {\"type\":\"response.incomplete\"}\n\n";
    const std::string invalidStream = aliasedStreamError.rawResponse;
    classifyResponseFailure(aliasedStreamError.rawResponse, false, aliasedStreamError);
    policyCheck(aliasedStreamError.kind == AGENT_ERROR_INVALID_RESPONSE &&
                    aliasedStreamError.rawResponse == invalidStream,
                "Protocol failure classification preserves an aliased raw stream");
    policyCheck(agentLiveToolDraftFromEvent(PROTOCOL_RESPONSES,
                    "{\"type\":\"response.output_item.added\",\"item\":{\"type\":\"function_call\",\"name\":\"read_file\"}}") == "read_file",
                "Live progress announces Responses API tool call before arguments finish");
    policyCheck(agentLiveToolDraftFromEvent(PROTOCOL_ANTHROPIC,
                    "{\"type\":\"content_block_start\",\"content_block\":{\"type\":\"tool_use\",\"name\":\"write_file\"}}") == "write_file",
                "Live progress announces Anthropic tool call before arguments finish");
    policyCheck(agentLiveToolDraftFromEvent(PROTOCOL_OPENAI,
                    "{\"choices\":[{\"delta\":{\"tool_calls\":[{\"function\":{\"name\":\"list_directory\"}}]}}]}") == "list_directory",
                "Live progress announces OpenAI tool call before arguments finish");
    policyCheck(agentLiveToolDraftFromEvent(PROTOCOL_GEMINI,
                    "{\"candidates\":[{\"content\":{\"parts\":[{\"functionCall\":{\"name\":\"search_files\"}}]}}]}") == "search_files",
                "Live progress announces Gemini tool call before arguments finish");
    policyCheck(agentLiveToolDraftFromEvent(PROTOCOL_RESPONSES,
                    "{\"type\":\"response.output_text.delta\",\"delta\":\"hi\"}").empty() &&
                    agentLiveUtf8Chars("OK\xe4\xbd\xa0\xe5\xa5\xbd") == 4,
                "Live progress ignores text deltas and counts UTF-8 characters");
    {
        std::vector<Message> shortHistory;
        shortHistory.push_back(Message{"system", "be helpful", "", ""});
        shortHistory.push_back(Message{"user", "hi", "", ""});
        shortHistory.push_back(Message{"assistant", "hello", "", ""});
        AgentContextResult small = agentPrepareContext(shortHistory, 4096);
        policyCheck(!small.compressed && small.omittedCount == 0 &&
                        small.messages.size() == shortHistory.size(),
                    "Short conversation context is not compressed");

        std::vector<Message> longHistory;
        longHistory.push_back(Message{"system", "be helpful", "", ""});
        const std::string filler(512, 'x');
        for (int i = 0; i < 30; ++i) {
            longHistory.push_back(Message{"user", "turn " + std::to_string(i) + " " + filler, "", ""});
            longHistory.push_back(Message{"assistant", "answer " + std::to_string(i) + " " + filler, "", ""});
        }
        longHistory.push_back(Message{"assistant", "",
            "{\"role\":\"assistant\",\"tool_calls\":[{\"id\":\"call_1\",\"type\":\"function\","
            "\"function\":{\"name\":\"read_file\",\"arguments\":\"{}\"}}]}", ""});
        longHistory.push_back(Message{"tool", "file contents",
            "{\"role\":\"tool\",\"tool_call_id\":\"call_1\",\"content\":\"file contents\"}", ""});
        longHistory.push_back(Message{"user", "latest question", "", ""});
        AgentContextResult compact = agentPrepareContext(longHistory, 8192);
        size_t keptBytes = 0;
        for (size_t i = 0; i < compact.messages.size(); ++i)
            keptBytes += agentContextMessageBytes(compact.messages[i]);
        policyCheck(compact.compressed && compact.omittedCount > 0 &&
                        compact.messages.front().content == "be helpful" &&
                        compact.messages.back().content == "latest question" &&
                        keptBytes <= 8192 + AGENT_CONTEXT_DIGEST_MAX_BYTES,
                    "Long conversation context is bounded while preserving system and latest turn");
        bool digestFound = false, toolPairFound = false;
        for (size_t i = 0; i < compact.messages.size(); ++i) {
            const Message& m = compact.messages[i];
            if (m.role == "system" && m.content.find("上下文压缩") != std::string::npos &&
                m.content.size() <= AGENT_CONTEXT_DIGEST_MAX_BYTES)
                digestFound = true;
            if (m.role == "tool" && m.raw.find("call_1") != std::string::npos) {
                toolPairFound = i > 0 && compact.messages[i - 1].role == "assistant" &&
                    compact.messages[i - 1].raw.find("call_1") != std::string::npos;
            }
        }
        policyCheck(digestFound && toolPairFound,
                    "Context compression keeps a bounded history digest and intact tool call pairs");
    }
    {
        const std::wstring root = L"C:\\Work\\Project";
        policyCheck(uiFileRefRelative(root, L"C:\\work\\project\\src\\main.cpp") == L"src\\main.cpp" &&
                        uiFileRefRelative(root, L"C:\\Work\\Other\\a.txt").empty() &&
                        uiFileRefRelative(root, L"C:\\Work\\ProjectEvil\\a.txt").empty(),
                    "File reference relative path enforces workspace boundaries");
        std::wstring input = L"请分析 @src/ma 和普通路径";
        UiFileRefSpan span = uiFileRefFindAtCaret(input, 11);
        size_t caret = 0;
        std::wstring replaced = uiFileRefApply(input, span, L"src\\main.cpp", caret);
        policyCheck(span.active && span.query == L"src/ma" &&
                        replaced == L"请分析 @\"src\\main.cpp\" 和普通路径" &&
                        caret == replaced.find(L" 和普通路径"),
                    "File reference replaces the active @query with a distinct quoted token");
        std::vector<std::wstring> drops;
        drops.push_back(L"C:\\Work\\Project\\src\\main.cpp");
        drops.push_back(L"C:\\Work\\Other\\note.txt");
        std::wstring tokens = uiFileRefFromDrops(drops, root);
        policyCheck(tokens == L"@\"src\\main.cpp\" @\"C:\\Work\\Other\\note.txt\"",
                    "Dropped files use workspace-relative references and explicit outside paths");

        std::vector<wchar_t> modulePath(32768, L'\0');
        DWORD moduleLen = GetModuleFileNameW(NULL, &modulePath[0], 32768);
        std::wstring probeDir(modulePath.data(), moduleLen);
        size_t slash = probeDir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) probeDir.erase(slash);
        std::wstring probe = uiFileRefJoin(probeDir, L".file-ref-test-" +
            std::to_wstring((unsigned long)GetCurrentProcessId()) + L"-" +
            std::to_wstring((unsigned long)GetTickCount()));
        BOOL dirOk = CreateDirectoryW(probe.c_str(), NULL);
        std::wstring alpha = uiFileRefJoin(probe, L"alpha_report.txt");
        std::wstring beta = uiFileRefJoin(probe, L"beta_notes.md");
        FILE* f1 = _wfopen(alpha.c_str(), L"wb");
        FILE* f2 = _wfopen(beta.c_str(), L"wb");
        if (f1) fclose(f1);
        if (f2) fclose(f2);
        std::vector<UiFileRefItem> items = uiFileRefCandidates(probe, L"");
        bool foundAlpha = false, foundBeta = false;
        for (size_t i = 0; i < items.size(); ++i) {
            if (items[i].name == L"alpha_report.txt" && !items[i].isDir) foundAlpha = true;
            if (items[i].name == L"beta_notes.md" && !items[i].isDir) foundBeta = true;
        }
        policyCheck(dirOk && foundAlpha && foundBeta &&
                        uiFileRefCandidates(probe, L"beta").size() == 1,
                    "File reference autocomplete scans workspace files and filters by query");
        DeleteFileW(alpha.c_str());
        DeleteFileW(beta.c_str());
        RemoveDirectoryW(probe.c_str());
    }
    runSessionToolsTests();
    (void)apiStreamStart; (void)apiStreamEnd;
}
#endif
