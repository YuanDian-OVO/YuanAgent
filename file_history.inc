// Local, bounded undo history for file-changing tools.
//
// Each user request is one transaction.  Before a tool mutates a path its
// complete previous filesystem state (regular files and directories only) is
// copied under LOCALAPPDATA.  A final snapshot is taken at request completion;
// undo first compares every final root and refuses to touch anything when the
// user or another program changed it in the meantime.  The module only uses
// Win32 APIs available on Windows 7 and does not follow reparse points.

#include <cstring>

static const unsigned long long AGENT_FILE_UNDO_BYTE_LIMIT = 64ULL * 1024ULL * 1024ULL;
static const size_t AGENT_FILE_UNDO_ENTRY_LIMIT = 50000;

struct AgentFileUndoTransaction {
    std::wstring root;
    std::wstring directory;
    std::wstring title;
    std::wstring workspace;
    int nextSequence;
    int actions;
    bool broken;
    unsigned long long bytes;
    size_t entries;
    std::vector<std::wstring> changedPaths;
    AgentFileUndoTransaction()
        : nextSequence(0), actions(0), broken(false), bytes(0), entries(0) {}
};

struct AgentFileUndoAction {
    bool active;
    int sequence;
    std::wstring directory;
    std::vector<std::wstring> paths;
    AgentFileUndoAction() : active(false), sequence(0) {}
};

struct AgentFileUndoTxnInfo {
    std::string id;
    std::wstring title;
    int actions;
    AgentFileUndoTxnInfo() : actions(0) {}
};

static std::string agentFileUndoError(const std::string& action, DWORD code) {
    std::ostringstream out;
    out << action << " (Win32 error " << code << ")";
    return out.str();
}

static std::wstring agentFileUndoTrimSlash(std::wstring path) {
    while (path.size() > 3 &&
           (path[path.size() - 1] == L'\\' || path[path.size() - 1] == L'/'))
        path.erase(path.size() - 1);
    return path;
}

static std::wstring agentFileUndoJoin(const std::wstring& a, const std::wstring& b) {
    if (a.empty()) return b;
    if (a[a.size() - 1] == L'\\' || a[a.size() - 1] == L'/') return a + b;
    return a + L"\\" + b;
}

static std::wstring agentFileUndoDefaultRoot() {
    std::vector<wchar_t> value(32768, L'\0');
    DWORD length = GetEnvironmentVariableW(L"AGENT_FILE_HISTORY_DIR", &value[0], 32768);
    if (length > 0 && length < 32768)
        return agentFileUndoTrimSlash(std::wstring(&value[0], length));
    length = GetEnvironmentVariableW(L"LOCALAPPDATA", &value[0], 32768);
    if (length > 0 && length < 32768)
        return agentFileUndoTrimSlash(std::wstring(&value[0], length)) +
               L"\\Win7DeepSeekAgent\\file-history";
    return L"";
}

static void agentFileUndoBegin(AgentFileUndoTransaction& tx,
                               const std::wstring& root,
                               const std::wstring& title,
                               const std::wstring& workspace) {
    tx = AgentFileUndoTransaction();
    tx.root = agentFileUndoTrimSlash(root);
    tx.title = title.empty() ? L"未命名任务" : title;
    tx.workspace = workspace;
    if (tx.root.empty()) {
        tx.broken = true;
        tx.directory = L"";
    }
}

static bool agentFileUndoGetExists(const std::wstring& path, bool& exists,
                                   std::string& error) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        exists = true;
        return true;
    }
    DWORD code = GetLastError();
    if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND ||
        code == ERROR_INVALID_NAME) {
        exists = false;
        return true;
    }
    error = agentFileUndoError("Cannot inspect path " + utf8FromWide(path), code);
    return false;
}

static bool agentFileUndoEnsureDirectory(const std::wstring& path, std::string& error) {
    if (path.empty()) {
        error = "Cannot create an empty backup path.";
        return false;
    }
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES) {
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) return true;
        error = "A file blocks the backup directory " + utf8FromWide(path);
        return false;
    }
    DWORD code = GetLastError();
    if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
        error = agentFileUndoError("Cannot inspect backup directory " + utf8FromWide(path), code);
        return false;
    }
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parent = path.substr(0, slash);
        if (parent.size() == 2 && parent[1] == L':') parent += L"\\";
        if (!agentFileUndoEnsureDirectory(parent, error)) return false;
    }
    if (!CreateDirectoryW(path.c_str(), NULL)) {
        code = GetLastError();
        attributes = GetFileAttributesW(path.c_str());
        if (code == ERROR_ALREADY_EXISTS && attributes != INVALID_FILE_ATTRIBUTES &&
            (attributes & FILE_ATTRIBUTE_DIRECTORY)) return true;
        error = agentFileUndoError("Cannot create backup directory " + utf8FromWide(path), code);
        return false;
    }
    return true;
}

