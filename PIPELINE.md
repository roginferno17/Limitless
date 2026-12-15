# PIPELINE.md — phased development pipeline & status

Status legend: `[ ]` not started · `[~]` in progress · `[x]` done (evidence in BENCHMARKS.md / PROGRESS.md).

## Phase 0 — Prep & docs `[x]`
- [x] Repo, git, docs set, protocol spec v1
- [x] Environment verified; device guard policy; approvals recorded
- [x] Design system overhaul ("Obsidian Instrument"): shared `Theme.kt` palette + Geist/Geist Mono type + machined panels, 19 custom vector icons, redesigned Direct2D host window, Six Eyes / Control Deck / Hybrid dashboards, Island, cursor HUD, branded confirm sheet (verified on device 2026-12-15)
- [x] Re-theme both apps to "Textured Infinity" (session 19): crimson `#EE0039` -> burgundy `#54091B` diagonal gradient wave/cards/pills, clean paper-white cards with soft blush shadows, white capsule controls, charcoal ink; updated host Direct2D UI (light titlebar), Six Eyes / Deck / Hybrid / Island / Bench overlay / Confirm sheet / Cursor HUD; infinity-ring app icon from `Textured Infinity Within Burgundy Brush Ring.png` embedded as Windows `.ico` + Android adaptive/legacy mipmaps (verified 2026-12-15)
- [x] Full-bleed app icon zoom (session 25): source art cropped tight around the red brush circle + infinity and enlarged to fill; Windows `.ico` (9 frames 16-256) and Android legacy normal/round mipmaps (48-192) use a dark circular badge with transparent corners and art at ~99% width; Android adaptive foreground 432 px transparent art scaled to 280 px inside the visible 72 dp viewport over `#060304`; only the red circle and infinity remain visible (verified exe/mipmaps/APK previews 2026-12-15)

## Phase 1 — 120 fps decoder + USB proof `[~]`
- [x] Android app skeleton + protocol v1 video/control/telemetry
- [x] Host `limitless_pattern_host`; 1920×1200@120 HEVC verified 120 fps sustained, 0 drops, 11–25 ms E2E at 25–60 Mbps
- [x] H.264 slower; bitrate ladder; charging verified during 120 fps runs (20→46 %, 2.55–3.0 A)
- [~] 2560×1600@120 borderline (~118–120 fps @60 Mbps w/ latency drift; ~110 fps @110–120 Mbps)
- [x] Host-side in-flight credit limiter (VStats v1.1 44-byte `renderedSeq`, sent ~200 Hz; cap 12 with startup prime cap 6, non-blocking slot skip) + 2-slot BGRA capture jitter ring + nanosecond 8.33 ms slot grid with <=0.2 ms/frame bounded slew and >8 ms stall rebase; session 16: sent ~120.0 fps, tablet presented ~119-121, 0 drops, 0 credit skips/s, E2E 44-63 ms, SF 120.00 fps max 9.38 ms, 0 >12 ms
- [x] 5-minute extended-display soak: 119.88 fps sent/presented, 0 drops, E2E p50 20.0 / p95 30.8 / max 38.1 ms, 0 false adaptive steps (BENCHMARKS §4)
- [ ] 30–60 min continuous soak + external glass-to-glass latency

## Phase 2 — Windows mirroring prototype `[~]`
- [x] DXGI Desktop Duplication capture (primary display), letterbox → 1920×1200
- [x] Multithreaded BGRA→NV12 + CUDA-upload NVENC HEVC ULL CBR pipeline inside `Limitless.exe` (~119–120 fps sent/presented, 0 drops)
- [x] Optimization pass: zero-copy conversion from mapped DXGI staging (no 8.3 MB memcpy), AVX2 4-band converter, high-res waitable-timer pacing, keyframe-only config parse, seamless NVENC bitrate reconfigure, ~6.1 ms/frame, host CPU 153%→78%, tablet app CPU 90%→58% (BENCHMARKS §3.1)
- [x] GPU zero-copy pipeline: D3D11 VideoProcessor BGRA→NV12 + NVENC DIRECTX input on the capture device (no staging/Map/CPU convert/CUDA context); host CPU 12.9–15.8%, WS 136–139 MB, ~3.5 ms/frame, colour-accurate vs GDI reference; CPU path kept as automatic/env fallback (BENCHMARKS §3.2)
- [ ] QSV (oneVPL) encoder + A/B benchmark
- [ ] PresentMon gaming-impact matrix

