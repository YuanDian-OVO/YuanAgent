// Full-access local capabilities for YuanAgent's tool loop.
// These helpers are deliberately Win32-only (Windows 7, MSVCRT).  Every tool
// using this file first checks for danger-full-access in executeTool.

#include <cerrno>
#include <shellapi.h>

static std::string capError(const char* action, DWORD code) {
    std::ostringstream out;
    out << action << " (Win32 error " << code << ")";
    return out.str();
}

static std::string capError(const std::string& action, DWORD code) {
    return capError(action.c_str(), code);
}

static std::string capQuoted(const std::string& text) {
    return "\"" + jsonEscape(text) + "\"";
}

static bool capParseInteger(const std::string& text, long long& value) {
    if (text.empty()) return false;
    char* end = NULL;
    errno = 0;
    long long parsed = std::strtoll(text.c_str(), &end, 10);
    if (errno != 0 || end == text.c_str() || *end != '\0') return false;
    value = parsed;
    return true;
}

static bool capReadBytes(const std::wstring& path, size_t maxBytes,
                         std::string& bytes, std::string& error) {
    bytes.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = capError("Cannot open file for reading", GetLastError());
        return false;
    }
    LARGE_INTEGER size;
    ZeroMemory(&size, sizeof(size));
    if (!GetFileSizeEx(file, &size)) {
        DWORD code = GetLastError();
        CloseHandle(file);
        error = capError("Cannot read file size", code);
        return false;
    }
    if (size.QuadPart < 0 || static_cast<unsigned long long>(size.QuadPart) > maxBytes) {
        CloseHandle(file);
        std::ostringstream msg;
        msg << "File is too large (limit " << maxBytes << " bytes).";
        error = msg.str();
        return false;
    }
    bytes.resize(static_cast<size_t>(size.QuadPart));
    size_t done = 0;
    while (done < bytes.size()) {
        DWORD got = 0;
        DWORD want = static_cast<DWORD>(std::min<size_t>(bytes.size() - done, 1024u * 1024u));
        if (!ReadFile(file, &bytes[done], want, &got, NULL)) {
            DWORD code = GetLastError();
            CloseHandle(file);
            error = capError("Cannot read file", code);
            bytes.clear();
            return false;
        }
        if (got == 0) break;
        done += got;
    }
    CloseHandle(file);
    if (done != bytes.size()) {
        error = "File changed while it was being read.";
        bytes.clear();
        return false;
    }
    return true;
}

static bool capWriteBytes(const std::wstring& path, const std::string& bytes,
                          bool failIfExists, std::string& error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, NULL,
                              failIfExists ? CREATE_NEW : CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        error = capError(failIfExists ? "Cannot create file (it may already exist)"
                                      : "Cannot write file", GetLastError());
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
            error = capError("Cannot write file", code);
            return false;
        }
        done += wrote;
    }
    if (!FlushFileBuffers(file)) {
        DWORD code = GetLastError();
        CloseHandle(file);
        error = capError("Cannot flush file", code);
        return false;
    }
    CloseHandle(file);
    return true;
}

static const size_t CAP_FILE_BYTES = 8u * 1024u * 1024u;

static std::string capEditFile(const AgentPolicy& policy, const std::string& requested,
                               const std::string& oldText, const std::string& newText,
                               bool replaceAll,
                               AgentFileUndoTransaction* undo = NULL) {
    std::wstring path;
    std::string error;
    if (!resolvePolicyPath(policy, requested, true, true, path, error))
        return "Permission denied or invalid path: " + error;
    if (oldText.empty()) return "Error: old_text must not be empty.";
    if (oldText.find('\0') != std::string::npos || newText.find('\0') != std::string::npos)
        return "Error: old_text and new_text must not contain NUL characters.";
    std::string bytes;
    if (!capReadBytes(path, CAP_FILE_BYTES, bytes, error)) return "Error: " + error;
    if (!isValidUtf8(bytes) || bytes.find('\0') != std::string::npos)
        return "Error: edit_file supports valid UTF-8 text files without NUL bytes. Read the file first and keep its encoding.";
    size_t count = 0, at = 0;
    while ((at = bytes.find(oldText, at)) != std::string::npos) {
        ++count;
        at += oldText.size();
    }
    if (count == 0) return "Error: old_text was not found; the file was not changed.";
    if (count > 1 && !replaceAll) {
        std::ostringstream out;
        out << "Error: old_text occurs " << count
            << " times; provide more context or set replace_all to \"true\". The file was not changed.";
        return out.str();
    }
    if (oldText == newText) {
        std::ostringstream out;
        out << "No change: old_text and new_text are identical (" << count << " match(es)).";
        return out.str();
    }
    std::string updated;
    if (newText.size() > oldText.size()) {
        size_t growth = (newText.size() - oldText.size()) * count;
        if (bytes.size() + growth > CAP_FILE_BYTES)
            return "Error: the edited result would exceed the 8 MiB edit limit; the file was not changed.";
    }
    updated.reserve(bytes.size() + (newText.size() > oldText.size()
                    ? (newText.size() - oldText.size()) * count : 0));
    at = 0;
    size_t copied = 0, replaced = 0;
    while (replaced < count) {
        size_t found = bytes.find(oldText, at);
        updated.append(bytes, copied, found - copied);
        updated += newText;
        at = found + oldText.size();
        copied = at;
        ++replaced;
        if (!replaceAll) break;
    }
    updated.append(bytes, copied, std::string::npos);
    AgentFileUndoAction undoAction;
    std::string undoError;
    if (!agentFileUndoPrepare(undo, "edit_file", &path, 1, undoAction, undoError))
        return "Error: file was not changed because the undo backup could not be created: " + undoError;
    if (!capWriteBytes(path, updated, false, error)) {
        std::string failure = "Error: " + error;
        agentFileUndoFinish(undo, undoAction, failure);
        return failure;
    }
    std::ostringstream out;
    out << "Edited " << utf8FromWide(path) << ": replaced " << count << " occurrence(s).";
    std::string result = out.str();
    agentFileUndoFinish(undo, undoAction, result);
    return result;
}

static std::string capCopyMoveFile(const AgentPolicy& policy, const std::string& source,
                                   const std::string& destination, bool move, bool overwrite,
                                   AgentFileUndoTransaction* undo = NULL) {
    std::wstring src, dst;
    std::string error;
    if (!resolvePolicyPath(policy, source, true, true, src, error))
        return "Permission denied or invalid path: " + error;
    if (!resolvePolicyPath(policy, destination, true, false, dst, error))
        return "Permission denied or invalid path: " + error;
    if (_wcsicmp(src.c_str(), dst.c_str()) == 0)
        return "Error: source and destination are the same path.";
    DWORD attrs = GetFileAttributesW(src.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return "Error: " + capError("Cannot inspect source", GetLastError());
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT))
        return "Error: this tool copies or moves files, not directories. Use run_command only if a directory operation is explicitly intended.";
    AgentFileUndoAction undoAction;
    std::string undoError;
    std::wstring undoPaths[2] = {src, dst};
    if (!agentFileUndoPrepare(undo, move ? "move_file" : "copy_file", undoPaths, 2,
                              undoAction, undoError))
        return "Error: the file was not changed because the undo backup could not be created: " + undoError;
    BOOL ok;
    if (move) {
        DWORD flags = MOVEFILE_COPY_ALLOWED | MOVEFILE_WRITE_THROUGH;
        if (overwrite) flags |= MOVEFILE_REPLACE_EXISTING;
        ok = MoveFileExW(src.c_str(), dst.c_str(), flags);
    } else {
        ok = CopyFileW(src.c_str(), dst.c_str(), overwrite ? FALSE : TRUE);
    }
    if (!ok) {
        DWORD code = GetLastError();
        std::string failure = "Error: " + capError(move ? "Cannot move file" : "Cannot copy file", code) +
               " The destination may already exist (set overwrite to \"true\" to replace a file).";
        agentFileUndoFinish(undo, undoAction, failure);
        return failure;
    }
    std::string result = std::string(move ? "Moved " : "Copied ") + utf8FromWide(src) +
           (move ? " -> " : " to ") + utf8FromWide(dst) + ".";
    agentFileUndoFinish(undo, undoAction, result);
    return result;
}

