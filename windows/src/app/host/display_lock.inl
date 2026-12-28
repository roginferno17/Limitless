// Keyboard shortcuts, display lookup and the pointer lock. Part of limitless.cpp, which includes it once.
// ============================================================================ Display lock
// Keeps the cursor on one display until the same lock shortcut, or the [ + ] chord, is pressed again.
// ClipCursor does the confinement; the cursor
// sender thread re-asserts it and clamps the pointer if Windows/another app releases the clip.
struct DisplayTarget {
    std::string device;
    std::string label; // Laptop / Tablet / Display
    RECT rect{};
    int kind = 3; // 1 = laptop/primary, 2 = tablet/VDD, 3 = other display
};

struct DisplayLockState {
    bool active = false;
    RECT rect{};
    int kind = 0;
    std::string device;
    std::string label;
    POINT lastCursor{};       // last known cursor position inside the locked display
    bool hasLastCursor = false;
};
static std::mutex g_dlMu;
static DisplayLockState g_dl;
static void releaseInjectedTouch();

static constexpr int kDisplayLockLaptopHotkeyId = 0x4C45;    // configurable: lock Laptop / primary
static constexpr int kDisplayLockTabletHotkeyId = 0x4C46;    // configurable: lock Tablet / VDD
static constexpr int kDisplayLockChordHotkeyId = 0x4C48;     // custom hotkey when Lock-under-cursor is not the [ + ] chord
#ifndef MOD_NOREPEAT
#define MOD_NOREPEAT 0x4000
#endif

// All configurable global keybinds (editable in host Settings, persisted under HKCU\Software\Limitless).
static constexpr int KB_LOCK_LAPTOP = 0;
static constexpr int KB_LOCK_TABLET = 1;
static constexpr int KB_LOCK_CURSOR = 2;
static constexpr int KB_COUNT = 3;
struct KeybindDef {
    int id;
    const char* regName;
    const char* title;
    const char* desc;
    const char* def;
};
static const KeybindDef kKeybindDefs[KB_COUNT] = {
    {kDisplayLockLaptopHotkeyId, "lockLaptopKey", "LOCK LAPTOP DISPLAY", "Clip the cursor to the Laptop / primary display", "Ctrl+["},
    {kDisplayLockTabletHotkeyId, "lockTabletKey", "LOCK TABLET DISPLAY", "Clip the cursor to the Tablet / VDD display", "Ctrl+]"},
    {kDisplayLockChordHotkeyId, "lockCursorKey", "LOCK DISPLAY UNDER CURSOR", "Default [ + ] bracket chord; click to record any other shortcut", "[ + ]"},
};
static std::mutex g_kbMu;
static std::string g_kbLabel[KB_COUNT];
static std::string g_kbSpec[KB_COUNT];
static std::atomic<bool> g_kbOk[KB_COUNT]{};

static std::string trimAscii(std::string s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) a++;
    while (b > a && std::isspace((unsigned char)s[b - 1])) b--;
    return s.substr(a, b - a);
}

static bool isChordSpec(const std::string& s) {
    return s == "[ + ]" || s == "[+]";
}

static bool isFunctionKeyVk(UINT vk) {
    return vk >= VK_F1 && vk <= VK_F24;
}