## Phase 3 — Genuine extended display `[x]`
- [x] Signed VDD 26.12.3 installed (driver package imported as `oem168.inf`, device `ROOT\MTTVDD\0000` OK, no reboot); `vdd_settings.xml` exposes 1920×1200@120/60, 2560×1600@120/60, 1600×1000@120/60
- [x] Extend topology: laptop panel 1920×1080@144 primary + VDD 1920×1200@120 extended right at (1920,0); saved via SetDisplayConfig (SDC_SAVE_TO_DATABASE)
- [x] Host captures the VDD/secondary DXGI output (adapter+output enumeration, primary fallback); native 1920×1200@120, no letterbox; verified with a window placed on the extended display showing only on the tablet (120 fps, 0 drops, E2E p50 20.7 / p95 31.6 ms at 40 Mbps preset)
- [x] Adaptive bitrate ladder (step-down on sustained credit-limiter pressure >=24 skips/3s; 3-consecutive-second hysteresis; `AUTO xx` surfaced in host UI/telemetry/logs; preset re-click resets) — verified 120→60→40 and 5-min soak at 40; threshold raised to 24 in session 14 to avoid false steps from normal non-blocking latency-cap skips
- [x] Tablet orientation → VDD portrait/landscape sync (session 18): manifest `user` orientation, control `Orientation` msg 109, VDD rotates 1920x1200 ↔ 1200x1920@120/60 via `ChangeDisplaySettingsEx` at current refresh, dynamic stream dimensions (1200x1920 portrait / 1920x1200 landscape), GPU VideoProcessor rotation + CPU fallback rotation, stream reconnect on switch, portrait touch/cursor mapping; verified 120 fps 0 drops both orientations and Power Sync 60 in portrait (BENCHMARKS Session 18)
- [ ] Reboot persistence check; S23/tethering unaffected sanity; 2560×1600@120 extended mode re-test with v1.1 credit limiter

## Phase 4 — Instant launch, connectivity, Adaptive Power Sync `[~]`
- [x] Native Windows tray-less app (Direct2D UI), device guard, one-click Launch → `am start` with signed token, auto-connect 3 channels
- [x] Mode-change driven video pause/resume without restarting apps
- [~] Reconnection: basic paths verified (host STOP/LAUNCH, Island Disconnect -> Launch, tablet app force-stop detection + single-click relaunch, Home/Back background stream pause + auto-resume with token preserved, first frame +0.41-0.45 s on resume / +1.28 s cold); unplug / sleep-resume / reboot recovery + VDD persistence across reboot still open
- [x] Adaptive Power Sync: 3 settings AUTO / 120 FPS / 60 FPS (persisted), `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` + `WM_POWERBROADCAST` (no polling), VDD monitor switch preserving layout, NVENC fps reconfigure 120↔60, tablet `DisplayInfo` → Surface frame rate + panel mode 60/120; verified 120↔60→120 (60 fps / E2E 12.5-15 ms / 0 drops; tablet panel mode 2/1)
- [x] Startup timing benchmarks: cold first frame 1046-1066 ms after doLaunch (≈1.14 s from host start), warm 875-881 ms (≈0.98 s); `am start` ≈500 ms; cold target <1 s marginally missed (~50-150 ms, overlap capture/NVENC init next)

