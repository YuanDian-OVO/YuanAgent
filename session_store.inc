#ifndef W7_AGENT_SESSION_STORE_INCLUDED
#define W7_AGENT_SESSION_STORE_INCLUDED
// Local conversation persistence. The integrator declares Message and
// ChatSession before including this file. Only the fields below are written;
// no API settings or provider credentials are part of the format.
//
//   struct Message { string role, content, raw, reasoning; };
//   struct ChatSession { string name; vector<Message> messages; wstring error;
//                        vector<string> toolLog; wstring workspace; string permission; };
//
// Functions (wide paths, like api_store.inc):
//   bool loadAgentSessions(const wstring& path, vector<ChatSession>& sessions, string& error);
//   bool saveAgentSessions(const wstring& path, const vector<ChatSession>& sessions, string& error);
//
// A missing or invalid file returns false and leaves `sessions` untouched.
// The caller should treat "not found" as an empty first run, but must not
// overwrite a corrupt store silently. Saves create missing parent directories.

#include <windows.h>
#include <climits>
#include <cstddef>
#include <string>
#include <vector>

#ifndef WC_ERR_INVALID_CHARS
#define WC_ERR_INVALID_CHARS 0x00000080
#endif

// Format v2, little-endian:
//   u8[8]  magic "W7ASESS1"; u32 version (=2);
//   u32 payload byte count; u32 CRC-32 of the payload bytes
//   payload: u32 session count, then per session:
//     string name, string workspace, string permission, string error,
//     u32 message count, [string role, string content, string raw, string reasoning] * count,
//     u32 tool log count, [string entry] * count
// v1 is still readable; it has no reasoning string. New writes always use v2.
// A string is u32 byte length followed by UTF-8 bytes (NULs are preserved).
// Wide workspace/error are converted to/from UTF-8. No implicit trailing bytes.
static const unsigned char AGENT_SESSIONS_MAGIC[] = {
    'W', '7', 'A', 'S', 'E', 'S', 'S', '1'
};
static const unsigned int AGENT_SESSIONS_FORMAT_VERSION = 2;
static const unsigned int AGENT_SESSIONS_LEGACY_VERSION = 1;
static const size_t AGENT_SESSIONS_HEADER_BYTES = 20;

static const unsigned int AGENT_SESSIONS_MAX_COUNT = 200;
static const unsigned int AGENT_SESSIONS_MAX_MESSAGES = 2000;
static const unsigned int AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES = 100;

static const size_t AGENT_SESSIONS_MAX_FILE_BYTES = 64u * 1024u * 1024u;
static const size_t AGENT_SESSIONS_MAX_PAYLOAD_BYTES =
    AGENT_SESSIONS_MAX_FILE_BYTES - AGENT_SESSIONS_HEADER_BYTES;
static const size_t AGENT_SESSIONS_MAX_NAME_BYTES = 512u;
static const size_t AGENT_SESSIONS_MAX_ROLE_BYTES = 256u;
static const size_t AGENT_SESSIONS_MAX_MESSAGE_BYTES = 8u * 1024u * 1024u;
static const size_t AGENT_SESSIONS_MAX_TOOL_LOG_BYTES = 8u * 1024u * 1024u;
static const size_t AGENT_SESSIONS_MAX_WORKSPACE_BYTES = 32768u;
static const size_t AGENT_SESSIONS_MAX_ERROR_BYTES = 65536u;
static const size_t AGENT_SESSIONS_MAX_PERMISSION_BYTES = 64u;

static std::string agentSessionsWinError(const char* action, DWORD code) {
    return std::string(action) + " (Win32 error " +
           std::to_string(static_cast<unsigned long>(code)) + ")";
}

static unsigned int agentSessionsCrc32(const unsigned char* data, size_t size) {
    unsigned int table[256];
    for (unsigned int i = 0; i < 256; ++i) {
        unsigned int value = i;
        for (int bit = 0; bit < 8; ++bit)
            value = (value & 1u) ? (0xEDB88320u ^ (value >> 1)) : (value >> 1);
        table[i] = value;
    }
    unsigned int crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i)
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

