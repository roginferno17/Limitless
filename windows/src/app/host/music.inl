// Song details, album art and music visuals. Part of limitless.cpp, which includes it once.
// ============================================================================ music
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

static uint32_t hslToArgb(float h, float s, float l) {
    h = h - std::floor(h);
    s = std::clamp(s, 0.0f, 1.0f);
    l = std::clamp(l, 0.0f, 1.0f);
    auto hue2rgb = [](float p, float q, float t) {
        if (t < 0.0f) t += 1.0f;
        if (t > 1.0f) t -= 1.0f;
        if (t < 1.0f / 6.0f) return p + (q - p) * 6.0f * t;
        if (t < 0.5f) return q;
        if (t < 2.0f / 3.0f) return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
        return p;
    };
    float r, g, b;
    if (s < 0.001f) {
        r = g = b = l;
    } else {
        float q = l < 0.5f ? l * (1.0f + s) : l + s - l * s;
        float p = 2.0f * l - q;
        r = hue2rgb(p, q, h + 1.0f / 3.0f);
        g = hue2rgb(p, q, h);
        b = hue2rgb(p, q, h - 1.0f / 3.0f);
    }
    return 0xFF000000u |
           ((uint32_t)std::clamp((int)std::lround(r * 255.0f), 0, 255) << 16) |
           ((uint32_t)std::clamp((int)std::lround(g * 255.0f), 0, 255) << 8) |
           (uint32_t)std::clamp((int)std::lround(b * 255.0f), 0, 255);
}

static void rgbToHsl(uint8_t r8, uint8_t g8, uint8_t b8, float& h, float& s, float& l) {
    float r = r8 / 255.0f, g = g8 / 255.0f, b = b8 / 255.0f;
    float mx = std::max({r, g, b}), mn = std::min({r, g, b});
    l = (mx + mn) * 0.5f;
    if (mx == mn) { h = 0.0f; s = 0.0f; return; }
    float d = mx - mn;
    s = l > 0.5f ? d / (2.0f - mx - mn) : d / (mx + mn);
    if (mx == r) h = (g - b) / d + (g < b ? 6.0f : 0.0f);
    else if (mx == g) h = (b - r) / d + 2.0f;
    else h = (r - g) / d + 4.0f;
    h /= 6.0f;
}

static float srgbRelLuminance(uint32_t argb) {
    auto lin = [](uint8_t c8) {
        float c = c8 / 255.0f;
        return (c <= 0.04045f) ? (c / 12.92f) : std::pow((c + 0.055f) / 1.055f, 2.4f);
    };
    float r = lin((uint8_t)((argb >> 16) & 0xFF));
    float g = lin((uint8_t)((argb >> 8) & 0xFF));
    float b = lin((uint8_t)(argb & 0xFF));
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

static uint32_t hslWithBoundedLuminance(float h, float s, float lInit, float minY, float maxY) {
    float l = std::clamp(lInit, 0.03f, 0.72f);
    uint32_t col = hslToArgb(h, s, l);
    float y = srgbRelLuminance(col);
    if (y >= minY && y <= maxY) return col;
    float lo = (y < minY) ? l : 0.03f;
    float hi = (y > maxY) ? l : 0.72f;
    float target = (y < minY) ? minY : maxY;
    for (int it = 0; it < 14; it++) {
        float mid = 0.5f * (lo + hi);
        uint32_t mc = hslToArgb(h, s, mid);
        if (srgbRelLuminance(mc) < target) lo = mid;
        else hi = mid;
    }
    return hslToArgb(h, s, 0.5f * (lo + hi));
}

static bool extractAlbumGradient(const std::vector<uint8_t>& imgBytes, uint32_t outColors[4]) {
    if (imgBytes.empty()) return false;
    ComPtr<IWICImagingFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac)))) return false;
    ComPtr<IWICStream> stream;
    if (FAILED(fac->CreateStream(&stream))) return false;
    if (FAILED(stream->InitializeFromMemory((BYTE*)imgBytes.data(), (DWORD)imgBytes.size()))) return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(fac->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(fac->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(fac->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(conv.Get(), 32, 32, WICBitmapInterpolationModeFant))) {
        return false;
    }
    uint8_t px[32 * 32 * 4]{};
    if (FAILED(scaler->CopyPixels(nullptr, 32 * 4, sizeof(px), px))) return false;

    struct Bin { float weight = 0, sumH = 0, sumS = 0, sumL = 0; };
    Bin bins[18]{};
    float avgR = 0, avgG = 0, avgB = 0;
    int opaqueCount = 0;
    for (int i = 0; i < 32 * 32; i++) {
        uint8_t b = px[i * 4 + 0], g = px[i * 4 + 1], r = px[i * 4 + 2], a = px[i * 4 + 3];
        if (a < 128) continue;
        avgR += r; avgG += g; avgB += b;
        opaqueCount++;
        float h, s, l;
        rgbToHsl(r, g, b, h, s, l);
        if (l < 0.06f || l > 0.94f) continue;
        float chroma = (float)(std::max({r, g, b}) - std::min({r, g, b})) / 255.0f;
        float midWeight = std::sin(3.14159265f * l);
        float w = (0.12f + chroma * 2.6f) * (0.25f + 0.75f * midWeight);
        int bi = ((int)std::floor(h * 18.0f)) % 18;
        if (bi < 0) bi += 18;
        bins[bi].weight += w;
        bins[bi].sumH += h * w;
        bins[bi].sumS += s * w;
        bins[bi].sumL += l * w;
    }
    int best1 = 0, best2 = -1;
    for (int i = 1; i < 18; i++) {
        if (bins[i].weight > bins[best1].weight) best1 = i;
    }
    float minSecondaryW = std::max(1.0f, bins[best1].weight * 0.08f);
    for (int i = 0; i < 18; i++) {
        int dist = std::min(std::abs(i - best1), 18 - std::abs(i - best1));
        if (dist >= 3 && bins[i].weight >= minSecondaryW) {
            if (best2 < 0 || bins[i].weight > bins[best2].weight) best2 = i;
        }
    }
    float h1 = 0.0f, s1 = 0.0f, l1 = 0.25f;
    if (bins[best1].weight > 0.1f) {
        h1 = bins[best1].sumH / bins[best1].weight;
        s1 = bins[best1].sumS / bins[best1].weight;
        l1 = bins[best1].sumL / bins[best1].weight;
    } else if (opaqueCount > 0) {
        rgbToHsl((uint8_t)(avgR / opaqueCount), (uint8_t)(avgG / opaqueCount), (uint8_t)(avgB / opaqueCount), h1, s1, l1);
    }
    float h2 = (best2 >= 0) ? (bins[best2].sumH / bins[best2].weight) : (h1 + 0.08f);
    float s2 = (best2 >= 0) ? (bins[best2].sumS / bins[best2].weight) : s1;

    float sat1 = (s1 < 0.08f) ? (s1 * 0.6f) : std::clamp(s1 * 1.15f, 0.45f, 0.85f);
    float sat2 = (s2 < 0.08f) ? (s2 * 0.6f) : std::clamp(s2 * 1.10f, 0.40f, 0.82f);
    outColors[0] = hslWithBoundedLuminance(h1, sat1 * 0.80f, 0.08f, 0.008f, 0.025f);                      // deep base
    outColors[1] = hslWithBoundedLuminance(h1, sat1, std::clamp(l1, 0.20f, 0.42f), 0.065f, 0.135f);        // primary orb
    outColors[2] = hslWithBoundedLuminance(h2, sat2, std::clamp(l1 * 0.90f, 0.18f, 0.36f), 0.055f, 0.115f);// secondary orb
    outColors[3] = hslWithBoundedLuminance(h1 + 0.04f, sat1 * 0.85f, 0.14f, 0.025f, 0.055f);               // shadow orb
    return true;
}