static bool capCreateDirectoryTree(const std::wstring& path, std::string& error) {
    if (path.empty()) {
        error = "Path is empty.";
        return false;
    }
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        if (attrs & FILE_ATTRIBUTE_DIRECTORY) return true;
        error = "A file with this name already exists.";
        return false;
    }
    DWORD missing = GetLastError();
    if (missing != ERROR_FILE_NOT_FOUND && missing != ERROR_PATH_NOT_FOUND) {
        error = capError("Cannot inspect directory", missing);
        return false;
    }
    size_t slash = path.find_last_of(L"\\/");
    if (slash == std::wstring::npos) {
        error = "Cannot find the parent directory.";
        return false;
    }
    std::wstring parent = path.substr(0, slash);
    if (parent.size() == 2 && parent[1] == L':') parent += L"\\";
    if (parent.empty() || (slash == 0 && path[0] == L'\\')) {
        error = "The drive root does not exist.";
        return false;
    }
    if (!capCreateDirectoryTree(parent, error)) return false;
    if (!CreateDirectoryW(path.c_str(), NULL)) {
        DWORD code = GetLastError();
        attrs = GetFileAttributesW(path.c_str());
        if (code == ERROR_ALREADY_EXISTS && attrs != INVALID_FILE_ATTRIBUTES &&
            (attrs & FILE_ATTRIBUTE_DIRECTORY)) return true;
        error = capError("Cannot create directory", code);
        return false;
    }
    return true;
}

static bool capIsFilesystemRoot(const std::wstring& path) {
    if (path.size() == 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) return true;
    wchar_t volume[MAX_PATH + 1];
    if (GetVolumePathNameW(path.c_str(), volume, MAX_PATH + 1)) {
        std::wstring v(volume);
        if (v.size() > 1 && (v[v.size() - 1] == L'\\' || v[v.size() - 1] == L'/')) {
            if (_wcsicmp(path.c_str(), v.c_str()) == 0) return true;
        }
    }
    // UNC share roots have at least two non-empty components after \\.
    if (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\') {
        size_t first = path.find_first_of(L"\\/", 2);
        if (first != std::wstring::npos) {
            size_t second = path.find_first_of(L"\\/", first + 1);
            if (second == std::wstring::npos) return true;
        }
    }
    return false;
}

static bool capBooleanValue(const std::string& text, bool defaultValue, bool& value) {
    if (text.empty()) { value = defaultValue; return true; }
    if (text == "true") { value = true; return true; }
    if (text == "false") { value = false; return true; }
    return false;
}

static std::string capMakeDirectory(const AgentPolicy& policy, const std::string& requested,
                                    AgentFileUndoTransaction* undo = NULL) {
    std::wstring path;
    std::string error;
    if (!resolvePolicyPath(policy, requested, true, false, path, error))
        return "Permission denied or invalid path: " + error;
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        if (attrs & FILE_ATTRIBUTE_DIRECTORY) return "Directory already exists: " + utf8FromWide(path);
        return "Error: a file with this name already exists.";
    }
    DWORD inspectCode = GetLastError();
    if (inspectCode != ERROR_FILE_NOT_FOUND && inspectCode != ERROR_PATH_NOT_FOUND)
        return "Error: " + capError("Cannot inspect directory", inspectCode);
    // capCreateDirectoryTree also creates missing ancestors.  Back up the
    // highest missing ancestor so undo removes every directory this call adds.
    std::wstring affected = path;
    for (;;) {
        size_t slash = affected.find_last_of(L"\\/");
        if (slash == std::wstring::npos || slash == 0) break;
        std::wstring parent = affected.substr(0, slash);
        if (parent.size() == 2 && parent[1] == L':') parent += L"\\";
        DWORD parentAttrs = GetFileAttributesW(parent.c_str());
        if (parentAttrs != INVALID_FILE_ATTRIBUTES) break;
        DWORD code = GetLastError();
        if (code != ERROR_FILE_NOT_FOUND && code != ERROR_PATH_NOT_FOUND) break;
        affected = parent;
        if (affected.size() == 3 && affected[1] == L':' && affected[2] == L'\\') break;
    }
    AgentFileUndoAction undoAction;
    std::string undoError;
    if (!agentFileUndoPrepare(undo, "create_directory", &affected, 1, undoAction, undoError))
        return "Error: the directory was not created because the undo backup could not be created: " + undoError;
    if (!capCreateDirectoryTree(path, error)) {
        std::string failure = "Error: " + error;
        agentFileUndoFinish(undo, undoAction, failure);
        return failure;
    }
    std::string result = "Created directory " + utf8FromWide(path) + ".";
    agentFileUndoFinish(undo, undoAction, result);
    return result;
}