## Phase 5 — Input & Display Lock `[~]`
- [x] Single-touch → PC mouse move/down/up (`SetCursorPos` + `SendInput`), cursor overlay from host stream (host polls at ~250 Hz; measured ~115 fps UI draws, 0% janky)
- [x] HD vector cursor shapes (session 30): host maps standard system cursor handles to 13 shape codes (I-beam/text over typable fields, hand/finger over links/buttons, crosshair, resize 4-7, move, wait, no, arrow fallback) and sends shape in `Cursor` packets on change; Android `CursorView` renders crisp antialiased vector shapes (thin 2 px dark outline, white fill, no blur/shadow, ~42 px tall) (verified I-beam on OpenCode input, hand on BENCHMARKS.md link, crisp arrow; 2026-12-15)
- [x] Hide cursor overlay over game crosshairs / apps that hide the system cursor (session 22): cursor thread also polls documented `GetCursorInfo` every 4 ms; tablet pointer visible only when `CURSOR_SHOWING` and non-null `hCursor` (plus inside VDD bounds and no touch), suppressing the overlay whenever any app uses `ShowCursor(FALSE)` / `SetCursor(NULL)` / GLFW disabled cursor / fullscreen video; no app-specific logic, hooks, or injection (verified with foreground-disabled-cursor test window on DISPLAY9: overlay arrow absent while hidden, restored on show)
- [x] Display Lock via ClipCursor to Laptop/Tablet/current monitor (host UI LAPTOP/TABLET buttons + tablet Deck/Hybrid/Island `display_lock`); global unlock hotkey `RegisterHotKey` default Ctrl+Alt+L, combo configurable via `HKCU\Software\Limitless\displayLockKey` (e.g. Ctrl+Alt+Shift+F9), 4 ms clip watchdog, persists across stream/mode/disconnect, release on hotkey/host exit/display removal (verified session 15)
- [x] Dedicated Display Lock hotkeys (session 24): `Ctrl+[` locks Laptop/primary display, `Ctrl+]` locks Tablet/VDD display (both move cursor into target if needed and switch an active lock directly), holding `[` + `]` locks whichever display contains the cursor (4 ms `GetAsyncKeyState` polling, no keyboard hook), `Ctrl+Alt+L` remains toggle/unlock; UI hint updated; lock update serialized with 4 ms watchdog (verified clip rects and cursor centers 2026-12-15)
- [x] Toggleable Display Lock hotkeys (session 30): pressing `Ctrl+[` again when locked to Laptop releases the lock; `Ctrl+]` toggles Tablet lock the same way (pressing the other combo switches target); holding `[` + `]` again releases; `Ctrl+Alt+L` unchanged; verified clip toggles and switch sequences (2026-12-15)
- [x] Display-Lock-safe touch scoping (session 31): host validates mapped touch target is on the Tablet/VDD monitor and fails closed (never Laptop); unlocked/Tablet-locked uses `SetCursorPos`/`SendInput` only within VDD/lock rect including drag; locked to Laptop/other display delivers touch to Tablet/VDD via `CreateSyntheticPointerDevice(PT_TOUCH)`/`InjectSyntheticPointerInput` without moving/unclipping cursor, with watchdog restoring last in-lock cursor and re-clipping; UP/CANCEL/lock changes release active injection; verified tap, swipe/drag, legacy button click, lock switch mid-swipe with cursor/clip unchanged and zero Laptop events (2026-12-15)
- [x] Active-display-only Win+D (session 33): plain Win+D detected by dedicated 2 ms `GetAsyncKeyState` watcher (no keyboard hook) scoped to the cursor display; worker freezes window placement/monitor cache, reverses shell minimize waves on non-active displays via saved `WINDOWPLACEMENT`/`SetWindowPlacement` without activation, stores/restores hidden windows per display; rapid double-press retrigger supported; verified Tablet-only hide/restore (only DISPLAY9 window minimized; 11 non-active restored), Laptop-only with maximized DISPLAY9 window staying exact (1909,-11-3851,1139), Display Lock clip/cursor untouched, quick double 80 ms apart, zero minimized/offscreen leftovers (2026-12-15)
- [x] Per-display app/window placement (session 17): new Windows apps open on the screen they were launched from (screen 1 click or screen 2 tablet/VDD click/touch), Taskbar/Start activation moves an existing window to the clicked display (maximized preserved), Deck launches target tablet; polling only, no new hooks; elevated windows remain OS-placed (Windows UIPI)
- [x] Placement shell-overlay guard (session 28): dismissing Start/Search/Task View/flyouts on the tablet and returning focus to the previously foreground app (e.g. pressing Windows icon twice) no longer moves that app to the tablet; tracks last non-overlay foreground + overlay dwell timestamp, ignores return-to-prior-app and stale clicks leaving an overlay, while genuine taskbar app-button clicks still move existing windows (verified Brave stays on Laptop after Start double-press; taskbar click still moves it)
- [ ] Multi-touch/scroll/pen, auto-lock on game focus/window, configurable keybind UI, accuracy tests
- [x] Island TABLET AUDIO route (session 21): `audio_to_tablet` RPC toggles PC system audio -> tablet speakers over loopback audio channel 44004 (WASAPI loopback of current default output endpoint including Bluetooth; endpoint muted while active and original mute restored on second tap/disconnect/exit, crash-recovery backup); Android AudioServer -> low-latency stereo PCM16 AudioTrack; Island active highlight via AudioState message (verified 2026-12-15)
- [x] TABLET AUDIO audibility fix (session 34): root cause was tablet `STREAM_MUSIC` muted/volume 0 making the route silent despite PCM flowing; `AudioServer` now requests `AUDIOFOCUS_GAIN` and auto-unmutes/raises media volume to 60% max (90/150) when muted or 0, restores original volume/mute on route end unless user changed it; verified muted 0 -> 90, 440 Hz tone delivered to AudioTrack (`first audible PCM peak=22411`), restore to muted 0, PC mute restored and backup cleared (2026-12-15)

