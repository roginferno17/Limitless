// Tablet touch turned into Windows touch input. Part of limitless.cpp, which includes it once.
// ============================================================================ input: touch -> mouse + island hook
static void screenToStream(int sx, int sy, int& ox, int& oy) {
    int capW = g_geo.capW.load(), capH = g_geo.capH.load();
    int activeH = g_geo.activeH.load(), barTop = g_geo.barTop.load();
    int streamW = g_geo.streamW.load(), streamH = g_geo.streamH.load();
    if (streamW <= 0) streamW = 1920;
    if (streamH <= 0) streamH = 1200;
    int lx = sx - g_geo.capL.load();
    int ly = sy - g_geo.capT.load();
    ox = lx * streamW / (capW > 0 ? capW : 1);
    int ay = (ly * activeH / (capH > 0 ? capH : 1));
    oy = barTop + ay;
}
static bool streamToScreen(int x, int y, int& sx, int& sy) {
    int capW = g_geo.capW.load(), capH = g_geo.capH.load();
    int activeH = g_geo.activeH.load(), barTop = g_geo.barTop.load();
    int streamW = g_geo.streamW.load(), streamH = g_geo.streamH.load();
    if (streamW <= 0) streamW = 1920;
    if (streamH <= 0) streamH = 1200;
    int ay = y - barTop;
    if (ay < 0 || ay >= activeH) return false;
    int lx = x * capW / streamW;
    int ly = ay * capH / activeH;
    sx = lx + g_geo.capL.load();
    sy = ly + g_geo.capT.load();
    return true;
}

// Native Windows touch path (Session 67): documented CreateSyntheticPointerDevice /
// InjectSyntheticPointerInput. Pointer contacts are forwarded to Windows as real PT_TOUCH so
// touch-aware apps get native inertial panning, native pinch zoom, native tap/long-press and
// two-finger context tap, while the host only defers injection until finger count/motion is
// disambiguated (taps/2-tap/3-4 finger custom gestures do not leak into native touch).
enum class NativeTouchMode {
    Idle,
    SinglePending,
    SingleNative,
    TwoPending,
    TwoNative,
    MultiPending3,
    MultiPending4,
    MultiFired,
    WaitUp
};
struct NativeTouchContact {
    bool active = false;
    bool ignored = false;
    bool injected = false;
    int winId = 0;
    POINT start{};
    POINT cur{};
    POINT injLast{};
    uint64_t downNs = 0;
};
struct NativeTouchState {
    NativeTouchContact contacts[32];
    NativeTouchMode mode = NativeTouchMode::Idle;
    int primaryId = -1;
    int secondaryId = -1;
    int nextWinId = 1;
    bool injectFailLogged = false;
    uint64_t lastInjectNs = 0;
    double dpiScale = 1.75;
    POINT singleStart{};
    POINT singleCur{};
    uint64_t singleDownNs = 0;
    POINT twoStartCtr{};
    POINT twoLastCtr{};
    double twoStartDist = 1.0;
    double twoLastDist = 1.0;
    double twoMaxMove = 0.0;
    double twoMaxDev = 0.0;
    uint64_t twoDownNs = 0;
    uint64_t twoLastMoveNs = 0;
    double twoVelX = 0.0;
    double twoVelY = 0.0;
    int multiCount = 0;
    POINT multiStart{};
    POINT multiLast{};
    double multiMaxMove = 0.0;
    uint64_t multiDownNs = 0;
    bool pendingRightClick = false;
    POINT pendingRightClickPt{};
    int pendingMultiTapKind = 0; // 0 none, 3 search, 4 notifications
    HWND shellTapGame = nullptr; // finger is on the desktop or taskbar while this app must keep focus
};
struct TouchFrame;
static NativeTouchState g_nativeTouch;
static bool nativeAnyActiveLocked() {
    for (int i = 0; i < 32; i++) if (g_nativeTouch.contacts[i].active) return true;
    return false;
}
static void nativeReleaseAllLocked();
static bool nativeTouchProcessFrameLocked(const TouchFrame& f, uint64_t now);
static void nativeTouchTickLocked(uint64_t now);

struct TouchFramePoint {
    int id = 0;
    int x = 0;
    int y = 0;
    int pressure = 512;
};

struct TouchFrame {
    int event = 0; // 0 move, 1 down, 2 up, 3 cancel
    int changedId = 255;
    int count = 0;
    TouchFramePoint pts[10];
    uint64_t ns = 0;
};

static std::mutex g_touchMu;
static HSYNTHETICPOINTERDEVICE g_touchDevice = nullptr;
static uint64_t g_touchDeviceRetryNs = 0; // next time a failed device creation may be retried
static std::mutex g_touchQueueMu;
static std::deque<TouchFrame> g_touchQueue;
static HANDLE g_touchWakeEvent = nullptr;
static HANDLE g_creditWake = nullptr;
static std::atomic<bool> g_touchDown{false};

static constexpr uint64_t kTouchLongPressNs = 500000000ULL;
static constexpr uint64_t kTouchTapMaxNs = 420000000ULL;
static constexpr double kTouchTapSlopDip = 5.0;
static constexpr double kTouchPinchRatio = 0.08;
static constexpr double kTouchSwipeThresholdDip = 32.0;
static constexpr double kNativePanSlopDip = 3.0;  // responsive native touch pan/pinch intent
static constexpr double kNativePinchRatio = 0.04; // start native pinch after 4% finger span change

static void touchRefreshDownFlagLocked() {
    g_touchDown.store(nativeAnyActiveLocked());
}

static bool pointOnTabletDisplay(int sx, int sy) {
    int l = g_geo.capL.load(), t = g_geo.capT.load(), r = g_geo.capR.load(), b = g_geo.capB.load();
    if (r <= l || b <= t) return false;
    if (sx < l || sx >= r || sy < t || sy >= b) return false;
    DisplayTarget disp;
    if (!resolveDisplayAtPoint(POINT{sx, sy}, disp)) return false;
    return disp.kind == 2; // fail closed: never inject onto the Laptop/other display
}

static bool touchMapPoint(int x, int y, POINT& out) {
    int sx = 0, sy = 0;
    if (!streamToScreen(x, y, sx, sy)) return false;
    if (!pointOnTabletDisplay(sx, sy)) return false;
    out = POINT{sx, sy};
    return true;
}

static double touchDpiScaleAt(POINT pt) {
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    int dpi = monitorDpi(hm);
    return dpi >= 48 ? (double)dpi / 96.0 : 1.75;
}

