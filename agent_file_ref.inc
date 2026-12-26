// Explicit @file references for the composer.  A reference is inserted as
// @"relative/path" (or @"C:\...\outside" when outside the workspace), which
// is visually distinct from a path typed in ordinary prose.

struct UiFileRefItem {
    std::wstring name;
    std::wstring relative;
    bool isDir;
};

struct UiFileRefSpan {
    size_t start;
    size_t end;
    std::wstring query;
    bool active;
};

static const size_t UI_FILE_REF_MAX_ITEMS = 8;
static const size_t UI_FILE_REF_MAX_DROP = 12;
static const size_t UI_FILE_REF_MAX_SCAN = 4000;
static const int UI_FILE_REF_MAX_DEPTH = 4;

static bool uiFileRefIsSep(wchar_t c) {
    return c == L'\\' || c == L'/';
}

static std::wstring uiFileRefTrimTrailingSep(std::wstring path) {
    while (path.size() > 3 && uiFileRefIsSep(path[path.size() - 1]))
        path.erase(path.size() - 1);
    return path;
}

static std::wstring uiFileRefCanonical(std::wstring path) {
    for (size_t i = 0; i < path.size(); ++i)
        if (path[i] == L'/') path[i] = L'\\';
    return uiFileRefTrimTrailingSep(path);
}

static std::wstring uiFileRefJoin(const std::wstring& dir, const std::wstring& name) {
    std::wstring base = uiFileRefCanonical(dir);
    if (base.empty()) return name;
    if (uiFileRefIsSep(base[base.size() - 1])) return base + name;
    return base + L"\\" + name;
}

static bool uiFileRefStartsWith(const std::wstring& value, const std::wstring& prefix) {
    return value.size() >= prefix.size() &&
           _wcsnicmp(value.c_str(), prefix.c_str(), prefix.size()) == 0;
}

static std::wstring uiFileRefRelative(const std::wstring& root, const std::wstring& path) {
    std::wstring r = uiFileRefCanonical(root);
    std::wstring p = uiFileRefCanonical(path);
    if (r.empty() || p.empty()) return std::wstring();
    if (!uiFileRefStartsWith(p, r)) return std::wstring();
    if (p.size() == r.size()) return std::wstring();
    if (!uiFileRefIsSep(p[r.size()]) && r[r.size() - 1] != L'\\')
        return std::wstring();
    size_t start = r.size();
    while (start < p.size() && uiFileRefIsSep(p[start])) ++start;
    return p.substr(start);
}

static std::wstring uiFileRefToken(const std::wstring& path) {
    return L"@\"" + path + L"\"";
}

static bool uiFileRefSkipDir(const std::wstring& name) {
    if (name.empty() || name[0] == L'.') return true;
    return _wcsicmp(name.c_str(), L"node_modules") == 0 ||
           _wcsicmp(name.c_str(), L"__pycache__") == 0 ||
           _wcsicmp(name.c_str(), L"$RECYCLE.BIN") == 0 ||
           _wcsicmp(name.c_str(), L"System Volume Information") == 0;
}

static bool uiFileRefContainsI(const std::wstring& value, const std::wstring& needle) {
    if (needle.empty()) return true;
    if (value.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= value.size(); ++i) {
        if (_wcsnicmp(value.c_str() + i, needle.c_str(), needle.size()) == 0) return true;
    }
    return false;
}

