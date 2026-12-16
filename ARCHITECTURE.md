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
│  telemetry (PresentMon ETW, NVML/NVAPI, PDH, ASUS WMI, battery, ping)                               │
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
| Control Deck (mode 2) | **suspended** (0 encode/decode) | Control Deck canvas | full native deck with media player |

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
| 44003 | telemetry | duplex | host PC metrics snapshots → tablet; tablet battery/thermal/stats → host (1–2 Hz) |

Details in `protocol/protocol.md`. Video is the only high-bandwidth channel and never blocks control/telemetry
(separate TCP connections → no head-of-line blocking between channels).

## 4. Video pipeline (host)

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
  `1920x1200` (balanced/default) and `2560x1600 MAX` (Xiaomi Pad 5 native panel max: physical 1600x2560 at
  120/60 Hz = 2560x1600 landscape; 16:10, no letterbox; VDD exposes 2560x1600@120/60). Choice persists in
  `HKCU\Software\Limitless\resolutionMode` (DWORD 0/1). `vddApplyDisplayMode(baseW, baseH, hz, portrait, changed)`
  finds the matching VDD DEVMODE, builds the landscape/portrait target (DMDO_90 with swapped dims) and applies
  `ChangeDisplaySettingsEx(CDS_UPDATEREGISTRY)` preserving position/refresh; `vddModeMatches()` avoids redundant
  switches; `syncGeometryFromVdd()` reads the actual current VDD DEVMODE dims instead of hardcoding 1920x1200.
  `applyDisplayTransition()` (startup, host UI resolution click, tablet orientation) stops the video worker,
  switches VDD mode, updates geometry/DisplayInfo, repaints the secondary taskbar (`RedrawWindow` after a mode
  change avoids stale Windows taskbar tiles), waits 150 ms and restarts the stream if it was running. Both
  orientations work (landscape 2560x1600 or portrait 1600x2560). For streams >=2560x1600 the default in-flight
  credit cap is 6 (env `LIMITLESS_CREDIT` still overrides) to bound latency (~40-50 ms) since the tablet decoder
  sustains ~107-118 fps at the 120 Hz slot grid (0 drops); selecting the explicit 60 FPS Power Sync option yields
  exact 60.0 fps / ~35 ms E2E. 1920x1200 keeps the tuned cap of 12 and 120.0 fps.
- Adaptive Power Sync: `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` + `WM_POWERBROADCAST`;
  AC lost → 60 Hz VDD mode + 60 fps encode + tablet DisplayInfo(60) → panel mode 60; AC restored → 120. Events, no polling.
- **USB2 Auto Lite mode (Session 48)**: host Settings `USB2 AUTO LITE MODE` toggle (`HKCU\Software\Limitless\autoLiteMode`,
  default ON). When enabled and (`AC lost` OR the capture/VDD display output is not on a discrete GPU) the host switches
  the extension to a fixed simple profile: VDD `1920x1080@60` (portrait `1080x1920`), stream 60 FPS only, 10 Mbps CBR
  H.264 via Intel Quick Sync Video H.264 Encoder MFT (Media Foundation async MFT on the iGPU; CPU AVX2 BGRA->NV12 + CPU
  capture staging), and tablet `DisplayInfo(60)` -> H.264 hardware decoder `OMX.qcom.video.decoder.avc`. Designed for the
  USB 2.0 HS link (~10 Mbps vs ~263 Mbps tunnel). `probeCaptureGpuState()` enumerates DXGI adapters/outputs (VDD preferred,
  else primary/secondary) at startup, display/power events and every ~3 s; `g_dgpuActive` is true only when that output's
  adapter is NVIDIA/AMD (or Intel Arc). `applyPowerSync()` computes effective target FPS/resolution; entering/leaving Lite
  calls `applyDisplayTransition()` which stops the worker, switches VDD mode, syncs geometry/DisplayInfo and restarts the
  correct worker (`streamWorkerThread` NVENC HEVC or `streamWorkerThreadLite` H.264). Leaving Lite (AC + dGPU with setting
  ON) restores the saved `resolutionMode` and Power Sync FPS/NVENC pipeline. Lite encodes H.264 (`VFrame` codec=2) with
  SPS/PPS CONFIG packets before first/key frames. Hardware label `INTEL QSV H264`; if QSV MFT creation/init fails, Microsoft
  H.264 Encoder MFT software fallback is used and explicitly surfaced in log/status/UI/telemetry (`SOFTWARE H264 FALLBACK`)
  - never silent (recorded in BENCHMARKS.md). Telemetry `stream.encoder` reports `INTEL QSV H264 (LITE 1080p60)` /
  `SOFTWARE H264 FALLBACK (LITE 1080p60)` plus `stream.width/height` and `power.{dgpu,autoLite,liteActive,liteReason}`; host
  UI RESOLUTION/BITRATE/POWER SYNC rows show the active Lite override; Settings shows live state + toggle. Test env
  overrides `LIMITLESS_FORCE_LITE=1|2|3` and `LIMITLESS_LITE_SOFTWARE=1` simulate conditions/fallback only (logged
  `[TEST OVERRIDE]`). Android 0.4.0 (versionCode 12; letterboxing added in 0.3.4/6; iPhone-style capsule sliders added in 0.3.6/8; Island smooth spring/cached transitions added in 0.3.7/9; experimental PC-selected Violet Glass Island theme added in 0.3.8/10; atomic multi-pointer TouchFrame + host touch gestures added in 0.3.9/11; Session 56 removed Deck teleport chrome/hotkey telemetry and added chord teleport + Island window/desktop swap on 0.4.0/12) aspect-fits the video with `glViewport`/letterboxing in `VideoGlView`
  and maps touch/cursor/host-touch through the same viewport in `MainActivity` (16:10 streams still fill the panel).
