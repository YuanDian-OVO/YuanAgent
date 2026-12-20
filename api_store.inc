// API settings stored for the current Windows user with DPAPI.
// Included by yuanagent.cpp after the standard headers.

#include <wincrypt.h>

#pragma comment(lib, "crypt32.lib")

struct AgentApiSettings {
    std::string apiKey;
    std::string baseUrl;
    std::string model;
    std::string protocol; // Empty means auto for settings written by older builds.
    std::vector<std::string> models; // Saved model shortcuts, including the selected model.
};

static const unsigned char AGENT_CONFIG_MAGIC[] = {'W', '7', 'A', 'P', 'I', '0', '1'};
static const size_t AGENT_CONFIG_MAGIC_SIZE = sizeof(AGENT_CONFIG_MAGIC);
static const DWORD AGENT_CONFIG_MAX_FILE = 128 * 1024;
static const size_t AGENT_CONFIG_MAX_MODELS = 8;
static std::wstring gAgentConfigFailDirectory;
static std::wstring gAgentConfigFailStage;

static std::string agentConfigTrim(const std::string& value) {
    size_t first = 0, last = value.size();
    while (first < last && (value[first] == ' ' || value[first] == '\t' ||
                            value[first] == '\r' || value[first] == '\n')) ++first;
    while (last > first && (value[last - 1] == ' ' || value[last - 1] == '\t' ||
                            value[last - 1] == '\r' || value[last - 1] == '\n')) --last;
    return value.substr(first, last - first);
}

static bool agentConfigValidModel(const std::string& value) {
    return !value.empty() && value.size() <= 256 &&
           value.find_first_of("\r\n") == std::string::npos;
}

static std::vector<std::string> agentParseModels(const std::string& text) {
    std::vector<std::string> result;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find_first_of("\r\n,;", start);
        if (end == std::string::npos) end = text.size();
        std::string item = agentConfigTrim(text.substr(start, end - start));
        if (agentConfigValidModel(item) &&
            std::find(result.begin(), result.end(), item) == result.end())
            result.push_back(item);
        if (end == text.size()) break;
        start = end + 1;
    }
    if (result.size() > AGENT_CONFIG_MAX_MODELS) result.resize(AGENT_CONFIG_MAX_MODELS);
    return result;
}

static void agentNormalizeModels(std::vector<std::string>& models, const std::string& selected) {
    std::vector<std::string> clean;
    std::string current = agentConfigTrim(selected);
    if (agentConfigValidModel(current)) clean.push_back(current);
    for (size_t i = 0; i < models.size() && clean.size() < AGENT_CONFIG_MAX_MODELS; ++i) {
        std::string item = agentConfigTrim(models[i]);
        if (agentConfigValidModel(item) &&
            std::find(clean.begin(), clean.end(), item) == clean.end())
            clean.push_back(item);
    }
    models.swap(clean);
}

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

static std::wstring agentConfigTrimDirectory(std::wstring directory) {
    while (directory.size() > 3 &&
           (directory[directory.size() - 1] == L'\\' || directory[directory.size() - 1] == L'/'))
        directory.erase(directory.size() - 1);
    return directory;
}

static bool agentConfigEnvironmentDirectory(std::wstring& directory) {
    std::vector<wchar_t> value(32768, L'\0');
    DWORD length = GetEnvironmentVariableW(L"AGENT_CONFIG_DIR", &value[0], 32768);
    if (length == 0 || length >= 32768) return false;
    directory = agentConfigTrimDirectory(std::wstring(&value[0], length));
    return true;
}

static void agentConfigAppendDirectory(std::vector<std::wstring>& directories,
                                       const std::wstring& base, const wchar_t* leaf) {
    if (base.empty()) return;
    std::wstring directory = agentConfigTrimDirectory(base);
    if (!directory.empty() && directory[directory.size() - 1] != L'\\') directory += L'\\';
    directory += leaf;
    for (size_t i = 0; i < directories.size(); ++i)
        if (_wcsicmp(directories[i].c_str(), directory.c_str()) == 0) return;
    directories.push_back(directory);
}

