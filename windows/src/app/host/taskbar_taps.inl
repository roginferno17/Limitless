// Tablet taskbar taps while a game on the laptop must keep focus. Part of limitless.cpp, which includes it once.
// A real touch on the taskbar gives Explorer the focus, and games like Genshin Impact minimize at once. So the
// touch is not passed on: Limitless looks up which app button was tapped and shows, hides or starts that app on
// the tablet itself, without activating it.
#include <UIAutomation.h>
#include <appmodel.h>
#include <propkey.h>
#include <propsys.h>

static std::wstring lowerCopy(std::wstring s) {
    CharLowerBuffW(s.data(), (DWORD)s.size());
    return s;
}

// Taskbar ids can start with a known-folder id: {6D809377-...}\Folder\app.exe
static std::wstring expandTaskbarAppPath(const std::wstring& id) {
    if (id.empty() || id[0] != L'{') return id;
    const size_t end = id.find(L'}');
    GUID g{};
    PWSTR dir = nullptr;
    if (end == std::wstring::npos || FAILED(CLSIDFromString(id.substr(0, end + 1).c_str(), &g))) return id;
    std::wstring out = id;
    if (SUCCEEDED(SHGetKnownFolderPath(g, 0, nullptr, &dir))) out = dir + id.substr(end + 1);
    CoTaskMemFree(dir);
    return out;
}

static bool windowBelongsToTaskbarApp(HWND h, const std::wstring& id, const std::wstring& path) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (id.rfind(L"*PID", 0) == 0) return wcstoul(id.c_str() + 4, nullptr, 16) == pid;
    IPropertyStore* store = nullptr;
    if (SUCCEEDED(SHGetPropertyStoreForWindow(h, IID_PPV_ARGS(&store)))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        std::wstring own;
        if (SUCCEEDED(store->GetValue(PKEY_AppUserModel_ID, &v)) && v.vt == VT_LPWSTR && v.pwszVal) own = v.pwszVal;
        PropVariantClear(&v);
        store->Release();
        if (!own.empty()) return lowerCopy(own) == lowerCopy(id);
    }
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return false;
    wchar_t buf[1024] = {};
    UINT32 idLen = 1024;
    bool match = GetApplicationUserModelId(p, &idLen, buf) == ERROR_SUCCESS && lowerCopy(buf) == lowerCopy(id);
    DWORD n = 1024;
    if (!match && QueryFullProcessImageNameW(p, 0, buf, &n)) {
        const std::wstring exe = lowerCopy(buf);
        match = exe == lowerCopy(path) || (lowerCopy(id) == L"microsoft.windows.explorer" && exe.ends_with(L"\\explorer.exe"));
    }
    CloseHandle(p);
    return match;
}

struct TaskbarAppWindows { std::wstring id, path; std::vector<HWND> found; };
static BOOL CALLBACK taskbarAppWindowsProc(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<TaskbarAppWindows*>(lp);
    if (isTaskbarAppCandidate(h, true) && windowBelongsToTaskbarApp(h, ctx->id, ctx->path)) ctx->found.push_back(h);
    return TRUE;
}

// A window can still be the active one of its own thread while another app has the real focus, for example after
// Windows refused to bring it to the front. Restoring it in that state takes the focus even with
// SW_SHOWNOACTIVATE. Hiding it first ends that state.
static void dropOwnActivation(HWND h) {
    GUITHREADINFO gi{sizeof(gi)};
    if (!GetGUIThreadInfo(GetWindowThreadProcessId(h, nullptr), &gi) || gi.hwndActive != h) return;
    ShowWindowAsync(h, SW_HIDE);
    for (int i = 0; i < 20 && IsWindowVisible(h); i++) Sleep(15);
}

