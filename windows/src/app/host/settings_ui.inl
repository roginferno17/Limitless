// Settings, Island pictures and their editors. Part of limitless.cpp, which includes it once.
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
static constexpr int kBtnIslandStyleDynamic = 127;
static constexpr int kBtnIslandStyleLimitless = 128;
static constexpr int kBtnPill1 = 129;
static constexpr int kBtnPill2 = 130;
static constexpr int kBtnAct1 = 131;
static constexpr int kBtnAct2 = 132;
static constexpr int kBtnAct3 = 133;
static constexpr int kBtnIslandOverlay = 134;
static constexpr int kBtnTabletSideLeft = 140;
static constexpr int kBtnTabletSideRight = 141;
static constexpr int kBtnKeybindFirst = 135;
static bool g_showSettings = false;
static int g_captureKb = -1;
static std::string g_kbDraft[KB_COUNT];
static std::string g_settingsMsg;
static bool g_settingsMsgOk = true;

static D2D1_RECT_F uiKeybindRowRect(float w, int i) {
    float top = 336.0f + i * 50.0f;
    return D2D1::RectF(40.0f, top, w - 40.0f, top + 44.0f);
}

static std::wstring pillImagePath(int idx) {
    wchar_t lad[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", lad, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH) ? (std::wstring(lad) + L"\\Limitless") : L".\\Limitless";
    CreateDirectoryW(dir.c_str(), nullptr);
    static const wchar_t* kNames[5] = {L"\\pill1.png", L"\\pill2.png", L"\\btn1.png", L"\\btn2.png", L"\\btn3.png"};
    return dir + kNames[std::clamp(idx, 0, 4)];
}

static bool hasCustomPillImage(int idx) {
    DWORD a = GetFileAttributesW(pillImagePath(idx).c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static void sendPillImage(int idx) {
    if (!g_app.connected.load()) return;
    int ci = std::clamp(idx, 0, 4);
    std::vector<uint8_t> bytes;
    std::wstring p = pillImagePath(ci);
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER sz{};
        if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart <= 4 * 1024 * 1024) {
            bytes.resize((size_t)sz.QuadPart);
            DWORD rd = 0;
            if (!ReadFile(h, bytes.data(), (DWORD)bytes.size(), &rd, nullptr) || rd != bytes.size()) bytes.clear();
        }
        CloseHandle(h);
    }
    std::vector<uint8_t> payload(4 + bytes.size(), 0);
    payload[0] = (uint8_t)ci;
    if (!bytes.empty()) memcpy(payload.data() + 4, bytes.data(), bytes.size());
    sendCtrl(22, payload.data(), (uint32_t)payload.size());
}

static std::wstring overlayImagePath() {
    wchar_t lad[MAX_PATH] = {};
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", lad, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH) ? (std::wstring(lad) + L"\\Limitless") : L".\\Limitless";
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\overlay.png";
}

static bool loadOverlayRect(float out[4]) {
    DWORD sz = 16, type = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"overlayRect", RRF_RT_REG_BINARY, &type, out, &sz) == ERROR_SUCCESS && sz == 16) {
        return out[2] > 0.005f && out[3] > 0.005f;
    }
    return false;
}

static void saveOverlayRect(const float r[4]) {
    RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Limitless", L"overlayRect", REG_BINARY, r, 16);
}

static bool hasCustomOverlayImage() {
    DWORD a = GetFileAttributesW(overlayImagePath().c_str());
    float r[4]{};
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) && loadOverlayRect(r);
}

static void sendIslandOverlay() {
    if (!g_app.connected.load()) return;
    float r[4]{};
    std::vector<uint8_t> bytes;
    if (loadOverlayRect(r)) {
        HANDLE h = CreateFileW(overlayImagePath().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER sz{};
            if (GetFileSizeEx(h, &sz) && sz.QuadPart > 0 && sz.QuadPart <= 4 * 1024 * 1024) {
                bytes.resize((size_t)sz.QuadPart);
                DWORD rd = 0;
                if (!ReadFile(h, bytes.data(), (DWORD)bytes.size(), &rd, nullptr) || rd != bytes.size()) bytes.clear();
            }
            CloseHandle(h);
        }
    }
    std::vector<uint8_t> payload(16 + bytes.size(), 0);
    memcpy(payload.data(), r, 16);
    if (!bytes.empty()) memcpy(payload.data() + 16, bytes.data(), bytes.size());
    sendCtrl(24, payload.data(), (uint32_t)payload.size());
}

static void clearIslandOverlay() {
    DeleteFileW(overlayImagePath().c_str());
    float z[4]{};
    saveOverlayRect(z);
    if (g_app.connected.load()) sendIslandOverlay();
}

void sendSavedPillImages() {
    for (int i = 0; i < 5; i++) {
        if (hasCustomPillImage(i)) sendPillImage(i);
    }
    if (hasCustomOverlayImage()) sendIslandOverlay();
}

static void clearPillImage(int idx) {
    DeleteFileW(pillImagePath(idx).c_str());
    if (g_app.connected.load()) sendPillImage(idx);
}

struct PillCropState {
    int pillIdx = 0;
    ComPtr<IWICImagingFactory> fac;
    ComPtr<IWICBitmapSource> srcBmp;
    UINT srcW = 0, srcH = 0;
    ComPtr<ID2D1HwndRenderTarget> rt;
    ComPtr<ID2D1Bitmap> d2dBmp;
    D2D1_RECT_F imgRect{};
    double cx = 0.5, cy = 0.5;
    double fracW = 0.85;
    double maxFracW = 1.0;
    // dragMode: 0=none, 1=pan, 2=TL, 3=TR, 4=BL, 5=BR
    int dragMode = 0;
    POINT dragStart{};
    double dragStartCx = 0.5, dragStartCy = 0.5, dragStartFracW = 0.85;
    double anchorX = 0.0, anchorY = 0.0;
    int hotBtn = 0;
    int hotZone = 0; // 0=none, 1=inside, 2=TL, 3=TR, 4=BL, 5=BR
    bool applied = false;
    bool done = false;
};

