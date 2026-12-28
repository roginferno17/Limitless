// Laptop mouse on the Island and Screen Off. Part of limitless.cpp, which includes it once.
static HHOOK g_mouseHook = nullptr;
static std::atomic<bool> g_islandRightSwallow{false};
static std::atomic<uint64_t> g_islandRightSwallowTick{0};
static std::atomic<bool> g_islandLeftSwallow{false};
static std::atomic<uint8_t> g_screenOffSwallowMask{0}; // bitmask 1=L 2=R 4=M 8=X for waking click UP swallow
static int g_islandLastSx = 0, g_islandLastSy = 0;
#ifndef LLMHF_INJECTED
#define LLMHF_INJECTED 0x00000001
#endif
#ifndef LLMHF_LOWER_IL_INJECTED
#define LLMHF_LOWER_IL_INJECTED 0x00000002
#endif
// The mouse hook decides about every mouse event on the laptop, so it must never wait. It runs on a
// thread of its own and leaves its packets here: the control socket can be busy with a large image.
struct HookPacket { uint16_t type; uint8_t len; uint8_t data[22]; };
static std::mutex g_hookOutMu;
static std::condition_variable g_hookOutCv;
static std::deque<HookPacket> g_hookOut;
static bool g_hookStop = false;
static std::thread g_hookThread, g_hookSendThread;
static DWORD g_hookThreadId = 0;
static constexpr UINT kHookUpdateMsg = WM_APP + 1;

