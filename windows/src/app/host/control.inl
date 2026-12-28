// Requests from the tablet and the control channel. Part of limitless.cpp, which includes it once.
// ============================================================================ Control Deck ops
struct JsonArg {
    int type = 0; // 0 null, 1 string, 2 number, 3 bool
    std::string s;
    double n = 0;
    bool b = false;
};
// Strict parser for a flat JSON object (string/number/bool/null values, no nested objects/arrays, no duplicate keys).
static bool parseJsonArgs(const std::string& json, std::map<std::string, JsonArg>& out) {
    out.clear();
    size_t i = 0, len = json.size();
    auto ws = [&]() { while (i < len && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) i++; };
    ws();
    if (i >= len || json[i] != '{') return false;
    i++; ws();
    if (i < len && json[i] == '}') { i++; ws(); return i == len; }
    while (i < len) {
        ws();
        if (i >= len || json[i] != '"') return false;
        i++;
        std::string key;
        while (i < len && json[i] != '"') {
            if (json[i] == '\\' && i + 1 < len) { i++; key.push_back(json[i++]); }
            else key.push_back(json[i++]);
        }
        if (i >= len) return false;
        i++; ws();
        if (i >= len || json[i] != ':') return false;
        i++; ws();
        if (i >= len || out.count(key)) return false;
        JsonArg v;
        if (json[i] == '"') {
            i++; v.type = 1;
            while (i < len && json[i] != '"') {
                if (json[i] == '\\' && i + 1 < len) { i++; v.s.push_back(json[i++]); }
                else v.s.push_back(json[i++]);
            }
            if (i >= len) return false;
            i++;
        } else if (json.compare(i, 4, "true") == 0) { v.type = 3; v.b = true; i += 4; }
        else if (json.compare(i, 5, "false") == 0) { v.type = 3; v.b = false; i += 5; }
        else if (json.compare(i, 4, "null") == 0) { v.type = 0; i += 4; }
        else {
            size_t st = i;
            if (i < len && (json[i] == '-' || json[i] == '+')) i++;
            bool any = false;
            while (i < len && isdigit((unsigned char)json[i])) { i++; any = true; }
            if (i < len && json[i] == '.') { i++; while (i < len && isdigit((unsigned char)json[i])) { i++; any = true; } }
            if (!any) return false;
            v.type = 2; v.n = atof(json.substr(st, i - st).c_str());
        }
        if (!out.emplace(key, std::move(v)).second) return false;
        ws();
        if (i < len && json[i] == ',') { i++; continue; }
        if (i < len && json[i] == '}') { i++; ws(); return i == len; }
        return false;
    }
    return false;
}
static bool argStr(const std::map<std::string, JsonArg>& a, const char* key, std::string& out) {
    auto it = a.find(key);
    if (it == a.end() || it->second.type != 1) return false;
    out = it->second.s;
    return true;
}
static bool argNum(const std::map<std::string, JsonArg>& a, const char* key, double& out) {
    auto it = a.find(key);
    if (it == a.end() || it->second.type != 2) return false;
    out = it->second.n;
    return true;
}
static bool argBool(const std::map<std::string, JsonArg>& a, const char* key) {
    auto it = a.find(key);
    return it != a.end() && it->second.type == 3 && it->second.b;
}
static std::string expandEnv(const std::string& s) {
    char buf[1024];
    DWORD n = ExpandEnvironmentStringsA(s.c_str(), buf, sizeof(buf));
    return (n > 0 && n < sizeof(buf)) ? std::string(buf) : s;
}
static bool setPrivilege(const char* name) {
    HANDLE hTok = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) return false;
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    if (!LookupPrivilegeValueA(nullptr, name, &tp.Privileges[0].Luid)) { CloseHandle(hTok); return false; }
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    BOOL ok = AdjustTokenPrivileges(hTok, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    CloseHandle(hTok);
    return ok && GetLastError() == ERROR_SUCCESS;
}