static bool capRemoveTree(const std::wstring& path, int depth, std::string& error,
                          unsigned long long& removed) {
    if (depth > 64) {
        error = "Directory nesting exceeds the recursive delete limit.";
        return false;
    }
    std::wstring pattern = path;
    if (!pattern.empty() && pattern[pattern.size() - 1] != L'\\') pattern += L'\\';
    size_t prefixLength = pattern.size();
    pattern += L'*';
    WIN32_FIND_DATAW entry;
    HANDLE find = FindFirstFileW(pattern.c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) {
        DWORD code = GetLastError();
        // FindFirstFile reports an empty directory as "file not found".
        if (code == ERROR_FILE_NOT_FOUND || code == ERROR_NO_MORE_FILES) return true;
        error = capError("Cannot enumerate directory", code);
        return false;
    }
    bool ok = true;
    do {
        if (wcscmp(entry.cFileName, L".") == 0 || wcscmp(entry.cFileName, L"..") == 0) continue;
        std::wstring child = path;
        if (!child.empty() && child[child.size() - 1] != L'\\') child += L'\\';
        child += entry.cFileName;
        if ((entry.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(entry.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
            if (!capRemoveTree(child, depth + 1, error, removed)) {
                ok = false;
                break;
            }
            if (!RemoveDirectoryW(child.c_str())) {
                error = capError("Cannot remove subdirectory " + utf8FromWide(child), GetLastError());
                ok = false;
                break;
            }
            ++removed;
        } else {
            DWORD attrs = entry.dwFileAttributes;
            if ((attrs & FILE_ATTRIBUTE_READONLY) &&
                !SetFileAttributesW(child.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY)) {
                error = capError("Cannot clear read-only attribute", GetLastError());
                ok = false;
                break;
            }
            if ((attrs & FILE_ATTRIBUTE_DIRECTORY) ? !RemoveDirectoryW(child.c_str())
                                                    : !DeleteFileW(child.c_str())) {
                error = capError("Cannot delete " + utf8FromWide(child), GetLastError());
                ok = false;
                break;
            }
            ++removed;
        }
        if (removed > 500000) {
            error = "Recursive delete stopped after 500000 entries.";
            ok = false;
            break;
        }
    } while (FindNextFileW(find, &entry));
    DWORD nextError = GetLastError();
    FindClose(find);
    if (ok && nextError != ERROR_NO_MORE_FILES) {
        error = capError("Directory enumeration failed", nextError);
        ok = false;
    }
    return ok;
}

static std::string capDeletePath(const AgentPolicy& policy, const std::string& requested,
                                 bool recursive,
                                 AgentFileUndoTransaction* undo = NULL) {
    std::wstring path;
    std::string error;
    if (!resolvePolicyPath(policy, requested, true, true, path, error))
        return "Permission denied or invalid path: " + error;
    if (capIsFilesystemRoot(path))
        return "Error: refusing to delete a drive, volume or network-share root.";
    DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES)
        return "Error: " + capError("Cannot inspect path", GetLastError());
    bool directory = (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
    unsigned long long removed = 0;
    AgentFileUndoAction undoAction;
    std::string undoError;
    if (!agentFileUndoPrepare(undo, "delete_path", &path, 1, undoAction, undoError))
        return "Error: nothing was deleted because the undo backup could not be created: " + undoError;
    if (directory && !(attrs & FILE_ATTRIBUTE_REPARSE_POINT)) {
        if (recursive) {
            if (!capRemoveTree(path, 0, error, removed)) {
                std::string failure = "Error: " + error + " Some entries may already have been removed.";
                agentFileUndoFinish(undo, undoAction, failure);
                return failure;
            }
            if (!RemoveDirectoryW(path.c_str())) {
                std::string failure = "Error: " + capError("Cannot remove directory", GetLastError()) +
                       " Some entries may already have been removed.";
                agentFileUndoFinish(undo, undoAction, failure);
                return failure;
            }
        } else {
            if (!RemoveDirectoryW(path.c_str())) {
                DWORD code = GetLastError();
                std::string failure = "Error: " + capError("Cannot remove directory (it may not be empty; set recursive to \"true\" to delete its contents)", code) +
                       " Nothing was removed.";
                agentFileUndoFinish(undo, undoAction, failure);
                return failure;
            }
        }
        ++removed;
    } else {
        if (attrs & FILE_ATTRIBUTE_READONLY) {
            if (!SetFileAttributesW(path.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY)) {
                std::string failure = "Error: " + capError("Cannot clear read-only attribute", GetLastError());
                agentFileUndoFinish(undo, undoAction, failure);
                return failure;
            }
        }
        BOOL ok = directory ? RemoveDirectoryW(path.c_str()) : DeleteFileW(path.c_str());
        if (!ok) {
            std::string failure = "Error: " + capError("Cannot delete path", GetLastError());
            agentFileUndoFinish(undo, undoAction, failure);
            return failure;
        }
        removed = 1;
    }
    std::ostringstream out;
    out << "Deleted " << (directory ? "directory" : "file") << " " << utf8FromWide(path);
    if (recursive && directory) out << " and its contents (" << removed << " entries total)";
    out << ". Deletion is permanent and does not use the Recycle Bin.";
    std::string result = out.str();
    agentFileUndoFinish(undo, undoAction, result);
    return result;
}

// ---- Background processes -------------------------------------------------
struct CapJob {
    std::string id;
    DWORD pid;
    HANDLE process;
    HANDLE job;
    std::wstring stdoutPath;
    std::wstring stderrPath;
    std::string command;
    ULONGLONG startedTick;

    CapJob() : pid(0), process(NULL), job(NULL), startedTick(0) {}
};

static std::vector<CapJob*> gCapJobs;
static unsigned long gCapNextJob = 0;

static bool capJobRunning(const CapJob& job) {
    return WaitForSingleObject(job.process, 0) == WAIT_TIMEOUT;
}

static CapJob* capFindJob(const std::string& id) {
    for (size_t i = 0; i < gCapJobs.size(); ++i)
        if (gCapJobs[i]->id == id) return gCapJobs[i];
    return NULL;
}

static std::string capReadJobTail(const std::wstring& path, size_t want, bool& truncated) {
    truncated = false;
    if (want > 65536) want = 65536;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return "";
    LARGE_INTEGER size;
    ZeroMemory(&size, sizeof(size));
    std::string bytes;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0) {
        unsigned long long total = static_cast<unsigned long long>(size.QuadPart);
        if (total > want) truncated = true;
        LARGE_INTEGER offset;
        offset.QuadPart = total > want ? static_cast<LONGLONG>(total - want) : 0;
        if (SetFilePointerEx(file, offset, NULL, FILE_BEGIN)) {
            DWORD got = 0;
            bytes.resize(want);
            if (!ReadFile(file, &bytes[0], static_cast<DWORD>(want), &got, NULL)) got = 0;
            bytes.resize(got);
        }
    }
    CloseHandle(file);
    return bytes.empty() ? "" : decodeCommandOutput(bytes);
}

static std::string capDescribeJob(CapJob& job, bool includeOutput) {
    bool running = capJobRunning(job);
    DWORD exitCode = 0;
    if (!running) GetExitCodeProcess(job.process, &exitCode);
    ULONGLONG elapsed = GetTickCount64() - job.startedTick;
    std::ostringstream out;
    out << "{\"job_id\":" << capQuoted(job.id)
        << ",\"status\":" << capQuoted(running ? "running" : "exited")
        << ",\"pid\":\"" << job.pid << "\"";
    if (!running) out << ",\"exit_code\":" << exitCode;
    out << ",\"elapsed_ms\":" << elapsed;
    if (includeOutput) {
        bool cutOut = false, cutErr = false;
        std::string sout = capReadJobTail(job.stdoutPath, 32768, cutOut);
        std::string serr = capReadJobTail(job.stderrPath, 32768, cutErr);
        out << ",\"stdout\":" << capQuoted(sout)
            << ",\"stdout_tail_truncated\":" << (cutOut ? "true" : "false")
            << ",\"stderr\":" << capQuoted(serr)
            << ",\"stderr_tail_truncated\":" << (cutErr ? "true" : "false");
    }
    out << "}";
    return out.str();
}

static std::string capStartProcess(const AgentPolicy& policy, const std::string& command,
                                   const std::string& requestedCwd) {
    if (command.empty()) return "Error: command is empty.";
    if (command.find('\0') != std::string::npos || requestedCwd.find('\0') != std::string::npos ||
        !isValidUtf8(command) || !isValidUtf8(requestedCwd))
        return "Error: command and working directory must be valid UTF-8 without NUL characters.";
    if (gCapJobs.size() >= 64)
        return "Error: this process has reached the limit of 64 tracked background jobs (including exited jobs).";
    std::wstring cwd;
    std::string error;
    if (!requestedCwd.empty()) {
        if (!resolvePolicyPath(policy, requestedCwd, false, true, cwd, error))
            return "Error: invalid working_directory: " + error;
        DWORD attrs = GetFileAttributesW(cwd.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            return "Error: working_directory is not an existing directory.";
    } else if (!canonicalizeExistingDirectory(policy.workspace, cwd)) {
        return "Error: workspace is unavailable; provide an absolute working_directory.";
    }
    wchar_t tempBase[MAX_PATH + 1];
    DWORD tempLength = GetTempPathW(MAX_PATH + 1, tempBase);
    if (tempLength == 0 || tempLength > MAX_PATH) return "Error: cannot locate the temporary directory.";
    ++gCapNextJob;
    std::ostringstream idStream;
    idStream << "job-" << gCapNextJob;
    std::string jobId = idStream.str();
    SECURITY_ATTRIBUTES sa;
    ZeroMemory(&sa, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    // Some restricted hosts allow directory creation in %TEMP% but deny file
    // creation there. Test the actual redirected output handles before using
    // a candidate, then fall back to the local profile and finally workspace.
    std::vector<std::wstring> directories;
    directories.push_back(std::wstring(tempBase) + L"YuanAgent-jobs");
    wchar_t profile[MAX_PATH + 1];
    DWORD profileLength = GetEnvironmentVariableW(L"LOCALAPPDATA", profile, MAX_PATH + 1);
    if (profileLength > 0 && profileLength <= MAX_PATH)
        directories.push_back(std::wstring(profile, profileLength) + L"\\YuanAgent\\jobs");
    std::wstring workspaceDir;
    if (canonicalizeExistingDirectory(policy.workspace, workspaceDir))
        directories.push_back(workspaceDir + L"\\.yuanagent-jobs");
    std::wstring jobDir, outPath, errPath;
    HANDLE outHandle = INVALID_HANDLE_VALUE, errHandle = INVALID_HANDLE_VALUE;
    DWORD outError = 0, errError = 0;
    for (size_t i = 0; i < directories.size() && outHandle == INVALID_HANDLE_VALUE; ++i) {
        std::string directoryError;
        if (!capCreateDirectoryTree(directories[i], directoryError)) continue;
        std::wstring base = directories[i] + L"\\" + toWide(jobId) + L"-" +
                            std::to_wstring(GetCurrentProcessId()) + L"-" +
                            std::to_wstring(GetTickCount64());
        std::wstring candidateOut = base + L".out";
        std::wstring candidateErr = base + L".err";
        SetLastError(0);
        HANDLE outTest = CreateFileW(candidateOut.c_str(), GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        DWORD outTestError = outTest == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        SetLastError(0);
        HANDLE errTest = CreateFileW(candidateErr.c_str(), GENERIC_WRITE,
                                     FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                     &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, NULL);
        DWORD errTestError = errTest == INVALID_HANDLE_VALUE ? GetLastError() : 0;
        if (outTest != INVALID_HANDLE_VALUE && errTest != INVALID_HANDLE_VALUE) {
            jobDir = directories[i];
            outPath = candidateOut;
            errPath = candidateErr;
            outHandle = outTest;
            errHandle = errTest;
            break;
        }
        if (outTest != INVALID_HANDLE_VALUE) CloseHandle(outTest);
        if (errTest != INVALID_HANDLE_VALUE) CloseHandle(errTest);
        DeleteFileW(candidateOut.c_str());
        DeleteFileW(candidateErr.c_str());
        outError = outTestError ? outTestError : errTestError;
        errError = errTestError;
    }
    if (outHandle == INVALID_HANDLE_VALUE) {
        return "Error: cannot create background process output files (Win32 error " +
               std::to_string((unsigned long)outError) + ").";
    }
    SetLastError(0);
    HANDLE nulInput = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD nulError = nulInput == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    if (nulInput == INVALID_HANDLE_VALUE) {
        CloseHandle(outHandle);
        CloseHandle(errHandle);
        DeleteFileW(outPath.c_str());
        DeleteFileW(errPath.c_str());
        return "Error: " + capError("Cannot open the NUL input device", nulError);
    }
    std::vector<wchar_t> systemDirectory(32768, L'\0');
    UINT systemLength = GetSystemDirectoryW(&systemDirectory[0], 32768);
    std::wstring cmdExe = (systemLength > 0 && systemLength < 32768)
        ? std::wstring(&systemDirectory[0], systemLength) + L"\\cmd.exe" : L"cmd.exe";
    std::wstring commandLine = L"\"" + cmdExe + L"\" /D /S /C \"chcp 65001>nul& " +
                               toWide(command) + L"\"";
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof(si));
    ZeroMemory(&pi, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = nulInput;
    si.hStdOutput = outHandle;
    si.hStdError = errHandle;
    BOOL started = CreateProcessW(NULL, &commandLine[0], NULL, NULL, TRUE,
                                  CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP | CREATE_SUSPENDED,
                                  NULL, cwd.empty() ? NULL : cwd.c_str(), &si, &pi);
    DWORD startError = started ? 0 : GetLastError();
    CloseHandle(outHandle);
    CloseHandle(errHandle);
    CloseHandle(nulInput);
    if (!started) {
        DeleteFileW(outPath.c_str());
        DeleteFileW(errPath.c_str());
        std::ostringstream out;
        out << "Error: cannot start background process (Win32 error " << startError << ").";
        return out.str();
    }
    HANDLE job = CreateJobObjectW(NULL, NULL);
    bool assigned = false;
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
        ZeroMemory(&limits, sizeof(limits));
        // No KILL_ON_JOB_CLOSE: background jobs intentionally outlive a closed app.
        if (SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)) &&
            AssignProcessToJobObject(job, pi.hProcess)) assigned = true;
    }
    if (!assigned) {
        if (job) CloseHandle(job);
        job = NULL;
    }
    if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1)) {
        DWORD code = GetLastError();
        if (job) TerminateJobObject(job, 1); else TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        if (job) CloseHandle(job);
        DeleteFileW(outPath.c_str());
        DeleteFileW(errPath.c_str());
        return "Error: " + capError("Cannot start background process", code);
    }
    CloseHandle(pi.hThread);
    CapJob* tracked = new CapJob();
    tracked->id = jobId;
    tracked->pid = pi.dwProcessId;
    tracked->process = pi.hProcess;
    tracked->job = job;
    tracked->stdoutPath = outPath;
    tracked->stderrPath = errPath;
    tracked->command = command;
    tracked->startedTick = GetTickCount64();
    gCapJobs.push_back(tracked);
    std::ostringstream out;
    out << "Started " << jobId << " (pid " << tracked->pid
        << "). Use get_process to inspect output and exit status.";
    return out.str();
}

