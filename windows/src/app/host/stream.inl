// The video loop and its bitrate. Part of limitless.cpp, which includes it once.
// ============================================================================ Intel / USB2 Lite stream worker
// Intel uses the Iris Xe VDD with hardware HEVC on AC and lightweight CPU-staged QSV H.264 at 1920x1200@60 on battery.
// Win+L, UAC prompts and secure screensavers switch to a desktop this process can't open or capture.
static bool secureDesktopActive() {
    HDESK desk = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desk) return true;
    CloseDesktop(desk);
    return false;
}

// Keeps the frame rate by softening the picture when frames cannot be sent in time.
// Far behind (30% late) means the cable is too slow: drop at once to what actually got through.
// A little behind is often the tablet itself, which a softer picture does not cure. So a small step down is
// a trial: it stays only if it clearly reduced the late frames, otherwise the old bitrate returns.
// Climbs one step after a calm spell; a climb that fails doubles the next wait.
struct BitrateGovernor {
    int limit = 0, current = 0;
    uint64_t calmSinceMs = 0, raisedAtMs = 0, changedAtMs = 0, holdUntilMs = 0, waitMs = 6000, windowAtMs = 0;
    uint32_t windowMissed = 0, windowDue = 0;
    int trialFrom = 0;        // bitrate before a trial step, 0 when none is running
    double trialLate = 0;     // share of late frames before the trial
    static constexpr int kStart = 60;      // the tablet decodes 120 fps comfortably up to about here
    static constexpr int kTrialFloor = 25; // only a slow cable goes softer than this

    void reset(int preset, uint64_t now) {
        *this = BitrateGovernor{};
        limit = preset;
        current = std::min(preset, kStart);
        calmSinceMs = windowAtMs = now;
    }
    void change(int mbps, uint64_t now) {
        current = mbps;
        calmSinceMs = changedAtMs = now;
        startWindow(now);
    }
    void startWindow(uint64_t now) {
        windowAtMs = now;
        windowMissed = windowDue = 0;
    }
    void climbFailed(uint64_t now) {
        if (raisedAtMs && now - raisedAtMs < 10000) waitMs = std::min<uint64_t>(waitMs * 2, 60000);
        raisedAtMs = 0;
    }
    // Called every ~250 ms with what happened since the last call; returns the bitrate to use now.
    int update(uint64_t now, uint32_t missed, uint32_t due, double usedMbps) {
        // Frames already queued at the old rate still arrive late right after a change.
        if (changedAtMs && now - changedAtMs < 1000) {
            startWindow(now);
            return current;
        }
        if (due >= 10 && missed * 100 >= due * 30) {
            climbFailed(now);
            trialFrom = 0;
            int lower = bitrateStepDown(current);
            while (usedMbps > 1 && lower > usedMbps && bitrateStepDown(lower) != lower) lower = bitrateStepDown(lower);
            change(lower, now);
            return current;
        }
        windowMissed += missed;
        windowDue += due;
        if (now - windowAtMs < 1000) return current;
        const bool busy = windowDue >= 30; // a still picture says nothing about the cable
        const double late = busy ? (double)windowMissed / windowDue : 0;
        startWindow(now);
        if (trialFrom) {
            const int before = trialFrom;
            trialFrom = 0;
            if (!busy || late > trialLate * 0.6) {
                if (busy) holdUntilMs = now + 30000;
                change(before, now);
            }
        } else if (late >= 0.07) {
            if (raisedAtMs && now - raisedAtMs < 10000) {
                climbFailed(now);
                change(bitrateStepDown(current), now);
            } else if (now >= holdUntilMs && bitrateStepDown(current) >= kTrialFloor) {
                trialFrom = current;
                trialLate = late;
                change(bitrateStepDown(current), now);
            } else {
                calmSinceMs = now;
            }
        } else if (late >= 0.03) {
            calmSinceMs = now;
        } else if (busy && current < limit && now - calmSinceMs >= waitMs && usedMbps > current * 0.3) {
            change(bitrateStepUp(current, limit), now);
            raisedAtMs = now;
        }
        if (raisedAtMs && now - raisedAtMs >= 10000) {
            raisedAtMs = 0;
            waitMs = 6000;
        }
        return current;
    }
};

