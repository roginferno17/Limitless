# HARDWARE_REPORT.md — verified findings

Legend: **[V]** verified by measurement on this hardware · **[R]** reported/documented capability ·
**[A]** assumption to validate.

## 1. Devices

### Tablet — Xiaomi Pad 5 (`nabu_in`) — ADB serial `dd5697a0` **[V]**
| Item | Value |
|---|---|
| Model / build | `21051182G`, Android 13, HyperOS 1.0 `V816.0.18.0.TKXINXM` |
| SoC / GPU / RAM / storage | Snapdragon 860 (SM8150-AC), Adreno 640, 6 GB LPDDR4X, 128 GB UFS (≈62 GB free) |
| Display | 11" IPS 2560×1600, modes: mode 1 = 120 Hz, mode 2 = 60 Hz; native 120 Hz active |
| Port | USB-C **2.0 only** (no DP Alt Mode), PD 3.0 sink, 33 W max from PD brick |
| Battery | 8720 mAh Li-poly; currently charging on lower Type-C (see §4) |
| Current OS tweaks (pre-project, keep) | `screen_off_timeout=600000` and `stay_on_while_plugged_in=0` (changed 2026-12-25 at the user's request; were 2147483647 and 7), animations 1.0, `wifi_scan_always_enabled=0`, `ble_scan_always_enabled=0`, `adaptive_battery_management_enabled=1`, debloated packages (FC Mobile, GPay, Assistant, Arrow Puzzle, Safety, Stremio, Contacts, GlideX, Google app, Hotword enrollment, MSA, MIUI Analytics, GetApps/discover, MTB, MiMirror, Joyose, Wellbeing, AdServices) — all restorable with `cmd package install-existing --user 0 <pkg>` |

### Laptop — ASUS TUF Gaming F15 FX507ZV4 **[V]**
| Item | Value |
|---|---|
| CPU / GPU | i7-12700H (14C/20T), Intel Iris Xe + **NVIDIA RTX 4060 Laptop** (8 GB, up to 140 W TGP), 16 GB RAM |
| OS | Windows 11 24H2 (10.0.26100) |
| Left ports (rear→front) | DC-in → RJ45 → HDMI 2.1 → **Thunderbolt 4 (upper Type-C)** → **USB-C 3.2 Gen2 DP/PD (lower Type-C)** → USB-A → audio |
| Right ports | USB-A, Kensington lock |
| Controllers | Intel PCH xHCI `PCI\VEN_8086&DEV_51ED` (USB-A ×2 + Type-C ports); Intel TB4 xHCI `DEV_461E` + USB4 host router `DEV_463E` |
| adb | `C:\Users\Vishu\platform-tools\adb.exe` (v37.0.0 / 1.0.41) |

### Phone — Samsung Galaxy S23 (`RZCX82842FV`) — **DO NOT TOUCH** **[V]**
- Occupies **upper Type-C (Thunderbolt 4)** for USB tethering (RNDIS + ADB). Tablet must stay on the lower Type-C.

## 2. Current wiring **[V]**

- Tablet → **lower Type-C** (PCH xHCI root hub `USB\ROOT_HUB30\4&3af0ece5&0&0`, port #5 / `HS05`), C-to-C cable.
- S23 → upper Type-C (Thunderbolt 4). Internal devices on PCH root hub: keyboard/touchpad HS01, webcam HS07, Bluetooth HS10.

## 3. USB link & throughput **[V]**

- Negociated speed: **USB 2.0 High-Speed (480 Mbps)** — Windows hub IOCTL `speed=2`, `bcdUSB=2.00`, bulk endpoint 512 B, direct to root hub (no hub).
- 256 MB random-data benchmarks (`/data/local/tmp`):
  - `adb push` host→device: **30.4 MB/s** (243 Mbps)
  - `adb pull` device→host: **35.7 MB/s** (286 Mbps)
  - `adb forward` TCP tunnel host→device: **32.9 MB/s** (263 Mbps) ← design budget
  - 64 MB re-checks via Type-C: 31.1–31.9 MB/s
  - `adb exec-out` shell stream: 11.6 MB/s (protocol overhead, not used for video)
- Zero-filled push reports ~936 MB/s because adb 37 compresses zeros — never use zeros to measure link speed.

## 4. Power / charging **[V]**

| Port | Negotiated | Result |
|---|---|---|
| USB-A port | SDP 500 mA @ 5 V = 2.5 W | trickle; tablet discharges under load |
| **lower Type-C (current)** | `AC powered: true`, 3.0 A @ 5 V = **15 W** | charge counter rising while screen on: 712→733→782→799 mAh (6%→8%) → 1.78 Ah / 20% during idle |
| Upper TB4 | occupied by S23 | n/a |
| Wall brick | Xiaomi PD brick 22.5–33 W | use for fast top-ups; 33 W requires higher-voltage PD which laptop ports do not source |

- Laptop USB-C/TB4 ports source 5 V only (≤3 A = 15 W). 15 W ≫ estimated 5–7 W 120 Hz stream draw → net-positive charging expected **[R/A]** (must be validated under sustained load in Phase 1).

## 5. Video capabilities

### Tablet decoders **[R]** (from `/vendor/etc/media_codecs_c2.xml`)
- `c2.qti.hevc.decoder` (HEVC) and `c2.qti.avc.decoder` (H.264):
  - max picture 4096×4096; blocks/s 1–3,916,800; bitrate **1–220 Mbps**; frame-rate 1–480; 16 concurrent instances
  - performance points: 4096×2304@60, 4096×2160@96, **3840×2160@120**, 1920×1088@480
  - 2560×1600@120 uses 160×100×120 = 1,920,000 blocks/s (49% of limit) **[V arithmetic]**
- **No hardware AV1 decoder** → HEVC Main primary, H.264 fallback.
- Real sustained decoder performance/latency/thermal behaviour: **unverified** → Phase 1.

### Encoders (laptop) **[R]**
- NVIDIA NVENC on RTX 4060 (Ada): HEVC/H.264/AV1; `nvEncodeAPI64.dll` present in `System32`.
- Intel Iris Xe Quick Sync (oneVPL, `libmfx*` DLLs present); Media Foundation "Intel Quick Sync Video H.264 Encoder MFT" (`CLSID {4be8d3c0-0515-4a37-ad55-e4bae19af471}`) verified in Session 48 at 1920x1080@60 H.264 (~10 Mbps CBR, ~26-30 ms E2E) for USB2 Auto Lite without dGPU use.

### Tablet panel **[V]**
- `settings system peak_refresh_rate=120`, `secure miui_refresh_rate=120`, `mCurrentFocus` launcher at 120 Hz mode 1.
- Surface-level 120 Hz request (`Surface.setFrameRate`/`preferredDisplayModeId`) behaviour under HyperOS: to verify in Phase 1.

## 6. Environment

- VS 2022 BuildTools, MSVC 14.44.35207, CMake, Ninja, Windows SDK 10.0.26100 (no WDK — not needed).
- JDK 21 (Eclipse Adoptium), Android SDK at `C:\Android\sdk` (platforms 34/35/36, build-tools 34/35/36).
- Gradle caches: AGP 8.13.1, Kotlin 2.2.20, Gradle 8.14.3-all present → offline-capable build.
- Git 2.54, Python 3.12.10, Node, .NET present. No ffmpeg installed. Shell is **not elevated** (UAC needed for VDD install).

## 7. Assumptions to validate

| ID | Assumption | Validation |
|---|---|---|
| A1 | 2560×1600@120 & 1920×1200@120 HEVC decode sustained at <1% drops | Phase 1 |
| A2 | HyperOS keeps the Android surface at 120 Hz while streaming | Phase 1 |
| A3 | Battery charge counter stays flat/rising during 120 fps decode at 15 W | Phase 1 soak |
| A4 | Signed VDD exposes custom modes 1920×1200@120 & 2560×1600@120 and works with Advanced Optimus | Phase 3 |
| A5 | DXGI Desktop Duplication works on the VDD output; else WGC | Phase 2/3 |
| A6 | PresentMon ETW works without elevation via helper; else N/A | Phase 6 |
| A7 | ASUS ACPI performance/fan interface available | Phase 7 |

## 8. Phase 1 verified findings (2026-12-15, see BENCHMARKS.md §2)

- **Active decoder entry points on this HyperOS build [V]:** `c2.qti.hevc.decoder`/`c2.qti.avc.decoder` fail
  `createByCodecName` with `NAME_NOT_FOUND` (after ~8 s stall). Working hardware codecs: **`OMX.qcom.video.decoder.hevc`**
  and `OMX.qcom.video.decoder.avc` (Qualcomm hardware; `KEY_LOW_LATENCY` accepted). Output format reports BT.709
  limited range, stride 1920/slice-height 1216 for 1920×1200.
- **HEVC 1920×1200@120 HEVC [V]:** sustained 120 fps, 0 drops, decode avg 6.4 ms, clock-synced decode-complete E2E
  **11.2 ms** at 56.9 Mbps with decoder thread at `URGENT_DISPLAY` (24.6 ms / 8.0 ms at default priority). 25 Mbps:
  12.1 ms E2E. Above ~80 Mbps actual bitrate decode exceeds 8.33 ms/frame → latency accumulates (200 Mbps target
  not sustainable). Codec `VideoInfo` confirms 100 % render (e.g. 2370/2370).
- **HEVC 2560×1600@120 [V]:** borderline. With URGENT_DISPLAY ~118–120 fps average at 60 Mbps (decode 8.9 ms,
  0 drops) but latency drifts ~10 ms/s as backlog sits in socket/adb buffers; at ~110–120 Mbps only ~110 fps
  (decode 9.8 ms). Not yet a reliable 120 fps mode — needs credit-based host pacing + decoder path tuning.
- **H.264 1920×1200@120 60 Mbps [V]:** ~116–117 fps sustained (decode 7.5–10 ms) → slower than HEVC; fallback only.
- **Panel** stays in active mode 1 (120 Hz) during streaming; SurfaceFlinger latency ring shows 8.33 ms cadence [V].
- **Power while streaming [V]:** charging continued during ~15 min of repeated 120 fps runs: battery 20 % → 46 %,
  charge counter 1.78 → 3.94 Ah, battery 28.7 °C, 2.55–3.0 A @ 5 V.
- **`OnFrameRenderedListener` [V]:** fires for only ~65–80 % of rendered frames on this OMX codec — do not use it
  as the presentation counter; count `releaseOutputBuffer(true)` and cross-check codec `VideoInfo` render counts.
- **MIUI "Install via USB" [V]:** blocked until the toggle was enabled in Developer options; enabling required an
  active internet connection (toast "Connect to the network and try again" → "Couldn't allow, check your network
  connection"). Done with the tablet on a temporary laptop hotspot (internet via S23 tethering); the toggle is now
  ON and `adb install` works. Hotspot was stopped and the saved hotspot Wi-Fi network forgotten afterwards.