static std::string capGetProcess(const std::string& jobId) {
    CapJob* job = capFindJob(jobId);
    if (!job) return "Error: unknown job_id. Use list_processes to see tracked jobs.";
    return capDescribeJob(*job, true);
}

static std::string capStopProcess(const std::string& jobId) {
    CapJob* job = capFindJob(jobId);
    if (!job) return "Error: unknown job_id. Use list_processes to see tracked jobs.";
    if (!capJobRunning(*job)) return "Job " + jobId + " had already exited; no action taken.";
    BOOL ok = job->job ? TerminateJobObject(job->job, 1) : TerminateProcess(job->process, 1);
    if (!ok) {
        // If the job handle is unusable, still try the root process.
        ok = TerminateProcess(job->process, 1);
        if (!ok) return "Error: " + capError("Cannot stop process", GetLastError());
    }
    if (WaitForSingleObject(job->process, 3000) != WAIT_OBJECT_0)
        return "Error: stop was requested, but the process has not exited yet.";
    DWORD exitCode = 0;
    GetExitCodeProcess(job->process, &exitCode);
    return "Stopped " + jobId + " (exit code " + std::to_string((unsigned long)exitCode) + ").";
}

static std::string capListProcesses() {
    std::ostringstream out;
    out << "{\"jobs\":[";
    for (size_t i = 0; i < gCapJobs.size(); ++i) {
        if (i) out << ",";
        out << capDescribeJob(*gCapJobs[i], false);
    }
    out << "]}";
    return out.str();
}

// ---- Applications, windows and clipboard --------------------------------
static std::string capLaunchApplication(const AgentPolicy& policy, const std::string& requested,
                                        const std::string& arguments,
                                        const std::string& requestedDirectory) {
    std::wstring path, directory;
    std::string error;
    if (!resolvePolicyPath(policy, requested, false, true, path, error))
        return "Permission denied or invalid path: " + error;
    if (!requestedDirectory.empty() &&
        !resolvePolicyPath(policy, requestedDirectory, false, true, directory, error))
        return "Error: invalid working_directory: " + error;
    if (!directory.empty()) {
        DWORD attrs = GetFileAttributesW(directory.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY))
            return "Error: working_directory is not an existing directory.";
    }
    if (arguments.find('\0') != std::string::npos || !isValidUtf8(arguments))
        return "Error: arguments must be valid UTF-8 without NUL characters.";
    std::wstring wideArguments = toWide(arguments);
    HRESULT comResult = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool comInitialized = SUCCEEDED(comResult);
    SHELLEXECUTEINFOW info;
    ZeroMemory(&info, sizeof(info));
    info.cbSize = sizeof(info);
    info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOZONECHECKS;
    info.hwnd = NULL;
    info.lpVerb = NULL;
    info.lpFile = path.c_str();
    info.lpParameters = wideArguments.empty() ? NULL : wideArguments.c_str();
    info.lpDirectory = directory.empty() ? NULL : directory.c_str();
    info.nShow = SW_SHOWNORMAL;
    BOOL launched = ShellExecuteExW(&info);
    DWORD launchError = launched ? 0 : GetLastError();
    if (comInitialized) CoUninitialize();
    if (!launched) return "Error: " + capError("Cannot launch application", launchError);
    std::ostringstream out;
    out << "Launched " << utf8FromWide(path);
    if (info.hProcess) {
        out << " (pid " << GetProcessId(info.hProcess) << ")";
        CloseHandle(info.hProcess);
    }
    out << ".";
    return out.str();
}

