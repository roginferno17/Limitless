// Immersive mode and moving windows back when the tablet leaves. Part of limitless.cpp, which includes it once.
// ============================================================================ immersive mode
// Hides the secondary-display taskbar on the Tablet/VDD monitor AND expands that monitor's work
// area to the full monitor rect so maximized windows / the desktop extend all the way to the
// bottom boundary (no empty taskbar strip). Restores the original work area and taskbar on off,
// disconnect, control loss, host exit, and recovers after an unclean exit via a registry backup.
static void sendImmersiveState() {
    if (!g_app.connected.load()) return;
    uint8_t p[4] = {(uint8_t)(g_immersive.load() ? 1 : 0), 0, 0, 0};
    sendCtrl(18, p, 4);
}

static bool immersiveRectEq(const RECT& a, const RECT& b) {
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}
static std::string immersiveRectStr(const RECT& r) {
    return std::to_string(r.left) + "," + std::to_string(r.top) + "-" + std::to_string(r.right) + "," + std::to_string(r.bottom);
}

static void immersiveBackupSave(const RECT& mon, const RECT& work, bool taskbarVisible) {
    wchar_t buf[160] = {};
    swprintf(buf, 160, L"%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%d",
             mon.left, mon.top, mon.right, mon.bottom, work.left, work.top, work.right, work.bottom, taskbarVisible ? 1 : 0);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"immersiveBackup", REG_SZ, buf,
                    (DWORD)((wcslen(buf) + 1) * sizeof(wchar_t)));
}
static bool immersiveBackupLoad(RECT& mon, RECT& work, bool& taskbarVisible) {
    wchar_t buf[160] = {};
    DWORD sz = sizeof(buf), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"immersiveBackup", RRF_RT_REG_SZ, &type, buf, &sz) != ERROR_SUCCESS) return false;
    buf[159] = 0;
    int vis = 0;
    if (swscanf(buf, L"%ld,%ld,%ld,%ld,%ld,%ld,%ld,%ld,%d",
                &mon.left, &mon.top, &mon.right, &mon.bottom,
                &work.left, &work.top, &work.right, &work.bottom, &vis) != 9) return false;
    taskbarVisible = vis != 0;
    return true;
}
static void immersiveBackupClear() {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"immersiveBackup");
}

struct ImmersiveEnumCtx {
    RECT tablet{};
    std::vector<HWND> handles;
};
static BOOL CALLBACK immersiveEnumTaskbarsProc(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<ImmersiveEnumCtx*>(lp);
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 63);
    if (wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) return TRUE;
    RECT r{};
    if (!GetWindowRect(h, &r)) return TRUE;
    RECT inter{};
    if (!IntersectRect(&inter, &r, &ctx->tablet)) return TRUE;
    ctx->handles.push_back(h);
    return TRUE;
}
static void immersiveCollectTaskbars(const RECT& tablet, std::vector<HWND>& out) {
    out.clear();
    ImmersiveEnumCtx ctx;
    ctx.tablet = tablet;
    EnumWindows(immersiveEnumTaskbarsProc, (LPARAM)&ctx);
    out = std::move(ctx.handles);
}

// Hide every Shell_SecondaryTrayWnd intersecting the tablet monitor (including taskbars that
// Explorer re-created after the toggle). Returns the number of windows hidden right now.
static int immersiveHideTaskbarsLocked(const RECT& tablet) {
    for (size_t i = 0; i < g_immersiveTaskbars.size();) {
        if (!IsWindow(g_immersiveTaskbars[i])) {
            g_immersiveTaskbars.erase(g_immersiveTaskbars.begin() + (ptrdiff_t)i);
            if (i < g_immersiveTaskbarWasVisible.size()) g_immersiveTaskbarWasVisible.erase(g_immersiveTaskbarWasVisible.begin() + (ptrdiff_t)i);
        } else {
            i++;
        }
    }
    std::vector<HWND> found;
    immersiveCollectTaskbars(tablet, found);
    for (HWND h : found) {
        if (!IsWindow(h)) continue;
        bool known = false;
        for (HWND k : g_immersiveTaskbars) { if (k == h) { known = true; break; } }
        if (!known) {
            BOOL vis = IsWindowVisible(h);
            g_immersiveTaskbars.push_back(h);
            g_immersiveTaskbarWasVisible.push_back(vis);
        }
    }
    int hidden = 0;
    for (size_t i = 0; i < g_immersiveTaskbars.size(); i++) {
        HWND h = g_immersiveTaskbars[i];
        if (IsWindow(h) && IsWindowVisible(h)) {
            ShowWindow(h, SW_HIDE);
            hidden++;
        }
    }
    return hidden;
}

