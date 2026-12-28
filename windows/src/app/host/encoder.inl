// Intel video encoding. Part of limitless.cpp, which includes it once.
// ============================================================================ Intel Quick Sync encoder (Media Foundation)
// HEVC in Smooth mode, H.264 in Light mode. Hardware only: there is no software fallback.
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

struct MediaFoundationEncoder {
    bool adjustableRate = false;
    static const GUID kIntelQsvH264Clsid;
    static const GUID kIntelQsvHevcClsid;
    ComPtr<IMFTransform> mft;
    ComPtr<ICodecAPI> codecApi;
    ComPtr<IMFMediaEventGenerator> evGen;
    ComPtr<IMFSample> inSamples[4];
    ComPtr<IMFMediaBuffer> inBuffers[4];
    ComPtr<IMFSample> outReuse;
    ComPtr<IMFDXGIDeviceManager> deviceManager;
    ComPtr<IMFVideoSampleAllocatorEx> gpuSamples;
    bool hevc = false;
    bool hdr10 = false;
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
    unsigned inputRequests = 0;

    bool canSubmit() const { return !async || inputRequests != 0; }
    std::deque<uint64_t> submittedTimes;
    std::deque<LitePacket> outQueue;
    std::vector<uint8_t> spsCache, ppsCache, configCache;
    bool setOutputType() {
        ComPtr<IMFMediaType> outType;
        if (FAILED(MFCreateMediaType(outType.ReleaseAndGetAddressOf()))) { err = "MFCreateMediaType failed"; return false; }
        outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        outType->SetGUID(MF_MT_SUBTYPE, hevc ? MFVideoFormat_HEVC : MFVideoFormat_H264);
        outType->SetUINT32(MF_MT_AVG_BITRATE, bitrate);
        outType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        if (!hevc) {
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Main);
        } else if (hdr10) {
            outType->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH265VProfile_Main_420_10);
            outType->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT2020);
            outType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT2020_10);
            outType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_2084);
            outType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        }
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
        inType->SetGUID(MF_MT_SUBTYPE, hdr10 ? MFVideoFormat_P010 : MFVideoFormat_NV12);
        inType->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
        inType->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)(hdr10 ? w * 2 : w));
        if (hdr10) {
            inType->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT2020);
            inType->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT2020_10);
            inType->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_2084);
            inType->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
        }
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
        v.ulVal = 0; setv(CODECAPI_AVEncCommonQualityVsSpeed, v);
        // Intel's encoder refuses to change the bitrate of a running CBR stream. With unconstrained VBR
        // it follows a new rate within a few frames, with no gap in the picture. Light mode never
        // changes its rate and has to stay inside a USB 2 cable, so it keeps the strict limit.
        v.ulVal = adjustableRate ? eAVEncCommonRateControlMode_UnconstrainedVBR : eAVEncCommonRateControlMode_CBR;
        setv(CODECAPI_AVEncCommonRateControlMode, v);
        v.ulVal = bitrate; setv(CODECAPI_AVEncCommonMeanBitRate, v);
        setv(CODECAPI_AVEncCommonMaxBitRate, v);
        uint32_t bufBits = bitrate / 16u;
        if (bufBits < 262144u) bufBits = 262144u;
        v.ulVal = bufBits; setv(CODECAPI_AVEncCommonBufferSize, v);
        v.ulVal = eAVScenarioInfo_VideoConference; setv(CODECAPI_AVScenarioInfo, v);
        v.ulVal = (uint32_t)fps * 2; setv(CODECAPI_AVEncMPVGOPSize, v);
    }

    bool tryInit(REFCLSID clsid, bool unlockAsync, bool isHardware, ID3D11Device* gpu, std::string& failReason) {
        shutdown();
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
        if (gpu) {
            UINT32 aware = 0;
            if (attrs) attrs->GetUINT32(MF_SA_D3D11_AWARE, &aware);
            ComPtr<ID3D10Multithread> multithread;
            UINT resetToken = 0;
            if (!aware || FAILED(gpu->QueryInterface(IID_PPV_ARGS(&multithread))) ||
                FAILED(MFCreateDXGIDeviceManager(&resetToken, &deviceManager))) {
                failReason = "D3D11 input unsupported";
                return false;
            }
            multithread->SetMultithreadProtected(TRUE);
            if (FAILED(deviceManager->ResetDevice(gpu, resetToken)) ||
                FAILED(mft->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(deviceManager.Get())))) {
                failReason = "D3D11 device manager rejected";
                return false;
            }
        }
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
        if (gpu) {
            ComPtr<IMFMediaType> input;
            ComPtr<IMFAttributes> inputAttrs, allocation;
            UINT32 bindFlags = 0;
            if (SUCCEEDED(mft->GetInputStreamAttributes(0, &inputAttrs))) {
                inputAttrs->GetUINT32(MF_SA_D3D11_BINDFLAGS, &bindFlags);
            }
            if (FAILED(mft->GetInputCurrentType(0, &input)) ||
                FAILED(MFCreateAttributes(&allocation, 2)) ||
                FAILED(MFCreateVideoSampleAllocatorEx(IID_PPV_ARGS(&gpuSamples))) ||
                FAILED(gpuSamples->SetDirectXManager(deviceManager.Get()))) {
                failReason = "D3D11 sample allocator setup failed";
                return false;
            }
            allocation->SetUINT32(MF_SA_D3D11_USAGE, D3D11_USAGE_DEFAULT);
            allocation->SetUINT32(MF_SA_D3D11_BINDFLAGS, bindFlags);
            if (FAILED(gpuSamples->InitializeSampleAllocatorEx(4, 6, allocation.Get(), input.Get()))) {
                failReason = "D3D11 sample pool initialization failed";
                return false;
            }
        }
        size_t nv12Size = (size_t)w * h * 3 / 2;
        for (int i = 0; !gpu && i < 4; i++) {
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
        inputRequests = 0;
        forceKeySet = false;
        mft->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0);
        mft->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0);
        started = true;
        hardware = isHardware;
        label = hdr10 ? "INTEL QSV HEVC HDR10" : (hevc ? "INTEL QSV HEVC" : "INTEL QSV H264");
        return true;
    }

    bool init(int width, int height, int framesPerSec, int mbps, bool preferHevc,
              ID3D11Device* gpu, std::string& outErr, bool wantHdr10 = false) {
        w = width; h = height; fps = framesPerSec; bitrate = (uint32_t)mbps * 1000000u;
        err.clear();
        std::string fail1;
        adjustableRate = preferHevc; // Smooth mode
        if (preferHevc) {
            hevc = true;
            if (wantHdr10 && gpu) {
                hdr10 = true;
                if (tryInit(kIntelQsvHevcClsid, true, true, gpu, fail1)) return true;
                outErr = "Intel HEVC HDR10 unavailable (" + fail1 + ")";
                shutdown();
                return false;
            }
            hdr10 = false;
            if (tryInit(kIntelQsvHevcClsid, true, true, gpu, fail1)) return true;
            llog("Intel HEVC unavailable (" + fail1 + "); trying Intel H.264 at the same refresh");
        }
        hevc = false;
        hdr10 = false;
        if (tryInit(kIntelQsvH264Clsid, true, true, gpu, fail1)) return true;
        outErr = "Intel Quick Sync hardware encoder unavailable: " + fail1;
        shutdown();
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
        LitePacket p;
        if (hevc) {
            auto nal = parseAnnexBHevc(ptr, n);
            if (!nal.config.empty()) configCache = std::move(nal.config);
            p.key = nal.key;
        } else {
            auto nal = parseH264AnnexB(ptr, n);
            if (!nal.sps.empty()) spsCache = std::move(nal.sps);
            if (!nal.pps.empty()) ppsCache = std::move(nal.pps);
            if (!spsCache.empty() && !ppsCache.empty() && (nal.key || configCache.empty())) {
                configCache = spsCache;
                configCache.insert(configCache.end(), ppsCache.begin(), ppsCache.end());
            }
            p.key = nal.key;
        }
        p.data.assign(ptr, ptr + n);
        LONGLONG st = 0;
        if (!submittedTimes.empty()) { p.capUs = submittedTimes.front(); submittedTimes.pop_front(); }
        else if (SUCCEEDED(smp->GetSampleTime(&st)) && st > 0) p.capUs = (uint64_t)st / 10;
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
            for (;;) {
                ComPtr<IMFMediaEvent> event;
                HRESULT hr = evGen->GetEvent(MF_EVENT_FLAG_NO_WAIT, &event);
                if (hr == MF_E_NO_EVENTS_AVAILABLE) break;
                HRESULT status = S_OK;
                if (FAILED(hr) || FAILED(event->GetStatus(&status)) || FAILED(status)) {
                    err = "hardware encoder event failed";
                    return false;
                }
                MediaEventType type = MEUnknown;
                event->GetType(&type);
                if (type == METransformNeedInput) ++inputRequests;
                if (type == METransformHaveOutput && !processOutput()) return false;
            }
        } else {
            if (!processOutput()) return false;
        }
        return true;
    }

    bool submitFrame(const uint8_t* nv12, ID3D11DeviceContext* ctx, ID3D11Texture2D* texture,
                     uint64_t captureUs, uint64_t frameDurUs, bool forceIdr) {
        if (!mft || !started || !canSubmit()) return false;
        ComPtr<IMFSample> sample;
        if (gpuSamples) {
            HRESULT hr = gpuSamples->AllocateSample(&sample);
            if (hr == MF_E_SAMPLEALLOCATOR_EMPTY) return false;
            ComPtr<IMFMediaBuffer> buffer;
            ComPtr<IMFDXGIBuffer> dxgiBuffer;
            ComPtr<ID3D11Texture2D> dst;
            UINT subresource = 0;
            if (FAILED(hr) || FAILED(sample->GetBufferByIndex(0, &buffer)) ||
                FAILED(buffer.As(&dxgiBuffer)) || FAILED(dxgiBuffer->GetResource(IID_PPV_ARGS(&dst))) ||
                FAILED(dxgiBuffer->GetSubresourceIndex(&subresource))) {
                err = "D3D11 encoder sample unavailable";
                return false;
            }
            ctx->CopySubresourceRegion(dst.Get(), subresource, 0, 0, 0, texture, 0, nullptr);
            ctx->Flush();
        } else {
            if (submittedTimes.size() >= 4) return false;
            const int idx = inRing % 4;
            BYTE* p = nullptr;
            if (FAILED(inBuffers[idx]->Lock(&p, nullptr, nullptr))) { err = "input lock failed"; return false; }
            memcpy(p, nv12, (size_t)w * h * 3 / 2);
            inBuffers[idx]->Unlock();
            inBuffers[idx]->SetCurrentLength((DWORD)((size_t)w * h * 3 / 2));
            sample = inSamples[idx];
        }
        sample->SetSampleTime((LONGLONG)captureUs * 10);
        sample->SetSampleDuration((LONGLONG)frameDurUs * 10);
        if (forceIdr && codecApi) {
            VARIANT v; VariantInit(&v);
            v.vt = VT_UI4; v.ulVal = 1;
            HRESULT sh = codecApi->SetValue(&CODECAPI_AVEncVideoForceKeyFrame, &v);
            if (FAILED(sh) && !forceKeyErrLogged) { forceKeyErrLogged = true; llog("lite encoder: force keyframe request failed 0x" + [&]() { char b[16]; snprintf(b, sizeof(b), "%08lX", (unsigned long)sh); return std::string(b); }()); }
        }
        HRESULT hr = mft->ProcessInput(0, sample.Get(), 0);
        if (hr == MF_E_NOTACCEPTING) {
            return false; // retry with the existing input request
        }
        if (FAILED(hr)) {
            char b[32]; snprintf(b, sizeof(b), "0x%08lX", (unsigned long)hr);
            err = std::string("ProcessInput failed ") + b;
            return false;
        }
        if (async) --inputRequests;
        submittedTimes.push_back(captureUs);
        inRing = (inRing + 1) % 4;
        return true;
    }

    bool updateBitrate(int mbps) {
        if (!codecApi) return false;
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_UI4;
        value.ulVal = (uint32_t)mbps * 1000000u;
        if (FAILED(codecApi->SetValue(&CODECAPI_AVEncCommonMeanBitRate, &value))) return false;
        VARIANT actual;
        VariantInit(&actual);
        HRESULT read = codecApi->GetValue(&CODECAPI_AVEncCommonMeanBitRate, &actual);
        bool applied = SUCCEEDED(read) && actual.vt == VT_UI4 && actual.ulVal == value.ulVal;
        VariantClear(&actual);
        if (!applied) return false;
        codecApi->SetValue(&CODECAPI_AVEncCommonMaxBitRate, &value);
        uint32_t bufBits = value.ulVal / 16u;
        if (bufBits < 262144u) bufBits = 262144u;
        value.ulVal = bufBits;
        codecApi->SetValue(&CODECAPI_AVEncCommonBufferSize, &value);
        bitrate = (uint32_t)mbps * 1000000u;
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
        gpuSamples.Reset();
        deviceManager.Reset();
        outQueue.clear();
        submittedTimes.clear();
    }
};
const GUID MediaFoundationEncoder::kIntelQsvH264Clsid = {0x4be8d3c0, 0x0515, 0x4a37, {0xad, 0x55, 0xe4, 0xba, 0xe1, 0x9a, 0xf4, 0x71}};
const GUID MediaFoundationEncoder::kIntelQsvHevcClsid = {0xbc10864d, 0x2b34, 0x408f, {0x91, 0x2a, 0x10, 0x2b, 0x1b, 0x86, 0x7b, 0x6c}};

static const int kBitrateLadder[] = {10, 15, 25, 40, 60, 80, 120};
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

