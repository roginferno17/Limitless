// ADB, the embedded files and installing the tablet app. Part of limitless.cpp, which includes it once.
// ============================================================================ ADB
static bool runProcessCapture(const std::wstring& cmd, std::string& out, DWORD& exitCode) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    out.clear();
    exitCode = (DWORD)-1;
    if (!ok) {
        CloseHandle(rd);
        return false;
    }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    WaitForSingleObject(pi.hProcess, 15000);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return true;
}

static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

// ============================================================================ embedded runtime payload
// Packaged Limitless.exe embeds fonts, platform-tools adb (+DLLs), the tablet APK and the camera
// helper binaries as RCDATA (see windows/package.ps1). They are extracted to
// %LOCALAPPDATA%\Limitless\runtime on first launch / when the payload stamp changes so a single
// double-clickable exe is fully self-contained. Dev builds without embedded resources fall back to
// files next to the exe / system adb.
struct EmbeddedFileDef {
    int resId;
    const wchar_t* rel;
};
static const EmbeddedFileDef kEmbeddedFiles[] = {
    {201, L"fonts\\Geist-Regular.ttf"},
    {202, L"fonts\\Geist-Medium.ttf"},
    {203, L"fonts\\Geist-SemiBold.ttf"},
    {205, L"fonts\\GeistMono-Regular.ttf"},
    {206, L"fonts\\GeistMono-Medium.ttf"},
    {207, L"adb.exe"},
    {208, L"AdbWinApi.dll"},
    {209, L"AdbWinUsbApi.dll"},
    {210, L"limitless.apk"},
    {211, L"limitless_camtool.exe"},
    {212, L"limitless_vcam_source.dll"},
    {213, L"adb-NOTICE.txt"},
};
static std::wstring g_runtimeDirCache;

static std::wstring getExeDir() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring s(path, n);
    size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

static std::wstring getRuntimeDir() {
    if (!g_runtimeDirCache.empty()) return g_runtimeDirCache;
    wchar_t base[MAX_PATH] = {};
    std::wstring dir;
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH) > 0) {
        std::wstring root = std::wstring(base) + L"\\Limitless";
        CreateDirectoryW(root.c_str(), nullptr);
        dir = root + L"\\runtime";
    } else {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        dir = std::wstring(tmp) + L"Limitless\\runtime";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW((dir + L"\\fonts").c_str(), nullptr);
    g_runtimeDirCache = dir;
    return g_runtimeDirCache;
}

static const uint8_t* lockResourceBytes(int id, DWORD& size) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); // RT_RCDATA (unicode)
    if (!res) return nullptr;
    DWORD sz = SizeofResource(mod, res);
    if (sz == 0) return nullptr;
    HGLOBAL h = LoadResource(mod, res);
    if (!h) return nullptr;
    const void* p = LockResource(h);
    if (!p) return nullptr;
    size = sz;
    return (const uint8_t*)p;
}

static std::string resourceString(int id) {
    DWORD sz = 0;
    const uint8_t* p = lockResourceBytes(id, sz);
    return p ? std::string((const char*)p, sz) : std::string();
}

static bool writeBytesFile(const std::wstring& path, const uint8_t* data, DWORD len) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data, len, &written, nullptr);
    CloseHandle(h);
    if (!ok || written != len) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(path.c_str());
        if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    return true;
}

static bool fileSizeEquals(const std::wstring& path, DWORD expect) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    return fad.nFileSizeLow == expect && fad.nFileSizeHigh == 0;
}

