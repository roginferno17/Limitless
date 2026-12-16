# Limitless - one-time install of the signed Virtual Display Driver (VirtualDrivers/Virtual-Display-Driver 26.12.3, MIT)
# and setup of the extended-display topology (laptop panel = primary, VDD = extended 1920x1200@120 on the right).
#
# Run elevated (UAC). During the driver import Windows Security shows a "Would you like to install this
# device software?" prompt for "MikeTheTech Display adapters" (SignPath Foundation) - click Install.
# Verified working on 2026-12-15 (driver imported as oem168.inf, device ROOT\MTTVDD\0000 installed
# without reboot, modes 1920x1200@120/60, 1920x1080@60 (USB2 Auto Lite), 2560x1600@120/60, 1600x1000@120/60, topology saved).
$ErrorActionPreference = 'Continue'
$dst = 'C:\VirtualDisplayDriver'
$result = Join-Path $dst 'install_result.txt'
$log = New-Object System.Collections.Generic.List[string]
try {
    $src = Join-Path $PSScriptRoot 'vdd-26.12.3'
    New-Item -ItemType Directory -Force -Path $dst | Out-Null
    Copy-Item (Join-Path $src 'MttVDD.cat'), (Join-Path $src 'MttVDD.dll'), (Join-Path $src 'MttVDD.inf') $dst -Force
    Copy-Item (Join-Path $PSScriptRoot 'limitless_vdd_settings.xml') (Join-Path $dst 'vdd_settings.xml') -Force

    $inf = Join-Path $dst 'MttVDD.inf'
    $log | Set-Content -Path $result -Encoding UTF8
    # Stage/import the driver package. This can raise the Windows Security trust prompt (click Install).
    $pnp = & pnputil.exe /add-driver $inf 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
        $log.Add("WARN: pnputil /add-driver rc=$LASTEXITCODE (package may already be staged) out=" + ($pnp -replace "`r?`n", " | "))
    } else {
        $log.Add("pnputil /add-driver rc=0 out=" + ($pnp -replace "`r?`n", " | "))
    }
    $log | Set-Content -Path $result -Encoding UTF8

    Add-Type -TypeDefinition @"
