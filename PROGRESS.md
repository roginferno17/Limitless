# PROGRESS.md — work log

## 2026-12-26 - Apps no longer open on the tablet screen when there is no tablet (fix pipeline step 4)

- The user shut the laptop down with Brave open on the tablet; afterwards it could not be reached. The step 4 fix did not cover this. The log at 05:42 says `window rescue (host exit): moved 0 window(s)`: Windows closes the apps during shutdown too, so none were left to move. The virtual screen stayed on, and Brave and Chrome opened on it after the restart.
- The virtual screen is now on only while a tablet is connected (`host/tablet_screen.inl`). It goes off when the tablet stays away, on disconnect (window button and tray), on exit and on shutdown. Windows saves only the layout without it, so it also starts off after a crash or an empty battery.
- Fixed a crash found on the way: if the screen disappeared during a stream, the encoder used a released graphics context.
- If Windows drops the screen while the tablet is connected, it comes back after about 2 seconds. Windows put back out of sight after the switch-off are moved too.
- Tested with a stand-in tablet and normal, maximized and minimized test windows: startup with the screen left on, a simulated shutdown message, a short drop (nothing moved), a lasting loss, reconnecting, and Windows dropping the screen. All test windows ended on the laptop.
- Not verified: the real tablet, a real shutdown, and sleep. If Limitless crashes, the screen stays on until Limitless or the laptop restarts. Previous build: `windows/build/previous/Limitless-before-screen-off.exe`.

## 2026-12-26 - Tablet taskbar works beside Genshin, tested on the real game (fix pipeline step 7)

- While a game that minimizes without focus is in front, a finger tap on a tablet taskbar button is no longer passed to Explorer. `host/taskbar_taps.inl` reads which app the button belongs to and shows, hides or starts it on the tablet without taking focus.
- Root cause of the remaining minimizes: a window can stay the active one of its own thread after Windows refused it the focus. Restoring it then takes the focus even with `SW_SHOWNOACTIVATE`. Measured with a test window beside the real game: every restore in that state lost focus, except when the window was hidden first (2 of 2 kept). `dropOwnActivation` does that.
- Windows are kept inside the tablet screen, so nothing hangs over the game. Spotify cannot be shorter than the tablet screen, so it covers part of the taskbar area or sits behind it.
- Verified with `adb` taps on the tablet and Genshin Impact in front. Final build, 7 of 7 without focus loss: start Explorer, hide it, restore it, restore Brave, restore Spotify, tap inside Spotify, tap the desktop. Build before it (only window positioning differs): 3 of 3 restores forced into the bad state, 3 of 3 Explorer starts.
- Limits during such a game: Start, Search, the tray, a long press on the taskbar and the desktop do nothing, because they need the focus. Not verified: a mouse click on the tablet with Genshin in front (the game holds the mouse), starting apps other than Explorer, other games.
- The `Genshin Borderless` shortcut below is no longer needed and was never tested. Previous build: `windows/build/previous/Limitless-taskbar-taps-v2.exe`.

## 2026-12-26 - Tablet input during games no longer blocked (fix pipeline step 7)

- The user rejected the desktop guard below because it disabled the tablet desktop and taskbar. It is removed.
- Taskbar app buttons offer no UI Automation press action, and Start, Search and typing need focus, so focus must be allowed to leave the game. Games that survive that need no protection.
- `watchFullscreenFocusLoss` (`host/touch.inl`) learns whether the current fullscreen app minimizes without focus. If it stays open, tablet input is fully normal; if it minimizes, the focus shield stays. Three-finger Show Desktop is ignored for both.
- Measured in the live app. Stand-in that stays open: 7 of 7 clicks (app, desktop, taskbar) worked with focus and it never minimized. Stand-in that minimizes: 3 of 3 app clicks left it in front; desktop clicks still minimize it. A stand-in misread once as "stays open" was minimized by one click, then learned correctly.
- Genshin Impact runs elevated, so Limitless cannot change its window. Desktop shortcut `Genshin Borderless` starts it with `-screen-fullscreen 0 -screen-width 1920 -screen-height 1080 -popupwindow`. Not verified: that shortcut, and finger touch with this build.

## 2026-12-26 - Tablet desktop and taskbar clicks still minimized Genshin (fix pipeline step 7)

- With the mouse guard running, Genshin still minimized. Tested in the live app with a stand-in game: clicks on a Chromium window and on an empty taskbar spot kept the game in front; clicks on the desktop (2 of 2) and on taskbar buttons (2 of 2) did not, because Explorer takes focus itself.
- `desktopGuardThread` (`host/tablet_windows.inl`) covers the tablet desktop, below all apps, and the taskbar with two invisible non-activating windows while a fullscreen app is in front on the laptop. No hook is used.
- Installed at 00:01 with Genshin in front: it kept focus through the restart, and the guard was the window under all four desktop and taskbar points checked. Previous build: `windows/build/previous/Limitless-before-desktop-guard.exe`.
- Limit: tablet desktop icons and taskbar do nothing during a fullscreen game. Not verified: a real click with Genshin in front, touch on the guard, CPU cost.

## 2026-12-25 - Mouse clicks on the tablet minimized fullscreen games (fix pipeline step 7)

- The user reported Genshin Impact still minimizing. The log since the 18:48 start had no touch entries, so the presses were mouse clicks; the step 7 guard only covered touch.
- `mouseShieldReport` (pointer thread) and `mouseShieldTickLocked` (touch thread) in `host/touch.inl` extend the guard to the window under the mouse. The mark is removed as soon as the fullscreen app is no longer in front.
- Measured with a stand-in game that minimizes on focus loss: without the mark, one click on a plain window or on Minecraft took focus; with it, the game kept focus. The guard code itself, compiled into a test program, kept the game in front for a plain window, delivered its clicks, and removed the mark afterwards.
- Installed to `dist` and restarted at 23:55; the tablet stream came back at 120 fps. Previous build: `windows/build/previous/Limitless-before-mouse-guard.exe`. Not verified: a real click in the full app, browsers, the tablet taskbar, Genshin Impact itself.

## 2026-12-25 — Strip of the laptop screen on the tablet

- Cause: Minecraft's fullscreen window was 9 px larger than the laptop screen on every side (-9,-9 to 1929,1089), so its left edge covered the tablet's right edge.
- `fitFullscreenOverhang` (`host/tablet_windows.inl`) resizes a foreground fullscreen window that overhangs its screen by up to 32 px. It tries at most three times in a row and only runs in Display mode.
- Verified: Minecraft accepted the exact size when set by hand and kept it for the 10 s watched. The built-in version corrected a test window of the same size twice; it has not yet run on Minecraft itself.

## 2026-12-25 — Rest of the fix pipeline (steps 3, 4, 7-13 and 15-19)

Tablet app 0.4.18 (versionCode 30). Installed on `dd5697a0` by the packaged build. Most checks
used a stand-in tablet, a laptop program speaking the same protocol, plus test windows. No real game was run.

On the real tablet: a tap, swipe and long press (`adb shell input`) during a fullscreen test window left its focus alone;
Light ran at 60 fps with touch, no Island, and Back opening the controls; Smooth returned; quitting Limitless minimized the
tablet window onto the laptop; the idle Island drew about 32 frames a second.

- Scrolling (3): stays on the screen under the pointer or finger.
- Disconnect (4): tablet windows are minimized onto the laptop after a lasting loss, not after a short glitch, and stay there. The display lock is released when the tablet is lost.
- Touch during a game (7): a fullscreen test window kept focus and saw no input from tablet taps, swipes, long presses and multi-finger gestures. With the pointer locked to the laptop it did not move (three runs).
- Pointer (8): one pointer in all six cases, decided from what desktop capture reports.
- Game speed (9): see `BENCHMARKS.md`.
- Modes (10, 11): Smooth and Light replace the three profiles, USB2 Auto Lite and the 60 fps Power Sync choice. Simulated battery forced Light and ignored a request for Smooth; Smooth returned afterwards.
- Weak link (12): bitrate falls first and recovers. The first version sank to 10 Mbps on the real tablet, whose few late frames do not depend on bitrate; a small step down is now a trial that is undone unless it helps. The Intel encoder needed unconstrained VBR, because it refuses bitrate changes in CBR.
- Mouse hook (13): runs on its own thread, with a second thread for sending.
- Background work (15): slower pointer loop at rest, longer capture wait on a still picture, idle Island at about 30 redraws a second.
- Removed (16, 17): weather, NVML and CPU temperature queries; NVENC route; software H.264 fallback; old touch engine; unused leftovers. If Intel encoding is unavailable, streaming now reports an error.
- Split (18): `limitless.cpp` plus 19 parts in `host/`; compiled code identical.

Wallpaper Engine used 70% of the Intel GPU and cut a moving picture on the tablet from about 95 to 65 fps.

Still open: real games, a real cable or charger unplug, and real multi-finger gestures.

## 2026-12-25 — Batch of small fixes (fix pipeline steps 2, 5, 6 and 14)

Tablet app 0.4.17 (versionCode 29), installed on `dd5697a0` by the packaged build.

Tested on the real devices:
- Taskbar: the Session 63 code that moved a laptop app to the tablet is gone. A minimized laptop window, tapped twice on the tablet taskbar, opened at its old place on the laptop and then minimized.
- Shortcuts: only Lock Laptop, Lock Tablet and Lock Display Under Cursor remain. The first two were tested with simulated keys and the third by its action message, not by pressing the bracket keys. `Ctrl+Alt+L` is free for other apps. The Island shortcut and Keybind mode are gone. Settings rows no longer overlap.
- Immersive: the host had no handler, and the tablet cleared the state on every telemetry packet. Both fixed. On hides the tablet taskbar and extends the work area from 1104 to 1200 rows; off restores both.
- Screen Off no longer leaves the tablet black after the connection drops (tested by closing the host).
- Island brightness stops at 5%, enforced where brightness is applied (tested by dragging, not with the wheel).
- Tablet timeout is 600000 ms and stay-awake-while-charging is 0, both read back. The Limitless window still holds its keep-screen-on flag. The full 10-minute wait was not timed.

Changed but not tested:
- Lock screen and admin prompts: capture now waits for the desktop to come back instead of giving up after two tries.
- Reconnect slows from 4 s to 10 s, then 30 s, while no tablet answers. Any USB change makes it quick again. Repeated identical errors are logged once.
- Two or more laptop webcams are restored separately after a crash. The webcam shows black, not purple, before the first picture.
- A failed sound capture no longer releases its client twice.
- Touch setup is retried on a later first touch instead of staying off until restart.
- The Island mixer closes when music starts. Music bars and bass rest flat without sound data. The Snip button no longer lights up with Immersive.
- Reset Defaults asks before deleting custom Island pictures.
- The app-name cache now works (it looked names up in one table and stored them in another).

## 2026-12-25 — Touch inertia, double tap and still fingers (fix pipeline step 1b)

- Cause: lifts were injected as `INRANGE | INCONTACT | UP`. Windows accepted the call but ignored the lift, then timed the contact out 500 ms after the last sample. Lift speed was therefore 0 and no inertia started. Lifts now use `POINTER_FLAG_UP` alone.
- Each injected frame now lists every finger that is down, and resting fingers are refreshed about every 0.1 s. Before, a still finger was cancelled after 500 ms.
- Measured with `adb shell input swipe` (250 ms) and a test window, before and after: last sample to lift 500 ms, now at most 11 ms; lift speed 0, now 2.3-2.4 px/ms; glide after lift 0 px, now 606-731 px over 616-684 ms (three swipes). Two double taps in an app without touch support registered as single clicks before and as double clicks now. A finger resting 1.2 s mid-swipe stays one swipe.
- Two fingers: replaying the old and new frame formats into a test window showed the old one cancelling the still finger and the new one tracking both. Not run through the app: the tablet refuses simulated multi-touch. Real pinch is not verified.
- Not measured: delay from finger to picture. A swipe still starts only after about 3 dip of movement, which separates it from taps and multi-finger gestures.

## 2026-12-25 — Tablet touches landing on the laptop (fix pipeline step 1)

- Cause, measured with a test window over both displays: `InjectSyntheticPointerInput` positions are relative to the virtual-screen origin. With the tablet left of the laptop (origin -1920,0), uncorrected taps meant for x=-1620, -960 and -320 all landed at x=1919 on the laptop. Subtracting the origin placed all four test taps exactly.
- `makeSyntheticTouchEx` in `limitless.cpp` now subtracts `SM_XVIRTUALSCREEN` / `SM_YVIRTUALSCREEN`. All native touch paths go through it.
- Verified on `dd5697a0` with the packaged build and `adb shell input`: in the second run, four taps and two drags all landed on the tablet display with matching down and up events. In the first run the test window missed one up and one down event; this did not recur and is unexplained. A long-press right-clicked in the right place.
- The user confirmed that touch works. Not verified: the tablet on the right (origin 0,0, where the conversion changes nothing). The Android app is unchanged.
- Restoring the laptop pointer after a touch was built, tested and committed (`bcbcadb`), then removed because the user prefers the pointer to disappear. For reference: `SetCursorPos` and a zero-length `SendInput` move do not bring it back, a real 1 px move does, and an app without touch support moves the pointer about 0.5 s after a tap.
- A double tap reached an app without touch support as one click, with and without the pointer change. Fixed in step 1b above.

## 2026-12-20 — Deck profile clicks from the PC mouse

- Reproduced the reported click failure while Fluidity encoded 1600×1000 from a 1920×1200 Windows virtual desktop. The cursor was scaled into stream coordinates, but Deck button events used desktop pixels. Both now use the same mapping.
- The Island closes when switching modes. PC mouse presses outside an open Island route to the Deck for the full gesture, even if the pointer crosses the Island before release. No streaming or pacing code changed.

## 2026-12-20 — Applied profile confirmation and native drag recovery

- Read the running host and tablet logs from the reported session. Both Deck commands arrived. Quality was saved last and the subsequent Display session decoded the intended 1920×1200 at 60 fps. The old picker saved profile choices until Display reopened.
- On AC, tapping a Deck profile now opens Display after the PC accepts the choice. The tablet then shows the active profile and encoder settings once the first decoder handoff is acknowledged. On battery, a tap saves the plugged-in choice while USB2 Lite stays active. A changed profile that fails to get a tablet acknowledgment rolls back to the last acknowledged profile.
- Desktop Duplication now consumes bounded pointer-only notifications so they cannot use a full video capture slot. The host checks the actual move/size loop and recent separate-pointer metadata before suppressing the tablet cursor. A bounded retry allows slightly late decoder credits to arrive within the same 120 Hz slot without changing queue capacity.
- Archived the previous build, APK, registry settings, and source diff in %TEMP%\limitless-live-followup-20261220-204238. Verified Quality and Fluidity end to end through the tablet picker and used a monitor-guarded native title-bar drag test for cadence.

## 2026-12-20 — Intel streaming recovery and manual Deck profiles

- Audited the accumulated Intel streaming diffs against the December 18 Intel measurements and the December 19–20 work log. The shipped SDR path wrote into the MFT allocator directly, used an asynchronous callback tied to the encoder owner's lifetime, and operated with reduced credits and a discard-before-presentation decoder. Restored pooled D3D11 inputs, counted Media Foundation input requests, bounded polling, ordered tablet release, and six stream credits at 120 fps and five at 60 fps, with four during startup.
- Submit fresh desktop captures on the selected frame grid. Filter pointer-only DXGI updates after priming and send a low-rate keepalive for static content. Gate mixer and sensor queries on visible controls and use normal thread priority for the manual profiles and Lite. Keep the HDR10 path and provide an opt-in native SDR surface for the composition comparison. SDR now latches the previous MediaCodec buffer before releasing its successor. The same-stage GL count rose from roughly 94–103 to 119–120 images/s with the final credit setting during isolated motion.
- The Deck saves one choice and applies it on return to Display. Fluidity scales the encoded picture on Intel while preserving Windows monitor geometry. The Deck shows the last encoded dimensions, target frame rate, target bitrate, and measured video rate. Encoder startup rollback uses the previous working profile, and bitrate rejection restores the previous bitrate or surfaces a recovery error.
- Saved the original Windows build, APK, registry settings, worktree diff, and untracked source assets in %TEMP%\limitless-before-recovery-20261220-195635. The old debug APK supports a targeted downgrade with adb -s dd5697a0 install -r -d tablet.apk.

## 2026-12-20 — Zero-Copy Direct VPOV, Event-Driven MFT & Android Latest-Frame Latching

- Executed the approved tablet smoothness & low-overhead performance plan across Windows (`windows/src/app/limitless.cpp`) and Android (`VideoDecoder.kt`, `VideoGlView.kt`):
  - **Zero-Copy Direct `VideoProcessorBlt` → MFT Surface (`limitless.cpp`)**: Added `D3D11_BIND_RENDER_TARGET` to `gpuSamples` (`InitializeSampleAllocatorEx` with automatic fallback) and cached `ID3D11VideoProcessorOutputView` handles (`Capture::takeGpuDirect`), writing `VideoProcessorBlt` directly into the encoder's `IMFSample` surface (`acquireGpuSample` / `submitGpuSample`) without an intermediate `nv12Tex` → `CopySubresourceRegion` copy on SDR GPU capture.
  - **Event-Driven MFT Wakeups (`limitless.cpp`)**: Added `MediaFoundationEncoder::MftEventCb` (`IMFAsyncCallback::BeginGetEvent` → Win32 `mftEvent` handle) and `WaitForMultipleObjects({mftEvent, hPace})` in `streamWorkerThreadIntel`, replacing blind `1.5 ms` timer polling while tightening `kCreditCap = 4` (`kPrimeCap = 3`) and sizing `CODECAPI_AVEncCommonBufferSize` to `bitrate / 16` (`>= 262144`).
  - **Cursor Idle Fast-Path (`limitless.cpp`)**: Cached cursor position and foreground window in `cursorSenderThread()` to skip redundant `GetCursorInfo()` calls when stationary.
  - **Android Latest-Frame Presentation (`VideoDecoder.kt`)**: Updated `VideoDecoder.releaseNextFrame()` to drain stale queued output buffers (`releaseOutputBuffer(oldIdx, false)`) and present only the newest frame per 120 Hz vsync, with tighter caps (`QUEUE_CAP = 2`, `MAX_IN_FLIGHT = 4`) alongside `VideoGlView`'s `THREAD_PRIORITY_URGENT_DISPLAY` GL thread.
  - **Verified Live (`dd5697a0` + `\\.\DISPLAY9`)**: Packaged via `windows/package.ps1` (`dist/Limitless.exe`, 17.68 MB), installed APK on `dd5697a0`, confirmed direct MFT VPOV active (zero fallback), `grab ~0.49–0.86 ms`, `Idle CPU% 1.59%` / `Active CPU% 1.72%`, and zero `AndroidRuntime:E` / `LimitlessDec:W` errors.

## 2026-12-19 — Low-Overhead 120 Hz Capture/Encode Pipeline & Power-Throttling Fix

- Eliminated DWM/iGPU contention and tray timer-throttling bottlenecks in `windows/src/app/limitless.cpp`:
  - **Windows 11 Tray Timer-Coalescing Fix (`wWinMain`)**: Cleared `PROCESS_POWER_THROTTLING_EXECUTION_SPEED` and `PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION` via `SetProcessInformation` so minimizing to the system tray never drops `timeBeginPeriod(1)` / waitable timers to 15.6 ms (64 Hz).
  - **Batched D3D11 Capture -> Encode (`Capture::takeGpu`, `MediaFoundationEncoder::submitFrame`)**: Removed redundant per-frame `ctx->Flush()` calls inside `takeGpu()` so `VideoProcessorBlt` / HLSL shaders batch with `CopySubresourceRegion` into a single flush on submit, cutting `grab` time from `~1.3 ms` to `~0.6–0.9 ms` and reducing Intel Iris Xe contention with DWM/games.
  - **Decoupled 120 Hz Scheduling & QSV Speed (`streamWorkerThreadIntel`, `configureCodecApi`)**: Set `CODECAPI_AVEncCommonQualityVsSpeed = 0` (keeping `eAVScenarioInfo_VideoConference`, which outperformed `DisplayRemoting` in live A/B testing), fixed `advanceSchedule()` positive phase drift, decoupled `takeGpu()` + `submitFrame()` from waiting an extra 8.33 ms tick when `METransformNeedInput` arrives, and reduced static-desktop keepalive from 30 FPS to ~4 FPS (`keepaliveDiv = 30` after 250 ms idle) so gaming on the primary display incurs minimal background GPU/USB load.
  - **Verified Live (`dd5697a0` + `\\.\DISPLAY9`)**: `Limitless.exe` CPU measured `1.4–1.7%` idle / `~2.1%` active (`grab ~0.62–0.97 ms`), with active `sentFps` boosted from `~50–60 FPS` to `75–78 FPS` even while `wallpaper64` consumed `79%` of Intel Iris Xe 3D GPU.

## 2026-12-19 — Tablet Display Side Setting (`LEFT` / `RIGHT`) & Left-Side VDD Positioning

- Added **Left / Right 2nd Display Side** support in `windows/src/app/limitless.cpp`:
  - **Settings UI & Persistence**: Added `TABLET DISPLAY SIDE` (`LEFT` / `RIGHT`) row (`kBtnTabletSideLeft` / `kBtnTabletSideRight`) persisted in `HKCU\Software\Limitless\tabletSide` (`0` = Right, `1` = Left; reset to `0` on `Reset Defaults`).
  - **VDD Positioning (`primaryDesktopRect`, `vddApplySidePosition`, `vddModeMatches`, `vddApplyDisplayMode`)**: Computes target `dmPosition.x` flush against the primary laptop display (`pri.left - width` for Left, `pri.right` for Right) on every side toggle, resolution switch, orientation change, and power-sync update—eliminating cursor gaps or primary overlap when the tablet is on the left (`dmPosition.x < 0`).
  - **Cursor & Display Rect Sync (`cursorSenderThread`)**: Refreshes `tabletRect` and `g_app.tabletScreenRect` periodically even while `uiMode == 0` so pointer forwarding, `ClipCursor` Display Lock, and Limitless Island remain aligned with negative virtual-screen X coordinates.
  - **Build**: Compiled cleanly via `windows/package.ps1` (`dist/Limitless.exe`, 17.67 MB).

## 2026-12-19 — End-to-End 10-bit HDR10 Pipeline & Seamless SDR↔HDR Hot-Switch

- Added full **10-bit HDR10 (`Main10` / `P010` / `BT.2020` / `ST.2084 PQ`)** streaming and seamless SDR ↔ HDR switching across Windows (`windows/src/app/limitless.cpp`) and Android (`Proto.kt`, `State.kt`, `VideoDecoder.kt`, `MainActivity.kt`):
  - **Windows Capture (`limitless.cpp`)**: Upgraded DXGI Desktop Duplication to `IDXGIOutput5::DuplicateOutput1` accepting `{DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM}` (`IDXGIOutput6::GetDesc1` initial color-space detection + live per-frame `texDesc.Format` change detection). Added D3D11 HLSL pixel shaders (`d3dcompiler_47.dll`) converting `scRGB FP16` / `RGB10 PQ` directly to `DXGI_FORMAT_P010` (`BT.2020 ST.2084` limited-range 10-bit Y/UV RTVs) on Intel Iris Xe GPU, plus CPU tone-mapped `convertHdrToNv12` fallback when GPU path is off.
  - **Windows Encoder (`limitless.cpp`)**: Extended `MediaFoundationEncoder` with `MFVideoFormat_P010` + `eAVEncH265VProfile_Main_420_10` (`BT.2020` + `MFVideoTransFunc_2084`); updated `streamWorkerThreadIntel()` to hot-rebind `Capture` + `MediaFoundationEncoder` in-place on `cap.generation != captureGeneration` (removing the old worker-abort `break`) and signal `FLAG_HDR10 = 4` on `VFRAME` headers.
  - **Android HDR10 Decoder & Display (`VideoDecoder.kt`, `MainActivity.kt`)**: Detects `Proto.FLAG_HDR10` changes, resets and reconfigures `OMX.qcom.video.decoder.hevc` with `COLOR_STANDARD_BT2020` / `COLOR_TRANSFER_ST2084` / `COLOR_RANGE_LIMITED`, sets `ActivityInfo.COLOR_MODE_HDR`, and presents directly through a lockstep `Choreographer`-paced `SurfaceView` (`hdrSurfaceView`) under `CursorView` (with automatic SDR `VideoGlView` restoration on SDR switch or disconnect).
  - **Verified Live (`dd5697a0` + `\\.\DISPLAY9`)**: Toggling Windows HDR ON (`bpc=10`) switched capture to `GPU P010 HDR10 path enabled`, rebound `Intel capture/encoder rebound (HDR10 Main10 P010)`, and decoded live on `OMX.qcom.video.decoder.hevc` at `2560x1600 hdr10=true` (`color-format=2141391881`, `color-standard=6`, `color-transfer=6`, `hdr-static-info` present) with zero glitches or `AndroidRuntime:E` errors, then cleanly rebound back to `SDR NV12` when HDR was turned off.

## 2026-12-18 — Battery USB2 Lite 1920×1200@60, bitrate persistence/re-init, & minimal UI cleanup

- Added the **6-section Idle Hero Card** and **downward-expanding Per-App Audio Mixer** inside Limitless Island (`DitherMusicHero.kt`, `IslandView.kt`, `MainActivity.kt`, `Icons.kt`, `PcTelemetry.kt`, `State.kt`, `limitless.cpp`):
  - **Usable-Area 3×2 Grid (`[26..436] × [26..308.28]`)**: Leaves the right-hand overlay zone completely unobstructed while showing:
    - **Upper row (`CPU`, `GPU`, `Weather`)**: Real EC CPU temperature via ASUS `\\.\ATKACPI` `DSTS(0x00120094)` (non-admin, `N/A` if unsupported), NVML GPU temperature (`N/A` if unavailable), and live outdoor Weather via cached async `wttr.in` lookup (`tempC`, short condition label, and procedural vector condition glyphs).
    - **Lower row (3 interactive buttons, static on hover with pointing-hand cursor)**:
      1. **Screen Off (`Icons.MOON`)**: Blacks out the entire tablet screen (`blackoutView` `#FF000000` + `screenBrightness = 0.0f` + paused GL swaps while keeping USB/control/audio alive); first tap or PC mouse click anywhere on the tablet screen (`T_SCREEN_OFF_STATE = 110` -> `MouseHookProc` swallow + `T_SCREEN_OFF_WAKE = 27`, or `dispatchTouchEvent` for direct/OTG mouse) only wakes the screen without registering a click underneath.
      2. **Touch Lock (`Icons.HAND`)**: Disables all physical finger/digitizer touch input across the Limitless Android app (`MainActivity.dispatchTouchEvent`) until clicked again via the PC cursor (or disconnected).
      3. **Per-Application Audio Mixer (`Icons.MIXER`)**: Spring-expands the Limitless Island downward cleanly below the fixed top base chrome (`basePanelRectInto`) with 1 horizontal slider + mute toggle strip per Windows Volume Mixer session (including `System Sounds` via `IsSystemSoundsSession()` and idle `AudioSessionStateInactive` apps, dynamically resizing height as session count changes; unexpands when clicked again or when Island collapses/resets).
- Replaced the temporary draft and built the full Swarm-designed **Dither Music Player** + **4-tier Spotify Album Cover & Audio Spectrum Pipeline** across Windows (`windows/src/app/limitless.cpp`, `windows/CMakeLists.txt`) and Android (`DitherMusicHero.kt`, `IslandView.kt`, `MainActivity.kt`, `ControlChannel.kt`, `Proto.kt`, `Theme.kt`, `THIRD_PARTY_NOTICES.md`):
  - **Windows 4-tier Spotify Cover & Timeline (`limitless.cpp`)**:
    - Diagnosed via live WinRT SMTC probe that Spotify Desktop (`SpotifyAB.SpotifyMusic`) often returns `Thumbnail() == NULL` and freezes `TimelineProperties().Position()` between intermittent syncs.
    - Implemented 4-tier cover pipeline: (1) 24-entry LRU cache (`title|artist|album`), (2) EOF-looping SMTC `DataReader` + WIC `<=512px` JPEG normalization, (3) non-blocking outbound HTTPS `WinHTTP` iTunes Search fallback (`itunes.apple.com/search`) scored by title/artist/album, and (4) explicit clear when unavailable.
    - Added SMTC session event subscriptions + wakeup event (`g_spotifyWakeEv`), `LastUpdatedTime()` timeline interpolation with sub-second tenths (`T_SPOTIFY_MEDIA` `p[6]=playbackState 0/1/2`, `p[7]=posTenths`), UTF-8 safe string truncation, chroma/WCAG-luminance-bounded `extractAlbumGradient`, and Spotify-PID-isolated Windows 11 Process Loopback FFT (`T_SPOTIFY_SPECTRUM = 26`, 24 log bands + bass at ~30 Hz ONLY when Island is expanded and playing; falls back to `IAudioMeterInformation`).
  - **Android Dither Music Player over Static Song Bubble Gradient (`DitherMusicHero.kt`, `IslandView.kt`)**:
    - Composites API 33+ AGSL `RuntimeShader` 8×8 ordered Bayer dithering (`DITHER_CELL = 5.0`, `vMask` `0% -> 70%`, top-anchored `coverUv`, `1.28×` saturation boost, `800ms` radial dissolve from artwork center, `650ms` Play/Pause shockwave ring, bass bias) **transparently over the Hero Card's luminance-shaped static song gradient** (`DitherMusicHero.shapeBubbleColor`, never opaque black `#0b0b0b`).
    - Bundled `InstrumentSerif-Regular.ttf` (SIL OFL 1.1) for editorial Serif titles (`48 uu`, word-reveal + marquee), rounded squircle album art with bass breathing, `116`-column `ProgressDots` equalizer with spring physics / 200ms peak-hold dots / click ripple / `1.4s` post-seek hold, `RollingTime`, `52×52` `SkipDotButton` lattices (`|<` / `>|`), and `72×72` raised dark squircle `PlayPauseMorph` (`20×20` Play `▶` <-> Pause `||` particle morph across 1.5s pause grace); keeps idle Hero Card completely clean and preserves static-on-hover + pointing-hand cursor behavior.
    - Offloaded cover bitmap decode off `"LimitlessCtlConn"`, removed the redundant 19.8 MB all-transparent `assets/limitless_island.png` decode/blit, and fixed mid-drag `dismissRunnable` cancellation.
- Configured `Limitless.exe` to start directly in the system tray (`hideToTray(g_hwnd)` on launch, `WM_CLOSE` hides to tray), with tray left-click restoring the window and tray right-click offering `Open Limitless`, `Launch / Stop Stream`, `Display`, `Void`, `Settings...`, `Start on startup`, and `Exit`.
- Cleared the idle Hero Card telemetry tiles (`GPU TEMP`, `GPU FAN`, `CPU / GPU`, `LATENCY`) in `IslandView.kt` so the idle Hero Card remains completely clean when Spotify is not playing.
- Refined One UI Now Bar fidelity & pause grace: added a 1.5-second pause grace timer in `spotifyColorThread()` (`limitless.cpp`) before switching back to idle/maroon, rebuilt the `IslandView.kt` seekbar with thick rounded tracks, dual luminous cyan-blue wave trails, a blue-core white-ring thumb with radial glow halo, and fixed `|<` / `>|` icon orientation and wide circular pad spacing.
- Wired Limitless Island Lower Pill (volume slider) to automatically follow the active audio output (`IslandView.kt`): controls **tablet volume** (`AudioManager.STREAM_MUSIC`) while Speaker Override (`AppState.audioToTablet`) is active, and controls **laptop master volume** (`AppState.masterVolume` / `set_volume` RPC) when audio is playing from the laptop.
- Updated the Limitless Hero Card (`IslandView.kt`) & Windows SMTC media controls (`limitless.cpp`):
  - Removed the `"SYSTEM TELEMETRY"` header text from the idle Hero Card (keeping the 4 telemetry tiles on the left and the right-side region empty).
  - Restored the static complementary linear gradient (`curCardColors`) as the Hero Card background during Spotify playback (removed full-bleed album art from the card).
  - Implemented the One UI 9.5 Now Bar UI: `This PC` header, Spotify mark + `Title • Artist`, interactive scrubbable seekbar (`limitlessSeekbarRect` with animated cyan-blue undulating wave, white-ringed blue thumb, and `m:ss` timestamps; drag/click sends `media_seek` -> `TryChangePlaybackPositionAsync`), and 3 centered `0x44000000` circular transport buttons (`Prev / Pause / Next` via SMTC-first `media_control`); all controls stay visually static on hover while switching the cursor to the pointing hand (`shape = 2`).
- Upgraded the Spotify Hero Card to match Samsung's One UI Now Bar: removed the right-side thumbnail and rendered the Spotify album art full-bleed across the entire Hero Card bubble background with a legibility vignette, `This PC` header, Spotify mark + `Title • Artist`, glowing blue wavy progress bar + circular thumb + timestamps, and 3 centered translucent circular `Prev / Pause / Next` buttons.
- Kept Limitless Island controls visually static on hover (removed hover scale/glow/border effects and `redraw()` on hover in `IslandView.kt`) so only the mouse cursor reacts by switching to the pointing hand (`shape = 2`) over interactable elements (`Display / Void`, `Upper / Lower` sliders, `Speaker / Camera / Snip`, and `Prev / Play-Pause / Next`) while staying an arrow over the custom overlay and non-interactable areas.
- Implemented the Limitless Hero Card dual-mode layout (`IslandView.drawLimitlessHeroCardContent`):
  - **Spotify Playing (Samsung One UI Now Bar style)**: left side renders a `NOW BAR` pill, track title, artist, smooth progress scrubber + `m:ss` timestamps, and interactive `Prev / Play-Pause / Next` pill controls (`media_control` RPC); the right-side marked region shows **only** the rounded-square Spotify album art (`T_SPOTIFY_MEDIA = 25` from Windows SMTC).
  - **Idle (no Spotify playing)**: left side renders real PC hardware telemetry (**GPU TEMP**, **GPU FAN**, **CPU / GPU**, **LATENCY** — NO FPS; `N/A` if unavailable via NVML/`GetSystemTimes`), while keeping the right-side marked region completely empty.
  - Replaced the 3rd bottom-right action button (`Frame` / `immersive`) with **Snipping Screenshot** (`snipping_tool` RPC -> `Win+Shift+S`, `Icons.SHOT`, Settings label `SNIP`).
- Added full mouse hover/press & pointing-hand cursor reactions for every interactable element on the Island (`Display / Void` parallelogram, `Upper` Brightness pill, `Lower` Volume pill, and `Speaker / Camera / Frame` buttons, plus Dynamic Island controls): `IslandView.isHoveringInteractive()` switches `CursorView` to hand (`shape = 2`) over interactive controls and draws hover glow/scale/press feedback while ignoring the custom overlay and empty Hero Card.
- Removed all remaining Hero Card decorative elements (flame pill, Steam/Epic badges, avatars, and thumbs-up pill) from `android/app/src/main/assets/limitless_island.png`, leaving the Hero Card completely clean.
- Improved Camera Override responsiveness: `MainActivity.requestCameraToggle()` updates `AppState.cameraOverride` and invalidates the Island/Deck buttons immediately on tap (reconciling via `onCameraState` on host completion/failure), and `startCameraOverrideInner()` overlaps tablet Camera2 first-frame warmup with Windows PnP webcam disable + `MFCreateVirtualCamera` setup.
- Added free-form transparent Island Overlay upload & placer: Windows Settings (`OVERLAY` button) opens any image (preserving alpha/erased backgrounds via `GUID_WICPixelFormat32bppPBGRA`) in a Direct2D Island Placer (`LimitlessOverlayPlacerD2D`, drag anywhere on the Island, resize via corners with optional `Shift` free-stretch, wheel/buttons to zoom/center/clear), saves `%LOCALAPPDATA%\Limitless\overlay.png` + `HKCU\Software\Limitless\overlayRect`, sends via `T_ISLAND_OVERLAY` (`24`), and `IslandView` draws it on top of all Island elements (clickable or not) without blocking touches.
- Softened the `Display / Void` parallelogram corners in `IslandView.kt` with a small quadratic corner radius (`18%` of header height) while keeping the angled `/` divider crisp.
- Treated the expanded Island as a completely isolated overlay layer on Windows: `cursorSenderThread()` forces `cursorShape = 0` (arrow) and `cursorShown = true` while `pt` is inside `g_app.islandRect` so background search bars/windows never turn the pointer into an I-beam or resize cursor, and `MouseHookProc` swallows `WM_LBUTTONDBLCLK`, `WM_MBUTTON*`, and `WM_XBUTTON*` inside `g_app.islandRect` so non-clickable regions never leak clicks to the background.
- Styled the Limitless Island header `Display / Void` switcher as a single sharp-edged parallelogram divided by an angled `/` slash (`IslandView.kt`), with a smooth sliding active highlight (`headerSlide`), and added a 360 ms `PathInterpolator(0.22, 1.0, 0.36, 1.0)` directional swipe transition in `MainActivity.applyMode()` (`Display -> Void` slides right-to-left; `Void -> Display` slides left-to-right).
- Reduced the Limitless Island header vertical height (`limitless_island.png` cropped from `3840×1429` to `3840×1289`, `activeBaseH = 429.6`) and added two header mode bubbles: **Display** (screen extension, mode `0`) and **Void** (Control Deck, mode `2`).
- Replaced Pill 3 in the Limitless Island with 3 interactive toggle buttons (`357 × 279` each): **Speaker** (`audio_to_tablet`), **Camera** (`camera_override`), and **Frame** (`immersive` taskbar hide + full-height tablet work area); default look uses clean Xiaomi-style capsules with `Icons.SPEAKER` / `Icons.CAMERA` / `Icons.IMMERSIVE`, and all 3 support custom cropped PNGs via Windows Settings (`LIMITLESS BUTTONS`: `SPEAKER`, `CAMERA`, `FRAME` -> `LimitlessPillCropD2D` locked to `357 × 279`, `T_PILL_IMAGE` indices `2..4`).
- Removed Gekko/Wingman and stray speckles from `limitless_island.png` so the Hero Card static gradient renders with clean, undistorted rounded edges; fixed `spotifyColorThread()` (`g_app.connected` guard, safe `DataReader` `UnconsumedBufferLength()` read, and diagnostic logging) and sped up the Apple Music return-to-maroon transition (`dt * 2.8f`) when Spotify pauses/stops/closes.
- Separated the Hero Card coral-red background in `limitless_island.png` (`886,166` pixels keyed to RGBA) so `IslandView` renders its static linear gradient dynamically: keeps the signature coral-red gradient by default and smoothly adapts to a complementary lifted gradient derived from the playing Spotify song's palette (returning smoothly to coral-red when stopped).
- Added Apple Music-style animated background gradient to Limitless Island (`IslandView.drawAppleMusicGradient`): keyed out the flat maroon background of `limitless_island.png` (and Pill 1/2 areas) to RGBA, rendered 3 orbital `RadialGradient` color orbs over a deep base (default maroon-to-dark), and added `spotifyColorThread()` on Windows using WinRT SMTC (`GlobalSystemMediaTransportControlsSessionManager`) to extract 4 harmonic colors from playing Spotify album art (`T_ISLAND_GRADIENT = 23`), smoothly crossfading back to maroon when playback stops.
- Added Xiaomi Control Center-style default slider rendering (dark capsule track, solid white rounded fill, and adaptive sun/speaker icons) for Limitless Island Pill 1 & Pill 2 when no custom photo is uploaded, while keeping the split-saturation photo behavior whenever a custom pill photo is set.
- Allowed the Limitless Island brightness slider (Upper Pill) to reach `0%` (touching the exact left pill boundary) while `MainActivity.applyTabletBrightness()` maps `0..100` to a safe `0.02f..1.0f` screen brightness floor.
- Fixed Limitless Island Pill 2 (tablet volume) drag lag in `IslandView.kt`: coalesced `AudioManager.setStreamVolume()` Binder IPC onto a dedicated background executor (`volExec`) with step deduplication and 28 ms drag throttling + 220 ms post-release hold so the UI thread renders at full 120 FPS without blocking or snapping back.
- Upgraded the Pill Crop dialog (`LimitlessPillCropD2D`, `900 × 600`) to a hardware-accelerated Direct2D + `Geist` crop studio: 4 draggable corner resize handles locked to `1170 : 284`, rule-of-thirds guides, live rounded-rect pill preview on the `#472228` Island swatch, zoom `%` readout (`-` / `+` / `FIT` / wheel), `CLEAR` button, keyboard nudge (`Arrows` / `Shift+Arrows`), and contextual cursors (`IDC_SIZEALL`, `IDC_SIZENWSE`, `IDC_SIZENESW`, `IDC_HAND`).
- Made Limitless Island Pill 1 (`UPPER (1ST)`) a live **tablet brightness** slider and Pill 2 (`LOWER (2ND)`) a live **tablet volume** (`AudioManager.STREAM_MUSIC`) slider in `IslandView.kt`: supports touch drag, PC-forwarded drag, and mouse wheel; renders the active left `[0..frac]` region at full vanilla saturation and the remaining right `[frac..1]` region with low saturation (`ColorMatrix.setSaturation(0.14f)`).
- Removed the `1600x1000` resolution preset from `kResolutionPresets` (`limitless.cpp`), leaving only `1920x1200` and `2560x1600 MAX`; verified `applyDisplayTransition()` -> `vddApplyDisplayMode()` -> `syncGeometryFromVdd()` -> `sendDisplayInfo()` -> `streamWorkerThreadIntel()` switches both the VDD desktop mode and the encoded stream dimensions (`1920x1200` vs `2560x1600`).
- Guaranteed live bitrate switching (`25 / 40 / 60 / 80 / 120 Mbps`) in `streamWorkerThreadIntel()`: clicking a bitrate preset now always re-initializes the Intel QSV Media Foundation MFT (`lenc.init(...)` + `forceIdr`) so `MF_MT_AVG_BITRATE`, `CODECAPI_AVEncCommonMeanBitRate`, `CODECAPI_AVEncCommonMaxBitRate`, and `CODECAPI_AVEncCommonBufferSize` are strictly applied instead of relying on live `ICodecAPI::SetValue` after `START_OF_STREAM`.
- Added customizable Limitless Island Pill 1 (`UPPER (1ST)`) and Pill 2 (`LOWER (2ND)`) images: Windows Settings (`LIMITLESS PILLS`) opens a local photo picker and a modal interactive crop dialog (`LimitlessPillCrop`) locked to the exact pill dimensions (`1170 × 284`, pan by drag, zoom by wheel/`+`/`-`, toggle target `UPPER (1ST)` / `LOWER (2ND)`), saves `%LOCALAPPDATA%\Limitless\pill1.png` / `pill2.png`, sends via `T_PILL_IMAGE` (type 22), and `IslandView` renders them rounded-clipped over the exact pill bounds (`filesDir/pill_{0|1}.png` persisted on Android; cleared by `RESET DEFAULTS`).
- Removed the 3-dot carousel pagination indicator above the hero card in `android/app/src/main/assets/limitless_island.png` (`3840×1429`).
- Added Windows Snipping Tool (`ScreenClippingHost.exe` / `SnippingTool.exe`) compatibility: `displayLockEnforce()` temporarily suspends `ClipCursor` while Snipping Tool is active (restoring the lock afterward), `restorePromotedZ()` demotes any `HWND_TOPMOST`-promoted tablet window, and `isShellUiProcessName()` excludes Snipping Tool overlays from z-order conflict checks.
- Added `DYNAMIC ISLAND TYPE` (`DYNAMIC` / `LIMITLESS`) in Windows Settings (`HKCU\Software\Limitless\islandStyle`, sent in `IslandConfig` byte 13); `LIMITLESS` Island now renders the 4K-upscaled lossless PNG (`assets/limitless_island.png`, `3840×1429` Lanczos + unsharp mask, decoded `ARGB_8888` unscaled for 3× supersampling into `1280×476.25`) directly with rounded clipping, only invoke/uninvoke active (no interactive hits/wheel/hover overlays), and clamped spring expansion (`0..1`) with no post-invoke snapshot jump.
- Generalized keybind recording and execution to support multi-key chords/macros and mouse clicks (`LClick`, `RClick`, `MClick` middle click, `Mouse4`, `Mouse5`, plus keyboard chords like `[ + ]` or `Q+E` and modifiers+clicks); `RegisterHotKey` handles single-key shortcuts while `cursorSenderThread()` evaluates polled macro/mouse combos via `GetAsyncKeyState`, and `Esc` cancels recording cleanly.
- Reduced laptop-side win32k jitter during desktop/gaming use: gated `GetCursorInfo()` + `cursorShapeCode()` in `cursorSenderThread()` to only run when the cursor is on (or was just on) the tablet display, and throttled `tabletTopOwner()` / `isTaskbarAppCandidate()` z-order checks from 250 Hz (4 ms) to ~8 Hz (120 ms).
- Removed the Settings `SAVE & APPLY` button (`kBtnSettingsApply`); changing Island mode (`Dynamic` / `Keybind`), recording a shortcut, or clicking `RESET DEFAULTS` now validates, applies, and persists to `HKCU\Software\Limitless` immediately (rolling back on conflict).
- Reduced gaming frame-time contention on the laptop: set WDDM GPU scheduling priority `SetGPUThreadPriority(-2)` on Limitless's D3D11 capture/VideoProcessor device so `dwm.exe` and games take GPU priority on Iris Xe, lowered `streamWorkerThreadIntel()` and `cursorSenderThread()` from `THREAD_PRIORITY_ABOVE_NORMAL` to `THREAD_PRIORITY_NORMAL`, and throttled static-desktop re-encoding on the tablet display to a 30 fps keepalive after 150 ms of inactivity (resuming full 120 fps immediately on any fresh frame).
- Throttled `cursorSenderThread()` to 25 Hz (`40 ms`) when disconnected and Display Lock is off (10× fewer idle wakeups) and reduced AC `streamWorkerThreadIntel()` idle wait slices from `1 ms` to `2 ms` (zero FPS impact).
- Removed dead host state (`g_app.status`, `g_captureGpuName`/`g_gpuInfoMu`/`g_gpuProbeLogged`), skipped redundant `probeCaptureGpuState` DXGI enumerations on the default Intel route, gated 1 Hz `limitless_host_stats.log` disk writes behind `LIMITLESS_STATS_LOG=1`, capped `limitless_launch.log` at 256 KB on startup, and removed stale `dist/Limitless-Iris.exe` and `dist/Limitless-Island-Keybind.exe` binaries.
- Added strict non-primary VDD guard (`isConfirmedVddDevice` + `DISPLAY_DEVICE_PRIMARY_DEVICE` exclusion in `detectVddDisplay`) before every `ChangeDisplaySettingsExA` call (`vddSetRefresh`, `vddApplyDisplayMode`) and removed `YieldProcessor()` spin-waiting in `streamWorkerThreadIntel` so the laptop display is never modified or starved on AC/battery transitions.
- Updated battery / USB2 Lite mode from `1920×1080@60` to native 16:10 **`1920×1200@60`** (portrait `1200×1920`) at 10 Mbps CBR H.264.
- Fixed Intel bitrate switching & persistence: `bitrateMbps` now persists in `HKCU\Software\Limitless\bitrateMbps`, `MediaFoundationEncoder::updateBitrate()` updates `CODECAPI_AVEncCommonBufferSize`, and `streamWorkerThreadIntel()` falls back to in-place `lenc.init(...)` + `forceIdr` if the Intel QSV MFT rejects a live bitrate update.
- Stripped redundant/trace text from the Windows Host Console (removed verbose `status` trace line, row descriptions, shortcut legend, footer RPC hint, and Settings helper walls — keeping only clean labels, active pills, and real errors), Android Control Deck (`DashboardView`: removed `LAST ACTION` success traces and redundant card/hero subtitles), and Android Island (`IslandView`: removed `PLAY AUDIO ON THE PC` helper text and success toast flashes).
- Reduced laptop resource usage in USB2 Lite mode: disabled D3D11 `VideoProcessor` / GPU sample pool allocation (`cap.allowGpuPath = false`), using lightweight CPU NV12 staging with `reuseConvertedFrame` (0% conversion on static desktop), `THREAD_PRIORITY_NORMAL`, 4 ms wait slices without `YieldProcessor()` spin-waiting, 60 Hz cursor polling (`-160000`), and skipping unnecessary 5 s DXGI GPU probes on the Intel route.
- Fixed battery-transition reliability and static-desktop stability: added `PBT_APMPOWERSTATUSCHANGE` + 1 s `queryAcOnline()` fallback polling in `WndProc`, fixed `streamWorkerThreadIntel` not to re-init DXGI on static-desktop `WAIT_TIMEOUT` (which previously caused `cap.generation != captureGeneration` exits), and updated Android `MainActivity.applyDisplayMode()` to honor `AppState.hostRefreshHz` instead of hardcoding 120 Hz.
- Rebuilt APK + packaged `dist\Limitless.exe` (14.6 MB) and verified with `LIMITLESS_FORCE_LITE=1`: VDD switched `2560x1600@120Hz -> 1920x1200@60Hz`, `INTEL QSV H264 1920x1200 @ 60 FPS, 10 Mbps CBR, CPU NV12 staging`, `drops=0`, `skip=0`, `conv=0.70–0.85ms`, `e2e=39.8–43.1ms`, stable with no worker exit.

## 2026-12-18 — Intel Iris Xe streaming and battery profiles

- Assigned the existing signed VDD to Intel Iris Xe and changed the host's default pipeline to Intel capture, D3D11 NV12 and hardware Quick Sync. The Windows host was rebuilt and started hidden. The existing tablet APK and Island settings were retained.
- An AC source selects the saved desktop resolution and refresh, normally 1920×1200 at 120 Hz with HEVC. Battery selects the 1080p60 H.264 USB2 profile regardless of the legacy Auto Lite toggle. Restoring AC removes the Lite profile. The Intel route stops with an error if the proper VDD or a hardware encoder is unavailable.
- Verified both hardware encoders with synthetic D3D11 frames, then verified Intel capture and HEVC streaming on AC and the 1080p60 USB2 path with a battery test override. Restored the normal launch without the override. A physical unplug/replug and game frame-time A/B are still open.

## 2026-12-18 — Island invocation settings

- Added mutually exclusive Dynamic and Keybind options and an editable Toggle Limitless Island shortcut in Windows Settings. The default shortcut is Ctrl+Alt+I. Updated the bundled Android app to 0.4.12 (24).
- Built and deployed the host and bundled APK. On the Pad 5, verified that clicking Keybind and Save & Apply enables the shortcut and that two presses open and close the Island. Verified that it stayed open while the PC cursor remained away. Cursor-retreat dismissal is implemented and awaits a live movement check.

## 2026-12-18 — Gaming workload investigation

- Exposed the installed VDD's 1600×1000 16:10 mode as a selectable Windows resolution with the existing refresh and portrait policy. Kept the balanced and native registry values stable.
- USB2 Lite now reuses the previous converted NV12 image on DXGI capture timeouts when the desktop is unchanged. Pending staging copies still get mapped and converted. The encoder submission cadence stays the same.
- Confirmed that the running host's VDD capture uses the RTX and sampled Windows per-engine counters. See BENCHMARKS.md for scope and limitations. The rebuilt host has not replaced the running packaged host.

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


## 2026-12-15 — Session 3 (UI redesign: "Obsidian Instrument")

The first UI pass read as generic dark-dashboard AI output (navy cards, 1 px blue borders, violet pills, rainbow accent bars, Roboto everywhere). Replaced with a single deliberate visual language across both apps:
- **Palette**: near-black ink `#070708` with faint warm signal glow + analog grain, warm paper text `#F2EFE9`, muted `#8E8B84` / `#56544E`, one signal orange `#FF4D1F`, hairlines `#1D1D1F`.
- **Type**: bundled **Geist** (Regular/Medium/SemiBold/Bold) and **Geist Mono** (Regular/Medium) TTF assets — no system Roboto. Small labels get a 1.16x optical boost for the 11-inch 2560x1600 panel.
- **Surfaces**: machined double-bezel panels (lighter outer shell, recessed core, 1 px top inner highlight); no generic 1 px gray borders, no drop shadows, no pill-soup.
- **Icons**: 19 custom 24-grid line icons drawn in Canvas (`Icons.kt`) — no Material/Lucide/FontAwesome, no emoji.

### Windows host (`Limitless.exe`, Direct2D/DirectWrite, `windows/src/app/limitless.cpp`)
- New 940x680 window with private Geist font loading (`AddFontResourceExW` from `fonts/` next to exe, copied by CMake POST_BUILD), render target pinned to 96 DPI so layout is pixel-identical at 125 % display scaling.
- DWM dark caption/caption color/text color/border attributes on Win32.
- Header: bracket mark + LIMITLESS wordmark + separator + HOST CONSOLE; right-aligned live dot + LIVE/CONNECTED/STANDBY.
- Session block: SESSION eyebrow, state title ("Live on tablet" / "Connected" / "Ready"), status line + error line; primary pill CTA with **button-in-button trailing circle** (LAUNCH arrow / STOP STREAM square).
- Text mode rail with index numbers and orange underline; disabled state when disconnected.
- Stats panel: giant TABLET PRESENTED FPS readout, six metrics (SENT, LATENCY, BITRATE, DECODE, DROPS, CAPTURE / ENCODE), live 400 ms-sampled FPS sparkline with orange gradient area and end-point dot, honest "--" when idle.
- Bitrate preset row: segmented control 25/40/60/80/120 (active pill paper-white), Mbps label, hover states + hand cursor (`WM_MOUSEMOVE`/`WM_MOUSELEAVE`/`WM_SETCURSOR`).
- Telemetry JSON now includes `stream.live`; stream counters are zeroed when not streaming.

### Android app (native Canvas, zero dependencies)
- `ui/Theme.kt`: `Fonts` loader, `Palette`, `Art` primitives (background glow + deterministic grain, text/measure/fit, double-bezel `panel`, hairlines, bracket `mark`, color mix).
- `ui/Icons.kt`: 19 custom line icons (pulse, viewfinder, folder, play, spotify waves, chat, crosshair, windows, gauge, leaf, moon, power, transport, speaker/mute, close).
- `DashboardView.kt` rewrite:
  - **Six Eyes**: asymmetric bento — hero panel (dynamic GAME FPS when PresentMon arrives, otherwise STREAM FPS with target/fps history chart, fill gradient, 120-target dashed line), GAME FPS panel (honest N/A + PresentMon offline note), ACTIVE WINDOW/encoder/mode panel, GPU panel (huge util % + meter + temp/power/VRAM), SYSTEM ledger (CPU util/temp, memory with meters), LINK ledger (latency/bitrate/ping/drops), PIPELINE strip (CAPTURE — ENCODE — SEND — PRESENT with target bars) and footer link/brand rail.
  - **Control Deck**: `01 LAUNCH` 6 large keys (Task Manager, Screenshot, Explorer, YouTube, Spotify, Discord), `02 MEDIA & AUDIO` console (prev / white primary play-pause / next + volume — / + / mute round keys), `03 SYSTEM` 6-row whitelisted RPC list (Cursor Lock, Move Window, High Performance, Power Saver, Sleep, Shutdown with confirm-required hint), HOST live panel, LAST ACTION result strip.
  - **Hybrid**: compact Six Eyes hero + snapshot grid (GPU util/temp, CPU util, latency, bitrate, tablet power) on the left; QUICK DECK 2x2 keys (Screenshot, Task Manager, Explorer, Cursor Lock) + SYSTEM list + result strip on the right.
  - Press feedback: Choreographer-smoothed press scale/color on every key/tab, hit-tested via recorded rects.
  - Stream metrics show N/A when host `stream.live` is false (no stale decoder numbers); when host telemetry is absent nothing is fabricated.
- `IslandView.kt` rewrite: liquid-glass pill (mark + LIMITLESS + dot) morphs with easeOutBack overshoot into a 46 %-wide panel: header (brand + live status e.g. "LIVE 119.2 FPS 25.6 MS 80% CHG"), mode text rail (01 DISPLAY / 02 SIX EYES / 03 DECK / 04 HYBRID, orange underline), icon quick actions (Vol ?, Vol +, Mic Mute, Cursor Lock, Disconnect). Hover zone / touch activation / 9 s touch auto-collapse logic preserved.
- `CursorView.kt`: refined arrow + quiet bottom-left glass HUD pill ("119.2 FPS 26.0 MS 0 DROP" with orange dot) instead of raw text line.
- `ConfirmOverlay.kt`: branded in-app confirmation sheet (scrim, double-bezel sheet, orange CONFIRM / ghost CANCEL, fade+scale animation) replacing stock AlertDialog for Sleep/Shutdown.
- Small-label optical boost keeps 14?20 px micro labels legible on the tablet.

### Verified on device (2026-12-15, after redesign)
- Host streaming desktop mirror: 116?120 fps sent, tablet ~119.8 fps presented, 0 drops, E2E 15?41 ms; HUD and cursor visible.
- Island: tap zone expands glass panel over live video; status line live; tapping SIX EYES switches.
- Six Eyes live telemetry: GPU util 5 % / 51 ?C / 20 W / 1.5 of 8.0 GB, CPU 29 %, RAM 12.9/15.6 GB, ping 65 ms, active window OpenCode.exe, tablet 80 % charging; stream fields N/A (stream paused) as intended.
- Control Deck: live host panel (OpenCode.exe, 80 % CHARGING, LIVE); Screenshot RPC -> `Limitless_20261215_045446.png` created in `Pictures\Limitless`; result strip shows saved path; Sleep/Shutdown open branded confirm sheet.
- Hybrid: live snapshot (5 % / 51 ?C / 17 % / 80 % CHG) + quick deck list.
- Return to Display resumes streaming (~117 fps, 0 drops).
- Host window captured cleanly with Geist fonts, sparkline, 120 fps target and all metrics; DWM dark caption.
- Note: a pending **Windows Security** driver-install dialog ("MikeTheTech Display adapters", SignPath Foundation) from the earlier VDD attempt remains on the desktop; needs the user's Install / Don't Install click (approved VDD, SignPath-signed).


## 2026-12-15 — Session 4 (performance optimization pass + v1.1 credit limiter)

### Host (`Limitless.exe`)
- **Zero-copy capture**: `Capture::grab()` no longer copies the 8.3 MB staging texture into a `bgra` buffer; the AVX2 converter reads directly from the mapped staging texture (`srcPitch` aware). On Desktop Duplication `WAIT_TIMEOUT` the previous frame stays in staging and is re-mapped (no Acquire/CopyResource) so forced IDR / bitrate changes still encode real pixels. Removed two 8.3 MB frame buffers.
- **AVX2 BGRA->NV12** in new `windows/src/app/nv12conv.cpp` (compiled `/arch:AVX2`): vectorized BT.601 limited-range Y (8 px/iter) and 2x2-averaged UV (4 chroma samples/iter), 4 bands (3 pool workers + caller), scalar fallbacks for tiled/odd geometry. conv 1.9 -> 1.28 ms wall with much lower CPU time.
- **Pacing**: replaced the Sleep(0)/YieldProcessor busy-wait with a high-resolution waitable timer (`CreateWaitableTimerExW` + `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION`, wait to deadline - 50 us, fallback to old loop).
- **Encoder**: Annex-B parse only on possible keyframes (`forceIdr || frameIdx==0 || pictureType IDR/I`) via `NV_ENC_LOCK_BITSTREAM::pictureType`. Bitrate presets now call `nvEncReconfigureEncoder` (full `reInitEncodeParams` filled, 1 ms, no stall) with full session re-init as fallback; verified 60->120 Mbps switch while streaming with no frame-rate dip.
- **Credit limiter v1.1**: `VStats` extended with `u32 renderedSeq` (44 bytes), device sends ~100 Hz; host parses at payload+40, resets baseline on new session/`RequestIdr`, caps outstanding frames at 6 (env `LIMITLESS_CREDIT` override for tuning), waits up to 4 ms for a credit before skipping the capture/encode slot. `inFlight` telemetry now reflects real outstanding frames.
- **Misc**: cursor packets sent only on change (removed unconditional 60 Hz), host UI repaint skipped while minimized, stats log gains `mbps`, `inflight`, `skip`; bitrate reconfigure logged to launch log.

### Android
- **VStats v1.1**: `StreamStats.renderedSeq` (reset -1), set in `VideoDecoder` on `releaseOutputBuffer(true)`; `ControlChannel.sendVStats()` 44 bytes, direct synchronized socket write from stats loop (~100 Hz, THREAD_PRIORITY_DISPLAY), fps/bitrate windows still 250 ms.
- **CursorView**: cached HUD string (recomputed <= 2x/s), cursor motion now invalidates only the union of old/new cursor rects (~70x60 px) instead of the full 2560x1600 overlay at 60 Hz; HUD rect invalidated only when text/width changes; onDraw skips HUD when the clip doesn't overlap it.
- **VideoDecoder / VideoServer**: compressed-frame buffer pool (8 buffers >= 128 KB, released after copy into MediaCodec input buffer), `frameMap` holds only `captureUs`, pending/frame buffers recycled on drop/stall/reset/stop.

### Measured results (see BENCHMARKS §3.1)
- Host CPU 153.5% -> **77.8%** of one core (180 s soak avg); working set 228.7 -> 216.6 MB; pipeline ~**6.1 ms/frame** (grab 1.05 + conv 1.28 + enc 3.77).
- Tablet app CPU 90.3% -> **56.6-58.6%**.
- 3-minute soak: sent avg **119.75 fps**, tablet presented avg **119.78 fps**, **0 drops**, 30 credit skips (0.17/s), E2E min 12.6 / **p50 19.5 / p95 31.8 / max 36.6 ms** (no more 70-100 ms spikes).
- Mode switch Display -> Six Eyes -> Control Deck -> Display after soak: resumed 119.9-120.0 fps, 0 drops, E2E 16-19 ms; Screenshot PNG `Limitless_20261215_054724.png` created.
- Bitrate switch while streaming via host UI: reconfigure ok 1 ms, stream uninterrupted.

### Notes / next
- Credit cap 6 includes feedback lag; cap 5 reduced avg fps to ~118.5 (skips), cap 6 hits ~119.8-120 with p95 <= ~32 ms. Device pending cap 3 remains as blocking backpressure safety net.
- Still open: 30-60 min soak + external glass-to-glass measurement, D3D11 zero-copy NVENC input, QSV, PresentMon, VDD install (Windows Security prompt still pending user click).


## 2026-12-15 — Session 5 (simultaneous dual-screen benchmark board)

- **Host window (`Limitless.exe`)**: stats panel reworked into a side-by-side dual-screen benchmark board:
  - `LAPTOP SCREEN / HOST SEND` — big host-sent FPS + CAPTURE / ENCODE / BITRATE / IN-FLIGHT.
  - `TABLET SCREEN / PRESENTED` — big tablet-presented FPS + DECODE / E2E LATENCY / DROPS / QUEUE.
  - Dual FPS history strip: host sent (signal orange, filled) and tablet presented (paper white) sampled every 400 ms, legend `HOST` / `TABLET`; both lines share one Y scale so divergence is immediately visible.
  - Window height 690; bitrate row/footer reflowed; bitrate clicks verified at new coordinates (60->80 reconfigure ok 3 ms); footer hint points to the tablet HUD / Island BENCH toggle.
- **Android overlay (`BenchOverlayView`)**: native live benchmark board drawn above the video in Secondary Display mode (glass double-bezel panel, 1180x520 design px, top-left):
  - Header `BENCHMARK / DUAL SCREEN` + live dot `BOTH SCREENS LIVE`.
  - `LAPTOP SCREEN` (host telemetry: SENT fps, CAPTURE, ENCODE, BITRATE, IN-FLIGHT, host GPU/CPU available in Six Eyes) and `TABLET SCREEN` (local decoder: PRESENTED fps, DECODE, E2E LATENCY, DROPS, QUEUE) simultaneously, N/A when not streaming, plus dual FPS history chart (HOST orange / TABLET white).
  - Toggle: tap the bottom-left HUD pill (`CursorView.onTouchEvent` on the HUD rect) or Island > `BENCH` (Island quick row expanded to 6 actions: VOL-, VOL+, MIC MUTE, CURSOR LOCK, BENCH, DISCONNECT). Hidden automatically in native modes; state preserved when returning to Display.
- **Verified on device**: host board captured via PrintWindow (`LAPTOP SCREEN 119.0 FPS` + `TABLET SCREEN 119.1 FPS`, DECODE 7.9 ms, E2E 27.2 ms, DROPS 0, QUEUE 1); tablet overlay shows both columns live (e.g., 120.0 vs 121.2 fps, 7.8 ms decode, 23.0 ms E2E, 0 drops, queue 0) and toggles via Island BENCH and HUD tap; stream stayed 119-120 fps, 0 drops throughout.


## 2026-12-15 — Session 6 (Phase 3: signed VDD installed + genuine extended display)

- **User approved/clicked the pending Windows Security prompt** for "MikeTheTech Display adapters" (SignPath Foundation). Elevated `pnputil /add-driver C:\VirtualDisplayDriver\MttVDD.inf` completed; package imported as `oem168.inf` (`mttvdd.inf_amd64_04fa52f5be99e621`). VDD `MttVDD.cat`/`MttVDD.dll` signatures Valid (SignPath Foundation).
- **Root device created** via SetupAPI (`SetupDiCreateDeviceInfoList` + `SetupDiCreateDeviceInfo("MttVDD", DICD_GENERATE_ID)` + `SPDRP_HARDWAREID="Root\MttVDD"` + `DIF_REGISTERDEVICE`) + `UpdateDriverForPlugAndPlayDevicesW(Root\MttVDD)` → device `ROOT\MTTVDD\0000` "Virtual Display Driver" **Status OK, no reboot**. (Earlier `UpdateDriver` error 0xE000020B was because no root device node existed; INF import had also stalled on the trust prompt.)
- **Driver config verified**: `C:\VirtualDisplayDriver\vdd_settings.xml` loaded; DISPLAY9 exposes 1920×1200@120/60, 2560×1600@120/60, 1600×1000@120/60.
- **Topology**: after install Windows was cloning the desktop (QDC showed both targets active, source 1920×1080). Switched to Extend with `SetDisplayConfig(0, NULL, 0, NULL, SDC_TOPOLOGY_EXTEND|SDC_APPLY)` and persisted via `QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS)` + `SetDisplayConfig(paths, modes, SDC_USE_SUPPLIED_DISPLAY_CONFIG|SDC_APPLY|SDC_SAVE_TO_DATABASE|SDC_ALLOW_CHANGES)` (rc=0). Result: `\\.\DISPLAY1` (Intel Iris Xe, laptop panel) 1920×1080@144 primary at (0,0); `\\.\DISPLAY9` (VDD on NVIDIA RTX 4060 adapter) **1920×1200@120 extended secondary at (1920,0)**.
- **Host capture rewritten** (`Capture::init`): enumerates every attached DXGI output across hardware adapters (adapter desc, GDI name, primary flag, friendly name logged), creates the D3D11 device on the chosen adapter, prefers the VDD/secondary output and falls back to the primary when only one display exists. Logs candidates/selection to launch log (`selected \\.\DISPLAY9 1920x1200 secondary adapter=NVIDIA GeForce RTX 4060 Laptop GPU`). When only the primary display is present behaviour is unchanged; works with mirror fallback too.
- **Stream geometry auto-adapts**: capture 1920×1200 → activeH=1200, barTop=0 → **no letterbox**; AVX2 converter fast path covers the native 16:10 output. Host default bitrate preset changed 60→40 Mbps: on the detailed VDD wallpaper 60 Mbps CBR produced ~30 Mbps actual and pushed tablet decode to the 8.33 ms budget (E2E ~38–42 ms, credit limiter trimmed to ~112–115 fps, 0 drops); 40 Mbps target (~18 Mbps actual) holds **120 fps / E2E p50 20.7 ms / p95 31.6 ms / 0 drops**. Higher presets remain available; adaptive bitrate is the proper follow-up.
- **Verified end-to-end**: tablet shows the genuine extended VDD desktop full-screen (1920×1200 native, no bars); a Notepad window moved to screen coordinates (2100,120) (i.e., onto the extended display) appears only on the tablet stream; HUD reported 121.0 FPS / 14.7 MS / 0 drops. Host Dual-Screen benchmark board captured both sides live; stream 120 fps, 0 drops.
- **Extended-display soak (20 s, default 40 Mbps target)**: host sent avg 119.89 fps (min 118.8), tablet presented avg 119.52 fps, E2E min 15.5 / p50 20.7 / p95 31.6 ms, drops 0, credit skips 2, host CPU 64% of one core; capture fresh frames ~102.6/s (Desktop Duplication emits on change, encoder repeats last frame to hold 120 fps cadence).
- `driver/install_vdd.ps1` updated to the verified procedure (import → root device → extend + save topology).
- Not yet done for Phase 3: re-test 2560×1600@120 extended mode with v1.1 limiter; reboot persistence check; S23/tethering sanity check (S23 untouched).


## 2026-12-15 — Session 7 (adaptive bitrate / quality ladder + 5-minute extended-display soak)

- **Problem found in Session 6**: on high-entropy content (VDD wallpaper) presets 60/80/120 produced ~30 Mbps actual, saturating the tablet decoder's ~8.3 ms/frame budget → E2E 38–45 ms and credit limiter trimming to ~107–115 fps while the user had explicitly chosen a higher-quality preset.
- **Adaptive bitrate controller** in `streamWorkerThread` (step-down only, deterministic, no oscillation):
  - Ladder `{25, 40, 60, 80, 120}` Mbps; `g_app.effectiveBitrateMbps` tracks the current NVENC target; user preset (`bitrateMbps`) is the ceiling.
  - Trigger: `secSkips >= 2` for **3 consecutive seconds** (a genuinely saturated decoder). Single-second glitches (even a 12-skip pause seen in soak #1) are ignored — soak #1 with an earlier 2-consecutive-second rule falsely stepped 40→25 permanently, so hysteresis was tightened.
  - Step-down uses `nvEncReconfigureEncoder` (1–3 ms) + IDR; when still stressed at ≥80 Mbps with ≥8 skips the controller jumps two ladder steps (120→60) for faster convergence, otherwise one step (60→40).
  - 4 s startup grace after stream start; 2 s hold after each change (IDR burst); resets on new stream. Step-down only; clicking any preset (including re-clicking the active one, via `presetNonce`) resets the effective target to the preset.
  - Surfaced in UI/logs: host bitrate row shows `AUTO 40` in signal orange next to `CBR / HEVC ULL` while the selected preset pill stays highlighted; launch log records every change (`bitrate 120->60 (adapt down skips=8 x2s) reconfigure ok 3ms`); stats log gains `tgt=`; telemetry JSON gains `stream.targetMbps` / `stream.presetMbps` (parsed in Android `PcTelemetry`).
- **Verified adaptive behaviour**: selecting 120 Mbps → 120→60 (after ~5 s) →40 (after ~5 s more), settling at 120.0 fps / 17.5–19.5 Mbps / E2E 14–20 ms / 0 drops; selecting 60 Mbps → 60→40 in ~5 s; re-clicking active 60 after adaptation logs `40->60 (preset reset)` and adapts back to 40.
- **5-minute continuous soak** (extended VDD display, default 40 Mbps preset, 299 one-second samples): host sent avg **119.88 fps** (min 115.5, max 120.5), tablet presented avg **119.88 fps**, E2E min 12.9 / **p50 20.0 / p95 30.8 / p99 34.6 / max 38.1 ms**, **0 drops**, 34 credit skips (max 3 in one second), **no adaptive step-downs** (target stayed 40 for all 299 samples), host CPU 78.1% of one core, working set 240.9→243.6 MB (+2.7 MB over 5 min), pipeline grab 1.19 / conv 1.35 / enc 3.85 ms.
- Still open: 30–60 min soak + external glass-to-glass latency; 2560×1600@120 extended dynamic stream mode; PresentMon game FPS; Adaptive Power Sync; reconnection/startup timings; release packaging.


## 2026-12-15 — Session 8 (GPU zero-copy pipeline: D3D11 VideoProcessor -> NVENC DIRECTX)

- **Host capture/encode path rewritten around the existing NVIDIA D3D11 device** (the one created for DXGI Desktop Duplication on the VDD output):
  - Capture tries the GPU path when the captured desktop already matches stream geometry (`w == 1920 && h == 1200`, i.e. native VDD extended display). Creates `ID3D11VideoDevice` / `ID3D11VideoContext` / `VideoProcessorEnumerator` / `VideoProcessor` (1920x1200 BGRA -> 1920x1200 NV12, playback usage), sets RGB full-range input + BT.601 studio-range output, creates a `DXGI_FORMAT_NV12` output texture (+ `ID3D11VideoProcessorOutputView`).
  - `Capture::grabGpu()`: AcquireNextFrame -> `CreateVideoProcessorInputView` on the acquired desktop texture -> `VideoProcessorBlt` into the persistent NV12 texture -> ReleaseFrame -> `ctx->Flush()`. No staging texture, no `Map`, no CPU readback. On `WAIT_TIMEOUT` the previous NV12 texture is re-encoded as-is (same duplicate-frame cadence as before).
  - **NVENC opened with `NV_ENC_DEVICE_TYPE_DIRECTX`** on the same `ID3D11Device`; registers the NV12 texture with `NV_ENC_INPUT_RESOURCE_TYPE_DIRECTX`, pitch 0, `NV_ENC_BUFFER_FORMAT_NV12`, `NV_ENC_INPUT_IMAGE`. `encode()` maps/encodes/locks directly from the registered texture — no CUDA context, no `cuMemcpyHtoD`, no CPU NV12 buffer.
  - **Automatic CPU fallback** kept intact (`Capture` staging + AVX2 converter + CUDA-input NVENC): used when geometry differs (16:9 primary mirroring with letterbox), if VideoProcessor/buffer creation fails, or when env `LIMITLESS_GPU=0` forces it. Verified CPU fallback still streams 120 fps (grab 1.16 / conv 1.41 / enc 3.82 ms).
- **Color accuracy**: GPU VideoProcessor output matches the actual VDD desktop (GDI CopyFromScreen reference mean RGB [79.52, 50.66, 58.94] vs GPU-path tablet capture [79.72, 50.69, 58.98], delta <= 0.2/255). The old CPU BT.601 converter was visibly off vs the reference ([68.30, 54.04, 57.66], R -11.2, G +3.4). So the GPU path is simultaneously faster and more colour-accurate.
- **Adaptive controller updated for the much faster host cadence**:
  - Stress rule is now a **rolling 3-second skip sum >= 15** (replaces the 3-consecutive-seconds rule which still occasionally false-triggered at 40 Mbps: saw one 40->25 step during an earlier transient).
  - Auto-recovery added: after `calmNeed` = 30 s of non-stressed seconds, the controller steps one ladder level back toward the preset and observes for 5 s; a stressed observation fails the step-up, doubles the calm requirement (30 -> 60 -> 120 -> 180 max, auto-up disabled after 2 failed attempts at a preset). Editing/re-clicking a preset resets everything.
  - Verified with 60 Mbps preset on the VDD wallpaper: `40->60 (preset)`, `60->40 (adapt down skips3s=16)` at +3.8 s, `40->60 (adapt up calm=30)` at +32 s, `60->40 (adapt down skips3s=18)` at +6 s (failed attempt, backoff), then stable at 40. Reconfigure in D3D mode takes 0 ms (previously 2-3 ms).
- **Measured results**:
  - 30 s sample: host CPU **12.9%** of one core (was 78.1%), WS **138.3 MB** (was 241 MB), grab **0.50 ms** (was 1.19), conv **0.00 ms** (was 1.35), enc **2.88 ms** (was 3.85) -> pipeline **3.5 ms/frame**; sentFps avg 120.0 (min 119.9), tablet presented avg 118.5, E2E p50 **14.2** / p95 **22.6** / max 24.6 ms, 0 drops, 0 skips.
  - 3-minute soak (179 samples, default 40 preset): host CPU **15.8%** of one core, WS 136.4 -> 138.7 MB (+2.3 MB), grab 0.51 / conv 0 / enc 2.85 ms, sentFps avg **119.48** (min 117, max 120.2), tablet presented avg **119.67**, E2E min 11 / p50 **22.9** / p95 **35.3** / p99 37.9 / max **38.2 ms**, **0 drops**, 93 credit skips, **0 adaptive steps** (target stayed 40 all 179 s), actual bitrate avg 19.6 Mbps.
  - Stream worker thread CPU dropped 31% -> 3%; three AVX2 conversion workers now idle (not woken in GPU mode).
- Not yet done: 30-60 min soak + external glass-to-glass latency, 2560x1600@120 extended dynamic-resolution stream mode, reboot persistence check, PresentMon, Adaptive Power Sync, release packaging.


## 2026-12-15 — Session 9 (Phase 4: Adaptive Power Sync + startup timing benchmarks)

- **Adaptive Power Sync (host + tablet)**:
  - Settings (3, persisted in `HKCU\Software\Limitless\syncMode`): `0 = AUTO` (AC 120 / battery 60), `1 = 120 FPS` (always 120), `2 = 60 FPS` (always 60). Host UI gained a `POWER SYNC` row with `AUTO / 120 FPS / 60 FPS` pills, mode description, AC/battery state and live target (`AC LIVE 120 FPS` / accent on 60). Window height 760.
  - Host registers `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` + handles `WM_POWERBROADCAST` / `PBT_POWERSETTINGCHANGE`; AC state read from `GetSystemPowerStatus` (events, no polling). On change: `applyPowerSync()` computes target (AUTO: AC 120 / battery 60), switches the VDD monitor only (`ChangeDisplaySettingsEx` on `\\.\DISPLAY9`, same resolution, **current position copied** so layout stays at (1920,0)), sends `DisplayInfo(1920,1200,hz)` control message (type 10) and wakes the stream worker.
  - Stream worker: dynamic `curFps` (120/60) → `Encoder::setFps()` via `nvEncReconfigureEncoder` (frameRateNum + VBV recalculated; fallback full re-init), dynamic `frameDurUs`, deadline reset + forced IDR; logs `stream fps 120->60 (reconfigure ok)`. Adaptive bitrate gets a 6 s settle grace after refresh changes.
  - GPU capture path fix: a VDD refresh change makes DXGI Desktop Duplication report access-lost and `Capture::init()` recreates the D3D11 device/NV12 texture. `Capture::generation` now increments on every init and the worker **rebinds the NVENC DIRECTX session** to the new device/texture (`encoder rebound after capture re-init (gpu gen=N)`), fixing a stall after the first refresh switch.
  - Tablet: `ControlListener.onDisplayInfo()` → `MainActivity.applyRefresh(hz)`: `Surface.setFrameRate(60/120, FIXED_SOURCE)` and `window.attributes.preferredDisplayModeId` to the 60 Hz panel mode (mode 2) / 120 Hz mode (mode 1). `surfaceCreated/Changed` use the requested rate; `applyMode` re-applies on returning to Display. Telemetry JSON now carries `power:{syncMode, ac, targetFps}`; `PcTelemetry` parses it; Six Eyes hero target label uses live target fps instead of hard-coded 120.
  - Verified 120→60: `power sync (manual mode 2)... targetFps=60 (was 120)`, `stream fps 120->60 (reconfigure ok)`, `power: VDD \.\DISPLAY9 1920x1200 -> 60Hz rc=0`, tablet logcat `host refresh request 60Hz (panel mode=2 60.000004Hz)`, stats **sentFps 60.0, devFps 58.6-62.7, E2E 12.5-15.0 ms, 0 drops**, `\\.\DISPLAY9 1920x1200@60 pos=1920,0`, DISPLAY1 still primary at 0,0.
  - Verified 60→120: encoder reconfigure `60->120 (reconfigure ok)`, VDD 120 Hz, tablet panel mode 1 120.0 Hz, streaming back to ~120 fps (GPU path rebound). Verified AUTO (AC online) → target 120. (AC-loss path shares the same target/display/tablet code path; cannot unplug adapter in this session.)
- **Startup timing benchmarks** (host launch with `--autolaunch`, measured from `%TEMP%\limitless_launch.log`; `first frame sent +Nms after launch` now logged unconditionally; launch timer atomic):
  - Cold (app force-stopped first, 3 runs): `am start` 484-500 ms, control connected 687-719 ms, **first frame 1046-1066 ms after `doLaunch begin`**; host process start → `doLaunch begin` 78-93 ms → ≈ **1.13-1.15 s** from host process launch to first frame sent.
  - Warm (app still running, 3 runs): `am start` 500-516 ms, control connected 516-532 ms, **first frame 875-881 ms after doLaunch** → ≈ **0.95-0.99 s** from host process launch.
  - Phase 4 targets: app visible < 500 ms (am start ~0.5 s, meets boundary); launch→visible→first frame < 1 s — warm meets (~0.98 s), cold is ~50-150 ms over (further gain possible by overlapping capture/NVENC init with `am start`).
- Not yet done: reconnection robustness (unplug/sleep recovery), 30-60 min soak + external glass-to-glass, dynamic 2560x1600@120 stream, PresentMon, release packaging.


## 2026-12-15 — Session 10 (full feature verification pass + host stability fixes)

### Fixed during verification
- **Host STOP/LAUNCH hang**: `telemetryThread` looped on `g_app.running` only and never exited on session disconnect; `disconnectAll()` joined it after closing `g_telSock`, deadlocking the UI thread (window "Not Responding") whenever STOP STREAM or a relaunch followed an active session. Added `g_telStop`; telemetry now sleeps in 100 ms slices; `disconnectAll()` shuts down all channel sockets before joins and closes them after joins.
- **Stale disconnect notification**: `controlReaderThread` posted `WM_APP+11` even when exiting because `disconnectAll()` intentionally shut it down; the queued message arrived after the next `doLaunch()` set `connected=true` and flipped the fresh session to disconnected (STANDBY), disabling the host mode rail and blocking resume from native modes. `WM_APP+11` is now posted only for unexpected control loss (`g_ctrlStop == false`).
- **Unexpected control loss** (tablet app force-stopped/killed) now also stops the video worker, resets stream stats, releases the cursor lock and sets "Disconnected from tablet app. Press Launch to reconnect."; one LAUNCH click reconnects (previously the first click acted as STOP because `streaming` stayed true).
- **Host UI state cleanup**: intentional mode switches no longer set "video connection lost"; status shows "Tablet in <mode> mode (native UI)"; stream stats are zeroed on stop (no stale CAPTURE/ENCODE/DECODE/E2E values); the primary CTA only stops when streaming and otherwise launches; tablet `stream_stop` sets "Stream stopped from tablet. Press Launch to resume."; removed temporary DPI/cursor debug logging, added low-volume diagnostics (deck exec/result, control reader exit, worker exit).
- **Cursor Lock RPC** no longer requires an active stream (clips to the VDD monitor rect via `EnumDisplaySettingsA`) so the Control Deck / Hybrid CURSOR LOCK tile works; still auto-released when a stream ends or a mode changes.
- **Launch timing baseline**: fixed `g_launchBeginUs == 0` on the first `nowUs()` call resetting the baseline in `startVideoStream()`; `first frame sent +Nms` now logs correctly for launches and as stream-start latency on resumes.

### Verified this session (evidence-backed)
- **Core link/display**: DISPLAY1 1920x1080@144 primary (0,0) + DISPLAY9 VDD 1920x1200@120 extended (1920,0); GPU NV12 path (grab 0.43-0.57, conv 0.00, enc 2.72-2.92 ms), sent/presented ~120 fps, 0 drops, E2E 9-30 ms; tablet HUD live; tablet 100% AC charging (24.5-24.7 C); adb forwards only `dd5697a0`; listeners 127.0.0.1 only; VDD `MttVDD.cat`/`MttVDD.dll` signatures Valid (SignPath Foundation).
- **CPU fallback** (`LIMITLESS_GPU=0`): "CPU staging path active", grab 1.18-1.20 / conv 1.27-1.38 / enc 3.7-3.95 ms, 119.8-120.2 fps, 0 drops, E2E 14-20 ms.
- **Cursor forwarding**: PMv2-accurate mapping (screen (2880,600) -> tablet (1277,797) vs expected (1280,800); (2020,100) -> (136,140) vs (133,133)); hidden on the laptop display and over an expanded Island. Initial apparent mismatch was a DPI-unaware test harness artifact, not the host.
- **Touch forwarding**: tablet taps (1280,800)/(1400,760) injected mouse down/up at screen (2880,600)/(2970,570), received by a test window on the VDD display.
- **Island**: hover expand (250 ms) + host click interception, auto-collapse when the cursor leaves (0 diff vs clean display), touch activation in native modes, tabs switch mode with collapse; quick actions: VOL- -> "VOLUME -2" (LAST ACTION), MIC MUTE -> "N/A IN THIS BUILD", CURSOR LOCK (0,0-3840,1200 -> 1920,0-3840,1200 -> unlocked), BENCH toggle, DISCONNECT -> stream stops + host Ready/Launch recovers.
- **Modes**: Six Eyes live telemetry (GPU 12% 51 C 20 W 1.4/8.0 GB, CPU util 9-14%, RAM 12.8-12.9/15.6 GB, ping 24 ms, active window OpenCode.exe; Game FPS, CPU temp, stream metrics N/A as intended); Control Deck (Screenshot -> new 1920x1080 PNG `Limitless_20261215_075820.png`; Explorer -> "Vishu - File Explorer" + `OPENED C:\USERS\VISHU`; High Performance / Power Saver switched powercfg schemes, restored Balanced; Move Window moved test window (120,140) -> (2630,450) centered on VDD; Volume + -> "VOLUME 2"; Cursor Lock clip toggle; Sleep -> branded confirm sheet, CANCEL dismissed); Hybrid (snapshot + Quick Deck; Screenshot -> `Limitless_20261215_080020.png` + strip); Display resume after native modes restores the GPU stream ~120 fps / 0 drops without relaunch; host mode rail -> tablet (HYBRID, SECONDARY) and Island -> host both directions.
- **Bench overlay**: host dual-screen board + tablet overlay toggled by Island BENCH and the HUD pill; live both sides (120.1 vs 122.0 fps, decode 6.6 ms, E2E 10.5 ms, 0 drops).
- **Adaptive bitrate**: preset 60 -> `40->60 (preset)` then `60->40 (adapt down skips3s=19)`; host shows `AUTO 40`; after the 60->120 refresh transient `40->25` then auto-recovery `25->40 (adapt up calm=30)` restored stable 120 fps / 0 drops; preset 40 click resets.
- **Power Sync**: 60 FPS -> VDD 60 Hz rc=0, `stream fps 120->60 (reconfigure ok)`, GPU encoder rebound gen 2/3, tablet panel mode 2 60.000004 Hz, sentFps 60.0 / presented 58.5-59.9 / E2E 12.7-15.0 ms / 0 drops, layout stays (1920,0), DISPLAY1 primary unchanged; 120 FPS / AUTO -> VDD 120 Hz, panel mode 1 120.00001 Hz, back to 120 fps; persisted `syncMode=2` across host restart -> startup mode=2 targetFps=60, VDD 60 Hz, 60 fps stream, tablet panel mode 2; restored AUTO (`syncMode=0`).
- **Reconnection**: host STOP STREAM -> LAUNCH (responsive, new session, first frame +926 ms); Island DISCONNECT -> host Ready/LAUNCH -> relaunch; tablet app force-stop -> control loss detected within ~1 s, stream stopped/Ready, single LAUNCH click -> `am start` -> first frame +1277 ms -> 120 fps / 0 drops.
- **Startup timing**: current build first-frame logs +861/+870/+884/+902/+926 ms typical launch; Session 9 cold/warm table remains valid; cold force-stop reconnect +1277 ms.

### Not yet working / not verified (honest gaps)
- PresentMon game FPS: not implemented (N/A; panel says PRESENTMON OFFLINE). CPU temp / fan RPM / ASUS ACPI profile: N/A. Mic mute: N/A in this build.
- Dynamic 2560x1600@120 stream mode: not implemented (stream is 1920x1200 native VDD).
- Untested: real AC unplug event (manual 60/120 settings exercise the same target/display/tablet path), USB unplug / sleep-resume / reboot recovery + VDD persistence across reboot, external camera glass-to-glass latency, 30-60 min continuous soak, actual Sleep/Shutdown/Restart execution (only confirm/cancel sheet verified), Task Manager / YouTube / Spotify / Discord / media keys / Mute (not exercised to avoid UAC/browser/playback side effects; same whitelisted `executeDeck` + `keyTap` paths as verified Screenshot/Explorer/Volume), Island VOL+ (same `volume +2` RPC as verified Deck Volume+).


## 2026-12-15 - Session 11 (deep bug hunt: static analysis + hit-and-trial)

### Fixed and re-verified
- **Island hover collapsed 400 ms after leaving the top strip** (host hides the cursor while over the panel, sending `visible=false`; `IslandView` required `visible` for panel/zone hover). Hover/panel detection now uses cursor coordinates; verified hovering over CURSOR LOCK for 1.1 s then clicking locks the cursor, and second hover unlocks.
- **Backgrounding the app wedged the stream** (Home/Back on Android 12+ stops the activity and destroys the SurfaceView; decoder failed with `surface has been released`, host worker blocked in `sendAll` and stayed "LIVE" forever; returning via launcher showed a black screen and overwrote the live session token with 0 because the launcher intent has no token extra). Added: `onStop` sends `stream_stop`, `onStart` sends new whitelisted `stream_start` (host `g_resumePending` handles rapid stop/start races), `onNewIntent` ignores token 0, host video/control/telemetry sockets get SO_SNDTIMEO/SO_RCVTIMEO, host closes stale video socket on restart. Verified Home and Back: stream stops cleanly, returning resumes with first frame +410-445 ms, 120 fps, 0 drops, no token log.
- **Stale HUD/telemetry after PC link loss**: HUD kept last FPS/E2E and Six Eyes showed stale GPU/CPU/stream values with only LINK STANDBY. `ControlChannel` now clears `PcTelemetryStore`, resets stats, and `VideoServer` zeroes fps on disconnect -> HUD "WAITING FOR STREAM", Six Eyes all N/A, LINK STANDBY.
- **Double-click primary CTA**: two quick clicks on STOP relaunched the session; two on LAUNCH stopped it. Added completion-based 600 ms debounce; verified both cases.
- **Stuck left mouse button**: stopping the stream while a tablet touch was held left Windows LMB down (flag reset without MOUSEEVENTF_LEFTUP, and UP in letterbox region returned early). Added `releaseInjectedTouch()` in all teardown paths; verified LButton up after STOP during held touch.
- **Concurrent Screenshot requests collided** on the same second-resolution filename. Serialized with a mutex + unique `_mmm` suffix; two rapid taps produced `Limitless_20261215_093005.png` and `Limitless_20261215_093005_270.png`.
- **Stale island state across reconnect** hid the cursor over the invisible island region. `islandExpanded`/rect reset on disconnect/control loss/launch; verified cursor visible in old island area after force-stop + Launch.
- **Cursor Lock could stay active on control loss** when the worker had already been joined (host UI mode switch): global ClipCursor/cursorLocked release moved out of the worker-only branch in WM_APP+11.
- **Tablet Six Eyes showed hardcoded `TARGET 120 FPS`** in the pipeline header and hero even under 60 FPS Power Sync; pipeline bar normalized to 120. Now uses live/telemetry target (`TARGET 60 FPS` verified in Six Eyes at 60 FPS).
- **Fake/placeholder telemetry**: ping failure was sent as 0 ms and CPU util as -1%; GPU name was hardcoded "NVIDIA RTX 4060 Laptop GPU" despite loading `nvmlDeviceGetName`. Now JSON `null` for unavailable CPU/ping/battery (tablet shows N/A) and GPU name comes from NVML (verified "NVIDIA GeForce RTX 4060 Laptop GPU").
- **Control Deck argument validation** (spec: schema-validated RPCs): `launch_app` restricted to notepad/calc/mspaint, `open_url` to the 3 exact UI URLs, `open_folder` to `%USERPROFILE%`; verified Explorer still opens and screenshots work. Destructive ops still rely on client-side confirm (see open items).
- **Socket robustness**: host handshake bounded with SO_RCVTIMEO 1.5 s; per-channel SO_SNDTIMEO (video 2.5 s, control 0.4 s, telemetry 1 s); tablet no longer performs the handshake inline on the accept thread (3 s timeout per connection) -> a stalled local client can no longer block new connections. Worker now has a capture watchdog (3 s, 2 re-init attempts) and encoder error re-init instead of infinite silent loops; early init failures clean up stats/cursor/touch and notify the UI.
- **Device guard** now also checks `ro.product.model == 21051182G`; `findAdb` no longer hardcodes `C:\Users\Vishu\...` (uses LOCALAPPDATA/USERPROFILE candidates, UTF-8 path conversion fixed).
- **Adaptive bitrate full re-init** used hardcoded 120 fps instead of `curFps` (wrong VBV/fps after a 60 fps Power Sync change); fixed.
- **VDD identification**: `capture` never matched "Virtual Display" (friendly name is "Generic PnP Monitor") and overwrote `g_vddDisplay` with any non-primary display, switching that display's refresh. Now uses `detectVddDisplay()` name matching and only switches the real VDD (log shows `secondary vdd`).
- Host UI gates the `AUTO xx` label on streaming (no stale label when idle).

### Open bugs / limitations found (not fixed in this pass)
- No single-instance mutex: two `Limitless.exe` windows/processes coexist; the second with `--autolaunch` steals the session; both share logs/registry/power notifications.
- Destructive RPCs (`sleep`/`restart`/`shutdown`) still execute on the host without host-side confirmation (only the tablet confirm sheet guards them); token 0 disables handshake auth (documented dev mode).
- `media` unknown key defaults to play/pause; `power_profile` unknown profile defaults to Balanced; JSON arg parsing is naive (no schema/type/length enforcement beyond op checks).
- RPCs report success without checking API results (`move_window` ignores SetWindowPos, `cursor_lock` ignores ClipCursor, `keyTap` ignores SendInput) -> false success over elevated windows / UIPI.
- Concurrency/UB: `g_geo.capRect` written under mutex but read unlocked (screenToStream/cursor thread); SOCKET globals are non-atomic across threads; `g_lastCursor` vector race.
- `doLaunch`/`verifyTablet`/`ensureForwards` run adb + connects synchronously on the UI thread (~1.2-1.5 s freeze); bounded handshake can still block up to 1.5 s.
- VDD refresh-switch failure is not surfaced (targetFps/tablet/encoder still switch); `vddSetRefresh` can be called concurrently from worker capture re-init and UI power sync.
- Sleep/resume: no PBT_APMSUSPEND handling; after system sleep the session requires manual Launch.
- Screenshot captures primary monitor only via BitBlt without CAPTUREBLT (layered windows may be missing).
- Island: hover-expanded panel never auto-collapses if the host stops sending cursor packets; repeated taps during the collapse animation are swallowed (COLLAPSING state ignores zone taps); host's zoneX/zoneWidth/zoneHeight config is ignored by the tablet (hardcoded zone).
- Tablet Bench overlay has no touch handler: taps on the board fall through to the PC desktop; it sits above CursorView (cursor hidden beneath it).
- Multi-touch unsupported (pointer 0 only, second finger jumps); touch mapping uses stale stream size if geometry ever changes.
- VideoDecoder holds a fixed Surface; codec error releases codec from the callback thread; decoder errors are only logged/RequestIdr (never surfaced in UI). Backgrounding is now handled by stream_stop/start, but other surface loss (e.g. screen off/multi-window) can still wedge until reconnect.
- Telemetry/Control accept loops allow multiple connections; `current`/`out` replacement races can duplicate/mix packets from an old txLoop/writer; no connection cap.
- Malformed telemetry JSON is silently ignored (stale values); DashboardView stream/game history deques are not cleared on disconnect (old chart samples mix after reconnect); CursorView/Dashboard/Bench tickers keep running while views are GONE; `hudVisible` is dead code.
- Host telemetry loop period is 1 s + work (ICMP timeout up to 800 ms) -> 1-1.8 s.
- Protocol/docs mismatches: app version 0.1.0 vs host handshake 0.2.0; T_ISLAND_CONFIG 16 bytes sent vs 12/13 documented; sample JSON fixed in protocol.md; ping interval corrected to ~500 ms.
- `driver/install_vdd.ps1` is not idempotent (rerunning registers another root device instance / re-imports the driver) and does not check pnputil/SetDisplayConfig exit codes.


## 2026-12-15 - Session 12 (fixing the open bug list, round 2)

### Fixed + verified
- **Single instance (O1)**: named mutex `Local\LimitlessHostSingleInstance`; second launch now focuses the existing window and exits (verified: second process exited, 1 process alive).
- **Host-side destructive confirmation + token auth (O2)**: `sleep`/`restart`/`shutdown` now require `{"confirm":true}` (tablet confirm sheet sends it only after user confirms; Cancel verified not to send). Device handshake now rejects token 0/mismatch (`expectedToken != 0 && token == expectedToken`); protocol doc updated. Host connects fine with the strict token.
- **Strict RPC schema (O3/O4)**: replaced naive JSON helpers with a strict flat-JSON object parser (no duplicate keys/nesting; single whitelisted key per op; no-arg ops require `{}`). `media` only prev/playpause/next/stop; `power_profile` only high/saver; `volume` numeric; results now reflect real API outcomes (`ClipCursor`, `SetWindowPos`, `SendInput` failures return errors). Verified via Deck: screenshot, volume, cursor lock/unlock (ClipCursor verified), Explorer, Sleep confirm+Cancel (no exec logged).
- **Async launch (O6)**: `doLaunch` runs on a worker thread with `launchBusy` guard; UI click returns in ~108 ms and stays responsive during launch (verified Responding=True); status "Launching tablet app..." shown.
- **Concurrency (O5)**: `g_geo` capture rect is now atomic (capL/T/R/B), SOCKET globals and `g_lastCursor` are atomics, `adbPath` mutex-protected, control reader uses a local socket snapshot.
- **Stream lifecycle reconciler (rapid mode switching)**: all worker stop/start decisions now happen on the UI thread from a desired-state flag (`g_wantStreaming`, `reconcileStream()`); control-thread mode changes only update mode + desired state. Verified Deck/Display x3 rapid touch-island cycles (all 6 modes registered, stream auto-recovers, 120 fps/0 drops, first frame +488 ms). Unexpected worker exits clear the desired flag so reconcile never auto-restart-loops on errors.
- **Worker/socket robustness (O7/O24)**: worker closes its video socket on exit; `vddSetRefresh` serialized with a mutex and failures surfaced in the host error line; telemetry loop is fixed-cadence (1 s, 100 ms slices) with 400 ms ICMP timeout.
- **Sleep/resume (O8)**: `PBT_APMSUSPEND` records active state, `PBT_APMRESUMEAUTOMATIC/SUSPEND` posts `WM_APP+21` which re-detects the VDD, re-applies Power Sync and auto-relaunches the previous session (code-level; real sleep not executed in this session).
- **Tablet lifecycle/config**: Island now auto-collapses when the control link drops (`onControlDisconnected`), re-expands from COLLAPSING on a new zone tap, and honors host `zoneCenterPermille/zoneWidthPermille/zoneHeightPx` (+ hover/dismiss/anim); config plumbed through `ControlListener.onIslandConfig` (verified hover at stream y=60 stays expanded, collapse when leaving, auto-collapse on host STOP).
- **Bench overlay (O11)**: cursor layer is above the bench board and the board consumes touches inside its panel; HUD tap no longer leaks its ACTION_UP to the PC (CursorView `hudTouchActive`, Activity ignores UP without DOWN). Verified HUD toggle + board tap leave host cursor untouched at (200,200), HUD still toggles bench.
- **Multi-touch (O12)**: single-active-pointer tracking in `MainActivity.onTouchEvent` (secondary fingers ignored, active pointer UP/CANCEL handled via pointer index).
- **Decoder (O13/O14/O15/O16/O18)**: codec resets are deferred to the video thread (no MediaCodec stop/release from callback threads); Control/Telemetry channels close the previous socket on a new connection and telemetry txLoop uses its own OutputStream; malformed telemetry clears stale values; chart history clears on disconnect; tickers only run while visible; local battery refreshed every 1 s in native UI; `onStop` uses `lastPresentedUs` freshness; pre-layout cursor/island packets are deferred with `postOnAnimation`.
- **Misc**: screenshot uses `SRCCOPY | CAPTUREBLT`; `findAdb` prefers standard SDK/platform-tools locations then PATH; `Proto.VERSION_NAME` aligned to 0.2.0; `driver/install_vdd.ps1` skips device registration when a `ROOT\MTTVDD\*` device exists, warns on pnputil rc, exits 1 on ERROR.
- **Regression checks**: Home/Back pause->resume (+377 ms first frame, 120 fps, 0 drops, token preserved); rapid island cycles; single instance; async launch; strict Deck ops; bench touch handling; strict token connection.

### Still open / not yet verified
- Real AC unplug, real system sleep/resume, USB unplug/reboot recovery, VDD persistence across reboot.
- Decoder `lastError`/reset count still not surfaced in the tablet UI; `hudVisible` remains dead code; Game FPS / PresentMon, CPU temperature, fan RPM/ASUS ACPI, mic mute remain N/A/unimplemented; dynamic 2560x1600@120 stream mode not implemented.
- `VideoServer` does not explicitly close a previous connection socket on a new connection (only stops the previous decoder); cached `acOnline` vs fresh battery `ac` in the same telemetry JSON can differ after a missed power event.
- Not exercised: media keys, mute, task manager, YouTube/Spotify/Discord tiles, actual Sleep/Shutdown execution.


## 2026-12-15 - Session 13c (cursor overlay in all modes)

### Bug
- Host cursor was only streamed in Secondary Display mode (`streaming && mode == 0`), and the tablet hid
  `CursorView` + ignored `CursorState` in Six Eyes / Control Deck / Hybrid.

### Fix
- Host `cursorSenderThread` now streams `CursorState` whenever connected (survives video suspension; VDD capture
  geometry stays valid while the worker is stopped).
- Tablet `MainActivity`: `CursorView` stays visible in every mode; `onCursor`/`applyCursor` no longer drop native-mode
  updates. Island hover coordinates are still fed only in Secondary Display mode.
- `CursorView`: the stream HUD pill (FPS/latency/drop) and its tap target are drawn only in Secondary Display;
  the pointer arrow itself renders above DashboardView (and above Island) in all modes.

### Verified (screenshots, 2560x1600)
- Secondary Display, Six Eyes, Control Deck, Hybrid: moving the host cursor into the VDD region shows the white pointer
  at the mapped tablet position in each mode (pixel-diff vs cursor-on-laptop: ~267-1235 changed px in the cursor crop);
  moving back to the laptop hides it.
- No stream HUD pill in native modes (bottom-left shows native "LINK ACTIVE" instead); HUD still present in Secondary.
- Switching Hybrid -> Secondary resumed the stream (~118-120 fps, 0 drops).

## 2026-12-15 - Session 13b (Island pointer visibility + hover feedback fix)

### Bug
- When the expanded Limitless Island opened under the host cursor, the pointer disappeared and the panel appeared
  on top of it, leaving the user unable to see/aim at Island controls.

### Fix
- Host: stopped hiding the cursor (`CursorState.visible=false`) while the cursor is over the expanded Island.
- Tablet: `cursorView.bringToFront()` after `root.addView(island)` keeps the native pointer drawn above the Island
  panel (ConfirmOverlay stays on top).
- IslandView: tracks `hoverHit` from host cursor coordinates; mode tabs and quick actions draw hover fill/border/icon/
  label highlights. Hover state clears on collapse/dismiss.

### Verified
- Hover top-center zone -> panel expands; screenshot shows the white pointer clearly rendered over the panel.
- Hover CURSOR LOCK: action button gets orange hover ring/icon; click executes `cursor_lock` (ClipCursor updated
  3840x1200 -> 1920x1200 display rect).
- Hover VOL - and click -> deck `volume {"delta":-2}` ok; MIC MUTE click -> deck `mic_mute` dispatched (host returns
  `N/A in this build`).
- Moving cursor away auto-collapses the panel; host unaffected (~119-120 fps streaming, 0 drops).

## 2026-12-15 - Session 13 (real 120 Hz presentation fix: GPU RGB video path)

### Root cause
- User reported the tablet extension felt laggy/jittery and not 120 fps even though host/tablet counters showed ~120 fps.
- Measured **actual on-screen presentation** with `dumpsys SurfaceFlinger --latency <BLAST layer>`: the MediaCodec SurfaceView video layer (NV12 tiled private format, HWC DEVICE overlay, ROT_90 + 1.333x scale) latched at only **60-90 fps** (median 16.6 ms, intervals exact 2x vsync) while the panel was genuinely in 120 Hz mode (120 Hz mode duration counter increasing; vsync period 8.33 ms) and the decoder was outputting 109-119 buffers/s (verified with temporary output-rate logging). Forcing 60 FPS host mode latched exactly 60.2 fps; forcing 120 gave 66-116 fps. Native-size (unscaled) video did not help; removing `Surface.setFrameRate()` hints did not help. The HWC/NV12 video-overlay path was the bottleneck, not host send/encode, decoder callbacks, or GPU scaling.
- Launcher UI swipes latched at median 8.34 ms (~108 fps) proving the display/SF/GPU can do ~120 for RGB layers.

### Fix
- New `VideoGlView` (GLSurfaceView + GLES2 external OES texture): MediaCodec renders into a SurfaceTexture; a single textured quad draws it on the GPU and swaps RGB buffers through SurfaceView, so HWC handles an RGB layer instead of the NV12 video overlay. RENDERMODE_WHEN_DIRTY, one quad per decoded frame; `VideoServer`/`VideoDecoder` use the SurfaceTexture Surface (`AppState.surface`).
- MainActivity switched from SurfaceView to `VideoGlView`; removed `Surface.setFrameRate()` hints (panel refresh remains controlled by `preferredDisplayModeId`); added `onPause/onResume` GL lifecycle calls; safe detach releases SurfaceTexture on the GL thread.
- Also cleaned up decoder debug logging added during diagnosis.

### Verified (SurfaceFlinger latch measurements at full 2560x1600@120)
- Motion test (animated window on VDD): **118-119 fps latch, median 8.33 ms**, host sent ~120, tablet devFps ~119-121, drops 0, E2E 11-19 ms.
- Idle static desktop: GL layer may idle at ~60-90 (no visible change); UI animations run at 120.
- 60 FPS Power Sync: latch 60.2 fps median 16.66 ms; back to 120: latch 116.3 fps median 8.34 ms; panel modes switch.
- Deck -> Display via touch Island: resumes at 115-117 fps latch (median 8.33 ms), 120 fps host.
- Home/Back background pause -> return: `stream_stop` -> `stream_start`, first frame +175-445 ms, latch 117-118 fps, no crashes.
- Force-stop -> single LAUNCH: reconnect works, latch 118.1 fps, no crashes.
- Island expand animation: gfxinfo 28 frames, **0% janky**, 50th 8 ms / 90th 10 ms (previously 14 frames, 78% janky / 50th 21 ms).
- Host adaptive stayed at preset 40 in fresh runs (tgt=40), tablet battery 100% charging, temp 26 C.



## 2026-12-15 - Session 14 (real 120 Hz feel: host pacing + capture jitter ring + tablet lockstep vsync presentation + 250 Hz cursor)

### Diagnosis (measured, not inferred)
- Host `sentFps` hid three real jitter sources:
  1. **Capture polling duplicates/timeouts**: primary panel is 144 Hz, VDD is 120 Hz; DWM/VDD desktop frames arrive lumpy (LastPresentTime gaps 4-21 ms, timeouts 10-30/s with poll-per-frame), causing host to re-encode the same frame / skip frames irregularly.
  2. **Pacing bursts**: 4 ms credit-limiter busy-wait + absolute deadline catch-up compressed frames after any stall (NVENC 4-15 ms spikes, DXGI `ReleaseFrame` 2-14 ms stalls) into clusters; tablet saw arrival gaps <4 ms and >12 ms.
  3. **Tablet presentation**: `GLSurfaceView` WHEN_DIRTY latched ~117-119 fps with 16.7 ms gaps; async SurfaceTexture dropped/reordered when callbacks clustered; TextureView was tested and rejected (SF window layer 92 fps, mean 10.87 ms, 148/500 intervals >12 ms); single-buffer SurfaceTexture is rejected by the OMX decoder (`configure/start failed`). `CursorState` was sent every 16 ms (~60 Hz), so pointer motion was 60 fps on a 120 Hz panel.
- SurfaceFlinger `--latency` on the GL video layer showed ~117-119 fps with 2-4% 16.7 ms intervals; host E2E drifted to 60-90 ms when credit cap 10 let backlog accumulate.

### Fix
- **Host (limitless.cpp)**:
  - Stream worker thread `THREAD_PRIORITY_HIGHEST`; high-res waitable timer pacing with 300 us spin margin; late frames restart the 8.33 ms cadence instead of compressing catch-up bursts (`loopLate` when >900 us late).
  - Credit limiter made non-blocking (cap 5, skipped slot stays on grid; no 4 ms busy-wait); adaptive bitrate pressure threshold raised to >=24 credit skips over 3 s so normal latency-cap skips (2-4/s) never trigger false 40->25 quality drops/resets.
  - 4-slot BGRA capture jitter ring: Desktop Duplication pumped during the pacing idle window (when >1.3 ms slack), newest 2 frames retained, prefill 2 frames at start; each 8.33 ms slot converts the oldest queued frame to NV12 via pre-created VideoProcessor input view + single Flush before NVENC (fresh frame every slot; no duplicates, no per-frame view creation).
  - Cursor sender polls `GetCursorPos` every 4 ms on a high-res waitable timer (~250 Hz, sends only changed coordinates) instead of `Sleep(16)`.
- **Tablet**:
  - `VideoDecoder`: decoded output buffers are held in FIFO `outQueue` and released by `releaseNextFrame()` exactly once per display vsync from the renderer (`AppState.releaseNextDecoded`); bounded lookahead `MAX_IN_FLIGHT=2`, `QUEUE_CAP=2`; stats/credit feedback (`renderedSeq`, `fpsPresented`, `lastPresentedUs`) update at release.
  - `VideoGlView`: `RENDERMODE_CONTINUOUSLY` (swaps a buffer every panel vsync so SF never misses a composition) + `updateTexImage()` every draw + lockstep release; GL thread priority `URGENT_DISPLAY`. No listener/drop path.
  - `VideoServer`: video socket thread priority `URGENT_DISPLAY` + `TCP_NODELAY`; installs/clears `releaseNextDecoded`.
  - `ControlChannel`: VStats feedback every 5 ms (~200 Hz) for tighter credit accounting (rate windows still 250 ms).
  - `MainActivity`: GL rendering runs only while resumed AND in Secondary Display; pauses when switching to Six Eyes / Deck / Hybrid and resumes on return (preserves the continuous-renderer perf win without burning GPU in native modes).
  - Cursor overlay keeps host-cursor coordinates in all modes; host 250 Hz updates; CursorView renders on the UI thread at display cadence.

### Verified (2560x1600@120 panel, SurfaceFlinger `--latency` on SurfaceView BLAST layer)
- **Presentation cadence (final)**: 500 intervals mean **8.33 ms / 120.0 fps, max 8.85 ms, 0 intervals >12 ms, 0 <6 ms** (before: 117-119 fps with 16.7 ms gaps). Lockstep debug counters before cleanup: 120.0 draws/s, 117-119.5 texture updates/s, seq skips = 0 (ordered FIFO), only ~1-2 duplicate vsyncs per 2 s.
- **Host**: loop 8.33 ms stable; sent 116-120 fps (cap 5 intentionally limits queue latency; 0-4 non-blocking skips/s), tablet devFps 113-121, E2E **28-42 ms** (was 55-90 ms with backlog), drops 0, capFps 115-120, grab ~0.3 ms, enc ~2.7 ms, send ~0.07 ms; adaptive stayed at preset 40 with 0 false steps during 15 s and after Home/Back.
- **Cursor motion**: compiled 250 Hz cursor probe (750 moves/3 s); tablet `gfxinfo` 346 frames / 3 s (~115 fps), **0% janky**, p50 7 ms, p90 8 ms, p99 9 ms (was ~65 fps / matching 63 Hz host updates).
- **Mode switching (host rail Secondary -> Six Eyes -> Deck -> Hybrid -> Secondary)**: no crashes; stream stops/resumes; first frame +312 ms; SF latency after return mean 8.33 ms / 120 fps max 9.33 ms; cursor overlay remains present in all modes.
- **Home/Back -> return**: `stream_stop` -> `stream_start`, first frame +341 ms, host sent 116-118 fps, E2E 34-37 ms, SF 120.0 fps max 8.6 ms, no crashes.
- **Force-stop -> single Launch**: reconnects, sent 115-120 fps, devFps 122, E2E 33 ms, 0 drops, no crashes.
- **Power Sync 60 FPS**: host sent 60.0 fps, tablet devFps 58.7-59.3, E2E 27-31 ms, skip 0, drops 0; host log: tablet `host refresh request 60Hz (panel mode=2 60.000004Hz)`. Note: during this check SurfaceFlinger `mActiveSfDisplayMode` stayed at 120 Hz (MIUI display policy), so the panel still swapped 120 with duplicated 60 fps content; 120 FPS restore verified E2E 25-30 ms, SF 120.0 fps max 8.55 ms. (Panel refresh reduction behavior unchanged from prior build; follow up if battery saving matters.)
- Tablet battery 100% charging, temperature ~29.5 C; host responding; tablet errors: only one benign decoder-stall warning during background pause (stream closed immediately after).


## 2026-12-15 - Session 15 (Display Lock replaces Cursor Lock: per-display confinement + unlock hotkey)

### Bug / request
- Old `cursor_lock` was a VDD-only ClipCursor toggle: it only targeted the tablet rectangle, auto-released on stream stop / mode change / tablet disconnect, and had no keyboard unlock path. The user wanted a Display Lock that keeps the cursor on whichever screen is locked (laptop or tablet) until a configurable keybind/combo is pressed.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - New Display Lock module: resolves monitors via `EnumDisplayMonitors`/`GetMonitorInfoW` (primary = Laptop, VDD device = Tablet via `detectVddDisplay`/`EnumDisplaySettingsA`, other monitors = Display). Lock applies `ClipCursor` to the full monitor rect; a 4 ms watchdog in `cursorSenderThread` (mutex-serialized with release) re-asserts the clip and clamps `SetCursorPos` if Windows or another app resets/modifies the clip.
  - Global unlock hotkey via `RegisterHotKey(hwnd, ...)`: default **Ctrl+Alt+L**, combo configurable in `HKCU\Software\Limitless\displayLockKey` (REG_SZ, tokens `Ctrl/Alt/Shift/Win + A-Z/0-9/F1-F24/Space/Tab/Enter/Esc/Home/End/PageUp/PageDown/Insert/Delete/Backspace/arrows`, at least one modifier unless F-key). If the configured combo is invalid or already taken, falls back to Ctrl+Alt+L / Ctrl+Alt+Shift+L / Ctrl+Alt+F10 and logs the registered combo. Hotkey toggles: unlocked -> lock cursor to the display currently containing it (laptop, tablet or any monitor); locked -> release clip.
  - Host UI gained a **DISPLAY LOCK** row (window height 840): `LAPTOP` / `TABLET` buttons lock to that display (Tablet button also moves the cursor to the tablet center if outside); while locked both buttons are disabled and the row shows `LOCKED: <display> - <hotkey> TO UNLOCK`. Row/status updates via `InvalidateRect`.
  - Lock persists across video stop, mode switches, tablet app disconnect, and stream failures; `ClipCursor(nullptr)` auto-releases were removed from stream worker, `disconnectAll`, `reconcileStream`, and control-loss handlers. Release only via unlock hotkey, host exit (`WM_DESTROY`/app exit unregister + ClipCursor(nullptr)), or if the locked display disappears (`WM_DISPLAYCHANGE` re-resolves device, updates rect, or releases if missing).
  - Replaced Deck RPC `cursor_lock` with `display_lock` (`{}`): if unlocked, locks cursor to the Tablet/VDD display (moving cursor into it if needed); if already locked, leaves the lock untouched and returns `ok=0` with `"display locked to <display> (<hotkey> to unlock)"`. No RPC unlock path — only the hotkey.
- **Android**:
  - `DashboardView` Control Deck / Hybrid tiles renamed `Cursor Lock` -> `Display Lock` (subtitle `LOCK CURSOR TO TABLET`, op `display_lock`).
  - `IslandView` quick action `CURSOR LOCK` -> `DISPLAY LOCK` (`display_lock`); `MainActivity.onIslandQuick` maps it to `sendDeck("Display Lock", "display_lock", "{}")`.

### Verified on Windows + tablet
- Hotkey registered: `display lock hotkey registered: Ctrl+Alt+L (configured)`.
- **Laptop lock (hotkey with cursor at 500,500)**: ClipCursor `0,0-1920,1080`; attempt `SetCursorPos(2600,500)` -> cursor clamped `1919,500`; hotkey unlock -> clip `0,0-3840,1200`.
- **Tablet lock (hotkey with cursor at 2600,500)**: clip `1920,0-3840,1200`; attempt `SetCursorPos(500,500)` -> clamped `1920,500`; external `ClipCursor(nullptr)` reset re-asserted to tablet rect within 100 ms by the watchdog; hotkey unlock restored full desktop clip.
- **Host UI**: clicking LAPTOP locked `0,0-1920,1080`; clicking TABLET locked `1920,0-3840,1200` and moved cursor to tablet center `2880,600`; hotkey unlocked both; UI row rendered with `LAPTOP` / `TABLET` buttons and `Ctrl+Alt+L TOGGLE / LOCK CURRENT DISPLAY`.
- **Tablet UI (Island quick action)**: `deck exec: display_lock args={}` -> `deck result: display_lock ok=1 display locked to Tablet (Ctrl+Alt+L to unlock)` while clip became `1920,0-3840,1200`; second click while locked returned `ok=0 display locked to Tablet (Ctrl+Alt+L to unlock)` with clip unchanged; hotkey unlocked.
- **Persistence**: laptop lock survived host mode switch Secondary -> Six Eyes and a STOP STREAM / `disconnectAll`; unlock hotkey worked while disconnected; relaunch restored streaming (sent ~118-119 fps, E2E 35 ms, drops 0).
- **Custom keybind**: `HKCU\Software\Limitless\displayLockKey = "Ctrl+Alt+Shift+F9"` -> registered `(configured)`, Ctrl+Alt+Shift+F9 locked/unlocked laptop correctly; value removed -> default `Ctrl+Alt+L (configured)` restored.
- **Host exit**: closing Limitless window while locked released ClipCursor back to `0,0-3840,1200`.
- Host UI screenshot verified (no missing glyphs), tablet mode switches with renamed tiles caused 0 crashes, streaming remained ~116-119 fps.


## 2026-12-15 - Session 16 (constant 120 Hz on tablet: ns-grid host pacing + deeper jitter absorption + steady FPS HUD)

### Diagnosis
- SurfaceFlinger composition was already ~120 fps after Session 14, but the host pacing loop used an integer-microsecond absolute deadline that was reset to the actual send time after any >900 us lateness; stalls permanently lost schedule time, so capture/send seconds dipped (115-120 fps) and credit cap 5 skipped 1-4 slots/s. The tablet decoder was also starved at `MAX_IN_FLIGHT=2` / `QUEUE_CAP=2` (occasional underruns appeared as repeated frames / higher lag).
- Host credit cap 12 with `MAX_IN_FLIGHT` sweeps showed lower lookahead does not reduce latency: MI2 hit the 12 cap (up to 9 credit skips/s, E2E 80-108 ms), MI3/4 had more late releases/backlog (inflight 8-12, E2E 69-96 ms); MI6 absorbed USB/DWM + decoder callback jitter with the lowest steady backlog (inflight 5-8) and zero skips.
- The 250 ms FPS sample window + 5 ms sleep quantization made the reported tablet FPS bounce 111-123 even when SF was exactly 120.0 fps.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - Nanosecond slot grid `idealSlotNs` using `frameDurNs = 1e9/curFps` (8,333,333 ns at 120 Hz); phase error tracked in `phaseErrNs`; late slots recovered gradually at <=0.2 ms/frame (`kMaxSlewNs=200000`) instead of bursts or resetting cadence; stalls >8 ms rebase (`kRebaseErrNs=8000000`). All paths (credit skip, capture miss, encode error, normal frame) call `advanceSchedule()`.
  - `paceWait()` pumps GPU Desktop Duplication in 0.5 ms slices whenever >=1.3 ms slack remains, then waits on the high-res waitable timer to 300 us before deadline and spins.
  - Non-blocking credit limiter `kCreditCap=12`, bounded startup prime depth `kPrimeCap=6` (env `LIMITLESS_CREDIT` override still supported). Steady state `skip=0`; adaptive bitrate ladder / threshold >=24 skips over 3 s unchanged (bitrate still adapts before any frame-rate change; no 60 fps fallback).
- **Tablet**:
  - `VideoDecoder`: `MAX_IN_FLIGHT=6`, `QUEUE_CAP=3` (FIFO lockstep release to SurfaceTexture unchanged otherwise). Chosen from the measured sweep as the best zero-underun latency.
  - `ControlChannel`: `fpsPresented`/`fpsDecoded` computed over a rolling 1 s window (four 250 ms buckets) instead of a single 250 ms bucket, so the HUD/host console show steady ~120.0 instead of sampling noise.

### Verified (2560x1600@120 tablet panel; 1920x1080@144 primary + 1920x1200@120 VDD)
- **Idle 20 s (fresh app + host)**: host sent 119.6-120.4 fps (capFps 118.9-120.4, capture 120.0, encode 120.0), tablet presented 119.0-120.9 fps, E2E 43.9-51.0 ms, drops 0, **credit skips 0**, inflight 5-6, tablet codec errors 0.
- **Motion (WPF 120 fps animation on VDD) + SF `--latency` 12 s**: SF 7505 intervals **mean 8.333 ms / 120.00 fps, max 9.38 ms, min 7.47 ms, 0 >12 ms, 0 <6 ms**; host sent 119.9-120.1 fps, devFps 117.0-120.8 (mostly 120.0-120.8), E2E 50-64 ms, drops 0, credit skips 0, inflight 7-10, tablet errors 0.
- **Screenshots**: host console shows LAPTOP SCREEN 120.0 / TABLET SCREEN 120.1 / CAPTURE 120.0 / ENCODE 120.0 / E2E 60.0 ms / DROPS 0 / IN-FLIGHT 7 with flat dual history; tablet HUD shows ~119.6 FPS / 59.0 ms / 0 DROP and cursor overlay visible at frame (2400,500).
- No changes to Display Lock, mode switching, Power Sync, RPC whitelist or security controls.


## 2026-12-15 - Session 17 (per-display app/window placement: open apps on the screen you launch them from)

### Request
- Opening any app from a display should open that app/window on that specific display only (screen 1 = laptop primary, screen 2 = tablet/VDD), instead of Windows placing it on the primary or last-used monitor.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - Added `windowPlacementThread()` (35 ms polling via `EnumWindows`; no new hooks, no injection, no process attachment). Existing top-level windows are snapshotted at start and left untouched.
  - Launch source selection for new visible top-level app windows: (1) Control Deck launch intent -> tablet/VDD display (set before `launch_app`, `open_url`, `open_folder`, `task_manager` ShellExecute); (2) most recent left-button down within 8 s recorded by the existing 4 ms cursor thread via `GetAsyncKeyState(VK_LBUTTON)` + `GetCursorPos` (covers local mouse, touch-injected clicks, desktop/taskbar/Start and inside-app new-window triggers); (3) when no recent click, the foreground app/shell window's monitor for keyboard/Start/app-spawned windows. If Limitless itself is foreground with no recent click, new windows are left untouched (avoids hijacking background update popups).
  - Placement moves/centers the window fully inside the target monitor work area (size clamped to fit), with three reinforcement checks (~120/250/450 ms) to correct late OS/app placement; skipped while user is dragging. Filters skip shell/desktop/taskbar/Start surfaces, owned dialogs, tool windows, cloaked windows, tiny/untitled windows and our own process.
  - Existing windows activated from another display's taskbar/Start surface are moved to that display via `routeExistingForeground()` (requires recent shell click <=2.5 s; shell classification uses `WindowFromPoint` + class/process checks). Maximized state is preserved with `SetWindowPlacement` (fallback restore/place/maximize); minimized-restore activations are retried while iconic. Normal windows keep their size clamped/centered. Elevated windows fail `SetWindowPos` with Windows UIPI (access denied) and are logged as `move failed (elevated window?)`.
- **Docs**: README/ARCHITECTURE/SECURITY/PIPELINE/BENCHMARKS updated.

### Verified
- **Screen 1 (primary, DISPLAY1)**: Click at (500,500) + launch Notepad -> opened on `\\.\DISPLAY1` rect `205,175-1645,915`; log `new window 'Untitled - Notepad' ... -> Laptop (click) ok`. Click at (400,700) + launch Calculator (UWP ApplicationFrameWindow) -> `\\.\DISPLAY1` rect `417,187-835,913`; log `-> Laptop (click) ok`.
- **Screen 2 (tablet/VDD, DISPLAY9)**: Synthetic tablet touch tap via `adb -s dd5697a0 shell input tap 2400 1100` (maps to VDD desktop click) + launch Notepad -> `\\.\DISPLAY9` rect `2016,120-3744,1008`; log `-> Tablet (click) moved`. Desktop click at (3600,700) + launch Calculator -> `\\.\DISPLAY9` rect `2671,201-3173,1072`; log `-> Tablet (shell click) moved`.
- **Real taskbar launch**: VDD taskbar File Explorer icon click -> new maximized File Explorer on `\\.\DISPLAY9` rect `1909,-11-3851,1139`; log `new window 'This PC - File Explorer' ... -> Tablet (shell click) moved`.
- **Existing-window taskbar activation**: primary taskbar File Explorer icon click moved existing maximized File Explorer from DISPLAY9 to `\\.\DISPLAY1` rect `-9,-9-1929,1029` (`moved existing ... -> Laptop (taskbar/shell click)`), then VDD taskbar icon click moved it back to DISPLAY9 maximized (`-> Tablet (taskbar/shell click)`).
- **Control Deck launches**: tablet Deck Explorer tile -> `open_folder` result ok, new File Explorer `Vishu - File Explorer` on Tablet; log `-> Tablet (tablet deck)`. Task Manager tile launched `Task Manager` but it is elevated; host logged `existing 'Task Manager' ... -> Tablet move failed (elevated window?)` and the window remained at its OS position on DISPLAY1 (Windows UIPI limitation, documented).
- **Streaming/regression**: host stream continued 120 fps (119.8-120.2 sent, devFps 120.0, E2E 46-48 ms, drops 0, skip 0) with placement thread running; Display Lock/Power Sync/security unchanged.


## 2026-12-15 - Session 18 (tablet orientation sync: portrait/landscape extended display)

### Request
- When the tablet screen is rotated to portrait through its orientation, the Windows extended display (screen 2 / VDD) should follow it like a real secondary monitor in portrait mode, and return to landscape when rotated back.

### Fix
- **Android**:
  - `AndroidManifest.xml`: `screenOrientation` changed from `sensorLandscape` to `user` so the activity follows system auto-rotate / user rotation lock in all four orientations with existing `configChanges` (no activity recreation).
  - `Proto.kt`: added device->host `T_ORIENTATION = 109`; `ControlChannel.sendOrientation(width,height,rotation)` sent on control connect and whenever orientation changes.
  - `MainActivity`: `onConfigurationChanged` keeps immersive fullscreen and reports `currentWindowMetrics` pixels + `Surface` rotation to the host; `onDisplayInfo(width,height,refreshHz)` now applies host stream dimensions to `AppState.streamWidth/Height` and `VideoGlView` (SurfaceTexture buffer size) as well as refresh; touch/cursor/Island mapping uses the dynamic stream dimensions. `State.kt` tracks orientation + stream dimensions; `VideoDecoder` updates stats width/height on format changes.
  - `VideoGlView`: `setVideoSize()` updates SurfaceTexture default buffer size on the GL thread; `onSurfaceCreated`/`onDrawFrame` also reconcile to current `AppState.streamWidth/Height` (covers rotations while GL is paused in native modes).
- **Host (`windows/src/app/limitless.cpp`)**:
  - `Geometry` now carries dynamic `streamW/streamH`; all capture/encoder/NV12/VFrame header/cursor/touch geometry uses runtime stream dimensions instead of compile-time 1920x1200. `sendDisplayInfo()` sends current dimensions.
  - `Orientation` message 109 parsed on the control thread (`g_tabletPortrait`, `WM_APP+23`, deferred via `WM_APP+12` during launch). `applyTabletOrientation()` stops the video worker, rotates the VDD via `ChangeDisplaySettingsEx` (`DM_DISPLAYORIENTATION` + swapped `dmPelsWidth/Height`, same position/refresh; 1920x1200@120/60 <-> 1200x1920@120/60 at (1920,0)), updates stream/capture geometry, sends `DisplayInfo`, and restarts the video socket/worker at the new dimensions if it was streaming; native modes rotate the VDD without starting a stream. Startup syncs geometry from the persisted VDD orientation.
  - `vddSetRefresh()` matches/keeps `dmDisplayOrientation` so Power Sync 120<->60 works in portrait too.
  - **Rotated capture**: DXGI Desktop Duplication on the portrait VDD reports logical desktop `1200x1920` with `DXGI_MODE_ROTATION_ROTATE90`, but returns the raw unrotated `1920x1200` surface. `Capture` detects rotation, sizes the capture ring/staging textures to the raw surface dimensions, and GPU path rotates via `ID3D11VideoContext1::VideoProcessorSetStreamRotation` (input 1920x1200 -> output NV12 1200x1920); CPU fallback rotates BGRA with `rotateBgraCpu` before `convertBgraToNv12`. Capture logs include `rotation=N`.
- **Docs**: README/ARCHITECTURE/PIPELINE/BENCHMARKS/protocol.

### Verified (Windows 11, DISPLAY1 1920x1080 + DISPLAY9 VDD; tablet 2560x1600@120, rotation forced via `wm user-rotation lock 0/1`)
- **Landscape baseline**: capture `DISPLAY9 1920x1200 rotation=1`; host sent ~120.0 fps, tablet 119.7-120.2 fps, E2E 44-47 ms, drops 0, skip 0; screenshot upright 2560x1600 with HUD 119.4 FPS / 47 ms / 0 DROP.
- **Rotate to portrait while streaming**: host log `tablet orientation: 1600x2560 rotation=0 -> portrait`, `display orientation: tablet -> portrait`, `VDD \\.\DISPLAY9 1920x1200 -> portrait 1200x1920 rc=0`, stream restarted; capture `DISPLAY9 1200x1920 rotation=2`, decoder `OMX.qcom.video.decoder.hevc 1200x1920`; desktop screenshot upright portrait 1200x1920 with taskbar at bottom; tablet screenshot upright portrait desktop with HUD **119.9-120.0 FPS / 51 ms / 0 DROP**; steady stats 120.0 fps, E2E 47-52 ms, drops 0, skips 0, bitrate 16-19 Mbps.
- **Portrait touch/cursor mapping**: `adb -s dd5697a0 shell input tap 1200 2000` -> host control stream (900,1500) -> screen (2820,1500) on VDD portrait; cursor moved to exactly `2820,1500`.
- **Rotate back to landscape while streaming**: log `tablet orientation: 2560x1600 rotation=1 -> landscape`, VDD `1200x1920 -> landscape 1920x1200 rc=0`, stream restarted at `1920x1200 rotation=1`, steady 120 fps / drops 0 / skip 0; screenshot upright landscape.
- **Native-mode rotation**: Deck mode (stream stopped) -> rotate landscape: `display orientation: tablet -> landscape (wasStreaming=0)`, VDD switched, no stream restart; returning Secondary captured `1920x1200 rotation=1`, first frame +288 ms, 120 fps / drops 0.
- **Power Sync in portrait**: 60 FPS -> VDD `1200x1920 -> 60Hz rc=0` (orientation preserved), stream 60.0 fps, devFps 59.8-60.3, E2E 26 ms, drops 0; AUTO/120 -> VDD `1200x1920 -> 120Hz rc=0`, stream 120.0 fps, E2E 36-37 ms, drops 0.
- **CPU fallback (`LIMITLESS_GPU=0`)**: rotated software path produces upright portrait image (~87 fps software rate; logged `CPU staging path active`, explicit fallback not silent).
- **Startup reconciliation**: host started with VDD persisted portrait while tablet was landscape; tablet orientation message switched VDD to landscape and streaming settled to ~120 fps, drops 0. Tablet logcat 0 fatal/codec errors.


## 2026-12-15 - Session 19 ("Textured Infinity" theme for both apps + infinity-ring app icons)

### Request
- Restyle both the Windows host app and Android app to match the supplied reference palette/composition (`#ee0039` bright crimson bleeding into `#54091b` burgundy, diagonal gradient wave, clean white lower area, large rounded gradient card, white pill labels, charcoal text) and use gradients in the same manner. Use `Textured Infinity Within Burgundy Brush Ring.png` as the app icon for both the tablet app and laptop app.

### Fix
- **Android theme (`ui/Theme.kt`)**:
  - New `Palette`: `BG #FBF8F9`, `BG_BOTTOM #F7EEF1`, `SHELL #FFF5F7`, `CORE #FFFFFF`, `CORE_HOVER #FDEBF0`, `TEXT #2A2326`, `TEXT_DIM #6E5A62`, `TEXT_FAINT #9A8A90`, `LINE #EADCE0`, `LINE_SOFT #F3E8EC`, `ACCENT #EE0039`, `ACCENT_DARK #B3002B`, `BURGUNDY #54091B`, `PINK #FFD6DF`, on-gradient whites.
  - `Art.background()`: diagonal burgundy gradient wave (~57% left / ~40% right with soft shadow edge) over paper/blush lower area + subtle grain. `Art.panel()`: white/blush rounded cards with layered soft burgundy shadow/hairline card border. Added `Art.gradientPanel()` (`#EE0039 -> #B0002C -> #54091B`, rounded, shadow/sheen) and `Art.gradientPill()` capsules. `Art.mark()` now draws the infinity loop mark. Fixed paint alpha handling so gradient cards are fully opaque.
- **Android views**:
  - `DashboardView`: white header on gradient; dynamic `sectionLabel` (white over gradient, dark below); gradient hero cards in Six Eyes/Hybrid with white/blush text + white/pink chart; white panels with dark ink throughout; pressed keys pale blush; primary media circle gradient with white icon.
  - `CursorView`: HUD pill now white with dark text, blush hairline and crimson status dot.
  - `IslandView`: gradient burgundy panel, white text/underline, translucent white quick-action circles, white active pill with burgundy/crimson icon.
  - `BenchOverlayView`: gradient board with white/pink metrics, chart lines and legend.
  - `ConfirmOverlay`: white sheet, blush cancel pill, gradient confirm pill; `OverlayView` colors updated too.
- **Windows host theme (`windows/src/app/limitless.cpp`)**:
  - Direct2D UI recolored/recomposed: paper-white canvas, diagonal `#EE0039 -> #54091B` gradient header wave with soft shadow, light DWM caption (`RGB(251,248,249)`), white capsule CTA (`LAUNCH`/`STOP STREAM`) with crimson trailing circle, 3-stop gradient rounded benchmark hero card with white/blush metrics + white/pink chart, white row cards with soft shadows, gradient active pills for bitrate/power/display lock, white cards + dark text, light window background brush. Brand mark now infinity loops.
- **App icons**:
  - Generated `windows/assets/limitless.ico` (16/20/24/32/40/48/64/128/256) from the supplied PNG (transparent art composited onto deep ink rounded square) and `windows/limitless.rc` (`1 ICON "assets/limitless.ico"`), enabled `RC` language in `windows/CMakeLists.txt`, loaded icon into window class (`hIcon`/`hIconSm`) so exe/taskbar/titlebar use it.
  - Generated Android adaptive icon: `res/mipmap-anydpi-v26/ic_launcher.xml` + `ic_launcher_round.xml`, `res/drawable/ic_launcher_foreground.png` (432 px, artwork within safe zone), `res/values/colors.xml` background `#060304`, legacy `mipmap-mdpi..xxxhdpi` PNGs; manifest declares `android:icon`/`android:roundIcon`.
- **Docs**: README/ARCHITECTURE/PIPELINE/BENCHMARKS updated.

### Verified
- Host console screenshot: gradient wave header, white capsule STOP STREAM, gradient hero card, white cards and gradient active bitrate/power pills, light titlebar with infinity icon; 120 fps streaming unaffected.
- Tablet Secondary Display screenshot: white HUD pill (`119.4 FPS / 67.2 ms / 0 DROP`) + crimson dot; streaming resumed after modes.
- Tablet Six Eyes / Control Deck / Hybrid screenshots: white cards with dark ink, gradient hero card (Six Eyes/Hybrid), gradient primary play circle, dynamic section labels readable over both gradient and white areas, infinity brand mark.
- Island expanded screenshot: gradient burgundy panel, white mode rail/actions, translucent circles.
- Bench overlay screenshot: gradient board, white/pink dual-screen metrics and chart.
- Confirm sheet screenshot: white card, blush CANCEL, gradient CONFIRM, burgundy scrim; CANCEL dismissed cleanly.
- Windows exe icon extraction confirmed 32 px infinity icon embedded; Android APK contains adaptive/legacy launcher resources; tablet logcat 0 fatal/codec errors; host 120 fps / 0 drops after re-theme.


## 2026-12-15 - Session 20 (low RTX VRAM footprint for gaming sessions)

### Request
- Make sure Limitless does not consume a lot of RTX VRAM, since VRAM pressure hurts gaming sessions on the 8 GB RTX 4060 Laptop GPU.

### Measured baseline (RTX 4060 Laptop GPU, 8188 MiB, Windows GPU Process Memory counters)
- Limitless host idle (no stream): **0 MB dedicated GPU memory**.
- Limitless streaming (1920x1200@120, GPU NV12 zero-copy path): **107.51 MB dedicated** (GPU total delta ~+105-125 MiB; ~2.1 GB total system usage was other apps/browsers/games, not Limitless).
- Wasted allocations found: capture jitter ring allocated 4 BGRA textures (4 x 1920x1200x4 B = 36.9 MB) while the pacing loop only ever keeps 2 queued frames; NVENC bitstream buffer reserved `frameSize*2` (~6.9 MB) although even the 120 Mbps preset needs far less; CPU NV12 frame buffer (3.5 MB system RAM) was allocated even on the GPU zero-copy path.

### Fix
- `Capture::kCapRing`: 4 -> **2** slots (both slots are used to hold the newest 2 queued frames + prefill; verified 120 fps/0 skip steady state and SurfaceFlinger cadence 120.01 fps with 0 >12 ms intervals).
- `Encoder`: NVENC bitstream buffer size `frameSize*2` -> **2 MiB** (`2 * 1024 * 1024`), sufficient for every frame at all presets.
- Stream worker: allocate the CPU fallback `nv12` vector only when `!cap.gpuPath`; GPU path avoids the extra 3.5 MB system buffer.
- Capture log updated to `2-slot BGRA capture jitter buffer`.
- Stream worker still owns the D3D11 duplication device/ring/NVENC session and destroys them on STOP / native modes / disconnect, so idle and native tablet modes use 0 MB dedicated GPU memory.

### Verified
- **Dedicated VRAM while streaming**: 107.51 MB -> **88.74 MB** (-18.77 MB, -17.5%; ~1.1% of 8188 MiB); nvidia-smi delta ~+97 MiB (from 2043 to 2140 MiB in the matched run).
- **Native/stopped**: Six Eyes mode (stream worker stopped) -> **0 MB dedicated** for Limitless, confirming full release; returning to Secondary restores streaming ~88.7 MB.
- **Performance unchanged**: host 120.0 fps sent, devFps 119-120, E2E ~37-62 ms, drops 0, credit skips 0; SurfaceFlinger steady batches 6x~125 intervals mean 8.333 ms (120.0 fps), 0 intervals >12 ms (a single first-batch 16.7 ms interval appears only at stream restart warmup). CPU fallback path (`LIMITLESS_GPU=0`) still works with lazy NV12 allocation.
- **Note**: the Six Eyes/Six VRAM readout is system-wide GPU memory (NVML), including browsers/games/Windows, not Limitless's own footprint. Limitless itself is ~89 MB dedicated while streaming and 0 MB when not streaming.


## 2026-12-15 - Session 21 (Island "TABLET AUDIO": route PC system audio to tablet speakers and restore on toggle)

### Request
- Add an option inside the Limitless Island to route the current PC audio output to the tablet speakers (which sound great), overriding any existing output (including Bluetooth) so only the tablet plays; tapping again turns it off and restores the previous audio path.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - Added audio loopback port `kPortAudio = 44004` and `adb forward` entry; audio thread uses WASAPI (`IMMDeviceEnumerator` default `eRender/eConsole` endpoint, shared `AUDCLNT_STREAMFLAGS_LOOPBACK`, 30 ms buffer, `IAudioCaptureClient` polling 4 ms).
  - Format support: endpoint mix float32 / PCM16 / PCM24 / PCM32 (WAVEFORMATEXTENSIBLE subformats), any channel count downmixed to stereo, native sample rate preserved (no resampling). Sends 16-byte `AUDL` config (magic, sampleRate, 2ch, 16-bit) + raw little-endian stereo PCM16.
  - **Override all PC output**: `IAudioEndpointVolume` records original mute state, sets endpoint mute TRUE while active, writes crash-recovery backup to `HKCU\Software\Limitless\audioMuteBackup`; `AudioCap::close()` stops loopback, restores original mute, clears backup. Default endpoint polled every 500 ms; if Windows switches output (Bluetooth connect/disconnect etc.) capture/mute switches to the new default and reconnects the audio socket with a new config. On host startup `restoreStaleAudioMuteOnStartup()` restores a leftover mute after a forced kill.
  - Thread lifecycle serialized by `g_audioApiMu`/`g_audioToggleMu`; start waits up to 6 s for init result and returns `audio_to_tablet failed: <reason>` on errors. Stop is invoked by toggle-off, `disconnectAll`, control-loss (`WM_APP+11`) and host exit; unexpected socket/loopback errors restore mute and broadcast inactive state.
  - New Deck RPC `audio_to_tablet {}` toggles the route; `sendAudioState()` (control type 12) sent on connect and on changes.
- **Protocol**: added audio channel 4/port 44004 streaming format, host->device `AudioState` type 12, `audio_to_tablet` Deck whitelist/schema; docs updated.
- **Android**:
  - New `net/AudioServer.kt` on 127.0.0.1:44004 (standard token handshake channel 4): validates `AUDL` config, creates `AudioTrack` (USAGE_MEDIA/MUSIC, stereo PCM16, source sample rate, low-latency fast track, `max(minBuf, 40ms)` buffer), reads fixed 20 ms chunks and writes with blocking `write` on `THREAD_PRIORITY_URGENT_AUDIO`; releases track on socket close/stop.
  - `MainActivity` starts/stops `AudioServer`, forwards token updates, maps `onIslandQuick("audio_to_tablet")` -> Deck RPC, updates `AppState.audioToTablet` from `onAudioState`, clears state on control disconnect.
  - `IslandView`: added 7th quick action `TABLET AUDIO` with new `Icons.TABLET_AUDIO` icon (tablet + speaker/waves); active state from `AppState.audioToTablet` shows filled white circle with pink ring; ordering fits the expanded panel.
  - `Proto.kt`/`State.kt`/`ControlChannel.kt` additions (`CH_AUDIO=4`, `T_AUDIO_STATE=12`, `audioToTablet`).

### Verified
- **Route on**: Island tap `TABLET AUDIO` -> host log `deck exec: audio_to_tablet`, `audio: PC output -> tablet: {0.0.0.00000000}.{6c71a619-...} 48000Hz/2ch/32f -> tablet stereo PCM16; PC endpoint muted`, `deck result: audio_to_tablet ok=1 PC audio -> tablet speakers (tap again to restore)`. Android logcat: `AUDIO_OUTPUT_FLAG_FAST successful; frameCount 3844`, `LimitlessAudio: tablet audio started rate=48000 stereo PCM16 buf=15376` (~80 ms); `dumpsys media.audio_flinger` showed an active fast track for `dev.limitless.app`; Island screenshot showed `TABLET AUDIO` highlighted (white circle + pink ring) with all 7 actions fitting.
- **Override while muted**: played a 440 Hz stereo sine test WAV (0.3 peak, expected RMS ~0.212) on the PC while the route was active; WASAPI loopback capture measured RMS ~0.228-0.265 (pre-scaling) despite the endpoint being muted, confirming loopback still captures the mixed stream while the PC's physical/Bluetooth output is silenced. Backup value present while active (`{endpoint}|0`).
- **Toggle off**: second Island tap -> host `audio: tablet audio route stopped; PC output restored` + `audio: tablet audio disabled (tablet toggle); previous PC output restored`, result `ok=1 PC audio restored to previous output`; registry backup cleared; AudioFlinger active tracks for app = 0. Default mute restore uses original state recorded at activation (including if the endpoint was already muted).
- **Crash recovery**: force-killed host while active; backup remained; fresh host logged `audio: recovered stale PC output mute state on startup`, cleared backup, and no stale tablet AudioTrack remained (active tracks 0).
- **Video/runtime**: during the active audio route video continued sending ~119.9-120.1 fps, drops 0, skips 0, devFps ~119-120; note host `capFps` was 103-110 under heavy external GPU load from other running apps, while stream cadence held 120 fps. Tablet logcat 0 fatal/codec errors.
- **Bluetooth**: no Bluetooth audio device was attached for a live test, but Bluetooth A2DP is a normal default `eRender` endpoint using the same WASAPI loopback + `IAudioEndpointVolume` mute path and default-endpoint poll (500 ms) handles default device switches to/from Bluetooth.

## 2026-12-15 - Session 22 (Hide tablet cursor overlay when apps/games hide the system cursor)

### Request
- While playing Minecraft on the secondary display the tablet cursor arrow remained visible over the game crosshair; add generic app logic to fix this for Minecraft and any other app that hides the system cursor the same way.

### Fix
- **Host (`windows/src/app/limitless.cpp`, `cursorSenderThread`)**:
  - Every 4 ms poll now also calls documented `GetCursorInfo` (besides `GetCursorPos`). The tablet pointer is marked visible only when `(ci.flags & CURSOR_SHOWING) != 0 && ci.hCursor != nullptr` in addition to being inside the VDD capture bounds and not during a tablet touch.
  - This generically suppresses the tablet's native cursor overlay whenever a foreground app/game hides the Windows cursor: `ShowCursor(FALSE)`, `SetCursor(NULL)`, GLFW cursor-disabled/raw-mouse FPS controls (Minecraft Java and other SDL/GLFW games), fullscreen video players, and system-hidden cursor states. When the app shows the cursor again, the overlay returns within one 4 ms poll. No app-specific hacks, hooks, injection, or new persistent input APIs.
  - If `GetCursorInfo` fails, visibility falls back to the previous behavior (bounds + touch check only). Visibility transitions are logged once (`cursor: system cursor hidden by foreground app (tablet overlay suppressed)` / `cursor: system cursor visible (tablet overlay enabled)`); no per-poll log spam.
- **Docs**: updated `ARCHITECTURE.md` section 7, `PIPELINE.md` Phase 5, and `BENCHMARKS.md`.

### Verified
- **Detection**: foreground test window on VDD (`\\.\DISPLAY9`) called `ShowCursor(FALSE)` loop + `SetCursor(NULL)` + `ClipCursor`, matching GLFW's disabled-cursor mode used by Minecraft. External `GetCursorInfo` returned `flags=0 h=0` while hidden and `flags=1 h=65539` after restore. Host logged hidden/visible transitions accordingly (9 s hidden interval persisted until test restore).
- **Tablet rendering**: tablet screenshot during hidden state showed the full-screen test window with **no** cursor arrow overlay; after restore the overlay arrow rendered normally on the desktop. Stream metrics during test: ~119.7-120 fps, 0 drops.

## 2026-12-15 - Session 23 (Limitless Island available with cursor in every mode, including Six Eyes)

### Request
- Limitless Island should be viewable by moving the cursor up to the top activation zone in any tablet mode, including Six Eyes (not only Secondary Display).

### Fix
- **Android (`MainActivity.kt`)**: removed the `AppState.mode == Proto.MODE_SECONDARY` gate in `applyCursor`; host cursor coordinates now feed `island.onHostCursor(vx, vy, visible)` in every mode, so hover-arming/expansion, panel hover highlights and auto-collapse work over Secondary Display, Six Eyes, Control Deck and Hybrid dashboards too.
- **Host (`windows/src/app/limitless.cpp`, `updateIslandHookOnUi`)**: the `WH_MOUSE_LL` Island click-swallow/forward hook was gated to `streaming && mode == 0 && islandExpanded`; now it installs whenever `connected && islandExpanded`, so mouse clicks on the expanded panel are swallowed from the desktop and forwarded to Android as Island pointer events in native modes as well (video stream is stopped there). Hook still uninstalls on collapse/disconnect/host exit and stays scoped to the Island rect.
- **Docs**: updated `ARCHITECTURE.md` section 7, `SECURITY.md`, `protocol/protocol.md` (`Touch` Island-forwarding note + `IslandConfig` applies all values), `PIPELINE.md` Phase 9, `BENCHMARKS.md`.

### Verified
- **Secondary -> Six Eyes**: cursor moved to top-center Island zone (host screen 2880,30 on DISPLAY9) expanded Island after 250 ms; host-forwarded click on `SIX EYES` tab produced Android log `island mode -> 1`, stream stopped, Six Eyes dashboard displayed.
- **Six Eyes hover + click**: cursor to top-center zone over Six Eyes expanded Island panel over the native dashboard (screenshot showed `LINKED 100% CHG`, SIX EYES selected, pointer visible above panel); click on `DISPLAY` tab logged `island mode -> 0`, stream restarted first frame +732 ms, steady ~120 fps, 0 drops, skip 0.
- **Deck & Hybrid**: same hover-open + click flow logged `island mode -> 2`, `-> 0`, `-> 3`, `-> 0`; stream resumed ~119.8-120.0 sent fps, `devFps` 120.0, drops 0, skip 0. A test-harness `ClipCursor` temporarily held the pointer against unrelated physical mouse movement during automated steps and was released after each step.
- **Final state**: tablet in Secondary Display landscape streaming ~120 fps, 0 drops; host running updated build.

## 2026-12-15 - Session 24 (Dedicated Display Lock hotkeys: Ctrl+[ Laptop, Ctrl+] Tablet, [ + ] current cursor display)

### Request
- `Ctrl+[` should lock the cursor to the Laptop display.
- `Ctrl+]` should lock the cursor to the Tablet display.
- Holding `[` and `]` together should lock whichever display currently contains the cursor.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - Added global `RegisterHotKey` IDs for `Ctrl+[` (`VK_OEM_4`, id `0x4C45`) and `Ctrl+]` (`VK_OEM_6`, id `0x4C46`) next to the existing configurable `Ctrl+Alt+L` toggle/unlock hotkey. Each logs registration or busy/unavailable; all three are unregistered on `WM_DESTROY` and process exit.
  - `handleDisplayLockLaptopHotkey()` resolves Laptop/primary via `resolveLaptopDisplay` and calls `applyDisplayLock(t, true, "hotkey Ctrl+[", ...)`; `handleDisplayLockTabletHotkey()` resolves Tablet/VDD via `resolveTabletDisplay` and calls `applyDisplayLock(t, true, "hotkey Ctrl+]", ...)`. Both move the cursor into the target if it is on another display and can switch an active lock directly (e.g. locked Tablet -> `Ctrl+[` switches to Laptop).
  - `[ + ]` chord: detected in the existing 4 ms `cursorSenderThread` with documented `GetAsyncKeyState(VK_OEM_4/VK_OEM_6)` and edge latched on both-down; Ctrl/Alt/Shift/Win held excludes the chord so `Ctrl+[`/`Ctrl+]` cannot accidentally trigger it. Calls `handleDisplayLockChordHotkey()` -> `lockCurrentDisplayAtCursor("hotkey [ + ]")`. No new keyboard hook or input injection added. `Ctrl+Alt+L` remains toggle/unlock (`locked -> release`; unlock path unchanged).
  - Fixed lock target switching: `applyDisplayLock` now records whether the cursor lies outside the target before changing the clip, applies `ClipCursor` first, then `SetCursorPos` to the target center so the old lock rect no longer clamps the move; the whole update runs under `g_dlMu` so the 4 ms watchdog cannot overwrite a new rect mid-switch.
  - Host UI DISPLAY LOCK row hint updated to `Ctrl+Alt+L TOGGLE | CTRL+[ LAPTOP | CTRL+] TABLET | [ + ] CURSOR` (locked state still shows `LOCKED: <display> - Ctrl+Alt+L TO UNLOCK`).
- **Docs**: updated `ARCHITECTURE.md` section 7, `SECURITY.md`, `PIPELINE.md` Phase 5, `BENCHMARKS.md`.

### Verified
- **Registration**: `display lock hotkey registered: Ctrl+Alt+L (configured)`, `Ctrl+[ -> Laptop`, `Ctrl+] -> Tablet`.
- **Ctrl+[ / Ctrl+] / switch**: unlocked cursor `1000,500` + `Ctrl+[` -> clip `0,0-1920,1080` Laptop; `Ctrl+]` -> clip `1920,0-3840,1200` Tablet with cursor moved to center `2880,600`; `Ctrl+[` -> clip `0,0-1920,1080` Laptop with cursor moved to center `960,540`; `Ctrl+Alt+L` -> unlock clip `0,0-3840,1200`.
- **Chord [ + ]**: with cursor at `1000,500` hold `[`+`]` -> locked Laptop `0,0-1920,1080`; with cursor at `2880,600` -> locked Tablet `1920,0-3840,1200`; sequential `[` then `]` produced 0 new lock log lines; `Ctrl+Alt+L` unlocked after each.
- **UI**: host screenshot confirmed the new hint line fits without clipping.
- **Streaming/final state**: ~120 fps sent, `devFps` ~119.5-120.5, drops 0, skip 0; final state unlocked, Secondary Display streaming, host running updated build.

## 2026-12-15 - Session 25 (Zoom app icon so only the red brush circle + infinity fill the icon, Windows + Android)

### Request
- Increase the app icon scale so only the red circle and infinity icon are visible, for both devices (Windows host + Android tablet).

### Fix
- **Source crop/scale**: original icon generation fitted the whole 1536x1024 RGBA source canvas (huge transparent side margins), leaving the circle + infinity at only ~59-63% of icon width inside a wide deep-ink rounded square. Cropped the source to a tight square around the art (alpha bbox `275,42-1247,982` = 973x941, center `761,512`; crop side 985 px) and scaled it to fill.
- **Windows `windows/assets/limitless.ico`**: regenerated all 9 frames `(16,20,24,32,40,48,64,128,256)` directly from the high-res crop with `#060304` dark circular badge and transparent corners; the red ring + infinity now fill ~99% of each icon frame. Rebuilt `Limitless.exe` (RC icon) and verified extracted 32 px executable icon.
- **Android adaptive icon**: replaced `res/drawable/ic_launcher_foreground.png` (432x432 transparent) with the enlarged art resized to 280 px centered inside the visible 72 dp / 288 px viewport over `@color/ic_launcher_background` `#060304`; removed the small inner rounded-square tile. Verified previews with circle and rounded-square launcher masks.
- **Android legacy mipmaps**: regenerated `mipmap-{mdpi,hdpi,xhdpi,xxhdpi,xxxhdpi}/ic_launcher.png` and `ic_launcher_round.png` (48/72/96/144/192 px) as full-canvas dark circular badges with transparent corners and enlarged art (~99% width).
- **Build/install**: rebuilt Windows host + `assembleDebug`, installed APK on `dd5697a0` (`lastUpdateTime=2026-12-15 19:25:08`), restarted host `--autolaunch`.
- **Docs**: updated `ARCHITECTURE.md` section 12, `PIPELINE.md`, `BENCHMARKS.md`.

### Verified
- **Windows**: `limitless.ico` sizes confirmed `(16,20,24,32,40,48,64,128,256)`, 256 px corner `(0,0,0,0)`; extracted 32 px icon from rebuilt exe shows enlarged ring + infinity; host running/streaming ~120 fps, 0 drops.
- **Android**: foreground 432x432 alpha bbox `78,82-354,349` (280 px art; ring ~277 px vs previous 171 px, ~1.62x); legacy 192 px icon circular badge with ring/infinity filling frame; APK entries updated (foreground 88,934 B; xxxhdpi 39,184 B) and install succeeded.

## 2026-12-15 - Session 26 (Display-aware screenshots + Island COMBINED SHOT quick action)

### Request
- Performing a screenshot should capture only the display the cursor is on.
- Combined screenshot (all displays) available from the dynamic Island.

### Fix
- **Host (`windows/src/app/limitless.cpp`)**:
  - Generalized `savePrimaryScreenshot` (fixed primary 1920x1080 capture) into `saveScreenshotRegion(region, fileTag, ...)`: rectangular BitBlt + `CAPTUREBLT` (fallback `SRCCOPY`) from screen DC at the monitor/virtual-desktop rect, WIC PNG encode, mutex-serialized with collision-safe timestamps. Same `Pictures\Limitless` folder; `Limitless_<timestamp>.png` for single display, `Limitless_combined_<timestamp>.png` for combined.
  - `screenshot {}` now calls `saveCursorDisplayScreenshot`: `GetCursorPos` -> `resolveDisplayAtPoint` -> captures that monitor's exact rect (`Laptop`/`Tablet`/`Display`), result `saved <label> screenshot: <path>`.
  - New whitelisted Deck RPC `screenshot_combined {}`: captures `SM_XVIRTUALSCREEN/SM_YVIRTUALSCREEN/SM_CXVIRTUALSCREEN/SM_CYVIRTUALSCREEN` full virtual desktop (all displays in arranged layout, e.g. 3840x1200) via `saveCombinedScreenshot`, result `saved combined screenshot: <path>`.
- **Android**:
  - `Icons.kt`: new `COMBINED_SHOT = 21` icon (two overlapping displays).
  - `IslandView.kt`: added 8th quick action `COMBINED SHOT` (`screenshot_combined`); widened expanded panel 46% -> 54% of view width so all 8 quick action labels fit without collision.
  - `MainActivity.onIslandQuick`: `"screenshot_combined"` -> `sendDeck("Combined screenshot", "screenshot_combined", "{}")`.
  - `DashboardView`: Deck and Hybrid Screenshot tile subtitles updated to `CURSOR DISPLAY PNG`.
- **Docs**: `protocol/protocol.md` whitelist + op descriptions, `ARCHITECTURE.md` sections 7/9, `PIPELINE.md`, `BENCHMARKS.md`.

### Verified
- **Laptop**: cursor at `1000,500`, Deck Screenshot tap -> `deck result: screenshot ok=1 saved Laptop screenshot: ...\Limitless_20261215_193545.png`, 1920x1080.
- **Tablet/VDD**: cursor at `2880,600`, Deck Screenshot tap -> `saved Tablet screenshot: ...\Limitless_20261215_193547.png`, 1920x1200.
- **Combined via Island**: hover top-center (Island opens), tap `COMBINED SHOT` -> `deck result: screenshot_combined ok=1 saved combined screenshot: ...\Limitless_combined_20261215_193437.png`, 3840x1200 (laptop + tablet arranged).
- **Island layout**: 8 quick actions fit cleanly after widening panel to 54%; overflow over labels resolved (verified screenshot).
- **Final state**: tablet back in Secondary Display streaming ~120 fps, 0 drops; host running rebuilt build, APK installed on `dd5697a0`.

## 2026-12-15 - Session 27 (Island stays expanded after button presses while cursor remains on it)

### Request
- Pressing any button on the Limitless Island made the panel disappear immediately; it should not collapse as long as the cursor is still on the expanded Island.

### Fix
- **Android (`IslandView.kt`, `activate`)**: removed the unconditional `collapseNow()` call after mode-tab / quick-action activation. The hover path already tracks whether the cursor coordinates are inside the expanded panel (`onHostCursor` EXPANDED -> `over = zoneRect || inPanel`) and starts the normal `dismissMs` (400 ms) dismiss timer only when the cursor leaves; with no forced collapse the panel now stays open while the cursor remains on it, allowing consecutive quick actions or mode switches without reopening.
- Collapse behavior preserved for the other paths: cursor leaving the panel (dismiss timer), tapping outside the panel in touch mode (`pointerDown` outside panel -> `collapseNow()`), 9 s touch idle auto-collapse, control disconnect, and host exit.
- **Docs**: updated `ARCHITECTURE.md` sections 7/13, `PIPELINE.md` Phase 9, `BENCHMARKS.md`.

### Verified
- Hover-opened Island on Secondary Display, clicked `COMBINED SHOT`: RPC succeeded (`Limitless_combined_20261215_194050.png`) and screenshot right after showed Island still expanded with hover highlight on the button.
- Clicked `DECK` tab while Island remained open: `island mode -> 2`; screenshot showed Control Deck behind the still-expanded panel with DECK selected and result strip showing the combined screenshot result.
- Clicked `DISPLAY` tab while Island remained open: `island mode -> 0`; screenshot showed streaming Display with Island still expanded; stream resumed ~119.6 fps, 0 drops.
- Moved cursor out of the panel to screen `2200,800`: after 0.9 s screenshot confirmed Island collapsed normally.
- Final state: tablet in Secondary Display streaming ~120.5 fps, 0 drops; APK rebuilt and installed on `dd5697a0`, host restarted with updated APK.

## 2026-12-15 - Session 28 (Fix per-display placement moving previously foreground app after dismissing Start/overlay on tablet)

### Request
- Bug: Brave open on Laptop, pressing the Windows icon on the Tablet then pressing it again to dismiss the Start/window screen suddenly moved/opened Brave on the Tablet. Fix this and similar placement bugs.

### Root cause
- `routeExistingForeground()` treated any foreground change to an existing app within 2.5 s of a shell click as a taskbar activation and moved the app to the clicked display. Pressing the Windows/Start icon on the Tablet opens the Start/Search overlay (`Windows.UI.Core.CoreWindow`, title `Search`); pressing it again closes the overlay and restores focus to the app that was foreground before (Brave on Laptop). The placement thread saw `overlay -> Brave` + recent shell click on Tablet and moved Brave to the Tablet.
- Same class of bug applies to Search, Task View/Alt-Tab, Action Center, tray flyouts and any overlay dismissal returning focus to the prior app, or focus leaving an overlay via a stale earlier shell click.

### Fix
- **Host (`windows/src/app/limitless.cpp`, `windowPlacementThread`)**:
  - Added `isShellOverlayWindow(HWND)`: identifies transient shell overlays (Start/Search/Task View/Action Center/flyouts/Alt-Tab: `Windows.UI.Core.CoreWindow`, `XamlExplorerHostIslandWindow`, `MultitaskingViewFrame`, `TaskListThumbnailWnd`, `ForegroundStaging`, `TopLevelWindowForOverflowXamlIsland`, `Shell_InputSwitchTopLevelWindow`, `ApplicationManager_ImmersiveShellWindow`, plus shell host processes StartMenuExperienceHost/SearchHost/ShellHost/ShellExperienceHost/TextInputHost), explicitly excluding desktop (`Progman`/`WorkerW`) and taskbars (`Shell_TrayWnd`/`Shell_SecondaryTrayWnd`).
  - Placement thread now tracks `lastFg`, `lastNonOverlayFg` (last committed foreground that is not a shell overlay) and `overlaySinceNs` (when the current overlay became foreground). On a foreground change from an overlay to an existing routable app: suppress `routeExistingForeground()` if the target is the same app that was foreground before the overlay (`fg == lastNonOverlayFg`, i.e. return-to-prior-app), or if the recent shell click predates the overlay becoming foreground (stale-click guard, e.g. Alt-Tab out of Start). State updates are deferred while waiting for iconic windows to restore so minimized taskbar activation still routes.
  - Genuine taskbar app activation (non-overlay foreground or different app selected from taskbar/Start with a fresh click) still calls `routeExistingForeground()` and moves the existing window as before.
- **Docs**: updated `ARCHITECTURE.md` section 6 per-display placement, `PIPELINE.md` Phase 5, `BENCHMARKS.md`.

### Verified
- **Reproduced before fix**: Brave foreground maximized Laptop -> Start icon click on Tablet taskbar -> foreground `Windows.UI.Core.CoreWindow` title `Search` -> Start icon click again -> host logged `moved existing 'AWS Cloud Lessons - Brave' -> Tablet (taskbar/shell click)` and moved Brave to Tablet.
- **After fix**: same sequence produced **no placement move**; Brave stayed maximized on Laptop (`-9,-9-1929,1029`, monitor `0,0-1920,1080`) after overlay dismissal.
- **Intended behavior intact**: with Limitless host foreground, clicking Brave's taskbar icon on the Tablet moved existing Brave to Tablet (`1909,-11-3851,1139`, log `moved existing ... -> Tablet (taskbar/shell click)`); Brave was then restored to maximized Laptop.
- **Final state**: host rebuilt/restarted with fix, tablet streaming Secondary Display ~120 fps / 0 drops; Brave restored to maximized Laptop.

## 2026-12-15 - Session 29 (Camera Override: tablet front camera becomes the PC camera and overrides the laptop webcam)

### Request
- Add a camera override feature that makes the tablet's camera the primary PC camera and overrides the laptop's camera.

### Fix
- **Protocol (`protocol/protocol.md`)**: new camera channel `44005` (handshake channel 5, token; host connects, tablet sends 16-byte `CAMG` config + length-prefixed JPEG frames); control `CameraState` type 13 and `CameraPermissionRequest` type 14; Deck RPC `camera_override {}`.
- **Android (`CameraServer.kt`, `MainActivity`, manifest, Island)**:
  - Manifest declares `CAMERA` permission (+ optional camera features). Runtime permission requested when Island `CAMERA` tapped (pending toggle resumes RPC after grant) or when host sends `CameraPermissionRequest`.
  - New `CameraServer` listens on loopback 44005: handshake channel 5, checks permission, opens front Camera2 camera (fallback any), picks ~1280x720 JPEG size, computes JPEG orientation for display rotation, runs repeating `TEMPLATE_PREVIEW` JPEG capture (quality 82) on an ImageReader HandlerThread, sends `CAMG` config + per-frame `{size,w,h,flags,tsUs,jpeg}`; socket EOF/stop closes session/camera/reader/thread. Measured 30.0 fps JPEG streaming on Xiaomi Pad 5.
  - `MainActivity` owns `CameraServer` lifecycle/token updates; `ControlListener` handles `onCameraState`/`onCameraPermissionRequest`; `AppState.cameraOverride` drives Island highlight; `onControlDisconnected` clears state.
  - `Icons.CAMERA=22` custom camera glyph; Island quick action `CAMERA` added as 9th action; expanded panel widened to 60% for clean label spacing; active pink ring like TABLET AUDIO.
- **Windows virtual camera (`windows/src/vcam/cam_shared.h`, `vcam_source.cpp`, CMake target `limitless_vcam_source`)**:
  - User-mode Media Foundation software virtual camera COM source implementing `IMFMediaSourceEx` (via `ChainInterfaces` so QI exposes `IMFMediaSource`/`IMFMediaEventGenerator`), `IMFMediaStream2` (QI exposes `IMFMediaStream`/`IMFMediaEventGenerator`), `IMFActivate`+`IMFAttributes`, `IMFGetService`, `IKsControl`, `IMFSampleAllocatorControl`; single 1280x720@30 stream offering NV12 and RGB32; reads latest frame from seqlock-protected file-backed shared mapping (`C:\ProgramData\Limitless\cam_frames.dat`), converts NV12->RGB32 when requested, emits studio-black frames when no live frame.
  - Registered HKLM CLSID `{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}` via elevated helper (`limitless_camtool.exe register-vcam` copies DLL to `C:\ProgramData\Limitless`, grants LOCAL SERVICE/SYSTEM/Users RX ACLs); host auto-registers if missing. Structure adapted from MIT VCamSample (added to THIRD_PARTY_NOTICES).
  - Fixed WRL QueryInterface base interfaces with `Microsoft::WRL::ChainInterfaces` (initial QI failures fixed), verified `CoCreateInstance IMFActivate` + `MFCreateVirtualCamera`/`Start`/`Remove` hr=0.
- **Windows host (`windows/src/app/limitless.cpp`, `camtool.cpp`, CMake)**:
  - New camera override module: connect camera channel + config/first-frame validation (permission error surfaced), WIC JPEG decode -> BGRA -> existing AVX2 `convertBgraToNv12` (scales to fixed 1280x720) -> seqlock shared file write; reader thread tracks frames/logs; `camShared` uses file-backed mapping (Global named mapping failed for non-admin; file-backed works cross-session with Frame Server).
  - Virtual camera creation via `MFCreateVirtualCamera(SoftwareCameraSource, Session, CurrentUser, "Limitless Tablet Camera", CLSID)` + `Start` after COM apartment init on worker threads; `MFStartup`/`MFShutdown` in `wWinMain`.
  - Laptop webcam override: new `limitless_camtool.exe` (WIN32, elevated via `ShellExecuteExW runas`) with `disable <out>` (enumerate Camera-class PnP devices, skip virtual/SWD, `CM_Disable_DevNode`, write IDs), `enable <in>` (`CM_Enable_DevNode`), `register-vcam`, `unregister-vcam`. Host writes `HKCU\Software\Limitless\cameraDisabledBackup`, restores on toggle-off, `disconnectAll`, `WM_APP+11` control loss, `WM_DESTROY`, and `restoreStaleCameraOverrideOnStartup()` after a crash. `limitless_camtool.exe` + `limitless_vcam_source.dll` build next to host exe.
  - Toggle wired to Deck RPC `camera_override {}` and host UI new `CAMERA OVERRIDE` row (window client 940x920): `TABLET CAM` / `TABLET CAM ON` active pill, status `ON - TABLET FRONT CAMERA (LAPTOP CAM DISABLED)` / `OFF - LAPTOP WEBCAM ACTIVE` / busy; `CameraState` control type 13 on connect/toggle; `CameraPermissionRequest` type 14 sent before connecting.
  - Failure cleanup: partial failures remove virtual camera, close socket/shared memory, re-enable any disabled webcam; WM_TIMER detects unexpected reader exit while active (`g_camReaderExit && !g_camStop`) and spawns cleanup with status/log; removed stale stream-ended status during intentional stop.
  - Logged disclosed platform note: tablet panel may drop to 60 Hz while camera is open (host target stays 120 Hz).
- **Docs**: protocol, ARCHITECTURE section 14, SECURITY, PIPELINE Phase 7, BENCHMARKS, README, THIRD_PARTY_NOTICES.

### Verified
- **Activation (Island + host UI)**: Island `CAMERA` and host UI `TABLET CAM` toggled successfully; logs: `camera: tablet camera stream 1280x720@30 JPEG` -> `first tablet frame decoded (1280x720 JPEG -> 1280x720 NV12)` -> `disabled laptop webcam devices: USB\VID_2B7E&PID_B597&MI_00\...` -> `virtual camera 'Limitless Tablet Camera' started` -> `camera: override active; virtual camera streaming to PC; laptop webcam disabled`; UI/Island active highlights verified (screenshots).
- **Virtual camera output**: `MFEnumDeviceSources` returned count=1: `Limitless Tablet Camera (Windows Virtual Camera)` while `USB2.0 HD UVC WebCam` PnP status was Error (disabled). Probe `MFCreateVirtualCamera`/`Start`/`Remove` hr=0; SourceReader RGB32 got 3,686,400-byte frames with non-black pixel data; a saved frame preview confirmed real tablet camera image.
- **Toggle off/restore**: logged `virtual camera removed hr=0`, `re-enable laptop webcam(s) (tablet toggle) ok`, `override stopped (tablet toggle); laptop webcam restored`, backup cleared, `USB2.0 HD UVC WebCam OK`, Android camera frames stopped; tablet stream returned to 120 Hz (SF 8,333,333 ns) / 120 fps / 0 skips, bitrate recovered 25->40 Mbps.
- **Crash recovery**: force-killed host while active -> webcam stayed disabled, backup remained, virtual camera disappeared (`MFEnumDeviceSources` count=0); restart logged `camera: recovering laptop webcam state after previous exit` + `re-enable laptop webcam(s) (startup recovery) ok`, backup cleared, webcam OK, stream resumed 120 fps.
- **Known platform limitation (measured & documented)**: while tablet camera is active, MIUI drops the tablet panel from 120 Hz (mode 1, SF 8.33 ms) to 60 Hz (mode 2, SF 16.67 ms) even when `preferredDisplayModeId` is re-asserted; host flow-control follows ~60 fps / ~200 ms E2E and adaptive bitrate steps 40->25, then recovers to 120 Hz / 40 Mbps after camera off. Host `targetFps` remains 120 (no code fps fallback); note logged and documented. CAMERA permission tested with `pm grant`; runtime request code implemented for normal users.

## 2026-12-15 - Session 30 (Toggleable Display Lock hotkeys + HD vector cursor shapes on tablet)

### Request
- Pressing `Ctrl+[` again should release the lock (detoggle); same for `Ctrl+]` and `[ + ]` — all should be toggleable functions.
- Tablet cursor did not change to the I-beam over typable elements or the pointing-hand/finger over clickable elements.
- The arrow on the tablet looked ugly/non-HD: the black outer outline was too thick and too blurry.

### Fix
- **Display Lock toggles (`windows/src/app/limitless.cpp`)**:
  - `handleDisplayLockLaptopHotkey`: if already locked to Laptop (`kind==1`), `releaseDisplayLock("hotkey Ctrl+[")`; otherwise lock/switch to Laptop.
  - `handleDisplayLockTabletHotkey`: if already locked to Tablet (`kind==2`), `releaseDisplayLock("hotkey Ctrl+]")`; otherwise lock/switch to Tablet.
  - `handleDisplayLockChordHotkey`: if any lock is active, release it (`hotkey [ + ]`); otherwise lock display under cursor. `Ctrl+Alt+L` remains toggle/unlock. Target switches (e.g., Laptop -> Tablet via `Ctrl+]`) still work.
- **Cursor shape detection (host)**:
  - `cursorSenderThread` loads standard shared cursor handles (`LoadCursorA` IDC_ARROW, IBEAM, WAIT, CROSS, UPARROW, SIZENWSE, SIZENESW, SIZEWE, SIZENS, SIZEALL, NO, HAND, APPSTARTING, HELP) once and maps `GetCursorInfo().hCursor` to shape codes (0 arrow, 1 I-beam/text, 2 hand/finger, 3 crosshair, 4 NS, 5 WE, 6 NWSE, 7 NESW, 8 move, 9 wait, 10 help, 11 up-arrow, 12 unavailable; unknown custom cursors fall back to arrow).
  - `T_CURSOR` now populates the `shape` byte (offset 5) and sends whenever position, visibility or shape changes (`g_lastCursorShape`); reset on stream start.
- **Cursor shape + HD rendering (Android)**:
  - `ControlChannel` parses shape byte; `ControlListener.onCursor(x,y,visible,shape)`, `MainActivity.onCursor/applyCursor` pass shape to `CursorView.updateCursor`.
  - Rewrote `CursorView` drawing: hardware-antialiased vector shapes drawn at high resolution (`k=1.55*u`) — crisp arrow, white I-beam with thin dark outline, union-path pointing hand, crosshair, double-headed resize arrows at 0/45/-45/90 deg, four-way move, busy ring, up arrow, unavailable; no blurry shadow, outline reduced to ~2.1 px final (`strokeWidth` grid 1.35) vs previous ~5.3 px stroke + ~10 px shadow. Cursor invalidation bounds cover all shapes; shape changes invalidate at same position.
- **Docs**: protocol Cursor shape values; ARCHITECTURE inputs/display lock; SECURITY toggle wording; PIPELINE; BENCHMARKS.

### Verified
- **Display Lock toggles**: `Ctrl+[` lock Laptop -> same again release; `Ctrl+]` lock Tablet (cursor centered 2880,600) -> same again release; `Ctrl+[` then `Ctrl+]` switched target -> `Ctrl+]` released; `[ + ]` chord locked Laptop (`0,0-1920,1080`) -> same chord again released (`0,0-3840,1200`). Log lines `released from ... by hotkey Ctrl+[ / Ctrl+] / [ + ]`.
- **Cursor shapes on tablet (screenshots, 2560x1600)**: over OpenCode input text box -> crisp I-beam (light stem + thin dark outline); over blue `BENCHMARKS.md` link -> clean white pointing-hand/finger; over background -> new HD arrow with thin outline and no blurry border/halo. Shapes update at hotspot on change.
- **Final state**: display lock unlocked, host running, APK installed on `dd5697a0`, Secondary Display streaming ~120 fps / 0 drops.

## 2026-12-15 - Session 31 (Display-lock-safe touch scoping: never inject onto Laptop; touches stay on Tablet/VDD and lock stays untouched)

### Request
- While Display Lock was held on the Laptop screen, swiping/touching the tablet touchscreen caused the gesture to pass
  onto the Laptop (cursor clipped to Laptop edge, button/drag events injected there).
- Touch features must only ever be applied to the tablet screen / Tablet/VDD display no matter whether Display Lock is
  active, and touching must not interfere with the current lock status or cursor.

### Fix
- **Host touch scoping (`windows/src/app/limitless.cpp`)**:
  - `pointOnTabletDisplay(sx, sy)` validates the mapped screen point against the current capture/VDD rect and
    `MonitorFromPoint` monitor classification (`kind == 2`); fails closed (no injection) if not on the Tablet/VDD monitor.
  - `injectTouch` now serializes with Display Lock (`g_dlMu` -> `g_touchMu`) and branches per lock target:
    - Unlocked or locked to Tablet (`kind==2`): normal mouse injection (`SetCursorPos` + `SendInput` left down/up and
      `action=1` drag moves) only when the point is inside the VDD/lock rect.
    - Locked to Laptop/other display: never calls `SetCursorPos`, never clicks/clips/unclips the host mouse cursor.
      Delivers the touch stream to the Tablet/VDD screen coordinates as synthetic pointer contacts via documented
      `CreateSyntheticPointerDevice(PT_TOUCH, 1, POINTER_FEEDBACK_NONE)` + `InjectSyntheticPointerInput`
      (DOWN / UPDATE / UP with true virtual-screen pixels), so touches still act on the tablet's displayed desktop while
      the lock stays untouched.
  - New DOWN releases any stale button/contact first; UP/CANCEL release active mouse button and synthetic contact; moves
    update cursor or synthetic contact position (swipes/drags work in both paths). Logs once:
    `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)`.
- **Display Lock cursor preservation**:
  - `DisplayLockState` now keeps `lastCursor` / `hasLastCursor`. `displayLockEnforce()` updates it while the cursor is
    inside the lock rect; if a touch-promoted mouse jump or other programmatic move puts the cursor outside, it restores
    the last in-lock position (instead of clamping to an edge) and re-applies `ClipCursor` every 4 ms.
  - `applyDisplayLock`, `releaseDisplayLock`, and `displayLockHandleDisplayChange` release any active injected
    touch/button/contact while holding `g_dlMu`, so switching targets mid-swipe never leaves a stuck button/contact.
- **Docs**: ARCHITECTURE inputs/display lock; SECURITY touch scoping; PIPELINE Phase 5; protocol Touch device->host note;
  BENCHMARKS; PROGRESS. No Android/APK change was required (Android already sends touch down/move/up/cancel).

### Verified (host build + live tablet `dd5697a0`, Secondary Display)
- **Unlocked**: tablet tap `(1280,800)` mapped to screen `(2880,600)`; test window on VDD received mouse down/up at exact
  screen `2880,600`, cursor moved `500,500 -> 2880,600`, no Laptop window events, clip full `0,0-3840,1200`.
- **Locked to Laptop (`Ctrl+[`, cursor `400,250`)**: tablet tap -> host logged the synthetic-touch routing line; VDD test
  window received `WM_POINTERDOWN/UP` and promoted mouse click at screen `2880,600`; cursor stayed exactly `400,250`;
  clip stayed `0,0-1920,1080`; Laptop test window received **0 events**. Tablet swipe `(1280,800)->(1400,760)` produced
  synthetic pointer updates `2880,600 -> 2970,570` and mouse down/up ending at `2970,570`; cursor/clip again unchanged.
  A legacy Win32 button on VDD (`TabletButton` id=1) received `WM_COMMAND id=1 code=0` while locked to Laptop with cursor
  still `400,250` and clip still Laptop.
- **Lock switch mid-swipe**: started a 1.2 s swipe while Laptop-locked and sent `Ctrl+]` mid-gesture -> lock switched to
  Tablet, synthetic contact was released, no stuck left button (`GetAsyncKeyState(VK_LBUTTON)` up), clip Tablet; later
  gesture events stayed on Tablet and no Laptop injection occurred.
- **Locked to Tablet (`Ctrl+]`)**: tablet tap moved cursor `2880,600 -> 2970,570` inside VDD and clicked VDD test window;
  clip stayed `1920,0-3840,1200`; unlock restored full clip. Unlocked swipe moved cursor `500,500 -> 2970,570` and
  clicked VDD only.
- **Final state**: Display Lock unlocked (`clip 0,0-3840,1200`), host running, Secondary Display streaming ~120 fps / 0 drops.
- **Note**: when locked to Laptop, legacy (non-touch-aware) Win32 controls still click via Windows touch-to-mouse
  promotion, which adds ~0.6-0.8 s promotion latency observed in the probes; touch-aware apps receive `WM_POINTER` immediately.

## 2026-12-15 - Session 32 (Island right-click "peek" dismiss: swallow the right click, collapse panel, latch hover until cursor leaves territory)

### Request
- When the expanded Island covers an interactable background control (e.g. a Chrome tab), right-clicking anywhere inside
  the Island should make it vanish so the exposed control can be clicked right under the cursor.
- That right click must be swallowed completely (never activate the background app/context menu).
- After dismiss, hover-expand must not instantly reopen while the cursor is still over the Island area; the user wants to
  move out of the Island territory and re-enter the invoke area to open it again.

### Implementation
- **Host (`windows/src/app/limitless.cpp`)**:
  - Extended the existing Island `WH_MOUSE_LL` hook (`MouseHookProc`) with right-button handling:
    - `WM_RBUTTONDOWN` inside the reported expanded Island rect: set `g_islandRightSwallow`, record tick, send new
      control message type 16 (`IslandDismiss`, empty payload), log
      `island: right-click inside panel -> dismissed (right click swallowed, no background context click)`, return 1.
    - `WM_RBUTTONUP`: if swallow flag set, clear it, post `WM_APP+10` to refresh hook lifetime, return 1 (swallowed even
      if panel already collapsed or cursor moved outside).
    - `WM_RBUTTONDBLCLK`: swallowed while expanded inside panel or while swallow flag active.
    - `WM_MOUSEMOVE`: defensive cleanup of stale swallow flag after 5 s when right button is no longer down.
  - `updateIslandHookOnUi()` keeps the hook installed while `connected && (islandExpanded || islandRightSwallow)` so the
    paired right-up is always swallowed after the tablet collapses the panel; clears swallow flag on disconnect; hook
    still uninstalled when idle. Existing left-click forward-to-Island path unchanged.
- **Protocol (`protocol/protocol.md`)**: host -> device control type `16 IslandDismiss` (empty) — collapse expanded Island
  and latch hover until cursor exits Island territory.
- **Android**:
  - `Proto.kt`: `T_ISLAND_DISMISS = 16`.
  - `ControlChannel.kt`: `ControlListener.onIslandDismiss()`; parse type 16.
  - `MainActivity.kt`: `onIslandDismiss()` -> `island.dismissByHostRightClick()` on UI thread.
  - `IslandView.kt`: added `suppressHoverUntilExit` latch; `dismissByHostRightClick()` sets latch + `collapseNow()`.
    `onHostCursor()` clears latch only when cursor is outside both activation zone and panel rect; `HIDDEN` refuses to
    arm while latched; `ARMED` cancels if latched; `expandNow()` clears latch. Cursor stays at its position, so the
    underlying tab/button is immediately left-clickable after collapse.
- **Docs**: ARCHITECTURE Island; SECURITY hook/right-click swallow; PIPELINE Phase 9; protocol; BENCHMARKS; PROGRESS.

### Verified (live host + tablet `dd5697a0`, Secondary Display)
- **Setup**: full-VDD topmost probe window logging mouse/context events; cursor made visible (`CURSOR_SUPPRESSED` cleared
  with tiny cancelling relative mouse move); hovered top-center `(2880,30)` -> Island expanded (tablet screenshot showed
  panel gradient pixels).
- **Right-click on Island at `(2880,30)`**: host logged `island: right-click inside panel -> dismissed ...`; probe received
  **0** `WM_RBUTTONDOWN/UP`, `WM_RBUTTONDBLCLK`, or `WM_CONTEXTMENU` events; cursor stayed exactly `2880,30`; screenshot
  after 500 ms showed panel gone (cursor overlay still at hotspot).
- **Hover re-arm latch**: cursor held still for 1 s at `(2880,30)` and wiggled `(2885,35)->(2880,30)` -> screenshot stayed
  collapsed (no hover re-open). Moved out to `(2880,700)` then back to `(2880,30)` -> screenshot showed expanded panel
  again (pink gradient pixels). Re-tested right-click in **lower panel** `(2880,200)`: moving directly into the activation
  zone `(2880,30)` without leaving the panel rect stayed collapsed; leaving to `(2200,200)` and returning re-expanded.
- **Immediate underlying click**: right-click at `(2880,200)`, wait 400 ms, left-click same point while cursor never moved
  -> probe logged `LBUTTONDOWN`/`LBUTTONUP` at screen `2880,200`; zero right/context events. Left-click on Island empty
  margin `(2320,150)` while expanded was swallowed (probe 0 events) and panel remained open.
- **Final state**: right-click dismissed, cursor moved out, Island hidden, probe closed, cursor at `900,500`, click
  `0,0-3840,1200` unlocked, host running, Secondary Display streaming ~120 fps / 0 drops, updated APK installed.

## 2026-12-15 - Session 33 (Active-display-only Win+D: Show Desktop affects only the display under the cursor)

### Request
- Pressing Windows+D should only affect the active display, not minimize/restore windows on both displays at the same time.

### Implementation (Windows host only; no Android/APK or protocol change)
- **Key detection (no keyboard hook)**: dedicated `winDKeyThread` polls `GetAsyncKeyState` every 2 ms on a
  high-resolution timer for plain Win+D (`VK_LWIN`/`VK_RWIN` + `D`, excluding Ctrl/Alt/Shift), increments an atomic
  press sequence and signals `winDThread`. Keeping the watcher independent of the worker means a second Win+D press
  during a settling sequence is never missed (`retrigger`); cheap polling matches the existing `[ + ]` chord approach.
- **Pre-press window cache**: `windowPlacementThread` (35 ms existing poll) refreshes top-level candidate windows
  (visible root windows with title or `WS_EX_APPWINDOW`, skipping desktop/taskbar/shell overlays/cloaked/tooltips) with
  `IsIconic`, `WINDOWPLACEMENT` (`GetWindowPlacement`), monitor device + rect; previous cache retained. At Win+D trigger
  the cache is frozen (`g_winDBusy`); if the latest poll caught a mass shell change (>=2 iconic transitions vs previous)
  the previous snapshot is used so the pre-press state stays intact even if the shell reacted first.
- **Active display**: monitor containing the cursor at the keypress (`resolveDisplayAtPoint`), matching the existing
  screenshot/display-lock cursor-display convention. Cursor position, `ClipCursor`/Display Lock state are never modified.
- **Worker (`winDThread` / `handleWinDShortcut`)**:
  - Determines hide vs restore from per-display state (`WinDDisplayState{hidden, saved[]}` where each saved window keeps
    its pre-press `WINDOWPLACEMENT`) plus live active-display visible window scan. If a new visible window appears on a
    hidden display, the next press hides everything again (matching Windows); toggling a hidden display restores its
    saved windows/placements and clears state. Other displays preserve their pre-press state.
  - Windows shell still runs global Show Desktop (observed in two waves; maximized windows can reach minimized state
    ~0.45-0.65 s after first wave). The worker watches window iconic state, immediately reverses every change on
    non-active displays and enforces the desired state on the active display: restore uses saved `WINDOWPLACEMENT` via
    synchronous `SetWindowPlacement` (flags 0; exact normal/maximized rect/state, no activation) after a
    `SendMessageTimeoutW(WM_NULL, 30 ms)` responsiveness check, falling back to `WPF_ASYNCWINDOWPLACEMENT` only for a
    hung app thread; minimize enforcement uses `ShowWindowAsync(SW_SHOWMINNOACTIVE)` (no activation). Fallback
    `ShowWindowAsync(SW_SHOWNOACTIVATE)` if placement fails.
  - Tight `SwitchToThread` loop for the first 100 ms catches shell waves quickly, then `Sleep(1)` until 600 ms of
    stability after the last mismatch (max 2.5 s) to catch the delayed maximized-window wave; pending new Win+D presses
    abort the loop (`retrigger=1`) and are processed immediately with frozen pre-sequence state. Logs summary
    `win+d: cursor display <Label> (<device>) -> minimized/restored N window(s) ... nonActiveRestored/A/activeRestored/
    minimized/corrections/settle=...ms`, with `retrigger=1` and honest
    `WARNING nonActiveLeftMinimized=...` for UIPI-protected/elevated windows that could not be restored.
  - Graceful host exit restores windows hidden by our Win+D state; normal host integrity, no UIPI bypass, no hooks or
    synthetic input used for this feature.

### Verified (live host + tablet streaming, test windows on Laptop and Tablet/VDD)
- **Shell wave measurement (host paused)**: shell-only Win+D made 6 windows iconic by ~188 ms and a second group of 5
  (maximized Chrome/Explorer windows) at ~633 ms -> worker must catch waves over ~0.7-1 s, implemented via 600 ms
  stability window and async key watcher.
- **Active display = Tablet/VDD (cursor 3000,600)**: single Win+D minimized only VddExp on DISPLAY9 (minimized count 1);
  all 11 non-active Laptop windows restored (log `minimized 1 window(s) on that display only; nonActiveRestored=11 ...
  settle=1014ms/1272ms`); Laptop test window remained visible. Second press restored VddExp, all windows minimized 0
  (log `restored 1 ... nonActiveRestored=11 activeRestored=1 ... settle=1325ms/1448ms`); cursor stayed 3000,600 and clip
  full `0,0-3840,1200`.
- **Active display = Laptop (cursor 900,500) with VddExp maximized on DISPLAY9 (`1909,-11-3851,1139`, zoomed)**: Win+D
  minimized the 12 Laptop windows; VddExp stayed visible and maximized at the exact same rect (log `minimized 12 ...
  nonActiveRestored=1 ... settle=1881ms`). Second press restored all 12 Laptop windows (LapExp back to
  `100,100-520,420`), minimized count 0, VddExp still maximized exact rect (log `restored 12 ... activeRestored=2 ...
  settle=671ms`).
- **Display Lock active**: with `Ctrl+[` Laptop lock (`clip=0,0-1920,1080`, cursor `900,500`), Win+D hide/restore
  affected only Laptop; VddExp untouched; clip/cursor stayed exactly unchanged; `Ctrl+[` unlocked to full desktop.
- **Rapid repeat**: two Win+D presses 80 ms apart on Tablet and Laptop were both caught (`retrigger=1` on first log,
  second restored); final state both displays visible, minimized count 0, VddExp remained maximized exact rect. A
  separate watcher thread prevents a blocking `SetWindowPlacement` call from missing the second press.
- **Geometry/integrity**: saved `WINDOWPLACEMENT` restore avoids the -32000/offscreen corruption seen with repeated
  `ShowWindowAsync(SW_SHOWNOACTIVATE)`; final check found zero offscreen/iconic windows; test probe process closed;
  cursor back at 900,500 visible, clip `0,0-3840,1200` unlocked; host running latest build, Secondary Display streaming
  ~120 fps / 0 drops. Elevated windows on a non-active display remain subject to normal Windows UIPI (logged warning).

## 2026-12-15 - Session 34 (TABLET AUDIO fix: tablet media stream was muted/0 so route was silent)

### Report
- Tablet audio feature did not really work (tapping Island `TABLET AUDIO` muted PC output but no sound came from the tablet).

### Diagnosis
- Reproduced live with the route active: host WASAPI capture/PCM path and Android `AudioTrack` were running
  (`AUDIO_OUTPUT_FLAG_FAST`, fast track active, `Written` advancing at ~48,000 frames/s = 192 KB/s continuously, 0
  underruns). But `dumpsys audio` showed tablet **`STREAM_MUSIC: Muted: true, streamVolume: 0`** (speaker volume 0/150,
  last set by system UI earlier). `AudioTrack` was using `USAGE_MEDIA` -> `STREAM_MUSIC`, so all samples were routed to a
  muted/zero-volume stream: the tablet was silent while the PC endpoint was muted by the host, producing total silence.
- Verified the host/transport was not the cause on this machine: standalone WASAPI loopback probe on the default
  `Speakers (Realtek(R) Audio)` endpoint (48000 Hz/2ch/32-bit float) captured a 440 Hz test tone at RMS 0.262 unmuted,
  RMS 0.276 while endpoint muted, and RMS 0.268 when loopback was started with the endpoint already muted -> endpoint
  mute does not silence loopback capture here. Host stream conversion and delivery were also confirmed end-to-end by
  the new Android diagnostic (below): a 1.5 s PC tone reached Android as PCM16 peak 22411 while the route was active.

### Fix (`android/app/src/main/java/dev/limitless/app/net/AudioServer.kt`, `MainActivity.kt`)
- `AudioServer` now receives application `Context` (from `MainActivity.startChannels`).
- On the first active audio connection, before `AudioTrack.play()`:
  - Requests **media audio focus** (`AUDIOFOCUS_GAIN`, attributes USAGE_MEDIA/CONTENT_TYPE_MUSIC).
  - Checks tablet `STREAM_MUSIC`: if muted or volume 0, sets a safe audible level = 60% of max (90/150 on Xiaomi Pad 5;
    if muted at a nonzero volume, unmutes to that existing volume) and remembers original volume/mute state.
  - Logs `media volume was muted=... vol=... -> raised to ...` or `media volume audible vol=...`.
- Reference-counts overlapping connections/reconnects (`routeConns`) so focus/volume are managed once and restored only
  when the last connection ends. `endRouteAudio()` abandons audio focus and restores the original media volume/mute
  state if the user did not change it while the route was active (if the user adjusted volume, their setting is left).
  Called from the connection `finally` and from `AudioServer.stop()` fallback.
- Added first-audible-PCM diagnostic (`peak > 2048`) logged once per connection; logs `track?` low-latency setup remains
  unchanged. No audio is recorded or persisted.

### Verified
- Reset tablet to the broken state (`STREAM_MUSIC Muted: true, streamVolume: 0`) and forced-killed host while audio was
  active; next host start logged `audio: recovered stale PC output mute state on startup`, cleared `audioMuteBackup`,
  and PC endpoint was unmuted.
- Toggled route ON via Island: host log route start + PC endpoint muted; Android logcat:
  `audio focus requested result=1`,
  `media volume was muted=true vol=0/150 -> raised to 90 muted=false for tablet audio`,
  `tablet audio started rate=48000 stereo PCM16 buf=15376`.
  `dumpsys audio` confirmed `STREAM_MUSIC Muted: false, streamVolume: 90`; AudioFlinger track was an active fast track.
- Played 1.5 s 440 Hz WAV on PC: Android logged
  `tablet audio first audible PCM received peak=22411` (~1.65 s after route start, during the tone), confirming
  PC WASAPI loopback -> float->PCM16 -> port 44004 -> tablet AudioTrack carries real audible samples.
- Toggled route OFF via Island: host logged `audio: tablet audio route stopped; PC output restored` and
  `deck result: audio_to_tablet ok=1 PC audio restored to previous output`; `audioMuteBackup` cleared; PC endpoint
  probe reported `endpoint muted=0`; Android logged `restored tablet media volume to vol=0 muted=true`; `dumpsys audio`
  showed `STREAM_MUSIC` restored to muted true/0; AudioFlinger app tracks active=0.
- Host streaming unaffected (video ~120 fps / 0 drops); updated APK installed on `dd5697a0`.

## 2026-12-15 - Session 35 (TABLET AUDIO Bluetooth override: mute PC Bluetooth render endpoints + force tablet built-in speaker)

### Request
- Does TABLET AUDIO override Bluetooth-connected devices? If not, implement it.

### Implementation
- **PC host (`windows/src/app/limitless.cpp`)**:
  - The default render endpoint was already captured via WASAPI loopback and muted whenever it is Bluetooth.
  - Extended the audio route to also enumerate all active render endpoints (`EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE)`)
    and detect Bluetooth endpoints via `PKEY_Device_EnumeratorName` (`BTH*`: `BTHENUM` A2DP, `BTHHFENUM` hands-free,
    `BTHLEENUM` LE). Every active Bluetooth render endpoint other than the default is muted via `IAudioEndpointVolume`
    and remembered with its original mute state; original state restored on `AudioCap::close()`.
  - 500 ms route poll now also calls `audioSyncBluetoothMutes()`: newly connected Bluetooth endpoints are muted during
    the active route; disconnected extra endpoints are restored/forgotten; existing extra endpoints are kept muted.
  - `audioMuteBackup` registry format extended to semicolon-separated `<endpointId>|0|1` entries covering the default
    endpoint plus extra Bluetooth endpoints (old single-entry value still parses); startup crash recovery restores all
    entries and logs `audio: recovered N stale PC output mute state(s) on startup`.
  - Logs `audio: muting Bluetooth render endpoint '<name>' (<id>) [was muted]` for each extra endpoint; route start log
    mentions count when extra Bluetooth endpoints are muted.
- **Tablet Android (`net/AudioServer.kt`)**:
  - Before playing, finds the built-in speaker via `AudioManager.getDevices(GET_DEVICES_OUTPUTS)`
    (`TYPE_BUILTIN_SPEAKER`) and calls `AudioTrack.setPreferredDevice(builtIn)` so tablet-side Bluetooth/USB/headset
    outputs cannot take the PC audio stream: TABLET AUDIO overrides Bluetooth and always uses the tablet speakers.
    If no built-in speaker device is reported, falls back to default media routing. Logs preferred device id/result.
- **Docs**: ARCHITECTURE section 13 (capture + Android + scope/limits), PIPELINE, SECURITY, protocol audio channel,
  README, BENCHMARKS, PROGRESS. No wire-protocol control changes.

### Verified
- **Active Windows render endpoints enumeration** (no Bluetooth audio endpoint was connected during test; paired
  WH-CH720N/Mivi Play were not active audio endpoints): `enprobe` listed 2 active render endpoints -
  `FxSound Speakers (FxSound Audio Enhancer)` enumerator `ROOT`, `Speakers (Realtek(R) Audio)` enumerator `INTELAUDIO`,
  default = Realtek. Confirms `PKEY_Device_EnumeratorName` reads correctly and the `BTH*` predicate does not false-positive
  on built-in/virtual endpoints. Live Bluetooth hardware mute could not be physically exercised because no Bluetooth
  audio endpoint was active; code path is compiled and shares the verified `IAudioEndpointVolume::SetMute` + backup/restore
  path used for the default endpoint.
- **Tablet preferred speaker routing**: route ON logcat: `AudioTrack: createTrack_l(-1): AUDIO_OUTPUT_FLAG_FAST
  successful; frameCount 3844`, `LimitlessAudio: audio output preferred device built-in speaker id=3 ok=true`,
  `audio focus requested result=1`, `media volume was muted=true vol=0/150 -> raised to 90 muted=false`, second fast
  track creation for speaker succeeded (`frameCount 3844 -> 3844`), `tablet audio started rate=48000 stereo PCM16
  buf=15376`.
- **Route off / restore**: host `audio: tablet audio route stopped; PC output restored`; backup cleared; Android
  `restored tablet media volume to vol=0 muted=true`; AudioFlinger active app tracks 0; PC endpoint unmuted.
- **Final state**: route off, host latest build running, streaming ~120 fps / 0 drops, updated APK installed on
  `dd5697a0`, cursor neutral, backup empty.

## 2026-12-16 - Session 36 (Per-display app/window placement overhaul: UIA taskbar click classification, grouped thumbnails, overlay dismiss guards)

### Request
- Fix per-display app/window placement glitches so every combination of active apps/windows can be opened on each
  display reliably.

### Implementation (host-only: `windows/src/app/limitless.cpp`, `windows/CMakeLists.txt`)
- **Read-only taskbar click classification (UI Automation)**: added `<UIAutomationClient.h>` + `oleaut32` link.
  `queryTaskbarButton()` queries `Shell_TrayWnd`/`Shell_SecondaryTrayWnd` descendants via `IUIAutomation` and checks
  which button rectangle contains the click: `AutomationId` `Appid:` app buttons (with running/pinned state from the
  button name), `StartButton`/`SearchButton` launchers, or other/tray/empty taskbar. Click classification now produces a
  typed `ClickContext`/`ClickKind` (`App`, `TaskbarApp`, `TaskbarUnknown`, `TaskbarLauncher`, `TaskbarOther`,
  `ShellOverlay`, `Desktop`) with separate new-window and existing-window arm flags, expiries and one-shot consumption.
  If the taskbar UIA tree is empty/unavailable, classification falls back to conservative `TaskbarUnknown` click
  handling with the same minimize/dismissal guards. No hooks, no input injection, no new privileges.
- **New-window routing precedence**: Control Deck launch intent > fresh classified click context > same-process window >
  foreground app/shell monitor. A single plain desktop-background click is treated as a weak intent: background popups
  from an app that already has windows on another display stay with that app's display (`same-app window`), while a
  desktop double-click (600 ms/4 px repeat detection) or a launch with no existing process window keeps explicit
  desktop-display intent. Every click resets pending placement reinforcement (`clickStamp`) so it never fights the
  user or leaks a stale click into a later background window.
- **Existing-window activation**:
  - Direct taskbar app-button activation on the other display moves/restores the window there (maximized preserved).
  - Clicking the active app's taskbar button on its own display keeps the minimize and ignores the foreground hand-off
    (next foreground window is not moved); clicking it on the other display's taskbar restores and moves the app there.
  - Clicking the host's own Limitless taskbar button consumes the click but never moves the host window.
  - Clicking a grouped taskbar button opens a shell thumbnail overlay (`XamlExplorerHostIslandWindow`); selecting a
    thumbnail routes the selected existing window to the clicked display via the ShellOverlay click context.
  - Overlay selection/dismissal guards: taskbar-launcher and ShellOverlay clicks only arm existing-window moves for
    app-selector surfaces (Start/Search/Task View/thumbnail overlays) and never for system flyouts
    (`ShellExperienceHost`/`shellhost`/`textinputhost`); if a taskbar-app click opened a grouped overlay and the
    foreground returns to the same pre-overlay app on dismissal without a selection, the intent is cancelled and the
    app is not moved. Clicking Start/tray again to dismiss or clicking off the overlay never moves the prior app.
  - Escape cancellation: the existing 4 ms cursor thread polls `GetAsyncKeyState(VK_ESCAPE)` (including the
    pressed-since-last-poll bit for very short taps; no keyboard hook) and a later Escape cancels the previous click
    context's arm flags so dismissing Start/flyouts/overlays with Escape never moves the returned foreground app or
    leaks to a later window.
- **Touch click recording**: `injectTouch` records tablet touch DOWN as a click at the mapped Tablet/VDD point before
  mouse/synthetic-pointer injection and sets/extends the synthetic-click guard, preventing the cursor thread's
  `VK_LBUTTON` poll from overwriting the click context with a duplicate/injected event (including under Display Lock's
  synthetic pointer path). `recordLaunchClick` keeps a 40 ms same-point dedupe for duplicate mouse/touch observations
  and computes the double-click repeat flag before updating the timestamp.
- **Docs**: ARCHITECTURE section 6 placement paragraph, SECURITY placement paragraph, PIPELINE Phase 5 checklist,
  BENCHMARKS Session 36 verification, README status. No Android/APK change and no wire-protocol change.

### Verified
- **Taskbar app activation/moves**: `PTestA` Laptop `640,270-1280,750` -> Tablet taskbar click -> DISPLAY9
  `2560,324-3200,804` (`moved existing ... -> Tablet (taskbar/shell click)`); Tablet -> Laptop taskbar click -> back to
  `640,270-1280,750`; active-app-on-other-display path verified both ways; maximized `PTestE` moved both ways with
  maximized rect `1909,-11-3851,1139` preserved.
- **Own-display minimize**: active `PTestF` on Tablet + its Tablet taskbar button -> `iconic=True`, foreground moved to
  `PTestA` still on Laptop, no placement move logged.
- **Grouped taskbar thumbnails**: `latepopup.exe` with 2 windows (Laptop + Tablet); grouped button on Tablet opened
  `XamlExplorerHostIslandWindow`; clicking the left `LateMain2` thumbnail moved it Laptop -> Tablet; reverse grouped
  thumbnail selection on Laptop moved it Tablet -> Laptop. Logs `moved existing 'LateMain2' ... (taskbar/shell click)`.
- **Start launcher / overlay guards**: Start button on Tablet (`2283,1164`) opened the Start/Search overlay on Tablet;
  external new-window launch while Start was open routed `PTestF` to Tablet `(taskbar launcher click)`; second Start click
  closed the overlay returning `LatePopup2` unchanged on Tablet. Active `PTestA` on Laptop + Start on Tablet + click
  inside Start search box + instant synthetic Escape closed Start and returned `PTestA` on Laptop with no move log
  (Escape cancellation verified; fixed 40-byte `INPUT` test helper sent=1+1). System clock/Notification Center clicks on
  Laptop (`1824,1050`) and Tablet (`3790,1164`) never moved active `PTestF` on Tablet.
- **Desktop / background / touch**:
  - Single desktop click on Tablet then external `PTestG` launch -> Tablet `(desktop click) moved`.
  - `LateMain4` on Laptop + single desktop click on Tablet + delayed same-process `LatePopup4` -> stayed Laptop
    `(same-app window) ok` (weak desktop click did not hijack a background popup).
  - `adb -s dd5697a0 shell input tap` on empty Tablet desktop -> foreground `Progman`; touch tap on Tablet `PTestA`
    taskbar icon moved `PTestA` to Tablet via recorded touch click.
  - Display Lock to Laptop (`Ctrl+[`: clip `0,0-1920,1080`, cursor `1124,1050`): Tablet taskbar tap logged
    `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock
    untouched)` and moved `PTestA` -> Tablet with cursor `1124,1050` and clip `0,0-1920,1080` unchanged; `Ctrl+[`
    release restored clip `0,0-3840,1200`. Cursor woken after synthetic touch.
- **Final state**: test processes (`ptestA/B/F/G`, `latepopup`) closed, user windows remained on Laptop, host latest build
  running streaming ~120 fps / 0 drops (E2E ~45-50 ms), audio route off and backup empty, updated APK unchanged.

### Notes / limits
- A PowerShell/.NET UIA client occasionally returned 0 descendants for the secondary taskbar after Start open/close;
  the host's native `IUIAutomation` query returned the expected tree, and the `TaskbarUnknown` fallback preserves
  safety if a provider is unavailable. `XamlExplorerHostIslandWindow` has no UIA descendants, so thumbnail clicks are
  classified by the overlay root/exe and the foreground transition.
- Synthetic instantaneous Escape was used for the overlay cancellation test; real keyboard Escape is caught by the same
  polling path. Windows did not close the grouped thumbnail overlay on synthetic Escape in this build, but its
  toggle/click-off/dismiss guards are covered structurally and by the foreground-return cancellation branch.

## 2026-12-16 - Session 37 (Remove bottom-left stream HUD pill from Secondary Display)

### Request
- Remove the ugly bottom-left pill showing FPS / ping(E2E ms) / drops on the tablet.

### Implementation
- **`android/app/src/main/java/dev/limitless/app/ui/CursorView.kt`**: removed the Secondary Display stream HUD pill
  entirely — its `hud*` state/measurement/layout, 400 ms `Handler` ticker, `pill`/`pillStroke` paints, HUD
  `onDraw` block (white capsule + status dot + mono text), `onTouchEvent` hit target that toggled the bench overlay,
  and now-unused imports/`Fonts.init`. `CursorView` is now a pure HD vector cursor overlay in every mode.
- **`MainActivity.kt`**: removed the now-unused `cursorView.onToggleBench` wiring and updated the pointer-overlay
  comment. Bench board remains available via Island > `BENCH` and the `bench_toggle` control RPC.
- **`BenchOverlayView.kt`**: updated KDoc to reference Island > BENCH / RPC instead of the removed pill tap.
- **Docs**: ARCHITECTURE (cursor section + source list), PIPELINE (Phase 6 bench toggle + Phase 5 cursor-only
  overlay note), BENCHMARKS, PROGRESS. No host or wire-protocol changes.

### Verified
- `gradlew.bat --offline assembleDebug` succeeded; APK installed on `dd5697a0` (`lastUpdateTime 2026-12-16 04:28:30`).
- Relaunched Limitless (`--autolaunch`) and captured tablet screenshot (`2560x1600`): bottom-left HUD pill is gone
  (clean desktop/wallpaper, no FPS/MS/DROP capsule, no invisible touch block); host streaming ~120 fps / 0 drops.
  Bench overlay still reachable from Island `BENCH` (unchanged path).

## 2026-12-16 - Session 38 (Display-centered Win+D overhaul)

### Request
- Win+D was malfunctioning; first understand what Windows Win+D actually does, then implement a display-centered active-display-only approach.

### What Windows Win+D actually does (measured/confirmed)
- Win+D is an **Explorer-owned global Show Desktop command**, not a per-monitor feature: a press minimizes all
  visible top-level app windows on every monitor in up to two waves (delayed/maximized windows can arrive ~0.5–0.7 s
  after the first wave) and shows the desktop globally. `RegisterHotKey(MOD_WIN, 'D')` fails with error 1409
  (`ERROR_HOTKEY_ALREADY_REGISTERED`) because the system owns the chord, and project rules forbid a keyboard hook.
- After the old worker programmatically restored windows on non-active displays, subsequent Win+D presses still acted
  globally on every visible window (the shell does not maintain per-display Show Desktop state), so the host must
  enforce the per-display result on every press. Previous implementation bugs observed: active display was resolved in
  the worker instead of at the keypress edge (cursor could move before processing), restoring non-active windows via
  `SetWindowPlacement(SW_SHOWNORMAL/MAXIMIZED)` activated them and stole foreground/cursor focus, grouped geometry was
  only iconic-checked, and timing/settle was fragile.

### Implementation (`windows/src/app/limitless.cpp`, `#include <deque>`)
- **Key watcher (`winDKeyThread`)**: 2 ms `GetAsyncKeyState` polling (no keyboard hook; plain Win+D, modifiers excluded)
  now captures a `WinDPress` queue entry at the exact press edge: cursor position/monitor device (`resolveDisplayAtPoint`),
  and the pre-press foreground window from the previous non-held poll (`lastSeenFg` updated only while the chord is not
  held, so Explorer cannot race the foreground capture).
- **Window-to-display mapping by center**: `snapshotWinDWindow` computes each window's monitor from the center of its
  actual rect when visible (normal placement `rcNormalPosition` when minimized), falling back to `MonitorFromWindow`.
  Cache entries include iconic, zoomed, `WINDOWPLACEMENT`, actual rect, monitor device/rect.
- **Per-display state**: `WinDDisplayState{hidden, savedFg, saved[]}` stores each hidden window's exact
  `WINDOWPLACEMENT`, maximized flag, and actual rect, plus the foreground app window on that display before hiding.
  Other displays' hidden states are preserved independently by HWND set during every press.
- **Snapshot/cache**: 35 ms `windowPlacementThread` cache refresh; `beginWinDSnapshot` freezes the cache while busy,
  uses the previous snapshot if any visible->iconic transition already appeared (shell wave started before our snapshot),
  and appends live unknown visible windows. Rapid presses stay queued with `retrigger` and share the frozen snapshot.
- **Display-centered transition**: active display hide saves visible windows and minimizes with
  `ShowWindowAsync(SW_SHOWMINNOACTIVE)`; active restore returns saved windows via non-activating
  `restoreWindowPlacementNoActivate`. Non-active displays get their pre-press iconic/zoomed/bounds state restored
  (desired=preIconic, or hidden for their own stored hidden state). `restoreWindowPlacementNoActivate` uses
  `SetWindowPlacement(SW_SHOWNOACTIVATE)` for normal windows and, for maximized windows, marks
  `SW_SHOWMINIMIZED | WPF_RESTORETOMAXIMIZED` then `ShowWindow(SW_SHOWNOACTIVATE)` (synchronous when the window thread
  is responsive after `SendMessageTimeout`, async fallback for hung windows) — verified no activation/focus stealing and
  exact normal/maximized rects.
- **Settling**: worker enforces desired iconic state and, for restores/corrected windows, zoomed state and exact rect
  across a minimum 1.1 s observation window with 550 ms stability after the last mismatch (max 3.5 s), catching
  Explorer's delayed wave. `nonActiveLeftMinimized` warning retained for UIPI-protected windows; graceful host exit
  restores all saved windows with the same non-activating path.
- **Foreground handling**: after settle (unless the user clicked during settle), restores the pre-press foreground
  candidate if still visible/not hidden, otherwise the active display's saved foreground when restoring, using
  `AttachThreadInput` + `BringWindowToTop`/`SetForegroundWindow`; never activates windows during the shell-wave
  corrections themselves. Active-display hide with foreground elsewhere leaves that display's app focused; restoring an
  active display whose pre-hide foreground was its app returns focus to it.
- **Docs**: ARCHITECTURE, SECURITY, PIPELINE, README, BENCHMARKS, PROGRESS.

### Verified (live host + tablet streaming, PTestL/PTestT test windows)
- **Tablet active (cursor 2880,600), PTestL maximized foreground on Laptop, PTestT maximized on Tablet**:
  - Hide: PTestT iconic; PTestL remained visible `-9,-9,1929,1029` maximized and **foreground stayed PTestL**; cursor
    stayed `2880,600`; all 4 non-active windows restored each press; log `minimized 1 ... nonActiveRestored=4 ... settle=1116ms`.
  - Show: PTestT restored to exact `1909,-11,3851,1139` maximized; PTestL stayed maximized/foreground; cursor unchanged;
    `settle=1121ms`.
- **Laptop active (cursor 900,500), PTestL maximized foreground, PTestT maximized on Tablet**:
  - Hide: all 5 Laptop windows minimized (PTestL, Limitless, OpenCode, Brave, NVIDIA overlay); PTestT stayed visible
    maximized exact `1909,-11,3851,1139`; cursor unchanged `900,500`; foreground desktop; `settle=1103ms`.
  - Show: PTestL back to `-9,-9,1929,1029` maximized and foreground restored, OpenCode `160,0-1850,1028`, Brave
    `-9,-9,1929,1029`, Limitless `160,113-1118,1080`, NVIDIA overlay `0,0,1919,1080`; PTestT untouched exact max;
    `settle=1114–1121ms`.
- **Display Lock Laptop** (`Ctrl+[`: clip `0,0-1920,1080`, cursor `960,540`): Win+D hide/restore affected Laptop only,
  PTestT remained max; cursor `960,540` and clip unchanged through both presses; `Ctrl+[` unlock restored full
  `0,0-3840,1200`.
- **Rapid double press ~80 ms apart on Tablet**: first log `... settle=185ms retrigger=1`, second restored; final both
  PTestT max `1909,-11,3851,1139` and PTestL max `-9,-9,1929,1029` visible, zero minimized leftovers.
- **Final state**: host latest build streaming ~120 fps / 0 drops; test windows closed; user windows (Brave max,
  OpenCode, Limitless, NVIDIA overlay) visible; cursor unlocked neutral.

## 2026-12-16 - Session 39 (Complete Island / Performance / Deck redesign + Hybrid removal)

### Request
- Complete redesign of **Limitless Island**, the **Performance tab** (formerly Six Eyes) and the **Control Deck**.
- Keep the overall theme black, burgundy and white; clean, premium, minimal, responsive, low overhead.
- Local reference image `64b7d277f909aa5b5084805d0926f82f.jpg` as the Deck layout/style reference (modular dark frame,
  left icon rail, large hero + bottom capsule bar, right stacked cards, bottom control/mixer grid).
- Remove the **Hybrid** option completely.
- Island keeps Display Lock, Screenshot, Camera Override and Speaker Override, and adds/redesigns:
  Dynamic Volume Slider (real Windows sync, mute, drag + scroll), Per-Application Audio Mixer (icons, per-app
  sliders + mutes, expandable), Window Teleport (focused app/game between displays, configurable hotkey, state
  preserved), Immersive Mode (secondary display), Tablet Brightness Control (actual panel brightness, dynamic slider).
- Deck contains the per-app mixer, Window Teleport, Immersive Mode and Tablet Brightness (plus Display Lock,
  Screenshot/Combined Shot, Camera Override, Speaker Override in the rail/master card).

### Implementation

#### Theme / visual system (Android + host console)
- `android/.../ui/Theme.kt` rewritten to **Obsidian / Burgundy**: near-black `#090708`/`#120C0F` background with
  restrained burgundy radial glows/vignette/grain, layered dark cards (`#1E1519`/`#130F11`, hairline `#3B2B32`,
  top highlight, burgundy rim), signature `#EE0039 -> #54091B` gradient cards/capsules, white text `#F5EFF1`,
  muted `#B3A6AB`/`#7C6F75`, pink accent `#FFB1C4`; new `Art.inset()`, `Art.slider()` (recessed track, crimson
  gradient fill, halo, white knob) and `Art.switch()`.
- `Icons.kt` expanded with SPEAKER, BRIGHTNESS, MIXER, TELEPORT, IMMERSIVE, VOLUME, MONITOR, CHEVRON, SPARK, LOCK.
- `AppIcons.kt` added: decodes/caches host telemetry base64 32x32 PNG app icons (bounded 40-entry cache).
- Windows host Direct2D console recolored to match: obsidian background with subdued burgundy header wave, dark
  caption/DWM attrs, dark panels, white capsule CTA with dark ink + crimson trailing circle, dark active pills;
  mode rail now SECONDARY / PERFORMANCE / DECK (Hybrid button removed); footer shows Window Teleport hotkey.

#### Hybrid removal (complete)
- `Proto.kt`: `MODE_HYBRID` removed; `MODE_SIXEYES` renamed `MODE_PERFORMANCE`; `TelemetryChannel` reports
  `Performance`/`ControlDeck`/`SecondaryDisplay`; `OverlayView` updated.
- `MainActivity`: mode clamp 0..2, hotkey mode cycle `% 3`, comments/UI labels updated; `ControlChannel` clamps
  incoming `SetMode` to 0..2.
- `DashboardView` rewritten with 3 tabs; all Hybrid items, draw paths and stats removed; `IslandView` 3-tab segmented
  rail (DISPLAY / PERFORMANCE / DECK); host `controlReaderThread`, `WModeChanged`, host UI buttons/rail/mode arrays
  and click handling updated to 3 modes (mode 3 coerced to 0).

#### Host backend (`windows/src/app/limitless.cpp`)
- **Master volume / mute**: `IAudioEndpointVolume` helpers (`audioMasterGet/SetVolume/SetMute/Adjust`) on the default
  render endpoint (`eRender/eConsole`); `volume` (delta) and `mute_toggle` now use the endpoint API; new strict RPCs
  `set_volume {"level":0..100}` and `set_mute {"muted":bool}`. `AudioLevel` control message (type 17) sent on connect,
  after every change, and polled every ~200 ms by the telemetry thread so external Windows volume/mute changes sync
  back to the tablet sliders.
- **Per-application audio mixer**: `enumerateAudioMixer()` via `IMMDeviceEnumerator -> IAudioSessionManager2 ->
  IAudioSessionEnumerator -> IAudioSessionControl2/ISimpleAudioVolume` (non-expired sessions, deduped by PID,
  active-first, up to 12). Process executable base name + `FileDescription` via version API; 32x32 icon extracted
  (`SHGetFileInfoW` + `DrawIconEx` into DIB with alpha fix) and PNG-encoded via WIC (`CreateStreamOnHGlobal`) +
  base64, cached per executable path. Strict RPCs `set_app_volume {"pid":int,"level":0..100}` and
  `set_app_mute {"pid":int,"muted":bool}` using `ISimpleAudioVolume::SetMasterVolume/SetMute` for all sessions of
  that PID. Telemetry JSON adds `"audio":{"master":..,"muted":..,"mixer":[{pid,app,name,vol,muted,active,icon}]}`.
- **Window Teleport**: `teleportFocusedWindow()` moves the focused app window Laptop <-> Tablet using
  `GetWindowPlacement`/`SetWindowPlacement` preserving maximized vs normal, relative center/proportion (maximized
  normal rect scaled proportionally to target work area), clamped inside target work rect; fallback restore ->
  `SetWindowPos` -> `Sw_MAXIMIZE`/`SetWindowPos` if cross-monitor placement is ignored; re-asserts foreground. Skips
  shell/own/minimized/cloaked windows; reports errors (elevated windows stay UIPI-bound). New RPC `window_teleport {}`
  and global hotkey `RegisterHotKey` id `0x4C47`, configurable `HKCU\Software\Limitless\teleportHotkey` (default
  `Ctrl+Alt+T`, fallbacks `Ctrl+Alt+Shift+T`, `Ctrl+Alt+F9`, `Ctrl+Alt+F11`), worker-thread execution on `WM_HOTKEY`;
  telemetry exposes `"teleportKey"`.
- **Immersive Mode**: `toggleImmersive()` finds visible `Shell_SecondaryTrayWnd` windows intersecting the Tablet/VDD
  monitor rect via `EnumWindows`/`GetWindowRect`, stores handles + original visibility, hides them with `ShowWindow`
  (re-hides rewritten taskbars on every hide), restores with `SW_SHOWNOACTIVATE` on toggle-off, disconnect, control
  loss and host exit; primary taskbar/windows untouched. RPC `immersive {}`, control message `ImmersiveState` (type 18,
  sent on connect/toggle), telemetry `"immersive"`.
- **Display Lock telemetry**: `displayLock.{active,target}` snapshot added (mutex-protected `displayLockSnapshot()`).
- **Island host input**: `MouseHookProc` now captures left-button down inside the panel and always forwards the
  matching up even if dragged outside (slider drags cannot stick), and swallows/forwards wheel notches over the panel
  as `IslandScroll` (type 19, `i16 steps`); cursor stream drives slider dragging. Right-click peek unchanged.
- **Telemetry JSON**: dynamic `std::string` builder (grows with mixer + icons) adds `audio`, `immersive`,
  `displayLock`, `teleportKey`; existing fields unchanged. `sendImmersiveState()`/`sendAudioLevel(true)` sent on
  connect.
- **Host console UI**: 3-mode buttons/rail; recolored dark theme; footer shows teleport hotkey and control RPC hint.

#### Android backend / protocol / MainActivity
- `Proto.kt`: added `T_AUDIO_LEVEL = 17`, `T_IMMERSIVE_STATE = 18`, `T_ISLAND_SCROLL = 19`; removed `MODE_HYBRID`.
- `ControlChannel.kt`: parses 17/18/19, clamps SetMode to 0..2, new `ControlListener` callbacks
  `onAudioLevel/onImmersiveState/onIslandScroll`; clears host state on disconnect.
- `PcTelemetry.kt`: `MixerApp` data class; `PcTelemetry` adds `audioMaster/audioMuted/mixer/immersive/lockActive/
  lockTarget/teleportKey`; parses telemetry audio/displayLock/immersion; updates shared `AppState`; optimistic
  `patchMixer(pid, vol/muted)` for immediate UI feedback.
- `State.kt`: shared `masterVolume`, `masterMuted`, `masterKnown`, `immersive`, `displayLockActive/Target`,
  `teleportKey`, `tabletBrightness`; `resetHostState()` on link loss.
- `MainActivity.kt`: new `ControlListener` handlers; central `requestCameraToggle()`; Island/Dashboard listeners
  (`onIslandAction`, `onTabletBrightness`/`onDeckBrightness`, `onIslandGeometry`); touch `ACTION_MOVE` forwarded to
  Island drag; `onHotkey` cycles `% 3`; tablet brightness `initTabletBrightness/applyTabletBrightness` using
  fullscreen `LayoutParams.screenBrightness` 5..100%, persisted in SharedPreferences `limitless.tabletBrightness`
  (saved on >=2% steps + onPause), initialized from saved value or system `SCREEN_BRIGHTNESS`; logs changes.

#### Limitless Island (`IslandView.kt` full rewrite)
- Compact obsidian/burgundy pill (infinity mark + LIMITLESS + live dot) expands via a single Choreographer animator
  (easeOutCubic open / easeInOutCubic close, smooth width/height/radius morph) into a 1320-design-px panel; mixer opens
  with its own smooth height animation; no periodic redraws while hidden (250 ms ticker only while expanded).
- Header: brand + live status (`LIVE fps ms battery`) or transient action result from `onDeckResult`.
- 3-mode segmented rail DISPLAY / PERFORMANCE / DECK (selected white pill with dark ink).
- Master Volume card: real Windows volume %, mute button, slider drag (touch + host cursor) and host mouse wheel over
  the card; optimistic local value + throttled `set_volume`/`set_mute` RPCs; deduped sends; syncs from `AudioLevel`.
- Tablet Brightness card: brightness %, sun icon, slider drag + wheel; applies window brightness directly (5-100%).
- Quick tiles: LOCK (`display_lock`, active from telemetry), SHOT (`screenshot`), CAMERA (`camera_override` + runtime
  permission), SPEAKER (`audio_to_tablet`), TELEPORT (`window_teleport`, sub-label shows configured hotkey), IMMERSIVE
  (`immersive`) with gradient active state.
- Expandable App Audio Mixer (MIXER button with rotating chevron): 2x2 cells, host-sent app icon decode/fallback
  monogram, active dot, name, %, mute button + slider; drag + wheel support; `set_app_volume`/`set_app_mute` RPCs;
  message when no active apps; +N MORE counter in header.
- Host pointer: click-down starts slider drag; `onHostCursor` updates value while dragging; up from host hook ends it
  even outside panel; right-click peek dismiss preserved.

#### Performance tab (`DashboardView.kt` full rewrite)
- Shared dark chrome: brand + `LIMITLESS | 01 PERFORMANCE / 02 CONTROL DECK`, 3-tab header with press animation,
  footer link/fps/latency + transient action result.
- Performance layout: burgundy FPS hero (Game FPS when PresentMon exists; stream FPS while streaming; otherwise
  honest GAME FPS N/A) with target chart + capture/encode/drops or target/avg/1%-low; GPU card (big util + temp,
  power, VRAM, clock, utilization bar); System card (CPU util/temp/clock, RAM bar + GB, laptop battery/AC + tablet
  battery/charging); full-width Stream Pipeline strip (Capture/Encode/Send/Present bars vs target, in-flight/target/
  encoder); bottom LINK (latency, bitrate, ping, drops, in-flight, preset), ACTIVE WINDOW (app, mode, encoder, power
  sync, teleport key), TABLET (battery/charging/temp, brightness, charge current, refresh/stream, presented fps).
- N/A for missing fields; local battery refreshed 1 s; history sampled 400 ms; ticker 250 ms only while visible.

#### Control Deck (`DashboardView.kt` Deck tab)
- Outer obsidian frame with rounded rail/hero/side cards following the reference layout:
  left rail: white spark brand circle; 7 tool buttons SHOT, BOTH (`screenshot_combined`), LOCK, MOVE
  (`window_teleport`), FULL (`immersive`), SPKR (`audio_to_tablet`), CAM (`camera_override`) with active gradient
  states + labels; bottom DISPLAY button returns to display mode.
  centre hero: burgundy gradient panel with watermark infinity mark, ACTIVE WINDOW / PC + link state, large focused app
  name, white WINDOW TELEPORT capsule + global hotkey hint pill, and reference-style bottom media transport bar
  (white play/pause circle, prev/next, real stream FPS/latency/encoder label + health bar).
  centre bottom App Audio Mixer: 2x3 grid cards with icons, ACTIVE/IDLE SESSION, value, mute button, large slider
  (drag + optimistic patch + `set_app_volume`/`set_app_mute`), +N MORE count.
  right column: link pill; Master Audio card (large %, mute button, draggable real Windows volume slider, Speaker
  Override row with switch); Display card (Display Lock + Immersive toggle rows with real telemetry states);
  Tablet card (big brightness % + battery/charging, draggable brightness slider, temp/current/panel/stream rows).
- Press feedback via Choreographer only while pressed; hit shapes built during draw; sliders throttle RPC (~45 ms)
  / brightness (~30 ms) and dedupe identical values; drag never sticks on cancel.

### Verified (live host + dd5697a0, 2560x1600 tablet)
- **Build/install**: `gradlew.bat assembleDebug` BUILD SUCCESSFUL; host cmake build OK (`Limitless.exe`); APK
  streamed-installed on `dd5697a0` (`Success`); cleared test app data and relaunched via host `--autolaunch`:
  `first frame sent +1540ms`, streaming `sentFps 120.0`, `devFps 120.1`, `drops=0`.
- **Visual checks (tablet screenshots)**:
  - Performance: obsidian/burgundy layout renders with GPU/CPU/RAM/ping/live active window/tablet battery+temp;
    no Hybrid tab; header tabs DISPLAY / PERFORMANCE / DECK; active window `OpenCode.exe`; N/A for stopped stream.
  - Deck: rail + burgundy hero + right cards + 2x3 mixer renders; app icons decoded (Wallpaper64, Windows Explorer,
    OpenCode, Brave Browser); Master Audio 30%/75% etc; Tablet brightness/battery; active gradients for Immersive and
    Display Lock states; action result line in footer.
  - Island: compact pill panel over Deck and over live Secondary Display stream (header `LIVE 120.0 FPS 64.2 MS`),
    mixer expands smoothly (2x2 cells with icons/sliders/mutes), collapses back to compact panel, quick tile labels
    show configured hotkey, transient results in header; clean Secondary Display stream after collapse.
- **Master volume / mute**: `set_volume` from Island tap 50% -> host `deck result set_volume ok=1` and independent
  Core Audio query `master=50%`; host-pointer drag 15% -> 75% streamed logs 15,20,25,29,40,50,55,65,70,75 with final
  AudQ `75%`; Deck swipe `75% -> 76%`; `set_mute` toggled `muted=True`/`False` reflected in AudQ; **external** Windows
  endpoint change to 30% (independent COM helper) synced to tablet UI within 900 ms (`30%` screenshot) via
  `AudioLevel` polling; Island host-wheel over master card `50% -> 60%` (logs 55,60); mute click unmuted via AudQ.
- **Per-app mixer**: Island `set_app_volume pid=2884` throttle stream 33..64%, Deck app mute/unmute
  (`set_app_mute ok=1 ... unmuted`) and slider 15..60% then restored to 100% (`level=94`, `level=100`); telemetry
  refreshed telemetry/patched UI (Wallpaper64 64% muted shown in both Island and Deck background); host enumerate
  shows 4 sessions active-first with decoded icons.
- **Window Teleport**: default hotkey `Ctrl+Alt+T` moved PTestL Laptop `300,200-940,680` -> Tablet
  `2220,247-2860,727` (foreground stayed PTestL, PTestT untouched), second hotkey returned exact
  `300,200-940,680`; maximized PTestL `-9,-9,1929,1029` -> Tablet `1909,-11,3851,1139` (zoomed=True) and back exact
  zoomed; Deck hero button (`window_teleport {}`) did the same round-trip; configurable keybind test: set
  `HKCU\Software\Limitless\teleportHotkey = Ctrl+Alt+Shift+Y`, restarted host -> log
  `window teleport hotkey registered: Ctrl+Alt+Shift+Y (configured)`, new hotkey teleported while old `Ctrl+Alt+T` did
  not; removed override -> final host registered default `Ctrl+Alt+T`.
- **Immersive**: Deck toggle -> host log `immersive: ON (1 secondary taskbar hidden)`, independent visibility check of
  `Shell_SecondaryTrayWnd` (h=65982) `False`; Island quick tile toggled ON/OFF; Deck toggle restored
  `secTrayVisible=True`; telemetry/UI switch state active/inactive confirmed in screenshots.
- **Tablet Brightness**: Island/Deck slider tap + swipe updated logcat `tablet brightness -> 75%`, then 62% etc;
  brightness slider drag in Deck logged continuous 54..62%; host wheel on brightness card 24% -> 29%; persistence
  verified: set 50% -> `am force-stop` + host restart -> fresh process log `tablet brightness -> 50%`; reset to 24%
  matching system brightness; fresh install default reads system 24%.
- **Deck controls**: Display Lock rail -> `display lock: locked to Tablet (DISPLAY9) rect=1920,0-3840,1200`, cursor
  clipped `1920,0-3840,1200`, Deck switch ON `LOCKED TO TABLET`; `Ctrl+Alt+L` unlocked, clip restored
  `0,0-3840,1200`, switch OFF; Screenshot/Combined Shot rail saved `Limitless_20261216_054545.png` and
  `Limitless_combined_20261216_054546.png`; media play/pause `ok=1`; Speaker Override row toggled `audio_to_tablet`
  on (`PC output -> tablet ... PC endpoint muted`) and off (`PC output restored`) cleanly.
- **Island interactions**: hover over live Secondary Display stream (host cursor at tablet top-center) opened panel,
  cursor visible above; wheel over master card, mute click, brightness wheel over card worked while streaming;
  quick tiles SHOT/IMMERSIVE toggled via touch and reported results in header; mode tabs clickable; threshold/auto
  collapse/outside tap collapse preserved; left-button drag release outside panel handled by host capture.
- **Streaming / efficiency**: final host build running with default hotkey, tablet Secondary Display streaming
  `sentFps 120.1`, `devFps 120.4`, `drops=0`, `e2e ~52 ms`; screenshots at 2560x1600; no AndroidRuntime failures.
- **Cleanup**: test windows PTestL/PTestT closed; test registry `teleportHotkey` deleted; PC endpoint volume/mute
  restored to pre-test state (`0%`, muted); Wallpaper64 session volume restored to 100%; app test prefs cleared then
  brightness reset to 24% (system value); host window and user windows left visible; cursor unlocked neutral.

### Notes / limits
- PresentMon game FPS remains unavailable (`fps.game/avg/low1 = null` -> N/A) until the approved ETW helper exists;
  Performance tab shows GAME FPS N/A honestly in native mode because streaming is suspended by design in native modes.
- Elevated (admin) foreground windows cannot be moved by the non-elevated host Window Teleport (UIPI); error is
  reported in the log/result.
- Camera Override runtime permission routing was kept intact (Island/Deck `camera_override` -> MainActivity
  `requestCameraToggle`), but the camera/VDD merge itself was not re-toggled in this session.

## 2026-12-16 - Session 40 (Max-resolution stream option from desktop app)

### Request
- Make it possible to run the tablet at its maximum supported resolution through an option in the desktop app; look up the tablet's max resolution support and expose that setting.

### Tablet / display capability findings
- Xiaomi Pad 5 (`dd5697a0`) display (`dumpsys display`): physical `1600x2560` (landscape `2560x1600`), supported panel modes `1600x2560@120.00001` and `1600x2560@60.000004` (mode 1 = 120 Hz active), rotation 1 landscape logical `2560x1600`; native panel max stream resolution is therefore **2560x1600** (16:10) at up to 120 Hz.
- Signed VDD `\\.\DISPLAY9` enumerates: `1920x1200@120/60`, `2560x1600@120/60`, `1600x1000@120/60` (all 32 bpp, orient 0 landscape base modes). 2560x1600@120/60 is available, so max-resolution streaming is possible with no VDD config edit.

### Implementation (`windows/src/app/limitless.cpp` only; Android already handles dynamic DisplayInfo dimensions)
- **Host console RESOLUTION row** (new row between hero and bitrate; window client grew 920 -> 956 px, rows compacted to 60 px): label `RESOLUTION`, description (`BALANCED 1920x1200 (16:10)` / `TABLET MAX 2560x1600 (NATIVE 16:10)`), two pill buttons `1920x1200` (id 100) and `2560x1600 MAX` (id 101) with active gradient/hover states.
- **Persistence**: `AppState::resolutionMode` in `HKCU\Software\Limitless\resolutionMode` (DWORD 0 = 1920x1200, 1 = 2560x1600 max; default 0 for fresh installs; `loadResolutionMode/saveResolutionMode`, `kResolutionPresets`).
- **VDD mode switching**: added `vddCurrentDevName`, `vddModeMatches(baseW,baseH,hz,portrait)`, `vddApplyDisplayMode(baseW,baseH,hz,portrait,changed)`; enumerates matching base DEVMODE, constructs landscape or portrait (`DMDO_90`, swapped logical dims) target preserving position/refresh/bits, calls `ChangeDisplaySettingsExA(CDS_UPDATEREGISTRY)` (landscape-first fallback if needed). Rewrote `vddSetRefresh` to work at any resolution/orientation via target=cur freq change; rewrote `syncGeometryFromVdd` to read actual VDD DEVMODE dims instead of hardcoded 1920x1200/1200x1920.
- **Unified transition** `applyDisplayTransition(wantPortrait, why)` replaces orientation-only path: checks `vddModeMatches`, stops video worker if running, switches VDD mode, syncs geometry + sends `DisplayInfo`, repaints secondary taskbar on Tablet display (`refreshSecondaryTaskbarOnTablet` via `RedrawWindow(RDW_INVALIDATE|RDW_ALLCHILDREN|RDW_UPDATENOW|RDW_FRAME)`), waits 150 ms, restarts stream if it was running; used for startup (`loadResolutionMode` applied before first launch), host UI resolution clicks (ids 100/101 log `display resolution: selected ...`) and tablet orientation changes (`applyTabletOrientation` wrapper).
- **Latency tuning at max resolution**: in `streamWorkerThread`, when no env `LIMITLESS_CREDIT` override and `streamW*streamH >= 2560*1600`, default in-flight credit cap is 6 instead of 12 (bounds queue latency ~40-50 ms vs ~90-100 ms at cap 12 while decoder sustains ~107-118 fps at the 120 Hz slot grid); 1920x1200 keeps cap 12.
- Existing GPU zero-copy capture+NVENC path automatically engages at 2560x1600 (`w==streamW && h==streamH`), now with 2560x1600 BGRA capture ring/NV12 texture/NVENC session; bitrate adaptive ladder and explicit Power Sync 60 FPS remain independent user-controlled options. Android decoder/GL path picks up new dimensions from `DisplayInfo` + `VFrame` width/height with no APK change.
- **Docs**: ARCHITECTURE §6, protocol video dimensions, PIPELINE Phase 1/3/10, README, PROGRESS, BENCHMARKS.

### Verified (live host + dd5697a0; host restarted multiple times)
- **Build**: host `cmake --build --preset windows-x64 --target Limitless` OK; no Android source change.
- **Default/balanced 1920x1200**: after switching back from max, `sentFps 120.0`, `devFps 120.1`, `drops=0`, `inflight=6`, `skip=0`, `e2e ~43-52 ms`; host log `display mode: VDD DISPLAY9 2560x1600@120Hz -> landscape 1920x1200@120Hz rc=0`, stream restarted `true`.
- **Max 2560x1600 selected (host UI click `2560x1600 MAX`)**: log `display resolution: selected 2560x1600 (tablet max 2560x1600)`, `display mode: VDD DISPLAY9 1920x1200@120Hz -> landscape 2560x1600@120Hz rc=0`, capture `selected DISPLAY9 2560x1600 ... GPU NV12 path enabled`, Android logcat `host display info 2560x1600@120Hz`, tablet screenshot `ui_max_final.png` (2560x1600) shows full-bleed native-resolution desktop with sharp text and no letterbox; stream stats at 120 target: `sentFps 107-118`, `devFps 107-118`, `drops=0`, `e2e 38-50 ms`, `inflight 5-6` (credit cap 6), adaptive bitrate steps `40->25`; host UI row shows `2560x1600 MAX` active.
- **Max 2560x1600 + explicit 60 FPS Power Sync**: host click `60 FPS` -> `power sync (manual mode 2): targetFps=60`, `stream fps 120->60 (reconfigure ok)`; stats `sentFps 60.0`, `devFps 59.3-60.4`, `drops=0`, `e2e 34.7-35.1 ms`, `inflight=2`, `skip=0`; `AUTO` restored target 120 (`stream fps 60->120`).
- **Persistence + startup**: `resolutionMode=1` saved; fresh host restart with `--autolaunch` applied max at startup: log `capture: selected DISPLAY9 2560x1600`, `first frame sent +1441ms`, streaming max without clicking again.
- **Live switches**: 1920 -> 2560 and 2560 -> 1920 while streaming, plus native-mode Deck -> change resolution to 1920 -> Display -> max, all switched VDD mode, restarted stream, no crash; tablet screenshot clean, no stale taskbar tiles (taskbar repaint helper added after observing a Windows stale-taskbar repaint glitch on an early switch).
- **Portrait max**: `wm user-rotation lock 0` -> log `tablet orientation: 1600x2560 rotation=0 -> portrait`, `display mode: VDD DISPLAY9 2560x1600@120Hz -> portrait 1600x2560@120Hz rc=0`, restarted stream `true`; portrait screenshot `ui_max_portrait.png` (1600x2560) full-fill 0 drops (~94 fps at 120 target); back to landscape `display mode ... 1600x2560@120Hz -> landscape 2560x1600@120Hz rc=0` 0 drops; `wm user-rotation free` restored auto-rotate.
- **Final state**: host console latest build running with `resolutionMode=1` (2560x1600 max active) streaming ~109-115 fps / 0 drops at 120 target (or exact 60 with Power Sync 60 FPS); host window 940x956 client fits within 1920x1080 usable area; test env var removed; no Android changes/install needed.

### Notes / limits
- Tablet hardware decoder sustains ~107-118 fps at 2560x1600 (120 Hz slot grid) vs exact 120.0 at 1920x1200; this is reported honestly in host stats (no silent 60 fps switch). Selecting the explicit `60 FPS` Power Sync option gives exact 60.0 fps, 0 drops, lower latency for max resolution.
- Adaptive bitrate still steps down toward 25 Mbps on sustained credit pressure at 120 target/max resolution; user can pick a higher preset; at explicit 60 FPS no credit pressure occurs.

## 2026-12-16 - Session 41 (Proper single-file Limitless.exe that does everything on launch)

### Request
- Need a proper executable for Limitless that, when launched (double-click), does all the work automatically instead of requiring the build tree and `--autolaunch` workflow.

### Implementation
- **Single-file Release packaging (`windows/package.ps1`, `windows/CMakeLists.txt`)**:
  - Bumps Android app to `versionCode 2` / `versionName 0.3.0` (`android/app/build.gradle`, `Proto.VERSION_NAME`), host handshake appVersion `0.3.0`.
  - `windows/package.ps1` builds the debug APK (unless `-SkipAndroid`), builds Release `limitless_camtool.exe` and `limitless_vcam_source.dll`, stages runtime payload (`fonts/*.ttf`, platform-tools `adb.exe` + `AdbWinApi.dll` + `AdbWinUsbApi.dll`, APK as `limitless.apk`, camera helper/DLL, adb Apache-2.0 `NOTICE.txt`), configures CMake with `-DLIMITLESS_EMBED_RUNTIME=ON`, builds Release `Limitless.exe` with embedded RCDATA resources (stamp 199, payload 201-213), copies to `dist\Limitless.exe` + `dist\THIRD_PARTY_NOTICES.md` + `dist\adb-NOTICE.txt`, and creates Desktop shortcut `Limitless.lnk`.
  - CMake statically links MSVC CRT (`CMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded$<$<CONFIG:Debug>:Debug>`) so the exe depends only on Windows system DLLs (verified `dumpbin /dependents`).
- **Embedded runtime extraction (`windows/src/app/limitless.cpp`)**:
  - `prepareRuntimePayload()` runs at startup before COM/ADB/fonts: reads RCDATA resources, compares embedded stamp with `%LOCALAPPDATA%\Limitless\runtime\.stamp`, extracts/refreshes 13 files (fonts, adb+DLLs, APK, camtool, vcam DLL, adb-NOTICE) into `%LOCALAPPDATA%\Limitless\runtime` (missing/size-mismatch files repaired; atomic temp+MoveFileEx writes).
  - `findAdb()` prefers `exeDir\adb.exe`, then runtime payload `adb.exe`, then existing user SDK/PATH installs; `loadUiFonts()` loads extracted runtime fonts first then exe-dir fonts; `camExeDir()` prefers runtime dir containing extracted camtool, falling back to exe dir. Dev builds without embedded resources still work from build tree.
- **Auto-launch / auto-install / auto-reconnect**:
  - Normal launch (no arguments) sets `g_autoLaunchDesired=true` and posts `WM_APP+20`; `--no-autolaunch` disables (debugging). `--autolaunch` remains accepted.
  - Inside `doLaunch()` after device guard: `ensureTabletAppInstalled()` queries `cmd package list packages --show-versioncode dev.limitless.app`; if missing or versionCode < 2 and bundled APK exists, runs `adb -s dd5697a0 install -r "<runtime\limitless.apk>"` (status `Installing Limitless tablet app...`) before forwards/am start/connect/stream.
  - Auto-connect supervisor in the 500 ms `WM_TIMER`: while desired, not connected and not launching, retries `beginLaunchAsync()` every ~4 s (tablet plugged in later, ADB auth prompt accepted, tablet app killed). Unexpected control disconnect (`WM_APP+11`) keeps desired true, reports `Tablet disconnected - reconnecting...` and retries. Successful launch clears `g_lastLaunchFailed`.
  - Host UI **STOP STREAM** clears `g_autoLaunchDesired` (no auto-relaunch until **LAUNCH** clicked, which re-enables desired); system resume also re-enables desired and reconnects.
  - Protocol/app telemetry version bumped to 0.3.0 (`protocol.md` example, host handshake, `Proto.VERSION_NAME`, Android gradle).
- **Docs**: README run section, ARCHITECTURE §10 startup/packaging, SECURITY item 13 payload, THIRD_PARTY_NOTICES (adb embedded / fonts embedded), PIPELINE Phase 4 bullet, PROGRESS, BENCHMARKS.

### Verified
- **Packaging script**: `powershell -ExecutionPolicy Bypass -File windows/package.ps1` completes end-to-end; output `dist\Limitless.exe` = **15,293,440 bytes (~14.58 MB)**, Desktop shortcut `C:\Users\Vishu\Desktop\Limitless.lnk` created.
- **Dependencies**: `dumpbin /dependents dist\Limitless.exe` lists only Windows system DLLs (ws2_32, winmm, d3d11, dxgi, d2d1, dwrite, dwmapi, ole32, oleaut32, shell32, powrprof, iphlpapi, advapi32, gdi32, user32, mfplat, mfsensorgroup, kernel32, version, ws2_32) — no VC runtime / no missing DLLs.
- **Clean standalone launch (simulated double-click, no arguments)**: deleted `%LOCALAPPDATA%\Limitless\runtime`, launched `D:\coding\projects\Limitless\dist\Limitless.exe`; log `runtime: prepared 13 embedded file(s)`; runtime contains fonts, adb.exe + DLLs, limitless.apk, camtool, vcam DLL, adb-NOTICE.txt, stamp; `doLaunch begin` -> `control connected` -> `capture: selected DISPLAY9 2560x1600` -> GPU NV12 path -> streaming max resolution (`sentFps ~95-115`, `devFps ~94-118`, `drops=0`, e2e ~39-60 ms at 120 target, `inflight 5-6`); host process path `dist\Limitless.exe`.
- **Auto APK install/update**: first packaged launch on tablet with versionCode 1 logged `tablet app outdated (versionCode 1); installing bundled APK versionCode=2` -> `tablet app installed from bundled APK` -> connected/streamed; device now `package:dev.limitless.app versionCode:2`; subsequent launches skip reinstall.
- **Auto-reconnect after tablet app loss**: `adb -s dd5697a0 shell am force-stop dev.limitless.app` -> host log `control: reader exit (intentional=0)`, `doLaunch begin` ~4.3 s later, `control connected`, `startVideoStream=true`, streaming resumed 0 drops automatically (no click).
- **Manual stop control**: host UI `STOP STREAM` click -> `control: reader exit (intentional=1)`, no relaunch during 6 s wait; `LAUNCH` click -> `doLaunch begin` -> connected -> streaming resumed (`first frame sent +1539ms`, 0 drops).
- **Host UI/visual**: packaged exe PrintWindow screenshot shows Obsidian/Burgundy console with Geist fonts (extracted runtime fonts), RESOLUTION row `2560x1600 MAX` active, live stats, all rows fit 940x956 client.
- **Final state**: final `dist\Limitless.exe` (with adb NOTICE embedded) running from Desktop-shortcut target, streaming max resolution 2560x1600 @120 target ~95-115 fps / 0 drops, tablet app versionCode 2 / 0.3.0, clean runtime extraction.

### Notes
- `windows/package.ps1` requires platform-tools (`adb.exe`, `AdbWinApi.dll`, `AdbWinUsbApi.dll`, `NOTICE.txt`) via `-AdbDir` or default `C:\Users\Vishu\platform-tools`; the resulting exe is standalone.
- Close running Limitless before rebuilding package (dist exe copy would be locked).
- Desktop shortcut points to `D:\coding\projects\Limitless\dist\Limitless.exe`; move exe + recreate shortcut if relocating.

## 2026-12-16 - Session 42 (Bug fixes + dead-code removal / optimization cleanup)

### Request
- Fix bugs and remove dead blocks of code / unused things across the codebase to improve optimization.

### Dead code removed
- **Android UI**: deleted `OverlayView.kt`, `BenchOverlayView.kt`, `ConfirmOverlay.kt` (dead since HUD/bench/confirm removal), removed their imports/fields/wiring from `MainActivity` and `toggleBench`/`bench_toggle`/`disconnect` special-casing; removed `DashboardView.Hit.destructive` + `Listener.onDeck` destructive parameter and unused `statCell` helper; removed unused `IslandView.panelFinal()`, `withAlpha()`, `SystemElapsed` wrapper.
- **Icons**: `Icons.kt` trimmed from 32 to the 17 icons actually used (kept SHOT, CURSOR_LOCK, PAUSE, NEXT, PREV, MUTE, COMBINED_SHOT, CAMERA, SPEAKER, BRIGHTNESS, MIXER, TELEPORT, IMMERSIVE, VOLUME, MONITOR, CHEVRON, SPARK; removed TASK, FOLDER, YOUTUBE, SPOTIFY, DISCORD, MOVE_WINDOW, GAUGE, LEAF, MOON, POWER, VOL_DOWN, VOL_UP, CLOSE, TABLET_AUDIO, LOCK branches and constants; renumbered cleanly 1-17).
- **Theme/fonts**: removed unused `Geist-Bold.ttf` from Android assets and Windows host assets/payload; removed `Fonts.bold`, unused `Palette` constants (`ACCENT_HOVER`, `BURGUNDY_DEEP`, `CORE_HOVER`, `OK`), unused `Art.gradientPill()`, unused `Art.background` glow params.
- **State/telemetry/protocol**: removed unused `StreamStats.codecMime/lowLatency/lastCaptureUs`, `AppState.orientationPortrait/lastPcTelemetry/hudVisible/benchVisible/tabletChargeCounterUah`, `PcTelemetryStore.lastUpdateMs`, `GpuInfo.fanRpm`, `PcTelemetry.acOnline`, unused imports, dead duplicate 3-arg `ControlListener.onIslandConfig` overload, unused `Net.handshakeBytes()`, unused `Proto` constants (FLAG_INTRA_REFRESH/EOS, T_KEY/T_ISLAND_SUPPRESS/T_ACK).
- **Host/tools**: removed unused `AppState.hostDrops/tokenSeq`, `LastClickState.shell` + `isShellClickPoint()`, unused `g_fmtNum`, unused `g_camCfgW/H/Fps`, unused locals in `camReaderThread`; fixed `/W4` warnings in `pattern_host.cpp` (unused `i`), `vcam_source.cpp` (parameter shadows), balanced `cam_shared.h` `SharedHeader` padding (`reserved[22]`, still 128 bytes/no C4324).

### Bug fixes
- **Island volume drag**: `IslandView.updateDragAt(H_MASTER)` tested `v != dragVal` after assigning `dragVal = v`, so the change-detection term was always false; now delegates to `sendVolume(v, force)` (which throttles at 45 ms and dedupes within 350 ms).
- **Bitrate window after video reconnect**: `ControlChannel.statsLoop` now resets `prevBytes` when `bytesInWindow` drops (stream reset), avoiding a negative delta / clamped 0 kbps window.
- **Cursor overlay**: removed redundant full cursor-region invalidation on every unchanged cursor update in `CursorView.updateCursor`; only changed position/visibility/shape dirty rects now.
- **Power notification cleanup**: host now calls `UnregisterPowerSettingNotification(g_acNotify)` in `WM_DESTROY`.
- Bumped Android app to `versionCode 3` / `0.3.1` (`android/app/build.gradle`, `Proto.VERSION_NAME`), host `kTabletAppVersionCode = 3` and handshake appVersion `0.3.1` so packaged host auto-updates tablets from versionCode 2; `protocol.md` example version updated to 0.3.1.
- Suppressed expected Android deprecation warnings (`setDecorFitsSystemWindows`/quad-rect invalidate) so Kotlin compile is clean.

### Verified
- **Android build**: `gradlew assembleDebug` succeeds clean; new APK 3,415,778 bytes (~3.42 MB).
- **Host `/W4` build**: `windows/build/warn` clean of production code warnings (the `SharedHeader` padding warning was removed via `reserved[22]`; only the `/W4` test-config `/EHsc` warning remains).
- **Packaging**: `powershell -ExecutionPolicy Bypass -File windows\package.ps1` end-to-end succeeds; `dist\Limitless.exe` = **15,064,576 bytes (14.37 MB)**, root cause: 12 embedded payload files (Geist-Bold removed); Desktop shortcut `Limitless.lnk` refreshed.
- **Clean standalone launch**: deleted `%LOCALAPPDATA%\Limitless\runtime`, launched `dist\Limitless.exe` with no args; log `runtime: prepared 12 embedded file(s)`, runtime has 8 root files + .stamp + 5 fonts = 13 files; log `tablet app outdated (versionCode 2); installing bundled APK versionCode=3` -> `tablet app installed from bundled APK` -> connected -> streaming `sentFps 115-118`, `devFps 116-117`, `drops=0`, e2e ~39-40 ms at 2560x1600 max resolution; tablet package now `versionCode=3 versionName=0.3.1`.
- **Tablet UI screenshots**: switched host console to PERFORMANCE then DECK then DISPLAY; native Performance and Control Deck render correctly after dead code/icon/font removal (all used icons/fonts present), streaming resumed on DISPLAY (`first frame sent +439ms`).
- **Auto-reconnect**: `adb -s dd5697a0 shell am force-stop dev.limitless.app` -> host log `reader exit (intentional=0)` -> auto `doLaunch begin` ~4.2 s later -> connected -> streaming `sentFps 112`, `drops=0`, e2e 45 ms.
- **Final state**: packaged `dist\Limitless.exe` (PID running from dist) connected/streaming max resolution 0 drops; tablet app 0.3.1 / versionCode 3.

### Notes
- Session 41 history mentions 13 embedded files (Geist Bold included); current payload is 12 files and exe size 14.37 MB.

## 2026-12-16 - Session 43 (Control Deck rebuilt from reference mockup + full touch/mouse interactivity)

### Request
- Control Deck layout looked nothing like the reference image `64b7d277f909aa5b5084805d0926f82f.jpg`, and controls inside the Deck were not interactable.

### Implementation
- **Deck layout rebuild (`DashboardView.kt`, Session 43)**: replaced the previous rail/hero/sidebar arrangement with a normalized `DeckGeo` mapping of the reference wireframe coordinates onto the 2560x1600 design canvas:
  - outer rounded obsidian casing spanning the content area (below shared header, above footer);
  - top-left cream spark disc; vertical rail capsule with 5 tool tiles (SHOT / BOTH / LOCK / MOVE / FULL, active gradients, press feedback, labels), lower SPKR tile, and circular DISPLAY mode button with label;
  - large burgundy hero with centered picture glyph + active window name/subtitle, top status row (LINKED / LIVE FPS+latency), circular camera-override notch button carved into left edge, and bottom-left white `WINDOW TELEPORT` pill (dark spark disc + configured hotkey);
  - inset bottom-right **APP AUDIO MIXER** cutout (dark moat/concave corner matching mockup): white header label pill + 3x3 pill grid (active/volume gradient fill, app name + %, outlined empty pills for unused slots, up to 9 sessions + N MORE, marker dashes); tap toggles mute, horizontal drag adjusts app volume;
  - right column: top link pill; overlapping stacked cards card1 **MASTER AUDIO** (knob capsule, % value, mute disc, slider), card2 **DISPLAY** (knob capsule, LOCK and IMMERSIVE compact toggle buttons with icons+switches), light cream card3 **TABLET** (knob outline, big brightness %, battery/charging, brightness slider, temp/current/refresh/stream rows); bottom-right **MEDIA** fan panel (white header pill, circular screenshot shutter ring, three fanned rotated cards with unrotated NEXT / PREV / PLAY-PAUSE faces).
  - All visible controls register `Hit` rectangles each draw: rail 5 tools + SPKR + DISPLAY, notch CAM, teleport pill, 9 mixer cells, master slider/mute, lock/imm buttons, brightness slider, media screenshot/next/prev/playpause, plus existing header tabs.
- **Interactivity fixes**:
  - `DashboardView.remoteTouch(action, x, y)` synthesizes `MotionEvent`s into the same touch handler so host-forwarded PC mouse click/drag works anywhere finger touch works; mixer cell supports tap (mute) vs horizontal drag (volume) via `pendingAppPid` threshold; removed unused `K_APP_MUTE` path.
  - Host `cursorSenderThread` now polls `GetCursorPos`/`GetAsyncKeyState(VK_LBUTTON)` (no new hook) while the tablet is in a native mode (Performance=1 / Deck=2): when Island is collapsed and the cursor is inside the confirmed Tablet/VDD display rect, it forwards `Touch` type 4 down/move/up at clamped display coordinates; clicks are not recorded as desktop launch clicks; mode changes/disconnect release active drag. `MainActivity.onHostTouch` routes non-Island touches in native modes to `dashboard.remoteTouch`; existing Island routing preserved.
  - Island `MouseHookProc` now forwards `WM_MOUSEMOVE` while a left-button Island drag is captured (`T_TOUCH` action 1), so PC-mouse slider drags in the expanded Island update continuously; added `sendControlTouch` helper.
  - `IslandView.onTouchEvent`: tapping outside an open Island panel collapses it and returns false so the same tap passes through to the underlying Deck/Performance control on the first try.
- **Runtime payload refresh fix**: `prepareRuntimePayload()` now treats a failed forced write as success when the existing target file already matches the embedded resource size (locked by the persistent `adb.exe` daemon); previously a package stamp change caused `failed to extract embedded resource id 207-209` and retried every launch.
- **Version/docs**: bumped Android app to `versionCode 4` / `0.3.2` (`android/app/build.gradle`, `Proto.VERSION_NAME`), host `kTabletAppVersionCode = 4`, handshake `0.3.2`, `protocol.md` version + Host->device Touch note; updated `ARCHITECTURE.md` Deck section/input forwarding/runtime extraction, `PIPELINE.md` Phase 7 bullet, `README.md` current version, `SECURITY.md` item 14, `PROGRESS.md`, `BENCHMARKS.md`.

### Verified
- **Builds**: `windows/build/warn` host `/W4` build clean of app warnings; Android `assembleDebug` clean; full `windows/package.ps1` succeeds -> `dist\Limitless.exe` = **15,073,280 bytes (14.38 MB)** + refreshed Desktop shortcut; final APK installed on tablet (`versionCode=4 versionName=0.3.2`).
- **Runtime extraction**: launched packaged exe after package stamp change while persistent adb daemon held runtime adb files -> log `runtime: prepared 12 embedded file(s)` with no failures; auto-updated tablet versionCode 3 -> 4 on earlier package run (`tablet app outdated (versionCode 3); installing bundled APK versionCode=4` -> installed -> connected).
- **Streaming**: standalone packaged host connected and streamed DISPLAY9 2560x1600 @120 target ~100-114 sent fps / ~99-113 dev fps, 0 drops, E2E ~43-52 ms, inflight 5.
- **Deck layout**: tablet screenshot after switching host to DECK matches the reference mockup composition (outer casing, spark + rail capsule, large hero with notch + white teleport pill, inset 3x3 mixer cutout, stacked right cards with light tablet card, fanned media panel); 3x3 outlined slots visible; cursor overlay absent after moving PC cursor back to laptop.
- **Tablet touch interactions (adb input taps/swipes + host log)**: Display Lock toggle -> `deck exec: display_lock` locked Tablet (second tap correctly returned ok=0 with unlock hotkey hint per protocol); master mute -> `set_mute` ok=1; mixer cell tap -> `set_app_mute` muted; mixer cell swipe -> `set_app_volume` 57/65 (later restored 100, unmuted); SPKR tile -> `audio_to_tablet` ok=1 then tapped via PC mouse to restore PC output; media play/pause -> `media` ok=1; screenshot shutter -> `screenshot` ok=1 saved `Limitless_20261216_115845.png`; brightness slider tap/drag changed 50% -> 73% -> 50%.
- **PC mouse interactions**: Windows cursor moved/clicked on VDD display and forwarded by host polling: Click-Cursor at screen (2385,1251) toggled SPKR tile -> log `deck exec: audio_to_tablet` + route stopped; mouse drag on brightness track moved knob to 73% (tablet screenshot showed 73% + cursor on knob). Display lock released via host WM_HOTKEY; final PC master restored to muted 0%, Wallpaper64 restored to 100% unmuted.
- **Final state**: packaged `dist\Limitless.exe` (PID 5896) running, connected to tablet in Control Deck mode showing rebuilt layout; no display lock, no active audio route, tablet brightness 50%, app version 0.3.2 / versionCode 4.

### Notes
- Display Lock RPC remains lock-only by protocol (`ok=0` with unlock-hotkey hint when already locked); unlock is via the configured host hotkey (Ctrl+Alt+L) or host console. The Deck toggle reflects active state.
- PC mouse forwarding needs the cursor over the Tablet/VDD display rectangle while host is in Performance/Deck native mode and Island collapsed; the cursor arrow overlay remains visible as the pointer.

## 2026-12-16 - Session 44 (Liquid-glass compact Island, Performance removed everywhere, Deck media player)

### Request
- Limitless Island looked bad/AI-coded, lacked liquid-glass effects, and was too big.
- Remove the Performance tab from everything (it showed misleading PC FPS/120 vs 144 Hz).
- Put a media player in the Deck; remove the DISPLAY / PERFORMANCE / DECK header from the Deck so the ONLY way to switch modes is the Limitless Island.

### Implementation
- **Performance tab removed from everything**:
  - Protocol/modes: removed `Proto.MODE_PERFORMANCE`; only Display (0) and Control Deck (2) remain (`ControlChannel`/`MainActivity`/host coerce any other mode to 0); removed `ui.mode=Performance`, host console mode button/rail entries (now DISPLAY / DECK only), Island tab and MainActivity `onHotkey` mode toggle.
  - Android: deleted the entire Performance dashboard from `DashboardView.kt` (`drawHeader`, `sampleHistory`, `drawChart`, `drawBar`, `drawAppIcon`, `drawPerformance` + hero/GPU/system/pipeline/link/active/tablet cards, FPS history, `mode` property, `onModeTab`, `K_TAB`); trimmed `PcTelemetry.kt` to only fields the native UI uses (`sendFps`, `streamLatencyMs`, `activeApp`, `streamLive`, `mixer`, `media`; audio/lock/immersive/teleport state still mirrored into `AppState`); removed unused `GpuInfo` etc.
  - Deck header/mode switching removed: `DashboardView` renders no mode header/tabs; mode switching occurs only through the Island DISPLAY/DECK glass switch. The rail bottom circular button was repurposed from DISPLAY mode-switch to `TASKS` (`task_manager`).
- **Control Deck media player (host -> telemetry -> Deck)**:
  - Host (C++/WinRT `winrt/Windows.Media.Control.h`, CMake adds SDK `cppwinrt` include dir, links `windowsapp.lib`): telemetry thread initializes MTA WinRT apartment and holds `GlobalSystemMediaTransportControlsSessionManager`, queries current session every second -> `MediaSnapshot` (title, artist/albumArtist, album, source AUMID, status playing/paused/stopped/changing/opened, positionMs, durationMs, canPlayPause/Next/Prev/Seek); emits `"media":{...}` or `"media":null` in PC telemetry; logs session changes (`media: Title | Artist | status pos/dur`) and one-time SMTC errors.
  - New whitelisted `media_seek {"positionMs":n}` RPC: flat schema, non-negative <= 7 days, clamps to current session duration, calls `TryChangePlaybackPositionAsync` on a fresh MTA WinRT thread, returns `media seek X ms` or `media seek unavailable`; `media` keeps SendInput media keys.
  - Android `MediaInfo` parser + `PcTelemetryStore` keeps media; Deck MEDIA panel rebuilt as a real player: source header pill (`mediaSourceName` mapping Brave/Spotify/Edge/Chrome/Firefox/Media Player/VLC/Opera + fallback), spinning album disc with play/pause state + click toggle, now-playing title (19px fitted) + artist/album line, progress bar extrapolated live from telemetry timestamp while playing with drag-to-seek (`K_MEDIA_SEEK`, dragKind=4) and elapsed/total mm:ss, fanned NEXT / PREV / PLAY-PAUSE cards (PLAY icon added to `Icons.kt`, PAUSE when playing); idle shows `NOTHING PLAYING / OPEN A MEDIA APP ON THE PC`; added `mediaTrack`/`dragSeekMs`/`seekMsFor`/`send media_seek` handling.
  - Deck frame shifted up into the space freed by the removed header (`DeckGeo.frame` y 88..1446, content `oy=136`), keeping footer result/status line.
- **Island compact liquid-glass redesign (`IslandView.kt` rewritten)**:
  - Geometry: collapsed pill 214x44 (was 268x48), expanded panel **860x312** design px (was 1320x470), mixer expanded 860x486 (was 1320x708) - ~35% narrower, ~34% shorter; padding 24; 2-tab glass switch (DISPLAY/DECK) only; header 32px; two glass slider cards 400x86 (MASTER with mute disc + MIX pill; BRIGHTNESS); 6 glass quick tiles 127x80 (LOCK/SHOT/CAM/AUDIO/TELEPORT/IMMERSIVE); expandable 2x2 glass app mixer (400x62 cells with cached PNG icon, name, volume %, mute disc, slider; up to 4 shown of 12).
  - Liquid glass Canvas: `drawLiquidPanel` = layered soft drop shadows, smoked translucent diagonal gradient, clipped slowly-drifting radial caustic blobs (white specular + burgundy/pink + faint cool prism tint; 14 s cycle, 70 ms ticker only while expanded), frosted top sheet gradient, gradient refractive rim stroke + inner top specular line; `glassFill` = translucent white gradient chips/tiles/cards with grayscale gradient borders and hot/pressed/active states; selected mode tab = luminous frosted white glass capsule with glow; active quick/mixer toggle = accent glass gradient with specular overlay; all previous hit/hover/wheel/drag/dismiss/host-cursor logic preserved with new geometry and 2-mode mapping (0/2).
- Version bump: versionCode 5 / versionName 0.3.3 (`build.gradle`, `Proto.VERSION_NAME`, host handshake 0.3.3, `kTabletAppVersionCode=5`, protocol version).

### Verified
- **Builds/packaging**: Android `assembleDebug` clean (no warnings); host `/W4` clean; full `windows/package.ps1` succeeds -> `dist\\Limitless.exe` = **15,229,952 bytes (14.52 MB)** (adds C++/WinRT windowsapp link) + refreshed Desktop shortcut; clean runtime extraction `runtime: prepared 12 embedded file(s)`; auto-update tablet versionCode 4 -> 5 (`tablet app outdated (versionCode 4); installing bundled APK versionCode=5` -> installed -> connected); both final APK and exe installed/verified (versionName 0.3.3).
- **Deck layout**: screenshot shows no mode header; frame occupied upper area; rail bottom button now TASKS; media panel shows NOW PLAYING / NOTHING PLAYING idle state, album disc, progress 0:00/--:--, fanned NEXT/PREV/PLAY-PAUSE; host console screenshot shows only 01 DISPLAY / 02 DECK buttons.
- **Deck media player end-to-end**: started a temporary Brave window (`--user-data-dir=... --autoplay-policy=no-user-gesture-required`) playing `Limitless Test Track.wav` with `navigator.mediaSession.metadata` (title Limitless Test Track, artist Test Artist, album Test Album). Host log `media: Limitless Test Track | Test Artist | playing pos=14/30000`; tablet Deck screenshot showed source pill, title/artist/album, paused disc state; PC-mouse click on front PLAY/PAUSE card -> host `deck exec: media {"key":"playpause"}` ok -> next telemetry `paused pos=26299/30000`, UI switched to play icon/disc; PC-mouse drag on progress bar -> `deck exec: media_seek {"positionMs":15016}` ok `media seek 15016 ms` -> UI showed 0:15 / 0:30, knob at ~50%, footer `MEDIA SEEK 15016 MS`.
- **Island**: screenshots over live Windows desktop (Disney wallpaper) and over bright white Brave window show compact smoked-glass panel with rounded highlight rim, drifting caustic sheen and frosted sub-cards; only DISPLAY / DECK tabs; over live display status `LIVE 95 FPS 49 MS 100% CHG`. PC-mouse clicked DISPLAY tab -> mode switched to Display (host log first frame +413 ms) while Island remained open; clicked DECK tab -> back to Deck; PC-mouse clicked MIX -> panel expanded with 4 app glass cells (Wallpaper64, OpenCode, Windows Media Player, Brave Browser) icons/sliders/mutes; PC-mouse dragged master volume -> host `set_volume` levels 46 -> 63 -> 79; later restored master to 0% muted via Deck slider click (`set_volume level 0`, muted true). Direct tablet touch not re-tested this session except prior geometry logic; PC mouse + host Touch path verified.
- **Streaming**: standalone packaged launch -> DISPLAY9 2560x1600 @120 target -> `sentFps ~96-114`, `devFps ~96-113`, `drops=0`, E2E ~43-58 ms.
- **Cleanup/state**: temporary Brave test profile/window, Windows Media Player Legacy and test wav/html removed/closed; test media sessions ended; host `dist\\Limitless.exe` running, tablet showing final Control Deck (no header, idle media panel NOTHING PLAYING), Island closed, PC cursor on laptop, master muted 0%, tablet brightness pref 100% (left as found this session), display lock off, audio route off.

### Notes
- Performance tab is gone from protocol/contracts/docs/UI; mode 1 packets coerce to Display.
- Tablet media playback metadata relies on Windows SMTC; apps that do not publish SMTC (e.g. legacy Windows Media Player) simply show NOTHING PLAYING while media keys still work.
- Host exe now links `windowsapp.lib` (C++/WinRT); CMake locates `cppwinrt` headers under Windows Kits `Include/10.*/cppwinrt`.

## 2026-12-16 - Session 45 (PC app Settings screen with full keybind editor)

### Request
- Inside the PC Limitless app, add Settings, and inside Settings provide a way to edit all keybinds.

### Implementation
- **Host Settings UI (`windows/src/app/limitless.cpp`)**:
  - Added a `SETTINGS` pill (`kBtnSettings=120`) beside the primary CTA on the main console; clicking opens a full `HOST CONSOLE / SETTINGS` screen (`g_showSettings`) with `KEYBINDS` heading, instructions, and five keybind rows (whole row clickable, id `130+i`), each showing title, description and current shortcut in a white capsule pill (accent `PRESS KEYS...` pill while recording).
  - Bottom actions: `RESET DEFAULTS` (loads defaults into the draft without applying), `SAVE & APPLY` (validates and registers all + persists), `BACK` (returns to main console discarding unapplied draft); settings message/status line shows recording prompt, captured combo, applied status, validation errors and cancel notices.
  - **Key capture**: clicking a row enters recording (`g_captureKb`); WndProc intercepts `WM_KEYDOWN`/`WM_SYSKEYDOWN` (plus suppresses `WM_SYSCHAR` beep/`WM_CHAR` during capture), ignores pure modifier keys, reads Ctrl/Alt/Shift/Win state via `GetAsyncKeyState`, formats with new `formatHotkeySpec`/`prettyKeyName` (letters/digits/F1-F24/named keys/brackets & punctuation `[ ] ; ' , . / \\ - =`), validates via `parseHotkeySpec` (F-keys alone allowed; otherwise Ctrl/Alt/Shift/Win required), rejects duplicates against other draft bindings with an explicit message, and sets the draft + `CAPTURED <combo> - PRESS SAVE & APPLY`. Esc or `WM_KILLFOCUS` cancels recording. Unsupported keys and invalid combos show clear errors and stay in recording mode.
  - **All 5 global keybinds configurable**: Display Lock Toggle (default `Ctrl+Alt+L`, registry `displayLockKey`), Window Teleport (default `Ctrl+Alt+T`, `teleportHotkey`), Lock Laptop Display (default `Ctrl+[`, `lockLaptopKey`), Lock Tablet Display (default `Ctrl+]`, `lockTabletKey`), Lock Display Under Cursor (default `[ + ]` bracket chord, `lockCursorKey`). Existing `displayLockKey`/`teleportHotkey` registry values are honored; the cursor-lock binding defaults to chord polling and when customized to a normal combo registers `kDisplayLockChordHotkeyId` (0x4C48) and disables chord polling (`g_kbChordMode`).
  - **Keybind runtime refactor**: replaced old `registerDisplayLockHotkey`/`registerTeleportHotkey` and hardcoded Ctrl+[/Ctrl+] logic with `kKeybindDefs[5]`, `registerStartupKeybinds(hwnd)` (loads registry, validates, per-binding fallback to defaults if busy/invalid, logs each registration), `applyKeybindSpecs(hwnd, specs, persist, err)` (pre-validates syntax + duplicates, unregisters all hotkey ids, registers all new ones, rolls back previous registrations if any `RegisterHotKey` fails with `Shortcut already in use: ...`, updates `g_kbLabel/g_kbSpec/g_kbOk/g_kbChordMode`, persists to `HKCU\\Software\\Limitless` via `RegSetKeyValueA`); thread-safe `keybindLabel()` with `g_kbMu` used by telemetry `teleportKey`, display-lock messages/logs, host UI display-lock hint row and footer teleport notice; strip-level lock handlers now use generic log reasons.
  - `WM_HOTKEY` handles new chord id; `WM_DESTROY`/exit use `unregisterKeybindIds(hwnd)`; `SETTINGS` button rendering + hover style added to main console.
- **Docs**: updated `ARCHITECTURE.md` (Settings/keybind editor + hotkey description), `PIPELINE.md` (Phase 5 session 45 bullet), `README.md` (Status settings note), `SECURITY.md` (item 16 keybind editor), `PROGRESS.md`, `BENCHMARKS.md`.

### Verified
- **Build/package**: host `/W4` build clean (only /EHsc test-config notice); `windows/package.ps1 -SkipAndroid` succeeds -> `dist\\Limitless.exe` = **15,249,408 bytes (14.54 MB)**, Desktop shortcut refreshed; startup log lists all 5 keybind registrations (`DISPLAY LOCK TOGGLE = Ctrl+Alt+L`, `WINDOW TELEPORT = Ctrl+Alt+T`, `LOCK LAPTOP DISPLAY = Ctrl+[`, `LOCK TABLET DISPLAY = Ctrl+]`, `LOCK DISPLAY UNDER CURSOR = [ + ] chord`); packaged exe running and streaming (~98 fps / 0 drops).
- **Settings UI screenshots**: main console shows `SETTINGS` pill beside `STOP STREAM`; clicking opens `HOST CONSOLE / SETTINGS` screen with 5 rows showing defaults and Reset/Apply/Back buttons.
- **Capture + apply + real hotkey**: clicked Window Teleport row -> accent recording state `PRESS KEYS...`; sent Ctrl+Alt+Y -> row pill updated to `Ctrl+Alt+Y`, message `CAPTURED Ctrl+Alt+Y - PRESS SAVE & APPLY`; clicked SAVE & APPLY -> log `keybinds: saved and applied`, registry `teleportHotkey = Ctrl+Alt+Y`, UI `SAVED AND APPLIED`; pressed Ctrl+Alt+Y with host foreground -> host log `window teleport hotkey: failed focused window is the Limitless console` proving the new registered hotkey fired (expected failure because host console itself was focused).
- **Reset Defaults + Save**: clicked RESET DEFAULTS then SAVE & APPLY -> log saved/applied; registry now `displayLockKey=Ctrl+Alt+L`, `teleportHotkey=Ctrl+Alt+T`, `lockLaptopKey=Ctrl+[`, `lockTabletKey=Ctrl+]`, `lockCursorKey=[ + ]`.
- **Cancel + Back**: entered recording on Display Lock row, pressed Esc -> `RECORDING CANCELLED`, draft unchanged; clicked BACK -> main console returned (Settings button visible, footer teleport hotkey Ctrl+Alt+T).
- **Final state**: packaged `dist\\Limitless.exe` running, main console visible (not settings), all keybinds reset to defaults and persisted under `HKCU\\Software\\Limitless`, tablet still connected/streaming Display mode ~98 fps / 0 drops.

### Notes
- Every global shortcut the host exposes is in the Settings list: display lock toggle, teleport, laptop lock, tablet lock, and lock-under-cursor (including the `[ + ]` chord default).
- Custom cursor-lock shortcut replaces the bracket chord; Reset Defaults restores `[ + ]`.
- Keybind capture requires clicking the row; no keyboard hooks are used (only window key messages and documented `GetAsyncKeyState`/`RegisterHotKey`).

## 2026-12-16 - Session 46 (Fix Window Teleport not working)

### Report
- Window Teleport did not work for the user.

### Cause
- `teleportFocusedWindow` refused whenever the foreground window was the Limitless console (common after launching the console or interacting with it/Settings), and also refused for desktop/taskbar/minimized/non-app foreground windows. The hotkey path only wrote to the log with no visible status feedback in the console, so pressing Ctrl+Alt+T while the console was focused appeared to do nothing. (Teleport itself worked for normal windowed/maximized apps and the Deck pill in direct testing.)

### Fix
- **Last-app fallback**: cursorSenderThread now tracks foreground changes and stores the most recent real, visible, non-minimized, non-shell, non-console top-level app window (`g_lastAppFg`). `teleportFocusedWindow` checks whether the current foreground window is a teleportable app; if not (Limitless console, desktop/Progman/WorkerW/taskbar/shell overlays, minimized, owned dialog, tool window, or own process), it falls back to `g_lastAppFg` and then to `lastTeleportableAppWindow()` (topmost visible eligible app in Z order). If none exists it reports the specific reason as before.
- **Visible feedback**: `WM_HOTKEY` teleport worker and `executeDeck` `window_teleport` branch now update the host console status line (`Window Teleport: <result>` or `Window Teleport failed` + error line) so outcomes are immediately visible.
- Rebuilt packaged exe with `windows/package.ps1 -SkipAndroid`.

### Verified
- `windows/build/warn` host build clean; package `dist\\Limitless.exe` = **15,250,432 bytes (14.54 MB)**, startup logs all 5 keybinds, streaming ~116-118 fps / 0 drops.
- Direct hotkey: Notepad focused -> Ctrl+Alt+T teleports Laptop -> Tablet (`window teleport: 'Untitled - Notepad' Laptop -> Tablet zoomed=0 normal=2389,344,3828,1031`); second press returns Tablet -> Laptop; maximized Notepad (`zoomed=1`) also teleports correctly both ways.
- Tablet Deck RPC: Notepad focused on laptop, `adb input tap` on hero Window Teleport pill -> `deck exec: window_teleport` ok=1, Notepad moved Laptop -> Tablet.
- Fallback (reported failure case): focused Notepad briefly so it was tracked, then focused the Limitless console and pressed Ctrl+Alt+T -> log `window teleport: 'Untitled - Notepad' Laptop -> Tablet ...` and `window teleport hotkey: ok ...` (no longer refuses when console is foreground).
- Cleaned up test Notepad; host console left running main screen connected/streaming.

## 2026-12-16 - Session 47 (System tray residency + tray menu)

### Request
- Closing the PC Limitless app should reduce it to the system tray; clicking the Limitless tray icon opens it again; right-clicking it shows options like Launch, Display, Deck, Exit, Start on startup, etc.

### Implementation
- **Tray icon (`windows/src/app/limitless.cpp`)**: `addTrayIcon` / `removeTrayIcon` via `Shell_NotifyIconW` (app icon + tooltip "Limitless - Expand beyond the limits"), added at startup after keybind registration and removed in `WM_DESTROY`; registered `TaskbarCreated` message re-adds the icon when Explorer restarts.
- **Close to tray / restore**: `WM_CLOSE` hides the window to tray (`SW_HIDE`, log `window: closed to system tray`) unless `g_exiting`; stream, control link, cursor sender and global hotkeys keep running while hidden. Left-click / double-click tray callback (`WM_TRAYICON`) restores and foregrounds the window (`showMainWindow`); single-instance startup calls `showMainWindow(existing)` so launching `Limitless.exe` again reopens a hidden window. `WM_ENDSESSION` sets `g_exiting` so Windows shutdown exits cleanly.
- **Tray context menu**: `showTrayMenu` builds a Win32 popup (`TrackPopupMenu` + `TPM_RETURNCMD`) with Open Limitless; Launch / Stop Stream (dynamic, disabled while launch busy); Display / Deck (radio-checked, disabled while disconnected); Settings... (restores window and opens the KEYBINDS screen); Start on startup (checkable, reads/toggles `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Limitless` with the quoted current exe path); Exit (sets `g_exiting`, destroys the window -> full cleanup).
- **Docs**: updated `ARCHITECTURE.md`, `SECURITY.md`, `README.md`, `PIPELINE.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Verified
- **Build/package**: host build clean; `windows/package.ps1 -SkipAndroid` -> `dist\Limitless.exe` **15,259,136 bytes (14.55 MB)**; startup log `tray: icon added` + 5 keybinds + `control connected`, streaming ~110-118 fps / 0 drops.
- **Close to tray + restore**: `WM_CLOSE` -> window hidden (`IsWindowVisible=false`), process alive, log `window: closed to system tray`, host stats continued ~118 fps / 0 drops while hidden; tray left-click callback (`WM_TRAYICON` / `WM_LBUTTONUP`) restored window; hiding again then launching `dist\Limitless.exe` restored the window with a single process.
- **Tray menu verified (screenshot + real menu picks)**: menu shows Open Limitless, Stop Stream (dynamic while streaming), ✓ Display, Deck, Settings..., Start on startup, Exit. Picked Open Limitless from hidden -> visible; picked Settings... -> HOST CONSOLE / SETTINGS KEYBINDS screen; picked Deck -> tablet switched to Control Deck (screenshot), then Display -> streaming resumed; toggled Start on startup -> Run value written (`"D:\coding\projects\Limitless\dist\Limitless.exe"`, log `startup: enabled`), toggled again -> value removed (log `startup: disabled`); picked Stop Stream -> stream stopped, then Launch -> `doLaunch` / `control connected` / `first frame sent` and stats resumed ~115 fps / 0 drops; picked Exit -> tray icon removed, sockets/stream exit, process count 0.
- **Final state**: packaged `dist\Limitless.exe` running main console, tray icon active, Display streaming ~115 fps / 0 drops; Start on startup disabled; keybinds defaults; tablet temporary screenshot file removed.

## 2026-12-16 - Session 48 (USB2 Auto Lite: battery / no-dGPU -> 1080p60 simple extension)

### Request
- Add a setting so that when the laptop is not on power or is not on its dGPU, the screen extension shifts to a different simple setting using USB2 to do simple screen extension with 60 fps and 1080p only.

### Implementation
- **Setting (`windows/src/app/limitless.cpp`)**: host Settings screen now has `USB2 AUTO LITE MODE` (toggle ENABLED/DISABLED) above the keybind rows; persisted in `HKCU\Software\Limitless\autoLiteMode` (DWORD, default ON). Settings shows live state (`ON - ARMED (AC + dGPU)...`, `ON - LITE ACTIVE (<reason>) -> 1920x1080 @ 60 FPS ONLY`, `OFF - ALWAYS USE SELECTED RESOLUTION / FPS`). Toggling immediately calls `applyPowerSync("auto lite setting")`, so transitions apply live.
- **dGPU/AC detection**: `probeCaptureGpuState()` enumerates DXGI adapters/outputs (same VDD preference as capture, else primary/secondary) and marks `g_dgpuActive` only when the captured output's adapter is discrete (NVIDIA/AMD or Intel Arc). Called at startup, `WM_DISPLAYCHANGE`, power events, resume and a ~3 s timer poll (4 x 500 ms ticks). AC state remains event-driven via `RegisterPowerSettingNotification(GUID_ACDC_POWER_SOURCE)` / `WM_POWERBROADCAST`.
- **Lite policy and transitions**: `applyPowerSync()` now computes `wantLite = autoLiteMode && (acOnline == false || dgpuActive == false)`, sets effective target FPS 60 and resolution override 1920x1080 (landscape) / 1080x1920 (portrait). Entering/leaving Lite or changing reason logs `lite mode: ON/OFF (reason)` and calls `applyDisplayTransition()` (stops worker, changes VDD mode, syncs geometry, sends DisplayInfo, restarts the right worker). On AC + dGPU (with setting ON) the saved `resolutionMode` and Power Sync FPS/NVENC HEVC pipeline return. `applyDisplayTransition()` uses lite dims/hz whenever `g_liteActive` is set; `WM_DISPLAYCHANGE` is guarded against re-entrant transitions. Host UI rows show `LITE ACTIVE: 1920x1080 @ 60 FPS ONLY (<reason>)`, `CBR / H.264 LITE 10 Mbps`, and `LITE <reason> 60 FPS`.
- **Lite stream worker**: new `streamWorkerThreadLite()` selected by `startVideoStream()` when `g_liteActive`; fixed 60 Hz grid, CPU capture staging (`Capture::allowGpuPath=false`), AVX2 `convertBgraToNv12`, H.264 via new `LiteH264Encoder` (Media Foundation `IMFTransform`):
  - Primary hardware path: Intel Quick Sync Video H.264 Encoder MFT (`CLSID {4be8d3c0-0515-4a37-ad55-e4bae19af471}`), async MFT unlocked with `MF_TRANSFORM_ASYNC_UNLOCK`, CBR 10 Mbps, B-frames 0, low-latency, GOP 120, 60 fps, 1920x1080/1080x1920.
  - Software fallback: Microsoft H.264 Encoder MFT (`{6ca50344-051a-4ded-9779-a43305165e35}`) only if Intel QSV creation/init fails; logged/status/UI/telemetry label `SOFTWARE H264 FALLBACK` (never silent, per rule 5).
  - Output parsed as H.264 Annex-B: SPS/PPS cached into `configCache`, CONFIG packet (flags=2) before first/key frames, key flag on IDR NAL (type 5), `VFrame` codec byte = 2; seq/credit limiter (cap 6, prime 4, `LIMITLESS_CREDIT` override), 10 Mbps CBR, tight event polling loop (~1 ms slices) so QSV input/output stays at steady 60 fps with ~26-30 ms E2E. `g_app.forceIdr` forwarded via `CODECAPI_AVEncVideoForceKeyFrame`.
  - Telemetry: `stream.encoder` = `INTEL QSV H264 (LITE 1080p60)` / `SOFTWARE H264 FALLBACK (LITE 1080p60)`, `stream.width/height`, `power.dgpu/autoLite/liteActive/liteReason`. Android ignores extra fields but host board/telemetry infra uses them.
- **VDD config**: `driver/limitless_vdd_settings.xml` + installed `C:\VirtualDisplayDriver\vdd_settings.xml` add `1920x1080@60`; installed VDD device restarted once via elevated `pnputil /restart-device ROOT\MTTVDD\0000` (existing signed VDD approval; device re-enumerated `\\.\DISPLAY9` -> `\\.\DISPLAY10`, host auto-detects by DeviceString `Virtual Display`). `driver/install_vdd.ps1` comment updated.
- **Android app 0.3.4 / versionCode 6**: `VideoGlView` computes an aspect-fit viewport and sets `glViewport` per frame (16:9 1080p letterboxed on the 16:10 panel; 16:10 streams still fill the panel); `MainActivity.streamViewport()` maps touch, host cursor and host touch through the same viewport in Display mode (native Deck keeps full-screen mapping); bars ignore touch down. Host `kTabletAppVersionCode=6` and handshake `0.3.4` updated; host auto-updated tablet 5 -> 6.
- **Test hooks**: `LIMITLESS_FORCE_LITE=1|2|3` (battery / no-dGPU / both, logged `[TEST OVERRIDE]`) and `LIMITLESS_LITE_SOFTWARE=1` used only for verification; normal operation ignores them.
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `SECURITY.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Verified
- **Build/package**: host `/W4` build clean (warn only `/EHsc` C4530); `windows/package.ps1` full build -> APK `android/app/build/outputs/apk/debug/app-debug.apk` = 3,395,706 bytes (versionCode 6 / 0.3.4); `dist\Limitless.exe` = **15,160,832 bytes (14.46 MB)**; auto-update tablet 5 -> 6 logged (`tablet app outdated (versionCode 5); installing bundled APK versionCode=6`), tablet `dumpsys package` verified versionCode=6/versionName=0.3.4.
- **Normal mode (AC + dGPU, setting ON)**: startup log `gpu (startup): capture adapter NVIDIA GeForce RTX 4060 Laptop GPU vendor=0x10DE (on dGPU)`, `lite mode: ARMED (AC + dGPU) autoLite=ON`, `power sync ... lite=OFF targetFps=120`; VDD restored to 2560x1600@120; GPU NV12 + NVENC HEVC stream connected (~98-115 fps / 0 drops; adaptive 25 Mbps after startup transients).
- **Lite mode (no-dGPU override)**: startup log `lite mode: ON (NO dGPU) [TEST OVERRIDE]`, VDD `2560x1600@120 -> 1920x1080@60 rc=0`, `capture: CPU staging path active`, `lite encoder: using Intel QSV H264 hardware MFT`, `lite stream: INTEL QSV H264 1920x1080 @ 60 FPS, 10 Mbps CBR`; host stats steady ~60 fps sent/presented (e.g. sentFps 59.0-60.0, devFps 59.0-60.4, E2E 25.7-29.5 ms, mbps 9.4-10.6, drops 0, inflight 1-2, skip 0); tablet logcat `decoder started OMX.qcom.video.decoder.avc 1920x1080 mime=video/avc lowLatency=true`; host UI showed LITE rows and Settings `ON - LITE ACTIVE (NO dGPU)`; tablet screenshot showed aspect-correct letterboxed 16:9 desktop centered on the 16:10 panel.
- **Lite mode (battery override)**: startup log `lite mode: ON (BATTERY) [TEST OVERRIDE]`; Intel QSV H.264, sentFps ~59.7-60.0, devFps ~59.4-60.1, E2E ~28 ms, mbps 9.9-10.6, drops 0.
- **Touch viewport mapping (letterboxed lite)**: tablet taps -> Windows cursor: `(1280,100)` -> host `(2880,15)`, `(1280,200)` -> `(2880,90)`, `(2400,1400)` -> `(3720,990)`, top bar `(1280,40)` ignored (cursor unchanged at `100,100`) - mapping matches viewport y=80..1520 x=0..2560 physical.
- **Live toggle off/on with condition present**: Settings DISABLED -> `power sync (auto lite setting) ... autoLite=0 lite=OFF targetFps=120 (was 60)`, `lite mode: OFF`, VDD `1920x1080@60 -> 2560x1600@120 rc=0`, NVENC HEVC stream restarted (~110-113 fps / 0 drops); Settings ENABLED -> `lite mode: ON (NO dGPU)`, VDD back to 1920x1080@60, Intel QSV H.264 ~59-60 fps / 0 drops; registry autoLiteMode toggled 0 -> 1.
- **Software fallback (test override)**: `LIMITLESS_FORCE_LITE=2 LIMITLESS_LITE_SOFTWARE=1` -> log `lite encoder: Intel QSV H264 unavailable (forced software ...); trying Microsoft H264 encoder MFT`, `SOFTWARE H264 FALLBACK ACTIVE`, stream `SOFTWARE H264 1920x1080 @ 60 FPS, 10 Mbps CBR`; stats sentFps ~59-60, devFps ~59-60, drops 0, E2E ~329-333 ms (17-frame software MFT buffering) - clearly surfaced.
- **Final state**: packaged `dist\Limitless.exe` running main console in normal/armed mode (AC + dGPU, autoLiteMode=1, resolutionMode=1 2560x1600@120, NVENC HEVC streaming), tablet on 0.3.4/versionCode 6, VDD config has 1080p60 mode, test env vars unset, Start on startup off.

### Notes
- Real AC unplug and real dGPU disable were not physically toggled; both trigger paths were exercised with the logged test overrides (`LIMITLESS_FORCE_LITE=1/2`). Normal AC+dGPU and live setting toggle transitions were verified directly.
- Lite mode is intentionally fixed 1080p60 / 10 Mbps CBR H.264 only; user resolution/bitrate/Power Sync selections remain saved and apply when returning to normal mode.
- Software H.264 fallback works at 60 fps but has ~330 ms encoder buffering latency; on the target laptop Intel QSV hardware MFT is used (~26-30 ms E2E).

## 2026-12-16 - Session 49 (Host + Android resource optimization pass)

### Request
- Make both apps super optimized so they do not consume a lot of resources while not hindering their own functionalities.

### Baseline measurements (before changes)
- Host Display streaming 2560x1600@120 NVENC HEVC (`perf.ps1`, per-thread CPU time deltas): 32.4-40% of one core; hot threads: Stream 12.9%, Cursor 4.1%, unknown D3D/NVENC driver thread 4.9-7%, UI 2.1%, Telemetry 1.9%, Placement ~2.1%, WinDKey 1.2%, Control 0.8%; WS 166 MB / private 271 MB.
- Host Deck/native mode (stream stopped): 10.3% one core; UI/placement/cursor/WinDKey polling still running.
- Tablet Display streaming (per-thread `/proc/<pid>/task/*/stat` utime+stime deltas; `top` 82.1%): total 82.6% of one core - GLThread 26.6%, JNISurfaceTexture 12.0%, LimitlessDecode 11.6%, MediaCodec_loop 10.8%, LimitlessControlStats 7.0%, binder 6.4%, LimitlessVideoConn 3.6%, HwBinder 2.8%.
- Tablet Deck/native mode: 30.8% of one core - main thread 15.6% (4 Hz full redraw + 250 ms ticker), LimitlessControlStats 5.8% (200 Hz VStats still sent while stream stopped), RenderThread 5.4%, JIT 1.6%, HeapTaskDaemon 0.8%, TelemetryTx 0.6%; top 31.0%.

### Implementation
- **Host cursor thread**: root-caused CPU to waitable-timer units: `-4000` is 0.4 ms, not 4 ms (was waking ~2500x/s); now `-80000` = 8 ms (125 Hz, matches 120 Hz panel). Foreground tracking for teleport fallback every 4th tick (32 ms); `GetCursorInfo` only while connected; bracket/Escape/button checks kept. Cursor CPU 4.1% -> 0.4-0.8% one core.
- **Host Win+D watcher**: `readWinDCombo()` short-circuits: check Win keys first and only query `D`/modifiers when Win is held (typical idle: 2 calls -> 0-1); poll period 4 ms (was 2 ms); foreground update every other tick; `SetThreadDescription` thread names added for diagnostics (UI, Cursor, Stream, LiteStream, Placement, WinDKey, WinD, Control, Telemetry, Audio). WinDKey 1.2% -> ~0.5%.
- **Host placement thread**: adaptive sleep 20 ms when a click/pending placement/WinD is active, 60 ms idle (was fixed 35 ms); Win+D pre-press snapshot cache refreshed every 300 ms or immediately on new window (was every 35 ms for every window).
- **Host telemetry**: cached `exeFriendlyName` per executable path (icons were already cached) so the 1 Hz mixer snapshot no longer reads file version resources repeatedly; Telemetry ~1.6-2.1% -> 0.4-0.8%.
- **Host UI/timer**: Direct2D console repaints at 1 Hz (stream stats and telemetry are 1 Hz) and only while the window is visible (hidden-to-tray does no invalidate/paint); Auto-Lite DXGI GPU probe every 5 s (10 ticks) instead of 3 s and only while Auto Lite is enabled, plus immediate probe when Auto Lite is toggled ON. UI ~2.1% -> ~1.2%.
- **Host stream pacing**: capture pump timer slices 1 ms (was 0.5 ms, halving timer wakeups) and final spin margin 0.15 ms (was 0.3 ms, ~2.4% -> ~1.2% spin burn); capture ring/prefill still 2 slots, 120 Hz grid preserved. (A blocking `AcquireNextFrame(timeout)` experiment was tested and reverted: it reduced send rate to ~83 fps and increased CPU.)
- **Android VStats (`ControlChannel.kt`)**: one reused 52-byte packet (envelope + 44-byte payload) written under `writeLock` with no per-tick `ByteBuffer`/array/`Net.encodeMsg` allocations; interval 16 ms (~62 Hz) while streaming (was 5 ms/200 Hz) and 200 ms (~5 Hz) in Deck/native mode; host credit limiter still zero drops. ControlStats 7.0% -> 2.8% one core streaming and off the top list in Deck.
- **Android video GL (`VideoGlView.kt`)**: `setEGLConfigChooser(false)` (RGB888, no depth/stencil); static GL state (program, texture unit/texture, vertex attrib pointers/arrays) configured once in `setupGlState()`; `getTransformMatrix` only on surface/buffer-size change; `glViewport` only when viewport changes; `glClear` only when letterboxed (or geometry changed); core optimization: skip `updateTexImage`/draw/swap on vsyncs where no frame was released at the previous vsync, while still calling `releaseNextDecoded` every vsync (identical displayed-frame timing; big saving in 60 Hz modes and whenever host fps < panel rate). GLThread 26.6% -> 24.2%.
- **Android supporting paths**: `VideoDecoder.releaseNextFrame` reuses a preallocated `pumpRunnable` (no lambda allocation per frame); `VideoServer` reuses a single header `ByteBuffer` (no per-frame wrap allocation); `DashboardView` ticker 1 Hz (was 250 ms) matching 1 Hz telemetry/media/battery, stops when visibility != VISIBLE/detached and restarts on visible; `Art.background` caches its 4 size-keyed gradient shaders + noise shader instead of allocating them every draw; Choreographer press animation/input invalidations unchanged; `MainActivity.onCursor` coalesces bursts into at most one pending UI update using the freshest cursor sample; Deck CPU 30.8% -> 7.8%.
- **Version**: Android 0.3.5 / versionCode 7, host `kTabletAppVersionCode=7`, handshake `0.3.5`; host auto-updated tablet 6 -> 7. Docs updated (`README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`).

### Verified (final packaged build)
- **Build/package**: host `/W4` clean; full `windows/package.ps1` -> APK 3,548,079 bytes (versionCode 7 / 0.3.5); `dist\Limitless.exe` **15,315,456 bytes (14.61 MB)**; auto-update tablet 6 -> 7 verified.
- **Host final**: Display streaming 2560x1600@120 NVENC HEVC **20.9% of one core** (8 s per-thread sample; Stream 11.1%, D3D/NVENC driver 7.4%, UI ~1.2%, all polling threads <1%), stats **112-117 fps / 0 drops / ~29-40 ms E2E**, WS 177 MB / private 269 MB; Deck/native **3.3% one core** (was 10.3%), private 80 MB, only main UI ~1.2%.
- **Tablet final**: Display streaming **75.9% of one core** (was 82.6%; `top` 71.4%): GLThread 24.2%, JNISurfaceTexture 12.1%, LimitlessDecode 11.6%, MediaCodec_loop 11.1%, binder 6.2%, VideoConn 3.2%, HwBinder 2.9%, ControlStats 2.8%; Deck/native **7.8% one core** (was 30.8%; `top` 7.1%): main 4.6%, RenderThread 1.5%, TelemetryTx 0.5%, ControlStats off top list.
- **Functionality**: Display stream + cursor overlay + tablet touch->host mapping verified (touch (1280,800) -> host (3200,800)); Deck native UI rendered correctly (screenshot), host Settings screen opens/renders/returns; host auto-reconnect after APK install; normal streaming 0 drops; Lite mode sanity (test override no-dGPU): Intel QSV H264 1920x1080@60, 59-60 fps, 0 drops, E2E ~28 ms, tablet CPU 57% one core, letterboxed 16:9 output correct after GL optimizations.
- **Final state**: packaged `dist\Limitless.exe` running normal/armed mode (AC + dGPU, Auto Lite armed, 2560x1600@120, NVENC HEVC streaming ~112-117 fps / 0 drops), tablet 0.3.5/versionCode 7, Display mode; test env overrides unset.

### Notes
- Host Lite mode (battery/no-dGPU) remains the CPU/iGPU QSV path rather than dGPU NVENC: host measured ~72.5% one core (LiteStream 28.6% + Media Foundation/QSV worker threads) and tablet 57% one core at 1080p60; it is intended as the power-saving no-dGPU fallback, not the 120 fps NVENC pipeline. Full 1080p60 0 drops preserved.
- At 120 fps streaming the tablet's remaining CPU is dominated by unavoidable MediaCodec decode + SurfaceTexture/GL composition (~60% of one core); optimization targeted auxiliary threads, empty vsyncs, allocations and native-mode redraws while keeping exact frame timing and 120 fps behavior intact.
- Memory footprint stayed in the same range (host ~270 MB private / ~177 MB WS when streaming, ~80 MB private in native mode; tablet ~150 MB RSS incl. 2560x1600 EGL buffers).

## 2026-12-16 - Session 50 (Immersive Mode: taskbar gone completely + full work area to boundary)

### Report
- Immersive Mode only made the taskbar items disappear; the taskbar should be gone completely and the app/screen should come down to the bottom boundary.

### Root cause
- `immersiveHideTaskbarsLocked()` only called `ShowWindow(Shell_SecondaryTrayWnd, SW_HIDE)`. Hiding the taskbar window removed its icons but Windows kept the monitor work area reserved (`GetMonitorInfo DISPLAY10`: monitor `1920,0-4480,1600`, work `1920,0-4480,1516`, i.e. 84 px bottom strip). Maximized windows therefore stopped at y=1516 instead of the 1600 boundary, leaving an empty strip exactly where the taskbar had been.

### Implementation (`windows/src/app/limitless.cpp`)
- **Full monitor work area**: enabling immersive captures the tablet monitor `rcMonitor`/`rcWork`, saves an `immersiveBackup` registry entry (`HKCU\Software\Limitless\immersiveBackup`: monitor rect, original work rect, taskbar-was-visible flag), hides all `Shell_SecondaryTrayWnd` windows intersecting the tablet monitor and calls `SystemParametersInfoW(SPI_SETWORKAREA, 0, &rcMonitor, 0)` so the tablet monitor work area equals its full 2560x1600 boundary. Flags=0 is deliberate: `SPIF_SENDCHANGE` makes Explorer immediately re-assert the taskbar reservation; with flags=0 the full work area persists while the taskbar is hidden.
- **Existing maximized windows**: new `adjustMaximizedWindowsOnMonitor(mon, fromWork, toWork, why)` enumerates visible non-minimized `IsZoomed` top-level windows on the tablet monitor (skipping shell/our process/hung windows) and recomputes their maximized rect by preserving the exact padding relative to the old work area (`wr - fromWork`), applied with `SetWindowPos(... SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER)`. On 2560x1600 Windows 11 maximized windows at `1908,-12-4492,1528` become `1908,-12-4492,1612` (fills the visible 1920,0-4480,1600 monitor to the bottom with the normal 12 px invisible maximize border), with no unmaximize/restore flicker and normal restore geometry preserved. Applied both on ON (`origWork -> full`) and OFF (`full -> origWork`).
- **Restore**: `immersiveRestoreLocked()` shows taskbar windows that were originally visible (`SW_SHOWNOACTIVATE`), restores the saved work rect with `SPI_SETWORKAREA` + `SPIF_SENDCHANGE`, adjusts maximized windows back above the taskbar, clears taskbar tracking + backup, logs restored state. Still called on toggle-off, disconnect, control loss, host exit (`WM_DESTROY`/`disconnectAll`/wWinMain cleanup).
- **Resilience**: `immersiveEnforce(why)` (1 Hz WM_TIMER while active, plus `WM_DISPLAYCHANGE`, `applyDisplayTransition` both match/transition paths, and resume) re-resolves the tablet monitor, updates saved `origWork` margins if resolution/orientation changed (preserving bottom taskbar margin), re-applies full work area + adjusts maximized windows if Windows/Explorer reset it, and hides any re-created/re-shown `Shell_SecondaryTrayWnd` on the tablet monitor. `toggleImmersive`/`immersiveEnforce` are serialized by `g_immersiveMu`; taskbar handle tracking adds new handles and prunes destroyed ones.
- **Crash recovery**: `restoreStaleImmersiveOnStartup()` (called in wWinMain near the audio/camera recovery hooks) reads `immersiveBackup`, re-shows the secondary taskbar if it was visible, restores `rcWork` with `SPIF_SENDCHANGE`, adjusts maximized windows back, clears the backup and logs `immersive: startup recovery restored taskbar/work area ...`.
- **Docs**: updated `ARCHITECTURE.md`, `PIPELINE.md`, `README.md`, `SECURITY.md`, `PROGRESS.md`, `BENCHMARKS.md`. Android unchanged (0.3.5 / versionCode 7).

### Verified
- **Build/package**: host `/W4` build clean (only `/EHsc` C4530 notice); `windows\package.ps1 -SkipAndroid` -> `dist\Limitless.exe` **15,347,712 bytes (14.64 MB)**.
- **ON via tablet Deck IMMERSIVE switch** (`deck exec: immersive`): log `immersive: ON (taskbar hidden=1, work 1920,0-4480,1516 -> 1920,0-4480,1600)`, `deck result: immersive ok=1 immersive mode on (taskbar gone, full-screen work area)`; live query `GetMonitorInfo` work = `1920,0-4480,1600`, `IsWindowVisible(Shell_SecondaryTrayWnd)=False`; tablet Deck showed IMMERSIVE ON + footer `IMMERSIVE MODE ON (TASKBAR GONE, FULL-SCREEN WORK AREA)`.
- **Maximized app extends to boundary**: launched Notepad on VDD, maximized under immersive -> rect `1908,-12-4492,1612` (`IsZoomed=True`); switched host to Display mode -> tablet screenshot showed Notepad filling the entire tablet screen down to the bottom edge (status bar at boundary, no taskbar/empty strip).
- **OFF via tablet Deck switch**: log `immersive: adjusted 1 maximized window(s) (immersive off)`, `immersive: restored 1 taskbar(s), work=1920,0-4480,1516 (toggle)`; work area back to `1516`, taskbar visible again, Notepad rect back to `1908,-12-4492,1528`; host streaming resumed 113-115 fps / 0 drops / E2E ~33-34 ms.
- **Crash recovery**: enabled immersive, force-killed `Limitless.exe` (`work` remained full `1600`, taskbar hidden, backup present `1920,0,4480,1600,1920,0,4480,1516,1`), restarted packaged host -> startup log `immersive: startup recovery restored taskbar/work area 1920,0-4480,1516`; verified work=1516, taskbar visible, backup deleted, host connected and streaming ~113-115 fps / 0 drops.
- **Final state**: `dist\Limitless.exe` running main console Display mode (normal/armed AC + dGPU), immersive OFF, work area 1516/taskbar visible, backup cleared, tablet 0.3.5/versionCode 7 streaming ~114 fps / 0 drops.

### Notes
- Manual experiments confirmed `SPI_SETWORKAREA` with `SPIF_SENDCHANGE` while the taskbar exists causes Explorer to immediately reassert the taskbar work area; `flags=0` is required to expand while hidden, and `SPIF_SENDCHANGE` works for restoring smaller work area when the taskbar is shown again.
- Existing maximized windows do not automatically resize when only the work area changes; explicit padding-preserving `SetWindowPos` solves this without toggling maximize state or stealing focus.

## 2026-12-16 - Session 51 (iPhone-style volume & brightness sliders)

### Request
- Volume and brightness sliders should match iPhone theme completely.

### Implementation
- **Shared slider (`android/.../ui/Theme.kt`)**: rewrote `Art.slider` from crimson-gradient track + protruding white circular knob to an iPhone Control Center-style thick capsule: soft drop shadow, dark translucent glass capsule track with concave inner shading and hairline rim, white filled capsule growing from the left (rounded cap, no separate knob, subtle gloss, press glow), adaptive inline icon at the left end that switches from white to dark ink once the white fill reaches it (dimmed while muted), and a light-card variant for the cream Tablet card. Still returns the anchor x.
- **Deck (`android/.../ui/DashboardView.kt`)**: Master Audio track is now 36 design px tall (`top+128..164`) with inline `VOLUME`/`MUTE` icon and pressed state; the light TABLET card brightness track is 36 design px (`top+122..158`) with inline sun icon, `lightCard=true`, pressed state and hit rects updated; divider moved to `top+176` and metadata rows to `startY=top+204`, `step=29` so TEMPERATURE/CURRENT/REFRESH/STREAM clear the taller capsule.
- **Island (`android/.../ui/IslandView.kt`)**: master/brightness tracks are 36 design px (`top+45..79`) with inline icons; Island slider cards no longer draw a duplicate header icon (label moves to `card.left+22`) and pass pressed state from the active drag; app mixer track is 16 design px (`top+38..54`) with pressed state. Hit rects (`top+44..82` on slider cards, app `top+36..bottom-2`) remain aligned with the track geometry.
- **Version bump**: Android 0.3.6 / versionCode 8 (`build.gradle`, `Proto.kt`), host `kTabletAppVersionCode = 8` and handshake `"0.3.6"` (`limitless.cpp`). No protocol/RPC or host video changes.

### Verified
- **Build/package**: `gradlew.bat assembleDebug` clean; full `windows\package.ps1` -> `dist\Limitless.exe` **15,199,744 bytes (14.50 MB)** and APK **3,399,714 bytes** (versionCode 8 / 0.3.6); host `/W4` build clean.
- **Auto-update**: startup log `tablet app outdated (versionCode 7); installing bundled APK versionCode=8` -> `tablet app installed from bundled APK`; `dumpsys package dev.limitless.app` shows `versionCode=8`, `versionName=0.3.6`; control connected and streaming resumed.
- **Visual (2560x1600 tablet screenshots)**: confirmed iPhone-style dark glass capsule track + white filled capsule + inline icon on Deck Master Audio (0% muted, 63% mid-drag) and light Tablet card brightness (55%, 75%, 100%), Island Master/Brightness (0%, 52%, 70%, 99%, 100%) and expanded App Audio Mixer (100%, 46%); layouts fit without clipping and Deck metadata rows clear the divider.
- **Interaction (tablet touch via `adb -s dd5697a0 shell input swipe/tap`)**: Deck brightness drag 55->75 then tap 100%; Deck master drag -> 38/47/55/63 then swipe back to 0 (`deck exec: set_volume`/`deck result` logged); Island hover-expand master swipe -> 52 then tap -> 2 -> 0, brightness swipe -> 70 then tap 100; expanded mixer app slider drag 100->55/50/46 then tap 100 (`set_app_volume ok=1 app 9068 volume 100`); Island and Deck percentages stayed in sync.
- **Streaming sanity**: after switching back to Display, host stats sentFps 114.2-117.2 / tablet presented 114.7-117.2 fps, **0 drops**, E2E ~36 ms at adaptive target 40 Mbps; steady-state sample on the same desktop later ran ~103-106 fps / **0 drops** / E2E 42-49 ms after the adaptive ladder downshifted to 25 Mbps (it cycled 40->25->40 as designed); 2560x1600@120 NVENC HEVC under normal Auto Lite armed path (AC + dGPU).
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Final state
- Packaged `dist\Limitless.exe` running, tablet 0.3.6/versionCode 8, Display mode streaming ~103-117 fps / 0 drops (adaptive 25/40 Mbps), master volume 0% muted, app volumes 100%, brightness 100%, Island collapsed, immersive OFF, USB2 Auto Lite armed (AC + dGPU normal path).

### Notes
- UI-only Android change; no extra tablet permissions/debloat/system changes, no protocol changes, no silent codec/frame-rate fallbacks.

## 2026-12-16 - Session 52 (Limitless Island smooth show/hide + cached content rendering)

### Request
- The way Limitless Island shows up and goes back is very chunky and not smooth at all; make it look good.

### Root cause
- `IslandView` drove the 220 ms transition with one fixed tween on linear width/height while drawing full-size live content inside a growing clip path with `saveLayerAlpha`; mid-transition frames sliced cards/text at the panel edges (screenrecord frame 364 showed only `LESS`), content stayed hidden until 46% and popped/scaled awkwardly, pill text alpha was not fused with the glass fade, and the close collapsed through an empty capsule.
- Every animation/ticker frame re-recorded all panel elements (dozens of gradients, clip paths, text/icon measurements, layer alpha), costing ~15-27 ms UI work; `gfxinfo` baseline showed ~29-32% janky frames (50th 11-15 ms, 90th 17-21 ms, slow UI 23-45 frames per short run, slow draw commands 42+). Hover/pressed changes and 1 Hz telemetry also triggered full live redraws.

### Implementation (`android/app/src/main/java/dev/limitless/app/ui/IslandView.kt`)
- **Spring morph**: replaced the fixed tween with retargetable near-critically damped springs for `expand` (pill <-> panel) and `mixer` (base <-> base+486 panel), omega derived from host `animMs` (22.5 rad/s at 220 ms, damping ratio 0.88), integrated from Choreographer `frameTimeNanos` in <=4 ms sub-steps so frame pacing is independent of callback jitter and interruptions smoothly reverse velocity. Panel width/height/radius follow the spring; touch tap in the zone now also works from `ARMED`.
- **Cached content**: panel content renders once into an ARGB_8888 bitmap (860x312 or 860x486) keyed by `contentSignature` (mode, master/brightness values+drags, quick active states, mixer apps/overrides). Snapshot is warmed during the 250 ms `ARMED` hover dwell, reused across collapse/hidden when content is unchanged (status/telemetry excluded), and refreshed only on real content changes. Header FPS/latency/battery/result text and hover/pressed highlights are drawn as lightweight live overlays over the cache (highlight + icon/label/circle redraw); `drawPanelContent` is no longer called every frame.
- **Coherent transition geometry**: transition draws the cached bitmap uniformly scaled (`min(cur.width/snapW, cur.height/logicalH)`, capped at 1.0) with smoothstep alpha 0.18-0.78 inside the rounded panel clip, so content shrinks/grows as a whole instead of being chopped at edges; live header status rides the same transform/alpha and stays visible during mixer toggles. Pill identity alpha is fused with the glass fade; corner radius morphs pill->30 px via smoothstep. Mixer toggle keeps base panel 1:1 and reveals cached mixer content through the growing rounded clip.
- **Cheaper frames**: partial `invalidate(l,t,r,b)` around union(old+new) panel bounds instead of full-screen invalidation; cached bitmap drawing at 1:1; removed content `saveLayerAlpha` and per-frame gradient churn; ticker (70 ms) redraws shell + cached bitmap + live header only.
- **Version**: Android 0.3.7 / versionCode 9 (`build.gradle`, `Proto.kt`), host `kTabletAppVersionCode = 9`, handshake `"0.3.7"` (`limitless.cpp`). No protocol/RPC/host video logic changes.

### Verified
- **Build/package**: Gradle `assembleDebug` clean; full `windows\package.ps1` -> APK **3,409,342 bytes** (versionCode 9 / 0.3.7), `dist\Limitless.exe` **15,208,960 bytes (14.50 MB)**; host `/W4` build clean.
- **Auto-update**: startup log `tablet app outdated (versionCode 8); installing bundled APK versionCode=9` -> `tablet app installed from bundled APK`; `dumpsys package dev.limitless.app` `versionCode=9 / versionName=0.3.7`; control connected and streaming resumed.
- **Visual (screenrecord 2560x1600 + contact sheets, final 2560x1600 screenshot)**: open expands from pill through progressively scaled/faded content (no clipped/sliced text), header status tracks the transition; close scales/fades content while glass shrinks and fades into the branded pill; mixer open/close reveals content cleanly; pill text no longer pops ahead of the glass. Final screenshot confirms layout identical to Session 51 visuals.
- **Performance (`dumpsys gfxinfo`, no screenrecord, final UI code)**: before ~29-32% janky frames (50th 11-15 ms, 90th 17-21 ms, slow UI 23-45); after three touch open/close cycles: **1 janky frame / 259-260 frames (0.38-0.39%)**, 90th 9-14 ms / 95th 10-16 ms / 99th 13-17 ms, 0 missed vsync, **Slow UI thread 0-1**, **Slow bitmap uploads 0** (second run values in parentheses). Clean hover open + 7 quick-tile cursor moves: 3 janky / 88 frames (3.4%), slow bitmap uploads 0 (no per-hover recapture). `framestats` confirms Choreographer frames every 8.33 ms during the spring animation (no dropped UI vsyncs); legacy metric counts multi-vsync completion latency.
- **Interactions/regression**: Island hover/touch open-close, hover highlight overlay, quick-tile highlight, mixer toggle + app volume restore to 100%, master volume 0% muted, brightness restored/persisted to 100 (`shared_prefs/limitless.xml tabletBrightness=100`), mode tabs/Deck sync retained; no protocol/stream changes.
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Final state
- Packaged `dist\Limitless.exe` running, tablet 0.3.7 / versionCode 9, Display mode streaming ~100-106 fps / 0 drops (adaptive 25 Mbps, E2E ~41-43 ms, Auto Lite armed AC+dGPU normal path), master volume 0% muted, app volumes 100%, brightness 100% persisted, Island collapsed, immersive OFF.

### Notes
- UI animation/rendering + version bump only; no additional tablet permissions/debloat/system changes, no protocol or encoder behavior changes, no silent fallbacks.

## 2026-12-16 - Session 53 (Experimental PC Themes + Violet Glass Island theme)

### Request
- Add an experimental feature inside the PC app for themes and add a Limitless Island theme whose elements look like `C:\Users\Vishu\Desktop\5eaf082594b0d4eec6543f56c2ac0d2c.jpg` (glass look, 3D elements on their backgrounds, lighting/shine angles giving depth); re-analyze via screenshots and iterate until replicated.

### Reference analysis
- Deep violet/lavender liquid-glassmorphism: chunky rounded-square slabs, tall capsules and circular buttons floating over a satin lavender-gray backdrop; thick transparent glass walls with bright icy-white/cyan outer bevels, cyan/lilac edge refractions and magenta/pink bottom glow; diagonal top-left glare and glossy white specular arcs; dark smoky-violet interiors with bright corner reflections and deep purple drop shadows; circular glass buttons in bright lilac gradients (dark navy icons) plus darker glass variants; delicate purple blossoms/stems and four-point star glints as decorative accents.

### Implementation
- **PC app experimental themes (`windows/src/app/limitless.cpp`)**: `SETTINGS` now has an `EXPERIMENTAL THEMES` panel with `OBSIDIAN BURGUNDY` (theme 0) and `VIOLET GLASS` (theme 1) glossy pill buttons (violet gradient when selected), current-theme caption, title/subtitle/footer updated (`AUTO LITE, THEMES & KEYBINDS`). Selection persists in `HKCU\Software\Limitless\islandTheme`, loads at startup, logs `theme: island -> ...`, and calls new `sendIslandConfig()` immediately (also sent on every control connect) which packs the theme id into `IslandConfig` byte 12 (`u8 theme; u8 reserved[3]`, same 16-byte message). Default 0/UI unchanged when untouched.
- **Protocol/Android plumbing**: `protocol/protocol.md` updated for byte 12; `ControlChannel` parses byte 12 when payload >= 13 bytes; `ControlListener.onIslandConfig`/`MainActivity` pass theme to `IslandView.configure(... theme)` which updates live, invalidates caches and redraws (or prewarms while hidden). Version bumped to **0.3.8 / versionCode 10** (`build.gradle`, `Proto.kt`), host `kTabletAppVersionCode=10`, handshake `"0.3.8"`.
- **Violet Glass renderer (`android/.../ui/VioletGlass.kt`, `VioletRender.kt`)**: new `VioletGlassRenderer` (class instances with isolated Paints/Paths) draws chunky dark-violet glass slabs (`panel`: outer cyan/lilac/magenta bloom, deep shadow, 4-stop smoky body, diagonal sheen, top-left radial corner reflection, pink bottom inner glow, dark depth, thick glass wall: dark optical groove + icy-white/cyan/violet/pink outer rim + cyan-lilac-magenta-pink inner refraction rim + inner catchlight + luminous pink bottom edge + curved top-left glint streaks + star glint, optional hot/active); glossy circular glass orbs (`orb`) with clear outer housing ring, white specular arcs, inner dark lens groove, bright lilac (`ORB_BRIGHT`), pink (`ORB_PINK`) or dark glass (`ORB_DARK`) discs and adaptive icon ink; frosted white-lilac active `pill` with neon halo and dark ink; violet capsule `slider` (thick glass wall, dark indigo body, glowing inline icon, frosted white-lilac fill with cyan/violet/pink glow and rim); `divider`, `sparkle`, `botanical` lavender sprigs/blossoms in expanded mixer band, and `liquidPanel` violet shell (smoked body, violet/pink/cyan caustics, sheen, frosted top, botanical + star sparkles, 5-layer glass wall/rims/glints).
- **IslandView theme integration**: `islandTheme` branch styles header brand/mark, tabs, slider cards, mute/app-mute orbs, mixer toggle, six quick tiles (bright lilac orbs with dark icons, pink when active, bold sans labels), mixer cells (circular app icon orbs, bright/pink mute orbs, violet sliders), expanded mixer/empty state, live header status colors, pill identity, final corner radius 36 px and hover/pressed overlays (`hotOutline`/`hotTileOverlay` ring/halo, orb/pill redraws). Default Obsidian path preserved.
- **Visual iterations via screenshots**: pass 1 (initial violet glass panels/orbs/sliders) -> pass 2 (brighter orbs, cooler cyan/white rims, larger quick tiles) -> pass 3 (thicker glass walls, bright top-left curved glints/star glints, botanical mixer motifs) -> pass 4 (larger bright orbs + sans typography + stronger glints) -> pass 5 (thicker glass-wall band, darker/more translucent interiors, orb housing rings, mixer floral accents) -> pass 6 (lightweight hover ring/halo overlay + final typography/contrast polish). Each pass compared against the reference image + zoomed tablet crops; final screenshots confirm glass slabs, 3D circular buttons, capsules, refracted rims, glints and florals replicated within the Island layout.
- **Off-thread rendering/cache (performance)**: Violet content snapshots (`VioletPanelData`: mode, quick states, master/brightness values+drags, effective mixer apps/overrides) are built on the UI thread and rendered by coalescing background worker `LimitlessIslandRender` into pooled 860x312/860x486 ARGB bitmaps; shell bitmaps rendered by the same worker (`VioletGlass.liquidPanel`), with `VioletGlassRenderer` isolation and thread-local `Art`/`Icons` paints for concurrent UI/worker drawing. Hidden-idle prewarm debounces 120 ms after `invalidate()`/connect/theme change; a tiny hidden hardware warm-up frame (16x16 low-alpha layer at bottom-left, cleared next frame) compiles GPU shaders/uploads snapshot texture before first open; expand waits on pending snapshot rather than blocking UI; warm hover overlays stay live UI drawing; default Obsidian theme keeps its existing synchronous cache path.

### Verified
- **Build/package**: Gradle `assembleDebug` clean; full `windows\package.ps1` -> final APK **3,678,155 bytes** (versionCode 10 / 0.3.8), `dist\Limitless.exe` **15,479,808 bytes (14.76 MB)**; host `/W4` clean; runtime extracted APK SHA-256 matches final `app-debug.apk` (`289959C3...332FD7`); installed `dev.limitless.app` versionCode=10/versionName=0.3.8; auto-update 9 -> 10 verified during the session, final packaged payload installed/connected.
- **Host UI**: `Print-Host` screenshots confirm the new `EXPERIMENTAL THEMES` panel in Settings with active `OBSIDIAN BURGUNDY` and later active violet-gradient `VIOLET GLASS`, updated descriptor + message `ISLAND THEME: VIOLET GLASS (EXPERIMENTAL) - APPLIED LIVE`; log lines `theme: island -> VIOLET GLASS (experimental)` / `-> OBSIDIAN BURGUNDY`; registry `HKCU\Software\Limitless\islandTheme=1` persisted across host/tablet restart.
- **Tablet visuals (2560x1600 screenshots/crops)**: iterated pass 1-6 screenshots against reference; final screenshots show violet glass shell with thick icy/cyan/pink bevel, bright lilac circular orb buttons with housing rings, frosted active tab pill, glowing violet capsule sliders, glossy pink mute orb, violet glass mixer cells with floral sprigs and sparkles; live switch back to Obsidian restored original Island exactly, live switch to Violet re-rendered correctly; hover CAM tile overlay verified.
- **Performance (`dumpsys gfxinfo`, final UI code)**: three touch open/close cycles **2 janky / 263 frames (0.76%)**, 90th 16 ms / 95th 18 ms / 99th 18 ms, missed vsync 0, slow UI 1; cold process hover open after force-stop **2 janky / 53 (3.77%)**, 90th 18 ms, 99th 28 ms, 0 missed vsync; `framestats` animation vsyncs every 8.33 ms with UI work 2-6 ms and 0 modern janky flags on animation frames; hover + 7 tile moves on-demand 6/84 frames with 90th 14 ms (UI draw 3-8 ms; irregular on-demand intervals counted by legacy metric); slider/master/brightness/mixer drags 9 janky / 266 frames (3.38%), 50th 7 ms, 90th 18 ms, 99th 57 ms, missed vsync 2, slow UI 4; worker logs snapshot render ~94 ms cold / ~39 ms warm, shell ~31.5 ms, UI animation `onDraw` 1-5 ms (temporary timing logs removed).
- **Interactions/state**: master slider drag, brightness drag/tap, mixer toggle, app volume drag, hover overlays, live Obsidian<->Violet switching and header live status verified; restored master volume 0% muted, app volume 100%, tabletBrightness=100 persisted; immersive OFF; Auto Lite armed.
- **Streaming sanity**: packaged host running Display mode, host stats ~100-106 fps sent/presented, **0 drops**, E2E ~40-42 ms, adaptive target 25 Mbps (Auto Lite armed AC+dGPU normal path).
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Final state
- Packaged `dist\Limitless.exe` running main console, tablet 0.3.8/versionCode 10, experimental theme `VIOLET GLASS` selected/persisted (`islandTheme=1`) and live on tablet, Display mode streaming ~100-106 fps / 0 drops, master volume 0% muted, app volumes 100%, brightness 100%, Island collapsed, immersive OFF.

### Notes
- Experimental feature is UI/protocol-byte only (no new control message type, no driver/security/encoder changes, no additional tablet permissions/system changes); default theme remains Obsidian/Burgundy; no silent fallbacks.

## 2026-12-16 - Session 54 (Seamless smooth cross-display window open/move animations + DPI-aware placement)

### Request
- Opening/moving a tab/window onto the other display felt abrupt, jittery, clunky and sometimes glitched, with no seamless animation.

### Root causes
- **Snap-only movement**: `moveWindowToTarget` called synchronous `SetWindowPos`/`SetWindowPlacement` directly from placement/pending retries; windows teleported instantly, maximized restores briefly passed through a smaller normal rect, and pending reinforcement could re-snap a window mid-placement.
- **Slow click-to-route path**: placement polling slept 20/60 ms with no click wake event, so taskbar clicks waited up to a full poll tick before routing. The read-only UIA taskbar query read `CurrentBoundingRectangle`/`CurrentAutomationId`/`CurrentName` per descendant (up to 25 x 3 cross-process calls = ~100-132 ms/click, cold first query 106 ms), so shell activation could finish long before classification (foreground active-app minimize/restore took ~50-130 ms to recover and minimized windows could visibly blink).
- **Cross-DPI monitors**: Laptop (1920x1080, 120 DPI / 125%) and Tablet VDD (2560x1600, 168 DPI / 175%) have different per-monitor DPI. Crossing monitors fired `WM_DPICHANGED`: apps rescaled their UI to the OS-suggested rect (e.g. 700x480 -> 980x672 at 168 DPI) while the old host forced its pre-DPI pixel size, causing mid-flight resize fights, double rescale and final geometry mismatch. A wall-clock tween also jumped ahead after any app/DPI stall.

### Implementation (host-only: `windows/src/app/limitless.cpp`; no Android/protocol/security changes)
- **Dedicated high-resolution window animator (`windowAnimThread`)**: smooth `easeInOutCubic` slides submitted through `submitWindowMoveAnimation`/`requestAnimatedWindowMove` (250 ms cross-monitor, 190 ms same-monitor, 300 ms teleport). A high-resolution waitable timer wakes each frame at the highest display refresh of source/target monitors (`EnumDisplaySettingsW`: 144 Hz Laptop / 120 Hz Tablet VDD -> ~6.9 ms period); an auto-reset wake event starts new jobs immediately. Frame position is tweened per applied frame with clamped time progress (`min(dt, 1.25 * period)`), so an app stall (e.g. `WM_DPICHANGED` UI rescale) pauses the slide smoothly instead of jumping ahead to catch up. Intermediate frames use synchronous `SetWindowPos` (`SWP_NOZORDER|SWP_NOACTIVATE|SWP_NOOWNERZORDER|SWP_NOSENDCHANGING`) for back-pressure without async queue snap; a newer user click interrupts/finishes after 50 ms. Each move logs `window anim: start ...` / `done ... frames=N Xms`.
- **DPI-aware target plan + seamless DPI handoff**: `windowDpi()` (`GetDpiForWindow`) and `monitorDpi()` (`GetDpiForMonitor`) scale cross-DPI target physical size by `dstDpi/srcDpi` so logical/apparent window size is preserved (normal `500,250-1200,730` 700x480@120 DPI -> `2710,422-3690,1094` 980x672@168 DPI centered on Tablet work area; reverse scales back to 700x480). Before the window's DPI switches, the tween keeps the source physical size (matching the OS-suggested rect apps apply on `WM_DPICHANGED`); after the switch is detected via `GetDpiForWindow`, size morphs smoothly from scaled-source size to the target rect over remaining progress (required for maximized aspect convergence). Maximized targets derive extents from the destination `rcWork` plus source invisible-frame overshoot scaled to target DPI (`1908,-12-4492,1528` on Tablet, `-9,-9-1929,1029` on Laptop); finish enters `ShowWindow(SW_MAXIMIZE)` directly and updates `rcNormalPosition` without passing through a centered normal rect flash. `SetWindowPlacement`/`SetWindowPos` only (documented Win32 APIs, no hooks/injection).
- **Placement/teleport/Deck integration**: `routeNewAppWindow`, `moveExistingForeground` and `processPendingPlacements` all use the animator; pending reinforcement defers while a window is animating and checks final placement afterward without re-snapping. `teleportFocusedWindow` and the Deck `move_window` RPC submit the same animated plans (DPI-scaled, proportional center preserved; `move_window` fits the capture rect and skips when already centered, legacy zoomed path retained). Existing overlay/Start/tray/dismissal guards and own-display minimize rules are unchanged.
- **Responsive click steering**: `recordLaunchClick` signals `g_clickWake` immediately on a new click; the placement thread waits on that auto-reset event with adaptive 4 ms near-click / 20 ms hot / 30 ms idle cadence instead of sleeping 20/60 ms. UIA taskbar queries now use `IUIAutomationCacheRequest` (`TreeScope_Element` bounding rect + automation id, `FindAllBuildCache`), prune to `UIA_ButtonControlTypeId` via `CreatePropertyCondition` (fallback to TrueCondition if empty/failed), and read `CurrentName` only for the matched app button; both taskbar providers are warmed off the critical path at startup (first query ~70-92 ms no longer delays the first click; per-click classification ~34-64 ms vs ~100-132 ms before).

### Verified
- **Build/package**: host RelWithDebInfo and packaged Release builds clean; `powershell -File windows\package.ps1 -SkipAndroid` clean Release embed -> **`dist\Limitless.exe` 15,511,552 bytes (14.79 MB)**; APK unchanged **3,678,155 bytes** (versionCode 10 / 0.3.8); installed tablet `dumpsys package dev.limitless.app` versionCode=10 / versionName=0.3.8; runtime prepared 12 embedded files; packaged host started/connected/streamed normally.
- **Raw Win32 per-monitor-v2 test window (per-frame `WM_WINDOWPOSCHANGED` log; Laptop 120 DPI 1920x1080 work 0,0-1920,1020; Tablet 168 DPI 1920,0-4480,1600 work 1920,0-4480,1516)**:
  - Normal Laptop -> Tablet via inactive Tablet taskbar button: `500,250-1200,730 -> 2710,422-3690,1094`, 36 host frames 262 ms (packaged: 36 frames 280 ms), app final `2710,422,980,672`@168 DPI; 33 position frames spanning 232-251 ms, gap avg 7.25-7.84 ms (min 5.63/max 26.26 at DPI switch), monotonic x/y, one `dpichg 168,168` event with suggested 980x672. Reverse -> `610,270-1310,750`, 36 frames 258-260 ms, app final `610,270,700,480`@120 DPI, gap avg 7.18-7.4 ms, max 8.64-12.95 ms, monotonic.
  - New window launched with Start open on Tablet: `300,200-1000,680 -> 2710,422-3690,1094`, 36 frames 273 ms, final 980x672@168 DPI, monotonic avg 7.75 ms; Start open + synthetic Escape dismissal produced no placement/animation logs and window rect stayed unchanged.
  - Maximized Laptop -> Tablet: `-9,-9-1929,1029 -> 1907,-13-4493,1529 [max]`, 36 frames 274 ms, done actual max `1908,-12-4492,1528`; reverse -> `-9,-9-1929,1029`, 36 frames 277 ms; app log shows smooth size morph after DPI switch and direct final `1907,-13,2586,1542 -> 1908,-12,2584,1540` with no intermediate normal-rect flash. Active-window-on-other-display case (shell minimize/restore): minimized->restored 19.6-24.1 ms (poll+restore, vs >100 ms before), animation still 35-36 frames 255-274 ms.
  - Minimized window restored via other-display taskbar button: `500,250-1200,730 -> 2710,422-3690,1094`, 36 frames 267 ms, final `2710,422,980,672`.
  - Window Teleport hotkey normal round-trip: `500,250-1200,730` -> Tablet `2563,392-3543,1064` (42 frames 316 ms) -> back exact `500,250-1200,730` (43 frames 306 ms); maximized hotkey round-trip also restored exact `-9,-9-1929,1029` (42-43 frames 314-321 ms). Deck `move_window` compiles/uses the same plan path (no wire change).
  - UIA timing: pre-fix click classify ~100-132 ms (cold first 106 ms); post cache/button-prune/warm-up first startup warm queries 70-92 ms off-path, warm clicks 34-64 ms (root 2-9 ms + find 28-54 ms), consistently classified before typical click release.
- **Streaming sanity (packaged host during/after animations)**: Display mode 2560x1600@120 NVENC HEVC, sentFps 116.6-117.4 / devFps 116.8-117.2, **0 drops**, E2E 26.5-32.0 ms, adaptive target 40 Mbps (25/40 ladder cycles); dev host 117-119 fps 0 drops; no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` running, tablet 0.3.8/versionCode 10, `islandTheme=1` (Violet Glass) persisted, Display mode streaming ~105-117 fps / 0 drops (116.6-117.4 fps / E2E 26.5-32.0 ms at 40 Mbps during/after animations; adaptive steady state ~102-106 fps / target 25 Mbps / E2E ~34.5-47.2 ms), master volume 0% muted, app volumes 100%, tabletBrightness=100 persisted, immersive OFF, test windows closed, cursor neutral.
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

### Notes
- Host-only animation/placement fix: no new hooks, input injection, privileges, registry values, wire protocol, APK, driver or system changes; all sockets remain 127.0.0.1 behind ADB; no silent codec/frame-rate fallbacks. Elevated windows still cannot be moved (Windows UIPI) and fall back as before.

## 2026-12-16 - Session 55 (Touchscreen-laptop multi-touch gesture engine on the Tablet display)

### Request
- Make the tablet display's touchscreen experience feel like a good touchscreen laptop; research how touchscreen laptop gestures work online, produce a detailed plan, then implement it.

### Research / target gesture map (Windows 11 touchscreen defaults, Microsoft Support touch/touchpad docs)
- 1 finger: tap = left click; double-tap = double click; drag = left-button drag; press-and-hold (~500 ms) = right click context menu.
- 2 fingers: slide = pan/scroll; pinch/spread = zoom; two-finger tap = right click (touchpad convention).
- 3 fingers: swipe up = Task View; swipe down = Show Desktop; swipe left/right = switch recent apps; tap = Search.
- 4 fingers: swipe left/right = switch virtual desktops; tap = Notification Center.
- Edge swipes: 1 finger from right edge = notifications/calendar; left edge = widgets; bottom edge inward/up = Start/taskbar.

### Implementation
- **Atomic multi-touch transport (`T_TOUCH_FRAME` type 120, Android 0.3.9 / versionCode 11)**: `MainActivity.onTouchEvent` now tracks every forwarded pointer in a `LinkedHashMap` (pointerId -> stream-space x/y mapped through the aspect-fit viewport), updates all contacts together and sends one atomic `TouchFrame` per MotionEvent (`u8 event 0=move/1=down/2=up/3=cancel; u8 changedPointerId; u8 count; u8 reserved; count * 12 bytes { pointerId, reserved, pressure, x, y, reserved }`); handles per-pointer down/up, cancel on mode change/control loss, and still filters pointers whose down starts outside the viewport. Legacy single-pointer type 4 `Touch` remains accepted by the host. `Proto.T_TOUCH_FRAME=120`, `ControlChannel.sendTouchFrame`, Android `versionName 0.3.9 / versionCode 11`, host `kTabletAppVersionCode=11` and handshake `"0.3.9"`.
- **Dedicated host gesture engine (`Touch` thread)**: lock-protected frame queue + auto-reset `g_touchWakeEvent`; thread priority ABOVE_NORMAL; timed long-press (500 ms) and 8 ms kinetic inertia ticks; frame timestamps drive velocity math. `touchProcessFrameLocked` maps every contact to screen pixels, **fails closed** if the point is not confirmed on the Tablet/VDD monitor, and locks `g_dlMu -> g_touchMu` like the display-lock paths.
- **Single finger**: `SinglePending` defers the left click until release (tap/double-tap click via `SendInput`), commits a left-button drag after 4-DIP slop (`SetCursorPos` follows finger), and fires right-click at 500 ms if stationary (`touch gesture: long-press -> right click`); extra fingers are ignored during an active drag/long-press. Primary touch-down still calls `recordLaunchClick` for per-display launch routing and guards synthetic clicks with `g_clickInjectGuardNs`.
- **Two fingers**: centroid/distance state (`TwoPending` -> `TwoPan` at 6-DIP movement or `TwoPinch` at 8% distance change); pan emits fractional vertical/horizontal wheel (`MOUSEEVENTF_WHEEL`/`MOUSEEVENTF_HWHEEL`, 1.2 units per screen px / DPI scale, cursor anchored to gesture centroid) with smoothed velocity and 260 ms exponential kinetic inertia (max 10 units/ms, stops below 0.03); pinch emits `Ctrl + wheel` zoom (1200 units per log distance ratio); two-finger tap (<=420 ms, small movement/ratio) sends right click at centroid; final-up-sample transitions are handled as gestures, not taps.
- **Three/four fingers**: centroid swipe recognition with 32-DIP threshold and dominant-axis check: 3-finger up `Win+Tab` Task View; down display-scoped Show Desktop (queues an explicit `WinDPress` with Tablet/VDD device + cursor anchor, suppresses `winDKeyThread` duplicate via `g_winDSkipKeyPollUntilNs`, then sends `Win+D`); left/right `Alt+Tab` / `Alt+Shift+Tab`; 3-finger tap `Win+S` Search; 4-finger left/right `Win+Ctrl+Right/Left` virtual desktops; 4-finger tap `Win+N` notifications. Taps use per-gesture max movement/time checks.
- **Edge swipes**: 12-DIP DPI-scaled edge zone and 22-DIP inward threshold: right edge `Win+N`, left edge `Win+W`, bottom edge up `Win` Start/taskbar; inward waiting keeps taps near edges working as normal clicks; short taps/edge-zone taps still click.
- **Guards/interaction**: multi-finger or edge-swipe recognition cancels stale placement/click intent via `g_escapeNs`; `g_touchDown` remains true while contacts/button held so the cursor overlay hides during touch; `releaseInjectedTouch()` now clears queued frames/contacts/inertia/buttons and is called on mode change, Island expansion, display lock changes, stream stop/disconnect, display changes and exit. Display Lock locked away from the tablet keeps the cursor-safe synthetic pointer path (`CreateSyntheticPointerDevice(PT_TOUCH)` + `InjectSyntheticPointerInput`, real VDD coordinates, cursor/clip untouched, log `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)`); unlocked and Tablet-locked use the gesture engine. Only documented Win32 APIs (`SendInput` mouse/wheel/keyboard, `SetCursorPos`, existing synthetic pointer APIs) - no hooks/game injection.

### Verified
- **Build/package**: Gradle `assembleDebug` clean; packaged `windows\package.ps1 -SkipAndroid` clean Release -> **`dist\Limitless.exe` 15,409,152 bytes (14.70 MB)**; APK **3,535,935 bytes** (versionCode 11 / 0.3.9), runtime extracted APK SHA-256 matches built APK (`EE367B4E...85136A1C`); installed tablet `dumpsys package` versionCode=11 / versionName=0.3.9; no temporary test receiver in final APK/manifest; packaged host started/connected/streamed.
- **Test method**: multi-touch end-to-end verified using a temporary Android broadcast self-test receiver/hook that generated real multi-pointer `MotionEvent`s through the real `MainActivity.onTouchEvent` -> `ControlChannel.sendTouchFrame` -> host `Touch` thread; the temporary file/hook/receiver was removed before the final APK build, and final packaged-host single-touch was sanity-checked with `adb -s dd5697a0 shell input tap 850 1560` (opened Windows Start/Search `'Search' 'Windows.UI.Core.CoreWindow'`; Esc returned foreground to OpenCode).
- **Single touch (raw Win32 probe window on Tablet, via `adb shell input`)**:
  - Tap at local (1280,800) -> screen cursor `3200,800`, `ldown cursor=3200,800`, `lup cursor=3200,800` (recorded click routing + left click).
  - Drag local (1100,650)->(1400,900) 300 ms -> cursor moves `3020,650 -> ... -> 3320,900`, `ldown` at `3032,660` after 4-DIP slop, monotonic, `lup` at `3320,900`.
  - Double tap -> two separate ldown/lup pairs at `3170,800`.
  - Stationary 700 ms hold -> host log `touch gesture: long-press -> right click`, probe log `rdown cursor=3120,750`, `rup cursor=3120,750` after ~488 ms.
- **Two-finger gestures**:
  - Pan up (2 fingers local x1100/1400, y700->540 over 15 move frames): host log `touch gesture: two-finger pan/scroll`; probe received wheel events `delta=-6/-7...` every ~8 ms anchored at cursor `3170,700`, then decaying inertia tail `delta=-10,-8,...,-1` for ~840 ms.
  - Horizontal pan right: host log pan; probe received `hwheel delta=-6/-7...` anchored at `2970,750` (natural finger-follows-content direction).
  - Pinch spread (local x1100/1400 -> 929/1600): host log `touch gesture: two-finger pinch zoom`; probe received 15 `wheel` events with `ctrl=1`, positive deltas `191,86,80,75,70,66,...` anchored at `3170,750`; no inertia.
  - Two-finger tap (local 1250/1450,750, ~80 ms): host log `touch gesture: two-finger tap -> right click`; probe `rdown/rup cursor=3270,750`.
  - WinForms multiline TextBox scroll probe (980x672 on Tablet): pan scrolled first visible line 0 -> 3, confirming fractional wheel deltas are accepted by a classic Win32 edit control.
- **Three/four fingers and edges**:
  - 3-finger swipe up: host log `three-finger swipe up -> task view`; foreground became `852922 'Task View' 'XamlExplorerHostIslandWindow'`; Esc returned to `TouchProbeA`.
  - 3-finger swipe down: host log `three-finger swipe down -> show desktop`; host log `win+d: cursor display Tablet (\.\DISPLAY10) -> minimized 1 window(s) on that display only; nonActiveRestored=4 ...`; probe `IsIconic=True`; subsequent toggle logged `restored 2 window(s)` and `IsIconic=False`.
  - 3-finger tap: host log `three-finger tap -> search`; foreground `66202 'Search' 'Windows.UI.Core.CoreWindow'`.
  - 3-finger horizontal: host logs `three-finger swipe left -> next app` and `three-finger swipe right -> previous app`.
  - 4-finger swipe left/right: host logs `four-finger swipe left -> next desktop` / `four-finger swipe right -> previous desktop`; `HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VirtualDesktops\CurrentVirtualDesktop` changed `C8-BD-5A-8B-...-F0` -> `B7-88-F6-19-...-E4` and back.
  - 4-finger tap: host log `four-finger tap -> notifications`.
  - Edge swipes: right edge -> `touch gesture: edge swipe right -> notifications`; left edge -> `... edge swipe left -> widgets`; bottom edge up -> `... edge swipe bottom -> start`; tapping the bottom taskbar Start area (`input tap 850 1560`) still opened Start/Search (edge tap remains a click).
- **Display Lock**: Ctrl+[ locked to Laptop (virtualized probe clip `0,0-1536,864`, cursor `768,432`); tablet tap via self-test logged `touch: display lock excludes tablet; routing touch to tablet/VDD display via synthetic pointer input (cursor lock untouched)`; cursor/clip stayed `768,432` / `0,0-1536,864`; Ctrl+[ unlocked and restored full clip `0,0-3584,1280` (virtualized 125% coords; physical 0,0-4480,1600).
- **Streaming sanity (final packaged host + clean APK)**: Display mode 2560x1600@120 NVENC HEVC, sentFps 98.8-101.4 / devFps 98.8-103.0, **0 drops**, E2E ~41.8-47.4 ms at adaptive target 25 Mbps (early startup 40 Mbps ~96-97 fps / 0 drops); no fallback. The host was also live during concurrent user use (theme changed to Obsidian, resolution/resume/audio/deck interactions), final state recorded below.
- **Final state**: packaged `dist\Limitless.exe` running (PID 5368), tablet 0.3.9/versionCode 11 clean APK, Display mode streaming ~99-101 fps / 0 drops / target 25 Mbps, `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=1`, audio route off / `audioMuteBackup` empty, immersive OFF, test windows closed, cursor parked at `3200,900`, clip `0,0-3840,1200`.
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

## 2026-12-16 - Session 56 (Contextual window teleport chords, Island window/desktop swap, remove teleport keybind & Deck controls)

### Request
- Cursor on Tablet display: `Ctrl+Shift+backtick` + left click teleports the current window to Laptop. Cursor on Laptop: `Ctrl+Shift+backtick` + right click teleports the current window to Tablet.
- Teleport feature accessible only via Island and no keybind; clicking Island TELEPORT interchanges the current Laptop window with the current Tablet window (if one side is the home desktop, the home desktop is interchanged too; if both are on the home desktop, teleport does nothing).

### Implementation
- **Host keybind/telemetry cleanup (`windows/src/app/limitless.cpp`)**: removed `kTeleportHotkeyId` (0x4C47), `KB_WINDOW_TELEPORT`, its `kKeybindDefs` row, the `WM_HOTKEY` worker path, telemetry `"teleportKey"`, the footer hotkey notice and the Settings keybind row. `KB_COUNT=4` (`KB_DISPLAY_LOCK`, `KB_LOCK_LAPTOP=1`, `KB_LOCK_TABLET=2`, `KB_LOCK_CURSOR=3`); labels/specs/draft/defaults/loops updated. Legacy `HKCU\Software\Limitless\teleportHotkey` is unread/ignored and left untouched. Host footer now shows `WINDOW SWAP: ISLAND TELEPORT / CTRL+SHIFT+backtick + CLICK`.
- **Reusable teleport plan + per-display current state**: `PreparedTeleport` and `buildPreparedTeleport(hwnd, destKind, ...)` compute a DPI-aware target plan for explicit source/destination display kinds (1=Laptop, 2=Tablet); `teleportSingleWindowTo()` submits through the existing 300 ms `windowAnimThread`, preserves maximized/normal geometry/proportions/foreground and updates both sides' current tracking. Per-display current window state (`g_displayCurrentHwnd[3]` / `g_displayCurrentInit[3]`; `nullptr` = home desktop) is updated by placement-thread click classification (`noteDisplayCurrentFromClick`: desktop click clears the side, app window click records it, shell clicks wait for foreground), foreground changes in the cursor thread (`noteForegroundWindowForDisplay`), and teleport/swap. `currentWindowOnDisplay(kind)` validates the tracked window is still visible/teleportable/on that display and otherwise falls back to the topmost visible teleportable app on that display (explicit desktop state is honored). `teleportWindowAtPoint()` resolves the clicked window with `WindowFromPoint` -> `GetAncestor(GA_ROOT)` + bounded owner walk, excluding `Progman`/`WorkerW`, taskbar/shell/overlay classes and non-teleportable windows.
- **Contextual chords in existing cursor thread**: added `teleportClickChordDown()` (`GetAsyncKeyState` on `VK_CONTROL`, `VK_SHIFT`, `VK_OEM_3`; Alt/Win excluded) and right-button edge polling (`prevRButton`) in the existing 8 ms `cursorSenderThread` (no new hook). `Ctrl+Shift+backtick` + left click on the Tablet/VDD display calls `teleportWindowUnderCursor(pt, 1, ...)` -> Laptop; `Ctrl+Shift+backtick` + right click on the Laptop/primary display calls `teleportWindowUnderCursor(pt, 2, ...)` -> Tablet. Chords set `g_clickInjectGuardNs` (350 ms) and `g_escapeNs`, suppress native tablet touch forwarding for chord-handled left clicks, update display status (`Window Teleport: ...`), and log `window teleport chord: ok/failed ...`. Cursor thread foreground changes also call `noteForegroundWindowForDisplay`.
- **Island `window_teleport {}` swap**: `executeDeck` calls `swapDisplayWindows()`: reads the current Laptop and Tablet windows, builds both plans, submits both 300 ms animations before updating both slots/log (`window swap: laptop '...' -> Tablet [...]; tablet '...' -> Laptop [...]`). One desktop + one window moves the window to the other side and leaves the origin desktop (`swapped 'Win' <-> Desktop`); both sides desktop logs `window swap: no-op (both displays on desktop)` and returns `ok=1` (`both displays are on the home desktop; nothing to swap`).
- **Android 0.4.0 / versionCode 12 (`DashboardView.kt`, `IslandView.kt`, `State.kt`, `PcTelemetry.kt`, `Proto.kt`, `build.gradle`)**: removed Deck rail `MOVE` (`window_teleport`) tile, Deck hero white `WINDOW TELEPORT` pill + hotkey text (`AppState.teleportKey` and telemetry parsing removed), changed hero subtitle to `FOCUSED FOREGROUND APP - SWAP VIA ISLAND`, relaid out the 4 rail tools at y=232/276/320/364; Island quick tile remains `TELEPORT` with sublabel `SWAP` and tooltip `Swap laptop/tablet windows` (`window_teleport {}`). Host `kTabletAppVersionCode=12`, handshake `"0.4.0"`.

### Verified
- **Build/package**: `android\gradlew.bat assembleDebug` clean; full `windows\package.ps1` clean (APK + release tools + Release embed + Desktop shortcut) -> **`dist\Limitless.exe` 15,382,016 bytes (14.67 MB)**, SHA-256 `B621237841FE9065A5ADBABDBE5A32EB6BE8623705AA0F94F719DB82080B2D80`; APK **3,490,382 bytes** (versionCode 12 / 0.4.0), SHA-256 `1EAFC3148DCEDB0DCA2F74FCE0DE237CDA448CB80FC7F1E5892B203C0BB4FA5B`. Packaged host `prepareRuntimePayload` extracted 12 embedded files; runtime `%LOCALAPPDATA%\Limitless\runtime\limitless.apk`, installed tablet `base.apk` and built APK all share SHA-256 `1EAFC314...BB4FA5B`; `dumpsys package` shows versionCode=12 / versionName=0.4.0; startup log registers only 4 keybinds (no Window Teleport) and connects/streams.
- **Chord teleport (raw Win32 probe windows)**:
  - Dev/RelWithDebInfo host: WinTab on Tablet at (3200,758), `Ctrl+Shift+backtick` + left click -> `window anim: start 'WinTab' 2710,422-3690,1094 -> 610,270-1310,750 300ms (Ctrl+Shift+backtick left click)`, `'WinTab' Tablet -> Laptop ... normal=610,270,1310,750`, done 43 frames 309 ms; WinLap unchanged. WinLap on Laptop at (450,420), `Ctrl+Shift+backtick` + right click -> `300,180-1000,660 -> 2297,288-3277,960`, `'WinLap' Laptop -> Tablet ... normal=2297,288,3277,960`, done 43 frames 312 ms; WinTab unchanged.
  - Final packaged `dist\Limitless.exe` (PID 21072), WinPkg `500,250-1200,730`: chord-right -> `2563,392-3543,1064` (43 frames 323 ms), chord-left -> back exact `500,250-1200,730` (43 frames 315 ms), both `window teleport chord: ok ...`.
- **Island TELEPORT swap (RelWithDebInfo host, raw windows)**:
  - Both windows swapped in one RPC: WinTab `610,270-1310,750 -> 2710,422-3690,1094` (42 frames 320 ms) and WinLap `2297,288-3277,960 -> 300,180-1000,660` (42 frames 321 ms); log `window swap: laptop 'WinTab' -> Tablet [2710,422,3690,1094]; tablet 'WinLap' -> Laptop [300,180,1000,660]`.
  - Window <-> Desktop: WinLap current on Laptop, Tablet on desktop -> WinLap `300,180-1000,660 -> 2297,288-3277,960` (43 frames 309 ms), `window swap: laptop 'WinLap' -> Tablet [2297,288,3277,960]; tablet 'Desktop' -> Laptop`, result `swapped 'WinLap' <-> Desktop`. Maximized OpenCode <-> Desktop round-trip: `-9,-9-1929,1029 -> 1907,-13-4493,1529 [max]` (42 frames 320 ms) and back exact `-9,-9-1929,1029` (42 frames 321 ms).
  - Both desktop: Island TELEPORT -> `window swap: no-op (both displays on desktop)` and `deck result: window_teleport ok=1 both displays are on the home desktop; nothing to swap`, no animations.
- **Old hotkey / UI**: Settings screenshot shows exactly 4 keybind rows (Display Lock Toggle `Ctrl+Alt+L`, Lock Laptop `Ctrl+[`, Lock Tablet `Ctrl+]`, Lock Display Under Cursor `[ + ]`), no Window Teleport row; host footer shows the new window-swap hint. Pressing old `Ctrl+Alt+T` on both dev and final packaged host produced zero teleport/swap/anim/hotkey log lines. Tablet screenshots: expanded Island shows `TELEPORT / SWAP` (tooltip `Swap laptop/tablet windows`); Deck shows 4 rail tools (SHOT/BOTH/LOCK/FULL), no hero teleport pill, subtitle `FOCUSED FOREGROUND APP - SWAP VIA ISLAND`, mixer intact; switching Deck -> Display resumed streaming with 0 drops.
- **Streaming sanity (final packaged host + clean APK)**: Display mode 2560x1600@120 NVENC HEVC, sentFps ~97.8-107.0 / devFps ~98.4-105.7, **0 drops**, E2E ~41.7-49.0 ms, adaptive target 25 Mbps (startup 40 Mbps), no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` running (PID 21072), tablet 0.4.0/versionCode 12 (device/runtime/built APK SHA-256 match `1EAFC314...BB4FA5B`), Display mode streaming ~98-107 fps / 0 drops / E2E ~42-49 ms / target 25 Mbps; registry `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Notes
- No new hooks (chords poll `GetAsyncKeyState` in the existing cursor thread), no game injection, no shell/ADB changes, no security/driver/permission/Android-system modifications; all metrics measured (no fabricated values); sockets remain loopback via adb forward.
- Documented chord side effect: the physical right-click on the Laptop reaches the window under the cursor natively while teleporting (no new mouse hook is allowed); the Tablet chord left click is consumed instead of forwarding native touch. Elevated windows remain subject to Windows UIPI.
- Concurrent-worktree note: a separate `Limitless-theme` worktree briefly drove the shared tablet/log files during verification and was removed; final packaged-host/APK checks above were re-run/confirmed after it was gone.
- **Docs**: updated `README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`.

## 2026-12-16 - Session 57 (Revert Win+D and all custom window management to vanilla Windows)

### Request
- Revert all features for Windows `Win+D` and all custom window-management settings/operations because they were bugging too much and the idea is no longer wanted; make these operations vanilla Windows behavior.

### Implementation
- **Removed custom Win+D handling (`windows/src/app/limitless.cpp`)**: deleted the entire display-scoped Show Desktop engine (`WinDCacheEntry`/`WinDPress`/`WinDSavedWindow`/`WinDDisplayState`, snapshot cache, key watcher, `WinDKeyThread`, `WinDThread`, hidden-window restore and per-display foreground preservation). Plain `Win+D` is no longer detected or interfered with by the host; Explorer handles Show Desktop globally and natively across both displays.
- **Removed per-display window placement/routing**: deleted the placement polling thread (`windowPlacementThread`), `recordLaunchClick`/`g_lastClick` click context, `ClickKind`/`ClickContext`, read-only `IUIAutomation` taskbar query/classification (`queryTaskbarButton`/`classifyClick`), overlay/dismissal guards, new-window `routeNewAppWindow`, existing-window taskbar move/restore logic, `PendingPlacement`/reinforcement, `setDeckLaunchIntent`/Deck launch intent, and synthetic-click guards (`g_clickInjectGuardNs`, `g_escapeNs`, `g_clickWake`, `touchCancelClickIntent`). New windows, taskbar clicks, Start/desktop launches and `launch_app`/`open_url`/`open_folder`/`task_manager` RPCs now use plain normal Windows behavior/`ShellExecute` with OS-chosen placement.
- **Removed custom window animations and teleport/swap**: deleted `windowAnimThread`, `WindowTargetPlan`/`WindowAnimJob`/`MoveResult`/`evaluateWindowTarget`/`submitWindowMoveAnimation`/`requestAnimatedWindowMove` and all animation globals/startup threads; deleted `PreparedTeleport`/`buildPreparedTeleport`/`teleportSingleWindowTo`/`teleportWindowUnderCursor`/`teleportWindowAtPoint`/chord helpers, `swapDisplayWindows`, per-display current-window tracking (`g_displayCurrentHwnd`/`g_displayCurrentInit`/`noteDisplayCurrent*`/`currentWindowOnDisplay`), cursor-thread teleport chords/Escape/right-button/foreground tracking, and `window_teleport` + `move_window` Deck RPC branches (now rejected as unknown/not whitelisted ops). Host footer hint is now `ISLAND / CONTROL DECK -> WHITELISTED CONTROL RPC`. Kept `monitorDpi` helper for touch gesture DPI scaling and a local `isShellSystemWindow` helper for Immersive Mode maximized-window adjustments.
- **Touch gesture simplification**: 3-finger swipe down now calls existing `touchSendKeyCombo({VK_LWIN, 'D'})` directly (standard global Windows Show Desktop); removed `touchSendWinDTablet`/`WinDPress` queue/filters/duplicate suppression and placement click-cancel hooks. Other touch gestures, Display Lock, Immersive Mode, audio/camera/media and all non-window features remain.
- **Android 0.4.1 / versionCode 13 (`DashboardView.kt`, `IslandView.kt`, `VioletRender.kt`, `Icons.kt`, `Proto.kt`, `build.gradle`)**: removed Island `TELEPORT` (`window_teleport`) quick action and unused `Icons.TELEPORT` glyph; quick tile geometry changed from 6 to 5 columns in both Obsidian (`IslandView.Geo`) and Violet (`VioletRender.PanelGeo`) renderers with hit range 0..4 (tiles now LOCK/SHOT/CAM/AUDIO/IMMERSIVE); Deck hero subtitle simplified to `FOCUSED FOREGROUND APP`; host `kTabletAppVersionCode=13` and handshake `"0.4.1"`.

### Verified
- **Build/package**: host RelWithDebInfo clean; `android\gradlew.bat assembleDebug` clean; full `windows\package.ps1` clean -> **`dist\Limitless.exe` 15,237,120 bytes (14.53 MB)**, SHA-256 `1F50968C697505D1CC03EDC179CE41420E67742F302A2CC35980A02B2D167B6D`; APK **3,490,042 bytes** (versionCode 13 / 0.4.1), SHA-256 `C9B234384FD8BA6C76C1F4829ADBD1FEDDCB56E6176DE87D50B16FBB683110B4`; packaged host runtime prepared 12 embedded files, auto-updated tablet APK versionCode 12 -> 13 (`tablet app outdated ... installing bundled APK versionCode=13` -> `tablet app installed from bundled APK`), connected/streamed; device `base.apk`, runtime `limitless.apk` and built APK SHA-256 all identical; `dumpsys package` versionCode=13/versionName=0.4.1; startup keybind log still 4 shortcuts.
- **Vanilla placement**: clicked Tablet desktop (4380,300) then launched raw Win32 probe `WinPlace` at 500,250: window stayed exact `500,250-1200,730`, host log slice had zero `placement`, `window anim`, `teleport` or `win+d` lines (no cross-display routing/moving).
- **Vanilla Win+D**: raw probe windows `WinLapD` at `300,180-1000,660` (Laptop) and `WinTabD` at `2300,300-3000,780` (Tablet), plus OpenCode; pressing `Win+D` minimized both probes and OpenCode natively (`IsIconic=True` on all), second `Win+D` restored all natively to exact rects (`300,180-1000,660`, `2300,300-3000,780`, OpenCode `-9,-9-1929,1029`); host log slice for both presses contained zero `win+d`, `show desktop`, `placement`, `window anim` or `teleport` lines (custom per-display engine gone).
- **Old teleport chord removed**: `Ctrl+Shift+backtick` + right click on `WinLapD` delivered only native `rdown`/`rup` at 650,420, window stayed `300,180-1000,660`, host log had zero teleport/animation/swap lines.
- **UI/state**: Island screenshot shows exactly 5 evenly spaced quick tiles (LOCK/SHOT/CAM/AUDIO/IMMERSIVE), no TELEPORT; Deck screenshot shows hero subtitle `FOCUSED FOREGROUND APP`, rail 4 tools (SHOT/BOTH/LOCK/FULL), no teleport controls; host screenshot footer `ISLAND / CONTROL DECK -> WHITELISTED CONTROL RPC`; Deck -> Display switch resumed streaming with 0 drops.
- **Streaming sanity (final packaged host + clean APK 13)**: Display 2560x1600@120 NVENC HEVC, sentFps ~109.4-116.4 / devFps ~109.6-115.8, **0 drops**, E2E ~31.6-39.2 ms, adaptive target 25 Mbps, no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` running (PID 16960), tablet 0.4.1/versionCode 13 (device/runtime/built APK SHA-256 `C9B23438...3110B4`), Display mode streaming ~109-116 fps / 0 drops / target 25 Mbps / E2E ~32-39 ms; registry `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`, foreground OpenCode.

### Notes
- Vanilla Windows now owns window placement, taskbar activation, Show Desktop (Win+D), minimize/restore and cross-DPI transitions; Limitless no longer intercepts or moves windows. Display Lock, Immersive Mode, touch/multi-touch gestures, audio route, camera override, media player, themes, Auto Lite/Power Sync and all non-window features stay intact.
- No new hooks, shell execution, permissions, driver or Android system changes; all metrics measured. Docs updated (`README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`).

## 2026-12-16 - Session 58 (Remove the annoying music/media overlay)

### Request
- Remove the annoying music overlay.

### Implementation
- **Android Deck UI (`DashboardView.kt`)**: removed the entire bottom-right `MEDIA` panel (`DeckGeo.mediaPanel`, `drawDeckMedia`, `formatMediaTime`, `mediaSourceName`, `drawRotatedCard`, `drawMediaFace`, `mediaTrack`, `dragSeekMs`, `K_MEDIA_SEEK`, `seekMsFor`, `dragKind == 4` seek path and `onDeck("Media seek", "media_seek", ...)`). Media hit rectangles, album disc animation, now-playing text, progress/seek bar and fanned NEXT/PREV/PLAY-PAUSE cards are gone; the rest of the Deck (hero, rail, mixer, Master Audio/Display/Tablet cards) is unchanged. Removed media parsing from `PcTelemetry.kt` (`MediaInfo`, `PcTelemetry.media`, `mediaObj` parsing) and unused `Icons.PAUSE/PLAY/NEXT/PREV` constants/branches (`Icons.kt`).
- **Windows host (`windows/src/app/limitless.cpp`, `windows/CMakeLists.txt`)**: removed C++/WinRT SMTC media metadata pipeline (`MediaSnapshot`, `ensureMediaManager`, `queryMedia`, `mediaSeekToMs`, WinRT headers, `windowsapp.lib` pragma, CMake cppwinrt include setup, telemetryThread SMTC init/uninit/query/log and `"media"` JSON field) and removed `media` + `media_seek` Deck RPC branches (unknown-op rejected). Audio routing/volume/mixer, camera, screenshots and other RPCs remain untouched.
- **Version**: Android **0.4.2 / versionCode 14** (`build.gradle`, `Proto.kt`), host `kTabletAppVersionCode=14`, handshake `"0.4.2"`.

### Verified
- **Build/package**: RelWithDebInfo host clean; `android\gradlew.bat assembleDebug` clean; full `windows\package.ps1` clean -> **`dist\Limitless.exe` 15,181,312 bytes (14.48 MB)**, SHA-256 `3E46CD7D6E185373D1C051E4602878D59C91099BE9377322DEDE094549D5A9A8`; APK **3,473,566 bytes**, SHA-256 `5EA6D888DD23746914F5E1F1B4CE6AE6E4F1488E14005A39A80C9930FEDC9F42`; runtime prepared 12 embedded files; auto-update 13 -> 14 (`tablet app outdated (versionCode 13); installing bundled APK versionCode=14` -> `tablet app installed from bundled APK`); device `base.apk`, runtime `limitless.apk` and built APK SHA-256 match; `dumpsys package` versionCode=14/versionName=0.4.2; no SMTC `media:` logs at startup; keybind log still 4 shortcuts.
- **UI**: Deck screenshot (`s58_deck`) shows the hero, rail, mixer and right Master Audio/Display/Tablet cards with **no music panel, no album disc, no progress bar and no transport cards**; Island remains 5 quick tiles; Deck -> Display switch resumed streaming with 0 drops. Host telemetry parses cleanly in the app (mixer/cards update normally).
- **Streaming sanity (final packaged host + clean APK 14)**: Display 2560x1600@120 NVENC HEVC, sentFps ~108.7-112.7 / devFps ~108.6-113.5, **0 drops**, E2E ~34.2-36.1 ms, adaptive target 25 Mbps, no codec/fps fallback.
- **Final state**: packaged `dist\Limitless.exe` running (PID 19576), tablet 0.4.2/versionCode 14 (device/runtime/built APK SHA-256 match `5EA6D888...EDC9F42`), Display mode streaming ~109-113 fps / 0 drops / target 25 Mbps / E2E ~34-36 ms; registry `islandTheme=0` (Obsidian), `resolutionMode=1` (2560x1600), `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey` untouched/ignored; audio route off/backup empty, immersive OFF, test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Notes
- Only the music/media overlay and its dead pipeline were removed; audio mixer/SPEAKER OVERRIDE, camera, screenshots, touch gestures, Display Lock, Immersive Mode, themes, Auto Lite/Power Sync and vanilla window behavior remain. No new hooks/permissions/system changes; all measurements real. Docs updated (`README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`).

## 2026-12-16 - Session 59 (FxSound-style Tablet Sound FX profiles + Deck tweak card)

### Request
- Research FxSound (multiple audio profiles that boost sound without tearing/clipping) and integrate it into the tablet audio path so that when the tablet is used as the PC's sound output (`SPEAKER OVERRIDE` / TABLET AUDIO), the FX profile is applied to the stream, and the profile can be changed and tweaked from the Deck itself. Produce a detailed plan and execute it.

### Detailed plan (executed)
1. **Research FxSound**: FxSound exposes five effects - Clarity/Fidelity (timbre/high-frequency clarity), Ambience (artificial space/reverb), Surround Sound (spatial widening), Dynamic Boost (restoring compressed amplitude/loudness) and Bass Boost - plus 10-band graphic EQ and profiles (General, Music, Voice, Streaming Video, Movies, Gaming, Classic Processing, Light Processing, Bass Boost). It avoids harsh clipping by controlled boosting/limiting.
2. **Integration point without extra drivers/APOs**: Project Limitless already owns the complete PC-to-tablet audio stream (host WASAPI loopback -> PCM16 over channel 44004 -> Android AudioTrack). Insert an in-house real-time DSP engine on the host inside `audioSendPcm` immediately before PCM16 conversion; it runs only while the TABLET AUDIO route exists, so every routed sound automatically receives the active FX profile. This respects all project rules (no kernel/APO/driver/security/system changes, no third-party FxSound code/binaries, loopback sockets only).
3. **DSP engine (`windows/src/app/audio_fx.h`, standard C++ header-only for offline unit tests)**:
   - 9 profiles: GENERAL (default), MUSIC, VOICE, STREAMING, GAMING, MOVIES, CLASSIC, LIGHT, BASS BOOST; each has a 10-band peaking EQ curve (115 Hz-13 kHz) and five effect defaults (0..100 = 0.0-10.0): CLARITY, AMBIENCE, SURROUND, DYNAMIC, BASS.
   - Per-sample stereo chain: 20 Hz high-pass (DC/subsonic removal) -> 10-band profile EQ -> Clarity presence peak (2.6 kHz) + high shelf (4.2 kHz) -> Bass peak (70 Hz) + low shelf (110 Hz) -> mid/side surround widening with 7.5 ms side-only decorrelation (center/mid untouched for mono compatibility) -> stereo ambience reverb (4 damped comb filters feedback 0.80 + 2 allpasses per channel, wet up to 0.42) -> RMS upward Dynamic Boost leveler (quiet passages up to +8.5 dB at 10, loud passages unchanged) -> 2 ms lookahead safety limiter ceiling 0.92 (-0.72 dBFS) preventing digital clipping.
   - 35 ms linear crossfade on config/profile/effect changes to avoid clicks/zipper noise; FX disabled (BYPASS) is exact passthrough; all processing float32 at the endpoint sample rate, zero resampling.
4. **Settings/state/control**:
   - Persist in `HKCU\Software\Limitless`: `audioFxEnabled` DWORD (default 1), `audioFxProfile` DWORD (0..8, default 0), `audioFxValues` REG_SZ comma-separated five 0..100 values; load at startup (`audio fx: loaded ...`) with validation/fallback to profile defaults.
   - New strict Deck RPC `audio_fx` validated in `executeDeck`: `{"enabled":bool}`, `{"profile":0..8}` (applies preset effect values), or `{"effect":0..4,"value":0..100}`; updates/persists settings, increments a lock-free revision tag consumed by the audio thread, logs `audio fx: updated ...`, replies via normal DeckResult.
   - New host -> device control message type 20 `AudioFxState` (8 bytes: enabled, profile, five values, reserved), sent on control connect and after every change so the Deck UI stays authoritative in sync.
5. **Deck UI (`DashboardView.kt` + ControlChannel/MainActivity/State)**: reuse the freed bottom-right card slot (`fxPanel` rect 507..620 x 388..497) for a permanent **TABLET SOUND FX** card (not an overlay/popup): header route status dot + ON/BYPASS pill, profile selector with prev/next chevrons (9 profiles), and five compact sliders CLARITY/AMBIENCE/SURROUND/DYNAMIC/BASS showing 0.0-10.0; touch events and PC-mouse forwarding both drag sliders; profile arrows/toggle/sliders send `audio_fx`, update optimistically, and reconcile from `AudioFxState`.
6. **Version/package/verification/docs**: Android 0.4.3 / versionCode 15, host handshake 0.4.3 / `kTabletAppVersionCode=15`; offline DSP unit/bench tests for every profile/effect/limiter/crossfade/speed; live Deck UI + RPC + audio route end-to-end verification (root/Xiaomi Pad 5 speaker route), streaming regression; update all docs.

### Implementation
- **New `windows/src/app/audio_fx.h`**: `AudioFx::Profile` table (9 profiles), `Config` + clamp/sanitize/applyProfile helpers, RBJ biquads (peaking/low-shelf/high-shelf/high-pass), comb/allpass reverb, `Core` processing chain + lookahead limiter, `Engine` with 35 ms crossfade and bypass; all standard C++/no Windows dependencies.
- **`windows/src/app/limitless.cpp`**: included `audio_fx.h` / `<memory>`; added FX settings mutex/config/revision, `loadAudioFxSettings` (called in `wWinMain`), `audioFxSaveLocked`, `audioFxSetEnabled/Profile/Effect`, `sendAudioFxState` (type 20), `audioFxLog`; `AudioCap` holds `unique_ptr<AudioFx::Engine>` + revision, initialized in `audioOpenEndpoint` (`audio fx: route start ...`) and reset on close; `audioSendPcm` fills float stereo buffers, hot-swaps config when revision changes, runs `fx->process`, then converts/clamps to PCM16; `executeDeck` `audio_fx` branch with strict arg validation; `sendAudioFxState()` sent on control connect.
- **Android 0.4.3 / versionCode 15**: `Proto` adds `T_AUDIO_FX_STATE=20` and `VERSION_NAME=0.4.3`; `build.gradle` versionCode 15 / versionName 0.4.3; `AppState` adds `audioFxEnabled/Profile/Values/Known`; `ControlChannel` parses type 20 and calls `onAudioFxState`; `MainActivity` updates `AppState` and invalidates Deck/Island; `DashboardView` adds `fxPanel`, `drawDeckSoundFx` (header dot/title, ON/BYPASS pill, profile selector, 5 sliders with gradient fills and knobs), `K_FX_TOGGLE=7/K_FX_PREV=8/K_FX_NEXT=9/K_FX_SLIDER=6`, drag kind 4 with 45 ms RPC throttle + dedupe, optimistic slider/profile/toggle updates, and hooks into `drawDeckRight`.

### Verified
- **Offline DSP test harness (`fx_test.cpp` + `fx_speed.cpp`, 48 kHz stereo unless noted)**: bypass 1 kHz 0.25 amplitude rms=0.17678 peak=0.25000 exact passthrough; profile 1 kHz RMS gains vs bypass: GENERAL +0.91 dB, MUSIC +1.17, VOICE +0.95, STREAMING +1.93, GAMING +0.38, MOVIES +1.05, CLASSIC +0.80, LIGHT +0.40, BASS BOOST +1.57; 80 Hz: GENERAL +3.04 dB, MUSIC +5.05, VOICE -1.09, STREAMING +1.44, GAMING +4.59, MOVIES +4.36, CLASSIC +5.00, LIGHT +1.60, BASS BOOST +9.69; 8 kHz: +2.53..+7.45 dB across profiles. Effect isolation: Clarity 10 @5 kHz +4.48 dB; Bass 10 @80 Hz +7.18 dB peak 0.6215; Surround 10 side-only signal +2.98 dB peak 0.2821; Ambience 10 impulse tail (0.35-0.5 s) rms 0.000341/peak 0.003828, max 0.5592; Dynamic 10 quiet (0.03 amp) +8.50 dB peak 0.0846, loud (0.60 amp) +0.02 dB peak 0.6409; limiter stress Bass Boost 70 Hz 0.98 amplitude -> **peak 0.9200 exactly ceiling**, rms 0.6493, no samples >0.92; profile-change crossfade max sample delta 0.0316 (no click); 60 s @48 kHz processed in 779 ms = **77x realtime** default and worst-case custom BASS BOOST values=100 (peak 0.9200), 10 s @96 kHz in 431 ms = 23.2x realtime.
- **Build/package**: host RelWithDebInfo clean; `android\gradlew.bat assembleDebug` clean; full `windows\package.ps1` clean -> **`dist\Limitless.exe` 15,258,624 bytes (14.55 MB)**, SHA-256 `6A6D06EB09176EE95B167D2CF7F613BE1204FDAB11838864689CD4AD8D5CF1ED`; APK **3,483,742 bytes** (versionCode 15 / 0.4.3), SHA-256 `D90B7461C6318A36740941ED9BF41EC01075B1D0E01486838BB83A4F7203C38F`; runtime prepared 12 embedded files; auto-update 14 -> 15 succeeded; device `base.apk`, runtime `limitless.apk` and built APK SHA-256 match; `dumpsys package` versionCode=15/versionName=0.4.3; startup log `audio fx: loaded enabled=1 profile=GENERAL (general) values=45/20/35/45/40`.
- **Deck UI + RPC live**: Deck screenshot (`s59_deck`) shows bottom-right TABLET SOUND FX card with route dot, ON pill, profile selector (e.g. LIGHT/BASS BOOST) and five labeled sliders with numeric values and gradient fills; bypass screenshot (`s59_bypass`) shows BYPASS pill, dimmed sliders and footer `SOUND FX BYPASS`. Live taps cycled profiles 0..8 via prev/next chevrons (`deck exec: audio_fx args={"profile":N}` -> `Sound FX profile ...`), toggled FX off/on (`audio fx: updated enabled=0/1 ...`, `Sound FX bypass/ON`), and tweaked CLARITY by tapping slider (`args={"effect":0,"value":65}` -> `Sound FX CLARITY 6.5`, persisted `audioFxValues=65,10,25,45,90`). Registry fields `audioFxEnabled/audioFxProfile/audioFxValues` persisted across loads; host state re-synchronized on control connect (`sendAudioFxState`).
- **End-to-end TABLET AUDIO route with FX**: toggling Deck SPKR/audio_to_tablet active produced host `audio fx: route start enabled=1 profile=BASS BOOST (bassboost) values=30/10/25/45/90` and `audio: PC output -> tablet: {endpoint} 48000Hz/2ch/32f -> tablet stereo PCM16; PC endpoint muted`; Android logcat (LimitlessAudio) confirmed built-in speaker preferred id=3 ok=true, audio focus result=1, `tablet audio started rate=48000 stereo PCM16 buf=15376`, and first audible PCM peaks including **peak=30146** (exactly round(0.92 * 32767), confirming the limiter ceiling is active on the live tablet stream); toggling off logged `audio: tablet audio route stopped; PC output restored`, `audioMuteBackup` cleared and PC endpoint mute restored.
- **Streaming sanity (final packaged host + clean APK 15)**: Display mode 1920x1200@120 NVENC HEVC (current saved `resolutionMode=0`), sentFps ~119.2-120.0 / devFps ~117.1-120.7, **0 drops**, E2E ~35-59 ms varying with adaptive target, no codec/fps fallback; earlier 2560x1600 session state also valid before user changed resolution.
- **Final state**: packaged `dist\Limitless.exe` running (PID 568), tablet 0.4.3/versionCode 15 (device/runtime/built APK SHA-256 match `D90B7461...203C38F`), Display mode streaming 0 drops; `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST, user-selected during live testing), `audioFxValues=30,10,25,45,90`; audio route off / `audioMuteBackup` empty, PC audio restored; registry `islandTheme=0`, `resolutionMode=0` (1920x1200), `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey` untouched/ignored; test windows closed, cursor `3200,900`, clip `0,0-3840,1200`.

### Notes
- In-house FxSound-style DSP, not bundled FxSound app/code/presets or an APO/audio driver; no new hooks, privileges, system changes or network listeners. Applies only to the TABLET AUDIO stream when SPEAKER OVERRIDE is active; bypass toggle leaves stream unprocessed. Settings are editable on Deck even while route is off and applied automatically when the route starts.
- Docs updated (`README.md`, `ARCHITECTURE.md`, `PIPELINE.md`, `protocol/protocol.md`, `PROGRESS.md`, `BENCHMARKS.md`).

## 2026-12-16 - Session 60 (Remove experimental Violet Glass theme completely)

### Request
- "get rid of that violet glass theme completely" - remove the experimental Violet Glass Island theme and its host Settings selection/persistence/rendering so Limitless has only the Obsidian/Burgundy UI.

### Plan
1. Delete the Android Violet Glass renderer files (`VioletGlass.kt`, `VioletRender.kt`) and remove every theme branch, cache, prewarm/warm-up path and background renderer from `IslandView.kt`; restore the Obsidian/Burgundy synchronous content cache with five quick tiles and expandable mixer.
2. Revert `Art` (`Theme.kt`) and `Icons.kt` thread-local paint isolation (only needed for the concurrent theme renderer) to single UI-thread paints.
3. Remove the host Settings `EXPERIMENTAL THEMES` panel, theme buttons, load/save of `islandTheme` and theme click handling; keep `IslandConfig` 16-byte payload but reserve bytes 12-15 as zeros; remove the `theme` parameter from Android `onIslandConfig` and `IslandView.configure`.
4. Delete the stale `HKCU\Software\Limitless\islandTheme` value; bump Android to 0.4.4 / versionCode 16 (`kTabletAppVersionCode=16`, host handshake `0.4.4`).
5. Build/package, auto-update the tablet, verify host Settings, Island/Deck UI, APK contents and tablet threads, streaming/deck round-trip, and update all docs.

### Implementation
- **Android removed (`IslandView.kt`, `Theme.kt`, `Icons.kt`, `MainActivity.kt`, `ControlChannel.kt`, `VioletGlass.kt`, `VioletRender.kt`)**: deleted `VioletGlass.kt` (822 lines) and `VioletRender.kt` (232 lines); restored `IslandView.kt` to the Obsidian/Burgundy renderer from before Session 53 while keeping the Session 57 five-tile/no-TELEPORT changes (`LOCK/SHOT/CAM/AUDIO/IMMERSIVE`, 5-column quick width, hit range 0..4); removed `islandTheme`/`violet`, the `LimitlessIslandRender` thread, pooled shell/snapshot bitmaps, prewarm/hardware warm-up hooks, theme caches and `configure` theme parameter; restored `Art`/`Icons` direct paints and removed theme branches from `ControlChannel`/`MainActivity`.
- **Host (`windows/src/app/limitless.cpp`)**: removed `kIslandThemeCount`/`kIslandThemeLabels`/`g_islandThemeMode`/`clampIslandTheme`/`loadIslandTheme`/`saveIslandTheme`, `kBtnThemeFirst`, `uiThemeRowRect`/`uiThemePillRect`, settings theme button registration/drawing/hot state/click handler, and startup theme load; restored settings copy to `AUTO LITE & KEYBINDS` / `AUTO LITE + GLOBAL KEYBINDS ...` and footer `AUTO LITE SETTING + SHORTCUTS ...`; `sendIslandConfig()` still sends 16 bytes with bytes 12-15 zero/reserved; bumped `kTabletAppVersionCode=16` and handshake `0.4.4`. Removed stale `HKCU\Software\Limitless\islandTheme` value.
- **Protocol/docs (`protocol/protocol.md`, `ARCHITECTURE.md`, `README.md`)**: `IslandConfig` table documents `u16 ... animMs; u8 reserved[4]` with bytes 12-15 reserved/ignored; removed experimental theme/IslandConfig byte-12/registry docs and updated current versions to 0.4.4/versionCode 16.

### Verified
- **Build/package**: host RelWithDebInfo clean, `gradlew assembleDebug` clean (only the pre-existing `invalidate(int,int,int,int)` deprecation warning), full `windows\package.ps1` clean -> `dist\Limitless.exe` **15,176,192 bytes (14.47 MB)** SHA-256 `906BC23D863F112563F1ADE6AAE4D2644053C54FF28E39EB9C708A93B0A2DC59`; APK **3,403,498 bytes** (versionCode 16 / 0.4.4) SHA-256 `0C1DB7FBDC36D471AF64C614BF73DAD010465C8B4F4D00989F539FE933319541`; runtime prepared 12 files; auto-update 15 -> 16 succeeded; device `base.apk`, runtime `limitless.apk` and built APK SHA-256 match (`0c1db7fb...39541`); `dumpsys` versionCode=16/versionName=0.4.4.
- **Source/APK/threads**: `git grep` for violet/theme/islandTheme/VioletGlass/VioletRender/LimitlessIslandRender across `android`/`windows` returned zero matches; APK `classes*.dex` ASCII scan for `VioletGlass`, `VioletRender`, `LimitlessIslandRender`, `islandTheme`, `VIOLET GLASS`, `EXPERIMENTAL THEMES`, `violet` returned no matches; tablet process (`pid 28162` during verification) thread list had no `LimitlessIslandRender` (only LimitlessAudioS/LimitlessCamera/LimitlessCtl/LimitlessDecode/LimitlessTeleme/LimitlessVideoC/VideoS plus RenderThread/main).
- **Host UI**: `Print-Host` screenshot (`s60_host_settings`) shows `AUTO LITE & KEYBINDS` with USB2 Auto Lite + 4 global keybind rows + Reset/Save/Back only, no `EXPERIMENTAL THEMES` panel, footer `AUTO LITE SETTING + SHORTCUTS ARE SAVED TO HKCU\Software\Limitless AND APPLIED IMMEDIATELY.`; Back returns to normal console; current host log run has zero `theme:`/violet lines.
- **Tablet UI**: `Snap-Tablet` (`s60_island`, `s60_island_mixer`, `s60_deck3`, `s60_final_display`) confirmed Obsidian/Burgundy Island with 5 quick tiles, working mixer expansion with app rows/sliders, Deck with `TABLET SOUND FX` card intact (BASS BOOST, ON, values 3.0/1.0/2.5/4.5/9.0), no Violet Glass visuals anywhere; Display mode resumed streaming after Deck->Display switch.
- **Final state**: packaged `dist\Limitless.exe` running (PID 19916), tablet 0.4.4/versionCode 16, Display mode streaming ~119-121 fps / **0 drops** / target 40 Mbps / E2E ~30-57 ms; `islandTheme` absent from registry; `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90` preserved; audio route off / `audioMuteBackup` empty; `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; test/process check `ptest=0`; cursor parked `3200,900`, clip `0,0-3840,1200`, foreground OpenCode.

### Notes
- Violet Glass theme, host Settings experimental-themes panel, theme registry setting and background renderer were removed completely; Limitless Island now has one Obsidian/Burgundy liquid-glass UI (Session 52 synchronous content cache). No functional changes to audio FX, camera, touch gestures, Display Lock, Immersive Mode, vanilla window behavior or FxSound-style Sound FX.

## 2026-12-16 - Session 61 (Remove busy clock cursor shape)

### Request
- "remove how the cursor becomes that weird clock thingy" - stop the tablet cursor overlay turning into the busy ring/clock cursor (Windows wait/app-starting cursor).

### Plan
1. Stop the host mapping `IDC_WAIT` / `IDC_APPSTARTING` to shape 9; make wait/app-starting cursors fall back to the normal arrow shape 0 and leave wire code 9 reserved/unused.
2. Remove the Android `CursorView` busy ring/clock-hands drawing branch so shape 9 also falls back to the arrow; update cursor comments/protocol mapping.
3. Bump Android 0.4.5 / versionCode 17 (`kTabletAppVersionCode=17`, host handshake `0.4.5`), build/package, auto-update tablet, test with a real Windows wait-cursor window over the Tablet/VDD display, verify screenshots/streaming and docs.

### Implementation
- **Host (`windows/src/app/limitless.cpp`)**: removed `wait` and `appstarting` members from `StdCursors`, removed their `LoadCursorA` loads (`IDC_WAIT`, `IDC_APPSTARTING`) and removed `if (h == s.wait || h == s.appstarting) return 9;` from `cursorShapeCode` (now returns 0/arrow for wait/app-starting and unknown cursors); cursor shape packet comment notes shape 9 unused; `kTabletAppVersionCode=17`, handshake `"0.4.5"`.
- **Android (`CursorView.kt`, `build.gradle`, `Proto.kt`)**: removed the `9 ->` busy ring/clock-hands drawing branch; shape 9 falls through to `else -> arrow`; updated cursor doc comments (no busy category); versionCode 17 / versionName 0.4.5 and `VERSION_NAME="0.4.5"`.
- **Docs**: `protocol/protocol.md` Cursor shape list marks `9 reserved/unused (drawn as arrow)` and records 0.4.5/17 mapping; `ARCHITECTURE.md`, `README.md` updated cursor behavior and versions.

### Verified
- **Source**: `git grep` found no `IDC_WAIT`/`IDC_APPSTARTING`/`return 9`/busy-ring cursor code in `android`/`windows`; other cursor shapes (I-beam, hand, crosshair, resize, move, up, no) unchanged; shape 9 now always falls to arrow in both host and `CursorView`.
- **Build/package**: clean Android `assembleDebug` and `windows\package.ps1`; packaged `dist\Limitless.exe` **15,175,680 bytes (14.47 MB)** SHA-256 `E74A09582261208D7908955AACB4408ED0CBCEA80B83599CB92133C5CDD10EE7`; APK **3,403,214 bytes** (versionCode 17 / 0.4.5) SHA-256 `2276C94ADD69CB5CCCD1D4601893C90C4DD14686487587D2D8F8C4E794E60B0D`; runtime extracted 12 files; auto-update 16 -> 17 succeeded; device/runtime/built APK SHA-256 identical; `dumpsys` versionCode=17/versionName=0.4.5.
- **Live wait-cursor probe**: temporary WinForms window with `Cursors.WaitCursor` (`IDC_WAIT`) placed on the Tablet/VDD display at `2300,300`; moved host cursor to `2500,420` over it; tablet screenshot (`s61_wait_cursor`) and crop (`s61_wait_cursor_crop`) show the normal crisp arrow cursor, no busy clock/circle. Probe window/process closed, cursor parked at `3200,900`, OpenCode foreground, `ptest=0`.
- **Streaming/final state**: packaged `dist\Limitless.exe` running (PID 18900), tablet 0.4.5/versionCode 17, Display mode streaming ~119-120 fps / **0 drops** / target 40 Mbps / E2E ~30-44 ms; registry `islandTheme` absent, `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, audio route off / `audioMuteBackup` empty, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `teleportHotkey` untouched/ignored; cursor `3200,900`, clip `0,0-3840,1200`.

### Notes
- Only the busy/wait cursor presentation was removed; wait/busy and app-starting cursors keep the normal arrow overlay. No other cursor shapes, protocol message types/sizes or features changed.

## 2026-12-16 - Session 62 (Restore extension fluidity + remove laptop benchmark board)

### Request
- "something is definately wrong with the fluidity of the tab' screen extension, it is now no more fluid, the cursor is leaving trails, and the overall experience has again become jittery,please see to it that its again smooth, remove benchmarks from the laptop also as they are also lying obviously"

### Plan
1. Diagnose actual presentation instead of trusting the host counters: measure SurfaceFlinger layer cadence, gfxinfo jank/frame counts during cursor motion, and inspect the cursor/video composition path.
2. Move the Display-mode cursor out of the separate Android HWUI window layer and into the video GL renderer's EGL frame, shared with the 120 Hz video presentation; keep native `CursorView` only for Deck and expanded Island so the pointer stays above that UI.
3. Fix the GL lockstep no-new-frame path so it redraws the existing texture instead of swapping an unrendered/stale back buffer.
4. Remove the laptop host console benchmark/FPS-history board completely and compact the console/settings layout.
5. Bump Android to 0.4.6 / versionCode 18 (`kTabletAppVersionCode=18`, handshake `0.4.6`), build/package, auto-update tablet, verify visuals/performance, and update docs.

### Implementation
- **Shared cursor artwork (`android/.../ui/CursorGlyph.kt`)**: extracted the crisp white-fill/dark-outline vector cursor shapes (arrow, I-beam, hand, crosshair, resize 4-7, move, up-arrow, unavailable; wait/busy shape 9 remains removed) into a reusable per-thread `CursorGlyph` class; `CursorView.kt` is now the native overlay shell using `CursorGlyph`.
- **GL cursor in video frame (`VideoGlView.kt`)**: added volatile cursor state (`updateGlCursor`, `setGlCursorOverlayActive`), a 160x192 ARGB cursor texture rendered at 2x supersampling into an EGL texture via `CursorGlyph`, a small textured-quad cursor shader using unit 1/premultiplied alpha blending, and per-vsync cursor draw after the video quad; restores video GL state after each cursor pass. In Display mode the cursor is sampled on the GL thread every 120 Hz vsync directly into the same EGL frame as video, so there is no separate cursor HWUI layer update/trail.
- **Lockstep no-flicker fix (`VideoGlView.kt`)**: when `frameReleasedPrev` is false (decoder output queue momentarily empty), the renderer releases the next buffer for the following vsync and redraws the existing texture + cursor instead of early-returning into an unrendered EGL swap; if no frame exists yet it clears full screen.
- **Cursor routing (`MainActivity.kt`)**: tracks `glCursorActive`/`islandShowing`; in Secondary Display with Island collapsed calls `surfaceView.updateGlCursor(...)` and clears/skips `cursorView` updates (0 HWUI frames during motion); expanded Island sets `islandShowing=true` and re-enables `CursorView` above the Island; collapse schedules switching back to GL after 320 ms; Deck mode uses `CursorView` natively; all cursor state synced through `updateCursorLayers()`.
- **Host console (`windows/src/app/limitless.cpp`)**: removed the entire dual-screen benchmark board + FPS history graph (`LAPTOP SCREEN` / `TABLET SCREEN`, big percent fps numbers, graph PathGeometries/history buffers) plus unused `gradientCard` lambda and `g_fmtNumHalf`; moved RESOLUTION/BITRATE PRESET/POWER SYNC/DISPLAY LOCK/CAMERA OVERRIDE rows to y 274-606; compacted the window from 940x956 to 940x700 client and tightened Settings rows/buttons/message/footer to fit; `kTabletAppVersionCode=18`, handshake `0.4.6`. Internal telemetry/stats remain for control/adaptive logic but are no longer displayed as a benchmark board on the laptop.
- **Version/docs**: Android `build.gradle` versionCode 18 / versionName 0.4.6 and `Proto.VERSION_NAME="0.4.6"`; protocol/ARCH/README updated (wire protocol unchanged for cursor rendering).

### Verified
- **Build/package**: clean host RelWithDebInfo build, Android `assembleDebug` clean, full `windows\package.ps1` clean -> `dist\Limitless.exe` **15,172,608 bytes (14.47 MB)** SHA-256 `B7067B5F58CF7EC4F8EE60CA4B317D143FDFE0CF32AA6A30F81AAA6ADD27E372`; APK **3,409,958 bytes** (versionCode 18 / 0.4.6) SHA-256 `0A4FB410F5149AEFB442E26E31714C4D861AB1E2846E6A9549D1DB10CF29A401`; runtime extracted 12 files; auto-update 17 -> 18 succeeded; device/runtime/built APK SHA-256 match (`0a4fb410...29a401`); `dumpsys` versionCode=18/versionName=0.4.6.
- **Diagnosis/reproduction**: before the fix, 5 s of continuous host cursor motion on the old build: separate app window layer updated only ~108-115 fps with 5-7 intervals >12 ms per 126 and max 34-43 ms; `dumpsys gfxinfo dev.limitless.app` showed 1010 frames, 41 janky (4.06%), 29.60% legacy janky, 0 missed vsync / 0 slow UI, 41 slow issue draw commands — while host console still displayed ~120 fps / 0 drops (the lying benchmark board). Video BLAST layer itself was ~120 fps mean 8.33 ms with 1-3 intervals >12 ms per 126.
- **After GL cursor + no-flicker fix**: 5 s continuous cursor motion: `dumpsys gfxinfo dev.limitless.app reset` then final query = **Total frames rendered: 0**, Janky 0; app window SurfaceFlinger latency layer stayed static (no new frames); cursor moves through the GL video surface every vsync. Cursor screenshots/crops (`s62_gl_arrow`, `s62_gl_arrow_crop` on OpenCode dark UI, `s62_white_cursor_crop` on white probe window) show crisp normal white arrow with thin dark outline, correct orientation/size, no black box/alpha artifacts, no trails. Island expanded (`s62_island_glcursor`) shows cursor above Island via `CursorView`; collapsed screenshot (`s62_island_closed`) shows normal video; `ptest=0` after probes closed.
- **Video cadence/streaming**: video BLAST layer sampled ~120.0-120.2 fps mean 8.32-8.49 ms, p50 8.32-8.49 ms, p95 9.29-10.21 ms, 1-3 intervals >12 ms per 126, max 13.42-15.70 ms (0 >16 ms); host stats sentFps ~119-120.5, devFps ~118-121, drops 0, E2E ~27-48 ms steady across samples (up to ~65 ms during active OpenCode UI work), no codec/fps fallback. Inside-app OpenCode UI and tablet streaming remained live throughout.
- **Host console**: `Print-Host` screenshots (`s62_host_main`, `s62_host_settings`) on 940x700 client window confirm benchmark board/FPS graph removed completely; main console shows clean SESSION/status + RESOLUTION/BITRATE/POWER SYNC/DISPLAY LOCK/CAMERA rows; Settings shows Auto Lite + 4 keybind rows + Reset/Save/Back + footer without clipping; Settings open/Back hit-testing works at new coordinates.
- **Final state**: packaged `dist\Limitless.exe` running (PID 16200), tablet 0.4.6/versionCode 18, Display mode streaming ~119-120 fps / **0 drops**, cursor parked `3200,900`, clip `0,0-3840,1200`, OpenCode foreground, `ptest=0`; registry `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, `audioMuteBackup` absent/empty, `islandTheme` absent, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, legacy `teleportHotkey` untouched/ignored.

### Notes
- The laptop host console no longer displays any benchmark/FPS/latency/drop board; internal counters only feed adaptive bitrate/control logic and diagnostic logs.
- Display-mode cursor now shares the exact video EGL frame at 120 Hz; native Deck/Island cursor overlay is retained where it must sit above the native UI.

## 2026-12-17 - Session 63 (Fix tablet taskbar app opening, remove dead code, trim hot-path allocations)

### Request
- "seriously something is definately wrong with the way things are opening from the taskbar, for some reason ur logic of code has completely been cursed, when opencode is open and i try to open brave via taskbar, it doesnt open, please look into the code and see for conflicts, get rid of dead code, optimize overall experience, see to it that everything is made fluid as the experience doesnt seem to be seamless and realtime, please fix everything, i beg of u"

### Plan
1. Reproduce/root-cause taskbar opening failures: Windows natively activates an existing app window on its own display (Brave on Laptop appears to do nothing on Tablet), touch synthetic clicks had zero settle/hold, and the Island mouse hook could leave stale swallow flags when unhooked mid-drag/right-click.
2. Without adding hooks/UIA, detect Tablet `Shell_SecondaryTrayWnd` clicks in the existing cursor polling path and, when the shell activates/launches an app window on another display, move that window to the Tablet (windowed/maximized, DPI-refined, shell/Start/empty/already-on-Tablet/minimize guards).
3. Queue touch synthetic clicks with a short cursor settle + button hold, arm display-locked-away taskbar taps from the touch thread, and harden the Island hook (ignore injected input, clear stale swallow state and release in-flight touch on unhook).
4. Audit/remove dead code and trim hot-path allocations/telemetry that hurt fluidity/responsiveness; bump Android to 0.4.7 / versionCode 19; package and verify on final packaged host + final APK; update all docs.

### Implementation
- **Host taskbar activation (`windows/src/app/limitless.cpp`)**: new `pointOnTabletTaskbar()` finds visible `Shell_SecondaryTrayWnd` on the Tablet/VDD monitor; cursor thread detects left-button down/up on it (physical or synthetic touch click), stores pre-click foreground + minimized state + input epoch, and watches `GetForegroundWindow()` for up to 2.5 s. Ignores taskbar-toggle minimizes of the pre-click window, Start/Search/shell overlays (`isShellSystemWindow`/`isShellUiProcessName`), transient/cloaked launch states, and already-on-Tablet candidates. `moveWindowToTabletTaskbar()` moves windowed windows with `SetWindowPos` preserving relative position/source size, and maximized windows via `ShowWindow(SW_RESTORE)` -> move -> `ShowWindow(SW_MAXIMIZE)`; detached `moveTaskbarWindowAsync()` logs `taskbar open: ...`, sleeps 120 ms, and `finalizeTaskbarMove()` applies a post-DPI rect refinement/fit or ensures the window is really maximized on the Tablet work area. Display-locked-away touch taps arm the same watcher via atomics from the touch thread.
- **Touch injection / Island hook**: `touchSendMouseClick` now queues `PendingInjectedClick`; `touchThread` drives `touchProcessPendingClicksLocked()` (12 ms cursor settle, 45 ms button hold, up to 8 queued taps) and cancels pending clicks on drag start/release/disconnect/mode changes; `releaseInjectedTouchLocked` cancels queued/in-flight clicks. `MouseHookProc` ignores `LLMHF_INJECTED`/`LLMHF_LOWER_IL_INJECTED`; `updateIslandHookOnUi` clears left/right swallow flags, sends a release touch-up to the tablet if disconnected/collapsed mid-drag, and clears state before fresh hook installs.
- **Dead code/telemetry cleanup (host)**: removed `keyTap`, `toggleImmersive`, the entire NVML loader (`g_nvml`), CPU/memory/battery/ICMP-ping/GPU/power/encoder telemetry sampling and JSON fields, `<iphlpapi.h>/<icmpapi.h>` includes + `iphlpapi` pragma/CMake link (iphlpapi removed from `windows/CMakeLists.txt`), and `processInfoForPid` unused `fullPathOut` output. `telemetryThread` now sends a stable 1 Hz envelope with only UI-consumed fields: `stream.{live,sendFps,latencyMs}`, `activeApp`, `audio.{master,muted,mixer}` (icons kept), `immersive`, `displayLock`. Removed the outbound 1.1.1.1 ICMP ping blocking the telemetry cycle.
- **Android cleanup/optimizations**: `TelemetryChannel` is receive-only (removed device->host TabletTelemetry tx/build/context/battery imports and `Proto.T_TABLET_TELEMETRY`); battery percent/charging/temperature/current now updated in `MainActivity` via sticky `ACTION_BATTERY_CHANGED` receiver + `BatteryManager` (registered onResume/unregistered onPause) for all modes; removed `DashboardView.refreshLocalBattery`/`lastBatteryReadMs`. `MainActivity` caches the stream->view aspect-fit viewport (`ensureViewport`) with zero per-packet `Pair`/`FloatArray` allocations, posts a single reusable `applyCursorRunnable` for coalesced host cursor packets, packs forwarded touch contacts as `Long`s and reuses `frameIds/frameXs/frameYs` with counted `ControlChannel.sendTouchFrame`. `IslandView.onHostCursor` uses primitive `inZoneAt`/`inPanelAt` (no RectF allocation at 120 Hz), shares one `Geo` per `onDraw`/transition; removed unused `wasExpanded`. Removed unused `ControlChannel.sendTouch`, `Proto.VERSION_NAME`, `Theme.Palette.BURGUNDY_BRIGHT`/`Art.vr`, `Net.kt` `OutputStream` import. Android 0.4.7 / versionCode 19 (`build.gradle`), host `kTabletAppVersionCode=19`, handshake `"0.4.7"`.

### Verified
- **Build/package**: clean host RelWithDebInfo build; Android `assembleDebug` clean (pre-existing `invalidate(l,t,r,b)` deprecation warning only); full `windows\package.ps1` clean -> **`dist\Limitless.exe` 15,336,960 bytes (14.63 MB)** SHA-256 `FDB6D905DA721CACD8FDAB4459CEA235D74F13ECF88B2A72BA918642ACC4F9E9`; **APK 3,567,167 bytes** (versionCode 19 / 0.4.7) SHA-256 `F3B8A51DE07E7B95EBC491F8C649DBD5E35F1640490D814D6756F063EB661EE7`; runtime extracted 12 embedded files; dev auto-update 18 -> 19 succeeded; after final same-version rebuild installed final APK with `adb -s dd5697a0 install -r`; device `base.apk`, runtime `limitless.apk` and built APK SHA-256 match (`f3b8a51d...61ee7`); `dumpsys` versionCode=19/versionName=0.4.7.
- **Taskbar**: pre-fix touch tap of Explorer icon opened `This PC` on Laptop at `1,1-1279,679` with no move. Final packaged host+APK: minimized `Windows - File Explorer` on Laptop (`300,150-883,525`), tablet touch tap on Explorer taskbar icon (view `1273,1552`) -> `taskbar open: 'Windows - File Explorer' -> Tablet [2220,186,2803,561] (windowed)` + `fitted window rect after DPI change`, final rect `2220,186-2803,561` on Tablet foreground; test window closed, OpenCode foreground restored. Dev: PC-mouse click moved windowed Explorer to Tablet; maximized Explorer Laptop `-9,-9-1929,1029` -> Tablet `1909,-11-3851,1139` zoom=True; minimized-restore touch tap -> Tablet `2220,192-2970,692` exact; Start-button touch tap opened `SearchHost` and host canceled shell activation (no window moved); clicking OpenCode taskbar icon while already on Tablet left foreground OpenCode and logged zero moves; taskbar-toggle minimize guard tested after reproducing wrong fallback move (ChatGPT restored to Laptop maximized).
- **Island/touch**: hover expand screenshot `s63_island_hover` (Obsidian/Burgundy Island over live OpenCode with master 72%/brightness 100%/5 tiles), collapse screenshot `s63_after_esc` clean; hook ignores injected input (synthetic right-click passed through by design instead of being swallowed) and clears stale swallow state on unhook. Touch click settle/hold verified via reliable Explorer taskbar taps.
- **Fluidity**: 4 s continuous cursor motion on final packaged host+APK: `dumpsys gfxinfo dev.limitless.app reset` -> **Total frames rendered: 0, Janky 0 (0.00%), missed vsync 0, slow UI 0, slow issue draw commands 0**; host stats during motion `sentFps 119.9-120.1`, `devFps 119.5-120.2`, **0 drops**, E2E 48.3-49.4 ms target 40 Mbps. Steady streaming after Deck -> Display resume: `sentFps 119.8-120.3`, `devFps 119.0-120.1`, **0 drops**, E2E 57.5-59.3 ms target 40 Mbps, first resumed frame +306 ms; no codec/fps fallback.
- **Deck/telemetry**: final Deck screenshot (`s63_final_deck`) populated from slim host telemetry: active `OpenCode.exe`, master 72%, tablet 100% charging / 31.2 C / 0.01 A / 120 HZ / 1920x1200, mixer OpenCode/Wallpaper/Spotify 100%, SOUND FX BASS BOOST ON 3.0/1.0/2.5/4.5/9.0; Display restored (`s63_final_display2`) clean with Island collapsed and streaming 120 fps. Final startup log clean (no errors/failures, no `tbdbg` lines from final code; old dev log lines only). Android telemetry logcat clean.
- **Final state**: packaged `dist\Limitless.exe` running (PID 24572), tablet 0.4.7/versionCode 19, Display streaming ~119.9-120.3 fps / **0 drops**, cursor parked `3200,900`, clip `0,0-3840,1200`, OpenCode foreground; registry `islandTheme` absent, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, `audioMuteBackup`/`immersiveBackup` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; no test windows/processes left.

### Notes
- Taskbar activation is a narrow host-side handoff using documented win32 APIs and existing polling (no new hooks, no UIA, no shell injection); Windows still owns normal placement/Start/Show Desktop and all other features stay intact.
- Host telemetry no longer includes CPU/GPU/RAM/battery/ping/encoder/power fields or sends outbound ICMP; device no longer sends TabletTelemetry (Android battery receiver supplies local UI values). `protocol/protocol.md`, `ARCHITECTURE.md`, `README.md`, `PIPELINE.md`, `BENCHMARKS.md` updated accordingly.

## 2026-12-17 - Session 64 (Integrity audit + repair)

### Request
- "whatever has been curropted, please see to it that its fixed"

### Implementation / Verified
- **Source/docs encoding**: scanned every tracked text file for non-UTF-8 bytes, U+FFFD, control characters and mojibake; fixed the only two corrupt sequences in `protocol/protocol.md` (`Â±5` -> `±5`, `â€”` -> `—`); re-scan reports 0 issue files.
- **Repo/build integrity**: `git fsck --full` clean (only expected dangling history objects), zero conflict markers, clean builds, zip integrity check of APK ok (36 entries, no bad entry), PNG/ICO asset signatures valid, `dist\Limitless.exe` / built APK / runtime APK / device `base.apk` hashes still match `FDB6D905...ACC4F9E9` / `F3B8A51D...EB661EE7`, host running and responding.
- **Runtime/UI state**: registry `HKCU\Software\Limitless` values valid (no `islandTheme`, no corrupt/stale backups), tablet `limitless.xml` valid (`tabletBrightness=100`), final startup log has zero fail/error/exception lines, Android logcat shows no Limitless crashes/exceptions; removed stale ignored probe `*.obj` artifacts from the repo root; restored the minimized OpenCode window on the Tablet via its taskbar icon (no window movement; Display streaming ~120 fps / 0 drops, cursor `3200,900`, clip full desktop).
- **Notes**: no application/runtime corruption found; app functionality, assets, protocol, settings and binaries are intact. Only `protocol/protocol.md` needed repair and was committed with this audit note.

## 2026-12-17 - Session 65 (Sustained 120 Hz fluidity + BT audio, topmost overlap, cursor trail, upright video fixes)

### Request
- Maximize tablet fluidity/responsiveness and deliver sustained fluid 120 fps across streaming, cursor, touch, Island and Deck.
- User-reported bugs during the session: ("the tablet sound doesnt override if i have worn my bt headphones, it just mutes the sound of the laptop but the sound doesnt travel to tablet"), dragging a ChatGPT window onto the tablet while OpenCode was open left ChatGPT underneath OpenCode, cursor left a trail with two arrows at once, and the tablet video briefly appeared vertically flipped ("why the hell do u flip the screen?").

### Plan
1. Cut streaming pipeline latency with event-driven per-rendered-frame VStats credit feedback (host grace wake + adaptive in-flight window), newest-frame GPU capture dequeue, same-vsync decoder latch, 250 Hz host cursor polling and direct control-thread GL cursor updates.
2. Remove Android hot-path allocations/native shader churn in `VideoDecoder`, `ControlChannel`, `MainActivity`, `VideoGlView`, `IslandView`, `DashboardView`, `Theme`, `Icons`; keep only the lightweight Island transition shell while morphing and render full liquid glass when settled.
3. Fix BT headphone audio override (endpoint loopback is silenced by muting on Bluetooth endpoints): capture upstream with Windows process loopback excluding only Limitless, mute the default + other active Bluetooth render endpoints, keep crash-safe restore.
4. Fix pinned (WS_EX_TOPMOST) windows covering the focused app on the Tablet via documented Win32 foreground/z-order polling with automatic restore (no hooks/UIA).
5. Fix cursor trails/duplicate arrows (atomic GL cursor snapshot across control/GL threads, single-union native `CursorView` invalidation, no redundant invalidations, ordered native/GL handoff) and refresh the SurfaceTexture transform on every latched buffer (first buffer can publish identity before the real Y-flip/crop matrix 2 ms later; caching the first matrix left the video upside down).
6. Bump Android 0.4.8 / versionCode 20 (`kTabletAppVersionCode=20`, handshake `0.4.8`), package, auto-update, verify live behavior/performance, update docs.

### Implementation
- **Host streaming/latency (`windows/src/app/limitless.cpp`, `windows/CMakeLists.txt`)**: `g_creditWake` event created in `wWinMain` and signaled from `controlReaderThread` when VStats type 103 arrives; credit limiter waits up to 4.5 ms on it; in-flight window base 5 (`kPrimeCap=6`, `LIMITLESS_CREDIT` override disables stretch), adaptive stretch to 8 to absorb real jitter without skipping a 120 Hz slot, decay after 6 s calm one step per 0.4 s (returns to low latency quickly); `takeGpu()` dequeues the newest capture-ring frame and skips stale queued BGRA captures; touch thread priority HIGHEST; cursor thread ABOVE_NORMAL with 4 ms high-resolution waitable timer (250 Hz), `sendCtrl` stack buffer; audio thread uses `mmdevapi` process loopback; host shutdown demotes any promoted tablet window.
- **Process-loopback tablet audio (BT fix)**: `AudioActivateHandler` is an FTM-agile `RuntimeClass<ClassicCom, FtmBase, IActivateAudioInterfaceCompletionHandler>`; `audioOpenProcessLoopback()` calls `ActivateAudioInterfaceAsync(VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK, IAudioClient, ...)` with `AUDIOCLIENT_ACTIVATION_TYPE_PROCESS_LOOPBACK` / `PROCESS_LOOPBACK_MODE_EXCLUDE_TARGET_PROCESS_TREE` targeting our own PID, initializes shared loopback with `AUDCLNT_STREAMFLAGS_LOOPBACK | AUTOCONVERTPCM | SRC_DEFAULT_QUALITY` at a self-described 48 kHz stereo PCM16 format (process loopback virtual device does not implement `GetMixFormat`), and ties capture to every other app/system stream upstream of the render endpoint mute. The default render endpoint (`IAudioEndpointVolume`) and extra active Bluetooth render endpoints are muted only after the capture client is initialized; default endpoint changes are still followed every 500 ms; original mute states restored on off/disconnect/exit/crash backup; if process loopback is unavailable the tried-and-logged endpoint-loopback fallback is retained (`[process loopback]` / `[endpoint loopback]` is logged, never silent). Links `mmdevapi.lib`.
- **Tablet foreground z-order (topmost overlap fix)**: `cursorSenderThread` (existing documented polling, no new hooks/UIA) checks every 120 ms whether the foreground top-level app window's center is on the Tablet monitor; if it is not itself topmost and a visible normal app window with `WS_EX_TOPMOST` overlaps both the foreground window and the Tablet monitor, it calls `SetWindowPos(HWND_TOPMOST, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER)` on the focused window so it appears above the pinned window. It is demoted back to `HWND_NOTOPMOST` as soon as focus leaves, the window leaves the Tablet/minimizes, mode disconnects/leaves Display, or host exits (`WM_DESTROY`/WinMain `demoteTabletPromotedZ()`), leaving other apps' original topmost state untouched.
- **Pipeline/VStats/decoder (`State.kt`, `VideoDecoder.kt`, `ControlChannel.kt`, `VideoGlView.kt`, `MainActivity.kt`)**: `AppState.onFrameRendered` wakes `ControlChannel` from `VideoDecoder.releaseNextFrame()` after a decoded frame is handed to SurfaceFlinger; `ControlChannel` uses an event-driven VStats thread (URGENT_DISPLAY, condition wait with 24 ms fallback during streaming, 200 ms in native/Deck, direct reused 52-byte packet write, URGENT_DISPLAY writer/control threads) and an allocation-free control read loop. `VideoDecoder` replaces boxed/map output queues with primitive 64-entry rings (`outIndexRing/outSeqRing/captureRing/queueSeq` etc.) and releases one frame per vsync. `VideoGlView` releases then calls `updateTexImage()` in the same vsync (removed the previous-vsync `frameReleasedPrev` delay) and refreshes `getTransformMatrix(stMatrix)` after every latched buffer, uploading `uSTMatrix` each video draw; logs `LimitlessGl video transform: ...` when it changes. `MainActivity` caches one `VpTransform`, updates the GL cursor directly from the control thread (no UI hop) in Display mode, skips UI cursor posts when far from the Island top zone, and syncs coalesced pending cursor state in `updateCursorLayers()`.
- **Cursor fixes (`MainActivity.kt`, `VideoGlView.kt`, `CursorView.kt`)**: GL cursor coordinates/visibility/shape are read/written under one `glCursorLock` snapshot (no torn X/Y or shape frames); `glCursorActive` is `@Volatile`; `updateCursorLayers()` clears the native view before enabling GL or disables GL before showing the native view; `CursorView.updateCursor()` now skips no-op updates and invalidates one union rectangle covering old + new glyph bounds in a single pass instead of two separate partial invalidations (prevents stale arrow pixels/second arrow/trail on the translucent video-hole window).
- **Android UI optimizations (`DashboardView.kt`, `Theme.kt`, `Icons.kt`, `IslandView.kt`)**: `DashboardView` caches the full background bitmap; `DeckGeo` builds all geometry, hit rects and LinearGradient/panel/slider/switch/mixer/rail/FX shaders once per view size; removed per-frame `RectF`/`Path`/`LinearGradient`/`String.format`/list allocations and clip paths; `Art.panel`/`gradientPanel`/`slider`/`switch` accept cached shader overrides and still create fallbacks for dynamic callers; `Art.mark` draws a normalized prebuilt path scaled; `Icons` prebuilds all SDF/vector paths once; `Art.text` no longer calls `measureText` for callers that ignore width (new `textW` for footer layout); `Art.textC` avoids `FontMetrics` allocation; `Art.fit` has a 32-entry no-allocation memo; tablet temp/current/refresh/stream strings and fitted app names/status strings are cached; `IslandView` uses the lightweight transition shell only while animating (4 solid draws/3 shaders, no clip path/gradients), cache Geo/rect/status and full liquid glass when settled.
- **Version/docs**: Android 0.4.8 / versionCode 20 (`build.gradle`), host `kTabletAppVersionCode=20` and handshake appVersion `"0.4.8"`; `protocol/protocol.md`, `ARCHITECTURE.md`, `README.md`, `PIPELINE.md`, `BENCHMARKS.md` updated (no wire-format message changes).

### Verified
- **Package/build**: clean Android `assembleDebug` (only pre-existing `invalidate(int,int,int,int)` deprecation warnings) and full `windows\package.ps1`; **`dist\Limitless.exe` 15,216,128 bytes (14.51 MB)** SHA-256 `09C9641EBFD9E7427DBC4051BF0D7E919B880BC7E04C7AB11EA8A36FFDBD2A12`; **APK 3,431,094 bytes** (versionCode 20 / 0.4.8) SHA-256 `57C5FAA583236C35542665A9ADADC3A084C1422D9EC4EF06EB8E782B2FD831FE`; packaged host auto-installed bundled APK (`tablet app outdated (versionCode 19); installing bundled APK versionCode=20` -> installed), extracted 12 runtime files; device `base.apk` SHA-256 matches built APK (`57C5...31FE`), `dumpsys` versionCode=20 / versionName=0.4.8. Running packaged host PID 17216 from `dist\Limitless.exe`.
- **Streaming/cadence**: final packaged Display mode 1920x1200@120 NVENC HEVC, steady host stats `sentFps 119.8-120.2`, `devFps 118.8-120.2`, **0 drops**, inflight 4-6 (adaptive credit window oscillates 5/6/7/8 under jitter, decays after 6 s calm), E2E ~33.8-48.1 ms across sampled stats (38-41 ms at window 5, up to ~48 ms while stretched); steady skip=0, 0 drops. BLAST layer 4 s motion: col1 mean 8.333 ms / p50 8.333 / p95 8.518 / max 8.74, 0 intervals >12 ms, 0 >16.6, 120.0 fps; col0 mean 8.332 / p95 9.341 / max 21.11 (1 >12 ms / 1 >16.6), col2 mean 8.334 / p95 9.243 / max 17.25 (2 >12 ms / 1 >16.6), 119.99-120.02 fps. `dumpsys gfxinfo` after 4 s continuous cursor motion: **0 frames rendered, 0 janky, 0 missed vsync, 0 slow UI, 0 slow issue**; final cursor motion was a single crisp arrow in screenshots (no trails/boxes/duplicates after lock/union fixes).
- **Island/Deck UI**: 6 hover open/close cycles on final APK: **730 frames, 0 janky (0.00%), p50 8 ms, p90 9 ms, p95 9 ms, p99 10 ms, missed vsync 0, slow UI 0, slow issue 0** (down from 10/487 janky 2.05% before lightweight shell and 8/492 1.63% after). Deck FX clarity drag on final APK: **205 frames, 4 janky (1.95%, p50 14 ms, p90 16 ms, p95 17 ms, p99 22 ms, missed vsync 1, slow UI 4, slow issue 4)** vs 13/204 (6.37%) before caching/theme simplification; final Deck screenshot shows all panels/mixer/FX/tablet card rendered intact (ChatGPT/OpenCode toolbar text only from live desktop), FX values restored to `30,10,25,45,90`, display switched back and streaming resumed.
- **BT audio fix**: final packaged host with default render endpoint `Headphones (WH-CH720N)` (`{181319b2-...}`) logged `audio: PC output -> tablet: ... 48000Hz/2ch/16i [process loopback] -> tablet stereo PCM16; PC endpoint muted`; tablet `LimitlessAudio` logged `audio output preferred device built-in speaker id=3 ok=true`, `audio focus requested result=1`, `tablet audio started rate=48000 stereo PCM16 buf=15376`, `tablet audio first audible PCM received peak=5987` within ~100 ms of route start while BT headphones were default; route off logged `tablet audio route stopped; PC output restored` and `audioMuteBackup` cleared. Earlier endpoint loopback attempt on the same BT endpoint had logged only `[endpoint loopback]` and produced no audible stream (reproducing the user report); process loopback now captures upstream of the endpoint mute.
- **Topmost overlap fix**: test WinForms window activated on laptop (`topmost=False ex=0x50100`), moved onto Tablet while focused: host logged `tablet z-order: raised focused Tablet window above pinned topmost window`, window style became `topmost=True ex=0x50108` above the pinned topmost OpenCode window; clicking OpenCode switched focus, host demoted the test window back to `topmost=False ex=0x50100`; test process/window closed, no leftovers.
- **Flipped video fix**: logcat `LimitlessGl` on fresh launches shows first transform identity `1,0,0,0, 0,1,0,0, ...` then ~2 ms later `0,-0.98519737,..., 0,0.98601973` (proper Y-flip/crop); refreshing the matrix per latched buffer displays upright video on every launch (final 2560x1600 screenshot confirmed normal orientation).
- **Final state**: packaged `dist\Limitless.exe` (PID 17216) running; tablet 0.4.8/versionCode 20; Display mode streaming ~120 fps / **0 drops**; OpenCode foreground; cursor `3200,900`, clip `0,0-3840,1200`; registry `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioMuteBackup`/`immersiveBackup`/`islandTheme` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched/ignored; no test windows/processes or `/sdcard` test artifacts left.

### Notes
- No wire-format changes: VStats remains 44 bytes (event-driven cadence/direct write), Cursor remains 8 bytes (atomic GL snapshot in Display mode, native overlay in Deck/expanded Island), audio remains 16-byte AUDL config + PCM16 stereo (process loopback produces 48 kHz PCM16 directly); host z-order handling is documented Win32 polling/SetWindowPos only (no new hooks/UIA/game interference).

## 2026-12-17 - Session 66 (Remove Xiaomi HyperOS Video toolbox overlay)

### Request
- "@image.png please get rid of this" (screenshot of a dark-purple floating Xiaomi tool panel with a large white gear button and tool icons appearing over Limitless on the tablet).

### Implementation
- Identified the overlay as Xiaomi HyperOS **Video toolbox** (the edge shortcut/side panel for video playback apps, opened via Settings > Additional settings > Video toolbox; backed by `com.miui.securitycenter/VideoToolBoxService` and `Settings.Secure pref_videobox_switch_status`). It is not drawn by Limitless.
- Opened the tablet's Video toolbox settings page and turned the **Video toolbox** master switch OFF (shortcut toggle dimmed automatically). `settings get secure pref_videobox_switch_status` now returns `0` (was `1`); no package removal/disabling, no root, no other system settings changed. Video toolbox is simply off for the tablet (reversible from the same Settings page).
- Relaunched `dev.limitless.app/.MainActivity` to Display mode after Settings; host stream resumed automatically.

### Verified
- Settings screenshot (`s67_vb2`) shows `Video toolbox` switch OFF and `Video toolbox shortcut` dimmed/disabled; `pref_videobox_switch_status=0`.
- Tablet focus `dev.limitless.app/.MainActivity`, Display streaming ~120 fps / **0 drops** / `sentFps 120.0`, `devFps 119.7-120.1`, E2E ~34.7 ms, OpenCode live; no test files left on `/sdcard`.
- No code/APK/host changes were required; packaged host/APK remain `0.4.8`/20 as verified in Session 65.

## 2026-12-17 - Session 67 (Native Windows touch gestures, pinch zoom and touch latency fix)

### Request
- "the finger gestures are not very responsive, remove the swipe that selects text first of all, and pinch to zoom and pinch out to zoom out should also exist, there is a latency in gesture to response fix that, apart from that make sure it gives a fluid experience like on windows with touch support as two finger swiping up and down is not really good".

### Root cause / plan
- Legacy Session 55 gestures synthesized mouse left-drag (so a one-finger swipe selected text instead of scrolling), fractional wheel / `Ctrl+wheel` (so pinch/zoom and two-finger scroll depended on app wheel handling and did not feel like Windows touch), and edge swipes.
- Android `ControlChannel` accepted control sockets without `TCP_NODELAY` (Nagle + delayed-ACK stalls on latency-sensitive touch/VStats packets) and touch frames went through a double allocation/queue path; Android did not request unbuffered touch dispatch for the gesture.
1. Forward contacts to Windows as real touch via documented `CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE)` + `InjectSyntheticPointerInput` so touch-aware apps get native scroll/inertia, native pinch zoom in/out, native tap, and no text-selection drag; keep custom multi-finger gestures and a logged legacy fallback.
2. Make the latency path lean: `TCP_NODELAY` on the device control socket, single-buffer TouchFrame wire packet writes, `requestUnbufferedDispatch` on touch down, host touch thread HIGHEST priority already in place.
3. Bump Android to 0.4.9 / versionCode 21 (`kTabletAppVersionCode=21`, handshake `"0.4.9"`), package, verify on tablet, update docs.

### Implementation
- **Host native touch engine (`windows/src/app/limitless.cpp`, Session 67)**:
  - Shared synthetic touch device `CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE)` (also used by the locked-away display path). `makeSyntheticTouchEx` builds real `POINTER_TOUCH_INFO` contacts (unique per-contact Windows pointer IDs, DOWN/UPDATE/UP flags, primary flag on primary contact, contact rect + pressure). `nativeTouchProcessFrameLocked` maps every forwarded contact to confirmed Tablet/VDD display pixels, fails closed off-display, and releases all injected contacts on cancel/release/lock/mode/stream/Island/teardown.
  - `SinglePending`: injects native DOWN+UPDATE once motion reaches 3-DIP pan slop and forwards native UPDATEs (Windows/Chromium native pan + kinetic scroll, no mouse drag/text selection); release without pan commits native DOWN+UP tap; 500 ms stationary hold queues a right click at the touch point; on a tablet taskbar tap `armTabletTaskbarFromTouch` now runs **before** the native tap so the activation handoff still sees the previous foreground app.
  - `TwoPending`/`TwoNative`: a 4% span change starts native pinch by injecting both contacts DOWN+UPDATE; a 3-DIP centroid pan injects only the primary native contact so two-finger parallel pan scrolls smoothly through native Windows/Chromium scrolling; spreading later while panning (4% from initial distance) injects the second native contact on demand and native pinch takes over; two-finger tap (<=420 ms, within slop) queues a right click at the centroid; extra fingers are ignored once native contacts are committed.
  - Custom 3/4-finger gestures preserved in the native state machine before any native touch is injected: 3-finger swipe up `Win+Tab`, down `Win+D`, left/right `Alt+Tab`/`Alt+Shift+Tab`, 3-finger tap `Win+S`; 4-finger left/right `Win+Ctrl+Right/Left`, tap `Win+N`.
  - Legacy `touchProcessLegacyFrameLocked` remains as a **logged fallback** only if `CreateSyntheticPointerDevice` fails. In the native path the old wheel/Ctrl+wheel/edge-swipe shortcuts are retired (native touch owns pan/pinch/scroll; Android edge-back is not overridden).
  - Display Lock locked away from Tablet still routes touch to the Tablet/VDD display through the synthetic touch device without moving/unclipping the host cursor.
- **Android latency path (`ControlChannel.kt`, `MainActivity.kt`)**: accepted control socket now sets `tcpNoDelay = true`; `sendTouchFrame` builds the full wire packet (8-byte envelope + 4-byte header + 12-byte entries) in one `ByteBuffer` allocation instead of payload array + re-encode; `onTouchEvent` calls `root.requestUnbufferedDispatch(event)` on ACTION_DOWN so samples arrive immediately rather than vsync-batched. Note: a direct UI-thread socket write was rejected by Android's `NetworkOnMainThreadException`; the URGENT_DISPLAY writer thread remains the sender (with `TCP_NODELAY` active).
- **Version**: Android `0.4.9` / `versionCode 21`, host `kTabletAppVersionCode=21`, handshake `"0.4.9"`; no wire format changes (`TouchFrame` type 120 layout/reserved bytes unchanged).

### Verified
- **Build/package**: clean RelWithDebInfo host + Android `assembleDebug`, full `windows\package.ps1`; **`dist\Limitless.exe` 15,240,704 bytes (14.53 MB)** SHA-256 `E035D210CEACA662CA917E90B01E094C16DF7866A7770313DB5FCDE5A3DCA5AB`; **APK 3,431,262 bytes** (versionCode 21 / 0.4.9) SHA-256 `1e0cf9683e1ef01aa23c4ddadb4e1cb614dd6db1d8e99f56859b7c0a03346dbf`; runtime extracted 12 files, runtime APK + device `base.apk` + built APK hashes all match; `dumpsys` versionCode=21 / versionName=0.4.9. Packaged host PID 24016 running from `dist\Limitless.exe`.
- **Native single-finger scroll / no text selection**: `adb shell input swipe` on OpenCode (at bottom of chat, swipe down) scrolled the chat natively (content pixel change 111,449, screenshot shows earlier messages) with host log `touch gesture: single-finger pan/scroll (native touch)`, no text selection; on temporary Chromium/Brave test page a native swipe scrolled `scrollY 0→259` (and later two-finger pan `259→584`) with `pointercancel` (native scroll takeover), `PD/PU` click count unchanged (no synthetic drag-select).
- **Pinch zoom in/out**: temporary multi-pointer MotionEvent harness (removed before final APK): pinch-out changed test page `visualViewport.scale 1.000→3.611`, pinch-in changed it `3.611→1.000`; host logged `touch gesture: two-finger pinch zoom (native touch)` both times; two-finger pan changed `scrollY 259→584` with host log; pan-then-pinch changed `scrollY 584→831` and `scale 1.000→1.921` (late second-contact injection works).
- **Taps / right click / long press / taskbar**: native tap logged `touch gesture: tap (native touch)` and Chromium click count incremented (`C=1`); 2-finger tap logged `touch gesture: two-finger tap -> right click` and Chromium `contextmenu` fired (`X=1`); 700 ms stationary hold logged `touch gesture: long-press -> right click` and `contextmenu` fired (`X=2`); native tap on the tablet taskbar Start button opened Windows Start menu (screenshot verified; Esc closed).
- **Custom multi-finger**: 3-finger tap logged `touch gesture: three-finger tap -> search`; 3-finger swipe up logged `touch gesture: three-finger swipe up -> task view`; test page pointer counts stayed unchanged (no native touch leak).
- **Latency probe (temporary instrumentation, removed before final build)**: same-clock host control-receive→native injection **0.42–0.89 ms** (N=18: 12 single-pan + 6 two-pan, median ~0.59 ms). Clock-synced Android `onTouchEvent`→host injection approximate (ping offset jitter up to ±4 ms, one negative outlier): single-pan median ~2.2 ms (N=20, range -3.8–4.3 ms), tap median ~4.2 ms (N=13, 2.0–5.6 ms), two-pan median ~1.8 ms (N=8, 0.8–10.6 ms), pinch median ~1.6 ms (N=12, 1.3–3.9 ms). Old Nagle/delayed-ACK stall is removed by `TCP_NODELAY`.
- **Streaming unaffected**: final packaged host Display mode 1920x1200@120 NVENC HEVC: `sentFps 120.0`, `devFps 119.9–120.1`, **0 drops**, `inflight 5–6`, `E2E ~40.9–49.3 ms`; final log has no errors/exceptions and Android logcat has no `NetworkOnMainThreadException`/crashes.
- **Cleanup/final state**: temporary Android test harness, temp Brave test profile/window/processes, temp touch probe scripts/binaries, tablet `/sdcard/s67_*` screenshots and probe artifacts removed; packaged host running; tablet 0.4.9/versionCode 21 foreground; OpenCode window restored topmost/foreground (`1911,-9–3849,1137`), ChatGPT restored on laptop (`0,0–1920,1020`); cursor `3200,900`, clip `0,0–3840,1200`; registry `audioFxEnabled=1`, `audioFxProfile=8` (BASS BOOST), `audioFxValues=30,10,25,45,90`, `resolutionMode=0`, `syncMode=0`, `autoLiteMode=0`, `audioMuteBackup`/`immersiveBackup`/`islandTheme` absent, legacy `teleportHotkey=Ctrl+Alt+T` untouched.

### Notes
- No wire protocol layout change. Touch input uses documented Win32 APIs only (`CreateSyntheticPointerDevice`, `InjectSyntheticPointerInput`, `SendInput` for right-click/keyboard custom gestures); no hooks/game injection, root, package changes or system settings. Legacy wheel/edge engine remains available only as logged fallback.

## 2026-12-17 - Session 68 (Fix transient upside-down video flip on launch/reconnect)

### Request
- "why the hell do u flip the screen? whats this new bug huh?" (screen/video appeared upside down again; same user-visible symptom as Session 65).

### Root cause
- Android logcat on fresh launches showed `LimitlessGl: video transform: 1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0` (identity) on the first latched buffer, followed 1–3 ms later by the real Y-flip/crop matrix `..., -0.98519737, ..., 0.98601973, ...`.
- Session 65 refreshed `getTransformMatrix()` per buffer, but still **committed and drew** the transient identity matrix. That drew the desktop vertically flipped (one or more frames, longer if the second buffer was delayed) on every startup/reconnect where the first latch raced the decoder's async output queue.
- Verification while reproduced in Session 68: 3/3 consecutive app relaunches produced the identity first transform; each followed 1–3 ms later by the correct flip matrix.

### Implementation
- **`android/app/src/main/java/dev/limitless/app/ui/VideoGlView.kt`**:
  - Added `fetchedMatrix` staging buffer and `isUsableTransform(m)`: rejects non-finite/degenerate matrices and all-identity matrices.
  - `onDrawFrame` now fetches into `fetchedMatrix`; if unusable, it logs `LimitlessGl: deferred unready transform: ...` once, does **not** overwrite `stMatrix`, and does not set `hasFrame` until a usable transform arrives (so the first drawn frame already has the proper Y-flip/crop transform). If a valid frame was already displayed, an invalid transform is ignored and the previous upright frame/matrix stays on screen.
  - Safety fallback: if no usable transform ever arrives for 750 ms after the first release (hypothetical decoder that truly emits identity), accepts it so video does not stay permanently black; does not trigger on the normal transient (valid arrives in ~1–3 ms).
  - Valid transform logging retained (`video transform: ...` only when the usable matrix changes).
- **Version**: Android `0.4.10` / `versionCode 22`, host `kTabletAppVersionCode=22`, handshake `"0.4.10"` (7-byte copy including NUL); no protocol/wire format changes.
- Docs updated (`PROGRESS.md`, `BENCHMARKS.md`, `PIPELINE.md`, `ARCHITECTURE.md`, `README.md`, `protocol/protocol.md`).

### Verified
- **Reproduction/fix**: three consecutive `adb -s dd5697a0 shell am force-stop dev.limitless.app` + host auto-relaunch cycles (final/dev 0.4.10 APK) each logged:
  `LimitlessGl: deferred unready transform: 1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.0,0.0,1.0`
  then 1–3 ms later
  `LimitlessGl: video transform: 1.0,0.0,0.0,0.0,0.0,-0.98519737,0.0,0.0,0.0,0.0,1.0,0.0,0.0,0.98601973,0.0,1.0` — **no identity transform was ever logged as committed/drawn**.
- Screen recording of relaunch + final 2560x1600 tablet screencap shows upright desktop/OpenCode, no flipped frame; all 3 relaunch logs clean.
- **Package/build**: clean RelWithDebInfo host + Android `assembleDebug` + full `windows\package.ps1`; **`dist\Limitless.exe` 15,242,240 bytes (14.54 MB)** SHA-256 `105671991DD27C60730EBD227196C6A3ABB8E91EA72F79FD7BF1134CD8146A62`; **APK 3,432,446 bytes** (versionCode 22 / 0.4.10) SHA-256 `9e983185a8457bc68b6fdb26ed948c8c73ab19c95dd678605130d843850c75ad`; runtime extracted 12 files; device `base.apk`, runtime `limitless.apk` and built APK hashes all match; `dumpsys` versionCode=22 / versionName=0.4.10; packaged host PID 19732 running.
- **Streaming**: final packaged host Display 1920x1200@120 NVENC HEVC `sentFps 119.8–120.0`, `devFps 119.9–120.0`, **0 drops**, inflight 6, E2E ~49.7–50.0 ms at sample; no errors/exceptions.

### Final state
- Packaged `dist\Limitless.exe` PID 19732 running, tablet 0.4.10/versionCode 22, OpenCode foreground; temp relaunch video/screenshot/test artifacts removed; cursor/clip and registry left intact (`3200,900`, clip `0,0–3840,1200`, audio FX BASS BOOST values unchanged).

## 2026-12-17 - Session 69 (Fix double cursor while dragging windows from PC to tablet)

### Request
- "while dragging the window from pc to tablet, onto the tablet screen i can still see 2 cursors at a time".

### Root cause
- The tablet cursor overlay (GL cursor inside `VideoGlView`) is low-latency and normally the only cursor on the tablet because DXGI desktop capture of the VDD excludes the pointer.
- While Windows is in a native window move/size loop, however, DWM/IddCx composites the pointer into the captured VDD desktop surface itself (confirmed by host-overlay-disabled experiments: cursor absent in tablet capture when left button is up over the same title bar, present in the captured video while the left button is held on the title bar / dragging, and absent on client-area button hold). With the GL overlay still enabled, the tablet showed both the captured move-loop cursor and the host GL overlay cursor at slightly different positions during the drag.

### Implementation (`windows/src/app/limitless.cpp`)
- Added `foregroundWindowUsesCapturedCursor(pt, ldown)` using documented Win32 polling only (`GetForegroundWindow`, `GetWindowThreadProcessId`, `GetGUIThreadInfo` flags `GUI_INMOVESIZE` / `hwndMoveSize`, plus classic titlebar pending-drag detection via `hwndCapture` + `GetTitleBarInfo` rect while left button down). No hooks, no UIA, no new privileges.
- Cursor thread computes this only while connected, cursor shown, and pointer on tablet; when true it suppresses the GL cursor overlay (`visible=false` in `CursorState`) so only the captured video cursor remains, moving in lockstep with the dragged window. After the loop ends, overlay restoration is held for a 70 ms drain grace so already-captured frames containing the composited cursor clear the video pipeline before the GL cursor returns.
- Transition logs: `cursor: window move/size loop on tablet -> overlay suppressed (video cursor only)` / `cursor: window move/size loop ended -> overlay restored`.
- Version bump: Android `0.4.11` / `versionCode 23`, host `kTabletAppVersionCode=23`, handshake `"0.4.11"`; no wire protocol changes. Android code unchanged.

### Verified
- **Root-cause experiment (dev host overlay disabled via temporary source patch, reverted)**: tablet `screencap` with cursor over test WinForms window showed zero overlay/captured cursor with button up; one cursor embedded in captured video while left button held on titlebar (`GetGUIThreadInfo` shows `hwndCapture`, then `GUI_INMOVESIZE`/`hwndMoveSize` once dragging); no cursor in capture for client-area button hold with `SetCapture`.
- **Before fix (drag4 screen recording, 108 fps)**: dragging a temporary topmost `Limitless Drag Test` window from laptop (300,250) to tablet via relative mouse moves produced **two cursor arrows** on the tablet title bar from frame 172 onward (captured video cursor + GL overlay), confirmed in cropped frame 180 and multi-frame montage.
- **After fix (drag6/drag7 tests with final logic)**: host logged `cursor: window move/size loop on tablet -> overlay suppressed (video cursor only)` at drag start and `cursor: window move/size loop ended -> overlay restored` after release; 108 fps tablet screen-recording frames during the full drag (frames 140-280) show **a single cursor** on the title bar throughout (no second arrow), and hold/post-release 2560x1600 screenshots show one crisp cursor during the drag (captured video cursor) and one crisp cursor after release (GL overlay restored). Temporary test window/scripts/recordings removed.
- **Package/build**: clean RelWithDebInfo host, Android `assembleDebug`, full `windows\package.ps1`; **`dist\Limitless.exe` 15,243,264 bytes (14.54 MB)** SHA-256 `CAE4A6912A4D27B008C3AFA95F8122D88B0D8AB5F14A68146D5E78D218B4DE48`; **APK 3,432,446 bytes** (versionCode 23 / 0.4.11) SHA-256 `cc43b43b558df5fa5cc0933ba530c45f41c0cf183938d2eaeb11829e416b7459`; runtime extracted 12 files; device `base.apk`, runtime `limitless.apk`, built APK hashes all match; `dumpsys` versionCode=23 / versionName=0.4.11; packaged host PID 17988 running.
- **Streaming**: final packaged host Display 1920x1200@120 NVENC HEVC `sentFps 119.7-119.9`, `devFps 119.9-120.1`, **0 drops**, inflight 5, E2E ~35.8-42.4 ms at sampled stats; no errors/exceptions.

### Final state
- Packaged `dist\Limitless.exe` (PID 17988) running, tablet 0.4.11/versionCode 23, Display streaming ~120 fps / 0 drops; temp drag test window/scripts/recordings/screenshots removed; cursor `3200,900`, clip `0,0-3840,1200`; registry audio FX BASS BOOST values and other settings unchanged; OpenCode foreground restored.
