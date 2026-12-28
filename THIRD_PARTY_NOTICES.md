# THIRD_PARTY_NOTICES.md

Limitless itself is the original work of this project. It uses/integrates the following third-party components:

| Component | Version / Source | License | How used |
|---|---|---|---|
| Virtual-Display-Driver (VirtualDrivers/Virtual-Display-Driver, MikeTheTech et al.) | 26.12.x, github.com/VirtualDrivers/Virtual-Display-Driver | MIT | External **release-signed** IddCx virtual display driver, installed by user-approved setup; not modified |
| FFmpeg nv-codec-headers (`nvEncodeAPI.h`, `dynlink_cuda.h`) | github.com/FFmpeg/nv-codec-headers | MIT | NVENC / CUDA driver API headers; since 2026-12-25 used only by the `limitless_pattern_host` test tool, not by `Limitless.exe` |
| NVIDIA Video Codec SDK (API definitions via nv-codec-headers) | developer.nvidia.com/video-codec-sdk | NVIDIA SDK License (headers) | Test tool only: NVENC API definitions; runtime `nvEncodeAPI64.dll` from the installed NVIDIA driver |
| Intel oneVPL / libvpl | github.com/intel/libvpl | MIT | Intel Quick Sync encoder API (dispatcher + headers) |
| PresentMon (Intel) | github.com/GameTechDev/PresentMon | MIT | ETW-based FPS/frametime telemetry (helper/service where elevation is required) |
| Android platform-tools (`adb.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`) | developer.android.com/tools/releases/platform-tools | Apache-2.0 | Device management / tunnel; embedded into packaged `dist\Limitless.exe` and extracted to `%LOCALAPPDATA%\Limitless\runtime` with its `NOTICE.txt` (source copy at `C:\Users\Vishu\platform-tools`) |
| AndroidX / Kotlin stdlib | Maven Central / Google Maven | Apache-2.0 | Android app runtime libraries |
| Geist and Geist Mono typefaces (Vercel) | github.com/vercel/geist-font | SIL Open Font License 1.1 | Bundled UI typefaces (unmodified TTF weights) in `android/app/src/main/assets/fonts`, `windows/assets/fonts` and embedded in packaged `Limitless.exe` |
| Instrument Serif typeface (Instrument / Google Fonts) | github.com/Instrument/instrument-serif | SIL Open Font License 1.1 | Bundled UI editorial title typeface (`InstrumentSerif-Regular.ttf`) in `android/app/src/main/assets/fonts` |
| LibreHardwareMonitor (optional, opt-in only) | github.com/LibreHardwareMonitor/LibreHardwareMonitor | MPL-2.0 | Optional sensor fallback; NOT used by default (kernel driver blocklist/HVCI concerns) |
| VCamSample (Simon Mourier) | github.com/smourier/VCamSample | MIT | Reference for Windows 11 Media Foundation virtual-camera media-source structure adapted into `windows/src/vcam/vcam_source.cpp` (plain WRL COM + shared-memory frames) |
| scrcpy (reference) | github.com/Genymobile/scrcpy | Apache-2.0 | Architecture/input-protocol reference only — no code copied |
| Moonlight / Sunshine (reference) | github.com/moonlight-stream, github.com/LizardByte/Sunshine | GPL-3.0 | Architecture reference only — no code copied/linked |

## Notes

- Driver binaries are not committed to this repository; `driver/` contains scripts/config only.
- License texts of dependencies shipped in binaries will be included in the installer's `licenses/` folder at Phase 11.
- All product names, trademarks belong to their respective owners.