// The legacy directory is first to preserve existing installations. If a
// locked-down profile rejects it, the per-user settings move automatically.
// AGENT_CONFIG_DIR stays an exact override used by portable tests/deployments.
static void agentConfigCandidateDirectories(std::vector<std::wstring>& directories) {
    directories.clear();
    std::wstring forced;
    if (agentConfigEnvironmentDirectory(forced)) {
        directories.push_back(forced);
        return;
    }
    wchar_t localAppData[MAX_PATH] = {0};
    HRESULT localHr = SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA | CSIDL_FLAG_CREATE,
                                       NULL, SHGFP_TYPE_CURRENT, localAppData);
    if (SUCCEEDED(localHr) && localAppData[0]) {
        agentConfigAppendDirectory(directories, localAppData, L"Win7DeepSeekAgent");
        agentConfigAppendDirectory(directories, localAppData, L"YuanAgent");
    } else {
        std::vector<wchar_t> value(32768, L'\0');
        DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", &value[0], 32768);
        if (length > 0 && length < 32768) {
            std::wstring base(&value[0], length);
            agentConfigAppendDirectory(directories, base, L"Win7DeepSeekAgent");
            agentConfigAppendDirectory(directories, base, L"YuanAgent");
        }
    }
    wchar_t roamingAppData[MAX_PATH] = {0};
    HRESULT roamingHr = SHGetFolderPathW(NULL, CSIDL_APPDATA | CSIDL_FLAG_CREATE,
                                         NULL, SHGFP_TYPE_CURRENT, roamingAppData);
    if (SUCCEEDED(roamingHr) && roamingAppData[0]) {
        agentConfigAppendDirectory(directories, roamingAppData, L"YuanAgent");
    } else {
        std::vector<wchar_t> value(32768, L'\0');
        DWORD length = GetEnvironmentVariableW(L"APPDATA", &value[0], 32768);
        if (length > 0 && length < 32768)
            agentConfigAppendDirectory(directories, std::wstring(&value[0], length), L"YuanAgent");
    }
}

