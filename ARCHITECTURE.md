# ARCHITECTURE.md — Limitless

## 1. High-level

```
┌────────────────────────── Windows (C++20, single process, tray-resident) ───────────────────────────┐
│  app/tray ─ ui (Direct2D) ─ settings/profiles                                                       │
│  adb (device guard → dd5697a0) ── adb forward tcp:44001-44003 ──┐                                   │
│  display (VDD config, topology, mode switch, Adaptive Power Sync)│                                   │
│  capture (DXGI Desktop Duplication / WGC) → D3D11 texture        │                                   │
│  encode (IVideoEncoder: NVENC | QSV) ── frame headers + Annex-B  │                                   │
│  transport (framing, bounded queues, credits, clock sync) ───────┤                                   │
│  input (touch/pen injection, display lock, Island intercept, pointer bridge)                         │
│  telemetry (stream stats, foreground app, audio mixer, display lock; trimmed Session 63)                               │
│  control (Control Deck RPC executor + macro engine)                                                 │
└──────────────────────────────────────────────────────────────────┼──────────────────────────────────┘
                                                                   │ USB 2.0 HS 480 Mbps (adb tunnel ~263 Mbps)
┌────────────────────────── Android (Kotlin, custom Views, Canvas, no AndroidX) ────────────────────────┐
│ MainActivity (fullscreen, immersive, keep-screen-on, 120 Hz)                                         │
│  ├ VideoGlView (MediaCodec → SurfaceTexture → GLSurfaceView continuous 120Hz + lockstep release)     │
│  ├ Native UI layer: Control Deck (custom Canvas + Choreographer; Performance removed)                       │
│  ├ Island overlay (compact liquid-glass control center, invisible unless hovered)               │
│  └ Cursor overlay (host-driven, native 120 Hz)                                                       │
│  net: video server 44001, control 44002 (duplex), telemetry 44003 (duplex) — loopback only           │
└──────────────────────────────────────────────────────────────────────────────────────────────────────┘
```

## 2. Modes

| Mode | Video | Native UI | Notes |
|---|---|---|---|
| Display (mode 0) | live HEVC stream | none | default; cursor overlay + Island |
| Control Deck (mode 2) | **suspended** (0 encode/decode) | Control Deck canvas | full native deck |

The old Performance tab (mode 1) was removed completely in Session 44 (it showed misleading stream FPS
as "PC FPS" and is gone from protocol, host console, Island, Android UI and telemetry labels). Hybrid
(mode 3) was removed in Session 39. Both sides accept only Display (0) and Control Deck (2); any other
mode value coerces to 0. On the tablet, the **only** mode switch is the Limitless Island's two-tab
DISPLAY / DECK glass switch - the Control Deck renders no mode header or tabs, and its bottom rail
circle is now TASKS (Task Manager). The host console exposes DISPLAY / DECK buttons.

Mode switch: single Android Activity; video GLSurfaceView visibility toggled; host pauses capture/encode and
requests fresh IDR on resume. VDD monitor stays alive -> arrangement preserved. Cursor is parked on primary +
clipped while suspended so it can't get stranded.

## 3. Transport channels (all loopback, via `adb forward tcp:PORT tcp:PORT`)

| Port | Channel | Direction | Content |
|---|---|---|---|
| 44001 | video | host → device | `VFrame` packets: seq, capture/encode timestamps, flags, HEVC/H.264 Annex-B payload |
| 44002 | control | duplex | handshake/token, touch/pen/cursor input events, mode switch, island state/bounds, deck RPC + result, stats |
| 44003 | telemetry | duplex | host stream/audio/foreground/lock snapshots → tablet (1 Hz; lean schema Session 63) |

Details in `protocol/protocol.md`. Video is the only high-bandwidth channel and never blocks control/telemetry
(separate TCP connections → no head-of-line blocking between channels).

## 4. Video pipeline (host)

The default route on this laptop requires the signed VDD output to belong to Iris Xe. DXGI rejects other outputs for this route. D3D11 converts the desktop texture to NV12 on Iris Xe and copies it into Media Foundation's reusable GPU sample pool for Intel hardware encoding. AC uses the selected 16:10 resolution and refresh policy, with HEVC preferred and a logged Intel H.264 alternative at the same refresh. Battery automatically selects 1920×1200 H.264 at 60 fps and 10 Mbps using lightweight CPU NV12 staging with static-frame reuse. If GPU samples fail negotiation, the host reports CPU staging and continues to require a hardware encoder. The legacy NVIDIA path remains available with `--nvenc` and a VDD output on the discrete adapter.

1. **Capture** `IDXGIOutputDuplication` on the VDD monitor output → BGRA D3D11 texture (same adapter as VDD render adapter).
   The stream worker pumps Duplication during its pacing idle window into a 2-slot BGRA ring (both slots hold the
   newest 2 queued frames; 2-frame prefill); each 8.33ms send slot converts one queued frame to NV12 via a pre-created VideoProcessor input
   view and flushes once before NVENC. This absorbs DWM/VDD delivery jitter (mixed 144Hz primary / 120Hz VDD) so every
   encoded frame is fresh. Stream worker runs `THREAD_PRIORITY_HIGHEST`; the high-res waitable-timer pacing loop keeps an
   exact nanosecond slot grid (`frameDurNs`), recovers lateness gradually (<=0.2 ms/frame bounded slew, >8 ms stalls
   rebase) instead of catch-up bursts, and uses a non-blocking in-flight cap (12; startup prime cap 6) with adaptive
   bitrate pressure threshold >=24 skips/3s (steady state holds 0 skips/s).
2. **Convert** BGRA→NV12 on GPU (compute/pixel shader, same adapter).
3. **Encode** NVENC (D3D11 registered NV12 texture, zero copy) or QSV (oneVPL D3D11 allocator on iGPU).
   HEVC Main, ULTRA_LOW_LATENCY tuning, P1–P3, CBR, no B-frames, lookahead off, VBV = 1 frame,
   repeatSPSPPS, intra-refresh (no periodic IDR except start/recovery), AUD off.
4. **Packetize**: `[VFrameHeader | Annex-B AU]`; config (VPS/SPS/PPS) packet before start and before every IDR.
5. **Pace/backpressure**: bounded frame ring; device sends `VStats` periodically (~16 ms / 62 Hz streaming; 200 ms in native modes since Session 49) with consumed seq / renderedSeq
   / decode-present queue; before the first rendered frame the host primes at most 6 frames, then caps outstanding at 12
   and skips *new capture* non-blockingly when full (never compressed refs). Decoder overflow ⇒ `REQUEST_IDR`.
6. **Low VRAM footprint**: the capture jitter ring has exactly 2 BGRA slots (the pacing loop only ever queues 2;
   ~18.4 MB at 1920x1200 instead of 36.9 MB for 4), the NVENC bitstream buffer is capped at 2 MiB instead of
   `frameSize*2` (~6.9 MB), and the CPU NV12 buffer is only allocated on the explicit CPU fallback path. The stream
   worker owns the D3D11 duplication device/ring/NVENC session and releases all of them on STOP, mode switch to native
   tablet modes, or disconnect: measured Limitless dedicated GPU memory is ~88.7 MB while streaming (of 8 GB RTX 4060
   VRAM) and 0 MB when not streaming.
7. **Orientation / portrait capture**: stream dimensions are dynamic — `1920x1200` landscape or `1200x1920` portrait.
   The tablet reports orientation (`Orientation` control message 109); the host rotates the VDD with
   `ChangeDisplaySettingsEx` (`DM_DISPLAYORIENTATION` + swapped width/height, position and refresh preserved),
   updates stream/geometry dimensions and reconnects the video socket with the new size if streaming. DXGI Desktop
   Duplication on a rotated output still returns the raw unrotated physical surface (`1920x1200`, `DXGI_MODE_ROTATION_ROTATE90`
   while the desktop is `1200x1920`): the GPU zero-copy path rotates into portrait NV12 via
   `ID3D11VideoContext1::VideoProcessorSetStreamRotation`, while the explicit CPU fallback rotates pixels with
   `rotateBgraCpu` before `convertBgraToNv12`. The capture ring/staging textures use the raw duplicated surface size;
   NVENC and the `VFrame` header use the logical portrait/landscape stream size. `vddSetRefresh` preserves orientation
   when Adaptive Power Sync switches 120 <-> 60 Hz.

## 5. Android decode