static void uiFileRefScan(const std::wstring& root, const std::wstring& relDir,
                          const std::wstring& query, int depth, size_t& scanned,
                          std::vector<UiFileRefItem>& out) {
    if (out.size() >= UI_FILE_REF_MAX_ITEMS * 4 || scanned >= UI_FILE_REF_MAX_SCAN ||
        depth > UI_FILE_REF_MAX_DEPTH) return;
    std::wstring dir = relDir.empty() ? root : uiFileRefJoin(root, relDir);
    WIN32_FIND_DATAW find;
    HANDLE handle = FindFirstFileW(uiFileRefJoin(dir, L"*").c_str(), &find);
    if (handle == INVALID_HANDLE_VALUE) return;
    do {
        if (scanned >= UI_FILE_REF_MAX_SCAN || out.size() >= UI_FILE_REF_MAX_ITEMS * 4) break;
        const std::wstring name = find.cFileName;
        if (name == L"." || name == L".." || uiFileRefSkipDir(name)) continue;
        ++scanned;
        bool isDir = (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        std::wstring rel = relDir.empty() ? name : uiFileRefJoin(relDir, name);
        if (uiFileRefContainsI(name, query)) {
            UiFileRefItem item;
            item.name = name;
            item.relative = rel;
            item.isDir = isDir;
            out.push_back(item);
        }
        if (isDir) uiFileRefScan(root, rel, query, depth + 1, scanned, out);
    } while (FindNextFileW(handle, &find));
    FindClose(handle);
}

static std::vector<UiFileRefItem> uiFileRefCandidates(const std::wstring& root,
                                                      const std::wstring& query,
                                                      size_t limit = UI_FILE_REF_MAX_ITEMS) {
    std::vector<UiFileRefItem> all;
    if (!root.empty()) {
        size_t scanned = 0;
        uiFileRefScan(root, std::wstring(), query, 0, scanned, all);
    }
    std::stable_sort(all.begin(), all.end(),
        [&query](const UiFileRefItem& a, const UiFileRefItem& b) {
            bool pa = query.empty() ? true : _wcsnicmp(a.name.c_str(), query.c_str(), query.size()) == 0;
            bool pb = query.empty() ? true : _wcsnicmp(b.name.c_str(), query.c_str(), query.size()) == 0;
            if (pa != pb) return pa > pb;
            if (a.isDir != b.isDir) return !a.isDir && b.isDir;
            return _wcsicmp(a.relative.c_str(), b.relative.c_str()) < 0;
        });
    if (all.size() > limit) all.resize(limit);
    return all;
}

static UiFileRefSpan uiFileRefFindAtCaret(const std::wstring& text, size_t caret) {
    UiFileRefSpan span = {0, 0, L"", false};
    if (caret > text.size()) caret = text.size();
    size_t start = caret;
    while (start > 0) {
        wchar_t c = text[start - 1];
        if (c == L' ' || c == L'\t' || c == L'\r' || c == L'\n' || c == L'"') break;
        --start;
    }
    if (start >= text.size() || text[start] != L'@') return span;
    if (start > 0 && text[start - 1] != L' ' && text[start - 1] != L'\t' &&
        text[start - 1] != L'\r' && text[start - 1] != L'\n') return span;
    span.start = start;
    span.end = caret;
    span.query = text.substr(start + 1, caret - start - 1);
    span.active = span.query.find_first_of(L"\"\r\n") == std::wstring::npos;
    return span;
}

static std::wstring uiFileRefApply(const std::wstring& text, const UiFileRefSpan& span,
                                   const std::wstring& path, size_t& newCaret) {
    std::wstring token = uiFileRefToken(path);
    if (span.end >= text.size() || (text[span.end] != L' ' &&
        text[span.end] != L'\t' && text[span.end] != L'\r' && text[span.end] != L'\n'))
        token += L" ";
    newCaret = span.start + token.size();
    return text.substr(0, span.start) + token + text.substr(span.end);
}

static std::wstring uiFileRefFromDrops(const std::vector<std::wstring>& paths,
                                       const std::wstring& workspace, size_t maxItems = UI_FILE_REF_MAX_DROP) {
    std::wstring result;
    size_t count = 0;
    for (size_t i = 0; i < paths.size() && count < maxItems; ++i) {
        std::wstring path = uiFileRefCanonical(paths[i]);
        if (path.empty()) continue;
        std::wstring rel = uiFileRefRelative(workspace, path);
        bool isDir = false;
        WIN32_FILE_ATTRIBUTE_DATA attrs;
        if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &attrs) &&
            (attrs.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY))
            isDir = true;
        std::wstring display = rel.empty() ? path : rel;
        if (isDir && !display.empty() && !uiFileRefIsSep(display[display.size() - 1]))
            display += L"\\";
        if (!result.empty()) result += L" ";
        result += uiFileRefToken(display);
        ++count;
    }
    return result;
}