static unsigned int agentSessionsReadU32(const unsigned char* p) {
    return static_cast<unsigned int>(p[0]) |
           (static_cast<unsigned int>(p[1]) << 8) |
           (static_cast<unsigned int>(p[2]) << 16) |
           (static_cast<unsigned int>(p[3]) << 24);
}

static void agentSessionsPutU32(unsigned char* p, unsigned int value) {
    p[0] = static_cast<unsigned char>(value & 0xFFu);
    p[1] = static_cast<unsigned char>((value >> 8) & 0xFFu);
    p[2] = static_cast<unsigned char>((value >> 16) & 0xFFu);
    p[3] = static_cast<unsigned char>((value >> 24) & 0xFFu);
}

// Strict UTF-8: rejects overlong forms, surrogate code points and values above
// U+10FFFF. Embedded NUL is valid data in this length-prefixed format.
static bool agentSessionsValidUtf8(const std::string& value) {
    const unsigned char* p = reinterpret_cast<const unsigned char*>(value.data());
    const size_t size = value.size();
    size_t i = 0;
    while (i < size) {
        const unsigned char lead = p[i];
        if (lead <= 0x7F) {
            ++i;
            continue;
        }
        size_t continuation = 0;
        unsigned char low = 0x80;
        unsigned char high = 0xBF;
        if (lead >= 0xC2 && lead <= 0xDF) {
            continuation = 1;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            continuation = 2;
            if (lead == 0xE0) low = 0xA0;
            if (lead == 0xED) high = 0x9F;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            continuation = 3;
            if (lead == 0xF0) low = 0x90;
            if (lead == 0xF4) high = 0x8F;
        } else {
            return false;
        }
        if (size - i <= continuation) return false;
        for (size_t k = 1; k <= continuation; ++k) {
            const unsigned char next = p[i + k];
            if (k == 1) {
                if (next < low || next > high) return false;
            } else if (next < 0x80 || next > 0xBF) {
                return false;
            }
        }
        i += continuation + 1;
    }
    return true;
}

static bool agentSessionsWideToUtf8(const std::wstring& value, size_t limit,
                                    const char* label, std::string& out,
                                    std::string& error) {
    out.clear();
    if (value.size() > limit || value.size() > static_cast<size_t>(INT_MAX)) {
        error = std::string("session store field too large: ") + label;
        return false;
    }
    if (value.empty()) return true;
    const int sourceLength = static_cast<int>(value.size());
    const int required = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS,
                                             &value[0], sourceLength, NULL, 0,
                                             NULL, NULL);
    if (required <= 0) {
        error = std::string("invalid UTF-16 in session store field: ") + label;
        return false;
    }
    if (static_cast<size_t>(required) > limit) {
        error = std::string("session store field too large: ") + label;
        return false;
    }
    out.resize(static_cast<size_t>(required));
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, &value[0],
                            sourceLength, &out[0], required, NULL, NULL) != required) {
        out.clear();
        error = std::string("cannot encode session store field: ") + label;
        return false;
    }
    return true;
}

static bool agentSessionsUtf8ToWide(const std::string& value, std::wstring& out) {
    out.clear();
    if (value.empty()) return true;
    if (value.size() > static_cast<size_t>(INT_MAX)) return false;
    const int sourceLength = static_cast<int>(value.size());
    const int required = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
                                             &value[0], sourceLength, NULL, 0);
    if (required <= 0) return false;
    out.resize(static_cast<size_t>(required));
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, &value[0],
                            sourceLength, &out[0], required) != required) {
        out.clear();
        return false;
    }
    return true;
}