// Takes desktop coordinates. InjectSyntheticPointerInput measures from the top-left of the virtual screen,
// which is not (0,0) when a display sits left of or above the primary one.
static POINTER_TYPE_INFO makeSyntheticTouchEx(POINT pt, DWORD flags, UINT32 pointerId, bool primary, UINT32 pressure) {
    pt.x -= GetSystemMetrics(SM_XVIRTUALSCREEN);
    pt.y -= GetSystemMetrics(SM_YVIRTUALSCREEN);
    POINTER_TYPE_INFO ti{};
    ti.type = PT_TOUCH;
    POINTER_TOUCH_INFO& t = ti.touchInfo;
    t.pointerInfo.pointerType = PT_TOUCH;
    t.pointerInfo.pointerId = pointerId;
    t.pointerInfo.ptPixelLocation = pt;
    t.pointerInfo.ptPixelLocationRaw = pt;
    t.pointerInfo.pointerFlags = flags | (primary ? POINTER_FLAG_PRIMARY : 0);
    t.touchFlags = TOUCH_FLAG_NONE;
    t.touchMask = TOUCH_MASK_CONTACTAREA | TOUCH_MASK_ORIENTATION | TOUCH_MASK_PRESSURE;
    t.rcContact = RECT{pt.x - 2, pt.y - 2, pt.x + 2, pt.y + 2};
    t.rcContactRaw = t.rcContact;
    t.orientation = 90;
    t.pressure = pressure;
    return ti;
}

static bool ensureSyntheticTouchDeviceLocked() {
    if (g_touchDevice) return true;
    const uint64_t now = nowNs();
    if (now < g_touchDeviceRetryNs) return false;
    g_touchDevice = CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE);
    if (!g_touchDevice) {
        g_touchDeviceRetryNs = now + 5000000000ULL;
        llog("touch: CreateSyntheticPointerDevice failed (err=" + std::to_string(GetLastError()) +
             "); trying again in 5 seconds");
        setStatus("Tablet touch is not available right now", "Windows did not create the touch device.");
    }
    return g_touchDevice != nullptr;
}

// Documented SendInput action helpers (no hooks, no injection into games).
static bool touchVkExtended(WORD vk) {
    switch (vk) {
        case VK_LWIN: case VK_RWIN: case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_INSERT: case VK_DELETE:
        case VK_RCONTROL: case VK_RMENU: case VK_NUMLOCK: case VK_DIVIDE:
            return true;
        default: return false;
    }
}

static bool touchSendKeyCombo(std::initializer_list<WORD> keys) {
    WORD arr[8];
    int k = 0;
    for (WORD v : keys) if (k < 8) arr[k++] = v;
    if (k == 0) return false;
    INPUT in[16]{};
    UINT n = 0;
    for (int i = 0; i < k; i++) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = arr[i];
        in[n].ki.wScan = (WORD)MapVirtualKeyW(arr[i], MAPVK_VK_TO_VSC);
        if (touchVkExtended(arr[i])) in[n].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        n++;
    }
    for (int i = k - 1; i >= 0; i--) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = arr[i];
        in[n].ki.wScan = (WORD)MapVirtualKeyW(arr[i], MAPVK_VK_TO_VSC);
        in[n].ki.dwFlags = KEYEVENTF_KEYUP | (touchVkExtended(arr[i]) ? KEYEVENTF_EXTENDEDKEY : 0);
        n++;
    }
    return SendInput(n, in, sizeof(INPUT)) == n;
}

// Queued synthetic clicks: give the UI a brief cursor-settle before button-down and hold the
// button briefly before release so taskbar/button clicks register reliably and feel native.
struct PendingInjectedClick {
    POINT pt{};
    bool right = false;
};
static std::deque<PendingInjectedClick> g_clickQueue;
static PendingInjectedClick g_clickActive{};
static int g_clickPhase = 0; // 0 idle, 1 settle after SetCursorPos, 2 button held down
static uint64_t g_clickDueNs = 0;
static constexpr uint64_t kClickSettleNs = 12000000ULL; // 12 ms cursor settle
static constexpr uint64_t kClickHoldNs = 45000000ULL;   // 45 ms button hold

static void cancelPendingClicksLocked() {
    if (g_clickPhase == 2) {
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = g_clickActive.right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
        SendInput(1, &in, sizeof(INPUT));
    }
    g_clickPhase = 0;
    g_clickDueNs = 0;
    g_clickQueue.clear();
}

static void touchSendMouseClick(POINT pt, bool rightButton) {
    PendingInjectedClick c;
    c.pt = pt;
    c.right = rightButton;
    while (g_clickQueue.size() >= 8) g_clickQueue.pop_front();
    g_clickQueue.push_back(c);
}

static void touchProcessPendingClicksLocked(uint64_t now) {
    for (;;) {
        if (g_clickPhase == 0) {
            if (g_clickQueue.empty()) return;
            g_clickActive = g_clickQueue.front();
            g_clickQueue.pop_front();
            SetCursorPos(g_clickActive.pt.x, g_clickActive.pt.y);
            g_clickPhase = 1;
            g_clickDueNs = now + kClickSettleNs;
            return;
        }
        if (now < g_clickDueNs) return;
        INPUT in{};
        in.type = INPUT_MOUSE;
        if (g_clickPhase == 1) {
            in.mi.dwFlags = g_clickActive.right ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
            SendInput(1, &in, sizeof(INPUT));
            g_clickPhase = 2;
            g_clickDueNs = now + kClickHoldNs;
            return;
        }
        in.mi.dwFlags = g_clickActive.right ? MOUSEEVENTF_RIGHTUP : MOUSEEVENTF_LEFTUP;
        SendInput(1, &in, sizeof(INPUT));
        g_clickPhase = 0;
        g_clickDueNs = 0;
    }
}

// ---------------------------------------------------------------- focus shield
// A tap or click normally activates the window under it, which makes a fullscreen game on the laptop
// minimize or pause. While such a game is in front, the tablet window being touched, or under the mouse,
// is marked "do not activate". It still gets the tap or click; only keyboard focus stays with the game.
static bool isShellSystemWindow(HWND h);
static HWND g_shieldWnd = nullptr;          // window currently marked by us (guarded by g_touchMu)
static uint64_t g_shieldUntilNs = 0;
static constexpr uint64_t kShieldHoldNs = 900000000ULL; // covers the late mouse click older apps get after a tap

// The window in front on a screen other than the tablet, if it fills that whole screen.
static HWND fullscreenAppBesideTablet(HMONITOR tablet) {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == g_hwnd || IsIconic(fg) || isShellSystemWindow(fg)) return nullptr;
    HMONITOR m = MonitorFromWindow(fg, MONITOR_DEFAULTTONULL);
    if (!m || m == tablet) return nullptr;
    if (IsZoomed(fg) && (GetWindowLongPtrW(fg, GWL_STYLE) & WS_CAPTION) == WS_CAPTION) return nullptr; // merely maximized
    MONITORINFO mi{sizeof(mi)};
    RECT r{};
    if (!GetMonitorInfoW(m, &mi) || !GetWindowRect(fg, &r)) return nullptr;
    const RECT& s = mi.rcMonitor;
    return (r.left <= s.left && r.top <= s.top && r.right >= s.right && r.bottom >= s.bottom) ? fg : nullptr;
}