static bool saveScreenshotRegion(const RECT& region, const std::string& fileTag, std::string& outPath, std::string& err) {
    static std::mutex shotMu;
    std::lock_guard<std::mutex> shotLk(shotMu);
    int x = region.left, y = region.top;
    int w = region.right - region.left, h = region.bottom - region.top;
    if (w <= 0 || h <= 0 || w > 32768 || h > 32768) { err = "invalid capture region"; return false; }
    HDC screen = GetDC(nullptr);
    if (!screen) { err = "GetDC failed"; return false; }
    HDC mem = CreateCompatibleDC(screen);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) { err = "CreateDIBSection failed"; DeleteDC(mem); ReleaseDC(nullptr, screen); return false; }
    HGDIOBJ old = SelectObject(mem, bmp);
    BOOL blt = BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY | CAPTUREBLT);
    if (!blt) blt = BitBlt(mem, 0, 0, w, h, screen, x, y, SRCCOPY);
    SelectObject(mem, old);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);
    if (!blt) {
        DeleteObject(bmp);
        err = "BitBlt failed";
        return false;
    }

    PWSTR pics = nullptr;
    SHGetKnownFolderPath(FOLDERID_Pictures, 0, nullptr, &pics);
    std::wstring dir = pics ? pics : L".";
    CoTaskMemFree(pics);
    dir += L"\\Limitless";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring stem = L"Limitless";
    if (!fileTag.empty()) {
        std::wstring tag(fileTag.begin(), fileTag.end());
        stem += L"_" + tag;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t stamp[64];
    swprintf(stamp, 64, L"%04d%02d%02d_%02d%02d%02d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    std::wstring full = dir + L"\\" + stem + L"_" + stamp + L".png";
    if (GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES) {
        swprintf(stamp, 64, L"%04d%02d%02d_%02d%02d%02d_%03d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        full = dir + L"\\" + stem + L"_" + stamp + L".png";
        for (int n = 2; n < 1000 && GetFileAttributesW(full.c_str()) != INVALID_FILE_ATTRIBUTES; n++) {
            swprintf(stamp, 64, L"%04d%02d%02d_%02d%02d%02d_%03d_%d", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, n);
            full = dir + L"\\" + stem + L"_" + stamp + L".png";
        }
    }

    bool ok = false;
    {
        ComPtr<IWICImagingFactory> fac;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapEncoder> enc;
            ComPtr<IWICBitmapFrameEncode> frame;
            if (SUCCEEDED(fac->CreateStream(&stream)) && SUCCEEDED(stream->InitializeFromFilename(full.c_str(), GENERIC_WRITE)) &&
                SUCCEEDED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) && SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
                SUCCEEDED(enc->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))) {
                frame->SetSize(w, h);
                WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
                frame->SetPixelFormat(&pf);
                if (SUCCEEDED(frame->WritePixels(h, w * 4, w * h * 4, (BYTE*)bits)) && SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit())) ok = true;
            }
        }
    }
    DeleteObject(bmp);
    if (ok) {
        char a[MAX_PATH * 2];
        WideCharToMultiByte(CP_UTF8, 0, full.c_str(), -1, a, sizeof(a), nullptr, nullptr);
        outPath = a;
    } else {
        err = "PNG encode failed";
    }
    return ok;
}

// Deck "Screenshot" op: capture only the Windows display currently containing the cursor
// (Laptop/primary or Tablet/VDD, including its current orientation/rect).
static bool saveCursorDisplayScreenshot(std::string& outPath, std::string& label, std::string& err) {
    POINT pt{};
    if (!GetCursorPos(&pt)) { err = "cursor position unavailable"; return false; }
    DisplayTarget t;
    if (!resolveDisplayAtPoint(pt, t)) { err = "no display under cursor"; return false; }
    label = t.label.empty() ? "Display" : t.label;
    return saveScreenshotRegion(t.rect, "", outPath, err);
}

// Island "COMBINED SHOT": capture the entire virtual desktop (all displays in their arranged layout)
// into one PNG.
static bool saveCombinedScreenshot(std::string& outPath, std::string& err) {
    int vx = GetSystemMetrics(SM_XVIRTUALSCREEN), vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN), vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) { err = "no displays found"; return false; }
    RECT all{vx, vy, vx + vw, vy + vh};
    return saveScreenshotRegion(all, "combined", outPath, err);
}

static winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession findSpotifySmtcSession() {
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {}
    try {
        auto mgr = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
        if (!mgr) return {nullptr};
        auto sessions = mgr.GetSessions();
        winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession fallback{nullptr};
        for (auto const& s : sessions) {
            auto appIdW = s.SourceAppUserModelId();
            std::string appId;
            for (wchar_t ch : appIdW) appId.push_back((char)std::tolower((unsigned char)(ch & 0xFF)));
            if (appId.find("spotify") == std::string::npos) continue;
            auto pb = s.GetPlaybackInfo();
            if (pb && pb.PlaybackStatus() == winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus::Playing) {
                return s;
            }
            if (!fallback) fallback = s;
        }
        return fallback;
    } catch (...) {
        return {nullptr};
    }
}

static void executeDeck(uint32_t reqId, const std::string& op, const std::string& args) {
    bool ok = false;
    std::string msg;
    llog("deck exec: " + op + " args=" + args);
    auto result = [&](bool success, const std::string& m) {
        llog("deck result: " + op + " ok=" + std::to_string(success ? 1 : 0) + " " + m);
        std::vector<uint8_t> p(8 + m.size());
        putU32(p.data(), reqId);
        p[4] = success ? 1 : 0;
        p[5] = 0;
        putU16(p.data() + 6, (uint16_t)m.size());
        memcpy(p.data() + 8, m.data(), m.size());
        sendCtrl(8, p.data(), (uint32_t)p.size());
    };
    std::map<std::string, JsonArg> am;
    bool argsOk = parseJsonArgs(args, am);
    auto noArgs = [&]() { return argsOk && am.empty(); };
    auto needStr = [&](const char* k, std::string& v) { return argsOk && am.size() == 1 && argStr(am, k, v); };
    auto needNum = [&](const char* k, double& v) { return argsOk && am.size() == 1 && argNum(am, k, v); };
    auto needTrue = [&](const char* k) { return argsOk && am.size() == 1 && argBool(am, k); };
    if (op == "launch_app") {
        std::string path;
        if (!needStr("path", path)) { msg = "launch_app blocked: invalid args"; }
        else {
            path = expandEnv(path);
            std::string low = path;
            for (auto& ch : low) ch = (char)tolower((unsigned char)ch);
            if (low != "notepad.exe" && low != "calc.exe" && low != "mspaint.exe") msg = "launch_app blocked: app not in whitelist";
            else {
                HINSTANCE r = ShellExecuteA(nullptr, "open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                ok = ((INT_PTR)r > 32);
                msg = ok ? ("launched " + path) : ("launch failed: " + path);
            }
        }
    } else if (op == "open_url") {
        std::string url;
        if (!needStr("url", url)) msg = "open_url blocked: invalid args";
        else if (url != "https://www.youtube.com" && url != "https://open.spotify.com" && url != "https://discord.com/app") msg = "open_url blocked: URL not in whitelist";
        else {
            HINSTANCE r = ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            ok = ((INT_PTR)r > 32);
            msg = ok ? ("opened " + url) : "open_url failed";
        }
    } else if (op == "open_folder") {
        std::string path;
        char prof[MAX_PATH] = {};
        DWORD plen = GetEnvironmentVariableA("USERPROFILE", prof, MAX_PATH);
        if (!needStr("path", path)) msg = "open_folder blocked: invalid args";
        else {
            path = expandEnv(path);
            if (plen == 0 || path.empty() || _stricmp(path.c_str(), prof) != 0) msg = "open_folder blocked: path not in whitelist";
            else {
                HINSTANCE r = ShellExecuteA(nullptr, "open", "explorer.exe", path.c_str(), nullptr, SW_SHOWNORMAL);
                ok = ((INT_PTR)r > 32);
                msg = ok ? ("opened " + path) : "open_folder failed";
            }
        }
    } else if (op == "audio_to_tablet") {
        if (!noArgs()) msg = "audio_to_tablet blocked: invalid args";
        else ok = toggleAudioToTablet(msg);
    } else if (op == "audio_fx") {
        if (!argsOk) msg = "audio_fx blocked: invalid args";
        else if (am.size() == 1) {
            auto ie = am.find("enabled");
            auto ip = am.find("profile");
            if (ie != am.end() && ie->second.type == 3) {
                ok = audioFxSetEnabled(ie->second.b, msg);
            } else if (ip != am.end() && ip->second.type == 2 && ip->second.n >= 0 && ip->second.n < AudioFx::kProfileCount &&
                       std::floor(ip->second.n) == ip->second.n) {
                ok = audioFxSetProfile((int)ip->second.n, msg);
            } else {
                msg = "audio_fx blocked: invalid args";
            }
        } else if (am.size() == 2) {
            auto ie = am.find("effect");
            auto iv = am.find("value");
            if (ie != am.end() && iv != am.end() && ie->second.type == 2 && iv->second.type == 2 &&
                ie->second.n >= 0 && ie->second.n < AudioFx::kEffectCount && std::floor(ie->second.n) == ie->second.n &&
                iv->second.n >= 0 && iv->second.n <= 100 && std::floor(iv->second.n) == iv->second.n) {
                ok = audioFxSetEffect((int)ie->second.n, (int)iv->second.n, msg);
            } else {
                msg = "audio_fx blocked: invalid args";
            }
        } else {
            msg = "audio_fx blocked: invalid args";
        }
    } else if (op == "camera_override") {
        if (!noArgs()) msg = "camera_override blocked: invalid args";
        else ok = toggleCameraOverride(msg);
    } else if (op == "volume") {
        double dv = 0;
        if (!needNum("delta", dv)) { msg = "volume blocked: invalid args"; }
        else {
            int d = (int)dv;
            if (d > 20) d = 20;
            if (d < -20) d = -20;
            ok = audioMasterAdjust(d);
            if (ok) sendAudioLevel(true);
            msg = ok ? ("volume " + std::to_string(d)) : "volume failed (no PC audio output)";
        }
    } else if (op == "set_volume") {
        double lv = 0;
        if (!needNum("level", lv) || lv < 0 || lv > 100) msg = "set_volume blocked: invalid args";
        else {
            ok = audioMasterSetVolume((int)std::lround(lv));
            if (ok) sendAudioLevel(true);
            msg = ok ? ("master volume " + std::to_string((int)std::lround(lv))) : "set_volume failed";
        }
    } else if (op == "set_mute") {
        if (!argsOk || am.size() != 1) msg = "set_mute blocked: invalid args";
        else {
            auto it = am.find("muted");
            if (it == am.end() || it->second.type != 3) msg = "set_mute blocked: invalid args";
            else {
                ok = audioMasterSetMute(it->second.b);
                if (ok) sendAudioLevel(true);
                msg = ok ? (it->second.b ? "master muted" : "master unmuted") : "set_mute failed";
            }
        }
    } else if (op == "set_app_volume" || op == "set_app_mute") {
        bool isVol = op == "set_app_volume";
        if (!argsOk || am.size() != 2) msg = op + " blocked: invalid args";
        else {
            auto ip = am.find("pid");
            auto iv = am.find(isVol ? "level" : "muted");
            bool valid = ip != am.end() && ip->second.type == 2 && ip->second.n >= 1 && ip->second.n <= 2147483647.0 &&
                         std::floor(ip->second.n) == ip->second.n && iv != am.end() &&
                         (isVol ? (iv->second.type == 2 && iv->second.n >= 0 && iv->second.n <= 100)
                                : (iv->second.type == 3));
            if (!valid) msg = op + " blocked: invalid args";
            else {
                int apid = (int)ip->second.n;
                if (isVol) {
                    int lvl = (int)std::lround(iv->second.n);
                    ok = audioSetAppVolume(apid, lvl);
                    msg = ok ? ("app " + std::to_string(apid) + " volume " + std::to_string(lvl)) : "app audio session not found";
                } else {
                    bool m = iv->second.b;
                    ok = audioSetAppMute(apid, m);
                    msg = ok ? ("app " + std::to_string(apid) + (m ? " muted" : " unmuted")) : "app audio session not found";
                }
            }
        }
    } else if (op == "mute_toggle") {
        if (!noArgs()) msg = "mute_toggle blocked: invalid args";
        else {
            int pct = 0; bool muted = false;
            if (!audioMasterGet(pct, muted)) msg = "mute failed (no PC audio output)";
            else {
                ok = audioMasterSetMute(!muted);
                if (ok) sendAudioLevel(true);
                msg = ok ? (muted ? "muted" : "unmuted") : "mute failed";
            }
        }
    } else if (op == "task_manager") {
        if (!noArgs()) msg = "task_manager blocked: invalid args";
        else {
            HINSTANCE r = ShellExecuteA(nullptr, "open", "taskmgr.exe", nullptr, nullptr, SW_SHOWNORMAL);
            ok = ((INT_PTR)r > 32);
            msg = ok ? "task manager opened" : "task_manager failed";
        }
    } else if (op == "screenshot") {
        if (!noArgs()) msg = "screenshot blocked: invalid args";
        else {
            std::string path, err, label;
            ok = saveCursorDisplayScreenshot(path, label, err);
            msg = ok ? ("saved " + label + " screenshot: " + path) : err;
        }
    } else if (op == "screenshot_combined") {
        if (!noArgs()) msg = "screenshot_combined blocked: invalid args";
        else {
            std::string path, err;
            ok = saveCombinedScreenshot(path, err);
            msg = ok ? ("saved combined screenshot: " + path) : err;
        }
    } else if (op == "display_lock") {
        if (!noArgs()) msg = "display_lock blocked: invalid args";
        else ok = lockTabletFromDeck(msg);
    } else if (op == "immersive") {
        if (!noArgs()) msg = "immersive blocked: invalid args";
        else {
            std::lock_guard<std::mutex> lk(g_immersiveMu);
            if (!g_app.connected.load()) {
                msg = "immersive mode failed: tablet disconnected";
            } else if (g_immersive.load()) {
                immersiveRestoreLocked("tablet button");
                ok = true;
                msg = "immersive mode off";
            } else {
                ok = immersiveEnableLocked(msg);
            }
        }
        sendImmersiveState();
    } else if (op == "snipping_tool") {
        if (!noArgs()) msg = "snipping_tool blocked: invalid args";
        else {
            INPUT in[6]{};
            in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = VK_LWIN;
            in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = VK_LSHIFT;
            in[2].type = INPUT_KEYBOARD; in[2].ki.wVk = 'S';
            in[3].type = INPUT_KEYBOARD; in[3].ki.wVk = 'S'; in[3].ki.dwFlags = KEYEVENTF_KEYUP;
            in[4].type = INPUT_KEYBOARD; in[4].ki.wVk = VK_LSHIFT; in[4].ki.dwFlags = KEYEVENTF_KEYUP;
            in[5].type = INPUT_KEYBOARD; in[5].ki.wVk = VK_LWIN; in[5].ki.dwFlags = KEYEVENTF_KEYUP;
            UINT sent = SendInput(6, in, sizeof(INPUT));
            ok = (sent == 6);
            msg = ok ? "snipping tool launched" : "snipping_tool failed";
        }
    } else if (op == "media_control") {
        std::string act;
        if (!needStr("action", act) || (act != "prev" && act != "play_pause" && act != "next")) {
            msg = "media_control blocked: invalid action";
        } else {
            auto s = findSpotifySmtcSession();
            bool handledBySmtc = false;
            if (s) {
                try {
                    if (act == "prev") ok = s.TrySkipPreviousAsync().get();
                    else if (act == "next") ok = s.TrySkipNextAsync().get();
                    else ok = s.TryTogglePlayPauseAsync().get();
                    handledBySmtc = ok;
                } catch (...) {
                    ok = false;
                }
            }
            if (!handledBySmtc) {
                WORD vk = (act == "prev") ? VK_MEDIA_PREV_TRACK : ((act == "next") ? VK_MEDIA_NEXT_TRACK : VK_MEDIA_PLAY_PAUSE);
                INPUT in[2]{};
                in[0].type = INPUT_KEYBOARD; in[0].ki.wVk = vk;
                in[1].type = INPUT_KEYBOARD; in[1].ki.wVk = vk; in[1].ki.dwFlags = KEYEVENTF_KEYUP;
                ok = (SendInput(2, in, sizeof(INPUT)) == 2);
            }
            if (ok) wakeSpotifyWorkers();
            msg = ok ? ("media: " + act) : "media_control failed";
        }
    } else if (op == "media_seek") {
        double posSec = 0;
        if (!needNum("posSec", posSec) || !std::isfinite(posSec) || posSec < 0.0 || posSec > 86400.0) {
            msg = "media_seek blocked: invalid args";
        } else {
            auto s = findSpotifySmtcSession();
            if (!s) {
                ok = false;
                msg = "media_seek failed: no Spotify session";
            } else {
                try {
                    int64_t posTicks = (int64_t)std::llround(posSec * 10000000.0);
                    int64_t secInt = (int64_t)posSec;
                    ok = s.TryChangePlaybackPositionAsync(posTicks).get();
                    if (ok) wakeSpotifyWorkers();
                    msg = ok ? ("seek " + std::to_string(secInt) + "s") : "media_seek failed";
                } catch (...) {
                    ok = false;
                    msg = "media_seek failed";
                }
            }
        }
    } else if (op == "power_profile") {
        std::string p;
        if (!needStr("profile", p) || (p != "high" && p != "saver")) {
            msg = "power_profile blocked: invalid profile";
        } else {
            GUID g = (p == "high") ? GUID_MIN_POWER_SAVINGS : GUID_MAX_POWER_SAVINGS;
            ok = SUCCEEDED(PowerSetActiveScheme(nullptr, &g));
            msg = ok ? ("power profile: " + p) : "power profile failed";
        }
    } else if (op == "sleep" || op == "restart" || op == "shutdown") {
        if (!needTrue("confirm")) {
            ok = false;
            msg = op + " blocked: explicit confirmation required";
        } else if (op == "sleep") {
            setPrivilege(SE_SHUTDOWN_NAME);
            ok = SetSuspendState(FALSE, FALSE, FALSE) != 0;
            msg = ok ? "sleeping" : "sleep failed";
        } else if (op == "restart") {
            setPrivilege(SE_SHUTDOWN_NAME);
            ok = ExitWindowsEx(EWX_REBOOT | EWX_FORCEIFHUNG, 0) != 0;
            msg = ok ? "restarting" : "restart failed";
        } else {
            setPrivilege(SE_SHUTDOWN_NAME);
            ok = ExitWindowsEx(EWX_POWEROFF | EWX_FORCEIFHUNG, 0) != 0;
            msg = ok ? "shutting down" : "shutdown failed";
        }
    } else if (op == "mic_mute") {
        if (!noArgs()) msg = "mic_mute blocked: invalid args"; else msg = "N/A in this build";
    } else if (op == "stream_mode") {
        std::string name;
        if (!needStr("mode", name) || (name != "smooth" && name != "light")) {
            msg = "Invalid stream mode";
        } else {
            const bool light = name == "light";
            ok = saveLightChosen(light);
            if (ok) {
                g_lightChosen.store(light);
                PostMessageW(g_hwnd, WM_APP + 25, 0, 0); // the UI thread owns display switching
            }
            msg = !ok ? "Could not save stream mode"
                      : (!light && !g_app.acOnline.load() ? "Smooth saved. Light stays on until the charger is connected."
                                                         : (light ? "Light mode" : "Smooth mode"));
        }
    } else if (op == "stream_stop") {
        if (!noArgs()) msg = "stream_stop blocked: invalid args";
        else {
            g_wantStreaming.store(false);
            g_app.stopWorker.store(true);
            setStatus("Stream stopped from tablet. Press Launch to resume.");
            ok = true;
            msg = "stream stop requested";
        }
    } else if (op == "stream_start") {
        if (!noArgs()) msg = "stream_start blocked: invalid args";
        else if (!g_app.connected.load()) msg = "PC not connected";
        else if (g_app.mode.load() != 0) msg = "tablet not in display mode";
        else { PostMessageW(g_hwnd, WM_APP + 13, 0, 0); ok = true; msg = "stream start requested"; }
    } else if (op == "asus_profile") {
        if (!noArgs()) msg = "asus_profile blocked: invalid args"; else msg = "N/A (ASUS ACPI not enabled yet)";
    } else {
        msg = "unknown op: " + op;
    }
    result(ok, msg);
}

// ============================================================================ control channel reader
static void controlReaderThread() {

    setCurrentThreadName(L"Control");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_NORMAL);
    std::vector<uint8_t> payload;
    uint8_t hdr[8];
    const SOCKET cs = g_ctrlSock.load();
    while (cs != INVALID_SOCKET && !g_ctrlStop.load()) {
        if (!recvAll(cs, hdr, 8)) { llog("control: recv hdr failed stop=" + std::to_string((int)g_ctrlStop.load())); break; }
        uint16_t type = getU16(hdr);
        uint32_t len = getU32(hdr + 4);
        if (len > 4 * 1024 * 1024) { llog("control: bad len type=" + std::to_string(type) + " len=" + std::to_string(len)); break; }
        payload.resize(len);
        if (len && !recvAll(cs, payload.data(), len)) { llog("control: recv payload failed type=" + std::to_string(type) + " len=" + std::to_string(len)); break; }
        if (type == 101) {
            // answer to our keep-alive ping
        } else if (type == 103 && len >= 40) {
            g_app.devPresented.store(getU32(payload.data() + 4));
            g_app.devDropped.store(getU32(payload.data() + 8));
            g_app.devE2eAvgUs.store(getU32(payload.data() + 24));
            g_app.devFpsX100.store(getU32(payload.data() + 28));
            if (len >= 44) {
                uint32_t rs = getU32(payload.data() + 40);
                g_app.renderedSeq.store(rs == 0xFFFFFFFFu ? -1 : (int64_t)rs);
            }
            if (g_creditWake) SetEvent(g_creditWake);
        } else if (type == 104) {
            g_app.forceIdr.store(true);
            g_app.renderedSeq.store(-1); // device dropped frames / awaits key: reset credit baseline
        } else if (type == 105 && len >= 10) {
            uint8_t state = payload[0];
            int x = (int16_t)getU16(payload.data() + 2);
            int y = (int16_t)getU16(payload.data() + 4);
            int w = (int16_t)getU16(payload.data() + 6);
            int h = (int16_t)getU16(payload.data() + 8);
            bool expanded = state == 2 && w > 0 && h > 0;
            g_app.islandRect[0].store(x);
            g_app.islandRect[1].store(y);
            g_app.islandRect[2].store(x + w);
            g_app.islandRect[3].store(y + h);
            bool wasExpanded = g_app.islandExpanded.exchange(expanded);
            if (expanded && !wasExpanded) releaseInjectedTouch();
            if (expanded != wasExpanded) {
                if (g_spotifySpecEv) SetEvent(g_spotifySpecEv);
                if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv);
            }
            updateIslandHook();
        } else if (type == 106 && len >= 8) {
            uint32_t reqId = getU32(payload.data());
            uint16_t opLen = getU16(payload.data() + 4);
            uint16_t argLen = getU16(payload.data() + 6);
            if ((uint32_t)8 + opLen + argLen <= len) {
                std::string op((const char*)payload.data() + 8, opLen);
                std::string args((const char*)payload.data() + 8 + opLen, argLen);
                // Preserve order with the next MODE_CHANGED packet. This command performs
                // bounded validation and a local registry write, without waiting on the UI thread.
                if (op == "stream_mode") executeDeck(reqId, op, args);
                else std::thread([reqId, op, args]() { executeDeck(reqId, op, args); }).detach();
            }
        } else if (type == 109 && len >= 4) {
            int ow = getU16(payload.data());
            int oh = getU16(payload.data() + 2);
            int rot = len >= 6 ? getU16(payload.data() + 4) : 0;
            bool portrait = (ow > 0 && oh > 0) ? (ow < oh) : (rot == 1 || rot == 3);
            g_tabletPortrait.store(portrait);
            g_orientDirty.store(true);
            llog("tablet orientation: " + std::to_string(ow) + "x" + std::to_string(oh) + " rotation=" + std::to_string(rot) +
                 " -> " + (portrait ? "portrait" : "landscape"));
            PostMessageW(g_hwnd, WM_APP + 23, 0, 0);
        } else if (type == 110 && len >= 1) {
            bool off = payload[0] != 0;
            g_app.tabletScreenOff.store(off);
            if (off && g_app.tabletScreenRect[2].load() <= g_app.tabletScreenRect[0].load()) {
                DisplayTarget td;
                if (resolveTabletDisplay(td) && td.rect.right > td.rect.left && td.rect.bottom > td.rect.top) {
                    g_app.tabletScreenRect[0].store(td.rect.left);
                    g_app.tabletScreenRect[1].store(td.rect.top);
                    g_app.tabletScreenRect[2].store(td.rect.right);
                    g_app.tabletScreenRect[3].store(td.rect.bottom);
                }
            }
            updateIslandHook();
        } else if (type == 4 && len >= 8) {
            // Legacy single-pointer touch packet (action 0=down 1=move 2=up 3=cancel).
            int action = payload[0] & 0xFF;
            int pointerId = len >= 2 ? (payload[1] & 0xFF) : 0;
            int x = (int16_t)getU16(payload.data() + 4);
            int y = (int16_t)getU16(payload.data() + 6);
            if (g_app.streaming.load() && g_app.mode.load() == 0 && !g_app.islandExpanded.load()) {
                TouchFrame f;
                f.event = action == 0 ? 1 : (action == 1 ? 0 : (action == 2 ? 2 : 3));
                f.changedId = (f.event == 0) ? 255 : pointerId;
                if (f.event != 3) {
                    f.count = 1;
                    f.pts[0].id = pointerId;
                    f.pts[0].x = x;
                    f.pts[0].y = y;
                    f.pts[0].pressure = len >= 10 ? (int)getU16(payload.data() + 8) : 512;
                }
                enqueueTouchFrame(std::move(f));
            }
        } else if (type == 120 && len >= 4) {
            // Atomic multi-pointer touch frame: u8 event, u8 changedId, u8 count, u8 reserved,
            // count * { u8 pointerId; u8 reserved; u16 pressure; i16 x; i16 y; u32 reserved }.
            int ev = payload[0] & 0xFF;
            int changed = payload[1] & 0xFF;
            int count = payload[2] & 0xFF;
            if (count <= 10 && (uint32_t)len >= 4u + 12u * (uint32_t)count &&
                g_app.streaming.load() && g_app.mode.load() == 0 && !g_app.islandExpanded.load()) {
                TouchFrame f;
                f.event = ev;
                f.changedId = changed;
                f.count = ev == 3 ? 0 : count;
                for (int i = 0; i < count && i < 10; i++) {
                    uint32_t o = 4u + 12u * (uint32_t)i;
                    f.pts[i].id = payload[o] & 0xFF;
                    f.pts[i].pressure = (int)getU16(payload.data() + o + 2);
                    f.pts[i].x = (int16_t)getU16(payload.data() + o + 4);
                    f.pts[i].y = (int16_t)getU16(payload.data() + o + 6);
                }
                enqueueTouchFrame(std::move(f));
            }
        } else if (type == 107 && len >= 1) {
            int mode = payload[0];
            if (mode != 0 && mode != 2) mode = 0; // only Display (0) and Control Deck (2); Performance removed
            int old = g_app.mode.exchange(mode);
            if (old != mode) {
                releaseInjectedTouch();
                if (mode == 2) {
                    setStatus("Tablet in Control Deck mode (native UI)");
                    sendStreamMode();
                }
                g_wantStreaming.store(g_app.connected.load() && mode == 0);
                PostMessageW(g_hwnd, WM_APP + 12, 0, 0); // UI thread reconciles the video worker state
            }
        }
    }
    llog("control: reader exit (intentional=" + std::to_string((int)g_ctrlStop.load()) + ")");
    g_dropPending.store(!g_ctrlStop.load());
    if (!g_ctrlStop.load()) PostMessageW(g_hwnd, WM_APP + 11, 0, 0); // do not report an intentional disconnect as a drop
}