static size_t utf8SafeTruncateLen(const std::string& s, size_t maxBytes) {
    if (s.size() <= maxBytes) return s.size();
    size_t n = maxBytes;
    while (n > 0 && (((unsigned char)s[n] & 0xC0u) == 0x80u)) {
        --n;
    }
    return n;
}

static std::string winrtToUtf8(winrt::hstring const& hs) {
    if (hs.empty()) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, hs.data(), (int)hs.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n > 0 ? n : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, hs.data(), (int)hs.size(), r.data(), n, nullptr, nullptr);
    return r;
}

// Decode any WIC-supported image, scale aspect-preserving to <= 512px, and encode as JPEG (q=0.90).
static bool normalizeAlbumArtJpeg(const std::vector<uint8_t>& rawBytes, std::vector<uint8_t>& outJpeg) {
    outJpeg.clear();
    if (rawBytes.empty()) return false;
    ComPtr<IWICImagingFactory> fac;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&fac))) || !fac) return false;
    ComPtr<IWICStream> inStream;
    if (FAILED(fac->CreateStream(&inStream)) ||
        FAILED(inStream->InitializeFromMemory((BYTE*)rawBytes.data(), (DWORD)rawBytes.size()))) {
        return false;
    }
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(fac->CreateDecoderFromStream(inStream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec)) || !dec) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame)) || !frame) return false;
    UINT srcW = 0, srcH = 0;
    if (FAILED(frame->GetSize(&srcW, &srcH)) || srcW == 0 || srcH == 0) return false;

    ComPtr<IWICFormatConverter> conv32;
    if (FAILED(fac->CreateFormatConverter(&conv32)) ||
        FAILED(conv32->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    ComPtr<IWICBitmapSource> src = conv32;
    UINT dstW = srcW, dstH = srcH;
    if (srcW > 512 || srcH > 512) {
        if (srcW >= srcH) {
            dstW = 512;
            dstH = std::max<UINT>(1, (UINT)std::lround((double)srcH * 512.0 / (double)srcW));
        } else {
            dstH = 512;
            dstW = std::max<UINT>(1, (UINT)std::lround((double)srcW * 512.0 / (double)srcH));
        }
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(fac->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(conv32.Get(), dstW, dstH, WICBitmapInterpolationModeHighQualityCubic))) {
            return false;
        }
        src = scaler;
    }

    ComPtr<IWICFormatConverter> conv24;
    if (FAILED(fac->CreateFormatConverter(&conv24)) ||
        FAILED(conv24->Initialize(src.Get(), GUID_WICPixelFormat24bppBGR, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }

    ComPtr<IStream> memStream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &memStream)) || !memStream) return false;
    ComPtr<IWICStream> wicStream;
    if (FAILED(fac->CreateStream(&wicStream)) || FAILED(wicStream->InitializeFromIStream(memStream.Get()))) return false;
    ComPtr<IWICBitmapEncoder> enc;
    if (FAILED(fac->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &enc)) ||
        FAILED(enc->Initialize(wicStream.Get(), WICBitmapEncoderNoCache))) {
        return false;
    }
    ComPtr<IWICBitmapFrameEncode> outFrame;
    ComPtr<IPropertyBag2> propsBag;
    if (FAILED(enc->CreateNewFrame(&outFrame, &propsBag)) || !outFrame) return false;
    if (propsBag) {
        PROPBAG2 pb{};
        pb.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_R4;
        v.fltVal = 0.90f;
        propsBag->Write(1, &pb, &v);
    }
    if (FAILED(outFrame->Initialize(propsBag.Get()))) return false;
    if (FAILED(outFrame->SetSize(dstW, dstH))) return false;
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    if (FAILED(outFrame->SetPixelFormat(&pf))) return false;
    if (FAILED(outFrame->WriteSource(conv24.Get(), nullptr)) ||
        FAILED(outFrame->Commit()) ||
        FAILED(enc->Commit())) {
        return false;
    }
    STATSTG st{};
    if (FAILED(memStream->Stat(&st, STATFLAG_NONAME))) return false;
    size_t n = (size_t)st.cbSize.QuadPart;
    if (n == 0 || n > 900 * 1024) return false;
    HGLOBAL hg = nullptr;
    if (FAILED(GetHGlobalFromStream(memStream.Get(), &hg)) || !hg) return false;
    void* p = GlobalLock(hg);
    if (!p) return false;
    outJpeg.assign((const uint8_t*)p, (const uint8_t*)p + n);
    GlobalUnlock(hg);
    return !outJpeg.empty();
}

static bool readSmtcThumbnailBytes(winrt::Windows::Storage::Streams::IRandomAccessStreamReference const& thumbRef,
                                   std::vector<uint8_t>& outRaw) {
    outRaw.clear();
    if (!thumbRef) return false;
    try {
        auto strm = thumbRef.OpenReadAsync().get();
        if (!strm) return false;
        uint64_t sz = strm.Size();
        constexpr uint64_t kMaxBytes = 8ULL * 1024ULL * 1024ULL;
        if (sz > kMaxBytes) {
            try { strm.Close(); } catch (...) {}
            return false;
        }
        uint64_t target = (sz > 0) ? sz : kMaxBytes;
        auto inp = strm.GetInputStreamAt(0);
        winrt::Windows::Storage::Streams::DataReader dr(inp);
        constexpr uint32_t kChunk = 65536u;
        while (outRaw.size() < target) {
            uint32_t ask = (uint32_t)std::min<uint64_t>(kChunk, target - outRaw.size());
            uint32_t loaded = dr.LoadAsync(ask).get();
            uint32_t avail = dr.UnconsumedBufferLength();
            if (avail > 0) {
                std::vector<uint8_t> chunk(avail);
                dr.ReadBytes(chunk);
                outRaw.insert(outRaw.end(), chunk.begin(), chunk.end());
            }
            if (loaded == 0 && avail == 0) break;
            if (sz == 0 && loaded < ask) break;
        }
        try { dr.Close(); } catch (...) {}
        try { strm.Close(); } catch (...) {}
        return !outRaw.empty();
    } catch (...) {
        outRaw.clear();
        return false;
    }
}