static bool isMouseVk(UINT vk) {
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

static bool isModifierVk(UINT vk) {
    switch (vk) {
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
        case VK_MENU: case VK_LMENU: case VK_RMENU:
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
        case VK_LWIN: case VK_RWIN:
            return true;
        default:
            return false;
    }
}

struct KeybindParsed {
    UINT mods = 0;
    std::vector<UINT> vks;
    bool isWin32Hotkey = false;
    std::string norm;
};

static std::string prettyKeyName(UINT vk) {
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) return std::string(1, (char)vk);
    if (vk >= VK_F1 && vk <= VK_F24) return "F" + std::to_string(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return "Numpad" + std::to_string(vk - VK_NUMPAD0);
    switch (vk) {
        case VK_LBUTTON: return "LClick";
        case VK_RBUTTON: return "RClick";
        case VK_MBUTTON: return "MClick";
        case VK_XBUTTON1: return "Mouse4";
        case VK_XBUTTON2: return "Mouse5";
        case VK_SPACE: return "SPACE";
        case VK_TAB: return "TAB";
        case VK_RETURN: return "ENTER";
        case VK_ESCAPE: return "ESC";
        case VK_BACK: return "BACKSPACE";
        case VK_CAPITAL: return "CAPSLOCK";
        case VK_INSERT: return "INSERT";
        case VK_DELETE: return "DELETE";
        case VK_HOME: return "HOME";
        case VK_END: return "END";
        case VK_PRIOR: return "PAGEUP";
        case VK_NEXT: return "PAGEDOWN";
        case VK_UP: return "UP";
        case VK_DOWN: return "DOWN";
        case VK_LEFT: return "LEFT";
        case VK_RIGHT: return "RIGHT";
        case VK_OEM_3: return "`";
        case VK_OEM_4: return "[";
        case VK_OEM_6: return "]";
        case VK_OEM_1: return ";";
        case VK_OEM_7: return "'";
        case VK_OEM_COMMA: return ",";
        case VK_OEM_PERIOD: return ".";
        case VK_OEM_2: return "/";
        case VK_OEM_5: return "\\";
        case VK_OEM_MINUS: return "-";
        case VK_OEM_PLUS: return "=";
        default: return "";
    }
}

static UINT parseKeyTokenVk(const std::string& rawUp) {
    if (rawUp.size() == 1) {
        char c = rawUp[0];
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return (UINT)c;
    } else if (rawUp.size() >= 2 && rawUp[0] == 'F') {
        bool digits = true;
        for (size_t i = 1; i < rawUp.size(); i++) if (!std::isdigit((unsigned char)rawUp[i])) { digits = false; break; }
        if (digits) {
            int n = std::atoi(rawUp.c_str() + 1);
            if (n >= 1 && n <= 24) return VK_F1 + (UINT)(n - 1);
        }
    } else if (rawUp.rfind("NUMPAD", 0) == 0 && rawUp.size() == 7 && rawUp[6] >= '0' && rawUp[6] <= '9') {
        return VK_NUMPAD0 + (UINT)(rawUp[6] - '0');
    }
    if (rawUp == "LCLICK" || rawUp == "LMB") return VK_LBUTTON;
    if (rawUp == "RCLICK" || rawUp == "RMB") return VK_RBUTTON;
    if (rawUp == "MCLICK" || rawUp == "MMB" || rawUp == "MIDDLE") return VK_MBUTTON;
    if (rawUp == "MOUSE4" || rawUp == "X1") return VK_XBUTTON1;
    if (rawUp == "MOUSE5" || rawUp == "X2") return VK_XBUTTON2;
    if (rawUp == "SPACE") return VK_SPACE;
    if (rawUp == "TAB") return VK_TAB;
    if (rawUp == "ENTER" || rawUp == "RETURN") return VK_RETURN;
    if (rawUp == "ESC" || rawUp == "ESCAPE") return VK_ESCAPE;
    if (rawUp == "BACKSPACE" || rawUp == "BKSP") return VK_BACK;
    if (rawUp == "CAPSLOCK" || rawUp == "CAPS") return VK_CAPITAL;
    if (rawUp == "INSERT" || rawUp == "INS") return VK_INSERT;
    if (rawUp == "DELETE" || rawUp == "DEL") return VK_DELETE;
    if (rawUp == "HOME") return VK_HOME;
    if (rawUp == "END") return VK_END;
    if (rawUp == "PAGEUP" || rawUp == "PGUP") return VK_PRIOR;
    if (rawUp == "PAGEDOWN" || rawUp == "PGDN") return VK_NEXT;
    if (rawUp == "UP" || rawUp == "ARROWUP") return VK_UP;
    if (rawUp == "DOWN" || rawUp == "ARROWDOWN") return VK_DOWN;
    if (rawUp == "LEFT" || rawUp == "ARROWLEFT") return VK_LEFT;
    if (rawUp == "RIGHT" || rawUp == "ARROWRIGHT") return VK_RIGHT;
    if (rawUp == "`" || rawUp == "~") return VK_OEM_3;
    if (rawUp == "[") return VK_OEM_4;
    if (rawUp == "]") return VK_OEM_6;
    if (rawUp == ";") return VK_OEM_1;
    if (rawUp == "'") return VK_OEM_7;
    if (rawUp == ",") return VK_OEM_COMMA;
    if (rawUp == ".") return VK_OEM_PERIOD;
    if (rawUp == "/") return VK_OEM_2;
    if (rawUp == "\\") return VK_OEM_5;
    if (rawUp == "-") return VK_OEM_MINUS;
    if (rawUp == "=") return VK_OEM_PLUS;
    return 0;
}

static bool formatKeybindCombo(UINT mods, const std::vector<UINT>& rawVks, KeybindParsed& out) {
    out = KeybindParsed{};
    out.mods = mods;
    for (UINT vk : rawVks) {
        if (!vk || isModifierVk(vk) || vk == VK_ESCAPE) continue;
        if (prettyKeyName(vk).empty()) return false;
        if (std::find(out.vks.begin(), out.vks.end(), vk) == out.vks.end()) {
            out.vks.push_back(vk);
            if (out.vks.size() >= 4) break;
        }
    }
    if (out.vks.empty()) return false;
    if (mods == 0 && out.vks.size() == 1) {
        UINT k = out.vks[0];
        if (!isFunctionKeyVk(k) && k != VK_MBUTTON && k != VK_XBUTTON1 && k != VK_XBUTTON2) return false;
    }
    if (mods == 0 && out.vks.size() == 2 &&
        ((out.vks[0] == VK_OEM_4 && out.vks[1] == VK_OEM_6) || (out.vks[0] == VK_OEM_6 && out.vks[1] == VK_OEM_4))) {
        out.vks = {VK_OEM_4, VK_OEM_6};
        out.norm = "[ + ]";
        out.isWin32Hotkey = false;
        return true;
    }
    out.norm.clear();
    if (mods & MOD_CONTROL) out.norm += "Ctrl+";
    if (mods & MOD_ALT) out.norm += "Alt+";
    if (mods & MOD_SHIFT) out.norm += "Shift+";
    if (mods & MOD_WIN) out.norm += "Win+";
    for (size_t i = 0; i < out.vks.size(); i++) {
        if (i > 0) out.norm += "+";
        out.norm += prettyKeyName(out.vks[i]);
    }
    out.isWin32Hotkey = (out.vks.size() == 1 && !isMouseVk(out.vks[0]) && (mods != 0 || isFunctionKeyVk(out.vks[0])));
    return true;
}

static bool parseKeybindSpec(const std::string& in, KeybindParsed& out) {
    if (isChordSpec(in)) {
        return formatKeybindCombo(0, {VK_OEM_4, VK_OEM_6}, out);
    }
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= in.size()) {
        size_t plus = in.find('+', start);
        std::string tok = trimAscii(in.substr(start, plus == std::string::npos ? std::string::npos : plus - start));
        if (!tok.empty()) parts.push_back(tok);
        if (plus == std::string::npos) break;
        start = plus + 1;
    }
    if (parts.empty()) return false;
    auto up = [](std::string s) {
        for (char& c : s) c = (char)std::toupper((unsigned char)c);
        return s;
    };
    UINT mods = 0;
    std::vector<UINT> vks;
    for (size_t i = 0; i < parts.size(); i++) {
        std::string m = up(parts[i]);
        if (m == "CTRL" || m == "CONTROL") mods |= MOD_CONTROL;
        else if (m == "ALT") mods |= MOD_ALT;
        else if (m == "SHIFT") mods |= MOD_SHIFT;
        else if (m == "WIN" || m == "WINDOWS" || m == "SUPER" || m == "CMD" || m == "META") mods |= MOD_WIN;
        else {
            UINT k = parseKeyTokenVk(m);
            if (!k) return false;
            vks.push_back(k);
        }
    }
    return formatKeybindCombo(mods, vks, out);
}

