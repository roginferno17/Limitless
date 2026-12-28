// Sound to the tablet, volume and the app mixer. Part of limitless.cpp, which includes it once.
// ============================================================================ audio to tablet (WASAPI loopback)
// Streams the current Windows default render endpoint (speakers, headphones, Bluetooth, ...) to the
// tablet speakers over loopback port 44004. While active the PC endpoint is muted so audio comes only
// from the tablet; stopping restores its original mute state (also recovered at startup after a crash).
static std::mutex g_audioFxMu;
static AudioFx::Config g_audioFxCfg = AudioFx::defaultConfig();
static std::atomic<uint32_t> g_audioFxRevision{1};
static const char* kAudioFxEffectNames[AudioFx::kEffectCount] = {"CLARITY", "AMBIENCE", "SURROUND", "DYNAMIC", "BASS"};

static AudioFx::Config audioFxSnapshot() {
    std::lock_guard<std::mutex> lk(g_audioFxMu);
    return g_audioFxCfg;
}

static void audioFxValuesText(const AudioFx::Config& cfg, char* buf, size_t n) {
    snprintf(buf, n, "%d/%d/%d/%d/%d", cfg.values[0], cfg.values[1], cfg.values[2], cfg.values[3], cfg.values[4]);
}

static void audioFxLog(const char* what, const AudioFx::Config& cfg) {
    const AudioFx::Profile& p = AudioFx::kProfiles[cfg.profile];
    char vals[64];
    audioFxValuesText(cfg, vals, sizeof(vals));
    llog(std::string("audio fx: ") + what + " enabled=" + (cfg.enabled ? "1" : "0") + " profile=" + p.name +
         " (" + p.id + ") values=" + vals + (g_audioActive.load() ? " [active tablet audio route]" : ""));
}

static void audioFxSaveLocked(const AudioFx::Config& cfg) {
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Limitless", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    DWORD en = cfg.enabled ? 1 : 0;
    DWORD prof = (DWORD)AudioFx::clampProfile(cfg.profile);
    RegSetValueExW(k, L"audioFxEnabled", 0, REG_DWORD, (const BYTE*)&en, sizeof(en));
    RegSetValueExW(k, L"audioFxProfile", 0, REG_DWORD, (const BYTE*)&prof, sizeof(prof));
    char vals[64];
    snprintf(vals, sizeof(vals), "%d,%d,%d,%d,%d", cfg.values[0], cfg.values[1], cfg.values[2], cfg.values[3], cfg.values[4]);
    wchar_t wvals[96] = {};
    MultiByteToWideChar(CP_UTF8, 0, vals, -1, wvals, 96);
    RegSetValueExW(k, L"audioFxValues", 0, REG_SZ, (const BYTE*)wvals, (DWORD)((wcslen(wvals) + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

static void loadAudioFxSettings() {
    AudioFx::Config cfg = AudioFx::defaultConfig();
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"audioFxEnabled", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS)
        cfg.enabled = v != 0;
    v = 0; sz = sizeof(v); type = 0;
    int prof = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"audioFxProfile", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS)
        prof = AudioFx::clampProfile((int)v);
    AudioFx::applyProfile(cfg, prof);
    wchar_t wbuf[128] = {};
    DWORD wsz = sizeof(wbuf); type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"audioFxValues", RRF_RT_REG_SZ, &type, wbuf, &wsz) == ERROR_SUCCESS) {
        char mb[128] = {};
        WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, mb, sizeof(mb), nullptr, nullptr);
        int a = 0, b = 0, c = 0, d = 0, e = 0;
        if (sscanf(mb, "%d,%d,%d,%d,%d", &a, &b, &c, &d, &e) == 5) {
            int vals[5] = {a, b, c, d, e};
            bool valid = true;
            for (int i = 0; i < 5; i++) if (vals[i] < 0 || vals[i] > 100) valid = false;
            if (valid) for (int i = 0; i < 5; i++) cfg.values[i] = vals[i];
        }
    }
    cfg = AudioFx::sanitizedConfig(cfg);
    {
        std::lock_guard<std::mutex> lk(g_audioFxMu);
        g_audioFxCfg = cfg;
    }
    g_audioFxRevision.fetch_add(1);
    audioFxLog("loaded", cfg);
}

static void sendAudioFxState() {
    if (!g_app.connected.load()) return;
    AudioFx::Config cfg = audioFxSnapshot();
    uint8_t p[8] = {};
    p[0] = cfg.enabled ? 1 : 0;
    p[1] = (uint8_t)AudioFx::clampProfile(cfg.profile);
    for (int i = 0; i < AudioFx::kEffectCount; i++) p[2 + i] = (uint8_t)AudioFx::clampEffectValue(cfg.values[i]);
    p[7] = 0;
    sendCtrl(20, p, 8);
}

static bool audioFxSetEnabled(bool enabled, std::string& msg) {
    AudioFx::Config cfg;
    {
        std::lock_guard<std::mutex> lk(g_audioFxMu);
        g_audioFxCfg.enabled = enabled;
        cfg = g_audioFxCfg;
        audioFxSaveLocked(cfg);
    }
    g_audioFxRevision.fetch_add(1);
    sendAudioFxState();
    audioFxLog("updated", cfg);
    msg = enabled ? "Sound FX ON" : "Sound FX bypass";
    return true;
}

static bool audioFxSetProfile(int profile, std::string& msg) {
    if (profile < 0 || profile >= AudioFx::kProfileCount) return false;
    AudioFx::Config cfg;
    {
        std::lock_guard<std::mutex> lk(g_audioFxMu);
        AudioFx::applyProfile(g_audioFxCfg, profile);
        cfg = g_audioFxCfg;
        audioFxSaveLocked(cfg);
    }
    g_audioFxRevision.fetch_add(1);
    sendAudioFxState();
    audioFxLog("updated", cfg);
    msg = std::string("Sound FX profile ") + AudioFx::kProfiles[cfg.profile].name;
    return true;
}