static void hookSend(uint16_t type, const void* payload, uint32_t len) {
    HookPacket p{type, (uint8_t)std::min<uint32_t>(len, sizeof(p.data)), {}};
    if (p.len) memcpy(p.data, payload, p.len);
    {
        std::lock_guard<std::mutex> lk(g_hookOutMu);
        // Only the newest position matters while a drag is waiting to be sent.
        if (type == 4 && p.data[0] == 1 && !g_hookOut.empty() && g_hookOut.back().type == 4 && g_hookOut.back().data[0] == 1)
            g_hookOut.back() = p;
        else
            g_hookOut.push_back(p);
    }
    g_hookOutCv.notify_one();
}
static void hookSendThread() {
    setCurrentThreadName(L"MouseHookSend");
    std::unique_lock<std::mutex> lk(g_hookOutMu);
    for (;;) {
        g_hookOutCv.wait(lk, [] { return g_hookStop || !g_hookOut.empty(); });
        if (g_hookStop) return;
        HookPacket p = g_hookOut.front();
        g_hookOut.pop_front();
        lk.unlock();
        sendCtrl(p.type, p.data, p.len);
        lk.lock();
    }
}
static void sendControlTouch(int action, int sx, int sy, bool deck = false) {
    uint8_t payload[22] = {};
    payload[0] = (uint8_t)action;
    payload[1] = deck ? 1 : 0;
    putU16(payload + 4, (uint16_t)(int16_t)sx);
    putU16(payload + 6, (uint16_t)(int16_t)sy);
    putU16(payload + 8, 512);
    hookSend(4, payload, 22);
}
static bool screenPointInIslandPanel(POINT pt) {
    int sx = 0, sy = 0;
    screenToStream(pt.x, pt.y, sx, sy);
    int l = g_app.islandRect[0].load(), t = g_app.islandRect[1].load();
    int r = g_app.islandRect[2].load(), b = g_app.islandRect[3].load();
    return r > l && b > t && sx >= l && sx <= r && sy >= t && sy <= b;
}
static bool screenPointOnTablet(POINT pt) {
    LONG l = g_app.tabletScreenRect[0].load(), t = g_app.tabletScreenRect[1].load();
    LONG r = g_app.tabletScreenRect[2].load(), b = g_app.tabletScreenRect[3].load();
    if (r > l && b > t) {
        return pt.x >= l && pt.x < r && pt.y >= t && pt.y < b;
    }
    int capW = g_geo.capW.load(), capH = g_geo.capH.load();
    if (capW > 0 && capH > 0) {
        int capL = g_geo.capL.load(), capT = g_geo.capT.load();
        return pt.x >= capL && pt.x < capL + capW && pt.y >= capT && pt.y < capT + capH;
    }
    return false;
}
static void updateIslandHook();
static LRESULT CALLBACK MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;
        // Never intercept Limitless's own synthetic touch clicks (or any injected input).
        if (ms && (ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED))) {
            return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
        }
        // Moon mode (Screen Off): first mouse click anywhere on the tablet display only wakes
        // the tablet screen and is completely swallowed (down + up) so nothing underneath is clicked.
        if (ms) {
            uint8_t btnBit = 0;
            bool isDown = false, isUp = false, isDbl = false;
            switch (wParam) {
                case WM_LBUTTONDOWN: btnBit = 1; isDown = true; break;
                case WM_LBUTTONUP:   btnBit = 1; isUp = true; break;
                case WM_LBUTTONDBLCLK: btnBit = 1; isDbl = true; break;
                case WM_RBUTTONDOWN: btnBit = 2; isDown = true; break;
                case WM_RBUTTONUP:   btnBit = 2; isUp = true; break;
                case WM_RBUTTONDBLCLK: btnBit = 2; isDbl = true; break;
                case WM_MBUTTONDOWN: btnBit = 4; isDown = true; break;
                case WM_MBUTTONUP:   btnBit = 4; isUp = true; break;
                case WM_MBUTTONDBLCLK: btnBit = 4; isDbl = true; break;
                case WM_XBUTTONDOWN: btnBit = 8; isDown = true; break;
                case WM_XBUTTONUP:   btnBit = 8; isUp = true; break;
                case WM_XBUTTONDBLCLK: btnBit = 8; isDbl = true; break;
            }
            if (btnBit != 0) {
                if (isDown && g_app.tabletScreenOff.load() && screenPointOnTablet(ms->pt)) {
                    g_screenOffSwallowMask.fetch_or(btnBit);
                    g_app.tabletScreenOff.store(false);
                    hookSend(27, nullptr, 0); // T_SCREEN_OFF_WAKE
                    llog("screenOff: mouse click on tablet -> wake (click swallowed)");
                    return 1;
                }
                if (isUp && (g_screenOffSwallowMask.fetch_and((uint8_t)~btnBit) & btnBit) != 0) {
                    updateIslandHook();
                    return 1;
                }
                if (isDbl && ((g_app.tabletScreenOff.load() && screenPointOnTablet(ms->pt)) ||
                              (g_screenOffSwallowMask.load() & btnBit) != 0)) {
                    return 1;
                }
            }
        }
        if (wParam == WM_MOUSEMOVE) {
            if (g_islandLeftSwallow.load()) {
                int sx = 0, sy = 0;
                screenToStream(ms->pt.x, ms->pt.y, sx, sy);
                g_islandLastSx = sx;
                g_islandLastSy = sy;
                sendControlTouch(1, sx, sy);
            }
            // Defensive cleanup in case a swallowed right-button release never arrives (e.g. input blocked).
            if (g_islandRightSwallow.load() && GetTickCount64() - g_islandRightSwallowTick.load() > 5000 &&
                !(GetAsyncKeyState(VK_RBUTTON) & 0x8000)) {
                g_islandRightSwallow.store(false);
                updateIslandHook();
            }
            return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
        }
        if (wParam == WM_RBUTTONDOWN) {
            if (g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) {
                g_islandRightSwallowTick.store(GetTickCount64());
                g_islandRightSwallow.store(true);
                hookSend(16, nullptr, 0); // IslandDismiss: collapse + require cursor to leave before hover re-arms
                llog("island: right-click inside panel -> dismissed (right click swallowed, no background context click)");
                return 1; // swallow right-button down
            }
        } else if (wParam == WM_RBUTTONUP) {
            if (g_islandRightSwallow.exchange(false)) {
                updateIslandHook(); // release hook now if panel already collapsed
                return 1; // swallow the matching right-button up so no background context menu/click fires
            }
        } else if (wParam == WM_RBUTTONDBLCLK) {
            if ((g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) || g_islandRightSwallow.load()) {
                return 1;
            }
        } else if (wParam == WM_MOUSEWHEEL) {
            if (g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) {
                int delta = (short)HIWORD(ms->mouseData);
                int steps = delta / WHEEL_DELTA;
                if (steps == 0 && delta != 0) steps = delta > 0 ? 1 : -1;
                steps = std::clamp(steps, -5, 5);
                if (steps != 0) {
                    uint8_t payload[4] = {};
                    putU16(payload, (uint16_t)(int16_t)steps);
                    hookSend(19, payload, 4); // IslandScroll
                }
                return 1; // swallow so the wheel never scrolls the window/game below
            }
        } else if (wParam == WM_LBUTTONDBLCLK || wParam == WM_MBUTTONDOWN || wParam == WM_MBUTTONUP ||
                   wParam == WM_MBUTTONDBLCLK || wParam == WM_XBUTTONDOWN || wParam == WM_XBUTTONUP ||
                   wParam == WM_XBUTTONDBLCLK) {
            if (g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) {
                return 1;
            }
        } else if (wParam == WM_LBUTTONDOWN) {
            if (g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) {
                g_islandLeftSwallow.store(true);
                int sx = 0, sy = 0;
                screenToStream(ms->pt.x, ms->pt.y, sx, sy);
                g_islandLastSx = sx;
                g_islandLastSy = sy;
                sendControlTouch(0, sx, sy); // down
                return 1; // swallow so the click never reaches the windows/game below
            }
        } else if (wParam == WM_LBUTTONUP) {
            bool swallow = g_islandLeftSwallow.exchange(false);
            bool inPanel = g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt);
            if (swallow || inPanel) {
                int sx = 0, sy = 0;
                screenToStream(ms->pt.x, ms->pt.y, sx, sy);
                g_islandLastSx = sx;
                g_islandLastSy = sy;
                sendControlTouch(2, sx, sy); // up (even outside the panel so slider drags never stick)
                return 1;
            }
        }
    }
    return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
}
static void updateIslandHookOnHookThread() {
    // Island is available in every tablet mode (video may be stopped in native modes), so keep the
    // click-swallow hook installed whenever a session is connected and the Island panel is expanded.
    // It stays just long enough after a right-click dismiss to swallow the paired right-button release.
    bool connected = g_app.connected.load();
    bool want = connected && (g_app.islandExpanded.load() || g_app.tabletScreenOff.load() ||
                              g_islandRightSwallow.load() || g_screenOffSwallowMask.load() != 0);
    if (!want) {
        bool leftWasDown = g_islandLeftSwallow.exchange(false);
        g_islandRightSwallow.store(false);
        g_islandRightSwallowTick.store(0);
        g_screenOffSwallowMask.store(0);
        if (leftWasDown && connected) sendControlTouch(2, g_islandLastSx, g_islandLastSy);
        if (g_mouseHook) {
            UnhookWindowsHookEx(g_mouseHook);
            g_mouseHook = nullptr;
        }
        return;
    }
    if (!g_mouseHook) {
        g_islandLeftSwallow.store(false);
        g_islandRightSwallowTick.store(GetTickCount64());
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseHookProc, g_inst, 0);
    }
}
static void mouseHookThread(HANDLE ready) {
    setCurrentThreadName(L"MouseHook");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    MSG msg;
    PeekMessageW(&msg, nullptr, WM_USER, WM_USER, PM_NOREMOVE); // creates the message queue
    SetEvent(ready);
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (msg.message == kHookUpdateMsg) updateIslandHookOnHookThread();
    }
    if (g_mouseHook) UnhookWindowsHookEx(g_mouseHook);
    g_mouseHook = nullptr;
}
/** Any thread: installs or removes the mouse hook to match the current Island / Screen Off state. */
static void updateIslandHook() {
    if (g_hookThreadId) PostThreadMessageW(g_hookThreadId, kHookUpdateMsg, 0, 0);
}
static void startMouseHookThread() {
    HANDLE ready = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ready) return;
    g_hookThread = std::thread(mouseHookThread, ready);
    WaitForSingleObject(ready, INFINITE);
    CloseHandle(ready);
    g_hookThreadId = GetThreadId(g_hookThread.native_handle());
    g_hookSendThread = std::thread(hookSendThread);
}
static void stopMouseHookThread() {
    if (g_hookThreadId) PostThreadMessageW(g_hookThreadId, WM_QUIT, 0, 0);
    g_hookThreadId = 0;
    if (g_hookThread.joinable()) g_hookThread.join();
    { std::lock_guard<std::mutex> lk(g_hookOutMu); g_hookStop = true; }
    g_hookOutCv.notify_all();
    if (g_hookSendThread.joinable()) g_hookSendThread.join();
}