static bool agentSessionsAppendU32(std::vector<unsigned char>& out,
                                   unsigned int value, std::string& error) {
    if (out.size() > AGENT_SESSIONS_MAX_PAYLOAD_BYTES ||
        AGENT_SESSIONS_MAX_PAYLOAD_BYTES - out.size() < 4) {
        error = "session store exceeds the 64 MiB file limit";
        return false;
    }
    unsigned char encoded[4];
    agentSessionsPutU32(encoded, value);
    out.insert(out.end(), encoded, encoded + 4);
    return true;
}

static bool agentSessionsAppendString(std::vector<unsigned char>& out,
                                      const std::string& value, size_t limit,
                                      const char* label, std::string& error) {
    if (value.size() > limit) {
        error = std::string("session store field too large: ") + label;
        return false;
    }
    if (!agentSessionsValidUtf8(value)) {
        error = std::string("invalid UTF-8 in session store field: ") + label;
        return false;
    }
    if (out.size() > AGENT_SESSIONS_MAX_PAYLOAD_BYTES ||
        AGENT_SESSIONS_MAX_PAYLOAD_BYTES - out.size() < 4 ||
        value.size() > AGENT_SESSIONS_MAX_PAYLOAD_BYTES - out.size() - 4) {
        error = "session store exceeds the 64 MiB file limit";
        return false;
    }
    if (!agentSessionsAppendU32(out, static_cast<unsigned int>(value.size()), error))
        return false;
    out.insert(out.end(), value.begin(), value.end());
    return true;
}

static bool agentSessionsAppendWide(std::vector<unsigned char>& out,
                                    const std::wstring& value, size_t limit,
                                    const char* label, std::string& error) {
    std::string encoded;
    if (!agentSessionsWideToUtf8(value, limit, label, encoded, error)) return false;
    return agentSessionsAppendString(out, encoded, limit, label, error);
}

struct AgentSessionStoreReader {
    const unsigned char* data;
    size_t size;
    size_t pos;
    std::string error;

    AgentSessionStoreReader(const unsigned char* bytes, size_t bytesSize)
        : data(bytes), size(bytesSize), pos(0) {}

    bool fail(const std::string& message) {
        if (error.empty()) error = message;
        return false;
    }

    bool readU32(unsigned int& value) {
        if (size - pos < 4) return fail("truncated session record");
        value = agentSessionsReadU32(data + pos);
        pos += 4;
        return true;
    }

    bool readString(size_t limit, const char* label, std::string& out) {
        unsigned int length = 0;
        if (!readU32(length)) return false;
        if (static_cast<size_t>(length) > limit)
            return fail(std::string("session store field too large: ") + label);
        if (size - pos < length) return fail("truncated session record");
        out.assign(reinterpret_cast<const char*>(data + pos),
                   static_cast<size_t>(length));
        if (!agentSessionsValidUtf8(out))
            return fail(std::string("invalid UTF-8 in session store field: ") + label);
        pos += length;
        return true;
    }

    bool readWide(size_t limit, const char* label, std::wstring& out) {
        unsigned int length = 0;
        if (!readU32(length)) return false;
        if (static_cast<size_t>(length) > limit)
            return fail(std::string("session store field too large: ") + label);
        if (size - pos < length) return fail("truncated session record");
        std::string encoded(reinterpret_cast<const char*>(data + pos),
                            static_cast<size_t>(length));
        if (!agentSessionsValidUtf8(encoded))
            return fail(std::string("invalid UTF-8 in session store field: ") + label);
        if (!agentSessionsUtf8ToWide(encoded, out))
            return fail(std::string("cannot decode session store field: ") + label);
        pos += length;
        return true;
    }
};

