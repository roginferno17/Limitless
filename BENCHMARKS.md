# BENCHMARKS.md

All numbers are measured on the target hardware unless marked **[R]** (reported capability) or **[A]** (assumption).
Methods: continuously changing NVENC test pattern (24-bit frame counter blocks + moving bright bar + moving dark
band + per-frame noise patch) streamed over the Limitless v1 protocol via `adb forward`; device-side counters from
`VStats` (decoded/presented = frames handed to SurfaceFlinger via `releaseOutputBuffer(true)`); internal latency =
device clock + PING/PONG offset − host `captureUs` (EMA), measured at decode-complete. External glass-to-glass
(240 fps camera) not yet measured. No fabricated numbers.

## 2026-12-25 — Fix pipeline measurements (stand-in tablet)

The first two tables were measured with a stand-in tablet program receiving the stream over loopback. The real tablet, its
decoder and the USB cable were **not** involved in those. The "game" is a test program, not a real game.

| What | Before | After |
|---|---|---|
| Smooth, free link | 119-120 fps | 119-120 fps |
| Smooth, link limited to 60 Mbps | 56 fps | 103-119 fps |
| Smooth, link limited to 30 Mbps | 28 fps | 115-118 fps |
| Bitrate back to 80-120 Mbps after the link recovers | - | about 25-45 s |
| Longest mouse freeze, Island open, switching to Light | 194.5 ms | 33 ms |
| Longest mouse freeze, Island open, switching to Smooth | 206 ms | 28.5 ms |
| Longest mouse freeze, Island open, reconnecting | 82.7 ms | 1.7 ms |
| Host processor use, still picture | 7.9% of one core | 2.5% of one core |
| Pointer thread | 1.2% of one core | 0.35% of one core |

| Test game on | Limitless closed | Limitless streaming |
|---|---|---|
| Laptop screen, graphics-heavy | 91.9 fps | 92.1 fps |
| Laptop screen, processor-heavy | 33.5 fps | 33.2 fps |
| Tablet screen, graphics-heavy | - | about 69-71 fps |

### Same day, real tablet over USB

Full-screen moving noise, the worst case, 1920x1200 Smooth, 7 s averages:

| Fixed bitrate | Frames shown per second | Skipped per second | Delay |
|---|---|---|---|
| 10 Mbps | 101 | 12 | 45 ms |
| 25 Mbps | 96 | 5 | 39 ms |
| 40 Mbps | 95 | 18 | 51 ms |
| 60 Mbps | 92 | 15 | 55 ms |
| 80 Mbps | 89 | 18 | 60 ms |
| 120 Mbps | 84 | 30 | 66 ms |

- Wallpaper Engine playing: 62-78 new frames a second reached capture. Paused: 85-103. It used 70% of the Intel GPU.
- After the governor change, a 30 Mbps link (stand-in) gave 105-116 fps.
- Light mode: 58-61 fps, about 30 ms delay.

### Notes

- Light mode runs at 60 fps. On a pure-noise test picture it measured about 20-21 Mbps against the 10 Mbps target.
- Host use with a fully moving picture is unchanged: about 40% of one core at 120 fps and over 100 Mbps.
- Windows adds one mouse pause of up to 66 ms when the display changes between 120 and 60 Hz.
- NVENC and software-encoder results further down describe code removed on 2026-12-25.

## 2026-12-20 — PC mouse profile switching

With Fluidity active, a PC mouse click at the visible Quality control failed on the previous build. The Deck treated VDD pixel coordinates as 1600×1000 stream coordinates. After the input fix, PC mouse clicks at the same tablet control positions selected Quality Preferred and Fluidity Preferred. The tablet acknowledged 1920×1200 at 60 fps / 40 Mbps and 1600×1000 at 120 fps / 25 Mbps respectively. The Fluidity test reopened the Island before clicking the Deck control. Fluidity was left active. This was an input and profile verification, with no new performance benchmark.

## 2026-12-20 — Native tablet drag and one-tap profile verification

The reported session ended in Quality Preferred. The host and Qualcomm hardware decoder agreed on 1920×1200 at 60 fps. On the updated build, tapping Quality and Fluidity on the tablet entered Display automatically. The tablet acknowledged 1920×1200 at 60 fps and 40 Mbps for Quality and 1600×1000 at 120 fps and 25 Mbps for Fluidity. The Windows virtual display stayed 1920×1200.

| Fluidity test at 1600×1000 | Median sent fps | Median p95 send gap | Median internal frame age |
|---|---:|---:|---:|
| Previous build, native title-bar drag on the tablet | 104.9 | 17.0 ms | 49.6 ms |
| Deployed build, same test | 118.9 | 9.7 ms | 31.9 ms |

The motion fixture used a native Windows title-bar drag confined to the signed VDD on the tablet, with about 1,900 mouse positions over 11 seconds per run. Medians use the active one-second windows. The deployed comparison added zero reported decoder drops and typically deferred or skipped no capture slots because of decoder credits. The final Android GL latch samples during the drag were about 115–120 new textures/s. Internal frame age is the host capture-to-decoder-release estimate, so it excludes panel scanout. Cross-monitor drags and game frame-time impact remain unmeasured. The [DXGI Desktop Duplication documentation](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/desktop-dup-api) describes how cursor-only reports differ from desktop image updates.

Raw traces and the prior package are in `%TEMP%\limitless-live-followup-20261220-204238`. After deployment, the tablet acknowledged Fluidity again with diagnostics disabled and the user's saved Normal bitrate intact.

## 2026-12-20 — Intel stream recovery and Deck profile verification

Measured on the Xiaomi Pad 5 over the existing wired ADB tunnel. A borderless D3D11 motion pattern rendered on the VDD for fourteen seconds per run. The host logs DXGI captures, sent frames, encoded video link bytes, and send intervals. Android reports MediaCodec handoffs and, in SDR GL mode, separately counts new SurfaceTexture images. These are internal measurements. Physical panel presentation and glass-to-glass latency were outside the capture.

| Case | Median sent fps | Median decoder handoff fps | Decoder drops added |
|---|---:|---:|---:|
| Original package, animated wallpaper running, 1920×1200 and 40 Mbps target | 60.7 | 58.1 | 20 |
| Recovered pipeline, animated wallpaper running, 1920×1200 and 40 Mbps target, five-credit trial | 75.0 | 74.4 | 0 |
| Recovered pipeline, wallpaper temporarily paused, 1920×1200 and 40 Mbps, six credits | 119.9 | 120.0 | 0 |
| Forced USB2 Lite, wallpaper temporarily paused, 1920×1200 and 10 Mbps | 59.8 | 59.4 | 0 |

