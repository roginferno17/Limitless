// Limitless --- Windows host application (v0.2 MVP: native launcher UI, ADB guard/launch,
// DXGI Desktop Duplication capture (primary display mirrored into 1920x1200@120 with letterbox),
// Intel Quick Sync HEVC / H.264 encode, Limitless v1 transport,
// control channel (touch->mouse, cursor sync, Island click interception, Control Deck RPCs),
// telemetry channel (stream stats, foreground app, audio mixer, display lock) and native Direct2D UI.
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <windowsx.h>
#include <knownfolders.h>
#include <d3d11.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <d2d1.h>
#include <dwrite.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <sddl.h>
#include <powrprof.h>
#include <cfgmgr32.h>
#include <winhttp.h>
#include <oleauto.h>
#include <mfapi.h>
#include <d3d10.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <codecapi.h>
#include <strmif.h>
#include <mfvirtualcamera.h>
#include <mferror.h>
#include <initguid.h>
#include <wincodec.h>
#include <winver.h>
#include <mmsystem.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audioclientactivationparams.h>
#include <audiopolicy.h>
#include <endpointvolume.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmreg.h>
#include <ksmedia.h>
#include <wrl/client.h>
#include <wrl/implements.h>

#include "vcam/cam_shared.h"
#include "audio_fx.h"


#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <condition_variable>
#include <deque>
#include <list>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>

#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "version.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "powrprof.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "uuid.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(lib, "windowsapp.lib")

using Microsoft::WRL::ComPtr;


// The app is one program built from these parts. Each uses what the ones above it define, so the
// order matters.
#include "host/core.inl"
#include "host/modes.inl"
#include "host/display_lock.inl"
#include "host/device.inl"
#include "host/audio.inl"
#include "host/camera.inl"
#include "host/touch.inl"
#include "host/island_mouse.inl"
#include "host/tablet_windows.inl"
#include "host/tablet_screen.inl"
#include "host/taskbar_taps.inl"
#include "host/control.inl"
#include "host/capture.inl"
#include "host/cursor.inl"
#include "host/encoder.inl"
#include "host/stream.inl"
#include "host/music.inl"
#include "host/telemetry.inl"
#include "host/connection.inl"
#include "host/settings_ui.inl"
#include "host/main_ui.inl"

// ============================================================================ system tray / window lifecycle
static bool addTrayIcon(HWND hwnd) {
    if (!hwnd) return false;
    if (g_trayAdded) return true;
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof(nid);
    nid.hWnd = hwnd;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_TRAYICON;
    nid.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
    if (!nid.hIcon) nid.hIcon = LoadIconW(nullptr, reinterpret_cast<LPCWSTR>(IDI_APPLICATION));
    wcscpy_s(nid.szTip, L"Limitless - Expand beyond the limits");
    if (Shell_NotifyIconW(NIM_ADD, &nid)) {
        g_nid = nid;
        g_trayAdded = true;
        llog("tray: icon added");
        return true;
    }
    llog("tray: failed to add icon err=" + std::to_string(GetLastError()));
    return false;
}

static void removeTrayIcon() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
        llog("tray: icon removed");
    }
}

static void showMainWindow(HWND hwnd) {
    if (!hwnd) return;
    if (IsIconic(hwnd)) ShowWindow(hwnd, SW_RESTORE);
    else ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    InvalidateRect(hwnd, nullptr, FALSE);
}

static void hideToTray(HWND hwnd) {
    if (!hwnd) return;
    ShowWindow(hwnd, SW_HIDE);
    llog("window: closed to system tray");
}

static bool startupRegistryEnabled() {
    wchar_t buf[1024] = {};
    DWORD sz = sizeof(buf), type = 0;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless",
                        RRF_RT_REG_SZ, &type, buf, &sz) == ERROR_SUCCESS;
}

static bool setStartupRegistry(bool enable, std::string& err) {
    if (!enable) {
        LONG rc = RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless");
        if (rc != ERROR_SUCCESS && rc != ERROR_FILE_NOT_FOUND) {
            err = "failed to remove startup entry (err=" + std::to_string(rc) + ")";
            return false;
        }
        llog("startup: disabled");
        return true;
    }
    wchar_t exe[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)(sizeof(exe) / sizeof(exe[0]) - 1));
    if (n == 0) { err = "could not resolve executable path"; return false; }
    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\"";
    LONG rc = RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", L"Limitless",
                              REG_SZ, cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    if (rc != ERROR_SUCCESS) {
        err = "failed to write startup entry (err=" + std::to_string(rc) + ")";
        return false;
    }
    llog("startup: enabled -> " + wideToUtf8Small(cmd.c_str()));
    return true;
}

static void trayPrimaryAction() {
    if (g_app.launchBusy.load()) return;
    if (g_app.streaming.load()) {
        g_autoLaunchDesired.store(false);
        g_lastLaunchFailed.store(false);
        disconnectAll();
        if (displayLockActive() && displayLockKind() == 2) releaseDisplayLock("disconnect");
        retireTabletScreen("disconnected");
        setStatus("Stopped. Press Launch to reconnect.");
    } else {
        g_autoLaunchDesired.store(true);
        g_lastLaunchFailed.store(false);
        beginLaunchAsync();
    }
}