- **Resource optimizations (Session 49)**: host polling/UI/telemetry hot paths were retuned without changing
  behavior: cursor thread waitable-timer units fixed (`-80000` = 8 ms / 125 Hz instead of accidental 0.4 ms),
  foreground tracking every 4th tick and `GetCursorInfo` only when connected; Win+D watcher short-circuits on
  the Win key, polls at 4 ms and tracks foreground every other tick; placement thread sleeps 20 ms while a click/
  pending/WinD is active and 60 ms idle, refreshes the Win+D window snapshot cache every 300 ms or on new windows;
  telemetry caches friendly exe names (icons already cached); host console repaints 1 Hz only while visible;
  GPU/Auto-Lite probe every 5 s only while Auto Lite is enabled (plus immediate probe on toggle); stream pacing
  uses 1 ms capture-pump slices and a 0.15 ms final spin margin. Android: VStats loop writes a reused 52-byte
  packet at ~16 ms (62 Hz) during streaming and 200 ms in Deck/native mode (was 5 ms/200 Hz + per-tick allocations);
  `VideoGlView` requests RGB888 without depth/stencil, sets static GL state once, caches the SurfaceTexture
  transform, clears/sets viewport only when letterboxing or geometry changes, and only calls updateTexImage/draw/swap
  when the decoder released a frame at the previous vsync (still releasing one decoded buffer per vsync; identical
  displayed-frame timing, skips empty vsyncs at <120 fps); `VideoDecoder` reuses its pump runnable; `VideoServer`
  reuses its header ByteBuffer; `DashboardView` ticks at 1 Hz (matching 1 Hz telemetry/media/battery), stops when
  GONE/detached and caches Art background gradient shaders; MainActivity coalesces host cursor packets into one
  pending UI update (freshest sample wins). Sync/Desktop Host threads are named via `SetThreadDescription` for
  Task Manager/ETW diagnostics. **Session 52 (Island transitions)**: `IslandView` replaced per-frame full
  content/layer redraws with a signature-keyed content bitmap cache (warmed while hover-armed, reused across
  collapse/hidden while unchanged), live header and hover/pressed overlays, uniform scale+fade content morph
  inside the rounded clip (no sliced cards/text), spring-driven shell/mixer states, and panel-only partial
  invalidation; measured open/close cycle jank dropped from ~30% to ~0.4% with zero slow bitmap uploads on
  steady cycles (BENCHMARKS Session 52). **Session 53 (experimental themes)**: heavy Violet Glass content/shell
  rendering moved to a coalescing background worker with pooled bitmaps (`VioletGlassRenderer` instances +
  thread-local `Art`/`Icons` paints), hidden-idle prewarm and hidden GPU warm-up frame; UI animation `onDraw`
  measured 1-5 ms while worker snapshot render ~39 ms warm and shell ~31 ms off-thread (BENCHMARKS Session 53).
  Measured impact and methodology are in `BENCHMARKS.md` Session 49.
- **Tablet orientation sync**: `Orientation` message 109 drives `applyTabletOrientation()` -> `applyDisplayTransition()`
  on the host UI thread: stops the video worker, switches the VDD between landscape and portrait at the selected
  resolution (balanced `1920x1200 <-> 1200x1920`, max `2560x1600 <-> 1600x2560` at `1920,0`) via `ChangeDisplaySettingsEx`
  (no VDD config edit or driver restart needed), updates geometry/DisplayInfo and reconnects the stream with the
  matching dimensions. In native modes the VDD rotates without starting a stream and the next Secondary mode launch
  captures the new orientation. Switching 120 <-> 60 Hz keeps the current resolution and orientation.
