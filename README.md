# Limitless

**Expand beyond the limits.**

A wired 120 Hz secondary display, Control Deck with live media player, and compact liquid-glass Limitless Island
for the Xiaomi Pad 5 (Snapdragon 860) driven by an ASUS TUF F15 (i7-12700H + RTX 4060) over USB 2.0 / ADB.

- **Windows host**: C++20, Win32, Direct2D/DirectWrite UI, DXGI Desktop Duplication → D3D11 VideoProcessor (BGRA→NV12 on GPU) → NVENC HEVC DIRECTX zero-copy (AVX2 + CUDA CPU fallback).
- **Android app**: Kotlin, zero-dependency custom Views + hardware-accelerated Canvas UI, MediaCodec hardware decode → SurfaceTexture → GLSurfaceView RGB quad (real 120 Hz presentation at 2560x1600; median 8.33 ms frame latch).
- **Virtual display**: release-signed IddCx Virtual Display Driver (MIT) — genuine Windows extended display.
- **Design (Session 39, Obsidian / Burgundy)**: near-black obsidian surfaces, deep burgundy washes, signature `#EE0039` crimson accents and clean white typography; layered dark instrument cards with hairline borders, white capsules/pills, bundled Geist + Geist Mono type, expanded custom line icon set, infinity-ring app icon (Windows `.ico` + Android adaptive/legacy launcher icon). The host Direct2D console is recolored to match; Hybrid and the Performance tab are removed (only DISPLAY / DECK).
- **Resolution**: host console `RESOLUTION` row selects `1920x1200` (balanced, 120 Hz) or `2560x1600 MAX` (Xiaomi Pad 5 native panel max, 16:10; persisted in `HKCU\Software\Limitless\resolutionMode`; works landscape/portrait; with the explicit 60 FPS Power Sync option it runs exact 60 fps at max resolution).
- **Transport**: `adb forward` loopback tunnels (video 44001, control 44002, telemetry 44003, audio 44004, camera 44005), protocol in `protocol/protocol.md`.

Docs: `ARCHITECTURE.md`, `HARDWARE_REPORT.md`, `PIPELINE.md`, `BENCHMARKS.md`, `PROGRESS.md`, `SECURITY.md`,
`AGENTS.md`, `THIRD_PARTY_NOTICES.md`.

## Run — single-file Windows exe

`dist\Limitless.exe` (~14.7 MB, Windows x64, static CRT, no installer/dependencies) is the complete Limitless host, and a **`Limitless`** shortcut is placed on the Desktop. Double-click it (no arguments) and it does the rest automatically:

1. Extracts its embedded payload (Geist fonts, Android platform-tools `adb.exe` + DLLs, tablet APK, camera helper/DLL, licenses) to `%LOCALAPPDATA%\Limitless\runtime` on first launch (stamp-checked, reused afterwards).
2. Verifies the guarded tablet `dd5697a0` (serial + `nabu` / `21051182G`), auto-installs or updates the bundled `dev.limitless.app` APK if missing/older (current versionCode 12 / 0.4.0), sets ADB forwards, launches the tablet app with a session token, connects control/telemetry and starts streaming using the saved resolution / Power Sync settings.
3. Keeps retrying every ~4 s while the tablet is unplugged/unauthorized, and automatically reconnects/relaunches if the tablet app dies or USB drops.
4. Pressing **STOP STREAM** stops auto-retry until **LAUNCH** is clicked again. `--no-autolaunch` disables automatic launch for debugging.
5. Closing the Limitless window (**X**) hides it to the **system tray** (streaming and global hotkeys keep running). Left-click the tray icon (or launch Limitless again) to reopen the console; right-click it for **Open Limitless**, **Launch / Stop Stream**, **Display**, **Deck**, **Settings...**, **Start on startup** and **Exit** (`Start on startup` toggles the per-user `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Limitless` entry; off by default).

Rebuild the single-file exe after code/APK changes with:

```powershell
powershell -ExecutionPolicy Bypass -File windows\package.ps1
```

The script builds the Android debug APK, release camera helper/DLL, stages the runtime payload, embeds it into `Limitless.exe` as RCDATA and writes `dist\Limitless.exe` + Desktop shortcut (`-SkipAndroid`, `-AdbDir <path>`, `-NoShortcut` optional).

## Status