static bool winHttpGetBytes(const std::wstring& host, const std::wstring& pathAndQuery, size_t maxBytes, std::vector<uint8_t>& out) {
    out.clear();
    if (host.empty() || pathAndQuery.empty()) return false;
    HINTERNET hSession = WinHttpOpen(L"Limitless/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) return false;
    WinHttpSetTimeouts(hSession, 2000, 2500, 2500, 3000);
    bool ok = false;
    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (hConnect) {
        HINTERNET hReq = WinHttpOpenRequest(hConnect, L"GET", pathAndQuery.c_str(), nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
        if (hReq) {
            if (WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(hReq, nullptr)) {
                DWORD status = 0, stSz = sizeof(status);
                if (WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &stSz, WINHTTP_NO_HEADER_INDEX) &&
                    status >= 200 && status < 300) {
                    for (;;) {
                        DWORD avail = 0;
                        if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
                        if (avail == 0) { ok = !out.empty(); break; }
                        if (out.size() + avail > maxBytes) break;
                        size_t oldSz = out.size();
                        out.resize(oldSz + avail);
                        DWORD got = 0;
                        if (!WinHttpReadData(hReq, out.data() + oldSz, avail, &got)) { out.clear(); break; }
                        out.resize(oldSz + got);
                        if (got == 0) { ok = !out.empty(); break; }
                    }
                }
            }
            WinHttpCloseHandle(hReq);
        }
        WinHttpCloseHandle(hConnect);
    }
    WinHttpCloseHandle(hSession);
    if (!ok) out.clear();
    return ok;
}

static std::string urlEncodeUtf8(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 2);
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back((char)c);
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

static void appendCodepointUtf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7Fu) {
        out.push_back((char)cp);
    } else if (cp <= 0x7FFu) {
        out.push_back((char)(0xC0u | (cp >> 6)));
        out.push_back((char)(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back((char)(0xE0u | (cp >> 12)));
        out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back((char)(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back((char)(0xF0u | (cp >> 18)));
        out.push_back((char)(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back((char)(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back((char)(0x80u | (cp & 0x3Fu)));
    }
}

static bool parseJsonStringLit(const std::string& j, size_t& i, std::string& out) {
    if (i >= j.size() || j[i] != '"') return false;
    ++i;
    out.clear();
    auto hexVal = [](char ch) -> int {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
        if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
        return -1;
    };
    auto parseHex4 = [&](size_t pos, uint32_t& val) -> bool {
        if (pos + 4 > j.size()) return false;
        val = 0;
        for (int k = 0; k < 4; k++) {
            int h = hexVal(j[pos + k]);
            if (h < 0) return false;
            val = (val << 4) | (uint32_t)h;
        }
        return true;
    };
    while (i < j.size()) {
        char c = j[i++];
        if (c == '"') return true;
        if (c == '\\') {
            if (i >= j.size()) return false;
            char esc = j[i++];
            switch (esc) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    uint32_t u1 = 0;
                    if (!parseHex4(i, u1)) return false;
                    i += 4;
                    if (u1 >= 0xD800u && u1 <= 0xDBFFu && i + 6 <= j.size() && j[i] == '\\' && j[i + 1] == 'u') {
                        uint32_t u2 = 0;
                        if (parseHex4(i + 2, u2) && u2 >= 0xDC00u && u2 <= 0xDFFFu) {
                            i += 6;
                            uint32_t cp = 0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
                            appendCodepointUtf8(cp, out);
                            break;
                        }
                    }
                    appendCodepointUtf8(u1, out);
                    break;
                }
                default: out.push_back(esc); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return false;
}

static void skipJsonValue(const std::string& j, size_t& i) {
    auto ws = [&]() { while (i < j.size() && (j[i] == ' ' || j[i] == '\t' || j[i] == '\r' || j[i] == '\n')) ++i; };
    ws();
    if (i >= j.size()) return;
    char c = j[i];
    if (c == '"') {
        std::string dummy;
        parseJsonStringLit(j, i, dummy);
    } else if (c == '{' || c == '[') {
        char closeC = (c == '{') ? '}' : ']';
        int depth = 0;
        while (i < j.size()) {
            char ch = j[i];
            if (ch == '"') {
                std::string dummy;
                if (!parseJsonStringLit(j, i, dummy)) break;
                continue;
            }
            if (ch == c) depth++;
            else if (ch == closeC) { depth--; if (depth == 0) { ++i; break; } }
            ++i;
        }
    } else {
        while (i < j.size() && j[i] != ',' && j[i] != '}' && j[i] != ']') ++i;
    }
}

struct ItunesCand {
    std::string trackName;
    std::string artistName;
    std::string collectionName;
    std::string artworkUrl100;
};

static std::vector<ItunesCand> parseItunesResults(const std::string& json) {
    std::vector<ItunesCand> out;
    size_t pos = json.find("\"results\"");
    if (pos == std::string::npos) return out;
    pos = json.find('[', pos);
    if (pos == std::string::npos) return out;
    size_t i = pos + 1;
    auto ws = [&]() { while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i; };
    while (i < json.size()) {
        ws();
        if (i >= json.size() || json[i] == ']') break;
        if (json[i] == ',') { ++i; continue; }
        if (json[i] != '{') { skipJsonValue(json, i); continue; }
        ++i;
        ItunesCand cand;
        while (i < json.size()) {
            ws();
            if (i >= json.size()) break;
            if (json[i] == '}') { ++i; break; }
            if (json[i] == ',') { ++i; continue; }
            std::string key;
            if (!parseJsonStringLit(json, i, key)) break;
            ws();
            if (i >= json.size() || json[i] != ':') break;
            ++i; ws();
            if (i < json.size() && json[i] == '"') {
                std::string val;
                if (!parseJsonStringLit(json, i, val)) break;
                if (key == "trackName") cand.trackName = std::move(val);
                else if (key == "artistName") cand.artistName = std::move(val);
                else if (key == "collectionName") cand.collectionName = std::move(val);
                else if (key == "artworkUrl100") cand.artworkUrl100 = std::move(val);
            } else {
                skipJsonValue(json, i);
            }
        }
        if (!cand.artworkUrl100.empty()) out.push_back(std::move(cand));
    }
    return out;
}

static std::string normalizeMatchText(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        if (c < 0x80u) {
            if (std::isalnum(c)) out.push_back((char)std::tolower(c));
        } else {
            out.push_back((char)c);
        }
    }
    return out;
}

static std::string stripTrackSuffixes(const std::string& s) {
    std::string out = s;
    auto trimEnd = [&]() {
        while (!out.empty() && (out.back() == ' ' || out.back() == '\t')) out.pop_back();
    };
    trimEnd();
    size_t dash = out.find(" - ");
    if (dash != std::string::npos && dash >= 2) out.resize(dash);
    size_t p1 = out.find('(');
    if (p1 != std::string::npos && p1 >= 2) out.resize(p1);
    size_t p2 = out.find('[');
    if (p2 != std::string::npos && p2 >= 2) out.resize(p2);
    trimEnd();
    return out;
}

static bool splitHttpsUrl(const std::string& url, std::wstring& hostW, std::wstring& pathW) {
    const std::string prefix = "https://";
    if (url.rfind(prefix, 0) != 0) return false;
    size_t slash = url.find('/', prefix.size());
    if (slash == std::string::npos) return false;
    std::string h = url.substr(prefix.size(), slash - prefix.size());
    std::string p = url.substr(slash);
    if (h.empty() || p.empty()) return false;
    auto toW = [](const std::string& a) {
        int n = MultiByteToWideChar(CP_UTF8, 0, a.data(), (int)a.size(), nullptr, 0);
        std::wstring w(n > 0 ? n : 0, L'\0');
        if (n > 0) MultiByteToWideChar(CP_UTF8, 0, a.data(), (int)a.size(), w.data(), n);
        return w;
    };
    hostW = toW(h);
    pathW = toW(p);
    return !hostW.empty() && !pathW.empty();
}

static bool fetchItunesArtwork(const std::string& title, const std::string& artist, const std::string& album,
                               std::vector<uint8_t>& outRawBytes) {
    outRawBytes.clear();
    if (title.empty() && artist.empty()) return false;
    const std::string nTitle = normalizeMatchText(title);
    const std::string nArtist = normalizeMatchText(artist);
    const std::string nAlbum = normalizeMatchText(album);
    const std::string nTitleClean = normalizeMatchText(stripTrackSuffixes(title));

    auto scoreCand = [&](const ItunesCand& c) -> int {
        int sc = 0;
        std::string ct = normalizeMatchText(c.trackName);
        std::string ca = normalizeMatchText(c.artistName);
        std::string cl = normalizeMatchText(c.collectionName);
        if (!nTitle.empty() && !ct.empty()) {
            if (ct == nTitle) sc += 50;
            else if (!nTitleClean.empty() && ct == nTitleClean) sc += 45;
            else if (ct.find(nTitle) != std::string::npos || nTitle.find(ct) != std::string::npos) sc += 25;
            else if (!nTitleClean.empty() && (ct.find(nTitleClean) != std::string::npos || nTitleClean.find(ct) != std::string::npos)) sc += 20;
        }
        if (!nArtist.empty() && !ca.empty()) {
            if (ca == nArtist) sc += 40;
            else if (ca.find(nArtist) != std::string::npos || nArtist.find(ca) != std::string::npos) sc += 22;
        }
        if (!nAlbum.empty() && !cl.empty()) {
            if (cl == nAlbum) sc += 35;
            else if (cl.find(nAlbum) != std::string::npos || nAlbum.find(cl) != std::string::npos) sc += 15;
        }
        return sc;
    };

    auto runQuery = [&](const std::string& term, std::vector<ItunesCand>& cands) {
        if (term.empty()) return;
        std::string pathA = "/search?term=" + urlEncodeUtf8(term) + "&media=music&entity=song&limit=6";
        std::wstring pathW(pathA.begin(), pathA.end());
        std::vector<uint8_t> body;
        if (!winHttpGetBytes(L"itunes.apple.com", pathW, 256 * 1024, body)) return;
        std::string json(body.begin(), body.end());
        cands = parseItunesResults(json);
    };

    std::vector<ItunesCand> cands;
    runQuery(artist + " " + title, cands);
    int bestIdx = -1, bestScore = -1;
    for (int i = 0; i < (int)cands.size(); i++) {
        int sc = scoreCand(cands[i]);
        if (sc > bestScore) { bestScore = sc; bestIdx = i; }
    }
    if (bestScore < 45) {
        std::string cleanT = stripTrackSuffixes(title);
        if (!cleanT.empty() && cleanT != title) {
            std::vector<ItunesCand> cands2;
            runQuery(artist + " " + cleanT, cands2);
            for (int i = 0; i < (int)cands2.size(); i++) {
                int sc = scoreCand(cands2[i]);
                if (sc > bestScore) { bestScore = sc; bestIdx = (int)cands.size() + i; }
            }
            cands.insert(cands.end(), cands2.begin(), cands2.end());
        }
    }
    if (bestIdx < 0 || bestScore < 45 || bestIdx >= (int)cands.size()) return false;

    const std::string baseUrl = cands[bestIdx].artworkUrl100;
    std::vector<std::string> urls;
    auto pushReplaced = [&](const char* szTag) {
        std::string u = baseUrl;
        size_t pos = u.find("100x100bb");
        if (pos != std::string::npos) {
            u.replace(pos, 9, szTag);
            urls.push_back(std::move(u));
        }
    };
    pushReplaced("512x512bb");
    pushReplaced("600x600bb");
    urls.push_back(baseUrl);

    for (const auto& u : urls) {
        std::wstring hostW, pathW;
        if (splitHttpsUrl(u, hostW, pathW) && winHttpGetBytes(hostW, pathW, 4 * 1024 * 1024, outRawBytes)) {
            return true;
        }
    }
    return false;
}

struct SpotifyArtEntry {
    std::string key;
    bool found = false;
    std::vector<uint8_t> jpeg;
    uint32_t cols[4]{0xFF140609u, 0xFF72212Bu, 0xFF962D38u, 0xFF421218u};
    uint64_t stampMs = 0;
};

class SpotifyArtCache {
public:
    static constexpr size_t kMaxEntries = 24;
    bool lookup(const std::string& key, SpotifyArtEntry& out) {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->key == key) {
                if (!it->found && GetTickCount64() - it->stampMs > 60000ULL) {
                    entries_.erase(it);
                    return false;
                }
                out = *it;
                if (it != entries_.begin()) {
                    entries_.splice(entries_.begin(), entries_, it);
                }
                return true;
            }
        }
        return false;
    }
    void put(const SpotifyArtEntry& e) {
        std::lock_guard<std::mutex> lk(mu_);
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->key == e.key) {
                *it = e;
                entries_.splice(entries_.begin(), entries_, it);
                return;
            }
        }
        entries_.push_front(e);
        if (entries_.size() > kMaxEntries) entries_.pop_back();
    }
private:
    std::mutex mu_;
    std::list<SpotifyArtEntry> entries_;
};

static SpotifyArtCache g_spotifyArtCache;

struct SpotifyArtAsync {
    std::mutex mu;
    std::condition_variable cv;
    bool stop = false;
    bool hasJob = false;
    uint64_t jobGen = 0;
    std::string key, title, artist, album;
    std::string inFlightKey;
    std::string completedKey;
    bool hasCompleted = false;
    SpotifyArtEntry completedEntry;
    std::thread th;

    void start() {
        stop = false;
        hasJob = false;
        hasCompleted = false;
        inFlightKey.clear();
        completedKey.clear();
        th = std::thread([this]() { run(); });
    }

    void stopAndJoin() {
        {
            std::lock_guard<std::mutex> lk(mu);
            stop = true;
            hasJob = false;
        }
        cv.notify_all();
        if (th.joinable()) th.join();
    }

    bool enqueueIfNeeded(uint64_t gen, const std::string& k, const std::string& t, const std::string& a, const std::string& al) {
        std::lock_guard<std::mutex> lk(mu);
        if (stop || inFlightKey == k || (hasJob && key == k)) return false;
        jobGen = gen;
        key = k; title = t; artist = a; album = al;
        hasJob = true;
        cv.notify_one();
        return true;
    }

    bool takeCompleted(const std::string& expectedKey, SpotifyArtEntry& out) {
        std::lock_guard<std::mutex> lk(mu);
        if (!hasCompleted || completedKey != expectedKey) return false;
        out = std::move(completedEntry);
        hasCompleted = false;
        completedKey.clear();
        return true;
    }

private:
    void run() {
        setCurrentThreadName(L"SpotifyArtHttp");
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        for (;;) {
            uint64_t gen = 0;
            std::string k, t, a, al;
            {
                std::unique_lock<std::mutex> lk(mu);
                cv.wait(lk, [&]() { return stop || hasJob; });
                if (stop) break;
                gen = jobGen; k = key; t = title; a = artist; al = album;
                hasJob = false;
                inFlightKey = k;
            }
            SpotifyArtEntry e;
            e.key = k;
            e.stampMs = GetTickCount64();
            std::vector<uint8_t> raw;
            if (fetchItunesArtwork(t, a, al, raw)) {
                std::vector<uint8_t> jpeg;
                uint32_t cols[4]{};
                if (normalizeAlbumArtJpeg(raw, jpeg) && extractAlbumGradient(jpeg, cols)) {
                    e.found = true;
                    e.jpeg = std::move(jpeg);
                    for (int i = 0; i < 4; i++) e.cols[i] = cols[i];
                }
            }
            g_spotifyArtCache.put(e);
            {
                std::lock_guard<std::mutex> lk(mu);
                inFlightKey.clear();
                if (!stop && gen == jobGen) {
                    completedKey = k;
                    completedEntry = std::move(e);
                    hasCompleted = true;
                }
            }
            if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv);
        }
        CoUninitialize();
    }
};

static DWORD findSpotifyAudioSessionPidAndMeter(ComPtr<IAudioMeterInformation>& outMeter) {
    outMeter.Reset();
    ComPtr<IMMDeviceEnumerator> en;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&en))) || !en) return 0;
    ComPtr<IMMDevice> dev;
    if (FAILED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) || !dev) return 0;
    ComPtr<IAudioSessionManager2> mgr;
    if (FAILED(dev->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, (void**)&mgr)) || !mgr) return 0;
    ComPtr<IAudioSessionEnumerator> se;
    if (FAILED(mgr->GetSessionEnumerator(&se)) || !se) return 0;
    int count = 0;
    if (FAILED(se->GetCount(&count)) || count <= 0) return 0;
    DWORD fallbackPid = 0;
    ComPtr<IAudioMeterInformation> fallbackMeter;
    for (int i = 0; i < count; i++) {
        ComPtr<IAudioSessionControl> ctl;
        if (FAILED(se->GetSession(i, &ctl)) || !ctl) continue;
        AudioSessionState st = AudioSessionStateExpired;
        if (FAILED(ctl->GetState(&st)) || st == AudioSessionStateExpired) continue;
        ComPtr<IAudioSessionControl2> ctl2;
        if (FAILED(ctl.As(&ctl2)) || !ctl2) continue;
        DWORD pid = 0;
        if (FAILED(ctl2->GetProcessId(&pid)) || pid == 0) continue;
        std::string appLower;
        std::wstring fullW;
        if (!processInfoForPid(pid, appLower, fullW) || appLower != "spotify.exe") continue;
        ComPtr<IAudioMeterInformation> meter;
        ctl.As(&meter);
        if (st == AudioSessionStateActive) {
            outMeter = meter;
            return pid;
        }
        if (fallbackPid == 0) {
            fallbackPid = pid;
            fallbackMeter = meter;
        }
    }
    outMeter = fallbackMeter;
    return fallbackPid;
}