static KeybindParsed g_polledKeybinds[KB_COUNT];
static std::atomic<bool> g_polledKeybindActive[KB_COUNT]{};

static std::string keybindLabel(int i) {
    std::lock_guard<std::mutex> lk(g_kbMu);
    return (i >= 0 && i < KB_COUNT) ? g_kbLabel[i] : std::string();
}

// Shortcut that releases an active display lock: [ + ] releases any lock, so prefer it. -1 = none usable.
static int unlockKeybind() {
    static constexpr int kOrder[KB_COUNT] = {KB_LOCK_CURSOR, KB_LOCK_LAPTOP, KB_LOCK_TABLET};
    for (int i : kOrder) if (g_kbOk[i].load()) return i;
    return -1;
}

static std::string keybindSavedSpec(int i) {
    std::lock_guard<std::mutex> lk(g_kbMu);
    return (i >= 0 && i < KB_COUNT) ? g_kbSpec[i] : std::string();
}

static std::string loadKeybindRegistry(const char* valueName) {
    char buf[96] = {};
    DWORD sz = sizeof(buf), type = 0;
    if (RegGetValueA(HKEY_CURRENT_USER, "Software\\Limitless", valueName, RRF_RT_REG_SZ, &type, buf, &sz) == ERROR_SUCCESS) {
        buf[sizeof(buf) - 1] = 0;
        return trimAscii(buf);
    }
    return "";
}

static void saveKeybindRegistry(const char* valueName, const std::string& spec) {
    RegSetKeyValueA(HKEY_CURRENT_USER, "Software\\Limitless", valueName, REG_SZ, spec.c_str(), (DWORD)(spec.size() + 1));
}

static void unregisterKeybindIds(HWND hwnd) {
    if (!hwnd) return;
    for (int i = 0; i < KB_COUNT; i++) UnregisterHotKey(hwnd, kKeybindDefs[i].id);
}

static bool validateKeybindSpecs(const std::string specs[KB_COUNT], KeybindParsed parsedOut[KB_COUNT], std::string& err) {
    for (int i = 0; i < KB_COUNT; i++) {
        if (specs[i].empty()) { err = "Empty shortcut for " + std::string(kKeybindDefs[i].title); return false; }
        if (!parseKeybindSpec(specs[i], parsedOut[i])) {
            err = "Invalid shortcut: " + specs[i];
            return false;
        }
        for (int j = 0; j < i; j++) {
            if (parsedOut[j].norm == parsedOut[i].norm) {
                err = "Duplicate shortcut: " + parsedOut[i].norm;
                return false;
            }
        }
    }
    return true;
}

// Registers startup keybinds from registry (falling back per-binding to its default, best effort).
static void registerStartupKeybinds(HWND hwnd) {
    KeybindParsed parsed[KB_COUNT];
    for (int i = 0; i < KB_COUNT; i++) {
        std::string v = loadKeybindRegistry(kKeybindDefs[i].regName);
        if (v.empty() || !parseKeybindSpec(v, parsed[i])) {
            parseKeybindSpec(kKeybindDefs[i].def, parsed[i]);
        }
    }
    unregisterKeybindIds(hwnd);
    std::string labels[KB_COUNT];
    bool ok[KB_COUNT] = {};
    for (int i = 0; i < KB_COUNT; i++) g_polledKeybindActive[i].store(false);
    for (int i = 0; i < KB_COUNT; i++) {
        if (!parsed[i].isWin32Hotkey) {
            labels[i] = parsed[i].norm;
            ok[i] = true;
            {
                std::lock_guard<std::mutex> lk(g_kbMu);
                g_polledKeybinds[i] = parsed[i];
            }
            g_polledKeybindActive[i].store(true);
            llog(std::string("keybinds: ") + kKeybindDefs[i].title + " = " + parsed[i].norm + " (polled macro)");
            continue;
        }
        if (RegisterHotKey(hwnd, kKeybindDefs[i].id, parsed[i].mods | MOD_NOREPEAT, parsed[i].vks[0])) {
            labels[i] = parsed[i].norm;
            ok[i] = true;
            llog(std::string("keybinds: ") + kKeybindDefs[i].title + " = " + parsed[i].norm + " registered");
            continue;
        }
        llog(std::string("keybinds: ") + parsed[i].norm + " busy/unavailable for " + kKeybindDefs[i].title);
        KeybindParsed defKp;
        parseKeybindSpec(kKeybindDefs[i].def, defKp);
        if (!defKp.isWin32Hotkey) {
            parsed[i] = defKp;
            labels[i] = defKp.norm;
            ok[i] = true;
            {
                std::lock_guard<std::mutex> lk(g_kbMu);
                g_polledKeybinds[i] = defKp;
            }
            g_polledKeybindActive[i].store(true);
        } else if (RegisterHotKey(hwnd, kKeybindDefs[i].id, defKp.mods | MOD_NOREPEAT, defKp.vks[0])) {
            parsed[i] = defKp;
            labels[i] = defKp.norm;
            ok[i] = true;
            llog("keybinds: fallback " + defKp.norm + " registered");
        } else {
            labels[i] = parsed[i].norm + " UNAVAILABLE";
            ok[i] = false;
            llog("keybinds: ERROR no hotkey could be registered for " + std::string(kKeybindDefs[i].title));
        }
    }
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) {
            g_kbSpec[i] = parsed[i].norm;
            g_kbLabel[i] = labels[i];
        }
    }
    for (int i = 0; i < KB_COUNT; i++) g_kbOk[i].store(ok[i]);
}