static bool audioFxSetEffect(int effect, int value, std::string& msg) {
    if (effect < 0 || effect >= AudioFx::kEffectCount || value < 0 || value > 100) return false;
    AudioFx::Config cfg;
    {
        std::lock_guard<std::mutex> lk(g_audioFxMu);
        g_audioFxCfg.values[effect] = value;
        cfg = g_audioFxCfg;
        audioFxSaveLocked(cfg);
    }
    g_audioFxRevision.fetch_add(1);
    sendAudioFxState();
    audioFxLog("updated", cfg);
    char vb[16];
    snprintf(vb, sizeof(vb), "%.1f", value / 10.0);
    msg = std::string("Sound FX ") + kAudioFxEffectNames[effect] + " " + vb;
    return true;
}
static void sendAudioState() {
    if (!g_app.connected.load()) return;
    uint8_t p[4] = {(uint8_t)(g_audioActive.load() ? 1 : 0), 0, 0, 0};
    sendCtrl(12, p, 4);
}

static void audioClearBackup() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Limitless", 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) {
        RegDeleteValueW(k, L"audioMuteBackup");
        RegCloseKey(k);
    }
}

static std::wstring audioReadBackup() {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Limitless", 0, KEY_READ, &k) != ERROR_SUCCESS) return L"";
    wchar_t buf[4096] = {};
    DWORD sz = sizeof(buf);
    DWORD type = 0;
    bool ok = RegQueryValueExW(k, L"audioMuteBackup", nullptr, &type, (LPBYTE)buf, &sz) == ERROR_SUCCESS && type == REG_SZ;
    RegCloseKey(k);
    if (!ok) return L"";
    buf[4095] = 0;
    return buf;
}

static void audioSetMuteById(const std::wstring& id, bool mute) {
    if (id.empty()) return;
    IMMDeviceEnumerator* en = nullptr;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return;
    IMMDevice* dev = nullptr;
    if (SUCCEEDED(en->GetDevice(id.c_str(), &dev)) && dev) {
        IAudioEndpointVolume* vol = nullptr;
        if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol)) && vol) {
            vol->SetMute(mute ? TRUE : FALSE, nullptr);
            vol->Release();
        }
        dev->Release();
    }
    en->Release();
}

// ---------------------------------------------------------------- master volume + per-app mixer
struct ComInitScope {
    bool ok = false;
    ComInitScope() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        ok = SUCCEEDED(hr);
    }
    ~ComInitScope() { if (ok) CoUninitialize(); }
};

static std::string utf8FromWide(const std::wstring& w) {
    if (w.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

static bool audioMasterGet(int& pct, bool& muted) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol)) || !vol) return false;
    float scalar = 0.0f;
    BOOL m = FALSE;
    if (FAILED(vol->GetMasterVolumeLevelScalar(&scalar)) || FAILED(vol->GetMute(&m))) return false;
    scalar = std::clamp(scalar, 0.0f, 1.0f);
    pct = (int)std::lround(scalar * 100.0f);
    muted = m != FALSE;
    return true;
}

static bool audioMasterSetVolume(int pct) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol)) || !vol) return false;
    float scalar = std::clamp(pct, 0, 100) / 100.0f;
    return SUCCEEDED(vol->SetMasterVolumeLevelScalar(scalar, nullptr));
}

static bool audioMasterSetMute(bool muted) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol)) || !vol) return false;
    return SUCCEEDED(vol->SetMute(muted ? TRUE : FALSE, nullptr));
}

static bool audioMasterAdjust(int delta) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&vol)) || !vol) return false;
    float cur = 0.0f;
    if (FAILED(vol->GetMasterVolumeLevelScalar(&cur))) return false;
    float next = std::clamp(cur + delta / 100.0f, 0.0f, 1.0f);
    return SUCCEEDED(vol->SetMasterVolumeLevelScalar(next, nullptr));
}

static void sendAudioLevel(bool force) {
    static std::mutex mu;
    static int lastPct = -1;
    static int lastMuted = -1;
    int pct = 0;
    bool muted = false;
    if (!audioMasterGet(pct, muted)) return;
    {
        std::lock_guard<std::mutex> lk(mu);
        if (!force && pct == lastPct && (int)muted == lastMuted) return;
        lastPct = pct;
        lastMuted = muted ? 1 : 0;
    }
    uint8_t p[4] = {(uint8_t)pct, (uint8_t)(muted ? 1 : 0), 0, 0};
    sendCtrl(17, p, 4);
}

static std::string base64Encode(const uint8_t* data, size_t len) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len) v |= (uint32_t)data[i + 1] << 8;
        if (i + 2 < len) v |= (uint32_t)data[i + 2];
        out.push_back(tbl[(v >> 18) & 63]);
        out.push_back(tbl[(v >> 12) & 63]);
        out.push_back(i + 1 < len ? tbl[(v >> 6) & 63] : '=');
        out.push_back(i + 2 < len ? tbl[v & 63] : '=');
    }
    return out;
}

static std::string encodePngBase64FromBgra(const uint8_t* bgra, int w, int h) {
    ComInitScope com;
    ComPtr<IWICImagingFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) return "";
    ComPtr<IStream> memStream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream)) || !memStream) return "";
    ComPtr<IWICStream> wicStream;
    if (FAILED(fac->CreateStream(&wicStream)) || FAILED(wicStream->InitializeFromIStream(memStream.Get()))) return "";
    ComPtr<IWICBitmapEncoder> enc;
    if (FAILED(fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) || FAILED(enc->Initialize(wicStream.Get(), WICBitmapEncoderNoCache))) return "";
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(enc->CreateNewFrame(&frame, nullptr)) || FAILED(frame->Initialize(nullptr))) return "";
    frame->SetSize((UINT)w, (UINT)h);
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&pf);
    if (FAILED(frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)(w * h * 4), (BYTE*)bgra))) return "";
    if (FAILED(frame->Commit()) || FAILED(enc->Commit())) return "";
    STATSTG st{};
    if (FAILED(memStream->Stat(&st, STATFLAG_NONAME))) return "";
    size_t n = (size_t)st.cbSize.QuadPart;
    if (n == 0) return "";
    HGLOBAL hg = nullptr;
    if (FAILED(GetHGlobalFromStream(memStream.Get(), &hg)) || !hg) return "";
    void* p = GlobalLock(hg);
    if (!p) return "";
    std::string out = base64Encode((const uint8_t*)p, n);
    GlobalUnlock(hg);
    return out;
}

