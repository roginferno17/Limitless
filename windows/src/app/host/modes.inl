// Smooth and Light mode, power changes, display refresh. Part of limitless.cpp, which includes it once.
// ============================================================================ Adaptive Power Sync
static bool queryAcOnline() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return true;
    return sps.ACLineStatus != 0; // 1 = AC, 0 = DC/battery, 255 = unknown
}

// The two stream modes. Smooth: sharp picture at 120 fps. Light: plain 1920x1200@60 screen with every extra
// switched off, also used automatically on battery.
static std::atomic<bool> g_lightChosen{false}; // persisted HKCU\Software\Limitless\streamMode (1 = Light)

static bool loadLightChosen() {
    DWORD v = 0, sz = sizeof(v);
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"streamMode", RRF_RT_REG_DWORD, nullptr, &v, &sz) == ERROR_SUCCESS && v == 1;
}

static bool saveLightChosen(bool light) {
    DWORD v = light ? 1 : 0;
    return RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"streamMode", REG_DWORD, &v, sizeof(v)) == ERROR_SUCCESS;
}

// Stream / VDD resolution presets. The Xiaomi Pad 5 panel is natively 1600x2560 (2560x1600 landscape)
// at 120/60 Hz. All presets are 16:10 and fill the tablet without letterboxing.
struct ResolutionPreset {
    int w;
    int h;
    const wchar_t* label;
    const wchar_t* description;
};
static constexpr int kResolutionButtonFirst = 100;
static constexpr ResolutionPreset kResolutionPresets[] = {
    {1920, 1200, L"1920x1200", L"BALANCED 1920x1200"},
    {2560, 1600, L"2560x1600 MAX", L"NATIVE 2560x1600"},
};
static constexpr int kResolutionCount = _countof(kResolutionPresets);
static bool isResolutionButton(int id) {
    return id >= kResolutionButtonFirst && id < kResolutionButtonFirst + kResolutionCount;
}
static int clampResolutionMode(int m) { return m >= 0 && m < kResolutionCount ? m : 0; }
static void resolutionDims(int mode, int& w, int& h) {
    const ResolutionPreset& p = kResolutionPresets[clampResolutionMode(mode)];
    w = p.w;
    h = p.h;
}
static int loadResolutionMode() {
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"resolutionMode", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS) {
        return clampResolutionMode((int)v);
    }
    return 0;
}
static void saveResolutionMode(int m) {
    DWORD v = (DWORD)clampResolutionMode(m);
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"resolutionMode", REG_DWORD, &v, sizeof(v));
}

static int loadBitrateMbps() {
    DWORD v = 40, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"bitrateMbps", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS) {
        const int rates[5] = {25, 40, 60, 80, 120};
        for (int r : rates) if ((int)v == r) return r;
    }
    return 40;
}
static void saveBitrateMbps(int mbps) {
    DWORD v = (DWORD)mbps;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"bitrateMbps", REG_DWORD, &v, sizeof(v));
}

// ============================================================================ Light mode
// On battery, or when chosen, the tablet screen runs at 1920x1200@60 with H.264 at 10 Mbps, which fits a
// USB 2 cable. Smooth mode returns on the charger unless Light was chosen.
static constexpr int kLiteWidth = 1920;
static constexpr int kLiteHeight = 1200;
static constexpr int kLiteFps = 60;
static constexpr int kLiteBitrateMbps = 10;
static std::atomic<int> g_liteActive{0};      // 1 while the 1920x1200@60 USB2 simple mode is active
static std::atomic<int> g_liteReason{0};      // bit0 = on battery, bit2 = chosen by the user
static int streamFps(bool lite) { return lite ? kLiteFps : 120; }
static int streamBitrate(bool lite) { return lite ? kLiteBitrateMbps : g_app.bitrateMbps.load(); }

// Attributes from the most recent successfully sent Intel stream, retained while the Deck is open.
static std::atomic<uint64_t> g_lastStreamFormat{0}; // u16 width, height, fps, target Mbps
static std::atomic<uint32_t> g_lastStreamMeasuredMbpsX100{0};

static bool g_liteTestBattery = false; // test-only override LIMITLESS_FORCE_LITE=1: act as if on battery
static bool g_inDisplayTransition = false;

static std::atomic<int> g_islandStyle{0}; // 0 = Dynamic, 1 = Limitless

static int loadIslandStyle() {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"islandStyle",
                       RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS && value == 1) {
        return 1;
    }
    return 0;
}

static void saveIslandStyle(int style) {
    DWORD v = (style == 1) ? 1u : 0u;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"islandStyle", REG_DWORD, &v, sizeof(v));
}

static std::atomic<int> g_tabletSide{0}; // 0 = Right of primary, 1 = Left of primary
static int loadTabletSide() {
    DWORD value = 0, size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"tabletSide",
                       RRF_RT_REG_DWORD, nullptr, &value, &size) == ERROR_SUCCESS) {
        return value == 1 ? 1 : 0;
    }
    return 0;
}
static void saveTabletSide(int side) {
    DWORD v = (side == 1) ? 1u : 0u;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"tabletSide", REG_DWORD, &v, sizeof(v));
}