static bool openSpotifyProcessLoopback(DWORD spotifyPid, ComPtr<IAudioClient>& outClient, ComPtr<IAudioCaptureClient>& outCapture) {
    outClient.Reset();
    outCapture.Reset();
    if (!spotifyPid) return false;
    AUDIOCLIENT_ACTIVATION_PARAMS params{};
    params.ActivationType = AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK;
    params.ProcessLoopbackParams.TargetProcessId = spotifyPid;
    params.ProcessLoopbackParams.ProcessLoopbackMode = PROCESS_LOOPBACK_MODE_INCLUDE_TARGET_PROCESS_TREE;
    PROPVARIANT pv{};
    pv.vt = VT_BLOB;
    pv.blob.cbSize = sizeof(params);
    pv.blob.pBlobData = (BYTE*)&params;

    auto handler = Microsoft::WRL::Make<AudioActivateHandler>();
    if (!handler || !handler->done) return false;
    ComPtr<IActivateAudioInterfaceAsyncOperation> op;
    HRESULT hr = ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, __uuidof(IAudioClient),
                                             &pv, handler.Get(), &op);
    if (FAILED(hr)) return false;
    if (WaitForSingleObject(handler->done, 2500) != WAIT_OBJECT_0) return false;
    HRESULT ar = handler->hrResult;
    ComPtr<IUnknown> unk;
    unk.Attach(handler->result);
    handler->result = nullptr;
    if (FAILED(ar) || !unk) return false;
    ComPtr<IAudioClient> client;
    if (FAILED(unk.As(&client)) || !client) return false;

    WAVEFORMATEX wf{};
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 1;
    wf.nSamplesPerSec = 48000;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 2;
    wf.nAvgBytesPerSec = 48000 * 2;
    hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
                            AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
                            300000, 0, &wf, nullptr);
    if (FAILED(hr)) return false;
    ComPtr<IAudioCaptureClient> cap;
    if (FAILED(client->GetService(IID_PPV_ARGS(&cap))) || !cap) return false;
    if (FAILED(client->Start())) return false;
    outClient = client;
    outCapture = cap;
    return true;
}

