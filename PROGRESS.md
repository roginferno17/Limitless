# PROGRESS.md — work log

## 2026-12-15 — Session 1 (Plan approved; Phase 0 complete, Phase 1 mostly done)

### Done
- Workspace initialized (`git init -b main`), docs set created (AGENTS, ARCHITECTURE, HARDWARE_REPORT, PIPELINE,
  SECURITY, THIRD_PARTY_NOTICES, BENCHMARKS, PROGRESS, README, protocol/protocol.md). Git commit created.
- Environment verified: VS 2022 BuildTools MSVC 14.44 + CMake/Ninja (`Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`)
  + Win SDK 10.0.26100; JDK 21; Android SDK 34/35/36; Gradle 8.14.3 + AGP 8.13.0 + Kotlin 2.2.20 (offline cache);
  adb 37; no ffmpeg; shell not elevated; `nvEncodeAPI64.dll` export is `NvEncodeAPICreateInstance`; CUDA via nvcuda.dll.
- **Android app** (`android/`, package `dev.limitless.app`, Kotlin, no AndroidX, Gradle wrapper generated):
  MainActivity fullscreen sensorLandscape, keep-screen-on, 120 Hz display mode request + `Surface.setFrameRate(120)`,
  SurfaceView + native HUD OverlayView; servers on 127.0.0.1: video 44001, control 44002, telemetry 44003;
  handshake + session token; VFrame 52-byte header; `VideoDecoder` async MediaCodec → SurfaceView with blocking
  backpressure (cap 3), `URGENT_DISPLAY` handler thread, stats (decoded/presented/decode avg/e2e EMA), `VStats`
  every 250 ms, PING/PONG clock sync, telemetry JSON every 1 s; auto-restart codec + RequestIdr on failure/stall.
  Built APK 2.5 MB, installed on `dd5697a0` (after enabling MIUI "Install via USB", see below), launched via `am start`.
- **Windows host tool** (`windows/src/tools/pattern_host.cpp`, CMake preset `windows-x64`): dynamic NVENC (CUDA input
  via nvcuda.dll, nv-codec-headers in `windows/third_party/nv-codec-headers`), HEVC/H.264, ULL tuning, P1–P7, CBR,
  1-frame VBV, no B-frames, keyint / intra-refresh options, NV12 test pattern with frame counter + moving bars +
  noise patch, protocol packeting (CONFIG + VFrame), control reader (PONG offset, VStats, RequestIdr), CSV output.
- **Phase 1 measurements** (see BENCHMARKS.md §2): verified genuine 120 fps HEVC 1920×1200 at 25–60 Mbps with
  0 drops and 11–25 ms clock-synced decode-complete latency; 2560×1600@120 borderline (~118–120 fps at 60 Mbps
  but latency drifts; ~110 fps at 110–120 Mbps); H.264 slower; >80 Mbps actual at 1080p120 not sustainable;
  charging confirmed during streaming (20 % → 46 %, 2.55–3.0 A, 28.7 °C).
- **MIUI install hurdle solved:** "Install via USB" toggle in Developer options required network verification.
  Provided internet to the tablet via Windows Mobile Hotspot (shared S23 USB-tethering profile), verified toggle
  and installed APK; afterward stopped hotspot and forgot the hotspot network on the tablet. No other OS changes.
- Host angle explored: `c2.qti.*` codec names fail on this build; hardware codecs are `OMX.qcom.video.decoder.hevc/.avc`;
  `OnFrameRenderedListener` under-reports (use `releaseOutputBuffer(true)` counter); host pacing underflow fixed.
- Local helper: `tools/local_proxy.py` (unused fallback), `tools/sf_latency.sh` (SurfaceFlinger latency sampler).

### Open / next
1. **Host-side in-flight credit limiter** (planned v1.1): device sends `renderedSeq` in `VStats`; host keeps
   in-flight frames ≤ 3 and skips capture before encoding when behind → bounded latency when decoder ≈ source fps.
2. Re-run 1920×1200@120 HEVC 60 Mbps with credit limiter (expect stable ≤15 ms E2E, 0 drops, 30–60 min soak with
   battery/thermal CSV) → complete Phase 1; try decoder optimisations for 2560×1600@120.
3. Phase 2: D3D11 DXGI Desktop Duplication capture + zero-copy NVENC D3D11 encode (replace pattern input); QSV via
   oneVPL; PresentMon A/B.
4. Phase 3: install signed Virtual-Display-Driver (needs UAC elevation), configure 1920×1200@120 / 60 + fallback
   modes, capture VDD output.
5. Note for next session: adb forwards tcp:44001-44003 are currently set; app `dev.limitless.app` is installed
   and may still be foreground on the tablet. Tablet battery was 46 % and charging on lower USB-C at session end.
   S23 remains untouched on TB4.