static int cropTargetW(int idx) { return (idx < 2) ? 1170 : 357; }
static int cropTargetH(int idx) { return (idx < 2) ? 284 : 279; }
static constexpr int kCropWinW = 900;
static constexpr int kCropWinH = 600;
static constexpr D2D1_RECT_F kCropCanvas{24.0f, 64.0f, 876.0f, 422.0f};
static constexpr D2D1_RECT_F kCropPreviewSwatch{24.0f, 438.0f, 544.0f, 524.0f};
static constexpr D2D1_RECT_F kCropBtnTgt[5] = {
    {436.0f, 16.0f, 518.0f, 48.0f},
    {526.0f, 16.0f, 608.0f, 48.0f},
    {616.0f, 16.0f, 698.0f, 48.0f},
    {706.0f, 16.0f, 788.0f, 48.0f},
    {796.0f, 16.0f, 876.0f, 48.0f}
};
static constexpr D2D1_RECT_F kCropBtnZoomOut{564.0f, 456.0f, 600.0f, 492.0f};
static constexpr D2D1_RECT_F kCropBtnZoomIn{672.0f, 456.0f, 708.0f, 492.0f};
static constexpr D2D1_RECT_F kCropBtnFit{720.0f, 456.0f, 784.0f, 492.0f};
static constexpr D2D1_RECT_F kCropBtnClear{796.0f, 456.0f, 876.0f, 492.0f};
static constexpr D2D1_RECT_F kCropBtnCancel{618.0f, 542.0f, 728.0f, 580.0f};
static constexpr D2D1_RECT_F kCropBtnApply{740.0f, 542.0f, 876.0f, 580.0f};

static double cropFracH(const PillCropState* st, double fw) {
    double imgAsp = (st->srcH > 0) ? ((double)st->srcW / (double)st->srcH) : 1.0;
    double pillAsp = (double)cropTargetW(st->pillIdx) / (double)cropTargetH(st->pillIdx);
    return fw * (imgAsp / pillAsp);
}

static void clampCropBox(PillCropState* st) {
    double imgAsp = (st->srcH > 0) ? ((double)st->srcW / (double)st->srcH) : 1.0;
    double pillAsp = (double)cropTargetW(st->pillIdx) / (double)cropTargetH(st->pillIdx);
    double maxFw = (pillAsp < imgAsp) ? (pillAsp / imgAsp) : 1.0;
    if (maxFw > 1.0) maxFw = 1.0;
    st->maxFracW = maxFw;
    double minFw = std::min(maxFw, 0.14);
    st->fracW = std::clamp(st->fracW, minFw, maxFw);
    double fh = cropFracH(st, st->fracW);
    double hw = st->fracW * 0.5;
    double hh = fh * 0.5;
    st->cx = std::clamp(st->cx, hw, 1.0 - hw);
    st->cy = std::clamp(st->cy, hh, 1.0 - hh);
}

static D2D1_RECT_F getCropScreenRectF(const PillCropState* st) {
    double fh = cropFracH(st, st->fracW);
    float iw = st->imgRect.right - st->imgRect.left;
    float ih = st->imgRect.bottom - st->imgRect.top;
    float bw = (float)(st->fracW * iw);
    float bh = (float)(fh * ih);
    float bx = st->imgRect.left + (float)((st->cx - st->fracW * 0.5) * iw);
    float by = st->imgRect.top + (float)((st->cy - fh * 0.5) * ih);
    return D2D1::RectF(bx, by, bx + bw, by + bh);
}

static int hitCropZone(const PillCropState* st, float x, float y) {
    if (!st) return 0;
    D2D1_RECT_F cr = getCropScreenRectF(st);
    const float hr = 14.0f;
    auto nearPt = [&](float px, float py) { return std::fabs(x - px) <= hr && std::fabs(y - py) <= hr; };
    if (nearPt(cr.left, cr.top)) return 2;
    if (nearPt(cr.right, cr.top)) return 3;
    if (nearPt(cr.left, cr.bottom)) return 4;
    if (nearPt(cr.right, cr.bottom)) return 5;
    if (x >= cr.left && x <= cr.right && y >= cr.top && y <= cr.bottom) return 1;
    return 0;
}

static int hitCropButton(float x, float y) {
    auto inR = [&](const D2D1_RECT_F& r) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
    for (int i = 0; i < 5; i++) if (inR(kCropBtnTgt[i])) return 1 + i; // 1..5
    if (inR(kCropBtnZoomOut)) return 6;
    if (inR(kCropBtnZoomIn)) return 7;
    if (inR(kCropBtnFit)) return 8;
    if (inR(kCropBtnClear)) return 9;
    if (inR(kCropBtnCancel)) return 10;
    if (inR(kCropBtnApply)) return 11;
    return 0;
}

static bool saveCroppedPillPng(PillCropState* st) {
    if (!st->fac || !st->srcBmp || st->srcW == 0 || st->srcH == 0) return false;
    int tw = cropTargetW(st->pillIdx), th = cropTargetH(st->pillIdx);
    double fh = cropFracH(st, st->fracW);
    int cw = std::max(1, (int)std::lround(st->fracW * st->srcW));
    int ch = std::max(1, (int)std::lround(fh * st->srcH));
    int cx = std::clamp((int)std::lround((st->cx - st->fracW * 0.5) * st->srcW), 0, (int)st->srcW - cw);
    int cy = std::clamp((int)std::lround((st->cy - fh * 0.5) * st->srcH), 0, (int)st->srcH - ch);

    ComPtr<IWICBitmapClipper> clipper;
    if (FAILED(st->fac->CreateBitmapClipper(&clipper))) return false;
    WICRect wr{cx, cy, cw, ch};
    if (FAILED(clipper->Initialize(st->srcBmp.Get(), &wr))) return false;

    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(st->fac->CreateBitmapScaler(&scaler))) return false;
    if (FAILED(scaler->Initialize(clipper.Get(), (UINT)tw, (UINT)th, WICBitmapInterpolationModeFant))) return false;

    std::wstring outPath = pillImagePath(st->pillIdx);
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(st->fac->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE)) ||
        FAILED(st->fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
        FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(enc->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr))) {
        return false;
    }
    frame->SetSize((UINT)tw, (UINT)th);
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&pf);
    if (FAILED(frame->WriteSource(scaler.Get(), nullptr)) ||
        FAILED(frame->Commit()) ||
        FAILED(enc->Commit())) {
        return false;
    }
    return true;
}