// Validates, atomically re-registers all hotkeys/macros and persists them to the registry.
static bool applyKeybindSpecs(HWND hwnd, const std::string newSpecs[KB_COUNT], std::string& err) {
    KeybindParsed parsed[KB_COUNT];
    if (!validateKeybindSpecs(newSpecs, parsed, err)) return false;
    std::string oldSpecs[KB_COUNT];
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) oldSpecs[i] = g_kbSpec[i];
    }
    unregisterKeybindIds(hwnd);
    bool success = true;
    for (int i = 0; i < KB_COUNT; i++) {
        if (!parsed[i].isWin32Hotkey) continue;
        if (!RegisterHotKey(hwnd, kKeybindDefs[i].id, parsed[i].mods | MOD_NOREPEAT, parsed[i].vks[0])) {
            err = "Shortcut already in use: " + parsed[i].norm;
            success = false;
            break;
        }
    }
    if (!success) {
        unregisterKeybindIds(hwnd);
        KeybindParsed oldParsed[KB_COUNT];
        std::string derr;
        if (validateKeybindSpecs(oldSpecs, oldParsed, derr)) {
            for (int i = 0; i < KB_COUNT; i++) {
                if (oldParsed[i].isWin32Hotkey) {
                    RegisterHotKey(hwnd, kKeybindDefs[i].id, oldParsed[i].mods | MOD_NOREPEAT, oldParsed[i].vks[0]);
                }
            }
        }
        return false;
    }
    std::string savedSpecs[KB_COUNT];
    {
        std::lock_guard<std::mutex> lk(g_kbMu);
        for (int i = 0; i < KB_COUNT; i++) {
            g_kbSpec[i] = parsed[i].norm;
            g_kbLabel[i] = parsed[i].norm;
            savedSpecs[i] = parsed[i].norm;
            g_polledKeybinds[i] = parsed[i];
        }
    }
    for (int i = 0; i < KB_COUNT; i++) {
        g_kbOk[i].store(true);
        g_polledKeybindActive[i].store(!parsed[i].isWin32Hotkey);
    }
    for (int i = 0; i < KB_COUNT; i++) saveKeybindRegistry(kKeybindDefs[i].regName, savedSpecs[i]);
    llog("keybinds: saved and applied");
    return true;
}

static std::string wideToUtf8Small(const wchar_t* ws) {
    if (!ws) return "";
    int n = WideCharToMultiByte(CP_UTF8, 0, ws, -1, nullptr, 0, nullptr, nullptr);
    std::string s(n > 0 ? n - 1 : 0, '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, ws, -1, s.data(), n, nullptr, nullptr);
    return s;
}

static bool monitorInfoToTarget(const MONITORINFOEXW& mi, DisplayTarget& out) {
    out = DisplayTarget{};
    out.rect = mi.rcMonitor;
    out.device = wideToUtf8Small(mi.szDevice);
    if (out.rect.right <= out.rect.left || out.rect.bottom <= out.rect.top) return false;
    std::string vdd;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        vdd = g_vddDisplay;
    }
    if (!vdd.empty() && _stricmp(vdd.c_str(), out.device.c_str()) == 0) {
        out.kind = 2;
        out.label = "Tablet";
    } else if (mi.dwFlags & MONITORINFOF_PRIMARY) {
        out.kind = 1;
        out.label = "Laptop";
    } else {
        out.kind = 3;
        out.label = "Display";
    }
    return true;
}

static BOOL CALLBACK enumMonitorsForLockProc(HMONITOR hm, HDC, LPRECT, LPARAM lp) {
    auto* vec = reinterpret_cast<std::vector<DisplayTarget>*>(lp);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hm, &mi)) {
        DisplayTarget t;
        if (monitorInfoToTarget(mi, t)) vec->push_back(t);
    }
    return TRUE;
}

static std::vector<DisplayTarget> enumerateDisplaysForLock() {
    std::vector<DisplayTarget> out;
    EnumDisplayMonitors(nullptr, nullptr, enumMonitorsForLockProc, (LPARAM)&out);
    return out;
}

static bool resolveDisplayAtPoint(const POINT& pt, DisplayTarget& out) {
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    if (!hm) return false;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hm, &mi)) return false;
    return monitorInfoToTarget(mi, out);
}

static bool resolveLaptopDisplay(DisplayTarget& out) {
    auto list = enumerateDisplaysForLock();
    for (auto& t : list) {
        if (t.kind == 1) { out = t; return true; }
    }
    for (auto& t : list) {
        if (t.kind != 2) {
            out = t;
            out.kind = 1;
            out.label = "Laptop";
            return true;
        }
    }
    HMONITOR hm = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (!hm) return false;
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hm, &mi)) return false;
    if (!monitorInfoToTarget(mi, out)) return false;
    return true;
}