static std::string iconBase64ForExe(const std::wstring& fullPath) {
    static std::mutex cacheMu;
    static std::unordered_map<std::wstring, std::string> cache;
    {
        std::lock_guard<std::mutex> lk(cacheMu);
        auto it = cache.find(fullPath);
        if (it != cache.end()) return it->second;
    }
    std::string out;
    SHFILEINFOW sfi{};
    if (!fullPath.empty() && SHGetFileInfoW(fullPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
        const int S = 32;
        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = S;
        bi.bmiHeader.biHeight = -S;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        HDC screen = GetDC(nullptr);
        HDC mem = CreateCompatibleDC(screen);
        void* bits = nullptr;
        HBITMAP bmp = CreateDIBSection(mem, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bmp && bits) {
            memset(bits, 0, S * S * 4);
            HGDIOBJ old = SelectObject(mem, bmp);
            DrawIconEx(mem, 0, 0, sfi.hIcon, S, S, 0, nullptr, DI_NORMAL);
            GdiFlush();
            SelectObject(mem, old);
            uint8_t* px = (uint8_t*)bits;
            bool anyAlpha = false;
            for (int i = 0; i < S * S; i++) { if (px[i * 4 + 3] != 0) { anyAlpha = true; break; } }
            if (!anyAlpha) {
                for (int i = 0; i < S * S; i++) {
                    px[i * 4 + 3] = (px[i * 4] | px[i * 4 + 1] | px[i * 4 + 2]) ? 255 : 0;
                }
            }
            out = encodePngBase64FromBgra(px, S, S);
            DeleteObject(bmp);
        }
        DeleteDC(mem);
        ReleaseDC(nullptr, screen);
        DestroyIcon(sfi.hIcon);
    }
    {
        std::lock_guard<std::mutex> lk(cacheMu);
        cache[fullPath] = out;
    }
    return out;
}

static std::string exeFriendlyName(const std::wstring& fullPath, const std::wstring& baseLower) {
    static std::mutex cacheMu;
    static std::unordered_map<std::wstring, std::string> cache;
    {
        std::lock_guard<std::mutex> lk(cacheMu);
        auto it = cache.find(fullPath);
        if (it != cache.end()) return it->second;
    }
    std::wstring desc;
    DWORD dummy = 0;
    DWORD sz = GetFileVersionInfoSizeW(fullPath.c_str(), &dummy);
    if (sz > 0) {
        std::vector<uint8_t> buf(sz);
        if (GetFileVersionInfoW(fullPath.c_str(), 0, sz, buf.data())) {
            struct LangCp { WORD lang; WORD cp; };
            LangCp* trans = nullptr;
            UINT tlen = 0;
            if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", (LPVOID*)&trans, &tlen) && trans && tlen >= sizeof(LangCp)) {
                for (UINT i = 0; i < tlen / sizeof(LangCp) && desc.empty(); i++) {
                    wchar_t key[96];
                    swprintf(key, 96, L"\\StringFileInfo\\%04x%04x\\FileDescription", trans[i].lang, trans[i].cp);
                    LPVOID val = nullptr;
                    UINT vlen = 0;
                    if (VerQueryValueW(buf.data(), key, &val, &vlen) && val && vlen > 0) desc.assign((const wchar_t*)val);
                }
            }
            if (desc.empty()) {
                LPVOID val = nullptr;
                UINT vlen = 0;
                if (VerQueryValueW(buf.data(), L"\\StringFileInfo\\040904b0\\FileDescription", &val, &vlen) && val && vlen > 0) desc.assign((const wchar_t*)val);
            }
        }
    }
    while (!desc.empty() && (desc.back() == L' ' || desc.back() == L'\t')) desc.pop_back();
    if (desc.empty()) {
        desc = baseLower;
        if (desc.size() > 4 && desc.compare(desc.size() - 4, 4, L".exe") == 0) desc.resize(desc.size() - 4);
        if (!desc.empty()) desc[0] = (wchar_t)towupper(desc[0]);
    }
    std::string out = utf8FromWide(desc);
    {
        std::lock_guard<std::mutex> lk(cacheMu);
        if (cache.size() > 96) cache.clear();
        cache[fullPath] = out;
    }
    return out;
}

struct MixerSessionInfo {
    int pid = 0;
    std::string app;
    std::string name;
    int vol = 100;
    bool muted = false;
    bool active = false;
    std::string icon;
};

static bool processInfoForPid(DWORD pid, std::string& appLower, std::wstring& fullPathW) {
    if (!pid) return false;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return false;
    wchar_t buf[MAX_PATH] = {};
    DWORD n = MAX_PATH;
    bool ok = QueryFullProcessImageNameW(h, 0, buf, &n) != 0;
    CloseHandle(h);
    if (!ok || n == 0) return false;
    fullPathW.assign(buf, n);
    std::wstring base = fullPathW;
    size_t pos = base.find_last_of(L"\\/");
    if (pos != std::wstring::npos) base = base.substr(pos + 1);
    for (auto& c : base) c = (wchar_t)towlower(c);
    appLower = utf8FromWide(base);
    return !appLower.empty();
}