static void renderPillCropD2D(HWND hwnd, PillCropState* st) {
    if (!st || !g_d2dFactory) return;
    if (!st->rt) {
        D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        D2D1_HWND_RENDER_TARGET_PROPERTIES htp = D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(kCropWinW, kCropWinH));
        if (FAILED(g_d2dFactory->CreateHwndRenderTarget(rtp, htp, &st->rt))) return;
        st->d2dBmp.Reset();
    }
    if (!st->d2dBmp && st->srcBmp) {
        st->rt->CreateBitmapFromWicBitmap(st->srcBmp.Get(), nullptr, &st->d2dBmp);
    }
    auto col = [&](uint32_t rgb, float a = 1.0f) {
        ComPtr<ID2D1SolidColorBrush> br;
        st->rt->CreateSolidColorBrush(D2D1::ColorF(rgb, a), &br);
        return br;
    };
    st->rt->BeginDraw();
    st->rt->Clear(D2D1::ColorF(0x0A0B0E));

    auto bCard = col(0x121319);
    auto bBorder = col(0x252734);
    auto bAccent = col(0xEE0039);
    auto bPink = col(0xFF4778);
    auto bText = col(0xF3F4F8);
    auto bMuted = col(0x8C90A4);
    auto bScrim = col(0x06070A, 0.72f);
    auto bWhite = col(0xFFFFFF);
    auto bGrid = col(0xFFFFFF, 0.24f);
    auto bIsland = col(0x472228);

    // Header
    if (g_fmtVal) st->rt->DrawText(L"CROP IMAGE", 10, g_fmtVal.Get(), D2D1::RectF(24, 16, 200, 48), bText.Get());
    wchar_t dimBuf[40];
    int tw = cropTargetW(st->pillIdx), th = cropTargetH(st->pillIdx);
    swprintf(dimBuf, 40, L"%d × %d  (%.2f : 1)", tw, th, (double)tw / (double)th);
    if (g_fmtMonoMed) st->rt->DrawText(dimBuf, (UINT32)wcslen(dimBuf), g_fmtMonoMed.Get(), D2D1::RectF(170, 22, 420, 46), bMuted.Get());

    // Canvas backdrop
    D2D1_ROUNDED_RECT cvsRR{kCropCanvas, 16.0f, 16.0f};
    st->rt->FillRoundedRectangle(cvsRR, bCard.Get());
    st->rt->DrawRoundedRectangle(cvsRR, bBorder.Get(), 1.0f);

    if (st->d2dBmp) {
        ComPtr<ID2D1RoundedRectangleGeometry> cvsGeo;
        g_d2dFactory->CreateRoundedRectangleGeometry(cvsRR, &cvsGeo);
        st->rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), cvsGeo.Get()), nullptr);
        st->rt->DrawBitmap(st->d2dBmp.Get(), st->imgRect, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

        D2D1_RECT_F cr = getCropScreenRectF(st);
        // Dim outside crop box (4 crisp bands)
        st->rt->FillRectangle(D2D1::RectF(st->imgRect.left, st->imgRect.top, st->imgRect.right, cr.top), bScrim.Get());
        st->rt->FillRectangle(D2D1::RectF(st->imgRect.left, cr.bottom, st->imgRect.right, st->imgRect.bottom), bScrim.Get());
        st->rt->FillRectangle(D2D1::RectF(st->imgRect.left, cr.top, cr.left, cr.bottom), bScrim.Get());
        st->rt->FillRectangle(D2D1::RectF(cr.right, cr.top, st->imgRect.right, cr.bottom), bScrim.Get());

        // Rule-of-thirds guides while dragging/hovering inside
        if (st->dragMode != 0 || st->hotZone != 0) {
            float cw = cr.right - cr.left, ch = cr.bottom - cr.top;
            for (int i = 1; i <= 2; i++) {
                float gx = cr.left + cw * (i / 3.0f);
                float gy = cr.top + ch * (i / 3.0f);
                st->rt->DrawLine(D2D1::Point2F(gx, cr.top), D2D1::Point2F(gx, cr.bottom), bGrid.Get(), 1.0f);
                st->rt->DrawLine(D2D1::Point2F(cr.left, gy), D2D1::Point2F(cr.right, gy), bGrid.Get(), 1.0f);
            }
        }

        // Exact rounded pill outline + inner highlight
        float pRad = (cr.bottom - cr.top) * (72.0f / 284.0f);
        st->rt->DrawRoundedRectangle(D2D1::RoundedRect(cr, pRad, pRad), bAccent.Get(), 2.0f);
        st->rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cr.left + 1.5f, cr.top + 1.5f, cr.right - 1.5f, cr.bottom - 1.5f),
                                                      std::max(2.0f, pRad - 1.5f), std::max(2.0f, pRad - 1.5f)),
                                     col(0xFFFFFF, 0.35f).Get(), 1.0f);

        // 4 interactive corner handles
        D2D1_POINT_2F corners[4] = {
            {cr.left, cr.top}, {cr.right, cr.top}, {cr.left, cr.bottom}, {cr.right, cr.bottom}
        };
        for (int i = 0; i < 4; i++) {
            bool hotH = (st->hotZone == i + 2 || st->dragMode == i + 2);
            float r = hotH ? 6.5f : 5.0f;
            D2D1_ELLIPSE el{corners[i], r, r};
            st->rt->FillEllipse(el, bWhite.Get());
            st->rt->DrawEllipse(el, bAccent.Get(), 2.0f);
        }
        st->rt->PopLayer();
    }

    // Live Island Pill Preview strip
    D2D1_ROUNDED_RECT swRR{kCropPreviewSwatch, 16.0f, 16.0f};
    st->rt->FillRoundedRectangle(swRR, bIsland.Get());
    st->rt->DrawRoundedRectangle(swRR, bBorder.Get(), 1.0f);
    if (g_fmtMonoMed) st->rt->DrawText(L"LIVE PILL PREVIEW", 17, g_fmtMonoMed.Get(), D2D1::RectF(40, 446, 180, 468), col(0xFFFFFF, 0.65f).Get());
    if (st->d2dBmp) {
        // Preview capsule scaled to exact target aspect
        float pvH = 71.0f;
        float pvW = pvH * ((float)cropTargetW(st->pillIdx) / (float)cropTargetH(st->pillIdx));
        D2D1_RECT_F pvR = D2D1::RectF(220.0f, 446.0f, 220.0f + pvW, 446.0f + pvH);
        float pvRad = pvH * (72.0f / 284.0f);
        D2D1_ROUNDED_RECT pvRR{pvR, pvRad, pvRad};
        ComPtr<ID2D1RoundedRectangleGeometry> pvGeo;
        g_d2dFactory->CreateRoundedRectangleGeometry(pvRR, &pvGeo);
        double fh = cropFracH(st, st->fracW);
        D2D1_RECT_F srcR = D2D1::RectF(
            (float)((st->cx - st->fracW * 0.5) * st->srcW),
            (float)((st->cy - fh * 0.5) * st->srcH),
            (float)((st->cx + st->fracW * 0.5) * st->srcW),
            (float)((st->cy + fh * 0.5) * st->srcH));
        st->rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), pvGeo.Get()), nullptr);
        st->rt->DrawBitmap(st->d2dBmp.Get(), pvR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcR);
        st->rt->PopLayer();
    }

    // Zoom % readout
    int zoomPct = (int)std::lround((st->maxFracW / std::max(0.01, st->fracW)) * 100.0);
    wchar_t zBuf[16];
    swprintf(zBuf, 16, L"%d%%", zoomPct);
    if (g_fmtOpt) st->rt->DrawText(zBuf, (UINT32)wcslen(zBuf), g_fmtOpt.Get(), D2D1::RectF(602, 456, 670, 492), bText.Get());

    auto drawBtn = [&](int bid, D2D1_RECT_F r, const wchar_t* lbl, bool active, bool accent, bool enabled = true) {
        bool hot = enabled && (st->hotBtn == bid);
        D2D1_ROUNDED_RECT rr{r, 16.0f, 16.0f};
        if (accent) {
            st->rt->FillRoundedRectangle(rr, hot ? bPink.Get() : bAccent.Get());
        } else if (active) {
            st->rt->FillRoundedRectangle(rr, col(0x361420).Get());
            st->rt->DrawRoundedRectangle(rr, bAccent.Get(), 1.4f);
        } else {
            st->rt->FillRoundedRectangle(rr, hot ? col(0x1E2029).Get() : col(0x15161D).Get());
            st->rt->DrawRoundedRectangle(rr, hot ? bPink.Get() : bBorder.Get(), hot ? 1.3f : 1.0f);
        }
        if (g_fmtOpt) {
            st->rt->DrawText(lbl, (UINT32)wcslen(lbl), g_fmtOpt.Get(), r,
                             enabled ? (accent || active || hot ? bWhite.Get() : bText.Get()) : bMuted.Get());
        }
    };
    static const wchar_t* kTgtLabels[5] = {L"UPPER", L"LOWER", L"SPEAKER", L"CAMERA", L"SNIP"};
    for (int i = 0; i < 5; i++) drawBtn(1 + i, kCropBtnTgt[i], kTgtLabels[i], st->pillIdx == i, false);
    drawBtn(6, kCropBtnZoomOut, L"-", false, false);
    drawBtn(7, kCropBtnZoomIn, L"+", false, false);
    drawBtn(8, kCropBtnFit, L"FIT", false, false);
    drawBtn(9, kCropBtnClear, L"CLEAR", false, false, hasCustomPillImage(st->pillIdx));
    drawBtn(10, kCropBtnCancel, L"CANCEL", false, false);
    drawBtn(11, kCropBtnApply, L"APPLY", false, true);

    if (g_fmtHint) {
        st->rt->DrawText(L"DRAG TO PAN  |  DRAG CORNERS TO RESIZE  |  WHEEL TO ZOOM", 56, g_fmtHint.Get(),
                         D2D1::RectF(24, 548, 600, 576), bMuted.Get());
    }

    HRESULT hr = st->rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        st->rt.Reset();
        st->d2dBmp.Reset();
    }
}

