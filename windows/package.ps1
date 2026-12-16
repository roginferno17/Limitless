# Limitless single-file Windows host packager.
# Builds the Android APK (optional -SkipAndroid), builds release camera helpers, stages runtime
# payload (fonts, adb + DLLs, APK, camera helper) and embeds everything into dist\Limitless.exe.
param(
    [switch]$SkipAndroid,
    [string]$AdbDir = '',
    [switch]$NoShortcut
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$win = Join-Path $root 'windows'
$android = Join-Path $root 'android'

$cmake = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path $cmake)) {
    $cmd = Get-Command cmake.exe -ErrorAction SilentlyContinue
    if (-not $cmd) { throw 'cmake.exe not found (install Visual Studio CMake tools or add cmake to PATH)' }
    $cmake = $cmd.Source
}

if (-not $SkipAndroid) {
    Write-Host '== Building Limitless Android APK =='
    Push-Location $android
    try {
        & .\gradlew.bat assembleDebug
        if ($LASTEXITCODE -ne 0) { throw "gradlew assembleDebug failed ($LASTEXITCODE)" }
    } finally {
        Pop-Location
    }
}
$apk = Join-Path $android 'app\build\outputs\apk\debug\app-debug.apk'
if (-not (Test-Path $apk)) { throw "APK not found: $apk (run without -SkipAndroid)" }

$adbCandidates = @()
if ($AdbDir) { $adbCandidates += $AdbDir }
$adbCandidates += @(
    'C:\Users\Vishu\platform-tools',
    (Join-Path $env:LOCALAPPDATA 'Android\Sdk\platform-tools'),
    (Join-Path $env:USERPROFILE 'platform-tools')
)
$resolvedAdbDir = $null
foreach ($d in $adbCandidates) {
    if ($d -and (Test-Path (Join-Path $d 'adb.exe')) -and (Test-Path (Join-Path $d 'AdbWinApi.dll')) -and (Test-Path (Join-Path $d 'AdbWinUsbApi.dll'))) {
        $resolvedAdbDir = $d
        break
    }
}
if (-not $resolvedAdbDir) { throw 'Android platform-tools (adb.exe + AdbWinApi.dll + AdbWinUsbApi.dll) not found; pass -AdbDir <path>' }
Write-Host "Using platform-tools: $resolvedAdbDir"

Write-Host '== Building release camera helper + virtual camera DLL =='
$toolsBuild = Join-Path $win 'build\release-tools'
& $cmake -S $win -B $toolsBuild -G 'Visual Studio 17 2022' -A x64
if ($LASTEXITCODE -ne 0) { throw 'cmake configure (release tools) failed' }
& $cmake --build $toolsBuild --config Release --target limitless_camtool limitless_vcam_source
if ($LASTEXITCODE -ne 0) { throw 'cmake build (release tools) failed' }

$camtool = Join-Path $toolsBuild 'Release\limitless_camtool.exe'
$vcamDll = Join-Path $toolsBuild 'Release\limitless_vcam_source.dll'
if (-not (Test-Path $camtool)) { throw "missing $camtool" }
if (-not (Test-Path $vcamDll)) { throw "missing $vcamDll" }

Write-Host '== Staging runtime payload =='
$stage = Join-Path $win 'build\package-payload'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Path (Join-Path $stage 'fonts') -Force | Out-Null
Copy-Item (Join-Path $win 'assets\fonts\*.ttf') (Join-Path $stage 'fonts') -Force
Copy-Item (Join-Path $resolvedAdbDir 'adb.exe') $stage -Force
Copy-Item (Join-Path $resolvedAdbDir 'AdbWinApi.dll') $stage -Force
Copy-Item (Join-Path $resolvedAdbDir 'AdbWinUsbApi.dll') $stage -Force
if (Test-Path (Join-Path $resolvedAdbDir 'NOTICE.txt')) {
    Copy-Item (Join-Path $resolvedAdbDir 'NOTICE.txt') (Join-Path $stage 'adb-NOTICE.txt') -Force
} else {
    Set-Content -Path (Join-Path $stage 'adb-NOTICE.txt') -Value 'Android platform-tools (adb) - Apache License 2.0 - https://developer.android.com/tools/releases/platform-tools' -Encoding ASCII
}
Copy-Item $apk (Join-Path $stage 'limitless.apk') -Force
Copy-Item $camtool $stage -Force
Copy-Item $vcamDll $stage -Force

Write-Host '== Building single-file Limitless.exe =='
$pkgBuild = Join-Path $win 'build\package'
if (Test-Path $pkgBuild) { Remove-Item $pkgBuild -Recurse -Force }
& $cmake -S $win -B $pkgBuild -G 'Visual Studio 17 2022' -A x64 -DLIMITLESS_EMBED_RUNTIME=ON "-DLIMITLESS_RUNTIME_DIR=$stage"
if ($LASTEXITCODE -ne 0) { throw 'cmake configure (package) failed' }
& $cmake --build $pkgBuild --config Release --target Limitless
if ($LASTEXITCODE -ne 0) { throw 'cmake build (package) failed' }

$builtExe = Join-Path $pkgBuild 'Release\Limitless.exe'
if (-not (Test-Path $builtExe)) { throw "missing $builtExe" }
$dist = Join-Path $root 'dist'
New-Item -ItemType Directory -Path $dist -Force | Out-Null
$distExe = Join-Path $dist 'Limitless.exe'
Copy-Item $builtExe $distExe -Force
Copy-Item (Join-Path $root 'THIRD_PARTY_NOTICES.md') (Join-Path $dist 'THIRD_PARTY_NOTICES.md') -Force
Copy-Item (Join-Path $stage 'adb-NOTICE.txt') (Join-Path $dist 'adb-NOTICE.txt') -Force

if (-not $NoShortcut) {
    try {
        $desktop = [Environment]::GetFolderPath('Desktop')
        if ($desktop -and (Test-Path $desktop)) {
            $lnk = Join-Path $desktop 'Limitless.lnk'
            $ws = New-Object -ComObject WScript.Shell
            $sc = $ws.CreateShortcut($lnk)
            $sc.TargetPath = $distExe
            $sc.WorkingDirectory = $dist
            $sc.IconLocation = "$distExe,0"
            $sc.Description = 'Limitless - Expand beyond the limits'
            $sc.Save()
            Write-Host "Desktop shortcut: $lnk"
        }
    } catch {
        Write-Warning "Could not create desktop shortcut: $_"
    }
}

$sizeMb = [Math]::Round((Get-Item $distExe).Length / 1MB, 2)
Write-Host "PACKAGED: $distExe ($sizeMb MB)"
