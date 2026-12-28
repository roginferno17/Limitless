// Tablet camera as a laptop webcam. Part of limitless.cpp, which includes it once.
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

    // Overlap tablet Camera2 first-frame warmup with Windows webcam disable + virtual camera creation.
    std::string ids;
    if (!camDisableLaptopWebcams(ids, err)) {
        camStopReader();
        sendCameraState();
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
        sendCameraState();
        msg = "camera override failed: " + err;
        return false;
    }
    for (int i = 0; i < 600 && !g_camFirstFrame.load() && !g_camReaderExit.load(); i++) Sleep(10);
    if (!g_camFirstFrame.load()) {
        if (g_vcam) { g_vcam->Remove(); g_vcam.Reset(); }
        camEnableLaptopWebcams(ids, "timeout cleanup");
        camClearBackup();
        g_camDisabledBackup.clear();
        camStopReader();
        sendCameraState();
        msg = g_camReaderExit.load() ? "tablet camera stream ended" : "tablet camera timed out (no frames)";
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