struct ImmersiveMonitor {
    HMONITOR hmon = nullptr;
    RECT full{};
    RECT work{};
};
static bool immersiveResolveTabletMonitor(ImmersiveMonitor& out) {
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) return false;
    POINT c{(t.rect.left + t.rect.right) / 2, (t.rect.top + t.rect.bottom) / 2};
    HMONITOR hm = MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST);
    if (!hm) return false;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hm, &mi)) return false;
    out.hmon = hm;
    out.full = mi.rcMonitor;
    out.work = mi.rcWork;
    return true;
}

struct ImmersiveAdjustCtx {
    RECT mon{};
    RECT from{};
    RECT to{};
    int adjusted = 0;
};
static bool isShellSystemWindow(HWND h) {
    wchar_t cls[64] = {};
    if (!h || !GetClassNameW(h, cls, 63)) return true;
    static const wchar_t* shellCls[] = {
        L"Progman", L"WorkerW", L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd", L"TaskListThumbnailWnd",
        L"Windows.UI.Core.CoreWindow", L"XamlExplorerHostIslandWindow", L"ApplicationManager_ImmersiveShellWindow",
        L"ForegroundStaging", L"Shell_InputSwitchTopLevelWindow", L"TopLevelWindowForOverflowXamlIsland"
    };
    for (auto* c : shellCls) {
        if (wcscmp(cls, c) == 0) return true;
    }
    return false;
}
static BOOL CALLBACK immersiveAdjustWindowsProc(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<ImmersiveAdjustCtx*>(lp);
    if (!h || !IsWindowVisible(h) || IsIconic(h) || !IsZoomed(h)) return TRUE;
    if (IsHungAppWindow(h)) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (!pid || pid == GetCurrentProcessId()) return TRUE;
    if (isShellSystemWindow(h)) return TRUE;
    HMONITOR hm = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!hm || !GetMonitorInfoW(hm, &mi)) return TRUE;
    if (!immersiveRectEq(mi.rcMonitor, ctx->mon)) return TRUE;
    RECT wr{};
    if (!GetWindowRect(h, &wr)) return TRUE;
    // Windows maximized windows extend ~12 px beyond the work area (invisible resize border).
    // Preserve that exact padding when moving between normal work area and full monitor work area.
    const long long padL = (long long)wr.left - ctx->from.left;
    const long long padT = (long long)wr.top - ctx->from.top;
    const long long padR = (long long)wr.right - ctx->from.right;
    const long long padB = (long long)wr.bottom - ctx->from.bottom;
    if (llabs(padL) > 64 || llabs(padT) > 64 || llabs(padR) > 64 || llabs(padB) > 64) return TRUE;
    const LONG nl = (LONG)((long long)ctx->to.left + padL);
    const LONG nt = (LONG)((long long)ctx->to.top + padT);
    const LONG nr = (LONG)((long long)ctx->to.right + padR);
    const LONG nb = (LONG)((long long)ctx->to.bottom + padB);
    if (nr - nl < 50 || nb - nt < 50) return TRUE;
    if (labs(wr.left - nl) <= 1 && labs(wr.top - nt) <= 1 && labs(wr.right - nr) <= 1 && labs(wr.bottom - nb) <= 1) return TRUE;
    if (SetWindowPos(h, nullptr, nl, nt, nr - nl, nb - nt, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) ctx->adjusted++;
    return TRUE;
}
static void adjustMaximizedWindowsOnMonitor(const RECT& mon, const RECT& fromWork, const RECT& toWork, const char* why) {
    if (immersiveRectEq(fromWork, toWork)) return;
    ImmersiveAdjustCtx ctx;
    ctx.mon = mon;
    ctx.from = fromWork;
    ctx.to = toWork;
    EnumWindows(immersiveAdjustWindowsProc, (LPARAM)&ctx);
    if (ctx.adjusted > 0) {
        llog("immersive: adjusted " + std::to_string(ctx.adjusted) + " maximized window(s) (" + why + ")");
    }
}

