// Limitless camera helper (elevated utility).
//
// Commands:
//   disable <outFile>   Disable all present physical camera PnP devices, write their instance IDs to outFile.
//   enable  <inFile>    Re-enable the camera instance IDs listed in inFile.
//   register-vcam <dllSrc>   Copy the virtual camera source DLL into ProgramData and register its COM CLSID (HKLM).
//   unregister-vcam     Unregister the virtual camera COM CLSID.
//
// Only camera-class PnP devices are touched (temporarily, restored on camera override off / host exit / crash recovery).
#include <windows.h>
#include <setupapi.h>
#include <devguid.h>
#include <cfgmgr32.h>
#include <shellapi.h>
#include <aclapi.h>

#include <cstdio>
#include <string>
#include <vector>

#ifndef CM_LOCATE_DEVNODE_PHANTOM
#define CM_LOCATE_DEVNODE_PHANTOM 0x00000001
#endif
#ifndef CM_LOCATE_DEVNODE_NORMAL
#define CM_LOCATE_DEVNODE_NORMAL 0x00000000
#endif

static const wchar_t* kClsidStr = L"{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}";

static std::vector<std::wstring> readLines(const std::wstring& path) {
    std::vector<std::wstring> out;
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) return out;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len > 0 && len < 1024 * 1024) {
        std::string data((size_t)len, '\0');
        fread(data.data(), 1, data.size(), f);
        size_t start = 0;
        while (start < data.size()) {
            size_t end = data.find('\n', start);
            if (end == std::string::npos) end = data.size();
            std::string line = data.substr(start, end - start);
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' ')) line.pop_back();
            if (!line.empty()) {
                int n = MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0);
                if (n > 0) {
                    std::wstring ws((size_t)n, L'\0');
                    MultiByteToWideChar(CP_UTF8, 0, line.c_str(), (int)line.size(), ws.data(), n);
                    out.push_back(ws);
                }
            }
            start = end + 1;
        }
    }
    fclose(f);
    return out;
}

static bool writeLines(const std::wstring& path, const std::vector<std::wstring>& lines) {
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"wb") != 0 || !f) return false;
    for (auto& line : lines) {
        int n = WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), nullptr, 0, nullptr, nullptr);
        if (n > 0) {
            std::string s((size_t)n, '\0');
            WideCharToMultiByte(CP_UTF8, 0, line.c_str(), (int)line.size(), s.data(), n, nullptr, nullptr);
            fwrite(s.data(), 1, s.size(), f);
        }
        fputc('\n', f);
    }
    fclose(f);
    return true;
}

static std::wstring getFriendlyName(HDEVINFO devs, SP_DEVINFO_DATA& did) {
    wchar_t buf[512] = {};
    DWORD type = 0;
    if (SetupDiGetDeviceRegistryPropertyW(devs, &did, SPDRP_FRIENDLYNAME, &type, (PBYTE)buf, sizeof(buf), nullptr) && buf[0])
        return buf;
    if (SetupDiGetDeviceRegistryPropertyW(devs, &did, SPDRP_DEVICEDESC, &type, (PBYTE)buf, sizeof(buf), nullptr) && buf[0])
        return buf;
    return L"";
}

