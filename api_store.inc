// API settings stored for the current Windows user with DPAPI.
// Included by yuanagent.cpp after the standard headers.

#include <wincrypt.h>

#pragma comment(lib, "crypt32.lib")

struct AgentApiSettings {
    std::string apiKey;
    std::string baseUrl;
    std::string model;
    std::string protocol; // Empty means auto for settings written by older builds.
};

static const unsigned char AGENT_CONFIG_MAGIC[] = {'W', '7', 'A', 'P', 'I', '0', '1'};
static const size_t AGENT_CONFIG_MAGIC_SIZE = sizeof(AGENT_CONFIG_MAGIC);
static const DWORD AGENT_CONFIG_MAX_FILE = 128 * 1024;

static void agentConfigAppendU32(std::vector<unsigned char>& out, unsigned int value) {
    out.push_back((unsigned char)(value & 0xff));
    out.push_back((unsigned char)((value >> 8) & 0xff));
    out.push_back((unsigned char)((value >> 16) & 0xff));
    out.push_back((unsigned char)((value >> 24) & 0xff));
}

static void agentConfigAppendField(std::vector<unsigned char>& out, const std::string& value) {
    agentConfigAppendU32(out, (unsigned int)value.size());
    out.insert(out.end(), value.begin(), value.end());
}

static bool agentConfigReadField(const std::vector<unsigned char>& data, size_t& p,
                                 size_t limit, std::string& out) {
    if (p + 4 > data.size()) return false;
    unsigned int length = (unsigned int)data[p] |
        ((unsigned int)data[p + 1] << 8) |
        ((unsigned int)data[p + 2] << 16) |
        ((unsigned int)data[p + 3] << 24);
    p += 4;
    if (length > limit || p + length > data.size()) return false;
    out.assign(data.begin() + p, data.begin() + p + length);
    p += length;
    return true;
}

static void agentConfigWipe(std::vector<unsigned char>& data) {
    if (!data.empty()) SecureZeroMemory(&data[0], data.size());
    data.clear();
}

static bool agentConfigDirectory(std::wstring& directory, DWORD& error) {
    error = 0;
    std::vector<wchar_t> overridePath(32768, L'\0');
    DWORD overrideLength = GetEnvironmentVariableW(L"AGENT_CONFIG_DIR",
                                                  &overridePath[0], 32768);
    if (overrideLength > 0 && overrideLength < 32768) {
        directory.assign(&overridePath[0], overrideLength);
        while (directory.size() > 3 &&
               (directory[directory.size() - 1] == L'\\' || directory[directory.size() - 1] == L'/'))
            directory.erase(directory.size() - 1);
    } else {
        wchar_t appData[MAX_PATH] = {0};
        HRESULT hr = SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE,
                                      NULL, SHGFP_TYPE_CURRENT, appData);
        if (FAILED(hr) || appData[0] == 0) {
            std::vector<wchar_t> envPath(32768, L'\0');
            DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", &envPath[0], 32768);
            if (length == 0 || length >= 32768) {
                length = GetEnvironmentVariableW(L"APPDATA", &envPath[0], 32768);
            }
            if (length == 0 || length >= 32768) {
                error = ERROR_ENVVAR_NOT_FOUND;
                return false;
            }
            appData[0] = 0;
            directory.assign(&envPath[0], length);
        } else {
            directory = appData;
        }
        // Keep the original directory so existing installations retain their
        // encrypted API settings after the project was renamed to YuanAgent.
        directory += L"\\Win7DeepSeekAgent";
    }
    if (!directory.empty() && directory.find(L'\\') == std::wstring::npos &&
        directory.find(L'/') == std::wstring::npos) {
        error = ERROR_BAD_PATHNAME;
        return false;
    }
    if (!CreateDirectoryW(directory.c_str(), NULL)) {
        DWORD createdError = GetLastError();
        if (createdError != ERROR_ALREADY_EXISTS) {
            error = createdError;
            return false;
        }
    }
    DWORD attrs = GetFileAttributesW(directory.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        error = attrs == INVALID_FILE_ATTRIBUTES ? GetLastError() : ERROR_DIRECTORY;
        return false;
    }
    return true;
}

static bool agentConfigFile(std::wstring& file, DWORD& error) {
    std::wstring directory;
    if (!agentConfigDirectory(directory, error)) return false;
    file = directory + L"\\settings.dat";
    return true;
}