- `MediaCodec.createByCodecName("OMX.qcom.video.decoder.hevc")` (fallback AVCC / by type), async callback mode, Surface input.
- Keys: `KEY_LOW_LATENCY=1`, `KEY_OPERATING_RATE=Integer.MAX_VALUE`, `KEY_PRIORITY=0`.
- **Output path: MediaCodec → SurfaceTexture (external OES) → `VideoGlView` (GLSurfaceView, one textured quad,
  `RENDERMODE_CONTINUOUSLY` + lockstep one-frame-per-vsync release).**
  `VideoDecoder` keeps decoded output buffers in a FIFO queue (`MAX_IN_FLIGHT=6`, `QUEUE_CAP=3`) and the renderer calls
  `AppState.releaseNextDecoded` once per draw, so exactly one decoded frame is released to the SurfaceTexture per panel
  vsync while the GL thread swaps a buffer every vsync. This produced a verified SurfaceFlinger `--latency` cadence of
  mean 8.33 ms / 120.0 fps, max <9 ms, 0 intervals >12 ms over 500 samples. A direct MediaCodec NV12 SurfaceView overlay
  latched only 60-90 fps; TextureView was tested and rejected (92 fps); async SurfaceTexture without lockstep dropped
  ~18% of frames; single-buffer SurfaceTexture is rejected by the OMX decoder. GL rendering is paused while the activity
  is not resumed or in the native Control Deck mode.
- **Orientation**: manifest uses `screenOrientation="user"` (follows system auto-rotate/rotation lock) with
  `configChanges` handling; `onConfigurationChanged` reports current display pixels/rotation (`Orientation` 109) and
  keeps immersive mode. Host `DisplayInfo` updates `AppState.streamWidth/Height` and `VideoGlView` resizes the
  SurfaceTexture buffer; the video stream reconnects at `1200x1920` portrait or `1920x1200` landscape with matching
  touch/cursor normalization.
- Display refresh is selected only with `window.attributes.preferredDisplayModeId` (mode 1 = 120 Hz, mode 2 = 60 Hz);
  `Surface.setFrameRate()` hints are intentionally not used (HyperOS treats them as producer caps on this device).
  `FLAG_KEEP_SCREEN_ON` is set.
- Stats: decoded, rendered, dropped, queued, latency (host clock synced via control channel); `fpsPresented`/`fpsDecoded`
  are rolling 1 s averages (four 250 ms buckets); `lastPresentedUs` drives the foreground/background stream pause logic.

## 6. Display integration (Windows)

- Driver: **VirtualDrivers/Virtual-Display-Driver** (signed, MIT). Config: `C:\VirtualDisplayDriver\vdd_settings.xml`.
- Modes configured: 1920x1200@120/60 (default 120), 2560x1600@120/60, 1600x1000@120/60, 1920x1080@60 (USB2 Auto Lite; installed VDD config updated + device restarted in Session 48, device re-enumerated as DISPLAY10).
- Monitor identified via `QueryDisplayConfig` device path; layout profile (position relative to primary, scaling 100%)
  stored in `%APPDATA%\Limitless\profiles.json` and applied with `SetDisplayConfig`.
- Mode switching (Adaptive Power Sync / settings): `ChangeDisplaySettingsEx` on the VDD monitor only
  (preserves the current resolution, changes Hz) — atomic, keeps arrangement.
- **Resolution selector (Session 40)**: host console `RESOLUTION` row switches the VDD/stream between
  `1920x1200` (balanced/default), `2560x1600 MAX` (native panel), and `1600x1000` (gaming). All are 16:10
  and support the existing 120/60 Hz policy. Choice persists in
  `HKCU\Software\Limitless\resolutionMode` (DWORD 0/1/2 respectively). `vddApplyDisplayMode(baseW, baseH, hz, portrait, changed)`
  finds the matching VDD DEVMODE, builds the landscape/portrait target (DMDO_90 with swapped dims) and applies
  `ChangeDisplaySettingsEx(CDS_UPDATEREGISTRY)` preserving position/refresh; `vddModeMatches()` avoids redundant
  switches; `syncGeometryFromVdd()` reads the actual current VDD DEVMODE dims instead of hardcoding 1920x1200.
  `applyDisplayTransition()` (startup, host UI resolution click, tablet orientation) stops the video worker,
  switches VDD mode, updates geometry/DisplayInfo, repaints the secondary taskbar (`RedrawWindow` after a mode
  change avoids stale Windows taskbar tiles), waits 150 ms and restarts the stream if it was running. Both
  orientations work (landscape 2560x1600 or portrait 1600x2560). The credit limiter is event-driven by the
  host's `g_creditWake` (signaled by the control reader on every VStats) with a 4.5 ms grace wait, base cap 5
  (`kPrimeCap=6` before the first rendered frame; `LIMITLESS_CREDIT` overrides base and disables stretch), adaptive
  stretch up to 8 to absorb real jitter without skipping a 120 Hz slot, and decay after 6 s calm one step per 0.4 s
  (Session 65) so latency returns near ~34-41 ms after transient stretches; explicit 60 FPS Power Sync yields exact
  60.0 fps / ~35 ms E2E. Session 65 also dequeues the newest GPU capture-ring frame (skipping stale queued frames).
- Adaptive Power Sync: `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` + `WM_POWERBROADCAST`;
  AC lost → 60 Hz VDD mode + 60 fps encode + tablet DisplayInfo(60) → panel mode 60; AC restored → 120. Events, no polling.
- **USB2 Auto Lite mode (Session 48, updated 2026-12-18)**: host Settings `USB2 AUTO LITE MODE` toggle (`HKCU\Software\Limitless\autoLiteMode`,
  default ON). When on battery (on the default Intel route, or battery/non-dGPU on `--nvenc`) the host switches
  the extension to a lightweight 16:10 simple profile: VDD `1920x1200@60` (portrait `1200x1920`), stream 60 FPS only, 10 Mbps CBR
  H.264 via Intel Quick Sync Video H.264 Encoder MFT (CPU AVX2 BGRA->NV12 + CPU capture staging with static-frame reuse, 4 ms wait slice without spin-wait, 60 Hz cursor polling), and tablet `DisplayInfo(60)` -> H.264 hardware decoder `OMX.qcom.video.decoder.avc`. Designed for the
  USB 2.0 HS link (~10 Mbps vs ~263 Mbps tunnel). `probeCaptureGpuState()` enumerates DXGI adapters/outputs (VDD preferred,
  else primary/secondary) at startup, display/power events and every ~3 s; `g_dgpuActive` is true only when that output's
  adapter is NVIDIA/AMD (or Intel Arc). `applyPowerSync()` computes effective target FPS/resolution; entering/leaving Lite
  calls `applyDisplayTransition()` which stops the worker, switches VDD mode, syncs geometry/DisplayInfo and restarts the
  correct worker (`streamWorkerThread` NVENC HEVC or `streamWorkerThreadLite` H.264). Leaving Lite (AC + dGPU with setting
  ON) restores the saved `resolutionMode` and Power Sync FPS/NVENC pipeline. Lite encodes H.264 (`VFrame` codec=2) with
  SPS/PPS CONFIG packets before first/key frames. Hardware label `INTEL QSV H264`; if QSV MFT creation/init fails, Microsoft
  H.264 Encoder MFT software fallback is used and explicitly surfaced in log/status/UI (`SOFTWARE H264 FALLBACK`)
  - never silent (recorded in BENCHMARKS.md). The active encoder label (`INTEL QSV H264 (LITE 1200p60)` /
  `SOFTWARE H264 FALLBACK (LITE 1200p60)` / `NVENC HEVC`) is surfaced in host logs/status/UI rather than telemetry
  (Session 63 trimmed telemetry to fields consumed by the native UI); host
  UI RESOLUTION/BITRATE/POWER SYNC rows show the active Lite override; Settings shows live state + toggle. Test env
  overrides `LIMITLESS_FORCE_LITE=1|2|3` and `LIMITLESS_LITE_SOFTWARE=1` simulate conditions/fallback only (logged
  `[TEST OVERRIDE]`). Android 0.4.11 (versionCode 23; letterboxing added in 0.3.4/6; iPhone-style capsule sliders added in 0.3.6/8; Island smooth spring/cached transitions added in 0.3.7/9; atomic multi-pointer TouchFrame + host touch gestures added in 0.3.9/11; Session 56 removed Deck teleport chrome/hotkey telemetry; Session 57 reverted all custom window placement/Win+D/animation/teleport behavior to vanilla Windows and reduced Island to five quick tiles on 0.4.1/13; Session 58 removed the Deck media player overlay/SMTC telemetry/media RPCs on 0.4.2/14; Session 59 added FxSound-style Tablet Sound FX profiles/DSP, AudioFxState type 20, audio_fx RPC and the Deck SOUND FX card on 0.4.3/15; Session 60 removed the experimental Island themes/Violet Glass renderer and its IslandConfig theme byte/registry setting on 0.4.4/16; Session 61 removed the busy clock cursor shape so wait/app-starting cursors stay arrow on 0.4.5/17; Session 62 moved the Display-mode cursor into the 120 Hz GL video frame (shared CursorGlyph artwork; native CursorView only in Deck/expanded Island), redrew the existing texture on no-new-frame vsyncs instead of swapping an unrendered buffer, and removed the laptop benchmark console board on 0.4.6/18; Session 63 removed the unused host telemetry pipeline and device TabletTelemetry, added tablet-taskbar activation handoff, queued touch click injection and Island hook cleanup, and trimmed hot-path allocations on 0.4.7/19; Session 64 repaired protocol doc encoding/integrity; Session 65 added event-driven per-frame VStats credit feedback/adaptive credit window, newest-frame capture dequeue, same-vsync decoder latch + per-buffer SurfaceTexture transform refresh, 250 Hz cursor + direct control-thread GL cursor updates with atomic snapshot and single-union native cursor invalidation, Island lightweight transition shell, Deck/Theme/Icons cached geometry/shaders/paths/cached text, process-loopback BT audio capture, and focused-tablet-window z-order promotion above pinned topmost windows on 0.4.8/20; Session 67 replaced the primary touch gesture path with native Windows synthetic touch (CreateSyntheticPointerDevice/InjectSyntheticPointerInput: native scroll/pinch/tap, two-finger pan via primary contact, late second finger pinch, long-press/two-finger tap right click, custom 3/4-finger gestures preserved, legacy wheel engine as logged fallback), added Android `TCP_NODELAY`, unbuffered touch dispatch and single-buffer TouchFrame packet builds, on 0.4.9/21; Session 68 rejects the transient identity SurfaceTexture transform before first draw and keeps the last valid Y-flip/crop matrix on decoder start/reconnect so the desktop never flips upside down on 0.4.10/22; Session 69 suppresses the GL cursor overlay while Windows composites the pointer into the VDD capture during a native window move/size loop, removing the double cursor while dragging windows between displays, on 0.4.11/23) aspect-fits the video with `glViewport`/letterboxing in `VideoGlView`
  and maps touch/cursor/host-touch through the same viewport in `MainActivity` (16:10 streams still fill the panel).
