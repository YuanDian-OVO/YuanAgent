// YuanAgentEnvCheck - Win7-compatible environment inspector and fixer.
// Checks both the Win7 runtime environment and the 32-bit MSVCRT build
// environment. Uses only Win32/WinHTTP/MSVCRT; no external runtime DLLs.
#define _WIN32_WINNT 0x0601
#include <windows.h>
#include <winhttp.h>
#include <stdio.h>
#include <stdlib.h>
#include <locale.h>
#include <string>
#include <vector>
#include <fstream>
#include <algorithm>
#include <cstring>

#pragma comment(lib, "winhttp.lib")

static int gOk = 0, gWarn = 0, gFail = 0, gFixed = 0;
static std::string narrow(const std::wstring& w);

static void emit(const char* tag, const std::wstring& text) {
    printf("[%-4s] %s\n", tag, narrow(text).c_str());
}
static void ok(const std::wstring& s) { ++gOk; emit("OK", s); }
static void warn(const std::wstring& s) { ++gWarn; emit("WARN", s); }
static void fail(const std::wstring& s) { ++gFail; emit("FAIL", s); }
static void fixed(const std::wstring& s) { ++gFixed; emit("FIX", s); }

static std::wstring envW(const wchar_t* name) {
    std::vector<wchar_t> buf(32768, L'\0');
    DWORD n = GetEnvironmentVariableW(name, &buf[0], (DWORD)buf.size());
    if (n == 0 || n >= buf.size()) return L"";
    return std::wstring(&buf[0], n);
}
static std::wstring exeDir() {
    std::vector<wchar_t> buf(32768, L'\0');
    DWORD n = GetModuleFileNameW(NULL, &buf[0], (DWORD)buf.size());
    std::wstring p(&buf[0], n < buf.size() ? n : 0);
    size_t slash = p.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : p.substr(0, slash);
}
static std::wstring joinPath(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (!b.empty() && (b[0] == L'\\' || b[0] == L'/')) return b;
    return a + (a[a.size() - 1] == L'\\' || a[a.size() - 1] == L'/' ? L"" : L"\\") + b;
}
static bool pathExists(const std::wstring& p) {
    return p.empty() ? false : GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES;
}
static bool isDir(const std::wstring& p) {
    DWORD a = GetFileAttributesW(p.c_str());
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}
static bool ensureDir(const std::wstring& p) {
    if (p.empty()) return false;
    if (isDir(p)) return true;
    size_t slash = p.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 2) {
        std::wstring parent = p.substr(0, slash);
        if (!isDir(parent) && !ensureDir(parent)) return false;
    }
    return CreateDirectoryW(p.c_str(), NULL) != FALSE ||
           GetLastError() == ERROR_ALREADY_EXISTS;
}
static bool writableDir(const std::wstring& p, DWORD* errOut = NULL) {
    if (!ensureDir(p)) return false;
    std::wstring tmp = joinPath(p, L"envcheck_write.tmp");
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        if (errOut) *errOut = GetLastError();
        return false;
    }
    DWORD written = 0;
    BOOL w = WriteFile(h, "ok", 2, &written, NULL);
    CloseHandle(h);
    DeleteFileW(tmp.c_str());
    return w != FALSE && written == 2;
}
static std::string narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, NULL, 0, NULL, NULL);
    std::string s(n > 1 ? (size_t)n - 1 : 0, '\0');
    if (n > 1) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), -1, &s[0], n, NULL, NULL);
    return s;
}
static std::wstring numW(unsigned long v) {
    wchar_t t[32]; swprintf(t, 32, L"%lu", v); return std::wstring(t);
}
static std::wstring utf8ToWide(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, NULL, 0);
    if (n <= 1) return L"";
    std::vector<wchar_t> w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return std::wstring(&w[0], n - 1);
}
static std::wstring hexW(unsigned long v) {
    wchar_t t[32]; swprintf(t, 32, L"0x%lx", v); return std::wstring(t);
}
static std::string runCapture(const std::string& cmd) {
    // cmd.exe strips outer quotes on /c; wrap once more so quoted paths survive.
    FILE* f = _popen(("\"" + cmd + "\"").c_str(), "r");
    if (!f) return "";
    std::string out;
    char buf[512];
    while (fgets(buf, sizeof(buf), f)) out += buf;
    _pclose(f);
    return out;
}
static std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
static std::string ansiToUtf8(const std::string& s) {
    int w = MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, NULL, 0);
    if (w <= 1) return s;
    std::vector<wchar_t> wide(w, L'\0');
    MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &wide[0], w);
    return narrow(std::wstring(&wide[0], w - 1));
}

