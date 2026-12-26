// Standalone tests for session_store.inc.
// Build (from the workspace):
//   g++ -std=c++11 -Wall -Wextra -pedantic -fno-exceptions -fno-rtti
//       session_store_tests.cpp -o session_store_tests.exe
// The test creates and removes its own directory under GetTempPathW.

#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cwchar>
#include <string>
#include <vector>

struct Message {
    std::string role;
    std::string content;
    std::string raw;
    std::string reasoning;
};

struct ChatSession {
    std::string name;
    std::vector<Message> messages;
    std::wstring error;
    std::vector<std::string> toolLog;
    std::wstring workspace;
    std::string permission;
};

#include "session_store.inc"

static int passed = 0;
static int failures = 0;

static void check(bool ok, const char* label) {
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", label);
    std::fflush(stdout);
    if (ok) ++passed;
    else ++failures;
}

static Message makeMessage(const std::string& role, const std::string& content,
                           const std::string& raw) {
    Message message;
    message.role = role;
    message.content = content;
    message.raw = raw;
    return message;
}

static bool sameMessage(const Message& a, const Message& b) {
    return a.role == b.role && a.content == b.content && a.raw == b.raw &&
           a.reasoning == b.reasoning;
}

static bool sameSession(const ChatSession& a, const ChatSession& b) {
    if (a.name != b.name || a.workspace != b.workspace ||
        a.permission != b.permission || a.error != b.error ||
        a.messages.size() != b.messages.size() ||
        a.toolLog.size() != b.toolLog.size())
        return false;
    for (size_t i = 0; i < a.messages.size(); ++i)
        if (!sameMessage(a.messages[i], b.messages[i])) return false;
    for (size_t i = 0; i < a.toolLog.size(); ++i)
        if (a.toolLog[i] != b.toolLog[i]) return false;
    return true;
}

static bool sameSessions(const std::vector<ChatSession>& a,
                         const std::vector<ChatSession>& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (!sameSession(a[i], b[i])) return false;
    return true;
}

static bool fileExists(const std::wstring& path) {
    return GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES;
}

static bool noTemporaryFile(const std::wstring& path) {
    return !fileExists(path + L".tmp");
}

static bool readWholeFile(const std::wstring& path,
                          std::vector<unsigned char>& bytes) {
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size;
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart >= 0 &&
              size.QuadPart <= static_cast<LONGLONG>(AGENT_SESSIONS_MAX_FILE_BYTES);
    if (ok) {
        bytes.resize(static_cast<size_t>(size.QuadPart));
        size_t offset = 0;
        while (offset < bytes.size()) {
            DWORD got = 0;
            DWORD want = static_cast<DWORD>(bytes.size() - offset);
            if (!ReadFile(file, &bytes[offset], want, &got, NULL) || got == 0) {
                ok = false;
                break;
            }
            offset += got;
        }
    }
    CloseHandle(file);
    if (!ok) bytes.clear();
    return ok;
}

static bool writeWholeFile(const std::wstring& path,
                           const std::vector<unsigned char>& bytes) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    size_t offset = 0;
    bool ok = true;
    while (offset < bytes.size()) {
        DWORD written = 0;
        DWORD want = static_cast<DWORD>(bytes.size() - offset);
        if (!WriteFile(file, &bytes[offset], want, &written, NULL) || written == 0) {
            ok = false;
            break;
        }
        offset += written;
    }
    if (!CloseHandle(file)) ok = false;
    return ok;
}

static void refreshChecksum(std::vector<unsigned char>& bytes) {
    const size_t payloadSize = bytes.size() - AGENT_SESSIONS_HEADER_BYTES;
    const unsigned char* payload = payloadSize
        ? &bytes[AGENT_SESSIONS_HEADER_BYTES] : NULL;
    agentSessionsPutU32(&bytes[16], agentSessionsCrc32(payload, payloadSize));
}