static bool agentFileUndoWrite(const std::wstring& path, const std::string& bytes,
                               std::string& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = agentFileUndoError("Cannot create undo record " + utf8FromWide(path), GetLastError());
        return false;
    }
    size_t done = 0;
    while (done < bytes.size()) {
        DWORD wrote = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 1024u * 1024u));
        if (!WriteFile(file, bytes.data() + done, want, &wrote, NULL) || wrote == 0) {
            DWORD code = GetLastError();
            CloseHandle(file);
            DeleteFileW(path.c_str());
            error = agentFileUndoError("Cannot write undo record " + utf8FromWide(path), code);
            return false;
        }
        done += wrote;
    }
    if (!FlushFileBuffers(file)) {
        DWORD code = GetLastError();
        CloseHandle(file);
        DeleteFileW(path.c_str());
        error = agentFileUndoError("Cannot flush undo record " + utf8FromWide(path), code);
        return false;
    }
    CloseHandle(file);
    return true;
}

static bool agentFileUndoRead(const std::wstring& path, size_t maximum,
                              std::string& bytes, std::string& error) {
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = agentFileUndoError("Cannot open undo record " + utf8FromWide(path), GetLastError());
        return false;
    }
    LARGE_INTEGER size;
    ZeroMemory(&size, sizeof(size));
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        static_cast<unsigned long long>(size.QuadPart) > maximum) {
        DWORD code = GetLastError();
        CloseHandle(file);
        error = size.QuadPart >= 0 && static_cast<unsigned long long>(size.QuadPart) > maximum
            ? "Undo record is unexpectedly large."
            : agentFileUndoError("Cannot read undo record size", code ? code : ERROR_FILE_TOO_LARGE);
        return false;
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));
    size_t done = 0;
    while (done < bytes.size()) {
        DWORD got = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 1024u * 1024u));
        if (!ReadFile(file, &bytes[done], want, &got, NULL) || got == 0) {
            DWORD code = GetLastError();
            CloseHandle(file);
            bytes.clear();
            error = agentFileUndoError("Cannot read undo record " + utf8FromWide(path), code ? code : ERROR_HANDLE_EOF);
            return false;
        }
        done += got;
    }
    CloseHandle(file);
    return true;
}

static bool agentFileUndoRemovePath(const std::wstring& path, std::string& error) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return true;
        error = agentFileUndoError("Cannot inspect path before removing it", code);
        return false;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) &&
        !(attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        std::wstring pattern = agentFileUndoJoin(path, L"*");
        WIN32_FIND_DATAW entry;
        HANDLE find = FindFirstFileW(pattern.c_str(), &entry);
        if (find != INVALID_HANDLE_VALUE) {
            do {
                if (wcscmp(entry.cFileName, L".") == 0 ||
                    wcscmp(entry.cFileName, L"..") == 0) continue;
                if (!agentFileUndoRemovePath(agentFileUndoJoin(path, entry.cFileName), error)) {
                    FindClose(find);
                    return false;
                }
            } while (FindNextFileW(find, &entry));
            DWORD next = GetLastError();
            FindClose(find);
            if (next != ERROR_NO_MORE_FILES) {
                error = agentFileUndoError("Cannot enumerate a directory while removing it", next);
                return false;
            }
        } else {
            DWORD code = GetLastError();
            if (code != ERROR_FILE_NOT_FOUND && code != ERROR_NO_MORE_FILES) {
                error = agentFileUndoError("Cannot enumerate a directory while removing it", code);
                return false;
            }
        }
    }
    if (attributes & FILE_ATTRIBUTE_READONLY) {
        if (!SetFileAttributesW(path.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY)) {
            error = agentFileUndoError("Cannot clear the read-only attribute", GetLastError());
            return false;
        }
    }
    BOOL ok = (attributes & FILE_ATTRIBUTE_DIRECTORY)
        ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
    if (!ok) {
        error = agentFileUndoError("Cannot remove " + utf8FromWide(path), GetLastError());
        return false;
    }
    return true;
}

struct AgentFileUndoChild {
    std::wstring name;
    bool directory;
};

static bool agentFileUndoChildLess(const AgentFileUndoChild& a,
                                   const AgentFileUndoChild& b) {
    return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
}

static bool agentFileUndoList(const std::wstring& path,
                              std::vector<AgentFileUndoChild>& children,
                              std::string& error) {
    children.clear();
    std::wstring pattern = agentFileUndoJoin(path, L"*");
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW(pattern.c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_NO_MORE_FILES) return true;
        error = agentFileUndoError("Cannot enumerate " + utf8FromWide(path), code);
        return false;
    }
    bool ok = true;
    do {
        if (wcscmp(entry.cFileName, L".") == 0 ||
            wcscmp(entry.cFileName, L"..") == 0) continue;
        AgentFileUndoChild child;
        child.name = entry.cFileName;
        child.directory = (entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        children.push_back(child);
    } while (FindNextFileW(find, &entry));
    DWORD next = GetLastError();
    FindClose(find);
    if (next != ERROR_NO_MORE_FILES) {
        error = agentFileUndoError("Cannot enumerate " + utf8FromWide(path), next);
        ok = false;
    }
    std::sort(children.begin(), children.end(), agentFileUndoChildLess);
    return ok;
}

