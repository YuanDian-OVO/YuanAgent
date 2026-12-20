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

int main() {
    wchar_t dir[MAX_PATH];
    GetEnvironmentVariableW(L"AGENT_CONFIG_DIR", dir, MAX_PATH);
    std::wstring file = std::wstring(dir) + L"\\settings.dat";
    DeleteFileW(file.c_str());
    AgentApiSettings loaded;
    bool exists = true;
    DWORD error = 99;
    check(loadAgentSettings(loaded, exists, error) && !exists && error == 0, "missing config is a clean first run");

    AgentApiSettings input;
    input.apiKey = "sk-not-a-real-key-DPAPI-roundtrip-0123456789";
    input.baseUrl = "https://api.deepseek.com/chat/completions";
    input.model = "deepseek-flash";
    std::wstring probe = std::wstring(dir) + L"\\probe-hidden.tmp";
    HANDLE probeHandle = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    std::printf("probe handle=%p error=%lu\n", (void*)probeHandle, (unsigned long)GetLastError());
    if (probeHandle != INVALID_HANDLE_VALUE) { CloseHandle(probeHandle); DeleteFileW(probe.c_str()); }
    std::wstring probeNormal = std::wstring(dir) + L"\\probe-normal.tmp";
    HANDLE normalHandle = CreateFileW(probeNormal.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    std::printf("normal probe handle=%p error=%lu\n", (void*)normalHandle, (unsigned long)GetLastError());
    if (normalHandle != INVALID_HANDLE_VALUE) { CloseHandle(normalHandle); DeleteFileW(probeNormal.c_str()); }
    DWORD saveError = 0;
    check(saveAgentSettings(input, &saveError), "save encrypted settings");
    std::printf("saveError=%lu\n", (unsigned long)saveError);
    check(saveError == 0, "save has no error");

    HANDLE f = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    check(f != INVALID_HANDLE_VALUE, "settings file created");
    DWORD size = f == INVALID_HANDLE_VALUE ? 0 : GetFileSize(f, NULL);
    std::vector<unsigned char> bytes(size);
    DWORD read = 0;
    if (f != INVALID_HANDLE_VALUE) { ReadFile(f, &bytes[0], size, &read, NULL); CloseHandle(f); }
    bool magic = read > 7 && std::equal(AGENT_CONFIG_MAGIC, AGENT_CONFIG_MAGIC + 7, bytes.begin());
    check(magic, "file has config header");
    std::string raw(bytes.begin(), bytes.end());
    check(raw.find(input.apiKey) == std::string::npos, "plaintext key is absent from file");
    check(raw.find(input.model) == std::string::npos, "plaintext model is absent from file");

    check(loadAgentSettings(loaded, exists, error) && exists && error == 0, "load encrypted settings");
    check(loaded.apiKey == input.apiKey, "API key round-trips");
    check(loaded.baseUrl == input.baseUrl, "base URL round-trips");
    check(loaded.model == input.model, "model round-trips");
    check(loaded.protocol.empty(), "auto protocol remains empty for backward compatibility");
    check(loaded.models.size() == 1 && loaded.models[0] == input.model,
          "saving records the selected model as the first shortcut");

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
              loaded.models[1] == "deepseek-reasoner",
          "replacement round-trips with the selected protocol and model shortcuts");
    check(GetFileAttributesW((file + L".tmp").c_str()) == INVALID_FILE_ATTRIBUTES, "temporary file cleaned up");

    if (bytes.empty()) return 2;
    bytes[bytes.size() / 2] ^= 0x40;
    HANDLE wf = CreateFileW(file.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_HIDDEN, NULL);
    bool wroteTampered = wf != INVALID_HANDLE_VALUE;
    if (wroteTampered) {
        DWORD wr = 0;
        wroteTampered = WriteFile(wf, &bytes[0], (DWORD)bytes.size(), &wr, NULL) && wr == bytes.size();
        CloseHandle(wf);
    }
    check(wroteTampered, "tampered file prepared");
    loaded = AgentApiSettings();
    exists = false;
    bool corruptLoaded = loadAgentSettings(loaded, exists, error);
    std::printf("corrupt load result=%d exists=%d error=%lu keyLen=%lu modelLen=%lu\n",
                (int)corruptLoaded, (int)exists, (unsigned long)error,
                (unsigned long)loaded.apiKey.size(), (unsigned long)loaded.model.size());
    check(!corruptLoaded && exists && error != 0, "corrupted ciphertext is rejected");
    DeleteFileW(file.c_str());

    AgentApiSettings invalid = input;
    invalid.apiKey.clear();
    check(!saveAgentSettings(invalid, &saveError) && saveError == ERROR_INVALID_PARAMETER, "empty key is rejected");
    AgentApiSettings invalidProtocol = input;
    invalidProtocol.protocol.assign(65, 'x');
    check(!saveAgentSettings(invalidProtocol, &saveError) && saveError == ERROR_INVALID_PARAMETER,
          "oversized protocol is rejected");
    SetEnvironmentVariableW(L"AGENT_CONFIG_DIR", L"C:\\");
    AgentApiSettings invalidPath = input;
    invalidPath.apiKey.assign(8193, 'x');
    check(!saveAgentSettings(invalidPath, &saveError) && saveError == ERROR_INVALID_PARAMETER, "oversized key is rejected");
    return failures == 0 ? 0 : 1;
}