static void spotifySpectrumThreadProc(std::atomic<bool>& specStop) {
    setCurrentThreadName(L"SpotifySpectrum");
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    constexpr int kFftN = 1024;
    constexpr float kSampleRate = 48000.0f;
    constexpr float kBinHz = kSampleRate / (float)kFftN; // 46.875 Hz
    std::vector<float> hann(kFftN);
    for (int i = 0; i < kFftN; i++) {
        hann[i] = 0.5f * (1.0f - std::cos(2.0f * 3.14159265f * (float)i / (float)(kFftN - 1)));
    }
    std::vector<float> ring(kFftN, 0.0f), re(kFftN, 0.0f), im(kFftN, 0.0f);
    int ringPos = 0;
    float smoothBands[24]{};
    float smoothBass = 0.0f;
    float agcEnv = 0.08f;

    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    ComPtr<IAudioMeterInformation> meterFallback;
    DWORD capturedPid = 0;
    bool usingMeterFallback = false;
    uint64_t lastWantedMs = 0;
    uint64_t lastRetryInitMs = 0;
    uint64_t lastSendUs = 0;

    auto releaseAudio = [&]() {
        if (client) {
            try { client->Stop(); } catch (...) {}
        }
        capture.Reset();
        client.Reset();
        meterFallback.Reset();
        capturedPid = 0;
        usingMeterFallback = false;
        std::fill(ring.begin(), ring.end(), 0.0f);
        ringPos = 0;
        std::fill(std::begin(smoothBands), std::end(smoothBands), 0.0f);
        smoothBass = 0.0f;
    };

    auto runFft = [&]() {
        for (int i = 0; i < kFftN; i++) {
            re[i] = ring[(ringPos + i) & (kFftN - 1)] * hann[i];
            im[i] = 0.0f;
        }
        for (int i = 1, j = 0; i < kFftN; i++) {
            int bit = kFftN >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) { std::swap(re[i], re[j]); std::swap(im[i], im[j]); }
        }
        for (int len = 2; len <= kFftN; len <<= 1) {
            float ang = -2.0f * 3.14159265f / (float)len;
            float wLenR = std::cos(ang), wLenI = std::sin(ang);
            for (int i = 0; i < kFftN; i += len) {
                float wR = 1.0f, wI = 0.0f;
                int half = len >> 1;
                for (int j = 0; j < half; j++) {
                    float uR = re[i + j], uI = im[i + j];
                    float vR = re[i + j + half] * wR - im[i + j + half] * wI;
                    float vI = re[i + j + half] * wI + im[i + j + half] * wR;
                    re[i + j] = uR + vR;
                    im[i + j] = uI + vI;
                    re[i + j + half] = uR - vR;
                    im[i + j + half] = uI - vI;
                    float nextWR = wR * wLenR - wI * wLenI;
                    wI = wR * wLenI + wI * wLenR;
                    wR = nextWR;
                }
            }
        }
    };

    while (!specStop.load() && g_app.running.load() && !g_ctrlStop.load()) {
        bool want = g_app.connected.load() && g_app.islandExpanded.load() && g_spotifyPlayingForSpec.load() && !g_liteActive.load();
        uint64_t nowMs = GetTickCount64();
        if (!want) {
            if ((client || usingMeterFallback) && lastWantedMs != 0 && (nowMs - lastWantedMs) >= 2000ULL) {
                releaseAudio();
                lastWantedMs = 0;
            }
            if (g_spotifySpecEv) {
                DWORD waitMs = (client || usingMeterFallback) ? 250u : INFINITE;
                WaitForSingleObject(g_spotifySpecEv, waitMs);
            } else {
                Sleep(100);
            }
            continue;
        }
        lastWantedMs = nowMs;

        if (!client && !usingMeterFallback && (nowMs - lastRetryInitMs >= 1000ULL)) {
            lastRetryInitMs = nowMs;
            ComPtr<IAudioMeterInformation> m;
            DWORD pid = findSpotifyAudioSessionPidAndMeter(m);
            if (pid != 0) {
                if (openSpotifyProcessLoopback(pid, client, capture)) {
                    capturedPid = pid;
                    usingMeterFallback = false;
                } else if (m) {
                    capturedPid = pid;
                    meterFallback = m;
                    usingMeterFallback = true;
                }
            }
        }

        if (capture) {
            UINT32 pkt = 0;
            HRESULT hr = capture->GetNextPacketSize(&pkt);
            if (FAILED(hr)) {
                releaseAudio();
            } else {
                while (pkt > 0) {
                    BYTE* data = nullptr;
                    UINT32 frames = 0;
                    DWORD flags = 0;
                    if (FAILED(capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr))) {
                        releaseAudio();
                        break;
                    }
                    bool silent = (flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0 || !data;
                    const int16_t* s16 = (const int16_t*)data;
                    for (UINT32 i = 0; i < frames; i++) {
                        ring[ringPos] = silent ? 0.0f : ((float)s16[i] / 32768.0f);
                        ringPos = (ringPos + 1) & (kFftN - 1);
                    }
                    capture->ReleaseBuffer(frames);
                    if (FAILED(capture->GetNextPacketSize(&pkt))) {
                        releaseAudio();
                        break;
                    }
                }
            }
        }

        uint64_t uNow = nowUs();
        if (uNow - lastSendUs >= 33000ULL) {
            lastSendUs = uNow;
            uint8_t outPkt[25]{};
            if (capture) {
                runFft();
                auto magAt = [&](int k) {
                    return std::sqrt(re[k] * re[k] + im[k] * im[k]) / (float)(kFftN * 0.25f);
                };
                float bassRaw = std::sqrt((magAt(1) * magAt(1) + magAt(2) * magAt(2) + magAt(3) * magAt(3)) / 3.0f);
                float bandRaw[24]{};
                float framePeak = bassRaw;
                for (int b = 0; b < 24; b++) {
                    float f0 = 60.0f * std::pow(12000.0f / 60.0f, (float)b / 24.0f);
                    float f1 = 60.0f * std::pow(12000.0f / 60.0f, (float)(b + 1) / 24.0f);
                    int k0 = std::clamp((int)std::floor(f0 / kBinHz), 1, kFftN / 2 - 1);
                    int k1 = std::clamp((int)std::ceil(f1 / kBinHz), k0, kFftN / 2 - 1);
                    float sumSq = 0.0f;
                    for (int k = k0; k <= k1; k++) {
                        float m = magAt(k);
                        sumSq += m * m;
                    }
                    float rms = std::sqrt(sumSq / (float)(k1 - k0 + 1)) * (1.0f + 0.035f * (float)b);
                    bandRaw[b] = rms;
                    if (rms > framePeak) framePeak = rms;
                }
                agcEnv = std::max(agcEnv * 0.992f, framePeak);
                float denom = std::max(agcEnv, 0.035f);
                auto normLog = [&](float v) {
                    if (framePeak < 0.0012f) return 0.0f;
                    float x = std::clamp(v / denom, 0.0f, 1.5f);
                    return std::clamp(std::log1p(x * 4.5f) / std::log1p(4.5f), 0.0f, 1.0f);
                };
                float bassT = normLog(bassRaw);
                smoothBass = (bassT > smoothBass) ? (smoothBass * 0.30f + bassT * 0.70f)
                                                  : (smoothBass * 0.72f + bassT * 0.28f);
                outPkt[0] = (uint8_t)std::clamp((int)std::lround(smoothBass * 255.0f), 0, 255);
                for (int b = 0; b < 24; b++) {
                    float bt = normLog(bandRaw[b]);
                    smoothBands[b] = (bt > smoothBands[b]) ? (smoothBands[b] * 0.30f + bt * 0.70f)
                                                           : (smoothBands[b] * 0.72f + bt * 0.28f);
                    outPkt[1 + b] = (uint8_t)std::clamp((int)std::lround(smoothBands[b] * 255.0f), 0, 255);
                }
                sendCtrl(26, outPkt, sizeof(outPkt));
            } else if (usingMeterFallback && meterFallback) {
                float pk = 0.0f;
                if (SUCCEEDED(meterFallback->GetPeakValue(&pk))) {
                    float v = std::clamp(pk, 0.0f, 1.0f);
                    smoothBass = (v > smoothBass) ? (smoothBass * 0.35f + v * 0.65f)
                                                  : (smoothBass * 0.75f + v * 0.25f);
                    outPkt[0] = (uint8_t)std::clamp((int)std::lround(smoothBass * 255.0f), 0, 255);
                    for (int b = 0; b < 24; b++) {
                        float falloff = 1.0f - 0.025f * (float)b;
                        outPkt[1 + b] = (uint8_t)std::clamp((int)std::lround(smoothBass * falloff * 255.0f), 0, 255);
                    }
                    sendCtrl(26, outPkt, sizeof(outPkt));
                } else {
                    releaseAudio();
                }
            }
        }
        if (g_spotifySpecEv) WaitForSingleObject(g_spotifySpecEv, 12);
        else Sleep(12);
    }

    releaseAudio();
    CoUninitialize();
}