struct CapWindowEntry {
    HWND hwnd;
    DWORD pid;
    std::wstring title;
};

static BOOL CALLBACK capEnumWindowsProc(HWND hwnd, LPARAM parameter) {
    std::vector<CapWindowEntry>* entries = reinterpret_cast<std::vector<CapWindowEntry>*>(parameter);
    if (entries->size() >= 512) return FALSE;
    if (!IsWindowVisible(hwnd)) return TRUE;
    wchar_t title[512];
    int length = GetWindowTextW(hwnd, title, 512);
    if (length <= 0) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    CapWindowEntry entry;
    entry.hwnd = hwnd;
    entry.pid = pid;
    entry.title.assign(title, static_cast<size_t>(length));
    entries->push_back(entry);
    return TRUE;
}

static std::vector<CapWindowEntry> capVisibleWindows() {
    std::vector<CapWindowEntry> entries;
    EnumWindows(capEnumWindowsProc, reinterpret_cast<LPARAM>(&entries));
    return entries;
}

static std::string capListWindows() {
    std::vector<CapWindowEntry> entries = capVisibleWindows();
    std::ostringstream out;
    out << "{\"windows\":[";
    for (size_t i = 0; i < entries.size(); ++i) {
        if (i) out << ",";
        out << "{\"window_id\":\"" << static_cast<unsigned long long>(
                   reinterpret_cast<ULONG_PTR>(entries[i].hwnd)) << "\",\"pid\":\""
            << entries[i].pid << "\",\"title\":" << capQuoted(utf8FromWide(entries[i].title)) << "}";
    }
    out << "]}";
    return out.str();
}

static std::string capActivateWindow(const std::string& windowIdText,
                                     const std::string& title,
                                     const std::string& contains) {
    HWND target = NULL;
    if (!windowIdText.empty()) {
        long long value = 0;
        if (!capParseInteger(windowIdText, value) || value <= 0)
            return "Error: window_id must be a positive decimal id from list_windows.";
        target = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(value));
        if (!IsWindow(target)) return "Error: no window exists with that window_id.";
    } else if (!title.empty() || !contains.empty()) {
        std::wstring wanted = wideLower(toWide(title));
        std::wstring part = wideLower(toWide(contains));
        std::vector<CapWindowEntry> entries = capVisibleWindows();
        std::vector<CapWindowEntry> matches;
        for (size_t i = 0; i < entries.size(); ++i) {
            std::wstring candidate = wideLower(entries[i].title);
            bool okay = !wanted.empty() ? candidate == wanted
                                        : candidate.find(part) != std::wstring::npos;
            if (okay) matches.push_back(entries[i]);
        }
        if (matches.size() != 1) {
            std::ostringstream out;
            if (matches.empty()) {
                out << "Error: no visible window matched. Use list_windows to inspect titles.";
            } else {
                out << "Error: " << matches.size()
                    << " windows matched; use a more specific title or window_id. Matches: ";
                for (size_t i = 0; i < matches.size(); ++i)
                    out << (i ? ", " : "") << matches[i].hwnd << " (pid " << matches[i].pid
                        << ") " << utf8FromWide(matches[i].title);
            }
            return out.str();
        }
        target = matches[0].hwnd;
    } else {
        return "Error: provide window_id or title/title_contains.";
    }
    if (IsIconic(target)) ShowWindow(target, SW_RESTORE);
    else ShowWindow(target, SW_SHOW);
    DWORD targetThread = GetWindowThreadProcessId(target, NULL);
    DWORD currentThread = GetCurrentThreadId();
    DWORD foregroundThread = GetWindowThreadProcessId(GetForegroundWindow(), NULL);
    bool attached = false;
    if (foregroundThread && foregroundThread != currentThread)
        attached = AttachThreadInput(currentThread, foregroundThread, TRUE) != FALSE;
    BringWindowToTop(target);
    SetForegroundWindow(target);
    SetFocus(target);
    if (attached) AttachThreadInput(currentThread, foregroundThread, FALSE);
    (void)targetThread;
    Sleep(80);
    if (GetForegroundWindow() != target)
        return "Error: Windows did not allow switching to that window. It may be modal, elevated, or on another desktop.";
    wchar_t caption[512];
    int length = GetWindowTextW(target, caption, 512);
    return "Activated window " + std::to_string(static_cast<unsigned long long>(
               reinterpret_cast<ULONG_PTR>(target))) + ": " +
           utf8FromWide(std::wstring(caption, length > 0 ? static_cast<size_t>(length) : 0));
}

static bool capOpenClipboard() {
    for (int i = 0; i < 8; ++i) {
        if (OpenClipboard(NULL)) return true;
        Sleep(25);
    }
    return false;
}

static std::string capReadClipboard() {
    if (!capOpenClipboard()) return "Error: " + capError("Cannot open clipboard", GetLastError());
    std::string result;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    if (data) {
        const wchar_t* text = static_cast<const wchar_t*>(GlobalLock(data));
        if (text) {
            size_t length = wcslen(text);
            const size_t limit = 131072;
            bool clipped = length > limit;
            if (clipped) length = limit;
            result = utf8FromWide(std::wstring(text, length));
            GlobalUnlock(data);
            if (clipped) result += "\n[Clipboard text truncated at 131072 characters.]";
        }
    } else if (GetLastError() != ERROR_SUCCESS) {
        DWORD code = GetLastError();
        CloseClipboard();
        return "Error: " + capError("Cannot read clipboard text", code);
    }
    CloseClipboard();
    return result.empty() ? "(clipboard contains no text)" : result;
}