static LRESULT CALLBACK PillCropWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    PillCropState* st = (PillCropState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE: {
            CREATESTRUCTW* cs = (CREATESTRUCTW*)lParam;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)cs->lpCreateParams);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR: {
            if (st && LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                int z = st->dragMode ? st->dragMode : hitCropZone(st, (float)pt.x, (float)pt.y);
                int b = hitCropButton((float)pt.x, (float)pt.y);
                LPCWSTR curId = MAKEINTRESOURCEW(32512); // IDC_ARROW
                if (z == 2 || z == 5) curId = MAKEINTRESOURCEW(32642); // IDC_SIZENWSE
                else if (z == 3 || z == 4) curId = MAKEINTRESOURCEW(32643); // IDC_SIZENESW
                else if (z == 1) curId = MAKEINTRESOURCEW(32646); // IDC_SIZEALL
                else if (b != 0) curId = MAKEINTRESOURCEW(32649); // IDC_HAND
                SetCursor(LoadCursorW(nullptr, curId));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (!st) break;
            float fx = (float)GET_X_LPARAM(lParam), fy = (float)GET_Y_LPARAM(lParam);
            int b = hitCropButton(fx, fy);
            if (b >= 1 && b <= 5) { st->pillIdx = b - 1; clampCropBox(st); st->fracW = st->maxFracW; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 6) { st->fracW *= 1.14; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 7) { st->fracW *= 0.86; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 8) { st->fracW = st->maxFracW; st->cx = 0.5; st->cy = 0.5; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 9 && hasCustomPillImage(st->pillIdx)) { clearPillImage(st->pillIdx); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 10) { st->applied = false; st->done = true; return 0; }
            if (b == 11) {
                if (saveCroppedPillPng(st)) { sendPillImage(st->pillIdx); st->applied = true; }
                st->done = true;
                return 0;
            }
            int z = hitCropZone(st, fx, fy);
            if (z >= 1) {
                st->dragMode = z;
                st->dragStart = POINT{(LONG)fx, (LONG)fy};
                st->dragStartCx = st->cx;
                st->dragStartCy = st->cy;
                st->dragStartFracW = st->fracW;
                double fh = cropFracH(st, st->fracW);
                // Anchor opposite corner for corner resize
                st->anchorX = (z == 2 || z == 4) ? (st->cx + st->fracW * 0.5) : (st->cx - st->fracW * 0.5);
                st->anchorY = (z == 2 || z == 3) ? (st->cy + fh * 0.5) : (st->cy - fh * 0.5);
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st) break;
            float fx = (float)GET_X_LPARAM(lParam), fy = (float)GET_Y_LPARAM(lParam);
            if (st->dragMode == 1) {
                double iw = std::max(1.0f, st->imgRect.right - st->imgRect.left);
                double ih = std::max(1.0f, st->imgRect.bottom - st->imgRect.top);
                st->cx = st->dragStartCx + (fx - st->dragStart.x) / iw;
                st->cy = st->dragStartCy + (fy - st->dragStart.y) / ih;
                clampCropBox(st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->dragMode >= 2 && st->dragMode <= 5) {
                double iw = std::max(1.0f, st->imgRect.right - st->imgRect.left);
                double ih = std::max(1.0f, st->imgRect.bottom - st->imgRect.top);
                double nx = std::clamp((fx - st->imgRect.left) / iw, 0.0, 1.0);
                double ny = std::clamp((fy - st->imgRect.top) / ih, 0.0, 1.0);
                double imgAsp = (double)st->srcW / (double)st->srcH;
                double pillAsp = (double)cropTargetW(st->pillIdx) / (double)cropTargetH(st->pillIdx);
                double reqW = std::fabs(nx - st->anchorX);
                double reqH = std::fabs(ny - st->anchorY);
                double fw = std::max(reqW, reqH * (pillAsp / imgAsp));
                bool leftSide = (st->dragMode == 2 || st->dragMode == 4);
                bool topSide = (st->dragMode == 2 || st->dragMode == 3);
                double maxByX = leftSide ? st->anchorX : (1.0 - st->anchorX);
                double maxByY = (topSide ? st->anchorY : (1.0 - st->anchorY)) * (pillAsp / imgAsp);
                double capFw = std::min({st->maxFracW, maxByX, maxByY});
                double minFw = std::min(capFw, 0.14);
                fw = std::clamp(fw, minFw, std::max(minFw, capFw));
                double fh = cropFracH(st, fw);
                st->fracW = fw;
                st->cx = leftSide ? (st->anchorX - fw * 0.5) : (st->anchorX + fw * 0.5);
                st->cy = topSide ? (st->anchorY - fh * 0.5) : (st->anchorY + fh * 0.5);
                clampCropBox(st);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int nb = hitCropButton(fx, fy);
            int nz = hitCropZone(st, fx, fy);
            if (nb != st->hotBtn || nz != st->hotZone) {
                st->hotBtn = nb;
                st->hotZone = nz;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (st && st->dragMode != 0) {
                st->dragMode = 0;
                ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (st) {
                int delta = GET_WHEEL_DELTA_WPARAM(wParam);
                st->fracW *= (delta > 0) ? 0.90 : 1.11;
                clampCropBox(st);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (!st) break;
            double step = (GetKeyState(VK_SHIFT) & 0x8000) ? 0.025 : 0.005;
            if (wParam == VK_LEFT) { st->cx -= step; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_RIGHT) { st->cx += step; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_UP) { st->cy -= step; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_DOWN) { st->cy += step; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_OEM_PLUS || wParam == VK_ADD) { st->fracW *= 0.88; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_OEM_MINUS || wParam == VK_SUBTRACT) { st->fracW *= 1.12; clampCropBox(st); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (wParam == VK_ESCAPE) { st->applied = false; st->done = true; return 0; }
            if (wParam == VK_RETURN) {
                if (saveCroppedPillPng(st)) { sendPillImage(st->pillIdx); st->applied = true; }
                st->done = true;
                return 0;
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) { st->applied = false; st->done = true; }
            return 0;
        case WM_PAINT: {
            ValidateRect(hwnd, nullptr);
            renderPillCropD2D(hwnd, st);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool openPillCropDialog(HWND parent, int initialPillIdx, const std::wstring& filePath) {
    PillCropState st{};
    st.pillIdx = initialPillIdx;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&st.fac)))) return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(st.fac->CreateDecoderFromFilename(filePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return false;
    ComPtr<IWICBitmapSource> oriented = frame;
    {
        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&meta))) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(meta->GetMetadataByName(L"System.Photo.Orientation", &pv)) ||
                SUCCEEDED(meta->GetMetadataByName(L"/app1/ifd/{ushort=274}", &pv))) {
                USHORT ori = (pv.vt == VT_UI2) ? pv.uiVal : 1;
                WICBitmapTransformOptions opt = WICBitmapTransformRotate0;
                if (ori == 2) opt = WICBitmapTransformFlipHorizontal;
                else if (ori == 3) opt = WICBitmapTransformRotate180;
                else if (ori == 4) opt = WICBitmapTransformFlipVertical;
                else if (ori == 5) opt = (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
                else if (ori == 6) opt = WICBitmapTransformRotate90;
                else if (ori == 7) opt = (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
                else if (ori == 8) opt = WICBitmapTransformRotate270;
                if (opt != WICBitmapTransformRotate0) {
                    ComPtr<IWICBitmapFlipRotator> rot;
                    if (SUCCEEDED(st.fac->CreateBitmapFlipRotator(&rot)) && SUCCEEDED(rot->Initialize(frame.Get(), opt))) {
                        oriented = rot;
                    }
                }
            }
            PropVariantClear(&pv);
        }
    }
    oriented->GetSize(&st.srcW, &st.srcH);
    if (st.srcW == 0 || st.srcH == 0) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(st.fac->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(oriented.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    st.srcBmp = conv;

    float cw = kCropCanvas.right - kCropCanvas.left - 16.0f;
    float ch = kCropCanvas.bottom - kCropCanvas.top - 16.0f;
    double s = std::min((double)cw / st.srcW, (double)ch / st.srcH);
    float iw = (float)std::max(1L, std::lround(st.srcW * s));
    float ih = (float)std::max(1L, std::lround(st.srcH * s));
    float ix = kCropCanvas.left + 8.0f + (cw - iw) * 0.5f;
    float iy = kCropCanvas.top + 8.0f + (ch - ih) * 0.5f;
    st.imgRect = D2D1::RectF(ix, iy, ix + iw, iy + ih);
    clampCropBox(&st);
    st.fracW = st.maxFracW;
    clampCropBox(&st);

    static bool clsReg = false;
    if (!clsReg) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = PillCropWndProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = L"LimitlessPillCropD2D";
        RegisterClassExW(&wc);
        clsReg = true;
    }
    RECT wr{0, 0, kCropWinW, kCropWinH};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&wr, style, FALSE);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    RECT pr{};
    GetWindowRect(parent, &pr);
    int wx = pr.left + ((pr.right - pr.left) - ww) / 2;
    int wy = pr.top + ((pr.bottom - pr.top) - wh) / 2;

    HWND cwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"LimitlessPillCropD2D", L"Limitless — Crop Pill",
                                style | WS_VISIBLE, wx, wy, ww, wh, parent, nullptr, g_inst, &st);
    if (!cwnd) return false;
    BOOL dark = TRUE;
    DwmSetWindowAttribute(cwnd, 20, &dark, sizeof(dark));
    EnableWindow(parent, FALSE);
    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsWindow(cwnd)) break;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    EnableWindow(parent, TRUE);
    if (IsWindow(cwnd)) DestroyWindow(cwnd);
    SetForegroundWindow(parent);
    return st.applied;
}

struct OverlayPlacerState {
    ComPtr<IWICImagingFactory> fac;
    ComPtr<IWICBitmapSource> srcBmp;
    UINT srcW = 0, srcH = 0;
    ComPtr<ID2D1HwndRenderTarget> rt;
    ComPtr<ID2D1Bitmap> d2dBmp;
    // Normalized to Island panel [0..1]
    float ox = 0.35f, oy = 0.20f, ow = 0.28f, oh = 0.45f;
    int dragMode = 0; // 0=none, 1=move, 2=TL, 3=TR, 4=BL, 5=BR
    POINT dragStart{};
    float startOx = 0, startOy = 0, startOw = 0, startOh = 0;
    int hotBtn = 0;
    int hotZone = 0;
    bool applied = false;
    bool done = false;
};

static constexpr int kOvWinW = 960;
static constexpr int kOvWinH = 520;
// Island canvas: exact 3840:1289 aspect (896 x 301)
static constexpr D2D1_RECT_F kOvCanvas{32.0f, 68.0f, 928.0f, 369.0f};
static constexpr D2D1_RECT_F kOvBtnZoomOut{32.0f, 404.0f, 68.0f, 440.0f};
static constexpr D2D1_RECT_F kOvBtnZoomIn{76.0f, 404.0f, 112.0f, 440.0f};
static constexpr D2D1_RECT_F kOvBtnCenter{124.0f, 404.0f, 212.0f, 440.0f};
static constexpr D2D1_RECT_F kOvBtnClear{222.0f, 404.0f, 302.0f, 440.0f};
static constexpr D2D1_RECT_F kOvBtnCancel{680.0f, 456.0f, 790.0f, 494.0f};
static constexpr D2D1_RECT_F kOvBtnApply{802.0f, 456.0f, 928.0f, 494.0f};

static D2D1_RECT_F getOvScreenRect(const OverlayPlacerState* st) {
    float cw = kOvCanvas.right - kOvCanvas.left;
    float ch = kOvCanvas.bottom - kOvCanvas.top;
    return D2D1::RectF(
        kOvCanvas.left + st->ox * cw,
        kOvCanvas.top + st->oy * ch,
        kOvCanvas.left + (st->ox + st->ow) * cw,
        kOvCanvas.top + (st->oy + st->oh) * ch);
}

static int hitOvZone(const OverlayPlacerState* st, float x, float y) {
    if (!st) return 0;
    D2D1_RECT_F r = getOvScreenRect(st);
    const float hr = 14.0f;
    auto nearPt = [&](float px, float py) { return std::fabs(x - px) <= hr && std::fabs(y - py) <= hr; };
    if (nearPt(r.left, r.top)) return 2;
    if (nearPt(r.right, r.top)) return 3;
    if (nearPt(r.left, r.bottom)) return 4;
    if (nearPt(r.right, r.bottom)) return 5;
    if (x >= r.left && x <= r.right && y >= r.top && y <= r.bottom) return 1;
    return 0;
}

static int hitOvButton(float x, float y) {
    auto inR = [&](const D2D1_RECT_F& r) { return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom; };
    if (inR(kOvBtnZoomOut)) return 1;
    if (inR(kOvBtnZoomIn)) return 2;
    if (inR(kOvBtnCenter)) return 3;
    if (inR(kOvBtnClear)) return 4;
    if (inR(kOvBtnCancel)) return 5;
    if (inR(kOvBtnApply)) return 6;
    return 0;
}

static bool saveIslandOverlayPng(OverlayPlacerState* st) {
    if (!st->fac || !st->srcBmp || st->srcW == 0 || st->srcH == 0) return false;
    UINT outW = st->srcW, outH = st->srcH;
    const UINT maxDim = 1920;
    if (outW > maxDim || outH > maxDim) {
        double s = std::min((double)maxDim / outW, (double)maxDim / outH);
        outW = std::max(1u, (UINT)std::lround(outW * s));
        outH = std::max(1u, (UINT)std::lround(outH * s));
    }
    ComPtr<IWICBitmapSource> src = st->srcBmp;
    if (outW != st->srcW || outH != st->srcH) {
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(st->fac->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(src.Get(), outW, outH, WICBitmapInterpolationModeFant))) {
            return false;
        }
        src = scaler;
    }
    std::wstring outPath = overlayImagePath();
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (FAILED(st->fac->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(outPath.c_str(), GENERIC_WRITE)) ||
        FAILED(st->fac->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) ||
        FAILED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(enc->CreateNewFrame(&frame, nullptr)) ||
        FAILED(frame->Initialize(nullptr))) {
        return false;
    }
    frame->SetSize(outW, outH);
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    frame->SetPixelFormat(&pf);
    if (FAILED(frame->WriteSource(src.Get(), nullptr)) ||
        FAILED(frame->Commit()) ||
        FAILED(enc->Commit())) {
        return false;
    }
    float r[4] = {st->ox, st->oy, st->ow, st->oh};
    saveOverlayRect(r);
    return true;
}

static void renderOverlayPlacerD2D(HWND hwnd, OverlayPlacerState* st) {
    if (!st || !g_d2dFactory) return;
    if (!st->rt) {
        D2D1_RENDER_TARGET_PROPERTIES rtp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_UNKNOWN, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f);
        D2D1_HWND_RENDER_TARGET_PROPERTIES htp = D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(kOvWinW, kOvWinH));
        if (FAILED(g_d2dFactory->CreateHwndRenderTarget(rtp, htp, &st->rt))) return;
        st->d2dBmp.Reset();
    }
    if (!st->d2dBmp && st->srcBmp) {
        st->rt->CreateBitmapFromWicBitmap(st->srcBmp.Get(), nullptr, &st->d2dBmp);
    }
    auto col = [&](uint32_t rgb, float a = 1.0f) {
        ComPtr<ID2D1SolidColorBrush> br;
        st->rt->CreateSolidColorBrush(D2D1::ColorF(rgb, a), &br);
        return br;
    };
    st->rt->BeginDraw();
    st->rt->Clear(D2D1::ColorF(0x0A0B0E));

    auto bBorder = col(0x252734);
    auto bAccent = col(0xEE0039);
    auto bPink = col(0xFF4778);
    auto bText = col(0xF3F4F8);
    auto bMuted = col(0x8C90A4);
    auto bWhite = col(0xFFFFFF);

    if (g_fmtVal) st->rt->DrawText(L"ISLAND OVERLAY PLACER", 21, g_fmtVal.Get(), D2D1::RectF(32, 18, 400, 50), bText.Get());
    if (g_fmtMonoMed) st->rt->DrawText(L"TRANSPARENT PNG / OVERLAPS ALL ELEMENTS", 39, g_fmtMonoMed.Get(), D2D1::RectF(520, 24, 928, 48), bMuted.Get());

    // Island reference mockup inside kOvCanvas
    D2D1_ROUNDED_RECT islRR{kOvCanvas, 20.0f, 20.0f};
    st->rt->FillRoundedRectangle(islRR, col(0x3E141B).Get());
    st->rt->DrawRoundedRectangle(islRR, bBorder.Get(), 1.2f);

    ComPtr<ID2D1RoundedRectangleGeometry> islGeo;
    g_d2dFactory->CreateRoundedRectangleGeometry(islRR, &islGeo);
    st->rt->PushLayer(D2D1::LayerParameters(D2D1::InfiniteRect(), islGeo.Get()), nullptr);

    float cw = kOvCanvas.right - kOvCanvas.left;
    float ch = kOvCanvas.bottom - kOvCanvas.top;
    auto mRect = [&](float l, float t, float r, float b) {
        return D2D1::RectF(kOvCanvas.left + cw * (l / 3840.0f), kOvCanvas.top + ch * (t / 1289.0f),
                           kOvCanvas.left + cw * (r / 3840.0f), kOvCanvas.top + ch * (b / 1289.0f));
    };
    // Reference Display/Void header, Hero Card, 2 sliders, 3 buttons
    st->rt->FillRoundedRectangle(D2D1::RoundedRect(mRect(85, 42, 838, 162), 6, 6), col(0x281217, 0.85f).Get());
    st->rt->FillRoundedRectangle(D2D1::RoundedRect(mRect(57, 204, 2514, 1207), 22, 22), col(0xC84B47, 0.85f).Get());
    st->rt->FillRoundedRectangle(D2D1::RoundedRect(mRect(2597, 212, 3767, 496), 16, 16), col(0x281217, 0.9f).Get());
    st->rt->FillRoundedRectangle(D2D1::RoundedRect(mRect(2599, 566, 3767, 848), 16, 16), col(0x281217, 0.9f).Get());
    for (int b = 0; b < 3; b++) {
        float bx0 = 2598.0f + b * (357.0f + 48.0f);
        st->rt->FillRoundedRectangle(D2D1::RoundedRect(mRect(bx0, 921, bx0 + 357.0f, 1200), 16, 16), col(0x281217, 0.9f).Get());
    }

    if (st->d2dBmp) {
        D2D1_RECT_F orR = getOvScreenRect(st);
        st->rt->DrawBitmap(st->d2dBmp.Get(), orR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        st->rt->DrawRectangle(orR, bAccent.Get(), 1.6f);
        D2D1_POINT_2F corners[4] = {{orR.left, orR.top}, {orR.right, orR.top}, {orR.left, orR.bottom}, {orR.right, orR.bottom}};
        for (int i = 0; i < 4; i++) {
            float r = (st->hotZone == i + 2 || st->dragMode == i + 2) ? 6.5f : 5.0f;
            D2D1_ELLIPSE el{corners[i], r, r};
            st->rt->FillEllipse(el, bWhite.Get());
            st->rt->DrawEllipse(el, bAccent.Get(), 2.0f);
        }
    }
    st->rt->PopLayer();

    auto drawBtn = [&](int bid, D2D1_RECT_F r, const wchar_t* lbl, bool accent, bool enabled = true) {
        bool hot = enabled && (st->hotBtn == bid);
        D2D1_ROUNDED_RECT rr{r, 16.0f, 16.0f};
        if (accent) {
            st->rt->FillRoundedRectangle(rr, hot ? bPink.Get() : bAccent.Get());
        } else {
            st->rt->FillRoundedRectangle(rr, hot ? col(0x1E2029).Get() : col(0x15161D).Get());
            st->rt->DrawRoundedRectangle(rr, hot ? bPink.Get() : bBorder.Get(), hot ? 1.3f : 1.0f);
        }
        if (g_fmtOpt) st->rt->DrawText(lbl, (UINT32)wcslen(lbl), g_fmtOpt.Get(), r, enabled ? (accent || hot ? bWhite.Get() : bText.Get()) : bMuted.Get());
    };
    drawBtn(1, kOvBtnZoomOut, L"-", false);
    drawBtn(2, kOvBtnZoomIn, L"+", false);
    drawBtn(3, kOvBtnCenter, L"CENTER", false);
    drawBtn(4, kOvBtnClear, L"CLEAR", false, hasCustomOverlayImage());
    drawBtn(5, kOvBtnCancel, L"CANCEL", false);
    drawBtn(6, kOvBtnApply, L"APPLY", true);

    if (g_fmtHint) {
        st->rt->DrawText(L"DRAG TO MOVE  |  DRAG CORNERS TO RESIZE (SHIFT = FREE STRETCH)  |  WHEEL TO SCALE", 82,
                         g_fmtHint.Get(), D2D1::RectF(32, 462, 660, 490), bMuted.Get());
    }
    HRESULT hr = st->rt->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) { st->rt.Reset(); st->d2dBmp.Reset(); }
}

