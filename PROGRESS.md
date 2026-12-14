# PROGRESS.md — work log

## 2026-12-15 — Session 1 (Phase 0 docs + Phase 1 decoder/USB proof)
- Docs set, protocol v1, Android baseline app (MediaCodec SurfaceView decoder + HUD + 3 channels), NVENC pattern host.
- Verified 120 fps HEVC 1920×1200 at 25–60 Mbps, 0 drops, 11–25 ms clock-synced E2E; 1600p@120 borderline; H.264 slower; charging confirmed during streaming.
- Solved MIUI "Install via USB" network verification via temporary hotspot; all findings in BENCHMARKS.md §1–2.

## 2026-12-15 — Session 2 (feature build-out: Windows app + Android native UI)

### Windows host — `Limitless.exe` (C++20, Win32 + Direct2D, single process, `windows/src/app/limitless.cpp`)
- **Native Direct2D UI**: dark premium window (title + tagline, LAUNCH/STOP, mode pills, bitrate chips, live stats card: sent fps/Mbps/in-flight, tablet presented fps/e2e/decode/drops, capture/encode fps). `--autolaunch` flag for scripted start.
- **ADB layer**: device guard (`-s dd5697a0` only, verifies `ro.product.device == nabu`), ensure forward rules 44001–44003, random **signed 31-bit session token** (bug fixed: 32-bit tokens > INT_MAX made `am start --ei` fail), `am start -n dev.limitless.app/.MainActivity --ei token N`, control/telemetry/video socket management, launch diagnostics in `%TEMP%\limitless_launch.log`.
- **Capture**: DXGI Desktop Duplication of output 0 (primary 1920×1080) → staging readback (~2.4 ms) → **multithreaded BGRA→NV12 letterbox converter** (6 bands via persistent `BandPool`, ~1.9 ms; single-threaded was 7–12 ms) → CUDA upload → NVENC HEVC ULL P2 CBR (≈4 ms) → v1 framing over adb forward (~0.1 ms send). Live host stats: **sent ≈ 118–120 fps, tablet presented ≈ 119–120 fps, 0 drops, E2E ≈ 15–33 ms** during desktop mirroring (see BENCHMARKS §3). Bitrate change restarts encoder session.
- **Control channel**: PING/PONG clock sync, VStats ingest, RequestIdr, mode changes (`ModeChanged` from tablet pauses/resumes video and closes/reopens the video socket; fixed std::terminate on thread reuse), cursor stream at 60 Hz, touch→mouse injection (`SetCursorPos` + `SendInput`), Island click suppression via `WH_MOUSE_LL` while Island is expanded (swallows clicks in the panel bounds and forwards them to the tablet as touch events), `IslandState` handling with install/uninstall on UI thread.
- **Control Deck RPC executor** (whitelisted ops): `task_manager`, `screenshot` (GDI→WIC PNG into `Pictures\Limitless`), `open_folder` (env expanded), `open_url`, `launch_app`, `volume`, `mute_toggle`, `media`, `cursor_lock` (ClipCursor toggle), `move_window`, `power_profile` (powercfg GUIDs), `sleep`, `restart`, `shutdown` (SeShutdownPrivilege), `stream_stop`, `mic_mute` → honest "N/A in this build", `asus_profile` → "N/A (ASUS ACPI not enabled yet)". Result sent as `DeckResult`.
- **Telemetry** (1 Hz JSON on channel 44003): CPU util (GetSystemTimes), RAM (GlobalMemoryStatusEx), battery/AC (GetSystemPowerStatus), ping 1.1.1.1 (IcmpSendEcho), **NVML** GPU util/temp/clock/power/VRAM/fan on RTX 4060, stream stats, active foreground app. Game FPS / CPU temp / fan RPM omitted → tablet shows N/A (PresentMon + ASUS ACPI pending).