- **Per-display app placement**: a host polling thread (adaptive 30 ms idle / 20 ms hot / 4 ms near-click, woken immediately by the auto-reset `g_clickWake` event on a new click; no hooks/injection) with a read-only UI Automation
  (`IUIAutomation`) query of the primary/secondary taskbar descendant tree routes new top-level windows to the display
  they were opened from and moves existing windows only for classified app activations. Each taskbar click query uses
  an `IUIAutomationCacheRequest` (`TreeScope_Element`, cached bounding rect + automation id via `FindAllBuildCache`)
  pruned to `UIA_ButtonControlTypeId` (fallback `TrueCondition` if empty/failed), reads `CurrentName` only for the
  matched app button, and warms both taskbar providers at startup off the critical path (~34-64 ms warm vs
  ~100-132 ms uncached; first cold query no longer delays the first click). Each left click recorded by the
  4 ms cursor thread (`GetAsyncKeyState`; mouse and tablet touch clicks, the latter recorded explicitly in `injectTouch`
  with a synthetic-click guard) is classified into a typed `ClickContext` (`ClickKind`: `TaskbarApp` from `Appid:`
  buttons with running/pinned state, `TaskbarLauncher` Start/Search, `TaskbarUnknown` conservative fallback when UIA is
  unavailable, `TaskbarOther` tray/clock/empty, `ShellOverlay`, `Desktop`, or `App`) with separate new-window and
  existing-window arms, expiries and one-shot consumption. A 40 ms same-point dedupe and 600 ms/4 px double-click
  detection prevent duplicate observations and distinguish desktop shortcut launches from a single background click.
  New-window routing precedence: Control Deck launch intent → Tablet/VDD; fresh classified click context → clicked
  display (a single plain desktop click is weak and defers to same-process windows for background popups, while a
  desktop double-click keeps explicit launch intent); otherwise another window of the same process (background popups
  stay with their app), then the foreground app/shell monitor for keyboard launches. Target planning keeps the window
  fully inside the target work area, centers/clamps as needed and preserves logical size across per-monitor DPI
  (`dstDpi/srcDpi` scaling via `GetDpiForWindow`/`GetDpiForMonitor`), then reinforces for ~1.4 s with drag guard and
  cancels reinforcement on any newer click; pending checks defer while a window is animating and verify afterward.
  Existing-window behavior: clicking an app's taskbar button on the other display moves/restores it
  there (maximized preserved); clicking the active app's taskbar button on its own display
  keeps the minimize and leaves the next foreground window untouched, while clicking it on the other display's taskbar
  restores and moves the app there; grouped taskbar buttons open a thumbnail overlay (`XamlExplorerHostIslandWindow`)
  and selecting a thumbnail routes the selected window to the clicked display through the ShellOverlay click context.
  **Overlay/dismissal guards**: transient shell surfaces (Start/Search/Task View/thumbnail overlays vs. system flyouts
  from ShellExperienceHost/shellhost/textinputhost, which never arm existing-window moves) are tracked; when Start/
  flyouts are dismissed returning to the prior app, a grouped thumbnail overlay closes back to its pre-overlay app, or
  Escape is pressed (`GetAsyncKeyState` polled in the 4 ms cursor thread including the pressed-since-last-poll bit, no
  keyboard hook), the click intent is cancelled and the returned foreground app is never moved. The host's own
  Limitless window is never moved (clicks on its taskbar button are consumed). Windows open before host start are
  untouched; elevated windows cannot be moved by the non-elevated host (Windows UIPI) and stay under OS placement
  (logged as failed).
- **Smooth cross-display window animation (`windowAnimThread`)**: placement, window teleport chords, Island window/desktop swap and Deck `move_window`
  submit target plans to a dedicated `WinAnim` thread (`THREAD_PRIORITY_ABOVE_NORMAL`) instead of snapping windows.
  Jobs run a 250 ms cross-monitor / 190 ms same-monitor / 300 ms teleport `easeInOutCubic` tween paced by a
  high-resolution waitable timer at the highest refresh of the source/target displays (Laptop 144 Hz / Tablet VDD
  120 Hz; `g_winAnimWake` wakes new jobs immediately). Each applied frame integrates progress with a capped step
  (`min(dt, 1.25 * period)`) so `WM_DPICHANGED` or app stalls pause the slide smoothly instead of jumping ahead;
  intermediate frames use synchronous `SetWindowPos` (`SWP_NOSENDCHANGING`) for back-pressure, final frames place
  exact geometry, maximized targets enter `ShowWindow(SW_MAXIMIZE)` directly and update `rcNormalPosition` to the
  scaled centered rect without a normal-rect flash. Cross-DPI moves hold source physical size until the window's DPI
  switches (matching the OS `WM_DPICHANGED` suggested rect), then morph smoothly from scaled-source size to target
  size; target maximized extents use destination `rcWork` plus DPI-scaled invisible-frame overshoot. A newer click
  interrupts/finishes after 50 ms. No hooks/injection; only documented `SetWindowPos`/`SetWindowPlacement`/`ShowWindow`.

## 7. Input, cursor, Island

- Cursor: host polls `GetCursorPos` and `GetCursorInfo` every 4 ms (high-res waitable timer, ~250 Hz) and sends `CursorState{x,y,visible,shape}`
  on change (position/visibility/shape) in VDD-local px while connected in **every mode**; Android draws it natively
  above the active mode content at the UI thread cadence (~115-120 fps measured) → no encoded cursor, lowest latency.
  The shape byte maps `GetCursorInfo.hCursor` against shared system cursor handles loaded with `LoadCursor` (arrow 0,
  I-beam/text 1, hand/finger 2, crosshair 3, resize 4-7, move 8, wait 9, help 10, up-arrow 11, no 12; unknown custom
  cursors fall back to arrow). `CursorView` renders all shapes as crisp hardware-antialiased vector paths at high-DPI
  (thin ~2 px dark outline, white fill, no blurry shadow; I-beam over typable fields, hand pointer over links/buttons),
  sized ~42 px tall at 2560x1600. The pointer is visible only while the host cursor is inside the VDD monitor bounds, no touch is active, and Windows reports the system cursor as actually shown (`CURSOR_SHOWING` with non-null `hCursor`). When a foreground app/game hides the system cursor (`ShowCursor(FALSE)`, `SetCursor(NULL)`, GLFW cursor-disabled/raw-mouse FPS controls, fullscreen video, etc.) the tablet overlay is suppressed so no artificial arrow floats over game crosshairs; transition logging records hidden/visible. `CursorView` is cursor-only; the old bottom-left stream HUD pill (FPS/latency/drops) was removed in Session 37. Island hover/click/wheel handling works in **every mode** (Secondary Display, Performance,
  Control Deck), so moving the host cursor to the top-center activation zone opens the Island over native
  dashboards too. Clicks on the rest of the native-mode UI still require touch (full pointer bridge remains future work).
