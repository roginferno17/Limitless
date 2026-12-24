# SECURITY.md

## Scope & trust model

Limitless connects a Windows host to one physically attached Android tablet over USB (ADB tunnel only).
It runs no cloud services, no accounts, no telemetry uploads, no internet dependency.

## Guarantees

1. **Loopback only**: all Limitless sockets bind `127.0.0.1`; remote access is impossible except through the
   local ADB daemon tunnel over the USB cable. No UPnP, no LAN broadcast, no Wi-Fi transport in v1.
   Channels: video 44001, control 44002, telemetry 44003, audio 44004, camera 44005 (host-initiated only).
2. **Device guard**: every ADB invocation goes through `windows/src/adb/device_guard` which hard-codes
   serial `dd5697a0` and verifies `ro.product.model=21051182G`, `ro.product.device=nabu`; refuses anything else.
   The Samsung S23 is never a valid target.
3. **Session token**: the Windows host generates a random 32-bit token per launch, passes it via
   `am start --ei token`, and every socket handshake must present it. Mismatch → connection closed.
4. **Control RPC whitelist**: the tablet can only invoke the enumerated Control Deck operations with typed JSON
   arguments (length-limited, parsed, validated; flat objects, strict types, extra/duplicate keys rejected). Session 39
   added: `set_volume {"level":0..100}`, `set_mute {"muted":bool}`, `set_app_volume {"pid":int,"level":0..100}`,
   `set_app_mute {"pid":int,"muted":bool}` (Core Audio `IAudioEndpointVolume` / `ISimpleAudioVolume` only; live
   volume control, no capture/recording), `window_teleport {}` (moves the focused app window to the other display using
   documented `GetWindowPlacement`/`SetWindowPlacement` and non-destructive fallback, preserving state/foreground; no
   input injection, other windows/cursor/Display Lock untouched) and `immersive {}` (shows/hides only the
   `Shell_SecondaryTrayWnd` secondary taskbar on the Tablet/VDD monitor; restored on off/disconnect/control loss/host
   exit). There is **no** generic shell/command execution RPC.
   Hotkeys are sent as `SendInput` virtual-key combos from a fixed allowlist (modifier + single key). Global hotkeys
   registered by the host: Display Lock (`Ctrl+Alt+L` configurable via `HKCU\Software\Limitless\displayLockKey`,
   `Ctrl+[`, `Ctrl+]`) and Window Teleport (`Ctrl+Alt+T` configurable via `HKCU\Software\Limitless\teleportHotkey` with
   safe fallbacks); all use `RegisterHotKey` or documented `GetAsyncKeyState` polling, never a keyboard hook.