static std::string capWriteClipboard(const std::string& utf8) {
    if (!isValidUtf8(utf8) || utf8.find('\0') != std::string::npos)
        return "Error: clipboard text must be valid UTF-8 without NUL characters.";
    if (utf8.size() > 2u * 1024u * 1024u)
        return "Error: clipboard text is too large (limit 2 MiB of UTF-8).";
    std::wstring wide = toWide(utf8);
    SIZE_T bytes = (wide.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return "Error: unable to allocate clipboard memory.";
    void* destination = GlobalLock(memory);
    if (!destination) {
        GlobalFree(memory);
        return "Error: unable to lock clipboard memory.";
    }
    CopyMemory(destination, wide.c_str(), bytes);
    GlobalUnlock(memory);
    if (!capOpenClipboard()) {
        GlobalFree(memory);
        return "Error: " + capError("Cannot open clipboard", GetLastError());
    }
    if (!EmptyClipboard()) {
        DWORD code = GetLastError();
        CloseClipboard();
        GlobalFree(memory);
        return "Error: " + capError("Cannot clear clipboard", code);
    }
    if (!SetClipboardData(CF_UNICODETEXT, memory)) {
        DWORD code = GetLastError();
        CloseClipboard();
        GlobalFree(memory);
        return "Error: " + capError("Cannot set clipboard text", code);
    }
    CloseClipboard();
    return "Copied " + std::to_string(static_cast<unsigned long long>(wide.size())) +
           " UTF-16 character(s) to the clipboard.";
}

// ---- Desktop screenshot and input ----------------------------------------
static bool capPngEncoder(CLSID& encoder) {
    UINT count = 0, bytes = 0;
    if (GetImageEncodersSize(&count, &bytes) != Ok || count == 0 || bytes == 0) return false;
    std::vector<unsigned char> storage(bytes);
    ImageCodecInfo* codecs = reinterpret_cast<ImageCodecInfo*>(&storage[0]);
    if (GetImageEncoders(count, bytes, codecs) != Ok) return false;
    for (UINT i = 0; i < count; ++i) {
        if (codecs[i].MimeType && wcscmp(codecs[i].MimeType, L"image/png") == 0) {
            encoder = codecs[i].Clsid;
            return true;
        }
    }
    return false;
}

static std::string capCaptureScreenshot(const AgentPolicy& policy,
                                        const std::string& requestedPath) {
    std::string requested = requestedPath;
    if (requested.empty()) {
        SYSTEMTIME now;
        GetLocalTime(&now);
        wchar_t name[80];
        swprintf(name, 80, L"screenshot-%04d%02d%02d-%02d%02d%02d.png",
                 now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
        requested = utf8FromWide(policy.workspace) +
                    ((!policy.workspace.empty() && policy.workspace[policy.workspace.size() - 1] == L'\\')
                         ? "" : "\\") + utf8FromWide(name);
    }
    std::wstring path;
    std::string error;
    if (!resolvePolicyPath(policy, requested, true, false, path, error))
        return "Permission denied or invalid path: " + error;
    int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (width <= 0 || height <= 0 || width > 32768 || height > 32768 ||
        static_cast<long long>(width) * height > 100000000LL)
        return "Error: the virtual desktop dimensions are unavailable or too large to capture.";
    CLSID png;
    if (!capPngEncoder(png))
        return "Error: GDI+ PNG encoder is unavailable.";
    HDC screen = GetDC(NULL);
    if (!screen) return "Error: cannot access the desktop display.";
    Gdiplus::Bitmap bitmap(width, height, PixelFormat32bppRGB);
    if (bitmap.GetLastStatus() != Ok) {
        ReleaseDC(NULL, screen);
        return "Error: cannot allocate the screenshot bitmap.";
    }
    Gdiplus::Graphics graphics(&bitmap);
    HDC target = graphics.GetHDC();
    BOOL copied = BitBlt(target, 0, 0, width, height, screen, left, top, SRCCOPY | CAPTUREBLT);
    DWORD copyError = copied ? 0 : GetLastError();
    graphics.ReleaseHDC(target);
    ReleaseDC(NULL, screen);
    if (!copied) return "Error: " + capError("Desktop capture failed", copyError);
    Gdiplus::Status status = bitmap.Save(path.c_str(), &png, NULL);
    if (status != Ok) {
        std::ostringstream out;
        out << "Error: cannot save screenshot (GDI+ status " << static_cast<int>(status)
            << "). Check that the path names a file in an existing writable directory.";
        return out.str();
    }
    std::ostringstream out;
    out << "Saved PNG screenshot " << width << "x" << height << " to " << utf8FromWide(path) << ".";
    return out.str();
}

static bool capMouseMove(int x, int y) {
    int left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int width = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int height = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (width <= 0 || height <= 0 || x < left || x >= left + width ||
        y < top || y >= top + height) return false;
    INPUT input;
    ZeroMemory(&input, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    input.mi.dx = width > 1 ? static_cast<LONG>(((static_cast<long long>(x - left) * 65535LL +
                    (width - 1) / 2) / (width - 1))) : 0;
    input.mi.dy = height > 1 ? static_cast<LONG>(((static_cast<long long>(y - top) * 65535LL +
                    (height - 1) / 2) / (height - 1))) : 0;
    return SendInput(1, &input, sizeof(INPUT)) == 1;
}

static bool capSendMouseButton(const std::string& button, bool down) {
    DWORD flag = MOUSEEVENTF_LEFTDOWN;
    if (button == "right") flag = down ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
    else if (button == "middle") flag = down ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
    else flag = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    INPUT input;
    ZeroMemory(&input, sizeof(input));
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flag;
    return SendInput(1, &input, sizeof(INPUT)) == 1;
}

static std::string capMouseMoveTool(const std::string& xText, const std::string& yText) {
    long long x = 0, y = 0;
    if (!capParseInteger(xText, x) || !capParseInteger(yText, y) || x < -32768 || x > 32767 ||
        y < -32768 || y > 32767)
        return "Error: x and y must be decimal desktop coordinates.";
    if (!capMouseMove(static_cast<int>(x), static_cast<int>(y)))
        return "Error: desktop coordinate is outside the virtual screen or SendInput was rejected.";
    return "Mouse moved to desktop pixel (" + std::to_string(static_cast<long long>(x)) + ", " +
           std::to_string(static_cast<long long>(y)) + ").";
}

static std::string capMouseClickTool(const std::string& xText, const std::string& yText,
                                     const std::string& requestedButton, bool doubleClick) {
    std::string button = requestedButton.empty() ? "left" : requestedButton;
    if (button != "left" && button != "right" && button != "middle")
        return "Error: button must be left, right or middle.";
    if (!xText.empty() || !yText.empty()) {
        std::string moved = capMouseMoveTool(xText, yText);
        if (moved.compare(0, 6, "Error:") == 0) return moved;
        Sleep(35);
    }
    int clicks = doubleClick ? 2 : 1;
    for (int i = 0; i < clicks; ++i) {
        if (!capSendMouseButton(button, true)) return "Error: SendInput rejected the mouse button press.";
        Sleep(35);
        if (!capSendMouseButton(button, false)) return "Error: SendInput rejected the mouse button release.";
        if (i + 1 < clicks) Sleep(70);
    }
    return std::string(doubleClick ? "Double-clicked " : "Clicked ") + button + " mouse button.";
}

static std::string capMouseDragTool(const std::string& fxText, const std::string& fyText,
                                    const std::string& txText, const std::string& tyText,
                                    long long duration) {
    long long fx = 0, fy = 0, tx = 0, ty = 0;
    if (!capParseInteger(fxText, fx) || !capParseInteger(fyText, fy) ||
        !capParseInteger(txText, tx) || !capParseInteger(tyText, ty) ||
        fx < -32768 || fx > 32767 || tx < -32768 || tx > 32767 ||
        fy < -32768 || fy > 32767 || ty < -32768 || ty > 32767)
        return "Error: drag coordinates must be decimal desktop pixels.";
    if (duration < 0 || duration > 10000) return "Error: duration_ms must be between 0 and 10000.";
    if (!capMouseMove(static_cast<int>(fx), static_cast<int>(fy)))
        return "Error: drag start is outside the virtual screen.";
    Sleep(45);
    if (!capSendMouseButton("left", true)) return "Error: SendInput rejected the drag start.";
    int steps = static_cast<int>(std::max<long long>(2, duration / 15));
    bool sent = true;
    for (int i = 1; i <= steps; ++i) {
        int x = static_cast<int>(fx + (tx - fx) * i / steps);
        int y = static_cast<int>(fy + (ty - fy) * i / steps);
        if (!capMouseMove(x, y)) { sent = false; break; }
        if (duration > 0) Sleep(static_cast<DWORD>(std::max<long long>(1, duration / steps)));
    }
    bool released = capSendMouseButton("left", false);
    if (!sent || !released) return "Error: mouse drag could not be completed; release was attempted.";
    return "Dragged with the left button from (" + std::to_string(fx) + ", " + std::to_string(fy) +
           ") to (" + std::to_string(tx) + ", " + std::to_string(ty) + ").";
}

static bool capKeyIsExtended(WORD vk) {
    return vk >= VK_PRIOR && vk <= VK_DOWN || vk == VK_INSERT || vk == VK_DELETE ||
           vk == VK_LWIN || vk == VK_RWIN || vk == VK_APPS;
}

static bool capSendVirtualKey(WORD vk, bool up) {
    INPUT input;
    ZeroMemory(&input, sizeof(input));
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    input.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) |
                       (capKeyIsExtended(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    return SendInput(1, &input, sizeof(INPUT)) == 1;
}

static void capSplitTokens(const std::wstring& text, std::vector<std::wstring>& tokens) {
    size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && (text[start] == L' ' || text[start] == L'\t' ||
               text[start] == L'+' || text[start] == L',')) ++start;
        size_t end = start;
        while (end < text.size() && text[end] != L' ' && text[end] != L'\t' &&
               text[end] != L'+' && text[end] != L',') ++end;
        if (end > start) tokens.push_back(wideLower(text.substr(start, end - start)));
        start = end + 1;
    }
}

static bool capModifierKey(const std::wstring& token, WORD& vk) {
    if (token == L"ctrl" || token == L"control") { vk = VK_CONTROL; return true; }
    if (token == L"shift") { vk = VK_SHIFT; return true; }
    if (token == L"alt" || token == L"menu") { vk = VK_MENU; return true; }
    if (token == L"win" || token == L"windows" || token == L"cmd") { vk = VK_LWIN; return true; }
    return false;
}

static bool capNamedVirtualKey(const std::wstring& token, WORD& vk) {
    if (token.size() == 1) {
        wchar_t c = token[0];
        if (c >= L'a' && c <= L'z') { vk = static_cast<WORD>((c - L'a') + L'A'); return true; }
        if (c >= L'0' && c <= L'9') { vk = static_cast<WORD>(c); return true; }
        SHORT mapped = VkKeyScanW(c);
        if (mapped != -1) { vk = static_cast<WORD>(mapped & 0xff); return true; }
    }
    struct KeyName { const wchar_t* name; WORD vk; };
    static const KeyName names[] = {
        {L"enter", VK_RETURN}, {L"return", VK_RETURN}, {L"tab", VK_TAB},
        {L"esc", VK_ESCAPE}, {L"escape", VK_ESCAPE}, {L"space", VK_SPACE},
        {L"backspace", VK_BACK}, {L"delete", VK_DELETE}, {L"del", VK_DELETE},
        {L"insert", VK_INSERT}, {L"home", VK_HOME}, {L"end", VK_END},
        {L"pageup", VK_PRIOR}, {L"pagedown", VK_NEXT},
        {L"up", VK_UP}, {L"down", VK_DOWN}, {L"left", VK_LEFT}, {L"right", VK_RIGHT},
        {L"plus", VK_OEM_PLUS}, {L"minus", VK_OEM_MINUS}, {L"period", VK_OEM_PERIOD}
    };
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
        if (token == names[i].name) { vk = names[i].vk; return true; }
    if (token.size() >= 2 && token[0] == L'f') {
        long long n = 0;
        if (capParseInteger(utf8FromWide(token.substr(1)), n) && n >= 1 && n <= 24) {
            vk = static_cast<WORD>(VK_F1 + n - 1);
            return true;
        }
    }
    return false;
}

static std::string capPressKeyTool(const std::string& key, const std::string& modifiers) {
    if (key.empty()) return "Error: key is empty.";
    std::wstring keyWide = toWide(key);
    std::vector<WORD> mods;
    std::wstring mainKey;
    // A chord such as "Ctrl+Shift+A" is accepted in key as a convenience.
    std::vector<std::wstring> keyParts;
    if (keyWide != L"+" && keyWide.find(L'+') != std::wstring::npos) {
        capSplitTokens(keyWide, keyParts);
        if (keyParts.size() >= 2) {
            for (size_t i = 0; i + 1 < keyParts.size(); ++i) {
                WORD vk = 0;
                if (!capModifierKey(keyParts[i], vk)) keyParts.clear();
                else mods.push_back(vk);
            }
            if (!keyParts.empty()) mainKey = keyParts.back();
        }
    }
    if (mainKey.empty()) {
        mainKey = wideLower(keyWide);
        size_t a = mainKey.find_first_not_of(L" \t");
        size_t b = mainKey.find_last_not_of(L" \t");
        if (a != std::wstring::npos) mainKey = mainKey.substr(a, b - a + 1);
    }
    WORD mainVk = 0;
    bool implicitShift = false;
    if (!capNamedVirtualKey(mainKey, mainVk))
        return "Error: unknown key name. Examples: A, 7, Enter, Tab, Esc, Space, Backspace, Delete, Up, Down, Left, Right, Home, End, PageUp, PageDown, F1..F24.";
    if (mainKey.size() == 1) {
        SHORT mapped = VkKeyScanW(mainKey[0]);
        if (mapped != -1 && (mapped & 0x100)) implicitShift = true;
    }
    std::vector<std::wstring> modTokens;
    capSplitTokens(wideLower(toWide(modifiers)), modTokens);
    for (size_t i = 0; i < modTokens.size(); ++i) {
        WORD vk = 0;
        if (!capModifierKey(modTokens[i], vk))
            return "Error: modifiers accepts Ctrl, Shift, Alt and Win (separated by +, comma or spaces).";
        mods.push_back(vk);
    }
    if (implicitShift) mods.push_back(VK_SHIFT);
    std::vector<WORD> pressed;
    bool okay = true;
    for (size_t i = 0; i < mods.size() && okay; ++i) {
        if (capSendVirtualKey(mods[i], false)) pressed.push_back(mods[i]);
        else okay = false;
        Sleep(12);
    }
    if (okay) {
        if (!capSendVirtualKey(mainVk, false)) okay = false;
        Sleep(22);
        if (!capSendVirtualKey(mainVk, true)) okay = false;
    }
    for (size_t i = pressed.size(); i > 0; --i) {
        Sleep(10);
        capSendVirtualKey(pressed[i - 1], true);
    }
    if (!okay) return "Error: SendInput rejected a keyboard event (it can be blocked by UIPI or a secure desktop).";
    return "Sent key " + utf8FromWide(mainKey) + ".";
}

static std::string capTypeTextTool(const std::string& text) {
    if (text.empty()) return "Error: text is empty.";
    if (!isValidUtf8(text) || text.find('\0') != std::string::npos)
        return "Error: text must be valid UTF-8 without NUL characters.";
    std::wstring wide = toWide(text);
    if (wide.size() > 16384) return "Error: text is too long for one call (limit 16384 UTF-16 code units).";
    size_t sentUnits = 0;
    for (size_t i = 0; i < wide.size(); ++i) {
        INPUT inputs[2];
        ZeroMemory(inputs, sizeof(inputs));
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wScan = wide[i];
        inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[1] = inputs[0];
        inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        if (SendInput(2, inputs, sizeof(INPUT)) != 2) {
            std::ostringstream out;
            out << "Error: SendInput rejected Unicode text after " << sentUnits
                << " UTF-16 unit(s). Some elevated or protected windows block synthetic input.";
            return out.str();
        }
        sentUnits += 1;
        if ((i & 7) == 7) Sleep(2);
    }
    return "Typed " + std::to_string(static_cast<unsigned long long>(wide.size())) +
           " UTF-16 unit(s) as Unicode text. Use press_key for Enter, Tab and shortcuts.";
}

// ---- Web page access and file downloads ----------------------------------
static bool capIsHttpUrl(const std::string& url, std::wstring& host, std::wstring& path,
                         INTERNET_PORT& port, bool& secure) {
    std::string lower = asciiLower(url.substr(0, std::min<size_t>(url.size(), 8)));
    if (lower.compare(0, 7, "http://") != 0 && lower.compare(0, 8, "https://") != 0)
        return false;
    if (url.size() > 4096) return false;
    return parseUrl(url, host, path, port, secure);
}

static std::string capCropText(const std::string& bytes, size_t maxBytes, bool& cropped) {
    cropped = bytes.size() > maxBytes;
    size_t end = cropped ? maxBytes : bytes.size();
    if (cropped && end > 0) {
        size_t start = end;
        while (start > 0 && (static_cast<unsigned char>(bytes[start - 1]) & 0xc0) == 0x80) --start;
        if (start > 0) {
            unsigned char lead = static_cast<unsigned char>(bytes[start - 1]);
            size_t need = 1;
            if ((lead & 0xe0) == 0xc0) need = 2;
            else if ((lead & 0xf0) == 0xe0) need = 3;
            else if ((lead & 0xf8) == 0xf0) need = 4;
            if (end - (start - 1) < need) end = start - 1;
        }
    }
    std::string prefix = bytes.substr(0, end);
    return decodeCommandOutput(prefix);
}

static std::string capFetchUrl(const std::string& url, const std::string& maxBytesText) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool secure = false;
    if (!capIsHttpUrl(url, host, path, port, secure))
        return "Error: url must be a valid http:// or https:// URL (up to 4096 bytes).";
    long long requestedMax = 262144;
    if (!maxBytesText.empty() && (!capParseInteger(maxBytesText, requestedMax) ||
                                  requestedMax < 1 || requestedMax > 4LL * 1024LL * 1024LL))
        return "Error: max_bytes must be an integer from 1 to 4194304.";
    HttpResult result;
    performHttpRequest(false, url, "", "", "Accept: text/html,text/plain,application/json,*/*\r\n",
                       false, 120000, result);
    if (result.optionError) return "Error: " + capError("TLS setup failed", result.optionError);
    if (result.transportError) return "Error: " + capError("HTTP request failed", result.transportError);
    if (result.status < 200 || result.status >= 300) {
        bool dummy = false;
        std::string excerpt = capCropText(result.body, 1200, dummy);
        return "Error: HTTP status " + std::to_string(static_cast<unsigned long>(result.status)) +
               (excerpt.empty() ? "." : ". Response excerpt: " + excerpt);
    }
    bool cropped = false;
    std::string body = capCropText(result.body, static_cast<size_t>(requestedMax), cropped);
    if (result.bodyTooLarge || cropped) {
        body += "\n\n[Response truncated by fetch_url";
        if (result.bodyTooLarge) body += "; the native GET response limit is 4 MiB";
        body += ". Use download_file for larger content.]";
    }
    return body;
}

static std::string capDownloadFile(const std::string& url, const std::wstring& destination,
                                   bool overwrite, long long maxBytes) {
    std::wstring host, path;
    INTERNET_PORT port = 0;
    bool secure = false;
    if (!capIsHttpUrl(url, host, path, port, secure))
        return "Error: url must be a valid http:// or https:// URL.";
    if (maxBytes < 1 || maxBytes > 512LL * 1024LL * 1024LL)
        return "Error: max_bytes must be between 1 and 536870912.";
    DWORD existing = GetFileAttributesW(destination.c_str());
    if (existing != INVALID_FILE_ATTRIBUTES) {
        if (!overwrite) return "Error: destination already exists; set overwrite to \"true\" to replace it.";
        if (existing & FILE_ATTRIBUTE_DIRECTORY) return "Error: destination is a directory.";
    }
    std::wstring partial = destination + L".yuanpart-" + std::to_wstring(GetCurrentProcessId()) +
                           L"-" + std::to_wstring(GetTickCount64());
    HANDLE file = CreateFileW(partial.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW,
                              FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return "Error: " + capError("Cannot create temporary download file beside the destination", GetLastError());
    std::string failure;
    HINTERNET session = NULL, connect = NULL, request = NULL;
    unsigned long long total = 0;
    do {
        EnvProxyChoice proxy = chooseHttpProxy(url, host, secure);
        session = WinHttpOpen(L"YuanAgent/1.0", proxy.accessType,
                              proxy.accessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? proxy.proxy.c_str() : WINHTTP_NO_PROXY_NAME,
                              proxy.accessType == WINHTTP_ACCESS_TYPE_NAMED_PROXY ? proxy.bypass.c_str() : WINHTTP_NO_PROXY_BYPASS,
                              0);
        if (!session) { failure = "Error: " + capError("Cannot open WinHTTP", GetLastError()); break; }
        if (!WinHttpSetTimeouts(session, 10000, 15000, 30000, 30000)) {
            failure = "Error: " + capError("Cannot configure the HTTP timeout", GetLastError()); break;
        }
        DWORD protocols = WINHTTP_FLAG_SECURE_PROTOCOL_TLS1_2;
        if (!WinHttpSetOption(session, WINHTTP_OPTION_SECURE_PROTOCOLS, &protocols, sizeof(protocols))) {
            failure = "Error: " + capError("TLS 1.2 setup failed (Windows 7 needs current Schannel/TLS updates)", GetLastError()); break;
        }
        applySystemProxy(session, host, port, secure);
        connect = WinHttpConnect(session, host.c_str(), port, 0);
        if (!connect) { failure = "Error: " + capError("Cannot connect for download", GetLastError()); break; }
        request = WinHttpOpenRequest(connect, L"GET", path.c_str(), NULL, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request) { failure = "Error: " + capError("Cannot create the HTTP request", GetLastError()); break; }
        if (!WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
            failure = "Error: " + capError("Cannot send the HTTP request", GetLastError()); break;
        }
        if (!WinHttpReceiveResponse(request, NULL)) {
            failure = "Error: " + capError("No HTTP response", GetLastError()); break;
        }
        DWORD status = 0, statusSize = sizeof(status);
        if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                 WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
            failure = "Error: " + capError("Cannot read HTTP status", GetLastError()); break;
        }
        if (status < 200 || status >= 300) {
            failure = "Error: download returned HTTP status " + std::to_string(static_cast<unsigned long>(status)) + ".";
            break;
        }
        LARGE_INTEGER contentLength;
        ZeroMemory(&contentLength, sizeof(contentLength));
        DWORD lengthSize = sizeof(contentLength);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER64,
                                WINHTTP_HEADER_NAME_BY_INDEX, &contentLength, &lengthSize, WINHTTP_NO_HEADER_INDEX) &&
            contentLength.QuadPart > maxBytes) {
            failure = "Error: Content-Length exceeds max_bytes (" + std::to_string(maxBytes) + ").";
            break;
        }
        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request, &available)) {
                failure = "Error: " + capError("Download read failed", GetLastError()); break;
            }
            if (available == 0) break;
            if (static_cast<unsigned long long>(available) + total > static_cast<unsigned long long>(maxBytes)) {
                failure = "Error: download exceeded max_bytes (" + std::to_string(maxBytes) + ").";
                break;
            }
            std::vector<unsigned char> buffer(available > 65536 ? 65536 : available);
            DWORD got = 0;
            if (!WinHttpReadData(request, &buffer[0], static_cast<DWORD>(buffer.size()), &got)) {
                failure = "Error: " + capError("Download read failed", GetLastError()); break;
            }
            if (got == 0) break;
            if (static_cast<unsigned long long>(got) + total > static_cast<unsigned long long>(maxBytes)) {
                failure = "Error: download exceeded max_bytes (" + std::to_string(maxBytes) + ").";
                break;
            }
            DWORD wrote = 0;
            if (!WriteFile(file, &buffer[0], got, &wrote, NULL) || wrote != got) {
                failure = "Error: " + capError("Cannot write downloaded data", GetLastError()); break;
            }
            total += got;
        }
    } while (false);
    if (request) WinHttpCloseHandle(request);
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    if (!failure.empty()) CloseHandle(file);
    else {
        if (!FlushFileBuffers(file)) failure = "Error: " + capError("Cannot flush downloaded file", GetLastError());
        CloseHandle(file);
    }
    if (failure.empty()) {
        DWORD flags = MOVEFILE_WRITE_THROUGH | (overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
        if (!MoveFileExW(partial.c_str(), destination.c_str(), flags)) {
            failure = "Error: " + capError("Cannot move completed download into place", GetLastError()) +
                      (overwrite ? "" : " The destination may have appeared while downloading.");
        }
    }
    if (!failure.empty()) {
        DeleteFileW(partial.c_str());
        return failure;
    }
    return "Downloaded " + std::to_string(total) + " bytes to " + utf8FromWide(destination) + ".";
}