static void streamWorkerThreadIntel(bool lite) {

    setCurrentThreadName(lite ? L"LiteStream" : L"IntelStream");
    g_vddPointerSeparate.store(false, std::memory_order_relaxed);
    SetThreadPriority(GetCurrentThread(), lite ? THREAD_PRIORITY_NORMAL : THREAD_PRIORITY_ABOVE_NORMAL);
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    bool coInited = SUCCEEDED(coHr);
    HRESULT mfHr = MFStartup(MF_VERSION);
    bool mfInited = SUCCEEDED(mfHr);
    // Always read desktop dimensions from the capture geometry. Encoded dimensions
    // may have changed in an earlier session.
    int streamW = g_geo.capW.load(), streamH = g_geo.capH.load();
    if (lite) {
        const bool portrait = g_tabletPortrait.load();
        streamW = portrait ? kLiteHeight : kLiteWidth;
        streamH = portrait ? kLiteWidth : kLiteHeight;
    }
    if (streamW <= 0 || streamH <= 0) {
        streamW = g_geo.streamW.load();
        streamH = g_geo.streamH.load();
    }
    const int fps = streamFps(lite);
    int requestedBitrate = streamBitrate(lite);
    BitrateGovernor governor;
    governor.reset(requestedBitrate, GetTickCount64());
    int bitrate = lite ? requestedBitrate : governor.current;
    uint64_t governorAtUs = nowUs(), governorBytes = 0;
    uint32_t governorMissed = 0, governorDue = 0;
    const char* profile = lite ? "Light mode" : "Smooth mode";
    g_app.effectiveBitrateMbps.store(bitrate);
    setStatus(std::string(profile) + " stream starting...");
    Capture cap;
    // SDR stays on Intel GPU from capture through H.264 input even in Lite mode.
    // If the VDD stays in HDR on battery, send an SDR tone-mapped stream.
    cap.allowHdrGpu = !lite;
    cap.streamW = streamW;
    cap.streamH = streamH;
    bool captureReady = false, waitingForUnlock = false;
    for (int tries = 0; !captureReady && !g_app.stopWorker.load() && g_app.running.load();) {
        if (secureDesktopActive()) {
            if (!waitingForUnlock) setStatus("Waiting for Windows to unlock...");
            waitingForUnlock = true;
            tries = 0;
            Sleep(250);
            continue;
        }
        captureReady = cap.init();
        if (captureReady || ++tries >= 4) break;
        Sleep(500);
    }
    if (!captureReady) {
        setStatus(std::string(profile) + " capture init failed",
                  "The signed virtual display must be attached to Intel Iris Xe.");
        g_wantStreaming.store(false);
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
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
    MediaFoundationEncoder lenc;
    std::string lerr;
    bool encoderOk = lenc.init(streamW, streamH, fps, bitrate, !lite, 
                              cap.gpuPath ? cap.dev.Get() : nullptr, lerr, cap.hdrMode && !lite && cap.gpuPath);
    if (!encoderOk && cap.gpuPath) {
        llog("Intel D3D11 encoder input unavailable (" + lerr + "); retrying with CPU NV12 staging and hardware encoding");
        cap.allowGpuPath = false;
        encoderOk = cap.init() && lenc.init(streamW, streamH, fps, bitrate, !lite, nullptr, lerr);
    }
    if (!encoderOk) {
        llog("lite encoder init FAILED: " + lerr);
        setStatus(std::string(profile) + " encoder init failed", lerr);
        g_wantStreaming.store(false);
        cap.unmap();
        lenc.shutdown();
        g_app.streaming.store(false);
        resetStreamStats();
        releaseInjectedTouch();
        if (mfInited) MFShutdown();
        if (coInited) CoUninitialize();
        PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
        return;
    }
    const std::string streamLabel = lenc.label + " " + std::to_string(streamW) + "x" + std::to_string(streamH) +
                                    " @ " + std::to_string(fps) + " FPS";
    const char* inputLabel = cap.gpuPath ? (lenc.hdr10 ? "D3D11 P010" : "D3D11 NV12") : "CPU NV12 staging";
    sendDisplayInfo();
    llog(std::string(profile) + ": " + streamLabel + ", " + std::to_string(bitrate) + " Mbps, " + inputLabel);
    setStatus(std::string(profile) + ": " + streamLabel + " / " + inputLabel);
    std::vector<uint8_t> nv12(cap.gpuPath ? 0 : (size_t)streamW * streamH * 3 / 2);
    std::vector<uint8_t> rotBgra;
    std::vector<uint64_t> sendGapsUs;
    if (g_statsLogEnabled) sendGapsUs.reserve(128);
    uint64_t lastSendUs = 0;
    std::vector<uint8_t> pkt;
    pkt.reserve(1 << 20);
    std::atomic<uint32_t> seq{0};
    const uint64_t frameDurUs = (uint64_t)(1000000.0 / fps + 0.5);
    const uint64_t frameDurNs = 1000000000ULL / (uint64_t)fps;
    uint64_t idealSlotNs = nowNs();
    uint64_t nextDeadlineNs = idealSlotNs;
    bool firstFrameLogged = false;
    bool forceIdr = false;
    bool hasPendingFrame = false;
    bool hasGpuFrame = false;
    uint64_t pendingCapUs = 0;
    uint64_t bytes = 0, lastSecond = nowUs();
    uint32_t capInSec = 0, sendInSec = 0, repeatsInSec = 0;
    uint64_t lastGrabOkUs = nowUs();
    uint64_t lastFrameQueuedUs = 0;
    uint64_t lastFreshUs = 0;
    int grabReinitTries = 0;
    uint64_t lastCaptureCheckUs = 0;
    bool captureBlocked = false;
    // At 120 Hz, six credits absorb encoder/decoder handoff jitter without
    // stalling capture while the tablet latches the previous output buffer.
    int64_t kCreditCap = fps == 120 ? 6 : 5;
    uint64_t firstSentUs = 0;
    bool decoderAcknowledged = false;
    int captureGeneration = cap.generation;
    uint32_t creditSkipsInSecond = 0;
    const int64_t kPrimeCap = 4;
    {
        wchar_t cb[16];
        if (GetEnvironmentVariableW(L"LIMITLESS_CREDIT", cb, 16) > 0) {
            int v = _wtoi(cb);
            if (v >= 1 && v <= 16) kCreditCap = v;
        }
    }
    g_app.renderedSeq.store(-1);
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
        const uint64_t now = nowNs();
        uint64_t rem = nextDeadlineNs > now ? nextDeadlineNs - now : 0;
        if (rem == 0) { SwitchToThread(); return; }
        uint64_t waitNs = rem < maxNs ? rem : maxNs;
        if (hPace) {
            LARGE_INTEGER due;
            LONGLONG ticks = (LONGLONG)((waitNs + 99) / 100);
            if (ticks < 1) ticks = 1;
            due.QuadPart = -ticks;
            if (SetWaitableTimer(hPace, &due, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject(hPace, 20);
            } else {
                Sleep(1);
            }
        } else {
            Sleep(1);
        }
    };

    while (!g_app.stopWorker.load() && g_app.running.load()) {
        bool didWork = false;
        if (!lite) {
            const int selectedBitrate = streamBitrate(false);
            const uint64_t govNow = nowUs();
            if (selectedBitrate == requestedBitrate && govNow - governorAtUs >= 250000) {
                const double usedMbps = governorBytes * 8.0 / (double)(govNow - governorAtUs);
                const int next = governor.update(GetTickCount64(), governorMissed, governorDue, usedMbps);
                if (next != bitrate && lenc.updateBitrate(next)) {
                    llog("smooth: bitrate " + std::to_string(bitrate) + " -> " + std::to_string(next) + " Mbps (" +
                         std::to_string(governorMissed) + " of " + std::to_string(governorDue) + " frames late, using " +
                         std::to_string((int)usedMbps) + ")");
                    bitrate = next;
                    g_app.effectiveBitrateMbps.store(bitrate);
                    g_lastStreamFormat.store((uint64_t)streamW | ((uint64_t)streamH << 16) |
                                             ((uint64_t)fps << 32) | ((uint64_t)bitrate << 48));
                }
                governorAtUs = govNow;
                governorBytes = 0;
                governorMissed = governorDue = 0;
            }
            if (selectedBitrate != requestedBitrate) {
                requestedBitrate = selectedBitrate;
                governor.reset(selectedBitrate, GetTickCount64());
                const int target = governor.current;
                // Prefer a live update only if the driver reports the requested value.
                // If that fails, re-open with the new media type and restore the prior
                // configuration if initialization fails.
                std::string rerr;
                const bool hdr = cap.hdrMode && cap.gpuPath;
                auto* device = cap.gpuPath ? cap.dev.Get() : nullptr;
                if (lenc.updateBitrate(target) ||
                    lenc.init(streamW, streamH, fps, target, true, device, rerr, hdr)) {
                    bitrate = target;
                } else {
                    llog("Intel encoder bitrate rejected: " + rerr);
                    if (!lenc.init(streamW, streamH, fps, bitrate, true, device, rerr, hdr)) {
                        setStatus("Intel encoder bitrate recovery failed", rerr);
                        break;
                    }
                    setStatus("Requested bitrate unavailable", "The previous bitrate was restored.");
                }
                g_app.effectiveBitrateMbps.store(bitrate);
                g_lastStreamMeasuredMbpsX100.store(0);
                g_lastStreamFormat.store((uint64_t)streamW | ((uint64_t)streamH << 16) |
                                         ((uint64_t)fps << 32) | ((uint64_t)bitrate << 48));
                hasPendingFrame = false;
                forceIdr = true;
                sendStreamMode();
            }
        }
        if (cap.generation != captureGeneration) {
            captureGeneration = cap.generation;
            g_geo.capL.store(cap.rect.left);
            g_geo.capT.store(cap.rect.top);
            g_geo.capR.store(cap.rect.right);
            g_geo.capB.store(cap.rect.bottom);
            hasPendingFrame = false;
            hasGpuFrame = false;
            if (!cap.gpuPath) nv12.resize((size_t)streamW * streamH * 3 / 2);
            std::string rerr;
            if (!lenc.init(streamW, streamH, fps, bitrate, !lite, 
                           cap.gpuPath ? cap.dev.Get() : nullptr, rerr, cap.hdrMode && !lite && cap.gpuPath)) {
                llog("Intel encoder rebind failed (" + rerr + ")");
                setStatus("Intel capture device changed", rerr);
                break;
            }
            forceIdr = true;
            llog(std::string("Intel capture/encoder rebound (") + (lenc.hdr10 ? "HDR10 Main10 P010" : "SDR NV12") + ")");
        }
        if (g_app.forceIdr.exchange(false)) forceIdr = true;

        // 1. Poll Media Foundation async events (non-blocking; fast loop so NeedInput is not missed
        //    by waiting for the next 16.67 ms capture slot).
        uint64_t tEnc0 = nowUs();
        if (!lenc.pollEvents()) {
            llog("lite encoder poll error: " + lenc.err);
            setStatus(std::string(profile) + " encode error", lenc.err);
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
                    h[36] = lenc.hevc ? 1 : 2;
                    putU16(h + 38, (uint16_t)streamW);
                    putU16(h + 40, (uint16_t)streamH);
                    putU32(h + 44, (uint32_t)frameDurUs);
                    putU32(h + 48, payloadSize);
                };
                const uint32_t hdrFlag = lenc.hdr10 ? 4u : 0u;
                if ((s == 0 || key) && !lenc.configCache.empty()) {
                    appendHeader(s, lp.capUs, lp.capUs, nowUs(), 2u | hdrFlag, (uint32_t)lenc.configCache.size());
                    pkt.insert(pkt.end(), lenc.configCache.begin(), lenc.configCache.end());
                }
                appendHeader(s, lp.capUs, lp.capUs, nowUs(), (key ? 1u : 0u) | hdrFlag, (uint32_t)lp.data.size());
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
                    firstSentUs = tS1;
                    g_lastStreamMeasuredMbpsX100.store(0);
                    g_lastStreamFormat.store((uint64_t)streamW | ((uint64_t)streamH << 16) |
                                             ((uint64_t)fps << 32) | ((uint64_t)bitrate << 48));
                    sendStreamMode();
                    llog("first frame sent +" + std::to_string((tS1 - g_launchBeginUs.load()) / 1000) + "ms");
                }
                bytes += pkt.size();
                governorBytes += pkt.size();
                governorDue++;
                if (g_statsLogEnabled && lastSendUs) sendGapsUs.push_back(tS1 - lastSendUs);
                lastSendUs = tS1;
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

        if (firstSentUs && !decoderAcknowledged) {
            const int64_t rendered = g_app.renderedSeq.load();
            if (rendered >= 0 && rendered < (int64_t)seq.load() && g_app.devPresented.load() > 0) {
                decoderAcknowledged = true;
                if (g_app.mode.load() == 0) sendStreamMode(true);
                llog(std::string("tablet acknowledged ") + profile + " at " + std::to_string(fps) + " fps");
            }
        }

        // 3. Capture & convert on the selected refresh grid (always latest frame; a frame
        //    that has not been submitted to the encoder yet is simply replaced by the newer capture).
        uint64_t nowNsNow = nowNs();
        if (nowNsNow >= nextDeadlineNs) {
            auto advanceSchedule = [&]() {
                idealSlotNs += frameDurNs;
                // Skip a missed slot instead of issuing back-to-back low-power frames.
                if (idealSlotNs <= nowNsNow) idealSlotNs = nowNsNow + frameDurNs;
                nextDeadlineNs = idealSlotNs;
            };
            const auto [inFlight, creditLimit] = creditState();
            if (inFlight >= creditLimit) {
                // Feedback can arrive just after the slot fires. Give a moving 120 Hz
                // desktop a short retry window before dropping an entire 8.33 ms slot.
                // Keep the same credit ceiling and do no GPU work during the wait.
                const uint64_t creditDeadlineNs = idealSlotNs + 2400000ULL;
                if (fps == 120 && nowNsNow < creditDeadlineNs) {
                    nextDeadlineNs = std::min<uint64_t>(creditDeadlineNs, nowNsNow + 600000ULL);
                    waitSlice(600000ULL);
                    continue;
                }
                ++creditSkipsInSecond;
                ++governorMissed;
                ++governorDue;
                advanceSchedule();
                continue;
            }
            uint64_t tG0 = nowUs();
            bool fresh = false;
            bool grabbed = false;
            uint64_t capturedUs = tG0;
            if (cap.gpuPath) {
                // A moving 120 Hz desktop may present just after the capture tick.
                // Allow DXGI to wait briefly in that case. Idle and 60 fps profiles
                // remain non-blocking, and a missed slot never creates extra credit.
                // A picture that has been still for a while: sleep until Windows reports a change
                // instead of asking every frame. Nothing else may be waiting for this thread.
                const bool still = tG0 - lastFreshUs > 500000ULL && !forceIdr && !hasPendingFrame && hasGpuFrame &&
                                   lenc.submittedTimes.empty() && lenc.outQueue.empty();
                const UINT timeoutMs = still ? 40u : fps == 120 && tG0 - lastFreshUs < 100000ULL ? 2u : 0u;
                cap.pumpGpu(timeoutMs, 3);
                if (cap.generation != captureGeneration) continue;
                fresh = cap.takeGpu(capturedUs);
                hasGpuFrame = hasGpuFrame || fresh;
                grabbed = hasGpuFrame;
            } else {
                grabbed = cap.grab(fresh, true);
                if (cap.generation != captureGeneration) continue;
            }
            if (!cap.dupl) {
                // The screen went away and its textures with it, so a kept frame can no longer be encoded.
                hasGpuFrame = hasPendingFrame = fresh = grabbed = false;
            }
            uint64_t tG1 = nowUs();
            if (!grabbed) {
                if (cap.dupl) {
                    // Static desktop before first AcquireNextFrame S_OK: keep waiting without re-initing DXGI.
                    lastGrabOkUs = nowUs();
                } else if (nowUs() - lastCaptureCheckUs > 500000ULL) {
                    // Capture was taken away. Wait out a lock screen or UAC prompt for as long as it
                    // lasts; any other failure gets a limited number of attempts.
                    lastCaptureCheckUs = nowUs();
                    if (secureDesktopActive()) {
                        if (!captureBlocked) {
                            captureBlocked = true;
                            llog("capture paused: Windows secure desktop is active");
                            setStatus("Paused while Windows is locked");
                        }
                        grabReinitTries = 0;
                    } else {
                        grabReinitTries++;
                        llog("capture stalled; re-init attempt " + std::to_string(grabReinitTries));
                        if (cap.init()) {
                            lastGrabOkUs = nowUs();
                            if (captureBlocked) setStatus(std::string(profile) + " streaming");
                            captureBlocked = false;
                        } else if (grabReinitTries >= 10) {
                            setStatus("Capture lost", "Display capture unavailable");
                            advanceSchedule();
                            break;
                        }
                    }
                }
            } else {
                lastGrabOkUs = nowUs();
                grabReinitTries = 0;
                if (fresh) {
                    ++capInSec;
                    lastFreshUs = tG1;
                }
                // Avoid encoding a duplicate whenever the compositor misses a tick.
                // Keep one pending fresh image until the encoder asks for input.
                const bool keepaliveDue = lastGrabOkUs - lastFrameQueuedUs >= 250000ULL;
                if (!fresh && (hasPendingFrame || (!forceIdr && !keepaliveDue))) {
                    cap.unmap();
                    advanceSchedule();
                    continue;
                }
                uint64_t tC0 = nowUs();
                int activeH = g_geo.activeH.load(), barTop = g_geo.barTop.load();
                if (cap.mapped && cap.hdrMode) {
                    convertHdrToNv12(cap.mapped, cap.mappedPitch, cap.srcW, cap.srcH, cap.capFormat, cap.rotDeg,
                                     nv12.data(), streamW, streamH, activeH, barTop);
                } else if (cap.mapped && cap.rotDeg == 0) {
                    convertBgraToNv12(cap.mapped, cap.mappedPitch, cap.w, cap.h, nv12.data(), streamW, streamH, activeH, barTop);
                } else if (cap.mapped) {
                    int dw = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcH : cap.srcW;
                    int dh = (cap.rotDeg == 90 || cap.rotDeg == 270) ? cap.srcW : cap.srcH;
                    rotBgra.resize((size_t)dw * dh * 4);
                    rotateBgraCpu(cap.mapped, cap.mappedPitch, cap.srcW, cap.srcH, rotBgra.data(), cap.rotDeg);
                    convertBgraToNv12(rotBgra.data(), dw * 4, dw, dh, nv12.data(), streamW, streamH, activeH, barTop);
                }
                cap.unmap();
                uint64_t tC1 = nowUs();
                if (!fresh) ++repeatsInSec;
                pendingCapUs = capturedUs;
                lastFrameQueuedUs = lastGrabOkUs;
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
            if (hasPendingFrame && lenc.canSubmit() && outstanding < capNow) {
                uint64_t tSub0 = nowUs();
                bool submitted = lenc.submitFrame(nv12.data(), cap.ctx.Get(), cap.nv12Tex.Get(),
                                                  pendingCapUs, frameDurUs, forceIdr);
                g_dbgEncUs += nowUs() - tSub0;
                if (!submitted && !lenc.err.empty()) {
                    llog("lite encoder submit error: " + lenc.err);
                    setStatus(std::string(profile) + " encode error", lenc.err);
                    break;
                }
                if (submitted) {
                    hasPendingFrame = false;
                    forceIdr = false;
                    didWork = true;
                }
            }
        }

        // 5. Once-per-second stats (same log format as the normal worker).
        uint64_t now = nowUs();
        if (now - lastSecond >= 1000000) {
            double dt = (double)(now - lastSecond) / 1000000.0;
            uint32_t capFpsX100 = (uint32_t)(capInSec / dt * 100);
            uint32_t sendFpsX100 = (uint32_t)(sendInSec / dt * 100);
            g_app.captureFpsX100.store(capFpsX100);
            g_app.sendFpsX100.store(sendFpsX100);
            g_app.mbpsX100.store((uint32_t)(bytes * 8.0 / 1e6 / dt * 100));
            if (sendInSec) g_lastStreamMeasuredMbpsX100.store(g_app.mbpsX100.load());
            bytes = 0; capInSec = 0; sendInSec = 0; lastSecond = now;
            if (g_dbgFrames > 0) {
                if (g_statsLogEnabled) {
                    FILE* lf = nullptr;
                    char lp[MAX_PATH];
                    GetTempPathA(MAX_PATH, lp);
                    strcat(lp, "limitless_host_stats.log");
                    lf = fopen(lp, "a");
                    if (lf) {
                        uint64_t sendP95Us = 0;
                        if (!sendGapsUs.empty()) {
                            size_t rank = (sendGapsUs.size() * 95 + 99) / 100 - 1;
                            std::nth_element(sendGapsUs.begin(), sendGapsUs.begin() + rank, sendGapsUs.end());
                            sendP95Us = sendGapsUs[rank];
                        }
                        fprintf(lf, "t=%.1f frames=%d capFps=%.1f q=%d grab=%.2fms conv=%.2fms enc=%.2fms send=%.2fms sentFps=%.1f mbps=%.1f tgt=%d devFps=%.1f e2e=%.1fms drops=%u inflight=%u skip=%u repeatSlots=%u sendGapP95us=%llu\n",
                                now / 1e6, g_dbgFrames, g_app.captureFpsX100.load() / 100.0, cap.ringCount,
                                g_dbgGrabUs / 1000.0 / g_dbgFrames, g_dbgConvUs / 1000.0 / g_dbgFrames,
                                g_dbgEncUs / 1000.0 / g_dbgFrames, g_dbgSendUs / 1000.0 / g_dbgFrames,
                                g_app.sendFpsX100.load() / 100.0, g_app.mbpsX100.load() / 100.0, bitrate,
                                g_app.devFpsX100.load() / 100.0, g_app.devE2eAvgUs.load() / 1000.0, g_app.devDropped.load(),
                                g_app.inFlight.load(), creditSkipsInSecond, repeatsInSec, (unsigned long long)sendP95Us);
                        fclose(lf);
                    }
                }
                g_dbgGrabUs = g_dbgConvUs = g_dbgEncUs = g_dbgSendUs = 0; g_dbgFrames = 0;
            }
            creditSkipsInSecond = 0;
            repeatsInSec = 0;
            sendGapsUs.clear();
        }

        // Poll while the encoder or credit window has work. On a static desktop wait
        // until the next capture slot, so this loop doesn't keep the CPU awake.
        auto [outstanding2, capNow2] = creditState();
        bool immediate = !lenc.outQueue.empty() && outstanding2 < capNow2;
        bool waiting = hasPendingFrame || !lenc.submittedTimes.empty() || outstanding2 >= capNow2;
        if (!immediate && !didWork) waitSlice(waiting ? (lite ? 3000000ULL : 1000000ULL) : frameDurNs);
    }
    cap.unmap();
    if (hPace) CloseHandle(hPace);
    lenc.shutdown();
    if (mfInited) MFShutdown();
    if (coInited) CoUninitialize();
    llog(std::string(profile) + " worker exit stopWorker=" + std::to_string((int)g_app.stopWorker.load()));
    if (!g_app.stopWorker.load()) g_wantStreaming.store(false);
    {
        SOCKET vs = g_videoSock.exchange(INVALID_SOCKET);
        if (vs != INVALID_SOCKET) { shutdown(vs, SD_BOTH); closesocket(vs); }
    }
    g_app.streaming.store(false);
    resetStreamStats();
    releaseInjectedTouch();
    PostMessageW(g_hwnd, WM_APP + 12, 0, 0);
}