static std::vector<MixerSessionInfo> enumerateAudioMixer() {
    std::vector<MixerSessionInfo> out;
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return out;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return out;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) return out;
    ComPtr<IAudioSessionEnumerator> sessEnum;
    if (FAILED(mgr->GetSessionEnumerator(&sessEnum)) || !sessEnum) return out;
    int count = 0;
    if (FAILED(sessEnum->GetCount(&count)) || count <= 0) return out;
    std::map<int, MixerSessionInfo> byPid;
    DWORD selfPid = GetCurrentProcessId();
    for (int i = 0; i < count; i++) {
        ComPtr<IAudioSessionControl> ctl;
        if (FAILED(sessEnum->GetSession(i, &ctl)) || !ctl) continue;
        AudioSessionState st = AudioSessionStateExpired;
        if (FAILED(ctl->GetState(&st)) || st == AudioSessionStateExpired) continue;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(ctl.As(&ctl2)) || !ctl2) continue;
        bool isSys = (ctl2->IsSystemSoundsSession() == S_OK);
        DWORD pid = 0;
        if (!isSys) {
            if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0 || pid == selfPid) continue;
        }
        ComPtr<ISimpleAudioVolume> vol;
        if (FAILED(ctl.As(&vol)) || !vol) continue;
        float f = 1.0f;
        BOOL m = FALSE;
        if (FAILED(vol->GetMasterVolume(&f))) continue;
        vol->GetMute(&m);
        MixerSessionInfo info;
        if (isSys) {
            info.pid = 0;
            info.app = "system_sounds";
            info.name = "System Sounds";
        } else {
            std::string appLower;
            std::wstring fullPathW;
            if (!processInfoForPid(pid, appLower, fullPathW)) continue;
            info.pid = (int)pid;
            info.app = appLower;
            std::wstring baseLowW(appLower.begin(), appLower.end());
            info.name = exeFriendlyName(fullPathW, baseLowW);
            info.icon = iconBase64ForExe(fullPathW);
        }
        info.vol = (int)std::lround(std::clamp(f, 0.0f, 1.0f) * 100.0f);
        info.muted = m != FALSE;
        info.active = st == AudioSessionStateActive;
        auto it = byPid.find(info.pid);
        if (it == byPid.end()) {
            byPid.emplace(info.pid, info);
        } else if (info.active && !it->second.active) {
            // Prefer the active session for that process (icon already cached).
            if (info.icon.empty()) info.icon = it->second.icon;
            it->second = info;
        }
    }
    out.reserve(byPid.size());
    for (auto& kv : byPid) out.push_back(kv.second);
    std::sort(out.begin(), out.end(), [](const MixerSessionInfo& a, const MixerSessionInfo& b) {
        if (a.active != b.active) return a.active > b.active;
        return a.pid < b.pid;
    });
    if (out.size() > 12) out.resize(12);
    return out;
}

static bool audioSetAppVolume(int pid, int level) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) return false;
    ComPtr<IAudioSessionEnumerator> sessEnum;
    if (FAILED(mgr->GetSessionEnumerator(&sessEnum)) || !sessEnum) return false;
    int count = 0;
    if (FAILED(sessEnum->GetCount(&count))) return false;
    bool found = false;
    float scalar = std::clamp(level, 0, 100) / 100.0f;
    for (int i = 0; i < count; i++) {
        ComPtr<IAudioSessionControl> ctl;
        if (FAILED(sessEnum->GetSession(i, &ctl)) || !ctl) continue;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(ctl.As(&ctl2)) || !ctl2) continue;
        if (pid == 0) {
            if (ctl2->IsSystemSoundsSession() != S_OK) continue;
        } else {
            DWORD spid = 0;
            if (FAILED(ctl2->GetProcessId(&spid)) || spid != (DWORD)pid) continue;
        }
        AudioSessionState st = AudioSessionStateExpired;
        if (FAILED(ctl->GetState(&st)) || st == AudioSessionStateExpired) continue;
        ComPtr<ISimpleAudioVolume> vol;
        if (FAILED(ctl.As(&vol)) || !vol) continue;
        if (SUCCEEDED(vol->SetMasterVolume(scalar, nullptr))) found = true;
    }
    return found;
}

static bool audioSetAppMute(int pid, bool muted) {
    ComInitScope com;
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return false;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return false;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) return false;
    ComPtr<IAudioSessionEnumerator> sessEnum;
    if (FAILED(mgr->GetSessionEnumerator(&sessEnum)) || !sessEnum) return false;
    int count = 0;
    if (FAILED(sessEnum->GetCount(&count))) return false;
    bool found = false;
    for (int i = 0; i < count; i++) {
        ComPtr<IAudioSessionControl> ctl;
        if (FAILED(sessEnum->GetSession(i, &ctl)) || !ctl) continue;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(ctl.As(&ctl2)) || !ctl2) continue;
        if (pid == 0) {
            if (ctl2->IsSystemSoundsSession() != S_OK) continue;
        } else {
            DWORD spid = 0;
            if (FAILED(ctl2->GetProcessId(&spid)) || spid != (DWORD)pid) continue;
        }
        AudioSessionState st = AudioSessionStateExpired;
        if (FAILED(ctl->GetState(&st)) || st == AudioSessionStateExpired) continue;
        ComPtr<ISimpleAudioVolume> vol;
        if (FAILED(ctl.As(&vol)) || !vol) continue;
        if (SUCCEEDED(vol->SetMute(muted ? TRUE : FALSE, nullptr))) found = true;
    }
    return found;
}

// If a previous host process was force-killed while redirecting audio, undo our endpoint mute(s).
// Backup value is a semicolon-separated list of `<endpointId>|0|1` entries (single-entry old format
// remains compatible).
static void restoreStaleAudioMuteOnStartup() {
    std::wstring val = audioReadBackup();
    if (val.empty()) return;
    int restored = 0;
    size_t start = 0;
    while (start <= val.size()) {
        size_t sep = val.find(L';', start);
        std::wstring item = (sep == std::wstring::npos) ? val.substr(start) : val.substr(start, sep - start);
        if (!item.empty()) {
            size_t pos = item.rfind(L'|');
            if (pos != std::wstring::npos) {
                std::wstring id = item.substr(0, pos);
                bool wasMuted = item.substr(pos + 1) == L"1";
                audioSetMuteById(id, wasMuted);
                restored++;
            }
        }
        if (sep == std::wstring::npos) break;
        start = sep + 1;
    }
    if (restored > 0) llog("audio: recovered " + std::to_string(restored) + " stale PC output mute state(s) on startup");
    audioClearBackup();
}

struct AudioExtraMute {
    std::wstring id;
    bool originalMuted = false;
};