// Some fullscreen apps minimize themselves when they lose focus, others (borderless ones) just stay visible.
// Which kind the current one is becomes known the first time focus leaves it. One that stays needs no
// protection, so the tablet then behaves normally, keyboard focus included.
static std::atomic<HWND> g_staysWithoutFocus{nullptr};

// Pointer thread, a few times a second.
static void watchFullscreenFocusLoss(HMONITOR tablet, uint64_t nowMs) {
    static HWND game = nullptr;
    static uint64_t leftMs = 0;
    HWND front = fullscreenAppBesideTablet(tablet);
    if (front) { game = front; leftMs = 0; return; }
    if (!game) return;
    if (!IsWindow(game)) { game = nullptr; return; }
    HWND fg = GetForegroundWindow();
    if (!fg || fg == game) return; // focus is still on its way
    if (!leftMs) { leftMs = nowMs; return; }
    if (nowMs - leftMs < 1000) return; // minimizing takes a moment
    const bool stays = !IsIconic(game) && IsWindowVisible(game);
    if (stays != (g_staysWithoutFocus.load() == game)) {
        g_staysWithoutFocus.store(stays ? game : nullptr);
        llog(stays ? "shield: this fullscreen app stays open without focus; tablet clicks work normally"
                   : "shield: this fullscreen app minimizes without focus; tablet clicks will leave focus with it");
    }
    game = nullptr;
}

// The fullscreen app that tablet input must not take focus from, if any.
static HWND appNeedingFocus(HMONITOR tablet) {
    HWND h = fullscreenAppBesideTablet(tablet);
    return h && h != g_staysWithoutFocus.load() ? h : nullptr;
}

static void taskbarTapWithoutFocus(POINT pt, HWND game);

// The app to protect if this point is on the desktop or a taskbar: Explorer takes focus on any touch there.
static HWND shellTouchGame(POINT pt) {
    HWND game = appNeedingFocus(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST));
    HWND target = game ? WindowFromPoint(pt) : nullptr;
    return target && isShellSystemWindow(GetAncestor(target, GA_ROOT)) ? game : nullptr;
}

static void touchShieldEndLocked() {
    if (!g_shieldWnd) return;
    if (IsWindow(g_shieldWnd) && !IsHungAppWindow(g_shieldWnd)) {
        const LONG_PTR ex = GetWindowLongPtrW(g_shieldWnd, GWL_EXSTYLE);
        SetWindowLongPtrW(g_shieldWnd, GWL_EXSTYLE, ex & ~(LONG_PTR)WS_EX_NOACTIVATE);
    }
    g_shieldWnd = nullptr;
}

// Undoes the shift makeSyntheticTouchEx applies.
static POINT touchDesktopPoint(POINT injected) {
    return POINT{injected.x + GetSystemMetrics(SM_XVIRTUALSCREEN), injected.y + GetSystemMetrics(SM_YVIRTUALSCREEN)};
}

// Call before a finger goes down. Returns true while a fullscreen app on the laptop must not be disturbed.
static bool touchShieldBeginLocked(POINT pt) {
    HMONITOR tablet = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    HWND game = appNeedingFocus(tablet);
    if (!game) { touchShieldEndLocked(); return false; }
    HWND target = WindowFromPoint(pt);
    if (target) target = GetAncestor(target, GA_ROOT);
    if (target != g_shieldWnd) {
        touchShieldEndLocked();
        if (target && target != game && !IsHungAppWindow(target)) {
            const LONG_PTR ex = GetWindowLongPtrW(target, GWL_EXSTYLE);
            if (!(ex & WS_EX_NOACTIVATE)) {
                SetLastError(0);
                if (SetWindowLongPtrW(target, GWL_EXSTYLE, ex | WS_EX_NOACTIVATE) || GetLastError() == 0) g_shieldWnd = target;
                else llog("touch: could not shield the game from this window (err=" + std::to_string(GetLastError()) + ")");
            }
        }
        static HWND loggedGame = nullptr;
        if (g_shieldWnd && game != loggedGame) {
            loggedGame = game;
            llog("shield: fullscreen app on the laptop keeps focus while the tablet is touched or clicked");
        }
    }
    g_shieldUntilNs = nowNs() + kShieldHoldNs;
    return true;
}

// The mouse half: the pointer thread reports where the mouse is, the touch thread changes the window, so a
// slow app can never hold up the pointer.
static std::atomic<uint64_t> g_hoverShieldPt{0}; // desktop x and y, 32 bits each
static std::atomic<uint64_t> g_hoverShieldNs{0}; // last report; 0 = the mouse needs no shield
static std::atomic<bool> g_hoverShieldHold{false}; // button down: keep the window chosen before the click

// Pointer thread. `onTablet`: the mouse is on the tablet screen.
static void mouseShieldReport(POINT pt, bool onTablet, bool buttonDown) {
    static HWND lastTarget = nullptr;
    static bool wasOn = false;
    const bool on = onTablet && appNeedingFocus(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST));
    HWND target = on ? WindowFromPoint(pt) : nullptr;
    g_hoverShieldHold.store(buttonDown);
    g_hoverShieldPt.store(((uint64_t)(uint32_t)pt.x << 32) | (uint32_t)pt.y);
    g_hoverShieldNs.store(on ? nowNs() : 0);
    if ((on != wasOn || target != lastTarget) && g_touchWakeEvent) SetEvent(g_touchWakeEvent);
    wasOn = on;
    lastTarget = target;
}

static void mouseShieldTickLocked(uint64_t now) {
    const uint64_t seen = g_hoverShieldNs.load();
    if (!seen || (now > seen && now - seen > 300000000ULL) || g_touchDown.load()) return;
    if (g_hoverShieldHold.load()) { g_shieldUntilNs = now + kShieldHoldNs; return; }
    const uint64_t p = g_hoverShieldPt.load();
    touchShieldBeginLocked(POINT{(LONG)(int32_t)(uint32_t)(p >> 32), (LONG)(int32_t)(uint32_t)p});
}

static void touchShieldTickLocked(uint64_t now) {
    if (!g_shieldWnd) return;
    // The game is gone or no longer in front: give the window its normal behaviour back at once.
    if (!appNeedingFocus(MonitorFromWindow(g_shieldWnd, MONITOR_DEFAULTTONEAREST))) { touchShieldEndLocked(); return; }
    if (g_touchDown.load()) g_shieldUntilNs = now + kShieldHoldNs;
    else if (now >= g_shieldUntilNs) touchShieldEndLocked();
}

// True while touch must not use the mouse or keyboard: a fullscreen app has the laptop, or the pointer
// is locked to it. Real touch input keeps working on the tablet.
static bool touchMustLeaveLaptopAloneLocked(POINT pt) {
    return (g_dl.active && g_dl.kind != 2) || appNeedingFocus(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST));
}