5. **No code injection** into games or other processes; no DLL loading into foreign processes; no kernel driver
   of our own. Hooks used by Island live only inside our process and only while Island is expanded (plus the paired
   right-button release immediately after a right-click dismiss; the hook is removed on release/disconnect/exit);
   right-button down/up/dblclk inside the expanded panel are swallowed and sent only as the schema-fixed `IslandDismiss`
   control message, never reaching background windows as a context click. Left-button down inside the expanded panel is
   swallowed/forwarded as schema-fixed Island pointer events and its release is captured even outside the panel so
   slider drags cannot stick; wheel notches over the panel are swallowed and forwarded as the schema-fixed `IslandScroll`
   message (type 19); cursor movement drives slider drag via the normal cursor stream. Display Lock uses
   documented `ClipCursor` + global `RegisterHotKey` combos (default Ctrl+Alt+L toggle/unlock, configurable via registry;
   Ctrl+[ toggles Laptop; Ctrl+] toggles Tablet) and detects the `[ + ]` current-display toggle chord via documented
   `GetAsyncKeyState` polling in the existing 4 ms cursor thread (no keyboard hook).
   Per-display app placement uses documented Win32 polling/window-placement APIs (`GetAsyncKeyState`, `EnumWindows`,
   `GetWindowRect`, `SetWindowPos`/`SetWindowPlacement`) plus a read-only UI Automation (`IUIAutomation`) descendant
   query of the shell taskbar window (`Shell_TrayWnd`/`Shell_SecondaryTrayWnd`) to identify the clicked taskbar button;
   it adds no hooks or injection, runs at the host's own integrity, and cannot move elevated windows (Windows UIPI) —
   those stay OS-placed and the failure is logged. Escape-key cancellation for overlay dismissals uses the existing
   4 ms cursor thread's documented `GetAsyncKeyState` polling (including the pressed-since-last-poll bit; no keyboard
   hook).
   Display-centered Win+D likewise uses only documented polling/window APIs: a dedicated 2 ms `GetAsyncKeyState`
   watcher (no keyboard hook; plain Win+D only) captures the cursor display and pre-press foreground per press, and
   top-level enumeration/placement uses `EnumWindows`, `GetWindowPlacement`/`SetWindowPlacement`,
   `ShowWindow`/`ShowWindowAsync`, and `AttachThreadInput`/`BringWindowToTop` at normal host integrity. It maintains a
   per-display hidden state: the active display hides/restores its own windows, every other display is restored to its
   pre-press iconic/zoomed/bounds state without activation, geometry is re-verified while the shell wave settles, and
   saved hidden windows restore on graceful host exit. It never injects input or bypasses UIPI (elevated windows
   protected from restore remain minimized and are logged as `WARNING nonActiveLeftMinimized=...`).
   Tablet audio (`audio_to_tablet`) uses documented WASAPI loopback on the current default render endpoint; while
   active the host mutes that endpoint plus any other active Bluetooth render endpoints it detects via standard MMDevice
   property enumeration (to override Bluetooth audio), and restores all original mute states on toggle-off, connection
   loss, exit, or next startup after a crash (`audioMuteBackup`, semicolon-separated endpoint list). On the tablet,
   `AudioServer` requests standard media audio focus, routes the track to the built-in speaker via standard
   `AudioTrack.setPreferredDevice`, and, only if `STREAM_MUSIC` is muted or at volume 0, temporarily unmutes/raises
   media volume to 60% of max so the route is audible; the original volume/mute state is restored when the route ends
   unless the user changed it. No audio is recorded or persisted.
   Tablet brightness control is device-local: the Limitless fullscreen Activity sets its own window's
   `LayoutParams.screenBrightness` (5-100%) directly from the Island/Deck slider and persists the chosen percent in
   its private SharedPreferences; it requires no `WRITE_SETTINGS` permission and never modifies system settings.
   Tablet audio master/session volume and mute use only documented Core Audio COM interfaces; no audio is recorded.
   Immersive mode only toggles visibility of the secondary-display taskbar window on the Tablet/VDD monitor and
   restores it on off/disconnect/control loss/host exit; no shell commands or registry changes are involved.
   Tablet touch injection is strictly scoped to the Tablet/VDD display: the host maps to virtual-screen pixels, rejects
   any point not confirmed to be on the VDD/Tablet monitor (`MonitorFromPoint`, fail closed), and never targets the
   Laptop/other displays. When Display Lock targets another display, the host does not move, unclip, or click the mouse
   cursor at all; it sends synthetic pointer contacts (`CreateSyntheticPointerDevice`/`InjectSyntheticPointerInput`,
   documented Win32 APIs) to the Tablet/VDD coordinates so touches still act on the tablet's displayed desktop, while the
   4 ms lock watchdog restores the cursor to its last in-lock position and re-applies `ClipCursor`. Touch input can never
   unlock, switch, or otherwise change Display Lock; active injection is released on UP/CANCEL and any lock change.
   Camera override (`camera_override`) uses the tablet's own front camera with Android runtime CAMERA permission; video
   frames are live-only, passed through a local ProgramData file-backed mapping readable only by LOCAL SERVICE / SYSTEM /
   local users, and deleted when override stops (nothing recorded/persisted). The Windows 11 Media Foundation virtual
   camera source is a user-mode COM DLL registered under HKLM CLSID `{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}` (no kernel
   driver, no driver-signature changes); it is loaded by the Frame Server. The elevated helper `limitless_camtool.exe`
   (UAC) copies/registers that DLL and temporarily disables/re-enables laptop Camera-class PnP devices only while override
   is active; disabled instance IDs are backed up in `HKCU\Software\Limitless\cameraDisabledBackup` and restored on
   toggle-off, disconnect, host exit, and next startup after a crash. A middle click/UAC prompt may be shown for the
   elevated helper; normal host operation remains non-admin.
6. **Signed driver only**: Virtual Display Driver (release-signed). Secure Boot, driver signature enforcement,
   HVCI, Defender stay enabled. No test-signing. No self-signed kernel driver.
7. **No rooting / bootloader / ADB auth bypass / lock-screen bypass.**
8. **Approvals**: installing the VDD driver, APK, optional telemetry helper/OBS integration are user-approved
   (see AGENTS.md). Any additional permanent change requires fresh approval.
