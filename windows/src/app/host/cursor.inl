// Pointer shape and position for the tablet. Part of limitless.cpp, which includes it once.
// ============================================================================ pointer
static uint64_t g_dbgGrabUs = 0, g_dbgConvUs = 0, g_dbgEncUs = 0, g_dbgSendUs = 0;
static uint32_t g_dbgFrames = 0;
static std::atomic<int> g_lastCursorX{-1}, g_lastCursorY{-1}, g_lastCursorVis{0}, g_lastCursorShape{-1};
struct StdCursors {
    HCURSOR arrow = nullptr, ibeam = nullptr, cross = nullptr, up = nullptr;
    HCURSOR sizenwse = nullptr, sizenesw = nullptr, sizewe = nullptr, sizens = nullptr, sizeall = nullptr;
    HCURSOR no = nullptr, hand = nullptr, help = nullptr;
};
static StdCursors loadStdCursors() {
    StdCursors s;
    s.arrow = LoadCursorA(nullptr, IDC_ARROW);
    s.ibeam = LoadCursorA(nullptr, IDC_IBEAM);
    s.cross = LoadCursorA(nullptr, IDC_CROSS);
    s.up = LoadCursorA(nullptr, IDC_UPARROW);
    s.sizenwse = LoadCursorA(nullptr, IDC_SIZENWSE);
    s.sizenesw = LoadCursorA(nullptr, IDC_SIZENESW);
    s.sizewe = LoadCursorA(nullptr, IDC_SIZEWE);
    s.sizens = LoadCursorA(nullptr, IDC_SIZENS);
    s.sizeall = LoadCursorA(nullptr, IDC_SIZEALL);
    s.no = LoadCursorA(nullptr, IDC_NO);
    s.hand = LoadCursorA(nullptr, IDC_HAND);
    s.help = LoadCursorA(nullptr, IDC_HELP);
    return s;
}
static uint8_t cursorShapeCode(HCURSOR h, const StdCursors& s) {
    if (!h) return 0;
    if (h == s.ibeam) return 1;       // text / I-beam
    if (h == s.hand) return 2;        // finger / clickable link-button
    if (h == s.cross) return 3;
    if (h == s.sizens) return 4;
    if (h == s.sizewe) return 5;
    if (h == s.sizenwse) return 6;
    if (h == s.sizenesw) return 7;
    if (h == s.sizeall) return 8;
    if (h == s.help) return 10;
    if (h == s.up) return 11;
    if (h == s.no) return 12;
    return 0; // arrow / unknown custom cursor / wait & app-starting (stay arrow)
}

static std::atomic<HWND> g_tabletPromotedZ{nullptr};