using System; using System.Runtime.InteropServices; using System.Text;
public static class LimitlessVdd {
  [StructLayout(LayoutKind.Sequential)]
  public struct SP_DEVINFO_DATA { public uint cbSize; public Guid ClassGuid; public uint DevInst; public IntPtr Reserved; }
  [StructLayout(LayoutKind.Sequential)] public struct LUID { public uint Low; public int High; }
  [StructLayout(LayoutKind.Sequential)] public struct RATIONAL { public uint Num; public uint Den; }
  [StructLayout(LayoutKind.Sequential)] public struct SRC_INFO { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint statusFlags; }
  [StructLayout(LayoutKind.Sequential)] public struct TGT_INFO { public LUID adapterId; public uint id; public uint modeInfoIdx; public uint outputTech; public uint rotation; public uint scaling; public RATIONAL refresh; public uint scanLine; public int targetAvailable; public uint statusFlags; }
  [StructLayout(LayoutKind.Sequential)] public struct PATH_INFO { public SRC_INFO sourceInfo; public TGT_INFO targetInfo; public uint flags; }
  [StructLayout(LayoutKind.Sequential)] public struct MODE_INFO { public uint infoType; public uint id; public LUID adapterId; [MarshalAs(UnmanagedType.ByValArray, SizeConst=48)] public byte[] pad; }
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid g, IntPtr h);
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool SetupDiCreateDeviceInfo(IntPtr s, string n, ref Guid g, string d, IntPtr h, uint f, ref SP_DEVINFO_DATA i);
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool SetupDiSetDeviceRegistryProperty(IntPtr s, ref SP_DEVINFO_DATA i, uint p, byte[] b, uint n);
  [DllImport("setupapi.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool SetupDiCallClassInstaller(uint f, IntPtr s, ref SP_DEVINFO_DATA i);
  [DllImport("setupapi.dll", SetLastError=true)] public static extern bool SetupDiDestroyDeviceInfoList(IntPtr s);
  [DllImport("newdev.dll", CharSet=CharSet.Unicode, SetLastError=true)] public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr h, string id, string inf, uint flags, out bool reboot);
  [DllImport("user32.dll")] public static extern int SetDisplayConfig(uint numPath, IntPtr paths, uint numModes, IntPtr modes, uint flags);
  [DllImport("user32.dll")] public static extern int SetDisplayConfig(uint numPath, [In] PATH_INFO[] paths, uint numModes, [In] MODE_INFO[] modes, uint flags);
  [DllImport("user32.dll")] public static extern int GetDisplayConfigBufferSizes(uint flags, out uint numPath, out uint numMode);
  [DllImport("user32.dll")] public static extern int QueryDisplayConfig(uint flags, ref uint numPath, [In, Out] PATH_INFO[] paths, ref uint numMode, [In, Out] MODE_INFO[] modes, IntPtr topoId);
  public static string InstallDevice(string inf) {
    Guid g = new Guid("4d36e968-e325-11ce-bfc1-08002be10318");
    IntPtr set = SetupDiCreateDeviceInfoList(ref g, IntPtr.Zero);
    if (set == IntPtr.Zero) return "SetupDiCreateDeviceInfoList failed " + Marshal.GetLastWin32Error();
    var did = new SP_DEVINFO_DATA(); did.cbSize = (uint)Marshal.SizeOf(typeof(SP_DEVINFO_DATA));
    if (!SetupDiCreateDeviceInfo(set, "MttVDD", ref g, "Limitless Virtual Display", IntPtr.Zero, 0x01, ref did)) {
      int e = Marshal.GetLastWin32Error(); SetupDiDestroyDeviceInfoList(set); return "CreateDeviceInfo failed " + e;
    }
    byte[] hwid = Encoding.Unicode.GetBytes("Root\\MttVDD\0\0");
    if (!SetupDiSetDeviceRegistryProperty(set, ref did, 0x01, hwid, (uint)hwid.Length)) {
      int e = Marshal.GetLastWin32Error(); SetupDiDestroyDeviceInfoList(set); return "SetHwId failed " + e;
    }
    bool ok = SetupDiCallClassInstaller(0x19, set, ref did);
    int err = Marshal.GetLastWin32Error();
    SetupDiDestroyDeviceInfoList(set);
    if (!ok) return "RegisterDevice failed " + err;
    bool reboot = false;
    bool up = UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, "Root\\MttVDD", inf, 0x01, out reboot);
    return "device registered; UpdateDriver=" + up + " win32=" + Marshal.GetLastWin32Error() + " reboot=" + reboot;
  }
  public static string ExtendAndSave() {
    int rc = SetDisplayConfig(0, IntPtr.Zero, 0, IntPtr.Zero, 0x84); // TOPOLOGY_EXTEND | APPLY
    if (rc != 0) return "extend rc=" + rc;
    uint np, nm;
    rc = GetDisplayConfigBufferSizes(2, out np, out nm);
    if (rc != 0) return "extend ok; buffer sizes rc=" + rc;
    var paths = new PATH_INFO[np]; var modes = new MODE_INFO[nm];
    rc = QueryDisplayConfig(2, ref np, paths, ref nm, modes, IntPtr.Zero);
    if (rc != 0) return "extend ok; query rc=" + rc;
    int rc2 = SetDisplayConfig(np, paths, nm, modes, 0x6A0); // USE_SUPPLIED | APPLY | SAVE_TO_DATABASE | ALLOW_CHANGES
    return "extend ok; save rc=" + rc2;
  }
}
"@
    $existing = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object { $_.InstanceId -like 'ROOT\MTTVDD\*' }
    if ($existing) {
        $log.Add("existing VDD root device found: " + (($existing | ForEach-Object { "$($_.InstanceId) [$($_.Status)]" }) -join ', ') + " - skipping device registration")
    } else {
        $r = [LimitlessVdd]::InstallDevice($inf)
        $log.Add($r)
    }
    $log | Set-Content -Path $result -Encoding UTF8
    Start-Sleep -Seconds 2
    $t = [LimitlessVdd]::ExtendAndSave()
    $log.Add("topology: $t")
    $devs = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { "$($_.FriendlyName) [$($_.InstanceId)] status=$($_.Status)" }
    $log.Add("display devices: " + ($devs -join " ;; "))
} catch {
    $log.Add("ERROR: $($_.Exception.Message)")
}
$log | Set-Content -Path $result -Encoding UTF8
if ($log -match '^ERROR:') { exit 1 }