static LRESULT CALLBACK OverlayPlacerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    OverlayPlacerState* st = (OverlayPlacerState*)GetWindowLongPtrW(hwnd, GWLP_USERDATA);
    switch (msg) {
        case WM_CREATE: {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW*)lParam)->lpCreateParams);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SETCURSOR: {
            if (st && LOWORD(lParam) == HTCLIENT) {
                POINT pt{};
                GetCursorPos(&pt);
                ScreenToClient(hwnd, &pt);
                int z = st->dragMode ? st->dragMode : hitOvZone(st, (float)pt.x, (float)pt.y);
                int b = hitOvButton((float)pt.x, (float)pt.y);
                LPCWSTR curId = MAKEINTRESOURCEW(32512);
                if (z == 2 || z == 5) curId = MAKEINTRESOURCEW(32642);
                else if (z == 3 || z == 4) curId = MAKEINTRESOURCEW(32643);
                else if (z == 1) curId = MAKEINTRESOURCEW(32646);
                else if (b != 0) curId = MAKEINTRESOURCEW(32649);
                SetCursor(LoadCursorW(nullptr, curId));
                return TRUE;
            }
            break;
        }
        case WM_LBUTTONDOWN: {
            if (!st) break;
            float fx = (float)GET_X_LPARAM(lParam), fy = (float)GET_Y_LPARAM(lParam);
            int b = hitOvButton(fx, fy);
            auto scaleBy = [&](float factor) {
                float ncx = st->ox + st->ow * 0.5f, ncy = st->oy + st->oh * 0.5f;
                float nw = std::clamp(st->ow * factor, 0.04f, 1.0f);
                float nh = st->oh * (nw / std::max(0.001f, st->ow));
                st->ow = nw; st->oh = nh;
                st->ox = ncx - nw * 0.5f; st->oy = ncy - nh * 0.5f;
                InvalidateRect(hwnd, nullptr, FALSE);
            };
            if (b == 1) { scaleBy(0.88f); return 0; }
            if (b == 2) { scaleBy(1.14f); return 0; }
            if (b == 3) { st->ox = 0.5f - st->ow * 0.5f; st->oy = 0.5f - st->oh * 0.5f; InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 4 && hasCustomOverlayImage()) { clearIslandOverlay(); InvalidateRect(hwnd, nullptr, FALSE); return 0; }
            if (b == 5) { st->applied = false; st->done = true; return 0; }
            if (b == 6) {
                if (saveIslandOverlayPng(st)) { sendIslandOverlay(); st->applied = true; }
                st->done = true;
                return 0;
            }
            int z = hitOvZone(st, fx, fy);
            if (z >= 1) {
                st->dragMode = z;
                st->dragStart = POINT{(LONG)fx, (LONG)fy};
                st->startOx = st->ox; st->startOy = st->oy; st->startOw = st->ow; st->startOh = st->oh;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!st) break;
            float fx = (float)GET_X_LPARAM(lParam), fy = (float)GET_Y_LPARAM(lParam);
            float cw = kOvCanvas.right - kOvCanvas.left;
            float ch = kOvCanvas.bottom - kOvCanvas.top;
            if (st->dragMode == 1) {
                st->ox = std::clamp(st->startOx + (fx - st->dragStart.x) / cw, -0.5f, 1.0f);
                st->oy = std::clamp(st->startOy + (fy - st->dragStart.y) / ch, -0.5f, 1.0f);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (st->dragMode >= 2 && st->dragMode <= 5) {
                float dx = (fx - st->dragStart.x) / cw;
                float dy = (fy - st->dragStart.y) / ch;
                bool freeStretch = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                float nw = st->startOw, nh = st->startOh, nx = st->startOx, ny = st->startOy;
                bool leftSide = (st->dragMode == 2 || st->dragMode == 4);
                bool topSide = (st->dragMode == 2 || st->dragMode == 3);
                nw = std::max(0.04f, leftSide ? (st->startOw - dx) : (st->startOw + dx));
                nh = std::max(0.04f, topSide ? (st->startOh - dy) : (st->startOh + dy));
                if (!freeStretch) {
                    float asp = st->startOw / std::max(0.001f, st->startOh);
                    if (std::fabs(dx) >= std::fabs(dy)) nh = nw / asp;
                    else nw = nh * asp;
                }
                nx = leftSide ? (st->startOx + st->startOw - nw) : st->startOx;
                ny = topSide ? (st->startOy + st->startOh - nh) : st->startOy;
                st->ox = nx; st->oy = ny; st->ow = nw; st->oh = nh;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int nb = hitOvButton(fx, fy), nz = hitOvZone(st, fx, fy);
            if (nb != st->hotBtn || nz != st->hotZone) {
                st->hotBtn = nb; st->hotZone = nz;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            if (st && st->dragMode != 0) { st->dragMode = 0; ReleaseCapture(); InvalidateRect(hwnd, nullptr, FALSE); }
            return 0;
        }
        case WM_MOUSEWHEEL: {
            if (st) {
                float factor = (GET_WHEEL_DELTA_WPARAM(wParam) > 0) ? 1.10f : 0.90f;
                float ncx = st->ox + st->ow * 0.5f, ncy = st->oy + st->oh * 0.5f;
                float nw = std::clamp(st->ow * factor, 0.04f, 1.0f);
                float nh = st->oh * (nw / std::max(0.001f, st->ow));
                st->ow = nw; st->oh = nh;
                st->ox = ncx - nw * 0.5f; st->oy = ncy - nh * 0.5f;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_KEYDOWN: {
            if (!st) break;
            if (wParam == VK_ESCAPE) { st->applied = false; st->done = true; return 0; }
            if (wParam == VK_RETURN) {
                if (saveIslandOverlayPng(st)) { sendIslandOverlay(); st->applied = true; }
                st->done = true;
                return 0;
            }
            return 0;
        }
        case WM_CLOSE:
            if (st) { st->applied = false; st->done = true; }
            return 0;
        case WM_PAINT:
            ValidateRect(hwnd, nullptr);
            renderOverlayPlacerD2D(hwnd, st);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

static bool openOverlayPlacerDialog(HWND parent, const std::wstring& filePath) {
    OverlayPlacerState st{};
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&st.fac)))) return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(st.fac->CreateDecoderFromFilename(filePath.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec))) return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, &frame))) return false;
    ComPtr<IWICBitmapSource> oriented = frame;
    {
        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(frame->GetMetadataQueryReader(&meta))) {
            PROPVARIANT pv; PropVariantInit(&pv);
            if (SUCCEEDED(meta->GetMetadataByName(L"System.Photo.Orientation", &pv)) ||
                SUCCEEDED(meta->GetMetadataByName(L"/app1/ifd/{ushort=274}", &pv))) {
                USHORT ori = (pv.vt == VT_UI2) ? pv.uiVal : 1;
                WICBitmapTransformOptions opt = WICBitmapTransformRotate0;
                if (ori == 2) opt = WICBitmapTransformFlipHorizontal;
                else if (ori == 3) opt = WICBitmapTransformRotate180;
                else if (ori == 4) opt = WICBitmapTransformFlipVertical;
                else if (ori == 5) opt = (WICBitmapTransformOptions)(WICBitmapTransformRotate90 | WICBitmapTransformFlipHorizontal);
                else if (ori == 6) opt = WICBitmapTransformRotate90;
                else if (ori == 7) opt = (WICBitmapTransformOptions)(WICBitmapTransformRotate270 | WICBitmapTransformFlipHorizontal);
                else if (ori == 8) opt = WICBitmapTransformRotate270;
                if (opt != WICBitmapTransformRotate0) {
                    ComPtr<IWICBitmapFlipRotator> rot;
                    if (SUCCEEDED(st.fac->CreateBitmapFlipRotator(&rot)) && SUCCEEDED(rot->Initialize(frame.Get(), opt))) oriented = rot;
                }
            }
            PropVariantClear(&pv);
        }
    }
    oriented->GetSize(&st.srcW, &st.srcH);
    if (st.srcW == 0 || st.srcH == 0) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(st.fac->CreateFormatConverter(&conv)) ||
        FAILED(conv->Initialize(oriented.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }
    st.srcBmp = conv;

    // Fit initial overlay size cleanly into Island panel (aspect-correct in 3840:1289 panel coords)
    float panelAsp = 3840.0f / 1289.0f;
    float imgAsp = (float)st.srcW / (float)st.srcH;
    st.oh = 0.55f;
    st.ow = (st.oh * imgAsp) / panelAsp;
    if (st.ow > 0.65f) {
        st.ow = 0.65f;
        st.oh = (st.ow * panelAsp) / imgAsp;
    }
    st.ox = 0.5f - st.ow * 0.5f;
    st.oy = 0.5f - st.oh * 0.5f;

    static bool clsReg = false;
    if (!clsReg) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = OverlayPlacerWndProc;
        wc.hInstance = g_inst;
        wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        wc.lpszClassName = L"LimitlessOverlayPlacerD2D";
        RegisterClassExW(&wc);
        clsReg = true;
    }
    RECT wr{0, 0, kOvWinW, kOvWinH};
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;
    AdjustWindowRect(&wr, style, FALSE);
    int ww = wr.right - wr.left, wh = wr.bottom - wr.top;
    RECT pr{}; GetWindowRect(parent, &pr);
    HWND cwnd = CreateWindowExW(WS_EX_DLGMODALFRAME, L"LimitlessOverlayPlacerD2D", L"Limitless — Island Overlay",
                                style | WS_VISIBLE, pr.left + ((pr.right - pr.left) - ww) / 2,
                                pr.top + ((pr.bottom - pr.top) - wh) / 2, ww, wh, parent, nullptr, g_inst, &st);
    if (!cwnd) return false;
    BOOL dark = TRUE; DwmSetWindowAttribute(cwnd, 20, &dark, sizeof(dark));
    EnableWindow(parent, FALSE);
    MSG msg{};
    while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsWindow(cwnd)) break;
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
    EnableWindow(parent, TRUE);
    if (IsWindow(cwnd)) DestroyWindow(cwnd);
    SetForegroundWindow(parent);
    return st.applied;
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
    if (!applyKeybindSpecs(hwnd, g_kbDraft, err)) return false;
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