static bool agentFileUndoKind(const std::wstring& snapshot, std::string& kind,
                              std::string& error) {
    std::string bytes;
    if (!agentFileUndoRead(agentFileUndoJoin(snapshot, L"kind.txt"), 32, bytes, error))
        return false;
    while (!bytes.empty() && (bytes[bytes.size() - 1] == '\r' ||
                              bytes[bytes.size() - 1] == '\n')) bytes.erase(bytes.size() - 1);
    kind = bytes;
    if (kind != "absent" && kind != "file" && kind != "directory") {
        error = "Unknown undo snapshot kind in " + utf8FromWide(snapshot);
        return false;
    }
    return true;
}

static bool agentFileUndoSnapshot(const std::wstring& path,
                                  const std::wstring& snapshot,
                                  AgentFileUndoTransaction& tx,
                                  std::string& error) {
    if (!agentFileUndoEnsureDirectory(snapshot, error)) return false;
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
            error = agentFileUndoError("Cannot inspect " + utf8FromWide(path), code);
            return false;
        }
        return agentFileUndoWrite(agentFileUndoJoin(snapshot, L"kind.txt"), "absent", error);
    }
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
        error = "Undo backup does not support reparse points: " + utf8FromWide(path);
        return false;
    }
    if (attributes & FILE_ATTRIBUTE_DIRECTORY) {
        if (!agentFileUndoWrite(agentFileUndoJoin(snapshot, L"kind.txt"), "directory", error))
            return false;
        std::vector<AgentFileUndoChild> children;
        if (!agentFileUndoList(path, children, error)) return false;
        if (tx.entries + children.size() + 1 > AGENT_FILE_UNDO_ENTRY_LIMIT) {
            error = "Undo backup entry limit exceeded (50000 entries per request).";
            return false;
        }
        tx.entries += children.size() + 1;
        std::wstring target = agentFileUndoJoin(snapshot, L"children");
        if (!agentFileUndoEnsureDirectory(target, error)) return false;
        for (size_t i = 0; i < children.size(); ++i) {
            if (!agentFileUndoSnapshot(agentFileUndoJoin(path, children[i].name),
                                       agentFileUndoJoin(target, children[i].name),
                                       tx, error)) return false;
        }
        return true;
    }
    if (tx.entries + 1 > AGENT_FILE_UNDO_ENTRY_LIMIT) {
        error = "Undo backup entry limit exceeded (50000 entries per request).";
        return false;
    }
    ++tx.entries;
    if (!agentFileUndoWrite(agentFileUndoJoin(snapshot, L"kind.txt"), "file", error))
        return false;
    HANDLE source = CreateFileW(path.c_str(), GENERIC_READ,
                                FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (source == INVALID_HANDLE_VALUE) {
        error = agentFileUndoError("Cannot open file for undo backup " + utf8FromWide(path), GetLastError());
        return false;
    }
    LARGE_INTEGER size;
    ZeroMemory(&size, sizeof(size));
    if (!GetFileSizeEx(source, &size) || size.QuadPart < 0) {
        DWORD code = GetLastError();
        CloseHandle(source);
        error = agentFileUndoError("Cannot read file size for undo backup", code ? code : ERROR_FILE_INVALID);
        return false;
    }
    unsigned long long fileBytes = static_cast<unsigned long long>(size.QuadPart);
    if (fileBytes > AGENT_FILE_UNDO_BYTE_LIMIT ||
        tx.bytes + fileBytes > AGENT_FILE_UNDO_BYTE_LIMIT) {
        CloseHandle(source);
        error = "Undo backup byte limit exceeded (64 MiB per request).";
        return false;
    }
    std::wstring content = agentFileUndoJoin(snapshot, L"content.bin");
    HANDLE destination = CreateFileW(content.c_str(), GENERIC_WRITE, 0, NULL,
                                     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (destination == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        CloseHandle(source);
        error = agentFileUndoError("Cannot create undo backup for " + utf8FromWide(path), code);
        return false;
    }
    unsigned long long copied = 0;
    char buffer[65536];
    bool ok = true;
    DWORD code = 0;
    while (ok) {
        DWORD got = 0;
        if (!ReadFile(source, buffer, sizeof(buffer), &got, NULL)) {
            code = GetLastError();
            ok = false;
            break;
        }
        if (got == 0) break;
        copied += got;
        if (copied > fileBytes) {
            error = "File grew while its undo backup was being written.";
            ok = false;
            break;
        }
        DWORD done = 0;
        while (done < got) {
            DWORD wrote = 0;
            if (!WriteFile(destination, buffer + done, got - done, &wrote, NULL) || wrote == 0) {
                code = GetLastError();
                ok = false;
                break;
            }
            done += wrote;
        }
    }
    if (ok && copied != fileBytes) {
        error = "File changed while its undo backup was being written.";
        ok = false;
    }
    if (ok && !FlushFileBuffers(destination)) {
        code = GetLastError();
        error = agentFileUndoError("Cannot flush undo backup", code);
        ok = false;
    }
    CloseHandle(source);
    CloseHandle(destination);
    if (!ok) {
        if (error.empty()) error = agentFileUndoError("Cannot write undo backup", code);
        DeleteFileW(content.c_str());
        return false;
    }
    tx.bytes += fileBytes;
    return true;
}

static bool agentFileUndoCompareFiles(const std::wstring& actual,
                                      const std::wstring& backup,
                                      bool& equal, std::string& error) {
    equal = false;
    HANDLE a = CreateFileW(actual.c_str(), GENERIC_READ,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (a == INVALID_HANDLE_VALUE) {
        error = agentFileUndoError("Cannot open file for undo comparison " + utf8FromWide(actual), GetLastError());
        return false;
    }
    HANDLE b = CreateFileW(backup.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (b == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        CloseHandle(a);
        error = agentFileUndoError("Cannot open undo snapshot", code);
        return false;
    }
    LARGE_INTEGER as, bs;
    ZeroMemory(&as, sizeof(as)); ZeroMemory(&bs, sizeof(bs));
    if (!GetFileSizeEx(a, &as) || !GetFileSizeEx(b, &bs)) {
        DWORD code = GetLastError();
        CloseHandle(a); CloseHandle(b);
        error = agentFileUndoError("Cannot compare file sizes for undo", code);
        return false;
    }
    if (as.QuadPart != bs.QuadPart) {
        CloseHandle(a); CloseHandle(b);
        equal = false;
        return true;
    }
    char abuf[65536], bbuf[65536];
    bool ok = true;
    equal = true;
    while (ok && equal) {
        DWORD ag = 0, bg = 0;
        if (!ReadFile(a, abuf, sizeof(abuf), &ag, NULL) ||
            !ReadFile(b, bbuf, sizeof(bbuf), &bg, NULL)) {
            error = agentFileUndoError("Cannot read file for undo comparison", GetLastError());
            ok = false;
            break;
        }
        if (ag == 0 && bg == 0) break;
        if (ag != bg || std::memcmp(abuf, bbuf, ag) != 0) {
            equal = false;
            break;
        }
    }
    CloseHandle(a); CloseHandle(b);
    return ok;
}

static bool agentFileUndoMatches(const std::wstring& path,
                                 const std::wstring& snapshot,
                                 bool& equal, std::string& error) {
    equal = false;
    std::string kind;
    if (!agentFileUndoKind(snapshot, kind, error)) return false;
    DWORD attributes = GetFileAttributesW(path.c_str());
    bool exists = attributes != INVALID_FILE_ATTRIBUTES;
    if (!exists) {
        DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) {
            error = agentFileUndoError("Cannot inspect " + utf8FromWide(path), code);
            return false;
        }
        equal = kind == "absent";
        return true;
    }
    if (kind == "absent") return true;
    if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) return true;
    if (kind == "file") {
        if (attributes & FILE_ATTRIBUTE_DIRECTORY) return true;
        return agentFileUndoCompareFiles(path, agentFileUndoJoin(snapshot, L"content.bin"),
                                         equal, error);
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) return true;
    std::wstring snapChildren = agentFileUndoJoin(snapshot, L"children");
    std::vector<AgentFileUndoChild> actualChildren, expectedChildren;
    if (!agentFileUndoList(path, actualChildren, error) ||
        !agentFileUndoList(snapChildren, expectedChildren, error)) return false;
    if (actualChildren.size() != expectedChildren.size()) return true;
    for (size_t i = 0; i < actualChildren.size(); ++i) {
        if (_wcsicmp(actualChildren[i].name.c_str(), expectedChildren[i].name.c_str()) != 0 ||
            actualChildren[i].directory != expectedChildren[i].directory) return true;
        if (!agentFileUndoMatches(agentFileUndoJoin(path, actualChildren[i].name),
                                  agentFileUndoJoin(snapChildren, expectedChildren[i].name),
                                  equal, error)) return false;
        if (!equal) return true;
    }
    equal = true;
    return true;
}

static bool agentFileUndoRestoreSnapshot(const std::wstring& path,
                                         const std::wstring& snapshot,
                                         std::string& error) {
    std::string kind;
    if (!agentFileUndoKind(snapshot, kind, error)) return false;
    if (kind == "absent") return agentFileUndoRemovePath(path, error);
    if (!agentFileUndoRemovePath(path, error)) return false;
    size_t slash = path.find_last_of(L"\\/");
    if (slash != std::wstring::npos && slash > 0) {
        std::wstring parent = path.substr(0, slash);
        if (parent.size() == 2 && parent[1] == L':') parent += L"\\";
        if (!agentFileUndoEnsureDirectory(parent, error)) return false;
    }
    if (kind == "directory") {
        if (!agentFileUndoEnsureDirectory(path, error)) return false;
        std::wstring snapChildren = agentFileUndoJoin(snapshot, L"children");
        std::vector<AgentFileUndoChild> children;
        if (!agentFileUndoList(snapChildren, children, error)) return false;
        for (size_t i = 0; i < children.size(); ++i) {
            if (!agentFileUndoRestoreSnapshot(agentFileUndoJoin(path, children[i].name),
                                              agentFileUndoJoin(snapChildren, children[i].name),
                                              error)) return false;
        }
        return true;
    }
    std::wstring content = agentFileUndoJoin(snapshot, L"content.bin");
    HANDLE source = CreateFileW(content.c_str(), GENERIC_READ, FILE_SHARE_READ, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (source == INVALID_HANDLE_VALUE) {
        error = agentFileUndoError("Cannot open saved file content", GetLastError());
        return false;
    }
    HANDLE destination = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                                     CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (destination == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        CloseHandle(source);
        error = agentFileUndoError("Cannot restore " + utf8FromWide(path), code);
        return false;
    }
    char buffer[65536];
    bool ok = true;
    DWORD code = 0;
    while (ok) {
        DWORD got = 0;
        if (!ReadFile(source, buffer, sizeof(buffer), &got, NULL)) {
            code = GetLastError();
            ok = false;
            break;
        }
        if (got == 0) break;
        DWORD done = 0;
        while (done < got) {
            DWORD wrote = 0;
            if (!WriteFile(destination, buffer + done, got - done, &wrote, NULL) || wrote == 0) {
                code = GetLastError();
                ok = false;
                break;
            }
            done += wrote;
        }
    }
    if (ok && !FlushFileBuffers(destination)) {
        code = GetLastError();
        ok = false;
    }
    CloseHandle(source);
    CloseHandle(destination);
    if (!ok) {
        DeleteFileW(path.c_str());
        error = agentFileUndoError("Cannot restore " + utf8FromWide(path), code);
    }
    return ok;
}

static void agentFileUndoAppendU32(std::string& out, unsigned long value) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>((value >> (8 * i)) & 0xff);
}

static bool agentFileUndoWritePaths(const std::wstring& file,
                                    const std::vector<std::wstring>& paths,
                                    std::string& error) {
    if (paths.empty() || paths.size() > 16) {
        error = "Invalid undo path count.";
        return false;
    }
    std::string bytes;
    agentFileUndoAppendU32(bytes, static_cast<unsigned long>(paths.size()));
    for (size_t i = 0; i < paths.size(); ++i) {
        if (paths[i].empty() || paths[i].size() > 32766) {
            error = "Invalid path in undo record.";
            return false;
        }
        unsigned long count = static_cast<unsigned long>(paths[i].size() * sizeof(wchar_t));
        agentFileUndoAppendU32(bytes, count);
        bytes.append(reinterpret_cast<const char*>(paths[i].data()), count);
    }
    return agentFileUndoWrite(file, bytes, error);
}

static unsigned long agentFileUndoU32(const std::string& bytes, size_t at) {
    unsigned long result = 0;
    for (int i = 0; i < 4; ++i)
        result |= static_cast<unsigned long>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    return result;
}

static bool agentFileUndoReadPaths(const std::wstring& file,
                                   std::vector<std::wstring>& paths,
                                   std::string& error) {
    paths.clear();
    std::string bytes;
    if (!agentFileUndoRead(file, 131072, bytes, error)) return false;
    if (bytes.size() < 4) {
        error = "Undo record has no path list.";
        return false;
    }
    unsigned long count = agentFileUndoU32(bytes, 0);
    if (count == 0 || count > 16) {
        error = "Undo record has an invalid path count.";
        return false;
    }
    size_t at = 4;
    for (unsigned long i = 0; i < count; ++i) {
        if (bytes.size() - at < 4) {
            error = "Undo record path list is truncated.";
            return false;
        }
        unsigned long length = agentFileUndoU32(bytes, at);
        at += 4;
        if (length == 0 || length > 65532 || (length & 1) ||
            bytes.size() - at < length) {
            error = "Undo record has an invalid path length.";
            return false;
        }
        std::wstring path(length / sizeof(wchar_t), L'\0');
        std::memcpy(&path[0], bytes.data() + at, length);
        at += length;
        paths.push_back(path);
    }
    if (at != bytes.size()) {
        error = "Undo record path list has trailing bytes.";
        return false;
    }
    return true;
}

static bool agentFileUndoEnsureTransaction(AgentFileUndoTransaction& tx,
                                           std::string& error) {
    if (!tx.directory.empty()) return true;
    if (tx.root.empty()) {
        error = "No local undo directory is available. Set AGENT_FILE_HISTORY_DIR or LOCALAPPDATA.";
        return false;
    }
    if (!agentFileUndoEnsureDirectory(tx.root, error)) return false;
    static volatile LONG counter = 0;
    ULARGE_INTEGER ticks;
    ticks.QuadPart = 0;
    FILETIME time;
    GetSystemTimeAsFileTime(&time);
    ticks.LowPart = time.dwLowDateTime;
    ticks.HighPart = time.dwHighDateTime;
    for (int attempt = 0; attempt < 32; ++attempt) {
        std::wstringstream name;
        name << L"txn-" << std::setw(20) << std::setfill(L'0') << ticks.QuadPart
             << L"-" << GetCurrentProcessId() << L"-" << InterlockedIncrement(&counter);
        std::wstring directory = agentFileUndoJoin(tx.root, name.str());
        if (!CreateDirectoryW(directory.c_str(), NULL)) {
            DWORD code = GetLastError();
            if (code == ERROR_ALREADY_EXISTS) continue;
            error = agentFileUndoError("Cannot create undo transaction", code);
            return false;
        }
        std::ostringstream created;
        created << static_cast<unsigned long long>(ticks.QuadPart);
        if (!agentFileUndoWrite(agentFileUndoJoin(directory, L"title.txt"),
                                utf8FromWide(tx.title), error) ||
            !agentFileUndoWrite(agentFileUndoJoin(directory, L"workspace.txt"),
                                utf8FromWide(tx.workspace), error) ||
            !agentFileUndoWrite(agentFileUndoJoin(directory, L"created.txt"),
                                created.str(), error)) {
            std::string ignored;
            agentFileUndoRemovePath(directory, ignored);
            return false;
        }
        tx.directory = directory;
        return true;
    }
    error = "Could not allocate a unique undo transaction.";
    return false;
}

static bool agentFileUndoPrepare(AgentFileUndoTransaction* tx,
                                 const char* operation,
                                 const std::wstring* paths, size_t pathCount,
                                 AgentFileUndoAction& action,
                                 std::string& error) {
    action = AgentFileUndoAction();
    if (!tx) return true;
    if (tx->broken) {
        error = "Local undo backup is unavailable for this request.";
        return false;
    }
    if (pathCount == 0 || pathCount > 16) {
        error = "Invalid undo action path count.";
        return false;
    }
    if (!agentFileUndoEnsureTransaction(*tx, error)) return false;
    int sequence = tx->nextSequence + 1;
    std::wstring directory;
    for (int attempt = 0; attempt < 10000; ++attempt, ++sequence) {
        std::wstringstream name;
        name << L"action-" << std::setw(4) << std::setfill(L'0') << sequence;
        directory = agentFileUndoJoin(tx->directory, name.str());
        if (CreateDirectoryW(directory.c_str(), NULL)) break;
        DWORD code = GetLastError();
        if (code != ERROR_ALREADY_EXISTS) {
            error = agentFileUndoError(std::string("Cannot create undo record for ") + operation, code);
            return false;
        }
        directory.clear();
    }
    if (directory.empty()) {
        error = "Could not allocate an undo action sequence.";
        return false;
    }
    action.directory = directory;
    action.sequence = sequence;
    action.paths.assign(paths, paths + pathCount);
    unsigned long long oldBytes = tx->bytes;
    size_t oldEntries = tx->entries;
    if (!agentFileUndoWritePaths(agentFileUndoJoin(directory, L"paths.bin"),
                                 action.paths, error)) {
        std::string ignored;
        agentFileUndoRemovePath(directory, ignored);
        return false;
    }
    for (size_t i = 0; i < pathCount; ++i) {
        std::wstringstream snapshot;
        snapshot << L"before-" << i;
        if (!agentFileUndoSnapshot(paths[i], agentFileUndoJoin(directory, snapshot.str()),
                                   *tx, error)) {
            tx->bytes = oldBytes;
            tx->entries = oldEntries;
            std::string ignored;
            agentFileUndoRemovePath(directory, ignored);
            return false;
        }
    }
    action.active = true;
    tx->nextSequence = sequence;
    return true;
}

static void agentFileUndoFinish(AgentFileUndoTransaction* tx,
                                AgentFileUndoAction& action,
                                std::string& result) {
    if (!tx || !action.active) return;
    bool allSame = true;
    std::string compareError;
    for (size_t i = 0; i < action.paths.size() && allSame; ++i) {
        bool same = false;
        std::wstringstream snapshot;
        snapshot << L"before-" << i;
        if (!agentFileUndoMatches(action.paths[i],
                                  agentFileUndoJoin(action.directory, snapshot.str()),
                                  same, compareError)) {
            allSame = false;
            break;
        }
        allSame = same;
    }
    if (allSame) {
        std::string ignored;
        agentFileUndoRemovePath(action.directory, ignored);
        if (tx->nextSequence == action.sequence) --tx->nextSequence;
    } else {
        ++tx->actions;
        for (size_t i = 0; i < action.paths.size(); ++i)
            tx->changedPaths.push_back(action.paths[i]);
        result += "\r\n[Undo backup saved for this change.]";
        if (!compareError.empty())
            result += "\r\n[Undo verification warning: " + compareError + "]";
    }
    action.active = false;
}

static bool agentFileUndoStrictAncestor(const std::wstring& ancestor,
                                        const std::wstring& descendant) {
    std::wstring a = agentFileUndoTrimSlash(ancestor);
    std::wstring d = agentFileUndoTrimSlash(descendant);
    if (a.empty() || d.size() <= a.size()) return false;
    if (_wcsnicmp(a.c_str(), d.c_str(), a.size()) != 0) return false;
    return d[a.size()] == L'\\' || d[a.size()] == L'/';
}

static bool agentFileUndoListActionDirectories(const std::wstring& transaction,
                                               std::vector<std::wstring>& names) {
    names.clear();
    std::vector<AgentFileUndoChild> children;
    std::string error;
    if (!agentFileUndoList(transaction, children, error)) return false;
    for (size_t i = 0; i < children.size(); ++i) {
        if (children[i].directory && children[i].name.find(L"action-") == 0)
            names.push_back(children[i].name);
    }
    std::sort(names.begin(), names.end());
    return true;
}

static bool agentFileUndoRestoreDirectory(const std::wstring& transaction,
                                          std::string& error) {
    std::vector<std::wstring> actions;
    if (!agentFileUndoListActionDirectories(transaction, actions)) {
        error = "Cannot list undo action records.";
        return false;
    }
    for (size_t a = actions.size(); a > 0; --a) {
        std::wstring directory = agentFileUndoJoin(transaction, actions[a - 1]);
        std::vector<std::wstring> paths;
        if (!agentFileUndoReadPaths(agentFileUndoJoin(directory, L"paths.bin"), paths, error))
            return false;
        for (size_t i = 0; i < paths.size(); ++i) {
            std::wstringstream snapshot;
            snapshot << L"before-" << i;
            if (!agentFileUndoRestoreSnapshot(paths[i],
                                               agentFileUndoJoin(directory, snapshot.str()),
                                               error)) return false;
        }
    }
    return true;
}

static bool agentFileUndoCommit(AgentFileUndoTransaction& tx,
                                std::wstring& notice,
                                bool& warning) {
    notice.clear();
    warning = false;
    if (tx.actions == 0) return true;
    std::string error;
    if (tx.directory.empty() && !agentFileUndoEnsureTransaction(tx, error)) {
        notice = L"文件改动已执行，但无法建立撤销记录：" + toWide(error);
        warning = true;
        return false;
    }
    std::wstring finalDir = agentFileUndoJoin(tx.directory, L"final");
    std::string ignored;
    agentFileUndoRemovePath(finalDir, ignored);
    bool ok = agentFileUndoEnsureDirectory(finalDir, error);
    std::vector<std::wstring> roots;
    if (ok) {
        for (size_t i = 0; i < tx.changedPaths.size(); ++i) {
            const std::wstring& path = tx.changedPaths[i];
            bool covered = false;
            for (size_t j = 0; j < roots.size(); ++j) {
                if (_wcsicmp(roots[j].c_str(), path.c_str()) == 0 ||
                    agentFileUndoStrictAncestor(roots[j], path)) {
                    covered = true;
                    break;
                }
            }
            if (covered) continue;
            for (size_t j = roots.size(); j > 0; --j) {
                if (agentFileUndoStrictAncestor(path, roots[j - 1]))
                    roots.erase(roots.begin() + static_cast<std::ptrdiff_t>(j - 1));
            }
            roots.push_back(path);
        }
    }
    if (ok && !agentFileUndoWritePaths(agentFileUndoJoin(finalDir, L"paths.bin"),
                                       roots, error)) ok = false;
    for (size_t i = 0; ok && i < roots.size(); ++i) {
        std::wstringstream snapshot;
        snapshot << L"state-" << i;
        if (!agentFileUndoSnapshot(roots[i], agentFileUndoJoin(finalDir, snapshot.str()),
                                   tx, error)) ok = false;
    }
    if (ok) {
        std::ostringstream count;
        count << tx.actions << "\r\n";
        std::wstring staged = agentFileUndoJoin(tx.directory, L"committed.tmp");
        std::wstring marker = agentFileUndoJoin(tx.directory, L"committed");
        if (!agentFileUndoWrite(staged, count.str(), error) ||
            !MoveFileExW(staged.c_str(), marker.c_str(),
                         MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
            DWORD code = GetLastError();
            if (error.empty()) error = agentFileUndoError("Cannot commit undo record", code);
            DeleteFileW(staged.c_str());
            ok = false;
        }
    }
    if (!ok) {
        std::string rollbackError;
        if (agentFileUndoRestoreDirectory(tx.directory, rollbackError)) {
            std::string cleanupError;
            agentFileUndoRemovePath(tx.directory, cleanupError);
            notice = L"文件撤销备份未完成，已自动恢复本次文件改动：" +
                     toWide(error) + L"。请检查本地磁盘空间或备份目录权限。";
        } else {
            notice = L"文件撤销备份未完成，且自动恢复未完成：" + toWide(error) +
                     L"；恢复错误：" + toWide(rollbackError) +
                     L"。原始备份保留在 " + tx.directory;
        }
        warning = true;
        tx.broken = true;
        return false;
    }
    notice = L"文件撤销已就绪 · 本次 " + std::to_wstring(tx.actions) +
             L" 项改动可用右上角“撤销”回退";
    return true;
}

static bool agentFileUndoLatest(const std::wstring& root,
                                AgentFileUndoTxnInfo& info,
                                std::string& error) {
    info = AgentFileUndoTxnInfo();
    error.clear();
    std::wstring directory = agentFileUndoTrimSlash(root);
    if (directory.empty()) {
        error = "No local undo directory is available.";
        return false;
    }
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND) return false;
        error = agentFileUndoError("Cannot inspect undo directory", code);
        return false;
    }
    if (!(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
        error = "The configured undo path is not a directory.";
        return false;
    }
    std::vector<AgentFileUndoChild> children;
    if (!agentFileUndoList(directory, children, error)) return false;
    bool found = false;
    for (size_t i = 0; i < children.size(); ++i) {
        if (!children[i].directory || children[i].name.find(L"txn-") != 0) continue;
        std::wstring transaction = agentFileUndoJoin(directory, children[i].name);
        std::string ignored;
        bool committed = false, undone = false;
        if (!agentFileUndoGetExists(agentFileUndoJoin(transaction, L"committed"),
                                    committed, ignored) || !committed) continue;
        if (!agentFileUndoGetExists(agentFileUndoJoin(transaction, L"undone.txt"),
                                    undone, ignored) || undone) continue;
        std::string countBytes;
        std::string readError;
        if (!agentFileUndoRead(agentFileUndoJoin(transaction, L"committed"), 64,
                               countBytes, readError)) continue;
        char* end = NULL;
        long count = std::strtol(countBytes.c_str(), &end, 10);
        if (count <= 0 || end == countBytes.c_str()) continue;
        std::string id = utf8FromWide(children[i].name);
        if (found && id <= info.id) continue;
        found = true;
        info.id = id;
        info.actions = static_cast<int>(count);
        std::string titleBytes;
        std::string titleError;
        if (agentFileUndoRead(agentFileUndoJoin(transaction, L"title.txt"), 8192,
                              titleBytes, titleError))
            info.title = toWide(titleBytes);
        else
            info.title = L"未命名任务";
    }
    return found;
}

static bool agentFileUndoIdSafe(const std::string& id);

struct AgentFileUndoDetails {
    std::vector<std::wstring> paths;
    std::vector<std::wstring> conflicts;
    bool checked;
    bool conflict;
    AgentFileUndoDetails() : checked(false), conflict(false) {}
};

// Read-only preview for the local confirmation card. The authoritative check
// stays in agentFileUndoApply(), immediately before the first write.
static bool agentFileUndoInspect(const std::wstring& root,
                                 const std::string& id,
                                 AgentFileUndoDetails& details,
                                 std::string& error) {
    details = AgentFileUndoDetails();
    error.clear();
    if (!agentFileUndoIdSafe(id)) {
        error = "Invalid undo transaction identifier.";
        return false;
    }
    std::wstring finalDir = agentFileUndoJoin(
        agentFileUndoJoin(agentFileUndoTrimSlash(root), toWide(id)), L"final");
    if (!agentFileUndoReadPaths(agentFileUndoJoin(finalDir, L"paths.bin"),
                                details.paths, error)) return false;
    for (size_t i = 0; i < details.paths.size(); ++i) {
        std::wstringstream snapshot;
        snapshot << L"state-" << i;
        bool equal = false;
        if (!agentFileUndoMatches(details.paths[i],
                                  agentFileUndoJoin(finalDir, snapshot.str()),
                                  equal, error)) return false;
        if (!equal) {
            details.conflict = true;
            details.conflicts.push_back(details.paths[i]);
        }
    }
    details.checked = true;
    return true;
}

static bool agentFileUndoIdSafe(const std::string& id) {
    if (id.size() < 5 || id.size() > 160 || id.compare(0, 4, "txn-") != 0) return false;
    for (size_t i = 0; i < id.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(id[i]);
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}

static bool agentFileUndoApply(const std::wstring& root,
                               const std::string& id,
                               std::wstring& notice,
                               std::string& error) {
    notice.clear();
    error.clear();
    if (!agentFileUndoIdSafe(id)) {
        error = "Invalid undo transaction identifier.";
        return false;
    }
    std::wstring directory = agentFileUndoJoin(agentFileUndoTrimSlash(root), toWide(id));
    std::wstring finalDir = agentFileUndoJoin(directory, L"final");
    std::vector<std::wstring> roots;
    if (!agentFileUndoReadPaths(agentFileUndoJoin(finalDir, L"paths.bin"), roots, error))
        return false;
    // Conflict check is deliberately complete before the first write.
    for (size_t i = 0; i < roots.size(); ++i) {
        std::wstringstream snapshot;
        snapshot << L"state-" << i;
        bool equal = false;
        if (!agentFileUndoMatches(roots[i],
                                  agentFileUndoJoin(finalDir, snapshot.str()),
                                  equal, error)) return false;
        if (!equal) {
            error = "CONFLICT:" + utf8FromWide(roots[i]);
            return false;
        }
    }
    std::string markerError;
    if (!agentFileUndoWrite(agentFileUndoJoin(directory, L"undoing.txt"), "undoing", markerError))
        return false;
    if (!agentFileUndoRestoreDirectory(directory, error)) return false;
    std::string doneError;
    if (!agentFileUndoWrite(agentFileUndoJoin(directory, L"undone.txt"),
                            "restored\r\n", doneError)) {
        error = "Files were restored, but the undo completion marker could not be saved: " + doneError;
        return false;
    }
    std::string titleBytes;
    std::string titleError;
    std::wstring title = L"未命名任务";
    if (agentFileUndoRead(agentFileUndoJoin(directory, L"title.txt"), 8192,
                          titleBytes, titleError)) title = toWide(titleBytes);
    notice = L"已撤销文件改动：" + title;
    return true;
}