9. **Failsafes**: Camera override restores laptop camera PnP state on toggle-off/disconnect/control-loss/host exit and on startup after a forced kill (`cameraDisabledBackup`). Display Lock clip is released on unlock hotkey, host app exit, or if the locked display is removed
   (persists across stream/mode/disconnect by design); windows hidden by the Win+D per-display state are restored on
   graceful host exit; mouse hooks are released on island collapse/disconnect/host exit
   (the Island works in every mode, including native modes with the video stream stopped);
   injected buttons/contacts are released when capture ends, a held button is detected, or Display Lock target changes/releases.
10. **Least privilege**: normal operation without admin. Admin/UAC is requested only for the one-time VDD
    install/uninstall, optional ASUS ACPI / PresentMon helper features, and camera override's temporary laptop-webcam
    PnP toggle / virtual-camera COM registration by `limitless_camtool.exe` (clearly signaled).
11. **Third-party**: all reused code is license-compatible and listed in THIRD_PARTY_NOTICES.md; GPL projects
    (Sunshine/Moonlight) are architectural references only — no code copied.
12. **Logging**: logs stay local in `%APPDATA%\Limitless\logs`; no secrets are written; session tokens are
    ephemeral and never logged in full.
13. **Single-file exe payload**: Release `Limitless.exe` embeds fonts, Android platform-tools `adb.exe` +
    `AdbWinApi.dll` + `AdbWinUsbApi.dll`, our APK, our camera helper/DLL and adb's Apache-2.0 NOTICE as RCDATA
    resources; startup extracts them to `%LOCALAPPDATA%\Limitless\runtime` (stamp-checked). Auto-launch only runs the
    existing guarded `-s dd5697a0` device checks, and auto-install/update uses `adb -s dd5697a0 install -r` solely for
    our own `dev.limitless.app` package (versionCode compared) from the embedded APK; no other package is touched and
    no shell command is constructed from tablet input. `--no-autolaunch` disables auto-connect for debugging.

## Threat notes

- A malicious local process already running at the same user level could open the loopback ports; the session
  token blocks unauthenticated connections, and the RPC whitelist limits impact to the enumerated PC controls.
- The tablet is assumed trusted (developer device, USB debugging authorized by the owner).
- `adb.exe` from Android platform-tools is used with explicit serial on every command; our process never runs
  `adb kill-server` while the S23 tethering session depends on it (reconnect uses `adb reconnect offline`/forward refresh).

14. **Native-mode pointer forwarding**: the host's existing polling thread forwards left-click/drag `Touch`
    packets to the tablet's own native Control Deck UI only while the tablet is in the Control Deck mode
    (stream stopped), the Island is collapsed, and the PC cursor is inside the confirmed Tablet/VDD display
    rectangle; coordinates are clamped to that display, clicks on the laptop/other displays are untouched, and no
    new hook is installed (the existing `WH_MOUSE_LL` hook remains scoped to the expanded Island and now also
    forwards move events during captured Island slider drags). `DashboardView.remoteTouch` only synthesizes
    `MotionEvent`s into our own view hierarchy.

15. **Media session (SMTC)**: the host reads now-playing metadata from the current Windows media session via
    `winrt::Windows::Media::Control` (`GlobalSystemMediaTransportControlsSessionManager`) read-only; metadata is sent in
    telemetry and never logs media content to files. `media_seek` validates a single non-negative `positionMs`
    (<= 604800000 ms, flat JSON only) and calls `TryChangePlaybackPositionAsync` on the current session (returning
    `media seek unavailable` when no session/seek support); `media` keeps using `SendInput` media keys.

16. **Keybind editor**: the host Settings screen only records shortcuts while open in its own top-level window
    (no keyboard hook; Win32 `WM_KEYDOWN`/`WM_SYSKEYDOWN` and `GetAsyncKeyState` modifier checks), validates and
    rejects duplicates/invalid unmodified keys, re-registers native `RegisterHotKey` bindings with rollback on busy
    conflicts, and persists normalized strings under `HKCU\Software\Limitless`. No new privileges or network access.

17. **System tray / start on startup**: the tray icon and popup menu use the documented `Shell_NotifyIconW` /
    `TrackPopupMenu` Win32 APIs; all menu actions run in-process (no shell commands, no elevation). "Start on startup"
    only reads/writes/deletes the per-user `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\Limitless` string
    value containing the current exe path; it is off by default and toggling it off removes the value. Closing the window
    only hides it to the tray; stream/control sockets and global hotkeys stay active until Exit, Windows shutdown, or an
    explicit Stop Stream.