static bool expectRejected(const std::wstring& path,
                           const std::vector<unsigned char>& bytes,
                           const char* label, const char* expectedError) {
    const bool prepared = writeWholeFile(path, bytes);
    std::vector<ChatSession> output(1);
    output[0].name = "sentinel";
    std::string error = "stale";
    const bool loaded = loadAgentSessions(path, output, error);
    const bool rejected = !loaded && !error.empty() &&
                          (!expectedError || error.find(expectedError) != std::string::npos);
    const bool untouched = output.size() == 1 && output[0].name == "sentinel";
    const bool ok = prepared && rejected && untouched;
    check(ok, label);
    if (!ok) {
        std::printf("  details: prepared=%d loaded=%d error=[%s] outputSize=%lu\n",
                    prepared ? 1 : 0, loaded ? 1 : 0, error.c_str(),
                    static_cast<unsigned long>(output.size()));
    }
    return ok;
}

static void expectSaveRejected(const std::vector<ChatSession>& sessions,
                               const std::wstring& path, const char* label) {
    std::string error;
    const bool saved = saveAgentSessions(path, sessions, error);
    const bool ok = !saved && !error.empty() && !fileExists(path) && noTemporaryFile(path);
    check(ok, label);
    if (!ok) {
        std::printf("  details: saved=%d error=[%s] fileExists=%d tempExists=%d\n",
                    saved ? 1 : 0, error.c_str(), fileExists(path) ? 1 : 0,
                    fileExists(path + L".tmp") ? 1 : 0);
    }
    if (saved) DeleteFileW(path.c_str());
}

static bool writeLegacyV1(const std::wstring& path,
                          const std::vector<ChatSession>& sessions) {
    std::vector<unsigned char> payload;
    std::string error;
    bool ok = agentSessionsAppendU32(payload, static_cast<unsigned int>(sessions.size()), error);
    for (size_t i = 0; ok && i < sessions.size(); ++i) {
        const ChatSession& s = sessions[i];
        ok = agentSessionsAppendString(payload, s.name, AGENT_SESSIONS_MAX_NAME_BYTES,
                                       "name", error) &&
             agentSessionsAppendWide(payload, s.workspace, AGENT_SESSIONS_MAX_WORKSPACE_BYTES,
                                     "workspace", error) &&
             agentSessionsAppendString(payload, s.permission, AGENT_SESSIONS_MAX_PERMISSION_BYTES,
                                       "permission", error) &&
             agentSessionsAppendWide(payload, s.error, AGENT_SESSIONS_MAX_ERROR_BYTES,
                                     "error", error) &&
             agentSessionsAppendU32(payload, static_cast<unsigned int>(s.messages.size()), error);
        for (size_t j = 0; ok && j < s.messages.size(); ++j)
            ok = agentSessionsAppendString(payload, s.messages[j].role, AGENT_SESSIONS_MAX_ROLE_BYTES,
                                           "role", error) &&
                 agentSessionsAppendString(payload, s.messages[j].content,
                                           AGENT_SESSIONS_MAX_MESSAGE_BYTES, "content", error) &&
                 agentSessionsAppendString(payload, s.messages[j].raw,
                                           AGENT_SESSIONS_MAX_MESSAGE_BYTES, "raw", error);
        ok = ok && agentSessionsAppendU32(payload,
                                          static_cast<unsigned int>(s.toolLog.size()), error);
        for (size_t j = 0; ok && j < s.toolLog.size(); ++j)
            ok = agentSessionsAppendString(payload, s.toolLog[j], AGENT_SESSIONS_MAX_TOOL_LOG_BYTES,
                                           "tool log", error);
    }
    if (!ok) return false;
    std::vector<unsigned char> bytes(AGENT_SESSIONS_MAGIC, AGENT_SESSIONS_MAGIC + 8);
    unsigned char number[4];
    agentSessionsPutU32(number, AGENT_SESSIONS_LEGACY_VERSION);
    bytes.insert(bytes.end(), number, number + 4);
    agentSessionsPutU32(number, static_cast<unsigned int>(payload.size()));
    bytes.insert(bytes.end(), number, number + 4);
    agentSessionsPutU32(number, agentSessionsCrc32(payload.data(), payload.size()));
    bytes.insert(bytes.end(), number, number + 4);
    bytes.insert(bytes.end(), payload.begin(), payload.end());
    return writeWholeFile(path, bytes);
}