static bool agentSessionsEncodePayload(const std::vector<ChatSession>& sessions,
                                       std::vector<unsigned char>& payload,
                                       std::string& error) {
    payload.clear();
    if (sessions.size() > AGENT_SESSIONS_MAX_COUNT) {
        error = "too many sessions (maximum 200)";
        return false;
    }
    if (!agentSessionsAppendU32(payload, static_cast<unsigned int>(sessions.size()), error))
        return false;
    for (size_t i = 0; i < sessions.size(); ++i) {
        const ChatSession& session = sessions[i];
        if (!agentSessionsAppendString(payload, session.name, AGENT_SESSIONS_MAX_NAME_BYTES,
                                       "session name", error) ||
            !agentSessionsAppendWide(payload, session.workspace,
                                     AGENT_SESSIONS_MAX_WORKSPACE_BYTES, "workspace", error) ||
            !agentSessionsAppendString(payload, session.permission,
                                       AGENT_SESSIONS_MAX_PERMISSION_BYTES, "permission", error) ||
            !agentSessionsAppendWide(payload, session.error,
                                     AGENT_SESSIONS_MAX_ERROR_BYTES, "error", error))
            return false;
        if (session.messages.size() > AGENT_SESSIONS_MAX_MESSAGES) {
            error = "too many messages in a session (maximum 2000)";
            return false;
        }
        if (!agentSessionsAppendU32(payload, static_cast<unsigned int>(session.messages.size()),
                                    error))
            return false;
        for (size_t j = 0; j < session.messages.size(); ++j) {
            const Message& message = session.messages[j];
            if (!agentSessionsAppendString(payload, message.role, AGENT_SESSIONS_MAX_ROLE_BYTES,
                                           "message role", error) ||
                !agentSessionsAppendString(payload, message.content,
                                           AGENT_SESSIONS_MAX_MESSAGE_BYTES, "message content",
                                           error) ||
                !agentSessionsAppendString(payload, message.raw, AGENT_SESSIONS_MAX_MESSAGE_BYTES,
                                           "message raw", error) ||
                !agentSessionsAppendString(payload, message.reasoning,
                                           AGENT_SESSIONS_MAX_MESSAGE_BYTES,
                                           "message reasoning", error))
                return false;
        }
        if (session.toolLog.size() > AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES) {
            error = "too many tool log entries in a session (maximum 100)";
            return false;
        }
        if (!agentSessionsAppendU32(payload, static_cast<unsigned int>(session.toolLog.size()),
                                    error))
            return false;
        for (size_t j = 0; j < session.toolLog.size(); ++j)
            if (!agentSessionsAppendString(payload, session.toolLog[j],
                                           AGENT_SESSIONS_MAX_TOOL_LOG_BYTES,
                                           "tool log entry", error))
                return false;
    }
    return true;
}

