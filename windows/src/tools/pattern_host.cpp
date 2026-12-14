// Limitless â€” Phase 1 host tool: NVENC test-pattern streamer over the Limitless wire protocol.
// Sends continuously-changing 120 fps content (frame counter + moving bar/band + noise patch)
// to the tablet over adb forward tunnel and reports device-side stats received on the control channel.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>

#include <ffnvcodec/nvEncodeAPI.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")

// ---------------------------------------------------------------- options
struct Options {
    int width = 1920;
    int height = 1200;
    int fps = 120;
    double bitrateMbps = 60.0;
    double seconds = 15.0;
    int codec = 1;              // 1 = HEVC, 2 = H.264
    std::string preset = "p2";
    int intraRefresh = 0;
    int refreshPeriod = 120;
    int refreshCnt = 60;
    int keyint = 240;
    uint32_t token = 0;
    int portVideo = 44001;
    int portControl = 44002;
    std::string out;
    std::string label;
    int noise = 1;
    int noiseSize = 200;
};

// ---------------------------------------------------------------- helpers
static std::chrono::steady_clock::time_point g_start;
static uint64_t nowUs() {
    using namespace std::chrono;
    return (uint64_t)duration_cast<microseconds>(steady_clock::now() - g_start).count();
}

static bool sendAll(SOCKET s, const void* data, size_t len) {
    const char* p = (const char*)data;
    while (len > 0) {
        int n = send(s, p, (int)(len > 1 << 20 ? 1 << 20 : len), 0);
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

static SOCKET connectChannel(int port, uint8_t channel, uint32_t token) {
    for (int attempt = 0; attempt < 40; attempt++) {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return INVALID_SOCKET;
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((u_short)port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (connect(s, (sockaddr*)&a, sizeof(a)) == 0) {
            int one = 1;
            setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof(one));
            uint8_t hs[28] = {};
            putU32(hs + 0, 0x4C544D4Cu); // "LMTL"
            putU16(hs + 4, 1);
            hs[6] = channel;
            hs[7] = 0;
            putU32(hs + 8, token);
            memcpy(hs + 12, "0.1.0", 5);
            if (!sendAll(s, hs, 28)) { closesocket(s); return INVALID_SOCKET; }
            uint8_t ack[12] = {};
            if (!recvAll(s, ack, 12)) { closesocket(s); return INVALID_SOCKET; }
            uint32_t magic = getU32(ack);
            if (magic != 0x414B544Cu || ack[6] != 0) {
                fprintf(stderr, "handshake failed on port %d (magic=0x%08X status=%u)\n", port, magic, ack[6]);
                closesocket(s);
                return INVALID_SOCKET;
            }
            return s;
        }
        closesocket(s);
        Sleep(100);
    }
    fprintf(stderr, "connect failed on port %d\n", port);
    return INVALID_SOCKET;
}

// ---------------------------------------------------------------- device stats
struct DeviceStats {
    std::atomic<uint32_t> decoded{0}, presented{0}, dropped{0}, lastSeq{0}, queueDepth{0};
    std::atomic<uint32_t> decodeAvgUs{0}, e2eAvgUs{0}, presentedFpsX100{0};
    std::atomic<uint64_t> deviceTimeUs{0};
    std::atomic<uint32_t> idrRequests{0};
    std::atomic<int64_t> clockOffsetUs{0};
    std::atomic<bool> valid{false};
    std::atomic<bool> stop{false};
    SOCKET ctrl = INVALID_SOCKET;
};
static DeviceStats g_dev;

static void controlReaderThread() {
    std::vector<uint8_t> payload;
    uint8_t hdr[8];
    while (!g_dev.stop.load()) {
        if (!recvAll(g_dev.ctrl, hdr, 8)) break;
        uint16_t type = getU16(hdr), flags = getU16(hdr + 2);
        uint32_t len = getU32(hdr + 4);
        (void)flags;
        if (len > 4 * 1024 * 1024) break;
        payload.resize(len);
        if (len && !recvAll(g_dev.ctrl, payload.data(), len)) break;
        if (type == 101 && len >= 24) {
            uint64_t t0 = getU64(payload.data());
            uint64_t t1 = getU64(payload.data() + 8);
            uint64_t t2 = getU64(payload.data() + 16);
            uint64_t t3 = nowUs();
            int64_t off = (int64_t)((t0 + t3) - (t1 + t2)) / 2;
            g_dev.clockOffsetUs.store(off);
        } else if (type == 103 && len >= 40) {
            g_dev.decoded.store(getU32(payload.data() + 0));
            g_dev.presented.store(getU32(payload.data() + 4));
            g_dev.dropped.store(getU32(payload.data() + 8));
            g_dev.lastSeq.store(getU32(payload.data() + 12));
            g_dev.queueDepth.store(getU32(payload.data() + 16));
            g_dev.decodeAvgUs.store(getU32(payload.data() + 20));
            g_dev.e2eAvgUs.store(getU32(payload.data() + 24));
            g_dev.presentedFpsX100.store(getU32(payload.data() + 28));
            g_dev.deviceTimeUs.store(getU64(payload.data() + 32));
            g_dev.valid.store(true);
        } else if (type == 104) {
            g_dev.idrRequests.fetch_add(1);
        }
    }
}

static bool sendControlPing() {
    uint8_t msg[16];
    putU16(msg, 1);
    putU16(msg + 2, 0);
    putU32(msg + 4, 8);
    putU64(msg + 8, nowUs());
    return sendAll(g_dev.ctrl, msg, 16);
}

// ---------------------------------------------------------------- CUDA dynamic API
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
        if (!mod) { fprintf(stderr, "nvcuda.dll not found\n"); return false; }
        cuInit = (decltype(cuInit))GetProcAddress(mod, "cuInit");
        cuDeviceGet = (decltype(cuDeviceGet))GetProcAddress(mod, "cuDeviceGet");
        cuCtxCreate = (decltype(cuCtxCreate))GetProcAddress(mod, "cuCtxCreate_v2");
        cuMemAlloc = (decltype(cuMemAlloc))GetProcAddress(mod, "cuMemAlloc_v2");
        cuMemFree = (decltype(cuMemFree))GetProcAddress(mod, "cuMemFree_v2");
        cuMemcpyHtoD = (decltype(cuMemcpyHtoD))GetProcAddress(mod, "cuMemcpyHtoD_v2");
        cuCtxDestroy = (decltype(cuCtxDestroy))GetProcAddress(mod, "cuCtxDestroy_v2");
        if (!cuInit || !cuDeviceGet || !cuCtxCreate || !cuMemAlloc || !cuMemFree || !cuMemcpyHtoD || !cuCtxDestroy) {
            fprintf(stderr, "nvcuda.dll exports missing\n");
            return false;
        }
        return true;
    }
};