// Restore work area + taskbar (caller holds g_immersiveMu).
static void immersiveRestoreLocked(const char* why) {
    const bool was = g_immersive.exchange(false);
    int restored = 0;
    for (size_t i = 0; i < g_immersiveTaskbars.size(); i++) {
        HWND h = g_immersiveTaskbars[i];
        if (IsWindow(h) && i < g_immersiveTaskbarWasVisible.size() && g_immersiveTaskbarWasVisible[i]) {
            ShowWindow(h, SW_SHOWNOACTIVATE);
            restored++;
        }
    }
    const bool haveWork = g_immersiveHasOrigWork;
    const RECT mon = g_immersiveMonitorRect;
    const RECT orig = g_immersiveOrigWork;
    g_immersiveTaskbars.clear();
    g_immersiveTaskbarWasVisible.clear();
    g_immersiveHasOrigWork = false;
    g_immersiveMonitorRect = RECT{};
    g_immersiveOrigWork = RECT{};
    bool workRestored = false;
    if (haveWork) {
        RECT target = orig;
        BOOL ok = SystemParametersInfoW(SPI_SETWORKAREA, 0, &target, SPIF_SENDCHANGE);
        if (!ok) llog("immersive: work area restore failed err=" + std::to_string(GetLastError()));
        else workRestored = true;
        // Put maximized windows back above the restored taskbar (padding-preserving SetWindowPos).
        adjustMaximizedWindowsOnMonitor(mon, mon, orig, "immersive off");
    }
    immersiveBackupClear();
    if (was || restored > 0 || workRestored) {
        llog("immersive: restored " + std::to_string(restored) + " taskbar(s), work=" + immersiveRectStr(orig) +
             (workRestored ? "" : " (work not restored)") + " (" + why + ")");
    }
}

static void immersiveReset(const char* why) {
    std::lock_guard<std::mutex> lk(g_immersiveMu);
    immersiveRestoreLocked(why);
}

static bool immersiveEnableLocked(std::string& msg) {
    ImmersiveMonitor im;
    if (!immersiveResolveTabletMonitor(im)) {
        msg = "immersive mode failed: tablet display not found";
        return false;
    }
    std::vector<HWND> tbs;
    immersiveCollectTaskbars(im.full, tbs);
    bool anyVis = false;
    for (HWND h : tbs) if (IsWindowVisible(h)) anyVis = true;
    g_immersiveMonitorRect = im.full;
    g_immersiveOrigWork = im.work;
    g_immersiveHasOrigWork = true;
    g_immersiveTaskbars.clear();
    g_immersiveTaskbarWasVisible.clear();
    immersiveBackupSave(im.full, im.work, anyVis);
    RECT fullCopy = im.full;
    BOOL workOk = SystemParametersInfoW(SPI_SETWORKAREA, 0, &fullCopy, 0);
    if (!workOk) llog("immersive: SPI_SETWORKAREA(full) failed err=" + std::to_string(GetLastError()));
    int n = immersiveHideTaskbarsLocked(im.full);
    g_immersive.store(true);
    adjustMaximizedWindowsOnMonitor(im.full, im.work, im.full, "immersive on");
    llog("immersive: ON (taskbar hidden=" + std::to_string(n) + ", work " + immersiveRectStr(im.work) + " -> " +
         immersiveRectStr(im.full) + (workOk ? "" : " WORK-FAILED") + ")");
    msg = workOk ? (n > 0 ? "immersive mode on (taskbar gone, full-screen work area)"
                          : "immersive mode on (full-screen work area; no secondary taskbar found)")
                 : "immersive mode on (taskbar hidden; work area change failed)";
    return true;
}