static void sendIslandConfig() {
    uint8_t ic[16] = {};
    putU16(ic + 0, 500);  // zone center permille
    putU16(ic + 2, 340);  // zone width permille
    putU16(ic + 4, 64);   // zone height px
    putU16(ic + 6, 250);  // hover ms
    putU16(ic + 8, 400);  // dismiss ms
    putU16(ic + 10, 220); // anim ms
    ic[12] = 0;           // reserved (was: open by shortcut only)
    ic[13] = (uint8_t)(g_islandStyle.load() == 1 ? 1 : 0);
    sendCtrl(6, ic, 16);
}
static std::string liteReasonText(int mask) {
    if (mask & 1) return "BATTERY";
    return mask ? "CHOSEN" : "";
}
static int liteReasonMask() {
    int mask = 0;
    if (!g_app.acOnline.load()) mask |= 1;
    if (g_lightChosen.load()) mask |= 4;
    return g_liteTestBattery ? 1 : mask;
}
static bool liteModeWanted(int* reasonOut = nullptr) {
    int mask = liteReasonMask();
    if (reasonOut) *reasonOut = mask;
    return mask != 0;
}

static void detectVddDisplay();
static bool vddModeMatches(int baseW, int baseH, int hz, bool portrait);
static void syncGeometryFromVdd();
static void applyDisplayTransition(bool wantPortrait, const std::string& why, bool restart = false);

// Hard guard: only a non-primary Virtual Display Driver output may ever be modified by Limitless.
// The primary laptop screen must never be touched by ChangeDisplaySettingsExA.
static bool isConfirmedVddDevice(const std::string& devName) {
    if (devName.empty()) return false;
    for (DWORD i = 0;; i++) {
        DISPLAY_DEVICEA dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesA(nullptr, i, &dd, 0)) break;
        if (_stricmp(dd.DeviceName, devName.c_str()) != 0) continue;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) return false;
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) return false;
        return std::string(dd.DeviceString).find("Virtual Display") != std::string::npos;
    }
    return false;
}

static void detectVddDisplay() {
    for (DWORD i = 0;; i++) {
        DISPLAY_DEVICEA dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesA(nullptr, i, &dd, 0)) break;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) continue;
        std::string s = dd.DeviceString;
        if (s.find("Virtual Display") != std::string::npos) {
            std::lock_guard<std::mutex> lk(g_dispMu);
            if (g_vddDisplay.empty() || g_vddDisplay != dd.DeviceName) {
                g_vddDisplay = dd.DeviceName;
                llog(std::string("power: detected VDD display ") + dd.DeviceName);
            }
            return;
        }
    }
}

static void sendDisplayInfo() {
    uint8_t p[12] = {};
    int sw = g_geo.streamW.load(), sh = g_geo.streamH.load();
    if (sw <= 0) sw = 1920;
    if (sh <= 0) sh = 1200;
    putU16(p + 0, (uint16_t)sw);
    putU16(p + 2, (uint16_t)sh);
    putU16(p + 4, (uint16_t)streamFps(g_liteActive.load() != 0));
    putU16(p + 6, 0);
    putU32(p + 8, 0);
    sendCtrl(10, p, 12);
}

// What the tablet shows as the chosen and the running stream mode.
static void sendStreamMode(bool acknowledged = false) {
    uint8_t p[16]{};
    p[0] = g_lightChosen.load() ? 1 : 0;
    p[1] = g_liteActive.load() != 0;
    p[2] = 1; // was: Intel route
    p[3] = acknowledged ? 1 : 0;
    putU64(p + 4, g_lastStreamFormat.load());
    putU32(p + 12, g_lastStreamMeasuredMbpsX100.load());
    sendCtrl(28, p, sizeof(p));
}

static void vddCurrentDevName(std::string& dev) {
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
}

static void applyPowerSync(const std::string& why, bool force) {
    bool ac = g_app.acOnline.load();
    int reason = 0;
    bool wantLite = liteModeWanted(&reason);
    bool wasLite = g_liteActive.load() != 0;
    int oldReason = g_liteReason.load();
    g_liteReason.store(reason);
    g_liteActive.store(wantLite ? 1 : 0);
    int tgt = streamFps(wantLite);
    int old = g_app.targetFps.exchange(tgt);
    bool liteChanged = (wantLite != wasLite);
    bool reasonChanged = (reason != oldReason);
    llog("power sync (" + why + "): chosen=" + (g_lightChosen.load() ? "light" : "smooth") + " ac=" + std::to_string((int)ac) +
         (wantLite ? (" lite=ON(" + liteReasonText(reason) + ")") : " lite=OFF") +
         " targetFps=" + std::to_string(tgt) + (old != tgt ? " (was " + std::to_string(old) + ")" : ""));
    if (liteChanged || (wantLite && reasonChanged)) {
        if (wantLite) {
            llog("lite mode: ON (" + liteReasonText(reason) + ")" + (g_liteTestBattery ? " [TEST OVERRIDE]" : "") +
                 " -> 1920x1200@60 only, H.264 10 Mbps over USB2");
            setStatus("Light mode: 1920x1200 @ 60 FPS (" + liteReasonText(reason) + ")");
        } else {
            llog("lite mode: OFF -> normal display policy");
        }
        sendStreamMode();
        applyDisplayTransition(g_tabletPortrait.load(), "auto lite", liteChanged);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        return;
    }
    if (wantLite) {
        if (!vddModeMatches(kLiteWidth, kLiteHeight, kLiteFps, g_tabletPortrait.load())) {
            applyDisplayTransition(g_tabletPortrait.load(), "auto lite check");
            if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
            return;
        }
        syncGeometryFromVdd();
        if (old != tgt || force) {
            if (g_app.connected.load()) sendDisplayInfo();
            if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
        }
        return;
    }
    if (old != tgt || force) {
        applyDisplayTransition(g_tabletPortrait.load(), "refresh");
    }
}