// ---------------------------------------------------------------- NVENC diagnostics
static int g_nvencErrCount = 0;
#define NV_OK(call)                                                                                   \
    do {                                                                                              \
        NVENCSTATUS st_ = (call);                                                                     \
        if (st_ != NV_ENC_SUCCESS) {                                                                  \
            fprintf(stderr, "[nvenc] %s failed at line %d: %d\n", #call, __LINE__, (int)st_);         \
            if (++g_nvencErrCount > 8) return 1;                                                      \
        }                                                                                             \
    } while (0)

// ---------------------------------------------------------------- Annex-B parser
struct NalSummary {
    bool key = false;
    bool hasVps = false, hasSps = false, hasPps = false;
    std::vector<uint8_t> config;
};

static NalSummary parseAnnexB(const uint8_t* data, size_t size, int codec) {
    NalSummary out;
    struct Nal { size_t start; size_t end; };
    std::vector<Nal> nals;
    size_t i = 0;
    auto findStart = [&](size_t from, size_t& scLen) -> size_t {
        for (size_t p = from; p + 3 <= size; p++) {
            if (data[p] == 0 && data[p + 1] == 0) {
                if (p + 3 < size && data[p + 2] == 1) { scLen = 3; return p; }
                if (p + 4 <= size && data[p + 2] == 0 && data[p + 3] == 1) { scLen = 4; return p; }
            }
        }
        return (size_t)-1;
    };
    size_t scLen = 0;
    size_t pos = findStart(0, scLen);
    while (pos != (size_t)-1) {
        size_t nalStart = pos + scLen;
        size_t nextScLen = 0;
        size_t nextPos = findStart(nalStart, nextScLen);
        size_t nalEnd = (nextPos == (size_t)-1) ? size : nextPos;
        if (nalEnd > nalStart) nals.push_back({nalStart, nalEnd});
        pos = nextPos;
        scLen = nextScLen;
    }
    for (auto& n : nals) {
        size_t len = n.end - n.start;
        if (len < 2) continue;
        uint8_t first = data[n.start];
        bool cfg = false;
        if (codec == 1) {
            uint8_t t = (first >> 1) & 0x3F;
            if (t == 32) { out.hasVps = true; cfg = true; }
            if (t == 33) { out.hasSps = true; cfg = true; }
            if (t == 34) { out.hasPps = true; cfg = true; }
            if (t >= 16 && t <= 21) out.key = true;
        } else {
            uint8_t t = first & 0x1F;
            if (t == 7) { out.hasSps = true; cfg = true; }
            if (t == 8) { out.hasPps = true; cfg = true; }
            if (t == 5) out.key = true;
        }
        if (cfg) {
            static const uint8_t sc[4] = {0, 0, 0, 1};
            out.config.insert(out.config.end(), sc, sc + 4);
            out.config.insert(out.config.end(), data + n.start, data + n.end);
        }
    }
    return out;
}

// ---------------------------------------------------------------- pattern generator (NV12)
struct Pattern {
    int W, H;
    std::vector<uint8_t> base;
    std::vector<uint8_t> frame;
    uint32_t rng = 0x12345678u;

    Pattern(int w, int h) : W(w), H(h), base((size_t)w * h * 3 / 2), frame((size_t)w * h * 3 / 2) {
        uint8_t* Y = base.data();
        uint8_t* UV = base.data() + (size_t)W * H;
        for (int y = 0; y < H; y++) {
            for (int x = 0; x < W; x++) {
                int v = 16 + (219 * ((x * 3 + y * 2) % (W * 3 + H * 2))) / (W * 3 + H * 2);
                Y[(size_t)y * W + x] = (uint8_t)v;
            }
        }
        for (int y = 0; y < H / 2; y++) {
            for (int x = 0; x < W / 2; x++) {
                UV[(size_t)y * W + x * 2] = (uint8_t)(118 + (24 * x) / (W / 2));
                UV[(size_t)y * W + x * 2 + 1] = (uint8_t)(140 - (24 * y) / (H / 2));
            }
        }
    }
    void fillY(int x0, int y0, int w, int h, uint8_t v) {
        if (x0 < 0) { w += x0; x0 = 0; }
        if (y0 < 0) { h += y0; y0 = 0; }
        if (x0 + w > W) w = W - x0;
        if (y0 + h > H) h = H - y0;
        if (w <= 0 || h <= 0) return;
        uint8_t* Y = frame.data();
        for (int y = y0; y < y0 + h; y++) memset(Y + (size_t)y * W + x0, v, (size_t)w);
    }
    void render(uint32_t idx) {
        memcpy(frame.data(), base.data(), base.size());
        // moving vertical bright bar
        int bw = 140;
        int bx = (int)((idx * 11u) % (uint32_t)(W - bw));
        fillY(bx, 0, bw, H, 232);
        // moving horizontal dark band
        int bh = 56;
        int by = (int)((idx * 7u) % (uint32_t)(H - bh));
        fillY(0, by, W, bh, 70);
        // 24-bit frame counter as blocks (always visible, drawn after bars)
        for (int b = 0; b < 24; b++) {
            int row = b / 12, col = b % 12;
            int x0 = 10 + col * 44, y0 = 10 + row * 56;
            uint8_t v = ((idx >> b) & 1u) ? 235 : 16;
            fillY(x0, y0, 38, 50, v);
        }
        if (noiseEnabled) {
            // noise patch in Y (bottom-right) + UV noise
            uint8_t* Y = frame.data();
            int nd = noiseDim; if (nd > W - 8) nd = W - 8; if (nd > H - 8) nd = H - 8; if (nd < 8) nd = 8; if (nd & 1) nd--;
            int nx0 = W - nd - 4, ny0 = H - nd - 4;
            const int hd = nd / 2;
            for (int i = 0; i < nd * nd; i++) {
                rng = rng * 1664525u + 1013904223u;
                int x = nx0 + (i % nd), y = ny0 + (i / nd);
                Y[(size_t)y * W + x] = (uint8_t)(rng >> 24);
            }
            uint8_t* UV = frame.data() + (size_t)W * H;
            int ux0 = nx0 / 2, uy0 = ny0 / 2;
            for (int i = 0; i < hd * hd; i++) {
                rng = rng * 1664525u + 1013904223u;
                size_t off = (size_t)(uy0 + (i / hd)) * W + (ux0 + (i % hd)) * 2;
                UV[off] = (uint8_t)(rng >> 24);
                UV[off + 1] = (uint8_t)(rng >> 16);
            }
        }
    }
    bool noiseEnabled = true;
    int noiseDim = 200;
};

// ---------------------------------------------------------------- main
static bool hasArg(int argc, char** argv, const char* name) {
    for (int i = 1; i < argc; i++) if (strcmp(argv[i], name) == 0) return true;
    return false;
}
static const char* argValue(int argc, char** argv, const char* name, const char* def = nullptr) {
    for (int i = 1; i < argc - 1; i++) if (strcmp(argv[i], name) == 0) return argv[i + 1];
    return def;
}

int main(int argc, char** argv) {
    g_start = std::chrono::steady_clock::now();
    if (hasArg(argc, argv, "--help")) {
        printf("limitless_pattern_host --width 1920 --height 1200 --fps 120 --bitrate-mbps 60 --seconds 15\n"
               "  [--codec hevc|h264] [--preset p1..p7] [--intra-refresh 0|1] [--refresh-period 120] [--refresh-cnt 60]\n"
               "  [--keyint 240] [--token N] [--port-video 44001] [--port-control 44002] [--noise 1] [--out file.csv] [--label str]\n");
        return 0;
    }
    Options o;
    o.width = atoi(argValue(argc, argv, "--width", "1920"));
    o.height = atoi(argValue(argc, argv, "--height", "1200"));
    o.fps = atoi(argValue(argc, argv, "--fps", "120"));
    o.bitrateMbps = atof(argValue(argc, argv, "--bitrate-mbps", "60"));
    o.seconds = atof(argValue(argc, argv, "--seconds", "15"));
    {
        std::string c = argValue(argc, argv, "--codec", "hevc");
        o.codec = (c == "h264" || c == "avc") ? 2 : 1;
    }
    o.preset = argValue(argc, argv, "--preset", "p2");
    o.intraRefresh = atoi(argValue(argc, argv, "--intra-refresh", "0"));
    o.refreshPeriod = atoi(argValue(argc, argv, "--refresh-period", "120"));
    o.refreshCnt = atoi(argValue(argc, argv, "--refresh-cnt", "60"));
    o.keyint = atoi(argValue(argc, argv, "--keyint", "240"));
    o.token = (uint32_t)strtoul(argValue(argc, argv, "--token", "0"), nullptr, 10);
    o.portVideo = atoi(argValue(argc, argv, "--port-video", "44001"));
    o.portControl = atoi(argValue(argc, argv, "--port-control", "44002"));
    o.out = argValue(argc, argv, "--out", "");
    o.label = argValue(argc, argv, "--label", "");
    o.noise = atoi(argValue(argc, argv, "--noise", "1"));
    o.noiseSize = atoi(argValue(argc, argv, "--noise-size", "200"));

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    timeBeginPeriod(1);

    // ---- connect control channel first (stats/ping)
    g_dev.ctrl = connectChannel(o.portControl, 2, o.token);
    if (g_dev.ctrl == INVALID_SOCKET) return 2;
    std::thread ctrlThread(controlReaderThread);

    SOCKET video = connectChannel(o.portVideo, 1, o.token);
    if (video == INVALID_SOCKET) return 3;

    // ---- CUDA context
    CudaApi cu;
    if (!cu.load()) return 4;
    if (cu.cuInit(0) != 0) { fprintf(stderr, "cuInit failed\n"); return 4; }
    CUdevice dev = 0;
    if (cu.cuDeviceGet(&dev, 0) != 0) { fprintf(stderr, "cuDeviceGet failed\n"); return 4; }
    char devName[128] = {};
    // cuDeviceGetName is optional; ignore.
    (void)devName;
    CUcontext ctx = nullptr;
    if (cu.cuCtxCreate(&ctx, 0, dev) != 0) { fprintf(stderr, "cuCtxCreate failed\n"); return 4; }

    // ---- NVENC API
    HMODULE nv = LoadLibraryA("nvEncodeAPI64.dll");
    if (!nv) { fprintf(stderr, "nvEncodeAPI64.dll not found\n"); return 5; }
    auto createInstance = (NVENCSTATUS(__stdcall*)(NV_ENCODE_API_FUNCTION_LIST*))GetProcAddress(nv, "NvEncodeAPICreateInstance");
    if (!createInstance) { fprintf(stderr, "nvEncodeAPICreateInstance missing\n"); return 5; }
    NV_ENCODE_API_FUNCTION_LIST fn{};
    fn.version = NV_ENCODE_API_FUNCTION_LIST_VER;
    if (createInstance(&fn) != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncodeAPICreateInstance failed\n"); return 5; }

    NV_ENCODE_API_FUNCTION_LIST* nvEnc = &fn;
    void* encoder = nullptr;
    {
        NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS p{};
        p.version = NV_ENC_OPEN_ENCODE_SESSION_EX_PARAMS_VER;
        p.deviceType = NV_ENC_DEVICE_TYPE_CUDA;
        p.device = ctx;
        p.apiVersion = NVENCAPI_VERSION;
        NVENCSTATUS st = nvEnc->nvEncOpenEncodeSessionEx(&p, &encoder);
        if (st != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncOpenEncodeSessionEx failed: %d\n", (int)st); return 6; }
    }

    // ---- codec + preset
    GUID codecGuid = (o.codec == 1) ? NV_ENC_CODEC_HEVC_GUID : NV_ENC_CODEC_H264_GUID;
    {
        GUID guids[32];
        uint32_t count = 0;
        if (nvEnc->nvEncGetEncodeGUIDs(encoder, guids, 32, &count) != NV_ENC_SUCCESS) { fprintf(stderr, "GetEncodeGUIDs failed\n"); return 6; }
        bool found = false;
        for (uint32_t i = 0; i < count; i++) {
            if (memcmp(&guids[i], &codecGuid, sizeof(GUID)) == 0) { found = true; break; }
        }
        if (!found) { fprintf(stderr, "codec GUID not supported\n"); return 6; }
    }
    GUID presetGuid = NV_ENC_PRESET_P2_GUID;
    if (o.preset == "p1") presetGuid = NV_ENC_PRESET_P1_GUID;
    else if (o.preset == "p2") presetGuid = NV_ENC_PRESET_P2_GUID;
    else if (o.preset == "p3") presetGuid = NV_ENC_PRESET_P3_GUID;
    else if (o.preset == "p4") presetGuid = NV_ENC_PRESET_P4_GUID;
    else if (o.preset == "p5") presetGuid = NV_ENC_PRESET_P5_GUID;
    else if (o.preset == "p6") presetGuid = NV_ENC_PRESET_P6_GUID;
    else if (o.preset == "p7") presetGuid = NV_ENC_PRESET_P7_GUID;

    NV_ENC_PRESET_CONFIG pc{};
    pc.version = NV_ENC_PRESET_CONFIG_VER;
    pc.presetCfg.version = NV_ENC_CONFIG_VER;
    NVENCSTATUS st = nvEnc->nvEncGetEncodePresetConfigEx(encoder, codecGuid, presetGuid, NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY, &pc);
    if (st != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncGetEncodePresetConfigEx failed: %d\n", (int)st); return 6; }

    NV_ENC_CONFIG cfg = pc.presetCfg;
    cfg.version = NV_ENC_CONFIG_VER;
    uint32_t bitrateBps = (uint32_t)(o.bitrateMbps * 1000000.0);
    uint32_t vbvBytes = bitrateBps / (uint32_t)o.fps;
    if (vbvBytes < 16384) vbvBytes = 16384;
    cfg.frameIntervalP = 1;
    cfg.gopLength = o.intraRefresh ? NVENC_INFINITE_GOPLENGTH : (uint32_t)o.keyint;
    cfg.rcParams.rateControlMode = NV_ENC_PARAMS_RC_CBR;
    cfg.rcParams.averageBitRate = bitrateBps;
    cfg.rcParams.maxBitRate = bitrateBps;
    cfg.rcParams.vbvBufferSize = vbvBytes;
    cfg.rcParams.vbvInitialDelay = vbvBytes;
    cfg.rcParams.enableLookahead = 0;
    cfg.rcParams.disableIadapt = 1;
    cfg.rcParams.disableBadapt = 1;
    cfg.rcParams.zeroReorderDelay = 1;
    cfg.rcParams.lowDelayKeyFrameScale = 1;
    if (o.codec == 1) {
        auto& h = cfg.encodeCodecConfig.hevcConfig;
        h.repeatSPSPPS = 1;
        h.outputAUD = 0;
        h.idrPeriod = o.intraRefresh ? NVENC_INFINITE_GOPLENGTH : (uint32_t)o.keyint;
        h.enableIntraRefresh = o.intraRefresh ? 1 : 0;
        h.intraRefreshPeriod = (uint32_t)o.refreshPeriod;
        h.intraRefreshCnt = (uint32_t)o.refreshCnt;
    } else {
        auto& h = cfg.encodeCodecConfig.h264Config;
        h.repeatSPSPPS = 1;
        h.outputAUD = 0;
        h.idrPeriod = o.intraRefresh ? NVENC_INFINITE_GOPLENGTH : (uint32_t)o.keyint;
        h.enableIntraRefresh = o.intraRefresh ? 1 : 0;
        h.intraRefreshPeriod = (uint32_t)o.refreshPeriod;
        h.intraRefreshCnt = (uint32_t)o.refreshCnt;
    }

    NV_ENC_INITIALIZE_PARAMS ip{};
    ip.version = NV_ENC_INITIALIZE_PARAMS_VER;
    ip.encodeGUID = codecGuid;
    ip.presetGUID = presetGuid;
    ip.tuningInfo = NV_ENC_TUNING_INFO_ULTRA_LOW_LATENCY;
    ip.encodeWidth = (uint32_t)o.width;
    ip.encodeHeight = (uint32_t)o.height;
    ip.darWidth = (uint32_t)o.width;
    ip.darHeight = (uint32_t)o.height;
    ip.frameRateNum = (uint32_t)o.fps;
    ip.frameRateDen = 1;
    ip.enableEncodeAsync = 0;
    ip.enablePTD = 1;
    ip.reportSliceOffsets = 0;
    ip.enableSubFrameWrite = 0;
    ip.encodeConfig = &cfg;
    ip.maxEncodeWidth = (uint32_t)o.width;
    ip.maxEncodeHeight = (uint32_t)o.height;
    ip.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
    st = nvEnc->nvEncInitializeEncoder(encoder, &ip);
    if (st != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncInitializeEncoder failed: %d\n", (int)st); return 7; }

    // ---- input resource (CUDA device ptr, NV12)
    size_t frameSize = (size_t)o.width * o.height * 3 / 2;
    CUdeviceptr dptr = 0;
    if (cu.cuMemAlloc(&dptr, frameSize) != 0) { fprintf(stderr, "cuMemAlloc failed\n"); return 8; }
    NV_ENC_REGISTERED_PTR registered = nullptr;
    {
        NV_ENC_REGISTER_RESOURCE rr{};
        rr.version = NV_ENC_REGISTER_RESOURCE_VER;
        rr.resourceType = NV_ENC_INPUT_RESOURCE_TYPE_CUDADEVICEPTR;
        rr.width = (uint32_t)o.width;
        rr.height = (uint32_t)o.height;
        rr.pitch = (uint32_t)o.width;
        rr.subResourceIndex = 0;
        rr.bufferFormat = NV_ENC_BUFFER_FORMAT_NV12;
        rr.bufferUsage = NV_ENC_INPUT_IMAGE;
        rr.resourceToRegister = (void*)dptr;
        st = nvEnc->nvEncRegisterResource(encoder, &rr);
        if (st != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncRegisterResource failed: %d\n", (int)st); return 9; }
        registered = rr.registeredResource;
    }
    NV_ENC_OUTPUT_PTR bitstream = nullptr;
    {
        NV_ENC_CREATE_BITSTREAM_BUFFER cb{};
        cb.version = NV_ENC_CREATE_BITSTREAM_BUFFER_VER;
        cb.size = (uint32_t)(frameSize * 2);
        st = nvEnc->nvEncCreateBitstreamBuffer(encoder, &cb);
        if (st != NV_ENC_SUCCESS) { fprintf(stderr, "nvEncCreateBitstreamBuffer failed: %d\n", (int)st); return 9; }
        bitstream = cb.bitstreamBuffer;
    }

    printf("[limitless] encoder ready: %s %dx%d@%d CBR %.1f Mbps preset=%s tuning=ULTRA_LOW_LATENCY intraRefresh=%d keyint=%d token=%u\n",
           o.codec == 1 ? "HEVC" : "H264", o.width, o.height, o.fps, o.bitrateMbps, o.preset.c_str(), o.intraRefresh, o.keyint, o.token);
    fflush(stdout);

    // ---- pattern
    Pattern pattern(o.width, o.height);
    pattern.noiseEnabled = o.noise != 0;
    pattern.noiseDim = o.noiseSize;
    std::vector<uint8_t> configCache;
    std::vector<uint8_t> pkt;
    pkt.reserve(frameSize * 2 + 64);

    uint32_t seq = 0;
    uint32_t frameIndex = 0;
    bool forceIdrNext = false;
    uint64_t frameDurUs = (uint64_t)(1000000.0 / o.fps + 0.5);
    uint64_t frameIntervalUs = frameDurUs;

    // CSV
    FILE* csv = nullptr;
    if (!o.out.empty()) {
        csv = fopen(o.out.c_str(), "w");
        if (csv) fprintf(csv, "t,sentFrames,sentFps,mbps,encAvgMs,encMaxMs,sendBlockMaxMs,devDecoded,devPresented,devDropped,devQueue,devE2eMs,devDecodeMs,devFps\n");
    }
    struct Sample {
        double t;
        uint32_t sent;
        double mbps;
        double devFps, e2eMs, decMs;
        uint32_t drops, q, presented;
    };
    std::vector<Sample> samples;

    uint64_t nextDeadlineUs = 0;
    uint64_t lastPrintUs = 0, lastPingUs = (uint64_t)-1000000000;
    uint32_t lastSentAtPrint = 0;
    uint64_t lastBytesAtPrint = 0;
    uint64_t totalBytes = 0;
    uint32_t totalPacingMiss = 0, totalSendFail = 0, totalKeys = 0, totalFramesSent = 0;
    double encSumMs = 0, encMaxMs = 0, sendBlockMaxMs = 0;
    uint32_t encCount = 0;
    uint32_t lastIdrRequests = 0;

    uint64_t durationUs = (uint64_t)(o.seconds * 1000000.0);
    while (true) {
        uint64_t now = nowUs();
        if (now >= durationUs) break;
        if (now < nextDeadlineUs) {
            // sleep until deadline (coarse sleep + short spin for accuracy)
            while (true) {
                int64_t rem = (int64_t)nextDeadlineUs - (int64_t)nowUs();
                if (rem <= 0) break;
                if (rem > 1800) Sleep((DWORD)((rem - 900) / 1000));
                else if (rem > 250) Sleep(0);
                else { YieldProcessor(); }
            }
        } else if (now > nextDeadlineUs + frameIntervalUs * 2) {
            totalPacingMiss++;
            nextDeadlineUs = now; // resync
        }
        now = nowUs();
        uint64_t captureUs = now;

        // ping every ~1s
        if (now - lastPingUs >= 1000000) {
            lastPingUs = now;
            sendControlPing();
        }

        // pattern + upload
        pattern.render(frameIndex);
        cu.cuMemcpyHtoD(dptr, pattern.frame.data(), frameSize);

        // map input
        NV_ENC_MAP_INPUT_RESOURCE mapIn{};
        mapIn.version = NV_ENC_MAP_INPUT_RESOURCE_VER;
        mapIn.registeredResource = registered;
        if (nvEnc->nvEncMapInputResource(encoder, &mapIn) != NV_ENC_SUCCESS) { fprintf(stderr, "map failed\n"); return 10; }

        bool forceIdr = forceIdrNext;
        forceIdrNext = false;
        uint64_t submitUs = nowUs();
        NV_ENC_PIC_PARAMS pp{};
        pp.version = NV_ENC_PIC_PARAMS_VER;
        pp.inputWidth = (uint32_t)o.width;
        pp.inputHeight = (uint32_t)o.height;
        pp.inputPitch = (uint32_t)o.width;
        pp.encodePicFlags = forceIdr ? NV_ENC_PIC_FLAG_FORCEIDR : 0;
        pp.frameIdx = frameIndex;
        pp.inputTimeStamp = captureUs;
        pp.inputDuration = frameDurUs;
        pp.inputBuffer = mapIn.mappedResource;
        pp.outputBitstream = bitstream;
        pp.bufferFmt = NV_ENC_BUFFER_FORMAT_NV12;
        pp.pictureStruct = NV_ENC_PIC_STRUCT_FRAME;
        pp.pictureType = forceIdr ? NV_ENC_PIC_TYPE_IDR : NV_ENC_PIC_TYPE_UNKNOWN;
        st = nvEnc->nvEncEncodePicture(encoder, &pp);
        if (st != NV_ENC_SUCCESS) {
            fprintf(stderr, "[nvenc] nvEncEncodePicture failed: %d\n", (int)st);
            nvEnc->nvEncUnmapInputResource(encoder, mapIn.mappedResource);
            return 11;
        }
        NV_ENC_LOCK_BITSTREAM lb{};
        lb.version = NV_ENC_LOCK_BITSTREAM_VER;
        lb.outputBitstream = bitstream;
        lb.doNotWait = 0;
        st = nvEnc->nvEncLockBitstream(encoder, &lb);
        if (st != NV_ENC_SUCCESS) {
            fprintf(stderr, "[nvenc] nvEncLockBitstream failed: %d\n", (int)st);
            nvEnc->nvEncUnmapInputResource(encoder, mapIn.mappedResource);
            return 11;
        }
        uint64_t encDoneUs = nowUs();
        const uint8_t* bs = (const uint8_t*)lb.bitstreamBufferPtr;
        uint32_t bsSize = lb.bitstreamSizeInBytes;
        NalSummary nal = parseAnnexB(bs, bsSize, o.codec);

        // Build packets: optional CONFIG packet, then VFrame packet.
        pkt.clear();
        auto appendHeader = [&](uint32_t s, uint64_t cap, uint64_t sub, uint64_t snd, uint32_t flags, uint32_t payloadSize) {
            size_t off = pkt.size();
            pkt.resize(off + 52);
            uint8_t* h = pkt.data() + off;
            memset(h, 0, 52);
            putU32(h + 0, 0x564D544Cu);
            putU32(h + 4, s);
            putU64(h + 8, cap);
            putU64(h + 16, sub);
            putU64(h + 24, snd);
            putU32(h + 32, flags);
            h[36] = (uint8_t)o.codec;
            putU16(h + 38, (uint16_t)o.width);
            putU16(h + 40, (uint16_t)o.height);
            putU32(h + 44, (uint32_t)frameDurUs);
            putU32(h + 48, payloadSize);
        };
        if (!nal.config.empty()) {
            bool complete = (o.codec == 1) ? (nal.hasVps && nal.hasSps && nal.hasPps) : (nal.hasSps && nal.hasPps);
            if (complete || configCache.empty()) configCache = nal.config;
        } else if (!configCache.empty() && !nal.key) {
            // nothing
        }
        bool needConfig = (nal.key || seq == 0) && !configCache.empty() && ((seq == 0) || nal.key);
        if (needConfig) {
            appendHeader(seq, captureUs, submitUs, nowUs(), 2 /* CONFIG */, (uint32_t)configCache.size());
            pkt.insert(pkt.end(), configCache.begin(), configCache.end());
        }
        uint32_t flags = (nal.key ? 1u : 0u) | (o.intraRefresh ? 4u : 0u);
        appendHeader(seq, captureUs, submitUs, nowUs(), flags, bsSize);
        pkt.insert(pkt.end(), bs, bs + bsSize);
        uint64_t sendStartUs = nowUs();
        bool ok = sendAll(video, pkt.data(), pkt.size());
        uint64_t sendEndUs = nowUs();
        double blockMs = (double)(sendEndUs - sendStartUs) / 1000.0;
        if (blockMs > sendBlockMaxMs) sendBlockMaxMs = blockMs;
        if (!ok) { totalSendFail++; break; }
        totalBytes += bsSize;
        if (nal.key) totalKeys++;

        nvEnc->nvEncUnlockBitstream(encoder, bitstream);
        nvEnc->nvEncUnmapInputResource(encoder, mapIn.mappedResource);

        double encMs = (double)(encDoneUs - submitUs) / 1000.0;
        encSumMs += encMs;
        encMaxMs = encMaxMs > encMs ? encMaxMs : encMs;
        encCount++;

        // Handle IDR request from device
        uint32_t idrReq = g_dev.idrRequests.load();
        if (idrReq != lastIdrRequests) {
            lastIdrRequests = idrReq;
            forceIdrNext = true;
        }

        seq++;
        frameIndex++;
        totalFramesSent++;
        nextDeadlineUs += frameIntervalUs;

        // per-second print/sample
        now = nowUs();
        if (now - lastPrintUs >= 1000000) {
            double dt = (double)(now - lastPrintUs) / 1000000.0;
            uint32_t sentDelta = totalFramesSent - lastSentAtPrint;
            double mbps = (double)(totalBytes - lastBytesAtPrint) * 8.0 / 1e6 / dt;
            double devFps = g_dev.presentedFpsX100.load() / 100.0;
            double e2eMs = g_dev.e2eAvgUs.load() / 1000.0;
            double decMs = g_dev.decodeAvgUs.load() / 1000.0;
            uint32_t drops = g_dev.dropped.load();
            uint32_t q = g_dev.queueDepth.load();
            uint32_t pres = g_dev.presented.load();
            double tSec = (double)now / 1000000.0;
            printf("t=%5.1fs sent=%u (%.1f fps) %.1f Mbps | dev: fps=%.1f decoded=%u presented=%u drops=%u q=%u e2e=%.1fms dec=%.1fms idrReq=%u\n",
                   tSec, sentDelta, sentDelta / dt, mbps, devFps, g_dev.decoded.load(), pres, drops, q, e2eMs, decMs, g_dev.idrRequests.load());
            fflush(stdout);
            samples.push_back({tSec, totalFramesSent, mbps, devFps, e2eMs, decMs, drops, q, pres});
            if (csv) {
                fprintf(csv, "%.3f,%u,%.3f,%.3f,%.3f,%.3f,%.3f,%u,%u,%u,%u,%.2f,%.2f,%.2f\n",
                        tSec, totalFramesSent, sentDelta / dt, mbps, encCount ? encSumMs / encCount : 0, encMaxMs, sendBlockMaxMs,
                        g_dev.decoded.load(), pres, drops, q, e2eMs, decMs, devFps);
                fflush(csv);
            }
            lastPrintUs = now;
            lastSentAtPrint = totalFramesSent;
            lastBytesAtPrint = totalBytes;
            encSumMs = 0; encMaxMs = 0; encCount = 0; sendBlockMaxMs = 0;
        }
    }

    // ---- summary (wait for the decoder to drain the last in-flight frames + final VStats)
    Sleep(700);
    double elapsed = (double)nowUs() / 1000000.0 - 0.7;
    if (elapsed < 0.001) elapsed = 0.001;
    printf("\n[summary] label=%s %dx%d@%d codec=%s bitrate=%.1fMbps duration=%.2fs sent=%u (%.2f fps) avg=%.2f Mbps keys=%u pacingMiss=%u sendFail=%u\n",
           o.label.c_str(), o.width, o.height, o.fps, o.codec == 1 ? "hevc" : "h264", o.bitrateMbps, elapsed,
           totalFramesSent, totalFramesSent / elapsed, totalBytes * 8.0 / 1e6 / elapsed, totalKeys, totalPacingMiss, totalSendFail);
    printf("[summary] device: decoded=%u presented=%u (%.2f fps) dropped=%u lastSeq=%u queue=%u e2e=%.2fms decode=%.2fms idrRequests=%u\n",
           g_dev.decoded.load(), g_dev.presented.load(), g_dev.presented.load() / elapsed, g_dev.dropped.load(), g_dev.lastSeq.load(),
           g_dev.queueDepth.load(), g_dev.e2eAvgUs.load() / 1000.0, g_dev.decodeAvgUs.load() / 1000.0, g_dev.idrRequests.load());
    if (csv) fclose(csv);

    // ---- cleanup
    g_dev.stop.store(true);
    closesocket(video);
    closesocket(g_dev.ctrl);
    ctrlThread.join();
    nvEnc->nvEncDestroyBitstreamBuffer(encoder, bitstream);
    nvEnc->nvEncUnregisterResource(encoder, registered);
    nvEnc->nvEncDestroyEncoder(encoder);
    cu.cuMemFree(dptr);
    cu.cuCtxDestroy(ctx);
    timeEndPeriod(1);
    WSACleanup();
    return totalSendFail ? 12 : 0;
}