// Periodic safety net while immersive is on: Explorer can re-show/re-register the taskbar or reset
// the monitor work area (display change, Explorer restart, resume). Re-applies full work area and
// re-hides secondary taskbars; also handles monitor size changes (resolution/orientation).
static void immersiveEnforce(const char* why) {
    std::lock_guard<std::mutex> lk(g_immersiveMu);
    if (!g_immersive.load() || !g_immersiveHasOrigWork) return;
    ImmersiveMonitor im;
    if (!immersiveResolveTabletMonitor(im)) return;
    bool changed = false;
    if (!immersiveRectEq(im.full, g_immersiveMonitorRect)) {
        const RECT oldMon = g_immersiveMonitorRect;
        const RECT oldWork = g_immersiveOrigWork;
        RECT nw{};
        nw.left = im.full.left + (oldWork.left - oldMon.left);
        nw.top = im.full.top + (oldWork.top - oldMon.top);
        nw.right = im.full.right + (oldWork.right - oldMon.right);
        nw.bottom = im.full.bottom + (oldWork.bottom - oldMon.bottom);
        if (nw.right <= nw.left + 10) { nw.left = im.full.left; nw.right = im.full.right; }
        if (nw.bottom <= nw.top + 10) { nw.top = im.full.top; nw.bottom = im.full.bottom; }
        g_immersiveMonitorRect = im.full;
        g_immersiveOrigWork = nw;
        bool anyVis = true;
        for (BOOL v : g_immersiveTaskbarWasVisible) if (v) anyVis = true;
        immersiveBackupSave(im.full, nw, anyVis);
        changed = true;
    }
    if (!immersiveRectEq(im.work, im.full)) {
        const RECT oldWork = im.work;
        RECT fullCopy = im.full;
        BOOL ok = SystemParametersInfoW(SPI_SETWORKAREA, 0, &fullCopy, 0);
        if (ok) {
            adjustMaximizedWindowsOnMonitor(im.full, oldWork, im.full, why);
            changed = true;
        }
    }
    int n = immersiveHideTaskbarsLocked(im.full);
    if (n > 0) changed = true;
    if (changed) llog(std::string("immersive: enforced full work area/taskbar hidden (") + why + ")");
}

// Crash recovery: called at host startup before the console window is created.
static void restoreStaleImmersiveOnStartup() {
    RECT mon{}, work{};
    bool taskbarVisible = false;
    if (!immersiveBackupLoad(mon, work, taskbarVisible)) return;
    if (work.right <= work.left || work.bottom <= work.top) {
        immersiveBackupClear();
        return;
    }
    if (taskbarVisible) {
        std::vector<HWND> tbs;
        immersiveCollectTaskbars(mon, tbs);
        for (HWND h : tbs) {
            if (IsWindow(h) && !IsWindowVisible(h)) ShowWindow(h, SW_SHOWNOACTIVATE);
        }
    }
    RECT target = work;
    BOOL ok = SystemParametersInfoW(SPI_SETWORKAREA, 0, &target, SPIF_SENDCHANGE);
    adjustMaximizedWindowsOnMonitor(mon, mon, work, "startup recovery");
    immersiveBackupClear();
    llog("immersive: startup recovery restored taskbar/work area " + immersiveRectStr(work) +
         (ok ? "" : " (work restore failed err=" + std::to_string(GetLastError()) + ")"));
}