- Touch/multi-touch gesture engine (Session 55): Android `MainActivity.onTouchEvent` tracks every forwarded pointer
  (`LinkedHashMap` pointerId -> stream-space x/y through the aspect-fit viewport) and sends one atomic **TouchFrame**
  (`T_TOUCH_FRAME` type 120; header event/changedPointerId/count + 12-byte entries) per `MotionEvent`, so all fingers
  in a frame update together; legacy single-pointer `Touch` type 4 is still accepted. The host dedicated `Touch` thread
  (`g_touchWakeEvent`, lock-protected frame queue, 8 ms inertia ticks / timed long-press) owns a gesture state machine
  and **fails closed** for points not confirmed on the Tablet/VDD monitor (never injected onto the Laptop/another
  display). Unlocked or locked to Tablet, gestures synthesize documented Win32 input only (`SetCursorPos` + `SendInput`,
  no hooks/game injection):
  - 1-finger tap = left click, double-tap = double click, drag after 4-DIP slop = left-button drag (cursor moves with
    the finger), press-and-hold 500 ms = right click context menu; extra fingers during a drag/long-press are ignored.
  - 2-finger pan = fractional horizontal/vertical wheel scrolling (`MOUSEEVENTF_WHEEL`/`HWHEEL`, 1.2 wheel units per
    screen px / DPI scale, cursor anchored to gesture centroid) with velocity-smoothed kinetic inertia (260 ms decay,
    stops at <0.03 units/ms); 2-finger pinch/spread = `Ctrl + wheel` zoom (1200 units per log distance ratio);
    two-finger tap (<=420 ms, within slop) = right click.
  - 3-finger swipe up = `Win+Tab` Task View; down = tablet-display-scoped Show Desktop (queues an explicit `WinDPress`
    for the tablet/VDD display, suppresses key-poll duplicate via `g_winDSkipKeyPollUntilNs`, then `Win+D`); left/right =
    `Alt+Tab` / `Alt+Shift+Tab` recent-app switching; 3-finger tap = `Win+S` Search.
  - 4-finger swipe left/right = `Win+Ctrl+Right/Left` virtual desktops; 4-finger tap = `Win+N` notifications.
  - 1-finger edge swipes from a DPI-scaled 12-DIP edge zone with 22-DIP inward trigger: right edge = `Win+N`
    notifications, left edge = `Win+W` widgets, bottom edge up = `Win` Start/taskbar; taps inside the edge zone still
    click normally.
  - Gesture recognition uses 5-DIP tap slop, 6-DIP pan slop / 8% pinch ratio commitment, 32-DIP multi-finger swipe
    threshold, per-gesture timing, and cancels stale click/placement intent via `g_escapeNs` on multi-touch/edge
    gestures while primary touch-down still calls `recordLaunchClick` for per-display launch routing.
  - When Display Lock targets another display (e.g., Laptop): the host never moves, unclips, or clicks the host mouse
    cursor; it delivers the contact to the Tablet/VDD display as synthetic pointer contacts
    (`CreateSyntheticPointerDevice(PT_TOUCH)` + `InjectSyntheticPointerInput`, real virtual-screen pixels), preserving
    lock status. Windows touch-to-mouse promotion for legacy apps is compensated by the 4 ms lock watchdog, which
    restores the cursor to its last in-lock position and re-applies `ClipCursor`. UP/CANCEL and any lock/display/mode/
    stream/Island change release the active button/contact and clear queued frames so nothing sticks.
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
- **Window teleport chords + Island window swap (Session 56)**:
  - No global teleport hotkey/keybind and no Deck teleport button: the old `kTeleportHotkeyId` / `KB_WINDOW_TELEPORT`
    keybind, `WM_HOTKEY` worker, `teleportKey` telemetry field and footer hotkey notice were removed; host Settings now
    manages four shortcuts and legacy `HKCU\Software\Limitless\teleportHotkey` is ignored/untouched.
  - Contextual chords are detected in the existing 8 ms `cursorSenderThread` via `GetAsyncKeyState`
    (`Ctrl+Shift+backtick` / `VK_OEM_3`, Alt/Win excluded; no new mouse/keyboard hook; the thread also polls the right button):
    **Ctrl+Shift+backtick + left click on the Tablet/VDD display** resolves the clicked app window with `WindowFromPoint` ->
    `GetAncestor(GA_ROOT)` + bounded owner walk (desktop `Progman`/`WorkerW`, taskbar/shell/overlay classes,
    minimized/owned/tool/host/cloaked windows excluded) and slides it to Laptop with `windowAnimThread` (300 ms,
    DPI-aware, maximized/normal preserved). **Ctrl+Shift+backtick + right click on the Laptop/primary display** does the reverse
    to Tablet. Each chord sets `g_clickInjectGuardNs`/`g_escapeNs` to cancel stale placement/click intent (the
    tablet-side chord click is consumed instead of forwarded as native touch; the physical laptop right-click itself
    still reaches the window under the cursor).
  - `PreparedTeleport` / `buildPreparedTeleport(hwnd, destKind, ...)` compute a reusable plan for an explicit
    source/destination display kind (`Laptop`=1, `Tablet`=2), submit through the same two-phase DPI-aware animation
    path, preserve windowed/maximized geometry/proportions and foreground, and update per-display current tracking.
  - Per-display current state (`g_displayCurrentHwnd[3]` / `g_displayCurrentInit[3]`; `nullptr` = home desktop) is
    updated by placement-thread click classification (`noteDisplayCurrentFromClick`: Desktop click clears the side, app
    window click records it, shell clicks wait for foreground), foreground changes in the cursor thread, and after
    teleport/swap. `currentWindowOnDisplay(kind)` returns the tracked window when still valid/on that display, otherwise
    falls back to the topmost visible teleportable app on that display, or `nullptr` desktop.
  - Island `TELEPORT` (`Quick("TELEPORT","SWAP",...,"window_teleport")`) calls `window_teleport {}` ->
    `swapDisplayWindows()`: it swaps the current Laptop window with the current Tablet window, submitting both 300 ms
    animations (and updating both slots). If one side is on the home desktop, the other side's window moves to that
    display and the origin becomes desktop; if both sides are desktop it is a no-op returning `ok=1`
    (`window swap: no-op (both displays on desktop)`). Status/footer and host log report `Window Teleport: ...` /
    `window swap: ...`. The teleported/current window stays foreground; cursor, Display Lock and other windows stay
    untouched.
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
- Win+D (Show Desktop) is **display-centered**: what Windows Win+D actually does is a single global Explorer Show
  Desktop action (minimizes all visible windows on every monitor, often in two waves with delayed/maximized windows
  arriving ~0.5–0.7 s later; subsequent presses act globally too; the system owns the chord — `RegisterHotKey` for
  Win+D fails with `ERROR_HOTKEY_ALREADY_REGISTERED` and no keyboard hook is permitted). The host's dedicated 2 ms
  `GetAsyncKeyState` watcher (plain Win+D only; Ctrl/Alt/Shift excluded; **no keyboard hook**) captures the cursor
  monitor and the pre-press foreground window (from the previous poll, so Explorer cannot race it) at the exact press
  edge and queues a `WinDPress`. The worker freezes the 35 ms top-level window/placement cache (using the previous
  snapshot if a shell minimize wave already began), assigns each window by **window center** to a display (actual rect
  when visible, normal placement rect when minimized), and maintains a per-display hidden-window state with exact
  `WINDOWPLACEMENT` + maximized/rect metadata and the display's saved foreground window. Every press enforces the
  active display's target (hide its visible windows; or restore its saved windows, unless a new visible window appeared
  on that hidden display, in which case it hides everything again) while preserving every other display's pre-press
  state (and any hidden state from an earlier press on it). Hides use `ShowWindowAsync(SW_SHOWMINNOACTIVE)`; restores
  are non-activating — `SetWindowPlacement(SW_SHOWNOACTIVATE)` for normal windows and
  `SetWindowPlacement(SW_SHOWMINIMIZED, WPF_RESTORETOMAXIMIZED)` + `ShowWindow(SW_SHOWNOACTIVATE)` for maximized
  windows (synchronous when responsive, async fallback after `SendMessageTimeout`). Iconic/zoomed/rect state is
  re-verified across the ~1.1 s settle window to catch Explorer's delayed wave; foreground is restored to the pre-press
  app or the active display's saved foreground via `BringWindowToTop`/`SetForegroundWindow` with `AttachThreadInput`
  unless the user clicked during settle. Cursor/`ClipCursor`/Display Lock are never touched. Rapid presses
  (`retrigger`) share the frozen snapshot and are handled sequentially. Elevated windows on a non-active display may
  be protected from restore by UIPI (logged `WARNING nonActiveLeftMinimized=...`); graceful host exit restores all
  windows hidden by our per-display state.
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
  glass track, white filled capsule, inline icon; Session 51), six compact quick tiles (LOCK, SHOT, CAM, AUDIO,
  TELEPORT, IMMERSIVE with real state) and expandable 2x2 glass App Audio Mixer (4 visible apps of up to 12,
  cached PNG icons, per-app slider + mute, `set_app_volume`/`set_app_mute`). Host knows activation zone + interactive
  rect (`IslandState`, re-sent via `onIslandGeometry` when the mixer toggles); while expanded the host installs
  `WH_MOUSE_LL` in every mode, swallows clicks inside the panel and captures left-button up outside it (slider drags
  never stick), forwards `WM_MOUSEMOVE` while captured so glass sliders track continuously, forwards wheel notches
  as `IslandScroll` 19, and swallows right clicks as `IslandDismiss` 16 (peek dismiss + hover latch until cursor
  leaves). Cursor moves drive slider drags through the normal `Cursor` stream; tapping outside an open panel
  collapses it and passes the same tap through to the underlying UI. Never steals focus; unhooks on
  collapse/dismiss/disconnect/host exit; collapses after dismiss timer, outside tap or 9 s touch idle. Touch/PC drag
  updates throttle RPC/brightness (~45/30 ms) and dedupe identical values.
