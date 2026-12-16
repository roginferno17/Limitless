// Limitless --- Windows host application (v0.2 MVP: native launcher UI, ADB guard/launch,
// DXGI Desktop Duplication capture (primary display mirrored into 1920x1200@120 with letterbox),
// CPU BGRA->NV12 conversion, NVENC HEVC ultra-low-latency encode, Limitless v1 transport,
// control channel (touch->mouse, cursor sync, Island click interception, Control Deck RPCs),
// telemetry channel (stream stats, foreground app, audio mixer, display lock) and native Direct2D UI.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <knownfolders.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <sddl.h>
#include <powrprof.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <codecapi.h>
#include <strmif.h>
#include <mfvirtualcamera.h>
#include <mferror.h>
#include <initguid.h>
#include <wincodec.h>
#include <winver.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "vcam/cam_shared.h"
#include "audio_fx.h"

#include <ffnvcodec/nvEncodeAPI.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <condition_variable>
#include <deque>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uuid.lib")

using Microsoft::WRL::ComPtr;


// ============================================================================ globals
static const char* kSerial = "dd5697a0";
static const int kPortVideo = 44001, kPortControl = 44002, kPortTelemetry = 44003, kPortAudio = 44004, kPortCamera = 44005;
static const int kStreamFps = 120;
static HWND g_hwnd = nullptr;
static HINSTANCE g_inst = nullptr;
// System tray state
static bool g_exiting = false;
static bool g_minimizedToTray = false;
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
    std::atomic<int> syncMode{0}; // Adaptive Power Sync: 0=auto (AC 120 / battery 60), 1=always 120, 2=always 60
    std::atomic<int> resolutionMode{0}; // 0 = 1920x1200 balanced, 1 = 2560x1600 tablet max (native panel)
    std::atomic<int> targetFps{120};
    std::atomic<bool> acOnline{true};
    std::atomic<uint32_t> presetNonce{0}; // bumped on every preset click so re-clicking the active preset re-applies it
    std::atomic<uint32_t> token{0};
    std::atomic<bool> stopWorker{false};
    std::atomic<bool> workerRunning{false};
    std::atomic<bool> launchBusy{false};
    std::atomic<bool> suspendWasActive{false};
    std::mutex statusMu;
    std::string status = "Starting...";
    std::string error;
    // host stream stats
    std::atomic<uint32_t> captureFpsX100{0}, encodeFpsX100{0}, sendFpsX100{0};
    std::atomic<uint32_t> mbpsX100{0};
    std::atomic<uint32_t> inFlight{0};
    // device (from VStats)
    std::atomic<uint32_t> devDecoded{0}, devPresented{0}, devDropped{0}, devQueue{0};
    std::atomic<uint32_t> devDecodeAvgUs{0}, devE2eAvgUs{0}, devFpsX100{0};
    std::atomic<int64_t> clockOffsetUs{0};
    std::atomic<uint32_t> idrRequests{0};
    std::atomic<bool> forceIdr{false};
    std::atomic<int64_t> renderedSeq{-1}; // last frame seq released to SurfaceFlinger (VStats v1.1)
    std::atomic<uint32_t> creditSkips{0};
    // island
    std::atomic<bool> islandExpanded{false};
    std::atomic<int> islandRect[4]; // left, top, right, bottom in stream coords
    std::string adbPath;
} g_app;
static const int kTabletAppVersionCode = 23; // bundled APK versionCode (auto-install/update on launch)
static std::atomic<bool> g_autoLaunchDesired{false}; // auto-connect/relaunch until user explicitly stops
static std::atomic<uint64_t> g_lastAutoLaunchAttemptMs{0};
static std::atomic<bool> g_lastLaunchFailed{false};

// control socket (for writes from any thread)
static std::mutex g_ctrlWriteMu;
static std::atomic<SOCKET> g_ctrlSock{INVALID_SOCKET};
static std::atomic<SOCKET> g_videoSock{INVALID_SOCKET};
static std::atomic<bool> g_ctrlStop{false};
static std::atomic<bool> g_telStop{false};
static std::atomic<bool> g_wantStreaming{false}; // desired stream state (connected && Display mode && not stopped/failed)
static std::thread g_ctrlThread, g_telThread, g_streamThread;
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

static void setStatus(const std::string& s, const std::string& err = "") {
    std::lock_guard<std::mutex> lk(g_app.statusMu);
    g_app.status = s;
    g_app.error = err;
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
            memcpy(hs + 12, "0.4.11", 7);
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

// ============================================================================ Adaptive Power Sync
static bool queryAcOnline() {
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return true;
    return sps.ACLineStatus != 0; // 1 = AC, 0 = DC/battery, 255 = unknown
}

static int loadSyncMode() {
    DWORD v = 0, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"syncMode", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS) {
        if (v <= 2) return (int)v;
    }
    return 0;
}

static void saveSyncMode(int m) {
    DWORD v = (DWORD)m;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"syncMode", REG_DWORD, &v, sizeof(v));
}

// Stream / VDD resolution presets. The Xiaomi Pad 5 panel is natively 1600x2560 (2560x1600 landscape)
// at 120/60 Hz; both presets are 16:10 so the tablet fills its panel with no letterbox.
struct ResolutionPreset {
    int w;
    int h;
    const wchar_t* label;
    const char* name;
};
static const ResolutionPreset kResolutionPresets[2] = {
    {1920, 1200, L"1920x1200", "1920x1200"},
    {2560, 1600, L"2560x1600 MAX", "2560x1600"},
};
static int clampResolutionMode(int m) { return m == 1 ? 1 : 0; }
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

// ============================================================================ USB2 Auto Lite mode (battery / no dGPU -> 1080p60 simple stream)
// When enabled, the extended display switches to a minimal 1920x1080@60 profile (H.264, 10 Mbps,
// designed for the USB 2.0 link) whenever the laptop is on battery or the active capture adapter is
// not the discrete GPU. The normal resolution / FPS / NVENC HEVC pipeline returns on AC + dGPU.
static constexpr int kLiteWidth = 1920;
static constexpr int kLiteHeight = 1080;
static constexpr int kLiteFps = 60;
static constexpr int kLiteBitrateMbps = 10;
static std::atomic<int> g_autoLiteEnabled{1}; // persisted HKCU\Software\Limitless\autoLiteMode (default ON)
static std::atomic<int> g_liteActive{0};      // 1 while the 1080p60 simple mode is active
static std::atomic<int> g_liteReason{0};      // bit0 = battery/AC lost, bit1 = not on dGPU
static std::atomic<bool> g_dgpuActive{false}; // true when the capture/VDD output is on a discrete GPU
static std::atomic<int> g_liteEncoderKind{0}; // 0 none, 1 Intel QSV H264 (hardware), 2 Software H264 fallback
static std::atomic<bool> g_liteForceSoftware{false}; // test override LIMITLESS_LITE_SOFTWARE=1
static int g_liteTestMask = 0;                // test-only override LIMITLESS_FORCE_LITE (1 battery, 2 no-dGPU, 3 both)
static std::mutex g_gpuInfoMu;
static std::string g_captureGpuName;
static std::atomic<bool> g_gpuProbeLogged{false};
static bool g_inDisplayTransition = false;

static int loadAutoLiteMode() {
    DWORD v = 1, sz = sizeof(v), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"autoLiteMode", RRF_RT_REG_DWORD, &type, &v, &sz) == ERROR_SUCCESS) {
        return v != 0 ? 1 : 0;
    }
    return 1; // default ON
}
static void saveAutoLiteMode(int enabled) {
    DWORD v = enabled ? 1 : 0;
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"autoLiteMode", REG_DWORD, &v, sizeof(v));
}

static void sendIslandConfig() {
    uint8_t ic[16] = {};
    putU16(ic + 0, 500);  // zone center permille
    putU16(ic + 2, 340);  // zone width permille
    putU16(ic + 4, 64);   // zone height px
    putU16(ic + 6, 250);  // hover ms
    putU16(ic + 8, 400);  // dismiss ms
    putU16(ic + 10, 220); // anim ms
    // bytes 12..15 reserved (zero)
    sendCtrl(6, ic, 16);
}
static std::string liteReasonText(int mask) {
    int m = mask & 3;
    if (m == 3) return "BATTERY + NO dGPU";
    if (m == 1) return "BATTERY";
    if (m == 2) return "NO dGPU";
    return "";
}
static int liteReasonMask() {
    int mask = 0;
    if (!g_app.acOnline.load()) mask |= 1;
    if (!g_dgpuActive.load()) mask |= 2;
    if (g_liteTestMask) mask = g_liteTestMask & 3;
    return mask;
}
static bool liteModeWanted(int* reasonOut = nullptr) {
    int mask = liteReasonMask();
    if (reasonOut) *reasonOut = mask;
    return g_autoLiteEnabled.load() != 0 && mask != 0;
}

static void detectVddDisplay();
static bool vddModeMatches(int baseW, int baseH, int hz, bool portrait);
static void syncGeometryFromVdd();
static void applyDisplayTransition(bool wantPortrait, const std::string& why);

static bool isDiscreteGpuVendor(UINT vendorId, const std::string& name) {
    if (vendorId == 0x10DE || vendorId == 0x1002) return true; // NVIDIA / AMD
    if (vendorId == 0x8086 && name.find("Arc") != std::string::npos) return true; // Intel discrete Arc
    return false;
}

// Probes the adapter that owns the display Limitless captures (VDD output preferred, else the
// primary/secondary output, matching Capture::init). "On dGPU" = that output lives on a discrete
// adapter. Called at startup, on display/power events and periodically (~3 s).
static void probeCaptureGpuState(const char* why) {
    std::string vddName;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        vddName = g_vddDisplay;
    }
    if (vddName.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        vddName = g_vddDisplay;
    }
    std::string chosenName = "no display output";
    bool discrete = false;
    UINT vendor = 0;
    ComPtr<IDXGIFactory1> factory;
    if (SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        struct GCand { std::string devName, adapterName; UINT vendor = 0; bool primary = false, vdd = false; };
        std::vector<GCand> cands;
        for (UINT ai = 0;; ai++) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(ai, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 ad{};
            adapter->GetDesc1(&ad);
            if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            if (ad.VendorId == 0x1414) continue; // Microsoft Basic Render Driver
            char an[128] = {};
            WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, an, sizeof(an), nullptr, nullptr);
            for (UINT oi = 0;; oi++) {
                ComPtr<IDXGIOutput> output;
                if (adapter->EnumOutputs(oi, &output) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC od{};
                if (FAILED(output->GetDesc(&od)) || !od.AttachedToDesktop) continue;
                GCand c;
                char dn[64] = {};
                WideCharToMultiByte(CP_UTF8, 0, od.DeviceName, -1, dn, sizeof(dn), nullptr, nullptr);
                c.devName = dn;
                c.adapterName = an;
                c.vendor = ad.VendorId;
                MONITORINFOEXW mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(od.Monitor, &mi)) c.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                DISPLAY_DEVICEW dd{};
                dd.cb = sizeof(dd);
                std::string friendly;
                if (EnumDisplayDevicesW(od.DeviceName, 0, &dd, 0)) {
                    char fn[128] = {};
                    WideCharToMultiByte(CP_UTF8, 0, dd.DeviceString, -1, fn, sizeof(fn), nullptr, nullptr);
                    friendly = fn;
                }
                c.vdd = (!vddName.empty() && c.devName == vddName) || friendly.find("Virtual Display") != std::string::npos;
                cands.push_back(c);
            }
        }
        int pick = -1;
        for (int k = 0; k < (int)cands.size(); k++) if (cands[k].vdd && !cands[k].primary) { pick = k; break; }
        if (pick < 0) for (int k = 0; k < (int)cands.size(); k++) if (!cands[k].primary) { pick = k; break; }
        if (pick < 0) for (int k = 0; k < (int)cands.size(); k++) if (cands[k].primary) { pick = k; break; }
        if (pick >= 0) {
            chosenName = cands[pick].adapterName;
            vendor = cands[pick].vendor;
            discrete = isDiscreteGpuVendor(vendor, chosenName);
        }
    } else {
        chosenName = "DXGI unavailable";
    }
    bool prevDgpu = g_dgpuActive.exchange(discrete);
    bool changed = (prevDgpu != discrete);
    {
        std::lock_guard<std::mutex> lk(g_gpuInfoMu);
        if (g_captureGpuName != chosenName) changed = true;
        g_captureGpuName = chosenName;
    }
    bool first = !g_gpuProbeLogged.exchange(true);
    if (changed || first) {
        llog("gpu (" + std::string(why) + "): capture adapter " + chosenName + " vendor=0x" + [&]() {
            char vb[16]; snprintf(vb, sizeof(vb), "%04X", vendor); return std::string(vb);
        }() + (discrete ? " (on dGPU)" : " (not on dGPU)"));
    }
}

static void detectVddDisplay() {
    for (DWORD i = 0;; i++) {
        DISPLAY_DEVICEA dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesA(nullptr, i, &dd, 0)) break;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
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
    putU16(p + 4, (uint16_t)g_app.targetFps.load());
    putU16(p + 6, 0);
    putU32(p + 8, 0);
    sendCtrl(10, p, 12);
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

static bool vddSetRefresh(int hz) {
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::string dev;
    vddCurrentDevName(dev);
    if (dev.empty()) return false;
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    if ((int)cur.dmDisplayFrequency == hz) return true; // already there
    int baseW = std::max((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    int baseH = std::min((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    bool found = false;
    for (int i = 0;; i++) {
        DEVMODEA d{};
        d.dmSize = sizeof(d);
        if (!EnumDisplaySettingsA(dev.c_str(), i, &d)) break;
        int dw = std::max((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        int dh = std::min((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        if (dw == baseW && dh == baseH && (int)d.dmDisplayFrequency == hz && d.dmBitsPerPel == cur.dmBitsPerPel) {
            found = true;
            break;
        }
    }
    if (!found) {
        llog("power: VDD " + std::to_string(hz) + "Hz mode not found on " + dev + " for " +
             std::to_string(baseW) + "x" + std::to_string(baseH));
        return false;
    }
    DEVMODEA target = cur;
    target.dmDisplayFrequency = (DWORD)hz;
    target.dmFields = cur.dmFields | DM_DISPLAYFREQUENCY;
    LONG rc = ChangeDisplaySettingsExA(dev.c_str(), &target, nullptr, CDS_UPDATEREGISTRY, nullptr);
    llog("power: VDD " + dev + " " + std::to_string(cur.dmPelsWidth) + "x" + std::to_string(cur.dmPelsHeight) + " -> " + std::to_string(hz) + "Hz rc=" + std::to_string((int)rc));
    return rc == DISP_CHANGE_SUCCESSFUL;
}

static void applyPowerSync(const std::string& why, bool force) {
    int mode = g_app.syncMode.load();
    bool ac = g_app.acOnline.load();
    int baseFps = mode == 1 ? 120 : (mode == 2 ? 60 : (ac ? 120 : 60));
    int reason = 0;
    bool wantLite = liteModeWanted(&reason);
    bool wasLite = g_liteActive.load() != 0;
    int oldReason = g_liteReason.load();
    g_liteReason.store(reason);
    g_liteActive.store(wantLite ? 1 : 0);
    int tgt = wantLite ? kLiteFps : baseFps;
    int old = g_app.targetFps.exchange(tgt);
    bool liteChanged = (wantLite != wasLite);
    bool reasonChanged = (reason != oldReason);
    llog("power sync (" + why + "): mode=" + std::to_string(mode) + " ac=" + std::to_string((int)ac) +
         " dgpu=" + std::to_string((int)g_dgpuActive.load()) + " autoLite=" + std::to_string(g_autoLiteEnabled.load()) +
         (wantLite ? (" lite=ON(" + liteReasonText(reason) + ")") : " lite=OFF") +
         " targetFps=" + std::to_string(tgt) + (old != tgt ? " (was " + std::to_string(old) + ")" : ""));
    if (liteChanged || (wantLite && reasonChanged)) {
        if (wantLite) {
            llog("lite mode: ON (" + liteReasonText(reason) + ")" + (g_liteTestMask ? " [TEST OVERRIDE]" : "") +
                 " -> 1920x1080@60 only, H.264 10 Mbps over USB2");
            setStatus("USB2 Lite mode active: 1920x1080 @ 60 FPS (" + liteReasonText(reason) + ")");
        } else {
            llog("lite mode: OFF -> normal display policy");
        }
        applyDisplayTransition(g_tabletPortrait.load(), "auto lite");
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
        std::string dev;
        { std::lock_guard<std::mutex> lk(g_dispMu); dev = g_vddDisplay; }
        bool vddOk = dev.empty() ? true : vddSetRefresh(tgt); // no VDD: capturing the primary display, nothing to switch
        {
            std::lock_guard<std::mutex> lk(g_app.statusMu);
            if (!vddOk) {
                llog("power: VDD refresh switch to " + std::to_string(tgt) + " Hz FAILED");
                g_app.error = "VDD refresh switch to " + std::to_string(tgt) + " Hz failed";
            } else if (g_app.error.rfind("VDD refresh", 0) == 0) {
                g_app.error.clear();
            }
        }
        if (g_app.connected.load()) sendDisplayInfo();
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

// ============================================================================ Display lock
// Keeps the cursor on one display until the global unlock hotkey (default Ctrl+Alt+L, combo configurable
// via HKCU\Software\Limitless\displayLockKey) is pressed. ClipCursor does the confinement; the cursor
// sender thread re-asserts it and clamps the pointer if Windows/another app releases the clip.
struct DisplayTarget {
    std::string device;
    std::string label; // Laptop / Tablet / Display
    RECT rect{};
    int kind = 3; // 1 = laptop/primary, 2 = tablet/VDD, 3 = other display
};

struct DisplayLockState {
    bool active = false;
    RECT rect{};
    int kind = 0;
    std::string device;
    std::string label;
    POINT lastCursor{};       // last known cursor position inside the locked display
    bool hasLastCursor = false;
};
static std::mutex g_dlMu;
static DisplayLockState g_dl;
static void releaseInjectedTouch();

static constexpr int kDisplayLockHotkeyId = 0x4C44;          // configurable: display lock toggle / unlock
static constexpr int kDisplayLockLaptopHotkeyId = 0x4C45;    // configurable: lock Laptop / primary
static constexpr int kDisplayLockTabletHotkeyId = 0x4C46;    // configurable: lock Tablet / VDD
static constexpr int kDisplayLockChordHotkeyId = 0x4C48;     // custom hotkey when Lock-under-cursor is not the [ + ] chord
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

// All configurable global keybinds (editable in host Settings, persisted under HKCU\Software\Limitless).
static constexpr int KB_DISPLAY_LOCK = 0;
static constexpr int KB_LOCK_LAPTOP = 1;
static constexpr int KB_LOCK_TABLET = 2;
static constexpr int KB_LOCK_CURSOR = 3;
static constexpr int KB_COUNT = 4;
struct KeybindDef {
    int id;
    const char* regName;
    const char* title;
    const char* desc;
    const char* def;
};
static const KeybindDef kKeybindDefs[KB_COUNT] = {
    {kDisplayLockHotkeyId, "displayLockKey", "DISPLAY LOCK TOGGLE", "Toggle display lock on the display under the cursor (also unlocks)", "Ctrl+Alt+L"},
    {kDisplayLockLaptopHotkeyId, "lockLaptopKey", "LOCK LAPTOP DISPLAY", "Clip the cursor to the Laptop / primary display", "Ctrl+["},
    {kDisplayLockTabletHotkeyId, "lockTabletKey", "LOCK TABLET DISPLAY", "Clip the cursor to the Tablet / VDD display", "Ctrl+]"},
    {kDisplayLockChordHotkeyId, "lockCursorKey", "LOCK DISPLAY UNDER CURSOR", "Default [ + ] bracket chord; click to record any other shortcut", "[ + ]"},
};
static std::mutex g_kbMu;
static std::string g_kbLabel[KB_COUNT] = {"Ctrl+Alt+L", "Ctrl+[", "Ctrl+]", "[ + ]"};
static std::string g_kbSpec[KB_COUNT] = {"Ctrl+Alt+L", "Ctrl+[", "Ctrl+]", "[ + ]"};
static std::atomic<bool> g_kbOk[KB_COUNT]{};
static std::atomic<bool> g_kbChordMode{true};

static std::string trimAscii(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

static bool isChordSpec(const std::string& s) {
    return s == "[ + ]";
}

static bool isFunctionKeyVk(UINT vk) {
    return vk >= VK_F1 && vk <= VK_F24;
}

static bool isModifierVk(UINT vk) {
    switch (vk) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_LWIN: case VK_RWIN:
            return true;
        default:
            return false;
    }
}

static bool parseHotkeySpec(const std::string& in, UINT& mods, UINT& vk, std::string& norm) {
    mods = 0; vk = 0; norm.clear();
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= in.size()) {
        size_t plus = in.find('+', start);
        std::string tok = trimAscii(in.substr(start, plus == std::string::npos ? std::string::npos : plus - start));
        if (!tok.empty()) parts.push_back(tok);
        if (plus == std::string::npos) break;
        start = plus + 1;
    }
    if (parts.empty()) return false;
    auto up = [](std::string s) {
        for (char& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    };
    for (size_t i = 0; i + 1 < parts.size(); i++) {
        std::string m = up(parts[i]);
        if (m == "CTRL" || m == "CONTROL") mods |= MOD_CONTROL;
        else if (m == "ALT") mods |= MOD_ALT;
        else if (m == "SHIFT") mods |= MOD_SHIFT;
        else if (m == "WIN" || m == "WINDOWS" || m == "SUPER" || m == "CMD" || m == "META") mods |= MOD_WIN;
        else return false;
    }
    std::string key = up(parts.back());
    UINT kvk = 0;
    std::string pretty = key;
    bool isFn = false;
    if (key.size() == 1) {
        char c = key[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) kvk = (UINT)c;
    } else if (key.size() >= 2 && key[0] == 'F') {
        bool digits = true;
        for (size_t i = 1; i < key.size(); i++) if (!std::isdigit((unsigned char)key[i])) { digits = false; break; }
        if (digits) {
            int n = std::atoi(key.c_str() + 1);
            if (n >= 1 && n <= 24) { kvk = VK_F1 + (UINT)(n - 1); isFn = true; }
        }
    }
    if (!kvk) {
        if (key == "SPACE") { kvk = VK_SPACE; pretty = "SPACE"; }
        else if (key == "TAB") kvk = VK_TAB;
        else if (key == "ENTER" || key == "RETURN") { kvk = VK_RETURN; pretty = "ENTER"; }
        else if (key == "ESC" || key == "ESCAPE") { kvk = VK_ESCAPE; pretty = "ESC"; }
        else if (key == "BACKSPACE" || key == "BKSP") { kvk = VK_BACK; pretty = "BACKSPACE"; }
        else if (key == "INSERT" || key == "INS") { kvk = VK_INSERT; pretty = "INSERT"; }
        else if (key == "DELETE" || key == "DEL") { kvk = VK_DELETE; pretty = "DELETE"; }
        else if (key == "HOME") kvk = VK_HOME;
        else if (key == "END") kvk = VK_END;
        else if (key == "PAGEUP" || key == "PGUP") { kvk = VK_PRIOR; pretty = "PAGEUP"; }
        else if (key == "PAGEDOWN" || key == "PGDN") { kvk = VK_NEXT; pretty = "PAGEDOWN"; }
        else if (key == "UP" || key == "ARROWUP") { kvk = VK_UP; pretty = "UP"; }
        else if (key == "DOWN" || key == "ARROWDOWN") { kvk = VK_DOWN; pretty = "DOWN"; }
        else if (key == "LEFT" || key == "ARROWLEFT") { kvk = VK_LEFT; pretty = "LEFT"; }
        else if (key == "RIGHT" || key == "ARROWRIGHT") { kvk = VK_RIGHT; pretty = "RIGHT"; }
        else if (key == "[") kvk = VK_OEM_4;
        else if (key == "]") kvk = VK_OEM_6;
        else if (key == ";") kvk = VK_OEM_1;
        else if (key == "'") kvk = VK_OEM_7;
        else if (key == ",") kvk = VK_OEM_COMMA;
        else if (key == ".") kvk = VK_OEM_PERIOD;
        else if (key == "/") kvk = VK_OEM_2;
        else if (key == "\\") kvk = VK_OEM_5;
        else if (key == "-") kvk = VK_OEM_MINUS;
        else if (key == "=") kvk = VK_OEM_PLUS;
    }
    if (!kvk) return false;
    // Refuse unmodified typing keys globally; function keys alone are acceptable.
    if (mods == 0 && !isFn) return false;
    norm = "";
    if (mods & MOD_CONTROL) norm += "Ctrl+";
    if (mods & MOD_ALT) norm += "Alt+";
    if (mods & MOD_SHIFT) norm += "Shift+";
    if (mods & MOD_WIN) norm += "Win+";
    norm += pretty;
    vk = kvk;
    return true;
}

static std::string prettyKeyName(UINT vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, (char)vk);
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    switch (vk) {
        case VK_SPACE: return "SPACE";
        case VK_TAB: return "TAB";
        case VK_RETURN: return "ENTER";
        case VK_ESCAPE: return "ESC";
        case VK_BACK: return "BACKSPACE";
        case VK_INSERT: return "INSERT";
        case VK_DELETE: return "DELETE";
        case VK_HOME: return "HOME";
        case VK_END: return "END";
        case VK_PRIOR: return "PAGEUP";
        case VK_NEXT: return "PAGEDOWN";
        case VK_UP: return "UP";
        case VK_DOWN: return "DOWN";
        case VK_LEFT: return "LEFT";
        case VK_RIGHT: return "RIGHT";
        case VK_OEM_4: return "[";
        case VK_OEM_6: return "]";
        case VK_OEM_1: return ";";
        case VK_OEM_7: return "'";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2: return "/";
        case VK_OEM_5: return "\\";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PLUS: return "=";
        default: return "";
    }
}

static bool formatHotkeySpec(UINT mods, UINT vk, std::string& out) {
    std::string pretty = prettyKeyName(vk);
    if (pretty.empty()) return false;
    if (mods == 0 && !isFunctionKeyVk(vk)) return false;
    out.clear();
    if (mods & MOD_CONTROL) out += "Ctrl+";
    if (mods & MOD_ALT) out += "Alt+";
    if (mods & MOD_SHIFT) out += "Shift+";
    if (mods & MOD_WIN) out += "Win+";
    out += pretty;
    return true;
}

static std::string keybindLabel(int i) {
    std::lock_guard<std::mutex> lk(g_kbMu);
    return (i >= 0 && i < KB_COUNT) ? g_kbLabel[i] : std::string();
}

static std::string keybindSavedSpec(int i) {
    std::lock_guard<std::mutex> lk(g_kbMu);
    return (i >= 0 && i < KB_COUNT) ? g_kbSpec[i] : std::string();
}

static std::string loadKeybindRegistry(const char* valueName) {
    char buf[96] = {};
    DWORD sz = sizeof(buf), type = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Limitless", valueName, RRF_RT_REG_SZ, &type, buf, &sz) == ERROR_SUCCESS) {
        buf[sizeof(buf) - 1] = 0;
        return trimAscii(buf);
    }
    return "";
}

static void saveKeybindRegistry(const char* valueName, const std::string& spec) {
    RegSetKeyValueA(HKEY_CURRENT_USER, "Software\\Limitless", valueName, REG_SZ, spec.c_str(), (DWORD)(spec.size() + 1));
}

static void unregisterKeybindIds(HWND hwnd) {
    if (!hwnd) return;
    for (int i = 0; i < KB_COUNT; i++) UnregisterHotKey(hwnd, kKeybindDefs[i].id);
}

static bool validateKeybindSpecs(const std::string specs[KB_COUNT], UINT modsOut[KB_COUNT], UINT vkOut[KB_COUNT],
                                 std::string normsOut[KB_COUNT], std::string& err) {
    for (int i = 0; i < KB_COUNT; i++) {
        if (specs[i].empty()) { err = "Empty shortcut for " + std::string(kKeybindDefs[i].title); return false; }
        if (isChordSpec(specs[i])) {
            if (i != KB_LOCK_CURSOR) { err = "Invalid shortcut: [ + ] chord is only for Lock display under cursor"; return false; }
            modsOut[i] = 0; vkOut[i] = 0; normsOut[i] = "[ + ]";
            continue;
        }
        if (!parseHotkeySpec(specs[i], modsOut[i], vkOut[i], normsOut[i])) {
            err = "Invalid shortcut: " + specs[i];
            return false;
        }
        for (int j = 0; j < i; j++) {
            if (isChordSpec(specs[j])) continue;
            if (modsOut[j] == modsOut[i] && vkOut[j] == vkOut[i]) {
                err = "Duplicate shortcut: " + normsOut[i];
                return false;
            }
        }
    }
    return true;
}

// Registers startup keybinds from registry (falling back per-binding to its default, best effort).
static void registerStartupKeybinds(HWND hwnd) {
    std::string specs[KB_COUNT];
    for (int i = 0; i < KB_COUNT; i++) {
        std::string v = loadKeybindRegistry(kKeybindDefs[i].regName);
        if (v.empty()) v = kKeybindDefs[i].def;
        if (isChordSpec(v) && i != KB_LOCK_CURSOR) v = kKeybindDefs[i].def;
        UINT m = 0, k = 0; std::string n;
        if (!isChordSpec(v) && !parseHotkeySpec(v, m, k, n)) v = kKeybindDefs[i].def;
        specs[i] = v;
    }
    unregisterKeybindIds(hwnd);
    std::string labels[KB_COUNT];
    bool ok[KB_COUNT] = {};
    bool chordMode = false;
    for (int i = 0; i < KB_COUNT; i++) {
        if (isChordSpec(specs[i])) {
            specs[i] = "[ + ]";
            labels[i] = "[ + ]";
            ok[i] = true;
            if (i == KB_LOCK_CURSOR) chordMode = true;
            llog(std::string("keybinds: ") + kKeybindDefs[i].title + " = [ + ] chord");
            continue;
        }
        UINT mods = 0, vk = 0; std::string norm;
        parseHotkeySpec(specs[i], mods, vk, norm);
        if (RegisterHotKey(hwnd, kKeybindDefs[i].id, mods | MOD_NOREPEAT, vk)) {
            specs[i] = norm;
            labels[i] = norm;
            ok[i] = true;
            llog(std::string("keybinds: ") + kKeybindDefs[i].title + " = " + norm + " registered");
            continue;
        }
        llog(std::string("keybinds: ") + norm + " busy/unavailable for " + kKeybindDefs[i].title);
        if (i == KB_LOCK_CURSOR) {
            specs[i] = "[ + ]";
            labels[i] = "[ + ]";
            ok[i] = true;
            chordMode = true;
            llog("keybinds: fallback Lock display under cursor = [ + ] chord");
            continue;
        }
        std::string def = kKeybindDefs[i].def;
        UINT dm = 0, dv = 0; std::string dn;
        if (parseHotkeySpec(def, dm, dv, dn) && RegisterHotKey(hwnd, kKeybindDefs[i].id, dm | MOD_NOREPEAT, dv)) {
            specs[i] = dn;
            labels[i] = dn;
            ok[i] = true;
            llog("keybinds: fallback " + dn + " registered");
        } else {
            labels[i] = norm + " UNAVAILABLE";
            ok[i] = false;
            llog("keybinds: ERROR no hotkey could be registered for " + std::string(kKeybindDefs[i].title));
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) {
            g_kbSpec[i] = specs[i];
            g_kbLabel[i] = labels[i];
        }
    }
    for (int i = 0; i < KB_COUNT; i++) g_kbOk[i].store(ok[i]);
    g_kbChordMode.store(chordMode);
}

// Validates, atomically re-registers all hotkeys and (optionally) persists them to the registry.
// Rolls the previous registrations back if any new shortcut is busy/unavailable.
static bool applyKeybindSpecs(HWND hwnd, const std::string newSpecs[KB_COUNT], bool persist, std::string& err) {
    UINT mods[KB_COUNT] = {}, vk[KB_COUNT] = {};
    std::string norms[KB_COUNT];
    if (!validateKeybindSpecs(newSpecs, mods, vk, norms, err)) return false;
    std::string oldSpecs[KB_COUNT];
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) oldSpecs[i] = g_kbSpec[i];
    }
    unregisterKeybindIds(hwnd);
    bool success = true;
    for (int i = 0; i < KB_COUNT; i++) {
        if (isChordSpec(newSpecs[i])) continue;
        if (!RegisterHotKey(hwnd, kKeybindDefs[i].id, mods[i] | MOD_NOREPEAT, vk[i])) {
            err = "Shortcut already in use: " + norms[i];
            success = false;
            break;
        }
    }
    if (!success) {
        unregisterKeybindIds(hwnd);
        UINT om[KB_COUNT] = {}, ovk[KB_COUNT] = {};
        std::string on[KB_COUNT];
        std::string derr;
        if (validateKeybindSpecs(oldSpecs, om, ovk, on, derr)) {
            for (int i = 0; i < KB_COUNT; i++) {
                if (!isChordSpec(oldSpecs[i])) RegisterHotKey(hwnd, kKeybindDefs[i].id, om[i] | MOD_NOREPEAT, ovk[i]);
            }
        }
        return false;
    }
    bool chordMode = isChordSpec(newSpecs[KB_LOCK_CURSOR]);
    std::string savedSpecs[KB_COUNT];
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) {
            g_kbSpec[i] = isChordSpec(newSpecs[i]) ? "[ + ]" : norms[i];
            g_kbLabel[i] = g_kbSpec[i];
            savedSpecs[i] = g_kbSpec[i];
        }
    }
    for (int i = 0; i < KB_COUNT; i++) g_kbOk[i].store(true);
    g_kbChordMode.store(chordMode);
    if (persist) {
        for (int i = 0; i < KB_COUNT; i++) saveKeybindRegistry(kKeybindDefs[i].regName, savedSpecs[i]);
        llog("keybinds: saved and applied");
    }
    return true;
}

static std::string wideToUtf8Small(const wchar_t* ws) {
    if (!ws) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, ws, -1, s.data(), n, nullptr, nullptr);
    return s;
}

static bool monitorInfoToTarget(const MONITORINFOEXW& mi, DisplayTarget& out) {
    out = DisplayTarget{};
    out.rect = mi.rcMonitor;
    out.device = wideToUtf8Small(mi.szDevice);
    if (out.rect.right <= out.rect.left || out.rect.bottom <= out.rect.top) return false;
    std::string vdd;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        vdd = g_vddDisplay;
    }
    if (!vdd.empty() && _stricmp(vdd.c_str(), out.device.c_str()) == 0) {
        out.kind = 2;
        out.label = "Tablet";
    } else if (mi.dwFlags & MONITORINFOF_PRIMARY) {
        out.kind = 1;
        out.label = "Laptop";
    } else {
        out.kind = 3;
        out.label = "Display";
    }
    return true;
}

static BOOL CALLBACK enumMonitorsForLockProc(HMONITOR hm, HDC, LPRECT, LPARAM lp) {
    auto* vec = reinterpret_cast<std::vector<DisplayTarget>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hm, &mi)) {
        DisplayTarget t;
        if (monitorInfoToTarget(mi, t)) vec->push_back(t);
    }
    return TRUE;
}

static std::vector<DisplayTarget> enumerateDisplaysForLock() {
    std::vector<DisplayTarget> out;
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorsForLockProc, (LPARAM)&out);
    return out;
}

static bool resolveDisplayAtPoint(const POINT& pt, DisplayTarget& out) {
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (!hm) return false;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hm, &mi)) return false;
    return monitorInfoToTarget(mi, out);
}

static bool resolveLaptopDisplay(DisplayTarget& out) {
    auto list = enumerateDisplaysForLock();
    for (auto& t : list) {
        if (t.kind == 1) { out = t; return true; }
    }
    for (auto& t : list) {
        if (t.kind != 2) {
            out = t;
            out.kind = 1;
            out.label = "Laptop";
            return true;
        }
    }
    HMONITOR hm = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!hm) return false;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hm, &mi)) return false;
    if (!monitorInfoToTarget(mi, out)) return false;
    return true;
}

static bool resolveTabletDisplay(DisplayTarget& out) {
    std::string dev;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (!dev.empty()) {
        auto list = enumerateDisplaysForLock();
        for (auto& t : list) {
            if (_stricmp(t.device.c_str(), dev.c_str()) == 0) {
                out = t;
                out.kind = 2;
                out.label = "Tablet";
                return true;
            }
        }
        DEVMODEA dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm)) {
            out = DisplayTarget{};
            out.device = dev;
            out.label = "Tablet";
            out.kind = 2;
            out.rect.left = dm.dmPosition.x;
            out.rect.top = dm.dmPosition.y;
            out.rect.right = out.rect.left + (LONG)dm.dmPelsWidth;
            out.rect.bottom = out.rect.top + (LONG)dm.dmPelsHeight;
            if (out.rect.right > out.rect.left && out.rect.bottom > out.rect.top) return true;
        }
    }
    // Last resort: capture geometry from the VDD worker.
    RECT cr{g_geo.capL.load(), g_geo.capT.load(), g_geo.capR.load(), g_geo.capB.load()};
    if (cr.right > cr.left && cr.bottom > cr.top) {
        out = DisplayTarget{};
        out.device = dev;
        out.label = "Tablet";
        out.kind = 2;
        out.rect = cr;
        return true;
    }
    return false;
}

static bool vddCurrentPortrait() {
    std::string dev;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) return false;
    DEVMODEA dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm)) return false;
    return dm.dmDisplayOrientation == DMDO_90 || dm.dmDisplayOrientation == DMDO_270 || dm.dmPelsWidth < dm.dmPelsHeight;
}

// Returns true when the VDD currently uses the requested 16:10 base resolution, orientation and refresh.
static bool vddModeMatches(int baseW, int baseH, int hz, bool portrait) {
    std::string dev;
    vddCurrentDevName(dev);
    if (dev.empty()) return false;
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    bool curPortrait = cur.dmDisplayOrientation == DMDO_90 || cur.dmDisplayOrientation == DMDO_270 || cur.dmPelsWidth < cur.dmPelsHeight;
    int cw = std::max((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    int ch = std::min((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    return cw == baseW && ch == baseH && (int)cur.dmDisplayFrequency == hz && curPortrait == portrait;
}

// Switches the VDD to the requested 16:10 base resolution, orientation and refresh in one mode change.
// Landscape logical size = (baseW, baseH); portrait logical size = (baseH, baseW) with DMDO_90.
static bool vddApplyDisplayMode(int baseW, int baseH, int hz, bool portrait, bool& changed) {
    changed = false;
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::string dev;
    vddCurrentDevName(dev);
    if (dev.empty()) return false;
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    bool curPortrait = cur.dmDisplayOrientation == DMDO_90 || cur.dmDisplayOrientation == DMDO_270 || cur.dmPelsWidth < cur.dmPelsHeight;
    int wantW = portrait ? baseH : baseW;
    int wantH = portrait ? baseW : baseH;
    if ((int)cur.dmPelsWidth == wantW && (int)cur.dmPelsHeight == wantH &&
        (int)cur.dmDisplayFrequency == hz && curPortrait == portrait) {
        return true;
    }
    bool found = false;
    DWORD bits = cur.dmBitsPerPel;
    for (int i = 0;; i++) {
        DEVMODEA d{};
        d.dmSize = sizeof(d);
        if (!EnumDisplaySettingsA(dev.c_str(), i, &d)) break;
        int dw = std::max((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        int dh = std::min((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        if (dw == baseW && dh == baseH && (int)d.dmDisplayFrequency == hz) {
            found = true;
            bits = d.dmBitsPerPel;
            break;
        }
    }
    if (!found) {
        llog("display mode: VDD mode " + std::to_string(baseW) + "x" + std::to_string(baseH) + "@" + std::to_string(hz) + " not found on " + dev);
        return false;
    }
    auto makeTarget = [&](bool asPortrait) {
        DEVMODEA t = cur;
        t.dmPelsWidth = (DWORD)(asPortrait ? baseH : baseW);
        t.dmPelsHeight = (DWORD)(asPortrait ? baseW : baseH);
        t.dmDisplayOrientation = asPortrait ? DMDO_90 : DMDO_DEFAULT;
        t.dmDisplayFrequency = (DWORD)hz;
        t.dmBitsPerPel = bits;
        t.dmFields = cur.dmFields | DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_POSITION;
        return t;
    };
    DEVMODEA target = makeTarget(portrait);
    LONG rc = ChangeDisplaySettingsExA(dev.c_str(), &target, nullptr, CDS_UPDATEREGISTRY, nullptr);
    if (rc != DISP_CHANGE_SUCCESSFUL && portrait) {
        // Some driver paths prefer resolving to landscape first, then applying the portrait rotation.
        DEVMODEA land = makeTarget(false);
        LONG rc1 = ChangeDisplaySettingsExA(dev.c_str(), &land, nullptr, CDS_UPDATEREGISTRY, nullptr);
        if (rc1 == DISP_CHANGE_SUCCESSFUL) {
            target = makeTarget(true);
            rc = ChangeDisplaySettingsExA(dev.c_str(), &target, nullptr, CDS_UPDATEREGISTRY, nullptr);
        }
    }
    llog("display mode: VDD " + dev + " " + std::to_string(cur.dmPelsWidth) + "x" + std::to_string(cur.dmPelsHeight) + "@" +
         std::to_string((int)cur.dmDisplayFrequency) + "Hz -> " + (portrait ? "portrait " : "landscape ") +
         std::to_string(wantW) + "x" + std::to_string(wantH) + "@" + std::to_string(hz) + "Hz rc=" + std::to_string((int)rc));
    if (rc != DISP_CHANGE_SUCCESSFUL) return false;
    changed = true;
    return true;
}

// Keep stream/geometry dimensions in sync with the actual current VDD mode (e.g. 1920x1200,
// 2560x1600 or 1600x1000 base, landscape or portrait). Capture rect is refreshed immediately so
// cursor/touch mapping stays correct during the short stream reconnect.
static void syncGeometryFromVdd() {
    int sw = 1920, sh = 1200;
    bool haveMode = false;
    std::string dev;
    vddCurrentDevName(dev);
    if (!dev.empty()) {
        DEVMODEA dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmPelsWidth >= 100 && dm.dmPelsHeight >= 100) {
            sw = (int)dm.dmPelsWidth;
            sh = (int)dm.dmPelsHeight;
            haveMode = true;
        }
    }
    if (!haveMode) {
        int rw = 1920, rh = 1200;
        resolutionDims(g_app.resolutionMode.load(), rw, rh);
        bool portrait = vddCurrentPortrait();
        sw = portrait ? rh : rw;
        sh = portrait ? rw : rh;
    }
    g_geo.streamW.store(sw);
    g_geo.streamH.store(sh);
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) return;
    int cw = t.rect.right - t.rect.left, ch = t.rect.bottom - t.rect.top;
    if (cw <= 0 || ch <= 0) return;
    g_geo.capL.store(t.rect.left);
    g_geo.capT.store(t.rect.top);
    g_geo.capR.store(t.rect.right);
    g_geo.capB.store(t.rect.bottom);
    g_geo.capW.store(cw);
    g_geo.capH.store(ch);
    int activeH = (int)((float)sw * ch / cw + 0.5f);
    if (activeH > sh) activeH = sh;
    g_geo.activeH.store(activeH);
    g_geo.barTop.store((sh - activeH) / 2);
}

static bool displayLockActive() {
    std::lock_guard<std::mutex> lk(g_dlMu);
    return g_dl.active;
}

static int displayLockKind() {
    std::lock_guard<std::mutex> lk(g_dlMu);
    return g_dl.active ? g_dl.kind : 0;
}

static void displayLockEnforce() {
    std::lock_guard<std::mutex> lk(g_dlMu);
    if (!g_dl.active) return;
    RECT r = g_dl.rect;
    if (r.right <= r.left || r.bottom <= r.top) return;
    POINT pt{};
    if (GetCursorPos(&pt)) {
        bool inside = pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
        if (inside) {
            g_dl.lastCursor = pt;
            g_dl.hasLastCursor = true;
        } else {
            // Anything programmatic that moves the cursor out of the locked display (for example Windows
            // promoting a synthetic touch on the tablet/VDD display to legacy mouse messages) must not
            // drag the locked pointer around or onto the other display. Put it back exactly where it was
            // last seen inside the lock instead of clamping it to the nearest edge.
            int nx = pt.x, ny = pt.y;
            if (g_dl.hasLastCursor && g_dl.lastCursor.x >= r.left && g_dl.lastCursor.x < r.right &&
                g_dl.lastCursor.y >= r.top && g_dl.lastCursor.y < r.bottom) {
                nx = g_dl.lastCursor.x;
                ny = g_dl.lastCursor.y;
            } else {
                if (nx < r.left) nx = r.left;
                else if (nx >= r.right) nx = r.right - 1;
                if (ny < r.top) ny = r.top;
                else if (ny >= r.bottom) ny = r.bottom - 1;
            }
            SetCursorPos(nx, ny);
            g_dl.lastCursor = POINT{nx, ny};
            g_dl.hasLastCursor = true;
        }
    }
    RECT cur{};
    if (!GetClipCursor(&cur) || cur.left != r.left || cur.top != r.top || cur.right != r.right || cur.bottom != r.bottom) {
        ClipCursor(&r);
    }
}

static bool applyDisplayLock(const DisplayTarget& t, bool moveInto, const char* why, std::string& err) {
    if (!g_kbOk[KB_DISPLAY_LOCK].load()) {
        err = "display lock unavailable: no unlock hotkey registered";
        return false;
    }
    RECT r = t.rect;
    if (r.right <= r.left || r.bottom <= r.top) {
        err = "no target display";
        return false;
    }
    // Serialize the whole update with the 4 ms watchdog and release path so a target switch cannot be
    // overwritten by the old rect mid-flight.
    std::lock_guard<std::mutex> lk(g_dlMu);
    // End any in-flight tablet touch injection before the lock rectangle changes so a held contact can
    // never keep dragging a button on a different display or survive the lock switch.
    releaseInjectedTouch();
    // Decide whether the cursor must move before changing the clip (ClipCursor itself can clamp the
    // cursor onto the new rect's edge). Then apply the clip first so SetCursorPos is not clamped by an
    // old lock rectangle when switching targets (e.g. Tablet -> Laptop via Ctrl+[/Ctrl+]).
    bool needMove = false;
    if (moveInto) {
        POINT pt{};
        needMove = !GetCursorPos(&pt) || pt.x < r.left || pt.x >= r.right || pt.y < r.top || pt.y >= r.bottom;
    }
    if (!ClipCursor(&r)) {
        err = "display lock failed (ClipCursor)";
        return false;
    }
    if (needMove) {
        SetCursorPos(r.left + (r.right - r.left) / 2, r.top + (r.bottom - r.top) / 2);
    }
    g_dl.active = true;
    g_dl.rect = r;
    g_dl.kind = t.kind;
    g_dl.device = t.device;
    g_dl.label = t.label.empty() ? "Display" : t.label;
    g_dl.hasLastCursor = false;
    POINT curPt{};
    if (GetCursorPos(&curPt) && curPt.x >= r.left && curPt.x < r.right && curPt.y >= r.top && curPt.y < r.bottom) {
        g_dl.lastCursor = curPt;
        g_dl.hasLastCursor = true;
    }
    llog(std::string("display lock: locked to ") + t.label + " (" + t.device + ") rect=" +
         std::to_string(r.left) + "," + std::to_string(r.top) + "-" + std::to_string(r.right) + "," + std::to_string(r.bottom) +
         " by " + why + " hotkey=" + keybindLabel(KB_DISPLAY_LOCK));
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}

static void releaseDisplayLock(const char* why) {
    bool was = false;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        was = g_dl.active;
        label = g_dl.label;
        g_dl.active = false;
        g_dl.kind = 0;
        g_dl.rect = RECT{};
        g_dl.device.clear();
        g_dl.label.clear();
        g_dl.hasLastCursor = false;
        ClipCursor(nullptr);
    }
    if (was) {
        llog(std::string("display lock: released from ") + label + " by " + why);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static bool lockCurrentDisplayAtCursor(const char* why) {
    POINT pt{};
    if (!GetCursorPos(&pt)) {
        llog("display lock: hotkey failed to read cursor position");
        return false;
    }
    DisplayTarget t;
    if (!resolveDisplayAtPoint(pt, t)) {
        llog("display lock: hotkey found no display under cursor");
        return false;
    }
    std::string err;
    if (!applyDisplayLock(t, false, why, err)) {
        llog("display lock: " + err);
        return false;
    }
    return true;
}

static void handleDisplayLockHotkey() {
    if (displayLockActive()) {
        releaseDisplayLock("hotkey");
        return;
    }
    lockCurrentDisplayAtCursor("hotkey");
}

// Ctrl+[: toggle Laptop / primary display lock (lock it, switch from another display, or unlock if already
// locked to Laptop).
static void handleDisplayLockLaptopHotkey() {
    if (displayLockActive() && displayLockKind() == 1) {
        releaseDisplayLock("hotkey laptop-lock");
        return;
    }
    DisplayTarget t;
    if (!resolveLaptopDisplay(t)) {
        llog("display lock: laptop-lock hotkey found no laptop display");
        return;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "hotkey laptop-lock", err)) llog("display lock: " + err);
}

// Ctrl+]: toggle Tablet / VDD display lock (lock it, switch from another display, or unlock if already
// locked to Tablet).
static void handleDisplayLockTabletHotkey() {
    if (displayLockActive() && displayLockKind() == 2) {
        releaseDisplayLock("hotkey tablet-lock");
        return;
    }
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) {
        llog("display lock: tablet-lock hotkey found no tablet display");
        return;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "hotkey tablet-lock", err)) llog("display lock: " + err);
}

// [ + ] chord: toggle lock on whichever display currently contains the cursor (second press releases).
static void handleDisplayLockChordHotkey() {
    if (displayLockActive()) {
        releaseDisplayLock("hotkey [ + ]");
        return;
    }
    lockCurrentDisplayAtCursor("hotkey [ + ]");
}

static void displayLockSnapshot(bool& active, int& kind, std::string& label) {
    std::lock_guard<std::mutex> lk(g_dlMu);
    active = g_dl.active;
    kind = g_dl.kind;
    label = g_dl.label;
}

static bool lockTabletFromDeck(std::string& msg) {
    bool active = false;
    int kind = 0;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        active = g_dl.active;
        kind = g_dl.kind;
        label = g_dl.label;
    }
    if (active) {
        msg = "display locked to " + label + " (" + keybindLabel(KB_DISPLAY_LOCK) + " to unlock)";
        return false;
    }
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) {
        msg = "no tablet display found";
        return false;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "tablet Display Lock", err)) {
        msg = err;
        return false;
    }
    msg = "display locked to Tablet (" + keybindLabel(KB_DISPLAY_LOCK) + " to unlock)";
    return true;
}

static void displayLockHandleDisplayChange() {
    bool active = false;
    std::string dev;
    int kind = 0;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        active = g_dl.active;
        dev = g_dl.device;
        kind = g_dl.kind;
        label = g_dl.label;
    }
    if (!active) return;
    DisplayTarget t;
    bool found = false;
    auto list = enumerateDisplaysForLock();
    for (auto& d : list) {
        if (!dev.empty() && _stricmp(d.device.c_str(), dev.c_str()) == 0) {
            t = d;
            found = true;
            break;
        }
    }
    if (!found) {
        if (kind == 2) {
            if (resolveTabletDisplay(t)) found = true;
        } else if (kind == 1) {
            if (resolveLaptopDisplay(t)) found = true;
        }
    }
    if (!found) {
        releaseDisplayLock("display removed");
        return;
    }
    t.kind = kind;
    t.label = label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        g_dl.rect = t.rect;
        g_dl.device = t.device;
        g_dl.hasLastCursor = false;
    }
    ClipCursor(&t.rect);
    displayLockEnforce();
    llog("display lock: rect refreshed after display change (" + std::to_string(t.rect.left) + "," + std::to_string(t.rect.top) + "-" +
         std::to_string(t.rect.right) + "," + std::to_string(t.rect.bottom) + ")");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

// Window behavior is vanilla Windows: no custom per-display placement/click routing,
// no Win+D interception or display-scoped Show Desktop, no smooth window animations,
// and no window teleport/swap operations or per-display window tracking.
static int monitorDpi(HMONITOR hm) {
    if (!hm) return 96;
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = []() -> Fn {
        HMODULE mod = GetModuleHandleW(L"shcore.dll");
        if (!mod) mod = LoadLibraryW(L"shcore.dll");
        return mod ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(mod, "GetDpiForMonitor"))) : nullptr;
    }();
    if (fn) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(fn(hm, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 48 && dx <= 960) return (int)dx;
    }
    return 96;
}
// ============================================================================ ADB
static bool runProcessCapture(const std::wstring& cmd, std::string& out, DWORD& exitCode) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE rd = nullptr, wr = nullptr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return false;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.hStdOutput = wr;
    si.hStdError = wr;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    std::wstring mutableCmd = cmd;
    BOOL ok = CreateProcessW(nullptr, mutableCmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    CloseHandle(wr);
    out.clear();
    exitCode = (DWORD)-1;
    if (!ok) {
        CloseHandle(rd);
        return false;
    }
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(rd, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    WaitForSingleObject(pi.hProcess, 15000);
    GetExitCodeProcess(pi.hProcess, &exitCode);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(rd);
    return true;
}

static std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t')) s.pop_back();
    size_t i = 0;
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t')) i++;
    return s.substr(i);
}

// ============================================================================ embedded runtime payload
// Packaged Limitless.exe embeds fonts, platform-tools adb (+DLLs), the tablet APK and the camera
// helper binaries as RCDATA (see windows/package.ps1). They are extracted to
// %LOCALAPPDATA%\Limitless\runtime on first launch / when the payload stamp changes so a single
// double-clickable exe is fully self-contained. Dev builds without embedded resources fall back to
// files next to the exe / system adb.
struct EmbeddedFileDef {
    int resId;
    const wchar_t* rel;
};
static const EmbeddedFileDef kEmbeddedFiles[] = {
    {201, L"fonts\\Geist-Regular.ttf"},
    {202, L"fonts\\Geist-Medium.ttf"},
    {203, L"fonts\\Geist-SemiBold.ttf"},
    {205, L"fonts\\GeistMono-Regular.ttf"},
    {206, L"fonts\\GeistMono-Medium.ttf"},
    {207, L"adb.exe"},
    {208, L"AdbWinApi.dll"},
    {209, L"AdbWinUsbApi.dll"},
    {210, L"limitless.apk"},
    {211, L"limitless_camtool.exe"},
    {212, L"limitless_vcam_source.dll"},
    {213, L"adb-NOTICE.txt"},
};
static std::wstring g_runtimeDirCache;

static std::wstring getExeDir() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L".";
    std::wstring s(path, n);
    size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

static std::wstring getRuntimeDir() {
    if (!g_runtimeDirCache.empty()) return g_runtimeDirCache;
    wchar_t base[MAX_PATH] = {};
    std::wstring dir;
    if (GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH) > 0) {
        std::wstring root = std::wstring(base) + L"\\Limitless";
        CreateDirectoryW(root.c_str(), nullptr);
        dir = root + L"\\runtime";
    } else {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        dir = std::wstring(tmp) + L"Limitless\\runtime";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW((dir + L"\\fonts").c_str(), nullptr);
    g_runtimeDirCache = dir;
    return g_runtimeDirCache;
}

static const uint8_t* lockResourceBytes(int id, DWORD& size) {
    HMODULE mod = GetModuleHandleW(nullptr);
    HRSRC res = FindResourceW(mod, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10)); // RT_RCDATA (unicode)
    if (!res) return nullptr;
    DWORD sz = SizeofResource(mod, res);
    if (sz == 0) return nullptr;
    HGLOBAL h = LoadResource(mod, res);
    if (!h) return nullptr;
    const void* p = LockResource(h);
    if (!p) return nullptr;
    size = sz;
    return (const uint8_t*)p;
}

static std::string resourceString(int id) {
    DWORD sz = 0;
    const uint8_t* p = lockResourceBytes(id, sz);
    return p ? std::string((const char*)p, sz) : std::string();
}

static bool writeBytesFile(const std::wstring& path, const uint8_t* data, DWORD len) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = WriteFile(h, data, len, &written, nullptr);
    CloseHandle(h);
    if (!ok || written != len) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(path.c_str());
        if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            DeleteFileW(tmp.c_str());
            return false;
        }
    }
    return true;
}

static bool fileSizeEquals(const std::wstring& path, DWORD expect) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return false;
    return fad.nFileSizeLow == expect && fad.nFileSizeHigh == 0;
}

static void prepareRuntimePayload() {
    static bool done = false;
    if (done) return;
    done = true;
    DWORD anySize = 0;
    if (!lockResourceBytes(201, anySize)) return; // dev build: no embedded runtime payload
    std::wstring dir = getRuntimeDir();
    std::string stamp = resourceString(199);
    std::wstring stampPath = dir + L"\\.stamp";
    std::string curStamp;
    {
        HANDLE h = CreateFileW(stampPath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            char buf[256];
            DWORD n = 0;
            if (ReadFile(h, buf, sizeof(buf), &n, nullptr)) curStamp.assign(buf, n);
            CloseHandle(h);
        }
    }
    bool force = (stamp != curStamp);
    int extracted = 0, failed = 0;
    for (const auto& f : kEmbeddedFiles) {
        DWORD sz = 0;
        const uint8_t* p = lockResourceBytes(f.resId, sz);
        if (!p) continue;
        std::wstring target = dir + L"\\" + f.rel;
        bool sameSize = fileSizeEquals(target, sz);
        if (!force && sameSize) continue;
        if (writeBytesFile(target, p, sz)) extracted++;
        else if (sameSize) {
            // Existing file matches the embedded resource size but is locked by a running child
            // (e.g. the persistent adb server): keep using it instead of failing the payload update.
            extracted++;
        } else {
            failed++;
            llog("runtime: failed to extract embedded resource id " + std::to_string(f.resId));
        }
    }
    if (!stamp.empty() && failed == 0) writeBytesFile(stampPath, (const uint8_t*)stamp.data(), (DWORD)stamp.size());
    if (extracted > 0 || failed > 0) {
        llog("runtime: prepared " + std::to_string(extracted) + " embedded file(s)" + (failed ? " (" + std::to_string(failed) + " failed)" : ""));
    }
}

static bool setAdbPathFromWide(const std::wstring& p) {
    if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    char a[MAX_PATH * 2];
    if (WideCharToMultiByte(CP_UTF8, 0, p.c_str(), -1, a, sizeof(a), nullptr, nullptr) <= 0) return false;
    std::lock_guard<std::mutex> lk(g_adbMu);
    g_app.adbPath = a;
    return true;
}

static void findAdb() {
    // 1) bundled next to the exe (dev / portable folder), 2) extracted single-file runtime payload
    if (setAdbPathFromWide(getExeDir() + L"\\adb.exe")) return;
    if (setAdbPathFromWide(getRuntimeDir() + L"\\adb.exe")) return;
    // 3) existing workstation installs, 4) PATH
    wchar_t base[MAX_PATH];
    const wchar_t* rels[] = {L"\\Android\\Sdk\\platform-tools\\adb.exe", L"\\platform-tools\\adb.exe"};
    const wchar_t* envs[] = {L"LOCALAPPDATA", L"USERPROFILE"};
    for (auto e : envs) {
        if (GetEnvironmentVariableW(e, base, MAX_PATH) == 0) continue;
        for (auto rel : rels) {
            if (setAdbPathFromWide(std::wstring(base) + rel)) return;
        }
    }
    wchar_t buf[MAX_PATH];
    DWORD n = SearchPathW(nullptr, L"adb.exe", nullptr, MAX_PATH, buf, nullptr);
    if (n > 0 && n < MAX_PATH) setAdbPathFromWide(buf);
}

static bool adb(const std::string& args, std::string& out, DWORD* code = nullptr) {
    std::string adbPath;
    {
        std::lock_guard<std::mutex> lk(g_adbMu);
        adbPath = g_app.adbPath;
    }
    if (adbPath.empty()) { findAdb(); std::lock_guard<std::mutex> lk(g_adbMu); adbPath = g_app.adbPath; }
    if (adbPath.empty()) { out = "adb.exe not found"; return false; }
    auto toWide = [](const std::string& s) {
        std::wstring w;
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        if (n > 0) { w.resize(n - 1); MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, w.data(), n); }
        return w;
    };
    std::wstring wadb = toWide(adbPath);
    std::wstring wargs = toWide(args);
    std::wstring cmd = L"\"" + wadb + L"\" " + wargs;
    DWORD c = 0;
    bool ok = runProcessCapture(cmd, out, c);
    if (code) *code = c;
    return ok && c == 0;
}

/** Device guard: every command goes to -s dd5697a0 only after verifying product device is nabu. */
static bool adbTablet(const std::string& shellArgs, std::string& out, DWORD* code = nullptr) {
    return adb(std::string("-s ") + kSerial + " " + shellArgs, out, code);
}

static bool verifyTablet(std::string& err) {
    std::string out;
    if (!adb(std::string("-s ") + kSerial + " get-state", out)) {
        err = "Tablet dd5697a0 not found (USB debugging authorized?)";
        return false;
    }
    if (trim(out) != "device") {
        err = "Tablet state: " + trim(out);
        return false;
    }
    if (!adbTablet("shell getprop ro.product.device", out) || trim(out) != "nabu") {
        err = "Device guard mismatch (expected nabu, got '" + trim(out) + "')";
        return false;
    }
    if (!adbTablet("shell getprop ro.product.model", out) || trim(out) != "21051182G") {
        err = "Device guard mismatch (expected model 21051182G, got '" + trim(out) + "')";
        return false;
    }
    return true;
}

static bool ensureForwards() {
    std::string out;
    for (int p : {kPortVideo, kPortControl, kPortTelemetry, kPortAudio, kPortCamera}) {
        char buf[64];
        snprintf(buf, sizeof(buf), "forward tcp:%d tcp:%d", p, p);
        if (!adb(std::string("-s ") + kSerial + " " + buf, out)) return false;
    }
    return true;
}

static std::string bundledApkPathUtf8() {
    std::wstring candidates[2] = {getRuntimeDir() + L"\\limitless.apk", getExeDir() + L"\\limitless.apk"};
    for (auto& p : candidates) {
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) return wideToUtf8Small(p.c_str());
    }
    return "";
}

// Ensures the Limitless tablet app is installed and at least the bundled versionCode (auto-installs
// or updates it from the APK embedded in the exe / placed next to the exe).
static bool ensureTabletAppInstalled(std::string& err) {
    std::string out;
    int installed = -1;
    if (adbTablet("shell cmd package list packages --show-versioncode dev.limitless.app", out)) {
        size_t p = out.find("package:dev.limitless.app");
        if (p != std::string::npos) {
            size_t v = out.find("versionCode:", p);
            if (v != std::string::npos) installed = atoi(out.c_str() + v + 12);
        }
    }
    if (installed >= kTabletAppVersionCode) return true;
    std::string apk = bundledApkPathUtf8();
    if (apk.empty()) {
        if (installed >= 0) return true; // older installed app remains usable without bundled APK
        err = "tablet app not installed and bundled APK missing";
        return false;
    }
    llog(std::string("tablet app ") + (installed < 0 ? "missing" : "outdated (versionCode " + std::to_string(installed) + ")") +
         "; installing bundled APK versionCode=" + std::to_string(kTabletAppVersionCode));
    setStatus("Installing Limitless tablet app...");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    if (!adb(std::string("-s ") + kSerial + " install -r \"" + apk + "\"", out)) {
        err = "tablet app install failed: " + trim(out);
        return false;
    }
    llog("tablet app installed from bundled APK");
    return true;
}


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
    {
        static std::mutex cacheMu;
        static std::unordered_map<std::wstring, std::string> cache;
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
        static std::mutex cacheMu;
        static std::unordered_map<std::wstring, std::string> cache;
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
        DWORD pid = 0;
        if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0 || pid == selfPid) continue;
        ComPtr<ISimpleAudioVolume> vol;
        if (FAILED(ctl.As(&vol)) || !vol) continue;
        float f = 1.0f;
        BOOL m = FALSE;
        if (FAILED(vol->GetMasterVolume(&f))) continue;
        vol->GetMute(&m);
        std::string appLower;
        std::wstring fullPathW;
        if (!processInfoForPid(pid, appLower, fullPathW)) continue;
        MixerSessionInfo info;
        info.pid = (int)pid;
        info.app = appLower;
        std::wstring baseLowW(appLower.begin(), appLower.end());
        info.name = exeFriendlyName(fullPathW, baseLowW);
        info.vol = (int)std::lround(std::clamp(f, 0.0f, 1.0f) * 100.0f);
        info.muted = m != FALSE;
        info.active = st == AudioSessionStateActive;
        auto it = byPid.find(info.pid);
        if (it == byPid.end()) {
            info.icon = iconBase64ForExe(fullPathW);
            byPid.emplace(info.pid, info);
        } else if (info.active && !it->second.active) {
            // Prefer the active session for that process (icon already cached).
            info.icon = it->second.icon;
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
        DWORD spid = 0;
        if (FAILED(ctl2->GetProcessId(&spid)) || spid != (DWORD)pid) continue;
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
        DWORD spid = 0;
        if (FAILED(ctl2->GetProcessId(&spid)) || spid != (DWORD)pid) continue;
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
        client->Release();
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


// ============================================================================ camera override (tablet camera -> PC virtual camera)
// Flips the PC webcam path to the tablet's camera: connects the tablet camera channel (44005, JPEG
// frames), decodes them to NV12 in shared memory for the Limitless Media Foundation virtual camera
// source DLL (registered COM CLSID), creates a session-lifetime virtual camera and temporarily disables
// the laptop's physical PnP camera device(s) via the elevated camtool helper. Turning override off
// removes the virtual camera and re-enables the laptop camera(s); a registry backup restores the
// laptop camera on the next host start if the host crashed while override was active.
static const wchar_t* kVCamClsid = L"{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}";

static void sendCameraState() {
    if (!g_app.connected.load()) return;
    uint8_t p[4] = {(uint8_t)(g_camActive.load() ? 1 : 0), 0, 0, 0};
    sendCtrl(13, p, 4);
}

static std::wstring camExeDir() {
    // Prefer the extracted single-file runtime payload (contains camtool + vcam DLL), otherwise
    // fall back to files placed next to the exe (development builds).
    std::wstring rt = getRuntimeDir();
    if (GetFileAttributesW((rt + L"\\limitless_camtool.exe").c_str()) != INVALID_FILE_ATTRIBUTES) return rt;
    return getExeDir();
}

static std::wstring camTempFile() {
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    return std::wstring(tmp) + L"limitless_cam_disabled.txt";
}

static std::string camReadFileAscii(const std::wstring& path) {
    std::string out;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return out;
    char buf[4096];
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) out.append(buf, n);
    CloseHandle(h);
    return out;
}

static bool camWriteFileAscii(const std::wstring& path, const std::string& data) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = data.empty() || (WriteFile(h, data.data(), (DWORD)data.size(), &written, nullptr) && written == data.size());
    CloseHandle(h);
    return ok;
}

static std::string camNormalizeIds(const std::string& raw) {
    std::string out;
    size_t start = 0;
    while (start < raw.size()) {
        size_t end = raw.find('\n', start);
        if (end == std::string::npos) end = raw.size();
        std::string line = raw.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.erase(line.begin());
        if (!line.empty()) {
            if (!out.empty()) out.push_back('\n');
            out += line;
        }
        start = end + 1;
    }
    return out;
}

static void camWriteBackup(const std::string& ids) {
    if (ids.empty()) return;
    std::wstring w(ids.begin(), ids.end());
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"cameraDisabledBackup", REG_SZ, w.c_str(), (DWORD)((w.size() + 1) * sizeof(wchar_t)));
}

static std::string camReadBackup() {
    wchar_t buf[4096] = {};
    DWORD sz = sizeof(buf), type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"cameraDisabledBackup", RRF_RT_REG_SZ, &type, buf, &sz) != ERROR_SUCCESS) return "";
    buf[(sizeof(buf) / sizeof(buf[0])) - 1] = 0;
    std::string out;
    for (wchar_t c : std::wstring(buf)) {
        if (c == L'\r' || c == L'\n') continue;
        if (c < 128) out.push_back((char)c);
    }
    return camNormalizeIds(out);
}

static void camClearBackup() {
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"cameraDisabledBackup");
}

static bool runCamToolElevated(const std::wstring& args, DWORD& exitCode, std::string& err) {
    std::wstring tool = camExeDir() + L"\\limitless_camtool.exe";
    if (GetFileAttributesW(tool.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "limitless_camtool.exe missing";
        return false;
    }
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = tool.c_str();
    std::wstring params = args;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    BOOL ok = ShellExecuteExW(&sei);
    if (!ok || !sei.hProcess) {
        DWORD e = GetLastError();
        err = "elevation failed (" + std::to_string((unsigned long)e) + ")";
        if (SUCCEEDED(co)) CoUninitialize();
        return false;
    }
    DWORD wr = WaitForSingleObject(sei.hProcess, 30000);
    if (wr != WAIT_OBJECT_0) {
        TerminateProcess(sei.hProcess, 1);
        CloseHandle(sei.hProcess);
        err = "camera helper timed out";
        if (SUCCEEDED(co)) CoUninitialize();
        return false;
    }
    exitCode = 1;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    CloseHandle(sei.hProcess);
    if (SUCCEEDED(co)) CoUninitialize();
    if (exitCode != 0) {
        err = "camera helper failed (exit " + std::to_string((unsigned long)exitCode) + ")";
        return false;
    }
    return true;
}

static bool camEnsureRegistered(std::string& err) {
    wchar_t regPath[MAX_PATH * 2] = {};
    DWORD sz = sizeof(regPath), type = 0;
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kVCamClsid + L"\\InprocServer32";
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key.c_str(), nullptr, RRF_RT_REG_SZ, &type, regPath, &sz) == ERROR_SUCCESS &&
        GetFileAttributesW(regPath) != INVALID_FILE_ATTRIBUTES) {
        return true;
    }
    std::wstring dll = camExeDir() + L"\\limitless_vcam_source.dll";
    if (GetFileAttributesW(dll.c_str()) == INVALID_FILE_ATTRIBUTES) {
        err = "virtual camera source DLL missing";
        return false;
    }
    DWORD code = 0;
    std::wstring args = L"register-vcam \"" + dll + L"\"";
    if (!runCamToolElevated(args, code, err)) {
        err = "virtual camera registration failed: " + err;
        return false;
    }
    llog("camera: registered virtual camera source DLL");
    return true;
}

static bool camEnsureShared(std::string& err) {
    if (g_camView && g_camMap) return true;
    CreateDirectoryW(L"C:\\ProgramData\\Limitless", nullptr);
    HANDLE hFile = CreateFileW(limitless_cam::kFrameFilePath, GENERIC_READ | GENERIC_WRITE,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        err = "camera shared file create failed (" + std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }
    LARGE_INTEGER sz{};
    sz.QuadPart = (LONGLONG)limitless_cam::kMappingBytes;
    SetFilePointerEx(hFile, sz, nullptr, FILE_BEGIN);
    SetEndOfFile(hFile);
    g_camMap = CreateFileMappingW(hFile, nullptr, PAGE_READWRITE, 0, (DWORD)limitless_cam::kMappingBytes, nullptr);
    CloseHandle(hFile);
    if (!g_camMap) {
        err = "camera shared memory failed (" + std::to_string((unsigned long)GetLastError()) + ")";
        return false;
    }
    g_camView = (uint8_t*)MapViewOfFile(g_camMap, FILE_MAP_ALL_ACCESS, 0, 0, limitless_cam::kMappingBytes);
    if (!g_camView) {
        err = "camera shared memory map failed";
        CloseHandle(g_camMap);
        g_camMap = nullptr;
        return false;
    }
    memset(g_camView, 0, limitless_cam::kMappingBytes);
    auto* hdr = (limitless_cam::SharedHeader*)g_camView;
    hdr->magic = limitless_cam::kMagic;
    hdr->version = limitless_cam::kVersion;
    hdr->width = limitless_cam::kWidth;
    hdr->height = limitless_cam::kHeight;
    hdr->format = limitless_cam::kFormatNv12;
    hdr->active = 0;
    return true;
}

static void camDestroyShared() {
    if (g_camView) {
        auto* hdr = (limitless_cam::SharedHeader*)g_camView;
        std::atomic_ref<uint64_t> seq(hdr->seq);
        uint64_t s = seq.load(std::memory_order_relaxed);
        if ((s & 1ULL) == 0) {
            seq.store(s + 1, std::memory_order_relaxed);
            std::atomic_thread_fence(std::memory_order_release);
            hdr->active = 0;
            seq.store(s + 2, std::memory_order_release);
        }
        UnmapViewOfFile(g_camView);
        g_camView = nullptr;
    }
    if (g_camMap) { CloseHandle(g_camMap); g_camMap = nullptr; }
    DeleteFileW(limitless_cam::kFrameFilePath);
}

static bool camDecodeJpeg(IWICImagingFactory* fac, const uint8_t* data, UINT len, std::vector<uint8_t>& bgra, UINT& w, UINT& h) {
    ComPtr<IWICStream> stream;
    if (FAILED(fac->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromMemory((BYTE*)data, len))) return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(fac->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return false;
    if (FAILED(frame->GetSize(&w, &h)) || w < 16 || h < 16 || w > 4096 || h > 4096) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(fac->CreateFormatConverter(&conv))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    bgra.resize((size_t)w * h * 4);
    return SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)bgra.size(), bgra.data()));
}

static void camReaderThread(SOCKET s) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    ComPtr<IWICImagingFactory> fac;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac));
    std::vector<uint8_t> jpeg, bgra, nv12(limitless_cam::kFrameBytes);
    bool decodeErrorLogged = false;
    while (!g_camStop.load()) {
        uint8_t hdr[24];
        if (!recvAll(s, hdr, 24)) break;
        uint32_t len = getU32(hdr);
        uint64_t ts = getU64(hdr + 16);
        if (len == 0 || len > 8 * 1024 * 1024) break;
        jpeg.resize(len);
        if (!recvAll(s, jpeg.data(), len)) break;
        if (!fac) break;
        UINT jw = 0, jh = 0;
        if (!camDecodeJpeg(fac.Get(), jpeg.data(), len, bgra, jw, jh)) {
            if (!decodeErrorLogged) { decodeErrorLogged = true; llog("camera: JPEG decode failed (first frame ignored)"); }
            continue;
        }
        convertBgraToNv12(bgra.data(), (int)jw * 4, (int)jw, (int)jh, nv12.data(), limitless_cam::kWidth, limitless_cam::kHeight, limitless_cam::kHeight, 0);
        if (g_camView) {
            auto* sh = (limitless_cam::SharedHeader*)g_camView;
            std::atomic_ref<uint64_t> seq(sh->seq);
            uint64_t seqVal = seq.load(std::memory_order_relaxed);
            if ((seqVal & 1ULL) == 0) {
                seq.store(seqVal + 1, std::memory_order_relaxed); // odd: writer active
                std::atomic_thread_fence(std::memory_order_release);
                sh->timestampUs = ts ? ts : nowUs();
                sh->active = 1;
                memcpy(g_camView + limitless_cam::kHeaderBytes, nv12.data(), limitless_cam::kFrameBytes);
                seq.store(seqVal + 2, std::memory_order_release); // even: stable
            }
        }
        uint32_t cnt = g_camFrames.fetch_add(1) + 1;
        if (!g_camFirstFrame.exchange(true)) {
            llog("camera: first tablet frame decoded (" + std::to_string(jw) + "x" + std::to_string(jh) + " JPEG -> 1280x720 NV12)");
        } else if (cnt % 150 == 0) {
            llog("camera: frames=" + std::to_string(cnt));
        }
    }
    closesocket(s);
    fac.Reset();
    CoUninitialize();
    g_camReaderExit.store(true);
}

static bool camDisableLaptopWebcams(std::string& idsOut, std::string& err) {
    std::wstring tmp = camTempFile();
    DeleteFileW(tmp.c_str());
    DWORD code = 0;
    std::wstring args = L"disable \"" + tmp + L"\"";
    if (!runCamToolElevated(args, code, err)) return false;
    idsOut = camNormalizeIds(camReadFileAscii(tmp));
    DeleteFileW(tmp.c_str());
    llog("camera: disabled laptop webcam devices: " + (idsOut.empty() ? std::string("(none found)") : idsOut));
    return true;
}

static bool camEnableLaptopWebcams(const std::string& ids, const char* why) {
    if (ids.empty()) return true;
    std::wstring tmp = camTempFile();
    if (!camWriteFileAscii(tmp, ids + "\n")) return false;
    DWORD code = 0;
    std::string err;
    bool ok = runCamToolElevated(L"enable \"" + tmp + L"\"", code, err);
    DeleteFileW(tmp.c_str());
    llog(std::string("camera: re-enable laptop webcam(s) (") + why + ") " + (ok ? "ok" : ("failed: " + err)));
    return ok;
}

static void restoreStaleCameraOverrideOnStartup() {
    std::string ids = camReadBackup();
    if (ids.empty()) return;
    llog("camera: recovering laptop webcam state after previous exit");
    if (camEnableLaptopWebcams(ids, "startup recovery")) camClearBackup();
}

static bool camCreateVirtualCamera(std::string& err) {
    if (g_vcam) return true;
    if (!camEnsureRegistered(err)) return false;
    ComPtr<IMFVirtualCamera> vcam;
    HRESULT hr = MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, MFVirtualCameraLifetime_Session,
                                       MFVirtualCameraAccess_CurrentUser, L"Limitless Tablet Camera", kVCamClsid,
                                       nullptr, 0, &vcam);
    if (FAILED(hr) || !vcam) {
        char buf[64];
        snprintf(buf, sizeof(buf), "MFCreateVirtualCamera failed 0x%08lX", (unsigned long)hr);
        err = buf;
        return false;
    }
    hr = vcam->Start(nullptr);
    if (FAILED(hr)) {
        char buf[96];
        snprintf(buf, sizeof(buf), "virtual camera start failed 0x%08lX", (unsigned long)hr);
        err = buf;
        vcam->Remove();
        return false;
    }
    g_vcam = vcam;
    llog("camera: virtual camera 'Limitless Tablet Camera' started");
    return true;
}

static void camStopReader() {
    g_camStop.store(true);
    if (g_camSock != INVALID_SOCKET) shutdown(g_camSock, SD_BOTH);
    if (g_camThread.joinable()) g_camThread.join();
    g_camSock = INVALID_SOCKET;
    camDestroyShared();
}

static void stopCameraOverrideInner(const char* why) {
    bool was = g_camActive.load();
    g_camStop.store(true);
    if (g_camSock != INVALID_SOCKET) shutdown(g_camSock, SD_BOTH);
    if (g_camThread.joinable()) g_camThread.join();
    g_camSock = INVALID_SOCKET;
    camDestroyShared();
    if (g_vcam) {
        HRESULT hr = g_vcam->Remove();
        llog("camera: virtual camera removed hr=" + std::to_string((long)hr));
        g_vcam.Reset();
    }
    std::string ids = g_camDisabledBackup.empty() ? camReadBackup() : g_camDisabledBackup;
    if (!ids.empty()) {
        if (camEnableLaptopWebcams(ids, why)) {
            camClearBackup();
            g_camDisabledBackup.clear();
        }
    }
    g_camActive.store(false);
    if (was) {
        sendCameraState();
        llog(std::string("camera: override stopped (") + why + "); laptop webcam restored");
    }
}

static void stopCameraOverride(const char* why) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        std::lock_guard<std::mutex> lk(g_camApiMu);
        stopCameraOverrideInner(why);
    }
    if (SUCCEEDED(co)) CoUninitialize();
}

static bool startCameraOverrideInner(std::string& msg) {
    if (!g_app.connected.load()) { msg = "PC not connected"; return false; }
    sendCtrl(14, nullptr, 0); // ask tablet to show CAMERA permission prompt if needed
    SOCKET s = connectChannel(kPortCamera, 5, g_app.token.load(), 20);
    if (s == INVALID_SOCKET) { msg = "tablet camera channel failed"; return false; }
    DWORD to = 8000;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&to, sizeof(to));
    uint8_t cfg[16] = {};
    if (!recvAll(s, cfg, sizeof(cfg))) {
        closesocket(s);
        msg = "tablet camera unavailable (grant CAMERA permission on tablet, then try again)";
        return false;
    }
    uint32_t magic = getU32(cfg), cw = getU32(cfg + 4), ch = getU32(cfg + 8), fps = getU32(cfg + 12);
    if (magic != 0x43414D47u || cw < 160 || ch < 120 || cw > 4096 || ch > 4096 || fps < 1 || fps > 120) {
        closesocket(s);
        msg = "tablet camera bad config";
        return false;
    }
    llog("camera: tablet camera stream " + std::to_string(cw) + "x" + std::to_string(ch) + "@" + std::to_string(fps) + " JPEG");
    std::string err;
    if (!camEnsureShared(err)) {
        closesocket(s);
        msg = "camera override failed: " + err;
        return false;
    }
    g_camStop.store(false);
    g_camReaderExit.store(false);
    g_camFirstFrame.store(false);
    g_camFrames.store(0);
    g_camSock = s;
    g_camThread = std::thread(camReaderThread, s);
    for (int i = 0; i < 800 && !g_camFirstFrame.load() && !g_camReaderExit.load(); i++) Sleep(10);
    if (!g_camFirstFrame.load()) {
        camStopReader();
        msg = g_camReaderExit.load() ? "tablet camera stream ended" : "tablet camera timed out (no frames)";
        return false;
    }
    std::string ids;
    if (!camDisableLaptopWebcams(ids, err)) {
        camStopReader();
        msg = "camera override failed: " + err;
        return false;
    }
    g_camDisabledBackup = ids;
    if (!ids.empty()) camWriteBackup(ids);
    if (!camCreateVirtualCamera(err)) {
        camEnableLaptopWebcams(ids, "start cleanup");
        camClearBackup();
        g_camDisabledBackup.clear();
        camStopReader();
        msg = "camera override failed: " + err;
        return false;
    }
    g_camActive.store(true);
    sendCameraState();
    msg = "tablet camera active (laptop webcam disabled)";
    llog("camera: override active; virtual camera streaming to PC; laptop webcam disabled");
    llog("camera: note: tablet panel may temporarily drop to 60 Hz while camera is open (OEM camera policy); host target stays 120 Hz");
    return true;
}

static bool toggleCameraOverride(std::string& msg) {
    HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool ok = false;
    {
        std::lock_guard<std::mutex> lk(g_camApiMu);
        if (g_camActive.load()) {
            stopCameraOverrideInner("tablet toggle");
            msg = "tablet camera override off; laptop webcam restored";
            ok = true;
        } else {
            ok = startCameraOverrideInner(msg);
        }
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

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

struct TouchContactState {
    bool active = false;
    bool ignored = false;
    POINT start{};
    POINT cur{};
    uint64_t downNs = 0;
};

enum class TouchMode {
    Idle,
    SinglePending,
    SingleDrag,
    SingleLong,
    TwoPending,
    TwoPan,
    TwoPinch,
    ThreePending,
    FourPending,
    Fired
};

struct TouchEngineState {
    TouchContactState contacts[32];
    TouchMode mode = TouchMode::Idle;
    int primaryId = -1;
    double dpiScale = 1.75;

    POINT singleStart{};
    POINT singleCur{};
    uint64_t singleDownNs = 0;
    uint64_t longPressDeadlineNs = 0;
    int edgeKind = 0; // 0 none, 1 left, 2 right, 3 bottom

    POINT twoStartCentroid{};
    POINT twoLastCentroid{};
    double twoStartDist = 1.0;
    double twoLastDist = 1.0;
    double twoMaxMove = 0.0;
    double twoMaxRatioDev = 0.0;
    uint64_t twoDownNs = 0;
    double twoVelX = 0.0; // screen px / ms
    double twoVelY = 0.0;
    uint64_t twoLastMoveNs = 0;
    double wheelAccumX = 0.0;
    double wheelAccumY = 0.0;
    double zoomAccum = 0.0;
    double zoomLastLog = 0.0;

    POINT multiStartCentroid{};
    POINT multiLastCentroid{};
    double multiMaxMove = 0.0;
    uint64_t multiDownNs = 0;

    bool pendingTap = false;
    POINT pendingTapPoint{};
    uint64_t pendingTapStartNs = 0;
    int pendingTapKind = 0; // 2 right-click, 3 search, 4 notifications

    bool inertiaActive = false;
    double inertiaAccumY = 0.0;
    double inertiaAccumX = 0.0;
    double inertiaVelY = 0.0; // wheel units / ms
    double inertiaVelX = 0.0;
    uint64_t inertiaLastNs = 0;
    POINT inertiaAnchor{};

    // Mouse-left drag button held by the engine.
    bool mouseDown = false;

    // Locked-away synthetic touch pointer path (cursor/clip untouched).
    bool synthDown = false;
    int synthPointerId = -1;
    bool synthDeviceTried = false;
    bool synthFailureLogged = false;
    bool synthActiveLogged = false;
    HSYNTHETICPOINTERDEVICE synthDev = nullptr;
    POINT synthLast{};
    POINT synthStart{};
    uint64_t synthStartNs = 0;
    bool synthMoved = false;
};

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
    bool disabled = false;
    bool injectFailLogged = false;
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
static TouchEngineState g_touchEngine;
static std::mutex g_touchQueueMu;
static std::deque<TouchFrame> g_touchQueue;
static HANDLE g_touchWakeEvent = nullptr;
static HANDLE g_creditWake = nullptr;
static std::atomic<bool> g_touchDown{false};

// Tablet taskbar activation handoff from the touch thread (display-locked synthetic pointer path).
static std::atomic<uint64_t> g_tbInputEpoch{0};
static std::atomic<uint64_t> g_tbTouchArmMs{0};
static std::atomic<uint64_t> g_tbTouchArmEpoch{0};
static std::atomic<uintptr_t> g_tbTouchArmFg{0};
static bool pointOnTabletTaskbar(POINT pt);
static void armTabletTaskbarFromTouch(POINT pt) {
    g_tbTouchArmEpoch.store(g_tbInputEpoch.load(std::memory_order_acquire), std::memory_order_relaxed);
    g_tbTouchArmFg.store((uintptr_t)GetForegroundWindow(), std::memory_order_relaxed);
    g_tbTouchArmMs.store(GetTickCount64(), std::memory_order_release);
}

static constexpr uint64_t kTouchLongPressNs = 500000000ULL;
static constexpr uint64_t kTouchTapMaxNs = 420000000ULL;
static constexpr double kTouchTapSlopDip = 5.0;
static constexpr double kTouchPanSlopDip = 6.0;
static constexpr double kTouchPinchRatio = 0.08;
static constexpr double kTouchEdgeZoneDip = 12.0;
static constexpr double kTouchEdgeTriggerDip = 22.0;
static constexpr double kTouchSwipeThresholdDip = 32.0;
static constexpr double kNativePanSlopDip = 3.0;  // responsive native touch pan/pinch intent
static constexpr double kNativePinchRatio = 0.04; // start native pinch after 4% finger span change

static bool touchAnyActiveLocked(const TouchEngineState& s) {
    for (int i = 0; i < 32; i++) if (s.contacts[i].active) return true;
    return false;
}
static int touchTrackedIdsLocked(const TouchEngineState& s, int* out, int maxN) {
    int n = 0;
    for (int i = 0; i < 32; i++) {
        const auto& c = s.contacts[i];
        if (!c.active || c.ignored) continue;
        if (out && n < maxN) out[n] = i;
        n++;
    }
    return n;
}
static void touchRefreshDownFlagLocked() {
    const auto& s = g_touchEngine;
    bool any = touchAnyActiveLocked(s) || s.mouseDown || s.synthDown || nativeAnyActiveLocked();
    g_touchDown.store(any);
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

static POINTER_TYPE_INFO makeSyntheticTouchEx(POINT pt, DWORD flags, UINT32 pointerId, bool primary, UINT32 pressure) {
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

static POINTER_TYPE_INFO makeSyntheticTouch(POINT pt, bool down, bool update) {
    DWORD flags = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT |
                  (down ? POINTER_FLAG_DOWN : (update ? POINTER_FLAG_UPDATE : POINTER_FLAG_UP));
    return makeSyntheticTouchEx(pt, flags, 1, true, (down || update) ? 32000 : 0);
}

static bool ensureSyntheticTouchDeviceLocked() {
    auto& s = g_touchEngine;
    if (s.synthDev) return true;
    if (s.synthDeviceTried) return false;
    s.synthDeviceTried = true;
    s.synthDev = CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE);
    if (!s.synthDev) {
        llog("touch: CreateSyntheticPointerDevice failed (err=" + std::to_string(GetLastError()) +
             "); falling back to legacy mouse/wheel touch gestures");
    }
    return s.synthDev != nullptr;
}

// Caller must hold g_dlMu + g_touchMu; returns false when the injection failed.
static bool injectSyntheticTouchLocked(POINT pt, bool down, bool update) {
    auto& s = g_touchEngine;
    if (!s.synthDev) return false;
    POINTER_TYPE_INFO ti = makeSyntheticTouch(pt, down, update);
    if (!InjectSyntheticPointerInput(s.synthDev, &ti, 1)) {
        if (!s.synthFailureLogged) {
            s.synthFailureLogged = true;
            llog("touch: InjectSyntheticPointerInput failed (err=" + std::to_string(GetLastError()) + ")");
        }
        return false;
    }
    s.synthFailureLogged = false;
    return true;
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

static void touchSendWheel(int deltaY, int deltaX) {
    if (deltaY == 0 && deltaX == 0) return;
    INPUT in[2]{};
    UINT n = 0;
    if (deltaY != 0) {
        in[n].type = INPUT_MOUSE;
        in[n].mi.dwFlags = MOUSEEVENTF_WHEEL;
        in[n].mi.mouseData = (DWORD)(LONG)deltaY;
        n++;
    }
    if (deltaX != 0) {
        in[n].type = INPUT_MOUSE;
        in[n].mi.dwFlags = MOUSEEVENTF_HWHEEL;
        in[n].mi.mouseData = (DWORD)(LONG)deltaX;
        n++;
    }
    SendInput(n, in, sizeof(INPUT));
}

static void touchSendCtrlWheel(int units) {
    if (units == 0) return;
    INPUT in[3]{};
    in[0].type = INPUT_KEYBOARD;
    in[0].ki.wVk = VK_CONTROL;
    in[1].type = INPUT_MOUSE;
    in[1].mi.dwFlags = MOUSEEVENTF_WHEEL;
    in[1].mi.mouseData = (DWORD)(LONG)units;
    in[1].mi.dwExtraInfo = 0x4C544D4C; // LIMITLESS gesture marker (ignored by apps)
    in[2].type = INPUT_KEYBOARD;
    in[2].ki.wVk = VK_CONTROL;
    in[2].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(3, in, sizeof(INPUT));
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

static void touchSendLeftDownLocked(TouchEngineState& s, POINT pt) {
    if (g_clickPhase != 0 || !g_clickQueue.empty()) cancelPendingClicksLocked();
    SetCursorPos(pt.x, pt.y);
    if (!s.mouseDown) {
        INPUT in{};
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
        SendInput(1, &in, sizeof(INPUT));
        s.mouseDown = true;
    }
}

static void touchSendLeftUpLocked(TouchEngineState& s) {
    if (!s.mouseDown) return;
    INPUT in{};
    in.type = INPUT_MOUSE;
    in.mi.dwFlags = MOUSEEVENTF_LEFTUP;
    SendInput(1, &in, sizeof(INPUT));
    s.mouseDown = false;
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
    if (!g_touchEngine.synthDev) return false;
    if (!InjectSyntheticPointerInput(g_touchEngine.synthDev, infos, (UINT32)count)) {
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
    if (n.mode == NativeTouchMode::MultiPending3) {
        if (vertical) {
            if (dy < 0) {
                touchSendKeyCombo({VK_LWIN, VK_TAB});
                llog("touch gesture: three-finger swipe up -> task view");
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
    POINT rightPt = n.pendingRightClickPt;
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
    DWORD flags = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UP;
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
        pt, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_PRIMARY | POINTER_FLAG_UP, 1, true, 0);
    if (!g_touchEngine.synthDev) return;
    if (!InjectSyntheticPointerInput(g_touchEngine.synthDev, &down, 1)) return;
    InjectSyntheticPointerInput(g_touchEngine.synthDev, &up, 1);
    llog("touch gesture: tap (native touch)");
}

static void nativeTouchTickLocked(uint64_t now) {
    auto& n = g_nativeTouch;
    if (n.mode == NativeTouchMode::SinglePending && n.primaryId >= 0 && n.primaryId < 32) {
        auto& c = n.contacts[n.primaryId];
        if (c.active && now >= n.singleDownNs + kTouchLongPressNs) {
            POINT pt = c.start;
            n.mode = NativeTouchMode::WaitUp;
            touchSendMouseClick(pt, true);
            llog("touch gesture: long-press -> right click");
            touchRefreshDownFlagLocked();
        }
    }
}

static bool nativeTouchProcessFrameLocked(const TouchFrame& f, uint64_t now) {
    auto& n = g_nativeTouch;
    if (n.disabled) return false;
    if (!ensureSyntheticTouchDeviceLocked()) {
        n.disabled = true;
        return false;
    }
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
        g_tbInputEpoch.fetch_add(1, std::memory_order_acq_rel);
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
                n.mode = NativeTouchMode::SinglePending;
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
                    POINT startPt = n.contacts[id].start;
                    // Arm before the native tap so the taskbar activation handoff still sees the old
                    // foreground window; the shell may switch focus before InjectSyntheticPointerInput returns.
                    if (pointOnTabletTaskbar(startPt)) armTabletTaskbarFromTouch(startPt);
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
    auto& s = g_touchEngine;
    nativeReleaseAllLocked();
    touchSendLeftUpLocked(s);
    cancelPendingClicksLocked();
    if (s.synthDown) {
        injectSyntheticTouchLocked(s.synthLast, false, false);
        s.synthDown = false;
        s.synthPointerId = -1;
    }
    s.synthMoved = false;
    for (int i = 0; i < 32; i++) s.contacts[i] = TouchContactState{};
    s.mode = TouchMode::Idle;
    s.primaryId = -1;
    s.edgeKind = 0;
    s.pendingTap = false;
    s.inertiaActive = false;
    s.mouseDown = false;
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


static int touchEdgeKindAt(const TouchEngineState& s, POINT pt) {
    int l = g_geo.capL.load(), t = g_geo.capT.load(), r = g_geo.capR.load(), b = g_geo.capB.load();
    if (r <= l || b <= t) return 0;
    double z = kTouchEdgeZoneDip * s.dpiScale;
    if ((double)pt.x >= (double)r - z) return 2; // right edge -> notifications
    if ((double)pt.x <= (double)l + z) return 1; // left edge -> widgets
    if ((double)pt.y >= (double)b - z) return 3; // bottom edge -> start/taskbar
    return 0;
}

static void touchEmitPanDeltaLocked(TouchEngineState& s, double screenDx, double screenDy) {
    const double unitsPerPx = 1.2 / std::max(0.5, s.dpiScale);
    s.wheelAccumY += screenDy * unitsPerPx;
    s.wheelAccumX += -screenDx * unitsPerPx;
    int dy = (int)std::trunc(s.wheelAccumY);
    int dx = (int)std::trunc(s.wheelAccumX);
    if (dy != 0) s.wheelAccumY -= (double)dy;
    if (dx != 0) s.wheelAccumX -= (double)dx;
    if (dy != 0 || dx != 0) touchSendWheel(dy, dx);
}

static void touchEmitPinchRatioLocked(TouchEngineState& s, double ratio) {
    double lg = std::log(std::max(0.05, ratio));
    double d = (lg - s.zoomLastLog) * 1200.0;
    s.zoomLastLog = lg;
    s.zoomAccum += d;
    int units = (int)std::trunc(s.zoomAccum);
    if (units != 0) {
        s.zoomAccum -= (double)units;
        touchSendCtrlWheel(units);
    }
}

static void touchStartInertiaLocked(TouchEngineState& s, uint64_t now) {
    double speed = std::hypot(s.twoVelX, s.twoVelY); // px/ms
    if (speed < 0.12) return;
    const double unitsPerPx = 1.2 / std::max(0.5, s.dpiScale);
    s.inertiaVelY = s.twoVelY * unitsPerPx;
    s.inertiaVelX = -s.twoVelX * unitsPerPx;
    double sp = std::hypot(s.inertiaVelY, s.inertiaVelX);
    if (sp > 10.0) {
        s.inertiaVelY *= 10.0 / sp;
        s.inertiaVelX *= 10.0 / sp;
    }
    s.inertiaAccumY = 0.0;
    s.inertiaAccumX = 0.0;
    s.inertiaLastNs = now;
    s.inertiaAnchor = s.twoLastCentroid;
    s.inertiaActive = true;
}

static void touchInertiaTickLocked(TouchEngineState& s, uint64_t now) {
    if (!s.inertiaActive) return;
    if (now <= s.inertiaLastNs) return;
    double dtMs = (double)(now - s.inertiaLastNs) / 1e6;
    if (dtMs > 40.0) dtMs = 40.0;
    s.inertiaLastNs = now;
    s.inertiaAccumY += s.inertiaVelY * dtMs;
    s.inertiaAccumX += s.inertiaVelX * dtMs;
    int dy = (int)std::trunc(s.inertiaAccumY);
    int dx = (int)std::trunc(s.inertiaAccumX);
    if (dy != 0) s.inertiaAccumY -= (double)dy;
    if (dx != 0) s.inertiaAccumX -= (double)dx;
    if (dy != 0 || dx != 0) touchSendWheel(dy, dx);
    double decay = std::exp(-dtMs / 260.0);
    s.inertiaVelY *= decay;
    s.inertiaVelX *= decay;
    if (std::hypot(s.inertiaVelY, s.inertiaVelX) < 0.03) s.inertiaActive = false;
}

static void touchFinishFiredLocked(TouchEngineState& s, uint64_t now) {
    if (s.pendingTap) {
        if (now >= s.pendingTapStartNs && now - s.pendingTapStartNs <= kTouchTapMaxNs + 120000000ULL) {
            if (s.pendingTapKind == 2) {
                touchSendMouseClick(s.pendingTapPoint, true);
                llog("touch gesture: two-finger tap -> right click");
            } else if (s.pendingTapKind == 3) {
                touchSendKeyCombo({VK_LWIN, 'S'});
                llog("touch gesture: three-finger tap -> search");
            } else if (s.pendingTapKind == 4) {
                touchSendKeyCombo({VK_LWIN, 'N'});
                llog("touch gesture: four-finger tap -> notifications");
            }
        }
    }
    s.pendingTap = false;
    s.mode = TouchMode::Idle;
    s.primaryId = -1;
    s.edgeKind = 0;
    touchRefreshDownFlagLocked();
}

static void touchBeginTwoFingerLocked(TouchEngineState& s, uint64_t now) {
    int ids[2];
    if (touchTrackedIdsLocked(s, ids, 2) != 2) return;
    const POINT& a = s.contacts[ids[0]].cur;
    const POINT& b = s.contacts[ids[1]].cur;
    POINT ctr{(a.x + b.x) / 2, (a.y + b.y) / 2};
    double dist = std::max(1.0, std::hypot((double)b.x - a.x, (double)b.y - a.y));
    s.mode = TouchMode::TwoPending;
    s.twoStartCentroid = s.twoLastCentroid = ctr;
    s.twoStartDist = s.twoLastDist = dist;
    s.twoMaxMove = 0.0;
    s.twoMaxRatioDev = 0.0;
    s.twoDownNs = now;
    s.twoLastMoveNs = now;
    s.twoVelX = s.twoVelY = 0.0;
    s.wheelAccumX = s.wheelAccumY = 0.0;
    s.zoomAccum = 0.0;
    s.zoomLastLog = 0.0;
    s.edgeKind = 0;
    SetCursorPos(ctr.x, ctr.y); // wheel/zoom target window under the gesture centroid
}

static void touchBeginMultiFingerLocked(TouchEngineState& s, uint64_t now, TouchMode mode) {
    int ids[4];
    int n = touchTrackedIdsLocked(s, ids, 4);
    if (n <= 0) return;
    long sx = 0, sy = 0;
    for (int i = 0; i < n && i < 4; i++) {
        sx += s.contacts[ids[i]].cur.x;
        sy += s.contacts[ids[i]].cur.y;
    }
    POINT ctr{(LONG)(sx / n), (LONG)(sy / n)};
    s.mode = mode;
    s.multiStartCentroid = s.multiLastCentroid = ctr;
    s.multiMaxMove = 0.0;
    s.multiDownNs = now;
}

static void touchFireEdgeLocked(TouchEngineState& s, int edge, uint64_t now) {
    s.mode = TouchMode::Fired;
    s.pendingTap = false;
    s.edgeKind = 0;
    if (edge == 2) {
        touchSendKeyCombo({VK_LWIN, 'N'});
        llog("touch gesture: edge swipe right -> notifications");
    } else if (edge == 1) {
        touchSendKeyCombo({VK_LWIN, 'W'});
        llog("touch gesture: edge swipe left -> widgets");
    } else if (edge == 3) {
        touchSendKeyCombo({VK_LWIN});
        llog("touch gesture: edge swipe bottom -> start");
    }
    touchRefreshDownFlagLocked();
}

static void touchUpdateSinglePendingMoveLocked(TouchEngineState& s, uint64_t now) {
    if (s.primaryId < 0) return;
    POINT cur = s.contacts[s.primaryId].cur;
    s.singleCur = cur;
    double dx = (double)cur.x - s.singleStart.x;
    double dy = (double)cur.y - s.singleStart.y;
    double dist = std::hypot(dx, dy);
    double slop = kTouchTapSlopDip * s.dpiScale;
    if (s.edgeKind != 0) {
        double inward = 0.0, other = 0.0;
        if (s.edgeKind == 2) { inward = -dx; other = dy; }
        else if (s.edgeKind == 1) { inward = dx; other = dy; }
        else if (s.edgeKind == 3) { inward = -dy; other = dx; }
        double trigger = kTouchEdgeTriggerDip * s.dpiScale;
        if (inward >= trigger && inward >= std::abs(other) * 0.9) {
            int edge = s.edgeKind;
            touchFireEdgeLocked(s, edge, now);
            return;
        }
        // Keep waiting for inward edge swipe while motion is mostly inward; otherwise allow drag.
        bool mostlyInward = inward > 0.0 && std::abs(other) <= inward * 1.2 + slop;
        if (mostlyInward) return;
        s.edgeKind = 0;
    }
    if (dist >= slop) {
        s.mode = TouchMode::SingleDrag;
        s.edgeKind = 0;
        touchSendLeftDownLocked(s, s.singleStart);
        SetCursorPos(cur.x, cur.y);
    }
}

static void touchUpdateTwoMoveLocked(TouchEngineState& s, uint64_t now) {
    int ids[4];
    if (touchTrackedIdsLocked(s, ids, 4) != 2) return;
    const POINT& a = s.contacts[ids[0]].cur;
    const POINT& b = s.contacts[ids[1]].cur;
    POINT ctr{(a.x + b.x) / 2, (a.y + b.y) / 2};
    double dist = std::max(1.0, std::hypot((double)b.x - a.x, (double)b.y - a.y));
    if (s.mode == TouchMode::TwoPending) {
        double move = std::hypot((double)ctr.x - s.twoStartCentroid.x, (double)ctr.y - s.twoStartCentroid.y);
        double ratio = dist / s.twoStartDist;
        double dev = std::fabs(ratio - 1.0);
        if (move > s.twoMaxMove) s.twoMaxMove = move;
        if (dev > s.twoMaxRatioDev) s.twoMaxRatioDev = dev;
        s.twoLastCentroid = ctr;
        s.twoLastDist = dist;
        double deltaDist = std::fabs(dist - s.twoStartDist);
        if (dev >= kTouchPinchRatio && deltaDist >= move * 0.9) {
            s.mode = TouchMode::TwoPinch;
            s.zoomAccum = 0.0;
            s.zoomLastLog = 0.0;
            s.twoLastCentroid = ctr;
            s.twoLastDist = dist;
            s.twoLastMoveNs = now;
            llog("touch gesture: two-finger pinch zoom");
        } else if (move >= kTouchPanSlopDip * s.dpiScale) {
            s.mode = TouchMode::TwoPan;
            s.twoLastCentroid = ctr;
            s.twoLastDist = dist;
            s.twoLastMoveNs = now;
            s.twoVelX = s.twoVelY = 0.0;
            s.wheelAccumX = s.wheelAccumY = 0.0;
            llog("touch gesture: two-finger pan/scroll");
        }
        return;
    }
    if (s.mode == TouchMode::TwoPan) {
        double dx = (double)ctr.x - s.twoLastCentroid.x;
        double dy = (double)ctr.y - s.twoLastCentroid.y;
        if (s.twoLastMoveNs && now > s.twoLastMoveNs) {
            double dtMs = (double)(now - s.twoLastMoveNs) / 1e6;
            if (dtMs > 0.5 && dtMs < 100.0) {
                double vx = dx / dtMs;
                double vy = dy / dtMs;
                s.twoVelX = s.twoVelX * 0.65 + vx * 0.35;
                s.twoVelY = s.twoVelY * 0.65 + vy * 0.35;
            }
        }
        s.twoLastMoveNs = now;
        s.twoLastCentroid = ctr;
        s.twoLastDist = dist;
        touchEmitPanDeltaLocked(s, dx, dy);
        return;
    }
    if (s.mode == TouchMode::TwoPinch) {
        double ratio = dist / s.twoStartDist;
        touchEmitPinchRatioLocked(s, ratio);
        s.twoLastCentroid = ctr;
        s.twoLastDist = dist;
        s.twoLastMoveNs = now;
    }
}

static void touchUpdateMultiMoveLocked(TouchEngineState& s, uint64_t now) {
    int ids[4];
    int n = touchTrackedIdsLocked(s, ids, 4);
    int need = (s.mode == TouchMode::ThreePending) ? 3 : (s.mode == TouchMode::FourPending ? 4 : 0);
    if (need == 0 || n != need) return;
    long sx = 0, sy = 0;
    for (int i = 0; i < n; i++) {
        sx += s.contacts[ids[i]].cur.x;
        sy += s.contacts[ids[i]].cur.y;
    }
    POINT ctr{(LONG)(sx / n), (LONG)(sy / n)};
    double dx = (double)ctr.x - s.multiStartCentroid.x;
    double dy = (double)ctr.y - s.multiStartCentroid.y;
    double move = std::hypot(dx, dy);
    if (move > s.multiMaxMove) s.multiMaxMove = move;
    s.multiLastCentroid = ctr;
    double swipe = kTouchSwipeThresholdDip * s.dpiScale;
    if (std::max(std::abs(dx), std::abs(dy)) < swipe) return;
    bool horizontal = std::abs(dx) >= std::abs(dy) * 1.15;
    bool vertical = std::abs(dy) >= std::abs(dx) * 1.15;
    if (!horizontal && !vertical) return;
    if (s.mode == TouchMode::ThreePending) {
        if (vertical) {
            if (dy < 0) {
                touchSendKeyCombo({VK_LWIN, VK_TAB});
                llog("touch gesture: three-finger swipe up -> task view");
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
        s.mode = TouchMode::Fired;
        s.pendingTap = false;
        s.edgeKind = 0;
        touchRefreshDownFlagLocked();
        return;
    }
    if (s.mode == TouchMode::FourPending) {
        if (!horizontal) return; // 4-finger vertical swipes are not system-standard here
        if (dx < 0) {
            touchSendKeyCombo({VK_LWIN, VK_CONTROL, VK_RIGHT});
            llog("touch gesture: four-finger swipe left -> next desktop");
        } else {
            touchSendKeyCombo({VK_LWIN, VK_CONTROL, VK_LEFT});
            llog("touch gesture: four-finger swipe right -> previous desktop");
        }
        s.mode = TouchMode::Fired;
        s.pendingTap = false;
        s.edgeKind = 0;
        touchRefreshDownFlagLocked();
    }
}

static void touchProcessLockedAwayFrameLocked(const TouchFrame& f, uint64_t now) {
    auto& s = g_touchEngine;
    auto findMapped = [&](int id, POINT& out) -> bool {
        for (int i = 0; i < f.count && i < 10; i++) {
            if (f.pts[i].id != id) continue;
            return touchMapPoint(f.pts[i].x, f.pts[i].y, out);
        }
        return false;
    };
    POINT pt{};
    if (f.event == 1) {
        if (s.synthDown) return; // preserve single-touch synthetic behavior; ignore extra fingers
        if (!findMapped(f.changedId, pt)) return;
        if (!ensureSyntheticTouchDeviceLocked()) return;
        if (!s.synthActiveLogged) {
            s.synthActiveLogged = true;
            llog("touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)");
        }
        s.synthLast = pt;
        s.synthPointerId = f.changedId;
        if (injectSyntheticTouchLocked(s.synthLast, true, false)) {
            s.synthDown = true;
            s.synthStart = pt;
            s.synthStartNs = now;
            s.synthMoved = false;
            g_tbInputEpoch.fetch_add(1, std::memory_order_acq_rel);
        }
        touchRefreshDownFlagLocked();
        return;
    }
    if (f.event == 0) {
        if (s.synthDown && findMapped(s.synthPointerId, pt)) {
            s.synthLast = pt;
            if (std::abs(pt.x - s.synthStart.x) > 12 || std::abs(pt.y - s.synthStart.y) > 12) s.synthMoved = true;
            injectSyntheticTouchLocked(s.synthLast, false, true);
        }
        return;
    }
    if (f.event == 2) {
        if (s.synthDown && f.changedId == s.synthPointerId) {
            if (findMapped(f.changedId, pt)) s.synthLast = pt;
            injectSyntheticTouchLocked(s.synthLast, false, false);
            bool tap = !s.synthMoved && now >= s.synthStartNs && now - s.synthStartNs <= kTouchTapMaxNs;
            POINT tapPt = s.synthLast;
            s.synthDown = false;
            s.synthPointerId = -1;
            s.synthMoved = false;
            touchRefreshDownFlagLocked();
            if (tap && pointOnTabletTaskbar(tapPt)) armTabletTaskbarFromTouch(tapPt);
        }
        return;
    }
    if (f.event == 3) {
        if (s.synthDown) {
            injectSyntheticTouchLocked(s.synthLast, false, false);
            s.synthDown = false;
            s.synthPointerId = -1;
            s.synthMoved = false;
        }
        touchRefreshDownFlagLocked();
    }
}

static void touchProcessLegacyFrameLocked(const TouchFrame& f, uint64_t now) {
    auto& s = g_touchEngine;
    bool lockedAway = g_dl.active && g_dl.kind != 2;
    if (lockedAway) {
        touchProcessLockedAwayFrameLocked(f, now);
        return;
    }
    // A new contact interrupts any kinetic scroll.
    if (f.event == 1 && s.inertiaActive) s.inertiaActive = false;

    POINT mapped[10]{};
    bool mappedOk[10]{};
    for (int i = 0; i < f.count && i < 10; i++) {
        int id = f.pts[i].id;
        if (id < 0 || id >= 32) continue;
        POINT pt{};
        if (!touchMapPoint(f.pts[i].x, f.pts[i].y, pt)) continue;
        bool ok = true;
        if (g_dl.active && g_dl.kind == 2) {
            ok = pt.x >= g_dl.rect.left && pt.x < g_dl.rect.right && pt.y >= g_dl.rect.top && pt.y < g_dl.rect.bottom;
        }
        mapped[i] = pt;
        mappedOk[i] = ok;
        if (s.contacts[id].active && ok) s.contacts[id].cur = pt;
    }
    auto findMapped = [&](int id, POINT& out) -> bool {
        if (id < 0 || id >= 32) return false;
        for (int i = 0; i < f.count && i < 10; i++) {
            if (f.pts[i].id == id && mappedOk[i]) { out = mapped[i]; return true; }
        }
        return false;
    };

    if (f.event == 3) {
        releaseInjectedTouchLocked();
        return;
    }

    if (f.event == 1) {
        int id = f.changedId;
        POINT pt{};
        if (id < 0 || id >= 32 || s.contacts[id].active || !findMapped(id, pt)) return;
        g_tbInputEpoch.fetch_add(1, std::memory_order_acq_rel);
        bool first = !touchAnyActiveLocked(s);
        TouchContactState& c = s.contacts[id];
        c = TouchContactState{};
        c.active = true;
        c.ignored = !first;
        c.start = c.cur = pt;
        c.downNs = now;
        if (first) {
            s.primaryId = id;
            s.dpiScale = touchDpiScaleAt(pt);
            s.inertiaActive = false;
            SetCursorPos(pt.x, pt.y);
            s.mode = TouchMode::SinglePending;
            s.singleStart = s.singleCur = pt;
            s.singleDownNs = now;
            s.longPressDeadlineNs = now + kTouchLongPressNs;
            s.edgeKind = touchEdgeKindAt(s, pt);
            s.pendingTap = false;
            touchRefreshDownFlagLocked();
            return;
        }
        int before = touchTrackedIdsLocked(s, nullptr, 0);
        if (s.mode == TouchMode::SinglePending && before == 1) {
            c.ignored = false;
            s.edgeKind = 0;
            s.pendingTap = false;
            touchBeginTwoFingerLocked(s, now);
            touchRefreshDownFlagLocked();
            return;
        }
        if (s.mode == TouchMode::TwoPending && before == 2) {
            c.ignored = false;
            touchBeginMultiFingerLocked(s, now, TouchMode::ThreePending);
            touchRefreshDownFlagLocked();
            return;
        }
        if (s.mode == TouchMode::ThreePending && before == 3) {
            c.ignored = false;
            touchBeginMultiFingerLocked(s, now, TouchMode::FourPending);
            touchRefreshDownFlagLocked();
            return;
        }
        touchRefreshDownFlagLocked();
        return;
    }

    if (f.event == 0) {
        switch (s.mode) {
            case TouchMode::SinglePending:
                if (s.primaryId >= 0) touchUpdateSinglePendingMoveLocked(s, now);
                break;
            case TouchMode::SingleDrag:
                if (s.primaryId >= 0 && s.contacts[s.primaryId].active) {
                    POINT cur = s.contacts[s.primaryId].cur;
                    s.singleCur = cur;
                    SetCursorPos(cur.x, cur.y);
                }
                break;
            case TouchMode::TwoPending:
            case TouchMode::TwoPan:
            case TouchMode::TwoPinch:
                touchUpdateTwoMoveLocked(s, now);
                break;
            case TouchMode::ThreePending:
            case TouchMode::FourPending:
                touchUpdateMultiMoveLocked(s, now);
                break;
            default:
                break;
        }
        return;
    }

    if (f.event == 2) {
        int id = f.changedId;
        if (id < 0 || id >= 32 || !s.contacts[id].active) return;
        POINT pt{};
        if (findMapped(id, pt)) s.contacts[id].cur = pt;
        const TouchContactState lifting = s.contacts[id];
        if (lifting.ignored) {
            s.contacts[id] = TouchContactState{};
            if (!touchAnyActiveLocked(s)) {
                if (s.mode == TouchMode::Fired) touchFinishFiredLocked(s, now);
                else {
                    s.mode = TouchMode::Idle;
                    s.primaryId = -1;
                    s.edgeKind = 0;
                    s.pendingTap = false;
                    touchRefreshDownFlagLocked();
                }
            } else {
                touchRefreshDownFlagLocked();
            }
            return;
        }
        switch (s.mode) {
            case TouchMode::SinglePending: {
                if (id != s.primaryId) break;
                POINT clickPt = s.contacts[id].cur;
                touchSendMouseClick(clickPt, false);
                s.contacts[id] = TouchContactState{};
                s.pendingTap = false;
                if (touchAnyActiveLocked(s)) {
                    for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                    s.mode = TouchMode::Fired;
                } else {
                    s.mode = TouchMode::Idle;
                    s.primaryId = -1;
                }
                s.edgeKind = 0;
                touchRefreshDownFlagLocked();
                return;
            }
            case TouchMode::SingleDrag: {
                if (id == s.primaryId) {
                    SetCursorPos(lifting.cur.x, lifting.cur.y);
                    touchSendLeftUpLocked(s);
                    s.contacts[id] = TouchContactState{};
                    if (touchAnyActiveLocked(s)) {
                        for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                        s.mode = TouchMode::Fired;
                        s.pendingTap = false;
                    } else {
                        s.mode = TouchMode::Idle;
                        s.primaryId = -1;
                    }
                    s.edgeKind = 0;
                    touchRefreshDownFlagLocked();
                }
                return;
            }
            case TouchMode::SingleLong: {
                s.contacts[id] = TouchContactState{};
                if (touchAnyActiveLocked(s)) {
                    for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                    s.mode = TouchMode::Fired;
                    s.pendingTap = false;
                } else {
                    s.mode = TouchMode::Idle;
                    s.primaryId = -1;
                }
                s.edgeKind = 0;
                touchRefreshDownFlagLocked();
                return;
            }
            case TouchMode::TwoPending: {
                // Update sample/final movement before deciding tap.
                touchUpdateTwoMoveLocked(s, now);
                if (s.mode != TouchMode::TwoPending) {
                    // The final up sample crossed the pan/pinch slop: commit as a gesture, never a tap.
                    if (s.mode == TouchMode::TwoPan) touchStartInertiaLocked(s, now);
                    s.contacts[id] = TouchContactState{};
                    for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                    s.pendingTap = false;
                    s.mode = TouchMode::Fired;
                    if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                    touchRefreshDownFlagLocked();
                    return;
                }
                POINT ctr = s.twoLastCentroid;
                double tapSlop = kTouchTapSlopDip * s.dpiScale;
                bool cand = (now >= s.twoDownNs && now - s.twoDownNs <= kTouchTapMaxNs &&
                             s.twoMaxMove <= tapSlop * 1.6 && s.twoMaxRatioDev <= kTouchPinchRatio);
                s.contacts[id] = TouchContactState{};
                for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                s.pendingTap = cand;
                s.pendingTapPoint = ctr;
                s.pendingTapStartNs = s.twoDownNs;
                s.pendingTapKind = 2;
                s.mode = TouchMode::Fired;
                if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                touchRefreshDownFlagLocked();
                return;
            }
            case TouchMode::TwoPan:
            case TouchMode::TwoPinch: {
                touchUpdateTwoMoveLocked(s, now);
                if (s.mode == TouchMode::TwoPan) touchStartInertiaLocked(s, now);
                s.contacts[id] = TouchContactState{};
                for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                s.pendingTap = false;
                s.mode = TouchMode::Fired;
                if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                touchRefreshDownFlagLocked();
                return;
            }
            case TouchMode::ThreePending:
            case TouchMode::FourPending: {
                touchUpdateMultiMoveLocked(s, now);
                if (s.mode == TouchMode::Fired) {
                    // A swipe fired during this final sample; remove the lifting contact and drain.
                    s.contacts[id] = TouchContactState{};
                    for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                    if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                    touchRefreshDownFlagLocked();
                    return;
                }
                int kind = (s.mode == TouchMode::ThreePending) ? 3 : 4;
                double tapSlop = kTouchTapSlopDip * s.dpiScale;
                bool cand = (now >= s.multiDownNs && now - s.multiDownNs <= kTouchTapMaxNs &&
                             s.multiMaxMove <= tapSlop * 1.6);
                POINT ctr = s.multiLastCentroid;
                s.contacts[id] = TouchContactState{};
                for (int i = 0; i < 32; i++) if (s.contacts[i].active) s.contacts[i].ignored = true;
                s.pendingTap = cand;
                s.pendingTapPoint = ctr;
                s.pendingTapStartNs = s.multiDownNs;
                s.pendingTapKind = kind;
                s.mode = TouchMode::Fired;
                if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                touchRefreshDownFlagLocked();
                return;
            }
            case TouchMode::Fired: {
                s.contacts[id] = TouchContactState{};
                if (!touchAnyActiveLocked(s)) touchFinishFiredLocked(s, now);
                touchRefreshDownFlagLocked();
                return;
            }
            default:
                break;
        }
        s.contacts[id] = TouchContactState{};
        touchRefreshDownFlagLocked();
    }
}

static void touchProcessFrameLocked(const TouchFrame& f, uint64_t now) {
    bool lockedAway = g_dl.active && g_dl.kind != 2;
    if (lockedAway) {
        touchProcessLockedAwayFrameLocked(f, now);
        return;
    }
    if (!g_nativeTouch.disabled) {
        if (nativeTouchProcessFrameLocked(f, now)) return;
    }
    touchProcessLegacyFrameLocked(f, now);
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
            touchProcessFrameLocked(f, f.ns ? f.ns : nowNs());
        }
        DWORD waitMs = 100;
        {
            std::lock_guard<std::mutex> dl(g_dlMu);
            std::lock_guard<std::mutex> tl(g_touchMu);
            auto& s = g_touchEngine;
            uint64_t t = nowNs();
            bool lockedAway = g_dl.active && g_dl.kind != 2;
            if (!lockedAway) nativeTouchTickLocked(t);
            if (!lockedAway && s.mode == TouchMode::SinglePending && t >= s.longPressDeadlineNs) {
                touchSendMouseClick(s.singleCur, true);
                s.mode = TouchMode::SingleLong;
                s.edgeKind = 0;
                llog("touch gesture: long-press -> right click");
            }
            if (s.inertiaActive) {
                touchInertiaTickLocked(s, t);
                waitMs = 8;
            }
            touchProcessPendingClicksLocked(t);
            if (g_clickPhase != 0) {
                uint64_t due = g_clickDueNs;
                int64_t diffMs = due > t ? (int64_t)((due - t + 999999ULL) / 1000000ULL) : 0;
                DWORD cm = (DWORD)std::clamp<int64_t>(diffMs, 1, 100);
                if (cm < waitMs) waitMs = cm;
            } else if (!g_clickQueue.empty()) {
                waitMs = 1;
            }
            if (!lockedAway && s.mode == TouchMode::SinglePending) {
                uint64_t deadline = s.longPressDeadlineNs;
                int64_t diffMs = (int64_t)((deadline > t ? deadline - t : 0) / 1000000ULL);
                DWORD dm = (DWORD)std::clamp<int64_t>(diffMs, 1, 100);
                if (dm < waitMs) waitMs = dm;
            }
            if (!lockedAway && g_nativeTouch.mode == NativeTouchMode::SinglePending && g_nativeTouch.primaryId >= 0) {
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
}

static HHOOK g_mouseHook = nullptr;
static std::atomic<bool> g_islandRightSwallow{false};
static std::atomic<uint64_t> g_islandRightSwallowTick{0};
static std::atomic<bool> g_islandLeftSwallow{false};
static int g_islandLastSx = 0, g_islandLastSy = 0;
#ifndef LLMHF_INJECTED
#define LLMHF_INJECTED 0x00000001
#endif
#ifndef LLMHF_LOWER_IL_INJECTED
#define LLMHF_LOWER_IL_INJECTED 0x00000002
#endif
static void sendControlTouch(int action, int sx, int sy) {
    uint8_t payload[22] = {};
    payload[0] = (uint8_t)action;
    putU16(payload + 4, (uint16_t)(int16_t)sx);
    putU16(payload + 6, (uint16_t)(int16_t)sy);
    putU16(payload + 8, 512);
    sendCtrl(4, payload, 22);
}
static bool screenPointInIslandPanel(POINT pt) {
    int sx = 0, sy = 0;
    screenToStream(pt.x, pt.y, sx, sy);
    int l = g_app.islandRect[0].load(), t = g_app.islandRect[1].load();
    int r = g_app.islandRect[2].load(), b = g_app.islandRect[3].load();
    return r > l && b > t && sx >= l && sx <= r && sy >= t && sy <= b;
}
static LRESULT CALLBACK MouseHookProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION) {
        MSLLHOOKSTRUCT* ms = (MSLLHOOKSTRUCT*)lParam;
        // Never intercept Limitless's own synthetic touch clicks (or any injected input).
        if (ms && (ms->flags & (LLMHF_INJECTED | LLMHF_LOWER_IL_INJECTED))) {
            return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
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
                PostMessageW(g_hwnd, WM_APP + 10, 0, 0);
            }
            return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
        }
        if (wParam == WM_RBUTTONDOWN) {
            if (g_app.islandExpanded.load() && screenPointInIslandPanel(ms->pt)) {
                g_islandRightSwallowTick.store(GetTickCount64());
                g_islandRightSwallow.store(true);
                sendCtrl(16, nullptr, 0); // IslandDismiss: collapse + require cursor to leave before hover re-arms
                llog("island: right-click inside panel -> dismissed (right click swallowed, no background context click)");
                return 1; // swallow right-button down
            }
        } else if (wParam == WM_RBUTTONUP) {
            if (g_islandRightSwallow.exchange(false)) {
                PostMessageW(g_hwnd, WM_APP + 10, 0, 0); // release hook now if panel already collapsed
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
                    sendCtrl(19, payload, 4); // IslandScroll
                }
                return 1; // swallow so the wheel never scrolls the window/game below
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
static void updateIslandHookOnUi() {
    // Island is available in every tablet mode (video may be stopped in native modes), so keep the
    // click-swallow hook installed whenever a session is connected and the Island panel is expanded.
    // It stays just long enough after a right-click dismiss to swallow the paired right-button release.
    bool connected = g_app.connected.load();
    bool want = connected && (g_app.islandExpanded.load() || g_islandRightSwallow.load());
    if (!want) {
        bool leftWasDown = g_islandLeftSwallow.exchange(false);
        g_islandRightSwallow.store(false);
        g_islandRightSwallowTick.store(0);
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

// ============================================================================ Tablet taskbar app activation
// Vanilla Windows activates an app's existing window on whichever display owns it, so clicking a
// running app's tablet-taskbar button while the window sits on the laptop looks like nothing opened
// on the tablet. Detect clicks on the tablet's secondary taskbar (physical mouse or forwarded touch)
// and, if the shell activates/launches an app window on another display, bring that window over to
// the tablet display. No hooks, no UIA, no shell injection; only documented Win32 window APIs.
static bool pointOnTabletTaskbar(POINT pt) {
    DisplayTarget td;
    if (!resolveTabletDisplay(td)) return false;
    if (pt.x < td.rect.left || pt.x >= td.rect.right || pt.y < td.rect.top || pt.y >= td.rect.bottom) return false;
    HWND h = nullptr;
    while ((h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        if (!IsWindowVisible(h)) continue;
        RECT r{};
        if (!GetWindowRect(h, &r)) continue;
        if (pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom) return true;
    }
    return false;
}

static std::string windowProcessBaseLower(HWND h) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    std::string appLower;
    std::wstring fullPathW;
    if (!processInfoForPid(pid, appLower, fullPathW)) return "";
    return appLower;
}

static bool isShellUiProcessName(const std::string& p) {
    return p == "searchhost.exe" || p == "searchapp.exe" || p == "startmenuexperiencehost.exe" ||
           p == "shellexperiencehost.exe" || p == "shellhost.exe" || p == "textinputhost.exe" ||
           p == "lockapp.exe" || p == "sihost.exe" || p == "taskhostw.exe" || p == "dwm.exe";
}

static bool isTaskbarAppCandidate(HWND h) {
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
    RECT r{};
    if (!GetWindowRect(h, &r)) return false;
    return (r.right - r.left) >= 100 && (r.bottom - r.top) >= 60;
}

static bool moveWindowToTabletTaskbar(HWND h, std::string& msg, RECT* finalRectOut = nullptr, bool* zoomedOut = nullptr) {
    DisplayTarget td;
    if (!resolveTabletDisplay(td)) { msg = "tablet display unavailable"; return false; }
    HMONITOR dstHm = MonitorFromPoint(POINT{(td.rect.left + td.rect.right) / 2, (td.rect.top + td.rect.bottom) / 2},
                                      MONITOR_DEFAULTTONEAREST);
    HMONITOR srcHm = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
    if (!dstHm || !srcHm || srcHm == dstHm) return false;
    MONITORINFO srcMi{}, dstMi{};
    srcMi.cbSize = sizeof(srcMi);
    dstMi.cbSize = sizeof(dstMi);
    if (!GetMonitorInfoW(srcHm, &srcMi) || !GetMonitorInfoW(dstHm, &dstMi)) return false;
    RECT srcWork = srcMi.rcWork, dstWork = dstMi.rcWork;
    int sw = srcWork.right - srcWork.left, sh = srcWork.bottom - srcWork.top;
    int dw = dstWork.right - dstWork.left, dh = dstWork.bottom - dstWork.top;
    if (sw < 100 || sh < 100 || dw < 100 || dh < 100) return false;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    if (!GetWindowPlacement(h, &wp)) return false;
    bool zoomed = IsZoomed(h) != FALSE || wp.showCmd == SW_SHOWMAXIMIZED;
    RECT wr{};
    if (!GetWindowRect(h, &wr)) return false;
    RECT ref = (zoomed && wp.rcNormalPosition.right > wp.rcNormalPosition.left &&
                wp.rcNormalPosition.bottom > wp.rcNormalPosition.top)
                   ? wp.rcNormalPosition : wr;
    int refW = ref.right - ref.left, refH = ref.bottom - ref.top;
    if (refW < 120 || refH < 80) {
        refW = std::min(1100, dw);
        refH = std::min(720, dh);
        ref.left = srcWork.left + (sw - refW) / 2;
        ref.top = srcWork.top + (sh - refH) / 2;
    }
    double cxFrac = ((ref.left + ref.right) * 0.5 - srcWork.left) / (double)sw;
    double cyFrac = ((ref.top + ref.bottom) * 0.5 - srcWork.top) / (double)sh;
    cxFrac = std::clamp(cxFrac, 0.08, 0.92);
    cyFrac = std::clamp(cyFrac, 0.08, 0.92);
    // Keep the source physical size; per-monitor DPI-aware apps scale themselves when they receive
    // WM_DPICHANGED, and apps that do not keep the same screen proportion on the 1920-wide panel.
    int nw = std::min(std::max(1, refW), dw);
    int nh = std::min(std::max(1, refH), dh);
    if (zoomed) {
        double wFrac = std::clamp(refW / (double)sw, 0.25, 1.0);
        double hFrac = std::clamp(refH / (double)sh, 0.25, 1.0);
        nw = std::max(320, std::min(dw, (int)std::lround(dw * wFrac)));
        nh = std::max(200, std::min(dh, (int)std::lround(dh * hFrac)));
    }
    int nx = (int)std::lround(dstWork.left + cxFrac * dw - nw * 0.5);
    int ny = (int)std::lround(dstWork.top + cyFrac * dh - nh * 0.5);
    nx = std::clamp(nx, (int)dstWork.left, (int)std::max((LONG)dstWork.left, (LONG)dstWork.right - nw));
    ny = std::clamp(ny, (int)dstWork.top, (int)std::max((LONG)dstWork.top, (LONG)dstWork.bottom - nh));
    bool ok = false;
    if (zoomed) {
        // Unmaximize first so the cross-monitor move lands the normal frame on the Tablet work
        // area, then maximize there; SetWindowPlacement(SW_SHOWMAXIMIZED) leaves Explorer in a
        // broken zoomed-but-small state after a cross-DPI taskbar activation.
        ShowWindow(h, SW_RESTORE);
        ok = SetWindowPos(h, nullptr, nx, ny, nw, nh, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE) != FALSE;
        if (ok) ShowWindow(h, SW_MAXIMIZE);
    } else {
        ok = SetWindowPos(h, nullptr, nx, ny, nw, nh, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE) != FALSE;
    }
    if (!ok) { msg = "move failed"; return false; }
    SetForegroundWindow(h);
    if (finalRectOut) *finalRectOut = RECT{nx, ny, nx + nw, ny + nh};
    if (zoomedOut) *zoomedOut = zoomed;
    wchar_t title[160] = {};
    GetWindowTextW(h, title, 159);
    std::string t = wideToUtf8Small(title);
    if (t.empty()) t = "window";
    msg = "'" + t + "' -> Tablet [" + std::to_string(nx) + "," + std::to_string(ny) + "," +
          std::to_string(nx + nw) + "," + std::to_string(ny + nh) + "] (" + (zoomed ? "maximized" : "windowed") + ")";
    return true;
}

// A DPI-aware app can rescale itself on WM_DPICHANGED after the first cross-monitor move; apply the
// final rect once more after the DPI transition settles so the window always fits and fills the
// Tablet work area when maximized. Runs off the cursor thread so cursor streaming never stalls.
static void finalizeTaskbarMove(HWND h, RECT target, bool zoomed) {
    if (!h || !IsWindow(h) || !IsWindowVisible(h)) return;
    int tw = target.right - target.left, th = target.bottom - target.top;
    if (tw < 1 || th < 1) return;
    if (zoomed) {
        DisplayTarget td;
        HMONITOR tabHm = nullptr;
        RECT tabWork{};
        if (resolveTabletDisplay(td)) {
            tabHm = MonitorFromPoint(POINT{(td.rect.left + td.rect.right) / 2, (td.rect.top + td.rect.bottom) / 2}, MONITOR_DEFAULTTONEAREST);
            if (tabHm) {
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                if (GetMonitorInfoW(tabHm, &mi)) tabWork = mi.rcWork;
            }
        }
        HMONITOR curHm = MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
        RECT cur{};
        bool haveCur = GetWindowRect(h, &cur) != FALSE;
        int workW = tabWork.right - tabWork.left, workH = tabWork.bottom - tabWork.top;
        bool fills = haveCur && workW > 0 && workH > 0 &&
                     (cur.right - cur.left) >= (int)(workW * 0.8) && (cur.bottom - cur.top) >= (int)(workH * 0.8);
        if (!tabHm || curHm != tabHm || !IsZoomed(h) || !fills) {
            if (IsZoomed(h)) ShowWindow(h, SW_RESTORE);
            SetWindowPos(h, nullptr, target.left, target.top, tw, th, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
            ShowWindow(h, SW_MAXIMIZE);
            SetForegroundWindow(h);
            llog("taskbar open: finalized maximized window on Tablet");
        }
    } else {
        RECT cur{};
        if (GetWindowRect(h, &cur) &&
            (labs(cur.left - target.left) > 1 || labs(cur.top - target.top) > 1 ||
             labs((cur.right - cur.left) - tw) > 1 || labs((cur.bottom - cur.top) - th) > 1)) {
            SetWindowPos(h, nullptr, target.left, target.top, tw, th, SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
            SetForegroundWindow(h);
            llog("taskbar open: fitted window rect after DPI change");
        }
    }
}

static void moveTaskbarWindowAsync(HWND h) {
    std::thread([h]() {
        std::string msg;
        RECT target{};
        bool zoomed = false;
        if (!moveWindowToTabletTaskbar(h, msg, &target, &zoomed)) {
            llog("taskbar open: move failed (" + msg + ")");
            return;
        }
        llog("taskbar open: " + msg);
        Sleep(120);
        if (!g_app.running.load()) return;
        finalizeTaskbarMove(h, target, zoomed);
    }).detach();
}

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
        out[key] = v;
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
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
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
        if (type == 101 && len >= 24) {
            uint64_t t0 = getU64(payload.data());
            uint64_t t1 = getU64(payload.data() + 8);
            uint64_t t2 = getU64(payload.data() + 16);
            uint64_t t3 = nowUs();
            g_app.clockOffsetUs.store((int64_t)((t0 + t3) - (t1 + t2)) / 2);
        } else if (type == 103 && len >= 40) {
            g_app.devDecoded.store(getU32(payload.data() + 0));
            g_app.devPresented.store(getU32(payload.data() + 4));
            g_app.devDropped.store(getU32(payload.data() + 8));
            g_app.devQueue.store(getU32(payload.data() + 16));
            g_app.devDecodeAvgUs.store(getU32(payload.data() + 20));
            g_app.devE2eAvgUs.store(getU32(payload.data() + 24));
            g_app.devFpsX100.store(getU32(payload.data() + 28));
            if (len >= 44) {
                uint32_t rs = getU32(payload.data() + 40);
                g_app.renderedSeq.store(rs == 0xFFFFFFFFu ? -1 : (int64_t)rs);
            }
            if (g_creditWake) SetEvent(g_creditWake);
        } else if (type == 104) {
            g_app.idrRequests.fetch_add(1);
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
            PostMessageW(g_hwnd, WM_APP + 10, 0, 0);
        } else if (type == 106 && len >= 8) {
            uint32_t reqId = getU32(payload.data());
            uint16_t opLen = getU16(payload.data() + 4);
            uint16_t argLen = getU16(payload.data() + 6);
            if ((uint32_t)8 + opLen + argLen <= len) {
                std::string op((const char*)payload.data() + 8, opLen);
                std::string args((const char*)payload.data() + 8 + opLen, argLen);
                std::thread([reqId, op, args]() { executeDeck(reqId, op, args); }).detach();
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
                if (mode == 2) setStatus("Tablet in Control Deck mode (native UI)");
                g_wantStreaming.store(g_app.connected.load() && mode == 0);
                PostMessageW(g_hwnd, WM_APP + 12, 0, 0); // UI thread reconciles the video worker state
            }
        }
    }
    llog("control: reader exit (intentional=" + std::to_string((int)g_ctrlStop.load()) + ")");
    if (!g_ctrlStop.load()) PostMessageW(g_hwnd, WM_APP + 11, 0, 0); // do not report an intentional disconnect as a drop
}

// ============================================================================ capture (DXGI Desktop Duplication)
struct Capture {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<IDXGIOutputDuplication> dupl;
    ComPtr<ID3D11Texture2D> staging;
    int w = 0, h = 0; // logical desktop size (monitor rect)
    int srcW = 0, srcH = 0; // raw duplicated surface size (unrotated physical mode)
    int rotDeg = 0; // clockwise rotation needed from duplicated surface to logical desktop
    int streamW = 1920, streamH = 1200;
    RECT rect{};
    const uint8_t* mapped = nullptr;
    int mappedPitch = 0;
    bool hasFrame = false;
    // GPU path: D3D11 VideoProcessor BGRA -> NV12 texture, fed directly to NVENC (DIRECTX device).
    bool gpuPath = false;
    bool allowGpuPath = true; // USB2 Lite capture uses CPU staging for NV12 frames
    int generation = 0; // incremented on every successful init (worker rebinds encoder when GPU textures change)
    ComPtr<ID3D11VideoDevice> vdev;
    ComPtr<ID3D11VideoContext> vctx;
    ComPtr<ID3D11VideoProcessorEnumerator> vpenum;
    ComPtr<ID3D11VideoProcessor> vproc;
    ComPtr<ID3D11VideoProcessorOutputView> vpOut;
    ComPtr<ID3D11Texture2D> nv12Tex;
    // Small capture jitter buffer: DWM/VDD frame delivery is slightly lumpy at 120 Hz; captured
    // frames are copied into a ring of BGRA textures and converted to NV12 one per 8.33 ms send slot
    // so every encoded frame is a fresh desktop frame (no duplicate-timeout/skip bursts at the encoder).
    static constexpr int kCapRing = 2; // two queued frames is the max the pacing loop keeps
    ComPtr<ID3D11Texture2D> ringBgra[kCapRing];
    ComPtr<ID3D11VideoProcessorInputView> ringIn[kCapRing];
    uint64_t ringCapUs[kCapRing]{};
    int ringWrite = 0, ringRead = 0, ringCount = 0, ringDropped = 0;
    bool everGpu = false;

    bool init() {
        dupl.Reset();
        staging.Reset();
        ctx.Reset();
        dev.Reset();
        mapped = nullptr;
        mappedPitch = 0;
        hasFrame = false;
        gpuPath = false;
        nv12Tex.Reset();
        for (int i = 0; i < kCapRing; i++) { ringBgra[i].Reset(); ringIn[i].Reset(); ringCapUs[i] = 0; }
        ringWrite = ringRead = ringCount = ringDropped = 0;
        everGpu = false;
        vpOut.Reset();
        vproc.Reset();
        vpenum.Reset();
        vctx.Reset();
        vdev.Reset();

        // Enumerate every attached output on hardware adapters. When a secondary/extended display exists
        // (the Limitless Virtual Display Driver), capture that output; otherwise fall back to the primary display.
        detectVddDisplay();
        std::string vddName;
        {
            std::lock_guard<std::mutex> lk(g_dispMu);
            vddName = g_vddDisplay;
        }
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) { llog("capture: CreateDXGIFactory1 failed"); return false; }
        struct Cand {
            ComPtr<IDXGIAdapter1> adapter;
            ComPtr<IDXGIOutput> output;
            DXGI_OUTPUT_DESC od{};
            bool primary = false;
            bool vdd = false;
            std::string devName, adapterName, friendly;
        };
        std::vector<Cand> cands;
        for (UINT ai = 0;; ai++) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(ai, &adapter) == DXGI_ERROR_NOT_FOUND) break;
            DXGI_ADAPTER_DESC1 ad{};
            adapter->GetDesc1(&ad);
            if (ad.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
            char an[128] = {};
            WideCharToMultiByte(CP_UTF8, 0, ad.Description, -1, an, sizeof(an), nullptr, nullptr);
            for (UINT oi = 0;; oi++) {
                ComPtr<IDXGIOutput> output;
                if (adapter->EnumOutputs(oi, &output) == DXGI_ERROR_NOT_FOUND) break;
                DXGI_OUTPUT_DESC od{};
                if (FAILED(output->GetDesc(&od))) continue;
                if (od.AttachedToDesktop) {
                    Cand c;
                    c.adapter = adapter;
                    c.output = output;
                    c.od = od;
                    c.adapterName = an;
                    char dn[64] = {};
                    WideCharToMultiByte(CP_UTF8, 0, od.DeviceName, -1, dn, sizeof(dn), nullptr, nullptr);
                    c.devName = dn;
                    MONITORINFOEXW mi{};
                    mi.cbSize = sizeof(mi);
                    if (GetMonitorInfoW(od.Monitor, &mi)) c.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
                    DISPLAY_DEVICEW dd{};
                    dd.cb = sizeof(dd);
                    if (EnumDisplayDevicesW(od.DeviceName, 0, &dd, 0)) {
                        char fn[128] = {};
                        WideCharToMultiByte(CP_UTF8, 0, dd.DeviceString, -1, fn, sizeof(fn), nullptr, nullptr);
                        c.friendly = fn;
                    }
                    c.vdd = (!vddName.empty() && c.devName == vddName) || c.friendly.find("Virtual Display") != std::string::npos;
                    int cw = od.DesktopCoordinates.right - od.DesktopCoordinates.left;
                    int ch = od.DesktopCoordinates.bottom - od.DesktopCoordinates.top;
                    llog("capture cand: " + c.devName + " " + std::to_string(cw) + "x" + std::to_string(ch) +
                         (c.primary ? " primary" : " secondary") + (c.vdd ? " vdd" : "") + " adapter=" + c.adapterName + " friendly=" + c.friendly);
                    cands.push_back(c);
                }
            }
        }
        if (cands.empty()) { llog("capture: no attached outputs found"); return false; }
        int pick = -1;
        for (int k = 0; k < (int)cands.size(); k++) if (cands[k].vdd && !cands[k].primary) { pick = k; break; }
        if (pick < 0) for (int k = 0; k < (int)cands.size(); k++) if (!cands[k].primary) { pick = k; break; }
        if (pick < 0) for (int k = 0; k < (int)cands.size(); k++) if (cands[k].primary) { pick = k; break; }
        if (pick < 0) pick = 0;
        Cand& c = cands[pick];
        rect = c.od.DesktopCoordinates;
        w = c.od.DesktopCoordinates.right - c.od.DesktopCoordinates.left;
        h = c.od.DesktopCoordinates.bottom - c.od.DesktopCoordinates.top;
        srcW = w;
        srcH = h;
        rotDeg = 0;
        if (c.od.Rotation == DXGI_MODE_ROTATION_ROTATE90) {
            rotDeg = 90;
            srcW = h;
            srcH = w;
        } else if (c.od.Rotation == DXGI_MODE_ROTATION_ROTATE270) {
            rotDeg = 270;
            srcW = h;
            srcH = w;
        } else if (c.od.Rotation == DXGI_MODE_ROTATION_ROTATE180) {
            rotDeg = 180;
        }
        D3D_FEATURE_LEVEL fl;
        HRESULT hr = D3D11CreateDevice(c.adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &dev, &fl, &ctx);
        if (FAILED(hr)) { llog("capture: D3D11CreateDevice failed " + std::to_string((int)hr)); return false; }
        ComPtr<IDXGIOutput1> output1;
        if (FAILED(c.output.As(&output1))) { llog("capture: IDXGIOutput1 QI failed"); return false; }
        hr = output1->DuplicateOutput(dev.Get(), &dupl);
        if (FAILED(hr)) { llog("capture: DuplicateOutput failed " + std::to_string((int)hr) + " on " + c.devName); return false; }
        llog("capture: selected " + c.devName + " " + std::to_string(w) + "x" + std::to_string(h) + (c.primary ? " primary" : " secondary") + (c.vdd ? " vdd" : "") +
             " rotation=" + std::to_string((int)c.od.Rotation) + " adapter=" + c.adapterName);
        if (c.vdd && !c.primary) {
            if (c.devName != vddName) {
                std::lock_guard<std::mutex> lk(g_dispMu);
                g_vddDisplay = c.devName;
            }
            vddSetRefresh(g_app.targetFps.load());
        }

        // Optional GPU zero-copy path: only when the captured desktop already matches the stream
        // geometry (native VDD 1920x1200@120). D3D11 VideoProcessor converts BGRA -> NV12 on the GPU
        // and NVENC consumes that texture directly via its DIRECTX device (no readback, no CPU convert).
        // The USB2 Lite worker disables this path so it gets CPU NV12 frames for the H.264 MFT.
        bool allowGpu = true;
        {
            wchar_t gb[8];
            if (GetEnvironmentVariableW(L"LIMITLESS_GPU", gb, 8) > 0 && gb[0] == L'0') allowGpu = false;
        }
        if (allowGpu && allowGpuPath && w == streamW && h == streamH && SUCCEEDED(dev.As(&vdev)) && SUCCEEDED(ctx.As(&vctx))) {
            D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd{};
            cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
            cd.InputWidth = (UINT)srcW;
            cd.InputHeight = (UINT)srcH;
            cd.OutputWidth = (UINT)streamW;
            cd.OutputHeight = (UINT)streamH;
            cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
            HRESULT hr1 = vdev->CreateVideoProcessorEnumerator(&cd, &vpenum);
            if (SUCCEEDED(hr1)) hr1 = vdev->CreateVideoProcessor(vpenum.Get(), 0, &vproc);
            if (SUCCEEDED(hr1) && rotDeg != 0) {
                ComPtr<ID3D11VideoContext1> vctx1;
                if (SUCCEEDED(vctx.As(&vctx1))) {
                    D3D11_VIDEO_PROCESSOR_ROTATION vpr = D3D11_VIDEO_PROCESSOR_ROTATION_IDENTITY;
                    if (rotDeg == 90) vpr = D3D11_VIDEO_PROCESSOR_ROTATION_90;
                    else if (rotDeg == 180) vpr = D3D11_VIDEO_PROCESSOR_ROTATION_180;
                    else if (rotDeg == 270) vpr = D3D11_VIDEO_PROCESSOR_ROTATION_270;
                    vctx1->VideoProcessorSetStreamRotation(vproc.Get(), 0, TRUE, vpr);
                } else {
                    llog("capture: ID3D11VideoContext1 unavailable; cannot rotate " + std::to_string(rotDeg) + "deg on GPU");
                    hr1 = E_FAIL;
                }
            }
            if (SUCCEEDED(hr1)) {
                D3D11_VIDEO_PROCESSOR_COLOR_SPACE inCs{};
                inCs.Usage = 0;       // playback
                inCs.RGB_Range = 0;   // full range RGB (0-255)
                inCs.Nominal_Range = 0;
                vctx->VideoProcessorSetStreamColorSpace(vproc.Get(), 0, &inCs);
                D3D11_VIDEO_PROCESSOR_COLOR_SPACE outCs{};
                outCs.Usage = 0;
                outCs.YCbCr_Matrix = 0;   // BT.601 (matches the CPU converter)
                outCs.Nominal_Range = 1;  // 16-235 studio range
                vctx->VideoProcessorSetOutputColorSpace(vproc.Get(), &outCs);
                D3D11_TEXTURE2D_DESC td{};
                td.Width = (UINT)streamW;
                td.Height = (UINT)streamH;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_NV12;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_RENDER_TARGET;
                HRESULT hr2 = dev->CreateTexture2D(&td, nullptr, &nv12Tex);
                if (FAILED(hr2)) { td.BindFlags = 0; hr2 = dev->CreateTexture2D(&td, nullptr, &nv12Tex); }
                if (SUCCEEDED(hr2)) {
                    D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC od{};
                    od.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
                    od.Texture2D.MipSlice = 0;
                    HRESULT hr3 = vdev->CreateVideoProcessorOutputView(nv12Tex.Get(), vpenum.Get(), &od, &vpOut);
                    bool ringOk = SUCCEEDED(hr3);
                    D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd{};
                    ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
                    ivd.Texture2D.MipSlice = 0;
                    ivd.Texture2D.ArraySlice = 0;
                    for (int i = 0; i < kCapRing && ringOk; i++) {
                        D3D11_TEXTURE2D_DESC rd{};
                        rd.Width = (UINT)srcW;
                        rd.Height = (UINT)srcH;
                        rd.MipLevels = 1;
                        rd.ArraySize = 1;
                        rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                        rd.SampleDesc.Count = 1;
                        rd.Usage = D3D11_USAGE_DEFAULT;
                        rd.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                        HRESULT rr1 = dev->CreateTexture2D(&rd, nullptr, &ringBgra[i]);
                        if (FAILED(rr1)) {
                            rd.BindFlags = D3D11_BIND_RENDER_TARGET;
                            rr1 = dev->CreateTexture2D(&rd, nullptr, &ringBgra[i]);
                        }
                        if (FAILED(rr1)) {
                            rd.BindFlags = 0;
                            rr1 = dev->CreateTexture2D(&rd, nullptr, &ringBgra[i]);
                        }
                        if (FAILED(rr1)) { ringOk = false; break; }
                        HRESULT rr2 = vdev->CreateVideoProcessorInputView(ringBgra[i].Get(), vpenum.Get(), &ivd, &ringIn[i]);
                        if (FAILED(rr2)) { ringOk = false; break; }
                    }
                    if (ringOk) {
                        gpuPath = true;
                        llog("capture: GPU NV12 path enabled (D3D11 VideoProcessor + NVENC DIRECTX input, 2-slot BGRA capture jitter buffer)");
                    } else {
                        llog("capture: capture ring allocation failed");
                    }
                } else {
                    llog("capture: NV12 output texture failed " + std::to_string((int)hr2));
                }
            } else {
                llog("capture: VideoProcessor init failed " + std::to_string((int)hr1));
            }
        }
        if (!gpuPath) {
            nv12Tex.Reset(); vpOut.Reset(); vproc.Reset(); vpenum.Reset(); vctx.Reset(); vdev.Reset();
            D3D11_TEXTURE2D_DESC sd{};
            sd.Width = srcW;
            sd.Height = srcH;
            sd.MipLevels = 1;
            sd.ArraySize = 1;
            sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
            sd.SampleDesc.Count = 1;
            sd.Usage = D3D11_USAGE_STAGING;
            sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            if (FAILED(dev->CreateTexture2D(&sd, nullptr, &staging))) { llog("capture: CreateTexture2D failed"); return false; }
            llog("capture: CPU staging path active");
        }
        generation++;
        return true;
    }

    /** Non-blocking poll: if a new desktop frame is pending, convert BGRA -> NV12 into the next ring
     *  slot. Safe to call frequently during the pacing idle window so DWM/VDD lumpiness is absorbed. */
    bool pumpGpu() {
        if (!gpuPath || !dupl) return false;
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl->AcquireNextFrame(0, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return true;
        if (FAILED(hr)) {
            if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) init();
            return false;
        }
        ComPtr<ID3D11Texture2D> tex;
        bool ok = false;
        int slot = ringWrite;
        if (SUCCEEDED(res.As(&tex))) {
            // Cheap GPU copy into the queued BGRA slot; conversion to NV12 happens once per send tick
            // in takeGpu() using the pre-created input view.
            // Keep at most two newest frames buffered (~8-14 ms) so delivery jitter is absorbed
            // without piling up input latency.
            if (ringCount >= 2) {
                ringRead = (ringRead + 1) % kCapRing;
                ringCount--;
                ringDropped++;
            }
            ctx->CopyResource(ringBgra[slot].Get(), tex.Get());
            ok = true;
        }
        dupl->ReleaseFrame();
        tex.Reset();
        res.Reset();
        if (!ok) return true;
        ringCapUs[slot] = nowUs();
        ringWrite = (slot + 1) % kCapRing;
        ringCount++;
        everGpu = true;
        hasFrame = true;
        return true;
    }

    /** Dequeue the newest captured BGRA frame, convert to NV12 into nv12Tex (registered with NVENC).
     *  If the jitter ring accumulated more than one frame, stale older captures are skipped so the
     *  encoded frame is always the freshest desktop capture (lowest glass-to-glass latency). */
    bool takeGpu(uint64_t& capUs) {
        if (ringCount <= 0) return false;
        if (ringCount > 1) {
            int dropped = ringCount - 1;
            ringRead = (ringWrite - 1 + kCapRing) % kCapRing;
            ringCount = 1;
            ringDropped += (uint32_t)dropped;
        }
        int slot = ringRead;
        ringRead = (ringRead + 1) % kCapRing;
        ringCount--;
        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.OutputIndex = 0;
        st.InputFrameOrField = 0;
        st.pInputSurface = ringIn[slot].Get();
        HRESULT hr = vctx->VideoProcessorBlt(vproc.Get(), vpOut.Get(), 0, 1, &st);
        ctx->Flush();
        if (FAILED(hr)) {
            static bool loggedOnce = false;
            if (!loggedOnce) { loggedOnce = true; llog("capture: VideoProcessorBlt failed " + std::to_string((int)hr)); }
            return false;
        }
        capUs = ringCapUs[slot];
        return true;
    }

    /** Maps the staging texture for zero-copy conversion. `fresh` is true when a new desktop frame was copied.
     *  On WAIT_TIMEOUT the previous frame stays in staging and is re-mapped as-is (re-encode without CopyResource). */
    bool grab(bool& fresh) {
        fresh = false;
        if (!dupl) return false;
        if (mapped) { ctx->Unmap(staging.Get(), 0); mapped = nullptr; }
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl->AcquireNextFrame(0, &fi, &res);
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!hasFrame) return false;
        } else if (FAILED(hr)) {
            if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) init();
            return false;
        } else {
            ComPtr<ID3D11Texture2D> tex;
            if (SUCCEEDED(res.As(&tex))) {
                ctx->CopyResource(staging.Get(), tex.Get());
                fresh = true;
                hasFrame = true;
            }
            dupl->ReleaseFrame();
            if (!fresh) return false;
        }
        D3D11_MAPPED_SUBRESOURCE map{};
        if (FAILED(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &map))) return false;
        mapped = (const uint8_t*)map.pData;
        mappedPitch = (int)map.RowPitch;
        return true;
    }

    void unmap() {
        if (mapped) {
            ctx->Unmap(staging.Get(), 0);
            mapped = nullptr;
        }
    }
};

// NV12 conversion lives in nv12conv.cpp (AVX2 fast path, compiled with /arch:AVX2).
void convertBgraToNv12(const uint8_t* bgra, int srcPitch, int sw, int sh, uint8_t* nv12, int dw, int dh, int activeH, int barTop);

// CPU-path helper for rotated outputs: rotate BGRA bytes clockwise by rotDeg (90/180/270).
static void rotateBgraCpu(const uint8_t* src, int pitch, int sw, int sh, uint8_t* dst, int rotDeg) {
    const int dw = (rotDeg == 90 || rotDeg == 270) ? sh : sw;
    const int dh = (rotDeg == 90 || rotDeg == 270) ? sw : sh;
    for (int yd = 0; yd < dh; yd++) {
        uint8_t* drow = dst + (size_t)yd * dw * 4;
        for (int xd = 0; xd < dw; xd++) {
            int xs, ys;
            if (rotDeg == 90) { xs = yd; ys = sh - 1 - xd; }
            else if (rotDeg == 270) { xs = sw - 1 - yd; ys = xd; }
            else { xs = sw - 1 - xd; ys = sh - 1 - yd; }
            memcpy(drow + (size_t)xd * 4, src + (size_t)ys * pitch + (size_t)xs * 4, 4);
        }
    }
}

// ============================================================================ NVENC (CUDA input via nvcuda.dll, proven in Phase 1)
typedef int CUresult;
typedef int CUdevice;
typedef void* CUcontext;
typedef unsigned long long CUdeviceptr;
struct CudaApi {
    HMODULE mod = nullptr;
    CUresult(__stdcall* cuInit)(unsigned int) = nullptr;
    CUresult(__stdcall* cuDeviceGet)(CUdevice*, int) = nullptr;
    CUresult(__stdcall* cuCtxCreate)(CUcontext*, unsigned int, CUdevice) = nullptr;
    CUresult(__stdcall* cuMemAlloc)(CUdeviceptr*, size_t) = nullptr;
    CUresult(__stdcall* cuMemFree)(CUdeviceptr) = nullptr;
    CUresult(__stdcall* cuMemcpyHtoD)(CUdeviceptr, const void*, size_t) = nullptr;
    CUresult(__stdcall* cuCtxDestroy)(CUcontext) = nullptr;
    bool load() {
        mod = LoadLibraryA("nvcuda.dll");
        if (!mod) return false;
        cuInit = (decltype(cuInit))GetProcAddress(mod, "cuInit");
        cuDeviceGet = (decltype(cuDeviceGet))GetProcAddress(mod, "cuDeviceGet");
        cuCtxCreate = (decltype(cuCtxCreate))GetProcAddress(mod, "cuCtxCreate_v2");
        cuMemAlloc = (decltype(cuMemAlloc))GetProcAddress(mod, "cuMemAlloc_v2");
        cuMemFree = (decltype(cuMemFree))GetProcAddress(mod, "cuMemFree_v2");
        cuMemcpyHtoD = (decltype(cuMemcpyHtoD))GetProcAddress(mod, "cuMemcpyHtoD_v2");
        cuCtxDestroy = (decltype(cuCtxDestroy))GetProcAddress(mod, "cuCtxDestroy_v2");
        return cuInit && cuDeviceGet && cuCtxCreate && cuMemAlloc && cuMemFree && cuMemcpyHtoD && cuCtxDestroy;
    }
};

struct NalSummary {
    bool key = false;
    std::vector<uint8_t> config;
};

static NalSummary parseAnnexBHevc(const uint8_t* data, size_t size) {
    NalSummary out;
    auto findStart = [&](size_t from, size_t& scLen) -> size_t {
        for (size_t p = from; p + 3 <= size; p++) {
            if (data[p] == 0 && data[p + 1] == 0) {
                if (p + 3 < size && data[p + 2] == 1) { scLen = 3; return p; }
                if (p + 4 <= size && data[p + 2] == 0 && data[p + 3] == 1) { scLen = 4; return p; }
            }
        }
        return (size_t)-1;
    };
    struct Nal { size_t s, e; };
    std::vector<Nal> nals;
    size_t scLen = 0;
    size_t pos = findStart(0, scLen);
    while (pos != (size_t)-1) {
        size_t ns = pos + scLen;
        size_t nextScLen = 0;
        size_t nextPos = findStart(ns, nextScLen);
        size_t ne = (nextPos == (size_t)-1) ? size : nextPos;
        if (ne > ns) nals.push_back({ns, ne});
        pos = nextPos;
        scLen = nextScLen;
    }
    for (auto& n : nals) {
        if (n.e - n.s < 2) continue;
        uint8_t t = (data[n.s] >> 1) & 0x3F;
        if (t == 32 || t == 33 || t == 34) {
            static const uint8_t sc[4] = {0, 0, 0, 1};
            out.config.insert(out.config.end(), sc, sc + 4);
            out.config.insert(out.config.end(), data + n.s, data + n.e);
        }
        if (t >= 16 && t <= 21) out.key = true;
    }
    return out;
}

struct Encoder {
    CudaApi cu;
    CUcontext ctx = nullptr;
    CUdeviceptr dptr = 0;
    HMODULE nv = nullptr;
    NV_ENCODE_API_FUNCTION_LIST fn{};
    NV_ENCODE_API_FUNCTION_LIST* api = nullptr;
    void* session = nullptr;
    NV_ENC_REGISTERED_PTR registered = nullptr;
    NV_ENC_OUTPUT_PTR bitstream = nullptr;
    NV_ENC_CONFIG baseCfg{};
    bool d3dMode = false;
    ID3D11Device* d3dDevice = nullptr;
    ID3D11Texture2D* d3dTexture = nullptr;
    int w = 0, h = 0, fps = 120;
    uint32_t bitrate = 0;
    uint32_t frameIdx = 0;
    std::vector<uint8_t> configCache;
    std::string err;

    bool init(int width, int height, int framesPerSec, double mbps, ID3D11Device* dxDev = nullptr, ID3D11Texture2D* dxTex = nullptr) {
        w = width; h = height; fps = framesPerSec;
        bitrate = (uint32_t)(mbps * 1000000.0);
        d3dMode = (dxDev != nullptr && dxTex != nullptr);
        d3dDevice = dxDev;
        d3dTexture = dxTex;
        if (!d3dMode) {
            if (!cu.load()) { err = "nvcuda.dll missing"; return false; }
            if (cu.cuInit(0) != 0) { err = "cuInit failed"; return false; }
            CUdevice dev = 0;
            if (cu.cuDeviceGet(&dev, 0) != 0) { err = "cuDeviceGet failed"; return false; }
            if (cu.cuCtxCreate(&ctx, 0, dev) != 0) { err = "cuCtxCreate failed"; return false; }
        }
        nv = LoadLibraryA("nvEncodeAPI64.dll");
        if (!nv) { err = "nvEncodeAPI64.dll missing"; return false; }
        auto createInstance = (NVENCSTATUS(__stdcall*)(NV_ENCODE_API_FUNCTION_LIST*))GetProcAddress(nv, "NvEncodeAPICreateInstance");
        if (!createInstance) { err = "NvEncodeAPICreateInstance missing"; return false; }
        fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
        if (createInstance(&fn) != NV_ENC_SUCCESS) { err = "nvEncodeAPICreateInstance failed"; return false; }
        api = &fn;
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS p{};
        p.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        p.deviceType = d3dMode ? NV_ENC_DEVICE_TYPE_DIRECTX : NV_ENC_DEVICE_TYPE_CUDA;
        p.device = d3dMode ? (void*)dxDev : (void*)ctx;
        p.apiVersion = NVENCAPI_VERSION;
        if (api->nvEncOpenEncodeSessionEx(&p, &session) != NV_ENC_SUCCESS) { err = "nvEncOpenEncodeSessionEx failed"; return false; }
        GUID codecGuid = NV_ENC_CODEC_HEVC_GUID;
        NV_ENC_PRESET_CONFIG pc{};
        pc.version = NV_ENC_PRESET_CONFIG_VER;
        pc.presetCfg.version = NV_ENC_CONFIG_VER;
        if (api->nvEncGetEncodePresetConfigEx(session, codecGuid, NV_ENC_PRESET_P2_GUID, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &pc) != NV_ENC_SUCCESS) { err = "preset config failed"; return false; }
        NV_ENC_CONFIG cfg = pc.presetCfg;
        cfg.version = NV_ENC_CONFIG_VER;
        uint32_t vbvBytes = bitrate / (uint32_t)fps;
        if (vbvBytes < 16384) vbvBytes = 16384;
        cfg.frameIntervalP = 1;
        cfg.gopLength = 240;
        cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        cfg.rcParams.averageBitRate = bitrate;
        cfg.rcParams.maxBitRate = bitrate;
        cfg.rcParams.vbvBufferSize = vbvBytes;
        cfg.rcParams.vbvInitialDelay = vbvBytes;
        cfg.rcParams.enableLookahead = 0;
        cfg.rcParams.disableIadapt = 1;
        cfg.rcParams.disableBadapt = 1;
        cfg.rcParams.zeroReorderDelay = 1;
        cfg.rcParams.lowDelayKeyFrameScale = 1;
        auto& hc = cfg.encodeCodecConfig.hevcConfig;
        hc.repeatSPSPPS = 1;
        hc.outputAUD = 0;
        hc.idrPeriod = 240;
        hc.enableIntraRefresh = 0;
        baseCfg = cfg;
        NV_ENC_INITIALIZE_PARAMS ip{};
        ip.version = NV_ENC_INITIALIZE_PARAMS_VER;
        ip.encodeGUID = codecGuid;
        ip.presetGUID = NV_ENC_PRESET_P2_GUID;
        ip.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        ip.encodeWidth = w;
        ip.encodeHeight = h;
        ip.darWidth = w;
        ip.darHeight = h;
        ip.frameRateNum = fps;
        ip.frameRateDen = 1;
        ip.enableEncodeAsync = 0;
        ip.enablePTD = 1;
        ip.encodeConfig = &cfg;
        ip.maxEncodeWidth = w;
        ip.maxEncodeHeight = h;
        ip.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        if (api->nvEncInitializeEncoder(session, &ip) != NV_ENC_SUCCESS) { err = "nvEncInitializeEncoder failed"; return false; }
        size_t frameSize = (size_t)w * h * 3 / 2;
        NV_ENC_REGISTER_RESOURCE rr{};
        rr.version = NV_ENC_REGISTER_RESOURCE_VER;
        if (d3dMode) {
            rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX;
            rr.width = w;
            rr.height = h;
            rr.pitch = 0;
            rr.subResourceIndex = 0;
            rr.resourceToRegister = (void*)dxTex;
        } else {
            if (cu.cuMemAlloc(&dptr, frameSize) != 0) { err = "cuMemAlloc failed"; return false; }
            rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR;
            rr.width = w;
            rr.height = h;
            rr.pitch = w;
            rr.resourceToRegister = (void*)dptr;
        }
        rr.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        rr.bufferUsage = NV_ENC_INPUT_IMAGE;
        if (api->nvEncRegisterResource(session, &rr) != NV_ENC_SUCCESS) { err = "nvEncRegisterResource failed"; return false; }
        registered = rr.registeredResource;
        NV_ENC_CREATE_BITSTREAM_BUFFER cb{};
        cb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        // Largest encoded frame is far below 2 MiB even at the 120 Mbps preset; avoid reserving
        // frameSize*2 (~7 MiB) of GPU-visible bitstream buffer.
        cb.size = 2u * 1024u * 1024u;
        if (api->nvEncCreateBitstreamBuffer(session, &cb) != NV_ENC_SUCCESS) { err = "nvEncCreateBitstreamBuffer failed"; return false; }
        bitstream = cb.bitstreamBuffer;
        frameIdx = 0;
        configCache.clear();
        return true;
    }

    bool encode(const uint8_t* nv12, uint64_t captureUs, uint64_t durationUs, bool forceIdr, std::vector<uint8_t>& out, NalSummary& nal) {
        if (!d3dMode) {
            size_t frameSize = (size_t)w * h * 3 / 2;
            cu.cuMemcpyHtoD(dptr, nv12, frameSize);
        }
        NV_ENC_MAP_INPUT_RESOURCE mapIn{};
        mapIn.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        mapIn.registeredResource = registered;
        if (api->nvEncMapInputResource(session, &mapIn) != NV_ENC_SUCCESS) { err = "map failed"; return false; }
        NV_ENC_PIC_PARAMS pp{};
        pp.version = NV_ENC_PIC_PARAMS_VER;
        pp.inputWidth = w;
        pp.inputHeight = h;
        pp.inputPitch = w;
        pp.encodePicFlags = forceIdr ? NV_ENC_PIC_FLAG_FORCEIDR : 0;
        pp.frameIdx = frameIdx;
        pp.inputTimeStamp = captureUs;
        pp.inputDuration = durationUs;
        pp.inputBuffer = mapIn.mappedResource;
        pp.outputBitstream = bitstream;
        pp.bufferFmt = NV_ENC_BUFFER_FORMAT_NV12;
        pp.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        pp.pictureType = forceIdr ? NV_ENC_PIC_TYPE_IDR : NV_ENC_PIC_TYPE_UNKNOWN;
        NVENCSTATUS st = api->nvEncEncodePicture(session, &pp);
        if (st != NV_ENC_SUCCESS) {
            api->nvEncUnmapInputResource(session, mapIn.mappedResource);
            err = "nvEncEncodePicture failed " + std::to_string((int)st);
            return false;
        }
        NV_ENC_LOCK_BITSTREAM lb{};
        lb.version = NV_ENC_LOCK_BITSTREAM_VER;
        lb.outputBitstream = bitstream;
        st = api->nvEncLockBitstream(session, &lb);
        if (st != NV_ENC_SUCCESS) {
            api->nvEncUnmapInputResource(session, mapIn.mappedResource);
            err = "nvEncLockBitstream failed " + std::to_string((int)st);
            return false;
        }
        out.assign((const uint8_t*)lb.bitstreamBufferPtr, (const uint8_t*)lb.bitstreamBufferPtr + lb.bitstreamSizeInBytes);
        bool maybeKey = forceIdr || frameIdx == 0 || lb.pictureType == NV_ENC_PIC_TYPE_IDR || lb.pictureType == NV_ENC_PIC_TYPE_I;
        if (maybeKey) {
            nal = parseAnnexBHevc(out.data(), out.size());
        } else {
            nal.key = false;
            nal.config.clear();
        }
        api->nvEncUnlockBitstream(session, bitstream);
        api->nvEncUnmapInputResource(session, mapIn.mappedResource);
        frameIdx++;
        return true;
    }

    /** Seamless CBR bitrate change without tearing down the CUDA/NVENC session (used by preset buttons). */
    bool reconfigureBitrate(double mbps) {
        if (!api || !session) return false;
        uint32_t newBr = (uint32_t)(mbps * 1000000.0);
        NV_ENC_CONFIG cfg = baseCfg;
        uint32_t vbvBytes = newBr / (uint32_t)fps;
        if (vbvBytes < 16384) vbvBytes = 16384;
        cfg.frameIntervalP = 1;
        cfg.gopLength = 240;
        cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        cfg.rcParams.averageBitRate = newBr;
        cfg.rcParams.maxBitRate = newBr;
        cfg.rcParams.vbvBufferSize = vbvBytes;
        cfg.rcParams.vbvInitialDelay = vbvBytes;
        NV_ENC_RECONFIGURE_PARAMS rp{};
        rp.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        rp.reInitEncodeParams.version = NV_ENC_INITIALIZE_PARAMS_VER;
        rp.reInitEncodeParams.encodeGUID = NV_ENC_CODEC_HEVC_GUID;
        rp.reInitEncodeParams.presetGUID = NV_ENC_PRESET_P2_GUID;
        rp.reInitEncodeParams.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        rp.reInitEncodeParams.encodeWidth = (uint32_t)w;
        rp.reInitEncodeParams.encodeHeight = (uint32_t)h;
        rp.reInitEncodeParams.darWidth = (uint32_t)w;
        rp.reInitEncodeParams.darHeight = (uint32_t)h;
        rp.reInitEncodeParams.frameRateNum = (uint32_t)fps;
        rp.reInitEncodeParams.frameRateDen = 1;
        rp.reInitEncodeParams.enableEncodeAsync = 0;
        rp.reInitEncodeParams.enablePTD = 1;
        rp.reInitEncodeParams.maxEncodeWidth = (uint32_t)w;
        rp.reInitEncodeParams.maxEncodeHeight = (uint32_t)h;
        rp.reInitEncodeParams.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        rp.reInitEncodeParams.encodeConfig = &cfg;
        rp.forceIDR = 0;
        rp.resetEncoder = 0;
        NVENCSTATUS rst = api->nvEncReconfigureEncoder(session, &rp);
        if (rst != NV_ENC_SUCCESS) { llog("reconfig nvenc status=" + std::to_string((int)rst)); return false; }
        bitrate = newBr;
        baseCfg = cfg;
        return true;
    }

    /** Change encoder frame rate (Adaptive Power Sync 120 <-> 60) via seamless reconfigure. */
    bool setFps(int newFps) {
        if (!api || !session) return false;
        NV_ENC_CONFIG cfg = baseCfg;
        uint32_t vbvBytes = bitrate / (uint32_t)newFps;
        if (vbvBytes < 16384) vbvBytes = 16384;
        cfg.frameIntervalP = 1;
        cfg.gopLength = 240;
        cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
        cfg.rcParams.averageBitRate = bitrate;
        cfg.rcParams.maxBitRate = bitrate;
        cfg.rcParams.vbvBufferSize = vbvBytes;
        cfg.rcParams.vbvInitialDelay = vbvBytes;
        NV_ENC_RECONFIGURE_PARAMS rp{};
        rp.version = NV_ENC_RECONFIGURE_PARAMS_VER;
        rp.reInitEncodeParams.version = NV_ENC_INITIALIZE_PARAMS_VER;
        rp.reInitEncodeParams.encodeGUID = NV_ENC_CODEC_HEVC_GUID;
        rp.reInitEncodeParams.presetGUID = NV_ENC_PRESET_P2_GUID;
        rp.reInitEncodeParams.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
        rp.reInitEncodeParams.encodeWidth = (uint32_t)w;
        rp.reInitEncodeParams.encodeHeight = (uint32_t)h;
        rp.reInitEncodeParams.darWidth = (uint32_t)w;
        rp.reInitEncodeParams.darHeight = (uint32_t)h;
        rp.reInitEncodeParams.frameRateNum = (uint32_t)newFps;
        rp.reInitEncodeParams.frameRateDen = 1;
        rp.reInitEncodeParams.enableEncodeAsync = 0;
        rp.reInitEncodeParams.enablePTD = 1;
        rp.reInitEncodeParams.maxEncodeWidth = (uint32_t)w;
        rp.reInitEncodeParams.maxEncodeHeight = (uint32_t)h;
        rp.reInitEncodeParams.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        rp.reInitEncodeParams.encodeConfig = &cfg;
        rp.forceIDR = 0;
        rp.resetEncoder = 0;
        NVENCSTATUS rst = api->nvEncReconfigureEncoder(session, &rp);
        if (rst != NV_ENC_SUCCESS) { llog("reconfig fps nvenc status=" + std::to_string((int)rst)); return false; }
        fps = newFps;
        baseCfg = cfg;
        return true;
    }

    void shutdown() {
        if (api && session) {
            if (bitstream) { api->nvEncDestroyBitstreamBuffer(session, bitstream); bitstream = nullptr; }
            if (registered) { api->nvEncUnregisterResource(session, registered); registered = nullptr; }
            api->nvEncDestroyEncoder(session);
            session = nullptr;
        }
        if (!d3dMode) {
            if (dptr && cu.cuMemFree) { cu.cuMemFree(dptr); dptr = 0; }
            if (ctx && cu.cuCtxDestroy) { cu.cuCtxDestroy(ctx); ctx = nullptr; }
        }
        if (nv) { FreeLibrary(nv); nv = nullptr; }
        api = nullptr;
        d3dMode = false;
        d3dDevice = nullptr;
        d3dTexture = nullptr;
    }
};

// ============================================================================ streaming worker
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

// Windows composites the pointer into the VDD desktop capture while the foreground window is in a
// native move/size loop (or has captured the mouse on its classic title bar before the move
// threshold). Drawing the low-latency GL overlay during that loop shows two cursors on the tablet;
// suppress the overlay there so the single captured cursor moves in lockstep with the dragged window.
static bool foregroundWindowUsesCapturedCursor(const POINT& pt, bool ldown) {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    DWORD tid = GetWindowThreadProcessId(fg, nullptr);
    if (!tid) return false;
    GUITHREADINFO gti{};
    gti.cbSize = sizeof(gti);
    if (!GetGUIThreadInfo(tid, &gti)) return false;
    if ((gti.flags & GUI_INMOVESIZE) != 0 || gti.hwndMoveSize != nullptr) return true;
    if (!ldown || !gti.hwndCapture) return false;
    HWND root = GetAncestor(fg, GA_ROOT);
    if (!root) root = fg;
    HWND capRoot = GetAncestor(gti.hwndCapture, GA_ROOT);
    if (gti.hwndCapture != root && gti.hwndCapture != fg && capRoot != root) return false;
    TITLEBARINFO tbi{};
    tbi.cbSize = sizeof(tbi);
    if (!GetTitleBarInfo(root, &tbi)) return false;
    if ((tbi.rgstate[0] & STATE_SYSTEM_INVISIBLE) != 0) return false;
    if (tbi.rcTitleBar.left >= tbi.rcTitleBar.right || tbi.rcTitleBar.top >= tbi.rcTitleBar.bottom) return false;
    return PtInRect(&tbi.rcTitleBar, pt) != FALSE;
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
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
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
    bool prevRButton = false;
    bool lDownOnTaskbar = false;
    bool tbPending = false;
    uint64_t tbArmMs = 0, tbDeadlineMs = 0, tbEpoch = 0;
    HWND tbFgBefore = nullptr;
    bool tbFgBeforeIconic = false;
    HWND lastSeenFg = GetForegroundWindow();
    bool prevCursorShown = true;
    bool prevBracketChord = false;
    bool prevCapturedMoveCursor = false;
    uint64_t capturedMoveCursorUntilMs = 0;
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
        // Compact [ + ] chord (default Lock Display Under Cursor): both bracket keys held together
        // without Ctrl/Alt/Shift/Win locks the display under the cursor. Polled with documented
        // GetAsyncKeyState (same thread, no hook). Disabled when a custom shortcut is bound.
        if (g_kbChordMode.load()) {
            bool lb = (GetAsyncKeyState(VK_OEM_4) & 0x8000) != 0;
            bool rb = (GetAsyncKeyState(VK_OEM_6) & 0x8000) != 0;
            bool modDown = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0 ||
                           (GetAsyncKeyState(VK_MENU) & 0x8000) != 0 ||
                           (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0 ||
                           (GetAsyncKeyState(VK_LWIN) & 0x8000) != 0 ||
                           (GetAsyncKeyState(VK_RWIN) & 0x8000) != 0;
            bool chord = lb && rb && !modDown;
            if (chord && !prevBracketChord) handleDisplayLockChordHotkey();
            prevBracketChord = chord;
        } else {
            prevBracketChord = false;
        }
        POINT pt;
        bool havePt = GetCursorPos(&pt) != FALSE;
        bool cursorShown = true;
        uint8_t cursorShape = 0;
        if (connectedNow) {
            CURSORINFO ci{};
            ci.cbSize = sizeof(ci);
            if (GetCursorInfo(&ci)) {
                cursorShown = (ci.flags & CURSOR_SHOWING) != 0 && ci.hCursor != nullptr;
                if (cursorShown) cursorShape = cursorShapeCode(ci.hCursor, stdCursors);
            }
        }
        if (cursorShown != prevCursorShown) {
            prevCursorShown = cursorShown;
            llog(cursorShown ? "cursor: system cursor visible (tablet overlay enabled)"
                             : "cursor: system cursor hidden by foreground app (tablet overlay suppressed)");
        }
        uint64_t tickNow = GetTickCount64();
        if (uiMode != lastUiMode || (uiMode != 0 && connectedNow && tickNow - lastTabletRectMs > 1500)) {
            lastUiMode = uiMode;
            lastTabletRectMs = tickNow;
            DisplayTarget td;
            haveTabletRect = resolveTabletDisplay(td) && td.rect.right > td.rect.left && td.rect.bottom > td.rect.top;
            if (haveTabletRect) tabletRect = td.rect;
        }
        bool onTabletPt = false;
        if (havePt && haveTabletRect) {
            onTabletPt = pt.x >= tabletRect.left && pt.x < tabletRect.right && pt.y >= tabletRect.top && pt.y < tabletRect.bottom;
        }
        auto nativeTouchCoords = [&](LONG x, LONG y, int& tx, int& ty) {
            LONG rw = tabletRect.right - tabletRect.left;
            LONG rh = tabletRect.bottom - tabletRect.top;
            if (rw < 1) rw = 1;
            if (rh < 1) rh = 1;
            tx = (int)std::clamp<LONG>(x - tabletRect.left, 0, rw - 1);
            ty = (int)std::clamp<LONG>(y - tabletRect.top, 0, rh - 1);
        };
        bool ldown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
        bool rdown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
        bool capturedMoveCursorNow = false;
        if (connectedNow && cursorShown && havePt && onTabletPt)
            capturedMoveCursorNow = foregroundWindowUsesCapturedCursor(pt, ldown);
        // Keep the overlay suppressed briefly after the loop ends so video frames already captured
        // with the composited move-loop cursor have drained before the GL cursor returns.
        if (capturedMoveCursorNow) capturedMoveCursorUntilMs = tickNow + 70ULL;
        bool capturedMoveCursor = capturedMoveCursorNow || tickNow < capturedMoveCursorUntilMs;
        if (capturedMoveCursor != prevCapturedMoveCursor) {
            prevCapturedMoveCursor = capturedMoveCursor;
            if (havePt && onTabletPt) {
                llog(capturedMoveCursor
                     ? "cursor: window move/size loop on tablet -> overlay suppressed (video cursor only)"
                     : "cursor: window move/size loop ended -> overlay restored");
            }
        }
        const bool islandOpenNow = g_app.islandExpanded.load();
        if ((ldown && !prevLButton) || (rdown && !prevRButton)) {
            g_tbInputEpoch.fetch_add(1, std::memory_order_acq_rel);
            tbPending = false;
            lDownOnTaskbar = (ldown && !prevLButton) && connectedNow && uiMode == 0 && g_app.streaming.load() &&
                             havePt && pointOnTabletTaskbar(pt);
            if (lDownOnTaskbar) {
                tbFgBefore = lastSeenFg;
                tbFgBeforeIconic = tbFgBefore && IsWindow(tbFgBefore) && IsIconic(tbFgBefore) != FALSE;
            }
        }
        if (!ldown && prevLButton) {
            if (lDownOnTaskbar && connectedNow && uiMode == 0 && g_app.streaming.load() && havePt &&
                pointOnTabletTaskbar(pt)) {
                tbPending = true;
                tbArmMs = tickNow;
                tbDeadlineMs = tickNow + 2500ULL;
                tbEpoch = g_tbInputEpoch.load(std::memory_order_acquire);
            }
            lDownOnTaskbar = false;
        }
        prevRButton = rdown;
        // Pick up a display-locked touch taskbar tap armed by the touch thread.
        uint64_t touchArmMs = g_tbTouchArmMs.exchange(0, std::memory_order_acq_rel);
        if (touchArmMs) {
            tbPending = true;
            tbArmMs = touchArmMs;
            tbDeadlineMs = touchArmMs + 2500ULL;
            tbEpoch = g_tbTouchArmEpoch.load(std::memory_order_acquire);
            tbFgBefore = (HWND)g_tbTouchArmFg.load(std::memory_order_relaxed);
            tbFgBeforeIconic = tbFgBefore && IsWindow(tbFgBefore) && IsIconic(tbFgBefore) != FALSE;
        }
        if (tbPending) {
            if (!connectedNow || uiMode != 0 || tickNow >= tbDeadlineMs ||
                g_tbInputEpoch.load(std::memory_order_acquire) != tbEpoch) {
                tbPending = false;
            } else if (tbFgBefore && !tbFgBeforeIconic && IsWindow(tbFgBefore) && IsIconic(tbFgBefore)) {
                // The click minimized the previously foreground app (taskbar toggle); any new
                // foreground window is just the fallback app, not something to move.
                tbPending = false;
            } else if (tickNow >= tbArmMs + 140ULL) {
                HWND fg = GetForegroundWindow();
                // A minimized window can remain the foreground handle while iconic; its own
                // taskbar click restores it, so treat that restoration as an activation too.
                if (fg && (fg != tbFgBefore || (tbFgBeforeIconic && !IsIconic(fg)))) {
                    wchar_t cls[80] = {};
                    GetClassNameW(fg, cls, 79);
                    bool taskbarClass = wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0;
                    if (!taskbarClass) {
                        std::string proc = windowProcessBaseLower(fg);
                        if (isShellSystemWindow(fg) || isShellUiProcessName(proc)) {
                            tbPending = false; // Start/Search/flyout/desktop, not an app activation
                        } else if (fg == g_hwnd) {
                            tbPending = false;
                        } else if (IsIconic(fg)) {
                            // Shell is restoring/launching the app; keep waiting for its window.
                        } else if (isTaskbarAppCandidate(fg)) {
                            DisplayTarget td;
                            HMONITOR tabHm = nullptr;
                            if (resolveTabletDisplay(td)) {
                                tabHm = MonitorFromPoint(POINT{(td.rect.left + td.rect.right) / 2, (td.rect.top + td.rect.bottom) / 2}, MONITOR_DEFAULTTONEAREST);
                            }
                            HMONITOR fgHm = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
                            if (tabHm && fgHm && fgHm != tabHm) moveTaskbarWindowAsync(fg);
                            tbPending = false;
                        }
                    }
                }
            }
        }
        if (ldown && !prevLButton && havePt) {
            bool forwardNative = connectedNow && uiMode != 0 && !islandOpenNow && onTabletPt && !g_islandLeftSwallow.load();
            if (forwardNative) {
                int tx, ty;
                nativeTouchCoords(pt.x, pt.y, tx, ty);
                sendControlTouch(0, tx, ty);
                nativeMouseDown = true;
                nativeLastX = tx;
                nativeLastY = ty;
            }
        }
        prevLButton = ldown;
        if (nativeMouseDown) {
            if (!connectedNow || uiMode == 0 || islandOpenNow) {
                if (connectedNow && uiMode != 0) sendControlTouch(2, nativeLastX, nativeLastY);
                nativeMouseDown = false;
            } else if (ldown) {
                int tx = nativeLastX, ty = nativeLastY;
                if (havePt) nativeTouchCoords(pt.x, pt.y, tx, ty);
                if (tx != nativeLastX || ty != nativeLastY) {
                    sendControlTouch(1, tx, ty);
                    nativeLastX = tx;
                    nativeLastY = ty;
                }
            } else {
                int tx = nativeLastX, ty = nativeLastY;
                if (havePt) nativeTouchCoords(pt.x, pt.y, tx, ty);
                sendControlTouch(2, tx, ty);
                nativeMouseDown = false;
            }
        }
        // Tablet foreground z-order: if the focused app window is on the Tablet display but a
        // pinned/always-on-top app window (e.g. an Electron window with WS_EX_TOPMOST) covers it,
        // temporarily promote the focused app above that pinned window. Restores the original
        // non-topmost state as soon as focus leaves it / moves off the Tablet / mode changes so
        // other apps' own always-on-top state is never permanently altered. Documented Win32
        // polling + SetWindowPos only (no hooks/UIA).
        HWND zFgCur = GetForegroundWindow();
        HWND zFgApp = zFgCur ? tabletTopOwner(zFgCur) : nullptr;
        if (zFgApp && (!IsWindow(zFgApp) || IsIconic(zFgApp) || !isTaskbarAppCandidate(zFgApp))) zFgApp = nullptr;
        if (zFgApp != zLastFg || tickNow - zLastCheckMs >= 120ULL) {
            zLastFg = zFgApp;
            zLastCheckMs = tickNow;
            if (!g_app.running.load() || !connectedNow || uiMode != 0 || !haveTabletRect || !zFgApp) {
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
            bool visible = cursorShown && pt.x >= g_geo.capL.load() && pt.x < g_geo.capR.load() && pt.y >= g_geo.capT.load() && pt.y < g_geo.capB.load() && !g_touchDown.load() && !capturedMoveCursor;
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
        lastSeenFg = GetForegroundWindow();
        if (hTimer) {
            LARGE_INTEGER due;
            // Waitable-timer units are 100 ns: -40000 = 4 ms (250 Hz) for fresh 120 Hz pointer samples.
            due.QuadPart = -40000;
            if (SetWaitableTimer(hTimer, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(hTimer, 20);
            else Sleep(4);
        } else {
            Sleep(4);
        }
    }
    restorePromotedZ();
    if (hTimer) CloseHandle(hTimer);
}

// ============================================================================ USB2 Lite H.264 encoder (Media Foundation MFT)
// Hardware path: Intel Quick Sync Video H.264 Encoder MFT (async MFT unlocked via MF_TRANSFORM_ASYNC_UNLOCK)
// running on the iGPU, so the simple 1080p60 USB2 profile works when the dGPU is inactive and stays light
// on battery. Fallback: Microsoft H.264 Encoder MFT (software, synchronous) - always surfaced in logs,
// host status/UI and telemetry as "SOFTWARE H264" (never a silent fallback).
struct H264Summary {
    bool key = false;
    std::vector<uint8_t> sps;
    std::vector<uint8_t> pps;
};

static H264Summary parseH264AnnexB(const uint8_t* data, size_t size) {
    H264Summary out;
    auto findStart = [&](size_t from, size_t& scLen) -> size_t {
        for (size_t p = from; p + 3 <= size; p++) {
            if (data[p] == 0 && data[p + 1] == 0) {
                if (p + 3 <= size && data[p + 2] == 1) { scLen = 3; return p; }
                if (p + 4 <= size && data[p + 2] == 0 && data[p + 3] == 1) { scLen = 4; return p; }
            }
        }
        return (size_t)-1;
    };
    struct Nal { size_t s, e; };
    std::vector<Nal> nals;
    size_t scLen = 0;
    size_t pos = findStart(0, scLen);
    while (pos != (size_t)-1) {
        size_t ns = pos + scLen;
        size_t nextScLen = 0;
        size_t nextPos = findStart(ns, nextScLen);
        size_t ne = (nextPos == (size_t)-1) ? size : nextPos;
        if (ne > ns) nals.push_back({ns, ne});
        pos = nextPos;
        scLen = nextScLen;
    }
    for (auto& n : nals) {
        if (n.e <= n.s) continue;
        uint8_t hdr = data[n.s];
        uint8_t type = hdr & 0x1F;
        if (type == 5) out.key = true; // IDR keyframe
        if (type == 7 || type == 8) {
            auto& dst = (type == 7) ? out.sps : out.pps;
            static const uint8_t sc[4] = {0, 0, 0, 1};
            dst.insert(dst.end(), sc, sc + 4);
            dst.insert(dst.end(), data + n.s, data + n.e);
        }
    }
    return out;
}

struct LitePacket {
    std::vector<uint8_t> data;
    uint64_t capUs = 0;
    bool key = false;
};

struct LiteH264Encoder {
    static const GUID kIntelQsvH264Clsid;
    static const GUID kMsH264Clsid;
    ComPtr<IMFTransform> mft;
    ComPtr<ICodecAPI> codecApi;
    ComPtr<IMFMediaEventGenerator> evGen;
    ComPtr<IMFSample> inSamples[4];
    ComPtr<IMFMediaBuffer> inBuffers[4];
    ComPtr<IMFSample> outReuse;
    int inRing = 0;
    int w = 0, h = 1080, fps = 60;
    uint32_t bitrate = 0;
    bool async = false;
    bool provides = false;
    DWORD outSize = 0;
    bool started = false;
    bool hardware = false;
    bool forceKeySet = false;
    bool forceKeyErrLogged = false;
    std::string label;
    std::string err;
    bool needInput = false;
    std::deque<uint64_t> submittedTimes;
    std::deque<LitePacket> outQueue;
    std::vector<uint8_t> spsCache, ppsCache, configCache;

    bool setOutputType() {
        ComPtr<IMFMediaType> outType;
        if (FAILED(MFCreateMediaType(outType.ReleaseAndGetAddressOf()))) { err = "MFCreateMediaType failed"; return false; }
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        outType->SetUINT32(MF_LOW_LATENCY, TRUE);
        MFSetAttributeSize(outType.Get(), MF_MT_FRAME_SIZE, (UINT32)w, (UINT32)h);
        MFSetAttributeRatio(outType.Get(), MF_MT_FRAME_RATE, (UINT32)fps, 1);
        MFSetAttributeRatio(outType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        HRESULT hr = mft->SetOutputType(0, outType.Get(), 0);
        if (FAILED(hr)) { err = "SetOutputType failed 0x" + [&]() { char b[16]; snprintf(b, sizeof(b), "%08lX", (unsigned long)hr); return std::string(b); }(); return false; }
        return true;
    }

    bool setInputType() {
        ComPtr<IMFMediaType> inType;
        if (FAILED(MFCreateMediaType(inType.ReleaseAndGetAddressOf()))) { err = "MFCreateMediaType in failed"; return false; }
        inType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        inType->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        inType->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)w);
        inType->SetUINT32(MF_LOW_LATENCY, TRUE);
        MFSetAttributeSize(inType.Get(), MF_MT_FRAME_SIZE, (UINT32)w, (UINT32)h);
        MFSetAttributeRatio(inType.Get(), MF_MT_FRAME_RATE, (UINT32)fps, 1);
        MFSetAttributeRatio(inType.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
        HRESULT hr = mft->SetInputType(0, inType.Get(), 0);
        if (FAILED(hr)) { err = "SetInputType failed 0x" + [&]() { char b[16]; snprintf(b, sizeof(b), "%08lX", (unsigned long)hr); return std::string(b); }(); return false; }
        return true;
    }

    void configureCodecApi() {
        if (!codecApi) return;
        auto setv = [&](const GUID& g, VARIANT v) { codecApi->SetValue(&g, &v); };
        VARIANT v; VariantInit(&v);
        v.vt = VT_BOOL; v.boolVal = VARIANT_TRUE; setv(CODECAPI_AVLowLatencyMode, v);
        v.vt = VT_UI4; v.ulVal = 0; setv(CODECAPI_AVEncMPVDefaultBPictureCount, v);
        v.ulVal = eAVEncCommonRateControlMode_CBR; setv(CODECAPI_AVEncCommonRateControlMode, v);
        v.ulVal = bitrate; setv(CODECAPI_AVEncCommonMeanBitRate, v);
        setv(CODECAPI_AVEncCommonMaxBitRate, v);
        uint32_t bufBits = bitrate / (uint32_t)fps * 2;
        if (bufBits < 100000) bufBits = 100000;
        v.ulVal = bufBits; setv(CODECAPI_AVEncCommonBufferSize, v);
        v.ulVal = eAVScenarioInfo_VideoConference; setv(CODECAPI_AVScenarioInfo, v);
        v.ulVal = (uint32_t)fps * 2; setv(CODECAPI_AVEncMPVGOPSize, v);
    }

    bool tryInit(REFCLSID clsid, bool unlockAsync, bool isHardware, const char* tag, std::string& failReason) {
        ComPtr<IMFTransform> m;
        HRESULT hr = CoCreateInstance(clsid, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&m));
        if (FAILED(hr)) { failReason = "CoCreateInstance failed"; return false; }
        ComPtr<IMFAttributes> attrs;
        m->GetAttributes(&attrs);
        if (attrs && unlockAsync) {
            hr = attrs->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE);
            if (FAILED(hr)) { failReason = "MF_TRANSFORM_ASYNC_UNLOCK failed"; return false; }
        }
        UINT32 asyncVal = 0;
        if (attrs) attrs->GetUINT32(MF_TRANSFORM_ASYNC, &asyncVal);

        mft = m;
        async = asyncVal != 0;
        err.clear();
        if (!setOutputType()) { failReason = err; mft.Reset(); return false; }
        if (!setInputType()) { failReason = err; mft.Reset(); return false; }
        ComPtr<ICodecAPI> ca;
        if (SUCCEEDED(m.As(&ca))) codecApi = ca;
        configureCodecApi();
        if (async) {
            ComPtr<IMFMediaEventGenerator> eg;
            hr = m.As(&eg);
            if (FAILED(hr)) { failReason = "IMFMediaEventGenerator unavailable"; mft.Reset(); return false; }
            evGen = eg;
        } else {
            evGen.Reset();
        }
        MFT_OUTPUT_STREAM_INFO osi{};
        hr = mft->GetOutputStreamInfo(0, &osi);
        if (FAILED(hr)) { failReason = "GetOutputStreamInfo failed"; mft.Reset(); return false; }
        provides = (osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
        outSize = osi.cbSize;
        if (!provides) {
            ComPtr<IMFMediaBuffer> ob;
            DWORD sz = outSize ? outSize : (DWORD)((size_t)w * h * 3);
            if (FAILED(MFCreateMemoryBuffer(sz, ob.ReleaseAndGetAddressOf()))) { failReason = "out buffer alloc failed"; mft.Reset(); return false; }
            if (FAILED(MFCreateSample(outReuse.ReleaseAndGetAddressOf()))) { failReason = "out sample alloc failed"; mft.Reset(); return false; }
            outReuse->AddBuffer(ob.Get());
        } else {
            outReuse.Reset();
        }
        size_t nv12Size = (size_t)w * h * 3 / 2;
        for (int i = 0; i < 4; i++) {
            inBuffers[i].Reset();
            inSamples[i].Reset();
            if (FAILED(MFCreateMemoryBuffer((DWORD)nv12Size, inBuffers[i].ReleaseAndGetAddressOf()))) { failReason = "input buffer alloc failed"; mft.Reset(); return false; }
            if (FAILED(MFCreateSample(inSamples[i].ReleaseAndGetAddressOf()))) { failReason = "input sample alloc failed"; mft.Reset(); return false; }
            inSamples[i]->AddBuffer(inBuffers[i].Get());
        }
        inRing = 0;
        submittedTimes.clear();
        outQueue.clear();
        spsCache.clear(); ppsCache.clear(); configCache.clear();
        needInput = !async;
        forceKeySet = false;
        mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        started = true;
        hardware = isHardware;
        label = isHardware ? "INTEL QSV H264" : "SOFTWARE H264";
        (void)tag;
        return true;
    }

    bool init(int width, int height, int framesPerSec, int mbps, std::string& outErr) {
        w = width; h = height; fps = framesPerSec; bitrate = (uint32_t)mbps * 1000000u;
        err.clear();
        std::string fail1, fail2;
        if (!g_liteForceSoftware.load()) {
            if (tryInit(kIntelQsvH264Clsid, true, true, "IntelQSVH264", fail1)) {
                llog("lite encoder: using Intel QSV H264 hardware MFT");
                return true;
            }
        } else {
            fail1 = "forced software (LIMITLESS_LITE_SOFTWARE=1)";
        }
        llog("lite encoder: Intel QSV H264 unavailable (" + fail1 + "); trying Microsoft H264 encoder MFT");
        if (tryInit(kMsH264Clsid, false, false, "MSH264", fail2)) {
            llog("lite encoder: SOFTWARE H264 FALLBACK ACTIVE (Microsoft H264 Encoder MFT) - surfaced in UI/telemetry");
            return true;
        }
        outErr = "Intel QSV: " + fail1 + "; software: " + fail2;
        err = outErr;
        return false;
    }

    bool renegotiateOutput() {
        ComPtr<IMFMediaType> newOut;
        HRESULT hr = mft->GetOutputAvailableType(0, 0, newOut.ReleaseAndGetAddressOf());
        if (FAILED(hr)) { err = "GetOutputAvailableType failed"; return false; }
        hr = mft->SetOutputType(0, newOut.Get(), 0);
        if (FAILED(hr)) { err = "SetOutputType stream change failed"; return false; }
        MFT_OUTPUT_STREAM_INFO osi{};
        if (SUCCEEDED(mft->GetOutputStreamInfo(0, &osi))) {
            provides = (osi.dwFlags & MFT_OUTPUT_STREAM_PROVIDES_SAMPLES) != 0;
            outSize = osi.cbSize;
        }
        outReuse.Reset();
        return true;
    }

    void recordSample(IMFSample* smp) {
        if (!smp) return;
        DWORD len = 0;
        if (FAILED(smp->GetTotalLength(&len)) || len == 0) return;
        ComPtr<IMFMediaBuffer> mb;
        if (FAILED(smp->ConvertToContiguousBuffer(mb.ReleaseAndGetAddressOf()))) {
            if (FAILED(smp->GetBufferByIndex(0, mb.ReleaseAndGetAddressOf()))) return;
        }
        BYTE* ptr = nullptr;
        DWORD cap = 0;
        if (FAILED(mb->Lock(&ptr, nullptr, &cap))) return;
        DWORD n = len < cap ? len : cap;
        H264Summary hs = parseH264AnnexB(ptr, n);
        if (!hs.sps.empty()) spsCache = hs.sps;
        if (!hs.pps.empty()) ppsCache = hs.pps;
        if (!hs.sps.empty() || !hs.pps.empty()) {
            configCache = spsCache;
            configCache.insert(configCache.end(), ppsCache.begin(), ppsCache.end());
        }
        LitePacket p;
        p.data.assign(ptr, ptr + n);
        p.key = hs.key;
        LONGLONG st = 0;
        if (!submittedTimes.empty()) { p.capUs = submittedTimes.front(); submittedTimes.pop_front(); }
        else if (SUCCEEDED(smp->GetSampleTime(&st)) && st > 0) p.capUs = (uint64_t)st;
        else p.capUs = nowUs();
        mb->Unlock();
        outQueue.push_back(std::move(p));
    }

    bool processOutput() {
        int maxTries = async ? 1 : 8;
        for (int tries = 0; tries < maxTries; tries++) {
            MFT_OUTPUT_DATA_BUFFER odb{};
            odb.dwStreamID = 0;
            DWORD status = 0;
            if (!provides) {
                if (!outReuse) {
                    ComPtr<IMFMediaBuffer> ob;
                    DWORD sz = outSize ? outSize : (DWORD)((size_t)w * h * 3);
                    if (FAILED(MFCreateMemoryBuffer(sz, ob.ReleaseAndGetAddressOf()))) { err = "out buffer alloc failed"; return false; }
                    if (FAILED(MFCreateSample(outReuse.ReleaseAndGetAddressOf()))) { err = "out sample alloc failed"; return false; }
                    outReuse->AddBuffer(ob.Get());
                }
                odb.pSample = outReuse.Get();
            }
            HRESULT hr = mft->ProcessOutput(0, 1, &odb, &status);
            if (hr == MF_E_TRANSFORM_STREAM_CHANGE) {
                if (provides && odb.pSample) odb.pSample->Release();
                if (odb.pEvents) odb.pEvents->Release();
                if (!renegotiateOutput()) return false;
                return true;
            }
            if (hr == MF_E_TRANSFORM_NEED_MORE_INPUT) {
                if (provides && odb.pSample) odb.pSample->Release();
                if (odb.pEvents) odb.pEvents->Release();
                break;
            }
            if (FAILED(hr)) {
                if (provides && odb.pSample) odb.pSample->Release();
                if (odb.pEvents) odb.pEvents->Release();
                char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr);
                err = std::string("ProcessOutput failed ") + b;
                return false;
            }
            if (odb.pSample) {
                recordSample(odb.pSample);
                if (provides) odb.pSample->Release();
            }
            if (odb.pEvents) odb.pEvents->Release();
            if (status & MFT_OUTPUT_DATA_BUFFER_INCOMPLETE) continue;
            if (async) break;
        }
        return true;
    }

    bool pollEvents() {
        if (!mft || !started) return true;
        if (async) {
            if (!evGen) return true;
            for (int n = 0; n < 24; n++) {
                ComPtr<IMFMediaEvent> ev;
                HRESULT hr = evGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, ev.ReleaseAndGetAddressOf());
                if (hr == MF_E_NO_EVENTS_AVAILABLE) break;
                if (FAILED(hr)) { char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr); err = std::string("GetEvent failed ") + b; return false; }
                MediaEventType et = 0;
                ev->GetType(&et);
                if (et == METransformNeedInput) {
                    needInput = true;
                } else if (et == METransformHaveOutput) {
                    if (!processOutput()) return false;
                } else if (et == METransformDrainComplete) {
                }
            }
        } else {
            if (!processOutput()) return false;
        }
        return true;
    }

    bool submitFrame(const uint8_t* nv12, uint64_t captureUs, uint64_t frameDurUs, bool forceIdr) {
        if (!mft || !started || !needInput) return false;
        int idx = inRing % 4;
        BYTE* p = nullptr;
        HRESULT hr = inBuffers[idx]->Lock(&p, nullptr, nullptr);
        if (FAILED(hr)) { err = "input lock failed"; return false; }
        memcpy(p, nv12, (size_t)w * h * 3 / 2);
        inBuffers[idx]->Unlock();
        inSamples[idx]->SetSampleTime((LONGLONG)captureUs);
        inSamples[idx]->SetSampleDuration((LONGLONG)frameDurUs);
        if (forceIdr && codecApi) {
            VARIANT v; VariantInit(&v);
            v.vt = VT_UI4; v.ulVal = 1;
            HRESULT sh = codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v);
            if (FAILED(sh) && !forceKeyErrLogged) { forceKeyErrLogged = true; llog("lite encoder: force keyframe request failed 0x" + [&]() { char b[16]; snprintf(b, sizeof(b), "%08lX", (unsigned long)sh); return std::string(b); }()); }
        }
        hr = mft->ProcessInput(0, inSamples[idx].Get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            return false; // retry next slot; needInput stays true
        }
        if (FAILED(hr)) {
            char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr);
            err = std::string("ProcessInput failed ") + b;
            return false;
        }
        needInput = !async; // sync MFT can accept the next frame; async waits for METransformNeedInput
        submittedTimes.push_back(captureUs);
        inRing = (inRing + 1) % 4;
        return true;
    }

    void shutdown() {
        if (mft && started) {
            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_OF_STREAM, 0);
            mft->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        }
        started = false;
        for (int i = 0; i < 4; i++) { inSamples[i].Reset(); inBuffers[i].Reset(); }
        outReuse.Reset();
        evGen.Reset();
        codecApi.Reset();
        mft.Reset();
        outQueue.clear();
        submittedTimes.clear();
    }
};
const GUID LiteH264Encoder::kIntelQsvH264Clsid = {0x4be8d3c0, 0x0515, 0x4a37, {0xad, 0x55, 0xe4, 0xba, 0xe1, 0x9a, 0xf4, 0x71}};
const GUID LiteH264Encoder::kMsH264Clsid = {0x6ca50344, 0x051a, 0x4ded, {0x97, 0x79, 0xa4, 0x33, 0x05, 0x16, 0x5e, 0x35}};

static const int kBitrateLadder[] = {25, 40, 60, 80, 120};
static int bitrateStepDown(int mbps) {
    int best = 0;
    for (int r : kBitrateLadder) if (r < mbps && r > best) best = r;
    return best > 0 ? best : mbps;
}
static int bitrateStepUp(int eff, int preset) {
    for (int r : kBitrateLadder) if (r > eff) return r <= preset ? r : preset;
    return preset;
}

static void resetStreamStats();

static void streamWorkerThread() {

    setCurrentThreadName(L"Stream");    g_app.workerRunning.store(true);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // steady 120 Hz pacing: minimize scheduler preemption
    setStatus("Streaming capture -> NVENC HEVC -> tablet");
    int streamW = g_geo.streamW.load(), streamH = g_geo.streamH.load();
    if (streamW < 100 || streamH < 100) { streamW = 1920; streamH = 1200; }
    Capture cap;
    cap.streamW = streamW;
    cap.streamH = streamH;
    if (!cap.init()) {
        setStatus("DXGI Desktop Duplication init failed", "Check GPU driver / display state");
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
        g_app.workerRunning.store(false);
        PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
        return;
    }
    g_geo.streamW.store(streamW);
    g_geo.streamH.store(streamH);
    g_geo.capW.store(cap.w);
    g_geo.capH.store(cap.h);
    {
        int activeH = (int)((float)streamW * cap.h / cap.w + 0.5f);
        if (activeH > streamH) activeH = streamH;
        int barTop = (streamH - activeH) / 2;
        g_geo.activeH.store(activeH);
        g_geo.barTop.store(barTop);
        g_geo.capL.store(cap.rect.left);
        g_geo.capT.store(cap.rect.top);
        g_geo.capR.store(cap.rect.right);
        g_geo.capB.store(cap.rect.bottom);
    }
    Encoder enc;
    int curBitrate = g_app.bitrateMbps.load();
    int curFps = g_app.targetFps.load();
    if (curFps != 60 && curFps != 120) curFps = kStreamFps;
    if (!enc.init(streamW, streamH, curFps, (double)curBitrate, cap.gpuPath ? cap.dev.Get() : nullptr, cap.gpuPath ? cap.nv12Tex.Get() : nullptr)) {
        setStatus("NVENC init failed", enc.err);
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
        g_app.workerRunning.store(false);
        PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
        return;
    }
    std::vector<uint8_t> nv12;
    if (!cap.gpuPath) nv12.resize((size_t)streamW * streamH * 3 / 2);
    std::vector<uint8_t> rotBgra;
    std::vector<uint8_t> bs;
    std::vector<uint8_t> pkt;
    pkt.reserve(2 << 20);
    std::atomic<uint32_t> seq{0};
    uint64_t frameDurUs = (uint64_t)(1000000.0 / curFps + 0.5);
    uint64_t frameDurNs = 1000000000ULL / (uint64_t)curFps;
    uint64_t idealSlotNs = nowNs();
    uint64_t nextDeadlineNs = idealSlotNs;
    uint64_t phaseErrNs = 0;
    const int64_t kMaxSlewNs = 200000; // spread stall recovery over following frames at <=0.2 ms/frame (no bursts)
    const int64_t kRebaseErrNs = 8000000; // a stall >8 ms rebases the cadence grid instead of sprinting
    bool firstFrameLogged = false;
    bool forceIdr = false;
    uint64_t caps = 0, encs = 0, sends = 0;
    uint64_t bytes = 0, lastSecond = nowUs();
    uint32_t sentFrames = 0;
    uint32_t capInSec = 0, encInSec = 0, sendInSec = 0;
    uint32_t skipsInSec = 0;
    bool resetStats = true;
    int64_t kCreditCap = 5; // base frames sent but not yet rendered on the tablet; adaptively stretches to 8 under jitter (env LIMITLESS_CREDIT overrides base)
    const int64_t kMaxCreditCap = 8; // hard cap: only real device overload beyond this skips a slot
    int64_t activeCreditCap = kCreditCap;
    uint64_t lastCreditStretchMs = 0;
    uint64_t lastCreditDecayMs = 0;
    const int64_t kPrimeCap = 6; // bounded startup/prime depth before the first rendered frame
    bool creditOverride = false;
    {
        wchar_t cb[16];
        if (GetEnvironmentVariableW(L"LIMITLESS_CREDIT", cb, 16) > 0) {
            int v = _wtoi(cb);
            if (v >= 1 && v <= 16) { kCreditCap = v; activeCreditCap = v; creditOverride = true; }
        }
    }
    // At 2560x1600 the tablet decoder is slower than 1920x1200; start from a slightly wider window,
    // still adaptively bounded by kMaxCreditCap so occasional jitter never skips a frame slot.
    if (!creditOverride && (int64_t)streamW * streamH >= 2560LL * 1600) { kCreditCap = 5; activeCreditCap = kCreditCap; }
    g_app.renderedSeq.store(-1);
    g_app.creditSkips.store(0);
    g_app.effectiveBitrateMbps.store(curBitrate);
    int capGen = cap.generation;
    int curPreset = curBitrate;
    uint32_t seenPresetNonce = g_app.presetNonce.load();
    int holdSecs = 4, calmSecs = 0, calmNeed = 30, observeUpSecs = 0, upFailures = 0;
    int skipWin[3] = {0, 0, 0}, skipWinIdx = 0, skipWinSum = 0;
    bool autoUp = true; // 4 s startup grace
    uint64_t lastGrabOkUs = nowUs();
    int grabReinitTries = 0;
    int encErrStreak = 0;
    auto applyTarget = [&](int newTarget, const std::string& why) -> bool {
        if (newTarget == curBitrate) { g_app.effectiveBitrateMbps.store(curBitrate); return true; }
        uint64_t rb0 = nowUs();
        bool reconf = enc.reconfigureBitrate((double)newTarget);
        uint64_t rb1 = nowUs();
        llog("bitrate " + std::to_string(curBitrate) + "->" + std::to_string(newTarget) + " (" + why + ") " + (reconf ? "reconfigure ok " : "reconfigure FAIL, full reinit ") + std::to_string((rb1 - rb0) / 1000) + "ms");
        if (!reconf) {
            enc.shutdown();
            if (!enc.init(streamW, streamH, curFps, (double)newTarget, cap.gpuPath ? cap.dev.Get() : nullptr, cap.gpuPath ? cap.nv12Tex.Get() : nullptr)) {
                setStatus("NVENC re-init failed", enc.err);
                return false;
            }
        }
        curBitrate = newTarget;
        g_app.effectiveBitrateMbps.store(newTarget);
        forceIdr = true;
        return true;
    };

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE hPace = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    llog(std::string("stream worker pace timer=") + (hPace ? "highres" : "fallback"));
    auto paceWait = [&]() {
        if (cap.gpuPath) {
            // Pump Desktop Duplication during the idle window so lumpy DWM/VDD frame delivery is
            // queued into the capture jitter buffer instead of surfacing as duplicates on the tablet.
            while (true) {
                int64_t rem = (int64_t)nextDeadlineNs - (int64_t)nowNs();
                if (rem <= 0) return;
                if (rem > 1300000) {
                    // Only pump while enough slack remains; never let a capture pump overrun the deadline.
                    cap.pumpGpu();
                    rem = (int64_t)nextDeadlineNs - (int64_t)nowNs();
                    if (rem <= 0) return;
                    if (rem > 1300000) {
                        if (hPace) {
                            LARGE_INTEGER due;
                            due.QuadPart = -10000; // 1 ms slices, then poll capture again
                            if (SetWaitableTimer(hPace, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(hPace, 20);
                            else SwitchToThread();
                        } else {
                            Sleep(0);
                        }
                        continue;
                    }
                }
                if (hPace) {
                    int64_t waitNs = rem - 150000; // sleep to 0.15 ms before the slot, then briefly spin
                    if (waitNs > 0) {
                        LARGE_INTEGER due;
                        LONGLONG ticks = (LONGLONG)((waitNs + 99) / 100);
                        if (ticks < 1) ticks = 1;
                        due.QuadPart = -ticks;
                        if (SetWaitableTimer(hPace, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(hPace, 120);
                    }
                    while ((int64_t)nextDeadlineNs - (int64_t)nowNs() > 0) YieldProcessor();
                    return;
                } else {
                    if (rem > 1800000) Sleep((DWORD)((rem - 900000) / 1000000));
                    else if (rem > 250000) Sleep(0);
                    else YieldProcessor();
                    continue;
                }
            }
        }
        int64_t rem = (int64_t)nextDeadlineNs - (int64_t)nowNs();
        if (rem <= 0) return;
        if (hPace) {
            int64_t waitNs = rem - 300000;
            if (waitNs > 0) {
                LARGE_INTEGER due;
                LONGLONG ticks = (LONGLONG)((waitNs + 99) / 100);
                if (ticks < 1) ticks = 1;
                due.QuadPart = -ticks;
                if (SetWaitableTimer(hPace, &due, 0, nullptr, nullptr, FALSE)) {
                    WaitForSingleObject(hPace, 120);
                }
            }
            while ((int64_t)nextDeadlineNs - (int64_t)nowNs() > 0) YieldProcessor();
        } else {
            while (true) {
                int64_t r2 = (int64_t)nextDeadlineNs - (int64_t)nowNs();
                if (r2 <= 0) break;
                if (r2 > 1800000) Sleep((DWORD)((r2 - 900000) / 1000000));
                else if (r2 > 250000) Sleep(0);
                else YieldProcessor();
            }
        }
    };

    if (cap.gpuPath) {
        // Prefill the jitter buffer with two frames (one extra frame held back) so a slightly late
        // DWM/VDD frame never turns into a duplicated frame on the tablet.
        uint64_t tPre = nowUs();
        while (nowUs() - tPre < 80000 && cap.ringCount < 2) {
            cap.pumpGpu();
            SwitchToThread();
        }
        llog("capture prefill frames=" + std::to_string(cap.ringCount) + " took=" + std::to_string((nowUs() - tPre) / 1000) + "ms");
        idealSlotNs = nowNs();
        nextDeadlineNs = idealSlotNs;
    }
    while (!g_app.stopWorker.load() && g_app.running.load()) {
        uint64_t actualNs = nowNs();
        if (actualNs < nextDeadlineNs) {
            paceWait();
            actualNs = nowNs();
        }
        uint64_t now = nowUs();
        int64_t rawErr = (int64_t)actualNs - (int64_t)idealSlotNs;
        if (rawErr > kRebaseErrNs) {
            idealSlotNs = actualNs;
            phaseErrNs = 0;
        } else if (rawErr > 0) {
            phaseErrNs = (uint64_t)rawErr;
        } else {
            phaseErrNs = 0;
        }
        auto advanceSchedule = [&]() {
            idealSlotNs += frameDurNs;
            uint64_t catchup = phaseErrNs < (uint64_t)kMaxSlewNs ? phaseErrNs : (uint64_t)kMaxSlewNs;
            nextDeadlineNs = idealSlotNs + (phaseErrNs - catchup);
        };

        // capture re-init (VDD refresh/topology change) invalidates GPU D3D11 device/textures -> rebind encoder
        if (cap.generation != capGen) {
            capGen = cap.generation;
            if (cap.gpuPath || enc.d3dMode) {
                enc.shutdown();
                if (!enc.init(streamW, streamH, curFps, (double)curBitrate, cap.gpuPath ? cap.dev.Get() : nullptr, cap.gpuPath ? cap.nv12Tex.Get() : nullptr)) {
                    setStatus("NVENC re-init after capture reset failed", enc.err);
                    break;
                }
                forceIdr = true;
                holdSecs = 6; // decoder/panel settle time after a refresh switch
                skipWin[0] = skipWin[1] = skipWin[2] = 0; skipWinSum = 0;
                calmSecs = 0;
                llog(std::string("encoder rebound after capture re-init (") + (cap.gpuPath ? "gpu" : "cpu") + " gen=" + std::to_string(capGen) + ")");
            }
        }

        // user preset change -> adopt it as the new effective target (adaptive controller restarts)
        int presetReq = g_app.bitrateMbps.load();
        uint32_t nonceReq = g_app.presetNonce.load();
        if (presetReq != curPreset || nonceReq != seenPresetNonce) {
            bool samePreset = presetReq == curPreset;
            seenPresetNonce = nonceReq;
            curPreset = presetReq;
            if (!applyTarget(presetReq, samePreset ? "preset reset" : "preset")) break;
            holdSecs = 2;
            skipWin[0] = skipWin[1] = skipWin[2] = 0; skipWinIdx = 0; skipWinSum = 0;
            calmSecs = 0; calmNeed = 30; observeUpSecs = 0; upFailures = 0; autoUp = true;
        }

        // Adaptive Power Sync: 120 <-> 60 fps changes (VDD refresh + encoder + tablet Surface are switched together)
        int wantFps = g_app.targetFps.load();
        if (wantFps != curFps && (wantFps == 60 || wantFps == 120)) {
            int oldFps = curFps;
            bool reconf = enc.setFps(wantFps);
            bool okFps = reconf;
            if (!okFps) {
                enc.shutdown();
                okFps = enc.init(streamW, streamH, wantFps, (double)curBitrate, cap.gpuPath ? cap.dev.Get() : nullptr, cap.gpuPath ? cap.nv12Tex.Get() : nullptr);
            }
            if (!okFps) { setStatus("NVENC fps re-init failed", enc.err); break; }
            curFps = wantFps;
            frameDurUs = (uint64_t)(1000000.0 / curFps + 0.5);
            frameDurNs = 1000000000ULL / (uint64_t)curFps;
            idealSlotNs = nowNs();
            nextDeadlineNs = idealSlotNs;
            phaseErrNs = 0;
            forceIdr = true;
            holdSecs = 6; // decoder/panel settle time after a refresh switch
            skipWin[0] = skipWin[1] = skipWin[2] = 0; skipWinSum = 0;
            calmSecs = 0;
            llog("stream fps " + std::to_string(oldFps) + "->" + std::to_string(curFps) + (reconf ? " (reconfigure ok)" : " (encoder reinit)"));
        }

        // credit limiter: keep in-flight frames bounded. Never block/burst the pacing loop; if the
        // device is truly behind the (generous) cap, skip this slot cleanly and keep the 120 Hz grid.
        {
            uint32_t nextSeq = seq.load();
            int64_t r = g_app.renderedSeq.load();
            // Frames sent but not yet released to the display: nextSeq frames sent (0..nextSeq-1); r=-1 => none rendered.
            int64_t outstanding = (int64_t)nextSeq - 1 - r;
            if (outstanding < 0) outstanding = 0;
            int64_t capNow = (r < 0) ? std::min(activeCreditCap, kPrimeCap) : activeCreditCap;
            if (outstanding >= capNow) {
                // Brief event-driven grace (~3 ms) so VStats feedback arriving right after the
                // pacing slot boundary returns credit and keeps the 120 Hz grid smooth.
                if (g_creditWake) {
                    uint64_t graceEnd = nowUs() + 4500ULL;
                    while (outstanding >= capNow && nowUs() < graceEnd) {
                        int64_t remUs = (int64_t)graceEnd - (int64_t)nowUs();
                        DWORD waitMs = (DWORD)((remUs + 999) / 1000);
                        if (waitMs < 1) waitMs = 1;
                        WaitForSingleObject(g_creditWake, waitMs);
                        r = g_app.renderedSeq.load();
                        int64_t out2 = (int64_t)nextSeq - 1 - r;
                        if (out2 < 0) out2 = 0;
                        outstanding = out2;
                    }
                }
            }
            if (outstanding >= capNow) {
                if (!creditOverride && r >= 0 && outstanding < kMaxCreditCap) {
                    // Absorb transient decode/feedback lag instead of skipping a 120 Hz slot:
                    // widen the in-flight window by one; it decays back after a calm period.
                    int64_t newCap = std::max(activeCreditCap, outstanding + 1);
                    if (newCap > kMaxCreditCap) newCap = kMaxCreditCap;
                    if (newCap > activeCreditCap) {
                        activeCreditCap = newCap;
                        lastCreditStretchMs = GetTickCount64();
                        llog("credit window " + std::to_string(activeCreditCap) + " (in-flight " + std::to_string(outstanding) + " absorbed, no slot skipped)");
                    }
                } else {
                    skipsInSec++;
                    g_app.creditSkips.fetch_add(1);
                    g_app.inFlight.store((uint32_t)outstanding);
                    advanceSchedule();
                    continue;
                }
            }
            now = nowUs();
        }

        // take the next desktop frame (GPU ring jitter buffer; CPU fallback: AVX2 convert)
        uint64_t tG0 = nowUs();
        bool fresh = false;
        bool grabbed = false;
        uint64_t captureUs = now;
        if (cap.gpuPath) {
            cap.pumpGpu();
            if (cap.everGpu) {
                grabbed = true;
                uint64_t qCapUs = 0;
                if (cap.takeGpu(qCapUs)) {
                    fresh = true;
                    captureUs = qCapUs;
                }
            }
        } else {
            grabbed = cap.grab(fresh);
        }
        if (!grabbed) {
            advanceSchedule();
            uint64_t failT = nowUs();
            if (failT - lastGrabOkUs > 3000000ULL) {
                if (grabReinitTries < 2) {
                    grabReinitTries++;
                    llog("capture stalled; re-init attempt " + std::to_string(grabReinitTries));
                    if (cap.init()) {
                        lastGrabOkUs = failT;
                        // generation changed -> next loop rebinds the encoder (gpu) and resumes frames
                    } else if (grabReinitTries >= 2) {
                        setStatus("Capture lost", "Display capture unavailable");
                        break;
                    }
                }
            }
            Sleep(1);
            continue;
        }
        lastGrabOkUs = nowUs();
        grabReinitTries = 0;
        uint64_t tG1 = nowUs();
        bool got = fresh;
        if (fresh) capInSec++;

        if (!cap.gpuPath) {
            int activeH = g_geo.activeH.load(), barTop = g_geo.barTop.load();
            if (cap.rotDeg == 0) {
                convertBgraToNv12(cap.mapped, cap.mappedPitch, cap.w, cap.h, nv12.data(), streamW, streamH, activeH, barTop);
            } else {
                int dw = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcH : cap.srcW;
                int dh = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcW : cap.srcH;
                rotBgra.resize((size_t)dw * dh * 4);
                rotateBgraCpu(cap.mapped, cap.mappedPitch, cap.srcW, cap.srcH, rotBgra.data(), cap.rotDeg);
                convertBgraToNv12(rotBgra.data(), dw * 4, dw, dh, nv12.data(), streamW, streamH, activeH, barTop);
            }
            cap.unmap();
        }
        uint64_t tC1 = nowUs();
        uint64_t submitUs = tC1;
        if (g_app.forceIdr.exchange(false)) forceIdr = true;
        NalSummary nal;
        if (!enc.encode(cap.gpuPath ? nullptr : nv12.data(), captureUs, frameDurUs, forceIdr, bs, nal)) {
            static int encErrLogs = 0;
            if (encErrLogs < 3) { encErrLogs++; llog("encode error: " + enc.err); }
            setStatus("encode error", enc.err);
            encErrStreak++;
            if (encErrStreak >= 5) {
                llog("encoder failed repeatedly; re-initializing");
                enc.shutdown();
                if (!enc.init(streamW, streamH, curFps, (double)curBitrate, cap.gpuPath ? cap.dev.Get() : nullptr, cap.gpuPath ? cap.nv12Tex.Get() : nullptr)) {
                    setStatus("NVENC re-init failed", enc.err);
                    break;
                }
                forceIdr = true;
                encErrStreak = 0;
            }
            Sleep(50);
            advanceSchedule();
            continue;
        }
        encErrStreak = 0;
        bool key = nal.key || forceIdr;
        forceIdr = false;
        encInSec++;
        if (!nal.config.empty()) enc.configCache = nal.config;

        // packetize: CONFIG before first frame and before keyframes
        pkt.clear();
        auto appendHeader = [&](uint32_t s, uint64_t capTs, uint64_t subTs, uint64_t sndTs, uint32_t flags, uint32_t payloadSize) {
            size_t off = pkt.size();
            pkt.resize(off + 52);
            uint8_t* h = pkt.data() + off;
            memset(h, 0, 52);
            putU32(h + 0, 0x564D544Cu);
            putU32(h + 4, s);
            putU64(h + 8, capTs);
            putU64(h + 16, subTs);
            putU64(h + 24, sndTs);
            putU32(h + 32, flags);
            h[36] = 1; // HEVC
            putU16(h + 38, (uint16_t)streamW);
            putU16(h + 40, (uint16_t)streamH);
            putU32(h + 44, (uint32_t)frameDurUs);
            putU32(h + 48, payloadSize);
        };
        if ((seq.load() == 0 || key) && !enc.configCache.empty()) {
            appendHeader(seq.load(), captureUs, submitUs, nowUs(), 2, (uint32_t)enc.configCache.size());
            pkt.insert(pkt.end(), enc.configCache.begin(), enc.configCache.end());
        }
        uint32_t flags = key ? 1u : 0u;
        appendHeader(seq.load(), captureUs, submitUs, nowUs(), flags, (uint32_t)bs.size());
        pkt.insert(pkt.end(), bs.begin(), bs.end());
        uint64_t tE1 = nowUs();
        SOCKET vs = g_videoSock.load();
        if (vs == INVALID_SOCKET || !sendAll(vs, pkt.data(), pkt.size())) {
            if (!g_app.stopWorker.load()) setStatus("video connection lost");
            break;
        }
        uint64_t tS1 = nowUs();
        if (!firstFrameLogged) {
            firstFrameLogged = true;
            llog("first frame sent +" + std::to_string((tS1 - g_launchBeginUs.load()) / 1000) + "ms after launch");
        }
        if (got) { g_dbgGrabUs += (tG1 - tG0); g_dbgConvUs += (tC1 - tG1); g_dbgEncUs += (tE1 - tC1); g_dbgSendUs += (tS1 - tE1); g_dbgFrames++; }
        bytes += bs.size();
        sentFrames++;
        sendInSec++;
        seq.fetch_add(1);
        {
            int64_t rr = g_app.renderedSeq.load();
            uint32_t ns = seq.load();
            if (rr >= 0 && rr < (int64_t)ns) g_app.inFlight.store((uint32_t)((int64_t)ns - 1 - rr));
            else g_app.inFlight.store(0);
        }

        // once-per-second host stats
        now = nowUs();
        if (now - lastSecond >= 1000000) {
            double dt = (double)(now - lastSecond) / 1000000.0;
            g_app.captureFpsX100.store((uint32_t)(capInSec / dt * 100));
            g_app.encodeFpsX100.store((uint32_t)(encInSec / dt * 100));
            g_app.sendFpsX100.store((uint32_t)(sendInSec / dt * 100));
            g_app.mbpsX100.store((uint32_t)(bytes * 8.0 / 1e6 / dt * 100));
            bytes = 0; capInSec = encInSec = sendInSec = 0; lastSecond = now;
            int secSkips = (int)skipsInSec;
            skipsInSec = 0;
            // Gradually return the adaptive credit window to its low-latency base after a short
            // calm period (6 s, one step per 0.4 s) so transient jitter is absorbed without
            // leaving streaming latency elevated for long.
            if (activeCreditCap > kCreditCap && GetTickCount64() - lastCreditStretchMs > 6000 &&
                GetTickCount64() - lastCreditDecayMs > 400) {
                activeCreditCap--;
                lastCreditDecayMs = GetTickCount64();
                llog("credit window " + std::to_string(activeCreditCap) + " (decayed after calm)");
            }
            if (g_dbgFrames > 0) {
                FILE* lf = nullptr;
                char lp[MAX_PATH];
                GetTempPathA(MAX_PATH, lp);
                strcat(lp, "limitless_host_stats.log");
                lf = fopen(lp, "a");
                if (lf) {
                    fprintf(lf, "t=%.1f frames=%d capFps=%.1f q=%d grab=%.2fms conv=%.2fms enc=%.2fms send=%.2fms sentFps=%.1f mbps=%.1f tgt=%d devFps=%.1f e2e=%.1fms drops=%u inflight=%u skip=%d\n",
                            now / 1e6, g_dbgFrames, g_app.captureFpsX100.load() / 100.0, cap.ringCount,
                            g_dbgGrabUs / 1000.0 / g_dbgFrames, g_dbgConvUs / 1000.0 / g_dbgFrames,
                            g_dbgEncUs / 1000.0 / g_dbgFrames, g_dbgSendUs / 1000.0 / g_dbgFrames,
                            g_app.sendFpsX100.load() / 100.0, g_app.mbpsX100.load() / 100.0, curBitrate,
                            g_app.devFpsX100.load() / 100.0, g_app.devE2eAvgUs.load() / 1000.0, g_app.devDropped.load(),
                            g_app.inFlight.load(), secSkips);
                    fclose(lf);
                }
                g_dbgGrabUs = g_dbgConvUs = g_dbgEncUs = g_dbgSendUs = 0; g_dbgFrames = 0;
            }
            // Adaptive bitrate: quality adapts before frame rate. Sustained skip pressure (>=2 skips/s
            // for 3 consecutive seconds) steps the NVENC target down the ladder; after calm it steps back
            // toward the user's preset (exponential backoff, max 2 failed step-ups per preset).
            skipWinSum -= skipWin[skipWinIdx];
            skipWin[skipWinIdx] = secSkips;
            skipWinSum += secSkips;
            skipWinIdx = (skipWinIdx + 1) % 3;
            bool stressed = (skipWinSum >= 24); // >=24 credit skips over the last 3 seconds (real overload; normal latency-cap skips are ~2-4/s)
            if (holdSecs > 0) {
                holdSecs--;
                skipWin[0] = skipWin[1] = skipWin[2] = 0; skipWinSum = 0;
            } else if (stressed) {
                if (observeUpSecs > 0) {
                    observeUpSecs = 0;
                    upFailures++;
                    if (upFailures >= 2) autoUp = false;
                    calmNeed = std::min(180, calmNeed * 2);
                }
                int lower = curBitrate;
                int steps = (secSkips >= 8 && curBitrate >= 80) ? 2 : 1;
                for (int k = 0; k < steps; k++) lower = bitrateStepDown(lower);
                if (lower < curBitrate) {
                    if (!applyTarget(lower, "adapt down skips3s=" + std::to_string(skipWinSum))) break;
                    holdSecs = 2;
                    skipWin[0] = skipWin[1] = skipWin[2] = 0; skipWinSum = 0;
                    calmSecs = 0;
                }
            } else {
                calmSecs++;
                if (observeUpSecs > 0) {
                    observeUpSecs--;
                    if (observeUpSecs == 0) { calmNeed = 30; upFailures = 0; calmSecs = 0; }
                }
                if (autoUp && curBitrate < curPreset && calmSecs >= calmNeed && observeUpSecs == 0) {
                    int up = bitrateStepUp(curBitrate, curPreset);
                    if (up > curBitrate) {
                        if (!applyTarget(up, "adapt up calm=" + std::to_string(calmSecs))) break;
                        holdSecs = 3;
                        observeUpSecs = 5;
                        calmSecs = 0;
                    }
                }
            }
        }
        // Keep the exact 120.000 Hz average grid. Any lateness is recovered gradually (<=0.2 ms per
        // following frame) instead of bursting or losing time permanently; big stalls rebase.
        advanceSchedule();
        (void)caps; (void)encs; (void)sends; (void)sentFrames; (void)resetStats;
    }
    cap.unmap();
    if (hPace) CloseHandle(hPace);
    enc.shutdown();
    llog("stream worker exit stopWorker=" + std::to_string((int)g_app.stopWorker.load()) + " running=" + std::to_string((int)g_app.running.load()));
    if (!g_app.stopWorker.load()) g_wantStreaming.store(false); // error/connection exit: do not auto-restart in a loop
    {
        SOCKET vs = g_videoSock.exchange(INVALID_SOCKET);
        if (vs != INVALID_SOCKET) { shutdown(vs, SD_BOTH); closesocket(vs); }
    }
    g_app.streaming.store(false);
    resetStreamStats();
    g_app.workerRunning.store(false);
    releaseInjectedTouch();
    PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
}

// ============================================================================ USB2 Lite stream worker (1080p60 H.264 only)
// Fixed 1920x1080@60 (or 1080x1920 portrait), H.264 via Intel QSV / surfaced software fallback,
// 10 Mbps CBR, CPU NV12 conversion + CPU capture staging so it works without the dGPU (and stays
// light on battery / well inside the USB 2.0 link budget). The normal NVENC HEVC worker above is
// used whenever Auto Lite is off/armed (AC + dGPU).
static void streamWorkerThreadLite() {

    setCurrentThreadName(L"LiteStream");    g_app.workerRunning.store(true);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool coInited = SUCCEEDED(coHr);
    HRESULT mfHr = MFStartup(MF_VERSION);
    bool mfInited = SUCCEEDED(mfHr);
    int streamW = g_geo.streamW.load(), streamH = g_geo.streamH.load();
    if (!((streamW == kLiteWidth && streamH == kLiteHeight) || (streamW == kLiteHeight && streamH == kLiteWidth))) {
        if (g_tabletPortrait.load()) { streamW = kLiteHeight; streamH = kLiteWidth; }
        else { streamW = kLiteWidth; streamH = kLiteHeight; }
    }
    g_app.effectiveBitrateMbps.store(kLiteBitrateMbps);
    setStatus("USB2 Lite stream starting (1080p60 H.264)...");
    Capture cap;
    cap.allowGpuPath = false; // CPU staging -> NV12 -> Media Foundation H.264 MFT
    cap.streamW = streamW;
    cap.streamH = streamH;
    if (!cap.init()) {
        setStatus("USB2 Lite capture init failed", "Check GPU driver / display state");
        g_liteEncoderKind.store(0);
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
        g_app.workerRunning.store(false);
        if (mfInited) MFShutdown();
        if (coInited) CoUninitialize();
        PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
        return;
    }
    g_geo.streamW.store(streamW);
    g_geo.streamH.store(streamH);
    g_geo.capW.store(cap.w);
    g_geo.capH.store(cap.h);
    {
        int activeH = (int)((float)streamW * cap.h / cap.w + 0.5f);
        if (activeH > streamH) activeH = streamH;
        int barTop = (streamH - activeH) / 2;
        g_geo.activeH.store(activeH);
        g_geo.barTop.store(barTop);
        g_geo.capL.store(cap.rect.left);
        g_geo.capT.store(cap.rect.top);
        g_geo.capR.store(cap.rect.right);
        g_geo.capB.store(cap.rect.bottom);
    }
    LiteH264Encoder lenc;
    std::string lerr;
    if (!lenc.init(streamW, streamH, kLiteFps, kLiteBitrateMbps, lerr)) {
        g_liteEncoderKind.store(0);
        llog("lite encoder init FAILED: " + lerr);
        setStatus("USB2 Lite encoder init failed", lerr);
        cap.unmap();
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
        g_app.workerRunning.store(false);
        if (mfInited) MFShutdown();
        if (coInited) CoUninitialize();
        PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
        return;
    }
    g_liteEncoderKind.store(lenc.hardware ? 1 : 2);
    llog(std::string("lite stream: ") + lenc.label + " " + std::to_string(streamW) + "x" + std::to_string(streamH) +
         " @ " + std::to_string(kLiteFps) + " FPS, " + std::to_string(kLiteBitrateMbps) + " Mbps CBR (USB2 simple mode)");
    setStatus(std::string("USB2 Lite: ") + lenc.label + " " + std::to_string(streamW) + "x" + std::to_string(streamH) + " @ 60 FPS");
    std::vector<uint8_t> nv12((size_t)streamW * streamH * 3 / 2);
    std::vector<uint8_t> rotBgra;
    std::vector<uint8_t> pkt;
    pkt.reserve(1 << 20);
    std::atomic<uint32_t> seq{0};
    const uint64_t frameDurUs = (uint64_t)(1000000.0 / kLiteFps + 0.5);
    const uint64_t frameDurNs = 1000000000ULL / (uint64_t)kLiteFps;
    uint64_t idealSlotNs = nowNs();
    uint64_t nextDeadlineNs = idealSlotNs;
    uint64_t phaseErrNs = 0;
    const uint64_t kMaxSlewNs = 200000;
    const uint64_t kRebaseErrNs = 8000000;
    bool firstFrameLogged = false;
    bool forceIdr = false;
    bool hasPendingFrame = false;
    uint64_t pendingCapUs = 0;
    uint64_t bytes = 0, lastSecond = nowUs();
    uint32_t capInSec = 0, sendInSec = 0;
    uint64_t lastGrabOkUs = nowUs();
    int grabReinitTries = 0;
    int64_t kCreditCap = 6; // 1080p60 simple mode: 6 frames ~= 100 ms latency window
    const int64_t kPrimeCap = 4;
    {
        wchar_t cb[16];
        if (GetEnvironmentVariableW(L"LIMITLESS_CREDIT", cb, 16) > 0) {
            int v = _wtoi(cb);
            if (v >= 1 && v <= 16) kCreditCap = v;
        }
    }
    g_app.renderedSeq.store(-1);
    g_app.creditSkips.store(0);
    auto creditState = [&]() -> std::pair<int64_t, int64_t> {
        uint32_t nextSeq = seq.load();
        int64_t r = g_app.renderedSeq.load();
        int64_t outstanding = (int64_t)nextSeq - 1 - r;
        if (outstanding < 0) outstanding = 0;
        int64_t capNow = (r < 0) ? std::min(kCreditCap, kPrimeCap) : kCreditCap;
        return {outstanding, capNow};
    };

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
    HANDLE hPace = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    auto waitSlice = [&](uint64_t maxNs) {
        uint64_t rem = nextDeadlineNs > nowNs() ? nextDeadlineNs - nowNs() : 0;
        if (rem == 0) { SwitchToThread(); return; }
        uint64_t waitNs = rem < maxNs ? rem : maxNs;
        if (waitNs > 250000) {
            if (hPace) {
                LARGE_INTEGER due;
                LONGLONG ticks = (LONGLONG)((waitNs + 99) / 100);
                if (ticks < 1) ticks = 1;
                due.QuadPart = -ticks;
                if (SetWaitableTimer(hPace, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(hPace, 20);
                else Sleep(1);
            } else {
                Sleep(1);
            }
        } else {
            YieldProcessor();
        }
    };

    while (!g_app.stopWorker.load() && g_app.running.load()) {
        bool didWork = false;
        if (g_app.forceIdr.exchange(false)) forceIdr = true;

        // 1. Poll Media Foundation async events (non-blocking; fast loop so NeedInput is not missed
        //    by waiting for the next 16.67 ms capture slot).
        uint64_t tEnc0 = nowUs();
        if (!lenc.pollEvents()) {
            llog("lite encoder poll error: " + lenc.err);
            setStatus("USB2 Lite encode error", lenc.err);
            break;
        }
        g_dbgEncUs += nowUs() - tEnc0;

        // 2. Send one queued encoded packet if available within the in-flight credit budget.
        {
            auto [outstanding, capNow] = creditState();
            if (!lenc.outQueue.empty() && outstanding < capNow) {
                LitePacket lp = std::move(lenc.outQueue.front());
                lenc.outQueue.pop_front();
                bool key = lp.key;
                uint32_t s = seq.load();
                pkt.clear();
                auto appendHeader = [&](uint32_t sq, uint64_t capTs, uint64_t subTs, uint64_t sndTs, uint32_t flags, uint32_t payloadSize) {
                    size_t off = pkt.size();
                    pkt.resize(off + 52);
                    uint8_t* h = pkt.data() + off;
                    memset(h, 0, 52);
                    putU32(h + 0, 0x564D544Cu);
                    putU32(h + 4, sq);
                    putU64(h + 8, capTs);
                    putU64(h + 16, subTs);
                    putU64(h + 24, sndTs);
                    putU32(h + 32, flags);
                    h[36] = 2; // H.264 (Lite) - Android uses OMX.qcom.video.decoder.avc
                    putU16(h + 38, (uint16_t)streamW);
                    putU16(h + 40, (uint16_t)streamH);
                    putU32(h + 44, (uint32_t)frameDurUs);
                    putU32(h + 48, payloadSize);
                };
                if ((s == 0 || key) && !lenc.configCache.empty()) {
                    appendHeader(s, lp.capUs, lp.capUs, nowUs(), 2, (uint32_t)lenc.configCache.size());
                    pkt.insert(pkt.end(), lenc.configCache.begin(), lenc.configCache.end());
                }
                appendHeader(s, lp.capUs, lp.capUs, nowUs(), key ? 1u : 0u, (uint32_t)lp.data.size());
                pkt.insert(pkt.end(), lp.data.begin(), lp.data.end());
                uint64_t tS0 = nowUs();
                SOCKET vs = g_videoSock.load();
                if (vs == INVALID_SOCKET || !sendAll(vs, pkt.data(), pkt.size())) {
                    if (!g_app.stopWorker.load()) setStatus("video connection lost");
                    break;
                }
                uint64_t tS1 = nowUs();
                if (!firstFrameLogged) {
                    firstFrameLogged = true;
                    llog("first frame sent +" + std::to_string((tS1 - g_launchBeginUs.load()) / 1000) + "ms");
                }
                bytes += lp.data.size();
                sendInSec++;
                g_dbgSendUs += tS1 - tS0;
                g_dbgFrames++;
                seq.fetch_add(1);
                uint32_t ns = seq.load();
                int64_t rr = g_app.renderedSeq.load();
                if (rr >= 0 && rr < (int64_t)ns) g_app.inFlight.store((uint32_t)((int64_t)ns - 1 - rr));
                else g_app.inFlight.store(0);
                didWork = true;
            }
        }

        // 3. Capture & convert the desktop onto the fixed 60 Hz grid (always latest frame; a frame
        //    that has not been submitted to the encoder yet is simply replaced by the newer capture).
        uint64_t nowNsNow = nowNs();
        if (nowNsNow >= nextDeadlineNs) {
            int64_t rawErr = (int64_t)nowNsNow - (int64_t)idealSlotNs;
            if (rawErr > kRebaseErrNs) {
                idealSlotNs = nowNsNow;
                phaseErrNs = 0;
            } else if (rawErr > 0) {
                phaseErrNs = (uint64_t)rawErr;
            } else {
                phaseErrNs = 0;
            }
            auto advanceSchedule = [&]() {
                idealSlotNs += frameDurNs;
                uint64_t catchup = phaseErrNs < kMaxSlewNs ? phaseErrNs : kMaxSlewNs;
                nextDeadlineNs = idealSlotNs + (phaseErrNs - catchup);
            };
            uint64_t tG0 = nowUs();
            bool fresh = false;
            bool grabbed = cap.grab(fresh);
            uint64_t tG1 = nowUs();
            if (!grabbed) {
                if (nowUs() - lastGrabOkUs > 3000000ULL) {
                    if (grabReinitTries < 2) {
                        grabReinitTries++;
                        llog("lite capture stalled; re-init attempt " + std::to_string(grabReinitTries));
                        if (cap.init()) lastGrabOkUs = nowUs();
                        else if (grabReinitTries >= 2) { setStatus("Capture lost", "Display capture unavailable"); advanceSchedule(); break; }
                    }
                }
            } else {
                lastGrabOkUs = nowUs();
                grabReinitTries = 0;
                if (fresh) capInSec++;
                uint64_t tC0 = nowUs();
                int activeH = g_geo.activeH.load(), barTop = g_geo.barTop.load();
                if (cap.rotDeg == 0) {
                    convertBgraToNv12(cap.mapped, cap.mappedPitch, cap.w, cap.h, nv12.data(), streamW, streamH, activeH, barTop);
                } else {
                    int dw = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcH : cap.srcW;
                    int dh = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcW : cap.srcH;
                    rotBgra.resize((size_t)dw * dh * 4);
                    rotateBgraCpu(cap.mapped, cap.mappedPitch, cap.srcW, cap.srcH, rotBgra.data(), cap.rotDeg);
                    convertBgraToNv12(rotBgra.data(), dw * 4, dw, dh, nv12.data(), streamW, streamH, activeH, barTop);
                }
                cap.unmap();
                uint64_t tC1 = nowUs();
                pendingCapUs = tG0;
                hasPendingFrame = true;
                g_dbgGrabUs += (tG1 - tG0);
                g_dbgConvUs += (tC1 - tC0);
                didWork = true;
            }
            advanceSchedule();
        }

        // 4. Submit the latest frame whenever the MFT requested input (and credit allows).
        {
            auto [outstanding, capNow] = creditState();
            if (hasPendingFrame && lenc.needInput && outstanding < capNow) {
                uint64_t tSub0 = nowUs();
                bool submitted = lenc.submitFrame(nv12.data(), pendingCapUs, frameDurUs, forceIdr);
                g_dbgEncUs += nowUs() - tSub0;
                if (!lenc.err.empty() && !submitted && lenc.needInput) {
                    llog("lite encoder submit error: " + lenc.err);
                    setStatus("USB2 Lite encode error", lenc.err);
                    break;
                }
                if (submitted) {
                    hasPendingFrame = false;
                    forceIdr = false;
                    didWork = true;
                }
            } else if (outstanding >= capNow && !lenc.outQueue.empty()) {
                g_app.creditSkips.fetch_add(1);
            }
        }

        // 5. Once-per-second stats (same log format as the normal worker).
        uint64_t now = nowUs();
        if (now - lastSecond >= 1000000) {
            double dt = (double)(now - lastSecond) / 1000000.0;
            uint32_t capFpsX100 = (uint32_t)(capInSec / dt * 100);
            uint32_t sendFpsX100 = (uint32_t)(sendInSec / dt * 100);
            g_app.captureFpsX100.store(capFpsX100);
            g_app.encodeFpsX100.store(sendFpsX100);
            g_app.sendFpsX100.store(sendFpsX100);
            g_app.mbpsX100.store((uint32_t)(bytes * 8.0 / 1e6 / dt * 100));
            bytes = 0; capInSec = 0; sendInSec = 0; lastSecond = now;
            if (g_dbgFrames > 0) {
                FILE* lf = nullptr;
                char lp[MAX_PATH];
                GetTempPathA(MAX_PATH, lp);
                strcat(lp, "limitless_host_stats.log");
                lf = fopen(lp, "a");
                if (lf) {
                    fprintf(lf, "t=%.1f frames=%d capFps=%.1f q=%d grab=%.2fms conv=%.2fms enc=%.2fms send=%.2fms sentFps=%.1f mbps=%.1f tgt=%d devFps=%.1f e2e=%.1fms drops=%u inflight=%u skip=%d\n",
                            now / 1e6, g_dbgFrames, g_app.captureFpsX100.load() / 100.0, cap.ringCount,
                            g_dbgGrabUs / 1000.0 / g_dbgFrames, g_dbgConvUs / 1000.0 / g_dbgFrames,
                            g_dbgEncUs / 1000.0 / g_dbgFrames, g_dbgSendUs / 1000.0 / g_dbgFrames,
                            g_app.sendFpsX100.load() / 100.0, g_app.mbpsX100.load() / 100.0, kLiteBitrateMbps,
                            g_app.devFpsX100.load() / 100.0, g_app.devE2eAvgUs.load() / 1000.0, g_app.devDropped.load(),
                            g_app.inFlight.load(), 0);
                    fclose(lf);
                }
                g_dbgGrabUs = g_dbgConvUs = g_dbgEncUs = g_dbgSendUs = 0; g_dbgFrames = 0;
            }
        }

        // 6. Wait briefly (<=1 ms) so async MFT events are picked up promptly without spinning.
        auto [outstanding2, capNow2] = creditState();
        bool immediate = !lenc.outQueue.empty() && outstanding2 < capNow2;
        if (!immediate && !didWork) waitSlice(1000000ULL);
    }
    cap.unmap();
    if (hPace) CloseHandle(hPace);
    lenc.shutdown();
    if (mfInited) MFShutdown();
    if (coInited) CoUninitialize();
    llog("lite stream worker exit stopWorker=" + std::to_string((int)g_app.stopWorker.load()) + " running=" + std::to_string((int)g_app.running.load()));
    if (!g_app.stopWorker.load()) g_wantStreaming.store(false);
    {
        SOCKET vs = g_videoSock.exchange(INVALID_SOCKET);
        if (vs != INVALID_SOCKET) { shutdown(vs, SD_BOTH); closesocket(vs); }
    }
    g_app.streaming.store(false);
    resetStreamStats();
    g_app.workerRunning.store(false);
    releaseInjectedTouch();
    PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
}

// ============================================================================ telemetry
static std::string jsonEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        if (c == '"' || c == '\\') { o.push_back('\\'); o.push_back(c); }
        else if ((unsigned char)c >= 32) o.push_back(c);
    }
    return o;
}

static std::string foregroundProcessName() {
    HWND fg = GetForegroundWindow();
    if (!fg) return "";
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) return "";
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) return "";
    wchar_t buf[MAX_PATH];
    DWORD sz = MAX_PATH;
    std::string name;
    if (QueryFullProcessImageNameW(h, 0, buf, &sz)) {
        char a[MAX_PATH * 2];
        WideCharToMultiByte(CP_UTF8, 0, buf, -1, a, sizeof(a), nullptr, nullptr);
        std::string full = a;
        size_t p = full.find_last_of("\\/");
        name = (p == std::string::npos) ? full : full.substr(p + 1);
    }
    CloseHandle(h);
    return name;
}

static void telemetryThread() {
    setCurrentThreadName(L"Telemetry");
    while (g_app.running.load() && !g_telStop.load()) {
        uint64_t cycleStart = nowUs();
        if (g_telSock.load() == INVALID_SOCKET) {
            Sleep(100);
            continue;
        }
        std::string app = foregroundProcessName();
        bool live = g_app.streaming.load();
        double sSend = live ? g_app.sendFpsX100.load() / 100.0 : 0.0;
        double sLat = live ? g_app.devE2eAvgUs.load() / 1000.0 : 0.0;
        char numBuf[64];
        int masterPct = 0;
        bool masterMuted = false;
        bool masterOk = audioMasterGet(masterPct, masterMuted);
        std::string audioJson = "{\"master\":";
        audioJson += masterOk ? std::to_string(masterPct) : "null";
        audioJson += ",\"muted\":";
        audioJson += masterOk ? (masterMuted ? "true" : "false") : "null";
        audioJson += ",\"mixer\":[";
        {
            std::vector<MixerSessionInfo> mixer = enumerateAudioMixer();
            for (size_t i = 0; i < mixer.size(); i++) {
                const auto& mi = mixer[i];
                if (i) audioJson += ",";
                audioJson += "{\"pid\":" + std::to_string(mi.pid) + ",\"app\":\"" + jsonEscape(mi.app) +
                             "\",\"name\":\"" + jsonEscape(mi.name) + "\",\"vol\":" + std::to_string(mi.vol) +
                             ",\"muted\":" + (mi.muted ? "true" : "false") +
                             ",\"active\":" + (mi.active ? "true" : "false") +
                             ",\"icon\":\"" + mi.icon + "\"}";
            }
        }
        audioJson += "]}";
        bool dlActive = false;
        int dlKind = 0;
        std::string dlLabel;
        displayLockSnapshot(dlActive, dlKind, dlLabel);
        std::string lockTarget = dlActive ? (dlKind == 1 ? "Laptop" : (dlKind == 2 ? "Tablet" : "Display")) : "";
        std::string json;
        json.reserve(512 + audioJson.size());
        json += "{\"ts\":" + std::to_string((unsigned long long)nowUs());
        json += ",\"stream\":{\"live\":" + std::string(live ? "true" : "false");
        snprintf(numBuf, sizeof(numBuf), "%.2f", sSend); json += ",\"sendFps\":" + std::string(numBuf);
        snprintf(numBuf, sizeof(numBuf), "%.2f", sLat); json += ",\"latencyMs\":" + std::string(numBuf);
        json += "}";
        json += ",\"activeApp\":\"" + jsonEscape(app) + "\"";
        json += ",\"audio\":" + audioJson;
        json += ",\"immersive\":" + std::string(g_immersive.load() ? "true" : "false");
        json += ",\"displayLock\":{\"active\":" + std::string(dlActive ? "true" : "false") + ",\"target\":\"" + jsonEscape(lockTarget) + "\"}";
        json += "}";
        sendTelemetry(json);
        int pollTick = 0;
        for (;;) {
            if (g_telStop.load() || !g_app.running.load()) break;
            uint64_t elapsed = nowUs() - cycleStart;
            if (elapsed >= 1000000ULL) break;
            uint64_t remainMs = (1000000ULL - elapsed + 999) / 1000;
            Sleep((DWORD)(remainMs > 100 ? 100 : remainMs));
            if ((++pollTick % 2) == 0) sendAudioLevel(false);
        }
    }

}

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
    for (int i = 0; i < 4; i++) g_app.islandRect[i].store(0);
    updateIslandHookOnUi();
}

static void disconnectAll() {
    stopCameraOverride("disconnect");
    stopAudioToTablet("disconnect");
    immersiveReset("disconnect");
    g_app.stopWorker.store(true);
    g_ctrlStop.store(true);
    g_telStop.store(true);
    { SOCKET s = g_videoSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    { SOCKET s = g_ctrlSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    { SOCKET s = g_telSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
    if (g_streamThread.joinable()) g_streamThread.join();
    g_app.stopWorker.store(false);
    if (g_ctrlThread.joinable()) g_ctrlThread.join();
    if (g_telThread.joinable()) g_telThread.join();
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
    for (int i = 0; i < 4; i++) g_app.islandRect[i].store(0);
    updateIslandHookOnUi();
}

static void resetStreamStats() {
    g_app.captureFpsX100.store(0); g_app.encodeFpsX100.store(0); g_app.sendFpsX100.store(0); g_app.mbpsX100.store(0);
    g_app.devDecoded.store(0); g_app.devPresented.store(0); g_app.devDropped.store(0); g_app.devQueue.store(0);
    g_app.devDecodeAvgUs.store(0); g_app.devE2eAvgUs.store(0); g_app.devFpsX100.store(0);
    g_app.inFlight.store(0); g_app.creditSkips.store(0);
}

static bool startVideoStream() {
    if (g_app.streaming.load()) return true;
    if (g_streamThread.joinable()) g_streamThread.join();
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
    g_liteEncoderKind.store(0);
    resetStreamStats();
    g_lastCursorX.store(-1);
    g_lastCursorY.store(-1);
    g_lastCursorVis.store(0);
    g_lastCursorShape.store(-1);
    {
        uint64_t now = nowUs();
        if (!g_launchTiming.exchange(false)) g_launchBeginUs.store(now); // resume/restart: time from stream start
    }
    g_streamThread = std::thread(g_liteActive.load() ? streamWorkerThreadLite : streamWorkerThread);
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

// Applies the selected stream resolution (1920x1200 balanced or 2560x1600 tablet max), tablet
// orientation and target refresh to the VDD, then reconnects the video stream if it was running.
static void applyDisplayTransition(bool wantPortrait, const std::string& why) {
    if (g_inDisplayTransition) return;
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
    if (vddModeMatches(rw, rh, hz, wantPortrait)) {
        syncGeometryFromVdd();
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
    bool ok = vddApplyDisplayMode(rw, rh, hz, wantPortrait, changed);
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
    llog("doLaunch begin");
    disconnectAll();
    std::string err;
    if (!g_app.running.load()) return;
    if (!verifyTablet(err)) {
        llog("verifyTablet FAIL: " + err);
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
    snprintf(cmd, sizeof(cmd), "shell am start -n dev.limitless.app/.MainActivity --ei token %u", token);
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
    SOCKET ts = connectChannel(kPortTelemetry, 3, token, 20);
    g_telSock.store(ts);
    g_ctrlStop.store(false);
    g_telStop.store(false);
    g_ctrlThread = std::thread(controlReaderThread);
    if (ts != INVALID_SOCKET) g_telThread = std::thread(telemetryThread);
    uint8_t ping[8];
    putU64(ping, nowUs());
    sendCtrl(1, ping, 8);
    // island config (zone geometry + timing)
    sendIslandConfig();
    llog("control connected; telSock=" + std::to_string((long long)ts));
    g_app.connected.store(true);
    g_app.mode.store(0);
    uint8_t modePayload[4] = {0, 0, 0, 0};
    sendCtrl(2, modePayload, 4);
    sendDisplayInfo();
    sendAudioState();
    sendCameraState();
    sendImmersiveState();
    sendAudioLevel(true);
    sendAudioFxState();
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
            updateIslandHookOnUi();
        }
        g_app.stopWorker.store(false);
    } else if (!g_app.streaming.load()) {
        startVideoStream();
    }
}

// ============================================================================ Direct2D UI
// Art direction: "Obsidian Instrument" - near-black ink, warm paper white, one signal orange,
// machined double-bezel panels, bundled Geist / Geist Mono type.
static ComPtr<ID2D1Factory> g_d2dFactory;
static ComPtr<IDWriteFactory> g_dwFactory;
static ComPtr<ID2D1HwndRenderTarget> g_rt;
static ComPtr<IDWriteTextFormat> g_fmtBrand, g_fmtTitle, g_fmtVal, g_fmtBtn;
static ComPtr<IDWriteTextFormat> g_fmtMono, g_fmtMonoMed, g_fmtMonoRight, g_fmtTab, g_fmtOpt, g_fmtHint, g_fmtHintR;
static bool g_geistLoaded = false;

struct UiButton {
    int id;
    D2D1_RECT_F rect;
    std::wstring label;
    int style; // 0 normal, 1 primary, 2 active accent, 3 disabled
    bool enabled;
};

static std::vector<UiButton> g_buttons;
static int g_hotButton = -1;

// Settings / keybind editor state (UI thread only).
static constexpr int kBtnSettings = 120;
static constexpr int kBtnSettingsBack = 121;
static constexpr int kBtnSettingsReset = 122;
static constexpr int kBtnSettingsApply = 123;
static constexpr int kBtnAutoLite = 124;
static constexpr int kBtnKeybindFirst = 130;
static bool g_showSettings = false;
static int g_captureKb = -1;
static std::string g_kbDraft[KB_COUNT] = {"Ctrl+Alt+L", "Ctrl+[", "Ctrl+]", "[ + ]"};
static std::string g_settingsMsg;
static bool g_settingsMsgOk = true;

static D2D1_RECT_F uiAutoLiteRowRect(float w) {
    return D2D1::RectF(40.0f, 176.0f, w - 40.0f, 242.0f);
}
static D2D1_RECT_F uiAutoLitePillRect(float w) {
    D2D1_RECT_F r = uiAutoLiteRowRect(w);
    return D2D1::RectF(r.right - 24.0f - 196.0f, r.top + 13.0f, r.right - 24.0f, r.top + 53.0f);
}
static D2D1_RECT_F uiKeybindRowRect(float w, int i) {
    float top = 252.0f + i * 70.0f;
    return D2D1::RectF(40.0f, top, w - 40.0f, top + 66.0f);
}

static void openSettingsScreen(HWND hwnd) {
    g_showSettings = true;
    g_captureKb = -1;
    g_hotButton = -1;
    g_settingsMsg.clear();
    g_settingsMsgOk = true;
    for (int i = 0; i < KB_COUNT; i++) g_kbDraft[i] = keybindSavedSpec(i);
    if (hwnd) {
        SetFocus(hwnd);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

static bool commitKeybindDrafts(HWND hwnd, std::string& err) {
    if (!applyKeybindSpecs(hwnd, g_kbDraft, true, err)) return false;
    for (int i = 0; i < KB_COUNT; i++) g_kbDraft[i] = keybindSavedSpec(i);
    return true;
}

static D2D1_COLOR_F col(UINT32 rgb, float a = 1.0f) {
    return D2D1::ColorF(((rgb >> 16) & 0xFF) / 255.0f, ((rgb >> 8) & 0xFF) / 255.0f, (rgb & 0xFF) / 255.0f, a);
}

static std::wstring widenStr(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring ws(n > 0 ? n - 1 : 0, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, ws.data(), n);
    return ws;
}

static void loadUiFonts() {
    const wchar_t* files[] = {L"Geist-Regular.ttf", L"Geist-Medium.ttf", L"Geist-SemiBold.ttf", L"GeistMono-Regular.ttf", L"GeistMono-Medium.ttf"};
    std::wstring roots[2] = {getRuntimeDir() + L"\\fonts", getExeDir() + L"\\fonts"};
    for (auto& root : roots) {
        bool any = false;
        for (auto f : files) {
            std::wstring p = root + L"\\" + f;
            if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES &&
                AddFontResourceExW(p.c_str(), FR_PRIVATE, nullptr) > 0) {
                g_geistLoaded = true;
                any = true;
            }
        }
        if (any) break;
    }
}

static void createTextFormats() {
    const wchar_t* sans = g_geistLoaded ? L"Geist" : L"Segoe UI";
    const wchar_t* mono = g_geistLoaded ? L"Geist Mono" : L"Consolas";
    auto mk = [&](const wchar_t* fam, float size, DWRITE_FONT_WEIGHT w, DWRITE_TEXT_ALIGNMENT align, ComPtr<IDWriteTextFormat>& f) {
        g_dwFactory->CreateTextFormat(fam, nullptr, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, L"en-us", &f);
        f->SetTextAlignment(align);
        f->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    };
    mk(sans, 25.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtBrand);
    mk(sans, 28.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtTitle);

    mk(sans, 20.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtVal);
    mk(sans, 14.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtBtn);
    mk(mono, 10.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtMono);
    mk(mono, 10.5f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtMonoMed);
    mk(mono, 10.5f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_TRAILING, g_fmtMonoRight);
    mk(mono, 10.5f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtTab);
    mk(mono, 10.5f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, g_fmtOpt);
    mk(mono, 9.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, g_fmtHint);
    mk(mono, 9.0f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_TRAILING, g_fmtHintR);
}

static void uiBuildButtons(float w) {
    g_buttons.clear();
    bool conn = g_app.connected.load();
    if (g_showSettings) {
        bool liteOn = g_autoLiteEnabled.load() != 0;
        g_buttons.push_back({kBtnAutoLite, uiAutoLitePillRect(w), liteOn ? L"ENABLED" : L"DISABLED", liteOn ? 2 : 0, true});
        for (int i = 0; i < KB_COUNT; i++) {
            g_buttons.push_back({kBtnKeybindFirst + i, uiKeybindRowRect(w, i), L"", 0, true});
        }
        const float btnY0 = 544.0f, btnY1 = 596.0f;
        g_buttons.push_back({kBtnSettingsReset, D2D1::RectF(40.0f, btnY0, 250.0f, btnY1), L"RESET DEFAULTS", 0, true});
        g_buttons.push_back({kBtnSettingsApply, D2D1::RectF(w - 40 - 150 - 14 - 180, btnY0, w - 40 - 150 - 14, btnY1), L"SAVE & APPLY", 1, true});
        g_buttons.push_back({kBtnSettingsBack, D2D1::RectF(w - 40 - 150, btnY0, w - 40, btnY1), L"BACK", 0, true});
        return;
    }
    const wchar_t* primaryLabel = g_app.streaming.load() ? L"STOP STREAM" : L"LAUNCH";
    g_buttons.push_back({1, D2D1::RectF(w - 40 - 208, 104, w - 40, 160), primaryLabel, 1, true});
    g_buttons.push_back({kBtnSettings, D2D1::RectF(w - 40 - 208 - 16 - 112, 116, w - 40 - 208 - 16, 148), L"SETTINGS", 0, true});
    const wchar_t* modes[2] = {L"DISPLAY", L"DECK"};
    const int modeIds[2] = {20, 22};
    const int modeVals[2] = {0, 2};
    for (int i = 0; i < 2; i++) {
        bool active = conn && g_app.mode.load() == modeVals[i];
        float x = 40.0f + i * 176.0f;
        g_buttons.push_back({modeIds[i], D2D1::RectF(x, 206, x + 176, 256), modes[i], active ? 2 : (conn ? 0 : 3), conn});
    }
    // Resolution selector: 1920x1200 balanced (default) or 2560x1600 tablet max (native panel).
    {
        int rm = clampResolutionMode(g_app.resolutionMode.load());
        const float rBtnA = 132.0f, rBtnB = 172.0f, rGap = 8.0f;
        const float rx0 = w - 40 - 26 - (rBtnA + rBtnB + rGap);
        g_buttons.push_back({100, D2D1::RectF(rx0, 286, rx0 + rBtnA, 322), L"1920x1200", rm == 0 ? 2 : 0, true});
        g_buttons.push_back({101, D2D1::RectF(rx0 + rBtnA + rGap, 286, rx0 + rBtnA + rGap + rBtnB, 322), L"2560x1600 MAX", rm == 1 ? 2 : 0, true});
    }
    const wchar_t* pmodes[3] = {L"AUTO", L"120 FPS", L"60 FPS"};
    const float optX0P = w - 40 - 26 - 360;
    for (int i = 0; i < 3; i++) {
        bool active = g_app.syncMode.load() == i;
        g_buttons.push_back({60 + i, D2D1::RectF(optX0P + i * 122.0f, 422, optX0P + i * 122.0f + 116, 458), pmodes[i], active ? 2 : 0, true});
    }
    const int rates[5] = {25, 40, 60, 80, 120};
    const float optX0 = w - 40 - 26 - 456;
    for (int i = 0; i < 5; i++) {
        bool active = g_app.bitrateMbps.load() == rates[i];
        wchar_t lbl[8];
        swprintf(lbl, 8, L"%d", rates[i]);
        g_buttons.push_back({40 + i, D2D1::RectF(optX0 + i * 92.0f, 354, optX0 + i * 92.0f + 88, 390), lbl, active ? 2 : 0, true});
    }
    // Display lock: pick laptop or tablet; unlock only via the global hotkey.
    bool dlActive = displayLockActive();
    int dlKind = displayLockKind();
    bool hotkeyOk = g_kbOk[KB_DISPLAY_LOCK].load();
    const float dlBtnW = 124.0f, dlGap = 8.0f;
    const float dlX0 = w - 40 - 26 - (dlBtnW * 2 + dlGap);
    g_buttons.push_back({80, D2D1::RectF(dlX0, 490, dlX0 + dlBtnW, 526), L"LAPTOP",
                         dlKind == 1 ? 2 : ((dlActive || !hotkeyOk) ? 3 : 0), !dlActive && hotkeyOk});
    g_buttons.push_back({81, D2D1::RectF(dlX0 + dlBtnW + dlGap, 490, dlX0 + dlBtnW * 2 + dlGap, 526), L"TABLET",
                         dlKind == 2 ? 2 : ((dlActive || !hotkeyOk) ? 3 : 0), !dlActive && hotkeyOk});
    // Camera override: tablet camera as PC webcam, laptop webcam disabled while active.
    bool camActive = g_camActive.load();
    bool camBusy = g_camBusy.load();
    const float camBtnW = 160.0f;
    const float camX0 = w - 40 - 26 - camBtnW;
    g_buttons.push_back({82, D2D1::RectF(camX0, 558, camX0 + camBtnW, 594), camActive ? L"TABLET CAM ON" : L"TABLET CAM",
                         camActive ? 2 : 0, !camBusy});
}

static void uiRender() {
    if (!g_rt) return;
    D2D1_SIZE_F sz = g_rt->GetSize();
    float w = sz.width, h = sz.height;
    uiBuildButtons(w);
    g_rt->BeginDraw();
    g_rt->SetTransform(D2D1::Matrix3x2F::Identity());
    g_rt->Clear(col(0x090708));

    auto solid = [&](UINT32 rgb, float a = 1.0f) {
        ComPtr<ID2D1SolidColorBrush> b;
        g_rt->CreateSolidColorBrush(col(rgb, a), &b);
        return b;
    };
    ComPtr<ID2D1SolidColorBrush> bText = solid(0xF3EDEF), bDim = solid(0xAD9FA5), bFaint = solid(0x7B6E74);
    ComPtr<ID2D1SolidColorBrush> bAccent = solid(0xFF3B66), bError = solid(0xFF7B86), bShell = solid(0x1D1418);
    ComPtr<ID2D1SolidColorBrush> bCore = solid(0x120E10), bCoreHover = solid(0x2C1B22), bLine = solid(0x3B2B32);
    ComPtr<ID2D1SolidColorBrush> bLineSoft = solid(0x2A1E24), bHi = solid(0xFFFFFF, 0.07f), bBlack = solid(0x0B090A);
    ComPtr<ID2D1SolidColorBrush> bOn = solid(0xFFFFFF), bOnDim = solid(0xFFFFFF, 0.74f), bOnFaint = solid(0xFFFFFF, 0.50f);
    ComPtr<ID2D1SolidColorBrush> bPink = solid(0xFFD0DA), bOnLine = solid(0xFFFFFF, 0.18f), bOnLineSoft = solid(0xFFFFFF, 0.10f);
    ComPtr<ID2D1SolidColorBrush> bShadow = solid(0x000000, 0.34f), bShadowSoft = solid(0x000000, 0.18f);

    // Dark burgundy-on-black background: diagonal burgundy wash fading into obsidian.
    {
        const float yL = 338.0f, yR = 286.0f;
        ComPtr<ID2D1PathGeometry> band, shadow;
        if (SUCCEEDED(g_d2dFactory->CreatePathGeometry(&shadow))) {
            ComPtr<ID2D1GeometrySink> sk;
            if (SUCCEEDED(shadow->Open(&sk))) {
                sk->BeginFigure(D2D1::Point2F(0, yL), D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine(D2D1::Point2F(w, yR));
                sk->AddLine(D2D1::Point2F(w, yR + 40.0f));
                sk->AddLine(D2D1::Point2F(0, yL + 40.0f));
                sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                sk->Close();
                D2D1_GRADIENT_STOP gs[2] = {{0.0f, col(0x000000, 0.45f)}, {1.0f, col(0x000000, 0.0f)}};
                ComPtr<ID2D1GradientStopCollection> gsc;
                g_rt->CreateGradientStopCollection(gs, 2, &gsc);
                ComPtr<ID2D1LinearGradientBrush> shb;
                if (SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, yR), D2D1::Point2F(0, yL + 40.0f)), gsc.Get(), &shb))) {
                    g_rt->FillGeometry(shadow.Get(), shb.Get());
                }
            }
        }
        if (SUCCEEDED(g_d2dFactory->CreatePathGeometry(&band))) {
            ComPtr<ID2D1GeometrySink> sk;
            if (SUCCEEDED(band->Open(&sk))) {
                sk->BeginFigure(D2D1::Point2F(0, 0), D2D1_FIGURE_BEGIN_FILLED);
                sk->AddLine(D2D1::Point2F(w, 0));
                sk->AddLine(D2D1::Point2F(w, yR));
                sk->AddLine(D2D1::Point2F(0, yL));
                sk->EndFigure(D2D1_FIGURE_END_CLOSED);
                sk->Close();
                D2D1_GRADIENT_STOP gs[4] = {
                    {0.0f, col(0x8E0A2A)}, {0.40f, col(0x5A0A1C)}, {0.74f, col(0x2A0A12)}, {1.0f, col(0x0B090A)}
                };
                ComPtr<ID2D1GradientStopCollection> gsc;
                g_rt->CreateGradientStopCollection(gs, 4, &gsc);
                ComPtr<ID2D1LinearGradientBrush> gb;
                if (SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 0), D2D1::Point2F(w, yL)), gsc.Get(), &gb))) {
                    g_rt->FillGeometry(band.Get(), gb.Get());
                }
                D2D1_GRADIENT_STOP bgStops[2] = {{0.0f, col(0x090708, 0.0f)}, {1.0f, col(0x140D11, 1.0f)}};
                ComPtr<ID2D1GradientStopCollection> bgGsc;
                g_rt->CreateGradientStopCollection(bgStops, 2, &bgGsc);
                ComPtr<ID2D1LinearGradientBrush> bgBr;
                if (SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(0, 480.0f), D2D1::Point2F(0, h)), bgGsc.Get(), &bgBr))) {
                    g_rt->FillRectangle(D2D1::RectF(0, 480.0f, w, h), bgBr.Get());
                }
            }
        }
    }

    auto drawText = [&](const std::wstring& s, const D2D1_RECT_F& r, IDWriteTextFormat* fmt, ID2D1Brush* br) {
        g_rt->DrawText(s.c_str(), (UINT32)s.size(), fmt, r, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    auto measureW = [&](const std::wstring& s, IDWriteTextFormat* fmt) -> float {
        ComPtr<IDWriteTextLayout> layout;
        if (FAILED(g_dwFactory->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt, 2000.0f, 120.0f, &layout)) || !layout) return 0.0f;
        DWRITE_TEXT_METRICS tm{};
        layout->GetMetrics(&tm);
        return tm.widthIncludingTrailingWhitespace;
    };
    auto fillRR = [&](const D2D1_RECT_F& r, float rad, ID2D1Brush* br) {
        g_rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br);
    };
    auto strokeRR = [&](const D2D1_RECT_F& r, float rad, ID2D1Brush* br, float sw) {
        g_rt->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br, sw);
    };
    auto hline = [&](float x0, float x1, float y, ID2D1Brush* br, float sw = 1.0f) {
        g_rt->DrawLine(D2D1::Point2F(x0, y), D2D1::Point2F(x1, y), br, sw);
    };
    auto vline = [&](float x, float y0, float y1, ID2D1Brush* br, float sw = 1.0f) {
        g_rt->DrawLine(D2D1::Point2F(x, y0), D2D1::Point2F(x, y1), br, sw);
    };
    auto panel = [&](const D2D1_RECT_F& r, float rad) {
        fillRR(D2D1::RectF(r.left - 4, r.top + 7, r.right + 4, r.bottom + 13), rad + 4, bShadowSoft.Get());
        fillRR(D2D1::RectF(r.left + 1, r.top + 8, r.right - 1, r.bottom + 8), rad, bShadow.Get());
        fillRR(r, rad, bShell.Get());
        strokeRR(r, rad, bLine.Get(), 1.0f);
        D2D1_RECT_F ir = {r.left + 2.5f, r.top + 2.5f, r.right - 2.5f, r.bottom - 2.5f};
        fillRR(ir, rad - 2.5f, bCore.Get());
        hline(ir.left + 18, ir.right - 18, ir.top + 1.0f, bHi.Get(), 1.0f);
    };

    auto activePill = [&](const D2D1_RECT_F& r, float rad) {
        D2D1_GRADIENT_STOP gs[3] = {
            {0.0f, col(0xEE0039)}, {0.52f, col(0xB0002C)}, {1.0f, col(0x54091B)}
        };
        ComPtr<ID2D1GradientStopCollection> gsc;
        g_rt->CreateGradientStopCollection(gs, 3, &gsc);
        ComPtr<ID2D1LinearGradientBrush> gb;
        if (SUCCEEDED(g_rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(D2D1::Point2F(r.left, r.top), D2D1::Point2F(r.right, r.bottom)), gsc.Get(), &gb))) {
            fillRR(r, rad, gb.Get());
        } else {
            fillRR(r, rad, bAccent.Get());
        }
    };
    auto mark = [&](float x, float y, float size, ID2D1Brush* br, float sw) {
        // Textured-Infinity mark: two interlocked loops
        g_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + size * 0.36f, y + size * 0.5f), size * 0.28f, size * 0.34f), br, sw);
        g_rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(x + size * 0.64f, y + size * 0.5f), size * 0.28f, size * 0.34f), br, sw);
    };

    const float m = 40.0f;
    bool conn = g_app.connected.load();
    bool streaming = g_app.streaming.load();

    // ---------------------------------------------------------------- header
    mark(m, 41.0f, 18.0f, bOn.Get(), 2.4f);
    drawText(L"LIMITLESS", D2D1::RectF(m + 30, 30, m + 280, 70), g_fmtBrand.Get(), bOn.Get());
    float brandW = measureW(L"LIMITLESS", g_fmtBrand.Get());
    float divX = m + 30 + brandW + 22;
    vline(divX, 40, 66, bOnLine.Get());
    drawText(g_showSettings ? L"HOST CONSOLE  /  SETTINGS" : L"HOST CONSOLE", D2D1::RectF(divX + 16, 40, divX + 320, 66), g_fmtMonoMed.Get(), bOnDim.Get());

    const wchar_t* linkLbl = streaming ? L"LIVE" : (conn ? L"CONNECTED" : L"STANDBY");
    float linkW = measureW(linkLbl, g_fmtMonoRight.Get());
    drawText(linkLbl, D2D1::RectF(w - m - linkW - 6, 40, w - m, 66), g_fmtMonoRight.Get(), streaming ? bOn.Get() : (conn ? bOn.Get() : bOnDim.Get()));
    g_rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(w - m - linkW - 18, 53.0f), 4.5f, 4.5f), streaming ? bPink.Get() : (conn ? bOn.Get() : bOnFaint.Get()));
    hline(m, w - m, 86, bOnLine.Get());

    // ---------------------------------------------------------------- settings / auto lite + keybinds screen
    if (g_showSettings) {
        drawText(L"SETTINGS", D2D1::RectF(m, 96, 320, 112), g_fmtMono.Get(), bOnDim.Get());
        drawText(L"AUTO LITE & KEYBINDS", D2D1::RectF(m, 112, w - 300, 150), g_fmtTitle.Get(), bOn.Get());
        drawText(L"AUTO LITE + GLOBAL KEYBINDS  /  CLICK A SHORTCUT TO RECORD  /  ESC CANCELS  /  F-KEYS CAN BE USED ALONE",
                 D2D1::RectF(m, 152, w - m, 170), g_fmtMono.Get(), bOnDim.Get());
        {
            D2D1_RECT_F lr = uiAutoLiteRowRect(w);
            bool liteOn = g_autoLiteEnabled.load() != 0;
            bool liteLive = g_liteActive.load() != 0;
            bool hotLite = g_hotButton == kBtnAutoLite;
            panel(lr, 20);
            if (liteLive) {
                ComPtr<ID2D1SolidColorBrush> tint = solid(0xEE0039, 0.10f);
                fillRR(lr, 20, tint.Get());
                strokeRR(lr, 20, bAccent.Get(), 1.4f);
            } else if (hotLite) {
                strokeRR(lr, 20, bPink.Get(), 1.4f);
            }
            drawText(L"USB2 AUTO LITE MODE", D2D1::RectF(lr.left + 28, lr.top + 7, lr.right - 330, lr.top + 33), g_fmtVal.Get(), bText.Get());
            std::wstring desc;
            if (!liteOn) {
                desc = L"OFF - ALWAYS USE SELECTED RESOLUTION / FPS";
            } else if (liteLive) {
                desc = L"ON - LITE ACTIVE (" + widenStr(liteReasonText(g_liteReason.load())) + L") -> 1920x1080 @ 60 FPS ONLY";
            } else {
                desc = L"ON - ARMED (AC + dGPU): BATTERY OR NO dGPU -> 1920x1080 @ 60 FPS ONLY";
            }
            drawText(desc, D2D1::RectF(lr.left + 28, lr.top + 36, lr.right - 300, lr.top + 60), g_fmtMono.Get(),
                     liteLive ? bPink.Get() : (liteOn ? bDim.Get() : bFaint.Get()));
        }
        for (int i = 0; i < KB_COUNT; i++) {
            D2D1_RECT_F row = uiKeybindRowRect(w, i);
            bool cap = (g_captureKb == i);
            bool hot = (g_hotButton == kBtnKeybindFirst + i);
            panel(row, 20);
            if (cap) {
                ComPtr<ID2D1SolidColorBrush> tint = solid(0xEE0039, 0.14f);
                fillRR(row, 20, tint.Get());
                strokeRR(row, 20, bAccent.Get(), 1.8f);
            } else if (hot) {
                strokeRR(row, 20, bPink.Get(), 1.4f);
            }
            drawText(widenStr(kKeybindDefs[i].title), D2D1::RectF(row.left + 28, row.top + 7, row.right - 306, row.top + 31), g_fmtVal.Get(), cap ? bOn.Get() : bText.Get());
            drawText(widenStr(kKeybindDefs[i].desc), D2D1::RectF(row.left + 28, row.top + 34, row.right - 306, row.top + 57), g_fmtMono.Get(), bOnDim.Get());
            D2D1_RECT_F pill = D2D1::RectF(row.right - 282, row.top + 13, row.right - 24, row.top + 53);
            std::wstring label = cap ? L"PRESS KEYS..." : widenStr(g_kbDraft[i]);
            if (cap) {
                activePill(pill, 21);
                drawText(label, pill, g_fmtOpt.Get(), bOn.Get());
            } else {
                ComPtr<ID2D1SolidColorBrush> pbr = hot ? solid(0xFDEBF0) : solid(0xFFFFFF);
                fillRR(pill, 21, pbr.Get());
                drawText(label, pill, g_fmtOpt.Get(), bBlack.Get());
            }
        }
        std::wstring msg;
        bool msgOk = g_settingsMsgOk;
        if (g_captureKb >= 0) {
            msg = L"RECORDING " + widenStr(kKeybindDefs[g_captureKb].title) + L"  -  PRESS KEYS (ESC CANCELS)";
            msgOk = true;
        } else if (!g_settingsMsg.empty()) {
            msg = widenStr(g_settingsMsg);
        }
        if (!msg.empty()) {
            drawText(msg, D2D1::RectF(m, 602, w - m, 628), g_fmtMonoMed.Get(), g_captureKb >= 0 ? bPink.Get() : (msgOk ? bText.Get() : bError.Get()));
        }
        for (auto& b : g_buttons) {
            if (b.id == kBtnAutoLite) {
                bool hot = g_hotButton == b.id;
                bool on = g_autoLiteEnabled.load() != 0;
                if (on) {
                    activePill(b.rect, 20);
                    drawText(b.label, b.rect, g_fmtOpt.Get(), bOn.Get());
                } else {
                    if (hot) fillRR(b.rect, 20, bCoreHover.Get());
                    else fillRR(b.rect, 20, bCore.Get());
                    strokeRR(b.rect, 20, hot ? bPink.Get() : bLine.Get(), hot ? 1.4f : 1.0f);
                    drawText(b.label, b.rect, g_fmtOpt.Get(), hot ? bText.Get() : bDim.Get());
                }
                continue;
            }
            if (b.id != kBtnSettingsBack && b.id != kBtnSettingsReset && b.id != kBtnSettingsApply) continue;
            bool hot = g_hotButton == b.id;
            if (b.id == kBtnSettingsApply) {
                fillRR(D2D1::RectF(b.rect.left + 1, b.rect.top + 5, b.rect.right - 1, b.rect.bottom + 5), 24, bShadow.Get());
                ComPtr<ID2D1SolidColorBrush> pillBr = hot ? solid(0xFDEBF0) : solid(0xFFFFFF);
                fillRR(b.rect, 24, pillBr.Get());
                drawText(b.label, b.rect, g_fmtOpt.Get(), bBlack.Get());
            } else {
                if (hot) fillRR(b.rect, 22, bCoreHover.Get());
                else fillRR(b.rect, 22, bCore.Get());
                strokeRR(b.rect, 22, hot ? bPink.Get() : bLine.Get(), hot ? 1.4f : 1.0f);
                drawText(b.label, b.rect, g_fmtOpt.Get(), hot ? bText.Get() : bDim.Get());
            }
        }
        drawText(L"AUTO LITE SETTING + SHORTCUTS ARE SAVED TO HKCU\\Software\\Limitless AND APPLIED IMMEDIATELY.",
                 D2D1::RectF(m, 660, w - m, 684), g_fmtHint.Get(), bFaint.Get());
        HRESULT hrS = g_rt->EndDraw();
        if (hrS == D2DERR_RECREATE_TARGET) g_rt.Reset();
        return;
    }

    // ---------------------------------------------------------------- session block
    drawText(L"SESSION", D2D1::RectF(m, 100, 320, 118), g_fmtMono.Get(), bOnDim.Get());
    std::string status, error;
    {
        std::lock_guard<std::mutex> lk(g_app.statusMu);
        status = g_app.status;
        error = g_app.error;
    }
    const wchar_t* stateTitle = streaming ? L"Live on tablet" : (conn ? L"Connected" : L"Ready");
    drawText(stateTitle, D2D1::RectF(m, 118, w - 300, 160), g_fmtTitle.Get(), bOn.Get());
    drawText(widenStr(status), D2D1::RectF(m, 160, w - 290, 178), g_fmtMono.Get(), bOnDim.Get());
    if (!error.empty()) drawText(widenStr(error), D2D1::RectF(m, 178, w - 290, 196), g_fmtMono.Get(), bPink.Get());

    // primary CTA: reference white capsule with dark ink + crimson trailing circle
    for (auto& b : g_buttons) {
        if (b.id == 1) {
            bool hot = g_hotButton == 1;
            D2D1_RECT_F r = b.rect;
            D2D1_POINT_2F cc = D2D1::Point2F(r.right - 28, (r.top + r.bottom) / 2);
            fillRR(D2D1::RectF(r.left + 1, r.top + 6, r.right - 1, r.bottom + 6), 28, bShadow.Get());
            ComPtr<ID2D1SolidColorBrush> pillBr = hot ? solid(0xFDEBF0) : solid(0xFFFFFF);
            fillRR(r, 28, pillBr.Get());
            ComPtr<ID2D1SolidColorBrush> pillInk = solid(0x1A1417);
            drawText(streaming ? L"STOP STREAM" : L"LAUNCH", D2D1::RectF(r.left + 26, r.top, r.right - 60, r.bottom), g_fmtBtn.Get(), pillInk.Get());
            ComPtr<ID2D1SolidColorBrush> cb = solid(hot ? 0xD90035 : 0xEE0039);
            g_rt->FillEllipse(D2D1::Ellipse(cc, 18, 18), cb.Get());
            if (!streaming) {
                ComPtr<ID2D1SolidColorBrush> ib = solid(0xFFFFFF);
                g_rt->DrawLine(D2D1::Point2F(cc.x - 5, cc.y + 5), D2D1::Point2F(cc.x + 5, cc.y - 5), ib.Get(), 2.0f);
                g_rt->DrawLine(D2D1::Point2F(cc.x - 3, cc.y - 5), D2D1::Point2F(cc.x + 5, cc.y - 5), ib.Get(), 2.0f);
                g_rt->DrawLine(D2D1::Point2F(cc.x + 5, cc.y - 5), D2D1::Point2F(cc.x + 5, cc.y + 3), ib.Get(), 2.0f);
            } else {
                ComPtr<ID2D1SolidColorBrush> ib = solid(0xFFFFFF);
                fillRR(D2D1::RectF(cc.x - 4.5f, cc.y - 4.5f, cc.x + 4.5f, cc.y + 4.5f), 1.4f, ib.Get());
            }
        }
    }

    // settings pill (opens Settings / keybind editor)
    for (auto& b : g_buttons) {
        if (b.id != kBtnSettings) continue;
        bool hot = g_hotButton == b.id;
        if (hot) fillRR(b.rect, 16, bCoreHover.Get());
        else fillRR(b.rect, 16, bCore.Get());
        strokeRR(b.rect, 16, hot ? bPink.Get() : bLine.Get(), hot ? 1.4f : 1.0f);
        drawText(b.label, b.rect, g_fmtOpt.Get(), hot ? bText.Get() : bDim.Get());
    }

    // mode rail: DISPLAY / DECK (Performance tab removed)
    const wchar_t* modeIdx[2] = {L"01", L"02"};
    const wchar_t* modeLbl[2] = {L"DISPLAY", L"DECK"};
    const int modeIds[2] = {20, 22};
    const int modeVals[2] = {0, 2};
    for (int i = 0; i < 2; i++) {
        float x = m + i * 176.0f;
        bool active = conn && g_app.mode.load() == modeVals[i];
        bool hot = conn && g_hotButton == modeIds[i];
        drawText(modeIdx[i], D2D1::RectF(x, 212, x + 30, 240), g_fmtMonoMed.Get(), active ? bPink.Get() : bOnFaint.Get());
        ID2D1Brush* lblBrush = active ? bOn.Get() : (hot ? bOn.Get() : (conn ? bOnDim.Get() : bOnFaint.Get()));
        drawText(modeLbl[i], D2D1::RectF(x + 30, 212, x + 176, 240), g_fmtTab.Get(), lblBrush);
        if (active) {
            float lw = measureW(modeLbl[i], g_fmtTab.Get());
            g_rt->DrawLine(D2D1::Point2F(x + 30, 246), D2D1::Point2F(x + 30 + lw, 246), bOn.Get(), 2.4f);
        }
    }
    hline(m, w - m, 258, bOnLine.Get());

    // ---------------------------------------------------------------- resolution row
    {
        D2D1_RECT_F rr = D2D1::RectF(m, 274, w - m, 334);
        panel(rr, 20);
        drawText(L"RESOLUTION", D2D1::RectF(m + 28, 286, m + 180, 326), g_fmtMonoMed.Get(), bDim.Get());
        float rw = measureW(L"RESOLUTION", g_fmtMonoMed.Get());
        int rm = clampResolutionMode(g_app.resolutionMode.load());
        int rwx = 1920, rhy = 1200;
        resolutionDims(rm, rwx, rhy);
        bool liteNow = g_liteActive.load() != 0;
        std::wstring rdesc;
        if (liteNow) {
            rdesc = L"LITE ACTIVE: 1920x1080 @ 60 FPS ONLY (" + widenStr(liteReasonText(g_liteReason.load())) + L")";
        } else {
            rdesc = rm == 1 ? L"TABLET MAX 2560x1600 (NATIVE 16:10)" : L"BALANCED 1920x1200 (16:10)";
        }
        drawText(rdesc, D2D1::RectF(m + 28 + rw + 18, 286, w - 40 - 26 - 330, 326), g_fmtMono.Get(), liteNow ? bPink.Get() : (rm == 1 ? bAccent.Get() : bFaint.Get()));
        for (auto& b : g_buttons) {
            if (b.id < 100 || b.id > 101) continue;
            bool active = b.style == 2;
            bool hot = g_hotButton == b.id;
            if (active) {
                activePill(b.rect, 18);
            } else if (hot) {
                fillRR(b.rect, 18, bCoreHover.Get());
                strokeRR(b.rect, 18, bLine.Get(), 1.0f);
            }
            drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (hot ? bText.Get() : bDim.Get()));
        }
    }

    // ---------------------------------------------------------------- bitrate preset row
    D2D1_RECT_F br = D2D1::RectF(m, 342, w - m, 402);
    panel(br, 20);
    drawText(L"BITRATE PRESET", D2D1::RectF(m + 28, 354, m + 200, 398), g_fmtMonoMed.Get(), bDim.Get());
    float bpW = measureW(L"BITRATE PRESET", g_fmtMonoMed.Get());
    bool liteUi = g_liteActive.load() != 0;
    drawText(liteUi ? L"CBR / H.264 LITE 10 Mbps" : L"CBR / HEVC ULL", D2D1::RectF(m + 28 + bpW + 18, 354, m + 380, 398), g_fmtMono.Get(), liteUi ? bPink.Get() : bFaint.Get());
    {
        int effBr = g_app.effectiveBitrateMbps.load();
        int preBr = g_app.bitrateMbps.load();
        if (!liteUi && streaming && effBr != preBr) {
            wchar_t ab[32];
            swprintf(ab, 32, L"AUTO %d", effBr);
            drawText(ab, D2D1::RectF(m + 28 + bpW + 120, 354, w - 40 - 26 - 456 - 70, 398), g_fmtMonoRight.Get(), bAccent.Get());
        }
    }
    const int rates[5] = {25, 40, 60, 80, 120};
    const float optX0 = w - 40 - 26 - 456;
    drawText(L"Mbps", D2D1::RectF(optX0 - 62, 354, optX0 - 12, 398), g_fmtMonoRight.Get(), bDim.Get());
    for (auto& b : g_buttons) {
        if (b.id < 40 || b.id > 44) continue;
        bool active = g_app.bitrateMbps.load() == rates[b.id - 40];
        bool hot = g_hotButton == b.id;
        if (active) {
            activePill(b.rect, 20);
        } else if (hot) {
            fillRR(b.rect, 20, bCoreHover.Get());
            strokeRR(b.rect, 20, bLine.Get(), 1.0f);
        }
        drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (hot ? bText.Get() : bDim.Get()));
    }

    // ---------------------------------------------------------------- Adaptive Power Sync row
    D2D1_RECT_F pwr = D2D1::RectF(m, 410, w - m, 470);
    panel(pwr, 20);
    drawText(L"POWER SYNC", D2D1::RectF(m + 28, 422, m + 180, 466), g_fmtMonoMed.Get(), bDim.Get());
    float psW = measureW(L"POWER SYNC", g_fmtMonoMed.Get());
    {
        int sm = g_app.syncMode.load();
        const wchar_t* psDesc = sm == 0 ? L"AC 120 / BATTERY 60" : (sm == 1 ? L"ALWAYS 120 FPS" : L"ALWAYS 60 FPS");
        drawText(psDesc, D2D1::RectF(m + 28 + psW + 18, 422, m + 360, 466), g_fmtMono.Get(), bFaint.Get());
        wchar_t live[64];
        int tf = g_app.targetFps.load();
        bool ac = g_app.acOnline.load();
        if (g_liteActive.load()) {
            swprintf(live, 64, L"LITE %s  %d FPS", widenStr(liteReasonText(g_liteReason.load())).c_str(), tf);
        } else {
            swprintf(live, 64, L"%s  LIVE %d FPS", ac ? L"AC" : L"BATTERY", tf);
        }
        const float optX0P = w - 40 - 26 - 360;
        drawText(live, D2D1::RectF(m + 250, 422, optX0P - 16, 466), g_fmtMonoRight.Get(), (g_liteActive.load() || tf == 60) ? bAccent.Get() : bText.Get());
    }
    for (auto& b : g_buttons) {
        if (b.id < 60 || b.id > 62) continue;
        int activeMode = g_app.syncMode.load();
        bool active = activeMode == (b.id - 60);
        bool hot = g_hotButton == b.id;
        if (active) {
            activePill(b.rect, 20);
        } else if (hot) {
            fillRR(b.rect, 20, bCoreHover.Get());
            strokeRR(b.rect, 20, bLine.Get(), 1.0f);
        }
        drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (hot ? bText.Get() : bDim.Get()));
    }

    // ---------------------------------------------------------------- Display Lock row
    {
        D2D1_RECT_F dl = D2D1::RectF(m, 478, w - m, 538);
        panel(dl, 20);
        drawText(L"DISPLAY LOCK", D2D1::RectF(m + 28, 490, m + 220, 534), g_fmtMonoMed.Get(), bDim.Get());
        float dlW = measureW(L"DISPLAY LOCK", g_fmtMonoMed.Get());
        bool dlActive = displayLockActive();
        int dlKind = displayLockKind();
        std::wstring keyW = widenStr(keybindLabel(KB_DISPLAY_LOCK));
        std::wstring desc;
        if (!g_kbOk[KB_DISPLAY_LOCK].load()) desc = L"HOTKEY UNAVAILABLE";
        else if (!dlActive) {
            desc = keyW + L" TOGGLE | " + widenStr(keybindLabel(KB_LOCK_LAPTOP)) + L" LAPTOP | " +
                   widenStr(keybindLabel(KB_LOCK_TABLET)) + L" TABLET | " +
                   widenStr(keybindLabel(KB_LOCK_CURSOR)) + L" CURSOR";
        } else {
            std::wstring target = dlKind == 1 ? L"LAPTOP" : (dlKind == 2 ? L"TABLET" : L"DISPLAY");
            desc = L"LOCKED: " + target + L" - " + keyW + L" TO UNLOCK";
        }
        drawText(desc, D2D1::RectF(m + 28 + dlW + 18, 490, w - 40 - 26 - 264, 534), g_fmtMono.Get(), dlActive ? bAccent.Get() : bFaint.Get());
        for (auto& b : g_buttons) {
            if (b.id < 80 || b.id > 81) continue;
            bool active = b.style == 2;
            bool hot = g_hotButton == b.id;
            if (active) {
                activePill(b.rect, 20);
            } else if (hot) {
                fillRR(b.rect, 20, bCoreHover.Get());
                strokeRR(b.rect, 20, bLine.Get(), 1.0f);
            }
            drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (b.enabled ? (hot ? bText.Get() : bDim.Get()) : bFaint.Get()));
        }
    }

    // ---------------------------------------------------------------- Camera override row
    {
        D2D1_RECT_F cr = D2D1::RectF(m, 546, w - m, 606);
        panel(cr, 20);
        drawText(L"CAMERA OVERRIDE", D2D1::RectF(m + 28, 558, m + 240, 602), g_fmtMonoMed.Get(), bDim.Get());
        float cw = measureW(L"CAMERA OVERRIDE", g_fmtMonoMed.Get());
        bool camActive = g_camActive.load();
        bool camBusy = g_camBusy.load();
        std::wstring cdesc = camBusy ? L"STARTING / STOPPING..." :
            (camActive ? L"ON - TABLET FRONT CAMERA (LAPTOP CAM DISABLED)" : L"OFF - LAPTOP WEBCAM ACTIVE");
        drawText(cdesc, D2D1::RectF(m + 28 + cw + 18, 558, w - 40 - 26 - 174, 602), g_fmtMono.Get(),
                 camActive ? bAccent.Get() : (camBusy ? bDim.Get() : bFaint.Get()));
        for (auto& b : g_buttons) {
            if (b.id != 82) continue;
            bool active = b.style == 2;
            bool hot = g_hotButton == b.id;
            if (active) activePill(b.rect, 20);
            else if (hot) { fillRR(b.rect, 20, bCoreHover.Get()); strokeRR(b.rect, 20, bLine.Get(), 1.0f); }
            drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (b.enabled ? (hot ? bText.Get() : bDim.Get()) : bFaint.Get()));
        }
    }

    // ---------------------------------------------------------------- footer hint
    drawText(L"ISLAND / CONTROL DECK -> WHITELISTED CONTROL RPC",
             D2D1::RectF(m, 660, w - 290, 684), g_fmtHint.Get(), bFaint.Get());
    drawText(L"EXPAND BEYOND THE LIMITS.", D2D1::RectF(w - 280, 660, w - m, 684), g_fmtHintR.Get(), bFaint.Get());

    HRESULT hr = g_rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        g_rt.Reset();
    }
}

static int uiHitButton(float x, float y) {
    for (auto& b : g_buttons) {
        if (!b.enabled) continue;
        if (x >= b.rect.left && x <= b.rect.right && y >= b.rect.top && y <= b.rect.bottom) return b.id;
    }
    return -1;
}

// ============================================================================ system tray / window lifecycle
static bool addTrayIcon(HWND hwnd) {
    if (!hwnd) return false;
    if (g_trayAdded) return true;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
    wcscpy_s(nid.szTip, L"Limitless - Expand beyond the limits");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        g_nid = nid;
        g_trayAdded = true;
        llog("tray: icon added");
        return true;
    }
    llog("tray: failed to add icon err=" + std::to_string(GetLastError()));
    return false;
}

static void removeTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
        llog("tray: icon removed");
    }
}

static void showMainWindow(HWND hwnd) {
    if (!hwnd) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    else ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    g_minimizedToTray = false;
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void hideToTray(HWND hwnd) {
    if (!hwnd) return;
    ShowWindow(hwnd, SW_HIDE);
    g_minimizedToTray = true;
    llog("window: closed to system tray");
}

static bool startupRegistryEnabled() {
    wchar_t buf[1024] = {};
    DWORD sz = sizeof(buf), type = 0;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless",
                        RRF_RT_REG_SZ, &type, buf, &sz) == ERROR_SUCCESS;
}

static bool setStartupRegistry(bool enable, std::string& err) {
    if (!enable) {
        LONG rc = RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless");
        if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
            err = "failed to remove startup entry (err=" + std::to_string(rc) + ")";
            return false;
        }
        llog("startup: disabled");
        return true;
    }
    wchar_t exe[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]) - 1));
    if (n == 0) { err = "could not resolve executable path"; return false; }
    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\"";
    LONG rc = RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless",
                              REG_SZ, cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    if (rc != ERROR_SUCCESS) {
        err = "failed to write startup entry (err=" + std::to_string(rc) + ")";
        return false;
    }
    llog("startup: enabled -> " + wideToUtf8Small(cmd.c_str()));
    return true;
}

static void trayPrimaryAction() {
    if (g_app.launchBusy.load()) return;
    if (g_app.streaming.load()) {
        g_autoLaunchDesired.store(false);
        g_lastLaunchFailed.store(false);
        disconnectAll();
        setStatus("Stopped. Press Launch to reconnect.");
    } else {
        g_autoLaunchDesired.store(true);
        g_lastLaunchFailed.store(false);
        beginLaunchAsync();
    }
}

static void traySwitchMode(HWND hwnd, int mode) {
    if (!g_app.connected.load()) return;
    uint8_t payload[4] = {(uint8_t)mode, 0, 0, 0};
    sendCtrl(2, payload, 4);
    int old = g_app.mode.exchange(mode);
    if (old != mode) {
        if (mode == 2) setStatus("Tablet in Control Deck mode (native UI)");
        g_wantStreaming.store(mode == 0);
        PostMessageW(hwnd, WM_APP + 12, 0, 0);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

enum TrayCommand {
    kTrayOpen = 1,
    kTrayPrimary = 2,
    kTrayDisplay = 3,
    kTrayDeck = 4,
    kTraySettings = 5,
    kTrayStartup = 6,
    kTrayExit = 7
};

static void handleTrayCommand(HWND hwnd, int cmd) {
    switch (cmd) {
        case kTrayOpen:
            showMainWindow(hwnd);
            break;
        case kTrayPrimary:
            trayPrimaryAction();
            break;
        case kTrayDisplay:
            traySwitchMode(hwnd, 0);
            break;
        case kTrayDeck:
            traySwitchMode(hwnd, 2);
            break;
        case kTraySettings:
            showMainWindow(hwnd);
            openSettingsScreen(hwnd);
            break;
        case kTrayStartup: {
            bool enable = !startupRegistryEnabled();
            std::string err;
            bool ok = setStartupRegistry(enable, err);
            if (ok) setStatus(enable ? "Start on startup: enabled" : "Start on startup: disabled");
            else setStatus("Start on startup failed", err);
            if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
            break;
        }
        case kTrayExit:
            g_exiting = true;
            if (hwnd) DestroyWindow(hwnd);
            break;
    }
}

static void showTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    bool conn = g_app.connected.load();
    bool streaming = g_app.streaming.load();
    int mode = g_app.mode.load();
    AppendMenuW(menu, MF_STRING, kTrayOpen, L"Open Limitless");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayPrimary, streaming ? L"Stop Stream" : L"Launch");
    UINT modeBase = MF_STRING | (conn ? 0 : MF_GRAYED);
    AppendMenuW(menu, modeBase | ((conn && mode == 0) ? MF_CHECKED : 0), kTrayDisplay, L"Display");
    AppendMenuW(menu, modeBase | ((conn && mode == 2) ? MF_CHECKED : 0), kTrayDeck, L"Deck");
    AppendMenuW(menu, MF_STRING, kTraySettings, L"Settings...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (startupRegistryEnabled() ? MF_CHECKED : 0), kTrayStartup, L"Start on startup");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"Exit");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT picked = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (picked) handleTrayCommand(hwnd, (int)picked);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_showSettings && g_captureKb >= 0 && (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN)) {
        UINT vk = (UINT)wp;
        if (vk == VK_ESCAPE) {
            g_captureKb = -1;
            g_settingsMsg = "RECORDING CANCELLED";
            g_settingsMsgOk = true;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (isModifierVk(vk)) return 0; // wait for the non-modifier key
        UINT mods = 0;
        if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
        if (GetAsyncKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
        if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
        if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;
        std::string norm;
        if (!formatHotkeySpec(mods, vk, norm)) {
            g_settingsMsg = "UNSUPPORTED KEY - TRY ANOTHER COMBINATION OR ESC";
            g_settingsMsgOk = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        UINT pm = 0, pvk = 0;
        std::string pnorm;
        if (!parseHotkeySpec(norm, pm, pvk, pnorm)) {
            g_settingsMsg = "NEEDS CTRL / ALT / SHIFT / WIN (OR AN F-KEY ALONE)";
            g_settingsMsgOk = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        for (int j = 0; j < KB_COUNT; j++) {
            if (j == g_captureKb || isChordSpec(g_kbDraft[j])) continue;
            UINT jm = 0, jv = 0;
            std::string jn;
            if (parseHotkeySpec(g_kbDraft[j], jm, jv, jn) && jm == pm && jv == pvk) {
                g_settingsMsg = "DUPLICATE SHORTCUT: " + pnorm + " (ALREADY USED BY " + std::string(kKeybindDefs[j].title) + ")";
                g_settingsMsgOk = false;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
        }
        g_kbDraft[g_captureKb] = pnorm;
        g_captureKb = -1;
        g_settingsMsg = "CAPTURED " + pnorm + "  -  PRESS SAVE & APPLY";
        g_settingsMsgOk = true;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    if (g_showSettings && g_captureKb >= 0 && (msg == WM_CHAR || msg == WM_SYSCHAR || msg == WM_DEADCHAR)) return 0;
    if (g_showSettings && msg == WM_SYSCHAR) return 0; // no system-menu beep after capturing an Alt+key shortcut
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        // Explorer restarted: re-create the tray icon.
        g_trayAdded = false;
        addTrayIcon(hwnd);
        return 0;
    }
    switch (msg) {
        case WM_CLOSE:
            if (g_exiting) {
                DestroyWindow(hwnd);
                return 0;
            }
            hideToTray(hwnd);
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                g_exiting = true;
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_TRAYICON:
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
                showMainWindow(hwnd);
            } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                showTrayMenu(hwnd);
            }
            return 0;
        case WM_KILLFOCUS:
            if (g_captureKb >= 0) {
                g_captureKb = -1;
                g_settingsMsg = "RECORDING CANCELLED";
                g_settingsMsgOk = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SIZE: {
            if (g_rt && wp != SIZE_MINIMIZED) {
                g_rt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            if (!g_rt) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
                g_d2dFactory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f), D2D1::HwndRenderTargetProperties(hwnd, size), &g_rt);
            }
            uiRender();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int hot = uiHitButton((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp));
            if (hot != g_hotButton) {
                g_hotButton = hot;
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_hotButton != -1) {
                g_hotButton = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursor(nullptr, g_hotButton >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_HOTKEY:
            if (wp == kDisplayLockHotkeyId) {
                handleDisplayLockHotkey();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wp == kDisplayLockLaptopHotkeyId) {
                handleDisplayLockLaptopHotkey();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wp == kDisplayLockTabletHotkeyId) {
                handleDisplayLockTabletHotkey();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (wp == kDisplayLockChordHotkeyId) {
                handleDisplayLockChordHotkey();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_DISPLAYCHANGE:
            displayLockHandleDisplayChange();
            if (!g_inDisplayTransition) {
                bool oldGpu = g_dgpuActive.load();
                detectVddDisplay();
                probeCaptureGpuState("display change");
                if (oldGpu != g_dgpuActive.load()) applyPowerSync("display change", false);
                if (g_immersive.load()) immersiveEnforce("display change");
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            for (auto& b : g_buttons) {
                if (b.enabled && x >= b.rect.left && x <= b.rect.right && y >= b.rect.top && y <= b.rect.bottom) {
                    int id = b.id;
                    if (id == kBtnSettings) {
                        openSettingsScreen(hwnd);
                    } else if (id == kBtnSettingsBack) {
                        g_showSettings = false;
                        g_captureKb = -1;
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                        g_hotButton = -1;
                    } else if (id == kBtnSettingsReset) {
                        for (int i = 0; i < KB_COUNT; i++) g_kbDraft[i] = kKeybindDefs[i].def;
                        g_captureKb = -1;
                        g_settingsMsg = "DEFAULTS LOADED - PRESS SAVE & APPLY";
                        g_settingsMsgOk = true;
                    } else if (id == kBtnSettingsApply) {
                        std::string err;
                        g_captureKb = -1;
                        if (commitKeybindDrafts(hwnd, err)) {
                            g_settingsMsg = "SAVED AND APPLIED";
                            g_settingsMsgOk = true;
                        } else {
                            g_settingsMsg = err;
                            g_settingsMsgOk = false;
                        }
                    } else if (id == kBtnAutoLite) {
                        bool next = !(g_autoLiteEnabled.load() != 0);
                        g_autoLiteEnabled.store(next ? 1 : 0);
                        saveAutoLiteMode(next ? 1 : 0);
                        g_captureKb = -1;
                        if (next) probeCaptureGpuState("auto lite setting");
                        applyPowerSync("auto lite setting", false);
                        g_settingsMsg = next ? "AUTO LITE MODE ENABLED - SAVED AND APPLIED" : "AUTO LITE MODE DISABLED - SAVED AND APPLIED";
                        g_settingsMsgOk = true;
                    } else if (id >= kBtnKeybindFirst && id < kBtnKeybindFirst + KB_COUNT) {
                        g_captureKb = id - kBtnKeybindFirst;
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                        SetFocus(hwnd);
                    } else if (id == 1) {
                        static ULONGLONG lastPrimaryClick = 0;
                        ULONGLONG nowTick = GetTickCount64();
                        if (nowTick - lastPrimaryClick >= 600) {
                            if (g_app.launchBusy.load()) {
                                // launch in progress: ignore extra clicks
                            } else if (g_app.streaming.load()) {
                                g_autoLaunchDesired.store(false);
                                g_lastLaunchFailed.store(false);
                                disconnectAll();
                                setStatus("Stopped. Press Launch to reconnect.");
                            } else {
                                g_autoLaunchDesired.store(true);
                                g_lastLaunchFailed.store(false);
                                beginLaunchAsync();
                            }
                            lastPrimaryClick = GetTickCount64();
                        }
                    } else if (id == 20 || id == 22) {
                        int mode = (id == 22) ? 2 : 0;
                        if (g_app.connected.load()) {
                            uint8_t payload[4] = {(uint8_t)mode, 0, 0, 0};
                            sendCtrl(2, payload, 4);
                            int old = g_app.mode.exchange(mode);
                            if (old != mode) {
                                if (mode == 2) setStatus("Tablet in Control Deck mode (native UI)");
                                g_wantStreaming.store(mode == 0);
                                PostMessageW(hwnd, WM_APP + 12, 0, 0);
                            }
                        }
                    } else if (id >= 40 && id <= 44) {
                        const int rates[5] = {25, 40, 60, 80, 120};
                        g_app.bitrateMbps.store(rates[id - 40]);
                        g_app.presetNonce.fetch_add(1);
                    } else if (id >= 60 && id <= 62) {
                        int sm = id - 60;
                        g_app.syncMode.store(sm);
                        saveSyncMode(sm);
                        applyPowerSync("manual mode " + std::to_string(sm), false);
                    } else if (id == 80 || id == 81) {
                        if (!displayLockActive()) {
                            DisplayTarget t;
                            std::string err;
                            bool resolved = (id == 80) ? resolveLaptopDisplay(t) : resolveTabletDisplay(t);
                            bool locked = resolved && applyDisplayLock(t, id == 81, "host UI", err);
                            if (!locked) llog("display lock: host UI lock failed " + (resolved ? err : std::string("display not found")));
                        }
                    } else if (id == 82) {
                        if (!g_camBusy.exchange(true)) {
                            setStatus("Camera override: switching tablet camera...");
                            InvalidateRect(hwnd, nullptr, FALSE);
                            std::thread([]() {
                                std::string msg;
                                bool ok = toggleCameraOverride(msg);
                                llog("camera override UI: ok=" + std::to_string(ok ? 1 : 0) + " " + msg);
                                if (ok) setStatus(msg);
                                else setStatus("Camera override failed", msg);
                                g_camBusy.store(false);
                                if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
                            }).detach();
                        }
                    } else if (id == 100 || id == 101) {
                        int rm = clampResolutionMode(id - 100);
                        if (g_app.resolutionMode.load() != rm) {
                            g_app.resolutionMode.store(rm);
                            saveResolutionMode(rm);
                            int rw = 1920, rh = 1200;
                            resolutionDims(rm, rw, rh);
                            llog("display resolution: selected " + std::to_string(rw) + "x" + std::to_string(rh) +
                                 (rm == 1 ? " (tablet max 2560x1600)" : " (balanced)"));
                            applyDisplayTransition(g_tabletPortrait.load(), "resolution select");
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                }
            }
            return 0;
        }
        case WM_APP + 20: { // startup auto-launch (normal double-click behavior; --no-autolaunch disables)
            g_autoLaunchDesired.store(true);
            if (!g_app.connected.load() && !g_app.launchBusy.load()) beginLaunchAsync();
            return 0;
        }
        case WM_APP + 21: { // system resume: recover an active session automatically
            if (g_app.suspendWasActive.exchange(false)) {
                llog("system resume: reconnecting previous active session");
                detectVddDisplay();
                probeCaptureGpuState("resume");
                applyPowerSync("resume", true);
                if (g_immersive.load()) immersiveEnforce("resume");
                if (!g_app.connected.load() && !g_app.launchBusy.load()) {
                    g_autoLaunchDesired.store(true);
                    g_lastLaunchFailed.store(false);
                    beginLaunchAsync();
                }
            }
            return 0;
        }
        case WM_POWERBROADCAST: {
            if (wp == PBT_APMSUSPEND) {
                g_app.suspendWasActive.store(g_app.connected.load() || g_app.streaming.load());
                return TRUE;
            }
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                if (g_app.suspendWasActive.load()) PostMessageW(hwnd, WM_APP + 21, 0, 0);
                return TRUE;
            }
            if (wp == PBT_POWERSETTINGCHANGE && lp) {
                POWERBROADCAST_SETTING* pbs = (POWERBROADCAST_SETTING*)lp;
                if (memcmp(&pbs->PowerSetting, &kGuidAcdcPowerSource, sizeof(GUID)) == 0) {
                    bool ac = queryAcOnline();
                    bool changed = (ac != g_app.acOnline.load());
                    g_app.acOnline.store(ac);
                    probeCaptureGpuState("power event");
                    applyPowerSync(changed ? (ac ? "AC online" : "AC lost") : "power event", false);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return TRUE;
        }
        case WM_APP + 14:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 10: // island state changed
            updateIslandHookOnUi();
            return 0;
        case WM_APP + 11: // control disconnected unexpectedly (tablet app gone / link lost)
            stopCameraOverride("control lost");
            stopAudioToTablet("control lost");
            immersiveReset("control lost");
            if (g_app.connected.exchange(false)) {
                if (g_app.streaming.load() || g_streamThread.joinable()) {
                    g_app.stopWorker.store(true);
                    { SOCKET s = g_videoSock.load(); if (s != INVALID_SOCKET) shutdown(s, SD_BOTH); }
                    if (g_streamThread.joinable()) g_streamThread.join();
                    { SOCKET s = g_videoSock.exchange(INVALID_SOCKET); if (s != INVALID_SOCKET) closesocket(s); }
                    g_app.streaming.store(false);
                    resetStreamStats();
                }
                releaseInjectedTouch();
                g_wantStreaming.store(false);
                g_app.islandExpanded.store(false);
                for (int i = 0; i < 4; i++) g_app.islandRect[i].store(0);
                updateIslandHookOnUi();
                g_lastLaunchFailed.store(true);
                g_lastAutoLaunchAttemptMs.store(GetTickCount64());
                setStatus(g_autoLaunchDesired.load() ? "Tablet disconnected - reconnecting..." : "Disconnected from tablet app. Press Launch to reconnect.");
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 12: // streaming state changed / mode reconciliation requested
            if (!g_app.launchBusy.load() && g_orientDirty.load()) {
                if (g_orientDirty.exchange(false)) applyTabletOrientation(g_tabletPortrait.load());
            }
            reconcileStream();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 23: // tablet orientation changed (control thread)
            if (!g_app.launchBusy.load() && g_orientDirty.exchange(false)) {
                applyTabletOrientation(g_tabletPortrait.load());
            }
            return 0;
        case WM_APP + 13: // device requested streaming resume (mode 0) / stream_start RPC
            if (g_app.connected.load() && g_app.mode.load() == 0) {
                g_wantStreaming.store(true);
                PostMessageW(hwnd, WM_APP + 12, 0, 0);
            }
            return 0;
        case WM_TIMER: {
            static bool once = false;
            if (wp == 1) {
                if (g_ctrlSock.load() != INVALID_SOCKET && g_app.connected.load()) {
                    uint8_t ping[8];
                    putU64(ping, nowUs());
                    sendCtrl(1, ping, 8);
                }
                if (g_camActive.load() && g_camReaderExit.load() && !g_camStop.load() && !g_camBusy.exchange(true)) {
                    std::thread([]() {
                        stopCameraOverride("tablet camera stream ended");
                        g_camBusy.store(false);
                        setStatus("Camera override stopped: tablet camera stream ended");
                        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
                    }).detach();
                }
                // Auto-connect supervisor: retry every ~4 s until connected (tablet plugged in later,
                // USB debugging prompt accepted, tablet app killed, etc.) unless the user stopped stream.
                if (g_autoLaunchDesired.load() && !g_app.connected.load() && !g_app.launchBusy.load()) {
                    ULONGLONG nowTick = GetTickCount64();
                    ULONGLONG last = g_lastAutoLaunchAttemptMs.load();
                    if (last == 0 || nowTick - last >= 4000) {
                        g_lastAutoLaunchAttemptMs.store(nowTick);
                        beginLaunchAsync();
                    }
                }
                // GPU state probe every ~5 s (10 x 500 ms ticks) only while Auto Lite is enabled;
                // detects the dGPU being disabled/enabled or the VDD moving off the discrete adapter.
                static int gpuPollTick = 0;
                if (((++gpuPollTick) % 10) == 0 && g_autoLiteEnabled.load()) {
                    bool oldGpu2 = g_dgpuActive.load();
                    probeCaptureGpuState("poll");
                    if (oldGpu2 != g_dgpuActive.load()) applyPowerSync("gpu state changed", false);
                }
                // Repaint the Direct2D console at 1 Hz (stream stats/telemetry update at 1 Hz) and only
                // while visible (hidden-to-tray console does no paint work).
                static int uiPaintTick = 0;
                if (((++uiPaintTick) & 1) == 0 && IsWindowVisible(hwnd)) InvalidateRect(hwnd, nullptr, FALSE);
                // Immersive safety net (1 Hz while active): re-hide taskbar / re-apply full work area
                // if Explorer or a display change reset them.
                static int immEnforceTick = 0;
                if (((++immEnforceTick) & 1) == 0 && g_immersive.load()) immersiveEnforce("timer");
            }
            (void)once;
            return 0;
        }
        case WM_DESTROY:
            removeTrayIcon();
            g_app.running.store(false);
            demoteTabletPromotedZ();
            disconnectAll();
            if (g_acNotify) { UnregisterPowerSettingNotification(g_acNotify); g_acNotify = nullptr; }
            unregisterKeybindIds(hwnd);
            releaseDisplayLock("host exit");
            KillTimer(hwnd, 1);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    setCurrentThreadName(L"UI");
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleInst = CreateMutexW(nullptr, TRUE, L"Local\\LimitlessHostSingleInstance");
    if (singleInst && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"LimitlessWindow", nullptr);
        if (existing) showMainWindow(existing);
        CloseHandle(singleInst);
        return 0;
    }
    prepareRuntimePayload();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION);
    restoreStaleAudioMuteOnStartup();
    loadAudioFxSettings();
    restoreStaleCameraOverrideOnStartup();
    restoreStaleImmersiveOnStartup();
    timeBeginPeriod(1);
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    findAdb();

    loadUiFonts();
    g_app.syncMode.store(loadSyncMode());
    g_app.resolutionMode.store(loadResolutionMode());
    g_app.acOnline.store(queryAcOnline());
    g_autoLiteEnabled.store(loadAutoLiteMode());
    g_liteTestMask = 0;
    {
        wchar_t lb[32] = {};
        if (GetEnvironmentVariableW(L"LIMITLESS_FORCE_LITE", lb, 31) > 0) {
            if (wcscmp(lb, L"1") == 0 || wcscmp(lb, L"battery") == 0) g_liteTestMask = 1;
            else if (wcscmp(lb, L"2") == 0 || wcscmp(lb, L"dgpu") == 0 || wcscmp(lb, L"no-dgpu") == 0) g_liteTestMask = 2;
            else if (wcscmp(lb, L"3") == 0 || wcscmp(lb, L"both") == 0) g_liteTestMask = 3;
        }
        wchar_t sb[16] = {};
        if (GetEnvironmentVariableW(L"LIMITLESS_LITE_SOFTWARE", sb, 15) > 0 && sb[0] == L'1') g_liteForceSoftware.store(true);
    }
    {
        int sm = g_app.syncMode.load();
        bool ac = g_app.acOnline.load();
        g_app.targetFps.store(sm == 1 ? 120 : (sm == 2 ? 60 : (ac ? 120 : 60)));
    }
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&g_d2dFactory));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)g_dwFactory.GetAddressOf());
    createTextFormats();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"LimitlessWindow";
    wc.hbrBackground = CreateSolidBrush(RGB(9, 7, 8));
    RegisterClassExW(&wc);
    RECT wr = {0, 0, 940, 700};
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_hwnd = CreateWindowExW(0, L"LimitlessWindow", L"Limitless", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, nullptr, nullptr, inst, nullptr);
    {
        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(g_hwnd, 20, &darkMode, sizeof(darkMode));
        COLORREF captionCol = RGB(13, 10, 12);
        COLORREF textCol = RGB(243, 237, 239);
        COLORREF borderCol = RGB(59, 43, 50);
        DwmSetWindowAttribute(g_hwnd, 35, &captionCol, sizeof(captionCol));
        DwmSetWindowAttribute(g_hwnd, 36, &textCol, sizeof(textCol));
        DwmSetWindowAttribute(g_hwnd, 34, &borderCol, sizeof(borderCol));
    }
    g_acNotify = RegisterPowerSettingNotification(g_hwnd, &kGuidAcdcPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE);
    detectVddDisplay();
    probeCaptureGpuState("startup");
    {
        int reason = 0;
        bool wantLite = liteModeWanted(&reason);
        g_liteReason.store(reason);
        g_liteActive.store(wantLite ? 1 : 0);
        if (wantLite) {
            g_app.targetFps.store(kLiteFps);
            llog("lite mode: ON (" + liteReasonText(reason) + ")" + (g_liteTestMask ? " [TEST OVERRIDE]" : "") +
                 " -> 1920x1080@60 only, H.264 10 Mbps over USB2");
        } else if (g_autoLiteEnabled.load()) {
            llog("lite mode: ARMED (AC + dGPU) autoLite=ON");
        } else {
            llog("lite mode: OFF (autoLite=OFF)");
        }
    }
    applyDisplayTransition(g_tabletPortrait.load(), "startup");
    applyPowerSync("startup", true);
    registerStartupKeybinds(g_hwnd);
    addTrayIcon(g_hwnd);
    ShowWindow(g_hwnd, show);
    UpdateWindow(g_hwnd);
    SetTimer(g_hwnd, 1, 500, nullptr);
    // Normal launch does all the work automatically (verify tablet, install/update bundled APK,
    // forward ports, launch tablet app, connect, stream). --no-autolaunch is kept for debugging.
    if (!wcsstr(GetCommandLineW(), L"--no-autolaunch")) {
        g_autoLaunchDesired.store(true);
        PostMessageW(g_hwnd, WM_APP + 20, 0, 0);
    } else {
        llog("auto-launch disabled by --no-autolaunch");
    }

    g_touchWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_creditWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread([]() { cursorSenderThread(); }).detach();
    std::thread([]() { touchThread(); }).detach();

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    g_app.running.store(false);
    demoteTabletPromotedZ();
    immersiveReset("app exit");
    releaseDisplayLock("app exit");
    unregisterKeybindIds(g_hwnd);
    timeEndPeriod(1);
    MFShutdown();
    WSACleanup();
    if (singleInst) CloseHandle(singleInst);
    return 0;
}