static bool agentSessionsParsePayload(const unsigned char* data, size_t size,
                                      unsigned int version,
                                      std::vector<ChatSession>& sessions,
                                      std::string& error) {
    AgentSessionStoreReader reader(data, size);
    unsigned int sessionCount = 0;
    if (!reader.readU32(sessionCount)) {
        error = reader.error;
        return false;
    }
    if (sessionCount > AGENT_SESSIONS_MAX_COUNT) {
        error = "session count exceeds limit (maximum 200)";
        return false;
    }
    std::vector<ChatSession> parsed;
    parsed.reserve(sessionCount);
    for (unsigned int i = 0; i < sessionCount; ++i) {
        parsed.push_back(ChatSession());
        ChatSession& session = parsed.back();
        if (!reader.readString(AGENT_SESSIONS_MAX_NAME_BYTES, "session name", session.name) ||
            !reader.readWide(AGENT_SESSIONS_MAX_WORKSPACE_BYTES, "workspace", session.workspace) ||
            !reader.readString(AGENT_SESSIONS_MAX_PERMISSION_BYTES, "permission",
                               session.permission) ||
            !reader.readWide(AGENT_SESSIONS_MAX_ERROR_BYTES, "error", session.error)) {
            error = reader.error;
            return false;
        }
        unsigned int messageCount = 0;
        if (!reader.readU32(messageCount)) {
            error = reader.error;
            return false;
        }
        if (messageCount > AGENT_SESSIONS_MAX_MESSAGES) {
            error = "message count exceeds limit (maximum 2000 per session)";
            return false;
        }
        // A message needs at least three (v1) or four (v2) four-byte lengths. Bounding the
        // reservation by remaining bytes prevents tiny hostile files reserving
        // the maximum vector size.
        size_t possible = (reader.size - reader.pos) /
                          (version == AGENT_SESSIONS_LEGACY_VERSION ? 12u : 16u);
        session.messages.reserve(messageCount < possible ? messageCount : possible);
        for (unsigned int j = 0; j < messageCount; ++j) {
            session.messages.push_back(Message());
            Message& message = session.messages.back();
            if (!reader.readString(AGENT_SESSIONS_MAX_ROLE_BYTES, "message role",
                                   message.role) ||
                !reader.readString(AGENT_SESSIONS_MAX_MESSAGE_BYTES, "message content",
                                   message.content) ||
                !reader.readString(AGENT_SESSIONS_MAX_MESSAGE_BYTES, "message raw",
                                   message.raw) ||
                (version != AGENT_SESSIONS_LEGACY_VERSION &&
                 !reader.readString(AGENT_SESSIONS_MAX_MESSAGE_BYTES, "message reasoning",
                                    message.reasoning))) {
                error = reader.error;
                return false;
            }
        }
        unsigned int toolLogCount = 0;
        if (!reader.readU32(toolLogCount)) {
            error = reader.error;
            return false;
        }
        if (toolLogCount > AGENT_SESSIONS_MAX_TOOL_LOG_ENTRIES) {
            error = "tool log count exceeds limit (maximum 100 per session)";
            return false;
        }
        possible = (reader.size - reader.pos) / 4;
        session.toolLog.reserve(toolLogCount < possible ? toolLogCount : possible);
        for (unsigned int j = 0; j < toolLogCount; ++j) {
            std::string entry;
            if (!reader.readString(AGENT_SESSIONS_MAX_TOOL_LOG_BYTES, "tool log entry",
                                   entry)) {
                error = reader.error;
                return false;
            }
            session.toolLog.push_back(entry);
        }
    }
    if (reader.pos != reader.size) {
        error = "unexpected trailing data in session record";
        return false;
    }
    sessions.swap(parsed);
    return true;
}

static bool agentSessionsReadFile(const std::wstring& path,
                                  std::vector<unsigned char>& bytes,
                                  std::string& error) {
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = agentSessionsWinError("cannot open session store", GetLastError());
        return false;
    }
    LARGE_INTEGER fileSize;
    if (!GetFileSizeEx(file, &fileSize)) {
        DWORD sizeError = GetLastError();
        CloseHandle(file);
        error = agentSessionsWinError("cannot inspect session store", sizeError);
        return false;
    }
    if (fileSize.QuadPart > static_cast<LONGLONG>(AGENT_SESSIONS_MAX_FILE_BYTES)) {
        CloseHandle(file);
        error = "session store exceeds the 64 MiB file limit";
        return false;
    }
    if (fileSize.QuadPart < static_cast<LONGLONG>(AGENT_SESSIONS_HEADER_BYTES)) {
        CloseHandle(file);
        error = "session store is truncated";
        return false;
    }
    bytes.resize(static_cast<size_t>(fileSize.QuadPart));
    size_t offset = 0;
    bool ok = true;
    DWORD readError = 0;
    while (offset < bytes.size()) {
        size_t remaining = bytes.size() - offset;
        DWORD chunk = static_cast<DWORD>(remaining > 16u * 1024u * 1024u
                                             ? 16u * 1024u * 1024u
                                             : remaining);
        DWORD read = 0;
        if (!ReadFile(file, &bytes[offset], chunk, &read, NULL) || read == 0) {
            readError = GetLastError();
            ok = false;
            break;
        }
        offset += read;
    }
    CloseHandle(file);
    if (!ok) {
        bytes.clear();
        error = agentSessionsWinError("cannot read session store",
                                      readError ? readError : ERROR_READ_FAULT);
        return false;
    }
    return true;
}