// --- PE32 / import table inspection ----------------------------------------

static bool isAllowedImport(const std::string& raw) {
    std::string d = raw;
    for (size_t i = 0; i < d.size(); ++i)
        if (d[i] >= 'A' && d[i] <= 'Z') d[i] = (char)(d[i] - 'A' + 'a');
    static const char* allowed[] = {
        "kernel32.dll", "user32.dll", "gdi32.dll", "gdiplus.dll",
        "comctl32.dll", "comdlg32.dll", "shell32.dll", "advapi32.dll",
        "crypt32.dll", "ole32.dll", "oleaut32.dll", "msvcrt.dll",
        "winhttp.dll", "shlwapi.dll", "winmm.dll", "imm32.dll",
        "msimg32.dll", "version.dll", "imagehlp.dll", "urlmon.dll",
        "ws2_32.dll", "rpcrt4.dll", "secur32.dll", "netapi32.dll"
    };
    for (size_t i = 0; i < sizeof(allowed) / sizeof(allowed[0]); ++i)
        if (d == allowed[i]) return true;
    return false;
}

static bool rvaToOffset(const std::vector<BYTE>& data, DWORD rva, DWORD& off) {
    if (data.size() < sizeof(IMAGE_DOS_HEADER)) return false;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)&data[0];
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return false;
    if ((size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > data.size()) return false;
    const IMAGE_NT_HEADERS32* nt = (const IMAGE_NT_HEADERS32*)(&data[0] + dos->e_lfanew);
    const IMAGE_SECTION_HEADER* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++sec) {
        DWORD va = sec->VirtualAddress, vs = sec->Misc.VirtualSize ? sec->Misc.VirtualSize : sec->SizeOfRawData;
        if (rva >= va && rva < va + vs) {
            off = sec->PointerToRawData + (rva - va);
            return off < data.size();
        }
    }
    return false;
}

static bool inspectPe(const std::wstring& path, std::vector<std::string>& imports,
                      std::string& problem, bool& msvcrt, bool& pe32, bool& subsystemOk) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f) { problem = "cannot open file"; return false; }
    std::vector<BYTE> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    f.close();
    if (data.size() < sizeof(IMAGE_DOS_HEADER)) { problem = "not a PE file"; return false; }
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)&data[0];
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) { problem = "missing MZ header"; return false; }
    if ((size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > data.size()) { problem = "truncated PE header"; return false; }
    const IMAGE_NT_HEADERS32* nt = (const IMAGE_NT_HEADERS32*)(&data[0] + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) { problem = "missing PE signature"; return false; }
    pe32 = nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC &&
           nt->FileHeader.Machine == IMAGE_FILE_MACHINE_I386;
    if (!pe32) { problem = "not a 32-bit PE32 (i386) image"; return false; }
    subsystemOk = nt->OptionalHeader.MajorSubsystemVersion > 5 ||
                  (nt->OptionalHeader.MajorSubsystemVersion == 5 &&
                   nt->OptionalHeader.MinorSubsystemVersion >= 2);
    DWORD impRva = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress;
    if (!impRva) { problem = "no import table"; return false; }
    DWORD off = 0;
    if (!rvaToOffset(data, impRva, off)) { problem = "invalid import directory"; return false; }
    const IMAGE_IMPORT_DESCRIPTOR* desc = (const IMAGE_IMPORT_DESCRIPTOR*)(&data[0] + off);
    msvcrt = false;
    for (; desc->Name && (const BYTE*)desc + sizeof(*desc) <= &data[0] + data.size(); ++desc) {
        DWORD nameOff = 0;
        if (!rvaToOffset(data, desc->Name, nameOff)) break;
        const char* start = (const char*)(&data[0] + nameOff);
        size_t remain = data.size() - nameOff;
        size_t len = 0;
        while (len < remain && start[len] && len < 260) ++len;
        std::string dll(start, len);
        imports.push_back(dll);
        std::string low = dll;
        for (size_t i = 0; i < low.size(); ++i)
            if (low[i] >= 'A' && low[i] <= 'Z') low[i] = (char)(low[i] - 'A' + 'a');
        if (low == "msvcrt.dll") msvcrt = true;
        if (!isAllowedImport(dll)) {
            problem = "unexpected DLL import: " + dll;
            return false;
        }
    }
    return true;
}