- **Resource optimizations (Session 49)**: host polling/UI/telemetry hot paths were retuned without changing
  behavior: cursor thread waitable-timer units fixed (`-80000` = 8 ms / 125 Hz instead of accidental 0.4 ms) and `GetCursorInfo` only when connected; telemetry caches friendly exe names (icons already cached); host console repaints 1 Hz only while visible;
  GPU/Auto-Lite probe every 5 s only while Auto Lite is enabled (plus immediate probe on toggle); stream pacing
  uses 1 ms capture-pump slices and a 0.15 ms final spin margin. Android: VStats loop writes a reused 52-byte
  packet at ~16 ms (62 Hz) during streaming and 200 ms in Deck/native mode (was 5 ms/200 Hz + per-tick allocations);
  `VideoGlView` requests RGB888 without depth/stencil, sets static GL state once, caches the SurfaceTexture
  transform, clears/sets viewport only when letterboxing or geometry changes, and only calls updateTexImage when a new frame was released
  at the previous vsync (still releasing one decoded buffer per vsync; redraws the previous texture instead of swapping
  an unrendered buffer if the decoder queue is momentarily empty); `VideoDecoder` reuses its pump runnable; `VideoServer`
  reuses its header ByteBuffer; `DashboardView` ticks at 1 Hz (matching 1 Hz telemetry/battery), stops when
  GONE/detached and caches Art background gradient shaders; MainActivity coalesces host cursor packets into one
  pending UI update (freshest sample wins). Sync/Desktop Host threads are named via `SetThreadDescription` for
  Task Manager/ETW diagnostics. **Session 52 (Island transitions)**: `IslandView` replaced per-frame full
  content/layer redraws with a signature-keyed content bitmap cache (warmed while hover-armed, reused across
  collapse/hidden while unchanged), live header and hover/pressed overlays, uniform scale+fade content morph
  inside the rounded clip (no sliced cards/text), spring-driven shell/mixer states, and panel-only partial
  invalidation; measured open/close cycle jank dropped from ~30% to ~0.4% with zero slow bitmap uploads on
  steady cycles (BENCHMARKS Session 52). **Session 62**: Display-mode cursor is rendered as a supersampled GL texture in `VideoGlView` with shared `CursorGlyph` artwork, lockstep with the video frame; the separate HWUI `CursorView` stays idle in Display mode and is only used in Deck / expanded Island, eliminating cursor-layer redraw jank/trails; the host console benchmark board/FPS graph was removed and the console compacted to 940x700 (BENCHMARKS Session 62). **Session 63 hot-path trims**: `MainActivity` caches the stream->view aspect-fit viewport (invalidated only on root size/mode/stream dimension change) instead of allocating `Pair`/`FloatArray` per cursor or touch event, reuses a posted cursor Runnable for coalesced host packets, packs forwarded touch contacts into `Long`s with reusable `frameIds/frameXs/frameYs` arrays and a counted `sendTouchFrame`, and `IslandView.onHostCursor` performs primitive zone/panel bounds checks (no `RectF` allocations at 120 Hz) and shares one `Geo` per frame; `DashboardView` battery/temperature/current now arrive via the Activity battery receiver rather than device telemetry. Removed dead code: host `keyTap`/`toggleImmersive`, NVML/CPU/RAM/battery/ICMP telemetry fields and `iphlpapi` link, Android legacy `sendTouch`, `Proto.VERSION_NAME`, `T_TABLET_TELEMETRY`, `Theme.BURGUNDY_BRIGHT`/`vr`, `IslandView.wasExpanded`, and unused imports.
  **Session 65 hot-path/UI trims**: `ControlChannel` uses event-driven VStats wakes from `State.onFrameRendered`
  after every `VideoDecoder.releaseNextFrame()` (URGENT_DISPLAY stats thread, condition wait with 24 ms fallback while
  streaming, 200 ms in Deck, direct reused 52-byte packet write, allocation-free control read loop); `VideoDecoder`
  uses primitive 64-entry queues/rings instead of boxed maps/deques; `VideoGlView` latches release+`updateTexImage()`
  in the same vsync and refreshes the SurfaceTexture transform after every latched buffer; Session 68 adds
  `isUsableTransform` validation so a transient all-identity first transform (seen after decoder start/reconnect)
  is deferred instead of committed, keeping the last valid Y-flip/crop matrix and never drawing an upside-down frame;
  `MainActivity` pushes host cursor positions directly to GL from the control thread using cached `VpTransform` and skips UI cursor posts while far from the Island top zone;
  `VideoGlView`/`MainActivity` sample/write cursor state as one lock-protected snapshot; `CursorView` skips no-op
  updates and invalidates one union rect for old+new cursor bounds; `DashboardView` caches the background bitmap, all
  `DeckGeo` rect/hit/gradient/panel/slider/switch/FX shaders per view size, formatted telemetry/fitted text, and
  avoids per-frame `RectF`/`Path`/`LinearGradient`/`String.format`/list allocations and clip paths; `Art.panel`/
  `gradientPanel`/`slider`/`switch` accept cached shader overrides; `Icons`/`Art.mark`/photo glyph/chevrons use
  prebuilt normalized paths; `Art.text` skips `measureText` when unused (`textW` for footer); `Art.textC` avoids
  `FontMetrics`; `Art.fit` has a 32-entry memo; `IslandView` draws a 4-draw/3-shader lightweight shell only while
  animating and full liquid glass when settled. Measured on final package: Island 6 hover cycles 0/730 janky (p99
  10 ms), Deck FX drag 4/205 janky (1.95%, p99 22 ms), cursor motion 0 gfxinfo frames (BENCHMARKS Session 65).
  **Session 60**: the experimental Violet Glass theme and its off-thread renderer were removed;
  the Island uses its Session 52 synchronous Obsidian/Burgundy content cache with single UI-thread paints.
  Measured impact and methodology are in `BENCHMARKS.md` Session 49.
- **Tablet orientation sync**: `Orientation` message 109 drives `applyTabletOrientation()` -> `applyDisplayTransition()`
  on the host UI thread: stops the video worker, switches the VDD between landscape and portrait at the selected
  resolution (balanced `1920x1200 <-> 1200x1920`, max `2560x1600 <-> 1600x2560` at `1920,0`) via `ChangeDisplaySettingsEx`
  (no VDD config edit or driver restart needed), updates geometry/DisplayInfo and reconnects the stream with the
  matching dimensions. In native modes the VDD rotates without starting a stream and the next Secondary mode launch
  captures the new orientation. Switching 120 <-> 60 Hz keeps the current resolution and orientation.

## 7. Input, cursor, Island

Windows Settings offers one active Island invocation mode. Dynamic accepts cursor hover and tablet touch as before. Keybind registers the chosen Windows shortcut (default Ctrl+Alt+I) and ignores automatic opening. A shortcut-opened Island stays open until the same shortcut is pressed again or the host cursor enters and then leaves the activation zone and panel. Settings persist the mode and shortcut and send the mode with IslandConfig on apply and reconnect.