18. **USB2 Auto Lite mode**: host DXGI adapter/output enumeration is read-only and used only to decide whether the
    capture/VDD output is on a discrete GPU; the setting is a single per-user DWORD
    `HKCU\Software\Limitless\autoLiteMode` (default ON). Switching modes uses the same documented
    `ChangeDisplaySettingsEx` VDD control as Power Sync/Resolution (1920x1200@60 simple mode only); the VDD settings
    config (`driver/limitless_vdd_settings.xml`, installed to `C:\VirtualDisplayDriver\vdd_settings.xml`) keeps the
    1920x1200@60 mode under the existing signed-driver approval (no driver binary/signature, Secure Boot, HVCI or
    Defender changes). Encoding uses the installed Intel Quick Sync Video H.264 Encoder MFT (hardware iGPU) via Media
    Foundation; if it is unavailable, the Microsoft H.264 Encoder MFT software fallback is explicitly surfaced in
    logs, host status/UI and telemetry (`SOFTWARE H264 FALLBACK`) - never silent. Streaming stays on the same
    localhost/ADB-forward channels; no new listener or privilege.

19. **Immersive work-area expansion**: Immersive Mode uses documented Win32 APIs only (`ShowWindow` on the
    secondary taskbar, `SystemParametersInfoW(SPI_SETWORKAREA)` scoped to the Tablet/VDD monitor, and padding-preserving
    `SetWindowPos` on maximized windows of that monitor). It never persists work-area changes to the registry/system
    settings (`SPIF_UPDATEINIFILE` and `SPIF_SENDCHANGE` are not used for expansion); the original work rectangle is
    stored per-user in `HKCU\Software\Limitless\immersiveBackup` while active and restored/deleted on toggle-off,
    disconnect, control loss, host exit or next-startup crash recovery. Primary taskbar, other displays and cursor are
    untouched.

20. **Session 65 process-loopback audio + focused-tablet z-order**: the TABLET AUDIO route uses Windows process
    loopback (`ActivateAudioInterfaceAsync` / `VIRTUAL_AUDIO_DEVICE_PROCESS_LOOPBACK`, exclude only the Limitless
    process tree) to capture shared-mode system audio upstream of the endpoint mute; it only mutes/restores the
    current default render endpoint and active Bluetooth render endpoints via documented `IAudioEndpointVolume`
    (backed up in `HKCU\Software\Limitless\audioMuteBackup`, restored on stop/disconnect/exit/crash recovery). To
    keep a focused app visible on the Tablet when a pinned `WS_EX_TOPMOST` app overlaps it, the cursor thread polls
    documented `GetForegroundWindow`/`GetWindowRect`/`GetWindowLongPtr` state and temporarily promotes only the
    focused foreground window with `SetWindowPos(HWND_TOPMOST, SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOOWNERZORDER)`,
    restoring `HWND_NOTOPMOST` on focus loss, moving off the Tablet, minimize, mode disconnect or host exit (no new
    hooks, no UIA, no shell injection, no privilege changes); other apps' topmost state is never left modified.

21. **Session 67 native touch + latency path**: tablet touch contacts are injected only on the confirmed Tablet/VDD
    display via documented `CreateSyntheticPointerDevice(PT_TOUCH, 10, POINTER_FEEDBACK_NONE)` +
    `InjectSyntheticPointerInput` (no hooks/game injection); off-target/unmapped contacts fail closed, and
    UP/CANCEL/lock/display/mode/stream/Island changes release active injected contacts. Synthetic mouse right-clicks
    (500 ms long-press, two-finger tap) remain queued `SetCursorPos`+`SendInput` at the touch point with the existing
    settle/hold and Island-hook `LLMHF_INJECTED` bypass; custom 3/4-finger gestures send documented key combos
    (`Win+Tab`, `Win+D`, `Alt+Tab`, `Win+S`, `Win+Ctrl+Right/Left`, `Win+N`). The fallback legacy wheel engine is used
    only after a logged `CreateSyntheticPointerDevice` failure. `TCP_NODELAY` is set on the tablet's loopback control
    socket (and already on the host client) to avoid Nagle/delayed-ACK stalls; Android `requestUnbufferedDispatch`
    changes gesture batching only. No new listeners, privileges, hooks, package changes or system settings are
    introduced.