// ---------------------------------------------------------------- native Windows touch engine (Session 67)
static int nativeAllocWinIdLocked(const NativeTouchState& n) {
    for (int id = 1; id <= 10; id++) {
        bool used = false;
        for (int i = 0; i < 32; i++) {
            if (n.contacts[i].active && n.contacts[i].winId == id) { used = true; break; }
        }
        if (!used) return id;
    }
    return 1;
}

static bool nativeInjectInfosLocked(NativeTouchState& n, POINTER_TYPE_INFO* infos, int count) {
    if (count <= 0) return true;
    if (!g_touchDevice) return false;
    // Windows expects each frame to list every finger that is down, including ones that did not move.
    POINTER_TYPE_INFO all[24];
    count = std::min(count, 12);
    std::copy(infos, infos + count, all);
    const int given = count;
    for (int i = 0; i < 32 && count < 24; i++) {
        const auto& c = n.contacts[i];
        if (!c.active || !c.injected) continue;
        bool listed = false;
        for (int k = 0; k < given; k++) listed = listed || all[k].touchInfo.pointerInfo.pointerId == (UINT32)c.winId;
        if (!listed) all[count++] = makeSyntheticTouchEx(c.injLast, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
                                                         (UINT32)c.winId, i == n.primaryId, 32000);
    }
    for (int k = 0; k < given; k++) {
        if (infos[k].touchInfo.pointerInfo.pointerFlags & POINTER_FLAG_DOWN) {
            touchShieldBeginLocked(touchDesktopPoint(infos[k].touchInfo.pointerInfo.ptPixelLocation));
            break;
        }
    }
    n.lastInjectNs = nowNs();
    if (!InjectSyntheticPointerInput(g_touchDevice, all, (UINT32)count)) {
        if (!n.injectFailLogged) {
            n.injectFailLogged = true;
            llog("touch: InjectSyntheticPointerInput failed (err=" + std::to_string(GetLastError()) + ")");
        }
        return false;
    }
    n.injectFailLogged = false;
    return true;
}

static POINT nativeCentroidActiveLocked(const NativeTouchState& n, int& countOut) {
    long sx = 0, sy = 0;
    int cnt = 0;
    for (int i = 0; i < 32; i++) {
        if (!n.contacts[i].active || n.contacts[i].ignored) continue;
        sx += n.contacts[i].cur.x;
        sy += n.contacts[i].cur.y;
        cnt++;
    }
    countOut = cnt;
    if (cnt <= 0) return POINT{0, 0};
    return POINT{(LONG)(sx / cnt), (LONG)(sy / cnt)};
}

static void nativeUpdateInjectedLocked(NativeTouchState& n) {
    POINTER_TYPE_INFO arr[12];
    int cnt = 0;
    for (int i = 0; i < 32; i++) {
        auto& c = n.contacts[i];
        if (!c.active || !c.injected) continue;
        if (c.cur.x == c.injLast.x && c.cur.y == c.injLast.y) continue;
        if (cnt >= 12) break;
        arr[cnt++] = makeSyntheticTouchEx(c.cur, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
                                          (UINT32)c.winId, i == n.primaryId, 32000);
        c.injLast = c.cur;
    }
    if (cnt > 0) nativeInjectInfosLocked(n, arr, cnt);
}

static bool nativeStartPrimaryNativeLocked(NativeTouchState& n, int id, bool moveNow) {
    if (id < 0 || id >= 32 || !n.contacts[id].active) return false;
    auto& c = n.contacts[id];
    if (!c.injected) {
        if (c.winId == 0) c.winId = nativeAllocWinIdLocked(n);
        POINTER_TYPE_INFO ti = makeSyntheticTouchEx(
            c.start, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN,
            (UINT32)c.winId, id == n.primaryId, 32000);
        if (!nativeInjectInfosLocked(n, &ti, 1)) return false;
        c.injected = true;
        c.injLast = c.start;
    }
    if (moveNow && (c.cur.x != c.injLast.x || c.cur.y != c.injLast.y)) {
        POINTER_TYPE_INFO tu = makeSyntheticTouchEx(
            c.cur, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
            (UINT32)c.winId, id == n.primaryId, 32000);
        if (nativeInjectInfosLocked(n, &tu, 1)) c.injLast = c.cur;
    }
    return true;
}

// Inject both two-finger contacts (if not already injected) and update them to their current
// positions so Windows/Chromium enters native pinch zoom on the same frame.
static bool nativeStartPinchLocked(NativeTouchState& n) {
    int aId = n.primaryId, bId = n.secondaryId;
    if (aId < 0 || aId >= 32 || bId < 0 || bId >= 32) return false;
    auto& a = n.contacts[aId];
    auto& b = n.contacts[bId];
    if (!a.active || !b.active) return false;
    POINTER_TYPE_INFO downs[2];
    int nd = 0;
    if (!a.injected) {
        if (a.winId == 0) a.winId = nativeAllocWinIdLocked(n);
        downs[nd++] = makeSyntheticTouchEx(a.start, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN,
                                           (UINT32)a.winId, true, 32000);
    }
    if (!b.injected) {
        if (b.winId == 0) b.winId = nativeAllocWinIdLocked(n);
        downs[nd++] = makeSyntheticTouchEx(b.start, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN,
                                           (UINT32)b.winId, false, 32000);
    }
    if (nd > 0 && !nativeInjectInfosLocked(n, downs, nd)) return false;
    if (!a.injected) { a.injected = true; a.injLast = a.start; }
    if (!b.injected) { b.injected = true; b.injLast = b.start; }
    POINTER_TYPE_INFO ups[2];
    int nu = 0;
    if (a.cur.x != a.injLast.x || a.cur.y != a.injLast.y) {
        ups[nu++] = makeSyntheticTouchEx(a.cur, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
                                         (UINT32)a.winId, true, 32000);
        a.injLast = a.cur;
    }
    if (b.cur.x != b.injLast.x || b.cur.y != b.injLast.y) {
        ups[nu++] = makeSyntheticTouchEx(b.cur, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
                                         (UINT32)b.winId, false, 32000);
        b.injLast = b.cur;
    }
    if (nu > 0) nativeInjectInfosLocked(n, ups, nu);
    n.mode = NativeTouchMode::TwoNative;
    return true;
}

static bool nativeStartPanNativeLocked(NativeTouchState& n) {
    if (n.primaryId < 0 || n.primaryId >= 32) return false;
    if (!nativeStartPrimaryNativeLocked(n, n.primaryId, true)) return false;
    n.mode = NativeTouchMode::TwoNative;
    return true;
}