static ChatSession makeRichSession() {
    ChatSession session;
    session.name = "新会话 1 · café";
    session.workspace = L"C:\\工作区\\示例 project";
    session.permission = "workspace-write";
    session.error = L"上次请求失败：网络超时 😀\r\n";
    session.messages.push_back(makeMessage("system", "你是一个助手。\n只回答用户的问题。", ""));
    session.messages.push_back(makeMessage(
        "user",
        std::string("你好，世界! 🌍\r\nline two\t") + '\0' + "NUL 之后仍然保留",
        "{\"role\":\"user\",\"content\":\"你好\"}"));
    session.messages.push_back(makeMessage(
        "assistant", "这是回答。\n", "<raw>\r\n中文\r\n{\"choices\":[]}"));
    session.messages.back().reasoning = std::string("先读文件，再核对结果。\n") + '\0' +
                                         "思考中混合 emoji 🧠 和 CRLF\r\n";
    session.messages.push_back(makeMessage("assistant", "", "{\"tool_calls\":[]}"));
    session.messages.back().reasoning = "工具轮里返回的思考也必须保留，供折叠展示。";
    session.messages.push_back(makeMessage("tool", "工具输出：成功", "{\"ok\":true}"));
    session.messages.push_back(makeMessage("assistant", "", ""));
    session.toolLog.push_back("read_file …\r\n结果：成功");
    session.toolLog.push_back(std::string("run_command\t") + '\0' + "exit=0");
    return session;
}

static void removeTree(const std::wstring& directory) {
    std::wstring pattern = directory + L"\\*";
    WIN32_FIND_DATAW entry;
    HANDLE found = FindFirstFileW(pattern.c_str(), &entry);
    if (found != INVALID_HANDLE_VALUE) {
        do {
            if (std::wcscmp(entry.cFileName, L".") == 0 ||
                std::wcscmp(entry.cFileName, L"..") == 0)
                continue;
            std::wstring child = directory + L"\\" + entry.cFileName;
            if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
                removeTree(child);
            } else {
                SetFileAttributesW(child.c_str(), FILE_ATTRIBUTE_NORMAL);
                DeleteFileW(child.c_str());
            }
        } while (FindNextFileW(found, &entry));
        FindClose(found);
    }
    RemoveDirectoryW(directory.c_str());
}