// --- TLS 1.2 registry -------------------------------------------------------

static bool regQueryDword(HKEY root, const wchar_t* sub, const wchar_t* value,
                          DWORD flags, DWORD& out) {
    HKEY key = NULL;
    if (RegOpenKeyExW(root, sub, 0, KEY_READ | flags, &key) != ERROR_SUCCESS) return false;
    DWORD type = 0, size = sizeof(out), data = 0;
    LONG r = RegQueryValueExW(key, value, NULL, &type, (BYTE*)&data, &size);
    RegCloseKey(key);
    if (r != ERROR_SUCCESS || type != REG_DWORD) return false;
    out = data;
    return true;
}

static bool regSetDword(HKEY root, const wchar_t* sub, const wchar_t* value,
                        DWORD flags, DWORD data) {
    HKEY key = NULL;
    LONG r = RegCreateKeyExW(root, sub, 0, NULL, REG_OPTION_NON_VOLATILE,
                             KEY_SET_VALUE | flags, NULL, &key, NULL);
    if (r != ERROR_SUCCESS) return false;
    r = RegSetValueExW(key, value, 0, REG_DWORD, (const BYTE*)&data, sizeof(data));
    RegCloseKey(key);
    return r == ERROR_SUCCESS;
}

static DWORD osMajor = 0, osMinor = 0, osBuild = 0;
static bool gNative64 = false;
typedef LONG (WINAPI *RtlGetVersionFn)(PRTL_OSVERSIONINFOW);
static void detectOs() {
    RTL_OSVERSIONINFOW info;
    ZeroMemory(&info, sizeof(info));
    info.dwOSVersionInfoSize = sizeof(info);
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    RtlGetVersionFn fn = ntdll ? (RtlGetVersionFn)GetProcAddress(ntdll, "RtlGetVersion") : NULL;
    if (fn && fn(&info) == 0) {
        osMajor = info.dwMajorVersion;
        osMinor = info.dwMinorVersion;
        osBuild = info.dwBuildNumber;
    } else {
        OSVERSIONINFOW old;
        ZeroMemory(&old, sizeof(old));
        old.dwOSVersionInfoSize = sizeof(old);
        GetVersionExW(&old);
        osMajor = old.dwMajorVersion; osMinor = old.dwMinorVersion; osBuild = old.dwBuildNumber;
    }
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    gNative64 = si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 ||
                si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_IA64;
}