- **Experimental themes + Violet Glass Island theme (Session 53)**: host **SETTINGS** now includes an
  `EXPERIMENTAL THEMES` row with `OBSIDIAN BURGUNDY` (default theme 0) and `VIOLET GLASS` (experimental theme 1);
  selection persists in `HKCU\Software\Limitless\islandTheme`, sends immediately over `IslandConfig` byte 12
  (`u8 theme; u8 reserved[3]`, same 16-byte payload, old clients ignore it) and re-sends on every connect. Tablet
  `configure(... theme)` stores `islandTheme`, invalidates caches and re-renders live. Violet Glass (`ui/VioletGlass.kt`
  `VioletGlassRenderer` + `ui/VioletRender.kt`) styles every Island element after the reference violet glassmorphism
  artwork: chunky rounded dark-violet glass slabs with thick layered refractive walls (dark optical band, icy
  white-cyan outer rim, cyan->lilac->pink inner refracted rim, bright top-left curved glints + corner star glints,
  diagonal sheen, colored outer bloom and deep purple shadows), glossy circular glass orbs with clear housing rings
  for the six quick tiles/master mute/app mute, frosted white-lilac active pills for selected tabs/mixer toggle,
  violet glass capsule sliders with luminous lilac fills and glowing inline icons, gradient dividers, subtle
  lavender botanical sprigs/blossoms in the expanded mixer and drifting star sparkles in the shell. Rendering is
  off-thread: `VioletPanelData` snapshots (mode, quick states, slider values/drags, mixer apps/overrides) are built
  on the UI thread and rendered by a coalescing `LimitlessIslandRender` worker (`VioletRender.renderPanel`) into
  pooled ARGB bitmaps; shell frames are also pre-rendered off-thread. Hidden-idle prewarm debounces 120 ms after
  content changes, `Art`/`Icons` use thread-local Paints so UI and worker can draw concurrently, and a tiny hidden
  warm-up frame compiles GPU shaders/uploads the snapshot texture before first open. Hover/pressed overlays remain
  lightweight live UI drawing (`hotOutline`/`hotTileOverlay`/orb/pill/panel accents) and the default Obsidian theme
  keeps its existing synchronous cache path untouched.