// Shows a window on the tablet, above the others there, and leaves focus alone.
static bool showOnTabletWithoutFocus(HWND h, HMONITOR tablet) {
    MONITORINFO mi{sizeof(mi)};
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetMonitorInfoW(tablet, &mi) || !GetWindowPlacement(h, &wp)) return false;
    const RECT a = mi.rcWork;
    RECT r = wp.rcNormalPosition;
    const bool elsewhere = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST) != tablet;
    const bool maximize = wp.showCmd == SW_SHOWMAXIMIZED || (IsIconic(h) && (wp.flags & WPF_RESTORETOMAXIMIZED));
    // Also when it would hang over the edge, as that part would cover the game.
    if (elsewhere || r.left < a.left || r.top < a.top || r.right > a.right || r.bottom > a.bottom) {
        const LONG w = std::min<LONG>(r.right - r.left, a.right - a.left), t = std::min<LONG>(r.bottom - r.top, a.bottom - a.top);
        r.left = a.left + (a.right - a.left - w) / 2;
        r.top = a.top + (a.bottom - a.top - t) / 2;
        r.right = r.left + w;
        r.bottom = r.top + t;
    }
    if (maximize) r = a; // maximizing would activate it, so fill the screen instead
    if (elsewhere || IsIconic(h) || !IsWindowVisible(h)) {
        dropOwnActivation(h);
        wp.flags = WPF_ASYNCWINDOWPLACEMENT;
        wp.showCmd = SW_SHOWNOACTIVATE;
        wp.rcNormalPosition = r;
        if (!SetWindowPlacement(h, &wp)) {
            ShowWindowAsync(h, SW_SHOWNOACTIVATE); // never leave it hidden
            return false;
        }
        for (int i = 0; i < 10 && (IsIconic(h) || !IsWindowVisible(h)); i++) Sleep(30);
        Sleep(60);
        // Changing to a screen with other scaling resizes the window, so place it once more, exactly.
        SetWindowPos(h, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        Sleep(120);
        // Some apps (Spotify) have a minimum size and end up larger than asked. Pull them back so nothing covers
        // the game, and keep the top row of pixels free if one covers the whole screen: Windows would treat it
        // as fullscreen and hide the taskbar.
        RECT now{};
        const RECT& m = mi.rcMonitor;
        if (GetWindowRect(h, &now)) {
            const LONG x = std::max(a.left, std::min(now.left, a.right - (now.right - now.left)));
            LONG y = std::max(a.top, std::min(now.top, a.bottom - (now.bottom - now.top)));
            if (now.right - now.left >= m.right - m.left && now.bottom - now.top >= m.bottom - m.top) y = m.top + 1;
            if (x != now.left || y != now.top)
                SetWindowPos(h, HWND_TOP, x, y, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
        }
    } else {
        SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
    }
    return !IsIconic(h) && MonitorFromWindow(h, MONITOR_DEFAULTTONULL) == tablet;
}

// Automation id of the taskbar app button at this point, without its "Appid: " prefix; empty for anything else.
static std::wstring taskbarAppIdAt(POINT pt) {
    std::wstring id;
    IUIAutomation* uia = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&uia)))) return id;
    IUIAutomationTreeWalker* walker = nullptr;
    uia->get_RawViewWalker(&walker);
    IUIAutomationElement* el = nullptr;
    uia->ElementFromPoint(pt, &el);
    for (int depth = 0; el && walker && depth < 6 && id.empty(); depth++) {
        BSTR b = nullptr;
        if (SUCCEEDED(el->get_CurrentAutomationId(&b)) && b) {
            const std::wstring s(b, SysStringLen(b));
            if (s.rfind(L"Appid: ", 0) == 0) id = s.substr(7);
        }
        SysFreeString(b);
        IUIAutomationElement* parent = nullptr;
        walker->GetParentElement(el, &parent);
        el->Release();
        el = parent;
    }
    if (el) el->Release();
    if (walker) walker->Release();
    uia->Release();
    return id;
}

static void runTaskbarTap(POINT pt, HWND game) {
    const HMONITOR tablet = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    TaskbarAppWindows app;
    app.id = taskbarAppIdAt(pt);
    if (app.id.empty()) { llog("taskbar tap: not an app button, ignored to keep the game open"); return; }
    app.path = expandTaskbarAppPath(app.id);
    llog("taskbar tap: " + utf8FromWide(app.id));
    EnumWindows(taskbarAppWindowsProc, reinterpret_cast<LPARAM>(&app)); // front to back
    if (std::find(app.found.begin(), app.found.end(), game) != app.found.end()) return; // the game's own button
    if (!app.found.empty()) {
        HWND h = app.found.front();
        // Already the front window on the tablet: hide it, as the taskbar does.
        HWND front = nullptr;
        for (HWND w = GetTopWindow(nullptr); w && !front; w = GetWindow(w, GW_HWNDNEXT)) {
            if (isTaskbarAppCandidate(w) && !IsIconic(w) && MonitorFromWindow(w, MONITOR_DEFAULTTONULL) == tablet) front = w;
        }
        const bool hide = front == h;
        const bool ok = hide ? ShowWindowAsync(h, SW_SHOWMINNOACTIVE) != FALSE : showOnTabletWithoutFocus(h, tablet);
        llog(!ok ? std::string("taskbar tap: the app window did not move to the tablet")
                 : hide ? "taskbar tap: app minimized, game keeps focus" : "taskbar tap: app shown on the tablet, game keeps focus");
        return;
    }
    const std::wstring target = L"shell:AppsFolder\\" + app.id;
    SHELLEXECUTEINFOW se{sizeof(se)};
    se.fMask = SEE_MASK_HMONITOR | SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    se.lpFile = target.c_str();
    se.nShow = SW_SHOWNOACTIVATE;
    se.hMonitor = tablet;
    const bool ok = ShellExecuteExW(&se) != FALSE;
    llog(ok ? "taskbar tap: app started for the tablet, game keeps focus"
            : "taskbar tap: could not start that app (err=" + std::to_string(GetLastError()) + ")");
    if (!ok) return;
    // Apps often reopen where they last were; bring the first window over if that is the laptop.
    for (int i = 0; i < 100 && g_app.running.load(); i++) {
        Sleep(100);
        app.found.clear();
        EnumWindows(taskbarAppWindowsProc, reinterpret_cast<LPARAM>(&app));
        if (app.found.empty()) continue;
        if (GetForegroundWindow() == game) showOnTabletWithoutFocus(app.found.front(), tablet);
        return;
    }
}

static void taskbarTapWithoutFocus(POINT pt, HWND game) {
    static std::atomic<bool> busy{false};
    if (busy.exchange(true)) return;
    std::thread([pt, game]() {
        setCurrentThreadName(L"TaskbarTap");
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        std::thread([]() { Sleep(700); busy.store(false); }).detach();
        runTaskbarTap(pt, game);
        if (SUCCEEDED(hr)) CoUninitialize();
    }).detach();
}