static void nativeUpdateMultiMotionLocked(uint64_t now) {
    auto& n = g_nativeTouch;
    if (n.mode != NativeTouchMode::MultiPending3 && n.mode != NativeTouchMode::MultiPending4) return;
    int expected = (n.mode == NativeTouchMode::MultiPending3) ? 3 : 4;
    int active = 0;
    long sx = 0, sy = 0;
    for (int i = 0; i < 32; i++) {
        if (!n.contacts[i].active || n.contacts[i].ignored) continue;
        sx += n.contacts[i].cur.x;
        sy += n.contacts[i].cur.y;
        active++;
    }
    if (active != expected) return;
    POINT ctr{(LONG)(sx / active), (LONG)(sy / active)};
    n.multiLast = ctr;
    double dx = (double)ctr.x - n.multiStart.x;
    double dy = (double)ctr.y - n.multiStart.y;
    double move = std::hypot(dx, dy);
    if (move > n.multiMaxMove) n.multiMaxMove = move;
    double swipe = kTouchSwipeThresholdDip * n.dpiScale;
    if (std::max(std::abs(dx), std::abs(dy)) < swipe) return;
    bool horizontal = std::abs(dx) >= std::abs(dy) * 1.15;
    bool vertical = std::abs(dy) >= std::abs(dx) * 1.15;
    if (!horizontal && !vertical) return;
    if (touchMustLeaveLaptopAloneLocked(ctr)) { // shortcuts like Show Desktop would hit the game too
        n.mode = NativeTouchMode::MultiFired;
        n.pendingRightClick = false;
        n.pendingMultiTapKind = 0;
        touchRefreshDownFlagLocked();
        llog("touch gesture: multi-finger swipe ignored (laptop left alone)");
        return;
    }
    if (n.mode == NativeTouchMode::MultiPending3) {
        if (vertical) {
            if (dy < 0) {
                touchSendKeyCombo({VK_LWIN, VK_TAB});
                llog("touch gesture: three-finger swipe up -> task view");
            } else if (fullscreenAppBesideTablet(MonitorFromPoint(ctr, MONITOR_DEFAULTTONEAREST))) {
                llog("touch gesture: show desktop ignored (it would minimize the fullscreen app)");
            } else {
                touchSendKeyCombo({VK_LWIN, 'D'});
                llog("touch gesture: three-finger swipe down -> show desktop");
            }
        } else {
            if (dx < 0) {
                touchSendKeyCombo({VK_MENU, VK_TAB});
                llog("touch gesture: three-finger swipe left -> next app");
            } else {
                touchSendKeyCombo({VK_MENU, VK_SHIFT, VK_TAB});
                llog("touch gesture: three-finger swipe right -> previous app");
            }
        }
        n.mode = NativeTouchMode::MultiFired;
        n.pendingRightClick = false;
        n.pendingMultiTapKind = 0;
        touchRefreshDownFlagLocked();
        return;
    }
    if (n.mode == NativeTouchMode::MultiPending4) {
        if (!horizontal) return;
        if (dx < 0) {
            touchSendKeyCombo({VK_LWIN, VK_CONTROL, VK_RIGHT});
            llog("touch gesture: four-finger swipe left -> next desktop");
        } else {
            touchSendKeyCombo({VK_LWIN, VK_CONTROL, VK_LEFT});
            llog("touch gesture: four-finger swipe right -> previous desktop");
        }
        n.mode = NativeTouchMode::MultiFired;
        n.pendingRightClick = false;
        n.pendingMultiTapKind = 0;
        touchRefreshDownFlagLocked();
    }
}

static void nativeUpdateMotionLocked(uint64_t now) {
    auto& n = g_nativeTouch;
    if (n.mode == NativeTouchMode::SinglePending) {
        if (n.primaryId < 0 || n.primaryId >= 32) return;
        auto& c = n.contacts[n.primaryId];
        if (!c.active) return;
        n.singleCur = c.cur;
        double dx = (double)c.cur.x - c.start.x;
        double dy = (double)c.cur.y - c.start.y;
        double dist = std::hypot(dx, dy);
        if (dist >= kNativePanSlopDip * n.dpiScale) {
            if (nativeStartPrimaryNativeLocked(n, n.primaryId, true)) {
                n.mode = NativeTouchMode::SingleNative;
                llog("touch gesture: single-finger pan/scroll (native touch)");
            }
        }
        return;
    }
    if (n.mode == NativeTouchMode::TwoPending) {
        int aId = n.primaryId, bId = n.secondaryId;
        if (aId < 0 || aId >= 32 || bId < 0 || bId >= 32) return;
        auto& a = n.contacts[aId];
        auto& b = n.contacts[bId];
        if (!a.active || !b.active) return;
        POINT ctr{(a.cur.x + b.cur.x) / 2, (a.cur.y + b.cur.y) / 2};
        double dist = std::max(1.0, std::hypot((double)b.cur.x - a.cur.x, (double)b.cur.y - a.cur.y));
        double move = std::hypot((double)ctr.x - n.twoStartCtr.x, (double)ctr.y - n.twoStartCtr.y);
        double ratio = dist / n.twoStartDist;
        double dev = std::fabs(ratio - 1.0);
        if (move > n.twoMaxMove) n.twoMaxMove = move;
        if (dev > n.twoMaxDev) n.twoMaxDev = dev;
        n.twoLastCtr = ctr;
        n.twoLastDist = dist;
        n.twoLastMoveNs = now;
        double deltaDist = std::fabs(dist - n.twoStartDist);
        if (dev >= kNativePinchRatio && deltaDist >= move * 0.5) {
            if (nativeStartPinchLocked(n)) llog("touch gesture: two-finger pinch zoom (native touch)");
            return;
        }
        if (move >= kNativePanSlopDip * n.dpiScale) {
            if (nativeStartPanNativeLocked(n)) llog("touch gesture: two-finger pan/scroll (native touch)");
            return;
        }
        return;
    }
    if (n.mode == NativeTouchMode::SingleNative) {
        nativeUpdateInjectedLocked(n);
        return;
    }
    if (n.mode == NativeTouchMode::TwoNative) {
        int aId = n.primaryId, bId = n.secondaryId;
        if (aId < 0 || aId >= 32 || bId < 0 || bId >= 32) return;
        auto& a = n.contacts[aId];
        auto& b = n.contacts[bId];
        if (!b.injected && a.active && b.active) {
            double dist = std::max(1.0, std::hypot((double)b.cur.x - a.cur.x, (double)b.cur.y - a.cur.y));
            double dev = std::fabs(dist / n.twoStartDist - 1.0);
            if (dev >= kNativePinchRatio) {
                if (nativeStartPinchLocked(n)) {
                    llog("touch gesture: two-finger pinch zoom (native touch)");
                    return;
                }
            }
        }
        nativeUpdateInjectedLocked(n);
    }
}