struct AudioCap {
    IMMDevice* dev = nullptr;
    IAudioClient* client = nullptr;
    IAudioCaptureClient* capture = nullptr;
    IAudioEndpointVolume* vol = nullptr;
    WAVEFORMATEX* mix = nullptr;
    SOCKET sock = INVALID_SOCKET;
    std::wstring deviceId;
    std::vector<AudioExtraMute> extraMutes; // additional Bluetooth render endpoints muted while active
    bool isFloat = false;
    bool mutedByUs = false;
    bool originalMuted = false;
    std::unique_ptr<AudioFx::Engine> fx;
    uint32_t fxRev = 0;

    void close() {
        if (client) client->Stop();
        bool restoredAny = false;
        if (mutedByUs && vol) {
            vol->SetMute(originalMuted ? TRUE : FALSE, nullptr);
            mutedByUs = false;
            restoredAny = true;
        }
        for (auto& e : extraMutes) {
            audioSetMuteById(e.id, e.originalMuted);
            restoredAny = true;
        }
        extraMutes.clear();
        if (restoredAny) audioClearBackup();
        if (mix) { CoTaskMemFree(mix); mix = nullptr; }
        if (capture) { capture->Release(); capture = nullptr; }
        if (vol) { vol->Release(); vol = nullptr; }
        if (client) { client->Release(); client = nullptr; }
        if (dev) { dev->Release(); dev = nullptr; }
        if (sock != INVALID_SOCKET) { shutdown(sock, SD_BOTH); closesocket(sock); sock = INVALID_SOCKET; }
        deviceId.clear();
        isFloat = false;
        mutedByUs = false;
        originalMuted = false;
        fx.reset();
        fxRev = 0;
    }
};

static void audioWriteBackupAll(const AudioCap& cap) {
    std::wstring val;
    if (cap.mutedByUs && !cap.deviceId.empty()) {
        val = cap.deviceId + (cap.originalMuted ? L"|1" : L"|0");
    }
    for (auto& e : cap.extraMutes) {
        if (e.id.empty()) continue;
        if (!val.empty()) val += L";";
        val += e.id + (e.originalMuted ? L"|1" : L"|0");
    }
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Limitless", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &k, nullptr) != ERROR_SUCCESS) return;
    if (val.empty()) RegDeleteValueW(k, L"audioMuteBackup");
    else RegSetValueExW(k, L"audioMuteBackup", 0, REG_SZ, (const BYTE*)val.c_str(), (DWORD)((val.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(k);
}

static std::wstring audioDeviceFriendlyName(IMMDevice* dev) {
    if (!dev) return L"";
    ComPtr<IPropertyStore> ps;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps)) || !ps) return L"";
    PROPVARIANT pv;
    PropVariantInit(&pv);
    std::wstring name;
    if (SUCCEEDED(ps->GetValue(PKEY_Device_FriendlyName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) name = pv.pwszVal;
    PropVariantClear(&pv);
    return name;
}

// Bluetooth A2DP/LE/HFP audio endpoints all use BTHENUM/BTHHFENUM/BTHLEENUM enumerators.
static bool audioIsBluetoothEndpoint(IMMDevice* dev) {
    if (!dev) return false;
    ComPtr<IPropertyStore> ps;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, &ps)) || !ps) return false;
    PROPVARIANT pv;
    PropVariantInit(&pv);
    bool bt = false;
    if (SUCCEEDED(ps->GetValue(PKEY_Device_EnumeratorName, &pv)) && pv.vt == VT_LPWSTR && pv.pwszVal) {
        std::wstring en = pv.pwszVal;
        for (auto& ch : en) ch = (wchar_t)towlower(ch);
        bt = en.rfind(L"bth", 0) == 0;
    }
    PropVariantClear(&pv);
    return bt;
}