static bool agentConfigPrepareDirectory(const std::wstring& rawDirectory, DWORD& error) {
    error = 0;
    std::wstring directory = agentConfigTrimDirectory(rawDirectory);
    if (directory.empty() || (directory.find(L'\\') == std::wstring::npos &&
                              directory.find(L'/') == std::wstring::npos)) {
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

static bool agentConfigWriteFile(const std::vector<unsigned char>& fileData,
                                 const std::wstring& path, DWORD& error) {
    error = 0;
    gAgentConfigFailStage = L"创建临时文件";
    std::wstring temporary = path + L".tmp";
    HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        return false;
    }
    gAgentConfigFailStage = L"写入临时文件";
    DWORD written = 0;
    BOOL wrote = WriteFile(file, &fileData[0], (DWORD)fileData.size(), &written, NULL);
    if (!wrote || written != (DWORD)fileData.size()) error = wrote ? ERROR_WRITE_FAULT : GetLastError();
    if (error == 0 && !FlushFileBuffers(file)) error = GetLastError();
    CloseHandle(file);
    gAgentConfigFailStage = L"替换配置文件";
    if (error == 0 &&
        !MoveFileExW(temporary.c_str(), path.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        error = GetLastError();
    if (error != 0) {
        DeleteFileW(temporary.c_str());
        return false;
    }
    return true;
}

static bool saveAgentSettingsToDirectories(const AgentApiSettings& settings,
                                           const std::vector<std::wstring>& directories,
                                           DWORD* errorOut) {
    DWORD localError = 0;
    gAgentConfigFailDirectory.clear();
    gAgentConfigFailStage = L"校验配置";
    if (errorOut) *errorOut = 0;
    std::vector<std::string> models = settings.models;
    agentNormalizeModels(models, settings.model);
    bool validModels = models.size() <= AGENT_CONFIG_MAX_MODELS;
    std::string packedModels;
    for (size_t i = 0; i < models.size(); ++i) {
        if (!agentConfigValidModel(models[i])) validModels = false;
        if (i) packedModels += '\n';
        packedModels += models[i];
    }
    if (settings.apiKey.empty() || settings.apiKey.size() > 8192 ||
        settings.baseUrl.empty() || settings.baseUrl.size() > 2048 ||
        !agentConfigValidModel(settings.model) || settings.model.size() > 256 ||
        settings.protocol.size() > 64 || !validModels || packedModels.size() > 8192) {
        localError = ERROR_INVALID_PARAMETER;
        if (errorOut) *errorOut = localError;
        return false;
    }
    gAgentConfigFailStage = L"加密配置";
    std::vector<unsigned char> plain;
    plain.reserve(20 + settings.apiKey.size() + settings.baseUrl.size() +
                  settings.model.size() + packedModels.size());
    agentConfigAppendField(plain, settings.apiKey);
    agentConfigAppendField(plain, settings.baseUrl);
    agentConfigAppendField(plain, settings.model);
    agentConfigAppendField(plain, settings.protocol);
    agentConfigAppendField(plain, packedModels);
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

    gAgentConfigFailStage = L"创建配置目录";
    std::vector<std::wstring> prepared;
    std::wstring existingPath;
    for (size_t i = 0; i < directories.size(); ++i) {
        DWORD directoryError = 0;
        gAgentConfigFailDirectory = directories[i];
        if (!agentConfigPrepareDirectory(directories[i], directoryError)) {
            localError = directoryError ? directoryError : ERROR_PATH_NOT_FOUND;
            continue;
        }
        std::wstring path = agentConfigTrimDirectory(directories[i]) + L"\\settings.dat";
        prepared.push_back(path);
        DWORD attrs = GetFileAttributesW(path.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES) {
            existingPath = path;
            break;
        }
    }

    if (!existingPath.empty()) {
        gAgentConfigFailDirectory = existingPath;
        localError = 0;
        if (!agentConfigWriteFile(fileData, existingPath, localError)) {
            agentConfigWipe(fileData);
            if (errorOut) *errorOut = localError;
            return false;
        }
        agentConfigWipe(fileData);
        gAgentConfigFailDirectory.clear();
        gAgentConfigFailStage.clear();
        return true;
    }
    // No older file takes priority. Try each usable profile location so a
    // policy-locked legacy folder does not prevent saving the first config.
    for (size_t i = 0; i < prepared.size(); ++i) {
        gAgentConfigFailDirectory = prepared[i];
        localError = 0;
        if (agentConfigWriteFile(fileData, prepared[i], localError)) {
            agentConfigWipe(fileData);
            gAgentConfigFailDirectory.clear();
            gAgentConfigFailStage.clear();
            return true;
        }
    }
    agentConfigWipe(fileData);
    if (localError == 0) localError = ERROR_PATH_NOT_FOUND;
    if (errorOut) *errorOut = localError;
    return false;
}

static bool saveAgentSettings(const AgentApiSettings& settings, DWORD* errorOut) {
    std::vector<std::wstring> directories;
    agentConfigCandidateDirectories(directories);
    return saveAgentSettingsToDirectories(settings, directories, errorOut);
}

// Resolves the settings.dat path used by load/remove: an explicit
// AGENT_CONFIG_DIR wins; otherwise an existing file in any candidate
// directory wins; a clean profile reports the first candidate.
static bool agentConfigFile(std::wstring& path, DWORD& error) {
    error = 0;
    std::vector<std::wstring> directories;
    agentConfigCandidateDirectories(directories);
    if (directories.empty()) {
        error = ERROR_PATH_NOT_FOUND;
        return false;
    }
    for (size_t i = 0; i < directories.size(); ++i) {
        std::wstring candidate = agentConfigTrimDirectory(directories[i]) + L"\\settings.dat";
        DWORD attrs = GetFileAttributesW(candidate.c_str());
        if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            path = candidate;
            return true;
        }
    }
    path = agentConfigTrimDirectory(directories[0]) + L"\\settings.dat";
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
    std::string key, baseUrl, model, protocol, packedModels;
    size_t p = 0;
    parsed = parsed && agentConfigReadField(plain, p, 8192, key) &&
        agentConfigReadField(plain, p, 2048, baseUrl) &&
        agentConfigReadField(plain, p, 256, model) &&
        !key.empty() && !baseUrl.empty() && !model.empty();
    // Builds before protocol support wrote exactly three fields. Treat those
    // credentials as auto-detect without forcing the user to enter the key again.
    if (parsed && p < plain.size())
        parsed = agentConfigReadField(plain, p, 64, protocol);
    // Builds before model shortcuts wrote exactly four fields.
    if (parsed && p < plain.size())
        parsed = agentConfigReadField(plain, p, 8192, packedModels);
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
    settings.models = agentParseModels(packedModels);
    return true;
}

static bool removeAgentSettings(DWORD* errorOut) {
    DWORD localError = 0;
    if (errorOut) *errorOut = 0;
    std::vector<std::wstring> directories;
    agentConfigCandidateDirectories(directories);
    for (size_t i = 0; i < directories.size(); ++i) {
        std::wstring candidate = agentConfigTrimDirectory(directories[i]) + L"\\settings.dat";
        if (DeleteFileW(candidate.c_str())) continue;
        localError = GetLastError();
        if (localError != ERROR_FILE_NOT_FOUND && localError != ERROR_PATH_NOT_FOUND) {
            gAgentConfigFailDirectory = candidate;
            gAgentConfigFailStage = L"删除配置文件";
            if (errorOut) *errorOut = localError;
            return false;
        }
    }
    return true;
}
