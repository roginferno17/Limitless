# BENCHMARKS.md

All numbers are measured on the target hardware unless marked **[R]** (reported capability) or **[A]** (assumption).
Methods: continuously changing NVENC test pattern (24-bit frame counter blocks + moving bright bar + moving dark
band + per-frame noise patch) streamed over the Limitless v1 protocol via `adb forward`; device-side counters from
`VStats` (decoded/presented = frames handed to SurfaceFlinger via `releaseOutputBuffer(true)`); internal latency =
device clock + PING/PONG offset − host `captureUs` (EMA), measured at decode-complete. External glass-to-glass
(240 fps camera) not yet measured. No fabricated numbers.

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
7. **Open issue (next):** no host-side in-flight credit limiter yet. When the decoder is at/below source fps, frames
   accumulate in socket/adb buffers and latency grows unbounded while drops stay 0. Fix: device reports
   `renderedSeq`; host limits in-flight frames (~3) and skips *capture before encoding* when the device is behind.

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

Not yet measured: QSV encode path, PresentMon gaming FPS impact, cold/warm startup timings (Phase 4 targets).

## 4. Phase 3 — extended display (to fill; VDD install pending)
## 5. Phase 4 — startup timings (to fill)
## 6. Phase 10 — game FPS impact matrix (to fill)