static bool resolveTabletDisplay(DisplayTarget& out) {
    std::string dev;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (!dev.empty()) {
        auto list = enumerateDisplaysForLock();
        for (auto& t : list) {
            if (_stricmp(t.device.c_str(), dev.c_str()) == 0) {
                out = t;
                out.kind = 2;
                out.label = "Tablet";
                return true;
            }
        }
        DEVMODEA dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm)) {
            out = DisplayTarget{};
            out.device = dev;
            out.label = "Tablet";
            out.kind = 2;
            out.rect.left = dm.dmPosition.x;
            out.rect.top = dm.dmPosition.y;
            out.rect.right = out.rect.left + (LONG)dm.dmPelsWidth;
            out.rect.bottom = out.rect.top + (LONG)dm.dmPelsHeight;
            if (out.rect.right > out.rect.left && out.rect.bottom > out.rect.top) return true;
        }
    }
    // Last resort: capture geometry from the VDD worker.
    RECT cr{g_geo.capL.load(), g_geo.capT.load(), g_geo.capR.load(), g_geo.capB.load()};
    if (cr.right > cr.left && cr.bottom > cr.top) {
        out = DisplayTarget{};
        out.device = dev;
        out.label = "Tablet";
        out.kind = 2;
        out.rect = cr;
        return true;
    }
    return false;
}

static bool vddCurrentPortrait() {
    std::string dev;
    {
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) {
        detectVddDisplay();
        std::lock_guard<std::mutex> lk(g_dispMu);
        dev = g_vddDisplay;
    }
    if (dev.empty()) return false;
    DEVMODEA dm{};
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm)) return false;
    return dm.dmDisplayOrientation == DMDO_90 || dm.dmDisplayOrientation == DMDO_270 || dm.dmPelsWidth < dm.dmPelsHeight;
}