static void prepareRuntimePayload() {
    static bool done = false;
    if (done) return;
    done = true;
    DWORD anySize = 0;
    if (!lockResourceBytes(201, anySize)) return; // dev build: no embedded runtime payload
    std::wstring dir = getRuntimeDir();
    std::string stamp = resourceString(199);
    std::wstring stampPath = dir + L"\\.stamp";
    std::string curStamp;
    {
        HANDLE h = CreateFileW(stampPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            char buf[256];
            DWORD n = 0;
            if (ReadFile(h, buf, sizeof(buf), &n, nullptr)) curStamp.assign(buf, n);
            CloseHandle(h);
        }
    }
    bool force = (stamp != curStamp);
    int extracted = 0, failed = 0;
    for (const auto& f : kEmbeddedFiles) {
        DWORD sz = 0;
        const uint8_t* p = lockResourceBytes(f.resId, sz);
        if (!p) continue;
        std::wstring target = dir + L"\\" + f.rel;
        bool sameSize = fileSizeEquals(target, sz);
        if (!force && sameSize) continue;
        if (writeBytesFile(target, p, sz)) extracted++;
        else if (sameSize) {
            // Existing file matches the embedded resource size but is locked by a running child
            // (e.g. the persistent adb server): keep using it instead of failing the payload update.
            extracted++;
        } else {
            failed++;
            llog("runtime: failed to extract embedded resource id " + std::to_string(f.resId));
        }
    }
    if (!stamp.empty() && failed == 0) writeBytesFile(stampPath, (const uint8_t*)stamp.data(), (DWORD)stamp.size());
    if (extracted > 0 || failed > 0) {
        llog("runtime: prepared " + std::to_string(extracted) + " embedded file(s)" + (failed ? " (" + std::to_string(failed) + " failed)" : ""));
    }
}

static bool setAdbPathFromWide(const std::wstring& p) {
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    char a[MAX_PATH * 2];
    if (WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, a, sizeof(a), nullptr, nullptr) <= 0) return false;
    std::lock_guard<std::mutex> lk(g_adbMu);
    g_app.adbPath = a;
    return true;
}

static void findAdb() {
    // 1) bundled next to the exe (dev / portable folder), 2) extracted single-file runtime payload
    if (setAdbPathFromWide(getExeDir() + L"\\adb.exe")) return;
    if (setAdbPathFromWide(getRuntimeDir() + L"\\adb.exe")) return;
    // 3) existing workstation installs, 4) PATH
    wchar_t base[MAX_PATH];
    const wchar_t* rels[] = {L"\\Android\\Sdk\\platform-tools\\adb.exe", L"\\platform-tools\\adb.exe"};
    const wchar_t* envs[] = {L"LOCALAPPDATA", L"USERPROFILE"};
    for (auto e : envs) {
        if (GetEnvironmentVariableW(e, base, MAX_PATH) == 0) continue;
        for (auto rel : rels) {
            if (setAdbPathFromWide(std::wstring(base) + rel)) return;
        }
    }
    wchar_t buf[MAX_PATH];
    DWORD n = SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) setAdbPathFromWide(buf);
}

static bool adb(const std::string& args, std::string& out, DWORD* code = nullptr) {
    std::string adbPath;
    {
        std::lock_guard<std::mutex> lk(g_adbMu);
        adbPath = g_app.adbPath;
    }
    if (adbPath.empty()) { findAdb(); std::lock_guard<std::mutex> lk(g_adbMu); adbPath = g_app.adbPath; }
    if (adbPath.empty()) { out = "adb.exe not found"; return false; }
    auto toWide = [](const std::string& s) {
        std::wstring w;
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        if (n > 0) { w.resize(n - 1); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); }
        return w;
    };
    std::wstring wadb = toWide(adbPath);
    std::wstring wargs = toWide(args);
    std::wstring cmd = L"\"" + wadb + L"\" " + wargs;
    DWORD c = 0;
    bool ok = runProcessCapture(cmd, out, c);
    if (code) *code = c;
    return ok && c == 0;
}

/** Device guard: every command goes to -s dd5697a0 only after verifying product device is nabu. */
static bool adbTablet(const std::string& shellArgs, std::string& out, DWORD* code = nullptr) {
    return adb(std::string("-s ") + kSerial + " " + shellArgs, out, code);
}