### Android app (`dev.limitless.app` 0.1.0 → native UI layer)
- **ControlChannel**: hand-queued writer thread (fixes `NetworkOnMainThreadException` on UI-thread sends), listener callbacks (mode, cursor, forwarded touch, island config, deck result, hotkey), new senders: `DeckExec`, `Touch`, `IslandState`, public `ModeChanged`.
- **TelemetryChannel**: parses host `PcTelemetry` JSON into `PcTelemetryStore`; exposes tablet battery/charging/temp/current to UI state.
- **MainActivity**: layered UI (SurfaceView video / DashboardView native / CursorView / IslandView topmost), 4 modes with local + host sync (`SetMode` / `ModeChanged`), secondary-display touch forwarded to PC mouse, forwarded Island pointer events, destructive-action confirm dialog, SurfaceView 120 Hz request.
- **CursorView**: native cursor arrow drawn from host cursor stream + minimal status line (fps · ms · Mbps · drops).
- **IslandView**: invisible glass pill, hover armed (250 ms default) in top-center zone (34 % width × 150 px) via cursor stream, **touch activation** (9 s idle auto-collapse for touch mode), animated pill→panel morph (Choreographer, fixed timebase bug: used `SystemClock.uptimeMillis`), 4 mode tabs + 5 quick chips (Vol−, Vol+, Mic Mute, Cursor Lock, Disconnect), reports expanded bounds to host for click interception; configurable hover/dismiss/anim via `IslandConfig`.
- **DashboardView**: native Canvas UI for **Six Eyes** (Game FPS N/A + AVG/1% low N/A until PresentMon; GPU util/temp/power/VRAM live; CPU util live, CPU temp N/A; RAM; ping; bitrate/stream fps/latency/drops/capture/encode fps/in-flight; tablet battery/charging/temp; footer encoder/active app/laptop battery; FPS sparkline), **Control Deck** (18 tiles, pressed states, last-result line, destructive ops require AlertDialog confirm, verified: Screenshot tile → PNG saved on laptop + result shown), **Hybrid** (left compact Six Eyes + 9-tile quick deck), shared top mode pills (Display / Six Eyes / Deck / Hybrid).

### Verified feature round-trip (tablet → host → tablet)
- One-click Launch → app foreground in < ~1.5 s, streaming desktop at ~119 fps presented, 0 drops.
- Cursor hover at laptop top-center → Island expands on tablet (screenshot verified); touch tap on activation zone also expands; island mode tabs switch: Secondary Display → **Six Eyes** (host video stops, native dashboard with live NVML/CPU/RAM/ping/telemetry) → **Control Deck** → **Hybrid** → back to **Display** (host video resumes ~119 fps, 0 drops) — all without restarting either app.
- Control Deck "Screenshot" executed on PC, created `C:\Users\Vishu\Pictures\Limitless\Limitless_20261215_040343.png`, result line shown on tablet.

### Virtual Display Driver (Phase 3) — in progress / blocked on installer mechanics
- Downloaded release-signed **Virtual Display Driver 26.12.3** x64 driver-only package (`driver/VirtualDisplayDriver-26.12.3-x64.Driver.Only.zip`, extracted `driver/vdd-26.12.3/`), wrote Limitless `driver/limitless_vdd_settings.xml` (1920×1200@120/60, 2560×1600@120/60, 1600×1000@120/60), copied files to `C:\VirtualDisplayDriver\`, and wrote elevated installer `driver/install_vdd.ps1` (stages INF + `UpdateDriverForPlugAndPlayDevicesW(Root\MttVDD)`).
- Signature check: `MttVDD.cat` / `MttVDD.dll` → **Valid** (SignPath Foundation).
- `UpdateDriverForPlugAndPlayDevicesW` alone returned win32 `-536870389` (0xE000020B), and `pnputil /add-driver` hung (>5 min, no output) on this machine; elevated processes were killed. No driver installed yet, system unchanged.
- Next attempts for Phase 3: official `VirtualDriverControl-2.0.1-x64.exe` from the same release, or manual Device Manager → Add legacy hardware → Display adapters → Have Disk → `C:\VirtualDisplayDriver\MttVDD.inf` (2-min one-time step), then select the VDD monitor in `Limitless.exe` capture (output index change) and remove letterbox for native 1920×1200@120 extended desktop.

### Known gaps / next session priorities
1. **Host in-flight credit limiter** (v1.1 `renderedSeq` in VStats): bound latency (observed 14–33 ms normally, occasional 70–100 ms spikes when decoder falls slightly behind); required before 1600p@120 re-test and 30–60 min soak.
2. **VDD install** (above) + switch capture from primary output to VDD monitor + native 16:10 no letterbox; arrangement persistence; Adaptive Power Sync (AC/battery 120↔60).
3. Decoder path optimisation for 2560×1600@120; QSV encoder; PresentMon ETW Game FPS (helper/elevation, approved); CPU temp/ASUS ACPI profile+fan; mic mute; macros + editable Deck layouts/profiles; hotkeys; cursor lock auto-game mode; pen input; Island pin/settings UI; startup timing benchmarks.
4. Remove debug instrumentation later (host `llog`/stats log to `%TEMP%`, Android `LimitlessIsland` logs are harmless).