- Cursor: host polls `GetCursorPos` and `GetCursorInfo` every 4 ms (high-res waitable timer, 250 Hz) and sends `CursorState{x,y,visible,shape}`
  on change (position/visibility/shape) in VDD-local px while connected in **every mode**. In normal Display mode
  (Island collapsed) the control thread writes a lock-protected snapshot read by the GL thread and `VideoGlView` draws
  the cursor inside its EGL frame as a 2x supersampled GL texture using the shared `CursorGlyph` vector artwork, so it
  is presented lockstep with the 120 Hz video frame and no separate HWUI layer updates occur (measured `dumpsys gfxinfo`
  0 frames during continuous cursor motion); the native `CursorView` HWUI overlay is only used in Deck and while the
  Island is expanded so the pointer stays above that UI, with single-union dirty invalidation so old arrow pixels can
  never trail. `MainActivity.updateCursorLayers()` orders native clear before GL activation (and GL disable before
  native show) and syncs coalesced pending cursor state. `VideoGlView` also refreshes the SurfaceTexture transform
  matrix for every latched buffer and rejects/defers identity transforms (Session 68) so reconnects never flip the
  picture. While Windows composites the pointer into the VDD capture during a native window move/size loop (or a
  classic caption hold with mouse capture), the host suppresses the overlay via documented `GetGUIThreadInfo` /
  `GetTitleBarInfo` polling for the loop plus a 70 ms drain grace (Session 69), so only the captured cursor (moving in
  lockstep with the dragged window) is visible; the GL overlay is restored when the drag ends. `cursorSenderThread`
  additionally implements the Session 63 tablet-taskbar
  activation handoff and Session 65 focused-tablet-window z-order promotion: when the foreground app's top-level
  window is centered on the Tablet monitor and a visible normal app window with `WS_EX_TOPMOST` overlaps both the
  window and Tablet monitor, it promotes the focused window with documented `SetWindowPos(HWND_TOPMOST,
  SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER)` and demotes it back to `HWND_NOTOPMOST` on focus loss,
  leaving Tablet/minimize, mode disconnect, or host exit (`demoteTabletPromotedZ()`), so pinned windows no longer
  cover a newly focused/dragged app on the Tablet (no hooks/UIA).
  The shape byte maps `GetCursorInfo.hCursor` against shared system cursor handles loaded with `LoadCursor` (arrow 0,
  I-beam/text 1, hand/finger 2, crosshair 3, resize 4-7, move 8, help 10, up-arrow 11, no 12; unknown custom,
  wait/busy and app-starting cursors fall back to arrow; shape 9 is reserved/unused). `CursorGlyph` renders all shapes as crisp hardware-antialiased vector paths at high-DPI (in the GL video frame in Display mode, or in `CursorView` in Deck / expanded Island)
  (thin ~2 px dark outline, white fill, no blurry shadow; I-beam over typable fields, hand pointer over links/buttons),
  sized ~42 px tall at 2560x1600. The pointer is visible only while the host cursor is inside the VDD monitor bounds, no touch is active, and Windows reports the system cursor as actually shown (`CURSOR_SHOWING` with non-null `hCursor`). When a foreground app/game hides the system cursor (`ShowCursor(FALSE)`, `SetCursor(NULL)`, GLFW cursor-disabled/raw-mouse FPS controls, fullscreen video, etc.) the tablet overlay is suppressed so no artificial arrow floats over game crosshairs; transition logging records hidden/visible. The native overlay is cursor-only; the old bottom-left stream HUD pill (FPS/latency/drops) was removed in Session 37. Island hover/click/wheel handling works in **every mode** (Secondary Display, Performance,
  Control Deck), so moving the host cursor to the top-center activation zone opens the Island over native
  dashboards too. Clicks on the rest of the native-mode UI still require touch (full pointer bridge remains future work).
- Touch/multi-touch gesture engine (Session 67 native Windows touch): Android `MainActivity.onTouchEvent` tracks
  every forwarded pointer (`LinkedHashMap` pointerId -> stream-space x/y through the aspect-fit viewport), requests
  `root.requestUnbufferedDispatch(event)` on ACTION_DOWN so samples arrive immediately instead of vsync-batched, and
  sends one atomic **TouchFrame** (`T_TOUCH_FRAME` type 120; header event/changedPointerId/count + 12-byte entries) per
  `MotionEvent`; legacy single-pointer `Touch` type 4 is still accepted. `ControlChannel` sets `TCP_NODELAY` on the
  accepted control socket and builds each TouchFrame wire packet in one buffer for the URGENT_DISPLAY writer thread
  (the host already sets `TCP_NODELAY` on its control client), so latency-sensitive touch/VStats packets avoid
  Nagle + delayed-ACK stalls. The host dedicated `Touch` thread (HIGHEST priority, lock-protected frame queue, wake
  event) maps every contact to confirmed Tablet/VDD monitor pixels and **fails closed** off that display (never
  injected onto the Laptop/another display).
  - Shared synthetic touch device: `CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE)` (documented
    Win32, no hooks/game injection); native contacts are injected with `InjectSyntheticPointerInput` using stable
    per-contact pointer IDs, real DOWN/UPDATE/UP flags, primary flag on the gesture's primary contact, pressure/contact
    rect, and released on UP/CANCEL/lock target/mode/stream/Island/teardown changes.
  - 1 finger: `SinglePending` injects a native DOWN+UPDATE once motion reaches 3-DIP pan slop and forwards native
    UPDATEs (Windows/Chromium native pan and kinetic scrolling; no mouse left-drag so text is not selected); release
    without pan commits a native DOWN+UP tap (tablet taskbar taps arm `armTabletTaskbarFromTouch` before the tap so the
    activation handoff still sees the previous foreground app); 500 ms stationary hold queues a right click at the touch
    point (`SetCursorPos` + queued `SendInput` settle/hold).
  - 2 fingers: `TwoPending` waits for a 4% span change (native pinch: injects both contacts DOWN+UPDATE) or 3-DIP
    centroid pan (injects only the primary contact so two-finger parallel drag scrolls smoothly through native
    Windows/Chromium scrolling); if spreading starts later while panning, the second native contact is injected on
    demand and native pinch takes over (4% span change from the initial two-finger distance); two-finger tap (<=420 ms,
    within slop) queues a right click at the centroid; extra fingers are ignored once native contacts are committed.
  - 3/4 fingers: centroid swipe recognition with 32-DIP threshold: 3-finger swipe up `Win+Tab` Task View; down standard
    global `Win+D` Show Desktop; left/right `Alt+Tab` / `Alt+Shift+Tab`; 3-finger tap `Win+S` Search; 4-finger
    left/right `Win+Ctrl+Right/Left` virtual desktops; 4-finger tap `Win+N` notifications. No native touch is injected
    for these custom gestures, so they fire cleanly on release/lift.
  - Legacy fallback: if `CreateSyntheticPointerDevice` fails, it is logged once and `touchProcessLegacyFrameLocked`
    (Session 55 mouse/wheel engine: 4-DIP left-drag, fractional wheel/HWheel pan + 260 ms inertia, `Ctrl+wheel` pinch,
    12-DIP edge swipes) handles frames so touch is never silently dead. When native touch is available, the old
    wheel/Ctrl+wheel/edge-swipe shortcuts are retired because native touch owns pan/pinch/scroll and Android edge-back
    gestures are not overridden.
  - When Display Lock targets another display (e.g., Laptop): the host never moves, unclips, or clicks the host mouse
    cursor; it delivers contacts to the Tablet/VDD display through the same synthetic touch device (single contact,
    real virtual-screen pixels), preserving lock status. Windows touch-to-mouse promotion for legacy apps is
    compensated by the 4 ms lock watchdog, which restores the cursor to its last in-lock position and re-applies
    `ClipCursor`; UP/CANCEL and any lock/display/mode/stream/Island change release active contacts so nothing sticks.
- Display Lock: keeps the cursor on one full display (Laptop/primary, Tablet/VDD, or whichever monitor is under the
  cursor) via `ClipCursor(monitorRect)`, re-asserted every 4 ms by the cursor-sender watchdog (clamps `SetCursorPos`,
  restores the clip if Windows/another app releases or narrows it, and remembers the last in-lock cursor position so a
  synthetic-touch promotion or other programmatic jump is restored to where the cursor was rather than dragged to an
  edge). In-flight tablet touch injection is released whenever the lock target changes or releases. Display lock
  global hotkeys: Display Lock toggle/unlock (default `Ctrl+Alt+L`, `displayLockKey`) locks the display under the
  cursor when unlocked and unlocks when locked; Lock Laptop (default `Ctrl+[`, `lockLaptopKey`) toggles the
  Laptop/primary lock; Lock Tablet (default `Ctrl+]`, `lockTabletKey`) toggles the Tablet/VDD lock; Lock Display
  Under Cursor defaults to the `[ + ]` bracket chord (both bracket keys held, 4 ms `GetAsyncKeyState` polling in the
  cursor-sender thread, no keyboard hook, modifiers excluded) and can be changed to any registered combo (`lockCursorKey`,
  which disables the chord polling and uses `kDisplayLockChordHotkeyId`). All four shortcuts are editable in the host
  Settings screen (see "Host Settings / keybind editor" below). Lock state updates, cursor moves and the watchdog are
  serialized so target switches cannot be overwritten by the old rect. Host UI has a DISPLAY LOCK row
  (`LAPTOP`/`TABLET` buttons, disabled while locked; hint lists the current labels); tablet Deck / Island `LOCK` uses
  the `display_lock` RPC to lock to the tablet (refuses while already locked and reports the unlock hotkey). Telemetry
  carries `displayLock.{active,target}` so the Deck/Island reflect the real lock state. Lock persists across stream
  stop/mode change/disconnect/tablet app loss; released on the unlock hotkey, host exit, or if the locked display
  disappears (`WM_DISPLAYCHANGE`).