static void spotifyColorThread() {
    setCurrentThreadName(L"SpotifyColor");
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {}

    SpotifyArtAsync artWorker;
    artWorker.start();
    std::atomic<bool> specStop{false};
    std::thread specThread([&]() { spotifySpectrumThreadProc(specStop); });

    winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager mgr{nullptr};
    winrt::event_token mgrSessTok{};
    bool hasMgrTok = false;
    winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession trackedSess{nullptr};
    winrt::event_token pbTok{}, mpTok{}, tlTok{};
    bool hasSessToks = false;

    auto revokeSessEvents = [&]() {
        if (hasSessToks && trackedSess) {
            try { trackedSess.PlaybackInfoChanged(pbTok); } catch (...) {}
            try { trackedSess.MediaPropertiesChanged(mpTok); } catch (...) {}
            try { trackedSess.TimelinePropertiesChanged(tlTok); } catch (...) {}
        }
        hasSessToks = false;
        trackedSess = nullptr;
    };
    auto revokeMgrEvents = [&]() {
        revokeSessEvents();
        if (hasMgrTok && mgr) {
            try { mgr.SessionsChanged(mgrSessTok); } catch (...) {}
        }
        hasMgrTok = false;
    };
    auto attachSessEvents = [&](winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession const& s) {
        if (trackedSess && s && trackedSess == s) return;
        revokeSessEvents();
        if (!s) return;
        try {
            trackedSess = s;
            pbTok = s.PlaybackInfoChanged([](auto const&, auto const&) { if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv); });
            mpTok = s.MediaPropertiesChanged([](auto const&, auto const&) { if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv); });
            tlTok = s.TimelinePropertiesChanged([](auto const&, auto const&) { if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv); });
            hasSessToks = true;
        } catch (...) {
            hasSessToks = false;
            trackedSess = nullptr;
        }
    };

    std::string lastTrackKey;
    std::string lastTitleSent, lastArtistSent;
    bool sentActive = false;
    bool sentGradientActive = false;
    bool artResolvedForTrack = false;
    uint64_t trackGen = 0;
    uint64_t artWaitStartMs = 0;
    uint8_t lastStateSent = 0;
    uint32_t lastPosSent = 0xFFFFFFFFu;
    uint32_t lastDurSent = 0xFFFFFFFFu;
    uint32_t lastPausedPosSec = 0;
    uint64_t lastMediaTickMs = 0;
    uint64_t pauseGraceStartMs = 0;

    auto sendGradientCtrl = [&](bool active, const uint32_t cols[4]) {
        uint8_t p[20]{};
        p[0] = active ? 1 : 0;
        if (active && cols) {
            for (int i = 0; i < 4; i++) putU32(p + 4 + i * 4, cols[i]);
        }
        sendCtrl(23, p, 20);
        sentGradientActive = active;
    };

    auto sendSpotifyMedia = [&](bool active, uint8_t playbackState, bool includeArt,
                                const std::string& title, const std::string& artist,
                                uint32_t posSec, uint8_t posTenths, uint32_t durSec,
                                const std::vector<uint8_t>& artBytes) {
        size_t tLenZ = utf8SafeTruncateLen(title, 256);
        size_t aLenZ = utf8SafeTruncateLen(artist, 256);
        uint16_t tLen = (uint16_t)tLenZ;
        uint16_t aLen = (uint16_t)aLenZ;
        size_t artLen = (includeArt && !artBytes.empty()) ? artBytes.size() : 0;
        std::vector<uint8_t> pkt(16 + tLen + aLen + artLen, 0);
        pkt[0] = active ? 1 : 0;
        pkt[1] = artLen > 0 ? 1 : 0;
        putU16(pkt.data() + 2, tLen);
        putU16(pkt.data() + 4, aLen);
        pkt[6] = playbackState;
        pkt[7] = (uint8_t)std::min<uint8_t>(posTenths, 9);
        putU32(pkt.data() + 8, posSec);
        putU32(pkt.data() + 12, durSec);
        if (tLen) memcpy(pkt.data() + 16, title.data(), tLen);
        if (aLen) memcpy(pkt.data() + 16 + tLen, artist.data(), aLen);
        if (artLen) memcpy(pkt.data() + 16 + tLen + aLen, artBytes.data(), artLen);
        sendCtrl(25, pkt.data(), (uint32_t)pkt.size());
    };

    using PbStatus = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionPlaybackStatus;

    while (g_app.running.load() && !g_ctrlStop.load()) {
        if (!g_app.connected.load() || g_liteActive.load()) { // Light mode has no music view
            if (g_spotifyPlayingForSpec.exchange(false) && g_spotifySpecEv) SetEvent(g_spotifySpecEv);
            if (sentActive && g_app.connected.load()) {
                if (sentGradientActive) sendGradientCtrl(false, nullptr);
                sendSpotifyMedia(false, 0, false, "", "", 0, 0, 0, {});
                sentActive = false;
                lastStateSent = 0;
                pauseGraceStartMs = 0;
                lastTrackKey.clear();
                artResolvedForTrack = false;
                revokeSessEvents();
            }
            if (g_spotifyWakeEv) WaitForSingleObject(g_spotifyWakeEv, g_app.connected.load() ? 1000 : 150);
            else Sleep(150);
            continue;
        }
        bool isPlayingNow = false;
        bool isPausedNow = false;
        try {
            if (!mgr) {
                mgr = winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSessionManager::RequestAsync().get();
                if (mgr) {
                    try {
                        mgrSessTok = mgr.SessionsChanged([](auto const&, auto const&) { if (g_spotifyWakeEv) SetEvent(g_spotifyWakeEv); });
                        hasMgrTok = true;
                    } catch (...) { hasMgrTok = false; }
                }
            }

            winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession chosen{nullptr};
            PbStatus chosenStatus = PbStatus::Closed;
            if (mgr) {
                auto sessions = mgr.GetSessions();
                winrt::Windows::Media::Control::GlobalSystemMediaTransportControlsSession fallback{nullptr};
                PbStatus fallbackStatus = PbStatus::Closed;
                for (auto const& s : sessions) {
                    auto appIdW = s.SourceAppUserModelId();
                    std::string appId;
                    for (wchar_t ch : appIdW) appId.push_back((char)std::tolower((unsigned char)(ch & 0xFF)));
                    if (appId.find("spotify") == std::string::npos) continue;
                    auto pb = s.GetPlaybackInfo();
                    PbStatus st = pb ? pb.PlaybackStatus() : PbStatus::Closed;
                    if (st == PbStatus::Playing) {
                        chosen = s;
                        chosenStatus = st;
                        break;
                    }
                    if (!fallback) {
                        fallback = s;
                        fallbackStatus = st;
                    }
                }
                if (!chosen && fallback) {
                    chosen = fallback;
                    chosenStatus = fallbackStatus;
                }
            }

            attachSessEvents(chosen);
            std::string trackKey, titleUtf8, artistUtf8, albumUtf8;
            uint32_t posSec = 0, durSec = 0;
            uint8_t posTenths = 0;
            bool isChangingNow = false;
            winrt::Windows::Storage::Streams::IRandomAccessStreamReference thumbRef{nullptr};

            if (chosen) {
                isPlayingNow = (chosenStatus == PbStatus::Playing);
                isPausedNow = (chosenStatus == PbStatus::Paused);
                isChangingNow = (chosenStatus == PbStatus::Changing || chosenStatus == PbStatus::Opened);
                if (isPlayingNow || (sentActive && (isPausedNow || isChangingNow))) {
                    auto pb = chosen.GetPlaybackInfo();
                    auto tl = chosen.GetTimelineProperties();
                    if (tl) {
                        int64_t startTicks = tl.StartTime().count();
                        int64_t endTicks = tl.EndTime().count();
                        int64_t rawPosTicks = tl.Position().count();
                        double durSecD = (double)std::max<int64_t>(0, endTicks - startTicks) / 10000000.0;
                        double posSecD = (double)std::max<int64_t>(0, rawPosTicks - startTicks) / 10000000.0;
                        if (isPlayingNow) {
                            double rate = 1.0;
                            if (pb) {
                                if (auto r = pb.PlaybackRate()) {
                                    double rv = r.Value();
                                    if (std::isfinite(rv) && rv > 0.0 && rv <= 4.0) rate = rv;
                                }
                            }
                            auto updTime = tl.LastUpdatedTime();
                            if (updTime.time_since_epoch().count() > 0) {
                                auto nowTp = winrt::clock::now();
                                if (nowTp > updTime) {
                                    double dtSec = std::chrono::duration<double>(nowTp - updTime).count();
                                    if (dtSec >= 0.0 && dtSec < 3600.0) posSecD += dtSec * rate;
                                }
                            }
                        }
                        if (durSecD > 0.0) posSecD = std::clamp(posSecD, 0.0, durSecD);
                        else if (posSecD < 0.0) posSecD = 0.0;
                        durSec = (uint32_t)std::floor(durSecD);
                        uint64_t posMs = (uint64_t)std::floor(posSecD * 1000.0);
                        if (durSec > 0 && posMs > (uint64_t)durSec * 1000ULL) posMs = (uint64_t)durSec * 1000ULL;
                        posSec = (uint32_t)(posMs / 1000ULL);
                        posTenths = (uint8_t)((posMs % 1000ULL) / 100ULL);
                    }
                    try {
                        auto props = chosen.TryGetMediaPropertiesAsync().get();
                        if (props) {
                            titleUtf8 = winrtToUtf8(props.Title());
                            artistUtf8 = winrtToUtf8(props.Artist());
                            albumUtf8 = winrtToUtf8(props.AlbumTitle());
                            if (!titleUtf8.empty() || !artistUtf8.empty()) {
                                trackKey = titleUtf8 + "|" + artistUtf8 + "|" + albumUtf8;
                            }
                            thumbRef = props.Thumbnail();
                        }
                    } catch (...) {}
                }
            }

            if (g_spotifyPlayingForSpec.exchange(isPlayingNow) != isPlayingNow && g_spotifySpecEv) {
                SetEvent(g_spotifySpecEv);
            }

            uint64_t nowMs = GetTickCount64();
            static bool prevIslandOpen = false;
            bool islandOpen = g_app.islandExpanded.load();
            bool justCollapsed = prevIslandOpen && !islandOpen;
            prevIslandOpen = islandOpen;
            if (isPlayingNow || (sentActive && (isPausedNow || isChangingNow))) {
                if (trackKey.empty() && sentActive) {
                    trackKey = lastTrackKey;
                    titleUtf8 = lastTitleSent;
                    artistUtf8 = lastArtistSent;
                }
                bool trackChanged = (!trackKey.empty() && trackKey != lastTrackKey);
                if (isPlayingNow || islandOpen) {
                    // Keep the paused music player visible for as long as the Island stays invoked.
                    pauseGraceStartMs = 0;
                } else if (justCollapsed) {
                    // Revoked while paused: drop to idle immediately so re-invoking shows Idle.
                    pauseGraceStartMs = nowMs - 1500ULL;
                } else if (isPausedNow) {
                    if (pauseGraceStartMs == 0 || trackChanged ||
                        std::llabs((int64_t)posSec - (int64_t)lastPausedPosSec) >= 1) {
                        pauseGraceStartMs = nowMs;
                    }
                    lastPausedPosSec = posSec;
                } else {
                    if (pauseGraceStartMs == 0) pauseGraceStartMs = nowMs;
                }

                if (sentActive && !isPlayingNow && !islandOpen && pauseGraceStartMs != 0 && (nowMs - pauseGraceStartMs >= 1500ULL)) {
                    if (sentGradientActive) sendGradientCtrl(false, nullptr);
                    sendSpotifyMedia(false, 0, false, "", "", 0, 0, 0, {});
                    sentActive = false;
                    lastStateSent = 0;
                    pauseGraceStartMs = 0;
                    lastTrackKey.clear();
                    lastTitleSent.clear();
                    lastArtistSent.clear();
                    artResolvedForTrack = false;
                    lastPosSent = 0xFFFFFFFFu;
                    lastDurSent = 0xFFFFFFFFu;
                    llog("spotify: paused/stopped >1.5s -> idle");
                } else if (!trackKey.empty()) {
                    uint8_t curState = isPlayingNow ? 1 : (isPausedNow ? 2 : (lastStateSent ? lastStateSent : 1));
                    if (!sentActive || trackChanged) {
                        trackGen++;
                        artResolvedForTrack = false;
                        artWaitStartMs = nowMs;
                        lastTrackKey = trackKey;
                        lastTitleSent = titleUtf8;
                        lastArtistSent = artistUtf8;
                        sentActive = true;
                        lastStateSent = curState;
                        lastPosSent = posSec;
                        lastDurSent = durSec;
                        lastMediaTickMs = nowMs;

                        SpotifyArtEntry cached;
                        if (g_spotifyArtCache.lookup(trackKey, cached)) {
                            artResolvedForTrack = true;
                            if (cached.found) {
                                sendGradientCtrl(true, cached.cols);
                                sendSpotifyMedia(true, curState, true, titleUtf8, artistUtf8, posSec, posTenths, durSec, cached.jpeg);
                                llog("spotify: sent cached gradient + art + media for \"" + trackKey + "\"");
                            } else {
                                if (sentGradientActive) sendGradientCtrl(false, nullptr);
                                sendSpotifyMedia(true, curState, false, titleUtf8, artistUtf8, posSec, posTenths, durSec, {});
                                llog("spotify: sent metadata only (cached miss) for \"" + trackKey + "\"");
                            }
                        } else {
                            std::vector<uint8_t> rawThumb, jpeg;
                            uint32_t cols[4]{};
                            if (readSmtcThumbnailBytes(thumbRef, rawThumb) &&
                                normalizeAlbumArtJpeg(rawThumb, jpeg) &&
                                extractAlbumGradient(jpeg, cols)) {
                                artResolvedForTrack = true;
                                SpotifyArtEntry e;
                                e.key = trackKey; e.found = true; e.jpeg = jpeg; e.stampMs = nowMs;
                                for (int i = 0; i < 4; i++) e.cols[i] = cols[i];
                                g_spotifyArtCache.put(e);
                                sendGradientCtrl(true, cols);
                                sendSpotifyMedia(true, curState, true, titleUtf8, artistUtf8, posSec, posTenths, durSec, jpeg);
                                llog("spotify: sent SMTC gradient + art (" + std::to_string(jpeg.size() / 1024) + "KB) for \"" + trackKey + "\"");
                            } else {
                                sendSpotifyMedia(true, curState, false, titleUtf8, artistUtf8, posSec, posTenths, durSec, {});
                                llog("spotify: sent metadata for \"" + trackKey + "\" (awaiting cover)");
                            }
                        }
                    } else {
                        if (!artResolvedForTrack) {
                            SpotifyArtEntry doneArt;
                            std::vector<uint8_t> rawThumb, jpeg;
                            uint32_t cols[4]{};
                            if (readSmtcThumbnailBytes(thumbRef, rawThumb) &&
                                normalizeAlbumArtJpeg(rawThumb, jpeg) &&
                                extractAlbumGradient(jpeg, cols)) {
                                artResolvedForTrack = true;
                                SpotifyArtEntry e;
                                e.key = trackKey; e.found = true; e.jpeg = jpeg; e.stampMs = nowMs;
                                for (int i = 0; i < 4; i++) e.cols[i] = cols[i];
                                g_spotifyArtCache.put(e);
                                sendGradientCtrl(true, cols);
                                sendSpotifyMedia(true, curState, true, titleUtf8, artistUtf8, posSec, posTenths, durSec, jpeg);
                                llog("spotify: sent delayed SMTC gradient + art (" + std::to_string(jpeg.size() / 1024) + "KB) for \"" + trackKey + "\"");
                            } else if (artWorker.takeCompleted(trackKey, doneArt)) {
                                artResolvedForTrack = true;
                                if (doneArt.found) {
                                    sendGradientCtrl(true, doneArt.cols);
                                    sendSpotifyMedia(true, curState, true, titleUtf8, artistUtf8, posSec, posTenths, durSec, doneArt.jpeg);
                                    llog("spotify: sent iTunes fallback gradient + art (" + std::to_string(doneArt.jpeg.size() / 1024) + "KB) for \"" + trackKey + "\"");
                                } else {
                                    if (sentGradientActive) sendGradientCtrl(false, nullptr);
                                    llog("spotify: no SMTC or iTunes cover for \"" + trackKey + "\" -> idle gradient");
                                }
                            } else if (nowMs - artWaitStartMs >= 350ULL) {
                                if (sentGradientActive && (nowMs - artWaitStartMs >= 2500ULL)) {
                                    sendGradientCtrl(false, nullptr);
                                }
                                artWorker.enqueueIfNeeded(trackGen, trackKey, titleUtf8, artistUtf8, albumUtf8);
                            }
                        }
                        if (curState != lastStateSent || posSec != lastPosSent || durSec != lastDurSent ||
                            (nowMs - lastMediaTickMs >= 1000ULL)) {
                            sendSpotifyMedia(true, curState, false, titleUtf8, artistUtf8, posSec, posTenths, durSec, {});
                            lastStateSent = curState;
                            lastPosSent = posSec;
                            lastDurSent = durSec;
                            lastMediaTickMs = nowMs;
                        }
                    }
                }
            } else if (sentActive) {
                if (pauseGraceStartMs == 0) {
                    pauseGraceStartMs = nowMs;
                } else if (nowMs - pauseGraceStartMs >= 1500ULL) {
                    if (sentGradientActive) sendGradientCtrl(false, nullptr);
                    sendSpotifyMedia(false, 0, false, "", "", 0, 0, 0, {});
                    sentActive = false;
                    lastStateSent = 0;
                    pauseGraceStartMs = 0;
                    lastTrackKey.clear();
                    lastTitleSent.clear();
                    lastArtistSent.clear();
                    artResolvedForTrack = false;
                    lastPosSent = 0xFFFFFFFFu;
                    lastDurSent = 0xFFFFFFFFu;
                    llog("spotify: session ended >1.5s -> idle");
                }
            }
        } catch (winrt::hresult_error const& e) {
            llog("spotify SMTC error: 0x" + [&]() { char b[16]; snprintf(b, sizeof(b), "%08lX", (unsigned long)e.code()); return std::string(b); }());
            revokeMgrEvents();
            mgr = nullptr;
        } catch (...) {
            revokeMgrEvents();
            mgr = nullptr;
        }

        if (!g_app.running.load() || g_ctrlStop.load()) break;
        DWORD waitMs = isPlayingNow ? 200u : (sentActive ? 120u : 500u);
        if (g_spotifyWakeEv) WaitForSingleObject(g_spotifyWakeEv, waitMs);
        else Sleep(waitMs);
    }

    if (g_spotifyPlayingForSpec.exchange(false) && g_spotifySpecEv) SetEvent(g_spotifySpecEv);
    specStop.store(true);
    if (g_spotifySpecEv) SetEvent(g_spotifySpecEv);
    if (specThread.joinable()) specThread.join();
    artWorker.stopAndJoin();
    revokeMgrEvents();
    mgr = nullptr;
}

