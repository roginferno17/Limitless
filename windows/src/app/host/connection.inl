// Connecting, disconnecting and starting the video. Part of limitless.cpp, which includes it once.
// ============================================================================ connection management (UI thread)
static void stopStreaming(bool closeSockets) {
    g_app.stopWorker.store(true);
    { SOCKET vs = g_videoSock.load(); if (vs != INVALID_SOCKET) shutdown(vs, SD_BOTH); } // wake a blocked send so join cannot stall
    if (g_streamThread.joinable()) g_streamThread.join();
    g_app.stopWorker.store(false);
    if (closeSockets) {
        SOCKET vs = g_videoSock.exchange(INVALID_SOCKET);
        if (vs != INVALID_SOCKET) closesocket(vs);
    }
    g_app.streaming.store(false);
    releaseInjectedTouch();
    g_app.islandExpanded.store(false);
    if (g_spotifySpecEv) SetEvent(g_spotifySpecEv);
    for (int i = 0; i < 4; i++) g_app.islandRect[i].store(0);
    updateIslandHook();
}

static void disconnectAll() {
    stopCameraOverride("disconnect");
    stopAudioToTablet("disconnect");
    immersiveReset("disconnect");
    g_app.stopWorker.store(true);
    g_ctrlStop.store(true);
    g_telStop.store(true);
    wakeSpotifyWorkers();
    { SOCKET s = g_videoSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    { SOCKET s = g_ctrlSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    { SOCKET s = g_telSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    if (g_streamThread.joinable()) g_streamThread.join();
    g_app.stopWorker.store(false);
    if (g_ctrlThread.joinable()) g_ctrlThread.join();
    if (g_telThread.joinable()) g_telThread.join();
    if (g_spotifyThread.joinable()) g_spotifyThread.join();
    { SOCKET s = g_videoSock.exchange(INVALID_SOCKET); if (s != INVALID_SOCKET) closesocket(s); }
    { SOCKET s = g_ctrlSock.exchange(INVALID_SOCKET); if (s != INVALID_SOCKET) closesocket(s); }
    { SOCKET s = g_telSock.exchange(INVALID_SOCKET); if (s != INVALID_SOCKET) closesocket(s); }
    g_telStop.store(false);
    g_app.connected.store(false);
    g_app.streaming.store(false);
    g_app.mode.store(0);
    g_wantStreaming.store(false);
    releaseInjectedTouch();
    g_app.islandExpanded.store(false);
    g_app.tabletScreenOff.store(false);
    g_screenOffSwallowMask.store(0);
    if (g_spotifySpecEv) SetEvent(g_spotifySpecEv);
    for (int i = 0; i < 4; i++) g_app.islandRect[i].store(0);
    updateIslandHook();
}

static void resetStreamStats() {
    g_app.captureFpsX100.store(0); g_app.sendFpsX100.store(0); g_app.mbpsX100.store(0);
    g_app.devPresented.store(0); g_app.devDropped.store(0);
    g_app.devE2eAvgUs.store(0); g_app.devFpsX100.store(0);
    g_app.inFlight.store(0);
}

static bool startVideoStream() {
    if (g_app.streaming.load()) return true;
    if (g_streamThread.joinable()) g_streamThread.join();
    const bool lite = g_liteActive.load() != 0;
    {
        int w = kLiteWidth, h = kLiteHeight;
        if (!lite) resolutionDims(g_app.resolutionMode.load(), w, h);
        if (!vddModeMatches(w, h, g_app.targetFps.load(), g_tabletPortrait.load())) {
            setStatus("Intel display mode unavailable", "The virtual display did not accept the requested resolution and refresh.");
            return false;
        }
    }
    {
        SOCKET old = g_videoSock.exchange(INVALID_SOCKET);
        if (old != INVALID_SOCKET) { shutdown(old, SD_BOTH); closesocket(old); }
    }
    SOCKET vs = connectChannel(kPortVideo, 1, g_app.token.load(), 25);
    if (vs == INVALID_SOCKET) {
        setStatus("Tablet app not reachable", "Video forward failed. Press Launch again.");
        return false;
    }
    g_videoSock.store(vs);
    g_app.stopWorker.store(false);
    g_app.streaming.store(true);
    g_app.renderedSeq.store(-1);
    resetStreamStats();
    g_lastCursorX.store(-1);
    g_lastCursorY.store(-1);
    g_lastCursorVis.store(0);
    g_lastCursorShape.store(-1);
    {
        uint64_t now = nowUs();
        if (!g_launchTiming.exchange(false)) g_launchBeginUs.store(now); // resume/restart: time from stream start
    }
    g_streamThread = std::thread(streamWorkerThreadIntel, lite);
    return true;
}

// UI thread: rotate the VDD display to match the tablet's reported orientation, then reconnect
// the video stream with the new dimensions. Called via WM_APP+23 / deferred WM_APP+12.
// Forces the secondary taskbar on the Tablet/VDD monitor to repaint after a VDD resolution /
// orientation change so Windows does not leave stale acrylic/taskbar tiles behind at the old size.
struct TaskbarRefreshCtx {
    RECT tablet{};
    bool any = false;
};
static BOOL CALLBACK refreshSecondaryTaskbarProc(HWND h, LPARAM lp) {
    auto* ctx = reinterpret_cast<TaskbarRefreshCtx*>(lp);
    wchar_t cls[64] = {};
    GetClassNameW(h, cls, 63);
    if (wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) return TRUE;
    RECT r{};
    if (!GetWindowRect(h, &r)) return TRUE;
    RECT inter{};
    if (!IntersectRect(&inter, &r, &ctx->tablet)) return TRUE;
    if (IsWindowVisible(h)) {
        RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_UPDATENOW | RDW_FRAME);
        ctx->any = true;
    }
    return TRUE;
}
static void refreshSecondaryTaskbarOnTablet() {
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) return;
    TaskbarRefreshCtx ctx;
    ctx.tablet = t.rect;
    EnumWindows(refreshSecondaryTaskbarProc, (LPARAM)&ctx);
}

// Applies the selected stream resolution, tablet
// orientation and target refresh to the VDD, then reconnects the video stream if it was running.
static void applyDisplayTransition(bool wantPortrait, const std::string& why, bool restart) {
    if (g_inDisplayTransition) return;
    if (!tabletScreenOn()) return; // applied when a tablet connects and its screen is turned on
    g_inDisplayTransition = true;
    struct TransitionGuard {
        ~TransitionGuard() { g_inDisplayTransition = false; }
    } transitionGuard;
    bool lite = g_liteActive.load() != 0;
    int rw = kLiteWidth, rh = kLiteHeight, hz = kLiteFps;
    if (!lite) {
        resolutionDims(g_app.resolutionMode.load(), rw, rh);
        hz = g_app.targetFps.load();
        if (hz != 60 && hz != 120) hz = 120;
    }
    const bool modeMatches = vddModeMatches(rw, rh, hz, wantPortrait);
    if (modeMatches && !restart) {
        if (!g_app.streaming.load()) syncGeometryFromVdd();
        if (g_app.connected.load()) sendDisplayInfo();
        if (g_immersive.load()) immersiveEnforce("display mode");
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    bool wasStreaming = g_app.streaming.load() || g_streamThread.joinable();
    llog("display mode (" + why + "): target " + std::to_string(rw) + "x" + std::to_string(rh) + " base, " +
         (wantPortrait ? "portrait" : "landscape") + " @" + std::to_string(hz) + "Hz" +
         (lite ? " [USB2 LITE]" : "") + ", wasStreaming=" + std::to_string(wasStreaming ? 1 : 0));
    if (g_app.streaming.load() || g_streamThread.joinable() || g_videoSock.load() != INVALID_SOCKET) {
        stopStreaming(true);
    }
    bool changed = false;
    bool ok = modeMatches || vddApplyDisplayMode(rw, rh, hz, wantPortrait, changed);
    if (!ok) {
        llog("display mode: failed to switch VDD; keeping current display mode");
        setStatus("Display mode switch failed", "VDD did not accept " + std::to_string(rw) + "x" + std::to_string(rh) + " mode");
    }
    syncGeometryFromVdd();
    if (g_app.connected.load()) sendDisplayInfo();
    if (ok && changed) {
        Sleep(150); // let DWM/Desktop Duplication settle on the new output geometry
        refreshSecondaryTaskbarOnTablet();
    }
    if (wasStreaming && g_app.connected.load() && g_app.mode.load() == 0 && g_wantStreaming.load()) {
        bool vs = startVideoStream();
        llog(std::string("display mode: restarted video stream=") + (vs ? "true" : "false"));
    }
    if (g_immersive.load()) immersiveEnforce("display mode");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void applyTabletOrientation(bool wantPortrait) {
    applyDisplayTransition(wantPortrait, "tablet orientation");
}



static void doLaunch() {
    if (!g_app.running.load()) return;
    g_launchBeginUs.store(nowUs());
    g_launchTiming.store(true);
    if (g_autoLaunchTries.load() <= 1) llog("doLaunch begin");
    disconnectAll();
    std::string err;
    if (!g_app.running.load()) return;
    if (!verifyTablet(err)) {
        // Log each distinct reason once, not once per retry.
        static std::string lastVerifyError;
        if (err != lastVerifyError) llog("verifyTablet FAIL: " + err);
        lastVerifyError = err;
        g_lastLaunchFailed.store(true);
        if (g_autoLaunchDesired.load()) setStatus("Waiting for tablet dd5697a0...", err);
        else setStatus("Tablet not ready", err);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (!g_app.running.load()) return;
    if (!ensureTabletAppInstalled(err)) {
        llog("ensureTabletAppInstalled FAIL: " + err);
        g_lastLaunchFailed.store(true);
        setStatus("Tablet app install failed", err);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (!g_app.running.load()) return;
    if (!ensureForwards()) {
        llog("ensureForwards FAIL");
        g_lastLaunchFailed.store(true);
        setStatus("ADB forward failed", "Could not set up local tunnel ports");
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    uint32_t token = ((uint32_t)(GetTickCount() * 2654435761u ^ (uint32_t)nowUs())) & 0x7FFFFFFFu;
    if (token == 0) token = 1;
    g_app.token.store(token);
    char cmd[128];
    const bool testDirectSdr = wcsstr(GetCommandLineW(), L"--test-sdr-surface") != nullptr;
    snprintf(cmd, sizeof(cmd),
             "shell am start -n dev.limitless.app/.MainActivity --ei token %u --ez testDirectSdr %s",
             token, testDirectSdr ? "true" : "false");
    std::string out;
    if (!adb(std::string("-s ") + kSerial + " " + cmd, out)) {
        llog("am start FAIL: " + trim(out));
        g_lastLaunchFailed.store(true);
        setStatus("Could not launch tablet app", trim(out));
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (!g_app.running.load()) return;
    setStatus("Connecting to tablet app...");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    llog("am start ok, connecting control, token=" + std::to_string(token));
    if (!g_app.running.load()) return;
    SOCKET cs = connectChannel(kPortControl, 2, token, 40);
    if (cs == INVALID_SOCKET) {
        llog("control connect FAIL");
        g_lastLaunchFailed.store(true);
        setStatus("Control channel failed", "App did not open control port (token/app state)");
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    g_ctrlSock.store(cs);
    // The tablet answered: give Windows its screen. The UI thread owns display switching.
    if (!SendMessageW(g_hwnd, WM_APP + 26, 0, 0)) llog("tablet screen: could not be turned on");
    if (!g_app.running.load()) return;
    SOCKET ts = connectChannel(kPortTelemetry, 3, token, 20);
    g_telSock.store(ts);
    g_ctrlStop.store(false);
    g_telStop.store(false);
    g_dropPending.store(false);
    g_ctrlThread = std::thread(controlReaderThread);
    if (ts != INVALID_SOCKET) g_telThread = std::thread(telemetryThread);
    g_spotifyThread = std::thread(spotifyColorThread);
    uint8_t ping[8];
    putU64(ping, nowUs());
    sendCtrl(1, ping, 8);
    // island config (zone geometry + timing)
    sendIslandConfig();
    llog("control connected; telSock=" + std::to_string((long long)ts));
    g_app.connected.store(true);
    g_rescueArmed.store(true);
    g_app.mode.store(0);
    uint8_t modePayload[4] = {0, 0, 0, 0};
    sendCtrl(2, modePayload, 4);
    sendDisplayInfo();
    sendStreamMode();
    sendAudioState();
    sendCameraState();
    sendImmersiveState();
    sendAudioLevel(true);
    sendAudioFxState();
    extern void sendSavedPillImages();
    sendSavedPillImages();
    g_wantStreaming.store(true);
    bool vs = startVideoStream();
    g_lastLaunchFailed.store(!vs);
    llog(std::string("startVideoStream=") + (vs ? "true" : "false"));
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

static void beginLaunchAsync() {
    if (g_app.launchBusy.exchange(true)) return;
    g_lastAutoLaunchAttemptMs.store(GetTickCount64());
    if (!g_lastLaunchFailed.load()) setStatus("Launching tablet app...");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    std::thread([]() {
        doLaunch();
        g_app.launchBusy.store(false);
        if (g_hwnd) PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
    }).detach();
}

// UI thread only: drive the video worker so its lifecycle always matches (connected, tablet mode).
// Serializing stop/start here prevents fast mode toggles from racing a worker that is still initializing.
static void reconcileStream() {
    if (g_app.launchBusy.load()) return; // a launch in progress will post WM_APP+12 when it completes
    bool conn = g_app.connected.load();
    int mode = g_app.mode.load();
    bool want = conn && mode == 0 && g_wantStreaming.load();
    if (!want) {
        if (g_app.streaming.load() || g_streamThread.joinable() || g_videoSock.load() != INVALID_SOCKET) {
            g_app.stopWorker.store(true);
            { SOCKET s = g_videoSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
            if (g_streamThread.joinable()) g_streamThread.join();
            { SOCKET s = g_videoSock.exchange(INVALID_SOCKET); if (s != INVALID_SOCKET) closesocket(s); }
            g_app.streaming.store(false);
            resetStreamStats();
            releaseInjectedTouch();
            updateIslandHook();
        }
        g_app.stopWorker.store(false);
    } else {
        if (!g_app.streaming.load()) startVideoStream();
    }
}