- Pointer Bridge (video suspended): PC pointer events over the confirmed Tablet/VDD display are forwarded as
  schema-fixed `Touch` packets into the Control Deck view (`DashboardView.remoteTouch`); no extra hook is installed.

## 8. Telemetry & media session (Performance tab removed)

The host telemetry thread still samples CPU/RAM/battery/ping/NVML GPU/stream/audio/displayLock/immersive
into the 1 Hz JSON envelope (host console board uses its own atomics). After the Session 44 removal of the
Performance tab, the tablet parser (`PcTelemetryStore`) keeps only what the native UI consumes: `stream.live`,
`stream.sendFps`, `stream.latencyMs`, `activeApp`, `audio.master/muted/mixer` (also mirrored into `AppState`),
`immersive`, `displayLock.{active,target}` and `media`; the unused GPU/CPU/RAM/FPS-history fields and
Performance charts were deleted from Android. `DashboardView` no longer contains any FPS/Performance dashboard.

**Media player (Session 44)**: the host owns a C++/WinRT `Windows.Media.Control.GlobalSystemMediaTransportControls
SessionManager` (created on the MTA telemetry thread), queries the current SMTC session each second (title, artist,
album artist fallback, album, source AUMID, playback status, position/duration timeline, can-play/next/prev/seek
controls) and emits a `"media": { ... }` object (or `null` when no session) in PC telemetry. Tablet `DashboardView`
renders it in the Deck's bottom-right **MEDIA** panel: source pill (`mediaSourceName` maps AUMID to BRAVE/SPOTIFY/
EDGE/CHROME/...), spinning album disc showing play/pause state + play/pause toggle, now-playing title and
artist/album line, live-extrapolated progress bar with drag-to-seek (`media_seek {"positionMs":n}`), elapsed/total
times, and the fanned NEXT / PREV / PLAY-PAUSE cards. `media_seek` validates one non-negative millisecond value
(<= 7 days), clamps to the current session duration and calls `TryChangePlaybackPositionAsync`; transport keys keep
using `SendInput` media VKs (`media`). No media data is fabricated: no active session shows NOTHING PLAYING.

## 9. Control Deck

- RPC over control channel: `{id, op, args}` -> `{id, ok, error}`; whitelist ops only, strict flat JSON schemas.
- Ops: launch app, open URL/folder, master volume `volume` / `set_volume` / `set_mute` / `mute_toggle` via
  `IAudioEndpointVolume`, `set_app_volume` / `set_app_mute` via `ISimpleAudioVolume`, `audio_to_tablet`,
  `window_teleport`, `immersive`, media keys (`media`: prev/playpause/next/stop), `media_seek`
  (`{"positionMs":0..604800000}` via SMTC `TryChangePlaybackPositionAsync`), screenshot (`screenshot` cursor display,
  `screenshot_combined` virtual desktop; WIC PNG), task_manager, display_lock, move_window, power_profile,
  sleep/restart/shutdown (explicit `{"confirm":true}`), stream_stop/start, mic_mute/asus_profile (N/A).
  Nothing is passed to a shell.
- Deck (mode 2, reference layout `64b7d277f909aa5b5084805d0926f82f.jpg`, updated Session 44): no mode header/tabs -
  the whole upper area is the rounded obsidian casing (mode switching happens only in the Island):
  - outer casing; top-left cream spark disc; vertical rail capsule with SHOT / BOTH / LOCK / FULL tiles (four tools after Session 56 removed MOVE),
    lower SPKR tile and bottom circular **TASKS** button (`task_manager`; formerly the DISPLAY switcher);
  - large burgundy hero: centered picture glyph + active window name, top status row (LINKED / LIVE FPS + latency),
    circular camera-override notch button on the left edge; hero subtitle `FOCUSED FOREGROUND APP - SWAP VIA ISLAND`
    (Session 56 removed the white `WINDOW TELEPORT` pill and hotkey hint; teleport lives in Island + chords);
  - inset bottom-right **APP AUDIO MIXER** cutout: white header pill, 3x3 pill grid with volume gradient fill,
    app name + %, active dot, outlined empty slots; horizontal drag sets per-app volume, tap toggles mute; up to 9
    sessions + N MORE;
  - right column: link pill; overlapping stacked cards = **MASTER AUDIO** (volume %, mute disc, iPhone-style
    white-fill capsule slider with inline volume/mute icon, knob capsule),
    **DISPLAY** (compact LOCK + IMMERSIVE glass toggle buttons), light cream **TABLET** card (36-px-tall brightness
    capsule slider with sun icon, battery/charging, temp/current/refresh/stream rows); bottom-right **MEDIA** player (album disc, source pill,
    title/artist/album, seekable progress, fanned NEXT/PREV/PLAY-PAUSE cards);
  - footer echoes link state / action results / `EXPAND BEYOND THE LIMITS.`