static void nativeClearPendingAndResetIdleLocked(NativeTouchState& n) {
    bool rightClick = n.pendingRightClick;
    POINT rightPt = rightClick ? n.pendingRightClickPt : n.multiLast;
    int multiTap = n.pendingMultiTapKind;
    for (int i = 0; i < 32; i++) n.contacts[i] = NativeTouchContact{};
    n.mode = NativeTouchMode::Idle;
    n.primaryId = -1;
    n.secondaryId = -1;
    n.pendingRightClick = false;
    n.pendingMultiTapKind = 0;
    n.multiCount = 0;
    n.multiMaxMove = 0.0;
    n.multiLast = POINT{0, 0};
    n.twoMaxMove = 0.0;
    n.twoMaxDev = 0.0;
    n.twoLastMoveNs = 0;
    touchRefreshDownFlagLocked();
    if ((rightClick || multiTap) && touchMustLeaveLaptopAloneLocked(rightPt)) {
        llog("touch gesture: multi-finger tap ignored (laptop left alone)");
        return;
    }
    if (rightClick) {
        touchSendMouseClick(rightPt, true);
        llog("touch gesture: two-finger tap -> right click");
    }
    if (multiTap == 3) {
        touchSendKeyCombo({VK_LWIN, 'S'});
        llog("touch gesture: three-finger tap -> search");
    } else if (multiTap == 4) {
        touchSendKeyCombo({VK_LWIN, 'N'});
        llog("touch gesture: four-finger tap -> notifications");
    }
}

static void nativeQueueUpLocked(NativeTouchState& n, POINTER_TYPE_INFO* arr, int& cnt, int id, bool cancel) {
    if (id < 0 || id >= 32) return;
    auto& c = n.contacts[id];
    if (!c.active || !c.injected) return;
    // With INCONTACT set, Windows ignores the lift and times the contact out 500 ms later, which kills inertia.
    DWORD flags = POINTER_FLAG_UP;
    if (cancel) flags |= POINTER_FLAG_CANCELED;
    arr[cnt++] = makeSyntheticTouchEx(c.cur, flags, (UINT32)c.winId, id == n.primaryId, 0);
    c.injected = false;
}

static void nativeReleaseAllLocked() {
    auto& n = g_nativeTouch;
    POINTER_TYPE_INFO ups[12];
    int cnt = 0;
    for (int i = 0; i < 32 && cnt < 12; i++) nativeQueueUpLocked(n, ups, cnt, i, true);
    if (cnt > 0) nativeInjectInfosLocked(n, ups, cnt);
    for (int i = 0; i < 32; i++) n.contacts[i] = NativeTouchContact{};
    n.mode = NativeTouchMode::Idle;
    n.primaryId = -1;
    n.secondaryId = -1;
    n.pendingRightClick = false;
    n.pendingMultiTapKind = 0;
    n.multiCount = 0;
    n.multiMaxMove = 0.0;
    n.twoMaxMove = 0.0;
    n.twoMaxDev = 0.0;
    n.twoLastMoveNs = 0;
    touchRefreshDownFlagLocked();
}

static void nativeSendTapLocked(POINT pt) {
    POINTER_TYPE_INFO down = makeSyntheticTouchEx(
        pt, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_PRIMARY | POINTER_FLAG_DOWN, 1, true, 32000);
    POINTER_TYPE_INFO up = makeSyntheticTouchEx(
        pt, POINTER_FLAG_UP, 1, true, 0);
    if (!g_touchDevice) return;
    touchShieldBeginLocked(pt);
    if (!InjectSyntheticPointerInput(g_touchDevice, &down, 1)) return;
    InjectSyntheticPointerInput(g_touchDevice, &up, 1);
    llog("touch gesture: tap (native touch)");
}

static void nativeTouchTickLocked(uint64_t now) {
    auto& n = g_nativeTouch;
    if (n.mode == NativeTouchMode::SinglePending && n.primaryId >= 0 && n.primaryId < 32) {
        auto& c = n.contacts[n.primaryId];
        if (c.active && now >= n.singleDownNs + kTouchLongPressNs) {
            POINT pt = c.start;
            if (touchMustLeaveLaptopAloneLocked(pt) &&
                nativeStartPrimaryNativeLocked(n, n.primaryId, false)) {
                // A right click would take the mouse away from the laptop; hold a real finger down instead
                // and let Windows turn it into press-and-hold.
                n.mode = NativeTouchMode::SingleNative;
                llog("touch gesture: long-press (native, laptop left alone)");
            } else {
                n.mode = NativeTouchMode::WaitUp;
                touchSendMouseClick(pt, true);
                llog("touch gesture: long-press -> right click");
            }
            touchRefreshDownFlagLocked();
        }
    }
    // The tablet sends nothing while a finger rests, but Windows drops a contact it hears nothing about for 500 ms.
    if ((n.mode == NativeTouchMode::SingleNative || n.mode == NativeTouchMode::TwoNative) &&
        nowNs() - n.lastInjectNs >= 90000000ULL) {
        for (int i = 0; i < 32; i++) {
            const auto& c = n.contacts[i];
            if (!c.active || !c.injected) continue;
            POINTER_TYPE_INFO ti = makeSyntheticTouchEx(c.injLast, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE,
                                                        (UINT32)c.winId, i == n.primaryId, 32000);
            nativeInjectInfosLocked(n, &ti, 1); // adds the other fingers
            break;
        }
    }
}

