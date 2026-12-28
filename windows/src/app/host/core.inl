// Shared state, logging and sockets. Part of limitless.cpp, which includes it once.
// ============================================================================ globals
static const char* kSerial = "dd5697a0";
static const int kPortVideo = 44001, kPortControl = 44002, kPortTelemetry = 44003, kPortAudio = 44004, kPortCamera = 44005;
static HWND g_hwnd = nullptr;
static HINSTANCE g_inst = nullptr;
// System tray state
static bool g_exiting = false;
static bool g_trayAdded = false;
static NOTIFYICONDATAW g_nid{};
static UINT g_msgTaskbarCreated = 0;
static const UINT WM_TRAYICON = WM_APP + 30;
static const UINT kTrayIconId = 1;
static std::mutex g_dispMu;
static std::mutex g_dispChangeMu; // serializes ChangeDisplaySettingsEx calls (UI power sync vs capture re-init)
static std::mutex g_adbMu;
static std::string g_vddDisplay; // GDI device name of the extended/VDD output (e.g. \\.\DISPLAY9)
static std::atomic<uint64_t> g_launchBeginUs{0};
static std::atomic<bool> g_launchTiming{false}; // true between doLaunch() start and its startVideoStream() call
static const GUID kGuidAcdcPowerSource = {0x5d3e9a59, 0xe9d5, 0x4b00, {0xa6, 0xbd, 0xff, 0x34, 0xff, 0x51, 0x65, 0x48}};
static HPOWERNOTIFY g_acNotify = nullptr;

struct AppState {
    std::atomic<bool> running{true};
    std::atomic<bool> connected{false};
    std::atomic<bool> streaming{false};
    std::atomic<int> mode{0};
    std::atomic<int> bitrateMbps{40}; // VDD extended desktop (1920x1200@120): 40 Mbps CBR keeps tablet decode within budget
    std::atomic<int> effectiveBitrateMbps{40}; // adaptive target <= preset when the tablet decoder is under pressure
    std::atomic<int> resolutionMode{0}; // Persisted index into kResolutionPresets.
    std::atomic<int> targetFps{120};
    std::atomic<bool> acOnline{true};
    std::atomic<uint32_t> token{0};
    std::atomic<bool> stopWorker{false};
    std::atomic<bool> launchBusy{false};
    std::atomic<bool> suspendWasActive{false};
    std::mutex statusMu;
    std::string error;
    // host stream stats
    std::atomic<uint32_t> captureFpsX100{0}, sendFpsX100{0};
    std::atomic<uint32_t> mbpsX100{0};
    std::atomic<uint32_t> inFlight{0};
    // device (from VStats)
    std::atomic<uint32_t> devPresented{0}, devDropped{0};
    std::atomic<uint32_t> devE2eAvgUs{0}, devFpsX100{0};
    std::atomic<bool> forceIdr{false};
    std::atomic<int64_t> renderedSeq{-1}; // last frame seq released to SurfaceFlinger (VStats v1.1)
    // island
    std::atomic<bool> islandExpanded{false};
    std::atomic<int> islandRect[4]; // left, top, right, bottom in stream coords
    std::atomic<bool> tabletScreenOff{false};
    std::atomic<LONG> tabletScreenRect[4]; // left, top, right, bottom in virtual screen coords
    std::string adbPath;
} g_app;
static const int kTabletAppVersionCode = 30; // bundled APK versionCode (auto-install/update on launch)
static std::atomic<bool> g_autoLaunchDesired{false}; // auto-connect/relaunch until user explicitly stops
static std::atomic<uint64_t> g_lastAutoLaunchAttemptMs{0};
static std::atomic<bool> g_dropPending{false}; // the current session ended by itself and was not cleaned up yet
static std::atomic<int> g_autoLaunchTries{0}; // attempts since the last connection or since plugging in
static ULONGLONG g_usbCheckDueMs = 0; // UI thread: next look for the tablet on USB (0 = now)
static int g_tabletUsbSeen = -1;      // UI thread: -1 not checked yet, 0 absent, 1 plugged in
static std::atomic<bool> g_lastLaunchFailed{false};