static void traySwitchMode(HWND hwnd, int mode) {
    if (!g_app.connected.load()) return;
    uint8_t payload[4] = {(uint8_t)mode, 0, 0, 0};
    sendCtrl(2, payload, 4);
    int old = g_app.mode.exchange(mode);
    if (old != mode) {
        if (mode == 2) {
            setStatus("Tablet in Control Deck mode (native UI)");
            sendStreamMode();
        }
        g_wantStreaming.store(mode == 0);
        PostMessageW(hwnd, WM_APP + 12, 0, 0);
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

enum TrayCommand {
    kTrayOpen = 1,
    kTrayPrimary = 2,
    kTrayDisplay = 3,
    kTrayDeck = 4,
    kTraySettings = 5,
    kTrayStartup = 6,
    kTrayExit = 7
};

static void handleTrayCommand(HWND hwnd, int cmd) {
    switch (cmd) {
        case kTrayOpen:
            showMainWindow(hwnd);
            break;
        case kTrayPrimary:
            trayPrimaryAction();
            break;
        case kTrayDisplay:
            traySwitchMode(hwnd, 0);
            break;
        case kTrayDeck:
            traySwitchMode(hwnd, 2);
            break;
        case kTraySettings:
            showMainWindow(hwnd);
            openSettingsScreen(hwnd);
            break;
        case kTrayStartup: {
            bool enable = !startupRegistryEnabled();
            std::string err;
            bool ok = setStartupRegistry(enable, err);
            if (ok) setStatus(enable ? "Start on startup: enabled" : "Start on startup: disabled");
            else setStatus("Start on startup failed", err);
            if (hwnd) InvalidateRect(hwnd, nullptr, FALSE);
            break;
        }
        case kTrayExit:
            g_exiting = true;
            if (hwnd) DestroyWindow(hwnd);
            break;
    }
}

static void showTrayMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    bool conn = g_app.connected.load();
    bool streaming = g_app.streaming.load();
    int mode = g_app.mode.load();
    AppendMenuW(menu, MF_STRING, kTrayOpen, L"Open Limitless");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayPrimary, streaming ? L"Stop Stream" : L"Launch");
    UINT modeBase = MF_STRING | (conn ? 0 : MF_GRAYED);
    AppendMenuW(menu, modeBase | ((conn && mode == 0) ? MF_CHECKED : 0), kTrayDisplay, L"Display");
    AppendMenuW(menu, modeBase | ((conn && mode == 2) ? MF_CHECKED : 0), kTrayDeck, L"Void");
    AppendMenuW(menu, MF_STRING, kTraySettings, L"Settings...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (startupRegistryEnabled() ? MF_CHECKED : 0), kTrayStartup, L"Start on startup");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kTrayExit, L"Exit");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    UINT picked = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (picked) handleTrayCommand(hwnd, (int)picked);
}

static void triggerKeybindAction(HWND hwnd, int kbIdx) {
    if (kbIdx == KB_LOCK_LAPTOP) {
        handleDisplayLockLaptopHotkey();
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (kbIdx == KB_LOCK_TABLET) {
        handleDisplayLockTabletHotkey();
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (kbIdx == KB_LOCK_CURSOR) {
        handleDisplayLockChordHotkey();
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

static UINT currentHeldMods() {
    UINT mods = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000) mods |= MOD_ALT;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) mods |= MOD_SHIFT;
    if ((GetAsyncKeyState(VK_LWIN) & 0x8000) || (GetAsyncKeyState(VK_RWIN) & 0x8000)) mods |= MOD_WIN;
    return mods;
}

static std::vector<UINT> collectHeldComboVks(UINT primaryVk) {
    std::vector<UINT> vks;
    static const UINT kExtraVks[] = {
        VK_MBUTTON, VK_XBUTTON1, VK_XBUTTON2, VK_RBUTTON, VK_LBUTTON,
        VK_OEM_4, VK_OEM_6, VK_OEM_3, VK_OEM_1, VK_OEM_7, VK_OEM_COMMA, VK_OEM_PERIOD, VK_OEM_2, VK_OEM_5, VK_OEM_MINUS, VK_OEM_PLUS,
        VK_SPACE, VK_TAB, VK_RETURN, VK_BACK, VK_CAPITAL, VK_INSERT, VK_DELETE, VK_HOME, VK_END, VK_PRIOR, VK_NEXT,
        VK_UP, VK_DOWN, VK_LEFT, VK_RIGHT
    };
    for (UINT k = '0'; k <= '9'; k++) if (k != primaryVk && (GetAsyncKeyState((int)k) & 0x8000)) vks.push_back(k);
    for (UINT k = 'A'; k <= 'Z'; k++) if (k != primaryVk && (GetAsyncKeyState((int)k) & 0x8000)) vks.push_back(k);
    for (UINT k = VK_F1; k <= VK_F24; k++) if (k != primaryVk && (GetAsyncKeyState((int)k) & 0x8000)) vks.push_back(k);
    for (UINT k : kExtraVks) if (k != primaryVk && (GetAsyncKeyState((int)k) & 0x8000)) vks.push_back(k);
    if (primaryVk) vks.push_back(primaryVk);
    return vks;
}

static bool commitCapturedInput(HWND hwnd, UINT primaryVk) {
    if (g_captureKb < 0) return false;
    UINT mods = currentHeldMods();
    std::vector<UINT> vks = collectHeldComboVks(primaryVk);
    KeybindParsed kp;
    if (!formatKeybindCombo(mods, vks, kp)) {
        g_settingsMsg = "NEEDS MODIFIER, F-KEY, MOUSE4/5, MIDDLE CLICK, OR 2+ KEY CHORD (ESC CANCELS)";
        g_settingsMsgOk = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return true;
    }
    for (int j = 0; j < KB_COUNT; j++) {
        if (j == g_captureKb) continue;
        KeybindParsed jp;
        if (parseKeybindSpec(g_kbDraft[j], jp) && jp.norm == kp.norm) {
            g_settingsMsg = "DUPLICATE SHORTCUT: " + kp.norm;
            g_settingsMsgOk = false;
            InvalidateRect(hwnd, nullptr, FALSE);
            return true;
        }
    }
    const int kbIdx = g_captureKb;
    const std::string prevSpec = g_kbDraft[kbIdx];
    g_kbDraft[kbIdx] = kp.norm;
    g_captureKb = -1;
    std::string err;
    if (commitKeybindDrafts(hwnd, err)) {
        g_settingsMsg.clear();
        g_settingsMsgOk = true;
    } else {
        g_kbDraft[kbIdx] = prevSpec;
        g_settingsMsg = err;
        g_settingsMsgOk = false;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
    return true;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g_showSettings && g_captureKb >= 0) {
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
            UINT vk = (UINT)wp;
            if (vk == VK_ESCAPE) {
                g_captureKb = -1;
                g_settingsMsg.clear();
                g_settingsMsgOk = true;
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (isModifierVk(vk)) return 0; // wait for non-modifier key or mouse click
            commitCapturedInput(hwnd, vk);
            return 0;
        }
        if (msg == WM_MBUTTONDOWN) { commitCapturedInput(hwnd, VK_MBUTTON); return 0; }
        if (msg == WM_XBUTTONDOWN) {
            UINT xvk = (GET_XBUTTON_WPARAM(wp) == XBUTTON2) ? VK_XBUTTON2 : VK_XBUTTON1;
            commitCapturedInput(hwnd, xvk);
            return 0;
        }
        if (msg == WM_RBUTTONDOWN) { commitCapturedInput(hwnd, VK_RBUTTON); return 0; }
        if (msg == WM_RBUTTONUP || msg == WM_MBUTTONUP || msg == WM_XBUTTONUP) return 0;
        if (msg == WM_LBUTTONDOWN) {
            if (currentHeldMods() != 0 || collectHeldComboVks(0).size() > 0) {
                commitCapturedInput(hwnd, VK_LBUTTON);
                return 0;
            }
        }
    }
    if (g_showSettings && g_captureKb >= 0 && (msg == WM_CHAR || msg == WM_SYSCHAR || msg == WM_DEADCHAR)) return 0;
    if (g_showSettings && msg == WM_SYSCHAR) return 0; // no system-menu beep after capturing an Alt+key shortcut
    if (g_msgTaskbarCreated && msg == g_msgTaskbarCreated) {
        // Explorer restarted: re-create the tray icon.
        g_trayAdded = false;
        addTrayIcon(hwnd);
        return 0;
    }
    switch (msg) {
        case WM_CLOSE:
            if (g_exiting) {
                DestroyWindow(hwnd);
                return 0;
            }
            hideToTray(hwnd);
            return 0;
        case WM_QUERYENDSESSION:
            return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                g_exiting = true;
                DestroyWindow(hwnd);
            }
            return 0;
        case WM_TRAYICON:
            if (lp == WM_LBUTTONUP || lp == WM_LBUTTONDBLCLK) {
                showMainWindow(hwnd);
            } else if (lp == WM_RBUTTONUP || lp == WM_CONTEXTMENU) {
                showTrayMenu(hwnd);
            }
            return 0;
        case WM_KILLFOCUS:
            if (g_captureKb >= 0) {
                g_captureKb = -1;
                g_settingsMsg = "RECORDING CANCELLED";
                g_settingsMsgOk = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SIZE: {
            if (g_rt && wp != SIZE_MINIMIZED) {
                g_rt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            if (!g_rt) {
                RECT rc;
                GetClientRect(hwnd, &rc);
                D2D1_SIZE_U size = D2D1::SizeU(rc.right - rc.left, rc.bottom - rc.top);
                g_d2dFactory->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f), D2D1::HwndRenderTargetProperties(hwnd, size), &g_rt);
            }
            uiRender();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            int hot = uiHitButton((float)GET_X_LPARAM(lp), (float)GET_Y_LPARAM(lp));
            if (hot != g_hotButton) {
                g_hotButton = hot;
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            if (g_hotButton != -1) {
                g_hotButton = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT) {
                SetCursor(LoadCursor(nullptr, g_hotButton >= 0 ? IDC_HAND : IDC_ARROW));
                return TRUE;
            }
            break;
        case WM_APP + 24: // polled macro / mouse-button keybind
            if (g_captureKb < 0 && wp < (WPARAM)KB_COUNT) triggerKeybindAction(hwnd, (int)wp);
            return 0;
        case WM_HOTKEY:
            for (int i = 0; i < KB_COUNT; i++) {
                if ((WPARAM)kKeybindDefs[i].id == wp) {
                    triggerKeybindAction(hwnd, i);
                    break;
                }
            }
            return 0;
        case WM_DISPLAYCHANGE:
            displayLockHandleDisplayChange();
            if (!g_inDisplayTransition) {
                detectVddDisplay();
                if (g_immersive.load()) immersiveEnforce("display change");
                // Sleep or a newly plugged monitor makes Windows load its saved layout, which has no tablet.
                if (g_app.connected.load() && !tabletScreenOn()) SetTimer(hwnd, 3, 2000, nullptr);
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_LBUTTONDOWN: {
            int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp);
            for (auto& b : g_buttons) {
                if (b.enabled && x >= b.rect.left && x <= b.rect.right && y >= b.rect.top && y <= b.rect.bottom) {
                    int id = b.id;
                    if (id == kBtnSettings) {
                        openSettingsScreen(hwnd);
                    } else if (id == kBtnSettingsBack) {
                        g_showSettings = false;
                        g_captureKb = -1;
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                        g_hotButton = -1;
                    } else if (id == kBtnSettingsReset) {
                        for (int i = 0; i < KB_COUNT; i++) g_kbDraft[i] = kKeybindDefs[i].def;
                        g_captureKb = -1;
                        bool havePictures = hasCustomOverlayImage();
                        for (int ci = 0; ci < 5; ci++) havePictures = havePictures || hasCustomPillImage(ci);
                        if (havePictures &&
                            MessageBoxW(hwnd, L"Settings will go back to their defaults.\n\nDelete your custom Island pictures too?",
                                        L"Limitless", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES) {
                            for (int ci = 0; ci < 5; ci++) clearPillImage(ci);
                            clearIslandOverlay();
                        }
                        g_tabletSide.store(0);
                        saveTabletSide(0);
                        vddApplySidePosition(false);
                        syncGeometryFromVdd();
                        std::string err;
                        if (commitKeybindDrafts(hwnd, err)) {
                            g_settingsMsg.clear();
                            g_settingsMsgOk = true;
                        } else {
                            g_settingsMsg = err;
                            g_settingsMsgOk = false;
                        }
                    } else if (id == kBtnTabletSideLeft || id == kBtnTabletSideRight) {
                        int side = (id == kBtnTabletSideLeft) ? 1 : 0;
                        g_tabletSide.store(side);
                        saveTabletSide(side);
                        g_captureKb = -1;
                        vddApplySidePosition(side == 1);
                        syncGeometryFromVdd();
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                    } else if (id == kBtnIslandStyleDynamic || id == kBtnIslandStyleLimitless) {
                        int st = (id == kBtnIslandStyleLimitless) ? 1 : 0;
                        g_islandStyle.store(st);
                        saveIslandStyle(st);
                        g_captureKb = -1;
                        if (g_app.connected.load()) sendIslandConfig();
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                    } else if (id == kBtnIslandOverlay) {
                        g_captureKb = -1;
                        wchar_t fileBuf[1024] = {};
                        OPENFILENAMEW ofn{sizeof(ofn)};
                        ofn.hwndOwner = hwnd;
                        ofn.lpstrFilter = L"All Images\0*.png;*.jpg;*.jpeg;*.jfif;*.jpe;*.webp;*.bmp;*.dib;*.gif;*.tif;*.tiff;*.heic;*.heif;*.avif;*.ico;*.jxr;*.wdp;*.dng;*.raw\0All Files (*.*)\0*.*\0";
                        ofn.lpstrFile = fileBuf;
                        ofn.nMaxFile = 1024;
                        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                        if (GetOpenFileNameW(&ofn)) {
                            openOverlayPlacerDialog(hwnd, fileBuf);
                        }
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                    } else if (id == kBtnPill1 || id == kBtnPill2 || id == kBtnAct1 || id == kBtnAct2 || id == kBtnAct3) {
                        int idx = 0;
                        if (id == kBtnPill2) idx = 1;
                        else if (id == kBtnAct1) idx = 2;
                        else if (id == kBtnAct2) idx = 3;
                        else if (id == kBtnAct3) idx = 4;
                        g_captureKb = -1;
                        wchar_t fileBuf[1024] = {};
                        OPENFILENAMEW ofn{sizeof(ofn)};
                        ofn.hwndOwner = hwnd;
                        ofn.lpstrFilter = L"All Images\0*.png;*.jpg;*.jpeg;*.jfif;*.jpe;*.webp;*.bmp;*.dib;*.gif;*.tif;*.tiff;*.heic;*.heif;*.avif;*.ico;*.jxr;*.wdp;*.dng;*.raw\0All Files (*.*)\0*.*\0";
                        ofn.lpstrFile = fileBuf;
                        ofn.nMaxFile = 1024;
                        ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
                        if (GetOpenFileNameW(&ofn)) {
                            openPillCropDialog(hwnd, idx, fileBuf);
                        }
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                    } else if (id >= kBtnKeybindFirst && id < kBtnKeybindFirst + KB_COUNT) {
                        g_captureKb = id - kBtnKeybindFirst;
                        g_settingsMsg.clear();
                        g_settingsMsgOk = true;
                        SetFocus(hwnd);
                    } else if (id == 1) {
                        static ULONGLONG lastPrimaryClick = 0;
                        ULONGLONG nowTick = GetTickCount64();
                        if (nowTick - lastPrimaryClick >= 600) {
                            if (g_app.launchBusy.load()) {
                                // launch in progress: ignore extra clicks
                            } else if (g_app.streaming.load()) {
                                g_autoLaunchDesired.store(false);
                                g_lastLaunchFailed.store(false);
                                disconnectAll();
                                if (displayLockActive() && displayLockKind() == 2) releaseDisplayLock("disconnect");
                                retireTabletScreen("disconnected");
                                setStatus("Stopped. Press Launch to reconnect.");
                            } else {
                                g_autoLaunchDesired.store(true);
                                g_lastLaunchFailed.store(false);
                                beginLaunchAsync();
                            }
                            lastPrimaryClick = GetTickCount64();
                        }
                    } else if (id == 20 || id == 22) {
                        int mode = (id == 22) ? 2 : 0;
                        if (g_app.connected.load()) {
                            uint8_t payload[4] = {(uint8_t)mode, 0, 0, 0};
                            sendCtrl(2, payload, 4);
                            int old = g_app.mode.exchange(mode);
                            if (old != mode) {
                                if (mode == 2) setStatus("Tablet in Control Deck mode (native UI)");
                                g_wantStreaming.store(mode == 0);
                                PostMessageW(hwnd, WM_APP + 12, 0, 0);
                            }
                        }
                    } else if (id >= 40 && id <= 44) {
                        const int rates[5] = {25, 40, 60, 80, 120};
                        g_app.bitrateMbps.store(rates[id - 40]);
                        saveBitrateMbps(rates[id - 40]);
                    } else if (id == 60 || id == 61) {
                        g_lightChosen.store(id == 61);
                        saveLightChosen(id == 61);
                        applyPowerSync("mode chosen", false);
                        sendStreamMode();
                    } else if (id == 80 || id == 81) {
                        if (!displayLockActive()) {
                            DisplayTarget t;
                            std::string err;
                            bool resolved = (id == 80) ? resolveLaptopDisplay(t) : resolveTabletDisplay(t);
                            bool locked = resolved && applyDisplayLock(t, id == 81, "host UI", err);
                            if (!locked) llog("display lock: host UI lock failed " + (resolved ? err : std::string("display not found")));
                        }
                    } else if (id == 82) {
                        if (!g_camBusy.exchange(true)) {
                            setStatus("Camera override: switching tablet camera...");
                            InvalidateRect(hwnd, nullptr, FALSE);
                            std::thread([]() {
                                std::string msg;
                                bool ok = toggleCameraOverride(msg);
                                llog("camera override UI: ok=" + std::to_string(ok ? 1 : 0) + " " + msg);
                                if (ok) setStatus(msg);
                                else setStatus("Camera override failed", msg);
                                g_camBusy.store(false);
                                if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
                            }).detach();
                        }
                    } else if (isResolutionButton(id)) {
                        int rm = id - kResolutionButtonFirst;
                        if (g_app.resolutionMode.load() != rm) {
                            g_app.resolutionMode.store(rm);
                            saveResolutionMode(rm);
                            int rw = 1920, rh = 1200;
                            resolutionDims(rm, rw, rh);
                            llog("display resolution: selected " + std::to_string(rw) + "x" + std::to_string(rh));
                            applyDisplayTransition(g_tabletPortrait.load(), "resolution select");
                        }
                    }
                    InvalidateRect(hwnd, nullptr, FALSE);
                    break;
                }
            }
            return 0;
        }
        case WM_APP + 20: { // startup auto-launch (normal double-click behavior; --no-autolaunch disables)
            g_autoLaunchDesired.store(true);
            if (!g_app.connected.load() && !g_app.launchBusy.load()) beginLaunchAsync();
            return 0;
        }
        case WM_APP + 21: { // system resume: recover an active session automatically
            if (g_app.suspendWasActive.exchange(false)) {
                llog("system resume: reconnecting previous active session");
                detectVddDisplay();
                applyPowerSync("resume", true);
                if (g_immersive.load()) immersiveEnforce("resume");
                if (!g_app.connected.load() && !g_app.launchBusy.load()) {
                    g_autoLaunchDesired.store(true);
                    g_lastLaunchFailed.store(false);
                    beginLaunchAsync();
                }
            }
            return 0;
        }
        case WM_DEVICECHANGE: // something was plugged in or removed: look for the tablet on the next tick
            g_usbCheckDueMs = 0;
            return TRUE;
        case WM_POWERBROADCAST: {
            if (wp == PBT_APMSUSPEND) {
                g_app.suspendWasActive.store(g_app.connected.load() || g_app.streaming.load());
                return TRUE;
            }
            if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
                if (g_app.suspendWasActive.load()) PostMessageW(hwnd, WM_APP + 21, 0, 0);
                return TRUE;
            }
            if (wp == PBT_APMPOWERSTATUSCHANGE) {
                bool ac = queryAcOnline();
                if (ac != g_app.acOnline.load()) {
                    g_app.acOnline.store(ac);
                    applyPowerSync(ac ? "AC online" : "AC lost", false);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return TRUE;
            }
            if (wp == PBT_POWERSETTINGCHANGE && lp) {
                POWERBROADCAST_SETTING* pbs = (POWERBROADCAST_SETTING*)lp;
                if (memcmp(&pbs->PowerSetting, &kGuidAcdcPowerSource, sizeof(GUID)) == 0) {
                    bool ac = queryAcOnline();
                    if (pbs->DataLength == sizeof(DWORD)) {
                        DWORD source = 0;
                        memcpy(&source, pbs->Data, sizeof(source));
                        if (source <= 2) ac = source == 0;
                    }
                    bool changed = (ac != g_app.acOnline.load());
                    g_app.acOnline.store(ac);
                    applyPowerSync(changed ? (ac ? "AC online" : "AC lost") : "power event", false);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return TRUE;
        }
        case WM_APP + 14:
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 11: // control disconnected unexpectedly (tablet app gone / link lost)
            if (g_app.launchBusy.load()) { // a launch owns the sockets right now: look again once it is done
                SetTimer(hwnd, 2, 250, nullptr);
                return 0;
            }
            if (g_dropPending.exchange(false) && g_app.connected.load()) {
                // Same clean-up as a chosen disconnect, so no worker keeps running without a tablet.
                disconnectAll();
                resetStreamStats();
                if (displayLockActive() && displayLockKind() == 2) releaseDisplayLock("tablet lost");
                g_dropAtMs = GetTickCount64();
                g_usbCheckDueMs = 0;
                g_lastLaunchFailed.store(true);
                g_lastAutoLaunchAttemptMs.store(GetTickCount64());
                setStatus(g_autoLaunchDesired.load() ? "Tablet disconnected - reconnecting..." : "Disconnected from tablet app. Press Launch to reconnect.");
            }
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 12: // streaming state changed / mode reconciliation requested
            if (!g_app.launchBusy.load() && g_orientDirty.load()) {
                if (g_orientDirty.exchange(false)) applyTabletOrientation(g_tabletPortrait.load());
            }
            reconcileStream();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 23: // tablet orientation changed (control thread)
            if (!g_app.launchBusy.load() && g_orientDirty.exchange(false)) {
                applyTabletOrientation(g_tabletPortrait.load());
            }
            return 0;
        case WM_APP + 25: // stream mode chosen on the tablet
            applyPowerSync("mode chosen", false);
            sendStreamMode();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_APP + 26: { // a launch reached the tablet: turn its screen on (sent, not posted, by the launch thread)
            g_dropAtMs = 0;
            if (tabletScreenOn()) return TRUE;
            const bool lite = g_liteActive.load() != 0;
            int w = kLiteWidth, h = kLiteHeight;
            if (!lite) resolutionDims(g_app.resolutionMode.load(), w, h);
            if (!turnTabletScreenOn(w, h, lite ? kLiteFps : g_app.targetFps.load())) return FALSE;
            Sleep(150); // let the desktop settle on the new screen
            detectVddDisplay();
            applyDisplayTransition(g_tabletPortrait.load(), "tablet connected", g_app.connected.load());
            return TRUE;
        }
        case WM_APP + 13: // device requested streaming resume (mode 0) / stream_start RPC
            if (g_app.connected.load() && g_app.mode.load() == 0) {
                g_wantStreaming.store(true);
                PostMessageW(hwnd, WM_APP + 12, 0, 0);
            }
            return 0;
        case WM_TIMER: {
            static bool once = false;
            if (wp == 2) { // retry a drop that arrived during a launch
                KillTimer(hwnd, 2);
                if (g_dropPending.load()) PostMessageW(hwnd, WM_APP + 11, 0, 0);
                return 0;
            }
            if (wp == 3) {
                KillTimer(hwnd, 3);
                if (g_app.connected.load() && !g_app.launchBusy.load() && !tabletScreenOn()) {
                    llog("tablet screen: Windows dropped it while the tablet is connected");
                    SendMessageW(hwnd, WM_APP + 26, 0, 0);
                }
                return 0;
            }
            if (wp == 4) {
                if (tabletScreenOn()) g_leftoverChecks = 0;
                else rescueLeftoverWindows(g_retiredRect);
                if (--g_leftoverChecks <= 0) KillTimer(hwnd, 4);
                return 0;
            }
            if (wp == 1) {
                if (g_ctrlSock.load() != INVALID_SOCKET && g_app.connected.load()) {
                    uint8_t ping[8];
                    putU64(ping, nowUs());
                    sendCtrl(1, ping, 8);
                }
                if (g_camActive.load() && g_camReaderExit.load() && !g_camStop.load() && !g_camBusy.exchange(true)) {
                    std::thread([]() {
                        stopCameraOverride("tablet camera stream ended");
                        g_camBusy.store(false);
                        setStatus("Camera override stopped: tablet camera stream ended");
                        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
                    }).detach();
                }
                // Auto-connect supervisor: retry until connected (USB debugging prompt accepted, tablet app
                // killed, etc.) unless the user stopped the stream. While the tablet is unplugged nothing is
                // started at all; plugging it in connects at once. A tablet that is attached but does not
                // answer is retried every 4 s at first, slowing to 30 s.
                if (g_app.connected.load()) g_autoLaunchTries.store(0);
                if (g_autoLaunchDesired.load() && !g_app.connected.load() && !g_app.launchBusy.load()) {
                    ULONGLONG nowTick = GetTickCount64();
                    if (nowTick >= g_usbCheckDueMs) {
                        g_usbCheckDueMs = nowTick + 5000;
                        const int present = tabletUsbPresent() ? 1 : 0;
                        if (present != g_tabletUsbSeen) {
                            g_tabletUsbSeen = present;
                            llog(present ? "usb: tablet is plugged in" : "usb: tablet is not plugged in; waiting for it");
                            if (present) {
                                g_autoLaunchTries.store(0);
                                g_lastAutoLaunchAttemptMs.store(0);
                            } else {
                                setStatus("Waiting for the tablet", "Plug it in with the USB cable.");
                                InvalidateRect(hwnd, nullptr, FALSE);
                            }
                        }
                    }
                    ULONGLONG last = g_lastAutoLaunchAttemptMs.load();
                    const int tries = g_autoLaunchTries.load();
                    const ULONGLONG waitMs = tries < 8 ? 4000 : (tries < 16 ? 10000 : 30000);
                    if (g_tabletUsbSeen == 1 && (last == 0 || nowTick - last >= waitMs)) {
                        g_autoLaunchTries.store(tries + 1);
                        g_lastAutoLaunchAttemptMs.store(nowTick);
                        beginLaunchAsync();
                    }
                }
                // A short cable glitch must not move anything: rescue windows only once the tablet stays away.
                if (g_dropAtMs) {
                    if (g_app.connected.load()) {
                        g_dropAtMs = 0;
                    } else if (GetTickCount64() - g_dropAtMs >= (g_tabletUsbSeen == 0 ? 6000ULL : 15000ULL)) {
                        g_dropAtMs = 0;
                        retireTabletScreen("tablet lost");
                    }
                }
                // Safety-net AC/battery check every ~1 s in case Windows skips a WM_POWERBROADCAST event.
                static int acPollTick = 0;
                if (((++acPollTick) & 1) == 0) {
                    bool acNow = queryAcOnline();
                    if (acNow != g_app.acOnline.load()) {
                        g_app.acOnline.store(acNow);
                        applyPowerSync(acNow ? "AC online (poll)" : "AC lost (poll)", false);
                        InvalidateRect(hwnd, nullptr, FALSE);
                    }
                }
                // Repaint the Direct2D console at 1 Hz (stream stats/telemetry update at 1 Hz) and only
                // while visible (hidden-to-tray console does no paint work).
                static int uiPaintTick = 0;
                if (((++uiPaintTick) & 1) == 0 && IsWindowVisible(hwnd)) InvalidateRect(hwnd, nullptr, FALSE);
                // Immersive safety net (1 Hz while active): re-hide taskbar / re-apply full work area
                // if Explorer or a display change reset them.
                static int immEnforceTick = 0;
                if (((++immEnforceTick) & 1) == 0 && g_immersive.load()) immersiveEnforce("timer");
            }
            (void)once;
            return 0;
        }
        case WM_DESTROY:
            removeTrayIcon();
            g_app.running.store(false);
            demoteTabletPromotedZ();
            disconnectAll();
            retireTabletScreen("host exit");
            {
                std::lock_guard<std::mutex> tl(g_touchMu);
                touchShieldEndLocked();
            }
            if (g_acNotify) { UnregisterPowerSettingNotification(g_acNotify); g_acNotify = nullptr; }
            unregisterKeybindIds(hwnd);
            releaseDisplayLock("host exit");
            KillTimer(hwnd, 1);
            KillTimer(hwnd, 4);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    setCurrentThreadName(L"UI");
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE singleInst = CreateMutexW(nullptr, TRUE, L"Local\\LimitlessHostSingleInstance");
    if (singleInst && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND existing = FindWindowW(L"LimitlessWindow", nullptr);
        if (existing) showMainWindow(existing);
        CloseHandle(singleInst);
        return 0;
    }
    prepareRuntimePayload();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    MFStartup(MF_VERSION);
    trimLaunchLogOnStartup();
    {
        wchar_t slb[8] = {};
        g_statsLogEnabled = GetEnvironmentVariableW(L"LIMITLESS_STATS_LOG", slb, 8) > 0 && slb[0] == L'1';
    }
    restoreStaleAudioMuteOnStartup();
    loadAudioFxSettings();
    restoreStaleCameraOverrideOnStartup();
    restoreStaleImmersiveOnStartup();
    timeBeginPeriod(1);
    {
        // Prevent Windows 11 from ignoring timeBeginPeriod(1) or EcoQoS-throttling when closed to tray.
        PROCESS_POWER_THROTTLING_STATE pts{};
        pts.Version = PROCESS_POWER_THROTTLING_CURRENT_VERSION;
        const ULONG kIgnoreTimerRes = 0x4; // PROCESS_POWER_THROTTLING_IGNORE_TIMER_RESOLUTION
        pts.ControlMask = PROCESS_POWER_THROTTLING_EXECUTION_SPEED | kIgnoreTimerRes;
        pts.StateMask = 0;
        SetProcessInformation(GetCurrentProcess(), ProcessPowerThrottling, &pts, sizeof(pts));
    }
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    findAdb();

    loadUiFonts();
    g_lightChosen.store(loadLightChosen());
    g_app.resolutionMode.store(loadResolutionMode());
    g_app.bitrateMbps.store(loadBitrateMbps());
    g_app.effectiveBitrateMbps.store(g_app.bitrateMbps.load());
    g_app.acOnline.store(queryAcOnline());
    g_islandStyle.store(loadIslandStyle());
    g_tabletSide.store(loadTabletSide());
    {
        wchar_t lb[8] = {};
        g_liteTestBattery = GetEnvironmentVariableW(L"LIMITLESS_FORCE_LITE", lb, 8) > 0 && lb[0] == L'1';
    }
    g_app.targetFps.store(120);
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, IID_PPV_ARGS(&g_d2dFactory));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)g_dwFactory.GetAddressOf());
    createTextFormats();

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.hIconSm = LoadIconW(inst, MAKEINTRESOURCEW(1));
    wc.lpszClassName = L"LimitlessWindow";
    wc.hbrBackground = CreateSolidBrush(RGB(9, 7, 8));
    RegisterClassExW(&wc);
    RECT wr = {0, 0, 940, 700};
    AdjustWindowRect(&wr, WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX, FALSE);
    g_hwnd = CreateWindowExW(0, L"LimitlessWindow", L"Limitless", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                             CW_USEDEFAULT, CW_USEDEFAULT, wr.right - wr.left, wr.bottom - wr.top, nullptr, nullptr, inst, nullptr);
    {
        BOOL darkMode = TRUE;
        DwmSetWindowAttribute(g_hwnd, 20, &darkMode, sizeof(darkMode));
        COLORREF captionCol = RGB(13, 10, 12);
        COLORREF textCol = RGB(243, 237, 239);
        COLORREF borderCol = RGB(59, 43, 50);
        DwmSetWindowAttribute(g_hwnd, 35, &captionCol, sizeof(captionCol));
        DwmSetWindowAttribute(g_hwnd, 36, &textCol, sizeof(textCol));
        DwmSetWindowAttribute(g_hwnd, 34, &borderCol, sizeof(borderCol));
    }
    g_acNotify = RegisterPowerSettingNotification(g_hwnd, &kGuidAcdcPowerSource, DEVICE_NOTIFY_WINDOW_HANDLE);
    detectVddDisplay();
    {
        int reason = 0;
        bool wantLite = liteModeWanted(&reason);
        g_liteReason.store(reason);
        g_liteActive.store(wantLite ? 1 : 0);
        if (wantLite) {
            g_app.targetFps.store(kLiteFps);
            llog("lite mode: ON (" + liteReasonText(reason) + ")" + (g_liteTestBattery ? " [TEST OVERRIDE]" : "") +
                 " -> 1920x1200@60 only, H.264 10 Mbps over USB2");
        } else {
            llog("Smooth on the charger; Light on battery or when chosen");
        }
    }
    // Left on by a crash or an older version: treat it like a lost tablet, so it goes off unless one connects.
    if (tabletScreenOn()) g_dropAtMs = GetTickCount64();
    applyDisplayTransition(g_tabletPortrait.load(), "startup");
    applyPowerSync("startup", true);
    registerStartupKeybinds(g_hwnd);
    addTrayIcon(g_hwnd);
    if (wcsstr(GetCommandLineW(), L"--show-window")) {
        showMainWindow(g_hwnd);
        UpdateWindow(g_hwnd);
    } else {
        hideToTray(g_hwnd);
    }
    SetTimer(g_hwnd, 1, 500, nullptr);
    // Normal launch does all the work automatically (verify tablet, install/update bundled APK,
    // forward ports, launch tablet app, connect, stream). --no-autolaunch is kept for debugging.
    if (!wcsstr(GetCommandLineW(), L"--no-autolaunch")) {
        g_autoLaunchDesired.store(true);
        PostMessageW(g_hwnd, WM_APP + 20, 0, 0);
    } else {
        llog("auto-launch disabled by --no-autolaunch");
    }

    g_touchWakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_creditWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_spotifyWakeEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_spotifySpecEv = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    std::thread([]() { cursorSenderThread(); }).detach();
    startMouseHookThread();
    std::thread([]() { touchThread(); }).detach();

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    g_app.running.store(false);
    stopMouseHookThread();
    demoteTabletPromotedZ();
    immersiveReset("app exit");
    releaseDisplayLock("app exit");
    unregisterKeybindIds(g_hwnd);
    timeEndPeriod(1);
    MFShutdown();
    WSACleanup();
    if (singleInst) CloseHandle(singleInst);
    if (g_spotifyWakeEv) { CloseHandle(g_spotifyWakeEv); g_spotifyWakeEv = nullptr; }
    if (g_spotifySpecEv) { CloseHandle(g_spotifySpecEv); g_spotifySpecEv = nullptr; }
    return 0;
}
