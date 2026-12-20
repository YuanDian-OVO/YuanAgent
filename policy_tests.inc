// Offline regression tests for the per-tool workspace/permission checks.
// This file is compiled only by test_policy.bat; it is not part of the GUI exe.
#ifdef AGENT_POLICY_TESTS
#include <cstdio>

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

int main() {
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

    // Best-effort cleanup. Remove the junction itself without recursing into its target.
    if (linkCreated) RemoveDirectoryW(link.c_str());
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

    runProtocolTests();
    std::printf("\n%d checks, %d failed\n", gPolicyTestsRun, gPolicyTestsFailed);
    return gPolicyTestsFailed == 0 ? 0 : 1;
}
#endif