static bool isTaskbarAppCandidate(HWND h, bool minimizedToo = false) {
    if (!h || h == g_hwnd || !IsWindow(h) || !IsWindowVisible(h)) return false;
    if (GetAncestor(h, GA_ROOT) != h) return false;
    if (GetWindow(h, GW_OWNER) != nullptr) return false;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    BOOL cloaked = FALSE;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked) return false;
    if (isShellSystemWindow(h)) return false;
    wchar_t title[256] = {};
    int tn = GetWindowTextW(h, title, 255);
    bool hasText = false;
    for (int i = 0; i < tn; i++) if (title[i] > L' ') { hasText = true; break; }
    if (!hasText && !(ex & WS_EX_APPWINDOW)) return false;
    if (minimizedToo && IsIconic(h)) return true; // a minimized window reports a tiny size
    RECT r{};
    if (!GetWindowRect(h, &r)) return false;
    return (r.right - r.left) >= 100 && (r.bottom - r.top) >= 60;
}

// ============================================================================ window rescue
// Before the tablet's screen is turned off (tablet_screen.inl), its windows move to the laptop screen and are
// minimized there; they stay there when the tablet returns.
static std::atomic<bool> g_rescueArmed{false}; // a tablet session existed since the last rescue
static ULONGLONG g_dropAtMs = 0;               // UI thread: when the session dropped unexpectedly, 0 = no drop

struct RescueCtx {
    HMONITOR tablet = nullptr; // null once the tablet's screen is off: then match windows left where it was
    RECT from{}, to{};
    int moved = 0, refused = 0;
};
static BOOL CALLBACK rescueWindowProc(HWND h, LPARAM lp) {
    auto& c = *reinterpret_cast<RescueCtx*>(lp);
    if (h == g_hwnd || !IsWindowVisible(h) || IsHungAppWindow(h) || isShellSystemWindow(h)) return TRUE;
    WINDOWPLACEMENT wp{sizeof(wp)};
    if (!GetWindowPlacement(h, &wp)) return TRUE;
    const bool iconic = IsIconic(h) != FALSE;
    HMONITOR on = iconic ? MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST)
                         : MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    HWND owner = GetWindow(h, GW_OWNER);
    if (c.tablet) {
        if (on != c.tablet) return TRUE;
    } else {
        RECT r = wp.rcNormalPosition, both{};
        if (owner || (!iconic && !GetWindowRect(h, &r))) return TRUE;
        if (MonitorFromRect(&r, MONITOR_DEFAULTTONULL) || !IntersectRect(&both, &r, &c.from)) return TRUE;
    }
    if (owner) {
        // A dialog follows its app; only move one whose app sits on another screen.
        if (iconic || (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_NOACTIVATE) || !IsWindowVisible(owner) ||
            MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST) == c.tablet || !(GetWindowLongPtrW(h, GWL_STYLE) & WS_CAPTION)) return TRUE;
    } else if (iconic) {
        if (GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) return TRUE;
    } else if (!isTaskbarAppCandidate(h)) {
        return TRUE;
    }
    // Same relative place on the laptop, shrunk only if it would not fit.
    const RECT n = wp.rcNormalPosition;
    const LONG toW = c.to.right - c.to.left, toH = c.to.bottom - c.to.top;
    const LONG w = std::min(n.right - n.left, toW), ht = std::min(n.bottom - n.top, toH);
    const LONG x = std::clamp<LONG>(c.to.left + (n.left - c.from.left), c.to.left, c.to.right - w);
    const LONG y = std::clamp<LONG>(c.to.top + (n.top - c.from.top), c.to.top, c.to.bottom - ht);
    bool ok;
    if (owner) {
        ok = SetWindowPos(h, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS) != FALSE;
    } else {
        const bool maximized = IsZoomed(h) || (iconic && (wp.flags & WPF_RESTORETOMAXIMIZED));
        wp.flags = WPF_ASYNCWINDOWPLACEMENT | (maximized ? WPF_RESTORETOMAXIMIZED : 0);
        wp.showCmd = SW_SHOWMINNOACTIVE;
        wp.rcNormalPosition = RECT{x, y, x + w, y + ht};
        ok = SetWindowPlacement(h, &wp) != FALSE;
    }
    (ok ? c.moved : c.refused)++;
    return TRUE;
}
// After the screen is off, Windows may put a minimized window back to a place it remembered there, where it
// would reopen out of sight. Move those too.
static void rescueLeftoverWindows(const RECT& oldScreen) {
    DisplayTarget lap;
    MONITORINFO mi{sizeof(mi)};
    if (IsRectEmpty(&oldScreen) || !resolveLaptopDisplay(lap) ||
        !GetMonitorInfoW(MonitorFromRect(&lap.rect, MONITOR_DEFAULTTOPRIMARY), &mi)) return;
    RescueCtx c;
    c.from = oldScreen;
    c.to = mi.rcWork;
    EnumWindows(rescueWindowProc, (LPARAM)&c);
    if (c.moved || c.refused) llog("window rescue (leftover): moved " + std::to_string(c.moved) + ", refused " + std::to_string(c.refused));
}
static void rescueTabletWindows(const char* why) {
    if (!g_rescueArmed.exchange(false)) return;
    DisplayTarget tab, lap;
    if (!resolveTabletDisplay(tab) || !resolveLaptopDisplay(lap)) return;
    RescueCtx c;
    c.tablet = MonitorFromRect(&tab.rect, MONITOR_DEFAULTTONULL);
    MONITORINFO mi{sizeof(mi)};
    HMONITOR lm = MonitorFromRect(&lap.rect, MONITOR_DEFAULTTONULL);
    if (!c.tablet || !lm || lm == c.tablet || !GetMonitorInfoW(lm, &mi)) return;
    c.from = tab.rect;
    c.to = mi.rcWork;
    EnumWindows(rescueWindowProc, (LPARAM)&c);
    llog(std::string("window rescue (") + why + "): moved " + std::to_string(c.moved) + " window(s) to the laptop" +
         (c.refused ? ", " + std::to_string(c.refused) + " refused (running as administrator?)" : ""));
}

