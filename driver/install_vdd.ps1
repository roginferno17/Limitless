# Limitless - one-time install of the signed Virtual Display Driver (VirtualDrivers/Virtual-Display-Driver 26.12.3, MIT).
# Must run elevated (UAC). Stages the release-signed driver package, creates Root\MttVDD and applies Limitless vdd_settings.xml.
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
    $log | Set-Content -Path $result -Encoding UTF8   # mark "running"
    $pnp = & pnputil.exe /add-driver $inf 2>&1 | Out-String
    $log.Add("pnputil /add-driver rc=$LASTEXITCODE out=" + ($pnp -replace "\r?\n", " | "))
    $log | Set-Content -Path $result -Encoding UTF8

    Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class LimitlessNewDev {
    [DllImport("newdev.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    public static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr hwndParent, string HardwareId, string FullInfPath, uint InstallFlags, out bool bRebootRequired);
}
"@
    $reboot = $false
    $ok = [LimitlessNewDev]::UpdateDriverForPlugAndPlayDevicesW([IntPtr]::Zero, 'Root\MttVDD', $inf, 0x00000001, [ref]$reboot)
    $err = [System.Runtime.InteropServices.Marshal]::GetLastWin32Error()
    $log.Add("UpdateDriver ok=$ok win32=$err reboot=$reboot")
    Start-Sleep -Seconds 2
    $devs = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | ForEach-Object { "$($_.FriendlyName) [$($_.InstanceId)] status=$($_.Status)" }
    $log.Add("display devices: " + ($devs -join " ;; "))
} catch {
    $log.Add("ERROR: $($_.Exception.Message)")
}
$log | Set-Content -Path $result -Encoding UTF8
