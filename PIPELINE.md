# PIPELINE.md â€” phased development pipeline & status

Status legend: `[ ]` not started Â· `[~]` in progress Â· `[x]` done (evidence in BENCHMARKS.md / PROGRESS.md).

## Phase 0 â€” Prep & docs `[x]`
- [x] Repo, git, docs set, protocol spec v1
- [x] Environment verified (MSVC 14.44 + SDK 26100, JDK21, Android SDK 34-36, Gradle/AGP/Kotlin cached, adb 37)
- [x] Device guard policy documented (tablet `dd5697a0` only)
- [x] Reused hardware findings from HARDWARE_REPORT.md
- Acceptance: docs exist, user approvals recorded, nothing modified on tablet/S23.

## Phase 1 â€” 120 fps decoder + USB proof `[~]`
- [ ] Android app skeleton + protocol v1 video/control/telemetry
- [ ] Host `limitless_pattern_host` (NVENC HEVC/H.264 test pattern â†’ VFrame over adb forward)
- [ ] 1920Ã—1200@120 HEVC unique presented FPS + drops + latency
- [ ] 2560Ã—1600@120 HEVC
- [ ] H.264 comparison; bitrate ladder 25â€“200 Mbps
- [ ] Sustained 30â€“60 min: charging/battery/temperature trend at 15 W
- Acceptance: â‰¥ ~118 genuine unique fps presented at 1920Ã—1200@120 (â‰¥ 98% of target), < 1% drops over 10 min,
  battery % & charge counter non-decreasing during 30â€“60 min soak, recorded in BENCHMARKS.md.

## Phase 2 â€” Windows mirroring prototype `[ ]`
- [ ] DXGI Desktop Duplication primary display capture (WGC evaluated as alternate)
- [ ] D3D11 NV12 conversion + NVENC zero-copy D3D11 encode
- [ ] QSV (oneVPL) encoder behind `IVideoEncoder`
- [ ] Full pipeline 1920Ã—1200@120, internal latency, PresentMon A/B (baseline/NVENC/QSV)
- Acceptance: end-to-end 120 fps with measured latency; encoder chosen by data; <1% drops.

## Phase 3 â€” Genuine extended display `[ ]`
- [ ] Signed VDD install/verification (user-approved, UAC)
- [ ] Mode set: 1920Ã—1200@120/60, 2560Ã—1600@120/60, 1600Ã—1000@120/60
- [ ] Capture VDD output; window drag; games on tablet display; arrangement persistence; S23 unaffected
- Acceptance: independent monitor in Windows, 120 fps on it, arrangement restored after replug.

## Phase 4 â€” Instant launch, connectivity, Adaptive Power Sync `[ ]`
- [ ] Native Windows tray app (Direct2D UI), device guard, one-click Launch â†’ `am start`
- [ ] Reconnection manager (cable, adb, tablet sleep, app kill)
- [ ] Adaptive Power Sync (event-driven AC state, 3 settings, preserves arrangement/mode)
- Acceptance: warm app <500 ms; Launchâ†’visible <1 s; Launchâ†’first frame <1 s; AC toggle 120â†”60 <2 s.

## Phase 5 â€” Input & Smart Cursor Lock `[ ]`
- [ ] Touch/multi-touch/scroll/pen injection, coordinate mapping
- [ ] Cursor lock manual/auto/window, Alt+Tab unlock, emergency hotkey, failsafes
- Acceptance: Â±1â€“2 px touch accuracy, 50-cycle no stuck state, unlock on focus change, release on disconnect.

## Phase 6 â€” Six Eyes `[ ]`
- [ ] Telemetry service (PresentMon helper/elevation, NVML/NVAPI, PDH, ASUS WMI, battery, ping, stream)
- [ ] Native Android dashboard: widgets, graphs, layouts, 120 Hz rendering
- Acceptance: every metric live or N/A; <2% tablet CPU overhead; FPS matches PresentMon reference.

## Phase 7 â€” Control Deck `[ ]`
- [ ] RPC executor + whitelist + macros engine + profiles/layouts
- [ ] All listed controls (app/url/folder/volume/per-app volume/mic/audio output/media/screenshot/record/TaskMgr/cursor lock/move window/display switch/brightness/power profiles/ASUS profile/sleep-restart-shutdown/hotkeys)
- Acceptance: all controls verified or N/A documented; destructive confirm; cancel works; RPC <50 ms.

## Phase 8 â€” Hybrid Mode `[ ]`
- [ ] Grid combining widgets + controls; saved profiles; video fully suspended in native modes; pointer bridge
- Acceptance: zero encoder activity in native modes; switch <1 s; mouse+touch navigate native UI.

## Phase 9 â€” Limitless Island `[ ]`
- [ ] Overlay, AGSL pill, activation zone/hover/dismiss/animation settings, expanded items
- [ ] Cursor sync, WH_MOUSE_LL interception in expanded bounds, hotkey/touch/pin, safety guards
- Acceptance: invisible otherwise; zero click-through; no focus loss/dup cursor/stuck buttons over 100 activations; all 4 modes.

## Phase 10 â€” Full optimization `[ ]`
- [ ] Startup profiling, latency pass, 30â€“60 min soak, recovery matrix, hybrid-GPU matrix, game tables
- Acceptance: targets in ARCHITECTURE/BENCHMARKS met or documented with evidence.

## Phase 11 â€” Final release `[ ]`
- [ ] Installer/zip, APK, driver setup/uninstall helper, docs, notices, versioning
- Acceptance: fresh installâ†’extended display walkthrough passes; clean uninstall.

## Repo tree (target)

```
Limitless/
â”œâ”€ AGENTS.md ARCHITECTURE.md HARDWARE_REPORT.md PIPELINE.md BENCHMARKS.md PROGRESS.md SECURITY.md THIRD_PARTY_NOTICES.md README.md
â”œâ”€ protocol/protocol.md
â”œâ”€ windows/  (CMakeLists.txt, src/{app,ui,adb,display,capture,encode,transport,stream,input,telemetry,control,core,tools}, third_party/)
â”œâ”€ android/  (Gradle project; app/src/main/java/dev/limitless/{core,net,stream,sixeyes,deck,hybrid,island,cursor,settings})
â”œâ”€ driver/   (VDD setup/uninstall scripts + config template)
â”œâ”€ tools/    (benchmark runners, report generators, adb helpers)
â””â”€ docs/
```