int main() {
    // Keep the fixture beside the test executable: some locked-down build
    // environments allow native writes in the workspace but not in %TEMP%.
    wchar_t modulePath[MAX_PATH];
    DWORD moduleLength = GetModuleFileNameW(NULL, modulePath, MAX_PATH);
    if (moduleLength == 0 || moduleLength >= MAX_PATH) {
        std::printf("FAIL: cannot resolve test directory\n");
        return 2;
    }
    std::wstring root(modulePath, moduleLength);
    const size_t lastSlash = root.find_last_of(L"\\/");
    if (lastSlash == std::wstring::npos) {
        std::printf("FAIL: test directory has no parent separator\n");
        return 2;
    }
    root.resize(lastSlash + 1);
    root += L".session_store_tests_" +
            std::to_wstring(static_cast<unsigned long>(GetCurrentProcessId())) + L"_" +
            std::to_wstring(static_cast<unsigned long>(GetTickCount()));

    std::printf("Session store standalone tests (C++11, no exceptions/RTTI)\n");
    const std::wstring mainPath = root + L"\\嵌套\\会话 目录\\sessions.dat";
    const std::wstring parentPath = root + L"\\嵌套\\会话 目录";
    std::vector<ChatSession> sample;
    sample.push_back(makeRichSession());
    ChatSession emptySession;
    emptySession.permission = "read-only";
    sample.push_back(emptySession);
    ChatSession third;
    third.name = "会话三 — 继续";
    third.workspace = L"D:\\测试\\空 格";
    third.permission = "danger-full-access";
    third.messages.push_back(makeMessage("user", "", ""));
    sample.push_back(third);

    check(!fileExists(mainPath) && !fileExists(parentPath),
          "nested destination and parent start absent");
    std::string error = "stale";
    bool ok = saveAgentSessions(mainPath, sample, error);
    check(ok && error.empty(), "first save creates parent directories and succeeds");
    check(fileExists(parentPath), "deep Chinese parent directory was created");
    check(noTemporaryFile(mainPath), "successful first save leaves no temp");

    std::vector<ChatSession> loaded;
    error = "stale";
    ok = loadAgentSessions(mainPath, loaded, error);
    check(ok && error.empty(), "load valid session store succeeds");
    check(sameSessions(sample, loaded),
          "round-trip preserves all fields, order, Chinese UTF-8, emoji and embedded NUL");
    if (!sameSessions(sample, loaded))
        std::printf("  details: input=%lu output=%lu\n",
                    static_cast<unsigned long>(sample.size()),
                    static_cast<unsigned long>(loaded.size()));

    std::vector<unsigned char> baseBytes;
    check(readWholeFile(mainPath, baseBytes) && baseBytes.size() > AGENT_SESSIONS_HEADER_BYTES,
          "saved file is readable binary data");
    const bool headerOk = baseBytes.size() >= AGENT_SESSIONS_HEADER_BYTES &&
        std::string(reinterpret_cast<const char*>(&baseBytes[0]), 8) == "W7ASESS1" &&
        agentSessionsReadU32(&baseBytes[8]) == AGENT_SESSIONS_FORMAT_VERSION;
    check(headerOk, "file begins with magic W7ASESS1 and format version 2");

    // Rewriting an existing destination exercises the replace path.
    std::vector<ChatSession> replacement = sample;
    replacement[0].name += "（已更新）";
    replacement[0].messages.push_back(makeMessage("assistant", "追加的一条消息", "raw-追加"));
    error = "stale";
    ok = saveAgentSessions(mainPath, replacement, error);
    check(ok && error.empty(), "atomic overwrite of an existing store succeeds");
    loaded.clear();
    ok = loadAgentSessions(mainPath, loaded, error);
    check(ok && sameSessions(replacement, loaded) && noTemporaryFile(mainPath),
          "overwritten store round-trips and leaves no temp");
    // Restore the base fixture for corruption tests.
    check(saveAgentSessions(mainPath, sample, error) &&
          readWholeFile(mainPath, baseBytes) && noTemporaryFile(mainPath),
          "base fixture restored for corruption tests");

    std::wstring invalidPath = root + L"\\invalid.dat";
    std::vector<ChatSession> empty;
    check(saveAgentSessions(root + L"\\empty.dat", empty, error) &&
          loadAgentSessions(root + L"\\empty.dat", loaded, error) && loaded.empty(),
          "empty conversation list round-trips");

    std::vector<ChatSession> untouched(1);
    untouched[0].name = "sentinel";
    error = "stale";
    ok = loadAgentSessions(root + L"\\does-not-exist.dat", untouched, error);
    check(!ok && !error.empty() && untouched.size() == 1 &&
          untouched[0].name == "sentinel",
          "missing file reports an error and leaves output untouched");

    const std::wstring corruptPath = root + L"\\corrupt.dat";
    std::vector<unsigned char> bad = baseBytes;
    bad[0] = static_cast<unsigned char>('X');
    expectRejected(corruptPath, bad, "corrupt magic is rejected", "magic");
    bad = baseBytes;
    agentSessionsPutU32(&bad[8], AGENT_SESSIONS_FORMAT_VERSION + 1);
    expectRejected(corruptPath, bad, "unsupported version is rejected", "version");
    bad = baseBytes;
    bad.back() ^= 0x01;
    expectRejected(corruptPath, bad, "corrupt payload byte fails checksum", "checksum");
    bad = baseBytes;
    bad.resize(AGENT_SESSIONS_HEADER_BYTES - 1);
    expectRejected(corruptPath, bad, "truncated header is rejected", "truncated");
    bad = baseBytes;
    bad.resize(baseBytes.size() - 1);
    expectRejected(corruptPath, bad, "truncated payload is rejected", "length mismatch");
    bad = baseBytes;
    bad.push_back(0);
    expectRejected(corruptPath, bad, "unexpected trailing byte is rejected", "length mismatch");
    bad = baseBytes;
    bad.push_back(0);
    agentSessionsPutU32(&bad[12], static_cast<unsigned int>(
        bad.size() - AGENT_SESSIONS_HEADER_BYTES));
    refreshChecksum(bad);
    expectRejected(corruptPath, bad, "trailing data inside a valid checksum is rejected",
                   "trailing data");
    bad = baseBytes;
    agentSessionsPutU32(&bad[AGENT_SESSIONS_HEADER_BYTES], AGENT_SESSIONS_MAX_COUNT + 1);
    refreshChecksum(bad);
    expectRejected(corruptPath, bad, "load rejects session count above 200", "session count");
    bad = baseBytes;
    agentSessionsPutU32(&bad[12], static_cast<unsigned int>(
        baseBytes.size() - AGENT_SESSIONS_HEADER_BYTES + 4));
    expectRejected(corruptPath, bad, "oversized declared payload length is rejected",
                   "length mismatch");

    // Invalid UTF-8 must be rejected even when the checksum is refreshed.
    ChatSession utf8Session;
    utf8Session.name = "utf8";
    utf8Session.workspace = L"工作区";
    utf8Session.permission = "read-only";
    utf8Session.messages.push_back(makeMessage("unique-user-role", "abc", ""));
    std::vector<ChatSession> utf8Input(1, utf8Session);
    const std::wstring utf8Path = root + L"\\utf8.dat";
    std::string err8;
    check(saveAgentSessions(utf8Path, utf8Input, err8), "UTF-8 corruption fixture saved");
    std::vector<unsigned char> utf8Bytes;
    check(readWholeFile(utf8Path, utf8Bytes), "UTF-8 corruption fixture read");
    const std::string needle = "unique-user-role";
    size_t foundAt = std::string::npos;
    for (size_t i = AGENT_SESSIONS_HEADER_BYTES;
         i + needle.size() <= utf8Bytes.size(); ++i) {
        bool match = true;
        for (size_t k = 0; k < needle.size(); ++k)
            if (utf8Bytes[i + k] != static_cast<unsigned char>(needle[k])) {
                match = false;
                break;
            }
        if (match) {
            foundAt = i;
            break;
        }
    }
    check(foundAt != std::string::npos, "message role bytes located in binary payload");
    if (foundAt != std::string::npos) {
        bad = utf8Bytes;
        bad[foundAt] = 0xFF;
        refreshChecksum(bad);
        expectRejected(corruptPath, bad,
                       "invalid UTF-8 in stored message role is rejected", "invalid UTF-8");
    }

    // Locate per-session counters in a small fixture and tamper with them while
    // keeping a valid checksum, so the reader's own bounds are exercised.
    ChatSession countSession;
    countSession.name = "x";
    countSession.workspace = L"y";
    countSession.permission = "read-only";
    countSession.messages.push_back(makeMessage("user", "", ""));
    std::vector<ChatSession> countInput(1, countSession);
    const std::wstring countPath = root + L"\\counts.dat";
    check(saveAgentSessions(countPath, countInput, err8) &&
          readWholeFile(countPath, utf8Bytes),
          "counter corruption fixture saved");
    size_t offset = AGENT_SESSIONS_HEADER_BYTES + 4;  // session count
    unsigned int fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip name
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip workspace
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip permission
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip error
    const size_t messageCountOffset = offset;
    offset += 4;  // message count
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    const size_t roleLengthOffset = offset;
    offset += 4 + fieldLength;  // skip role
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip content
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip raw
    fieldLength = agentSessionsReadU32(&utf8Bytes[offset]);
    offset += 4 + fieldLength;  // skip reasoning (v2)
    const size_t toolCountOffset = offset;
    bad = utf8Bytes;
    agentSessionsPutU32(&bad[messageCountOffset], AGENT_SESSIONS_MAX_MESSAGES + 1);
    refreshChecksum(bad);
    expectRejected(corruptPath, bad, "load rejects message count above 2000", "message count");
    bad = utf8Bytes;
    agentSessionsPutU32(&bad[toolCountOffset], AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES + 1);
    refreshChecksum(bad);
    expectRejected(corruptPath, bad, "load rejects tool log count above 100", "tool log count");
    bad = utf8Bytes;
    agentSessionsPutU32(&bad[roleLengthOffset], 0xFFFFFFFFu);
    refreshChecksum(bad);
    expectRejected(corruptPath, bad, "hostile string length is rejected before allocation",
                   "too large");

    // Save-side validation: counts at the maximum succeed; maximum + 1 fails.
    std::vector<ChatSession> maxSessions(AGENT_SESSIONS_MAX_COUNT);
    for (size_t i = 0; i < maxSessions.size(); ++i)
        maxSessions[i].name = "s" + std::to_string(static_cast<unsigned long>(i));
    const std::wstring maxSessionsPath = root + L"\\bounds\\max_sessions.dat";
    loaded.clear();
    ok = saveAgentSessions(maxSessionsPath, maxSessions, error) &&
         loadAgentSessions(maxSessionsPath, loaded, error) &&
         sameSessions(maxSessions, loaded) && noTemporaryFile(maxSessionsPath);
    check(ok, "200 sessions are accepted and round-trip");
    std::vector<ChatSession> tooManySessions = maxSessions;
    tooManySessions.push_back(ChatSession());
    expectSaveRejected(tooManySessions, invalidPath, "201 sessions are rejected on save");

    ChatSession maxMessages;
    maxMessages.name = "messages";
    for (unsigned int i = 0; i < AGENT_SESSIONS_MAX_MESSAGES; ++i) {
        const std::string text = "m" + std::to_string(static_cast<unsigned long>(i));
        maxMessages.messages.push_back(makeMessage("user", text, ""));
    }
    std::vector<ChatSession> bound(1, maxMessages);
    const std::wstring maxMessagesPath = root + L"\\bounds\\max_messages.dat";
    loaded.clear();
    ok = saveAgentSessions(maxMessagesPath, bound, error) &&
         loadAgentSessions(maxMessagesPath, loaded, error) &&
         loaded.size() == 1 &&
         loaded[0].messages.size() == AGENT_SESSIONS_MAX_MESSAGES &&
         loaded[0].messages.front().content == "m0" &&
         loaded[0].messages.back().content == "m1999" &&
         noTemporaryFile(maxMessagesPath);
    check(ok, "2000 messages in one session are accepted and round-trip in order");
    bound[0].messages.push_back(makeMessage("user", "m2000", ""));
    expectSaveRejected(bound, invalidPath, "2001 messages in one session are rejected");

    ChatSession maxLog;
    maxLog.name = "tool log";
    for (unsigned int i = 0; i < AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES; ++i)
        maxLog.toolLog.push_back("log" + std::to_string(static_cast<unsigned long>(i)));
    bound.assign(1, maxLog);
    const std::wstring maxLogPath = root + L"\\bounds\\max_tool_log.dat";
    loaded.clear();
    ok = saveAgentSessions(maxLogPath, bound, error) &&
         loadAgentSessions(maxLogPath, loaded, error) &&
         loaded.size() == 1 &&
         loaded[0].toolLog.size() == AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES &&
         loaded[0].toolLog.front() == "log0" &&
         loaded[0].toolLog.back() == "log99" && noTemporaryFile(maxLogPath);
    check(ok, "100 tool log entries are accepted and round-trip in order");
    bound[0].toolLog.push_back("log100");
    expectSaveRejected(bound, invalidPath,
                       "101 tool log entries in one session are rejected");

    // Per-field limits: maximum + 1 must fail before touching the filesystem.
    ChatSession oversized;
    oversized.messages.push_back(Message());
    bound.assign(1, oversized);
    bound[0].name.assign(AGENT_SESSIONS_MAX_NAME_BYTES + 1, 'n');
    expectSaveRejected(bound, invalidPath, "oversized session name is rejected");
    bound.assign(1, oversized);
    bound[0].permission.assign(AGENT_SESSIONS_MAX_PERMISSION_BYTES + 1, 'p');
    expectSaveRejected(bound, invalidPath, "oversized permission is rejected");
    bound.assign(1, oversized);
    bound[0].workspace.assign(AGENT_SESSIONS_MAX_WORKSPACE_BYTES + 1, L'w');
    expectSaveRejected(bound, invalidPath, "oversized wide workspace is rejected");
    bound.assign(1, oversized);
    bound[0].error.assign(AGENT_SESSIONS_MAX_ERROR_BYTES + 1, L'e');
    expectSaveRejected(bound, invalidPath, "oversized wide error is rejected");
    bound.assign(1, oversized);
    bound[0].messages[0].role.assign(AGENT_SESSIONS_MAX_ROLE_BYTES + 1, 'r');
    expectSaveRejected(bound, invalidPath, "oversized message role is rejected");
    bound.assign(1, oversized);
    bound[0].messages[0].content.assign(AGENT_SESSIONS_MAX_MESSAGE_BYTES + 1, 'c');
    expectSaveRejected(bound, invalidPath, "oversized message content is rejected");
    bound.assign(1, oversized);
    bound[0].messages[0].raw.assign(AGENT_SESSIONS_MAX_MESSAGE_BYTES + 1, 'j');
    expectSaveRejected(bound, invalidPath, "oversized message raw is rejected");
    bound.assign(1, oversized);
    bound[0].messages[0].reasoning.assign(AGENT_SESSIONS_MAX_MESSAGE_BYTES + 1, 'r');
    expectSaveRejected(bound, invalidPath, "oversized message reasoning is rejected");
    bound.assign(1, oversized);
    bound[0].toolLog.push_back(
        std::string(AGENT_SESSIONS_MAX_TOOL_LOG_BYTES + 1, 't'));
    expectSaveRejected(bound, invalidPath, "oversized tool log entry is rejected");

    // The whole-file cap is checked even when every individual record is valid.
    ChatSession huge;
    for (int i = 0; i < 9; ++i)
        huge.messages.push_back(makeMessage(
            "user", std::string(AGENT_SESSIONS_MAX_MESSAGE_BYTES, 'z'), ""));
    bound.assign(1, huge);
    expectSaveRejected(bound, invalidPath, "payload above the 64 MiB file limit is rejected");

    const std::string invalidBytes("\xC3\x28", 2);
    const std::string overlongBytes("\xC0\xAF", 2);
    bound.assign(1, ChatSession());
    bound[0].name = invalidBytes;
    expectSaveRejected(bound, invalidPath, "save rejects invalid UTF-8 in session name");
    bound.assign(1, ChatSession());
    bound[0].permission = overlongBytes;
    expectSaveRejected(bound, invalidPath, "save rejects overlong UTF-8 in permission");
    bound.assign(1, oversized);
    bound[0].messages[0].content = std::string(1, static_cast<char>(0xFF));
    expectSaveRejected(bound, invalidPath, "save rejects invalid UTF-8 in message content");
    bound.assign(1, oversized);
    bound[0].messages[0].raw = std::string(1, static_cast<char>(0x80));
    expectSaveRejected(bound, invalidPath, "save rejects bare UTF-8 continuation in raw");
    bound.assign(1, oversized);
    bound[0].messages[0].reasoning = std::string(1, static_cast<char>(0xC0));
    expectSaveRejected(bound, invalidPath, "save rejects invalid UTF-8 in message reasoning");
    bound.assign(1, oversized);
    bound[0].toolLog.push_back(std::string("\xC0\xAF", 2));
    expectSaveRejected(bound, invalidPath, "save rejects invalid UTF-8 in tool log");
    bound.assign(1, oversized);
    bound[0].error.assign(1, static_cast<wchar_t>(0xD800));
    expectSaveRejected(bound, invalidPath, "save rejects lone UTF-16 surrogate in error");
    // oversized.messages[0] still holds "user" from count fixture only in copy;
    // the invalid role test uses a fresh session with a nonempty role.
    ChatSession badRole;
    badRole.messages.push_back(makeMessage("r", "", ""));
    badRole.messages[0].role = std::string("\xFF", 1);
    bound.assign(1, badRole);
    expectSaveRejected(bound, invalidPath, "save rejects invalid UTF-8 in message role");

    // Existing v1 conversation files have no reasoning field. They remain
    // readable, and the next save writes them as v2 with empty reasoning.
    ChatSession oldSession;
    oldSession.name = "旧版会话";
    oldSession.workspace = L"旧工作区";
    oldSession.permission = "workspace-write";
    oldSession.error = L"旧错误";
    oldSession.messages.push_back(makeMessage("user", "旧问题", ""));
    oldSession.messages.push_back(makeMessage("assistant", "旧回答", "{\"legacy\":true}"));
    oldSession.toolLog.push_back("旧工具日志");
    std::vector<ChatSession> legacy(1, oldSession);
    const std::wstring legacyPath = root + L"\\legacy_v1.dat";
    check(writeLegacyV1(legacyPath, legacy), "legacy v1 fixture written without reasoning");
    std::vector<ChatSession> legacyLoaded;
    error = "stale";
    ok = loadAgentSessions(legacyPath, legacyLoaded, error);
    check(ok && error.empty() && sameSessions(legacy, legacyLoaded) &&
          legacyLoaded[0].messages[1].reasoning.empty(),
          "legacy v1 store loads with empty reasoning");
    error.clear();
    ok = saveAgentSessions(legacyPath, legacyLoaded, error) &&
         error.empty() && readWholeFile(legacyPath, utf8Bytes) &&
         agentSessionsReadU32(&utf8Bytes[8]) == AGENT_SESSIONS_FORMAT_VERSION;
    check(ok, "saving a loaded v1 store upgrades it to format v2");

    // A failed replacement must leave the old file intact and remove the sibling
    // temp. Holding the destination without FILE_SHARE_DELETE makes the OS
    // replacement fail; after closing the handle the save succeeds.
    const std::wstring lockPath = root + L"\\locked\\sessions.dat";
    std::vector<ChatSession> oldContents(1, makeRichSession());
    std::vector<ChatSession> newContents(1, makeRichSession());
    newContents[0].name = "必须不能覆盖成功";
    newContents[0].messages.push_back(makeMessage("user", "new message", "new raw"));
    check(saveAgentSessions(lockPath, oldContents, error),
          "locked-overwrite fixture was saved");
    const std::vector<unsigned char> oldBytesBefore = [&]() {
        std::vector<unsigned char> bytes;
        readWholeFile(lockPath, bytes);
        return bytes;
    }();
    HANDLE lock = CreateFileW(lockPath.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    check(lock != INVALID_HANDLE_VALUE, "exclusive-delete lock opened on destination");
    std::string replaceError = "stale";
    ok = saveAgentSessions(lockPath, newContents, replaceError);
    std::printf("  observed replace failure: %s\n",
                replaceError.empty() ? "(none)" : replaceError.c_str());
    check(!ok && !replaceError.empty(), "overwrite fails while destination is locked");
    std::vector<unsigned char> oldBytesAfter;
    check(readWholeFile(lockPath, oldBytesAfter) && oldBytesAfter == oldBytesBefore,
          "failed overwrite retains the old file byte-for-byte");
    std::vector<ChatSession> oldLoaded;
    std::string oldError;
    check(loadAgentSessions(lockPath, oldLoaded, oldError) &&
          sameSessions(oldContents, oldLoaded),
          "failed overwrite leaves the old sessions readable");
    check(noTemporaryFile(lockPath), "failed overwrite removes the sibling temp");
    if (lock != INVALID_HANDLE_VALUE) CloseHandle(lock);
    error.clear();
    ok = saveAgentSessions(lockPath, newContents, error) &&
         loadAgentSessions(lockPath, oldLoaded, error) &&
         sameSessions(newContents, oldLoaded) && noTemporaryFile(lockPath);
    check(ok, "save succeeds after the destination lock is released");

    removeTree(root);
    std::printf("Summary: %d passed, %d failed\n", passed, failures);
    return failures == 0 ? 0 : 1;
}