- **Host Settings / keybind editor (Session 45)**: the Direct2D host console has a `SETTINGS` pill beside the primary
  CTA; it opens a `HOST CONSOLE / SETTINGS` screen (`KEYBINDS`) listing all four global shortcuts (Display Lock Toggle, Lock Laptop Display,
  Lock Tablet Display, Lock Display Under Cursor; Session 56 removed Window Teleport). Clicking a row enters
  recording mode (`PRESS KEYS...`, accent row border); the next non-modifier key plus held Ctrl/Alt/Shift/Win is
  normalized (`formatHotkeySpec`) and validated (`parseHotkeySpec`; F1-F24 may be used alone, otherwise a modifier is
  required; bracket/punctuation keys supported; duplicates rejected). Esc or focus loss cancels. `RESET DEFAULTS`
  reloads defaults into the editor; `SAVE & APPLY` validates all four, unregisters current registrations, registers
  all new ones atomically (`applyKeybindSpecs`; rolls back previous hotkeys and shows an error if a shortcut is busy),
  updates runtime labels/ok flags (`g_kbLabel`, `g_kbOk`, `g_kbChordMode`) and persists normalized strings to
  `HKCU\Software\Limitless` (`displayLockKey`, `lockLaptopKey`, `lockTabletKey`, `lockCursorKey`);
  the legacy `teleportHotkey` value is ignored and left untouched (Session 56).
  Startup (`registerStartupKeybinds`) loads these values, falls back per binding to defaults if invalid/busy, and logs
  each registration. `BACK` returns to the console; display-lock hints/messages and footer keybind labels read
  the dynamic labels (telemetry `teleportKey` was removed in Session 56). No keyboard hook or new privilege is involved.
- **System tray & window lifecycle (Session 47)**: `Shell_NotifyIconW` adds a tray icon at startup (`tray: icon added`)
  and re-adds it when Explorer restarts (registered `TaskbarCreated` message). Closing the window (`WM_CLOSE`, X / Alt+F4)
  hides it to the tray (`window: closed to system tray`) without stopping the stream, control link, or global hotkeys;
  left-click / double-click the tray icon or launching a second instance restores the window (`showMainWindow`; the
  single-instance mutex path forwards to the existing hidden window). Right-click opens a Win32 popup menu
  (`TrackPopupMenu`, `TPM_RETURNCMD`): Open Limitless; Launch / Stop Stream (dynamic, disabled while launching);
  Display / Deck (radio-checked, disabled when disconnected); Settings... (restores the window and opens the KEYBINDS
  screen); Start on startup (checkable, toggles the per-user
  `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Limitless` value pointing at the current exe); Exit
  (sets `g_exiting`, removes the tray icon in `WM_DESTROY` and runs the normal teardown of stream/control sockets,
  keybinds and display lock). `WM_ENDSESSION` sets `g_exiting` so Windows shutdown exits cleanly. No new privilege or
  elevation is involved.
- **Vanilla window behavior (Session 57)**: all custom Windows window-management operations were removed.
  The host no longer intercepts `Win+D` (no watcher, hidden-window state or Show Desktop restoration), no longer
  routes new windows or taskbar clicks across displays (no placement thread, UIA click classification or overlay
  guards), and no longer animates/moves/teleports windows (`windowAnimThread`, `PreparedTeleport`, teleport chords,
  per-display current tracking, Island `TELEPORT`, `window_teleport`/`move_window` RPCs and Deck `move_window`
  are gone). Windows owns placement, minimize/restore, Show Desktop and DPI transitions natively; the touch
  gesture engine still sends standard `Win+D` on 3-finger swipe down. Display Lock, Immersive Mode, audio,
  camera, Auto Lite/Power Sync and touch gestures are unchanged.
- **Tablet taskbar activation handoff (Session 63)**: Windows natively focuses an app's existing window on
  whichever display owns it, so clicking a running app's tablet-taskbar icon while its window sits on the Laptop
  appeared to do nothing on the Tablet. Without any hook or UIA, `cursorSenderThread` recognizes left-button
  clicks whose down/up occurred on the Tablet's visible `Shell_SecondaryTrayWnd` rect (physical mouse or the
  queued synthetic touch click; display-locked-away touches arm the same path from the touch thread), captures the
  pre-click foreground handle/minimized state and input epoch, and watches foreground activation for up to 2.5 s.
  If the shell activates or launches a normal app window on another display (not the pre-click window, not a
  minimized-toggle fallback, not shell/Start/Search/taskbar/flyouts, not already on Tablet), a detached worker
  moves it to the Tablet: windowed windows keep their relative position/physical size via `SetWindowPos` (with a
  ~120 ms post-DPI refinement pass if the app rescaled itself on `WM_DPICHANGED`), maximized windows are restored,
  moved and maximized on the Tablet. Start/Search/shell overlays, empty taskbar clicks, already-on-Tablet apps and
  taskbar-toggle minimize clicks leave all windows untouched; logging is `taskbar open: ...`.
- **Immersive Mode (Session 50 full work-area fix)**: host `immersive {}` hides every `Shell_SecondaryTrayWnd` on the
  Tablet/VDD monitor AND expands that monitor's work area to the full monitor rect via
  `SystemParametersInfoW(SPI_SETWORKAREA, 0, &monitorRect, 0)` (no SENDCHANGE so Explorer does not re-assert the
  taskbar reservation), so the taskbar is gone completely and maximized apps / desktop extend to the bottom boundary.
  Existing maximized windows on the tablet monitor are expanded/restored with a padding-preserving `SetWindowPos`
  (`SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER`; preserves the Windows 11 ~12 px invisible maximize border) instead
  of unmaximizing. Toggle-off restores the saved original work area (`SPI_SETWORKAREA` + `SPIF_SENDCHANGE`), shows the
  taskbar(s) that were originally visible, adjusts maximized windows back above the taskbar and clears the backup.
  A 1 Hz safety net (`immersiveEnforce`) while active plus hooks in `WM_DISPLAYCHANGE`, `applyDisplayTransition` and
  resume re-hide re-created taskbars and re-apply the full work area if Explorer resets it, preserving normal work
  margins across resolution/orientation changes. State is backed up in `HKCU\Software\Limitless\immersiveBackup`
  and `restoreStaleImmersiveOnStartup()` recovers taskbar/work area/maximized windows after an unclean exit. Restored
  on toggle-off, disconnect, control loss and host exit; primary taskbar/windows/cursor untouched. State is pushed via
  `ImmersiveState` (type 18) and telemetry `immersive`, and shown on the Deck DISPLAY card and Island `IMMERSIVE` tile.

- Island (Session 44 liquid-glass compact redesign, Session 52 smooth transitions): Android overlay view;
  state `HIDDEN -> ARMED(hover 250 ms) -> EXPANDED -> COLLAPSING/EXPANDED <-> EXPANDED+mixer`; compact glass
  pill (214x44 design px) morphs with retargetable near-critically damped spring integration (Choreographer
  `frameTimeNanos`, 4 ms sub-steps, omega scaled from host `animMs`, ~22.5 rad/s at 220 ms) into an
  **860x312-design-px** panel (mixer expands to 486) - much smaller than the previous 1320x470 surface.
  Custom Canvas liquid glass: layered soft shadow, smoked translucent base gradient, slowly drifting
  specular/caustic light blobs (white + burgundy + faint cool prism tint, 14 s cycle, 70 ms ticker), frosted
  top sheet, moving gradient rim + inner specular line, and translucent glass sub-cards/tiles with active
  accent glass states. Rendering is cache-backed: panel content is rendered into one 860x(312|486) ARGB bitmap
  keyed by `contentSignature` (mode, slider values/drags, quick states, mixer apps), warmed while hover-armed
  or lazily refreshed, and reused across collapse/hidden when unchanged; transitions draw it scaled uniformly
  with smoothstep alpha inside the rounded panel clip (no sliced/clipped content), pill identity alpha is fused
  with glass fade, and mixer toggles reveal cached full content through the growing rounded clip at 1:1. Live
  header telemetry/result text and hover/pressed highlights are lightweight canvas overlays over the cached
  bitmap (never forcing bitmap rebuilds), partial `invalidate(l,t,r,b)` damages only old+new panel bounds, and
  the 70 ms ticker redraws only shell + cached content + live header. Content: slim header (brand + live
  FPS/latency/battery or transient result), **two-tab glass mode switch DISPLAY / DECK** (the only mode
  switcher on the tablet), two compact glass slider cards (Master Volume with mute disc + MIX toggle, wired to
  the real Windows endpoint via `set_volume`/`set_mute` + `AudioLevel` 17; Tablet Brightness local fullscreen
  window brightness 5-100% persisted), both using the shared iPhone Control Center-style capsule slider (dark
  glass track, white filled capsule, inline icon; Session 51), five compact quick tiles (LOCK, SHOT, CAM, AUDIO,
  IMMERSIVE with real state) and expandable 2x2 glass App Audio Mixer (4 visible apps of up to 12,
  cached PNG icons, per-app slider + mute, `set_app_volume`/`set_app_mute`). Host knows activation zone + interactive
  rect (`IslandState`, re-sent via `onIslandGeometry` when the mixer toggles); while expanded the host installs
  `WH_MOUSE_LL` in every mode, swallows clicks inside the panel and captures left-button up outside it (slider drags
  never stick), forwards `WM_MOUSEMOVE` while captured so glass sliders track continuously, forwards wheel notches
  as `IslandScroll` 19, and swallows right clicks as `IslandDismiss` 16 (peek dismiss + hover latch until cursor
  leaves). The hook ignores injected events (`LLMHF_INJECTED`) and `updateIslandHookOnUi` clears stale
  left/right swallow flags (releasing an in-flight Island touch up when connected) whenever the hook is
  unhooked or the panel is no longer expanded, so a collapse mid-drag can never swallow a later normal
  click. Cursor moves drive slider drags through the normal `Cursor` stream; tapping outside an open panel
  collapses it and passes the same tap through to the underlying UI. Never steals focus; unhooks on
  collapse/dismiss/disconnect/host exit; collapses after dismiss timer, outside tap or 9 s touch idle. Touch/PC drag
  updates throttle RPC/brightness (~45/30 ms) and dedupe identical values.