static bool saveAgentSettings(const AgentApiSettings& settings, DWORD* errorOut) {
    DWORD localError = 0;
    if (errorOut) *errorOut = 0;
    if (settings.apiKey.empty() || settings.apiKey.size() > 8192 ||
        settings.baseUrl.empty() || settings.baseUrl.size() > 2048 ||
        settings.model.empty() || settings.model.size() > 256 ||
        settings.protocol.size() > 64) {
        if (errorOut) *errorOut = ERROR_INVALID_PARAMETER;
        return false;
    }
    std::vector<unsigned char> plain;
    plain.reserve(16 + settings.apiKey.size() + settings.baseUrl.size() + settings.model.size());
    agentConfigAppendField(plain, settings.apiKey);
    agentConfigAppendField(plain, settings.baseUrl);
    agentConfigAppendField(plain, settings.model);
    agentConfigAppendField(plain, settings.protocol);
    DATA_BLOB input;
    input.cbData = (DWORD)plain.size();
    input.pbData = &plain[0];
    DATA_BLOB encrypted;
    ZeroMemory(&encrypted, sizeof(encrypted));
    static const wchar_t* description = L"YuanAgent API settings";
    BOOL protectedOk = CryptProtectData(&input, description, NULL, NULL, NULL,
                                         CRYPTPROTECT_UI_FORBIDDEN, &encrypted);
    localError = protectedOk ? 0 : GetLastError();
    agentConfigWipe(plain);
    if (!protectedOk) {
        if (errorOut) *errorOut = localError;
        return false;
    }
    std::vector<unsigned char> fileData;
    fileData.insert(fileData.end(), AGENT_CONFIG_MAGIC,
                    AGENT_CONFIG_MAGIC + AGENT_CONFIG_MAGIC_SIZE);
    fileData.insert(fileData.end(), encrypted.pbData, encrypted.pbData + encrypted.cbData);
    SecureZeroMemory(encrypted.pbData, encrypted.cbData);
    LocalFree(encrypted.pbData);

    std::wstring path;
    if (!agentConfigFile(path, localError)) {
        agentConfigWipe(fileData);
        if (errorOut) *errorOut = localError;
        return false;
    }
    std::wstring temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        localError = GetLastError();
        agentConfigWipe(fileData);
        if (errorOut) *errorOut = localError;
        return false;
    }
    DWORD written = 0;
    BOOL wrote = WriteFile(file, &fileData[0], (DWORD)fileData.size(), &written, NULL);
    if (!wrote || written != (DWORD)fileData.size()) localError = wrote ? ERROR_WRITE_FAULT : GetLastError();
    if (localError == 0 && !FlushFileBuffers(file)) localError = GetLastError();
    CloseHandle(file);
    agentConfigWipe(fileData);
    if (localError == 0 &&
        !MoveFileExW(temporary.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        localError = GetLastError();
    }
    if (localError != 0) {
        DeleteFileW(temporary.c_str());
        if (errorOut) *errorOut = localError;
        return false;
    }
    return true;
}

// Returns true when no stored configuration exists (exists=false), or when
// an existing file was decrypted and parsed successfully.
static bool loadAgentSettings(AgentApiSettings& settings, bool& exists, DWORD& error) {
    exists = false;
    error = 0;
    std::wstring path;
    if (!agentConfigFile(path, error)) return false;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD openError = GetLastError();
        if (openError == ERROR_FILE_NOT_FOUND || openError == ERROR_PATH_NOT_FOUND) return true;
        error = openError;
        return false;
    }
    exists = true;
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 ||
        size.QuadPart > (LONGLONG)AGENT_CONFIG_MAX_FILE) {
        CloseHandle(file);
        error = ERROR_FILE_INVALID;
        return false;
    }
    std::vector<unsigned char> fileData((size_t)size.QuadPart);
    DWORD read = 0;
    BOOL readOk = ReadFile(file, &fileData[0], (DWORD)fileData.size(), &read, NULL);
    DWORD closeError = GetLastError();
    CloseHandle(file);
    if (!readOk || read != (DWORD)fileData.size()) {
        error = readOk ? ERROR_READ_FAULT : closeError;
        return false;
    }
    if (fileData.size() <= AGENT_CONFIG_MAGIC_SIZE ||
        !std::equal(AGENT_CONFIG_MAGIC, AGENT_CONFIG_MAGIC + AGENT_CONFIG_MAGIC_SIZE,
                    fileData.begin())) {
        error = ERROR_INVALID_DATA;
        return false;
    }
    DATA_BLOB input;
    input.cbData = (DWORD)(fileData.size() - AGENT_CONFIG_MAGIC_SIZE);
    input.pbData = &fileData[AGENT_CONFIG_MAGIC_SIZE];
    DATA_BLOB decrypted;
    ZeroMemory(&decrypted, sizeof(decrypted));
    BOOL unprotectedOk = CryptUnprotectData(&input, NULL, NULL, NULL, NULL,
                                             CRYPTPROTECT_UI_FORBIDDEN, &decrypted);
    if (!unprotectedOk) {
        error = GetLastError();
        return false;
    }
    bool parsed = decrypted.pbData != NULL && decrypted.cbData > 0;
    std::vector<unsigned char> plain;
    if (parsed) {
        plain.assign(decrypted.pbData, decrypted.pbData + decrypted.cbData);
        SecureZeroMemory(decrypted.pbData, decrypted.cbData);
    }
    LocalFree(decrypted.pbData);
    std::string key, baseUrl, model, protocol;
    size_t p = 0;
    parsed = parsed && agentConfigReadField(plain, p, 8192, key) &&
        agentConfigReadField(plain, p, 2048, baseUrl) &&
        agentConfigReadField(plain, p, 256, model) &&
        !key.empty() && !baseUrl.empty() && !model.empty();
    // Builds before protocol support wrote exactly three fields. Treat those
    // credentials as auto-detect without forcing the user to enter the key again.
    if (parsed && p < plain.size())
        parsed = agentConfigReadField(plain, p, 64, protocol);
    parsed = parsed && p == plain.size();
    agentConfigWipe(plain);
    if (!parsed) {
        error = ERROR_INVALID_DATA;
        return false;
    }
    settings.apiKey = key;
    settings.baseUrl = baseUrl;
    settings.model = model;
    settings.protocol = protocol;
    return true;
}

static bool removeAgentSettings(DWORD* errorOut) {
    DWORD localError = 0;
    if (errorOut) *errorOut = 0;
    std::wstring path;
    if (!agentConfigFile(path, localError)) {
        if (errorOut) *errorOut = localError;
        return false;
    }
    if (!DeleteFileW(path.c_str())) {
        localError = GetLastError();
        if (localError != ERROR_FILE_NOT_FOUND && localError != ERROR_PATH_NOT_FOUND) {
            if (errorOut) *errorOut = localError;
            return false;
        }
    }
    return true;
}
