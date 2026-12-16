# Limitless

**Expand beyond the limits.**

A wired 120 Hz secondary display, native Performance telemetry dashboard, redesigned Control Deck and Limitless Island
for the Xiaomi Pad 5 (Snapdragon 860) driven by an ASUS TUF F15 (i7-12700H + RTX 4060) over USB 2.0 / ADB.

- **Windows host**: C++20, Win32, Direct2D/DirectWrite UI, DXGI Desktop Duplication → D3D11 VideoProcessor (BGRA→NV12 on GPU) → NVENC HEVC DIRECTX zero-copy (AVX2 + CUDA CPU fallback).
- **Android app**: Kotlin, zero-dependency custom Views + hardware-accelerated Canvas UI, MediaCodec hardware decode → SurfaceTexture → GLSurfaceView RGB quad (real 120 Hz presentation at 2560x1600; median 8.33 ms frame latch).
- **Virtual display**: release-signed IddCx Virtual Display Driver (MIT) — genuine Windows extended display.
- **Design (Session 39, Obsidian / Burgundy)**: near-black obsidian surfaces, deep burgundy washes, signature `#EE0039` crimson accents and clean white typography; layered dark instrument cards with hairline borders, white capsules/pills, bundled Geist + Geist Mono type, expanded custom line icon set, infinity-ring app icon (Windows `.ico` + Android adaptive/legacy launcher icon). The host Direct2D console is recolored to match; Hybrid mode is removed (only DISPLAY / PERFORMANCE / DECK).
- **Resolution**: host console `RESOLUTION` row selects `1920x1200` (balanced, 120 Hz) or `2560x1600 MAX` (Xiaomi Pad 5 native panel max, 16:10; persisted in `HKCU\Software\Limitless\resolutionMode`; works landscape/portrait; with the explicit 60 FPS Power Sync option it runs exact 60 fps at max resolution).
- **Transport**: `adb forward` loopback tunnels (video 44001, control 44002, telemetry 44003, audio 44004, camera 44005), protocol in `protocol/protocol.md`.

Docs: `ARCHITECTURE.md`, `HARDWARE_REPORT.md`, `PIPELINE.md`, `BENCHMARKS.md`, `PROGRESS.md`, `SECURITY.md`,
`AGENTS.md`, `THIRD_PARTY_NOTICES.md`.

## Run — single-file Windows exe

`dist\Limitless.exe` (~14.6 MB, Windows x64, static CRT, no installer/dependencies) is the complete Limitless host, and a **`Limitless`** shortcut is placed on the Desktop. Double-click it (no arguments) and it does the rest automatically:

1. Extracts its embedded payload (Geist fonts, Android platform-tools `adb.exe` + DLLs, tablet APK, camera helper/DLL, licenses) to `%LOCALAPPDATA%\Limitless\runtime` on first launch (stamp-checked, reused afterwards).
2. Verifies the guarded tablet `dd5697a0` (serial + `nabu` / `21051182G`), auto-installs or updates the bundled `dev.limitless.app` APK if missing/older (current versionCode 2 / 0.3.0), sets ADB forwards, launches the tablet app with a session token, connects control/telemetry and starts streaming using the saved resolution / Power Sync settings.
3. Keeps retrying every ~4 s while the tablet is unplugged/unauthorized, and automatically reconnects/relaunches if the tablet app dies or USB drops.
4. Pressing **STOP STREAM** stops auto-retry until **LAUNCH** is clicked again. `--no-autolaunch` disables automatic launch for debugging.

Rebuild the single-file exe after code/APK changes with:

```powershell
powershell -ExecutionPolicy Bypass -File windows\package.ps1
```

The script builds the Android debug APK, release camera helper/DLL, stages the runtime payload, embeds it into `Limitless.exe` as RCDATA and writes `dist\Limitless.exe` + Desktop shortcut (`-SkipAndroid`, `-AdbDir <path>`, `-NoShortcut` optional).

## Status

Feature MVP is live on a genuine extended display: the signed Virtual Display Driver is installed (1920×1200@120 extended to the right of the laptop panel), `Limitless.exe` captures the VDD output natively without letterbox (~119–120 fps presented, 0 drops), with the redesigned **Performance** tab, rebuilt **Control Deck** (rail + hero + per-app audio mixer + master audio + display/immersive/lock + tablet brightness card), redesigned **Limitless Island** (compact obsidian/burgundy pill expanding into mode switch, real Windows master volume slider with drag + wheel + mute, tablet brightness slider, LOCK / SHOT / CAMERA / SPEAKER / TELEPORT / IMMERSIVE quick tiles and expandable per-app audio mixer with host-sent icons), live dual-screen benchmark board, native cursor overlay, per-display app placement (UIA-classified taskbar/Start/desktop launches and grouped taskbar thumbnails open windows on the clicked screen, own-display minimize stays put, and overlay dismissals never move apps), tablet orientation sync (rotating the tablet portrait/landscape rotates the extended VDD display to match, 1920x1200 <-> 1200x1920@120), a lean GPU footprint (~89 MB dedicated VRAM while streaming; 0 MB when stopped or in native tablet modes), **SPEAKER OVERRIDE** (PC audio -> tablet built-in speaker, overriding/muting Bluetooth outputs, restoring previous state), **CAMERA OVERRIDE** (tablet front camera -> Windows virtual camera "Limitless Tablet Camera", temporarily disabling the laptop webcam; Island `CAMERA` / Deck `CAM` / host UI `TABLET CAM`), **Window Teleport** (focused app/game moved between displays with state preserved; configurable global hotkey default `Ctrl+Alt+T` or Deck/Island button), **Immersive Mode** (hide/restore the Tablet display's secondary taskbar), **Tablet Brightness Control** (real fullscreen window brightness 5-100%, persisted), and display-centered active-display-only **Win+D** (Show Desktop toggles only the display under the cursor; other displays keep their windows, exact maximized/normal geometry and foreground intact). Hybrid mode was removed. See `PIPELINE.md` / `PROGRESS.md`.

## Quick build

```powershell
# Windows host tools
cd windows
cmake --preset windows-x64
cmake --build --preset windows-x64

# Android app
cd ..\android
.\gradlew.bat assembleDebug
```