// Mute every other active Bluetooth render endpoint while the route is active so Bluetooth
// headphones/speakers cannot keep playing or steal output from the tablet. New Bluetooth devices
// connected during the route are picked up by the 500 ms poll; original mute states are restored
// when the route ends / endpoint disconnects / host exits / crash recovery on next start.
static void audioSyncBluetoothMutes(IMMDeviceEnumerator* en, AudioCap& cap) {
    if (!en) return;
    IMMDeviceCollection* coll = nullptr;
    if (FAILED(en->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, &coll)) || !coll) return;
    std::unordered_set<std::wstring> activeBt;
    UINT count = 0;
    coll->GetCount(&count);
    for (UINT i = 0; i < count; i++) {
        IMMDevice* d = nullptr;
        if (FAILED(coll->Item(i, &d)) || !d) continue;
        LPWSTR idStr = nullptr;
        std::wstring id;
        if (SUCCEEDED(d->GetId(&idStr)) && idStr) { id = idStr; CoTaskMemFree(idStr); }
        if (id.empty() || id == cap.deviceId || !audioIsBluetoothEndpoint(d)) {
            d->Release();
            continue;
        }
        activeBt.insert(id);
        bool existing = false;
        for (auto& e : cap.extraMutes) {
            if (e.id == id) { existing = true; break; }
        }
        if (existing) {
            audioSetMuteById(id, true);
            d->Release();
            continue;
        }
        IAudioEndpointVolume* bvol = nullptr;
        if (SUCCEEDED(d->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&bvol)) && bvol) {
            BOOL wasMuted = FALSE;
            if (SUCCEEDED(bvol->GetMute(&wasMuted)) && SUCCEEDED(bvol->SetMute(TRUE, nullptr))) {
                AudioExtraMute em;
                em.id = id;
                em.originalMuted = wasMuted != FALSE;
                cap.extraMutes.push_back(em);
                std::wstring fname = audioDeviceFriendlyName(d);
                if (fname.empty()) fname = L"Bluetooth audio";
                llog("audio: muting Bluetooth render endpoint '" + wideToUtf8Small(fname.c_str()) + "' (" +
                     wideToUtf8Small(id.c_str()) + ")" + (em.originalMuted ? " [was muted]" : ""));
                audioWriteBackupAll(cap);
            }
            bvol->Release();
        }
        d->Release();
    }
    coll->Release();
    // A Bluetooth endpoint that disappeared while active: restore/forget it so a reconnect is
    // treated as a fresh endpoint and muted cleanly again.
    bool removed = false;
    for (auto it = cap.extraMutes.begin(); it != cap.extraMutes.end();) {
        if (!activeBt.count(it->id)) {
            audioSetMuteById(it->id, it->originalMuted);
            it = cap.extraMutes.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (removed) audioWriteBackupAll(cap);
}

static bool audioParseFormat(const WAVEFORMATEX* wf, bool& isFloat, std::string& err) {
    if (!wf || wf->nChannels == 0 || wf->nSamplesPerSec < 8000 || wf->nSamplesPerSec > 192000) {
        err = "unsupported mix format";
        return false;
    }
    isFloat = false;
    WORD tag = wf->wFormatTag;
    if (tag == WAVE_FORMAT_IEEE_FLOAT) isFloat = true;
    else if (tag == WAVE_FORMAT_PCM) isFloat = false;
    else if (tag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        const auto* ex = (const WAVEFORMATEXTENSIBLE*)wf;
        if (IsEqualGUID(ex->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT)) isFloat = true;
        else if (IsEqualGUID(ex->SubFormat, KSDATAFORMAT_SUBTYPE_PCM)) isFloat = false;
        else { err = "unsupported mix subformat"; return false; }
    } else {
        err = "unsupported mix format tag";
        return false;
    }
    int bits = wf->wBitsPerSample;
    if ((isFloat && bits != 32) || (!isFloat && bits != 16 && bits != 24 && bits != 32)) {
        err = "unsupported mix bit depth";
        return false;
    }
    return true;
}

// FTM-aggregated (agile) completion handler: ActivateAudioInterfaceAsync rejects a plain COM
// handler with E_ILLEGAL_METHOD_CALL (0x8000000E) when it cannot marshal the callback.
class AudioActivateHandler final
    : public Microsoft::WRL::RuntimeClass<
          Microsoft::WRL::RuntimeClassFlags<Microsoft::WRL::ClassicCom>,
          Microsoft::WRL::FtmBase, IActivateAudioInterfaceCompletionHandler> {
public:
    HANDLE done = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HRESULT hrResult = E_FAIL;
    IUnknown* result = nullptr; // owned reference returned through GetActivateResult

    ~AudioActivateHandler() {
        if (done) CloseHandle(done);
        if (result) result->Release();
    }
    HRESULT STDMETHODCALLTYPE ActivateCompleted(IActivateAudioInterfaceAsyncOperation* op) override {
        HRESULT hrActivate = E_FAIL;
        IUnknown* unk = nullptr;
        HRESULT hrCall = op ? op->GetActivateResult(&hrActivate, &unk) : E_FAIL;
        if (FAILED(hrCall)) {
            hrResult = hrCall;
            if (unk) { unk->Release(); unk = nullptr; }
        } else if (FAILED(hrActivate)) {
            hrResult = hrActivate;
            if (unk) { unk->Release(); unk = nullptr; }
        } else if (!unk) {
            hrResult = E_UNEXPECTED;
        } else {
            hrResult = S_OK;
        }
        result = unk;
        if (done) SetEvent(done);
        return S_OK;
    }
};

// System-wide loopback upstream of the render endpoint mute via Windows 11 / Win10 20348+
// process loopback: EXCLUDE only this host process tree, capturing every other app/system
// stream regardless of output device (fixes Bluetooth endpoints whose loopback goes silent when
// the endpoint is muted).
static bool audioOpenProcessLoopback(AudioCap& cap, std::string& err) {
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = GetCurrentProcessId();
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = (BYTE*)&params;

    auto handler = Microsoft::WRL::Make<AudioActivateHandler>();
    if (!handler || !handler->done) {
        err = "process loopback event create failed";
        return false;
    }
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                             &pv, handler.Get(), &op);
    if (FAILED(hr)) {
        err = "process loopback activation failed (" + std::to_string((int)hr) + ")";
        return false;
    }
    DWORD wait = WaitForSingleObject(handler->done, 4000);
    if (wait != WAIT_OBJECT_0) {
        err = "process loopback activation timeout";
        return false;
    }
    HRESULT ar = handler->hrResult;
    ComPtr<IUnknown> unk;
    unk.Attach(handler->result);
    handler->result = nullptr;
    if (FAILED(ar) || !unk) {
        err = "process loopback activate failed (0x" + std::to_string((unsigned)ar) + ")";
        return false;
    }
    ComPtr<IAudioClient> client;
    if (FAILED(unk.As(&client)) || !client) {
        err = "process loopback IAudioClient unavailable";
        return false;
    }
    cap.mix = (WAVEFORMATEX*)CoTaskMemAlloc(sizeof(WAVEFORMATEX));
    if (!cap.mix) {
        err = "process loopback format alloc failed";
        return false;
    }
    ZeroMemory(cap.mix, sizeof(WAVEFORMATEX));
    cap.mix->wFormatTag = WAVE_FORMAT_PCM;
    cap.mix->nChannels = 2;
    cap.mix->nSamplesPerSec = 48000;
    cap.mix->wBitsPerSample = 16;
    cap.mix->nBlockAlign = 4;
    cap.mix->nAvgBytesPerSec = 48000 * 4;
    cap.mix->cbSize = 0;
    cap.isFloat = false;
    // The process-loopback virtual device does not implement GetMixFormat; pick our own format
    // and let AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM convert from the engine mix format.
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                            300000, 0, cap.mix, nullptr);
    if (FAILED(hr)) {
        err = "process loopback init failed (" + std::to_string((int)hr) + ")";
        cap.client = nullptr;
        CoTaskMemFree(cap.mix);
        cap.mix = nullptr;
        return false;
    }
    ComPtr<IAudioCaptureClient> capture;
    hr = client->GetService(IID_PPV_ARGS(&capture));
    if (FAILED(hr) || !capture) {
        err = "process loopback capture service failed (" + std::to_string((int)hr) + ")";
        CoTaskMemFree(cap.mix);
        cap.mix = nullptr;
        return false;
    }
    cap.client = client.Detach();
    cap.capture = capture.Detach();
    return true;
}