static void checkTls12(bool fix) {
    const wchar_t* client = L"SYSTEM\\CurrentControlSet\\Control\\SecurityProviders\\SCHANNEL\\Protocols\\TLS 1.2\\Client";
    const wchar_t* winhttp = L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp";
    DWORD flags = sizeof(void*) == 8 ? KEY_WOW64_64KEY : 0;
    DWORD enabled = 0, disabled = 0, secure = 0;
    bool hasEnabled = regQueryDword(HKEY_LOCAL_MACHINE, client, L"Enabled", 0, enabled);
    bool hasDisabled = regQueryDword(HKEY_LOCAL_MACHINE, client, L"DisabledByDefault", 0, disabled);
    bool hasSecure = regQueryDword(HKEY_LOCAL_MACHINE, winhttp, L"DefaultSecureProtocols", flags, secure);
    bool tls12On = (hasEnabled ? enabled == 1 : osMajor > 6 || (osMajor == 6 && osMinor >= 2)) &&
                   (hasDisabled ? disabled == 0 : true) &&
                   (hasSecure ? (secure & 0x800) != 0 : osMajor > 6 || (osMajor == 6 && osMinor >= 2));
    if (tls12On) {
        ok(L"TLS 1.2 已启用（WinHTTP DefaultSecureProtocols=" +
           hexW(hasSecure ? secure : 0x800) + L"，Schannel Client 正常）");
        return;
    }
    if (fix) {
        bool done = regSetDword(HKEY_LOCAL_MACHINE, client, L"Enabled", 0, 1) &&
                    regSetDword(HKEY_LOCAL_MACHINE, client, L"DisabledByDefault", 0, 0);
        DWORD current = 0;
        if (!regQueryDword(HKEY_LOCAL_MACHINE, winhttp, L"DefaultSecureProtocols", flags, current))
            current = osMajor == 6 && osMinor == 1 ? 0xA00 : 0x800; // TLS 1.0 + TLS 1.2 on Win7
        done = done && regSetDword(HKEY_LOCAL_MACHINE, winhttp, L"DefaultSecureProtocols",
                                   flags, current | 0x800);
        if (done) {
            fixed(L"已写入 TLS 1.2 注册表项（Schannel Client + WinHttp DefaultSecureProtocols）");
            if (osMajor == 6 && osMinor == 1)
                warn(L"Win7 仍需确认已装 KB3140245：wmic qfe get HotFixID | findstr KB3140245");
            return;
        }
        fail(L"自动修复 TLS 1.2 失败：需要管理员权限运行本程序");
    } else {
        warn(L"TLS 1.2 未明确启用（Win7 需 KB3140245 + 注册表）；用 --fix 以管理员身份自动启用");
    }
    emit("INFO", L"reg add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\SecurityProviders\\SCHANNEL\\Protocols\\TLS 1.2\\Client\" /v Enabled /t REG_DWORD /d 1 /f");
    emit("INFO", L"reg add \"HKLM\\SYSTEM\\CurrentControlSet\\Control\\SecurityProviders\\SCHANNEL\\Protocols\\TLS 1.2\\Client\" /v DisabledByDefault /t REG_DWORD /d 0 /f");
    emit("INFO", L"reg add \"HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Internet Settings\\WinHttp\" /v DefaultSecureProtocols /t REG_DWORD /d 0xa00 /f");
}

// --- Proxy ------------------------------------------------------------------

static void checkProxy() {
    WINHTTP_PROXY_INFO cfg;
    ZeroMemory(&cfg, sizeof(cfg));
    bool hasMachine = WinHttpGetDefaultProxyConfiguration(&cfg) && cfg.lpszProxy && cfg.lpszProxy[0];
    std::wstring machine = hasMachine ? cfg.lpszProxy : L"";
    if (cfg.lpszProxy) GlobalFree(cfg.lpszProxy);
    if (cfg.lpszProxyBypass) GlobalFree(cfg.lpszProxyBypass);

    WINHTTP_CURRENT_USER_IE_PROXY_CONFIG ie;
    ZeroMemory(&ie, sizeof(ie));
    bool hasIe = WinHttpGetIEProxyConfigForCurrentUser(&ie) != FALSE &&
                 ((ie.lpszProxy && ie.lpszProxy[0]) || ie.fAutoDetect || (ie.lpszAutoConfigUrl && ie.lpszAutoConfigUrl[0]));
    std::wstring ieProxy = ie.lpszProxy ? ie.lpszProxy : L"";
    if (ie.lpszProxy) GlobalFree(ie.lpszProxy);
    if (ie.lpszAutoConfigUrl) GlobalFree(ie.lpszAutoConfigUrl);
    if (ie.lpszProxyBypass) GlobalFree(ie.lpszProxyBypass);

    std::wstring envProxy = envW(L"HTTPS_PROXY");
    if (envProxy.empty()) envProxy = envW(L"https_proxy");
    if (envProxy.empty()) envProxy = envW(L"HTTP_PROXY");
    if (envProxy.empty()) envProxy = envW(L"ALL_PROXY");
    if (envProxy.empty()) envProxy = envW(L"all_proxy");

    if (!envProxy.empty()) {
        ok(L"代理按环境变量优先：" + envProxy);
    } else if (hasIe) {
        ok(L"代理按用户 IE/系统设置：" +
           (ieProxy.empty() ? (ie.fAutoDetect ? L"自动检测/PAC" : L"PAC") : ieProxy));
    } else if (hasMachine) {
        ok(L"代理按机器级 WinHTTP：" + machine);
    } else {
        ok(L"代理：直连（未配置环境变量、IE 或 WinHTTP 代理）");
    }
}