static bool agentSessionsEnsureDirectory(const std::wstring& rawDirectory,
                                         std::string& error);
static bool agentSessionsWriteAtomic(const std::wstring& path,
                                     const std::vector<unsigned char>& fileData,
                                     std::string& error);

static bool saveAgentSessions(const std::wstring& path,
                              const std::vector<ChatSession>& sessions,
                              std::string& error) {
    error.clear();
    if (path.empty() || path.find(L'\0') != std::wstring::npos ||
        path[path.size() - 1] == L'\\' || path[path.size() - 1] == L'/') {
        error = "session store path is empty or ends with a directory separator";
        return false;
    }

    std::vector<unsigned char> payload;
    if (!agentSessionsEncodePayload(sessions, payload, error)) return false;

    std::vector<unsigned char> fileData(AGENT_SESSIONS_HEADER_BYTES + payload.size());
    for (size_t i = 0; i < sizeof(AGENT_SESSIONS_MAGIC); ++i)
        fileData[i] = AGENT_SESSIONS_MAGIC[i];
    agentSessionsPutU32(&fileData[8], AGENT_SESSIONS_FORMAT_VERSION);
    agentSessionsPutU32(&fileData[12], static_cast<unsigned int>(payload.size()));
    agentSessionsPutU32(&fileData[16],
        agentSessionsCrc32(payload.empty() ? NULL : &payload[0], payload.size()));
    for (size_t i = 0; i < payload.size(); ++i)
        fileData[AGENT_SESSIONS_HEADER_BYTES + i] = payload[i];

    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring parent = path.substr(0, slash);
        if (!parent.empty() && !agentSessionsEnsureDirectory(parent, error)) return false;
    }
    DWORD destinationAttributes = GetFileAttributesW(path.c_str());
    if (destinationAttributes != INVALID_FILE_ATTRIBUTES &&
        (destinationAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        error = "session store path is a directory";
        return false;
    }
    return agentSessionsWriteAtomic(path, fileData, error);
}

static bool loadAgentSessions(const std::wstring& path,
                              std::vector<ChatSession>& sessions,
                              std::string& error) {
    error.clear();
    if (path.empty() || path.find(L'\0') != std::wstring::npos) {
        error = "session store path is empty";
        return false;
    }
    std::vector<unsigned char> bytes;
    if (!agentSessionsReadFile(path, bytes, error)) return false;
    for (size_t i = 0; i < sizeof(AGENT_SESSIONS_MAGIC); ++i) {
        if (bytes[i] != AGENT_SESSIONS_MAGIC[i]) {
            error = "invalid session store header (magic mismatch)";
            return false;
        }
    }
    const unsigned int version = agentSessionsReadU32(&bytes[8]);
    if (version != AGENT_SESSIONS_FORMAT_VERSION &&
        version != AGENT_SESSIONS_LEGACY_VERSION) {
        error = "unsupported session store version";
        return false;
    }
    const unsigned int payloadBytes = agentSessionsReadU32(&bytes[12]);
    const size_t actualPayloadBytes = bytes.size() - AGENT_SESSIONS_HEADER_BYTES;
    if (static_cast<size_t>(payloadBytes) != actualPayloadBytes) {
        error = "session store length mismatch (truncated or trailing data)";
        return false;
    }
    const unsigned char* payload = &bytes[AGENT_SESSIONS_HEADER_BYTES];
    if (agentSessionsReadU32(&bytes[16]) !=
        agentSessionsCrc32(payload, actualPayloadBytes)) {
        error = "session store checksum mismatch";
        return false;
    }
    return agentSessionsParsePayload(payload, actualPayloadBytes, version, sessions, error);
}