static bool audioOpenEndpoint(IMMDeviceEnumerator* en, AudioCap& cap, std::string& err) {
    IMMDevice* dev = nullptr;
    HRESULT hr = en->GetDefaultAudioEndpoint(eRender, eConsole, &dev);
    if (FAILED(hr) || !dev) { err = "no PC audio output device"; return false; }
    cap.dev = dev;
    LPWSTR idStr = nullptr;
    if (SUCCEEDED(dev->GetId(&idStr)) && idStr) {
        cap.deviceId = idStr;
        CoTaskMemFree(idStr);
    }
    hr = dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, (void**)&cap.vol);
    if (FAILED(hr) || !cap.vol) { err = "endpoint volume failed"; return false; }
    BOOL wasMuted = FALSE;
    if (FAILED(cap.vol->GetMute(&wasMuted))) { err = "endpoint mute query failed"; return false; }
    cap.originalMuted = wasMuted != FALSE;

    bool processLoop = audioOpenProcessLoopback(cap, err);
    if (!processLoop) {
        llog("audio: process loopback unavailable (" + err + "); falling back to endpoint loopback");
        err.clear();
        ComPtr<IAudioClient> client;
        hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, (void**)&client);
        if (FAILED(hr) || !client) { err = "WASAPI client failed"; return false; }
        WAVEFORMATEX* mix = nullptr;
        hr = client->GetMixFormat(&mix);
        if (FAILED(hr) || !mix) { err = "WASAPI mix format failed"; return false; }
        cap.mix = mix;
        if (!audioParseFormat(cap.mix, cap.isFloat, err)) return false;
        hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 300000, 0, cap.mix, nullptr);
        if (FAILED(hr)) { err = "WASAPI loopback init failed (" + std::to_string((int)hr) + ")"; return false; }
        ComPtr<IAudioCaptureClient> capture;
        hr = client->GetService(IID_PPV_ARGS(&capture));
        if (FAILED(hr) || !capture) { err = "WASAPI capture service failed"; return false; }
        cap.client = client.Detach();
        cap.capture = capture.Detach();
    }
    cap.fx = std::make_unique<AudioFx::Engine>(cap.mix->nSamplesPerSec);
    {
        AudioFx::Config fxc = audioFxSnapshot();
        cap.fx->setConfig(fxc);
        cap.fxRev = g_audioFxRevision.load();
        audioFxLog("route start", fxc);
    }
    // Mute only after the loopback capture client is initialized; process loopback taps the
    // streams upstream of this endpoint mute, so Bluetooth/wired output stays silent on the PC
    // while the tablet receives audio.
    if (FAILED(cap.vol->SetMute(TRUE, nullptr))) { err = "PC output mute failed"; return false; }
    cap.mutedByUs = true;
    audioWriteBackupAll(cap);
    audioSyncBluetoothMutes(en, cap);
    if (FAILED(cap.client->Start())) { err = "loopback start failed"; return false; }
    uint8_t cfg[16] = {};
    putU32(cfg + 0, 0x4C445541u); // "AUDL"
    putU32(cfg + 4, cap.mix->nSamplesPerSec);
    putU16(cfg + 8, 2);
    putU16(cfg + 10, 16);
    if (!sendAll(cap.sock, cfg, sizeof(cfg))) { err = "tablet audio config write failed"; return false; }
    llog("audio: PC output -> tablet: " + wideToUtf8Small(cap.deviceId.c_str()) + " " + std::to_string(cap.mix->nSamplesPerSec) + "Hz/" +
         std::to_string(cap.mix->nChannels) + "ch/" + std::to_string(cap.mix->wBitsPerSample) + (cap.isFloat ? "f" : "i") +
         (processLoop ? " [process loopback]" : " [endpoint loopback]") +
         " -> tablet stereo PCM16; PC endpoint muted" +
         (cap.extraMutes.empty() ? std::string() : "; Bluetooth endpoints muted=" + std::to_string(cap.extraMutes.size())));
    return true;
}

static bool audioGetDefaultId(IMMDeviceEnumerator* en, std::wstring& id) {
    if (!en) return false;
    IMMDevice* d = nullptr;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &d)) || !d) return false;
    LPWSTR s = nullptr;
    bool ok = false;
    if (SUCCEEDED(d->GetId(&s)) && s) { id = s; CoTaskMemFree(s); ok = true; }
    d->Release();
    return ok;
}

static bool audioSendPcm(AudioCap& cap, const BYTE* data, UINT32 frames, DWORD flags) {
    static thread_local std::vector<uint8_t> out;
    static thread_local std::vector<float> fl, fr;
    out.resize((size_t)frames * 4);
    fl.resize(frames);
    fr.resize(frames);
    const int ch = cap.mix->nChannels;
    const int bits = cap.mix->wBitsPerSample;
    const bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
    for (UINT32 i = 0; i < frames; i++) {
        float l = 0.0f, r = 0.0f;
        if (!silent) {
            if (cap.isFloat) {
                const float* p = (const float*)(data + (size_t)i * ch * 4);
                l = p[0];
                r = ch > 1 ? p[1] : l;
            } else if (bits == 16) {
                const int16_t* p = (const int16_t*)(data + (size_t)i * ch * 2);
                l = p[0] / 32768.0f;
                r = ch > 1 ? p[1] / 32768.0f : l;
            } else if (bits == 24) {
                const uint8_t* p = data + (size_t)i * ch * 3;
                auto s24 = [](const uint8_t* q) -> float {
                    int32_t v = (int32_t)(q[0] | (q[1] << 8) | (q[2] << 16));
                    if (v & 0x800000) v |= ~0xFFFFFF;
                    return v / 8388608.0f;
                };
                l = s24(p);
                r = ch > 1 ? s24(p + 3) : l;
            } else {
                const int32_t* p = (const int32_t*)(data + (size_t)i * ch * 4);
                l = p[0] / 2147483648.0f;
                r = ch > 1 ? p[1] / 2147483648.0f : l;
            }
        }
        fl[i] = l;
        fr[i] = r;
    }
    if (cap.fx) {
        const uint32_t rev = g_audioFxRevision.load();
        if (cap.fxRev != rev) {
            cap.fx->setConfig(audioFxSnapshot());
            cap.fxRev = rev;
        }
        cap.fx->process(fl.data(), fr.data(), (int)frames);
    }
    uint8_t* o = out.data();
    auto clampSample = [](float v) -> int16_t {
        if (v > 1.0f) v = 1.0f;
        if (v < -1.0f) v = -1.0f;
        return (int16_t)lrintf(v * 32767.0f);
    };
    for (UINT32 i = 0; i < frames; i++) {
        int16_t lv = clampSample(fl[i]);
        int16_t rv = clampSample(fr[i]);
        o[0] = (uint8_t)(lv & 0xFF);
        o[1] = (uint8_t)((lv >> 8) & 0xFF);
        o[2] = (uint8_t)(rv & 0xFF);
        o[3] = (uint8_t)((rv >> 8) & 0xFF);
        o += 4;
    }
    return sendAll(cap.sock, out.data(), out.size());
}
static void audioSetInit(bool ok, const std::string& err) {
    {
        std::lock_guard<std::mutex> lk(g_audioCvMu);
        g_audioInitOk.store(ok);
        g_audioInitErr = err;
    }
    g_audioInitDone.store(true);
    g_audioCv.notify_all();
}