// --- Runtime checks ---------------------------------------------------------

static void checkRuntime(bool fix, const std::wstring& base) {
    ok(L"操作系统：Windows " + numW(osMajor) + L"." + numW(osMinor) + L"." + numW(osBuild) +
       L"（" + (gNative64 ? L"x64 宿主，32 位进程运行" : L"x86") + L"）");
    if (osMajor < 6 || (osMajor == 6 && osMinor < 1)) fail(L"系统低于 Win7 SP1，不受支持");

    checkTls12(fix);
    checkProxy();

    std::wstring local = envW(L"LOCALAPPDATA");
    std::wstring configEnv = envW(L"AGENT_CONFIG_DIR");
    std::wstring sessionsEnv = envW(L"AGENT_SESSIONS_FILE");
    std::wstring workspaceEnv = envW(L"AGENT_DEFAULT_WORKSPACE");

    std::vector<std::pair<std::wstring, std::wstring> > dirs;
    std::wstring portable = joinPath(base, L".yuanagent-data");
    bool primaryConfigFailed = false;
    if (!configEnv.empty()) dirs.push_back(std::make_pair(L"AGENT_CONFIG_DIR", configEnv));
    else if (!local.empty()) dirs.push_back(std::make_pair(L"配置/会话目录 %LOCALAPPDATA%\\Win7DeepSeekAgent",
                                                          joinPath(local, L"Win7DeepSeekAgent")));
    dirs.push_back(std::make_pair(L"便携降级目录 .yuanagent-data", portable));
    if (!sessionsEnv.empty()) {
        size_t slash = sessionsEnv.find_last_of(L"\\/");
        if (slash != std::wstring::npos)
            dirs.push_back(std::make_pair(L"AGENT_SESSIONS_FILE 所在目录", sessionsEnv.substr(0, slash)));
    }
    if (!workspaceEnv.empty()) dirs.push_back(std::make_pair(L"AGENT_DEFAULT_WORKSPACE", workspaceEnv));
    else dirs.push_back(std::make_pair(L"默认工作区（当前目录）", L"."));

    for (size_t i = 0; i < dirs.size(); ++i) {
        const std::wstring& label = dirs[i].first;
        const std::wstring& path = dirs[i].second;
        DWORD err = 0;
        bool canWrite = writableDir(path, &err);
        if (canWrite) {
            ok(label + L"：可写（" + path + L"）");
        } else if (fix && path != L".") {
            fail(L"无法创建或写入 " + label + L"：" + path + L"（Win32 error " + numW(err) + L"）");
        } else {
            fail(L"不可写：" + label + L"（" + path + L"，Win32 error " + numW(err) + L"）");
        }
        if (!canWrite && (label == L"AGENT_CONFIG_DIR" || label.find(L"%LOCALAPPDATA%") != std::wstring::npos))
            primaryConfigFailed = true;
    }
    if (fix && primaryConfigFailed && writableDir(portable)) {
        std::wstring helper = joinPath(base, L"run_env.bat");
        std::ofstream f(helper.c_str());
        if (f) {
            f << "@echo off\r\nset \"AGENT_CONFIG_DIR=" << narrow(portable) << "\"\r\n";
            f << "echo AGENT_CONFIG_DIR set to %AGENT_CONFIG_DIR%\r\n";
            f.close();
            fixed(L"已生成 run_env.bat：把配置和会话目录指向便携目录 " + portable);
        }
    }

    std::wstring exe = joinPath(base, L"YuanAgent.exe");
    if (!pathExists(exe)) {
        fail(L"未找到 YuanAgent.exe（应与本程序放在同一目录）");
    } else {
        std::vector<std::string> imports;
        std::string problem;
        bool msvcrt = false, pe32 = false, subOk = false;
        if (inspectPe(exe, imports, problem, msvcrt, pe32, subOk)) {
            ok(L"YuanAgent.exe：PE32 x86，子系统 5.02 兼容 Win7，" +
               numW((unsigned long)imports.size()) + L" 个系统 DLL 导入，无 UCRT/额外运行库");
            if (!msvcrt) warn(L"导入表未见 msvcrt.dll，请核对运行时");
        } else {
            fail(L"YuanAgent.exe 不合规：" + utf8ToWide(problem));
        }
        if (!subOk) fail(L"YuanAgent.exe 子系统版本低于 5.02");
    }
}