static bool verifyTablet(std::string& err) {
    std::string out;
    if (!adb(std::string("-s ") + kSerial + " get-state", out)) {
        err = "Tablet dd5697a0 not found (USB debugging authorized?)";
        return false;
    }
    if (trim(out) != "device") {
        err = "Tablet state: " + trim(out);
        return false;
    }
    if (!adbTablet("shell getprop ro.product.device", out) || trim(out) != "nabu") {
        err = "Device guard mismatch (expected nabu, got '" + trim(out) + "')";
        return false;
    }
    if (!adbTablet("shell getprop ro.product.model", out) || trim(out) != "21051182G") {
        err = "Device guard mismatch (expected model 21051182G, got '" + trim(out) + "')";
        return false;
    }
    return true;
}

// True while Windows lists the tablet as plugged in. Costs well under a millisecond, so the reconnect
// supervisor asks this instead of starting adb over and over while nothing is attached.
static bool tabletUsbPresent() {
    static const bool skip = GetEnvironmentVariableW(L"LIMITLESS_SKIP_USB_CHECK", nullptr, 0) > 0; // tests only
    if (skip) return true;
    static std::wstring suffix;
    if (suffix.empty()) {
        suffix = L"\\";
        for (const char* c = kSerial; *c; c++) suffix += (wchar_t)*c;
    }
    const ULONG flags = CM_GETIDLIST_FILTER_ENUMERATOR | CM_GETIDLIST_FILTER_PRESENT;
    ULONG len = 0;
    if (CM_Get_Device_ID_List_SizeW(&len, L"USB", flags) != CR_SUCCESS || len < 2) return true; // unknown: just try
    std::vector<wchar_t> ids(len + 256);
    if (CM_Get_Device_ID_ListW(L"USB", ids.data(), (ULONG)ids.size(), flags) != CR_SUCCESS) return true;
    for (const wchar_t* id = ids.data(); *id; id += wcslen(id) + 1) {
        const size_t n = wcslen(id);
        if (n > suffix.size() && _wcsicmp(id + n - suffix.size(), suffix.c_str()) == 0) return true;
    }
    return false;
}

static bool ensureForwards() {
    std::string out;
    for (int p : {kPortVideo, kPortControl, kPortTelemetry, kPortAudio, kPortCamera}) {
        char buf[64];
        snprintf(buf, sizeof(buf), "forward tcp:%d tcp:%d", p, p);
        if (!adb(std::string("-s ") + kSerial + " " + buf, out)) return false;
    }
    return true;
}

static std::string bundledApkPathUtf8() {
    std::wstring candidates[2] = {getRuntimeDir() + L"\\limitless.apk", getExeDir() + L"\\limitless.apk"};
    for (auto& p : candidates) {
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return wideToUtf8Small(p.c_str());
    }
    return "";
}

// Ensures the Limitless tablet app is installed and at least the bundled versionCode (auto-installs
// or updates it from the APK embedded in the exe / placed next to the exe).
static bool ensureTabletAppInstalled(std::string& err) {
    std::string out;
    int installed = -1;
    if (adbTablet("shell cmd package list packages --show-versioncode dev.limitless.app", out)) {
        size_t p = out.find("package:dev.limitless.app");
        if (p != std::string::npos) {
            size_t v = out.find("versionCode:", p);
            if (v != std::string::npos) installed = atoi(out.c_str() + v + 12);
        }
    }
    if (installed >= kTabletAppVersionCode) return true;
    std::string apk = bundledApkPathUtf8();
    if (apk.empty()) {
        if (installed >= 0) return true; // older installed app remains usable without bundled APK
        err = "tablet app not installed and bundled APK missing";
        return false;
    }
    llog(std::string("tablet app ") + (installed < 0 ? "missing" : "outdated (versionCode " + std::to_string(installed) + ")") +
         "; installing bundled APK versionCode=" + std::to_string(kTabletAppVersionCode));
    setStatus("Installing Limitless tablet app...");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    if (!adb(std::string("-s ") + kSerial + " install -r \"" + apk + "\"", out)) {
        err = "tablet app install failed: " + trim(out);
        return false;
    }
    llog("tablet app installed from bundled APK");
    return true;
}