- The six-credit run sent 118.0–120.9 fps in steady one-second samples, with a median of 119.9 fresh DXGI captures/s and a median host p95 send gap of 10.51 ms. SDR GL latched 118.85–120.20 images/s during the corresponding steady motion. The strict 10 ms send-gap gate remains open. The original and recovered loaded runs used the same pattern and target, but source presentations varied with GPU contention. Wallpaper Engine reached approximately 85% of the Intel 3D engine in one separate sample. The [Wallpaper Engine command line](https://help.wallpaperengine.io/functionality/cli.html) paused it only for the isolated tests. Playback was restored afterward.
- In the intermediate SDR GL build, about 116 frames/s reached the decoder handoff but roughly 94–103 new textures/s latched during steady motion. With the same host format and diagnostic native SDR SurfaceView, the median decoder handoff was 118 fps. HDR10 Main10 reached a median 120 handoffs/s. HDR also used a distinct P010 host path, so these comparisons do not attribute the entire difference to Android composition. The final GL implementation latches the previous buffer before releasing the next and retains SDR GL as the default. The native runs report decoder handoffs. Native panel-present timing remains unverified. [Android HDR playback guidance](https://developer.android.com/media/grow/hdr-playback)
- Tablet touch selected each Deck profile and returned to Display. The host emitted 1600×1000 at 120 fps and 25 Mbps CBR for Fluidity, 1920×1200 at 60 fps and 40 Mbps CBR for Quality, and 1920×1200 at 120 fps with the saved bitrate for Normal. The VDD stayed 1920×1200 on the Intel adapter across those AC profile changes. A motion sample measured 12.1 Mbps median with Fluidity and 36.0 Mbps with Quality under the wallpaper load. The reduced-resolution encode and lower cap affected the actual wire traffic. Those runs intentionally changed both resolution and target FPS.
- Forced Lite used Intel Quick Sync H.264 with D3D11 input and the Qualcomm hardware AVC decoder. Median video link throughput was 10.0 Mbps and the tablet reported a 120 Hz panel while receiving about 60 fps. Removing the forced policy brought back the AC HEVC stream. Physical charger removal and reconnect, a native cross-monitor drag trace, the rotation matrix, and the required three-run PresentMon gaming comparison are pending.
- Raw logs, control code for the motion window and HDR toggle, and the pre-change Windows and APK builds are in `%TEMP%\limitless-before-recovery-20261220-195635`.

## Intel Iris Xe route (2026-12-18)

- **Headless hardware check:** the Intel Media Foundation HEVC encoder produced 120 D3D11-input frames at 1920×1200 in 0.998 s. Intel H.264 produced 60 D3D11-input frames at 1920×1080 in 0.991 s. These are synthetic encoder checks.
- **Live AC sample:** confirmed the signed VDD output, D3D11 conversion and Quick Sync HEVC on Iris Xe at 1920×1200 with a 120 fps target. A short steady sample reported roughly 116–120 fps sent, 117–119 fps at the tablet decoder handoff, 0 decoder drops and roughly 22–33 ms internal latency. The sampled Limitless process GPU engines showed activity on the Intel adapter LUID only. Game frame-time impact is unmeasured.
- **Simulated battery:** the VDD changed to 1920×1080 at 60 Hz and Quick Sync H.264 delivered about 59–60 fps at a 10 Mbps target with 0 reported decoder drops in the observed samples. Android requested its 60 Hz mode, while the physical panel still reported 120 Hz in the sampled state. The stream and virtual display used the 60 fps profile. Physical AC disconnect/reconnect is unmeasured.

- **Battery 1920×1200@60 USB2 Lite check (2026-12-18, `LIMITLESS_FORCE_LITE=1`):** VDD switched `2560x1600@120Hz -> 1920x1200@60Hz rc=0`; host streamed `INTEL QSV H264 1920x1200 @ 60 FPS, 10 Mbps CBR, CPU NV12 staging` with `conv=0.70–0.85 ms`, `enc=4.03–4.49 ms`, `mbps=7.6–8.8`, `devFps=46.5–50.7`, `e2e=39.8–43.1 ms`, `drops=0`, `skip=0` in steady state and no worker exit.

## Island invocation check (2026-12-18)

- The packaged Windows host installed Android 0.4.12 and resumed streaming at the existing resolution and refresh target. The Settings picker applied Keybind, and tablet screenshots confirmed that Ctrl+Alt+I opened and closed the Island. No performance benchmark was run.

## Gaming workload investigation (2026-12-18)

- **Observed:** the installed VDD configuration advertises 1600×1000 at 60 and 120 Hz. The running host log identifies the 1920×1200 VDD capture adapter as the RTX 4060 Laptop GPU.
- **Measured on the existing host build:** four one-second Windows GPU Engine samples for Limitless showed averages of 67.51% on its busier 3D engine and 28.46% on a Video Encode engine on the same adapter LUID. These values are per engine and are not additive. No game frame-time trace was taken.
- **Calculated:** 1600×1000 processes 30.6% fewer pixels per frame than 1920×1200 and 60.9% fewer than 2560×1600. GPU utilization, tablet cadence, Quick Sync Lite savings and game frame-time changes for the new build remain unmeasured.

## Environment
| Field | Value |
|---|---|
| Date | 2026-12-15 |
| Laptop | ASUS TUF F15 FX507ZV4, i7-12700H, RTX 4060 8GB (driver 32.0.16.1664), Iris Xe (32.0.101.6790), Win11 24H2 |
| Tablet | Xiaomi Pad 5 `dd5697a0`, HyperOS V816.0.18.0.TKXINXM, Android 13 |
| Connection | lower USB-C port, USB 2.0 HS 480 Mbps, adb forward tunnel (measured 32.9 MB/s ≈ 263 Mbps) |
| Power | `AC powered: true`, 2.55–3.0 A @ 5 V (12.75–15 W) while streaming; panel active mode `id=1` 1600×2560@120 |
| Host tool | `windows/build/windows-x64/RelWithDebInfo/limitless_pattern_host.exe`, NVENC preset **p2**, tuning `ULTRA_LOW_LATENCY`, CBR, no B-frames, lookahead off, 1-frame VBV, keyint 240, `repeatSPSPPS`, HEVC Main |
| Tablet app | `dev.limitless.app` 0.1.0, `OMX.qcom.video.decoder.hevc` (async, `KEY_LOW_LATENCY=1`, `KEY_PRIORITY=0`, `KEY_OPERATING_RATE=INT_MAX`, SurfaceView, 120 Hz mode), decoder HandlerThread priority `URGENT_DISPLAY`, pending queue cap 3 with blocking backpressure |

## 1. USB link (verified)
| Test | Result |
|---|---|
| adb push 256 MB random | 30.4 MB/s (243 Mbps) |
| adb pull 256 MB random | 35.7 MB/s (286 Mbps) |
| adb forward TCP tunnel host→device | 32.9 MB/s (263 Mbps) |
| zero-file push (fake, compressed by adb 37) | n/a |

## 2. Phase 1 — decoder / USB proof (1920×1200 & 2560×1600 @ 120 fps)

First-second ramp: host connection/encoder warmup gives ~97–98 frames in second 1; steady state is 120 fps. Host
totals of ~118 fps over 12–20 s therefore correspond to **120 fps steady state**. `drops` = frames discarded by the
device; `resets`/`idrReq` = decoder recovery events.

### 2.1 HEVC 1920×1200@120 — final pipeline (queue cap 3)
| # | Target bitrate | Actual Mbps | Duration | Host sent | Device decoded = presented | Drops / resets | Queue | E2E (EMA) | Decode avg | Notes |
|---|---|---|---|---|---|---|---|---|---|---|
| A1 | 25 Mbps | 25.9 | 12 s | 1417 (117.9 fps) | 1417 (118.0 fps) | 0 / 0 | 0 | **12.1 ms** | 5.3 ms | default thread prio |
| A2 | 60 Mbps | 56.9 | 12 s | 1420 (118.3 fps) | 1420 (118.3 fps) | 0 / 0 | 0 | **11.2 ms** | 6.4 ms | URGENT_DISPLAY |
| A3 | 60 Mbps | 56.5 | 20 s | 2380 (118.9 fps) | 2380 (118.9 fps) | 0 / 0 | 0–3 | 24.6 ms | 8.0 ms | default prio, 20 s run |
| A4 | 120 Mbps (actual limited by synthetic content) | 78.8 | 12 s | 1417 (118.0 fps) | 1417 (118.0 fps) | 0 / 0 | 0 | 39.9 ms | 8.2 ms | borderline; latency drifts (decode ≈ frame budget) |
| A5 | 160 Mbps (actual limited by synthetic content) | 79.3 | 12 s | 1420 (118.1 fps) | 1420 (118.1 fps) | 0 / 0 | 0 | 18.9 ms | 7.6 ms | — |
| A6 | 200 Mbps (noise 560, actual 153.9 avg) | 153.9 | 12 s | 1095 (91.2 fps) | 1089 (90.7 fps) | 0 / 0 | 3 | 670 ms | 12.1 ms | **not sustainable**: decoder > 8.33 ms/frame; host blocked on send (100 ms+), latency blows up |

Verdict 1080p120 HEVC: **genuine 120 fps sustained with 0 drops and ~11–25 ms internal latency at 25–60 Mbps**
(56.9 Mbps → 11.2 ms e2e, 6.4 ms decode). Above ~80 Mbps actual the hardware decoder exceeds the 8.33 ms/frame
budget and latency accumulates — the bitrate ceiling for 120 fps is ~70–80 Mbps in this pipeline (initial presets
25/40/60 Mbps are safe; 80 Mbps should be validated with real desktop content).

### 2.2 HEVC 2560×1600@120 (native resolution)
| # | Target bitrate | Actual Mbps | Duration | Host sent | Device decoded = presented | Drops | Queue | E2E (EMA) | Decode avg | Notes |
|---|---|---|---|---|---|---|---|---|---|---|
| B1 | 60 Mbps, default prio | 56.1 | 12 s | 1417 (118.1 fps) | 1417 (118.1 fps) | 0 | 0–3 | **168 ms, rising** (36→143 ms) | 8.9 ms | borderline throughput; frames queue in socket/adb buffers → latency grows |
| B2 | 120 Mbps, URGENT_DISPLAY | ~109–117 | 12 s | 1331 (110.9 fps) | 1300 (108.3 fps) | 0 | 3 | 892 ms | 9.8 ms | decoder sustains only ~110 fps; host pacing misses 9 |
| B3 | 60 Mbps, before priority fix | 56 | 12 s | 1122 (93.3 fps) | 1090 (90.6 fps) | 0 | 3 | 905 ms | 12.0 ms | ~90 fps sustained (default prio) |
| B4 | 120 Mbps, before priority fix | 91.8 | 12 s | — | — | — | — | — | — | ~91 fps sustained |

Verdict 1600p120 HEVC: **borderline / not yet sustainable as a true 120 fps mode.** With URGENT_DISPLAY priority
the decoder averages ~118–120 fps at 60 Mbps (all frames eventually decoded, 0 drops) but at ~110–120 Mbps it
averages ~110 fps. Even at 60 Mbps the socket-level backlog grows slowly because the decoder sits exactly at the
frame budget. Needs (a) host-side in-flight/credit limiter (bounded latency, encoder pacing) and (b) further decoder
path optimisation before enabling 2560×1600@120; otherwise 2560×1600 should be offered at 60 Hz or as an
experimental mode. This is exactly the Phase 1 uncertainty the plan flagged.

### 2.3 H.264 1920×1200@120, 60 Mbps (URGENT_DISPLAY)
| Host sent | Device decoded = presented | Drops | Queue | E2E (EMA) | Decode avg | Notes |
|---|---|---|---|---|---|---|
| 1419 (118.2 fps) | 1419 (118.2 fps) | 0 | 3 | **508 ms, rising** | 7.5–10 ms | decoder sustains ~116–117 fps (< 120 source) → latency accumulates in buffers |

Verdict: HEVC hardware path is faster than H.264 on this device (decode 6.4 ms vs 7.5–10 ms). **HEVC remains the
primary codec**; H.264 only as compatibility fallback (not for 120 fps).

### 2.4 Sustained power / charging during streaming (verified)
| Point in session | Battery % | Charge counter (mAh) | Temp | Charger state |
|---|---|---|---|---|
| Before Phase 1 runs | 20% | 1780 | — | AC powered, 2.8–3.0 A @ 5 V |
| After ~15 min of repeated 120 fps streaming runs | **46%** | **3943** | 28.7 °C | AC powered, 2.55–3.0 A @ 5 V |
Net charging confirmed during sustained 120 fps HEVC 1920×1200 streaming on the lower USB-C port. 30–60 min
continuous soak still pending (Phase 1 remaining item).

### 2.5 Issues found and fixed during Phase 1 (engineering log)
1. `c2.qti.hevc.decoder` fails to initialize on this HyperOS build (`NAME_NOT_FOUND`, after ~8 s stall) → use
   `OMX.qcom.video.decoder.hevc` / `OMX.qcom.video.decoder.avc` directly (hardware Qualcomm decoder).
2. Startup burst overflowed the initial 12-frame pending queue → replaced drop/reset with blocking backpressure
   (pending cap 3; reader thread blocks → TCP window closes → host send naturally throttles).
3. Counters were cumulative across sessions → reset on each new video connection.
4. `OnFrameRenderedListener` fires for only ~65–80 % of frames on this codec → presentation/render count now taken
   at `releaseOutputBuffer(true)` (matches codec `VideoInfo render num` = e.g. 2370/2370, 1898/1907 input), latency
   measured at decode-complete (clock-synced). Codec-internal counters confirm ~120.1 fps rendered.
5. Decoder HandlerThread priority raised to `URGENT_DISPLAY` (2560×1600 went from ~90 fps to ~118–120 fps at 60 Mbps).
6. Host pacing loop unsigned-underflow bug fixed; host waits 700 ms after last frame to drain final stats.
7. **Credit limiter (resolved in Session 4, v1.1):** no host-side in-flight limit existed, so frames could accumulate
   in socket/adb buffers with latency growing unbounded while drops stayed 0. Device now reports `renderedSeq` in
   `VStats` at ~100 Hz; host bounds outstanding frames (default 6, env `LIMITLESS_CREDIT` override) with a 4 ms
   credit wait before skipping a capture slot. See ?3.1.

## 3. Phase 2 — mirroring prototype (Limitless.exe, primary display → 1920×1200 letterbox, HEVC CBR 60 Mbps, 120 fps)

Host pipeline per frame (instrumented, `%TEMP%\limitless_host_stats.log`): DXGI Desktop Duplication grab ≈ **2.4–2.5 ms**
(staging readback), multithreaded 6-band BGRA→NV12 conversion ≈ **1.9 ms** (single-threaded was 7–12 ms → only 52–83 fps),
CUDA upload + NVENC HEVC ULL P2 encode ≈ **3.9–4.0 ms**, socket send ≈ **0.1 ms** → total ≈ 8.3–8.5 ms/frame.

| Metric | Value (desktop mirroring, static-ish desktop + terminal content) |
|---|---|
| Host sent fps | 118.6–120.1 (steady state; 1st second ramp ~97) |
| Host bitrate | ~14 Mbps actual on light desktop content at 60 Mbps CBR target (static content → few bits; no filler insertion) |
| Tablet presented fps (`VStats`) | 119.4–123.7 (avg over run ≈ 119) |
| Dropped frames | 0 |
| E2E latency (clock-synced, decode-complete EMA) | **14–33 ms typical**, occasional spikes to 70–100 ms on resume / when device queue is at cap (needs credit limiter) |
| Decode avg | 6–9 ms |
| Host CPU (one 12700H P-core ≈ 60–70 % across phases, 5 worker threads for conversion) | UI thread + worker + control/telemetry threads ≈ 1 core total |
| Tablet battery during session | 63–66 %, charging at ~2.4 A (15 W port) |
| NVML sample (RTX 4060, idle desktop) | util 5–22 %, 51–52 °C, 2250 MHz, 20–22 W, 1.5–1.6 / 8 GB VRAM |
| Tablet→PC touch injection / Control Deck RPC round-trip | verified working (Screenshot PNG written to `Pictures\Limitless`, result echoed to tablet) |

Re-verified after the UI redesign and `stream.live` telemetry change (2026-12-15): host sent 116.3–120.0 fps, tablet ~119.8 fps presented, 0 drops, E2E 15–41 ms; live mode switching Display → Six Eyes → Control Deck → Hybrid → Display resumed streaming at ~117 fps, 0 drops; Control Deck Screenshot wrote `Pictures\Limitless\Limitless_20261215_045446.png`.

### 3.1 Optimization pass (2026-12-15, v1.1 credit limiter + host/Android hot-path tuning)

Measured on the same setup (i7-12700H + RTX 4060 Laptop, Xiaomi Pad 5 `dd5697a0` on USB 2.0, 1920?1200@120 HEVC, 60 Mbps CBR target, desktop mirror content).

| Metric | Before (Session 2/3) | After (Session 4) |
|---|---|---|
| Host grab (DXGI acquire + copy + map) | 2.0?2.5 ms | **1.05?1.08 ms** (zero-copy: converts directly from the mapped staging texture; 8.3 MB `bgra` memcpy + buffer removed; staging re-mapped on desktop WAIT_TIMEOUT) |
| Host BGRA?NV12 convert | 1.5?1.9 ms scalar, 6 bands (7?12 ms single-thread) | **1.28 ms** AVX2 4 bands / 0.98 ms with 6 bands |
| Host NVENC encode (CUDA upload + ULL P2 + lock) | 3.3?4.0 ms | 3.7?3.9 ms (Annex-B config parse now only on keyframes) |
| Host per-frame pipeline sum | 8.3?8.5 ms (at the 8.33 ms budget edge) | **? 6.1 ms** (? 2.2 ms headroom) |
| Host CPU (Limitless.exe, % of one core) | **153.5 %** (15 s sample) | **77.8 %** (180 s soak average; 64?96 % per-second range) |
| Host working set | 228.7 MB | 216.6 MB (two 8.3 MB frame buffers removed) |
| Host pacing | spin/yield busy-wait to deadline | high-resolution waitable timer (`CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`, ? 50 ?s spin) |
| Tablet app CPU (`dev.limitless.app`) | 90.3 % (top) | **56.6?58.6 %** (top) |
| Bitrate preset switch while streaming | full NVENC session re-init (stream stall ~0.3?0.5 s) | **seamless `NvEncReconfigureEncoder`** (1 ms, IDR forced, no stall) |

**Credit limiter v1.1 + 3-minute continuous soak (180 samples):**
- Device `VStats` 44 bytes at ~100 Hz (direct write from stats thread; fps/bitrate windows still 250 ms); `renderedSeq` updated at `releaseOutputBuffer(true)`.
- Host caps outstanding frames (sent after last `renderedSeq`) at 6 including feedback lag; when at cap it waits ? 4 ms for a credit, otherwise skips that slot before capture/encode. Reset on `RequestIdr`/new session.
- **Host sent fps**: avg 119.75, min 104.3 (one transient second at t=89.7, 0 skips, likely OS scheduling), max 120.2; steady samples 118?120.
- **Tablet presented fps (`VStats`)**: avg 119.78.
- **Dropped frames**: 0. **Credit skips**: 30 over 180 s (? 0.17/s).
- **E2E latency (clock-synced decode-complete EMA)**: min 12.6, **p50 19.5 ms, p95 31.8 ms, max 36.6 ms** (previously 14?33 ms typical with 70?100 ms spikes on resume/backlog).
- Mode switching after soaking (Display ? Six Eyes ? Control Deck ? Display): resumed at 119.9?120.0 fps, 0 drops, E2E 16?19 ms; Control Deck Screenshot wrote `Limitless_20261215_054724.png`.
- Other host changes: cursor packets only sent on change (was unconditional 60 Hz), host UI repaint skipped while minimized, host UI window dark-caption/timer unchanged.
- Android changes: CursorView caches the HUD string and invalidates only the union of old/new cursor rects (? 70?60 px instead of full 2560?1600 at 60 Hz) and the HUD rect on change; `VideoServer` pools compressed-frame buffers (8-buffer pool, 128 KB min) and `VideoDecoder` keeps only `captureUs` per seq and recycles buffers right after queueing into MediaCodec (no per-frame ByteArray/Frame retention / GC churn).
- Not yet measured / still open: full D3D11 zero-copy NVENC input (this pass keeps CPU AVX2 conversion + CUDA upload), QSV encode path, PresentMon gaming FPS impact, cold/warm startup timings, 30?60 min soak + external glass-to-glass latency.

### 3.2 GPU zero-copy pipeline (Session 8: D3D11 VideoProcessor -> NVENC DIRECTX input)

Native VDD extended display (capture 1920x1200@120 == stream 1920x1200@120): the host now runs entirely on the GPU. DXGI Desktop Duplication texture -> `ID3D11VideoProcessorBlt` (BGRA -> NV12) -> registered `DXGI_FORMAT_NV12` texture -> NVENC session opened with `NV_ENC_DEVICE_TYPE_DIRECTX` on the same `ID3D11Device`. No staging texture, no CPU `Map`, no AVX2 conversion, no CUDA context, no `cuMemcpyHtoD`.

| Metric | CPU staging + AVX2 + CUDA (Session 7) | GPU zero-copy + NVENC DIRECTX (Session 8) |
|---|---|---|
| Host CPU (Limitless.exe) | 78.1 % of one core (5-min soak) | **15.8 %** (3-min soak) / 12.9 % (30-s sample) |
| Host working set | 240.9 -> 243.6 MB | **136.4 -> 138.7 MB** (-104 MB, no CUDA context/staging/frame buffers) |
| Grab (acquire + colour convert) | 1.19 ms | **0.51 ms** (acquire + VideoProcessorBlt + Flush) |
| BGRA -> NV12 conversion | 1.35 ms | **0.00 ms** (GPU VideoProcessor) |
| Encode (upload + ULL P2 + lock) | 3.85 ms | **2.85 ms** (no CUDA upload; direct texture map) |
| Pipeline per frame | ~6.5 ms | **~3.5 ms** |
| Stream worker thread | 31 % of a core | **3 %** of a core (3 AVX2 workers idle in GPU mode) |
| Sent fps avg / min | 119.88 / 115.5 | **119.48 / 117.0** (3-min soak; 120.0 / 119.9 in 30-s sample) |
| Tablet presented fps | 119.88 avg | 119.67 avg |
| E2E latency | p50 20.0 / p95 30.8 / max 38.1 ms | **p50 22.9 / p95 35.3 / max 38.2 ms** (variance; 30-s sample p50 14.2 / p95 22.6) |
| Drops / credit skips | 0 / 34 per 5 min | 0 / 93 per 3 min |
| Adaptive steps | 0 | 0 (target stayed 40) |
| Colour accuracy vs GDI VDD reference (mean RGB 79.52, 50.66, 58.94) | 68.30, 54.04, 57.66 (BT.601 converter: R -11.2, G +3.4) | **79.72, 50.69, 58.98 (delta <= 0.2/255)** |

- Adaptive controller stress rule became a rolling 3-second skip sum >= 15 (with 30 s calm auto-recovery + 5 s observation, exponential backoff 30/60/120/180 s, max 2 failed step-ups per preset). Verified 60 Mbps preset: adapt down 60->40 (+3.8 s, skips3s=16), adapt up 40->60 after 30 s calm, fails 6 s later (skips3s=18) and backs off; NVENC reconfigure in D3D mode takes 0 ms.
- Fallback verified: `LIMITLESS_GPU=0` forces CPU staging + AVX2 + CUDA path (grab 1.16 / conv 1.41 / enc 3.82 ms, 120 fps). Automatic fallback used for non-1920x1200 capture geometry (e.g. 16:9 primary mirroring with letterbox).
- Not yet measured: 30-60 min soak + external glass-to-glass, gaming-content E2E on GPU path.

## 4. Phase 3 — genuine extended display (signed VDD 26.12.3, installed 2026-12-15)

- **Install**: release-signed VDD 26.12.3 imported as `oem168.inf` (SignPath Foundation signature Valid); root device `ROOT\MTTVDD\0000` installed via SetupAPI + `UpdateDriverForPlugAndPlayDevicesW` — Status OK, no reboot. Modes enumerated on the VDD output: 1920×1200@120/60, 2560×1600@120/60, 1600×1000@120/60.
- **Topology (saved)**: `\\.\DISPLAY1` Intel Iris Xe (laptop panel) 1920×1080@144 primary at (0,0); `\\.\DISPLAY9` VDD (NVIDIA RTX 4060 adapter) 1920×1200@120 extended at (1920,0).
- **Capture**: `Limitless.exe` enumerates all attached DXGI outputs across hardware adapters and prefers the extended/VDD output (`\.\DISPLAY9 1920x1200 secondary`, selected in ~300 ms after launch); primary fallback kept for single-display mirroring. Stream is native 1920×1200 (letterbox bars removed; AVX2 converter fast path).
- **Functional proof**: Notepad placed at screen coordinates (2100,120) (extended display) renders on the tablet at 1920×1200 full-screen and is absent from the laptop's primary desktop.
- **Performance (default 40 Mbps CBR target, 20 s soak, VDD wallpaper desktop)**: host sent avg **119.89 fps** (min 118.8), tablet presented avg **119.52 fps**, E2E min 15.5 / **p50 20.7 / p95 31.6 ms**, **0 drops**, 2 credit skips, host CPU 64% of one core, actual bitrate ~18 Mbps. Fresh DXGI frames ~102.6/s (Desktop Duplication emits on change; encoder repeats last frame to keep 120 fps cadence).
- **Bitrate vs decoder budget on high-entropy content**: on the detailed VDD wallpaper a 60 Mbps CBR target produced ~30 Mbps actual, pushing tablet decode to its 8.33 ms budget → E2E ~38–42 ms, credit limiter trimmed to ~112–115 fps (0 drops, latency bounded). 40 Mbps target (~18 Mbps actual) sustains 120 fps / E2E p50 20.7 ms. Default preset changed to 40 Mbps; 25/60/80/120 remain selectable. Adaptive bitrate (lower target when backlog grows) is the planned follow-up for 60–120 Mbps gaming presets.
- **Adaptive bitrate (Session 7)**: stress = credit-limiter skips >= 2/s for 3 consecutive seconds (single-second glitches ignored); steps down the `{25,40,60,80,120}` ladder via seamless NVENC reconfigure (2-step jump when >= 8 skips/s at >= 80 Mbps), step-down only, re-click preset to reset. Host UI shows `AUTO xx` while adapted; telemetry carries `targetMbps`/`presetMbps`. Verified: 120 preset → 60 (~5 s) → 40 (~5 s) → 120 fps / E2E 14–20 ms / 0 drops; 60 preset → 40 (~5 s).
- **5-minute extended-display soak (default 40 Mbps preset, 2026-12-15)**: 299 samples; host sent avg **119.88 fps** (min 115.5, max 120.5), tablet presented avg **119.88 fps**, E2E min 12.9 / **p50 20.0 / p95 30.8 / p99 34.6 / max 38.1 ms**, **0 drops**, 34 credit skips (max 3/s), **0 adaptive step-downs** (target stayed 40), host CPU 78.1% of one core, WS 240.9→243.6 MB (+2.7 MB), actual bitrate avg 18.4 Mbps.
- Not yet measured: 2560×1600@120 extended mode with v1.1 limiter, reboot persistence, 30–60 min soak + external glass-to-glass, gaming-content bitrate/latency matrix on the extended display.
## 5. Phase 4 — Adaptive Power Sync + startup timings

### Adaptive Power Sync (event-driven, 3 settings)
- Settings persisted in `HKCU\Software\Limitless\syncMode`: **AUTO** (AC 120 / battery 60), **120 FPS** (always), **60 FPS** (always). Host UI `POWER SYNC` row shows mode + AC/battery + live target.
- Host `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` + `WM_POWERBROADCAST` (no polling); AC state confirmed via `GetSystemPowerStatus`.
- On target change: VDD monitor only switched with `ChangeDisplaySettingsEx` (same 1920x1200, position preserved), `DisplayInfo` control message sent, NVENC reconfigured to 120/60 fps (`nvEncReconfigureEncoder`, 0-1 ms), tablet `Surface.setFrameRate` + panel mode 1 (120 Hz) / mode 2 (60 Hz).
- **120 → 60 Hz verified**: `power: VDD \.\DISPLAY9 1920x1200 -> 60Hz rc=0`; tablet logcat `host refresh request 60Hz (panel mode=2 60.000004Hz)`; stream **sentFps 60.0, presented 58.6-62.7, E2E 12.5-15.0 ms, 0 drops**; DISPLAY9 `1920x1200@60 pos=1920,0`, laptop panel primary unchanged.
- **60 → 120 Hz verified**: `stream fps 60->120 (reconfigure ok)`, VDD 120 Hz, tablet panel mode 1 120.0 Hz, streaming back to ~120 fps (encoder rebound after GPU capture re-init). **AUTO** on AC returns target 120.
- Note: on the detailed VDD wallpaper, returning to 120 Hz triggered sustained credit-limiter pressure at the 40 Mbps preset, so the adaptive bitrate ladder stepped 40→25 (bitrate/quality adapts first; presented fps stayed ~120, E2E ~11-13 ms). Reselecting a preset resets the effective target; auto-recovery steps back up after calm.

### Startup timings (host `--autolaunch`, 3 runs each)
| Stage | Cold (app force-stopped) | Warm (app already running) |
|---|---|---|
| host process start → `doLaunch begin` | 78-93 ms | 78-109 ms |
| `am start` returns | 484-500 ms | 500-516 ms |
| control channel connected | 687-719 ms | 516-532 ms |
| **first frame sent after `doLaunch begin`** | **1046-1066 ms** | **875-881 ms** |
| host process start → first frame sent | ≈ 1.13-1.15 s | ≈ 0.95-0.99 s |

Targets: Android app visible < 500 ms (`am start` ≈ 0.5 s, at boundary); launch→visible→first frame < 1 s (warm ≈ 0.98 s meets; cold ≈ 1.05-1.07 s after doLaunch / ≈ 1.14 s from process start is ~50-150 ms over — could overlap capture/NVENC init with `am start`).

### Session 10 verification pass (host stability fixes applied)
- CPU fallback (`LIMITLESS_GPU=0`) on extended 1920x1200: CPU staging path grab 1.18-1.20 ms, AVX2 conv 1.27-1.38 ms, NVENC enc 3.7-3.95 ms, 119.8-120.2 fps sent, 0 drops, E2E 14-20 ms.
- Power Sync 60 FPS: 60.0 fps sent / 58.5-59.9 fps presented / E2E 12.7-15.0 ms / 0 drops; tablet panel mode 2 (60.000004 Hz); DISPLAY9 1920x1200@60 at (1920,0).
- Persisted `syncMode=2` after host restart: startup `mode=2 targetFps=60`, DISPLAY9 60 Hz, 60.0 fps stream.
- Adaptive after a 60->120 refresh switch at 40 Mbps: sustained decoder pressure for ~8-9 s triggered `40->25 (adapt down skips3s=17/16)`, then auto-recovery `25->40 (adapt up calm=30)` after 30 s calm; stable 120 fps / 0 drops at 40. Preset 60 test: `40->60 (preset)` then `60->40 (adapt down skips3s=19)`.
- Reconnect after `am force-stop dev.limitless.app`: control loss detected at once, single LAUNCH click -> `first frame sent +1277 ms after launch` (cold app), then 120 fps / 0 drops / E2E 13-14 ms.
- Cursor/touch accuracy: screen (2880,600) -> tablet cursor (1277,797) vs expected (1280,800) (+3,+7 cursor-art origin); tablet tap (1280,800) -> host mouse down/up at screen (2880,600); tap (1400,760) -> (2970,570).

### Session 11 bug-fix regression checks
- Home/Back pause -> return: host `stream_stop` -> `stream_start`, first frame +410-445 ms after return, 120 fps, 0 drops, session token preserved.
- Island hover retention: 1.1 s hover over panel + click works; Cursor Lock clip toggled 0-3840 <-> 1920-3840.
- Double-click CTA: STOP x2 stays stopped, LAUNCH x2 launches once.
- Double screenshot taps: 2 distinct PNGs (`Limitless_20261215_093005.png`, `Limitless_20261215_093005_270.png`).
- Held-touch + host STOP: injected LMB released immediately (GetAsyncKeyState up).
- 60 FPS Power Sync in native mode: VDD 1920x1200@60, tablet panel mode 2; Six Eyes shows TARGET 60 FPS; AUTO restores 120 Hz / 120 fps / 0 drops.

### Session 12 regression checks (bug-fix round 2)
- Async launch click returns in 108 ms, window stays responsive during the ~1.1 s launch; first frame +1069 ms.
- Rapid island mode cycles (Deck/Display x3 in ~0.3 s): all 6 transitions processed, stream recovers automatically, 120 fps, 0 drops, first frame +488 ms.
- Home/Back stream pause + auto-resume: `stream_stop` -> `stream_start`, first frame +377 ms, 120 fps, 0 drops, token preserved.
- Bench HUD tap + board tap with cursor parked at (200,200): host cursor unchanged (no click-through / stray UP leak); bench toggles normally.
- Strict Deck ops: screenshot ok, volume ok ("volume 2"), cursor_lock ok (ClipCursor 1920-3840 -> released), open_folder ok, sleep confirm+cancel no exec.

### Session 13 real presentation measurements (SurfaceFlinger --latency, 2560x1600 panel @120 Hz)
- Direct MediaCodec SurfaceView NV12 overlay (old path): 60-90 fps latch (median 16.6 ms; exact 2x-vsync intervals); at host 60 FPS it latched 59.3-60.2 fps. Decoder output callbacks were 109-119/s throughout, so HWC presentation was the bottleneck.
- New GLSurfaceView RGB path (SurfaceTexture → textured quad):
  - animated motion on VDD: **118.1-119 fps latch, median 8.33 ms**; host sent 119-120 fps, tablet devFps 119-121, 0 drops, E2E 11-19 ms.
  - Power Sync 60 FPS: 60.2 fps latch / 16.66 ms median; 120 FPS: 116.3 fps latch / 8.34 ms median.
  - Deck -> Display resume: 115.4-117.2 fps latch; Home/Back resume first frame +175-445 ms; force-stop -> Launch 118.1 fps latch.
  - UI: Island expand animation 28 frames, 0% janky, 8 ms p50 / 10 ms p90 (was 14 frames, 78% janky, 21 ms p50).
  - Host worker: grab 0.3-0.45 ms, enc 2.7-2.9 ms, send 0.05-0.1 ms; tgt stayed 40 (adaptive no false step).

### Session 14 presentation smoothness measurements (final pipeline, 2026-12-15)
- Host pacing: stream worker HIGHEST; high-res waitable timer + 300us spin; late >900us restarts 8.33ms grid (no catch-up bursts); non-blocking credit cap 5; adaptive threshold >=24 skips/3s. Loop intervals 7.8-9.0ms typical; grab 0.27-0.47ms, enc 2.6-2.9ms, send 0.06-0.08ms; sent 116-120 fps, devFps 113-121, E2E 28-42ms, drops 0, skip 0-4/s, preset 40 with zero false adaptive steps over 15s and across Home/Back.
- Capture: 4-slot BGRA jitter ring (max 2 queued newest frames + 2-frame prefill) pumped during pacing idle; fresh frame on every encoded slot (capFps 115-120); eliminates 10-30/s DWM/VDD duplicate/timeout frames seen with single-poll capture on the mixed 144Hz-primary/120Hz-VDD desktop.
- Tablet presentation (SurfaceFlinger --latency on SurfaceView BLAST layer): mean **8.33ms, 120.0 fps, max 8.85ms, 0 >12ms, 0 <6ms across 500 intervals** (previously 117-119 fps with 14-32 gaps >12ms per ~500 samples). TextureView rejected: 92 fps, mean 10.87ms, 148/500 >12ms; single-buffer SurfaceTexture unsupported by OMX decoder.
- Lockstep decoder->GL: one decoded output buffer released per vsync (FIFO, MAX_IN_FLIGHT=2, QUEUE_CAP=2); debug counters (before cleanup) 120.0 GL draws/s, 117-119.5 unique texture updates/s, seqSkip 0, dup 1-2 per 2s.
- Cursor: host 250Hz (4ms high-res timer) vs old Sleep(16) ~63Hz; tablet CursorView during 3s circular 250Hz cursor probe: 346 UI frames (~115 fps), 0% janky, p50 7ms / p90 8ms / p99 9ms.
- Regression: mode switching (all 4), Home/Back resume (+341ms first frame), force-stop -> Launch, Power Sync 60->120 (sent 60.0 -> 120.0; E2E 27-31 -> 25-30ms); 0 crashes.

### Session 15 Display Lock verification (Windows 11, 1920x1080@144 primary + 1920x1200@120 VDD)
- Hotkey: RegisterHotKey default `Ctrl+Alt+L` succeeded; registry override `Ctrl+Alt+Shift+F9` also succeeded; invalid/busy fallbacks wired.
- Laptop lock clip rect `0,0-1920,1080` (SetCursorPos(2600,500) clamped to `1919,500`); Tablet lock clip rect `1920,0-3840,1200` (SetCursorPos(500,500) clamped to `1920,500`); unlock restores `0,0-3840,1200`.
- External `ClipCursor(nullptr)` reset while locked was re-asserted to tablet rect within 100 ms by the 4 ms lock watchdog.
- Host UI LAPTOP/TABLET buttons and tablet Island `DISPLAY LOCK` RPC both verified (`display_lock ok=1` / second click `ok=0` locked message, no unlock); host UI TABLET button moved cursor to `2880,600`.
- Persistence: lock survived mode switch and STOP STREAM/disconnectAll; hotkey unlock works while disconnected; exit releases clip.
## 6. Phase 10 — game FPS impact matrix (to fill)


### Session 16 constant-120 Hz pacing verification (2026-12-15)
- **Final configuration**: host nanosecond 8,333,333 ns slot grid with bounded phase slew <=0.2 ms/frame and >8 ms stall rebase; `kCreditCap=12` / startup `kPrimeCap=6`; tablet `VideoDecoder` `MAX_IN_FLIGHT=6` / `QUEUE_CAP=3`; rolling 1 s FPS HUD window.

| Run | Host sent | Tablet presented | SF cadence | E2E | Drops / credit skips |
|---|---|---|---|---|---|
| Idle 20 s | 119.6-120.4 fps (cap/enc 120.0) | 119.0-120.9 fps | — | 43.9-51.0 ms | 0 / 0 |
| VDD 120 fps WPF motion + SF 12 s | 119.9-120.1 fps | 117.0-120.8 fps (mostly 120.0-120.8) | mean 8.333 ms / 120.00 fps, max 9.38 ms, 0 >12 ms (7505 intervals) | 50-64 ms | 0 / 0 |
| Session 14 baseline (historical) | 116-120 fps | 113-121 fps | 120.0 fps (500 intervals) | 28-42 ms | 0 drops / 0-4 skips/s |

- **Decoder lookahead sweep** (host cap 12, ns pacing, queue cap 3): MI2 -> inflight 10-12, credit skips 0-9/s, E2E 80-108 ms; MI3 -> inflight 8-12, E2E 73-96 ms; MI4 -> inflight 8-9, E2E 68-77 ms; MI6 -> inflight 5-8 steady, 0 skips, E2E 44-63 ms. MI6/Q3 selected.
- **Host loop**: grab ~0.27 ms, encode ~2.65 ms, send ~0.06 ms; capFps 118.9-120.4 (mostly 119.9-120.4); tablet network/control path unaffected; tablet codec errors 0.
- **Reported FPS**: host UI 120.0 (laptop) / 120.1 (tablet); tablet HUD 119.6 FPS / 59.0 ms E2E / 0 DROP in screenshot; flat dual FPS history. Previously 111-123 due to 250 ms sampling noise.
- **Behavior**: host maintains 120 Hz cadence independent of source motion; if source content is 60 fps or heavy load slows content, displayed motion naturally follows the source while compositor keeps 120 Hz; adaptive bitrate lowers quality before frame pressure and 60 fps is used only via explicit Adaptive Power Sync or user choice (no silent 60 fps fallback).


### Session 17 per-display app placement verification (2026-12-15)
- **Mechanism**: 35 ms `EnumWindows` placement thread; launch source = recent left-click (4 ms cursor poll) / Control Deck launch intent (Tablet) / foreground window fallback; 3-pass reinforcement (~120/250/450 ms); no hooks/injection.

| Test | Trigger | Result | Log / note |
|---|---|---|---|
| Notepad -> screen 1 | click (500,500) DISPLAY1 + launch | DISPLAY1 `205,175-1645,915` | `new window ... -> Laptop (click) ok` |
| Notepad -> screen 2 | tablet touch tap 2400,1100 + launch | DISPLAY9 `2016,120-3744,1008` | `new window ... -> Tablet (click) moved` |
| Calculator (UWP) -> screen 1 | click (400,700) DISPLAY1 + launch | DISPLAY1 `417,187-835,913` | `-> Laptop (click) ok` |
| Calculator (UWP) -> screen 2 | click (3600,700) VDD desktop + launch | DISPLAY9 `2671,201-3173,1072` | `-> Tablet (shell click) moved` |
| New File Explorer via VDD taskbar icon | real taskbar click DISPLAY9 | DISPLAY9 maximized `1909,-11-3851,1139` | `new window 'This PC - File Explorer' ... -> Tablet (shell click) moved` |
| Existing maximized File Explorer move | primary taskbar folder click | DISPLAY1 maximized `-9,-9-1929,1029` | `moved existing ... -> Laptop (taskbar/shell click)` |
| Existing maximized File Explorer move back | VDD taskbar folder click | DISPLAY9 maximized `1909,-11-3851,1139` | `moved existing ... -> Tablet (taskbar/shell click)` |
| Deck Explorer tile | tablet Deck `open_folder` RPC | new File Explorer `Vishu - File Explorer` on DISPLAY9 | `-> Tablet (tablet deck) ok` |
| Deck Task Manager tile | tablet Deck `task_manager` RPC | OS placed on DISPLAY1; move failed UIPI (`SetWindowPos` err 5) | `existing 'Task Manager' ... -> Tablet move failed (elevated window?)` |

- **Limitation**: elevated windows (e.g., Task Manager) cannot be repositioned by the non-elevated host under Windows UIPI; they remain OS-placed and the failure is logged. Normal user apps (Notepad, Calculator/UWP, File Explorer, browsers, games) route correctly.
- **Streaming**: unaffected; 119.8-120.2 fps sent, tablet devFps 120.0, E2E 46-48 ms, drops 0, credit skips 0 while placement thread runs.


### Session 18 portrait/landscape orientation sync verification (2026-12-15)
- **Environment**: Windows 11, primary `\\.\DISPLAY1` 1920x1080@144 at (0,0), signed VDD `\\.\DISPLAY9` 1920x1200@120 at (1920,0) rotated to 1200x1920@120 portrait; tablet 2560x1600@120 (`wm user-rotation lock 0` portrait / `lock 1` landscape).

| Check | Result |
|---|---|
| VDD rotation path | `ChangeDisplaySettingsExA` with `DM_DISPLAYORIENTATION` + swapped `dmPelsWidth/Height` + position -> `rc=0`; monitor switches `1920x1200` <-> `1200x1920` at `(1920,0)`, orientation 0 <-> 1; rotated mode list exposes `1200x1920@120/60`, `1600x2560@120/60`, `1000x1600@120/60`. No VDD XML edit/driver restart needed. |
| Portrait DXGI duplication | `DXGI_OUTPUT_DESC.Rotation = DXGI_MODE_ROTATION_ROTATE90(2)` with logical `1200x1920`, but `AcquireNextFrame` texture is raw `1920x1200`; `ID3D11VideoContext1::VideoProcessorSetStreamRotation(..., ROTATION_90)` rotates into NV12 `1200x1920` (first attempt produced black stream because ring/duplicate size mismatch; fixed with source-sized ring + VP rotation). CPU fallback `rotateBgraCpu` verified upright. |
| Landscape baseline | capture `1920x1200 rotation=1`, host 120.0 fps, tablet 119.7-120.2 fps, E2E 44-47 ms, drops 0, skip 0. |
| Portrait streaming | capture `1200x1920 rotation=2`, decoder `OMX.qcom.video.decoder.hevc 1200x1920`, host ~120.0 fps, tablet 119.9-120.3 fps, E2E 47-52 ms, drops 0, skip 0, 16-19 Mbps; tablet HUD `119.9 FPS / 51.4 ms / 0 DROP`. |
| Touch mapping portrait | tablet tap (1200,2000) -> stream (900,1500) -> host screen (2820,1500); cursor at `2820,1500` (exact). |
| Switch transitions | Portrait->landscape and landscape->portrait each stop worker, VDD change `rc=0`, reconnect and first frame in ~200-310 ms (`display orientation: restarted video stream=true`), steady 120 fps / 0 skips after; one transitional stats window during switch shows ~9-11 credit skips (<24/3s adaptive threshold; target stayed 40). |
| Native mode rotation | Deck mode: landscape switch logged `wasStreaming=0`, VDD rotated, no stream started; returning Secondary started `1920x1200 rotation=1`, first frame +288 ms, 120 fps, drops 0. |
| Power Sync in portrait | 60 FPS: `VDD 1200x1920 -> 60Hz rc=0`, stream 60.0 fps, devFps 59.8-60.3, E2E 26 ms, drops 0. AUTO/120: `VDD 1200x1920 -> 120Hz rc=0`, stream 120.0 fps, E2E 36-37 ms, drops 0. Orientation stays portrait through both. |
| Startup reconciliation | VDD left portrait from prior run: host launched, tablet reported landscape -> switched VDD to landscape `rc=0`, streamed ~120 fps 0 drops. |
| CPU fallback (`LIMITLESS_GPU=0`) | Upright portrait output via `rotateBgraCpu` + `convertBgraToNv12`; software rate ~87 fps (expected explicit fallback, logged `CPU staging path active`). |


### Session 19 re-theme & app icon verification (2026-12-15)
- **Visual QA (screenshots)**: host console (paper canvas, diagonal `#EE0039 -> #54091B` header wave, gradient hero card, white capsule CTA, white cards with gradient active pills, light caption + infinity titlebar icon); tablet Secondary HUD white pill with dark ink; Six Eyes (gradient hero + white metrics), Deck (white tiles, white panels, gradient play circle), Hybrid (gradient hero + white tiles), Island (gradient panel, white text/circles), Bench overlay (gradient board), Confirm sheet (white card + gradient CONFIRM + blush CANCEL).
- **Icons**: `windows/assets/limitless.ico` generated from supplied PNG, embedded via `limitless.rc`, extracted 32 px icon verified; Android adaptive foreground/background + legacy mipmap resources packed in APK and referenced by manifest.
- **Runtime unchanged**: host streaming resumed at 119.9-120.1 fps, 0 drops, skip 0 after returning from native modes; tablet 0 fatal/codec errors.


### Session 20 RTX VRAM footprint & optimization (2026-12-15)
- **Environment**: RTX 4060 Laptop GPU 8188 MiB, Windows GPU Process Memory counters + nvidia-smi; Limitless streaming 1920x1200@120 GPU NV12 path; system baseline ~2034-2043 MiB from other apps/games.
- **Before**: Limitless dedicated GPU memory **107.51 MB** streaming; 0 MB host idle. Allocations: 4-slot BGRA ring = 36.9 MB (2 slots unused), NVENC bitstream buffer `frameSize*2` = 6.9 MB, CPU NV12 buffer 3.5 MB allocated on GPU path.
- **After**: **88.74 MB** dedicated (-18.77 MB, -17.5%; nvidia-smi matched delta 2043 -> 2140 MiB = +97 MiB); native mode / stopped stream = **0 MB** dedicated. Ring 2 slots (both used), bitstream 2 MiB, lazy NV12.
- **Smoothness**: steady SF batches mean 8.333 ms / 120.0-120.01 fps, 0 intervals >12 ms (6 batches of ~125 intervals; one first-batch 16.7 ms interval only during stream restart warmup); host sent 120.0 fps, devFps 119-120, drops 0, skip 0, E2E ~37-62 ms. CPU fallback still functional.
- **Telemetry note**: Six Eyes `VRAM` reads system-wide NVML memory-used; Limitless's own dedicated footprint is ~89 MB streaming (~1.1% of 8 GB) and 0 MB in native modes/stopped.


### Session 21 Tablet Audio route verification (2026-12-15)
- **Route**: `audio_to_tablet` RPC enabled from Island; host captured default endpoint `{...}.{6c71a619-...}` mix format **48000 Hz / 2ch / 32-bit float**, sent 16-byte `AUDL` config + stereo PCM16. Android `AudioTrack` fast track `frameCount 3844` (15376 B, ~80 ms), `AUDIO_OUTPUT_FLAG_FAST successful`; active track confirmed in AudioFlinger.
- **Override check**: endpoint muted during route (`PC endpoint muted`, backup `{id}|0`); 440 Hz test tone (0.3 peak) still captured via loopback at RMS ~0.228-0.265 (source expected ~0.212), confirming PC output is silenced while the mixed stream is sent to the tablet.
- **Restore**: toggle off -> `tablet audio route stopped; PC output restored`, backup cleared, AudioFlinger active tracks 0. Force-kill while active -> next host startup logged `audio: recovered stale PC output mute state on startup`, backup cleared, no stale track.
- **Video impact**: 119.9-120.1 sent fps, drops 0, skips 0, devFps ~119-120 while audio route active; audio thread is separate from pacing worker.
- **Limits**: no Bluetooth audio endpoint attached to live-test BT specifically; per-app output routed to non-default endpoints and exclusive-mode audio bypass the default shared loopback stream.

### Session 22 Cursor overlay suppression verification (2026-12-15)
- **Generic hidden-cursor detection**: foreground test window on `\\.\DISPLAY9` (VDD) called `ShowCursor(FALSE)` until negative + `SetCursor(NULL)` + `ClipCursor(monitor)` (same combination GLFW disabled-cursor / raw-mouse games like Minecraft use). External `GetCursorInfo` showed `flags=0 h=0` while hidden vs `flags=1 h=65539` when restored; host logged `cursor: system cursor hidden by foreground app (tablet overlay suppressed)` then `cursor: system cursor visible (tablet overlay enabled)` on restore.
- **Tablet overlay**: screenshot during hidden state showed the test screen with **no** arrow overlay; after restore the pointer overlay rendered normally on the desktop. Stream stayed at ~119.7-120 fps, 0 drops during the test.
- **Scope**: applies to any foreground app hiding the system cursor via documented Win32 `ShowCursor`/`SetCursor` (FPS games with crosshairs, fullscreen video, touch-hidden cursor); no app-specific detection or input hooks added.

### Session 23 Island availability in every mode verification (2026-12-15)
- **Secondary -> Six Eyes**: cursor held in top-center Island zone (screen 2880,30 on DISPLAY9; zone 340‰ width x 64 stream px) opened Island after 250 ms; host-forwarded mouse click on `SIX EYES` tab -> Android log `island mode -> 1`, video stream stopped (`stream worker exit`), Six Eyes dashboard rendered.
- **Six Eyes hover**: moving/opening cursor in top-center zone over the Six Eyes dashboard expanded the Island panel over the native UI (screenshot; status `LINKED 100% CHG`, SIX EYES tab selected, pointer visible above panel). Host-forwarded click on `DISPLAY` tab -> `island mode -> 0`, stream restarted (`first frame sent +732ms` after launch marker), steady 119.9-120.2 fps, `devFps` 119.3-120.9, drops 0, skip 0.
- **Deck & Hybrid**: same hover-open + click sequence from each native mode: `island mode -> 2`, `-> 0`, `-> 3`, `-> 0`; stream resumed at ~119.8-120.0 sent fps, `devFps` 120.0, drops 0, skip 0 after warmup. (Temporary test-harness `ClipCursor` held the physical pointer at the target point during automated hover/click steps and was released after each step.)
- **Final state**: tablet back in Secondary Display landscape, host streaming ~120 fps, 0 drops.

### Session 24 Display Lock hotkey verification (2026-12-15)
- **Registration**: host logged `display lock hotkey registered: Ctrl+Alt+L (configured)`, `Ctrl+[ -> Laptop`, `Ctrl+] -> Tablet`.
- **Ctrl+[ Laptop**: cursor at `1000,500` -> clip `0,0-1920,1080` (Laptop), log `locked to Laptop (\\.\DISPLAY1) ... by hotkey Ctrl+[`.
- **Ctrl+] Tablet + switch**: while locked Laptop -> Ctrl+] switched clip to `1920,0-3840,1200` (Tablet) and moved cursor to tablet center `2880,600`; Ctrl+[ switched back to Laptop clip `0,0-1920,1080` and moved cursor to laptop center `960,540`; `Ctrl+Alt+L` released lock (clip `0,0-3840,1200`).
- **[ + ] chord**: cursor at `1000,500` (Laptop) -> hold `[`+`]` locked Laptop (`clip=0,0-1920,1080`); cursor at `2880,600` (Tablet) -> chord locked Tablet (`clip=1920,0-3840,1200`); sequential `[` then `]` keypresses produced no lock (0 new lock log lines). Unlock via Ctrl+Alt+L after each.
- **UI**: host DISPLAY LOCK row rendered new hint `Ctrl+Alt+L TOGGLE | CTRL+[ LAPTOP | CTRL+] TABLET | [ + ] CURSOR` without clipping.
- **Streaming**: ~119.8-120.2 sent fps, `devFps` ~119.5-120.5, drops 0, skip 0 before/during/after hotkey tests; final state unlocked, tablet streaming Secondary Display.

### Session 25 full-bleed app icon zoom verification (2026-12-15)
- **Source crop/scale**: source PNG RGBA tight art bbox `275,42-1247,982` (973x941, center 761,512); cropped square side 985 px centered at 761,512 and scaled to fill; previous icons fitted the full 1536x1024 canvas so the emblem occupied only ~59-63% of the icon width.
- **Windows `.ico`**: 9 frames `(16,20,24,32,40,48,64,128,256)` each rendered directly from the high-res crop; 256 corner alpha 0 (transparent), dark circular badge `#060304` with red ring + infinity at ~99% width; extracted 32 px icon from rebuilt `Limitless.exe` confirmed the enlarged circular icon; host restarted and streaming ~120 fps / 0 drops.
- **Android adaptive**: `drawable/ic_launcher_foreground.png` 432x432 transparent (alpha bbox `78,82-354,349`) with 280 px art centered (ring ~277 px across the 288 px visible 72 dp viewport vs 171 px before, ~1.62x); composite previews with circle and rounded-square masks over `#060304` show only the circle + infinity filling the icon.
- **Android legacy**: `mipmap-{mdpi,hdpi,xhdpi,xxhdpi,xxxhdpi}/ic_launcher[_round].png` (48/72/96/144/192 px) regenerated as full-canvas dark circular badges with transparent corners and enlarged art; APK contains updated entries (foreground 88,934 B; xxxhdpi 39,184 B); installed on `dd5697a0` (`lastUpdateTime=2026-12-15 19:25:08`).

### Session 26 display-aware screenshot verification (2026-12-15)
- **Deck `screenshot {}` with cursor on Laptop (`1000,500`)**: host log `deck result: screenshot ok=1 saved Laptop screenshot: ...\Limitless_20261215_193545.png`; PNG dimensions **1920x1080** (Laptop/primary display only), non-empty (mean 11.4, std 33.8).
- **Deck `screenshot {}` with cursor on Tablet/VDD (`2880,600`)**: log `deck result: screenshot ok=1 saved Tablet screenshot: ...\Limitless_20261215_193547.png`; PNG dimensions **1920x1200** (Tablet/VDD display only), non-empty (mean 16.2, std 45.8).
- **Island `COMBINED SHOT` (`screenshot_combined {}`)**: `deck result: screenshot_combined ok=1 saved combined screenshot: ...\Limitless_combined_20261215_193437.png`; PNG dimensions **3840x1200** (Laptop 1920x1080 + Tablet 1920x1200 arranged in virtual desktop), non-empty (mean 37.4, std 75.8).
- **Island layout**: 8 quick actions fit cleanly in widened 54% panel (screenshot verified labels `DISPLAY LOCK`, `TABLET AUDIO`, `COMBINED SHOT`, `BENCH`, `DISCONNECT` no overlap); mode switching via Island still works and stream resumed at 120 fps, 0 drops after returning to Display.

### Session 27 Island stay-open-on-button-press verification (2026-12-15)
- **Quick action without collapse**: hover-opened Island on Secondary Display -> clicked `COMBINED SHOT` -> RPC completed (`saved combined screenshot ...Limitless_combined_20261215_194050.png`) and tablet screenshot immediately after showed the Island still expanded with cursor over the button (no collapse).
- **Mode tab without collapse**: while Island open clicked `DECK` tab -> Android log `island mode -> 2`; screenshot showed Control Deck dashboard behind the still-expanded Island with `03 DECK` selected and result strip displaying the saved combined screenshot.
- **Second mode tab without reopening**: clicked `DISPLAY` tab -> `island mode -> 0`; screenshot showed streaming Display with Island still expanded; host stream resumed ~119.6 fps, 0 drops.
- **Collapse on cursor leave**: moved cursor outside panel to screen `2200,800`; after 0.9 s screenshot showed Island fully collapsed (panel gone) and desktop/stream visible.
- **Final state**: Secondary Display streaming ~120.5 fps, 0 drops; host running, updated APK installed on `dd5697a0`.

### Session 28 per-display placement Start/overlay dismissal bug verification (2026-12-15)
- **Reproduction (before fix)**: Brave maximized on Laptop (`-9,-9-1929,1029`, monitor `0,0-1920,1080`) foreground; click Windows/Start icon on Tablet taskbar `(2408,1170)` -> Start/Search overlay `Windows.UI.Core.CoreWindow` title `Search` (pid 12092, rect `2280,54-3480,1128`, Tablet monitor); click Start icon again to dismiss -> focus returned to Brave and host logged `app placement: moved existing 'AWS Cloud Lessons - Brave' pid=7060 -> Tablet (taskbar/shell click)`, moving Brave to `1909,-11-3851,1139` on Tablet.
- **After fix**: same sequence (Brave foreground maximized Laptop -> Start click -> overlay fg -> Start click -> Brave fg) produced **0 placement log lines**; Brave stayed maximized Laptop at rect `-9,-9-1929,1029`, monitor `0,0-1920,1080`.
- **Intended taskbar activation preserved**: with Limitless host foreground on Laptop, clicking the Brave taskbar icon on Tablet taskbar `(2948,1164)` logged `app placement: moved existing 'AWS Cloud Lessons - Brave' pid=7060 -> Tablet (taskbar/shell click)` and moved Brave to Tablet `1909,-11-3851,1139`; Brave was restored to maximized Laptop afterward.
- **Streaming/final**: host running updated build, tablet Secondary Display streaming ~120 fps / 0 drops; Brave restored to maximized Laptop.

### Session 29 Camera override verification (2026-12-15)
- **Tablet camera stream**: CameraServer front camera id=1, JPEG 1280x720 (orientation=0 in landscape), measured exactly 30.0 fps (120 frames per 4.0 s), frames ~56-230 KB (~0.5-1.8 MB/s); host WIC decoded `1280x720 JPEG -> 1280x720 NV12` first frame 250 ms after config; host encoder/WIC decode worked alongside AVX2 NV12 conversion.
- **Virtual camera enumeration/capture**: with override active, `MFEnumDeviceSources(VideoCapture)` returned **count=1** — `Limitless Tablet Camera (Windows Virtual Camera)` (laptop `USB2.0 HD UVC WebCam` disabled, PnP status Error); `vcam_probe create` logged MFCreateVirtualCamera/Start/Remove all `hr=0`; SourceReader forced RGB32 received 3,686,400-byte frames with non-black pixel data (saved preview verified). Host UI row showed `ON - TABLET FRONT CAMERA (LAPTOP CAM DISABLED)` + `TABLET CAM ON` active pill; Island `CAMERA` showed white active circle + pink ring and stayed expanded.
- **Toggle off/restore**: Island `CAMERA` and host UI button both toggled; second toggle logged `virtual camera removed hr=0`, `re-enable laptop webcam(s) (tablet toggle) ok`, `override stopped; laptop webcam restored`, `cameraDisabledBackup` cleared, PnP `USB2.0 HD UVC WebCam OK`, Android camera stream stopped (frames stopped). Host stream returned to 120 Hz panel mode 1 (SF 8,333,333 ns), 120 fps, 0 skips, bitrate recovered 25->40 Mbps.
- **Crash recovery**: force-killed host while active -> backup remained, webcam remained disabled, virtual camera disappeared (`MFEnumDeviceSources` count=0); next host start logged `camera: recovering laptop webcam state after previous exit` + `re-enable laptop webcam(s) (startup recovery) ok`, backup cleared, PnP webcam OK, stream resumed 120 fps.
- **Known OEM limitation (measured)**: while tablet camera client is active, MIUI switches the tablet panel from 120 Hz (mode 1) to 60 Hz (mode 2) despite `preferredDisplayModeId` re-assertion; host stream flow-control followed ~60 fps / ~200 ms E2E and adaptive bitrate stepped 40->25 Mbps; no host fps setting was changed (`targetFps=120`), and off restored 120 Hz / 0 drops / 40 Mbps. Logged clearly (`camera: note: tablet panel may temporarily drop to 60 Hz...`). Runtime CAMERA permission path implemented; verification used `pm grant dev.limitless.app android.permission.CAMERA`.

### Session 30 Display Lock toggle + HD cursor shape verification (2026-12-15)
- **Display Lock toggles**: unlocked -> `Ctrl+[` clip `0,0-1920,1080` Laptop, `Ctrl+[` again clip `0,0-3840,1200` released; `Ctrl+]` clip `1920,0-3840,1200` Tablet + cursor center `2880,600`, `Ctrl+]` again released; `Ctrl+[` then `Ctrl+]` switched Laptop -> Tablet; `Ctrl+]` again released; `[ + ]` chord locked Laptop (`0,0-1920,1080`) and same chord again released (`0,0-3840,1200`). Log entries confirm `released from Laptop by hotkey Ctrl+[`, `released from Tablet by hotkey Ctrl+]`, `released from Laptop by hotkey [ + ]`.
- **Cursor shapes on tablet**: moving host cursor onto the OpenCode input text box rendered the crisp white I-beam with a thin dark outline; moving onto the blue `BENCHMARKS.md` link rendered the white hand/finger pointer; moving onto empty background rendered the new HD arrow (thin ~2 px outline, no wide blurry shadow). Vector shapes rendered cleanly at 2560x1600 (zoomed screenshot crops verified).
- **Protocol**: `Cursor` shape byte sent on shape changes at 4 ms host polling; Android control listener forwards shape to CursorView; unknown/custom cursors fall back to arrow.
- **Final state**: unlocked, Secondary Display streaming ~120 fps / 0 drops, host running, APK installed.

### Session 31 Display-lock touch scoping verification (2026-12-15)
- **Reproduction root cause**: tablet `Touch` action 0/1 called `SetCursorPos(streamToScreen(...))`; with Display Lock on Laptop (`ClipCursor 0,0-1920,1080`) Windows clamped the tablet screen point `(2880,600)` to the Laptop edge `(1919,y)`, so down/move/up clicked/dragged on the Laptop.
- **Unlocked (mouse path)**: tap tablet `(1280,800)` -> screen `(2880,600)`: VDD probe logged mouse down/up at exact screen `2880,600`; cursor `500,500 -> 2880,600`; Laptop probe 0 events; clip `0,0-3840,1200`.
- **Laptop-locked (synthetic touch path)**: `Ctrl+[`, cursor `400,250`, clip `0,0-1920,1080`. Tap tablet `(1280,800)` -> host log `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)`; VDD probe `WM_POINTER at 2880,600` + mouse down/up at screen `2880,600`; cursor stayed `400,250`, clip stayed `0,0-1920,1080`, Laptop probe 0 events. Swipe `(1280,800)->(1400,760)` -> pointer updates `2880,600 -> 2970,570` + mouse down/up; cursor/clip unchanged. Legacy `TabletButton` click -> `WM_COMMAND id=1 code=0` with cursor/clip unchanged. Target never left Tablet/VDD monitor.
- **Tablet-locked (mouse path)**: `Ctrl+]`, cursor centered `2880,600`, clip `1920,0-3840,1200`; tap `(1400,760)` -> cursor `2970,570`, VDD probe click at `2970,570`, clip unchanged; `Ctrl+]` released clip `0,0-3840,1200`.
- **Lock switch mid-gesture**: 1.2 s swipe started Laptop-locked, `Ctrl+]` sent at ~250 ms -> lock switched to Tablet, active synthetic contact released, `GetAsyncKeyState(VK_LBUTTON)` false, no stuck input; final lock Tablet was released to full desktop.
- **Latency note (measured in standalone probe)**: legacy Win32 mouse promotion from synthetic touch tap appeared ~620-700 ms after contact; pointer-aware apps receive `WM_POINTER` immediately; the locked-to-Laptop path is the only one using synthetic contacts (unlocked/Tablet-locked remains direct mouse injection).
- **Final state**: unlocked, host running, tablet Secondary Display ~120 fps / 0 drops.

### Session 32 Island right-click peek dismiss verification (2026-12-15)
- **Setup**: topmost `IslandProbe` window covering DISPLAY9 (VDD) logging `WM_RBUTTONDOWN/UP/DBLCLK`, `WM_LBUTTONDOWN/UP`, `WM_CONTEXTMENU`; host unlocked, cursor visible at screen `2880,30` (tablet view `(1280,40)`); hover 900 ms -> Island expanded (screenshot pixels `(1280,100)=(171,0,42)`, `(1280,300)=(167,0,42)`).
- **Right-click swallow**: at `(2880,30)` right down/up -> host log `island: right-click inside panel -> dismissed (right click swallowed, no background context click)`; probe recorded **0 events** (no right down/up, no context menu); cursor stayed `2880,30`; 500 ms screenshot pixels at `(1280,100)/(1280,300)` = white `(255,255,255)` (panel collapsed), cursor overlay remained at hotspot.
- **Hover latch + re-arm**: stationary 1.0 s + wiggle `(2885,35)->(2880,30)` -> still collapsed (white panel pixels); move to `(2880,700)` (out of territory) then back to `(2880,30)` -> screenshot pixels `(171,0,42)/(167,0,42)` (expanded again).
- **Lower panel + underlying click**: expanded with cursor at `(2880,200)` (stream y=200 inside panel rect, outside zone); right-click -> probe **0** right/context events; left-click at same point 400 ms later -> probe `LBUTTONDOWN`/`LBUTTONUP` screen `2880,200`; moving from lower panel directly to zone `(2880,30)` stayed collapsed; leaving to `(2200,200)` and returning to `(2880,30)` expanded again.
- **Existing left path**: left-click on expanded Island empty margin `(2320,150)` was swallowed (probe 0 left events) and panel stayed open.
- **Final state**: Island hidden, cursor `900,500` visible, clip `0,0-3840,1200`, host running, Secondary Display ~120 fps / 0 drops, updated APK installed.

### Session 33 Active-display-only Win+D verification (2026-12-15)
- **Shell-only wave timing**: host paused, all windows visible; shell Win+D made 6 windows iconic by 188 ms and the remaining 5 maximized Chrome/Explorer windows appeared at ~633 ms (two waves ~445 ms apart).
- **Tablet active (cursor 3000,600 on DISPLAY9)**: Win+D hide `minimized 1 window(s) ... nonActiveRestored=11 ... settle=1014ms`; only VddExp iconic; all Laptop windows visible; second Win+D `restored 1 ... nonActiveRestored=11 activeRestored=1 ... settle=1325ms`; minimized count 0; cursor/clip unchanged (`3000,600`, `0,0-3840,1200`).
- **Laptop active (cursor 900,500 on DISPLAY1), VddExp maximized on DISPLAY9**: before `VddExp iconic=False zoomed=True rect=1909,-11,3851,1139`; hide log `minimized 12 window(s) ... nonActiveRestored=1 ... settle=1881ms`, VddExp exact rect/maximized preserved, LapExp iconic; restore log `restored 12 window(s) ... activeRestored=2 ... settle=671ms`, LapExp `100,100-520,420`, VddExp `1909,-11-3851,1139 zoomed=True`, minimized 0.
- **Display Lock Laptop active**: `Ctrl+[` clip `0,0-1920,1080`, cursor `900,500`; Win+D hide/restore `clip=0,0-1920,1080 cursor=900,500` unchanged, VddExp unaffected, LapExp hidden/restored; `Ctrl+[` unlock -> clip `0,0-3840,1200`.
- **Rapid double press 80 ms apart**: Tablet and Laptop both logged first sequence `retrigger=1` then a second restored sequence; final both displays visible, minimized count 0, VddExp exact maximized rect. Dedicated 2 ms key watcher thread catches presses even while `SetWindowPlacement` blocks briefly.
- **Integrity**: sync `SetWindowPlacement` with saved `WINDOWPLACEMENT` restores exact normal/maximized geometry without activation; final offscreen/iconic window check = 0; host streaming ~120 fps / 0 drops; updated host build running; no Android APK change.

### Session 34 TABLET AUDIO audibility diagnosis/fix verification (2026-12-15)
- **Observed failure state**: host route active (`audio: PC output -> tablet: ... 48000Hz/2ch/32f -> tablet stereo PCM16; PC endpoint muted`), Android `LimitlessAudio: tablet audio started rate=48000 stereo PCM16 buf=15376`, fast track active and `Written` advancing 48,000 frames/s (7,202,688 frames over route uptime); tablet `dumpsys audio`: `STREAM_MUSIC Muted: true streamVolume: 0` -> silent output despite flowing PCM.
- **Loopback mute check (Realtek default endpoint, 440 Hz sine WAV)**: RMS 0.262368 unmuted; RMS 0.275544 when endpoint muted after loopback start; RMS 0.267960 when endpoint was already muted before loopback init/start -> host capture works while muted on this machine.
- **Fix validation**: with tablet `STREAM_MUSIC` set back to muted/0 (and a forced-kill/relaunch testing crash recovery: `audio: recovered stale PC output mute state on startup`, backup cleared):
  - Route ON: logcat `audio focus requested result=1`; `media volume was muted=true vol=0/150 -> raised to 90 muted=false`; `tablet audio started...`; dumpsys `STREAM_MUSIC Muted: false streamVolume: 90`.
  - 1.5 s 440 Hz tone on PC -> logcat `tablet audio first audible PCM received peak=22411` (during playback), confirming real audio samples reach AudioTrack.
  - Route OFF: host `audio: tablet audio route stopped; PC output restored`; backup cleared; endpoint muted=0; logcat `restored tablet media volume to vol=0 muted=true`; dumpsys restored `Muted: true streamVolume: 0`; active app AudioFlinger tracks 0.
- **Final state**: route off, PC output unmuted, tablet media state restored to original muted/0, updated APK installed, host streaming ~120 fps / 0 drops.

### Session 35 TABLET AUDIO Bluetooth override verification (2026-12-15)
- **PC endpoint enumeration**: 2 active render endpoints detected - FxSound Speakers enumerator `ROOT`, Realtek Speakers enumerator `INTELAUDIO` (default); `PKEY_Device_EnumeratorName` retrieval works; no active `BTH*` endpoints present during test (paired Bluetooth devices not connected as audio endpoints), so no extra Bluetooth mute log line was triggered.
- **Android preferred speaker**: logcat `LimitlessAudio: audio output preferred device built-in speaker id=3 ok=true`; fast track recreated for speaker `createTrack_l(63): AUDIO_OUTPUT_FLAG_FAST successful; frameCount 3844 -> 3844`; `tablet audio started rate=48000 stereo PCM16 buf=15376`.
- **Restore/cleanup**: route off -> host `audio: tablet audio route stopped; PC output restored`; `audioMuteBackup` empty; logcat `restored tablet media volume to vol=0 muted=true`; AudioFlinger app tracks active=0; endpoint unmuted.
- **Final**: host running latest build, video ~120 fps / 0 drops, updated APK installed.

### Session 36 per-display placement overhaul verification (2026-12-16)
- **Taskbar app activation / moves**: `PTestA` Laptop `640,270-1280,750` + Tablet taskbar app button -> moved DISPLAY9 `2560,324-3200,804`; Tablet -> Laptop taskbar button -> moved back `640,270-1280,750` (logs `moved existing ... -> Tablet/Laptop (taskbar/shell click)`). Maximized `PTestE` moved Laptop <-> Tablet with both moves preserving maximized rects (`1909,-11-3851,1139` on DISPLAY9, `-9,-9-1929,1029` on DISPLAY1).
- **Active app on other display**: active `PTestA` on Laptop + Tablet taskbar button -> restore/move to Tablet; active on Tablet + Laptop button -> move to Laptop (both verified after rebuild).
- **Own-display minimize**: active `PTestF` on Tablet + its own Tablet taskbar button -> `iconic=True`, foreground `PTestA` remained on Laptop, no placement move logs; next foreground window untouched.
- **Grouped taskbar thumbnail selection**: `latepopup.exe` 2 windows (Laptop + Tablet); grouped button Tablet (`3280,1164`) opened `XamlExplorerHostIslandWindow`; selecting left thumbnail at global `(3197,1014)` moved `LateMain2` Laptop -> Tablet; reverse on Laptop button `(1288,1050)` + left thumbnail `(1172,906)` moved `LateMain2` Tablet -> Laptop.
- **Start button / launcher**: Tablet Start (`2283,1164`) opened Start/Search overlay on Tablet; external `PTestF` launch while Start open -> Tablet `(taskbar launcher click) moved`; second Start click closed overlay and returned `LatePopup2` on Tablet unchanged. Start opened on Tablet while `PTestA` active on Laptop; click inside Start search box then Escape (fixed 40-byte `INPUT` SendInput, sent=1+1) closed Start returning `PTestA` on Laptop with **no** move log (Escape cancellation verified).
- **System flyouts**: Laptop clock (`1824,1050`) and Tablet clock (`3790,1164`) opened `Notification Center`; active `PTestF` stayed Tablet unchanged, no placement logs.
- **Desktop intent / background popup**: single desktop click on Tablet + external `PTestG` launch -> Tablet `(desktop click) moved`; `LateMain4` on Laptop + single desktop click on Tablet + 3 s delayed same-process `LatePopup4` -> stayed Laptop `(same-app window) ok` (no desktop hijack).
- **Touch / Display Lock**: `adb -s dd5697a0 shell input tap 267 267` on Tablet empty desktop -> foreground `Progman`; touch tap on Tablet `PTestA` taskbar icon moved `PTestA` -> Tablet via recorded touch click. Locked to Laptop (`Ctrl+[`: clip `0,0-1920,1080`, cursor `1124,1050`): Tablet taskbar tap logged `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)` and moved `PTestA` -> Tablet with cursor `1124,1050` and clip `0,0-1920,1080` unchanged; `Ctrl+[` unlock restored clip `0,0-3840,1200`; cursor woken via `WakeCursor`.
- **Streaming / final state**: host latest build streaming ~120 fps, 0 drops, E2E ~45-50 ms; test windows closed, user windows on Laptop unchanged, audio off/backup empty, APK unchanged on `dd5697a0`.

### Session 37 stream HUD pill removal verification (2026-12-16)
- **Build/install**: `gradlew.bat --offline assembleDebug` -> BUILD SUCCESSFUL; APK installed on `dd5697a0` (`Success`, `lastUpdateTime=2026-12-16 04:28:30`).
- **Visual check**: host launched with `--autolaunch` (`first frame sent +1850ms`), streaming `119.9 fps` sent / `120.0 fps` device, `0 drops`; tablet screenshot `no_pill_check.png` (`2560x1600`) shows clean wallpaper/taskbar with **no bottom-left white capsule / FPS / MS / DROP pill** and no leftover touch blocker. Cursor overlay remains; bench board remains via Island `BENCH` / `bench_toggle` RPC.

### Session 38 display-centered Win+D overhaul verification (2026-12-16)
- **Win+D behavior probe**: `RegisterHotKey(MOD_WIN|MOD_NOREPEAT, 'D')` -> `False`, Win32 error `1409` (`ERROR_HOTKEY_ALREADY_REGISTERED`, Explorer/system owns the chord); shell Show Desktop minimizes globally in two waves; after external restore of non-active windows, subsequent Win+D presses still act on all visible windows globally, requiring host-side per-display enforcement on every press.
- **Non-activating restore API probes** (PTestL on Laptop, foreground Brave): normal windows restore exactly via `SetWindowPlacement(showCmd=SW_SHOWNOACTIVATE)` without changing foreground (`300,200-940,680`, fg unchanged); maximized windows restore exactly via `SetWindowPlacement(SW_SHOWMINIMIZED, WPF_RESTORETOMAXIMIZED)` + `ShowWindow(SW_SHOWNOACTIVATE)` (`-9,-9,1929,1029`, zoomed, fg unchanged); `SetWindowPlacement` with `SW_SHOWNORMAL/MAXIMIZED` activated and stole focus (rejected).
- **Tablet-active toggle (cursor 2880,600; PTestL max + foreground on Laptop, PTestT max on Tablet)**: hide -> PTestT iconic, PTestL visible max `-9,-9,1929,1029`, foreground stayed PTestL, cursor unchanged; `minimized 1 ... nonActiveRestored=4 ... settle=1116ms`. Show -> PTestT exact max `1909,-11,3851,1139`, PTestL max/foreground unchanged, cursor unchanged, `settle=1121ms`.
- **Laptop-active toggle (cursor 900,500; PTestL max foreground)**: hide -> 5 Laptop windows minimized (PTestL, Limitless, OpenCode, Brave, NVIDIA overlay), PTestT stayed max exact `1909,-11,3851,1139`, cursor unchanged; `settle=1103ms`. Show -> PTestL max exact and foreground restored, OpenCode `160,0-1850,1028`, Brave max `-9,-9,1929,1029`, Limitless `160,113-1118,1080`, NVIDIA overlay `0,0,1919,1080`, Tablet untouched; `settle=1114-1121ms`.
- **Display Lock Laptop**: `Ctrl+[` clip `0,0-1920,1080`, cursor `960,540`; Win+D hide/restore Laptop only (PTestT untouched max), cursor/clip unchanged both presses; `Ctrl+[` unlock restored `0,0-3840,1200`.
- **Rapid double press ~80 ms apart (Tablet)**: logs `minimized 1 ... settle=185ms retrigger=1` then restore; final PTestT max `1909,-11,3851,1139` and PTestL max `-9,-9,1929,1029` visible, minimized 0.
- **Final**: host streaming ~120 fps / 0 drops; test windows closed; user windows visible; cursor/clip neutral.

### Session 39 Limitless Island / Performance / Deck redesign verification (2026-12-16)
- **Build/install/stream**: `gradlew.bat assembleDebug` BUILD SUCCESSFUL; host `cmake --build --preset windows-x64 --target Limitless` OK; APK installed on `dd5697a0`; fresh `--autolaunch` `first frame sent +1540ms`; `sentFps 120.0`, `devFps 120.1-120.4`, `drops=0`, `e2e ~44-52 ms` (final stats `t=37.0 frames=121 capFps=120.1 enc=3.00ms sentFps=120.1 devFps=120.4 drops=0 inflight=6 skip=0`).
- **Visual**: 2560x1600 screenshots verify Obsidian/Burgundy redesign for Performance (hero GPU 4%/CPU 17%/RAM 11.2/15.6 GB/ping 24ms/active OpenCode.exe/tablet 100% CHG 27.5C), Control Deck (rail + hero OpenCode.exe + 3-row right column + 4-app mixer with decoded icons; active Immersive/Lock gradients; footer result), Island compact/mixer expanded over Deck and live stream (`LIVE 120.0 FPS 64.2 MS`), and clean Secondary Display after collapse.
- **Master volume/mute (real endpoint)**: independent Core Audio query confirmed 50% set, host-cursor drag 15%->75% (logs 15,20,25,29,40,50,55,65,70,75; final 75%), Deck swipe ->76%, mute toggles `muted=True/False`, external COM change to 30% synced to tablet within 900ms, host wheel 50%->60% (55,60).
- **Per-app mixer**: `set_app_volume`/`set_app_mute` for PID 2884 streamed 33..64%, muted/unmuted, Deck 15..60%, restored 100%; telemetry active-first session list with cached 32x32 PNG icons decoded on tablet; both Island and Deck mirror optimistic values.
- **Window Teleport**: normal PTestL Laptop `300,200-940,680` <-> Tablet `2220,247-2860,727` (foreground kept, PTestT untouched); maximized `-9,-9,1929,1029` <-> `1909,-11,3851,1139` (zoomed preserved); Deck hero button same; configurable keybind `Ctrl+Alt+Shift+Y` via registry verified while old `Ctrl+Alt+T` did nothing; override removed, default `Ctrl+Alt+T` registered.
- **Immersive**: hidden `Shell_SecondaryTrayWnd` (h=65982) visibility False; restored True via Deck/Island toggles; state shown in Deck switch + Island tile.
- **Tablet brightness**: sliders (tap/swipe/host wheel) changed actual fullscreen window brightness (logcat 24% -> 75% -> 62% -> 29% etc); persisted 50% across `am force-stop` + host relaunch (fresh PID read 50%), reset to 24% matching system `SCREEN_BRIGHTNESS`; no WRITE_SETTINGS.
- **Deck actions**: Display Lock locked Tablet clip `1920,0-3840,1200` and unlocked via `Ctrl+Alt+L` to `0,0-3840,1200` (switch active/inactive); screenshot + combined screenshot saved PNGs; media playpause ok; Speaker Override on/off restored PC output.
- **Island**: host hover activation over live stream, wheel over master/brightness, mute click, slider drag, mixer open/close, app slider/mute, quick tiles, mode tabs, outside collapse all verified.
- **Hygiene**: test windows closed, registry override removed, PC endpoint restored 0%/muted and Wallpaper64 100%, test app prefs cleared, host final build streaming ~120 fps / 0 drops.

### Session 40 max-resolution stream option verification (2026-12-16)
- **Capability**: tablet panel physical `1600x2560`, modes `1600x2560@120.00001` / `@60.000004`, landscape logical `2560x1600`; VDD lists `1920x1200@120/60`, `2560x1600@120/60`, `1600x1000@120/60` -> max stream resolution 2560x1600.
- **Host UI**: new `RESOLUTION` row `1920x1200` / `2560x1600 MAX`; selected max survives restart (`HKCU\Software\Limitless\resolutionMode=1`), startup capture `selected DISPLAY9 2560x1600`, first frame sent +1441 ms.
- **Balanced 1920x1200**: `sentFps 120.0`, `devFps 120.1`, `drops=0`, `e2e 43-52 ms`, `inflight=6`, `skip=0`.
- **Max 2560x1600 @ 120 target**: `sentFps 107-118`, `devFps 107-118`, `drops=0`, `e2e 38-50 ms`, `inflight 5-6`; GPU path engaged at 2560x1600 (`enc ~4.7 ms`); adaptive bitrate `40->25`; full-bleed 2560x1600 tablet screenshot.
- **Max 2560x1600 + explicit 60 FPS Power Sync**: `sentFps 60.0`, `devFps 59.3-60.4`, `drops=0`, `e2e 34.7-35.1 ms`, `inflight=2`, `skip=0`.
- **Portrait max 1600x2560**: VDD `-> portrait 1600x2560@120Hz rc=0`, stream restarted, 0 drops, full-fill 1600x2560 screenshot; landscape back `rc=0`; orientation restored `wm user-rotation free`.
- **Live switches**: streaming 1920<->2560 and native-mode resolution change + return to Display verified, rc=0, stream restarts, clean taskbar.

### Session 41 single-file executable verification (2026-12-16)
- **Package**: `windows/package.ps1` -> `dist\Limitless.exe` `15,293,440` bytes (14.58 MB), Desktop shortcut `Limitless.lnk`; Release static CRT; only Windows system DLL imports (no VCRUNTIME/MSVC runtime).
- **Embedded payload extraction**: fresh `%LOCALAPPDATA%\Limitless\runtime` -> log `runtime: prepared 13 embedded file(s)`; files: `.stamp`, `adb.exe` 8.49 MB, `AdbWinApi.dll`, `AdbWinUsbApi.dll`, `limitless.apk` 3.52 MB, `limitless_camtool.exe`, `limitless_vcam_source.dll`, `adb-NOTICE.txt`, `fonts\*` 6 TTF.
- **Auto install/update**: device versionCode 1 -> log `tablet app outdated (versionCode 1); installing bundled APK versionCode=2` -> `tablet app installed from bundled APK` -> connected/streamed; device versionCode now 2 (`versionName 0.3.0`); later launches skip install.
- **Standalone launch**: `dist\Limitless.exe` with no args -> auto `doLaunch begin` -> `am start ok` -> `control connected` -> `capture: selected DISPLAY9 2560x1600` (GPU NV12 path) -> streaming `~95-115 fps sent / ~94-118 fps device`, `drops=0`, e2e ~39-60 ms, `inflight 5-6` at 120 target max resolution; first frame ~1.5-2.1 s (install run ~2.9 s).
- **Auto-reconnect**: force-stop tablet app -> host logs `control: reader exit (intentional=0)`, auto `doLaunch begin` ~4.3 s later, control connected, streaming resumed, 0 drops.
- **Manual STOP/LAUNCH**: STOP -> `reader exit (intentional=1)`, no auto relaunch over 6 s; LAUNCH -> connected + stream `first frame sent +1539ms`.
- **Final**: packaged `dist\Limitless.exe` running (Desktop shortcut target), streaming max resolution 0 drops, app 0.3.0 / versionCode 2.

### Session 42 cleanup / bugfix verification (2026-12-16)
- **Android**: `gradlew assembleDebug` clean (no Kotlin warnings); APK 3,415,778 bytes (~3.42 MB), versionCode 3 / versionName 0.3.1.
- **Host**: `/W4` build clean for app/tools/vcam code warnings; static-CRT Release package `dist\Limitless.exe` = `15,064,576` bytes (14.37 MB), 12 embedded payload files (5 fonts + adb + 2 DLLs + APK + camtool + vcam DLL + adb NOTICE).
- **Clean runtime extraction**: fresh `%LOCALAPPDATA%\Limitless\runtime` -> `runtime: prepared 12 embedded file(s)`; no Geist-Bold.ttf; 13 files total incl. `.stamp`.
- **Auto-update**: versionCode 2 -> log `tablet app outdated (versionCode 2); installing bundled APK versionCode=3` -> `tablet app installed from bundled APK`; tablet now `versionCode=3 versionName=0.3.1`.
- **Stream**: `dist\Limitless.exe` standalone -> DISPLAY9 2560x1600 / 120 target -> `sentFps 112-118`, `devFps 112-117`, `drops=0`, e2e ~39-45 ms, inflight 4-5.
- **UI regression**: Performance + Control Deck (icons/fonts/theme after cleanup) and host console screenshots verified; DISPLAY switch resumed first frame +439 ms.
- **Reconnect**: force-stop tablet app -> auto relaunch ~4.2 s later -> `sentFps 112`, `drops=0`, e2e 45 ms.

### Session 43 Control Deck rebuild + interactivity verification (2026-12-16)
- **Build/package**: host `/W4` clean (only /EHsc test-config notice); Android APK clean; `windows/package.ps1` -> `dist\Limitless.exe` `15,073,280` bytes (14.38 MB).
- **Auto-update**: versionCode 3 -> log `tablet app outdated (versionCode 3); installing bundled APK versionCode=4` -> installed; tablet `versionCode=4 versionName=0.3.2`.
- **Runtime refresh fix**: forced payload refresh with persistent adb daemon holding adb files -> `runtime: prepared 12 embedded file(s)` (0 failed).
- **Stream**: packaged launch -> DISPLAY9 2560x1600 @120 target -> `sentFps 100-114`, `devFps 99-113`, `drops=0`, e2e ~43-52 ms, inflight 5.
- **Deck visual**: screenshot comparison against reference mockup - casing/spark/rail capsule/hero notch/teleport pill/inset 3x3 mixer/stacked cards/light tablet card/fanned media panel all match; outlined empty mixer pills present.
- **Touch RPCs verified**: lock (`display_lock` ok=1), master mute (`set_mute`), mixer tap (`set_app_mute`), mixer drag (`set_app_volume` 57->65->100), SPKR (`audio_to_tablet`), media (`media playpause`), screenshot (`screenshot` saved PNG), brightness slider local 50->73->50%.
- **PC mouse forwarding**: Click-Cursor on VDD (2385,1251) toggled SPKR via host polling `Touch`; PC drag on brightness slider moved tablet brightness to 73% (screenshot verified); Island hook move forwarding + touch pass-through implemented.
- **Final**: `dist\Limitless.exe` running connected in Deck mode; master muted 0%, Wallpaper64 100% unmuted, display lock released, no active audio route, brightness 50%.

### Session 44 liquid-glass Island + Performance removal + Deck media player verification (2026-12-16)
- **Package**: `dist\\Limitless.exe` `15,229,952` bytes (14.52 MB), versionCode 5 / app 0.3.3; clean runtime extraction 12 files; auto-update 4 -> 5.
- **Host SMTC media**: Brave temporary HTML/WAV session reported `media: Limitless Test Track | Test Artist | playing pos=14/30000`; pause via PC mouse -> `paused pos=26299/30000`; seek drag -> `media_seek {"positionMs":15016}` -> `media seek 15016 ms`; telemetry media JSON includes title/artist/album/source/status/positionMs/durationMs/can*.
- **Island**: compact 860x312 design px glass panel (mixer 860x486) over desktop and white page; 2 tabs DISPLAY/DECK; mixer toggle & master drag via PC mouse -> set_volume 46/63/79; DISPLAY tab switch resumed stream first frame +413 ms; DECK tab switch back; restored master 0% muted.
- **Deck**: header/tabs gone; TASKS rail button; MEDIA panel idle + playing + paused + seek screenshots verified.
- **Stream**: sentFps ~96-114 / devFps ~96-113 / drops=0 / e2e ~43-58 ms.

### Session 45 host Settings / keybind editor verification (2026-12-16)
- **Package**: `dist\\Limitless.exe` `15,249,408` bytes (14.54 MB); host `/W4` clean; startup keybind log lists 5 defaults; streaming ~98 fps / 0 drops.
- **UI**: Settings pill -> KEYBINDS screen with 5 editable rows + Reset Defaults / Save & Apply / Back; recording state and captured state screenshots verified.
- **Capture/apply/hotkey**: Window Teleport -> Ctrl+Alt+Y captured -> Save & Apply persisted `teleportHotkey=Ctrl+Alt+Y` -> actual keyboard combo triggered new hotkey (`window teleport hotkey: failed focused window is the Limitless console`).
- **Reset**: Reset Defaults + Save restored `displayLockKey=Ctrl+Alt+L`, `teleportHotkey=Ctrl+Alt+T`, `lockLaptopKey=Ctrl+[`, `lockTabletKey=Ctrl+]`, `lockCursorKey=[ + ]`.
- **Cancel/Back**: Esc during recording -> `RECORDING CANCELLED` with draft unchanged; Back returns main console; footer hint updated to Ctrl+Alt+T.

### Session 46 Window Teleport fix verification (2026-12-16)
- **Package**: `dist\\Limitless.exe` `15,250,432` bytes (14.54 MB); host build clean; streaming ~116-118 fps / 0 drops.
- **Hotkey (app focused)**: Notepad Laptop -> Tablet -> Laptop; maximized (zoomed=1) Tablet -> Laptop ok.
- **Deck pill RPC**: Notepad Laptop -> Tablet ok via `window_teleport` RPC.
- **Console-focused fallback**: Notepad tracked -> focus Limitless console -> Ctrl+Alt+T -> teleported Notepad to Tablet ok (`window teleport hotkey: ok ...`).
- **Feedback**: host status line updated with `Window Teleport: ...` / failure for hotkey + RPC paths.

### Session 47 system tray verification (2026-12-16)
- **Package**: `dist\Limitless.exe` `15,259,136` bytes (14.55 MB); host build clean; startup log `tray: icon added`; streaming ~110-118 fps / 0 drops.
- **Close to tray**: `WM_CLOSE` -> window hidden, process alive, streaming continued ~118 fps / 0 drops; log `window: closed to system tray`.
- **Restore**: tray click callback and second-instance launch both restored the hidden window (single process).
- **Tray menu**: Open Limitless restored hidden window; Settings... opened KEYBINDS screen; Deck -> Control Deck on tablet, Display -> streaming resumed; Start on startup toggled HKCU Run value on (`"D:\coding\projects\Limitless\dist\Limitless.exe"`) then off (removed); Stop Stream -> Launch reconnected ok; Exit removed tray icon and exited cleanly (process count 0).

### Session 48 USB2 Auto Lite verification (2026-12-16)
- **Build/package**: host `/W4` build clean; full `windows/package.ps1` -> APK 3,395,706 bytes (versionCode 6 / 0.3.4); `dist\Limitless.exe` 15,160,832 bytes (14.46 MB); tablet auto-update 5 -> 6 verified (`versionCode=6 versionName=0.3.4`).
- **VDD mode install**: installed `vdd_settings.xml` gained 1920x1080@60; VDD device restart re-enumerated DISPLAY10; host detected VDD and switched 2560x1600@120 <-> 1920x1080@60 on demand (`rc=0`).
- **Normal (AC + dGPU, setting ON)**: `gpu: capture adapter NVIDIA GeForce RTX 4060 Laptop GPU vendor=0x10DE (on dGPU)`, `lite mode: ARMED (AC + dGPU) autoLite=ON`; NVENC HEVC 2560x1600@120, 0 drops (~98-115 fps observed depending on adaptive bitrate/startup transient).
- **Lite no-dGPU override** (`LIMITLESS_FORCE_LITE=2`): Intel QSV H264 1920x1080@60, 10 Mbps CBR; sentFps 59.0-60.0, tablet presented 59.0-60.4 fps, E2E 25.7-29.5 ms, 9.4-10.6 Mbps, drops 0, skip 0; tablet decoder `OMX.qcom.video.decoder.avc 1920x1080 video/avc lowLatency=true`; tablet screenshot 16:9 letterboxed (bars ~80 px physical top/bottom on 2560x1600) aspect-correct.
- **Lite battery override** (`LIMITLESS_FORCE_LITE=1`): Intel QSV H264 1920x1080@60; sentFps 59.7-60.0, tablet ~59.4-60.1 fps, E2E ~28 ms, 9.9-10.6 Mbps, drops 0.
- **Touch viewport mapping**: tablet `(1280,100)` -> host `(2880,15)`, `(1280,200)` -> `(2880,90)`, `(2400,1400)` -> `(3720,990)`, top-bar `(1280,40)` ignored (cursor stayed `100,100`).
- **Live toggle off/on with condition present**: DISABLED -> VDD 2560x1600@120 + NVENC HEVC (~110-113 fps / 0 drops); ENABLED -> VDD 1920x1080@60 + Intel QSV H264 (~59-60 fps / 0 drops); registry autoLiteMode 0/1 updated.
- **Software fallback override** (`LIMITLESS_FORCE_LITE=2 LIMITLESS_LITE_SOFTWARE=1`): `SOFTWARE H264 FALLBACK` surfaced in log/status; 60 fps, 0 drops, E2E ~329-333 ms (17-frame software MFT buffering) - documented, never silent.
- **Final state**: host running normal/armed mode, autoLiteMode=1, resolutionMode=1, tablet 0.3.4/versionCode 6, all test env vars unset.

### Session 49 resource optimization verification (2026-12-16)
Method: same machine/tablet/desktop scene; host CPU = sum of `ProcessThread.TotalProcessorTime` deltas over the sample window (`perf.ps1`); tablet CPU = sum of `/proc/<pid>/task/*/stat` utime+stime deltas over the window (one-core %, `USER_HZ=100`) with Android `top`/`dumpsys` cross-check; streaming resolution 2560x1600@120 NVENC HEVC (adaptive bitrate 25-40 Mbps), Display mode = streaming, Deck mode = native UI stream stopped.

| Metric (one-core %) | Before | After |
|---|---|---|
| Host Display streaming | 32.4-40% | **20.9%** (8 s sample; Stream 11.1, driver 7.4, UI ~1.2) |
| Host Deck (stream stopped) | 10.3% | **3.3%** |
| Host Cursor thread (Display) | 4.1% | **0.4-0.8%** |
| Host Telemetry thread | 1.6-2.1% | **0.4-0.8%** |
| Host WinDKey thread | 1.2% | **~0.5%** |
| Tablet Display streaming | 82.6% (top 82.1%) | **75.9%** (top 71.4%) |
| Tablet Deck (native) | 30.8% (top 31.0%) | **7.8%** (top 7.1%) |
| Tablet ControlStats (Display) | 7.0% | **2.8%** |
| Tablet GLThread (Display) | 26.6% | **24.2%** |
| Tablet main thread (Deck) | 15.6% | **4.6%** |
| Tablet RenderThread (Deck) | 5.4% | **1.5%** |

- **Streaming quality preserved**: host stats 112-117 fps sent/presented, **0 drops**, E2E ~29-40 ms at 25-40 Mbps; tablet decoder `OMX.qcom.video.decoder.hevc` 2560x1600@120Hz. Lite mode sanity: 59-60 fps, 0 drops, E2E ~28 ms, tablet 57% one core, host 72.5% one core (QSV/CPU path; hardware IGPU QSV + CPU NV12 conversion, no dGPU; logged as fallback path).
- **Functionality checks**: cursor overlay rendered on tablet and cursor shape/visibility still updates; tablet touch injection mapped correctly ((1280,800) -> host cursor (3200,800)); Deck native UI screenshot identical layout; host Settings screen opens/renders/returns; host auto-reconnect after APK install and auto-update tablet 6 -> 7 verified; no codec errors/GC logs beyond normal.
- **Package**: APK 3,548,079 bytes (versionCode 7 / 0.3.5); `dist\Limitless.exe` 15,315,456 bytes (14.61 MB).
- **Memory**: host ~177 MB WS / ~269 MB private streaming (~80 MB private Deck); tablet ~150 MB RSS including 2560x1600 EGL/SurfaceTexture buffers; unchanged range (not a regression target in this pass).

### Session 50 immersive work-area / taskbar verification (2026-12-16)
- **Before**: toggle hid `Shell_SecondaryTrayWnd` only; `GetMonitorInfo` work stayed `1920,0-4480,1516` on monitor `1920,0-4480,1600`; maximized Notepad rect `1908,-12-4492,1528` (stopped 84 px above bottom).
- **After ON**: `immersive: ON (taskbar hidden=1, work 1920,0-4480,1516 -> 1920,0-4480,1600)`; `work=1920,0-4480,1600`, taskbar visible=false; Notepad maximized rect `1908,-12-4492,1612` (fills visible monitor to 1600 boundary); tablet Display screenshot showed Notepad to the bottom edge with no taskbar/strip.
- **After OFF**: `immersive: adjusted 1 maximized window(s) (immersive off)`, `immersive: restored 1 taskbar(s), work=1920,0-4480,1516 (toggle)`; work=1516, taskbar visible=true, Notepad rect `1908,-12-4492,1528`.
- **Crash recovery**: killed host while immersive ON -> work remained 1600/taskbar hidden + backup `1920,0,4480,1600,1920,0,4480,1516,1`; restart logged `immersive: startup recovery restored taskbar/work area 1920,0-4480,1516`; work=1516/taskbar visible, backup cleared, host reconnected ~113-115 fps / 0 drops.
- **Package**: `dist\Limitless.exe` `15,347,712` bytes (14.64 MB); Android unchanged 0.3.5 / versionCode 7; host build clean.

### Session 51 iPhone-style slider verification (2026-12-16)
- **Build/package**: full `windows\package.ps1` -> APK 3,399,714 bytes (versionCode 8 / 0.3.6), `dist\Limitless.exe` 15,199,744 bytes (14.50 MB); host `/W4` clean; auto-update tablet 7 -> 8 verified (log + `dumpsys package` versionCode=8/versionName=0.3.6).
- **UI screenshots**: shared `Art.slider` renders thick dark-glass capsule track + white filled capsule (no knob) + adaptive inline icon; Deck Master Audio (0% muted, 63% drag), Deck light Tablet card brightness (55%, 75%, 100%), Island Master/Brightness (0%, 52%, 70%, 99%, 100%) and expanded app mixer (100%, 46%).
- **Interaction**: touch drag/tap tested on packaged build - Deck brightness 55->75->100, Deck master drag 38/47/55/63->0, Island master 0->52->0, Island brightness ->70->100, app mixer slider 100->55/50/46->100; host RPC logs confirm `set_volume` / `set_app_volume` results and cross-surface sync.
- **Streaming sanity**: Display mode 2560x1600@120 NVENC HEVC, sentFps 114.2-117.2 / tablet presented 114.7-117.2 fps, drops 0, E2E 36.2-36.3 ms at adaptive target 40 Mbps right after mode switch; later steady-state sample ~103-106 fps / 0 drops / E2E 42-49 ms after adaptive downshift to 25 Mbps (ladder cycled 40->25->40 as designed); no host video/decoder changes this session (Android UI + version handshake only).
- **Final state**: host running Display mode, tablet 0.3.6/versionCode 8, master 0% muted, app volumes 100%, brightness 100%, Island collapsed, Auto Lite armed (AC+dGPU normal path), immersive OFF, streaming ~103-117 fps / 0 drops.

### Session 52 Island smooth show/hide verification (2026-12-16)
- **Baseline (before Session 52)**: `dumpsys gfxinfo dev.limitless.app` after reset + Island touch open/close/hover: 29-32% janky frames (e.g., 23/77 frames 29.87%, 43/147 29.25%, 46/143 32.17%), 50th 11-15 ms, 90th 17-21 ms, 95th 22-24 ms, slow UI thread 23-45, slow issue draw commands 23-42; live content redraw + growing clip sliced card/text geometry in screenrecord frames.
- **After Session 52 (final UI code)**: three touch open/close cycles: **1 janky frame / 260 frames (0.38%)**, 50th 8 ms, 90th 14 ms, 95th 16 ms, 99th 17 ms, missed vsync 0, slow UI 0, slow bitmap uploads 0; second clean 3-cycle run: **1 / 259 (0.39%)**, 50th 8 ms, 90th 9 ms, 95th 10 ms, 99th 13 ms, slow UI 1, slow bitmap uploads 0. Clean hover open + 7 quick-tile cursor moves: 3 janky / 88 frames (3.4%), slow bitmap uploads 0, 90th 16 ms / 99th 28 ms (cold ARMED snapshot/capture frames only; steady hover reuses cache).
- **Frame pacing**: `dumpsys gfxinfo framestats` during the spring morph shows IntendedVsync every 8.33 ms with UI work ~2-4 ms and 0 modern janky flags on animation frames; screenrecord 98 fps capture shows smooth scaled/faded content open and close with no sliced regions.
- **Visual**: 2560x1600 screenrecord contact sheets (open, collapse, mixer toggle) and final screenshot verified; header status visible throughout transitions, pill identity fades with glass, no clipping artifacts.
- **Package/update**: full `windows\package.ps1` -> APK **3,409,342 bytes** (versionCode 9 / 0.3.7), `dist\Limitless.exe` **15,208,960 bytes (14.50 MB)**; auto-update tablet 8 -> 9 verified; `dumpsys package` versionCode=9/versionName=0.3.7.
- **Streaming sanity (final package)**: Display mode 2560x1600@120 NVENC HEVC sentFps 100.6-104.3 / tablet presented 101.3-104.8 fps, drops 0, E2E 41.0-42.7 ms, adaptive target 25 Mbps (Auto Lite armed AC+dGPU normal path); no host video/decoder changes this session.
- **Final state**: host running Display mode, tablet 0.3.7/versionCode 9, master 0% muted, app volumes 100%, tabletBrightness=100 persisted, Island collapsed, immersive OFF.

### Session 53 experimental themes / Violet Glass Island verification (2026-12-16)
- **Package**: full `windows\package.ps1` -> APK **3,678,155 bytes** (versionCode 10 / 0.3.8), `dist\Limitless.exe` **15,479,808 bytes (14.76 MB)**; host `/W4` clean; runtime extracted `limitless.apk` SHA-256 matches built APK (`289959C3...332FD7`); installed tablet versionCode=10 / versionName=0.3.8; auto-update 9 -> 10 verified (initial packaged 0.3.8 build) and final packaged payload installed/connected.
- **Themes UI/state**: host Settings `EXPERIMENTAL THEMES` screenshots show Obsidian active then violet-gradient `VIOLET GLASS` active with live message; log `theme: island -> OBSIDIAN BURGUNDY` then `-> VIOLET GLASS (experimental)`; `HKCU\Software\Limitless\islandTheme=1` persisted across restart; tablet live switches both directions verified by screenshots (Obsidian restored intact, Violet re-rendered).
- **Visual replication**: reference `5eaf082594b0d4eec6543f56c2ac0d2c.jpg` (violet 3D glass tiles/orbs/capsules, thick beveled icy/cyan/lilac rims, pink/violet glow, top-left glints, floral/star motifs) compared across passes 1-6 using 2560x1600 tablet screenshots + crops; final Violet Island screenshots (`s53_live_violet`, `s53_final_island`, pass5/pass6 mixer + hover) verified glass slab thickness, orb housing rings, active pills, sliders, mixers, botanical sprigs and sparkles without clipping/layout regressions.
- **Performance (final UI code, `dumpsys gfxinfo`)**: touch open/close x3: **2 janky / 263 (0.76%)**, 90th 16 ms, 95th 18 ms, 99th 18 ms, missed vsync 0, slow UI 1; cold process hover open after force-stop: **2 janky / 53 (3.77%)**, 90th 18 ms, 99th 28 ms, missed vsync 0; hover + 7 quick-tile moves on-demand 6/84 frames, 90th 14 ms (UI draw 3-8 ms; irregular on-demand frames count in gfxinfo legacy metric); slider/master/brightness/mixer drag test 9 janky / 266 (3.38%), 50th 7 ms, 90th 18 ms, 99th 57 ms, missed vsync 2, slow UI 4. Framestats: opening animation IntendedVsync every 8.33 ms, UI 2-6 ms, flags 0 on animation frames. Worker logs: snapshot render 94 ms cold / 39 ms warm, shell 31.5 ms; UI animation `onDraw` 1-5 ms (debug logs removed).
- **Final state**: packaged host running Display mode, tablet 0.3.8/versionCode 10, theme Violet Glass persisted/live, master 0% muted, app volumes 100%, tabletBrightness=100 persisted, Island collapsed, immersive OFF, streaming ~100-106 fps / 0 drops / E2E ~40-42 ms / adaptive 25 Mbps.

### Session 54 smooth cross-display window animation verification (2026-12-16)
- **Display topology / DPI**: Laptop `\\.\DISPLAY1` 1920x1080@144 Hz, 120 DPI (1920x1080 monitor, work 0,0-1920,1020); Tablet VDD `\\.\DISPLAY10` 2560x1600@120 Hz, 168 DPI (monitor 1920,0-4480,1600, work 1920,0-4480,1516).
- **Package/build**: release embed `windows\package.ps1 -SkipAndroid` clean -> `dist\Limitless.exe` **15,511,552 bytes (14.79 MB)**; host RelWithDebInfo + packaged Release builds clean; APK unchanged 3,678,155 bytes versionCode 10 / 0.3.8; tablet `dumpsys package` versionCode=10/versionName=0.3.8; runtime prepared 12 embedded files; packaged host connected/streamed.
- **Per-frame raw Win32 test window (`WM_WINDOWPOSCHANGED`, per-monitor-v2 aware)**:
  - Normal Laptop->Tablet (`500,250-1200,730` 700x480@120 DPI, inactive Tablet taskbar click): host anim 36 frames 262 ms dev / 280 ms packaged -> `2710,422-3690,1094`; app final `2710,422,980,672`@168 DPI; 33 pos frames span 232-251 ms, gap avg 7.25-7.84 ms (min 5.63, max 26.26 ms across `WM_DPICHANGED`), monotonic x; `dpichg 168,168 sug=...980,672` once. Reverse: 36 frames 258-260 ms -> `610,270-1310,750`, final `610,270,700,480`@120 DPI, gap avg 7.18-7.4 ms (min 4.53,max 12.95), monotonic.
  - New window while Start open on Tablet: `300,200-1000,680` -> `2710,422-3690,1094`, 36 frames 273 ms, final 980x672@168 DPI, gap avg 7.75 ms (max 22.29 across DPI switch), monotonic. Start open + Escape: no placement/anim logs, rect unchanged.
  - Maximized Laptop->Tablet: `-9,-9-1929,1029 -> 1907,-13-4493,1529 [max]`, 36 frames 274 ms, done `1908,-12-4492,1528`; reverse 36 frames 277 ms -> `-9,-9-1929,1029`; size morph after DPI switch continuous (many small resize frames, no normal-rect flash; final app log transitions 1907,-13,2586,1542 -> 1908,-12,2584,1540). Active-window-on-other-display shell minimize/restore path: minimized->restored 19.6-24.1 ms, animation 35-36 frames 255-274 ms.
  - Minimized window restored via other-display taskbar: 36 frames 267 ms, final `2710,422,980,672`@168 DPI.
  - Window Teleport normal round-trip: 500,250-1200,730 -> 2563,392-3543,1064 (42 frames 316 ms) -> exact 500,250-1200,730 (43 frames 306 ms); maximized teleport round-trip restored exact `-9,-9-1929,1029` (42-43 frames 314-321 ms).
- **Click classification latency**: pre-fix 100-132 ms/click (cold 106 ms) from 25x3 Current* UIA property reads; now startup warm-up 70-92 ms off critical path for both taskbars, warm click classify 34-64 ms (ElementFromHandle 2-9 ms + FindAllBuildCache on cached BoundingRectangle/AutomationId with Button ControlType condition 28-54 ms), fallback TrueCondition on empty/unavailable provider.
- **Streaming sanity (packaged host during/after animations)**: sentFps 116.6-117.4 / devFps 116.8-117.2, **0 drops**, E2E 26.5-32.0 ms, target 40 Mbps (adaptive 25/40 cycling); dev host 117-119 fps 0 drops; NVENC HEVC 2560x1600@120, no fallback.
- **Final state**: packaged host running, tablet 0.3.8/10, Violet Glass persisted (`islandTheme=1`), streaming ~105-117 fps / 0 drops (116.6-117.4 fps / E2E 26.5-32.0 ms at 40 Mbps during animations; adaptive steady state ~102-106 fps / 25 Mbps / E2E ~34.5-47.2 ms), master 0% muted, app volumes 100%, tabletBrightness=100 persisted, immersive OFF, test windows closed, cursor neutral (3200,900, clip 0,0-4480,1600).

### Session 55 touchscreen gesture engine verification (2026-12-16)
- **Package/build**: `gradlew assembleDebug` clean; `windows\package.ps1 -SkipAndroid` clean Release -> `dist\Limitless.exe` **15,409,152 bytes (14.70 MB)**; APK **3,535,935 bytes** (versionCode 11 / 0.3.9); runtime extracted APK SHA-256 matches built APK (`EE367B4E2129F367251FF9AA33C9053A6EBC139F3C8F14EC925C7F6285136A1C`); installed tablet versionCode=11 / versionName=0.3.9; temporary TouchSelfTest receiver/hook removed from final manifest/APK (dumpsys grep empty).
- **Single-touch end-to-end (raw Win32 probe window on Tablet, `adb shell input`)**: tap at local (1280,800) -> cursor `3200,800`, `ldown`/`lup` at `3200,800`; drag local (1100,650)->(1400,900) 300 ms -> cursor `3020,650` to `3320,900`, left-down after 4-DIP slop at `3032,660`, left-up at `3320,900`; double tap -> two `ldown/lup` pairs at `3170,800`; 700 ms stationary hold -> host `touch gesture: long-press -> right click`, probe `rdown/rup` at `3120,750` after ~488 ms.
- **Multi-touch end-to-end (temporary Android broadcast harness generating real multi-pointer MotionEvents through `MainActivity.onTouchEvent`, removed before final package; two-finger/three/four/edge)**:
  - **2-finger pan**: 2 contacts local (1100,700)/(1400,700) moving up 160 px over 15 frames -> host `touch gesture: two-finger pan/scroll`, probe wheel deltas `-6/-7...` every ~8 ms at cursor anchor `3170,700`, inertia tail decaying to `-1` over ~840 ms. Horizontal pan -> `hwheel delta=-6/-7...` at `2970,750`. Classic WinForms multiline TextBox probe scrolled line 0 -> 3.
  - **2-finger pinch**: contacts 1100/1400 -> 929/1600 local x -> host `touch gesture: two-finger pinch zoom`, probe 15 `wheel` events with `ctrl=1`, deltas `191,86,80,75,70,66,...` at `3170,750`, no inertia.
  - **2-finger tap**: ~80 ms tap at local (1250/1450,750) -> host `touch gesture: two-finger tap -> right click`, probe `rdown/rup cursor=3270,750`.
  - **3-finger**: swipe up -> host `three-finger swipe up -> task view`, foreground `852922 'Task View' 'XamlExplorerHostIslandWindow'`, Esc returned `TouchProbeA`; swipe down -> host `win+d: cursor display Tablet (\.\DISPLAY10) -> minimized 1 window(s) on that display only; nonActiveRestored=4 ...`, probe iconic true, next gesture `restored 2 window(s)` iconic false; tap -> host `three-finger tap -> search`, foreground `'Search' 'Windows.UI.Core.CoreWindow'`; swipe left/right -> host logs `next app` / `previous app` (Alt+Tab/Alt+Shift+Tab).
  - **4-finger**: swipe left/right -> host logs `next desktop` / `previous desktop`, `CurrentVirtualDesktop` GUID `C8-BD-5A-8B-...-F0` -> `B7-88-F6-19-...-E4` -> back; tap -> host `four-finger tap -> notifications`.
  - **Edge swipes**: right edge -> host `edge swipe right -> notifications`; left edge -> `edge swipe left -> widgets`; bottom edge up -> `edge swipe bottom -> start`; tapping tablet bottom taskbar Start area still opened Start/Search (edge tap click preserved).
  - **Display Lock locked-away**: Ctrl+[ lock to Laptop (virtualized probe clip `0,0-1536,864`, cursor `768,432`); tablet tap -> host `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)`; cursor/clip unchanged; Ctrl+[ unlock restored full clip `0,0-3584,1280` virtualized (physical 0..4480x1600).
- **Final clean package sanity**: `adb -s dd5697a0 shell input tap 850 1560` on packaged host + final clean APK opened Windows Start/Search (`'Search' 'Windows.UI.Core.CoreWindow'`), Esc returned foreground to OpenCode.
- **Streaming**: final packaged host Display 2560x1600@120 NVENC HEVC, sentFps ~98.8-103.0 / devFps ~98.8-103.0, **0 drops**, E2E ~41.8-47.4 ms, adaptive target 25 Mbps (startup 40 Mbps ~96-97 fps / 0 drops); no codec/fps fallback.
- **Final state**: `dist\Limitless.exe` (PID 5368) running, tablet 0.3.9/versionCode 11, Display streaming ~99-101 fps / 0 drops, `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=1`, audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 56 window teleport chord + Island swap verification (2026-12-16)
- **Package/build**: full `windows\package.ps1` clean; `dist\Limitless.exe` **15,382,016 bytes (14.67 MB)** SHA-256 `B621237841FE9065A5ADBABDBE5A32EB6BE8623705AA0F94F719DB82080B2D80`; APK **3,490,382 bytes** (versionCode 12 / 0.4.0) SHA-256 `1EAFC3148DCEDB0DCA2F74FCE0DE237CDA448CB80FC7F1E5892B203C0BB4FA5B`; runtime extracted 12 embedded files; runtime `limitless.apk`, device `base.apk` and built APK SHA-256 identical; installed versionCode=12/versionName=0.4.0; host startup keybind log shows only 4 shortcuts (no Window Teleport).
- **Raw Win32 probe chords (RelWithDebInfo host)**: WinTab Tablet (3200,758) `Ctrl+Shift+backtick` + left click -> Laptop `2710,422-3690,1094 -> 610,270-1310,750` (43 frames 309 ms), teleport log `normal=610,270,1310,750`; WinLap Laptop (450,420) `Ctrl+Shift+backtick` + right click -> Tablet `300,180-1000,660 -> 2297,288-3277,960` (43 frames 312 ms), teleport log `normal=2297,288,3277,960`; non-target window unchanged. Final packaged host PID 21072: WinPkg `500,250-1200,730` chord-right -> `2563,392-3543,1064` (43 frames 323 ms), chord-left -> exact `500,250-1200,730` (43 frames 315 ms), old `Ctrl+Alt+T` produced zero teleport/swap/anim/hotkey log lines.
- **Island TELEPORT swaps (RelWithDebInfo host)**: both windows swapped in one RPC - WinTab `610,270-1310,750 -> 2710,422-3690,1094` (42 frames 320 ms), WinLap `2297,288-3277,960 -> 300,180-1000,660` (42 frames 321 ms); one desktop - WinLap `300,180-1000,660 -> 2297,288-3277,960` (43 frames 309 ms) result `swapped 'WinLap' <-> Desktop`; maximized OpenCode <-> Desktop round-trip `-9,-9-1929,1029 -> 1907,-13-4493,1529 [max]` (42 frames 320 ms) -> exact `-9,-9-1929,1029` (42 frames 321 ms); both desktop -> no-op logged, `window_teleport ok=1`, no animations.
- **UI/telemetry**: host Settings screenshot 4 keybinds only; host footer `WINDOW SWAP: ISLAND TELEPORT / CTRL+SHIFT+backtick + CLICK`; Island quick tile `TELEPORT / SWAP`; Deck rail 4 tools SHOT/BOTH/LOCK/FULL, no hero teleport pill, subtitle `FOCUSED FOREGROUND APP - SWAP VIA ISLAND`; Deck -> Display resumed streaming 0 drops.
- **Streaming sanity (final packaged host + clean APK)**: Display 2560x1600@120 NVENC HEVC, sentFps ~97.8-107.0 / devFps ~98.4-105.7, **0 drops**, E2E ~41.7-49.0 ms, adaptive target 25 Mbps (startup 40 Mbps), no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` (PID 21072) running, tablet 0.4.0/versionCode 12, streaming ~98-107 fps / 0 drops / target 25 Mbps / E2E ~42-49 ms; registry `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 57 vanilla Windows window behavior verification (2026-12-16)
- **Package/build**: full `windows\package.ps1` clean; `dist\Limitless.exe` **15,237,120 bytes (14.53 MB)** SHA-256 `1F50968C697505D1CC03EDC179CE41420E67742F302A2CC35980A02B2D167B6D`; APK **3,490,042 bytes** (versionCode 13 / 0.4.1) SHA-256 `C9B234384FD8BA6C76C1F4829ADBD1FEDDCB56E6176DE87D50B16FBB683110B4`; runtime extracted 12 files; auto-update 12 -> 13 succeeded; device `base.apk`, runtime `limitless.apk` and built APK SHA-256 identical; `dumpsys` versionCode=13/versionName=0.4.1.
- **Vanilla placement**: clicked Tablet desktop (4380,300) then launched raw probe `WinPlace` at `500,250`: stayed `500,250-1200,730`; host log slice had zero placement/anim/teleport/win+d lines (previous placement would have routed/animations it to Tablet).
- **Vanilla Win+D (native global Show Desktop)**: `WinLapD` Laptop `300,180-1000,660` + `WinTabD` Tablet `2300,300-3000,780` + OpenCode; `Win+D` #1 set `IsIconic=True` on both probes and OpenCode; `Win+D` #2 restored both probes exact `300,180-1000,660` / `2300,300-3000,780` and OpenCode exact `-9,-9-1929,1029`; host logs for both presses had zero win+d/show-desktop/placement/anim/teleport lines.
- **Old chord removal**: `Ctrl+Shift+backtick` + right click on `WinLapD` only produced native `rdown`/`rup` at 650,420 (probe log), window stayed `300,180-1000,660`, host log had zero teleport/swap/animation lines.
- **UI**: Island 5 quick tiles (LOCK/SHOT/CAM/AUDIO/IMMERSIVE) in 5-column layout, no TELEPORT; Deck hero subtitle `FOCUSED FOREGROUND APP`, 4 rail tools; host footer `ISLAND / CONTROL DECK -> WHITELISTED CONTROL RPC`; Deck -> Display resumed streaming 0 drops.
- **Streaming sanity (final packaged host + clean APK 13)**: Display 2560x1600@120 NVENC HEVC, sentFps ~109.4-116.4 / devFps ~109.6-115.8, **0 drops**, E2E ~31.6-39.2 ms, adaptive target 25 Mbps; no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` (PID 16960) running, tablet 0.4.1/versionCode 13, streaming ~109-116 fps / 0 drops / target 25 Mbps / E2E ~32-39 ms; registry `islandTheme=0`, `resolutionMode=1`, `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey` untouched/ignored; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 58 music/media overlay removal verification (2026-12-16)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; `dist\Limitless.exe` **15,181,312 bytes (14.48 MB)** SHA-256 `3E46CD7D6E185373D1C051E4602878D59C91099BE9377322DEDE094549D5A9A8`; APK **3,473,566 bytes** (versionCode 14 / 0.4.2) SHA-256 `5EA6D888DD23746914F5E1F1B4CE6AE6E4F1488E14005A39A80C9930FEDC9F42`; runtime extracted 12 files; auto-update 13 -> 14; device/runtime/built APK hashes identical; `dumpsys` versionCode=14/versionName=0.4.2.
- **UI**: Deck screenshot shows no bottom-right MEDIA panel/album disc/seek bar/transport cards; hero subtitle `FOCUSED FOREGROUND APP`, 4 rail tools, mixer and right cards intact; Island 5 quick tiles; Deck -> Display stream resumed 0 drops.
- **Host**: no WinRT/SMTC includes/libs or `media:` log lines; telemetry has no `media` field; `media`/`media_seek` RPC branches removed; streaming ~108.7-112.7 fps / 0 drops / E2E 34.2-36.1 ms / target 25 Mbps.
- **Final state**: packaged `dist\Limitless.exe` (PID 19576) running, tablet 0.4.2/versionCode 14, streaming ~109-113 fps / 0 drops / target 25 Mbps / E2E ~34-36 ms; registry `islandTheme=0`, `resolutionMode=1`, `syncMode=0`, `autoLiteMode=0`; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 59 FxSound-style Tablet Sound FX verification (2026-12-16)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; `dist\Limitless.exe` **15,258,624 bytes (14.55 MB)** SHA-256 `6A6D06EB09176EE95B167D2CF7F613BE1204FDAB11838864689CD4AD8D5CF1ED`; APK **3,483,742 bytes** (versionCode 15 / 0.4.3) SHA-256 `D90B7461C6318A36740941ED9BF41EC01075B1D0E01486838BB83A4F7203C38F`; runtime extracted 12 files; auto-update 14 -> 15; device/runtime/built APK hashes identical; startup `audio fx: loaded enabled=1 profile=GENERAL (general) values=45/20/35/45/40`.
- **Offline DSP (48 kHz stereo)**: bypass 1 kHz 0.25 rms=0.17678 peak=0.25000 exact; profile 1 kHz RMS vs bypass: GENERAL +0.91 dB, MUSIC +1.17, VOICE +0.95, STREAMING +1.93, GAMING +0.38, MOVIES +1.05, CLASSIC +0.80, LIGHT +0.40, BASS BOOST +1.57; 80 Hz: +3.04/+5.05/-1.09/+1.44/+4.59/+4.36/+5.00/+1.60/+9.69 dB; 8 kHz: +2.53..+7.45 dB. Clarity 10 @5k +4.48 dB; Bass 10 @80Hz +7.18 dB peak 0.6215; Surround 10 side +2.98 dB peak 0.2821; Ambience 10 tail rms 0.000341 peak 0.003828 (max 0.5592); Dynamic 10 quiet +8.50 dB (peak 0.0846) / loud +0.02 dB (peak 0.6409); limiter stress Bass Boost 70Hz 0.98 -> **peak 0.9200** (ceiling 0.92, rms 0.6493, zero overshoot); crossfade max delta 0.0316. CPU: 60 s @48k in 779 ms = **77x realtime** (default and worst-case values=100); 96k 10 s in 431 ms = **23.2x realtime**.
- **Deck live control**: screenshots confirm SOUND FX card active/BYPASS; live RPCs cycled all 9 profiles, toggled enabled false/true, tweaked CLARITY to 65 (`Sound FX CLARITY 6.5`), persisted registry `audioFxEnabled/audioFxProfile/audioFxValues`, synced `AudioFxState` type 20; UI footer shows `SOUND FX PROFILE ...`/`SOUND FX BYPASS`.
- **End-to-end audio route**: host active route log `audio fx: route start ... profile=BASS BOOST ...`, `PC output -> tablet ... 48000Hz/2ch/32f -> tablet stereo PCM16`; Android `LimitlessAudio`: built-in speaker preferred id=3 ok=true, focus result=1, tablet audio started 48000 stereo PCM16 buf=15376, first audible PCM peaks including **30146** = round(0.92*32767) confirming limiter ceiling end-to-end; route off restored PC output and cleared `audioMuteBackup`.
- **Streaming**: Display mode 1920x1200@120 NVENC HEVC, sentFps ~119.2-120.0 / devFps ~117.1-120.7, **0 drops**, E2E ~35-59 ms, target 40 Mbps adaptive, no fallback.
- **Final state**: packaged `dist\Limitless.exe` (PID 568) running, tablet 0.4.3/versionCode 15, streaming 0 drops; registry `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, audio route off/backup empty, `islandTheme=0`, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 60 Violet Glass theme removal verification (2026-12-16)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug` clean (pre-existing deprecation warning only), full `windows\package.ps1`; `dist\Limitless.exe` **15,176,192 bytes (14.47 MB)** SHA-256 `906BC23D863F112563F1ADE6AAE4D2644053C54FF28E39EB9C708A93B0A2DC59`; APK **3,403,498 bytes** (versionCode 16 / 0.4.4) SHA-256 `0C1DB7FBDC36D471AF64C614BF73DAD010465C8B4F4D00989F539FE933319541`; runtime extracted 12 files; auto-update 15 -> 16 succeeded; device/runtime/built APK SHA-256 identical; `dumpsys` versionCode=16/versionName=0.4.4.
- **Source/APK/threads**: zero source matches for violet/theme/islandTheme/VioletGlass/VioletRender/LimitlessIslandRender under `android`/`windows`; 7 `classes*.dex` ASCII scan found none of `VioletGlass`, `VioletRender`, `LimitlessIslandRender`, `islandTheme`, `VIOLET GLASS`, `EXPERIMENTAL THEMES`, `violet`; tablet app thread list showed no `LimitlessIslandRender` (only LimitlessAudioS/LimitlessCamera/LimitlessCtl/LimitlessDecode/LimitlessTeleme/LimitlessVideoC/VideoS + RenderThread/main).
- **Host Settings UI**: `Print-Host` (`s60_host_settings`) shows only `AUTO LITE & KEYBINDS` (USB2 Auto Lite + 4 keybind rows + Reset Defaults/Save & Apply/Back), no `EXPERIMENTAL THEMES` row; footer `AUTO LITE SETTING + SHORTCUTS ARE SAVED TO HKCU\Software\Limitless AND APPLIED IMMEDIATELY.`; Back returns to main console (`s60_host_final`); current run log has 0 theme/violet lines.
- **Tablet UI**: 2560x1600 `Snap-Tablet` screenshots verify Obsidian/Burgundy Island expanded (`s60_island`, 5 quick tiles), mixer expanded (`s60_island_mixer`, 3 active apps + sliders), Deck (`s60_deck3`, `TABLET SOUND FX` card BASS BOOST ON values 3.0/1.0/2.5/4.5/9.0, no Violet Glass), and Display after switching back (`s60_final_display`, Island collapsed, streaming resumed).
- **Final state**: packaged `dist\Limitless.exe` (PID 19916) running, tablet 0.4.4/versionCode 16, Display streaming ~119-121 fps / **0 drops** / target 40 Mbps / E2E ~30-57 ms; registry `islandTheme` absent, `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, audio route off / `audioMuteBackup` empty, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `teleportHotkey` untouched/ignored; `ptest=0`; cursor `3200,900`, clip `0,0-3840,1200`, foreground OpenCode.

### Session 61 busy clock cursor-shape removal verification (2026-12-16)
- **Package/build**: clean Android `assembleDebug` + full `windows\package.ps1`; `dist\Limitless.exe` **15,175,680 bytes (14.47 MB)** SHA-256 `E74A09582261208D7908955AACB4408ED0CBCEA80B83599CB92133C5CDD10EE7`; APK **3,403,214 bytes** (versionCode 17 / 0.4.5) SHA-256 `2276C94ADD69CB5CCCD1D4601893C90C4DD14686487587D2D8F8C4E794E60B0D`; runtime extracted 12 files; auto-update 16 -> 17 succeeded; device/runtime/built APK hash match; `dumpsys` versionCode=17/versionName=0.4.5.
- **Cursor behavior**: host `cursorShapeCode` no longer loads/maps `IDC_WAIT`/`IDC_APPSTARTING` to shape 9 (falls back to arrow 0; shape 9 reserved/unused); Android `CursorView` busy ring/clock-hands branch removed (shape 9 falls back to arrow). Temporary WinForms `WaitCursor` probe window at `2300,300` on Tablet/VDD with host cursor at `2500,420`: tablet screenshot `s61_wait_cursor` + crop `s61_wait_cursor_crop` verified crisp normal arrow, no clock; probe closed, no test windows.
- **Final state**: packaged `dist\Limitless.exe` (PID 18900) running, tablet 0.4.5/versionCode 17, Display streaming ~119-120 fps / **0 drops** / target 40 Mbps / E2E ~30-44 ms; registry `islandTheme` absent, `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, audio route off / `audioMuteBackup` empty, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `teleportHotkey` untouched/ignored; `ptest=0`; cursor `3200,900`, clip `0,0-3840,1200`, foreground OpenCode.

### Session 62 extension fluidity + laptop benchmark-board removal verification (2026-12-16)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug` clean, full `windows\package.ps1`; `dist\Limitless.exe` **15,172,608 bytes (14.47 MB)** SHA-256 `B7067B5F58CF7EC4F8EE60CA4B317D143FDFE0CF32AA6A30F81AAA6ADD27E372`; APK **3,409,958 bytes** (versionCode 18 / 0.4.6) SHA-256 `0A4FB410F5149AEFB442E26E31714C4D861AB1E2846E6A9549D1DB10CF29A401`; runtime extracted 12 files; auto-update 17 -> 18 succeeded; device/runtime/built APK hashes match; `dumpsys` versionCode=18/versionName=0.4.6.
- **Before**: 5 s continuous cursor motion: app window layer ~108-115 fps, 5-7 intervals >12 ms / 126 (max 34-43 ms); `dumpsys gfxinfo` 1010 frames, 41 janky (4.06%), 29.60% legacy janky, missed vsync 0, slow UI 0, slow issue draw commands 41 — while host benchmark board still showed ~120 fps / 0 drops.
- **After**: 5 s continuous cursor motion with GL cursor in `VideoGlView`: `dumpsys gfxinfo` **Total frames rendered: 0** (Janky 0); app window layer static/no cursor layer updates; cursor on dark/white screenshots `s62_gl_arrow_crop`/`s62_white_cursor_crop` crisp normal arrow, no trails/boxes; Island overlay `s62_island_glcursor` works with native CursorView; no probes left (`ptest=0`).
- **Video cadence**: BLAST layer ~120.0-120.2 fps, mean 8.32-8.49 ms, p50 8.32-8.49 ms, p95 9.29-10.21 ms, 1-3 intervals >12 ms per 126, max 13.42-15.70 ms, **0 >16 ms**; host sentFps ~119-120.5 / devFps ~118-121 / drops 0 / E2E ~27-48 ms across samples; no codec/fps fallback.
- **Host console**: 940x700 client; main console + Settings screenshots (`s62_host_main`, `s62_host_settings`) confirm benchmark/FPS-history board removed, all rows and keybind editor fit, Back/open hit-testing works.
- **Final state**: packaged `dist\Limitless.exe` (PID 16200) running, tablet 0.4.6/versionCode 18, Display mode streaming ~119-120 fps / **0 drops**, cursor `3200,900`, clip `0,0-3840,1200`, OpenCode foreground; registry `audioFxEnabled=1`, `audioFxProfile=8`, `audioFxValues=30,10,25,45,90`, audio route off / `audioMuteBackup` empty, `islandTheme` absent, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `teleportHotkey` untouched/ignored; `ptest=0`.

### Session 63 taskbar opening + cleanup/optimization verification (2026-12-17)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug` (only pre-existing `invalidate(int,int,int,int)` deprecation warning), full `windows\package.ps1`; `dist\Limitless.exe` **15,336,960 bytes (14.63 MB)** SHA-256 `FDB6D905DA721CACD8FDAB4459CEA235D74F13ECF88B2A72BA918642ACC4F9E9`; APK **3,567,167 bytes** (versionCode 19 / 0.4.7) SHA-256 `F3B8A51DE07E7B95EBC491F8C649DBD5E35F1640490D814D6756F063EB661EE7`; runtime extracted 12 embedded files; dev run auto-updated tablet 18 -> 19 (`tablet app outdated (versionCode 18); installing bundled APK versionCode=19` -> installed); after the final same-version rebuild the final APK was reinstalled with `adb -s dd5697a0 install -r` (device `base.apk`, runtime `limitless.apk` and built APK SHA-256 all `f3b8a51de07e7b95ebc491f8c649dbd5e35f1640490d814d6756f063eb661ee7`; `dumpsys` versionCode=19/versionName=0.4.7).
- **Taskbar root cause / before**: Vanilla Windows activates a running app's existing window on its own display, so clicking Brave/Explorer on the Tablet taskbar while the window sat on the Laptop focused/launched it on the Laptop (pre-fix touch tap of Explorer taskbar icon opened `This PC - File Explorer` at `1,1-1279,679` on the Laptop with no host move log); also `touchSendMouseClick` used instantaneous down+up (no settle/hold) and `updateIslandHookOnUi` left swallow flags stale when unhooking.
- **Taskbar after (final packaged host + final APK)**: launched/minimized `Windows - File Explorer` on Laptop (`300,150-883,525`), tablet touch tap on Explorer taskbar icon (view `1273,1552`) -> log `taskbar open: 'Windows - File Explorer' -> Tablet [2220,186,2803,561] (windowed)` then `taskbar open: fitted window rect after DPI change`; final window `2220,186-2803,561` on Tablet, foreground Explorer; test window closed, OpenCode foreground restored. Dev checks: PC-mouse click moved windowed Explorer to Tablet; maximized Explorer Laptop `-9,-9-1929,1029` -> Tablet `1909,-11-3851,1139` zoom=True; minimized-restore touch tap -> Tablet `2220,192-2970,692` windowed; Start-button touch tap opened `SearchHost` and host canceled shell activation (no window moved); OpenCode taskbar icon on Tablet while OpenCode already on Tablet left foreground OpenCode with zero move logs; taskbar-toggle minimize of foreground app guard prevents moving the fallback foreground window.
- **Island/hook + touch injection**: expand/collapse hover cycle verified via tablet screenshots (`s63_island_hover` expanded with live status, `s63_after_esc` collapsed clean); host hook now ignores `LLMHF_INJECTED` (synthetic test right-click passed through to underlying app as designed) and clears stale left/right swallow flags + releases in-flight Island pointer up on unhook. Touch click queue settle 12 ms / hold 45 ms verified by reliable Explorer taskbar taps via `adb shell input tap`.
- **Fluidity/optimization**: 4 s continuous cursor motion on final packaged host + final APK: `dumpsys gfxinfo dev.limitless.app reset` -> **Total frames rendered: 0, Janky frames: 0 (0.00%), missed vsync 0, slow UI 0, slow issue draw commands 0**; host stats during motion `sentFps 119.9-120.1`, `devFps 119.5-120.2`, **0 drops**, E2E 48.3-49.4 ms at target 40 Mbps. Steady streaming after Deck -> Display resume: `sentFps 119.8-120.3`, `devFps 119.0-120.1`, **0 drops**, E2E 57.5-59.3 ms (target 40 Mbps, first resumed frame +306 ms). Deck screenshot (`s63_final_deck`) populated from final slim telemetry: active `OpenCode.exe`, master 72%, tablet 100% charging / 31.2 C / 0.01 A / 120 HZ / 1920x1200, mixer OpenCode/Wallpaper/Spotify 100%, SOUND FX BASS BOOST ON 3.0/1.0/2.5/4.5/9.0; Display restored screenshot (`s63_final_display2`) clean with Island collapsed and streaming 120 fps.
- **Dead code**: host removed `keyTap`/`toggleImmersive`, NVML loader/GPU sampling, CPU/RAM/battery/ICMP-ping telemetry fields, `stream.encoder/power/width/height` payload, `processInfoForPid` unused output, `<icmpapi.h>/<iphlpapi.h>` includes and `iphlpapi` CMake link; Android removed legacy `ControlChannel.sendTouch`, `Proto.VERSION_NAME`, `T_TABLET_TELEMETRY`, `Theme.BURGUNDY_BRIGHT`/`Art.vr`, `IslandView.wasExpanded`, `Net.kt` unused import, device->host TabletTelemetry tx/build, and moved battery temp/current into the Activity battery receiver. Host telemetry thread now runs a stable 1 Hz cycle without the 400 ms ICMP ping; final startup log has no errors/failures, Android telemetry logcat has no errors.
- **Final state**: packaged `dist\Limitless.exe` running (PID 24572), tablet 0.4.7/versionCode 19, Display mode streaming ~119.9-120.3 fps / **0 drops**, cursor `3200,900`, clip `0,0-3840,1200`, OpenCode foreground; registry `islandTheme` absent, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, `audioMuteBackup`/`immersiveBackup` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; no test windows/processes left.

### Session 65 latency/fluidity + bug-fix verification (2026-12-17)
- **Package/build**: clean Android `assembleDebug` (only pre-existing `invalidate(int,int,int,int)` deprecation warnings) and full `windows\package.ps1`; `dist\Limitless.exe` **15,216,128 bytes (14.51 MB)** SHA-256 `09C9641EBFD9E7427DBC4051BF0D7E919B880BC7E04C7AB11EA8A36FFDBD2A12`; APK **3,431,094 bytes** (versionCode 20 / 0.4.8) SHA-256 `57C5FAA583236C35542665A9ADADC3A084C1422D9EC4EF06EB8E782B2FD831FE`; embedded runtime extracted 12 files; packaged host auto-updated tablet 19 -> 20 (`tablet app outdated (versionCode 19); installing bundled APK versionCode=20`), device `base.apk` SHA-256 matches built APK (`57c5...31fe`), `dumpsys` versionCode=20/versionName=0.4.8.
- **Streaming (final packaged host + final APK)**: Display 1920x1200@120 NVENC HEVC; steady `sentFps 119.8-120.2`, `devFps 118.8-120.2`, **0 drops**, inflight 4-6 (adaptive credit window base 5, stretches to 6/7/8 to absorb jitter without skipped slots, decays after 6 s calm at 0.4 s/step), E2E ~33.8-48.1 ms across sampled stats (38-41 ms at window 5; up to ~48 ms while stretched); first streaming second after Deck->Display resume had expected warm-up skips=9 (0 drops), then steady skip=0. No codec/fps fallback.
- **Cursor/presentation**: 4 s continuous cursor motion (BLAST latency layer): col1 mean 8.333 ms / p50 8.333 / p95 8.518 / max 8.74, 0 intervals >12 ms / 0 >16.6 / 120.0 fps; col0 mean 8.332 / p95 9.341 / max 21.11 (1 >12 ms, 1 >16.6), col2 mean 8.334 / p95 9.243 / max 17.25 (2 >12 ms, 1 >16.6), 119.99-120.02 fps. `dumpsys gfxinfo` after motion: **0 frames rendered, 0 janky, 0 missed vsync, 0 slow UI, 0 slow issue**; fast-motion tablet screenshots show one crisp arrow (no trails / duplicate arrows after atomic GL cursor snapshot + single-union native invalidation).
- **Island transitions**: 6 hover open/close cycles on final APK: **730 frames, 0 janky (0.00%), p50 8 ms, p90 9 ms, p95 9 ms, p99 10 ms, missed vsync 0, slow UI 0, slow issue 0** (compared with 10/487 = 2.05% before lightweight transition shell and 8/492 = 1.63% after shell but before shader/allocation caching).
- **Deck drag**: FX CLARITY slider 1.5 s drag on final APK: **205 frames, 4 janky (1.95%), p50 14 ms, p90 16 ms, p95 17 ms, p99 22 ms, missed vsync 1, slow UI 4, slow issue 4** (was 13/204 = 6.37%, p99 48-65 ms before cached shaders/geometry/text/theme simplification); final values restored to `30,10,25,45,90`, Deck screenshot verified all cards/mixer/FX/tablet card intact; Deck->Display resumed streaming.
- **BT headphone audio override (bug fix)**: default Windows endpoint `Headphones (WH-CH720N)` (`{181319b2-...}`): old endpoint-loopback path logged `[endpoint loopback]` but tablet stayed silent (reproduced report). New process-loopback path logged `audio: PC output -> tablet: ... 48000Hz/2ch/16i [process loopback] -> tablet stereo PCM16; PC endpoint muted`; tablet `LimitlessAudio` logged `audio output preferred device built-in speaker id=3 ok=true`, `audio focus requested result=1`, `tablet audio started rate=48000 stereo PCM16 buf=15376`, `tablet audio first audible PCM received peak=5987` ~100 ms after route start; route off logged `tablet audio route stopped; PC output restored` and cleared `audioMuteBackup` (registry backup absent after).
- **Pinned-window overlap (bug fix)**: with OpenCode window carrying `WS_EX_TOPMOST`, focused test window on Tablet promoted above it (`ex=0x50100 -> 0x50108`, log `tablet z-order: raised focused Tablet window above pinned topmost window`); on focus switch back to OpenCode demoted (`topmost=False ex=0x50100`); test window/process removed.
- **Upright video (flip fix)**: `LimitlessGl` matrix log per fresh launch shows first buffer identity `[1,0,0,0, 0,1,0,0, ...]` then ~2 ms later the actual Y-flip/crop matrix `[1,0,0,0, 0,-0.98519737,0,0, 0,0,1,0, 0,0.98601973,0,1]`; refreshing `getTransformMatrix` on every latched buffer keeps the stream upright (final 2560x1600 screenshot verified normal orientation).
- **Final state**: packaged `dist\Limitless.exe` (PID 17216) running; tablet 0.4.8/versionCode 20; Display streaming ~120 fps / **0 drops**; OpenCode foreground; cursor `3200,900`, clip `0,0-3840,1200`; registry `audioFxEnabled=1`, `audioFxProfile=8`, `audioFxValues=30,10,25,45,90`, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioMuteBackup`/`immersiveBackup`/`islandTheme` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; no test windows/processes or `/sdcard` test artifacts left.

### Session 67 native Windows touch gestures + latency verification (2026-12-17)
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; `dist\Limitless.exe` **15,240,704 bytes (14.53 MB)** SHA-256 `E035D210CEACA662CA917E90B01E094C16DF7866A7770313DB5FCDE5A3DCA5AB`; APK **3,431,262 bytes** (versionCode 21 / 0.4.9) SHA-256 `1e0cf9683e1ef01aa23c4ddadb4e1cb614dd6db1d8e99f56859b7c0a03346dbf`; runtime extracted 12 files; runtime APK + device `base.apk` + built APK hashes identical; `dumpsys` versionCode=21 / versionName=0.4.9; packaged host PID 24016 running.
- **Native touch behavior (temporary multi-pointer Android MotionEvent harness used for multi-touch checks and removed before the final APK; single-finger via `adb shell input`)**:
  - Single-finger native pan/scroll in OpenCode scrolled the chat content (111,449 changed pixels, host `touch gesture: single-finger pan/scroll (native touch)`) without any mouse text selection; temporary Chromium test page native swipe scrolled `scrollY 0→259` with `pointercancel` takeover and no click (`PD=1 PU=0 TS=1 PC=1 C=0`).
  - Two-finger native pan: `scrollY 259→584` (host `touch gesture: two-finger pan/scroll (native touch)`).
  - Pinch out: `visualViewport.scale 1.000→3.611`; pinch in: `3.611→1.000` (both host `touch gesture: two-finger pinch zoom (native touch)`).
  - Pan then pinch mid-gesture: `scrollY 584→831`, `scale 1.000→1.921` (late second native contact injected; host pinch log).
  - Taps/right clicks: native tap click count `C 0→1`; 2-finger tap `contextmenu X 0→1` (host `two-finger tap -> right click`); 700 ms hold `contextmenu X 1→2` (host `long-press -> right click`); native tap on tablet taskbar Start opened Start menu (2560x1600 screenshot; Esc closed).
  - Custom multi-finger: 3-finger tap host `three-finger tap -> search`; 3-finger swipe up host `three-finger swipe up -> task view`; test page pointer/click counts unchanged (no native touch leak).
- **Touch latency (temporary timestamp probe in APK/host; removed before final build; clock-sync offset from 500 ms ping/pong has up to ±4 ms jitter, one negative outlier observed)**:
  - Host control-receive→native injection same-clock: **0.42–0.89 ms** (N=18: 12 single-pan + 6 two-pan; single median 0.57 ms, two-pan median 0.60 ms).
  - Android `onTouchEvent`→host injection clock-synced: single-pan median ~2.2 ms (N=20, range -3.8–4.3 ms), tap median ~4.2 ms (N=13, 2.0–5.6 ms), two-pan median ~1.8 ms (N=8, 0.8–10.6 ms), pinch median ~1.6 ms (N=12, 1.3–3.9 ms). Treat cross-clock numbers as approximate; same-clock host queue is sub-millisecond. `TCP_NODELAY` removes the previous Nagle/delayed-ACK stall risk.
- **Streaming/regressions**: final packaged host Display mode 1920x1200@120 NVENC HEVC: `sentFps 120.0`, `devFps 119.9–120.1`, **0 drops**, inflight 5–6, E2E ~40.9–49.3 ms across stats samples; no errors/exceptions in host log; Android logcat no `NetworkOnMainThreadException`/crash after removing the temporary direct-write experiment; temporary probe/harness/scripts/Brave profile/tablet screenshots removed.
- **Final state**: packaged `dist\Limitless.exe` (PID 24016) running, tablet 0.4.9/versionCode 21, Display streaming ~120 fps / 0 drops; OpenCode foreground/topmost (`1911,-9–3849,1137`), ChatGPT restored on laptop (`0,0–1920,1020`); cursor `3200,900`, clip `0,0–3840,1200`; registry `audioFxEnabled=1`, `audioFxProfile=8`, `audioFxValues=30,10,25,45,90`, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioMuteBackup`/`immersiveBackup`/`islandTheme` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored.

### Session 68 transient video flip fix verification (2026-12-17)
- **Root cause reproduced**: fresh app launches logged `LimitlessGl: video transform: 1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0` (identity) on the first latched SurfaceTexture buffer, then 1-3 ms later the real Y-flip/crop matrix `1.0,0.0,0.0,0.0,0.0,-0.98519737,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.98601973,0.0,1.0`. Session 65 refreshed `getTransformMatrix()` per buffer but committed/drew the transient identity, flipping the desktop upside down for the first frame(s) of launch/reconnect.
- **Fix**: `VideoGlView.isUsableTransform` rejects all-identity/non-finite/degenerate matrices; `onDrawFrame` stages into `fetchedMatrix`, logs `deferred unready transform` once and skips committing/drawing until a usable transform arrives (or keeps the last valid matrix if a frame was already displayed); 750 ms fallback only if no usable transform ever arrives. No wire protocol changes.
- **Verification**: 3/3 consecutive `am force-stop dev.limitless.app` + host auto-relaunch cycles on the final 0.4.10 APK logged `deferred unready transform: 1.0,...,1.0` followed 1-3 ms later by the correct `-0.98519737/0.98601973` flip matrix, with zero committed identity transforms; final 2560x1600 tablet screencap and relaunch screen recording show upright desktop/OpenCode; no flipped frame.
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; `dist\Limitless.exe` **15,242,240 bytes (14.54 MB)** SHA-256 `105671991DD27C60730EBD227196C6A3ABB8E91EA72F79FD7BF1134CD8146A62`; APK **3,432,446 bytes** (versionCode 22 / 0.4.10) SHA-256 `9e983185a8457bc68b6fdb26ed948c8c73ab19c95dd678605130d843850c75ad`; runtime extracted 12 files; device `base.apk`, runtime `limitless.apk`, and built APK hashes all match; `dumpsys` versionCode=22 / versionName=0.4.10; packaged host PID 19732 running.
- **Streaming**: final packaged host Display 1920x1200@120 NVENC HEVC `sentFps 119.8-120.0`, `devFps 119.9-120.0`, **0 drops**, inflight 6, E2E ~49.7-50.0 ms at sampled stats; no errors/exceptions.
- **Final state**: packaged `dist\Limitless.exe` (PID 19732) running, tablet 0.4.10/versionCode 22, OpenCode foreground, upright video, temp relaunch video/screenshots removed, cursor `3200,900`, clip `0,0-3840,1200`.

### Session 69 double-cursor window-drag fix verification (2026-12-17)
- **Root cause reproduced**: with a temporary host build sending `CursorState.visible=false`, a static WinForms test window on the tablet showed no cursor when the left button was up over its title bar, but **one cursor embedded in the captured VDD video** while the left button was held on the title bar / during the move loop (`GetGUIThreadInfo`: `hwndCapture` on button down, then `GUI_INMOVESIZE` + `hwndMoveSize` once dragging); client-area `SetCapture` hold showed no cursor in capture, so this is specific to the native window move/size loop. With the normal GL overlay enabled, the drag therefore showed the captured video cursor plus the overlay cursor.
- **Before fix (screen recording, ~108 fps, temporary test window dragged from laptop 300,250 to tablet via relative mouse moves)**: cropped frames from frame 172 onward showed **2 cursors** on the tablet title bar (left dimmer captured-video cursor + right bright GL overlay cursor, e.g., frame 180).
- **After fix (`foregroundWindowUsesCapturedCursor` + 70 ms drain grace)**: host logged `cursor: window move/size loop on tablet -> overlay suppressed (video cursor only)` then `cursor: window move/size loop ended -> overlay restored`; 108 fps recording of the full drag (frames 140-280) shows **1 cursor** throughout; 2560x1600 hold screenshot shows 1 captured cursor during drag; post-release screenshot shows 1 crisp GL cursor after restore. Temporary test window/scripts/recordings removed.
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; `dist\Limitless.exe` **15,243,264 bytes (14.54 MB)** SHA-256 `CAE4A6912A4D27B008C3AFA95F8122D88B0D8AB5F14A68146D5E78D218B4DE48`; APK **3,432,446 bytes** (versionCode 23 / 0.4.11) SHA-256 `cc43b43b558df5fa5cc0933ba530c45f41c0cf183938d2eaeb11829e416b7459`; runtime extracted 12 files; device `base.apk`, runtime `limitless.apk`, and built APK hashes match; `dumpsys` versionCode=23 / versionName=0.4.11; packaged host PID 17988 running.
- **Streaming**: final packaged host Display 1920x1200@120 NVENC HEVC `sentFps 119.7-119.9`, `devFps 119.9-120.1`, **0 drops**, inflight 5, E2E ~35.8-42.4 ms at sampled stats; no errors/exceptions.
- **Final state**: packaged `dist\Limitless.exe` (PID 17988) running, tablet 0.4.11/versionCode 23, Display streaming ~120 fps / 0 drops; temp test artifacts removed; cursor `3200,900`, clip `0,0-3840,1200`; registry unchanged; OpenCode foreground.

### Fix pipeline step 7: tablet taps beside the real Genshin Impact (2026-12-26)
- Final build, `adb` taps: 7 of 7 kept focus and stayed open (Explorer start/hide/restore, Brave restore, Spotify restore, tap inside Spotify, desktop).
- Restoring a window that is still active in its own thread: focus lost with every method tried except hiding it first (2 of 2 kept).
