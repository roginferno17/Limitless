// Copying the tablet screen. Part of limitless.cpp, which includes it once.
// ============================================================================ capture (DXGI Desktop Duplication)
// Last thing Desktop Duplication said about the pointer on the virtual display. True: Windows keeps it out
// of the picture, so the tablet draws it. False while the pointer is on that display: Windows painted it into
// the picture (window drag/resize, cursors too big for the driver), so the tablet must not draw a second one.
static std::atomic<bool> g_vddPointerSeparate{false};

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
    bool stagingNeedsMap = false;
    // GPU path: D3D11 VideoProcessor BGRA -> NV12 texture (SDR), or D3D11 HLSL Pixel Shaders
    // scRGB FP16 / R10G10B10A2 -> P010 BT.2020 PQ texture (HDR10), fed directly to Intel MFT.
    bool gpuPath = false;
    bool allowGpuPath = true;
    bool allowHdrGpu = true;
    bool hdrMode = false;
    DXGI_FORMAT capFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
    int generation = 0; // incremented on every successful init (worker rebinds encoder when GPU textures change)
    ComPtr<ID3D11VideoDevice> vdev;
    ComPtr<ID3D11VideoContext> vctx;
    ComPtr<ID3D11VideoProcessorEnumerator> vpenum;
    ComPtr<ID3D11VideoProcessor> vproc;
    ComPtr<ID3D11VideoProcessorOutputView> vpOut;
    ComPtr<ID3D11Texture2D> nv12Tex;
    // HDR10 GPU P010 conversion resources
    ComPtr<ID3D11RenderTargetView> p010YRtv;
    ComPtr<ID3D11RenderTargetView> p010UvRtv;
    ComPtr<ID3D11VertexShader> hdrVs;
    ComPtr<ID3D11PixelShader> hdrPsY;
    ComPtr<ID3D11PixelShader> hdrPsUv;
    ComPtr<ID3D11Buffer> hdrCb;
    ComPtr<ID3D11SamplerState> hdrSamp;
    // Small capture jitter buffer: DWM/VDD frame delivery is slightly lumpy at 120 Hz; captured
    // frames are copied into a ring of textures and converted to NV12/P010 one per 8.33 ms send slot
    // so every encoded frame is a fresh desktop frame (no duplicate-timeout/skip bursts at the encoder).
    static constexpr int kCapRing = 2; // two queued frames is the max the pacing loop keeps
    ComPtr<ID3D11Texture2D> ringBgra[kCapRing];
    ComPtr<ID3D11VideoProcessorInputView> ringIn[kCapRing];
    ComPtr<ID3D11ShaderResourceView> ringSrv[kCapRing];
    uint64_t ringCapUs[kCapRing]{};
    int ringWrite = 0, ringRead = 0, ringCount = 0, ringDropped = 0;
    bool everGpu = false;

    static bool isHdrFormat(DXGI_FORMAT f) {
        return f == DXGI_FORMAT_R16G16B16A16_FLOAT || f == DXGI_FORMAT_R10G10B10A2_UNORM;
    }

    bool initHdrShaders() {
        static HMODULE compilerMod = LoadLibraryW(L"d3dcompiler_47.dll");
        static pD3DCompile compileFn = compilerMod ? (pD3DCompile)GetProcAddress(compilerMod, "D3DCompile") : nullptr;
        if (!compileFn) { llog("capture: d3dcompiler_47.dll unavailable"); return false; }

        static const char* kVsSrc = R"(
            cbuffer Params : register(b0) { float sdrWhite; uint rotDeg; uint isPq10; uint pad; };
            struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
            VSOut main(uint vid : SV_VertexID) {
                VSOut o;
                float2 p = float2((vid == 1) ? 3.0 : -1.0, (vid == 2) ? -3.0 : 1.0);
                float2 uv = float2((p.x + 1.0) * 0.5, (1.0 - p.y) * 0.5);
                if (rotDeg == 90) uv = float2(uv.y, 1.0 - uv.x);
                else if (rotDeg == 180) uv = float2(1.0 - uv.x, 1.0 - uv.y);
                else if (rotDeg == 270) uv = float2(1.0 - uv.y, uv.x);
                o.pos = float4(p, 0.0, 1.0);
                o.uv = uv;
                return o;
            }
        )";
        static const char* kPsCommon = R"(
            Texture2D<float4> srcTex : register(t0);
            SamplerState samp : register(s0);
            cbuffer Params : register(b0) { float sdrWhite; uint rotDeg; uint isPq10; uint pad; };
            float3 toPq2020(float3 c) {
                if (isPq10 != 0) return saturate(c);
                float3 rgb20;
                rgb20.r =  0.627404 * c.r + 0.329283 * c.g + 0.043313 * c.b;
                rgb20.g =  0.069097 * c.r + 0.919540 * c.g + 0.011362 * c.b;
                rgb20.b =  0.016391 * c.r + 0.088013 * c.g + 0.895595 * c.b;
                float3 L = saturate(max(rgb20, 0.0) * (80.0 / 10000.0) * sdrWhite);
                float3 Lm = pow(L, 0.1593017578125);
                return pow((0.8359375 + 18.8515625 * Lm) / (1.0 + 18.6875 * Lm), 78.84375);
            }
        )";
        std::string psY = std::string(kPsCommon) + R"(
            float main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
                float3 pq = toPq2020(srcTex.Sample(samp, uv).rgb);
                float y = 0.2627 * pq.r + 0.6780 * pq.g + 0.0593 * pq.b;
                float y10 = round(clamp(64.0 + y * 876.0, 64.0, 940.0));
                return y10 * (64.0 / 65535.0);
            }
        )";
        std::string psUv = std::string(kPsCommon) + R"(
            float2 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target {
                float3 pq = toPq2020(srcTex.Sample(samp, uv).rgb);
                float y = 0.2627 * pq.r + 0.6780 * pq.g + 0.0593 * pq.b;
                float cb = (pq.b - y) / 1.8814;
                float cr = (pq.r - y) / 1.4746;
                float cb10 = round(clamp(512.0 + cb * 896.0, 64.0, 960.0));
                float cr10 = round(clamp(512.0 + cr * 896.0, 64.0, 960.0));
                return float2(cb10, cr10) * (64.0 / 65535.0);
            }
        )";
        ComPtr<ID3DBlob> vsb, pyb, puvb, errb;
        if (FAILED(compileFn(kVsSrc, strlen(kVsSrc), nullptr, nullptr, nullptr, "main", "vs_5_0", 0, 0, &vsb, &errb)) ||
            FAILED(compileFn(psY.c_str(), psY.size(), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &pyb, &errb)) ||
            FAILED(compileFn(psUv.c_str(), psUv.size(), nullptr, nullptr, nullptr, "main", "ps_5_0", 0, 0, &puvb, &errb))) {
            llog("capture: HDR shader compile failed");
            return false;
        }
        if (FAILED(dev->CreateVertexShader(vsb->GetBufferPointer(), vsb->GetBufferSize(), nullptr, &hdrVs)) ||
            FAILED(dev->CreatePixelShader(pyb->GetBufferPointer(), pyb->GetBufferSize(), nullptr, &hdrPsY)) ||
            FAILED(dev->CreatePixelShader(puvb->GetBufferPointer(), puvb->GetBufferSize(), nullptr, &hdrPsUv))) {
            return false;
        }
        D3D11_BUFFER_DESC cbd{};
        cbd.ByteWidth = 16;
        cbd.Usage = D3D11_USAGE_DEFAULT;
        cbd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(dev->CreateBuffer(&cbd, nullptr, &hdrCb))) return false;
        D3D11_SAMPLER_DESC sd{};
        sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(dev->CreateSamplerState(&sd, &hdrSamp))) return false;
        return true;
    }

    bool init(DXGI_FORMAT forcedFmt = DXGI_FORMAT_UNKNOWN) {
        dupl.Reset();
        staging.Reset();
        ctx.Reset();
        dev.Reset();
        mapped = nullptr;
        mappedPitch = 0;
        hasFrame = false;
        stagingNeedsMap = false;
        gpuPath = false;
        hdrMode = false;
        nv12Tex.Reset();
        p010YRtv.Reset();
        p010UvRtv.Reset();
        hdrVs.Reset();
        hdrPsY.Reset();
        hdrPsUv.Reset();
        hdrCb.Reset();
        hdrSamp.Reset();
        for (int i = 0; i < kCapRing; i++) { ringBgra[i].Reset(); ringIn[i].Reset(); ringSrv[i].Reset(); ringCapUs[i] = 0; }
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
            UINT vendor = 0;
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
                    c.vendor = ad.VendorId;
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
        if ((!c.vdd || c.primary || c.vendor != 0x8086 ||
                               c.adapterName.find("Iris") == std::string::npos)) {
            llog("capture: Intel route requires the extended VDD on Iris Xe; found " + c.adapterName);
            return false;
        }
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
        {
            ComPtr<IDXGIDevice> dxgiDev;
            if (SUCCEEDED(dev.As(&dxgiDev))) dxgiDev->SetGPUThreadPriority(-2);
        }
        bool odHdr = false;
        {
            ComPtr<IDXGIOutput6> output6;
            DXGI_OUTPUT_DESC1 od1{};
            if (SUCCEEDED(c.output.As(&output6)) && SUCCEEDED(output6->GetDesc1(&od1))) {
                odHdr = (od1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ||
                         od1.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709 ||
                         od1.BitsPerColor > 8);
            }
        }
        ComPtr<IDXGIOutput5> output5;
        if (SUCCEEDED(c.output.As(&output5))) {
            static const DXGI_FORMAT kDuplFmts[3] = {
                DXGI_FORMAT_R16G16B16A16_FLOAT,
                DXGI_FORMAT_R10G10B10A2_UNORM,
                DXGI_FORMAT_B8G8R8A8_UNORM
            };
            hr = output5->DuplicateOutput1(dev.Get(), 0, 3, kDuplFmts, &dupl);
        } else {
            ComPtr<IDXGIOutput1> output1;
            if (FAILED(c.output.As(&output1))) { llog("capture: IDXGIOutput1 QI failed"); return false; }
            hr = output1->DuplicateOutput(dev.Get(), &dupl);
        }
        if (FAILED(hr)) { llog("capture: DuplicateOutput failed " + std::to_string((int)hr) + " on " + c.devName); return false; }
        capFormat = (forcedFmt != DXGI_FORMAT_UNKNOWN) ? forcedFmt
                  : (odHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_B8G8R8A8_UNORM);
        hdrMode = isHdrFormat(capFormat);
        llog("capture: selected " + c.devName + " " + std::to_string(w) + "x" + std::to_string(h) + (c.primary ? " primary" : " secondary") + (c.vdd ? " vdd" : "") +
             " rotation=" + std::to_string((int)c.od.Rotation) + (hdrMode ? " HDR" : " SDR") + " adapter=" + c.adapterName);
        if (c.vdd && !c.primary) {
            if (c.devName != vddName) {
                std::lock_guard<std::mutex> lk(g_dispMu);
                g_vddDisplay = c.devName;
            }
        }

        // Optional GPU zero-copy path:
        // - SDR: D3D11 VideoProcessor converts BGRA -> NV12 on the GPU when geometry matches.
        // - HDR: D3D11 HLSL Pixel Shaders convert FP16 scRGB / RGB10 PQ -> P010 BT.2020 PQ on the GPU.
        bool allowGpu = true;
        {
            wchar_t gb[8];
            if (GetEnvironmentVariableW(L"LIMITLESS_GPU", gb, 8) > 0 && gb[0] == L'0') allowGpu = false;
        }
        if (allowGpu && allowGpuPath && allowHdrGpu && hdrMode) {
            if (initHdrShaders()) {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = (UINT)streamW;
                td.Height = (UINT)streamH;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_P010;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
                HRESULT hr2 = dev->CreateTexture2D(&td, nullptr, &nv12Tex);
                if (SUCCEEDED(hr2)) {
                    D3D11_RENDER_TARGET_VIEW_DESC yr{}, uvr{};
                    yr.Format = DXGI_FORMAT_R16_UNORM;
                    yr.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                    uvr.Format = DXGI_FORMAT_R16G16_UNORM;
                    uvr.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
                    bool rtvOk = SUCCEEDED(dev->CreateRenderTargetView(nv12Tex.Get(), &yr, &p010YRtv)) &&
                                 SUCCEEDED(dev->CreateRenderTargetView(nv12Tex.Get(), &uvr, &p010UvRtv));
                    for (int i = 0; i < kCapRing && rtvOk; i++) {
                        D3D11_TEXTURE2D_DESC rd{};
                        rd.Width = (UINT)srcW;
                        rd.Height = (UINT)srcH;
                        rd.MipLevels = 1;
                        rd.ArraySize = 1;
                        rd.Format = capFormat;
                        rd.SampleDesc.Count = 1;
                        rd.Usage = D3D11_USAGE_DEFAULT;
                        rd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
                        if (FAILED(dev->CreateTexture2D(&rd, nullptr, &ringBgra[i])) ||
                            FAILED(dev->CreateShaderResourceView(ringBgra[i].Get(), nullptr, &ringSrv[i]))) {
                            rtvOk = false;
                            break;
                        }
                    }
                    if (rtvOk) {
                        gpuPath = true;
                        llog("capture: GPU P010 HDR10 path enabled (D3D11 HLSL scRGB/PQ -> P010 BT.2020 PQ)");
                    }
                }
            }
            if (!gpuPath) {
                nv12Tex.Reset(); p010YRtv.Reset(); p010UvRtv.Reset();
                for (int i = 0; i < kCapRing; i++) { ringBgra[i].Reset(); ringSrv[i].Reset(); }
            }
        } else if (allowGpu && allowGpuPath && !hdrMode &&
                   (int64_t)w * streamH == (int64_t)h * streamW && SUCCEEDED(dev.As(&vdev)) && SUCCEEDED(ctx.As(&vctx))) {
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
                const RECT source{0, 0, srcW, srcH};
                const RECT destination{0, 0, streamW, streamH};
                vctx->VideoProcessorSetStreamSourceRect(vproc.Get(), 0, TRUE, &source);
                vctx->VideoProcessorSetStreamDestRect(vproc.Get(), 0, TRUE, &destination);
                vctx->VideoProcessorSetOutputTargetRect(vproc.Get(), TRUE, &destination);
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
                        llog(std::string("capture: GPU NV12 path enabled (D3D11 VideoProcessor + ") +
                             "Intel media input, 2-slot BGRA capture jitter buffer)");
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
            sd.Format = capFormat;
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
    bool pumpGpu(UINT timeoutMs = 0, unsigned pointerRetries = 0) {
        if (!gpuPath || !dupl) return false;
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        const uint64_t untilUs = timeoutMs ? nowUs() + timeoutMs * 1000ULL : 0;
        HRESULT hr;
        for (;;) {
            hr = dupl->AcquireNextFrame(timeoutMs, &fi, &res);
            if (SUCCEEDED(hr) && fi.LastMouseUpdateTime.QuadPart != 0) {
                g_vddPointerSeparate.store(fi.PointerPosition.Visible != FALSE, std::memory_order_relaxed);
            }
            if (FAILED(hr) || !hasFrame || fi.LastPresentTime.QuadPart != 0) break;
            // A pointer update says nothing about whether a desktop image follows.
            // Drain a bounded number so a mouse move can't consume the video slot.
            dupl->ReleaseFrame();
            res.Reset();
            if (pointerRetries == 0) return true;
            --pointerRetries;
            const auto now = nowUs();
            timeoutMs = now < untilUs ? (UINT)((untilUs - now) / 1000) : 0;
        }
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) return true;
        if (FAILED(hr)) {
            if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) init();
            return false;
        }
        ComPtr<ID3D11Texture2D> tex;
        bool ok = false;
        int slot = ringWrite;
        if (SUCCEEDED(res.As(&tex))) {
            D3D11_TEXTURE2D_DESC tdesc{};
            tex->GetDesc(&tdesc);
            if (tdesc.Format != capFormat) {
                DXGI_FORMAT nextFmt = tdesc.Format;
                dupl->ReleaseFrame();
                tex.Reset();
                res.Reset();
                llog("capture: desktop format changed -> re-initializing capture");
                init(nextFmt);
                return false;
            }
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

    /** Dequeue the newest captured BGRA frame, convert to NV12 into nv12Tex for the encoder.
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
        if (hdrMode) {
            int streamW = g_geo.streamW.load(), streamH = g_geo.streamH.load();
            if (streamW <= 0) streamW = 1920;
            if (streamH <= 0) streamH = 1200;
            struct { float sdrWhite; uint32_t rotDeg; uint32_t isPq10; uint32_t pad; } cb{
                1.0f, (uint32_t)rotDeg, (uint32_t)(capFormat == DXGI_FORMAT_R10G10B10A2_UNORM ? 1 : 0), 0
            };
            ctx->UpdateSubresource(hdrCb.Get(), 0, nullptr, &cb, 0, 0);
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(hdrVs.Get(), nullptr, 0);
            ctx->VSSetConstantBuffers(0, 1, hdrCb.GetAddressOf());
            ID3D11ShaderResourceView* srvs[1] = { ringSrv[slot].Get() };
            ctx->PSSetShaderResources(0, 1, srvs);
            ctx->PSSetSamplers(0, 1, hdrSamp.GetAddressOf());
            ctx->PSSetConstantBuffers(0, 1, hdrCb.GetAddressOf());

            D3D11_VIEWPORT vpY{ 0.0f, 0.0f, (float)streamW, (float)streamH, 0.0f, 1.0f };
            ID3D11RenderTargetView* rtvY[1] = { p010YRtv.Get() };
            ctx->OMSetRenderTargets(1, rtvY, nullptr);
            ctx->RSSetViewports(1, &vpY);
            ctx->PSSetShader(hdrPsY.Get(), nullptr, 0);
            ctx->Draw(3, 0);

            D3D11_VIEWPORT vpUv{ 0.0f, 0.0f, (float)(streamW / 2), (float)(streamH / 2), 0.0f, 1.0f };
            ID3D11RenderTargetView* rtvUv[1] = { p010UvRtv.Get() };
            ctx->OMSetRenderTargets(1, rtvUv, nullptr);
            ctx->RSSetViewports(1, &vpUv);
            ctx->PSSetShader(hdrPsUv.Get(), nullptr, 0);
            ctx->Draw(3, 0);

            ID3D11RenderTargetView* nullRtv[1] = { nullptr };
            ID3D11ShaderResourceView* nullSrv[1] = { nullptr };
            ctx->OMSetRenderTargets(1, nullRtv, nullptr);
            ctx->PSSetShaderResources(0, 1, nullSrv);
            capUs = ringCapUs[slot];
            return true;
        }
        D3D11_VIDEO_PROCESSOR_STREAM st{};
        st.Enable = TRUE;
        st.OutputIndex = 0;
        st.InputFrameOrField = 0;
        st.pInputSurface = ringIn[slot].Get();
        HRESULT hr = vctx->VideoProcessorBlt(vproc.Get(), vpOut.Get(), 0, 1, &st);
        if (FAILED(hr)) {
            static bool loggedOnce = false;
            if (!loggedOnce) { loggedOnce = true; llog("capture: VideoProcessorBlt failed " + std::to_string((int)hr)); }
            return false;
        }
        capUs = ringCapUs[slot];
        return true;
    }

    /** On success, a null mapped pointer means the caller can reuse its last converted frame. */
    bool grab(bool& fresh, bool reuseConvertedFrame = false) {
        fresh = false;
        if (!dupl) return false;
        if (mapped) { ctx->Unmap(staging.Get(), 0); mapped = nullptr; }
        DXGI_OUTDUPL_FRAME_INFO fi{};
        ComPtr<IDXGIResource> res;
        HRESULT hr = dupl->AcquireNextFrame(0, &fi, &res);
        if (SUCCEEDED(hr) && fi.LastMouseUpdateTime.QuadPart != 0) {
            g_vddPointerSeparate.store(fi.PointerPosition.Visible != FALSE, std::memory_order_relaxed);
        }
        if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
            if (!hasFrame) return false;
            if (reuseConvertedFrame && !stagingNeedsMap) return true;
        } else if (FAILED(hr)) {
            if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) init();
            return false;
        } else {
            if (reuseConvertedFrame && hasFrame && fi.LastPresentTime.QuadPart == 0) {
                dupl->ReleaseFrame();
                return !stagingNeedsMap;
            }
            ComPtr<ID3D11Texture2D> tex;
            if (SUCCEEDED(res.As(&tex))) {
                D3D11_TEXTURE2D_DESC tdesc{};
                tex->GetDesc(&tdesc);
                if (tdesc.Format != capFormat) {
                    DXGI_FORMAT nextFmt = tdesc.Format;
                    dupl->ReleaseFrame();
                    tex.Reset();
                    res.Reset();
                    init(nextFmt);
                    return false;
                }
                ctx->CopyResource(staging.Get(), tex.Get());
                stagingNeedsMap = true;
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
        stagingNeedsMap = false;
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

// CPU tone-mapped fallback when Windows HDR is active on CPU staging path (e.g. USB2 Lite).
static inline float fp16ToFloat(uint16_t h) {
    uint32_t s = (uint32_t)(h & 0x8000u) << 16;
    uint32_t e = (h >> 10) & 0x1Fu;
    uint32_t m = h & 0x3FFu;
    uint32_t out = 0;
    if (e == 0) {
        if (m == 0) out = s;
        else {
            e = 113;
            while ((m & 0x400u) == 0) { m <<= 1; e--; }
            m &= 0x3FFu;
            out = s | (e << 23) | (m << 13);
        }
    } else if (e == 31) {
        out = s | 0x7F800000u | (m << 13);
    } else {
        out = s | ((e + 112u) << 23) | (m << 13);
    }
    float f = 0.0f;
    memcpy(&f, &out, 4);
    return f;
}
static void convertHdrToNv12(const uint8_t* src, int srcPitch, int sw, int sh, DXGI_FORMAT fmt, int rotDeg,
                             uint8_t* nv12, int dw, int dh, int activeH, int barTop) {
    if (activeH <= 0) activeH = dh;
    const int cw = (rotDeg == 90 || rotDeg == 270) ? sh : sw;
    const int ch = (rotDeg == 90 || rotDeg == 270) ? sw : sh;
    uint8_t* Y = nv12;
    uint8_t* UV = nv12 + (size_t)dw * dh;
    if (barTop > 0) {
        memset(Y, 16, (size_t)dw * barTop);
        memset(UV, 128, (size_t)dw * (barTop / 2));
    }
    if (barTop + activeH < dh) {
        int rem = dh - (barTop + activeH);
        memset(Y + (size_t)(barTop + activeH) * dw, 16, (size_t)dw * rem);
        memset(UV + (size_t)((barTop + activeH) / 2) * dw, 128, (size_t)dw * (rem / 2));
    }
    auto sampleSdr = [&](int xd, int yd, uint8_t& r8, uint8_t& g8, uint8_t& b8) {
        int sx0 = xd * cw / dw;
        int sy0 = yd * ch / activeH;
        int xs = sx0, ys = sy0;
        if (rotDeg == 90) { xs = sy0; ys = sh - 1 - sx0; }
        else if (rotDeg == 270) { xs = sw - 1 - sy0; ys = sx0; }
        else if (rotDeg == 180) { xs = sw - 1 - sx0; ys = sh - 1 - sy0; }
        xs = std::clamp(xs, 0, sw - 1);
        ys = std::clamp(ys, 0, sh - 1);
        if (fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
            const uint16_t* p = (const uint16_t*)(src + (size_t)ys * srcPitch + (size_t)xs * 8);
            auto tm = [](float v) -> uint8_t {
                v = std::max(0.0f, v);
                v = v / (1.0f + v * 0.25f); // soft highlight roll-off
                v = std::clamp(v, 0.0f, 1.0f);
                float g = (v <= 0.0031308f) ? (12.92f * v) : (1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f);
                return (uint8_t)std::clamp((int)std::lround(g * 255.0f), 0, 255);
            };
            r8 = tm(fp16ToFloat(p[0]));
            g8 = tm(fp16ToFloat(p[1]));
            b8 = tm(fp16ToFloat(p[2]));
        } else {
            const uint32_t v = *(const uint32_t*)(src + (size_t)ys * srcPitch + (size_t)xs * 4);
            r8 = (uint8_t)(((v) & 0x3FFu) >> 2);
            g8 = (uint8_t)(((v >> 10) & 0x3FFu) >> 2);
            b8 = (uint8_t)(((v >> 20) & 0x3FFu) >> 2);
        }
    };
    for (int y = 0; y < activeH; y++) {
        uint8_t* yRow = Y + (size_t)(barTop + y) * dw;
        uint8_t* uvRow = ((y & 1) == 0) ? (UV + (size_t)((barTop + y) / 2) * dw) : nullptr;
        for (int x = 0; x < dw; x++) {
            uint8_t r, g, b;
            sampleSdr(x, y, r, g, b);
            yRow[x] = (uint8_t)std::clamp(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16, 16, 235);
            if (uvRow && (x & 1) == 0) {
                uvRow[x]     = (uint8_t)std::clamp(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128, 16, 240);
                uvRow[x + 1] = (uint8_t)std::clamp(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128, 16, 240);
            }
        }
    }
}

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