static void primaryDesktopRect(RECT& out) {
    for (DWORD i = 0;; i++) {
        DISPLAY_DEVICEA dd{};
        dd.cb = sizeof(dd);
        if (!EnumDisplayDevicesA(nullptr, i, &dd, 0)) break;
        if ((dd.StateFlags & (DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE)) ==
            (DISPLAY_DEVICE_ATTACHED_TO_DESKTOP | DISPLAY_DEVICE_PRIMARY_DEVICE)) {
            DEVMODEA dm{};
            dm.dmSize = sizeof(dm);
            if (EnumDisplaySettingsA(dd.DeviceName, ENUM_CURRENT_SETTINGS, &dm) &&
                dm.dmPelsWidth > 0 && dm.dmPelsHeight > 0) {
                out = {dm.dmPosition.x, dm.dmPosition.y,
                       dm.dmPosition.x + (LONG)dm.dmPelsWidth,
                       dm.dmPosition.y + (LONG)dm.dmPelsHeight};
                return;
            }
        }
    }
    out = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

// Returns true when the VDD currently uses the requested 16:10 base resolution, orientation, refresh and side.
static bool vddModeMatches(int baseW, int baseH, int hz, bool portrait) {
    std::string dev;
    vddCurrentDevName(dev);
    if (dev.empty()) return false;
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    bool curPortrait = cur.dmDisplayOrientation == DMDO_90 || cur.dmDisplayOrientation == DMDO_270 || cur.dmPelsWidth < cur.dmPelsHeight;
    int cw = std::max((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    int ch = std::min((int)cur.dmPelsWidth, (int)cur.dmPelsHeight);
    if (cw != baseW || ch != baseH || (int)cur.dmDisplayFrequency != hz || curPortrait != portrait) return false;
    RECT pri{};
    primaryDesktopRect(pri);
    int wantW = portrait ? baseH : baseW;
    LONG wantX = (g_tabletSide.load() == 1) ? (pri.left - wantW) : pri.right;
    return cur.dmPosition.x == wantX;
}

// Switches the VDD to the requested 16:10 base resolution, orientation, refresh and side in one mode change.
// Mode changes are not saved: saving would also save the tablet screen as on (see tablet_screen.inl).
// Landscape logical size = (baseW, baseH); portrait logical size = (baseH, baseW) with DMDO_90.
static bool vddApplyDisplayMode(int baseW, int baseH, int hz, bool portrait, bool& changed) {
    changed = false;
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::string dev;
    vddCurrentDevName(dev);
    if (!isConfirmedVddDevice(dev)) {
        if (!dev.empty()) llog("display mode: refused mode change on non-VDD/primary display " + dev);
        return false;
    }
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    bool curPortrait = cur.dmDisplayOrientation == DMDO_90 || cur.dmDisplayOrientation == DMDO_270 || cur.dmPelsWidth < cur.dmPelsHeight;
    int wantW = portrait ? baseH : baseW;
    int wantH = portrait ? baseW : baseH;
    RECT pri{};
    primaryDesktopRect(pri);
    LONG wantX = (g_tabletSide.load() == 1) ? (pri.left - wantW) : pri.right;
    if ((int)cur.dmPelsWidth == wantW && (int)cur.dmPelsHeight == wantH &&
        (int)cur.dmDisplayFrequency == hz && curPortrait == portrait && cur.dmPosition.x == wantX) {
        return true;
    }
    bool found = false;
    DWORD bits = cur.dmBitsPerPel;
    for (int i = 0;; i++) {
        DEVMODEA d{};
        d.dmSize = sizeof(d);
        if (!EnumDisplaySettingsA(dev.c_str(), i, &d)) break;
        int dw = std::max((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        int dh = std::min((int)d.dmPelsWidth, (int)d.dmPelsHeight);
        if (dw == baseW && dh == baseH && (int)d.dmDisplayFrequency == hz) {
            found = true;
            bits = d.dmBitsPerPel;
            break;
        }
    }
    if (!found) {
        llog("display mode: VDD mode " + std::to_string(baseW) + "x" + std::to_string(baseH) + "@" + std::to_string(hz) + " not found on " + dev);
        return false;
    }
    auto makeTarget = [&](bool asPortrait) {
        DEVMODEA t = cur;
        int tw = asPortrait ? baseH : baseW;
        int th = asPortrait ? baseW : baseH;
        t.dmPelsWidth = (DWORD)tw;
        t.dmPelsHeight = (DWORD)th;
        t.dmDisplayOrientation = asPortrait ? DMDO_90 : DMDO_DEFAULT;
        t.dmDisplayFrequency = (DWORD)hz;
        t.dmBitsPerPel = bits;
        t.dmPosition.x = (g_tabletSide.load() == 1) ? (pri.left - tw) : pri.right;
        t.dmFields = cur.dmFields | DM_DISPLAYORIENTATION | DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_POSITION;
        return t;
    };
    DEVMODEA target = makeTarget(portrait);
    LONG rc = ChangeDisplaySettingsExA(dev.c_str(), &target, nullptr, 0, nullptr);
    if (rc != DISP_CHANGE_SUCCESSFUL && portrait) {
        // Some driver paths prefer resolving to landscape first, then applying the portrait rotation.
        DEVMODEA land = makeTarget(false);
        LONG rc1 = ChangeDisplaySettingsExA(dev.c_str(), &land, nullptr, 0, nullptr);
        if (rc1 == DISP_CHANGE_SUCCESSFUL) {
            target = makeTarget(true);
            rc = ChangeDisplaySettingsExA(dev.c_str(), &target, nullptr, 0, nullptr);
        }
    }
    llog("display mode: VDD " + dev + " " + std::to_string(cur.dmPelsWidth) + "x" + std::to_string(cur.dmPelsHeight) + "@" +
         std::to_string((int)cur.dmDisplayFrequency) + "Hz -> " + (portrait ? "portrait " : "landscape ") +
         std::to_string(wantW) + "x" + std::to_string(wantH) + "@" + std::to_string(hz) + "Hz rc=" + std::to_string((int)rc));
    if (rc != DISP_CHANGE_SUCCESSFUL) return false;
    changed = true;
    return true;
}

static bool vddApplySidePosition(bool leftSide) {
    std::lock_guard<std::mutex> changeLk(g_dispChangeMu);
    std::string dev;
    vddCurrentDevName(dev);
    if (!isConfirmedVddDevice(dev)) return false;
    DEVMODEA cur{};
    cur.dmSize = sizeof(cur);
    if (!EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &cur)) return false;
    RECT pri{};
    primaryDesktopRect(pri);
    LONG wantX = leftSide ? (pri.left - (LONG)cur.dmPelsWidth) : pri.right;
    if (cur.dmPosition.x == wantX) return true;
    DEVMODEA t = cur;
    t.dmPosition.x = wantX;
    t.dmFields = cur.dmFields | DM_POSITION;
    LONG rc = ChangeDisplaySettingsExA(dev.c_str(), &t, nullptr, 0, nullptr);
    llog("display side: VDD " + dev + " moved to " + (leftSide ? "LEFT" : "RIGHT") +
         " x=" + std::to_string((int)wantX) + " rc=" + std::to_string((int)rc));
    return rc == DISP_CHANGE_SUCCESSFUL;
}

// Keep stream/geometry dimensions in sync with the actual current VDD mode (e.g. 1920x1200
// or 2560x1600 base, landscape or portrait). Capture rect is refreshed immediately so
// cursor/touch mapping stays correct during the short stream reconnect.
static void syncGeometryFromVdd() {
    int sw = 1920, sh = 1200;
    bool haveMode = false;
    std::string dev;
    vddCurrentDevName(dev);
    if (!dev.empty()) {
        DEVMODEA dm{};
        dm.dmSize = sizeof(dm);
        if (EnumDisplaySettingsA(dev.c_str(), ENUM_CURRENT_SETTINGS, &dm) &&
            dm.dmPelsWidth >= 100 && dm.dmPelsHeight >= 100) {
            sw = (int)dm.dmPelsWidth;
            sh = (int)dm.dmPelsHeight;
            haveMode = true;
        }
    }
    if (!haveMode) {
        int rw = 1920, rh = 1200;
        resolutionDims(g_app.resolutionMode.load(), rw, rh);
        bool portrait = vddCurrentPortrait();
        sw = portrait ? rh : rw;
        sh = portrait ? rw : rh;
    }
    g_geo.streamW.store(sw);
    g_geo.streamH.store(sh);
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) return;
    int cw = t.rect.right - t.rect.left, ch = t.rect.bottom - t.rect.top;
    if (cw <= 0 || ch <= 0) return;
    g_geo.capL.store(t.rect.left);
    g_geo.capT.store(t.rect.top);
    g_geo.capR.store(t.rect.right);
    g_geo.capB.store(t.rect.bottom);
    g_geo.capW.store(cw);
    g_geo.capH.store(ch);
    int activeH = (int)((float)sw * ch / cw + 0.5f);
    if (activeH > sh) activeH = sh;
    g_geo.activeH.store(activeH);
    g_geo.barTop.store((sh - activeH) / 2);
}

static bool displayLockActive() {
    std::lock_guard<std::mutex> lk(g_dlMu);
    return g_dl.active;
}

static int displayLockKind() {
    std::lock_guard<std::mutex> lk(g_dlMu);
    return g_dl.active ? g_dl.kind : 0;
}

static bool isSnippingToolForeground() {
    HWND fg = GetForegroundWindow();
    if (!fg) return false;
    static HWND s_lastFg = nullptr;
    static bool s_lastMatch = false;
    static uint64_t s_lastTick = 0;
    uint64_t now = GetTickCount64();
    if (fg == s_lastFg && now - s_lastTick < 1000ULL) return s_lastMatch;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (!pid) { s_lastFg = fg; s_lastMatch = false; s_lastTick = now; return false; }
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!h) { s_lastFg = fg; s_lastMatch = false; s_lastTick = now; return false; }
    wchar_t path[MAX_PATH] = {};
    DWORD sz = MAX_PATH;
    bool match = false;
    if (QueryFullProcessImageNameW(h, 0, path, &sz)) {
        const wchar_t* base = wcsrchr(path, L'\\');
        base = base ? (base + 1) : path;
        match = _wcsicmp(base, L"ScreenClippingHost.exe") == 0 || _wcsicmp(base, L"SnippingTool.exe") == 0;
    }
    CloseHandle(h);
    s_lastFg = fg;
    s_lastMatch = match;
    s_lastTick = now;
    return match;
}

static void displayLockEnforce() {
    static bool s_snipReleased = false;
    if (isSnippingToolForeground()) {
        std::lock_guard<std::mutex> lk(g_dlMu);
        if (g_dl.active && !s_snipReleased) {
            ClipCursor(nullptr);
            s_snipReleased = true;
        }
        return;
    }
    s_snipReleased = false;
    std::lock_guard<std::mutex> lk(g_dlMu);
    if (!g_dl.active) return;
    RECT r = g_dl.rect;
    if (r.right <= r.left || r.bottom <= r.top) return;
    POINT pt{};
    if (GetCursorPos(&pt)) {
        bool inside = pt.x >= r.left && pt.x < r.right && pt.y >= r.top && pt.y < r.bottom;
        if (inside) {
            g_dl.lastCursor = pt;
            g_dl.hasLastCursor = true;
        } else {
            // Anything programmatic that moves the cursor out of the locked display (for example Windows
            // promoting a synthetic touch on the tablet/VDD display to legacy mouse messages) must not
            // drag the locked pointer around or onto the other display. Put it back exactly where it was
            // last seen inside the lock instead of clamping it to the nearest edge.
            int nx = pt.x, ny = pt.y;
            if (g_dl.hasLastCursor && g_dl.lastCursor.x >= r.left && g_dl.lastCursor.x < r.right &&
                g_dl.lastCursor.y >= r.top && g_dl.lastCursor.y < r.bottom) {
                nx = g_dl.lastCursor.x;
                ny = g_dl.lastCursor.y;
            } else {
                if (nx < r.left) nx = r.left;
                else if (nx >= r.right) nx = r.right - 1;
                if (ny < r.top) ny = r.top;
                else if (ny >= r.bottom) ny = r.bottom - 1;
            }
            SetCursorPos(nx, ny);
            g_dl.lastCursor = POINT{nx, ny};
            g_dl.hasLastCursor = true;
        }
    }
    RECT cur{};
    if (!GetClipCursor(&cur) || cur.left != r.left || cur.top != r.top || cur.right != r.right || cur.bottom != r.bottom) {
        ClipCursor(&r);
    }
}

static bool applyDisplayLock(const DisplayTarget& t, bool moveInto, const char* why, std::string& err) {
    if (unlockKeybind() < 0) {
        err = "display lock unavailable: no unlock hotkey registered";
        return false;
    }
    RECT r = t.rect;
    if (r.right <= r.left || r.bottom <= r.top) {
        err = "no target display";
        return false;
    }
    // Serialize the whole update with the 4 ms watchdog and release path so a target switch cannot be
    // overwritten by the old rect mid-flight.
    std::lock_guard<std::mutex> lk(g_dlMu);
    // End any in-flight tablet touch injection before the lock rectangle changes so a held contact can
    // never keep dragging a button on a different display or survive the lock switch.
    releaseInjectedTouch();
    // Decide whether the cursor must move before changing the clip (ClipCursor itself can clamp the
    // cursor onto the new rect's edge). Then apply the clip first so SetCursorPos is not clamped by an
    // old lock rectangle when switching targets (e.g. Tablet -> Laptop via Ctrl+[/Ctrl+]).
    bool needMove = false;
    if (moveInto) {
        POINT pt{};
        needMove = !GetCursorPos(&pt) || pt.x < r.left || pt.x >= r.right || pt.y < r.top || pt.y >= r.bottom;
    }
    if (!ClipCursor(&r)) {
        err = "display lock failed (ClipCursor)";
        return false;
    }
    if (needMove) {
        SetCursorPos(r.left + (r.right - r.left) / 2, r.top + (r.bottom - r.top) / 2);
    }
    g_dl.active = true;
    g_dl.rect = r;
    g_dl.kind = t.kind;
    g_dl.device = t.device;
    g_dl.label = t.label.empty() ? "Display" : t.label;
    g_dl.hasLastCursor = false;
    POINT curPt{};
    if (GetCursorPos(&curPt) && curPt.x >= r.left && curPt.x < r.right && curPt.y >= r.top && curPt.y < r.bottom) {
        g_dl.lastCursor = curPt;
        g_dl.hasLastCursor = true;
    }
    llog(std::string("display lock: locked to ") + t.label + " (" + t.device + ") rect=" +
         std::to_string(r.left) + "," + std::to_string(r.top) + "-" + std::to_string(r.right) + "," + std::to_string(r.bottom) +
         " by " + why + " hotkey=" + keybindLabel(unlockKeybind()));
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    return true;
}

static void releaseDisplayLock(const char* why) {
    bool was = false;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        was = g_dl.active;
        label = g_dl.label;
        g_dl.active = false;
        g_dl.kind = 0;
        g_dl.rect = RECT{};
        g_dl.device.clear();
        g_dl.label.clear();
        g_dl.hasLastCursor = false;
        ClipCursor(nullptr);
    }
    if (was) {
        llog(std::string("display lock: released from ") + label + " by " + why);
        if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
    }
}

static bool lockCurrentDisplayAtCursor(const char* why) {
    POINT pt{};
    if (!GetCursorPos(&pt)) {
        llog("display lock: hotkey failed to read cursor position");
        return false;
    }
    DisplayTarget t;
    if (!resolveDisplayAtPoint(pt, t)) {
        llog("display lock: hotkey found no display under cursor");
        return false;
    }
    std::string err;
    if (!applyDisplayLock(t, false, why, err)) {
        llog("display lock: " + err);
        return false;
    }
    return true;
}

// Ctrl+[: toggle Laptop / primary display lock (lock it, switch from another display, or unlock if already
// locked to Laptop).
static void handleDisplayLockLaptopHotkey() {
    if (displayLockActive() && displayLockKind() == 1) {
        releaseDisplayLock("hotkey laptop-lock");
        return;
    }
    DisplayTarget t;
    if (!resolveLaptopDisplay(t)) {
        llog("display lock: laptop-lock hotkey found no laptop display");
        return;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "hotkey laptop-lock", err)) llog("display lock: " + err);
}