// --- Build checks -----------------------------------------------------------

static std::wstring findCompiler(std::wstring& source) {
    std::wstring env = envW(L"WIN7_GXX");
    if (!env.empty() && pathExists(env)) { source = L"WIN7_GXX"; return env; }
    std::wstring base = exeDir();
    const wchar_t* candidates[] = {
        L"D:\\yuanagent-toolchain\\mingw32\\mingw32\\bin\\g++.exe",
        L"C:\\mingw32\\bin\\g++.exe", L"D:\\mingw32\\bin\\g++.exe",
        L"C:\\MinGW\\bin\\g++.exe"
    };
    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); ++i) {
        if (pathExists(candidates[i])) { source = L"已知工具链目录"; return candidates[i]; }
    }
    std::wstring path = envW(L"PATH");
    size_t pos = 0;
    while (pos < path.size()) {
        size_t end = path.find(L';', pos);
        if (end == std::wstring::npos) end = path.size();
        std::wstring p = joinPath(path.substr(pos, end - pos), L"g++.exe");
        if (pathExists(p)) { source = L"PATH"; return p; }
        pos = end + 1;
    }
    return L"";
}

static bool probeCompiler(const std::wstring& gxx, std::string& detail) {
    std::string machine = trim(runCapture("\"" + narrow(gxx) + "\" -dumpmachine"));
    if (machine != "i686-w64-mingw32") {
        detail = "目标不是 i686-w64-mingw32（实际 " + machine + "）";
        return false;
    }
    // Use a workspace-local temp dir: Win7 TEMP may be read-only for standard users.
    std::wstring tmp = joinPath(exeDir(), L".env_probe");
    ensureDir(tmp);
    std::wstring src = joinPath(tmp, L"probe.cpp");
    std::wstring out = joinPath(tmp, L"probe.exe");
    DeleteFileW(out.c_str());
    DeleteFileW(src.c_str());
    { std::ofstream f(src.c_str()); f << "int main(){return 0;}\n"; }
    std::string cmd = "\"" + narrow(gxx) + "\" -std=c++11 -Os -static -s -mconsole -o \"" +
                      narrow(out) + "\" \"" + narrow(src) + "\" 2>&1";
    if (getenv("YUANAGENT_ENV_DEBUG")) printf("[DBG ] cmd=%s\n", cmd.c_str());
    std::wstring oldTmp = envW(L"TMP"), oldTemp = envW(L"TEMP");
    SetEnvironmentVariableW(L"TMP", tmp.c_str());
    SetEnvironmentVariableW(L"TEMP", tmp.c_str());
    std::string buildOut = runCapture(cmd);
    SetEnvironmentVariableW(L"TMP", oldTmp.empty() ? NULL : oldTmp.c_str());
    SetEnvironmentVariableW(L"TEMP", oldTemp.empty() ? NULL : oldTemp.c_str());
    std::vector<std::string> imports;
    std::string problem;
    bool msvcrt = false, pe32 = false, subOk = false;
    bool okPe = pathExists(out) && inspectPe(out, imports, problem, msvcrt, pe32, subOk);
    DeleteFileW(out.c_str());
    DeleteFileW(src.c_str());
    RemoveDirectoryW(tmp.c_str());
    if (!okPe) { detail = "探针编译失败：" + trim(ansiToUtf8(buildOut)); return false; }
    if (!msvcrt) { detail = "探针链接到 UCRT 而非 MSVCRT（Win7 缺少 api-ms-win-crt-*）"; return false; }
    detail = "i686-w64-mingw32 / MSVCRT 静态探针通过";
    return true;
}