static bool nativeTouchProcessFrameLocked(const TouchFrame& f, uint64_t now) {
    auto& n = g_nativeTouch;
    // Only (re)create the device on a first finger, so a gesture never changes engine half way.
    if (!g_touchDevice && !(f.event == 1 && f.count <= 1 && ensureSyntheticTouchDeviceLocked())) return false;
    if (f.event == 3) {
        nativeReleaseAllLocked();
        return true;
    }
    bool present[32] = {};
    POINT mapped[32] = {};
    bool mappedOk[32] = {};
    for (int i = 0; i < f.count && i < 10; i++) {
        int id = f.pts[i].id;
        if (id < 0 || id >= 32) continue;
        present[id] = true;
        POINT pt{};
        bool ok = touchMapPoint(f.pts[i].x, f.pts[i].y, pt);
        if (ok && g_dl.active && g_dl.kind == 2) {
            ok = pt.x >= g_dl.rect.left && pt.x < g_dl.rect.right &&
                 pt.y >= g_dl.rect.top && pt.y < g_dl.rect.bottom;
        }
        if (ok) {
            mapped[id] = pt;
            mappedOk[id] = true;
        }
    }
    for (int id = 0; id < 32; id++) {
        if (n.contacts[id].active && mappedOk[id]) n.contacts[id].cur = mapped[id];
    }

    if (f.event == 1) {
        int id = f.changedId;
        if (id < 0 || id >= 32 || n.contacts[id].active || !mappedOk[id]) {
            touchRefreshDownFlagLocked();
            return true;
        }
        NativeTouchContact& c = n.contacts[id];
        c = NativeTouchContact{};
        c.active = true;
        c.start = c.cur = mapped[id];
        c.downNs = now;
        switch (n.mode) {
            case NativeTouchMode::Idle:
                n.primaryId = id;
                n.secondaryId = -1;
                n.singleStart = n.singleCur = c.start;
                n.singleDownNs = now;
                n.dpiScale = touchDpiScaleAt(c.start);
                n.pendingRightClick = false;
                n.pendingMultiTapKind = 0;
                n.shellTapGame = shellTouchGame(c.start);
                n.mode = n.shellTapGame ? NativeTouchMode::WaitUp : NativeTouchMode::SinglePending;
                break;
            case NativeTouchMode::SinglePending: {
                if (n.primaryId < 0 || n.primaryId >= 32 || !n.contacts[n.primaryId].active) {
                    n.primaryId = id;
                    n.singleStart = n.singleCur = c.start;
                    n.singleDownNs = now;
                    break;
                }
                n.secondaryId = id;
                POINT a = n.contacts[n.primaryId].cur;
                POINT b = c.cur;
                n.twoStartCtr = POINT{(a.x + b.x) / 2, (a.y + b.y) / 2};
                n.twoLastCtr = n.twoStartCtr;
                n.twoStartDist = n.twoLastDist = std::max(1.0, std::hypot((double)b.x - a.x, (double)b.y - a.y));
                n.twoMaxMove = 0.0;
                n.twoMaxDev = 0.0;
                n.twoDownNs = now;
                n.twoLastMoveNs = now;
                n.twoVelX = n.twoVelY = 0.0;
                n.mode = NativeTouchMode::TwoPending;
                break;
            }
            case NativeTouchMode::TwoPending: {
                n.mode = NativeTouchMode::MultiPending3;
                n.multiCount = 3;
                n.multiMaxMove = 0.0;
                n.multiDownNs = now;
                int cnt = 0;
                POINT ctr = nativeCentroidActiveLocked(n, cnt);
                n.multiStart = n.multiLast = ctr;
                break;
            }
            case NativeTouchMode::MultiPending3: {
                n.mode = NativeTouchMode::MultiPending4;
                n.multiCount = 4;
                n.multiMaxMove = 0.0;
                n.multiDownNs = now;
                int cnt = 0;
                POINT ctr = nativeCentroidActiveLocked(n, cnt);
                n.multiStart = n.multiLast = ctr;
                break;
            }
            case NativeTouchMode::SingleNative: {
                n.secondaryId = id;
                POINT a = n.contacts[n.primaryId].cur;
                POINT b = c.cur;
                n.twoStartCtr = POINT{(a.x + b.x) / 2, (a.y + b.y) / 2};
                n.twoLastCtr = n.twoStartCtr;
                n.twoStartDist = n.twoLastDist = std::max(1.0, std::hypot((double)b.x - a.x, (double)b.y - a.y));
                n.twoMaxMove = 0.0;
                n.twoMaxDev = 0.0;
                n.twoDownNs = now;
                n.twoLastMoveNs = now;
                n.twoVelX = n.twoVelY = 0.0;
                n.mode = NativeTouchMode::TwoNative;
                break;
            }
            case NativeTouchMode::TwoNative:
            case NativeTouchMode::MultiPending4:
            case NativeTouchMode::MultiFired:
            case NativeTouchMode::WaitUp:
            default:
                c.ignored = true;
                break;
        }
        touchRefreshDownFlagLocked();
        return true;
    }

    if (f.event == 0) {
        if (n.mode == NativeTouchMode::MultiPending3 || n.mode == NativeTouchMode::MultiPending4) {
            nativeUpdateMultiMotionLocked(now);
        } else {
            nativeUpdateMotionLocked(now);
        }
        touchRefreshDownFlagLocked();
        return true;
    }

    // Event 2: up (apply final-sample movement before lifting).
    if (f.event == 2) {
        int id = f.changedId;
        if (id < 0 || id >= 32 || !n.contacts[id].active) {
            touchRefreshDownFlagLocked();
            return true;
        }
        if (n.mode == NativeTouchMode::MultiPending3 || n.mode == NativeTouchMode::MultiPending4) {
            nativeUpdateMultiMotionLocked(now);
        } else {
            nativeUpdateMotionLocked(now);
        }
        switch (n.mode) {
            case NativeTouchMode::SinglePending: {
                if (id == n.primaryId) {
                    POINT pt = n.contacts[id].cur;
                    nativeSendTapLocked(pt);
                    n.contacts[id] = NativeTouchContact{};
                    if (nativeAnyActiveLocked()) touchRefreshDownFlagLocked();
                    else nativeClearPendingAndResetIdleLocked(n);
                } else {
                    n.contacts[id] = NativeTouchContact{};
                    touchRefreshDownFlagLocked();
                }
                break;
            }
            case NativeTouchMode::SingleNative: {
                if (id == n.primaryId) {
                    POINTER_TYPE_INFO ups[2];
                    int cnt = 0;
                    nativeQueueUpLocked(n, ups, cnt, id, false);
                    if (cnt > 0) nativeInjectInfosLocked(n, ups, cnt);
                    n.contacts[id] = NativeTouchContact{};
                    for (int i = 0; i < 32; i++) if (n.contacts[i].active) n.contacts[i].ignored = true;
                    n.primaryId = -1;
                    n.secondaryId = -1;
                    if (nativeAnyActiveLocked()) {
                        n.mode = NativeTouchMode::WaitUp;
                        touchRefreshDownFlagLocked();
                    } else {
                        nativeClearPendingAndResetIdleLocked(n);
                    }
                } else {
                    n.contacts[id] = NativeTouchContact{};
                    if (!nativeAnyActiveLocked()) {
                        n.primaryId = -1;
                        n.secondaryId = -1;
                        n.mode = NativeTouchMode::Idle;
                    }
                    touchRefreshDownFlagLocked();
                }
                break;
            }
            case NativeTouchMode::TwoPending: {
                double tapSlop = kTouchTapSlopDip * n.dpiScale;
                bool cand = (now >= n.twoDownNs && now - n.twoDownNs <= kTouchTapMaxNs &&
                             n.twoMaxMove <= tapSlop * 1.6 && n.twoMaxDev <= kTouchPinchRatio);
                if (cand) {
                    n.pendingRightClick = true;
                    n.pendingRightClickPt = n.twoLastCtr;
                }
                n.contacts[id] = NativeTouchContact{};
                for (int i = 0; i < 32; i++) if (n.contacts[i].active) n.contacts[i].ignored = true;
                n.primaryId = -1;
                n.secondaryId = -1;
                if (nativeAnyActiveLocked()) {
                    n.mode = NativeTouchMode::WaitUp;
                    touchRefreshDownFlagLocked();
                } else {
                    n.mode = NativeTouchMode::WaitUp;
                    nativeClearPendingAndResetIdleLocked(n);
                }
                break;
            }
            case NativeTouchMode::TwoNative: {
                int aId = n.primaryId, bId = n.secondaryId;
                if (id == bId) {
                    POINTER_TYPE_INFO ups[2];
                    int cnt = 0;
                    nativeQueueUpLocked(n, ups, cnt, id, false);
                    if (cnt > 0) nativeInjectInfosLocked(n, ups, cnt);
                    n.contacts[id] = NativeTouchContact{};
                    n.secondaryId = -1;
                    if (aId >= 0 && aId < 32 && n.contacts[aId].active && n.contacts[aId].injected) {
                        n.mode = NativeTouchMode::SingleNative;
                    } else {
                        for (int i = 0; i < 32; i++) if (n.contacts[i].active) n.contacts[i].ignored = true;
                        n.primaryId = -1;
                        if (nativeAnyActiveLocked()) n.mode = NativeTouchMode::WaitUp;
                        else nativeClearPendingAndResetIdleLocked(n);
                    }
                    touchRefreshDownFlagLocked();
                } else if (id == aId) {
                    POINTER_TYPE_INFO ups[2];
                    int cnt = 0;
                    nativeQueueUpLocked(n, ups, cnt, aId, false);
                    if (bId >= 0 && bId < 32) nativeQueueUpLocked(n, ups, cnt, bId, false);
                    if (cnt > 0) nativeInjectInfosLocked(n, ups, cnt);
                    n.contacts[id] = NativeTouchContact{};
                    for (int i = 0; i < 32; i++) if (n.contacts[i].active) n.contacts[i].ignored = true;
                    n.primaryId = -1;
                    n.secondaryId = -1;
                    if (nativeAnyActiveLocked()) {
                        n.mode = NativeTouchMode::WaitUp;
                        touchRefreshDownFlagLocked();
                    } else {
                        nativeClearPendingAndResetIdleLocked(n);
                    }
                } else {
                    n.contacts[id] = NativeTouchContact{};
                    if (!nativeAnyActiveLocked()) {
                        n.primaryId = -1;
                        n.secondaryId = -1;
                        n.mode = NativeTouchMode::Idle;
                    }
                    touchRefreshDownFlagLocked();
                }
                break;
            }
            case NativeTouchMode::MultiPending3:
            case NativeTouchMode::MultiPending4: {
                double tapSlop = kTouchTapSlopDip * n.dpiScale;
                bool cand = (now >= n.multiDownNs && now - n.multiDownNs <= kTouchTapMaxNs &&
                             n.multiMaxMove <= tapSlop * 1.6);
                n.pendingMultiTapKind = cand ? n.multiCount : 0;
                n.contacts[id] = NativeTouchContact{};
                for (int i = 0; i < 32; i++) if (n.contacts[i].active) n.contacts[i].ignored = true;
                n.primaryId = -1;
                n.secondaryId = -1;
                if (nativeAnyActiveLocked()) {
                    n.mode = NativeTouchMode::WaitUp;
                    touchRefreshDownFlagLocked();
                } else {
                    n.mode = NativeTouchMode::WaitUp;
                    nativeClearPendingAndResetIdleLocked(n);
                }
                break;
            }
            case NativeTouchMode::MultiFired:
            case NativeTouchMode::WaitUp: {
                if (n.shellTapGame && id == n.primaryId) {
                    const NativeTouchContact& c = n.contacts[id];
                    if (now - c.downNs <= kTouchLongPressNs &&
                        std::hypot((double)c.cur.x - c.start.x, (double)c.cur.y - c.start.y) <= kTouchTapSlopDip * 2 * n.dpiScale)
                        taskbarTapWithoutFocus(c.start, n.shellTapGame);
                    n.shellTapGame = nullptr;
                }
                n.contacts[id] = NativeTouchContact{};
                if (!nativeAnyActiveLocked()) nativeClearPendingAndResetIdleLocked(n);
                else touchRefreshDownFlagLocked();
                break;
            }
            default:
                n.contacts[id] = NativeTouchContact{};
                if (!nativeAnyActiveLocked()) nativeClearPendingAndResetIdleLocked(n);
                else touchRefreshDownFlagLocked();
                break;
        }
        return true;
    }
    return true;
}