static bool agentSessionsEnsureDirectory(const std::wstring& rawDirectory,
                                         std::string& error) {
    if (rawDirectory.empty()) return true;
    std::wstring directory = rawDirectory;
    if (directory.size() == 2 && directory[1] == L':') directory += L'\\';
    while (directory.size() > 1 &&
           (directory[directory.size() - 1] == L'\\' ||
            directory[directory.size() - 1] == L'/')) {
        if (directory.size() == 3 && directory[1] == L':') break;
        directory.erase(directory.size() - 1);
    }
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) return true;
        error = "parent path exists but is not a directory";
        return false;
    }
    DWORD attributesError = GetLastError();
    if (attributesError != ERROR_FILE_NOT_FOUND &&
        attributesError != ERROR_PATH_NOT_FOUND) {
        error = agentSessionsWinError("cannot inspect session store directory",
                                      attributesError);
        return false;
    }
    size_t slash = directory.find_last_of(L"\\/");
    if (slash != std::wstring::npos) {
        std::wstring parent = directory.substr(0, slash);
        if (!parent.empty() && !agentSessionsEnsureDirectory(parent, error)) return false;
    }
    if (!CreateDirectoryW(directory.c_str(), NULL)) {
        DWORD createError = GetLastError();
        if (createError != ERROR_ALREADY_EXISTS) {
            error = agentSessionsWinError("cannot create session store directory",
                                          createError);
            return false;
        }
        attributes = GetFileAttributesW(directory.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES ||
            (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            error = "session store parent path is not a directory";
            return false;
        }
    }
    return true;
}

static bool agentSessionsWriteAtomic(const std::wstring& path,
                                     const std::vector<unsigned char>& fileData,
                                     std::string& error) {
    const std::wstring temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = agentSessionsWinError("cannot create temporary session store",
                                      GetLastError());
        return false;
    }
    size_t offset = 0;
    bool ok = true;
    DWORD writeError = 0;
    while (offset < fileData.size()) {
        size_t remaining = fileData.size() - offset;
        DWORD chunk = static_cast<DWORD>(remaining > 16u * 1024u * 1024u
                                             ? 16u * 1024u * 1024u
                                             : remaining);
        DWORD written = 0;
        if (!WriteFile(file, &fileData[offset], chunk, &written, NULL) ||
            written == 0) {
            writeError = GetLastError();
            if (writeError == 0) writeError = ERROR_WRITE_FAULT;
            ok = false;
            break;
        }
        offset += written;
    }
    if (ok && !FlushFileBuffers(file)) {
        writeError = GetLastError();
        ok = false;
    }
    if (!CloseHandle(file) && ok) {
        writeError = GetLastError();
        ok = false;
    }
    if (!ok) {
        DeleteFileW(temporary.c_str());
        error = agentSessionsWinError("cannot write temporary session store",
                                      writeError ? writeError : ERROR_WRITE_FAULT);
        return false;
    }

    // Preferred path: atomic rename/replace with write-through. If it fails,
    // ReplaceFileW can still succeed when the destination already exists.
    if (MoveFileExW(temporary.c_str(), path.c_str(),
                    MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    const DWORD moveError = GetLastError();
    DWORD replaceError = 0;
    bool triedReplace = false;
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES &&
        (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        triedReplace = true;
        if (ReplaceFileW(path.c_str(), temporary.c_str(), NULL,
                         REPLACEFILE_WRITE_THROUGH, NULL, NULL))
            return true;
        replaceError = GetLastError();
    }
    DeleteFileW(temporary.c_str());
    error = "cannot replace session store (MoveFileEx error " +
            std::to_string(static_cast<unsigned long>(moveError));
    if (triedReplace)
        error += ", ReplaceFile error " +
                 std::to_string(static_cast<unsigned long>(replaceError));
    error += ")";
    return false;
}

#endif // W7_AGENT_SESSION_STORE_INCLUDED