- All deck/tile/card controls are touch-interactive and PC-mouse-interactive; action results echo in the footer.
  Tablet brightness is device-local via fullscreen `LayoutParams.screenBrightness` (5-100%, persisted in
  SharedPreferences, no WRITE_SETTINGS); master/app volume are optimistic locally and reconciled by telemetry.
- Macros/recording/OBS remain future work; sleep/restart/shutdown RPCs still require explicit `{"confirm":true}`.

## 10. Startup & resilience

- **Single-file packaged exe (Session 41, updated Session 42)**: `windows/package.ps1` builds the Android APK
  (versionCode 12 / 0.4.0), Release `limitless_camtool.exe` + `limitless_vcam_source.dll`, stages fonts, bundled
  platform-tools `adb.exe` + `AdbWinApi.dll` + `AdbWinUsbApi.dll`, APK and adb NOTICE, then configures CMake with
  `-DLIMITLESS_EMBED_RUNTIME=ON` to embed the payload as RCDATA resources (199 stamp, 201-213 payload range; 12
  files: 5 Geist/Geist Mono TTFs, adb + 2 DLLs, APK, camtool, vcam DLL, adb NOTICE) into `Limitless.exe`
  (Release, static MSVC CRT via `CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded`, only Windows system DLL imports).
  Output: `dist\Limitless.exe` (~14.7 MB; links `windowsapp.lib` for C++/WinRT SMTC media metadata) + Desktop shortcut `Limitless.lnk`.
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
  versionCode < 12 (`kTabletAppVersionCode`), `adb -s dd5697a0 install -r` the extracted `limitless.apk`), sets forwards, starts the activity
  with the token and connects/streams. The 500 ms timer retries `beginLaunchAsync()` every ~4 s while desired and
  disconnected (tablet plugged in later, debugging prompt accepted, tablet app killed); unexpected control loss
  keeps desired true and retries. Host **STOP STREAM** clears desired (no relaunch until **LAUNCH**); `--no-autolaunch`
  disables startup auto-launch for debugging. Launch uses saved resolution/Power Sync/hotkeys as before. Android
  app version is 0.4.0 / versionCode 12; handshake appVersion string updated to 0.4.0.
- Windows app tray-resident; pre-initialized D3D/NVENC and adb session; Launch = ensure tunnels + `am start`
  (or foreground intent) + show; Android Activity is singleTop and reuses warm process; warm launch → first IDR.
- Reconnect manager: adb device watcher (poll `adb get-state` 1 s while disconnected, event on cable attach),
  re-forwards ports, relaunches activity if killed, restarts encoder session, requests IDR, restores mode.
- **Native-mode PC mouse forwarding (Session 43)**: while the tablet displays the native Control Deck mode,
  `cursorSenderThread` polls `GetCursorPos` + `GetAsyncKeyState(VK_LBUTTON)` (documented APIs, no extra hook) and,
  when the cursor is over the confirmed Tablet/VDD display rect and Island is collapsed, sends host `Touch` (type 4)
  down/move/up packets so PC mouse clicks and drags drive the same `DashboardView` controls as finger touch
  (`MainActivity.onHostTouch` -> `DashboardView.remoteTouch`). Clicks started on the VDD display in native modes
  are not recorded as desktop launch clicks; mode change/disconnect releases any in-progress drag. The existing
  Island mouse hook also forwards `WM_MOUSEMOVE` while a left-button Island drag is captured, so sliders track the
  cursor continuously; tablet taps outside an open Island panel collapse it and pass the same tap through.
- Device guard: every ADB invocation is built from `DeviceGuard::tablet()` = `-s dd5697a0` only after verifying
  `ro.product.model=21051182G` & `ro.product.device=nabu`.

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
  `Icons` keeps only the icons actually drawn (PLAY added for the media player; dead branches removed in Session 42).
- **Windows host (`limitless.cpp`)**: Direct2D console recolored to match: obsidian background with a subdued
  burgundy header wave, dark DWM caption (`RGB 13,10,12`), dark panels with dark hairlines, white capsule CTA with dark
  ink + crimson trailing circle, gradient crimson->burgundy benchmark hero, dark active pills, white status text and
  infinity brand mark; mode rail shows DISPLAY / DECK only (Performance and Hybrid removed).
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
- **Host capture (`windows/src/app/limitless.cpp`)**: a dedicated audio thread initializes WASAPI (MTA), connects
  loopback audio channel 44004 (handshake channel 4, token), gets the current default `eRender/eConsole` endpoint,
  opens `IAudioClient` in shared loopback mode (30 ms buffer, polling `IAudioCaptureClient` every 4 ms), converts the
  endpoint mix format (float32 / PCM16 / PCM24 / PCM32, any channel count -> stereo) to signed PCM16 stereo at the
  native sample rate (no resampling), and sends a 16-byte `AUDL` config (`sampleRate, 2ch, 16-bit`) followed by raw
  PCM frames. `IAudioEndpointVolume` records the endpoint's original mute state, mutes it while active, and writes a
  crash-recovery backup (`HKCU\Software\Limitless\audioMuteBackup`); every 500 ms it checks whether the default
  endpoint changed (e.g. Bluetooth connect/disconnect) and switches capture/mute accordingly, reconnecting the audio
  socket if the format changes. **Bluetooth override on PC**: it also enumerates all active render endpoints, detects
  Bluetooth endpoints via `PKEY_Device_EnumeratorName` (`BTH*` -> A2DP/HFP/LE), and mutes every other active Bluetooth
  render endpoint; newly connected Bluetooth devices are picked up by the 500 ms poll and disconnected ones
  restored/forgotten. `audioMuteBackup` stores a semicolon-separated list of `<endpointId>|0|1` entries for the default
  and extra Bluetooth endpoints (old single-entry format remains compatible). Stop/disconnect/control-loss/host-exit
  joins the thread, restores the original mute state of all muted endpoints, and clears the backup;
  `restoreStaleAudioMuteOnStartup()` undoes all leftover mutes after a forced kill.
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
- **Scope/limits**: redirects the current Windows default render endpoint (speakers, headphones, Bluetooth A2DP) via
  loopback + endpoint mute and mutes additional active Bluetooth endpoints so Bluetooth headphones/speakers are
  overridden; per-app audio routed by an app to a different endpoint and exclusive-mode audio bypassing the shared
  mixer are not captured into the tablet mix (extra Bluetooth endpoints are silenced, not mixed). Live-only; no recording.

