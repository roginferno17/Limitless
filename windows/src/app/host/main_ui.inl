// The laptop window. Part of limitless.cpp, which includes it once.
static void uiBuildButtons(float w) {
    g_buttons.clear();
    bool conn = g_app.connected.load();
    if (g_showSettings) {
        const bool isLeftSide = g_tabletSide.load() == 1;
        g_buttons.push_back({kBtnTabletSideLeft, D2D1::RectF(w - 322, 149, w - 197, 181), L"LEFT", isLeftSide ? 2 : 0, true});
        g_buttons.push_back({kBtnTabletSideRight, D2D1::RectF(w - 189, 149, w - 64, 181), L"RIGHT", isLeftSide ? 0 : 2, true});
        const bool isLimStyle = g_islandStyle.load() == 1;
        g_buttons.push_back({kBtnIslandStyleDynamic, D2D1::RectF(w - 322, 197, w - 197, 229), L"DYNAMIC", isLimStyle ? 0 : 2, true});
        g_buttons.push_back({kBtnIslandStyleLimitless, D2D1::RectF(w - 189, 197, w - 64, 229), L"LIMITLESS", isLimStyle ? 2 : 0, true});
        g_buttons.push_back({kBtnIslandOverlay, D2D1::RectF(w - 434, 244, w - 330, 276), L"OVERLAY", hasCustomOverlayImage() ? 2 : 0, true});
        g_buttons.push_back({kBtnPill1, D2D1::RectF(w - 322, 244, w - 197, 276), L"UPPER (1ST)", hasCustomPillImage(0) ? 2 : 0, true});
        g_buttons.push_back({kBtnPill2, D2D1::RectF(w - 189, 244, w - 64, 276), L"LOWER (2ND)", hasCustomPillImage(1) ? 2 : 0, true});
        g_buttons.push_back({kBtnAct1, D2D1::RectF(w - 384, 290, w - 282, 322), L"SPEAKER", hasCustomPillImage(2) ? 2 : 0, true});
        g_buttons.push_back({kBtnAct2, D2D1::RectF(w - 274, 290, w - 172, 322), L"CAMERA", hasCustomPillImage(3) ? 2 : 0, true});
        g_buttons.push_back({kBtnAct3, D2D1::RectF(w - 164, 290, w - 64, 322), L"SNIP", hasCustomPillImage(4) ? 2 : 0, true});
        for (int i = 0; i < KB_COUNT; i++) {
            g_buttons.push_back({kBtnKeybindFirst + i, uiKeybindRowRect(w, i), L"", 0, true});
        }
        const float btnY0 = 592.0f, btnY1 = 638.0f;
        g_buttons.push_back({kBtnSettingsReset, D2D1::RectF(40.0f, btnY0, 250.0f, btnY1), L"RESET DEFAULTS", 0, true});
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
    {
        int rm = clampResolutionMode(g_app.resolutionMode.load());
        const float buttonWidth = 156.0f, gap = 10.0f;
        float x = w - 40 - 26 - kResolutionCount * buttonWidth - (kResolutionCount - 1) * gap;
        for (int i = 0; i < kResolutionCount; ++i) {
            g_buttons.push_back({kResolutionButtonFirst + i, D2D1::RectF(x, 286, x + buttonWidth, 322),
                                 kResolutionPresets[i].label, rm == i ? 2 : 0, true});
            x += buttonWidth + gap;
        }
    }
    const wchar_t* pmodes[2] = {L"SMOOTH", L"LIGHT"};
    const float optX0P = w - 40 - 26 - 238;
    for (int i = 0; i < 2; i++) {
        bool active = (g_lightChosen.load() ? 1 : 0) == i;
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
    bool hotkeyOk = unlockKeybind() >= 0;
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
        drawText(L"SETTINGS", D2D1::RectF(m, 92, 320, 108), g_fmtMono.Get(), bOnDim.Get());
        drawText(L"ISLAND & KEYBINDS", D2D1::RectF(m, 108, w - 80, 142), g_fmtTitle.Get(), bOn.Get());
        panel(D2D1::RectF(m, 144, w - m, 186), 18);
        drawText(L"TABLET DISPLAY SIDE", D2D1::RectF(m + 28, 151, w - 334, 179), g_fmtVal.Get(), bText.Get());
        panel(D2D1::RectF(m, 192, w - m, 234), 18);
        drawText(L"DYNAMIC ISLAND TYPE", D2D1::RectF(m + 28, 199, w - 334, 227), g_fmtVal.Get(), bText.Get());
        panel(D2D1::RectF(m, 240, w - m, 280), 18);
        drawText(L"LIMITLESS PILLS", D2D1::RectF(m + 28, 246, w - 334, 274), g_fmtVal.Get(), bText.Get());
        panel(D2D1::RectF(m, 286, w - m, 326), 18);
        drawText(L"LIMITLESS BUTTONS", D2D1::RectF(m + 28, 292, w - 394, 320), g_fmtVal.Get(), bText.Get());
        for (int i = 0; i < KB_COUNT; i++) {
            D2D1_RECT_F row = uiKeybindRowRect(w, i);
            bool cap = (g_captureKb == i);
            bool hot = (g_hotButton == kBtnKeybindFirst + i);
            panel(row, 18);
            if (cap) {
                ComPtr<ID2D1SolidColorBrush> tint = solid(0xEE0039, 0.14f);
                fillRR(row, 18, tint.Get());
                strokeRR(row, 18, bAccent.Get(), 1.8f);
            } else if (hot) {
                strokeRR(row, 18, bPink.Get(), 1.4f);
            }
            drawText(widenStr(kKeybindDefs[i].title), D2D1::RectF(row.left + 28, row.top + 8, row.right - 306, row.top + 36), g_fmtVal.Get(), cap ? bOn.Get() : bText.Get());
            D2D1_RECT_F pill = D2D1::RectF(row.right - 282, row.top + 5, row.right - 24, row.top + 39);
            std::wstring label = cap ? L"PRESS KEYS..." : widenStr(g_kbDraft[i]);
            if (cap) {
                activePill(pill, 18);
                drawText(label, pill, g_fmtOpt.Get(), bOn.Get());
            } else {
                ComPtr<ID2D1SolidColorBrush> pbr = hot ? solid(0xFDEBF0) : solid(0xFFFFFF);
                fillRR(pill, 18, pbr.Get());
                drawText(label, pill, g_fmtOpt.Get(), bBlack.Get());
            }
        }
        std::wstring msg;
        bool msgOk = g_settingsMsgOk;
        if (g_captureKb >= 0) {
            msg = L"PRESS KEYS (ESC CANCELS)";
            msgOk = true;
        } else if (!g_settingsMsg.empty() && !msgOk) {
            msg = widenStr(g_settingsMsg);
        }
        if (!msg.empty()) {
            drawText(msg, D2D1::RectF(m, 560, w - m, 586), g_fmtMonoMed.Get(), g_captureKb >= 0 ? bPink.Get() : bError.Get());
        }
        for (auto& b : g_buttons) {
            if (b.id == kBtnTabletSideLeft || b.id == kBtnTabletSideRight ||
                b.id == kBtnIslandStyleDynamic || b.id == kBtnIslandStyleLimitless ||
                b.id == kBtnIslandOverlay || b.id == kBtnPill1 || b.id == kBtnPill2 ||
                b.id == kBtnAct1 || b.id == kBtnAct2 || b.id == kBtnAct3) {
                bool hot = g_hotButton == b.id;
                bool on = b.style == 2;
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
            if (b.id != kBtnSettingsBack && b.id != kBtnSettingsReset) continue;
            bool hot = g_hotButton == b.id;
            if (hot) fillRR(b.rect, 22, bCoreHover.Get());
            else fillRR(b.rect, 22, bCore.Get());
            strokeRR(b.rect, 22, hot ? bPink.Get() : bLine.Get(), hot ? 1.4f : 1.0f);
            drawText(b.label, b.rect, g_fmtOpt.Get(), hot ? bText.Get() : bDim.Get());
        }
        HRESULT hrS = g_rt->EndDraw();
        if (hrS == D2DERR_RECREATE_TARGET) g_rt.Reset();
        return;
    }

    // ---------------------------------------------------------------- session block
    drawText(L"SESSION", D2D1::RectF(m, 100, 320, 118), g_fmtMono.Get(), bOnDim.Get());
    std::string error;
    {
        std::lock_guard<std::mutex> lk(g_app.statusMu);
        error = g_app.error;
    }
    const wchar_t* stateTitle = streaming ? L"Live on tablet" : (conn ? L"Connected" : L"Ready");
    drawText(stateTitle, D2D1::RectF(m, 118, w - 300, 160), g_fmtTitle.Get(), bOn.Get());
    if (!error.empty()) drawText(widenStr(error), D2D1::RectF(m, 164, w - 290, 184), g_fmtMono.Get(), bPink.Get());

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
        if (g_liteActive.load() != 0) {
            float rw = measureW(L"RESOLUTION", g_fmtMonoMed.Get());
            drawText(L"LITE", D2D1::RectF(m + 28 + rw + 18, 286, m + 260, 326), g_fmtMono.Get(), bPink.Get());
        }
        for (auto& b : g_buttons) {
            if (!isResolutionButton(b.id)) continue;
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
    drawText(L"BITRATE", D2D1::RectF(m + 28, 354, m + 200, 398), g_fmtMonoMed.Get(), bDim.Get());
    float bpW = measureW(L"BITRATE", g_fmtMonoMed.Get());
    bool liteUi = g_liteActive.load() != 0;
    if (liteUi) {
        drawText(L"10 Mbps", D2D1::RectF(m + 28 + bpW + 18, 354, m + 380, 398), g_fmtMono.Get(), bPink.Get());
    } else {
        int effBr = g_app.effectiveBitrateMbps.load();
        int preBr = g_app.bitrateMbps.load();
        if (streaming && effBr != preBr) {
            wchar_t ab[32];
            swprintf(ab, 32, L"AUTO %d", effBr);
            drawText(ab, D2D1::RectF(m + 28 + bpW + 18, 354, w - 40 - 26 - 456 - 70, 398), g_fmtMono.Get(), bAccent.Get());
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

    // ---------------------------------------------------------------- stream mode row
    D2D1_RECT_F pwr = D2D1::RectF(m, 410, w - m, 470);
    panel(pwr, 20);
    drawText(L"STREAM MODE", D2D1::RectF(m + 28, 422, m + 180, 466), g_fmtMonoMed.Get(), bDim.Get());
    {
        // Says what is running, which on battery can differ from the button that is lit.
        const bool liteNow = g_liteActive.load() != 0;
        std::wstring live = liteNow ? L"LIGHT  60 FPS" : L"SMOOTH  120 FPS";
        if (liteNow && !g_app.acOnline.load()) live = L"ON BATTERY: " + live;
        const float optX0P = w - 40 - 26 - 238;
        drawText(live, D2D1::RectF(m + 190, 422, optX0P - 16, 466), g_fmtMonoRight.Get(), liteNow ? bAccent.Get() : bDim.Get());
    }
    for (auto& b : g_buttons) {
        if (b.id < 60 || b.id > 61) continue;
        bool active = b.style == 2;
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
        if (unlockKeybind() < 0) {
            float dlW = measureW(L"DISPLAY LOCK", g_fmtMonoMed.Get());
            drawText(L"HOTKEY UNAVAILABLE", D2D1::RectF(m + 28 + dlW + 18, 490, w - 40 - 26 - 264, 534), g_fmtMono.Get(), bPink.Get());
        }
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
        for (auto& b : g_buttons) {
            if (b.id != 82) continue;
            bool active = b.style == 2;
            bool hot = g_hotButton == b.id;
            if (active) activePill(b.rect, 20);
            else if (hot) { fillRR(b.rect, 20, bCoreHover.Get()); strokeRR(b.rect, 20, bLine.Get(), 1.0f); }
            drawText(b.label, b.rect, g_fmtOpt.Get(), active ? bOn.Get() : (b.enabled ? (hot ? bText.Get() : bDim.Get()) : bFaint.Get()));
        }
    }

    // ---------------------------------------------------------------- footer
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