// control socket (for writes from any thread)
static std::mutex g_ctrlWriteMu;
static std::atomic<SOCKET> g_ctrlSock{INVALID_SOCKET};
static std::atomic<SOCKET> g_videoSock{INVALID_SOCKET};
static std::atomic<bool> g_ctrlStop{false};
static std::atomic<bool> g_telStop{false};
static std::atomic<bool> g_wantStreaming{false}; // desired stream state (connected && Display mode && not stopped/failed)
static std::thread g_ctrlThread, g_telThread, g_streamThread, g_spotifyThread;
static HANDLE g_spotifyWakeEv = nullptr;
static HANDLE g_spotifySpecEv = nullptr;
static std::atomic<bool> g_spotifyPlayingForSpec{false};
static inline void wakeSpotifyWorkers() {
    if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv);
    if (g_spotifySpecEv) SetEvent(g_spotifySpecEv);
}
// tablet-audio redirect state (WASAPI loopback + mute current PC output endpoint)
static std::atomic<bool> g_audioActive{false};
static std::mutex g_audioApiMu; // serializes toggle RPC calls
static std::mutex g_audioToggleMu;
static std::thread g_audioThread;
static std::atomic<bool> g_audioStop{false};
static std::atomic<bool> g_audioInitDone{false};
static std::atomic<bool> g_audioInitOk{false};
static std::string g_audioInitErr;
static std::mutex g_audioCvMu;
static std::condition_variable g_audioCv;
// immersive mode (hide secondary monitor taskbar on the Tablet display)
static std::atomic<bool> g_immersive{false};
static std::mutex g_immersiveMu;
static std::vector<HWND> g_immersiveTaskbars;
static std::vector<BOOL> g_immersiveTaskbarWasVisible;
static RECT g_immersiveMonitorRect{};
static RECT g_immersiveOrigWork{};
static bool g_immersiveHasOrigWork = false;
static void sendImmersiveState();
static void immersiveEnforce(const char* why);
static void sendAudioLevel(bool force);

// tablet camera override (tablet JPEG stream -> NV12 shared memory -> Windows virtual camera; laptop webcam disabled)
static std::atomic<bool> g_camActive{false};
static std::atomic<bool> g_camBusy{false};
static std::atomic<bool> g_camStop{false};
static std::atomic<bool> g_camReaderExit{false};
static std::atomic<bool> g_camFirstFrame{false};
static std::atomic<uint32_t> g_camFrames{0};
static std::mutex g_camApiMu;
static std::thread g_camThread;
static SOCKET g_camSock = INVALID_SOCKET;
static HANDLE g_camMap = nullptr;
static uint8_t* g_camView = nullptr;
static std::string g_camDisabledBackup;
static ComPtr<IMFVirtualCamera> g_vcam;
void convertBgraToNv12(const uint8_t* bgra, int srcPitch, int sw, int sh, uint8_t* nv12, int dw, int dh, int activeH, int barTop);

// capture geometry (written by worker, read by control/telemetry/hook)
struct Geometry {
    std::atomic<int> capW{1920}, capH{1080}, activeH{1080}, barTop{60};
    std::atomic<int> capL{0}, capT{0}, capR{1920}, capB{1080};
    std::atomic<int> streamW{1920}, streamH{1200};
} g_geo;
static std::atomic<bool> g_tabletPortrait{false};
static std::atomic<bool> g_orientDirty{false};

static uint64_t nowUs() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return (uint64_t)duration_cast<microseconds>(steady_clock::now() - start).count();
}

static uint64_t nowNs() {
    using namespace std::chrono;
    static const auto start = steady_clock::now();
    return (uint64_t)duration_cast<nanoseconds>(steady_clock::now() - start).count();
}

static bool g_statsLogEnabled = false;

static void setStatus(const std::string&, const std::string& err = "") {
    if (err.empty() && g_app.error.empty()) return;
    std::lock_guard<std::mutex> lk(g_app.statusMu);
    g_app.error = err;
}

static void trimLaunchLogOnStartup() {
    char p[MAX_PATH];
    GetTempPathA(MAX_PATH, p);
    strcat(p, "limitless_launch.log");
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExA(p, GetFileExInfoStandard, &fad) && fad.nFileSizeLow > 262144) {
        FILE* f = fopen(p, "w");
        if (f) fclose(f);
    }
}