- **Single Obsidian/Burgundy Island (Session 60)**: the experimental Violet Glass theme was removed completely —
  host Settings has no themes panel or theme registry persistence, `IslandConfig` bytes 12-15 are reserved zeros,
  Android `configure(...)` takes only geometry/timing, the experimental renderer files and off-thread render
  worker/caches are gone, and `Art`/`Icons` use single UI-thread paints. Limitless Island uses only the
  Obsidian/Burgundy liquid-glass renderer and its Session 52 synchronous content cache, live header status/hover
  overlays, five quick tiles and expandable per-app mixer.
- Pointer Bridge (video suspended): PC pointer events over the confirmed Tablet/VDD display are forwarded as
  schema-fixed `Touch` packets into the Control Deck view (`DashboardView.remoteTouch`); no extra hook is installed.

## 8. Telemetry session (lean UI-consumed fields, Session 63)

The host telemetry thread sends a 1 Hz JSON envelope containing only fields consumed by the native UI:
`stream.{live,sendFps,latencyMs}`, `activeApp`, `audio.{master,muted,mixer}` (with cached 32x32 PNG
icons), `immersive` and `displayLock.{active,target}`. The former CPU/NVML GPU/RAM/battery/ping/encoder/power
fields, outbound ICMP ping every second, NVML loader and device->host TabletTelemetry were dead and removed in
Session 63; the host telemetry thread now has a stable 1 Hz cycle (audio level still polled ~5 Hz inside the
cycle). Tablet battery percent/charging/temperature/current are read locally by the Activity's sticky
`ACTION_BATTERY_CHANGED` receiver and `BatteryManager` for the Deck/Island; the tablet parser
(`PcTelemetryStore`) keeps `stream.live`, `stream.sendFps`, `stream.latencyMs`, `activeApp`,
`audio.master/muted/mixer` (also mirrored into `AppState`), `immersive` and `displayLock.{active,target}`.
The host console uses its own internal atomics, not the JSON. `DashboardView` no longer contains any
FPS/Performance dashboard.

**Media overlay removed (Session 58)**: the Deck bottom-right MEDIA panel (source pill, album disc, progress bar/seek drag, fanned NEXT/PREV/PLAY-PAUSE transport cards), host C++/WinRT SMTC metadata polling (`Windows.Media.Control`), telemetry `media`, `media`/`media_seek` RPCs, Android `MediaInfo`/media parsing and the unused PAUSE/PLAY/NEXT/PREV icons were removed. Telemetry now omits `media`; the host no longer includes WinRT projections or links `windowsapp.lib`.

## 9. Control Deck

- RPC over control channel: `{id, op, args}` -> `{id, ok, error}`; whitelist ops only, strict flat JSON schemas.
- Ops: launch app, open URL/folder, master volume `volume` / `set_volume` / `set_mute` / `mute_toggle` via
  `IAudioEndpointVolume`, `set_app_volume` / `set_app_mute` via `ISimpleAudioVolume`, `audio_to_tablet`,
  `audio_fx` (ON/bypass, profile select or effect tweak), `immersive`, screenshot (`screenshot` cursor display, `screenshot_combined` virtual desktop; WIC PNG),
  task_manager, display_lock, power_profile,
  sleep/restart/shutdown (explicit `{"confirm":true}`), stream_stop/start, mic_mute/asus_profile (N/A).
  Nothing is passed to a shell.
- Deck (mode 2, reference layout `64b7d277f909aa5b5084805d0926f82f.jpg`, updated Session 44): no mode header/tabs -
  the whole upper area is the rounded obsidian casing (mode switching happens only in the Island):
  - outer casing; top-left cream spark disc; vertical rail capsule with SHOT / BOTH / LOCK / FULL tiles,
    lower SPKR tile and bottom circular **TASKS** button (`task_manager`; formerly the DISPLAY switcher);
  - large burgundy hero: centered picture glyph + active window name, top status row (LINKED / LIVE FPS + latency),
    circular camera-override notch button on the left edge; hero subtitle `FOCUSED FOREGROUND APP`
  - inset bottom-right **APP AUDIO MIXER** cutout: white header pill, 3x3 pill grid with volume gradient fill,
    app name + %, active dot, outlined empty slots; horizontal drag sets per-app volume, tap toggles mute; up to 9
    sessions + N MORE;
  - right column: link pill; overlapping stacked cards = **MASTER AUDIO** (volume %, mute disc, iPhone-style
    white-fill capsule slider with inline volume/mute icon, knob capsule),
    **DISPLAY** (compact LOCK + IMMERSIVE glass toggle buttons), light cream **TABLET** card (36-px-tall brightness
    capsule slider with sun icon, battery/charging, temp/current/refresh/stream rows), and bottom-right **TABLET SOUND FX**
    card (audio-route status dot, ON/BYPASS pill, profile selector with prev/next chevrons, and five compact sliders
    CLARITY/AMBIENCE/SURROUND/DYNAMIC/BASS showing 0.0-10.0; touch or PC-mouse drag, live sync via `AudioFxState`);
  - footer echoes link state / action results / `EXPAND BEYOND THE LIMITS.`
- All deck/tile/card controls are touch-interactive and PC-mouse-interactive; action results echo in the footer.
  Tablet brightness is device-local via fullscreen `LayoutParams.screenBrightness` (5-100%, persisted in
  SharedPreferences, no WRITE_SETTINGS); master/app volume are optimistic locally and reconciled by telemetry.
- Macros/recording/OBS remain future work; sleep/restart/shutdown RPCs still require explicit `{"confirm":true}`.

## 10. Startup & resilience

- **Single-file packaged exe (Session 41, updated Session 42)**: `windows/package.ps1` builds the Android APK
  (versionCode 23 / 0.4.11), Release `limitless_camtool.exe` + `limitless_vcam_source.dll`, stages fonts, bundled
  platform-tools `adb.exe` + `AdbWinApi.dll` + `AdbWinUsbApi.dll`, APK and adb NOTICE, then configures CMake with
  `-DLIMITLESS_EMBED_RUNTIME=ON` to embed the payload as RCDATA resources (199 stamp, 201-213 payload range; 12
  files: 5 Geist/Geist Mono TTFs, adb + 2 DLLs, APK, camtool, vcam DLL, adb NOTICE) into `Limitless.exe`
  (Release, static MSVC CRT via `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`, only Windows system DLL imports).
  Output: `dist\Limitless.exe` (~14.6 MB) + Desktop shortcut `Limitless.lnk`.