## Phase 6 — Six Eyes `[~]`
- [x] Native Android dashboard: stream stats, NVML GPU util/temp/power/VRAM, CPU util, RAM, ping, laptop battery/AC, tablet battery/charging/temp, active app, sparkline; N/A for unsupported
- [x] Simultaneous dual-screen benchmark board: host Direct2D board (LAPTOP SCREEN vs TABLET SCREEN + dual FPS history) and tablet live overlay over the video (HUD tap or Island > BENCH), showing both pipelines at once
- [ ] PresentMon ETW Game FPS / avg / 1% lows / frame-time graph (helper/elevation approved)
- [ ] CPU temp/clock, fan RPM (ASUS ACPI, admin opt-in), widget layout customization, low-overhead verification

## Phase 7 — Control Deck `[~]`
- [x] 18-tile native deck + whitelisted RPC executor: task_manager, screenshot (WIC PNG verified), open_folder, open_url, launch_app, volume, mute, media, display_lock, move_window, power_profile, sleep/restart/shutdown (confirm dialog), stream_stop; deck result echo
- [x] Display-aware screenshots (session 26): Deck/Hybrid `Screenshot` (`screenshot {}`) captures only the display containing the host cursor (Laptop 1920x1080 or Tablet/VDD 1920x1200, WIC PNG); Island quick action `COMBINED SHOT` (`screenshot_combined {}`) captures the full virtual desktop (all displays combined, 3840x1200) into `Limitless_combined_*.png`; Island widened to 54% for 8 actions (verified 2026-12-15)
- [x] Camera override (session 29): host UI `CAMERA OVERRIDE` row (`TABLET CAM` / `TABLET CAM ON`, window 940x920) + Island `CAMERA` quick action (9 actions, panel 60%, pink active ring) -> `camera_override` RPC; tablet Camera2 front JPEG stream on channel 44005 (~1280x720@30) -> host WIC decode -> 1280x720 NV12 shared frame file -> Windows 11 Media Foundation virtual camera DLL `Limitless Tablet Camera (Windows Virtual Camera)` (NV12/RGB32); elevated `limitless_camtool.exe` auto-registers COM DLL and temporarily disables laptop PnP webcam so the virtual camera is the only camera; restores on off/disconnect/control loss/host exit/crash recovery; runtime CAMERA permission; verified virtual-camera capture, override/restore/crash recovery (OEM camera 60 Hz panel cap documented; 2026-12-15)
- [ ] mic_mute, OBS recording integration, hotkeys, macros (order/delay/cancel), custom button/layout editor, saved profiles, ASUS profile (N/A)