static void releaseInjectedTouchLocked() {
    nativeReleaseAllLocked();
    cancelPendingClicksLocked();
    touchRefreshDownFlagLocked();
}

static void releaseInjectedTouch() {
    {
        std::lock_guard<std::mutex> q(g_touchQueueMu);
        g_touchQueue.clear();
    }
    std::lock_guard<std::mutex> lk(g_touchMu);
    releaseInjectedTouchLocked();
}


static void enqueueTouchFrame(TouchFrame&& frame) {
    if (!g_touchWakeEvent) return;
    frame.ns = frame.ns ? frame.ns : nowNs();
    if (frame.count < 0) frame.count = 0;
    if (frame.count > 10) frame.count = 10;
    {
        std::lock_guard<std::mutex> lk(g_touchQueueMu);
        while (g_touchQueue.size() >= 512) g_touchQueue.pop_front();
        g_touchQueue.push_back(frame);
    }
    SetEvent(g_touchWakeEvent);
}

static void touchThread() {
    setCurrentThreadName(L"Touch");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    while (g_app.running.load()) {
        std::deque<TouchFrame> frames;
        {
            std::lock_guard<std::mutex> q(g_touchQueueMu);
            frames.swap(g_touchQueue);
        }
        for (auto& f : frames) {
            std::lock_guard<std::mutex> dl(g_dlMu);
            std::lock_guard<std::mutex> tl(g_touchMu);
            nativeTouchProcessFrameLocked(f, f.ns ? f.ns : nowNs());
        }
        DWORD waitMs = 100;
        {
            std::lock_guard<std::mutex> dl(g_dlMu);
            std::lock_guard<std::mutex> tl(g_touchMu);
            uint64_t t = nowNs();
            nativeTouchTickLocked(t);
            mouseShieldTickLocked(t);
            touchShieldTickLocked(t);
            touchProcessPendingClicksLocked(t);
            if (g_clickPhase != 0) {
                uint64_t due = g_clickDueNs;
                int64_t diffMs = due > t ? (int64_t)((due - t + 999999ULL) / 1000000ULL) : 0;
                DWORD cm = (DWORD)std::clamp<int64_t>(diffMs, 1, 100);
                if (cm < waitMs) waitMs = cm;
            } else if (!g_clickQueue.empty()) {
                waitMs = 1;
            }
            if (g_nativeTouch.mode == NativeTouchMode::SinglePending && g_nativeTouch.primaryId >= 0) {
                uint64_t deadline = g_nativeTouch.singleDownNs + kTouchLongPressNs;
                int64_t diffMs = (int64_t)((deadline > t ? deadline - t : 0) / 1000000ULL);
                DWORD dm = (DWORD)std::clamp<int64_t>(diffMs, 1, 100);
                if (dm < waitMs) waitMs = dm;
            }
        }
        if (g_touchWakeEvent) WaitForSingleObject(g_touchWakeEvent, waitMs);
        else Sleep(waitMs);
    }
    std::lock_guard<std::mutex> dl(g_dlMu);
    std::lock_guard<std::mutex> tl(g_touchMu);
    releaseInjectedTouchLocked();
    touchShieldEndLocked();
}

