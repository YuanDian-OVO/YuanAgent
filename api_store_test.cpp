#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>
#include "api_store.inc"

static int failures = 0;
static void check(bool value, const char* label) {
    std::printf("%s: %s\n", value ? "PASS" : "FAIL", label);
    if (!value) ++failures;
}

static std::wstring testFile;
static std::string readFile() {
    HANDLE file = CreateFileW(testFile.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return std::string();
    DWORD size = GetFileSize(file, NULL);
    std::string result(size, '\0');
    DWORD got = 0;
    BOOL ok = size != 0xffffffff && ReadFile(file, &result[0], size, &got, NULL);
    CloseHandle(file);
    return ok && got == size ? result : std::string();
}

static bool writeProtected(const std::vector<unsigned char>& plain) {
    DATA_BLOB input;
    input.cbData = plain.empty() ? 0 : (DWORD)plain.size();
    input.pbData = plain.empty() ? NULL : const_cast<BYTE*>(&plain[0]);
    DATA_BLOB encrypted;
    ZeroMemory(&encrypted, sizeof(encrypted));
    if (!CryptProtectData(&input, L"api_store_test legacy fixture", NULL, NULL, NULL,
                          CRYPTPROTECT_UI_FORBIDDEN, &encrypted))
        return false;
    std::vector<unsigned char> data(AGENT_CONFIG_MAGIC, AGENT_CONFIG_MAGIC + AGENT_CONFIG_MAGIC_SIZE);
    data.insert(data.end(), encrypted.pbData, encrypted.pbData + encrypted.cbData);
    SecureZeroMemory(encrypted.pbData, encrypted.cbData);
    LocalFree(encrypted.pbData);
    HANDLE file = CreateFileW(testFile.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    BOOL ok = WriteFile(file, &data[0], (DWORD)data.size(), &wrote, NULL) && wrote == data.size();
    CloseHandle(file);
    return ok;
}

static bool writeLegacy(const std::string& key, const std::string& base,
                        const std::string& model, int optionalFields,
                        const std::string& protocol = std::string(),
                        const std::string& models = std::string()) {
    std::vector<unsigned char> plain;
    agentConfigAppendField(plain, key);
    agentConfigAppendField(plain, base);
    agentConfigAppendField(plain, model);
    if (optionalFields >= 1) agentConfigAppendField(plain, protocol);
    if (optionalFields >= 2) agentConfigAppendField(plain, models);
    return writeProtected(plain);
}

static AgentApiProfile makeProfile(const char* name, const char* key, const char* base,
                                   const char* model, const char* protocol,
                                   const std::vector<std::string>& models = std::vector<std::string>()) {
    AgentApiProfile p;
    p.name = name;
    p.apiKey = key;
    p.baseUrl = base;
    p.model = model;
    p.protocol = protocol;
    p.models = models;
    return p;
}

int main() {
    wchar_t dir[MAX_PATH];
    GetEnvironmentVariableW(L"AGENT_CONFIG_DIR", dir, MAX_PATH);
    testFile = std::wstring(dir) + L"\\settings.dat";
    DeleteFileW(testFile.c_str());
    AgentApiSettings loaded;
    bool exists = true;
    DWORD error = 99;
    check(loadAgentSettings(loaded, exists, error) && !exists && error == 0,
          "missing config is a clean first run");

    // Legacy five-field file: auto protocol stays empty, shortcuts round-trip.
    AgentApiSettings input;
    input.apiKey = "sk-not-a-real-key-DPAPI-roundtrip-0123456789";
    input.baseUrl = "https://api.deepseek.com/chat/completions";
    input.model = "deepseek-flash";
    DWORD saveError = 0;
    check(saveAgentSettings(input, &saveError) && saveError == 0, "save legacy settings");
    std::string raw = readFile();
    check(raw.size() > AGENT_CONFIG_MAGIC_SIZE &&
              std::equal(AGENT_CONFIG_MAGIC, AGENT_CONFIG_MAGIC + AGENT_CONFIG_MAGIC_SIZE, raw.begin()),
          "file has config header");
    check(raw.find(input.apiKey) == std::string::npos && raw.find(input.model) == std::string::npos &&
              raw.find(input.baseUrl) == std::string::npos && raw.find("W7P1") == std::string::npos,
          "legacy key, model, URL and profile marker are absent from encrypted file");
    check(loadAgentSettings(loaded, exists, error) && exists && error == 0 &&
              loaded.apiKey == input.apiKey && loaded.baseUrl == input.baseUrl &&
              loaded.model == input.model && loaded.protocol.empty() && loaded.profiles.empty() &&
              loaded.models.size() == 1 && loaded.models[0] == input.model,
          "legacy encrypted settings round-trip and record selected model first");

    AgentApiSettings second = input;
    second.model = "deepseek-chat";
    second.apiKey = "sk-second-roundtrip";
    second.protocol = "anthropic";
    second.models.push_back("deepseek-reasoner");
    second.models.push_back("deepseek-chat");
    check(saveAgentSettings(second, &saveError), "replace existing encrypted settings");
    loaded = AgentApiSettings();
    exists = false;
    check(loadAgentSettings(loaded, exists, error) && exists && loaded.model == second.model &&
              loaded.apiKey == second.apiKey && loaded.protocol == second.protocol &&
              loaded.models.size() == 2 && loaded.models[0] == "deepseek-chat" &&
              loaded.models[1] == "deepseek-reasoner" && loaded.profiles.empty(),
          "legacy protocol and canonical model shortcuts round-trip");
    check(GetFileAttributesW((testFile + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES,
          "temporary file cleaned up");
    if (raw.empty()) return 2;
    raw[raw.size() / 2] ^= 0x40;
    HANDLE wf = CreateFileW(testFile.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_HIDDEN, NULL);
    bool wroteRaw = wf != INVALID_HANDLE_VALUE;
    if (wroteRaw) {
        DWORD wrote = 0;
        wroteRaw = WriteFile(wf, &raw[0], (DWORD)raw.size(), &wrote, NULL) && wrote == raw.size();
        CloseHandle(wf);
    }
    check(wroteRaw, "tampered ciphertext prepared");
    loaded = AgentApiSettings();
    exists = false;
    check(!loadAgentSettings(loaded, exists, error) && exists && error != 0,
          "corrupted ciphertext is rejected");
    DeleteFileW(testFile.c_str());

    // Explicitly construct each earlier on-disk format, since current save
    // code would otherwise only let us produce the newest five-field format.
    check(writeLegacy("sk-legacy-3field", "https://old.example/v1", "old-model", 0), "write legacy 3-field fixture");
    loaded = AgentApiSettings();
    check(loadAgentSettings(loaded, exists, error) && loaded.apiKey == "sk-legacy-3field" &&
              loaded.protocol.empty() && loaded.models.empty() && loaded.profiles.empty(),
          "legacy 3-field file loads without forcing re-entry");
    check(writeLegacy("sk-legacy-4field", "https://old.example/v1", "old-model", 1, "openai"), "write legacy 4-field fixture");
    loaded = AgentApiSettings();
    check(loadAgentSettings(loaded, exists, error) && loaded.apiKey == "sk-legacy-4field" &&
              loaded.protocol == "openai" && loaded.models.empty() && loaded.profiles.empty(),
          "intermediate 4-field file without shortcuts still loads");

    // Multiple independently configured services, including an Incomplete
    // non-active draft that should never leak a plaintext key to disk.
    AgentApiSettings many;
    many.activeProfile = 1;
    many.profiles.push_back(makeProfile("主力服务", "sk-private-service-one-secret", "https://api.example.com/v1/chat/completions",
                                        "model-one", "openai", {"model-one", "model-one-alt"}));
    many.profiles.push_back(makeProfile("  backup  ", "sk-private-service-two-secret", "https://anthropic.example/v1/messages",
                                        "claude-test", "anthropic", {"claude-test", "claude-backup"}));
    many.profiles.push_back(makeProfile("", "sk-private-service-three-secret", "https://third.example/v1beta/models/gemini:generateContent",
                                        "gemini-test", "gemini", {"gemini-test", "gemini-test", "gemini-extra"}));
    many.apiKey = "must-not-override-active";
    many.baseUrl = "https://ignored.example";
    many.model = "ignored";
    check(saveAgentSettings(many, &saveError), "save three encrypted API profiles");
    raw = readFile();
    check(raw.find("sk-private-service-one-secret") == std::string::npos &&
              raw.find("sk-private-service-two-secret") == std::string::npos &&
              raw.find("sk-private-service-three-secret") == std::string::npos &&
              raw.find("model-one-alt") == std::string::npos && raw.find("claude-backup") == std::string::npos &&
              raw.find("W7P1") == std::string::npos,
          "all profile keys, models and raw header are absent from encrypted file");
    loaded = AgentApiSettings();
    exists = false;
    bool manyLoaded = loadAgentSettings(loaded, exists, error);
    check(manyLoaded && exists && loaded.profiles.size() == 3 &&
              loaded.activeProfile == 1 && loaded.apiKey == "sk-private-service-two-secret" &&
              loaded.baseUrl == "https://anthropic.example/v1/messages" && loaded.model == "claude-test" &&
              loaded.protocol == "anthropic" && loaded.models.size() == 2,
          "profiles, selected service, protocols and shortcuts round-trip");
    check(loaded.profiles.size() == 3 && loaded.profiles[0].name == "主力服务" &&
              loaded.profiles[0].apiKey == "sk-private-service-one-secret" &&
              loaded.profiles[1].name == "backup" &&
              loaded.profiles[2].name.empty() && loaded.profiles[2].protocol == "gemini" &&
              loaded.profiles[2].models.size() == 2 && loaded.profiles[2].models[1] == "gemini-extra",
          "profile names normalize and per-profile values remain independent");
    check(GetFileAttributesW((testFile + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES,
          "temporary file cleaned up after profile save");

    // Maximum service count, selecting the final profile.
    many.activeProfile = AGENT_MAX_PROFILES - 1;
    many.profiles.clear();
    for (size_t i = 0; i < AGENT_MAX_PROFILES; ++i) {
        char key[64], model[64], base[128];
        std::sprintf(key, "sk-max-profile-%u", (unsigned)i);
        std::sprintf(model, "model-max-%u", (unsigned)i);
        std::sprintf(base, "https://api%u.example/v1/chat/completions", (unsigned)i);
        many.profiles.push_back(makeProfile("", key, base, model, "openai"));
    }
    check(saveAgentSettings(many, &saveError), "save maximum eight API profiles");
    loaded = AgentApiSettings();
    check(loadAgentSettings(loaded, exists, error) && loaded.profiles.size() == AGENT_MAX_PROFILES &&
              loaded.activeProfile == AGENT_MAX_PROFILES - 1 &&
              loaded.apiKey == "sk-max-profile-7" && loaded.model == "model-max-7",
          "eight profiles and last active index round-trip");
    many.activeProfile = 2;
    check(saveAgentSettings(many, &saveError), "change active service without removing others");
    loaded = AgentApiSettings();
    check(loadAgentSettings(loaded, exists, error) && loaded.profiles.size() == AGENT_MAX_PROFILES &&
              loaded.activeProfile == 2 && loaded.apiKey == "sk-max-profile-2" &&
              loaded.profiles[7].apiKey == "sk-max-profile-7",
          "non-first active selection persists and retains every key");

    AgentApiSettings tooMany = many;
    tooMany.profiles.push_back(many.profiles[0]);
    check(!saveAgentSettings(tooMany, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "ninth API profile is rejected");
    AgentApiSettings badActive = many;
    badActive.activeProfile = AGENT_MAX_PROFILES;
    check(!saveAgentSettings(badActive, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "active profile index equal to count is rejected");
    AgentApiSettings badName = many;
    badName.profiles[0].name = std::string("x\0hidden", 8);
    check(!saveAgentSettings(badName, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "NUL in profile name is rejected");
    AgentApiSettings badNameLength = many;
    badNameLength.profiles[0].name.assign(121, 'x');
    check(!saveAgentSettings(badNameLength, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized profile name is rejected");
    AgentApiSettings badKey = many;
    badKey.profiles[0].apiKey.clear();
    check(!saveAgentSettings(badKey, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "incomplete non-active profile is rejected");
    AgentApiSettings badNewline = many;
    badNewline.profiles[0].name = "bad\nname";
    check(!saveAgentSettings(badNewline, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "newline in profile name is rejected");
    AgentApiSettings badProtocol = many;
    badProtocol.profiles[0].protocol.assign(65, 'x');
    check(!saveAgentSettings(badProtocol, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized per-profile protocol is rejected");
    AgentApiSettings badBase = many;
    badBase.profiles[0].baseUrl.assign(2049, 'x');
    check(!saveAgentSettings(badBase, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized per-profile API URL is rejected");
    AgentApiSettings invalid = input;
    invalid.apiKey.clear();
    check(!saveAgentSettings(invalid, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "empty legacy key is rejected");
    AgentApiSettings invalidProtocol = input;
    invalidProtocol.protocol.assign(65, 'x');
    check(!saveAgentSettings(invalidProtocol, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized legacy protocol is rejected");
    AgentApiSettings invalidPath = input;
    invalidPath.apiKey.assign(8193, 'x');
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", L"C:\\");
    check(!saveAgentSettings(invalidPath, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized legacy key is rejected");

    // A failed save must not have overwritten the last valid multi-profile file.
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", dir);
    loaded = AgentApiSettings();
    check(loadAgentSettings(loaded, exists, error) && loaded.profiles.size() == AGENT_MAX_PROFILES &&
              loaded.activeProfile == 2,
          "rejected saves leave the valid encrypted file unchanged");

    // The standard profile still comes first, with a DPAPI-protected portable
    // fallback beside the executable when profile folders are unavailable.
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", NULL);
    std::vector<std::wstring> candidates;
    agentConfigCandidateDirectories(candidates);
    std::wstring executableDirectory;
    bool haveExecutableDirectory = agentConfigExecutableDirectory(executableDirectory);
    std::wstring fallbackDirectory = agentConfigTrimDirectory(executableDirectory) + L"\\.yuanagent-data";
    check(haveExecutableDirectory && candidates.size() >= 2 &&
              _wcsicmp(candidates.back().c_str(), fallbackDirectory.c_str()) == 0 &&
              candidates[0] != fallbackDirectory,
          "portable config directory is the last automatic fallback");

    // Exercise the save loop with a missing parent as the first choice and a
    // usable directory second; this never writes to the real profile folder.
    std::wstring root(dir);
    std::wstring unavailable = root + L"\\missing-parent\\unavailable";
    std::wstring usable = root + L"\\portable-fallback";
    DeleteFileW((usable + L"\\settings.dat").c_str());
    RemoveDirectoryW(usable.c_str());
    std::vector<std::wstring> choices;
    choices.push_back(unavailable);
    choices.push_back(usable);
    saveError = 99;
    check(saveAgentSettingsToDirectories(input, choices, &saveError) && saveError == 0 &&
              GetFileAttributesW((usable + L"\\settings.dat").c_str()) != INVALID_FILE_ATTRIBUTES,
          "locked profile directory falls back to a usable portable directory");
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", usable.c_str());
    loaded = AgentApiSettings();
    exists = false;
    check(loadAgentSettings(loaded, exists, error) && exists &&
              loaded.apiKey == input.apiKey && loaded.model == input.model,
          "settings saved by fallback load after restart");
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", dir);
    DeleteFileW((usable + L"\\settings.dat").c_str());
    RemoveDirectoryW(usable.c_str());
    return failures == 0 ? 0 : 1;
}
