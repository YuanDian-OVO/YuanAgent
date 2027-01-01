// Offline regression tests for the per-tool workspace/permission checks.
// This file is compiled only by test_policy.bat; it is not part of the GUI exe.
#ifdef AGENT_POLICY_TESTS
#include <cstdio>
#include <cstring>

static int gPolicyTestsRun = 0;
static int gPolicyTestsFailed = 0;

static void policyCheck(bool condition, const std::string& name) {
    ++gPolicyTestsRun;
    if (condition) {
        std::printf("  PASS  %s\n", name.c_str());
    } else {
        ++gPolicyTestsFailed;
        std::printf("  FAIL  %s\n", name.c_str());
    }
}

static bool hasText(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

static bool beginsWith(const std::string& text, const std::string& prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

static std::wstring testJoin(const std::wstring& a, const std::wstring& b) {
    if (a.empty() || a[a.size() - 1] == L'\\') return a + b;
    return a + L"\\" + b;
}

static bool testWriteRaw(const std::wstring& path, const std::string& content) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = content.empty() || WriteFile(file, content.data(), (DWORD)content.size(), &written, NULL);
    CloseHandle(file);
    return ok && written == content.size();
}

static bool testReadRaw(const std::wstring& path, std::string& result) {
    result.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    char buffer[8192];
    DWORD read = 0;
    while (ReadFile(file, buffer, sizeof(buffer), &read, NULL) && read > 0)
        result.append(buffer, read);
    CloseHandle(file);
    return true;
}

static bool testFileExists(const std::wstring& path) {
    DWORD attrs = GetFileAttributesW(path.c_str());
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string testPathArgs(const std::wstring& path) {
    return "{\"path\":\"" + jsonEscape(utf8FromWide(path)) + "\"}";
}

static std::string testPathContentArgs(const std::wstring& path, const std::string& content) {
    return "{\"path\":\"" + jsonEscape(utf8FromWide(path)) +
           "\",\"content\":\"" + jsonEscape(content) + "\"}";
}

static ToolCall testCall(const std::string& name, const std::string& arguments) {
    ToolCall call;
    call.id = "policy-test";
    call.name = name;
    call.arguments = arguments;
    return call;
}

static bool testToolDefines(const std::string& definitions, const std::string& name) {
    return hasText(definitions, "\"name\":\"" + name + "\"");
}

#include "protocol_tests.inc"
#include "file_history_tests.inc"

// Opt-in loopback integration check, run alongside the local mock server.
// The ordinary offline suite does not need a listening socket.
static void runModelFetchIntegrationChecks() {
    const char* endpoint = std::getenv("YUANAGENT_MODEL_FETCH_TEST_URL");
    if (!endpoint || !endpoint[0]) return;
    std::printf("[loopback model discovery]\n");
    std::vector<std::string> models;
    AgentError error;
    bool ok = fetchAvailableModels(PROTOCOL_OPENAI, endpoint, "key-alpha", models, error);
    if (!ok) std::printf("  discovery failure: kind=%d system=%lu http=%lu raw=%s\n",
                         (int)error.kind, (unsigned long)error.systemCode,
                         (unsigned long)error.httpStatus, error.rawResponse.c_str());
    policyCheck(ok && error.empty() && models.size() == 2 &&
                models[0] == "mock-alpha-1" && models[1] == "mock-alpha-2",
                "fetch uses the action endpoint's parent and returns that service's models");

    std::string base = endpoint;
    const std::string action = "/chat/completions";
    if (base.size() >= action.size() &&
        base.compare(base.size() - action.size(), action.size(), action) == 0)
        base.erase(base.size() - action.size());
    ok = fetchAvailableModels(PROTOCOL_OPENAI, base, "key-beta", models, error);
    policyCheck(ok && error.empty() && models.size() == 1 && models[0] == "mock-beta-1",
                "a second service uses its own key and returns its own model list");

    ok = fetchAvailableModels(PROTOCOL_OPENAI, endpoint, "key-rejected", models, error);
    policyCheck(!ok && error.kind == AGENT_ERROR_HTTP_STATUS && error.httpStatus == 401 &&
                hasText(error.rawResponse, "mock rejected credentials") && models.empty(),
                "an unauthorized response remains distinguishable from an empty model list");

    ok = fetchAvailableModels(PROTOCOL_OPENAI, endpoint, "key-empty", models, error);
    policyCheck(!ok && error.kind == AGENT_ERROR_INVALID_MODELS && error.httpStatus == 200,
                "an empty model list is reported as an unusable discovery response");

    ok = fetchAvailableModels(PROTOCOL_OPENAI, endpoint, "key-malformed", models, error);
    policyCheck(!ok && error.kind == AGENT_ERROR_INVALID_MODELS && error.httpStatus == 200,
                "malformed model JSON is rejected");

    ok = fetchAvailableModels(PROTOCOL_OPENAI, endpoint, "key-error", models, error);
    policyCheck(!ok && error.kind == AGENT_ERROR_API_RESPONSE && error.httpStatus == 200 &&
                hasText(error.rawResponse, "mock provider error"),
                "a provider error object in HTTP 200 is not mistaken for a model list");
}

int main(int argc, char** argv) {
    if (argc == 3 && std::strcmp(argv[1], "--helper-marker") == 0) {
        HANDLE marker = CreateFileA(argv[2], GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, NULL);
        if (marker == INVALID_HANDLE_VALUE) return 3;
        const char text[] = "launched by YuanAgent test";
        DWORD written = 0;
        BOOL ok = WriteFile(marker, text, sizeof(text) - 1, &written, NULL);
        CloseHandle(marker);
        return ok && written == sizeof(text) - 1 ? 0 : 4;
    }
    std::printf("YuanAgent policy regression tests\n");
    const std::string deniedPrefix = "Permission denied";

    std::vector<wchar_t> moduleBuffer(32768, L'\0');
    DWORD moduleLength = GetModuleFileNameW(NULL, &moduleBuffer[0], 32768);
    policyCheck(moduleLength > 0 && moduleLength < 32768, "locate the directory containing this test executable");
    if (moduleLength == 0 || moduleLength >= 32768) return 2;
    std::wstring root(&moduleBuffer[0], moduleLength);
    size_t lastSlash = root.find_last_of(L"\\/");
    if (lastSlash != std::wstring::npos) root.erase(lastSlash);
    root = testJoin(root, L".policy-test-" +
                    toWide(std::to_string((unsigned long)GetCurrentProcessId())) + L"-" +
                    toWide(std::to_string((unsigned long)GetTickCount())));
    const std::wstring workspace = testJoin(root, L"work space");
    const std::wstring outside = testJoin(root, L"outside");
    const std::wstring sibling = testJoin(root, L"work space2");
    const std::wstring seed = testJoin(workspace, L"seed.txt");
    const std::wstring outsideFile = testJoin(outside, L"outside.txt");
    const std::wstring siblingFile = testJoin(sibling, L"sibling.txt");
    const std::wstring link = testJoin(workspace, L"escape");

    policyCheck(CreateDirectoryW(root.c_str(), NULL) != 0, "create temporary test root");
    policyCheck(CreateDirectoryW(workspace.c_str(), NULL) != 0, "create workspace with a space in its path");
    policyCheck(CreateDirectoryW(outside.c_str(), NULL) != 0, "create outside directory");
    policyCheck(CreateDirectoryW(sibling.c_str(), NULL) != 0, "create prefix-sharing sibling directory");
    policyCheck(testWriteRaw(seed, "hello workspace"), "seed workspace file");
    policyCheck(testWriteRaw(outsideFile, "outside secret"), "seed outside file");
    policyCheck(testWriteRaw(siblingFile, "sibling secret"), "seed sibling file");

    AgentPolicy readOnly;
    readOnly.workspace = workspace;
    readOnly.permission = PERM_READ_ONLY;
    AgentPolicy workspaceWrite;
    workspaceWrite.workspace = workspace;
    workspaceWrite.permission = PERM_WORKSPACE_WRITE;
    AgentPolicy full;
    full.workspace = workspace;
    full.permission = PERM_FULL_ACCESS;

    const std::string canonical = utf8FromWide(workspace);
    const std::string absOutside = utf8FromWide(outsideFile);
    const std::string commonDenied = "Permission denied or invalid path: ";

    std::printf("[tool definitions]\n");
    const std::string roTools = toolDefinitions(PERM_READ_ONLY);
    const std::string wwTools = toolDefinitions(PERM_WORKSPACE_WRITE);
    const std::string fullTools = toolDefinitions(PERM_FULL_ACCESS);
    policyCheck(testToolDefines(roTools, "read_file") &&
                testToolDefines(roTools, "list_directory") &&
                testToolDefines(roTools, "search_files"), "read-only advertises read tools");
    policyCheck(!testToolDefines(roTools, "write_file") && !testToolDefines(roTools, "run_command"),
                "read-only does not advertise write_file or run_command");
    policyCheck(testToolDefines(wwTools, "write_file") && !testToolDefines(wwTools, "run_command"),
                "workspace-write advertises write_file but not run_command");
    policyCheck(testToolDefines(fullTools, "write_file") && testToolDefines(fullTools, "run_command"),
                "danger-full-access advertises write_file and run_command");
    policyCheck(hasText(buildSessionSystemPrompt(workspace, PERM_READ_ONLY), canonical),
                "system prompt names the selected workspace");
    policyCheck(hasText(buildSessionSystemPrompt(workspace, PERM_READ_ONLY), "read-only") &&
                hasText(buildSessionSystemPrompt(workspace, PERM_FULL_ACCESS), "danger-full-access"),
                "system prompt carries the selected permission mode");

    std::printf("[read-only]\n");
    std::string result = executeTool(testCall("read_file", testPathArgs(L"seed.txt")), readOnly);
    policyCheck(result == "hello workspace", "relative workspace read succeeds");
    result = executeTool(testCall("read_file", testPathArgs(workspace)), readOnly);
    policyCheck(beginsWith(result, "Permission denied") || beginsWith(result, "Error: cannot open"),
                "workspace directory cannot be read as a text file");
    result = executeTool(testCall("read_file", testPathArgs(outsideFile)), readOnly);
    policyCheck(beginsWith(result, deniedPrefix) && !hasText(result, "outside secret"),
                "absolute path outside workspace is denied");
    result = executeTool(testCall("read_file", testPathArgs(L"..\\outside\\outside.txt")), readOnly);
    policyCheck(beginsWith(result, deniedPrefix), "parent traversal is denied");
    result = executeTool(testCall("read_file", testPathArgs(siblingFile)), readOnly);
    policyCheck(beginsWith(result, deniedPrefix), "case-insensitive path-prefix sibling is denied");
    result = executeTool(testCall("read_file", testPathArgs(L"seed.txt:secret")), readOnly);
    policyCheck(beginsWith(result, commonDenied), "NTFS alternate data stream is rejected");
    result = executeTool(testCall("list_directory", testPathArgs(L"NUL")), readOnly);
    policyCheck(beginsWith(result, commonDenied), "reserved DOS device name is rejected");
    result = executeTool(testCall("read_file", testPathArgs(L"\\\\server\\share\\file.txt")), readOnly);
    policyCheck(beginsWith(result, commonDenied), "UNC path is denied in restricted mode");
    result = executeTool(testCall("read_file", testPathArgs(L"C:outside.txt")), readOnly);
    policyCheck(beginsWith(result, commonDenied), "drive-relative path is rejected");
    const std::wstring roWrite = testJoin(workspace, L"readonly-created.txt");
    result = executeTool(testCall("write_file", testPathContentArgs(roWrite, "must not exist")), readOnly);
    policyCheck(beginsWith(result, "Permission denied: write_file is disabled"), "read-only rejects a write tool call");
    policyCheck(!testFileExists(roWrite), "read-only denied write leaves no file behind");
    result = executeTool(testCall("run_command", "{\"command\":\"echo pwn> readonly-pwn.txt\"}"), readOnly);
    policyCheck(beginsWith(result, "Permission denied: run_command is disabled"), "read-only rejects run_command");
    policyCheck(!testFileExists(testJoin(workspace, L"readonly-pwn.txt")), "denied command has no side effect");
    result = executeTool(testCall("list_directory", testPathArgs(L".")), readOnly);
    policyCheck(hasText(result, "seed.txt"), "relative directory listing succeeds");
    result = executeTool(testCall("list_directory", testPathArgs(L"..")), readOnly);
    policyCheck(beginsWith(result, deniedPrefix), "listing the parent directory is denied");
    result = executeTool(testCall("search_files",
        "{\"root\":\"" + jsonEscape(utf8FromWide(workspace)) + "\",\"query\":\"seed\"}"), readOnly);
    policyCheck(hasText(result, "seed.txt"), "filename search inside workspace succeeds");
    result = executeTool(testCall("search_files",
        "{\"root\":\"" + jsonEscape(utf8FromWide(outside)) + "\",\"query\":\"outside\"}"), readOnly);
    policyCheck(beginsWith(result, deniedPrefix) && !hasText(result, "outside.txt"),
                "filename search outside workspace is denied");

    std::printf("[workspace-write]\n");
    result = executeTool(testCall("write_file", testPathContentArgs(L"newly-written.txt", "written by agent")), workspaceWrite);
    policyCheck(beginsWith(result, "Wrote "), "relative workspace write succeeds");
    std::string stored;
    policyCheck(testReadRaw(testJoin(workspace, L"newly-written.txt"), stored) && stored == "written by agent",
                "written content is really on disk");
    result = executeTool(testCall("read_file", testPathArgs(L"newly-written.txt")), workspaceWrite);
    policyCheck(result == "written by agent", "workspace-write can read its new file");
    result = executeTool(testCall("write_file", testPathContentArgs(outsideFile, "overwritten via absolute path")), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix), "workspace-write rejects absolute outside write");
    policyCheck(testReadRaw(outsideFile, stored) && stored == "outside secret", "denied absolute write leaves outside unchanged");
    result = executeTool(testCall("write_file", testPathContentArgs(L"..\\outside\\outside.txt", "overwritten via traversal")), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix), "workspace-write rejects traversal write");
    policyCheck(testReadRaw(outsideFile, stored) && stored == "outside secret", "denied traversal write leaves outside unchanged");
    result = executeTool(testCall("write_file", testPathContentArgs(siblingFile, "overwritten via prefix sibling")), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix), "workspace-write rejects prefix sibling write");
    result = executeTool(testCall("write_file", testPathArgs(L"CON.txt")), workspaceWrite);
    policyCheck(beginsWith(result, commonDenied), "reserved device filename is rejected before I/O");
    result = executeTool(testCall("run_command", "{\"command\":\"echo executed> ww-pwn.txt\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Permission denied: run_command is disabled"), "workspace-write rejects run_command");
    policyCheck(!testFileExists(testJoin(workspace, L"ww-pwn.txt")), "denied workspace-write command has no side effect");

    std::printf("[junction and path safety]\n");
    std::string linkCommand = "mklink /J \"" + utf8FromWide(link) + "\" \"" + utf8FromWide(outside) + "\"";
    result = runCommand(linkCommand, utf8FromWide(workspace));
    DWORD linkAttrs = GetFileAttributesW(link.c_str());
    const bool linkCreated = linkAttrs != INVALID_FILE_ATTRIBUTES && (linkAttrs & FILE_ATTRIBUTE_REPARSE_POINT);
    policyCheck(linkCreated, "create a test junction pointing outside");
    if (linkCreated) {
        result = executeTool(testCall("read_file", testPathArgs(L"escape\\outside.txt")), readOnly);
        policyCheck(beginsWith(result, deniedPrefix) && !hasText(result, "outside secret"), "read-only denies junction read outside");
        result = executeTool(testCall("read_file", testPathArgs(L"escape\\outside.txt")), workspaceWrite);
        policyCheck(beginsWith(result, deniedPrefix) && !hasText(result, "outside secret"), "workspace-write denies junction read outside");
        result = executeTool(testCall("list_directory", testPathArgs(L"escape")), workspaceWrite);
        policyCheck(beginsWith(result, deniedPrefix), "workspace-write denies listing through a junction");
        result = executeTool(testCall("write_file", testPathContentArgs(L"escape\\via-junction.txt", "must not appear")), workspaceWrite);
        policyCheck(beginsWith(result, deniedPrefix) && !testFileExists(testJoin(outside, L"via-junction.txt")),
                    "workspace-write denies writing through a junction");
    }
    AgentPolicy broken = workspaceWrite;
    broken.workspace = testJoin(root, L"no-such-workspace");
    result = executeTool(testCall("read_file", testPathArgs(L"seed.txt")), broken);
    policyCheck(beginsWith(result, deniedPrefix) && hasText(result, "Workspace unavailable"),
                "unavailable workspace fails closed");
    AgentPolicy invalidMode = workspaceWrite;
    invalidMode.permission = "unknown-mode";
    result = executeTool(testCall("write_file", testPathContentArgs(L"invalid-mode.txt", "no")), invalidMode);
    policyCheck(beginsWith(result, "Permission denied: write_file is disabled"), "unknown permission defaults to read-only");
    result = executeTool(testCall("run_command", "{\"command\":\"echo invalid> invalid-mode.txt\"}"), invalidMode);
    policyCheck(beginsWith(result, "Permission denied: run_command is disabled"), "unknown permission cannot run commands");

    std::printf("[danger-full-access]\n");
    result = executeTool(testCall("read_file", testPathArgs(outsideFile)), full);
    policyCheck(result == "outside secret", "full access can read outside workspace");
    result = executeTool(testCall("write_file", testPathContentArgs(outsideFile, "full access updated")), full);
    policyCheck(beginsWith(result, "Wrote "), "full access can write outside workspace");
    result = executeTool(testCall("read_file", testPathArgs(outsideFile)), full);
    policyCheck(result == "full access updated", "full access outside write is visible");
    std::string commandArgs = "{\"command\":\"echo full-ok & echo executed> full-marker.txt\",\"working_directory\":\"" +
        jsonEscape(utf8FromWide(workspace)) + "\"}";
    result = executeTool(testCall("run_command", commandArgs), full);
    policyCheck(hasText(result, "full-ok") && hasText(result, "[exit code 0]"), "full access executes cmd.exe in selected workspace");
    policyCheck(testReadRaw(testJoin(workspace, L"full-marker.txt"), stored) && hasText(stored, "executed"),
                "full-access command produced its marker file");
    const std::string quotedCommand = "echo \"alpha & beta\" & echo after";
    std::string quotedArgs = "{\"command\":\"" + jsonEscape(quotedCommand) +
        "\",\"working_directory\":\"" + jsonEscape(utf8FromWide(workspace)) + "\"}";
    result = executeTool(testCall("run_command", quotedArgs), full);
    policyCheck(hasText(result, "alpha & beta") && hasText(result, "after") &&
                    hasText(result, "[exit code 0]"),
                "quoted ampersands remain literal and following commands still run");
    result = executeTool(testCall("run_command",
        "{\"command\":\"" + jsonEscape("echo pipe-value | findstr pipe-value") +
        "\",\"working_directory\":\"" + jsonEscape(utf8FromWide(workspace)) + "\"}"), full);
    policyCheck(hasText(result, "pipe-value") && hasText(result, "[exit code 0]"),
                "pipelines execute through the quoted cmd command");
    result = executeTool(testCall("run_command",
        "{\"command\":\"" + jsonEscape(utf8FromWide(L"echo 中文-测试")) +
        "\",\"working_directory\":\"" + jsonEscape(utf8FromWide(workspace)) + "\"}"), full);
    policyCheck(hasText(result, utf8FromWide(L"中文-测试")) && hasText(result, "[exit code 0]"),
                "UTF-8 command output is decoded without code-page mojibake");
    std::vector<std::pair<std::string, std::string> > genericArgs;
    std::vector<bool> genericStringTypes;
    policyCheck(parseStringObject(
                    "{\"s\":\"x\",\"n\":null,\"i\":12.5,\"b\":true,\"a\":[1,{\"k\":\"v\"}]}",
                    genericArgs, &genericStringTypes) &&
                    genericArgs.size() == 5 && genericStringTypes.size() == 5 &&
                    genericStringTypes[0] && !genericStringTypes[1] && !genericStringTypes[2] &&
                    !genericStringTypes[3] && !genericStringTypes[4] &&
                    genericArgs[1].second == "null" && genericArgs[2].second == "12.5" &&
                    genericArgs[3].second == "true" && genericArgs[4].second == "[1,{\"k\":\"v\"}]",
                "JSON argument parser accepts null, numbers, booleans and nested values");
    result = executeTool(testCall("read_file", "{\"path\":123}"), readOnly);
    policyCheck(result == "Error: invalid tool arguments: field 'path' must be a JSON string.",
                "typed tool fields reject non-string values with a field-specific error");
    result = executeTool(testCall("list_directory", "{}"), full);
    policyCheck(!hasText(result, "Permission denied") && hasText(result, "seed.txt"), "missing directory path defaults to workspace");

    std::printf("[API compatibility]\n");
    policyCheck(normalizeApiEndpoint("https://api.openai.com/v1/") ==
                    "https://api.openai.com/v1/chat/completions",
                "OpenAI-compatible base URL gets the Chat Completions path");
    policyCheck(normalizeApiEndpoint("https://api.groq.com/openai/v1/") ==
                    "https://api.groq.com/openai/v1/chat/completions",
                "provider-specific v1 base URL is normalized");
    policyCheck(normalizeApiEndpoint("https://generativelanguage.googleapis.com/v1beta/openai/") ==
                    "https://generativelanguage.googleapis.com/v1beta/openai/chat/completions",
                "Gemini OpenAI compatibility base URL is normalized");
    policyCheck(normalizeApiEndpoint("https://api.deepseek.com/") ==
                    "https://api.deepseek.com/chat/completions",
                "DeepSeek root URL keeps its native path");
    policyCheck(normalizeApiEndpoint("https://gateway.example/custom/run/") ==
                    "https://gateway.example/custom/run",
                "custom endpoint path is preserved");
    policyCheck(isOfficialDeepSeekEndpoint("https://api.deepseek.com/v1/chat/completions") &&
                    !isOfficialDeepSeekEndpoint("https://api.deepseek.com.example/gateway"),
                "DeepSeek-only request fields are limited to the official host");
    std::vector<Message> compatMessages;
    compatMessages.push_back(Message{"system", "system text", ""});
    compatMessages.push_back(Message{"user", "hello", ""});
    std::vector<ToolCall> compatCalls;
    compatCalls.push_back(testCall("read_file", "{\"path\":\"seed.txt\"}"));
    compatMessages.push_back(Message{"assistant", "",
        assistantToolMessage(compatCalls, "", "private reasoning")});
    compatMessages.push_back(Message{"tool", "result",
        "{\"role\":\"tool\",\"tool_call_id\":\"policy-test\",\"content\":\"result\"}"});
    std::string genericBody = makeRequest("gpt-4.1-mini", compatMessages, PERM_READ_ONLY, false);
    policyCheck(hasText(genericBody, "\"model\":\"gpt-4.1-mini\"") &&
                    hasText(genericBody, "\"stream\":false") &&
                    hasText(genericBody, "\"tool_calls\":[") &&
                    !hasText(genericBody, "reasoning_content") &&
                    !hasText(genericBody, "\"thinking\"") &&
                    !hasText(genericBody, "reasoning_effort"),
                "other providers get standard tool history without DeepSeek-only fields");
    std::string deepSeekBody = makeRequest("deepseek-flash", compatMessages, PERM_READ_ONLY, true);
    policyCheck(hasText(deepSeekBody, "\"thinking\":{\"type\":\"enabled\"}") &&
                    hasText(deepSeekBody, "\"reasoning_effort\":\"high\"") &&
                    hasText(deepSeekBody, "reasoning_content"),
                "official DeepSeek request keeps reasoning fields");
    Completion compatResult;
    std::string compatResponse = "{\"choices\":[{\"message\":{\"content\":[{\"type\":\"text\",\"text\":\"hello \"},{\"type\":\"text\",\"text\":\"world\"}],\"reasoning\":\"because\",\"tool_calls\":[{\"type\":\"function\",\"function\":{\"name\":\"read_file\",\"arguments\":{\"path\":\"seed.txt\"}}}]}}]}";
    policyCheck(parseCompletion(compatResponse, compatResult) &&
                    compatResult.content == "hello \nworld" &&
                    compatResult.reasoning == "because" &&
                    compatResult.calls.size() == 1 &&
                    compatResult.calls[0].name == "read_file" &&
                    compatResult.calls[0].arguments == "{\"path\":\"seed.txt\"}" &&
                    !compatResult.calls[0].id.empty(),
                "compatible response formats parse text parts, reasoning, object args and missing call ids");
    Completion stringArgsResult;
    policyCheck(parseCompletion("{\"choices\":[{\"message\":{\"content\":\"done\",\"tool_calls\":[{\"id\":\"call-a\",\"function\":{\"name\":\"read_file\",\"arguments\":\"{\\\"path\\\":\\\"seed.txt\\\"}\"}}]}}]}", stringArgsResult) &&
                    stringArgsResult.content == "done" &&
                    stringArgsResult.calls.size() == 1 &&
                    stringArgsResult.calls[0].id == "call-a" &&
                    stringArgsResult.calls[0].arguments == "{\"path\":\"seed.txt\"}",
                "standard string tool arguments still parse");

    std::printf("[typed request errors]\n");
    const std::string rejectedBody =
        "{\"error\":{\"message\":\"模型 deepseek-flash 不支持此参数\",\"type\":\"invalid_request_error\"}}";
    HttpResult rejected;
    rejected.status = 400;
    rejected.body = rejectedBody;
    AgentError typedError;
    policyCheck(!classifyHttpResult(rejected, typedError) &&
                    typedError.kind == AGENT_ERROR_HTTP_STATUS &&
                    typedError.httpStatus == 400 && typedError.systemCode == 0 &&
                    typedError.rawResponse == rejectedBody &&
                    agentErrorSummary(typedError, false) == L"API 返回 HTTP 400",
                "HTTP 400 keeps its body and is not reported as a Windows error code");
    const std::wstring rejectedDetail = formatAgentErrorDetail(typedError, false);
    policyCheck(rejectedDetail.find(L"API 返回 HTTP 400") != std::wstring::npos &&
                    rejectedDetail.find(L"模型 deepseek-flash 不支持此参数") != std::wstring::npos &&
                    rejectedDetail.find(L"错误码 13）") == std::wstring::npos,
                "HTTP error detail includes the complete actionable server message");
    const std::string longBody(12000, 'x');
    rejected.body = longBody;
    classifyHttpResult(rejected, typedError);
    const std::wstring clippedDetail = formatAgentErrorDetail(typedError, false, 128);
    policyCheck(clippedDetail.find(L"前 128 个字符，共 12000 个字符") != std::wstring::npos &&
                    clippedDetail.find(L"…（已截断）") != std::wstring::npos,
                "oversized diagnostic bodies are clipped with an explicit count");
    policyCheck(clippedDetail.find(std::wstring(500, L'x')) == std::wstring::npos,
                "clipped diagnostics do not flood the chat transcript");
    rejected.body.clear();
    classifyHttpResult(rejected, typedError);
    policyCheck(formatAgentErrorDetail(typedError, false).find(L"（无响应体）") != std::wstring::npos,
                "empty HTTP error responses say that no body was returned");
    HttpResult tlsDisabled;
    tlsDisabled.optionError = ERROR_WINHTTP_INVALID_OPTION;
    tlsDisabled.transportError = ERROR_WINHTTP_CANNOT_CONNECT;
    policyCheck(!classifyHttpResult(tlsDisabled, typedError) &&
                    typedError.kind == AGENT_ERROR_TLS_SETUP &&
                    typedError.systemCode == ERROR_WINHTTP_INVALID_OPTION &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, false)), "WinHttpSetOption") &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, false)), "KB3140245"),
                "TLS setup failures are separated from network connectivity");
    HttpResult timeout;
    timeout.transportError = 12002;
    policyCheck(!classifyHttpResult(timeout, typedError) &&
                    typedError.kind == AGENT_ERROR_TRANSPORT && typedError.systemCode == 12002 &&
                    agentErrorSummary(typedError, false).find(L"12002") != std::wstring::npos &&
                    formatAgentErrorDetail(typedError, false).find(L"超时") != std::wstring::npos,
                "WinHTTP transport failures retain their Windows error and explanation");
    HttpResult oversized;
    oversized.status = 200;
    oversized.bodyTooLarge = true;
    policyCheck(!classifyHttpResult(oversized, typedError) &&
                    typedError.kind == AGENT_ERROR_RESPONSE_TOO_LARGE &&
                    typedError.httpStatus == 200 &&
                    formatAgentErrorDetail(typedError, false).find(L"不是 Windows 错误 13") != std::wstring::npos,
                "response-size protection reports its own cause rather than error 13");
    classifyResponseFailure("  {\"error\":{\"message\":\"rate limited\"}}\r\n", false, typedError);
    policyCheck(typedError.kind == AGENT_ERROR_API_RESPONSE &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, false)), "rate limited"),
                "HTTP 200 error objects retain their raw diagnostic");
    classifyResponseFailure(" \r\n\t ", false, typedError);
    policyCheck(typedError.kind == AGENT_ERROR_EMPTY_RESPONSE &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, false)), "空响应"),
                "blank HTTP 200 responses are identified as empty responses");
    classifyResponseFailure("data: {\"choices\":[]}\n", false, typedError);
    policyCheck(typedError.kind == AGENT_ERROR_INVALID_RESPONSE &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, false)), "SSE 数据"),
                "unexpected SSE responses get a protocol-specific explanation");
    classifyResponseFailure("{\"models\":[{\"name\":\"m\"}]}", true, typedError);
    policyCheck(typedError.kind == AGENT_ERROR_INVALID_MODELS &&
                    hasText(utf8FromWide(formatAgentErrorDetail(typedError, true)), "模型列表"),
                "unrecognized model-list responses are identified separately");
    int wrappedLines = 0;
    const std::wstring wrapped = uiWrapModelError(
        L"第一条错误信息\n第二条错误信息\n第三条错误信息\n第四条错误信息\n第五条错误信息\n第六条错误信息\n第七条错误信息\n第八条错误信息\n第九条错误信息",
        wrappedLines);
    policyCheck(wrappedLines == 8 && wrapped.find(L"…") != std::wstring::npos &&
                    wrapped.find(L"第九条错误信息") == std::wstring::npos,
                "model-menu diagnostics are wrapped and capped to fit the popup");
    std::vector<std::string> savedBeforeLayout = gSavedModels;
    gSavedModels.clear();
    for (int i = 0; i < 8; ++i) gSavedModels.push_back("layout-model-" + std::to_string(i));
    gModelFetchDetailLines = 7;
    // The UI-v2 composer places the policy bar lower; 640 keeps this a
    // genuinely constrained height for the model diagnostics regression.
    UiLayout shortLayout = uiMakeLayout(1060, 640);
    policyCheck(shortLayout.modelDetailLines > 0 && shortLayout.modelDetailLines < 7 &&
                    shortLayout.modelMenu.GetBottom() <= shortLayout.policyBar.Y - 7.0f &&
                    shortLayout.modelManage.Y + shortLayout.modelManage.Height <
                        shortLayout.modelMenu.GetBottom(),
                "model diagnostics shrink to fit above the policy bar in a short window");
    gSavedModels.clear();
    gModelFetchDetailLines = 7;
    UiLayout tallLayout = uiMakeLayout(1060, 900);
    policyCheck(tallLayout.modelDetailLines == 7 &&
                    tallLayout.modelMenu.GetBottom() <= tallLayout.policyBar.Y - 7.0f,
                "model diagnostics show all wrapped lines when vertical space permits");
    gSavedModels = savedBeforeLayout;
    gModelFetchDetailLines = 0;
    policyCheck(tallLayout.input.Height == 52.0f &&
                    tallLayout.composer.Height == 132.0f &&
                    tallLayout.composer.GetBottom() <= 900.0f &&
                    tallLayout.input.GetBottom() <= tallLayout.composer.GetBottom(),
                "the composer reserves a two-row input viewport");
    policyCheck(uiScrollLineTarget(0, 8, 2, -1) == 2 &&
                    uiScrollLineTarget(2, 8, 2, -1) == 4 &&
                    uiScrollLineTarget(5, 8, 2, -1) == 6 &&
                    uiScrollLineTarget(6, 8, 2, 1) == 4 &&
                    uiScrollLineTarget(0, 8, 2, 1) == 0 &&
                    uiScrollLineTarget(3, 2, 2, 1) == 0,
                "wheel-up reveals earlier input rows and scrolling stays in the viewport");
    std::vector<Message> savedCopyMessages = gMessages;
    std::vector<ChatSession> savedCopySessions = gSessions;
    int savedCopySession = gCurrentSession;
    gMessages.clear();
    gSessions.clear();
    Message copyUser;
    copyUser.role = "user";
    copyUser.content = "第一行 原文\n第二行 <tag> & **保留 Markdown**";
    Message copyAssistant;
    copyAssistant.role = "assistant";
    copyAssistant.content = "  助手显示为 Markdown，但复制必须保留原文。\n\n- 第一项\n- 第二项  ";
    gMessages.push_back(copyUser);
    gMessages.push_back(copyAssistant);
    ChatSession copySession;
    copySession.error = L"请求失败 · 保留这条错误";
    gSessions.push_back(copySession);
    gCurrentSession = 0;
    std::wstring copiedText;
    policyCheck(uiMessageCopyText(0, copiedText) &&
                    copiedText == toWide(copyUser.content),
                "user message copy preserves the original text and whitespace");
    policyCheck(uiMessageCopyText(1, copiedText) &&
                    copiedText == toWide(copyAssistant.content),
                "assistant message copy uses its original Markdown source");
    policyCheck(uiMessageCopyText(2, copiedText) &&
                    copiedText == copySession.error,
                "failed request copy keeps the full error text");
    policyCheck(!uiMessageCopyText(3, copiedText) && copiedText.empty(),
                "missing message indexes never copy an unrelated entry");
    gMessages = savedCopyMessages;
    gSessions = savedCopySessions;
    gCurrentSession = savedCopySession;

    std::printf("[capability tools and file operations]\n");
    policyCheck(testToolDefines(wwTools, "edit_file") && testToolDefines(wwTools, "copy_file") &&
                    testToolDefines(wwTools, "move_file") && testToolDefines(wwTools, "delete_path") &&
                    testToolDefines(wwTools, "create_directory") &&
                    !testToolDefines(wwTools, "start_process") && !testToolDefines(wwTools, "fetch_url"),
                "workspace-write advertises file operations but not full-access tools");
    policyCheck(testToolDefines(fullTools, "start_process") &&
                    testToolDefines(fullTools, "launch_application") &&
                    testToolDefines(fullTools, "list_windows") &&
                    testToolDefines(fullTools, "read_clipboard") &&
                    testToolDefines(fullTools, "mouse_drag") && testToolDefines(fullTools, "press_key") &&
                    testToolDefines(fullTools, "type_text") && testToolDefines(fullTools, "fetch_url") &&
                    testToolDefines(fullTools, "download_file"),
                "full access advertises process, desktop, input and web tools");
    result = executeTool(testCall("edit_file", "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"x\",\"new_text\":\"y\"}"), readOnly);
    policyCheck(beginsWith(result, "Permission denied: edit_file"), "read-only rejects edit_file");
    result = executeTool(testCall("start_process", "{\"command\":\"echo no\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Permission denied: start_process"), "workspace-write rejects start_process");

    const std::wstring capRoot = testJoin(workspace, L"cap-tests");
    const std::wstring capNested = testJoin(testJoin(testJoin(capRoot, L"nested"), L"deep"), L"empty");
    result = executeTool(testCall("create_directory",
        "{\"path\":\"cap-tests/nested/deep/empty\"}"), workspaceWrite);
    DWORD capAttrs = GetFileAttributesW(capNested.c_str());
    policyCheck(beginsWith(result, "Created directory") && capAttrs != INVALID_FILE_ATTRIBUTES &&
                    (capAttrs & FILE_ATTRIBUTE_DIRECTORY),
                "create_directory creates missing parents in workspace-write");
    const std::string capOriginal = "one fish two fish red fish";
    result = executeTool(testCall("write_file", testPathContentArgs(
        L"cap-tests/edit.txt", capOriginal)), workspaceWrite);
    policyCheck(beginsWith(result, "Wrote "), "seed file for edit/copy/move tests");
    std::string capStored;
    result = executeTool(testCall("edit_file",
        "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"fish\",\"new_text\":\"cat\",\"replace_all\":\"yes\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "Error: replace_all must be"), "invalid boolean flag for edit_file is rejected");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"fish\",\"new_text\":\"cat\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "Error: old_text occurs 3 times") &&
                    testReadRaw(testJoin(capRoot, L"edit.txt"), capStored) && capStored == capOriginal,
                "ambiguous edit without replace_all is rejected without changing the file");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"fish\",\"new_text\":\"cat\",\"replace_all\":\"true\"}"),
        workspaceWrite);
    const std::string capEdited = "one cat two cat red cat";
    policyCheck(beginsWith(result, "Edited ") && testReadRaw(testJoin(capRoot, L"edit.txt"), capStored) &&
                    capStored == capEdited,
                "edit_file replace_all replaces every literal match");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"shark\",\"new_text\":\"whale\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "Error: old_text was not found"), "edit_file reports a missing literal");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"cap-tests/edit.txt\",\"old_text\":\"cat\",\"new_text\":\"cat\",\"replace_all\":\"true\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "No change:"), "identical edit_file replacement is a no-op");

    result = executeTool(testCall("copy_file",
        "{\"source\":\"cap-tests/edit.txt\",\"destination\":\"cap-tests/copy.txt\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Copied ") && testReadRaw(testJoin(capRoot, L"copy.txt"), capStored) &&
                    capStored == capEdited,
                "copy_file copies workspace file contents");
    result = executeTool(testCall("copy_file",
        "{\"source\":\"cap-tests/edit.txt\",\"destination\":\"cap-tests/copy.txt\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Error: "), "copy_file refuses an existing destination without overwrite");
    result = executeTool(testCall("copy_file",
        "{\"source\":\"cap-tests/edit.txt\",\"destination\":\"cap-tests/copy.txt\",\"overwrite\":\"true\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "Copied "), "copy_file overwrites with explicit permission");
    result = executeTool(testCall("move_file",
        "{\"source\":\"cap-tests/copy.txt\",\"destination\":\"cap-tests/nested/moved.txt\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Moved ") && !testFileExists(testJoin(capRoot, L"copy.txt")) &&
                    testReadRaw(testJoin(testJoin(capRoot, L"nested"), L"moved.txt"), capStored) &&
                    capStored == capEdited,
                "move_file moves a workspace file");
    result = executeTool(testCall("copy_file",
        "{\"source\":\"cap-tests/nested\",\"destination\":\"cap-tests/nested-copy\"}"), workspaceWrite);
    policyCheck(beginsWith(result, "Error: this tool copies or moves files, not directories"),
                "copy_file refuses ordinary directories");
    result = executeTool(testCall("delete_path", "{\"path\":\"cap-tests/nested/deep/empty\",\"recursive\":\"true\"}"),
                         workspaceWrite);
    policyCheck(beginsWith(result, "Deleted directory") && GetFileAttributesW(capNested.c_str()) == INVALID_FILE_ATTRIBUTES,
                "recursive delete removes an empty directory");
    result = executeTool(testCall("delete_path", "{\"path\":\"cap-tests/nested\",\"recursive\":\"false\"}"),
                         workspaceWrite);
    policyCheck(beginsWith(result, "Error: ") && hasText(result, "Nothing was removed") && testFileExists(testJoin(capRoot, L"edit.txt")),
                "non-recursive delete refuses a non-empty directory");
    result = executeTool(testCall("move_file",
        "{\"source\":\"cap-tests/edit.txt\",\"destination\":\"cap-tests/nested/moved.txt\"}"),
        workspaceWrite);
    policyCheck(beginsWith(result, "Error: "), "move_file refuses overwrite when target exists");

    const std::wstring outsideCap = testJoin(outside, L"cap-outside.txt");
    result = executeTool(testCall("write_file", testPathContentArgs(outsideCap, "outside-cap")), full);
    policyCheck(beginsWith(result, "Wrote "), "seed outside file for full-access operations");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"" + jsonEscape(utf8FromWide(outsideCap)) +
        "\",\"old_text\":\"cap\",\"new_text\":\"CAP\"}"), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix) && testReadRaw(outsideCap, capStored) && capStored == "outside-cap",
                "workspace-write denies editing outside workspace");
    result = executeTool(testCall("edit_file",
        "{\"path\":\"" + jsonEscape(utf8FromWide(outsideCap)) +
        "\",\"old_text\":\"outside-cap\",\"new_text\":\"edited-outside\"}"), full);
    policyCheck(beginsWith(result, "Edited ") && testReadRaw(outsideCap, capStored) && capStored == "edited-outside",
                "full access edits outside workspace");
    result = executeTool(testCall("delete_path", "{\"path\":\"" + jsonEscape(utf8FromWide(outsideCap)) + "\"}"), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix) && testFileExists(outsideCap),
                "workspace-write denies deletion outside workspace");
    result = executeTool(testCall("delete_path", "{\"path\":\"" + jsonEscape(utf8FromWide(outsideCap)) + "\"}"), full);
    policyCheck(beginsWith(result, "Deleted file") && !testFileExists(outsideCap), "full access deletes an outside file");
    result = executeTool(testCall("delete_path", "{\"path\":\"" + jsonEscape(utf8FromWide(link)) + "\",\"recursive\":\"true\"}"), workspaceWrite);
    policyCheck(beginsWith(result, deniedPrefix) && hasText(result, "reparse"),
                "restricted delete refuses a junction inside workspace");

    std::printf("[background processes]\n");
    result = executeTool(testCall("start_process",
        "{\"command\":\"echo bg-ok & echo bg-err 1>&2\"}"), full);
    std::string quickJob;
    size_t jobStart = result.find("job-");
    if (jobStart != std::string::npos) quickJob = result.substr(jobStart, result.find(' ', jobStart) - jobStart);
    policyCheck(beginsWith(result, "Started ") && !quickJob.empty(), "start_process starts a background shell");
    std::string quickJson;
    for (int i = 0; i < 40 && !quickJob.empty() && !hasText(quickJson, "\"status\":\"exited\""); ++i) {
        Sleep(100);
        quickJson = executeTool(testCall("get_process", "{\"job_id\":\"" + quickJob + "\"}"), full);
    }
    policyCheck(hasText(quickJson, "\"status\":\"exited\"") && hasText(quickJson, "bg-ok") &&
                    hasText(quickJson, "bg-err") && hasText(quickJson, "\"exit_code\":0"),
                "background process reports captured stdout, stderr and exit code");
    result = executeTool(testCall("start_process",
        "{\"command\":\"ping -n 20 127.0.0.1 >nul\"}"), full);
    std::string longJob;
    jobStart = result.find("job-");
    if (jobStart != std::string::npos) longJob = result.substr(jobStart, result.find(' ', jobStart) - jobStart);
    policyCheck(beginsWith(result, "Started ") && !longJob.empty(), "start a second process for stop testing");
    std::string longRunning;
    if (!longJob.empty()) longRunning = executeTool(testCall("get_process", "{\"job_id\":\"" + longJob + "\"}"), full);
    policyCheck(hasText(longRunning, "\"status\":\"running\""), "get_process reports a running job");
    std::string stopped = longJob.empty() ? "" :
        executeTool(testCall("stop_process", "{\"job_id\":\"" + longJob + "\"}"), full);
    policyCheck(beginsWith(stopped, "Stopped "), "stop_process terminates the tracked job");
    std::string stoppedJson = longJob.empty() ? "" :
        executeTool(testCall("get_process", "{\"job_id\":\"" + longJob + "\"}"), full);
    policyCheck(hasText(stoppedJson, "\"status\":\"exited\""), "stopped job is reported as exited");
    std::string listedJobs = executeTool(testCall("list_processes", "{}"), full);
    policyCheck(hasText(listedJobs, quickJob) && hasText(listedJobs, longJob),
                "list_processes includes tracked jobs");
    result = executeTool(testCall("get_process", "{\"job_id\":\"no-such-job\"}"), full);
    policyCheck(beginsWith(result, "Error: unknown job_id"), "get_process rejects an unknown job id");

    std::printf("[application launch]\n");
    std::vector<wchar_t> testModule(32768, L'\0');
    DWORD testModuleLength = GetModuleFileNameW(NULL, &testModule[0], 32768);
    std::string testExe = testModuleLength > 0 ? utf8FromWide(std::wstring(&testModule[0], testModuleLength)) : "";
    const std::wstring launchMarker = testJoin(capRoot, L"launch-marker.txt");
    DeleteFileW(launchMarker.c_str());
    result = executeTool(testCall("launch_application",
        "{\"path\":\"" + jsonEscape(testExe) +
        "\",\"arguments\":\"--helper-marker launch-marker.txt\",\"working_directory\":\"" +
        jsonEscape(utf8FromWide(capRoot)) + "\"}"), full);
    bool launchedMarker = false;
    for (int i = 0; i < 40 && !launchedMarker; ++i) {
        Sleep(100);
        launchedMarker = testFileExists(launchMarker);
        if (!launchedMarker) continue;
        std::string markerText;
        testReadRaw(launchMarker, markerText);
        launchedMarker = markerText == "launched by YuanAgent test";
    }
    policyCheck(beginsWith(result, "Launched ") && launchedMarker,
                "launch_application starts an executable in the requested working directory");

    runFileHistoryChecks(root, full);
    // Best-effort cleanup. Remove the junction itself without recursing into its target.
    if (linkCreated) RemoveDirectoryW(link.c_str());
    std::string capabilityCleanupError;
    unsigned long long capabilityCleanupCount = 0;
    capRemoveTree(capRoot, 0, capabilityCleanupError, capabilityCleanupCount);
    RemoveDirectoryW(capRoot.c_str());
    std::wstring testJobsDir = testJoin(workspace, L".yuanagent-jobs");
    capRemoveTree(testJobsDir, 0, capabilityCleanupError, capabilityCleanupCount);
    RemoveDirectoryW(testJobsDir.c_str());
    DeleteFileW(outsideCap.c_str());
    const std::wstring wsFiles[] = {L"seed.txt", L"newly-written.txt", L"full-marker.txt",
                                    L"readonly-created.txt", L"readonly-pwn.txt", L"ww-pwn.txt", L"invalid-mode.txt"};
    for (size_t i = 0; i < sizeof(wsFiles) / sizeof(wsFiles[0]); ++i)
        DeleteFileW(testJoin(workspace, wsFiles[i]).c_str());
    RemoveDirectoryW(workspace.c_str());
    DeleteFileW(outsideFile.c_str());
    RemoveDirectoryW(outside.c_str());
    DeleteFileW(siblingFile.c_str());
    RemoveDirectoryW(sibling.c_str());
    RemoveDirectoryW(root.c_str());

    runModelFetchIntegrationChecks();
    runProtocolTests();
    std::printf("\n%d checks, %d failed\n", gPolicyTestsRun, gPolicyTestsFailed);
    return gPolicyTestsFailed == 0 ? 0 : 1;
}
#endif
