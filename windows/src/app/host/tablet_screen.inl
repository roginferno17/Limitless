// Turns the tablet's virtual screen on and off. Part of limitless.cpp, which includes it once.
// ============================================================================ tablet screen on/off
// The virtual display driver always offers a screen, with or without a tablet. Left on, Windows keeps
// opening apps on it where nobody can see them. So it is part of the desktop only while a tablet is connected.
// Windows saves only "off". "On" lasts for the current session, so after a shutdown, a crash or a dead
// battery Windows starts without it, even if Limitless never runs.

static bool isVddDeviceName(const wchar_t* gdiName) {
    for (DWORD i = 0;; i++) {
        DISPLAY_DEVICEW dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesW(nullptr, i, &dd, 0)) return false;
        if (_wcsicmp(dd.DeviceName, gdiName) == 0) return wcsstr(dd.DeviceString, L"Virtual Display") != nullptr;
    }
}

static bool isVddPath(const DISPLAYCONFIG_PATH_INFO& p) {
    DISPLAYCONFIG_SOURCE_DEVICE_NAME name{};
    name.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
    name.header.size = sizeof(name);
    name.header.adapterId = p.sourceInfo.adapterId;
    name.header.id = p.sourceInfo.id;
    return DisplayConfigGetDeviceInfo(&name.header) == ERROR_SUCCESS && isVddDeviceName(name.viewGdiDeviceName);
}

static bool queryDisplayPaths(UINT32 flags, std::vector<DISPLAYCONFIG_PATH_INFO>& paths, std::vector<DISPLAYCONFIG_MODE_INFO>& modes) {
    for (int tries = 0; tries < 5; tries++) { // the screens can change between the two calls
        UINT32 np = 0, nm = 0;
        if (GetDisplayConfigBufferSizes(flags, &np, &nm) != ERROR_SUCCESS) return false;
        paths.resize(np);
        modes.resize(nm);
        const LONG rc = QueryDisplayConfig(flags, &np, paths.data(), &nm, modes.data(), nullptr);
        if (rc == ERROR_INSUFFICIENT_BUFFER) continue;
        paths.resize(np);
        modes.resize(nm);
        return rc == ERROR_SUCCESS;
    }
    return false;
}

static bool tabletScreenOn() {
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    if (!queryDisplayPaths(QDC_ONLY_ACTIVE_PATHS, paths, modes)) return false;
    for (auto& p : paths) if (isVddPath(p)) return true;
    return false;
}

static bool turnTabletScreenOff(const char* why) {
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::vector<DISPLAYCONFIG_PATH_INFO> paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    if (!queryDisplayPaths(QDC_ONLY_ACTIVE_PATHS, paths, modes)) return false;
    const size_t before = paths.size();
    std::erase_if(paths, isVddPath);
    if (paths.size() == before) return true; // already off
    if (paths.empty()) return false;         // never turn off the only screen
    const LONG rc = SetDisplayConfig((UINT32)paths.size(), paths.data(), (UINT32)modes.size(), modes.data(),
                                     SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_SAVE_TO_DATABASE | SDC_ALLOW_CHANGES);
    llog(std::string("tablet screen (") + why + "): off rc=" + std::to_string(rc));
    if (rc != ERROR_SUCCESS) return false;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        g_vddDisplay.clear();
    }
    g_geo.capL.store(0); g_geo.capT.store(0); g_geo.capR.store(0); g_geo.capB.store(0);
    return true;
}

static bool turnTabletScreenOn(int w, int h, int hz) {
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::vector<DISPLAYCONFIG_PATH_INFO> all, paths;
    std::vector<DISPLAYCONFIG_MODE_INFO> modes;
    if (!queryDisplayPaths(QDC_ALL_PATHS, all, modes)) return false;
    const DISPLAYCONFIG_PATH_INFO* vdd = nullptr;
    for (auto& p : all) {
        const bool active = (p.flags & DISPLAYCONFIG_PATH_ACTIVE) != 0;
        if (active) paths.push_back(p);
        if (!isVddPath(p)) continue;
        if (active) return true; // already on
        if (!vdd && p.targetInfo.targetAvailable) vdd = &p;
    }
    if (!vdd) {
        llog("tablet screen: the virtual display driver offers no screen");
        return false;
    }
    RECT pri{};
    primaryDesktopRect(pri);
    DISPLAYCONFIG_MODE_INFO mode{};
    mode.infoType = DISPLAYCONFIG_MODE_INFO_TYPE_SOURCE;
    mode.id = vdd->sourceInfo.id;
    mode.adapterId = vdd->sourceInfo.adapterId;
    mode.sourceMode.width = (UINT32)w;
    mode.sourceMode.height = (UINT32)h;
    mode.sourceMode.pixelFormat = DISPLAYCONFIG_PIXELFORMAT_32BPP;
    mode.sourceMode.position = POINTL{g_tabletSide.load() == 1 ? pri.left - w : pri.right, pri.top};
    DISPLAYCONFIG_PATH_INFO path = *vdd;
    path.flags = DISPLAYCONFIG_PATH_ACTIVE;
    path.sourceInfo.modeInfoIdx = (UINT32)modes.size();
    path.targetInfo.modeInfoIdx = DISPLAYCONFIG_PATH_MODE_IDX_INVALID;
    path.targetInfo.rotation = DISPLAYCONFIG_ROTATION_IDENTITY;
    path.targetInfo.scaling = DISPLAYCONFIG_SCALING_PREFERRED;
    path.targetInfo.refreshRate = {(UINT32)hz, 1};
    path.targetInfo.scanLineOrdering = DISPLAYCONFIG_SCANLINE_ORDERING_PROGRESSIVE;
    modes.push_back(mode);
    paths.push_back(path);
    // Not saved on purpose, see the top of this file.
    const LONG rc = SetDisplayConfig((UINT32)paths.size(), paths.data(), (UINT32)modes.size(), modes.data(),
                                     SDC_APPLY | SDC_USE_SUPPLIED_DISPLAY_CONFIG | SDC_ALLOW_CHANGES);
    llog("tablet screen: on rc=" + std::to_string(rc));
    return rc == ERROR_SUCCESS;
}

// UI thread: the tablet is gone. Its windows go to the laptop, minimized, then its screen goes away.
static RECT g_retiredRect{};    // where the tablet's screen was
static int g_leftoverChecks = 0; // timer 4: checks still to do after it went off

static void retireTabletScreen(const char* why) {
    if (!tabletScreenOn()) return;
    DisplayTarget tab;
    g_retiredRect = resolveTabletDisplay(tab) ? tab.rect : RECT{};
    g_rescueArmed.store(true);
    rescueTabletWindows(why);
    Sleep(200); // apps move their own windows; let them finish while the screen still exists
    if (!turnTabletScreenOff(why)) return;
    Sleep(200);
    rescueLeftoverWindows(g_retiredRect);
    g_leftoverChecks = 3;
    SetTimer(g_hwnd, 4, 1500, nullptr); // Windows can take a moment to put windows back
}