// ---------------------------------------------------------------- fullscreen overhang
// Some games (Minecraft, for one) make their fullscreen window a few pixels larger than the screen, so an
// edge of the game shows on the neighbouring display. Fit such a window to its own screen. Called from the
// pointer thread about 8 times a second. Gives up on a window that keeps going back.
static void fitFullscreenOverhang(uint64_t nowMs) {
    static constexpr LONG kMaxOverhang = 32;
    static HWND seenWnd = nullptr;
    static RECT seenRect{};
    static uint64_t lastFixMs = 0;
    static int fixes = 0;

    HWND h = fullscreenAppBesideTablet(nullptr);
    RECT r{}, client{};
    MONITORINFO mi{sizeof(mi)};
    if (!h || IsZoomed(h) || IsHungAppWindow(h) || !GetWindowRect(h, &r) || !GetClientRect(h, &client) ||
        !GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi)) {
        seenWnd = nullptr;
        return;
    }
    const RECT& s = mi.rcMonitor;
    const LONG over = std::max({s.left - r.left, s.top - r.top, r.right - s.right, r.bottom - s.bottom});
    // Only windows whose picture fills the whole window; ordinary invisible borders draw nothing.
    const bool pictureFillsWindow = client.right == r.right - r.left && client.bottom == r.bottom - r.top;
    if (over <= 0 || over > kMaxOverhang || !pictureFillsWindow) {
        seenWnd = nullptr;
        return;
    }
    // Must look the same twice in a row, so a window that is still changing size is left alone.
    if (h != seenWnd || !EqualRect(&r, &seenRect)) {
        seenWnd = h;
        seenRect = r;
        return;
    }
    if (nowMs - lastFixMs > 30000) fixes = 0;
    if (fixes >= 3 || nowMs - lastFixMs < 1000) return;
    ++fixes;
    lastFixMs = nowMs;
    const bool ok = SetWindowPos(h, nullptr, s.left, s.top, s.right - s.left, s.bottom - s.top,
                                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_ASYNCWINDOWPOS) != FALSE;
    llog("fullscreen window was " + std::to_string(over) + " px larger than its screen; " +
         (ok ? "fitted to the screen" : "could not resize it, err=" + std::to_string(GetLastError())));
}
