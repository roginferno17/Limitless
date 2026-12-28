// Numbers sent to the tablet once a second. Part of limitless.cpp, which includes it once.
// ============================================================================ telemetry
static void telemetryThread() {
    setCurrentThreadName(L"Telemetry");
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (g_app.running.load() && !g_telStop.load()) {
        uint64_t cycleStart = nowUs();
        if (g_telSock.load() == INVALID_SOCKET) {
            Sleep(100);
            continue;
        }
        const bool deckVisible = g_app.mode.load() == 2;
        const bool islandVisible = g_app.islandExpanded.load();
        const bool showDetails = deckVisible || islandVisible;
        if (g_liteActive.load() && !showDetails) { // Light mode: nothing on the tablet shows these numbers
            Sleep(250);
            continue;
        }
        std::string app = deckVisible ? foregroundProcessName() : "";
        bool live = g_app.streaming.load();
        double sSend = live ? g_app.sendFpsX100.load() / 100.0 : 0.0;
        double sLat = live ? g_app.devE2eAvgUs.load() / 1000.0 : 0.0;
        char numBuf[64];
        int masterPct = 0;
        bool masterMuted = false;
        bool masterOk = showDetails && audioMasterGet(masterPct, masterMuted);
        std::string audioJson = "{\"master\":";
        audioJson += masterOk ? std::to_string(masterPct) : "null";
        audioJson += ",\"muted\":";
        audioJson += masterOk ? (masterMuted ? "true" : "false") : "null";
        audioJson += ",\"mixer\":[";
        if (showDetails) {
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
            if ((++pollTick % 2) == 0 && (deckVisible || islandVisible)) sendAudioLevel(false);
        }
    }

}