// Ctrl+]: toggle Tablet / VDD display lock (lock it, switch from another display, or unlock if already
// locked to Tablet).
static void handleDisplayLockTabletHotkey() {
    if (displayLockActive() && displayLockKind() == 2) {
        releaseDisplayLock("hotkey tablet-lock");
        return;
    }
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) {
        llog("display lock: tablet-lock hotkey found no tablet display");
        return;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "hotkey tablet-lock", err)) llog("display lock: " + err);
}

// [ + ] chord: toggle lock on whichever display currently contains the cursor (second press releases).
static void handleDisplayLockChordHotkey() {
    if (displayLockActive()) {
        releaseDisplayLock("hotkey [ + ]");
        return;
    }
    lockCurrentDisplayAtCursor("hotkey [ + ]");
}

static void displayLockSnapshot(bool& active, int& kind, std::string& label) {
    std::lock_guard<std::mutex> lk(g_dlMu);
    active = g_dl.active;
    kind = g_dl.kind;
    label = g_dl.label;
}

static bool lockTabletFromDeck(std::string& msg) {
    bool active = false;
    int kind = 0;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        active = g_dl.active;
        kind = g_dl.kind;
        label = g_dl.label;
    }
    if (active) {
        msg = "display locked to " + label + " (" + keybindLabel(unlockKeybind()) + " to unlock)";
        return false;
    }
    DisplayTarget t;
    if (!resolveTabletDisplay(t)) {
        msg = "no tablet display found";
        return false;
    }
    std::string err;
    if (!applyDisplayLock(t, true, "tablet Display Lock", err)) {
        msg = err;
        return false;
    }
    msg = "display locked to Tablet (" + keybindLabel(unlockKeybind()) + " to unlock)";
    return true;
}