static void checkBuild(bool fix, const std::wstring& base) {
    const wchar_t* files[] = { L"build_win7.bat", L"test_policy.bat", L"YuanAgent.exe" };
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); ++i) {
        if (pathExists(joinPath(base, files[i]))) {
            ok(L"构建/测试入口 " + std::wstring(files[i]) + L"：存在");
        } else {
            fail(std::wstring(L"缺少 ") + files[i]);
        }
    }
    std::wstring source;
    std::wstring gxx = findCompiler(source);
    if (gxx.empty()) {
        fail(L"未找到 32 位 MinGW-w64 MSVCRT 编译器；需 i686-w64-mingw32（非 UCRT）");
        emit("INFO", L"参考：https://github.com/brechtsanders/winlibs_mingw/releases 选择 i686-posix-dwarf-*-msvcrt-*");
        return;
    }
    std::string detail;
    if (probeCompiler(gxx, detail)) {
        ok(L"编译器（" + source + L"）：" + gxx + L" — " + utf8ToWide(detail));
    } else {
        fail(L"编译器（" + source + L"）：" + gxx + L" — " + utf8ToWide(detail));
        return;
    }
    if (source == L"WIN7_GXX") return;
    std::wstring helper = joinPath(base, L"build_env.bat");
    if (fix) {
        std::ofstream f(helper.c_str());
        if (f) {
            f << "@echo off\r\nset \"WIN7_GXX=" << narrow(gxx) << "\"\r\n";
            f << "echo WIN7_GXX set to %WIN7_GXX%\r\n";
            f.close();
            fixed(L"已生成 build_env.bat 固化 WIN7_GXX=" + gxx);
        } else fail(L"无法写入 build_env.bat");
    } else {
        warn(L"WIN7_GXX 未设置；可运行：set \"WIN7_GXX=" + gxx + L"\"");
    }
}

int main(int argc, char** argv) {
    SetConsoleOutputCP(CP_UTF8);
    bool doRuntime = true, doBuild = true, fix = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--runtime") { doBuild = false; }
        else if (a == "--build") { doRuntime = false; }
        else if (a == "--all") { doRuntime = doBuild = true; }
        else if (a == "--fix") { fix = true; }
        else {
            printf("YuanAgentEnvCheck - 检测并完善 YuanAgent 的运行/构建环境\n\n"
                   "用法: YuanAgentEnvCheck.exe [--runtime|--build|--all] [--fix]\n"
                   "  --runtime  仅检查 Win7 运行环境（TLS 1.2、代理、目录、exe 依赖）\n"
                   "  --build    仅检查 32 位 MSVCRT 构建环境（g++、构建入口）\n"
                   "  --all      两者都检查（默认）\n"
                   "  --fix      自动修复可安全修复项（TLS 1.2 注册表需管理员，生成 build_env.bat）\n"
                   "  不自动修改系统代理，也不下载大型工具链。\n");
            return a == "--help" || a == "-h" ? 0 : 2;
        }
    }
    detectOs();
    std::wstring base = exeDir();
    printf("YuanAgent 环境检测（%s%s）  fix=%s\n",
           doRuntime ? "runtime" : "", doBuild ? (doRuntime ? " + build" : "build") : "",
           fix ? "on" : "off");
    if (fix) printf("注意：--fix 会写入注册表（需管理员）和本地目录/脚本。\n");
    if (doRuntime) checkRuntime(fix, base);
    if (doBuild) checkBuild(fix, base);
    printf("\n结果：%d 通过，%d 警告，%d 失败，%d 已修复\n", gOk, gWarn, gFail, gFixed);
    return gFail ? 1 : 0;
}