- **Runtime extraction**: `prepareRuntimePayload()` runs before anything else on startup, compares the embedded
  stamp resource with `%LOCALAPPDATA%\Limitless\runtime\.stamp` (or checks file sizes), and writes the payload to
  `runtime\` (`fonts\*`, `adb.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`, `limitless.apk`, `limitless_camtool.exe`,
  `limitless_vcam_source.dll`, `adb-NOTICE.txt`). If a forced refresh cannot replace an existing file with the
  same expected size because a child process holds it open (the persistent `adb.exe` server), that existing file is
  kept and the extraction still succeeds. `findAdb()` prefers exe-dir / runtime-payload `adb.exe` then
  existing SDK/PATH installs; `loadUiFonts()` and `camExeDir()` use the extracted runtime files (dev builds fall
  back to files next to the exe).
- **Auto-launch / auto-install / auto-reconnect**: launching `Limitless.exe` normally (no arguments) sets
  `g_autoLaunchDesired` and posts `WM_APP+20`; `doLaunch()` verifies the guarded tablet, runs
  `ensureTabletAppInstalled()` (`cmd package list packages --show-versioncode dev.limitless.app`; if missing or
  versionCode < 23 (`kTabletAppVersionCode`), `adb -s dd5697a0 install -r` the extracted `limitless.apk`), sets forwards, starts the activity
  with the token and connects/streams. The 500 ms timer retries `beginLaunchAsync()` every ~4 s while desired and
  disconnected (tablet plugged in later, debugging prompt accepted, tablet app killed); unexpected control loss
  keeps desired true and retries. Host **STOP STREAM** clears desired (no relaunch until **LAUNCH**); `--no-autolaunch`
  disables startup auto-launch for debugging. Launch uses saved resolution/Power Sync/hotkeys as before. Android
  app version is 0.4.11 / versionCode 23; handshake appVersion string updated to 0.4.11.
- Windows app tray-resident; pre-initialized D3D/NVENC and adb session; Launch = ensure tunnels + `am start`
  (or foreground intent) + show; Android Activity is singleTop and reuses warm process; warm launch → first IDR.
- Reconnect manager: adb device watcher (poll `adb get-state` 1 s while disconnected, event on cable attach),
  re-forwards ports, relaunches activity if killed, restarts encoder session, requests IDR, restores mode.
- **Native-mode PC mouse forwarding (Session 43)**: while the tablet displays the native Control Deck mode,
  `cursorSenderThread` polls `GetCursorPos` + `GetAsyncKeyState(VK_LBUTTON)` (documented APIs, no extra hook) and,
  when the cursor is over the confirmed Tablet/VDD display rect and Island is collapsed, sends host `Touch` (type 4)
  down/move/up packets so PC mouse clicks and drags drive the same `DashboardView` controls as finger touch
  (`MainActivity.onHostTouch` -> `DashboardView.remoteTouch`). Clicks are only forwarded to the Deck UI and never used for window placement or animation; mode change/disconnect releases any in-progress drag. The existing
  Island mouse hook also forwards `WM_MOUSEMOVE` while a left-button Island drag is captured, so sliders track the
  cursor continuously; tablet taps outside an open Island panel collapse it and pass the same tap through.
- Device guard: every ADB invocation is built from `DeviceGuard::tablet()` = `-s dd5697a0` only after verifying
  `ro.product.model=21051182G` & `ro.product.device=nabu`. All guest app updates install with `adb -s dd5697a0 install -r`.

## 11. Source layout

See repository tree in `PIPELINE.md` §Repo / `README.md`. Modules:
`windows/src/{app,ui,adb,display,capture,encode,transport,stream,input,telemetry,control,core,tools}`,
`android/app/src/main/java/dev/limitless/{core,net,ui}` (`MainActivity`, `IslandView`, `DashboardView`,
`CursorView`, `VideoGlView`, `Theme`, `Icons`, `AppIcons`). Dead overlay views (`OverlayView`,
`BenchOverlayView`, `ConfirmOverlay`) and the unused Geist Bold font were removed in Session 42.

## 12. Visual system & icons ("Obsidian / Burgundy", Session 39)

- **Palette**: near-black obsidian `#090708` / `#120C0F`, layered dark card shells `#1E1519` / `#130F11`, deep
  burgundy `#54091B` / `#7C0F29`, signature crimson `#EE0039` / bright `#FF3B66`, clean white text `#F5EFF1`,
  muted `#B3A6AB` / `#7C6F75`, dark hairlines `#3B2B32` / `#281D23`, soft pink accent `#FFB1C4`. The reference
  layout image (`64b7d277f909aa5b5084805d0926f82f.jpg`) drove the Deck's modular frame: rounded outer shell, left
  vertical icon rail with circular spark button, large central hero panel + bottom transport pill, right stacked
  cards, and a compact bottom control/mixer grid.
- **Android (`ui/Theme.kt`)**: `Art.background()` draws an obsidian vertical gradient, restrained burgundy radial
  glows, vignette and fine grain; `Art.panel()` draws layered dark instrument cards with black shadow, burgundy rim,
  hairline border, inner gradient and top highlight; `Art.inset()` dark nested surfaces; `Art.gradientPanel()`
  draws the signature crimson -> burgundy gradient card; `Art.slider()` draws iPhone Control Center-style thick
  capsule sliders (soft shadow, dark translucent glass track with inner shading and rim, white filled capsule with
  no separate knob, adaptive dark/white inline icon, press glow) used by Deck master/brightness, Island
  master/brightness and Island app mixer (Session 51); `Art.switch()` draws pill switches; `Art.mark()` is the infinity loop. Used
  across `DashboardView` (Deck) and `IslandView` (liquid-glass panel/tiles/cards). `AppIcons` decodes/caches host-sent mixer PNG icons.
  `Icons` keeps only the icons actually drawn (media and teleport icons removed in Sessions 57-58; dead branches removed in Session 42).
- **Windows host (`limitless.cpp`)**: Direct2D console recolored to match: obsidian background with a subdued
  burgundy header wave, dark DWM caption (`RGB 13,10,12`), dark panels with dark hairlines, white capsule CTA with dark
  ink + crimson trailing circle, dark active pills, white status text and
  infinity brand mark; mode rail shows DISPLAY / DECK only (Performance and Hybrid removed). The Session 62 console is
  compact (940x700 client): the benchmark/FPS-history board was removed, leaving SESSION plus RESOLUTION, BITRATE PRESET,
  POWER SYNC, DISPLAY LOCK and CAMERA OVERRIDE rows; the settings screen rows/buttons were tightened to fit the same height.
- **Icons**: `Textured Infinity Within Burgundy Brush Ring.png` is cropped to a tight square around the red brush ring +
  infinity art (source alpha bbox ~973x941, crop side 985 px centered at 761,512) and scaled to fill the icon so only
  the circle + infinity are visible (no wide padding/outer card). Windows `windows/assets/limitless.ico` (16/20/24/32/40/
  48/64/128/256 px, each frame rendered from the high-res crop; embedded via `windows/limitless.rc`, `IDI` id 1 loaded
  into `WNDCLASSEXW.hIcon/hIconSm`) and Android legacy `mipmap-*` normal/round PNGs (48..192 px) use a full-canvas dark
  circular badge (`#060304`, transparent corners) with the enlarged art (~99% width); Android adaptive icon
  (`res/mipmap-anydpi-v26/ic_launcher[_round].xml`, background `@color/ic_launcher_background` `#060304` +
  `drawable/ic_launcher_foreground.png` 432 px transparent foreground with the art scaled to 280 px centered inside the
  visible 72 dp / 288 px viewport) fills the launcher mask with the circle + infinity. Manifest declares
  `android:icon` + `android:roundIcon`.

## 13. Tablet audio route (SPEAKER OVERRIDE)

- **Island/Deck action**: the expanded Island quick tile `SPEAKER` and the Deck Master Audio `SPEAKER OVERRIDE`
  switch send Deck RPC `audio_to_tablet {}` while the cursor stays over the Island (or via touch on the Deck).
  Tapping again toggles the route off and restores the previous PC output. Host sends `AudioState` (control type 12)
  on connect/toggle so the active gradient/switch highlights immediately; state clears on control disconnect.
  Master volume slider/mute in the Island/Deck control the real Windows default render endpoint
  (`IAudioEndpointVolume`) via `set_volume`/`set_mute` and sync back over `AudioLevel` (type 17) plus telemetry;
  the per-app mixer uses `IAudioSessionManager2`/`ISimpleAudioVolume` session volume/mute.
- **Host capture (`windows/src/app/limitless.cpp`)**: a dedicated audio thread initializes COM (MTA), connects
  loopback audio channel 44004 (handshake channel 4, token), gets the current default `eRender/eConsole` endpoint,
  and opens **system-wide process loopback** (Session 65: `ActivateAudioInterfaceAsync` on
  `VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK` with `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK`,
  `PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE` targeting only the Limitless host PID/tree, and an FTM-agile
  `RuntimeClass<ClassicCom, FtmBase, IActivateAudioInterfaceCompletionHandler>` completion handler). The virtual
  device does not implement `GetMixFormat`, so the host initializes shared loopback with
  `AUDCLNT_STREAMFLAGS_LOOPBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM | AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY` and a
  48 kHz stereo PCM16 format; this captures every app/system render stream upstream of the render endpoint mute, so
  Bluetooth headphones/speakers (whose endpoint loopback returns silence when muted) still stream to the tablet. If
  process loopback activation is unavailable (older Windows builds), it logs the failure and falls back to the
  original default-endpoint `IAudioClient` loopback (native mix format float32/PCM16/24/32 converted to stereo
  PCM16). It sends a 16-byte `AUDL` config (`sampleRate, 2ch, 16-bit`) followed by raw PCM frames. The default
  endpoint is muted via `IAudioEndpointVolume` only after the capture client is initialized, with its original mute
  state recorded in `HKCU\Software\Limitless\audioMuteBackup`; every 500 ms it checks whether the default endpoint
  changed (e.g. Bluetooth connect/disconnect) and switches/reopens accordingly. **Bluetooth override on PC**: it
  also enumerates all active render endpoints, detects Bluetooth endpoints via `PKEY_Device_EnumeratorName`
  (`BTH*` -> A2DP/HFP/LE), and mutes every other active Bluetooth render endpoint; newly connected Bluetooth devices
  are picked up by the 500 ms poll and disconnected ones restored/forgotten. `audioMuteBackup` stores a
  semicolon-separated list of `<endpointId>|0|1` entries for the default and extra Bluetooth endpoints (old
  single-entry format remains compatible). Stop/disconnect/control-loss/host-exit joins the thread, restores the
  original mute state of all muted endpoints, and clears the backup; `restoreStaleAudioMuteOnStartup()` undoes all
  leftover mutes after a forced kill.