static bool grantReadAccess(const std::wstring& path) {
    // Grant LOCAL SERVICE (S-1-5-19) and LOCAL SYSTEM (S-1-5-18) read/execute, and Users RX, so the
    // Frame Server services can load the COM DLL from ProgramData.
    std::wstring dir = path;
    size_t slash = dir.find_last_of(L"\\/");
    if (slash != std::wstring::npos) dir.resize(slash);
    std::wstring cmd = L"icacls \"" + dir + L"\" /grant *S-1-5-18:(OI)(CI)F *S-1-5-19:(OI)(CI)RX *S-1-5-32-545:(OI)(CI)RX /T /Q";
    wchar_t sys[MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    std::wstring icacls = std::wstring(sys) + L"\\icacls.exe";
    std::wstring params = cmd.substr(cmd.find(L' ') + 1);
    SHELLEXECUTEINFOW sei{sizeof(sei)};
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_FLAG_NO_UI;
    sei.lpFile = icacls.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (ShellExecuteExW(&sei) && sei.hProcess) {
        WaitForSingleObject(sei.hProcess, 10000);
        CloseHandle(sei.hProcess);
    }
    return true;
}

static int cmdDisable(const std::wstring& outPath) {
    std::vector<std::wstring> disabled;
    HDEVINFO devs = SetupDiGetClassDevsW(&GUID_DEVCLASS_CAMERA, nullptr, nullptr, DIGCF_PRESENT);
    if (devs == INVALID_HANDLE_VALUE) return 2;
    SP_DEVINFO_DATA did{};
    did.cbSize = sizeof(did);
    for (DWORD i = 0; SetupDiEnumDeviceInfo(devs, i, &did); i++) {
        wchar_t id[512] = {};
        if (!SetupDiGetDeviceInstanceIdW(devs, &did, id, 512, nullptr)) continue;
        std::wstring ids(id), name = getFriendlyName(devs, did);
        if (ids.rfind(L"SWD\\", 0) == 0) continue;
        if (name.find(L"Limitless") != std::wstring::npos || name.find(L"Virtual Camera") != std::wstring::npos) continue;
        DEVINST dev = 0;
        if (CM_Locate_DevNodeW(&dev, id, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS) continue;
        ULONG status = 0, problem = 0;
        if (CM_Get_DevNode_Status(&status, &problem, dev, 0) == CR_SUCCESS && problem == CM_PROB_DISABLED) continue;
        CONFIGRET cr = CM_Disable_DevNode(dev, 0);
        if (cr == CR_SUCCESS) disabled.push_back(ids);
    }
    SetupDiDestroyDeviceInfoList(devs);
    writeLines(outPath, disabled);
    return 0;
}

static int cmdEnable(const std::wstring& inPath) {
    auto ids = readLines(inPath);
    int failed = 0;
    for (auto& id : ids) {
        DEVINST dev = 0;
        CONFIGRET cr = CM_Locate_DevNodeW(&dev, (DEVINSTID_W)id.c_str(), CM_LOCATE_DEVNODE_NORMAL);
        if (cr != CR_SUCCESS) cr = CM_Locate_DevNodeW(&dev, (DEVINSTID_W)id.c_str(), CM_LOCATE_DEVNODE_PHANTOM);
        if (cr != CR_SUCCESS) { failed++; continue; }
        cr = CM_Enable_DevNode(dev, 0);
        if (cr != CR_SUCCESS) failed++;
    }
    return failed == 0 ? 0 : 1;
}

static int cmdRegisterVcam(const std::wstring& dllSrc) {
    wchar_t programData[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"ProgramData", programData, MAX_PATH)) wcscpy_s(programData, L"C:\\ProgramData");
    std::wstring dir = std::wstring(programData) + L"\\Limitless";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring dest = dir + L"\\limitless_vcam_source.dll";
    if (_wcsicmp(dllSrc.c_str(), dest.c_str()) != 0) {
        bool copied = false;
        for (int i = 0; i < 10 && !copied; i++) {
            if (CopyFileW(dllSrc.c_str(), dest.c_str(), FALSE)) { copied = true; break; }
            Sleep(100);
        }
        if (!copied) {
            // DLL may be loaded by a reader / Frame Server; rename it out of the way and copy fresh.
            std::wstring backup = dest + L".old." + std::to_wstring(GetTickCount64());
            if (MoveFileExW(dest.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING)) {
                copied = CopyFileW(dllSrc.c_str(), dest.c_str(), FALSE) != FALSE;
            }
        }
        if (!copied) return 3;
    }
    grantReadAccess(dest);
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidStr + L"\\InprocServer32";
    HKEY hk = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr);
    if (rc != ERROR_SUCCESS) return 4;
    DWORD bytes = (DWORD)((dest.size() + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(hk, nullptr, 0, REG_SZ, (const BYTE*)dest.c_str(), bytes);
    const wchar_t* threading = L"Both";
    if (rc == ERROR_SUCCESS)
        rc = RegSetValueExW(hk, L"ThreadingModel", 0, REG_SZ, (const BYTE*)threading, (DWORD)((wcslen(threading) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS ? 0 : 5;
}

static int cmdUnregisterVcam() {
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidStr;
    RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str());
    return 0;
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv || argc < 2) return 1;
    int rc = 1;
    std::wstring cmd = argv[1];
    if (cmd == L"disable" && argc >= 3) rc = cmdDisable(argv[2]);
    else if (cmd == L"enable" && argc >= 3) rc = cmdEnable(argv[2]);
    else if (cmd == L"register-vcam" && argc >= 3) rc = cmdRegisterVcam(argv[2]);
    else if (cmd == L"unregister-vcam") rc = cmdUnregisterVcam();
    LocalFree(argv);
    return rc;
}