static void llog(const std::string& s) {
    char p[MAX_PATH];
    GetTempPathA(MAX_PATH, p);
    strcat(p, "limitless_launch.log");
    FILE* f = fopen(p, "a");
    if (f) { fprintf(f, "[%llu] %s\n", (unsigned long long)GetTickCount64(), s.c_str()); fclose(f); }
}


// Friendly thread names for Task Manager / ETW profiling (no functional effect).
static void setCurrentThreadName(const wchar_t* name) {
    using Fn = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    static Fn fn = []() -> Fn {
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        return k ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(k, "SetThreadDescription"))) : nullptr;
    }();
    if (!fn) return;
    HANDLE h = OpenThread(0x0400 /* THREAD_SET_LIMITED_INFORMATION */, FALSE, GetCurrentThreadId());
    if (h) {
        fn(h, name);
        CloseHandle(h);
    }
}

// ============================================================================ socket helpers
static bool sendAll(SOCKET s, const void* data, size_t len) {
    const char* p = (const char*)data;
    while (len > 0) {
        int n = send(s, p, (int)(len > (1 << 20) ? (1 << 20) : len), 0);
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}
static bool recvAll(SOCKET s, void* data, size_t len) {
    char* p = (char*)data;
    while (len > 0) {
        int n = recv(s, p, (int)len, 0);
        if (n <= 0) return false;
        p += n;
        len -= (size_t)n;
    }
    return true;
}
static void putU16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }
static void putU32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
static void putU64(uint8_t* p, uint64_t v) { memcpy(p, &v, 8); }
static uint16_t getU16(const uint8_t* p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t getU32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t getU64(const uint8_t* p) { uint64_t v; memcpy(&v, p, 8); return v; }

static SOCKET connectChannel(int port, uint8_t channel, uint32_t token, int maxAttempts) {
    for (int attempt = 0; attempt < maxAttempts; attempt++) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(s, (sockaddr*)&a, sizeof(a)) == 0) {
            int one = 1;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
            // bounded handshake: a stalled peer must never freeze the UI thread
            DWORD rto = 1500;
            setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rto, sizeof(rto));
            uint8_t hs[28] = {};
            putU32(hs, 0x4C544D4Cu);
            putU16(hs + 4, 1);
            hs[6] = channel;
            putU32(hs + 8, token);
            memcpy(hs + 12, "0.4.18", 7);
            uint8_t ack[12] = {};
            if (sendAll(s, hs, 28) && recvAll(s, ack, 12) && getU32(ack) == 0x414B544Cu && ack[6] == 0) {
                DWORD rto0 = 0;
                setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&rto0, sizeof(rto0));
                // bounded sends: a wedged tablet must not block the worker or UI/hook threads forever
                DWORD sto = (channel == 1) ? 2500 : ((channel == 2) ? 400 : 1000);
                setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&sto, sizeof(sto));
                return s;
            }
            closesocket(s);
        } else {
            closesocket(s);
        }
        Sleep(60);
    }
    return INVALID_SOCKET;
}

static void sendCtrl(uint16_t type, const void* payload, uint32_t len) {
    SOCKET s = g_ctrlSock.load();
    if (s == INVALID_SOCKET) return;
    uint8_t stackBuf[160];
    std::vector<uint8_t> heapBuf;
    uint8_t* pkt = stackBuf;
    size_t total = 8 + (size_t)len;
    if (total > sizeof(stackBuf)) {
        heapBuf.resize(total);
        pkt = heapBuf.data();
    }
    putU16(pkt, type);
    putU16(pkt + 2, 0);
    putU32(pkt + 4, len);
    if (len) memcpy(pkt + 8, payload, len);
    std::lock_guard<std::mutex> lk(g_ctrlWriteMu);
    sendAll(s, pkt, total);
}


static std::atomic<SOCKET> g_telSock{INVALID_SOCKET};
static std::mutex g_telWriteMu;
static void sendTelemetry(const std::string& json) {
    SOCKET s = g_telSock.load();
    if (s == INVALID_SOCKET) return;
    std::vector<uint8_t> pkt(8 + json.size());
    putU16(pkt.data(), 1);
    putU16(pkt.data() + 2, 0);
    putU32(pkt.data() + 4, (uint32_t)json.size());
    memcpy(pkt.data() + 8, json.data(), json.size());
    std::lock_guard<std::mutex> lk(g_telWriteMu);
    sendAll(s, pkt.data(), pkt.size());
}