- **Tablet Sound FX (Session 59)**: an in-house header-only C++ DSP engine (`windows/src/app/audio_fx.h`) runs inside
  `audioSendPcm` on the host WASAPI-loopback stream only while the TABLET AUDIO route is active, so every routed PC
  sound automatically carries the active FX profile. Nine profiles (`GENERAL`, `MUSIC`, `VOICE`, `STREAMING`,
  `GAMING`, `MOVIES`, `CLASSIC`, `LIGHT`, `BASS BOOST`) each define five effect levels (Clarity/Fidelity, Ambience,
  Surround, Dynamic Boost, Bass; 0.0-10.0) plus a 10-band peaking EQ curve (115 Hz-13 kHz). Per-sample chain:
  20 Hz high-pass -> 10-band profile EQ -> Clarity presence peak/high shelf (up to ~+4.5 dB measured at 5 kHz for Clarity 10) -> Bass
  peak/low shelf (up to ~+7.2 dB measured at 80 Hz for Bass 10) -> mid/side surround widening with 7.5 ms side-only decorrelation
  (mono mid preserved) -> stereo ambience reverb (4 damped comb filters + 2 allpasses per channel, feedback 0.80,
  wet up to 0.42) -> RMS upward Dynamic Boost leveler (quiet passages up to +8.5 dB at 10, loud unchanged) -> 2 ms
  lookahead safety limiter with 0.92 ceiling (-0.72 dBFS) so boosts never clip. Config changes crossfade over 35 ms
  to avoid clicks; bypass is exact passthrough. Settings persist in `HKCU\Software\Limitless` (`audioFxEnabled`,
  `audioFxProfile`, `audioFxValues` comma list) and load at startup; `audio_fx` RPC strict schemas update them and
  broadcast `AudioFxState` (control type 20; 8 bytes) on connect/change. Deck bottom-right TABLET SOUND FX card reads
  `AppState.audioFx*` and sends `audio_fx` with touch/PC-mouse interaction; profile selection resets effect levels to
  profile defaults, while slider drags tweak the active profile's effect levels (0..100 = 0.0-10.0). No FxSound
  binaries/code, driver/APO or system changes are used; DSP measurements and CPU cost are in BENCHMARKS Session 59.
- **Android (`net/AudioServer.kt`)**: listens on loopback `127.0.0.1:44004` with the standard handshake (channel 4),
  reads the `AUDL` config, creates an `AudioTrack` (USAGE_MEDIA/MUSIC, PCM16 stereo, source sample rate, low-latency
  fast track, ~80 ms buffer), and writes incoming PCM chunks with urgent-audio thread priority. Before playing it
  requests `AUDIOFOCUS_GAIN` (media attributes); if the tablet's `STREAM_MUSIC` is muted or at volume 0 (common while
  the tablet is used as a secondary screen, which previously made the route silent even though PCM flowed), it
  temporarily unmutes / raises media volume to 60% of max (e.g. 90/150 on the Xiaomi Pad 5), remembering the original
  volume/mute state and restoring it when the last connection ends unless the user changed it in the meantime.
  It also calls `AudioTrack.setPreferredDevice()` with the built-in speaker `AudioDeviceInfo` so tablet-side
  Bluetooth/USB/headset outputs do not capture the PC audio stream - SPEAKER OVERRIDE always overrides Bluetooth and
  comes out of the tablet speakers (falls back to default route only if no built-in speaker device is reported).
  Overlapping reconnect sockets are reference-counted so volume/focus is restored only after the last one closes;
  AudioFocus is abandoned on end. Logs volume changes and the first audible PCM chunk (`peak > 2048`) for diagnostics.
  Closing the host socket releases the track; `MainActivity` owns the server lifecycle (passing application context)
  and updates `AppState.audioToTablet` from `AudioState`.
- **Scope/limits**: session 65 process loopback captures all normal/shared-mode app/system render streams (excluding
  only Limitless's own process tree) upstream of endpoint mute, so Bluetooth/wired/exclusive endpoints are overridden
  as long as audio goes through the Windows shared audio engine; process-loopback fallback/unsupported builds use
  default-endpoint loopback + endpoint/Bluetooth mute. Live-only; no recording.

## 14. Camera override (TABLET CAM)

- **Controls**: host UI `CAMERA OVERRIDE` row (`TABLET CAM` button, active pill `TABLET CAM ON`, window client 940x920), Island quick tile `CAMERA`, Deck rail `CAM` and `camera_override {}` RPC. Host sends `CameraState` (control type 13) on connect/toggle; Android requests runtime `CAMERA` permission on Island tap / `CameraPermissionRequest` (type 14) if needed.
- **Tablet (`net/CameraServer.kt`, port 44005, handshake channel 5)**: on accepted connection opens the front Camera2 device (fallback any camera), selects a ~1280x720 JPEG output size, computes JPEG orientation for the current display rotation, starts a repeating `TEMPLATE_PREVIEW` JPEG capture session (JPEG quality 82) on ImageReader and sends a 16-byte `CAMG` config + `u32 size; u32 w; u32 h; u32 flags; u64 ts; jpeg[]` frames (measured ~30 fps, 56-230 KB/frame). Socket EOF stops/closes camera, ImageReader and HandlerThread.
- **Host (JPEG -> shared NV12)**: connects camera channel, waits config + first decoded frame, decodes JPEG via WIC (`GUID_WICPixelFormat32bppBGRA`), converts/scales to 1280x720 NV12 with the existing `convertBgraToNv12` AVX2 converter, writes a seqlock-protected frame into `C:\ProgramData\Limitless\cam_frames.dat` (file-backed section mapped read-only by the virtual camera DLL; directory/DLL ACL grants LOCAL SERVICE/SYSTEM/Users RX).
- **Windows virtual camera (`windows/src/vcam/vcam_source.cpp` -> `limitless_vcam_source.dll`)**: user-mode Media Foundation `IMFMediaSourceEx`/`IMFMediaStream2` COM source + `IMFActivate` factory registered under HKLM CLSID `{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}` by `limitless_camtool.exe register-vcam` (copies DLL to `C:\ProgramData\Limitless`, grants service read access). Host calls `MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, Session, CurrentUser, "Limitless Tablet Camera", CLSID)` + `Start`; stream descriptor offers 1280x720@30 NV12 and RGB32; `RequestSample` reads latest shared frame (or studio-black if none) and converts NV12->RGB32 when requested. Virtual camera disappears automatically when the host process/session ends. Structure adapted from MIT VCamSample (attribution in THIRD_PARTY_NOTICES).
- **Override laptop webcam**: elevated helper `limitless_camtool.exe disable <file>` enumerates Camera-class PnP devices, skips virtual/`SWD` devices, disables started physical cameras via `CM_Disable_DevNode`, returns instance IDs; host stores them in `HKCU\Software\Limitless\cameraDisabledBackup` before starting virtual camera. `enable <file>` calls `CM_Enable_DevNode` on those IDs; invoked on toggle-off, `disconnectAll`, control loss (`WM_APP+11`), host exit, and `restoreStaleCameraOverrideOnStartup()` after a crash. Elevated launch uses `ShellExecuteExW(verb=runas, hidden)`; UAC prompt may appear on first use / if user is not auto-elevated.
- **Failure cleanup / monitoring**: if camera channel/config/first-frame, shared memory, webcam disable or virtual camera start fails, all partial state is rolled back (laptop webcam re-enabled, socket closed, shared mapping removed). If the tablet camera stream ends while active, `WM_TIMER` detects `g_camReaderExit`+`!g_camStop` and stops/restores the override. Host logs each transition. Host `MFStartup`/`MFShutdown` bracketed in `wWinMain`.
- **Known OEM limitation**: while the tablet camera client is active, the Xiaomi Pad 5 MIUI display policy switches the panel from 120 Hz to 60 Hz (mode 1 -> mode 2; SF 8.33 ms -> 16.67 ms) despite re-asserting preferred 120 Hz; host stream flow-control follows the device rate (~60 fps, higher latency) and adaptive bitrate may step 40->25 Mbps, then recovers to 120 Hz / 40 Mbps automatically once camera override stops. Host `targetFps`/Power Sync setting stays unchanged; this is an OS/HAL camera policy, logged at start.
