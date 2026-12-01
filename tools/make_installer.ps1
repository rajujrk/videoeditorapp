<#
.SYNOPSIS
    Builds TechieVideoEditor on Windows and packages build\installer\TechieVideoEditor-Setup.exe.

.DESCRIPTION
    1. Configures and builds the `windows-release` CMake preset.
    2. Stages TechieVideoEditor.exe, tve-pluginscan.exe, DLLs, and licenses.
    3. Runs windeployqt to bundle Qt runtime DLLs, platform plugins, and QML modules.
    4. Compiles tools\installer.iss with Inno Setup (ISCC.exe).

.EXAMPLE
    $env:VCPKG_ROOT = "C:\vcpkg"
    .\tools\make_installer.ps1 -QtDir "C:\Qt\6.8.0\msvc2022_64"
#>
[CmdletBinding()]
param(
    [string]$QtDir = $env:QT_PREFIX,
    [string]$InnoSetup = "",
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

function Write-Step([string]$Message) {
    Write-Host "`n== $Message" -ForegroundColor Cyan
}

$Root = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
Set-Location $Root

if (-not $env:VCPKG_ROOT) {
    throw "VCPKG_ROOT is not set. Point it to your vcpkg checkout (e.g. `$env:VCPKG_ROOT = 'C:\vcpkg')."
}

if (-not $QtDir) {
    $candidates = Get-ChildItem -Path "C:\Qt\6.*\msvc2022_64" -Directory -ErrorAction SilentlyContinue |
                  Sort-Object Name -Descending
    if ($candidates) { $QtDir = $candidates[0].FullName }
}
if (-not $QtDir -or -not (Test-Path (Join-Path $QtDir "bin\windeployqt.exe"))) {
    throw "Qt 6 MSVC installation not found. Pass -QtDir 'C:\Qt\6.x.x\msvc2022_64' or set `$env:QT_PREFIX."
}

$WinDeployQt = Join-Path $QtDir "bin\windeployqt.exe"

# Extract project version from CMakeLists.txt
$Version = "0.0.1"
$cmakeText = Get-Content (Join-Path $Root "CMakeLists.txt") -Raw
if ($cmakeText -match "VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)") {
    $Version = $Matches[1]
}

$BuildDir = Join-Path $Root "build\windows-release"
$StageDir = Join-Path $Root "build\win-stage"
$OutDir   = Join-Path $Root "build\installer"

if (-not $SkipBuild) {
    Write-Step "Configuring & building (windows-release)"
    if (-not (Test-Path (Join-Path $BuildDir "CMakeCache.txt"))) {
        cmake --preset windows-release -DCMAKE_PREFIX_PATH="$QtDir"
        if ($LASTEXITCODE -ne 0) { throw "CMake configure failed." }
    }
    cmake --build --preset windows-release
    if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }
}

$AppExe = Join-Path $BuildDir "app\TechieVideoEditor.exe"
$ScanExe = Join-Path $BuildDir "app\tve-pluginscan.exe"
if (-not (Test-Path $AppExe)) { throw "Built executable not found: $AppExe" }

Write-Step "Staging binaries and licences"
if (Test-Path $StageDir) { Remove-Item -Recurse -Force $StageDir }
New-Item -ItemType Directory -Force (Join-Path $StageDir "licenses") | Out-Null

Copy-Item $AppExe $StageDir
if (Test-Path $ScanExe) { Copy-Item $ScanExe $StageDir }
Copy-Item (Join-Path $BuildDir "app\*.dll") $StageDir -ErrorAction SilentlyContinue
Copy-Item (Join-Path $Root "licenses\*.txt") (Join-Path $StageDir "licenses") -ErrorAction SilentlyContinue

Write-Step "Deploying Qt runtime and QML modules (windeployqt)"
& $WinDeployQt `
    --release `
    --qmldir (Join-Path $Root "app") `
    --qmldir (Join-Path $Root "ui") `
    --no-translations `
    --no-compiler-runtime `
    (Join-Path $StageDir "TechieVideoEditor.exe")
if ($LASTEXITCODE -ne 0) { throw "windeployqt failed." }

# Locate Inno Setup compiler
if (-not $InnoSetup) {
    $isccCmd = Get-Command iscc -ErrorAction SilentlyContinue
    if ($isccCmd) {
        $InnoSetup = $isccCmd.Source
    } else {
        $defaultPaths = @(
            "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
            "${env:ProgramFiles}\Inno Setup 6\ISCC.exe"
        )
        $InnoSetup = $defaultPaths | Where-Object { Test-Path $_ } | Select-Object -First 1
    }
}
if (-not $InnoSetup -or -not (Test-Path $InnoSetup)) {
    throw "Inno Setup 6 (ISCC.exe) not found. Install from https://jrsoftware.org/isinfo.php or pass -InnoSetup."
}

Write-Step "Building TechieVideoEditor-Setup.exe (v$Version)"
New-Item -ItemType Directory -Force $OutDir | Out-Null
& $InnoSetup `
    "/DAppVersion=$Version" `
    "/DStageDir=$StageDir" `
    "/DOutputDir=$OutDir" `
    (Join-Path $Root "tools\installer.iss")
if ($LASTEXITCODE -ne 0) { throw "Inno Setup compilation failed." }

$SetupExe = Join-Path $OutDir "TechieVideoEditor-Setup.exe"
Write-Host "`nDone: $SetupExe" -ForegroundColor Green
