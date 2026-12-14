# PIPELINE.md — phased development pipeline & status

Status legend: `[ ]` not started · `[~]` in progress · `[x]` done (evidence in BENCHMARKS.md / PROGRESS.md).

## Phase 0 — Prep & docs `[x]`
- [x] Repo, git, docs set, protocol spec v1
- [x] Environment verified; device guard policy; approvals recorded
- [x] Design system overhaul ("Obsidian Instrument"): shared `Theme.kt` palette + Geist/Geist Mono type + machined panels, 19 custom vector icons, redesigned Direct2D host window, Six Eyes / Control Deck / Hybrid dashboards, Island, cursor HUD, branded confirm sheet (verified on device 2026-12-15)

## Phase 1 — 120 fps decoder + USB proof `[~]`
- [x] Android app skeleton + protocol v1 video/control/telemetry
- [x] Host `limitless_pattern_host`; 1920×1200@120 HEVC verified 120 fps sustained, 0 drops, 11–25 ms E2E at 25–60 Mbps
- [x] H.264 slower; bitrate ladder; charging verified during 120 fps runs (20→46 %, 2.55–3.0 A)
- [~] 2560×1600@120 borderline (~118–120 fps @60 Mbps w/ latency drift; ~110 fps @110–120 Mbps)
- [ ] Host-side in-flight credit limiter (renderedSeq in VStats, ≤3 in flight) — fixes latency drift; then 30–60 min soak + external glass-to-glass

## Phase 2 — Windows mirroring prototype `[~]`
- [x] DXGI Desktop Duplication capture (primary display), letterbox → 1920×1200
- [x] Multithreaded BGRA→NV12 + CUDA-upload NVENC HEVC ULL CBR pipeline inside `Limitless.exe` (~119–120 fps sent/presented, 0 drops, 14–33 ms E2E)
- [ ] Zero-copy D3D11 NVENC path (currently CPU conversion + CUDA upload ≈ 1.9 ms + 4 ms)
- [ ] QSV (oneVPL) encoder + A/B benchmark
- [ ] PresentMon gaming-impact matrix

## Phase 3 — Genuine extended display `[~]`
- [~] Signed VDD 26.12.3 downloaded + signature Valid + Limitless `vdd_settings.xml` + elevated install script; `pnputil` hung / UpdateDriver error 0xE000020B → use VirtualDriverControl 2.0.1 or manual Device Manager "Add legacy hardware (Have Disk)" step
- [ ] Capture VDD monitor (native 1920×1200@120, no letterbox); arrangement persistence; S23 unaffected verify

## Phase 4 — Instant launch, connectivity, Adaptive Power Sync `[~]`
- [x] Native Windows tray-less app (Direct2D UI), device guard, one-click Launch → `am start` with signed token, auto-connect 3 channels
- [x] Mode-change driven video pause/resume without restarting apps
- [~] Reconnection (unplug/sleep/reboot recovery) — basic only
- [ ] Adaptive Power Sync (event-driven AC state, 3 settings, 120↔60 Hz)
- [ ] Startup timing benchmarks (<500 ms app / <1 s launch→visible→first frame)

## Phase 5 — Input & Smart Cursor Lock `[~]`
- [x] Single-touch → PC mouse move/down/up (`SetCursorPos` + `SendInput`), cursor overlay from host stream (60 Hz)
- [x] Manual cursor lock via ClipCursor (Deck/Island tile), release on stop/disconnect
- [ ] Multi-touch/scroll/pen, auto-lock on game focus/window, Alt+Tab release, emergency hotkey, accuracy tests

## Phase 6 — Six Eyes `[~]`
- [x] Native Android dashboard: stream stats, NVML GPU util/temp/power/VRAM, CPU util, RAM, ping, laptop battery/AC, tablet battery/charging/temp, active app, sparkline; N/A for unsupported
- [ ] PresentMon ETW Game FPS / avg / 1% lows / frame-time graph (helper/elevation approved)
- [ ] CPU temp/clock, fan RPM (ASUS ACPI, admin opt-in), widget layout customization, low-overhead verification

## Phase 7 — Control Deck `[~]`
- [x] 18-tile native deck + whitelisted RPC executor: task_manager, screenshot (WIC PNG verified), open_folder, open_url, launch_app, volume, mute, media, cursor_lock, move_window, power_profile, sleep/restart/shutdown (confirm dialog), stream_stop; deck result echo
- [ ] mic_mute, OBS recording integration, hotkeys, macros (order/delay/cancel), custom button/layout editor, saved profiles, ASUS profile (N/A)

## Phase 8 — Hybrid Mode `[~]`
- [x] Native Hybrid layout (compact Six Eyes + 9-tile quick deck); zero encoding in native modes; mode switching works live
- [ ] Editable grid/layouts/profiles, pointer bridge for non-video modes

## Phase 9 — Limitless Island `[~]`
- [x] Invisible overlay; cursor-hover activation zone (250 ms) + touch tap activation; glass pill morph animation; 4 mode tabs + 5 quick actions; status line; reports bounds; host `WH_MOUSE_LL` click suppression + forwarded clicks; auto-collapse after cursor leaves / 9 s touch idle
- [ ] Pin, hotkey activation, configurable zone geometry UI, accidental-activation protection during games, full hotkey set

## Phase 10 — Full optimization `[ ]`
## Phase 11 — Final release `[ ]`