static void displayLockHandleDisplayChange() {
    bool active = false;
    std::string dev;
    int kind = 0;
    std::string label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        active = g_dl.active;
        dev = g_dl.device;
        kind = g_dl.kind;
        label = g_dl.label;
    }
    if (!active) return;
    DisplayTarget t;
    bool found = false;
    auto list = enumerateDisplaysForLock();
    for (auto& d : list) {
        if (!dev.empty() && _stricmp(d.device.c_str(), dev.c_str()) == 0) {
            t = d;
            found = true;
            break;
        }
    }
    if (!found) {
        if (kind == 2) {
            if (resolveTabletDisplay(t)) found = true;
        } else if (kind == 1) {
            if (resolveLaptopDisplay(t)) found = true;
        }
    }
    if (!found) {
        releaseDisplayLock("display removed");
        return;
    }
    t.kind = kind;
    t.label = label;
    {
        std::lock_guard<std::mutex> lk(g_dlMu);
        releaseInjectedTouch();
        g_dl.rect = t.rect;
        g_dl.device = t.device;
        g_dl.hasLastCursor = false;
    }
    ClipCursor(&t.rect);
    displayLockEnforce();
    llog("display lock: rect refreshed after display change (" + std::to_string(t.rect.left) + "," + std::to_string(t.rect.top) + "-" +
         std::to_string(t.rect.right) + "," + std::to_string(t.rect.bottom) + ")");
    if (g_hwnd) InvalidateRect(g_hwnd, nullptr, FALSE);
}

// Window behavior is vanilla Windows: no custom per-display placement/click routing,
// no Win+D interception or display-scoped Show Desktop, no smooth window animations,
// and no window teleport/swap operations or per-display window tracking.
static int monitorDpi(HMONITOR hm) {
    if (!hm) return 96;
    using Fn = HRESULT(WINAPI*)(HMONITOR, int, UINT*, UINT*);
    static Fn fn = []() -> Fn {
        HMODULE mod = GetModuleHandleW(L"shcore.dll");
        if (!mod) mod = LoadLibraryW(L"shcore.dll");
        return mod ? reinterpret_cast<Fn>(reinterpret_cast<void*>(GetProcAddress(mod, "GetDpiForMonitor"))) : nullptr;
    }();
    if (fn) {
        UINT dx = 96, dy = 96;
        if (SUCCEEDED(fn(hm, 0 /* MDT_EFFECTIVE_DPI */, &dx, &dy)) && dx >= 48 && dx <= 960) return (int)dx;
    }
    return 96;
}
