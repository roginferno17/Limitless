# Limitless

**Expand beyond the limits.**

A wired 120 Hz secondary display, native Six Eyes gaming telemetry dashboard, Control Deck and Hybrid mode for the
Xiaomi Pad 5 (Snapdragon 860) driven by an ASUS TUF F15 (i7-12700H + RTX 4060) over USB 2.0 / ADB.

- **Windows host**: C++20, Win32, Direct2D/DirectWrite UI, D3D11 capture + NVENC/Quick Sync HEVC encode.
- **Android app**: Kotlin, custom Views + AGSL glass UI, MediaCodec hardware decode to SurfaceView at 120 Hz.
- **Virtual display**: release-signed IddCx Virtual Display Driver (MIT) — genuine Windows extended display.
- **Transport**: `adb forward` loopback tunnels (video 44001, control 44002, telemetry 44003), protocol in `protocol/protocol.md`.

Docs: `ARCHITECTURE.md`, `HARDWARE_REPORT.md`, `PIPELINE.md`, `BENCHMARKS.md`, `PROGRESS.md`, `SECURITY.md`,
`AGENTS.md`, `THIRD_PARTY_NOTICES.md`.

## Status

Phase 0 complete. Phase 1 (120 fps decoder + USB proof) in progress. See `PIPELINE.md` / `PROGRESS.md`.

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