Feature MVP is live on a genuine extended display: the signed Virtual Display Driver is installed (1920x1200@120 extended to the right of the laptop panel), `Limitless.exe` captures the VDD output natively without letterbox (~119-120 fps presented, 0 drops), with the rebuilt **Control Deck** (reference wireframe layout: outer casing, spark disc, rail capsule, large hero with notch camera button, inset 3x3 app audio mixer, stacked Master Audio / Display / light Tablet cards, and a real **MEDIA player** with Windows SMTC now-playing metadata, album disc, progress seek and prev/play-pause/next controls; no mode header - switching happens only in the Island), compact **Limitless Island** (liquid-glass pill expanding into an 860-design-px frosted glass control center: DISPLAY/DECK glass switch, master volume + mute + mixer, tablet brightness, six quick tiles, 2x2 app audio mixer), live host dual-screen board, native cursor overlay, per-display app placement (UIA-classified taskbar/Start/desktop launches and grouped taskbar thumbnails open windows on the clicked screen; overlay dismissals never move apps; Session 54 makes cross-display placement, new-window routing, Window Teleport and Deck `move_window` glide smoothly with 250-300 ms DPI-aware animation instead of snapping, preserving logical window size across the 125% Laptop / 175% Tablet displays), tablet orientation sync, lean GPU footprint, **SPEAKER OVERRIDE**, **CAMERA OVERRIDE**, **Window Teleport**, **Immersive Mode**, **Tablet Brightness Control**, and display-centered active-display-only **Win+D**. The misleading Performance tab was removed from everything (modes are DISPLAY and DECK only). Host console **SETTINGS** opens a **KEYBINDS** editor where all four global shortcuts (Display Lock Toggle, Lock Laptop, Lock Tablet, Lock Display Under Cursor) can be recorded, reset, saved and applied immediately (persisted in `HKCU\Software\Limitless`; the legacy `teleportHotkey` value is ignored). **SETTINGS** also has **USB2 AUTO LITE MODE** (default ON, persisted in `HKCU\Software\Limitless\autoLiteMode`): when the laptop is on battery or its capture/VDD output is not on the dGPU, the extension automatically switches to a simple 1920x1080 @ 60 FPS H.264 profile (10 Mbps CBR, Intel QSV hardware encoder on the iGPU; any software fallback is explicitly shown) designed for the USB 2.0 link, and returns to the selected resolution / Power Sync / NVENC HEVC pipeline on AC + dGPU. The tablet app (0.4.0 / versionCode 12) aspect-fits 16:9 1080p into the 16:10 panel with letterboxing and matches touch/cursor coordinates to that viewport; all volume and brightness sliders (Deck Master Audio + light Tablet card, Island Master/Brightness + App Audio Mixer) now use iPhone Control Center-style white-fill glass capsule sliders (Session 51). **Limitless Island** show/hide was rebuilt in Session 52 with a spring morph + cached content bitmap, live telemetry/hover overlays and partial invalidation, so opening, closing and mixer expansion are smooth 120 Hz transitions with no sliced content or chunky redraws. **Experimental Themes** now live in the PC app's **SETTINGS** screen (`EXPERIMENTAL THEMES`: `OBSIDIAN BURGUNDY` default + `VIOLET GLASS`, persisted at `HKCU\Software\Limitless\islandTheme` and applied live to the tablet over `IslandConfig` byte 12): the Violet Glass Island theme renders chunky 3D liquid-glass slabs, thick refracting beveled neon rims, icy top-left glints, glossy circular glass orbs and lavender botanical motifs inspired by the reference glassmorphism artwork (Session 53, off-thread cached renderer). **Immersive Mode** now removes the tablet/VDD taskbar completely (window hidden + monitor work area expanded to the full 2560x1600 boundary, existing maximized windows expanded to fill, restored with crash recovery). Both apps are resource-optimized (Session 49): idle/native Deck CPU dropped ~70-75%, streaming/control/telemetry polling overhead was cut substantially, and the Android GL video renderer skips empty vsyncs and caches GL/background state without changing displayed-frame timing or 120 fps behavior. Taskbar click classification now caches UIA bounding rect/automation id, prunes to Button nodes and warms both taskbar providers at startup, cutting click routing from ~100-132 ms to ~34-64 ms (Session 54). **Touchscreen gestures (Session 55)**: the tablet display behaves like a touchscreen laptop - tap/double-tap/drag, 500 ms press-and-hold right click, 2-finger inertial pan/scroll + pinch zoom + 2-finger tap right click, 3-finger Task View / tablet-only Show Desktop / recent-app switch / Search, 4-finger virtual desktops / notifications, and edge swipes for notifications, widgets and Start, all synthesized via documented Win32 input only; multi-touch travels atomically via `TouchFrame` (introduced in Android app 0.3.9 / versionCode 11; current 0.4.0 / versionCode 12). **Window teleport (Session 56)**: removed the old global teleport keybind (`Ctrl+Alt+T`), the Deck `MOVE` rail tile / white hero pill, and the `teleportKey` telemetry field; host Settings now manages four keybinds. Teleport lives in **Limitless Island** (`TELEPORT / SWAP`, `window_teleport {}`) — it swaps the current Laptop window with the current Tablet window, with the home desktop counted as a side (both desktops = no-op) - and in contextual chords handled by the existing cursor thread (no new hook): **Ctrl+Shift+\` + left click on the Tablet display** teleports the window under the cursor to Laptop, and **Ctrl+Shift+\` + right click on the Laptop display** teleports the window under the cursor to Tablet, both using the same 300 ms DPI-aware `windowAnimThread` slide. See `PIPELINE.md` / `PROGRESS.md`.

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