## Phase 8 — Hybrid Mode `[~]`
- [x] Native Hybrid layout (compact Six Eyes + 9-tile quick deck); zero encoding in native modes; mode switching works live
- [ ] Editable grid/layouts/profiles, pointer bridge for non-video modes

## Phase 9 — Limitless Island `[~]`
- [x] Invisible overlay; cursor-hover activation zone (250 ms) + touch tap activation; glass pill morph animation; 4 mode tabs + 5 quick actions; status line; reports bounds; host `WH_MOUSE_LL` click suppression + forwarded clicks; auto-collapse after cursor leaves / 9 s touch idle
- [x] Island available in every mode (session 23): cursor hover to top-center zone + host click interception/forwarding works over Secondary Display, Six Eyes, Control Deck and Hybrid (`MainActivity` feeds host cursor to `IslandView` in all modes; host hook installed whenever connected + expanded, including native modes with video stopped); verified hover-open and mode-tab clicks from Six Eyes/Deck/Hybrid -> Display (2026-12-15)
- [x] Island stays expanded after any button/tab press while cursor remains over the panel (session 27): removed forced `collapseNow()` from `activate()`; cursor-leave dismiss timer (400 ms), outside tap, and 9 s touch idle still collapse; consecutive quick actions and mode switches work without reopening (verified 2026-12-15)
- [x] Right-click "peek" dismiss on expanded Island (session 32): host `WH_MOUSE_LL` swallows right-button down + matched up (no background right click/context menu), sends `IslandDismiss` (control type 16); Android collapses immediately and latches hover-expand until cursor leaves Island territory (activation zone + panel rect), then re-entry expands normally; verified right-click swallow, cursor unchanged, latch, re-arm, immediate underlying left-click (2026-12-15)
- [ ] Pin, hotkey activation, configurable zone geometry UI, accidental-activation protection during games, full hotkey set

## Phase 10 — Full optimization `[~]`
- [x] Host pipeline/CPU/latency optimization + Android overlay/frame-buffer allocation optimization (BENCHMARKS §3.1)
- [x] Adaptive bitrate/quality ladder (bitrate adapts before frame-rate pressure) — BENCHMARKS §4
- [x] D3D11 zero-copy NVENC pipeline (VideoProcessor BGRA→NV12 + DIRECTX input) — BENCHMARKS §3.2
- [x] Lean GPU/VRAM footprint (session 20): capture jitter ring 4 -> 2 slots (both slots in use; -18.4 MB VRAM), NVENC bitstream buffer 2x frameSize (~6.9 MB) -> 2 MiB, GPU path skips CPU NV12 buffer; Limitless dedicated VRAM 107.5 -> 88.7 MB streaming (~1.1% of 8 GB), 0 MB when stopped/native modes; steady 120 fps / 0 drops / skip 0, SF 120.01 fps 0 >12 ms steady (BENCHMARKS Session 20)
- [x] Real 120 Hz feel fixes (2026-12-15): non-blocking credit cap + capture jitter ring + GL continuous vsync swap + lockstep one-frame-per-vsync decoder release + 250 Hz cursor; SurfaceFlinger --latency 120.0 fps max <9 ms, 0 outliers (BENCHMARKS Session 14)
- [x] Constant 120 Hz tablet presentation (2026-12-15 Session 16): ns-grid host pacing + bounded slew, credit cap 12/prime 6, `VideoDecoder` `MAX_IN_FLIGHT=6`/`QUEUE_CAP=3`, rolling 1 s FPS HUD; SurfaceFlinger 7505 intervals 120.00 fps max 9.38 ms 0 >12 ms, 0 credit skips (BENCHMARKS Session 16)
- [ ] QSV (oneVPL) encoder A/B, dynamic 2560×1600@120 stream mode, 30–60 min soak + external glass-to-glass
## Phase 11 — Final release `[ ]`