## 14. Camera override (TABLET CAM)

- **Controls**: host UI `CAMERA OVERRIDE` row (`TABLET CAM` button, active pill `TABLET CAM ON`, window client 940x920), Island quick tile `CAMERA`, Deck rail `CAM` and `camera_override {}` RPC. Host sends `CameraState` (control type 13) on connect/toggle; Android requests runtime `CAMERA` permission on Island tap / `CameraPermissionRequest` (type 14) if needed.
- **Tablet (`net/CameraServer.kt`, port 44005, handshake channel 5)**: on accepted connection opens the front Camera2 device (fallback any camera), selects a ~1280x720 JPEG output size, computes JPEG orientation for the current display rotation, starts a repeating `TEMPLATE_PREVIEW` JPEG capture session (JPEG quality 82) on ImageReader and sends a 16-byte `CAMG` config + `u32 size; u32 w; u32 h; u32 flags; u64 ts; jpeg[]` frames (measured ~30 fps, 56-230 KB/frame). Socket EOF stops/closes camera, ImageReader and HandlerThread.
- **Host (JPEG -> shared NV12)**: connects camera channel, waits config + first decoded frame, decodes JPEG via WIC (`GUID_WICPixelFormat32bppBGRA`), converts/scales to 1280x720 NV12 with the existing `convertBgraToNv12` AVX2 converter, writes a seqlock-protected frame into `C:\ProgramData\Limitless\cam_frames.dat` (file-backed section mapped read-only by the virtual camera DLL; directory/DLL ACL grants LOCAL SERVICE/SYSTEM/Users RX).
- **Windows virtual camera (`windows/src/vcam/vcam_source.cpp` -> `limitless_vcam_source.dll`)**: user-mode Media Foundation `IMFMediaSourceEx`/`IMFMediaStream2` COM source + `IMFActivate` factory registered under HKLM CLSID `{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}` by `limitless_camtool.exe register-vcam` (copies DLL to `C:\ProgramData\Limitless`, grants service read access). Host calls `MFCreateVirtualCamera(MFVirtualCameraType_SoftwareCameraSource, Session, CurrentUser, "Limitless Tablet Camera", CLSID)` + `Start`; stream descriptor offers 1280x720@30 NV12 and RGB32; `RequestSample` reads latest shared frame (or studio-black if none) and converts NV12->RGB32 when requested. Virtual camera disappears automatically when the host process/session ends. Structure adapted from MIT VCamSample (attribution in THIRD_PARTY_NOTICES).
- **Override laptop webcam**: elevated helper `limitless_camtool.exe disable <file>` enumerates Camera-class PnP devices, skips virtual/`SWD` devices, disables started physical cameras via `CM_Disable_DevNode`, returns instance IDs; host stores them in `HKCU\Software\Limitless\cameraDisabledBackup` before starting virtual camera. `enable <file>` calls `CM_Enable_DevNode` on those IDs; invoked on toggle-off, `disconnectAll`, control loss (`WM_APP+11`), host exit, and `restoreStaleCameraOverrideOnStartup()` after a crash. Elevated launch uses `ShellExecuteExW(verb=runas, hidden)`; UAC prompt may appear on first use / if user is not auto-elevated.
- **Failure cleanup / monitoring**: if camera channel/config/first-frame, shared memory, webcam disable or virtual camera start fails, all partial state is rolled back (laptop webcam re-enabled, socket closed, shared mapping removed). If the tablet camera stream ends while active, `WM_TIMER` detects `g_camReaderExit`+`!g_camStop` and stops/restores the override. Host logs each transition. Host `MFStartup`/`MFShutdown` bracketed in `wWinMain`.
- **Known OEM limitation**: while the tablet camera client is active, the Xiaomi Pad 5 MIUI display policy switches the panel from 120 Hz to 60 Hz (mode 1 -> mode 2; SF 8.33 ms -> 16.67 ms) despite re-asserting preferred 120 Hz; host stream flow-control follows the device rate (~60 fps, higher latency) and adaptive bitrate may step 40->25 Mbps, then recovers to 120 Hz / 40 Mbps automatically once camera override stops. Host `targetFps`/Power Sync setting stays unchanged; this is an OS/HAL camera policy, logged at start.
