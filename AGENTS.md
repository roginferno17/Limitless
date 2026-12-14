# AGENTS.md â€” Project Limitless operating rules

Project: **Limitless** â€” premium, ultra-lightweight wired secondary display + gaming telemetry dashboard +
PC control deck for the Xiaomi Pad 5 (`dd5697a0`) driven by the ASUS TUF F15 FX507ZV4.
Tagline: *Expand beyond the limits.*

## Hard rules (never violate)

1. **Always target the tablet explicitly**: every ADB command must use `-s dd5697a0`
   (or go through our device guard that verifies serial `dd5697a0`, model `21051182G`, device `nabu`).
   **Never issue any ADB command to the Samsung S23 (`RZCX82842FV`)** â€” it is on TB4 for tethering.
2. **No rooting, no bootloader unlock, no ADB authorization bypass, no lock-screen bypass.**
3. **No Secure Boot / driver-signature-enforcement / HVCI / Defender changes.** Only signed drivers
   (the release-signed Virtual Display Driver is approved; never test-sign ours).
4. **No additional tablet debloat / package removal / permanent Android system changes** beyond what was
   done before this project (recorded in HARDWARE_REPORT.md) without explicit user permission.
5. **No software encode/decode as a silent fallback.** Hardware first; if a fallback is ever used it must be
   surfaced in logs/UI and recorded in BENCHMARKS.md.
6. **No silent 60 fps fallback.** Bitrate/quality adapts first. Frame-rate changes happen only via
   Adaptive Power Sync (AC state, intentional exception) or explicit user choice/consent.
7. **No fake metrics.** Unavailable statistics are shown as `N/A`. Never fabricate benchmarks.
8. **No public network listeners.** All sockets bind 127.0.0.1 and are reachable only through the ADB tunnel.
   Control RPCs are schema-validated; no arbitrary shell execution from the tablet.
9. **No game injection / anti-cheat interference.** Only documented Win32 APIs (`ClipCursor`, hooks owned by
   our process only while Island is expanded, synthetic pointer input, hotkeys).
10. **S23 must remain unaffected.** Do not kill adb server while tethering depends on it if avoidable; never
    run device-specific commands without `-s dd5697a0`.
11. **Documentation is part of "done"**: update `PROGRESS.md`, `BENCHMARKS.md`, `PIPELINE.md` checkbox state
    after each work session. Record verified measurements vs reported capabilities vs assumptions.

## Approved by the user (blanket approval, 2026-12-15)

- Installing the signed `VirtualDrivers/Virtual-Display-Driver` (MIT) with admin/UAC on the laptop.
- Installing the Limitless APK on `dd5697a0` via `adb install`.
- Optional PresentMon ETW helper/elevation for FPS telemetry.
- Optional ASUS ACPI/admin access for performance profiles/fan RPM (+ N/A fallback).
- Bundling/using Android platform-tools `adb.exe` (Apache-2.0).
- Optional OBS WebSocket integration for recording control.
- Benchmark/game runs on the laptop and charging tests on the tablet.
- Use of recommended route everywhere: C++20 Win32 + Direct2D, signed VDD, Kotlin custom Views + AGSL,
  NVENC + QSV evaluated, HEVC primary, 1920Ã—1200@120 default.

## Build commands

- Windows: `cmake --preset windows-x64` then `cmake --build --preset windows-x64` inside `windows/`
  (cmake lives at `C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe`; not on PATH)
- Android: `cd android && ./gradlew.bat assembleDebug` (Gradle 8.14.3 + AGP 8.13.1 + Kotlin 2.2.20 are cached).
- Host tool: `windows/build/windows-x64/tools/limitless_pattern_host.exe`.

## Files to maintain

`AGENTS.md`, `ARCHITECTURE.md`, `HARDWARE_REPORT.md`, `PIPELINE.md`, `BENCHMARKS.md`, `PROGRESS.md`,
`SECURITY.md`, `THIRD_PARTY_NOTICES.md`, `protocol/protocol.md`, `README.md`.