static void demoteTabletPromotedZ() {
    HWND h = g_tabletPromotedZ.exchange(nullptr, std::memory_order_acq_rel);
    if (h && IsWindow(h)) {
        SetWindowPos(h, HWND_NOTOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    }
}

static HWND tabletTopOwner(HWND h) {
    if (!h) return nullptr;
    HWND cur = h;
    for (int i = 0; i < 8; i++) {
        HWND o = GetWindow(cur, GW_OWNER);
        if (!o) break;
        cur = o;
    }
    HWND root = GetAncestor(cur, GA_ROOT);
    return root ? root : cur;
}

// Is there a visible, normal topmost app window overlapping both fgRect and the Tablet monitor?
// We walk z-order from the top and stop at the first non-topmost window (the topmost band).
static bool tabletHasTopmostConflict(HWND fg, const RECT& fgRect, const RECT& tabletRect) {
    for (HWND w = GetTopWindow(nullptr); w; w = GetWindow(w, GW_HWNDNEXT)) {
        LONG_PTR ex = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if (!(ex & WS_EX_TOPMOST)) break;
        if (w == fg || w == g_hwnd || !IsWindowVisible(w) || IsIconic(w)) continue;
        if (!isTaskbarAppCandidate(w)) continue;
        RECT wr{};
        if (!GetWindowRect(w, &wr)) continue;
        RECT i1{}, i2{};
        if (!IntersectRect(&i1, &wr, &tabletRect) || !IntersectRect(&i2, &wr, &fgRect)) continue;
        LONG area = (i2.right - i2.left) * (i2.bottom - i2.top);
        if (area >= 4000) return true;
    }
    return false;
}

static void cursorSenderThread() {
    setCurrentThreadName(L"Cursor");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    // Stream cursor coordinates at 250 Hz (4 ms high-resolution waitable timer) while connected so
    // every 120 Hz tablet vsync gets a fresh pointer sample (avoids 125 Hz vs 120 Hz beat judder).
    // Only changed coordinates/shape are transmitted.
    // Cursor visibility also follows the real Windows cursor state: apps/games that hide the system
    // cursor (ShowCursor(FALSE), SetCursor(NULL), GLFW cursor-disabled/raw-mouse FPS style, fullscreen
    // video, etc.) make GetCursorInfo report no CURSOR_SHOWING / null hCursor, so the tablet overlay
    // arrow is suppressed instead of floating over a game crosshair.
    HANDLE hTimer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
    const StdCursors stdCursors = loadStdCursors();
    bool prevLButton = false;
    bool prevCursorShown = true;
    bool prevPolledKb[KB_COUNT] = {};
    bool pointerInVideo = false;       // what the tablet is currently shown
    uint64_t pointerInVideoSinceMs = 0; // when the capture first disagreed with it, 0 = agrees
    uint64_t onTabletSinceMs = 0;
    POINT lastMovePt{};
    uint64_t lastMoveMs = 0;
    bool nativeMouseDown = false;
    int nativeLastX = -1, nativeLastY = -1;
    int lastUiMode = -1;
    bool haveTabletRect = false;
    RECT tabletRect{};
    uint64_t lastTabletRectMs = 0;
    HWND zPromoted = nullptr;
    HWND zLastFg = nullptr;
    uint64_t zLastCheckMs = 0;
    uint64_t zLastLogMs = 0;
    auto restorePromotedZ = [&]() {
        if (!zPromoted) return;
        g_tabletPromotedZ.store(nullptr, std::memory_order_release);
        if (IsWindow(zPromoted)) {
            SetWindowPos(zPromoted, HWND_NOTOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
        }
        zPromoted = nullptr;
    };
    while (g_app.running.load()) {
        displayLockEnforce();
        const int uiMode = g_app.mode.load();
        const bool connectedNow = g_app.connected.load() && g_ctrlSock.load() != INVALID_SOCKET;
        // Poll any macro/mouse-button keybinds (including [ + ] chord) via documented GetAsyncKeyState.
        if (g_hwnd) {
            UINT curMods = 0;
            if (GetAsyncKeyState(VK_CONTROL) & 0x8000) curMods |= MOD_CONTROL;
            if (GetAsyncKeyState(VK_MENU) & 0x8000) curMods |= MOD_ALT;
            if (GetAsyncKeyState(VK_SHIFT) & 0x8000) curMods |= MOD_SHIFT;
            if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) curMods |= MOD_WIN;
            for (int i = 0; i < KB_COUNT; i++) {
                if (!g_polledKeybindActive[i].load(std::memory_order_relaxed)) {
                    prevPolledKb[i] = false;
                    continue;
                }
                KeybindParsed kp;
                {
                    std::lock_guard<std::mutex> lk(g_kbMu);
                    kp = g_polledKeybinds[i];
                }
                bool match = (curMods == kp.mods) && !kp.vks.empty();
                if (match) {
                    for (UINT vk : kp.vks) {
                        if ((GetAsyncKeyState((int)vk) & 0x8000) == 0) { match = false; break; }
                    }
                }
                if (match && !prevPolledKb[i]) PostMessageW(g_hwnd, WM_APP + 24, (WPARAM)i, 0);
                prevPolledKb[i] = match;
            }
        }
        POINT pt;
        bool havePt = GetCursorPos(&pt) != FALSE;
        uint64_t tickNow = GetTickCount64();
        if (uiMode != lastUiMode || (connectedNow && tickNow - lastTabletRectMs > 1500)) {
            lastUiMode = uiMode;
            lastTabletRectMs = tickNow;
            DisplayTarget td;
            haveTabletRect = resolveTabletDisplay(td) && td.rect.right > td.rect.left && td.rect.bottom > td.rect.top;
            if (haveTabletRect) {
                tabletRect = td.rect;
                g_app.tabletScreenRect[0].store(td.rect.left);
                g_app.tabletScreenRect[1].store(td.rect.top);
                g_app.tabletScreenRect[2].store(td.rect.right);
                g_app.tabletScreenRect[3].store(td.rect.bottom);
            }
        }
        bool onTabletPt = false;
        if (havePt && haveTabletRect) {
            onTabletPt = pt.x >= tabletRect.left && pt.x < tabletRect.right && pt.y >= tabletRect.top && pt.y < tabletRect.bottom;
        }
        mouseShieldReport(pt, connectedNow && onTabletPt,
                          ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000) != 0);
        bool cursorShown = true;
        uint8_t cursorShape = 0;
        if (connectedNow && (onTabletPt || g_lastCursorVis.load() != 0)) {
            static POINT prevCiPt{-999999, -999999};
            static HWND prevCiFg = nullptr;
            static ULONGLONG prevCiMs = 0;
            static bool prevCiShown = true;
            static uint8_t prevCiShape = 0;
            HWND curFg = GetForegroundWindow();
            if (havePt && pt.x == prevCiPt.x && pt.y == prevCiPt.y && curFg == prevCiFg && (tickNow - prevCiMs) < 200ULL) {
                cursorShown = prevCiShown;
                cursorShape = prevCiShape;
            } else {
                CURSORINFO ci{};
                ci.cbSize = sizeof(ci);
                if (GetCursorInfo(&ci)) {
                    cursorShown = (ci.flags & CURSOR_SHOWING) != 0 && ci.hCursor != nullptr;
                    if (cursorShown) cursorShape = cursorShapeCode(ci.hCursor, stdCursors);
                }
                prevCiPt = havePt ? pt : POINT{-999999, -999999};
                prevCiFg = curFg;
                prevCiMs = tickNow;
                prevCiShown = cursorShown;
                prevCiShape = cursorShape;
            }
        }
        if (cursorShown != prevCursorShown) {
            prevCursorShown = cursorShown;
            llog(cursorShown ? "cursor: system cursor visible (tablet overlay enabled)"
                             : "cursor: system cursor hidden by foreground app (tablet overlay suppressed)");
        }
        auto nativeTouchCoords = [&](LONG x, LONG y, int& tx, int& ty) {
            LONG rw = tabletRect.right - tabletRect.left;
            LONG rh = tabletRect.bottom - tabletRect.top;
            if (rw < 1) rw = 1;
            if (rh < 1) rh = 1;
            screenToStream(tabletRect.left + std::clamp<LONG>(x - tabletRect.left, 0, rw - 1),
                           tabletRect.top + std::clamp<LONG>(y - tabletRect.top, 0, rh - 1), tx, ty);
        };
        bool ldown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        const bool desktopPointer = uiMode == 0 && g_app.streaming.load() && connectedNow && cursorShown &&
                                    onTabletPt;
        if (!desktopPointer) {
            onTabletSinceMs = 0;
            pointerInVideo = false;
            pointerInVideoSinceMs = 0;
        } else {
            if (!onTabletSinceMs) onTabletSinceMs = tickNow;
            // Just arrived from the other screen: give the capture a moment to report the pointer.
            const bool inVideoNow = !g_vddPointerSeparate.load(std::memory_order_relaxed) && tickNow - onTabletSinceMs >= 40;
            if (inVideoNow == pointerInVideo) {
                pointerInVideoSinceMs = 0;
            } else {
                // Switch when the picture showing the change reaches the tablet, not before and not after.
                if (!pointerInVideoSinceMs) pointerInVideoSinceMs = tickNow;
                const uint64_t videoMs = std::clamp<uint64_t>(g_app.devE2eAvgUs.load() / 1000 + 8, 16, 80);
                if (tickNow - pointerInVideoSinceMs >= videoMs) {
                    pointerInVideo = inVideoNow;
                    pointerInVideoSinceMs = 0;
                }
            }
        }
        const bool islandOpenNow = g_app.islandExpanded.load();
        const bool onIslandPt = islandOpenNow && havePt && screenPointInIslandPanel(pt);
        if (onIslandPt) {
            cursorShown = true;
            cursorShape = 0; // Island is its own UI layer: never show background I-beam/resize cursors
        }
        if (ldown && !prevLButton && havePt) {
            bool forwardNative = connectedNow && uiMode == 2 && onTabletPt && !onIslandPt &&
                                 !g_islandLeftSwallow.load() && !g_app.tabletScreenOff.load() &&
                                 (g_screenOffSwallowMask.load() & 1) == 0;
            if (forwardNative) {
                int tx, ty;
                nativeTouchCoords(pt.x, pt.y, tx, ty);
                sendControlTouch(0, tx, ty, true);
                nativeMouseDown = true;
                nativeLastX = tx;
                nativeLastY = ty;
            }
        }
        prevLButton = ldown;
        if (nativeMouseDown) {
            if (!connectedNow || uiMode != 2 || g_app.tabletScreenOff.load()) {
                if (connectedNow) sendControlTouch(3, nativeLastX, nativeLastY, true);
                nativeMouseDown = false;
            } else if (ldown) {
                int tx = nativeLastX, ty = nativeLastY;
                if (havePt) nativeTouchCoords(pt.x, pt.y, tx, ty);
                if (tx != nativeLastX || ty != nativeLastY) {
                    sendControlTouch(1, tx, ty, true);
                    nativeLastX = tx;
                    nativeLastY = ty;
                }
            } else {
                int tx = nativeLastX, ty = nativeLastY;
                if (havePt) nativeTouchCoords(pt.x, pt.y, tx, ty);
                sendControlTouch(2, tx, ty, true);
                nativeMouseDown = false;
            }
        }
        // Tablet foreground z-order: if the focused app window is on the Tablet display but a
        // pinned/always-on-top app window (e.g. an Electron window with WS_EX_TOPMOST) covers it,
        // temporarily promote the focused app above that pinned window. Restores the original
        // non-topmost state as soon as focus leaves it / moves off the Tablet / mode changes so
        // other apps' own always-on-top state is never permanently altered. Documented Win32
        // polling + SetWindowPos only (no hooks/UIA).
        if (tickNow - zLastCheckMs >= 120ULL) {
            HWND zFgCur = GetForegroundWindow();
            HWND zFgApp = zFgCur ? tabletTopOwner(zFgCur) : nullptr;
            if (zFgApp && (!IsWindow(zFgApp) || IsIconic(zFgApp) || !isTaskbarAppCandidate(zFgApp))) zFgApp = nullptr;
            zLastFg = zFgApp;
            zLastCheckMs = tickNow;
            if (connectedNow && uiMode == 0) fitFullscreenOverhang(tickNow);
            if (connectedNow && haveTabletRect) {
                watchFullscreenFocusLoss(MonitorFromPoint(POINT{(tabletRect.left + tabletRect.right) / 2,
                                                                (tabletRect.top + tabletRect.bottom) / 2}, MONITOR_DEFAULTTONEAREST), tickNow);
            }
            if (!g_app.running.load() || !connectedNow || uiMode != 0 || !haveTabletRect || !zFgApp || isSnippingToolForeground()) {
                restorePromotedZ();
            } else {
                HMONITOR tabHm = MonitorFromPoint(
                    POINT{(tabletRect.left + tabletRect.right) / 2, (tabletRect.top + tabletRect.bottom) / 2},
                    MONITOR_DEFAULTTONEAREST);
                RECT fr{};
                bool haveRect = GetWindowRect(zFgApp, &fr) != FALSE;
                POINT fc{(fr.left + fr.right) / 2, (fr.top + fr.bottom) / 2};
                HMONITOR fgHm = haveRect ? MonitorFromPoint(fc, MONITOR_DEFAULTTONEAREST) : nullptr;
                bool onTablet = haveRect && tabHm && fgHm == tabHm;
                bool fgTopmost = (GetWindowLongPtrW(zFgApp, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0;
                if (zPromoted == zFgApp && !fgTopmost) zPromoted = nullptr; // lost externally
                if (zPromoted && zPromoted != zFgApp) restorePromotedZ();
                if (!onTablet) {
                    restorePromotedZ();
                } else if (zPromoted == zFgApp) {
                    // Still focused + on Tablet + topmost from our promotion: keep it above.
                } else if (fgTopmost) {
                    restorePromotedZ(); // already topmost on its own
                } else if (tabletHasTopmostConflict(zFgApp, fr, tabletRect)) {
                    // Promote within the topmost band so it is genuinely above the conflicting
                    // pinned window; remember to demote as soon as it stops being the focused
                    // Tablet window.
                    SetWindowPos(zFgApp, HWND_TOPMOST, 0, 0, 0, 0,
                                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
                    zPromoted = zFgApp;
                    g_tabletPromotedZ.store(zPromoted, std::memory_order_release);
                    if (tickNow - zLastLogMs >= 1200ULL) {
                        zLastLogMs = tickNow;
                        llog("tablet z-order: raised focused Tablet window above pinned topmost window");
                    }
                }
            }
        }
        if (havePt && connectedNow) {
            int sx, sy;
            screenToStream(pt.x, pt.y, sx, sy);
            bool visible = cursorShown && pt.x >= g_geo.capL.load() && pt.x < g_geo.capR.load() && pt.y >= g_geo.capT.load() && pt.y < g_geo.capB.load() && !g_touchDown.load() && (!pointerInVideo || onIslandPt);
            if (sx != g_lastCursorX.load() || sy != g_lastCursorY.load() || (int)visible != g_lastCursorVis.load() || (int)cursorShape != g_lastCursorShape.load()) {
                uint8_t p[8] = {};
                putU16(p, (uint16_t)(int16_t)sx);
                putU16(p + 2, (uint16_t)(int16_t)sy);
                p[4] = visible ? 1 : 0;
                p[5] = cursorShape; // 0 arrow, 1 I-beam/text, 2 hand/finger, 3 crosshair, 4-8 resize/move, 9 unused, 10 help, 11 up, 12 no
                sendCtrl(3, p, 8);
                g_lastCursorX.store(sx);
                g_lastCursorY.store(sy);
                g_lastCursorVis.store(visible ? 1 : 0);
                g_lastCursorShape.store((int)cursorShape);
            }
        }
        const bool idleCursor = !connectedNow && !displayLockActive();
        // A pointer that has rested for a moment, or is on the laptop, needs fewer looks a second.
        if (havePt && (pt.x != lastMovePt.x || pt.y != lastMovePt.y)) {
            lastMovePt = pt;
            lastMoveMs = tickNow;
        }
        const bool pointerBusy = onTabletPt && (ldown || pointerInVideoSinceMs || tickNow - lastMoveMs < 1000);
        const int sleepMs = idleCursor ? 40 :
                            displayLockActive() || nativeMouseDown ? 4 :
                            !pointerBusy ? 12 :
                            g_liteActive.load() != 0 ? 8 : 4;
        if (hTimer) {
            LARGE_INTEGER due;
            // Use a waitable timer to sample cursor movement independently of video.
            due.QuadPart = -(LONGLONG)sleepMs * 10000LL;
            if (SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(hTimer, (DWORD)(sleepMs + 20));
            else Sleep((DWORD)sleepMs);
        } else {
            Sleep((DWORD)sleepMs);
        }
    }
    restorePromotedZ();
    if (hTimer) CloseHandle(hTimer);
}