static void audioThreadProc() {

    setCurrentThreadName(L"Audio");    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    IMMDeviceEnumerator* en = nullptr;
    AudioCap cap;
    std::string err;
    bool ok = false;
    HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en));
    if (FAILED(hr) || !en) {
        err = "WASAPI enumerator failed";
    } else {
        cap.sock = connectChannel(kPortAudio, 4, g_app.token.load(), 25);
        if (cap.sock == INVALID_SOCKET) err = "tablet audio channel failed";
        else if (audioOpenEndpoint(en, cap, err)) ok = true;
    }
    audioSetInit(ok, err);
    if (!ok) {
        cap.close();
        if (en) en->Release();
        CoUninitialize();
        llog("audio: start failed: " + err);
        return;
    }
    uint64_t lastCheck = nowUs();
    while (!g_audioStop.load()) {
        if (nowUs() - lastCheck >= 500000ULL) {
            lastCheck = nowUs();
            std::wstring curId;
            if (audioGetDefaultId(en, curId) && curId != cap.deviceId) {
                llog("audio: PC default output changed; switching tablet capture/mute");
                cap.close();
                if (g_audioStop.load()) break;
                cap.sock = connectChannel(kPortAudio, 4, g_app.token.load(), 25);
                if (cap.sock == INVALID_SOCKET) { err = "tablet audio reconnect failed"; ok = false; break; }
                if (!audioOpenEndpoint(en, cap, err)) { ok = false; break; }
                continue;
            }
            audioSyncBluetoothMutes(en, cap);
        }
        UINT32 packet = 0;
        hr = cap.capture->GetNextPacketSize(&packet);
        if (FAILED(hr)) { err = "loopback read failed"; ok = false; break; }
        bool got = false;
        while (packet > 0 && !g_audioStop.load()) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            hr = cap.capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (FAILED(hr)) { err = "loopback get buffer failed"; ok = false; break; }
            if (frames > 0) {
                got = true;
                if (!audioSendPcm(cap, data, frames, flags)) { err = "tablet audio send failed"; ok = false; }
            }
            cap.capture->ReleaseBuffer(frames);
            if (!ok) break;
            hr = cap.capture->GetNextPacketSize(&packet);
            if (FAILED(hr)) { err = "loopback read failed"; ok = false; break; }
        }
        if (!ok) break;
        if (!got) Sleep(4);
    }
    cap.close();
    if (en) en->Release();
    CoUninitialize();
    if (g_audioStop.load()) {
        llog("audio: tablet audio route stopped; PC output restored");
    } else {
        llog("audio: tablet audio route ended (" + err + "); PC output restored");
        g_audioActive.store(false);
        sendAudioState();
    }
}

static bool startAudioToTablet(std::string& err) {
    std::lock_guard<std::mutex> lk(g_audioToggleMu);
    if (g_audioActive.load()) return true;
    if (g_audioThread.joinable()) g_audioThread.join();
    g_audioStop.store(false);
    g_audioInitDone.store(false);
    g_audioInitOk.store(false);
    {
        std::lock_guard<std::mutex> cvlk(g_audioCvMu);
        g_audioInitErr.clear();
    }
    g_audioThread = std::thread(audioThreadProc);
    {
        std::unique_lock<std::mutex> cvlk(g_audioCvMu);
        if (!g_audioCv.wait_for(cvlk, std::chrono::seconds(6), []() { return g_audioInitDone.load(); })) {
            err = "audio init timeout";
            cvlk.unlock();
            g_audioStop.store(true);
            if (g_audioThread.joinable()) g_audioThread.join();
            return false;
        }
        if (!g_audioInitOk.load()) {
            err = g_audioInitErr.empty() ? std::string("audio init failed") : g_audioInitErr;
            cvlk.unlock();
            if (g_audioThread.joinable()) g_audioThread.join();
            return false;
        }
    }
    g_audioActive.store(true);
    sendAudioState();
    return true;
}

static void stopAudioToTablet(const char* why) {
    std::lock_guard<std::mutex> lk(g_audioToggleMu);
    if (!g_audioThread.joinable()) {
        if (g_audioActive.exchange(false)) sendAudioState();
        return;
    }
    g_audioStop.store(true);
    if (g_audioThread.joinable()) g_audioThread.join();
    bool was = g_audioActive.exchange(false);
    sendAudioState();
    if (was) llog(std::string("audio: tablet audio disabled (") + why + "); previous PC output restored");
}

static bool toggleAudioToTablet(std::string& msg) {
    std::lock_guard<std::mutex> apiLk(g_audioApiMu);
    if (g_audioActive.load()) {
        stopAudioToTablet("tablet toggle");
        msg = "PC audio restored to previous output";
        return true;
    }
    std::string err;
    if (!startAudioToTablet(err)) {
        msg = "audio to tablet failed: " + err;
        return false;
    }
    msg = "PC audio -> tablet speakers (tap again to restore)";
    return true;
}


