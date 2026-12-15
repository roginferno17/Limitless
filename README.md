# Limitless

**Expand beyond the limits.**

A wired 120 Hz secondary display, native Six Eyes gaming telemetry dashboard, Control Deck and Hybrid mode for the
Xiaomi Pad 5 (Snapdragon 860) driven by an ASUS TUF F15 (i7-12700H + RTX 4060) over USB 2.0 / ADB.

- **Windows host**: C++20, Win32, Direct2D/DirectWrite UI, DXGI Desktop Duplication → D3D11 VideoProcessor (BGRA→NV12 on GPU) → NVENC HEVC DIRECTX zero-copy (AVX2 + CUDA CPU fallback).
- **Android app**: Kotlin, zero-dependency custom Views + hardware-accelerated Canvas UI, MediaCodec hardware decode → SurfaceTexture → GLSurfaceView RGB quad (real 120 Hz presentation at 2560x1600; median 8.33 ms frame latch).
- **Virtual display**: release-signed IddCx Virtual Display Driver (MIT) — genuine Windows extended display.
- **Design**: "Textured Infinity" — `#EE0039` crimson bleeding into `#54091B` burgundy gradients, clean paper-white surfaces with soft blush shadows, white/frosted pills, charcoal ink, bundled Geist + Geist Mono type, custom line icons, infinity-ring app icon (Windows `.ico` + Android adaptive launcher icon).
- **Transport**: `adb forward` loopback tunnels (video 44001, control 44002, telemetry 44003, audio 44004, camera 44005), protocol in `protocol/protocol.md`.

Docs: `ARCHITECTURE.md`, `HARDWARE_REPORT.md`, `PIPELINE.md`, `BENCHMARKS.md`, `PROGRESS.md`, `SECURITY.md`,
`AGENTS.md`, `THIRD_PARTY_NOTICES.md`.

## Status

Feature MVP is live on a genuine extended display: the signed Virtual Display Driver is installed (1920×1200@120 extended to the right of the laptop panel), `Limitless.exe` captures the VDD output natively without letterbox (~119–120 fps presented, 0 drops), with Six Eyes telemetry, Control Deck RPCs, Hybrid mode, Limitless Island, live dual-screen benchmark board, native cursor overlay, per-display app placement (UIA-classified taskbar/Start/desktop launches and grouped taskbar thumbnails open windows on the clicked screen, own-display minimize stays put, and overlay dismissals never move apps), tablet orientation sync (rotating the tablet portrait/landscape rotates the extended VDD display to match, 1920x1200 <-> 1200x1920@120), a lean GPU footprint (~89 MB dedicated VRAM while streaming; 0 MB when stopped or in native tablet modes), Island **TABLET AUDIO** (one-tap PC audio -> tablet speakers, overriding/muting Bluetooth outputs on the PC and forcing the tablet's built-in speaker even if tablet Bluetooth is connected, restoring previous outputs, and auto-unmuting/raising a muted tablet media stream while active), and **CAMERA OVERRIDE** (tablet front camera -> Windows virtual camera "Limitless Tablet Camera", temporarily disabling the laptop webcam; toggle from Island `CAMERA` or host UI `TABLET CAM`), plus display-centered active-display-only **Win+D** (Show Desktop toggles only the display under the cursor; other displays keep their windows, exact maximized/normal geometry and foreground intact). See `PIPELINE.md` / `PROGRESS.md`.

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
