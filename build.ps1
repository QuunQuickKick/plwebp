#requires -Version 5.1
# SPDX-License-Identifier: BSD-3-Clause
# Copyright (c) 2026 QQK
<#
.SYNOPSIS
  Builds libwebp (static) and the plwebp front-end plwebp.exe for Windows x64
  and packages them into .\dist.

.DESCRIPTION
  Requirements:
    * Visual Studio 2022 Build Tools (or VS 2022) with the C++ x64 toolchain
      and the bundled CMake + Ninja (both ship with the VS installer).
    * Git, PowerShell 5.1+.
    * Python 3 with the packages in tests\requirements.txt for the optional
      end-to-end tests (created in .\.venv).

  libwebp is a submodule pinned to v1.6.0 plus post-release fixes (f15e2860).
It is built as static libraries
  (webp, webpmux, sharpyuv) with the /MT runtime and installed into
  build\webp-install, where the plwebp build picks up its headers and .lib
  files.

.PARAMETER Clean
  Remove .\build and .\dist before building.

.PARAMETER SkipTests
  Do not run the Python end-to-end tests after packaging.

.NOTES
  The version is read from the repository-root VERSION file (single source of
  truth). Use tools\release.ps1 to update the version and create a release tag.
#>
[CmdletBinding()]
param(
  [switch]$Clean,
  [switch]$SkipTests
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$buildDir = Join-Path $root 'build'
$distDir = Join-Path $root 'dist'
$webpVersion = '1.6.0'
$webpCommit = 'f15e2860397ed71c3c7970ffe658cd491f0f5a97'

# Version: single source of truth is the repository-root VERSION file.
$versionFile = Join-Path $root 'VERSION'
if (-not (Test-Path -LiteralPath $versionFile)) {
  Write-Host 'ERROR: VERSION file not found.' -ForegroundColor Red
  exit 1
}
$plwebpVersion = ([System.IO.File]::ReadAllText($versionFile)).Trim()
if ($plwebpVersion -notmatch '^[0-9]+\.[0-9]+\.[0-9]+(-[0-9A-Za-z.-]+)?(\+[0-9A-Za-z.-]+)?$') {
  Write-Host "ERROR: invalid version '$plwebpVersion' in VERSION (expected SemVer such as 0.1.0)" -ForegroundColor Red
  exit 1
}

function Write-Step([string]$msg) {
  Write-Host ''
  Write-Host "=== $msg ===" -ForegroundColor Cyan
}

function Fail([string]$msg) {
  Write-Host "ERROR: $msg" -ForegroundColor Red
  exit 1
}

# Verify VERSION / README.md / docs\build.md consistency before building.
$checkVersionScript = Join-Path $root 'tools\check-version.ps1'
if (-not (Test-Path -LiteralPath $checkVersionScript)) { Fail 'tools\check-version.ps1 not found.' }
& $checkVersionScript
if ($LASTEXITCODE -ne 0) { Fail 'version consistency check failed.' }

# Verify that the vendored common core matches its fixed-commit pin file.
$checkCommonScript = Join-Path $root 'common\pltools-common\tools\check-import.ps1'
if (-not (Test-Path -LiteralPath $checkCommonScript)) { Fail 'common core check-import.ps1 not found.' }
& $checkCommonScript
if ($LASTEXITCODE -ne 0) { Fail 'common core snapshot check failed.' }

# --- Locate Visual Studio Build Tools --------------------------------------
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { Fail 'vswhere.exe not found. Install Visual Studio 2022 Build Tools.' }
$vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsPath) { Fail 'No Visual Studio installation with the C++ x64 toolchain was found.' }
$vsPath = ($vsPath | Select-Object -First 1).Trim()
$vsDevCmd = Join-Path $vsPath 'Common7\Tools\VsDevCmd.bat'
$cmake = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Join-Path $vsPath 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
if (-not (Test-Path $cmake)) { $cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source }
if (-not (Test-Path $ninja)) { $ninja = (Get-Command ninja -ErrorAction SilentlyContinue).Source }
if (-not $cmake -or -not $ninja) { Fail 'cmake.exe / ninja.exe not found.' }
if (-not (Test-Path $vsDevCmd)) { Fail "VsDevCmd.bat not found at $vsDevCmd" }

if ($Clean) {
  Write-Step 'Cleaning build/ and dist/'
  foreach ($d in @($buildDir, $distDir)) {
    if (Test-Path $d) { Remove-Item -Recurse -Force $d }
  }
}
if (-not (Test-Path $buildDir)) { New-Item -ItemType Directory -Path $buildDir | Out-Null }

Write-Host "Visual Studio : $vsPath"
Write-Host "CMake         : $cmake"
Write-Host "Ninja         : $ninja"
Write-Host "Version       : $plwebpVersion"

function Invoke-DevStep {
  param([string]$Name, [string]$CommandLine)
  $bat = Join-Path $env:TEMP ("plwebp_build_step_" + [guid]::NewGuid().ToString('N') + ".bat")
  $log = Join-Path $buildDir "$Name.log"
  if (-not (Test-Path $buildDir)) { New-Item -ItemType Directory -Path $buildDir | Out-Null }
  $content = "@echo off`r`ncall `"$vsDevCmd`" -arch=x64 -host_arch=x64 -no_logo >nul 2>&1`r`nif errorlevel 1 exit /b 1`r`n$CommandLine`r`n"
  Set-Content -Path $bat -Value $content -Encoding OEM
  $prev = $ErrorActionPreference
  $ErrorActionPreference = 'Continue'
  try {
    & cmd.exe /d /c "`"$bat`"" *> $log
    $code = $LASTEXITCODE
  } finally {
    $ErrorActionPreference = $prev
    Remove-Item -Force -ErrorAction SilentlyContinue $bat
  }
  if ($code -ne 0) {
    Write-Host "--- last lines of $log ---" -ForegroundColor Yellow
    Get-Content $log -Tail 40 | ForEach-Object { Write-Host $_ }
    Fail "Step '$Name' failed with exit code $code"
  }
  Write-Host "  $Name : ok"
}

# --- 1. Submodule (libwebp) -------------------------------------------------
Write-Step "1/5 Preparing libwebp submodule (v$webpVersion)"
if (-not (Test-Path (Join-Path $root 'libwebp\CMakeLists.txt'))) {
  if (Test-Path (Join-Path $root '.git')) {
    Write-Host '  initializing submodule: libwebp'
    & git -C $root submodule update --init --depth 1 --recommend-shallow libwebp
    if ($LASTEXITCODE -ne 0) {
      Write-Host '  shallow update failed; retrying without --depth ...'
      & git -C $root submodule update --init libwebp
    }
    if ($LASTEXITCODE -ne 0) { Fail 'git submodule update failed' }
  }
}
if (-not (Test-Path (Join-Path $root 'libwebp\CMakeLists.txt'))) {
  Fail "libwebp submodule source not found at libwebp. Run 'git submodule update --init libwebp' first."
}
$libwebpHead = (& git -C (Join-Path $root 'libwebp') rev-parse HEAD 2>$null)
if ($LASTEXITCODE -eq 0 -and $libwebpHead) {
  $libwebpHead = $libwebpHead.Trim()
  if ($libwebpHead -ne $webpCommit) {
    Fail "libwebp checkout is $libwebpHead but this build pins v$webpVersion ($webpCommit). Update the submodule, build.ps1 and the license/notice docs together."
  }
}
Write-Host "  libwebp : $webpVersion ($webpCommit)"

$rootFwd = $root -replace '\\', '/'
$trimInclude = (Join-Path $root 'plwebp\trim_paths.cmake') -replace '\\', '/'
$trimArgs = "-DCMAKE_PROJECT_INCLUDE=`"$trimInclude`" -DPLWEBP_TRIM_ROOT=`"$rootFwd`""
$cmakeFwd = $cmake -replace '\\', '/'
$ninjaFwd = $ninja -replace '\\', '/'

# --- 2. libwebp (static) -----------------------------------------------------
Write-Step '2/5 Building libwebp / libwebpmux / libsharpyuv (static, MSVC /MT)'
$webpBuild = Join-Path $buildDir 'libwebp'
$webpInstall = Join-Path $buildDir 'webp-install'
$webpCfg = @(
  "`"$cmakeFwd`" -S `"$rootFwd/libwebp`" -B `"$($webpBuild -replace '\\','/')`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninjaFwd`"",
  '-DCMAKE_BUILD_TYPE=Release',
  '-DBUILD_SHARED_LIBS=OFF',
  '-DWEBP_BUILD_ANIM_UTILS=OFF',
  '-DWEBP_BUILD_CWEBP=OFF',
  '-DWEBP_BUILD_DWEBP=OFF',
  '-DWEBP_BUILD_GIF2WEBP=OFF',
  '-DWEBP_BUILD_IMG2WEBP=OFF',
  '-DWEBP_BUILD_VWEBP=OFF',
  '-DWEBP_BUILD_WEBPINFO=OFF',
  '-DWEBP_BUILD_WEBPMUX=OFF',
  '-DWEBP_BUILD_EXTRAS=OFF',
  '-DWEBP_BUILD_WEBP_JS=OFF',
  '-DWEBP_BUILD_FUZZTEST=OFF',
  '-DWEBP_BUILD_LIBWEBPMUX=ON',
  '-DWEBP_USE_THREAD=ON',
  '-DWEBP_ENABLE_SIMD=ON',
  '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded',
  $trimArgs
) -join ' '
Invoke-DevStep 'libwebp-configure' $webpCfg
Invoke-DevStep 'libwebp-build' ("`"$cmakeFwd`" --build `"$($webpBuild -replace '\\','/')`" --parallel")
if (Test-Path $webpInstall) { Remove-Item -Recurse -Force $webpInstall }
Invoke-DevStep 'libwebp-install' ("`"$cmakeFwd`" --install `"$($webpBuild -replace '\\','/')`" --prefix `"$($webpInstall -replace '\\','/')`"")
foreach ($libName in @('libwebp.lib', 'libwebpmux.lib', 'libsharpyuv.lib')) {
  $libPath = Join-Path $webpInstall "lib\$libName"
  if (-not (Test-Path -LiteralPath $libPath)) { Fail "libwebp library not found: $libPath" }
}

# --- 3. plwebp (PhotoLab-compatible front-end) ------------------------------
Write-Step '3/5 Building plwebp.exe (front-end)'
$wrapperSrc = (Join-Path $root 'plwebp') -replace '\\', '/'
$wrapperBuild = (Join-Path $buildDir 'plwebp') -replace '\\', '/'
$frontCfg = @(
  "`"$cmakeFwd`" -S `"$wrapperSrc`" -B `"$wrapperBuild`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninjaFwd`"",
  '-DCMAKE_BUILD_TYPE=Release',
  "-DWEBP_INSTALL_DIR=`"$($webpInstall -replace '\\','/')`"",
  $trimArgs
) -join ' '
Invoke-DevStep 'plwebp-configure' $frontCfg
Invoke-DevStep 'plwebp-build' ("`"$cmakeFwd`" --build `"$wrapperBuild`" --parallel")

# --- 4. Package dist/ --------------------------------------------------------
Write-Step '4/5 Packaging dist/'
function Copy-RequiredFile {
  param([string]$Source, [string]$DestDir, [string]$Name)
  if (-not (Test-Path -LiteralPath $Source)) { Fail "Missing file: $Source" }
  if ((Get-Item -LiteralPath $Source).Length -eq 0) { Fail "Empty file: $Source" }
  Copy-Item -LiteralPath $Source (Join-Path $DestDir $Name) -Force
}

if (Test-Path $distDir) { Remove-Item -Recurse -Force $distDir }
New-Item -ItemType Directory -Path $distDir | Out-Null
$licDir = Join-Path $distDir 'licenses'
New-Item -ItemType Directory -Path $licDir | Out-Null

$docsSrc = Join-Path $root 'docs'
if (-not (Test-Path $docsSrc)) { Fail "Missing docs directory: $docsSrc" }

Copy-RequiredFile (Join-Path $buildDir 'plwebp\plwebp.exe') $distDir 'plwebp.exe'
Copy-RequiredFile (Join-Path $root 'plwebp\plwebp.ini') $distDir 'plwebp.ini'
Copy-RequiredFile (Join-Path $root 'README.md') $distDir 'README.md'
Copy-RequiredFile (Join-Path $root 'LICENSE') $distDir 'LICENSE'
Copy-RequiredFile (Join-Path $root 'THIRD_PARTY_NOTICES.md') $distDir 'THIRD_PARTY_NOTICES.md'
Copy-Item $docsSrc (Join-Path $distDir 'docs') -Recurse -Force

# License texts for plwebp itself and the statically linked libwebp components.
# libwebp is distributed under the BSD-3-Clause license (COPYING) together
# with the WebM Project additional patent grant (PATENTS). Both files are
# copied verbatim from the pinned submodule and must never be edited here.
$libwebpCopying = Join-Path $root 'libwebp\COPYING'
$libwebpPatents = Join-Path $root 'libwebp\PATENTS'
Copy-RequiredFile (Join-Path $root 'LICENSE') $licDir 'LICENSE.plwebp'
Copy-RequiredFile (Join-Path $root 'common\pltools-common\LICENSE') $licDir 'LICENSE.pltools-common'
Copy-RequiredFile $libwebpCopying $licDir 'LICENSE.libwebp'
Copy-RequiredFile $libwebpPatents $licDir 'PATENTS.libwebp'
if ((Get-FileHash -LiteralPath $libwebpCopying -Algorithm SHA256).Hash -ne
    (Get-FileHash -LiteralPath (Join-Path $licDir 'LICENSE.libwebp') -Algorithm SHA256).Hash) {
  Fail 'licenses\LICENSE.libwebp does not match libwebp\COPYING'
}
if ((Get-FileHash -LiteralPath $libwebpPatents -Algorithm SHA256).Hash -ne
    (Get-FileHash -LiteralPath (Join-Path $licDir 'PATENTS.libwebp') -Algorithm SHA256).Hash) {
  Fail 'licenses\PATENTS.libwebp does not match libwebp\PATENTS'
}
if (-not (Select-String -LiteralPath (Join-Path $licDir 'LICENSE.libwebp') -Pattern 'Redistribution and use in source and binary forms' -Quiet)) {
  Fail 'licenses\LICENSE.libwebp does not look like the libwebp license'
}

# Verify that the builder's absolute paths did not leak into the binary
# (trim_paths.cmake must reach both libwebp and plwebp).
if ($root.Length -gt 3) {
  $exePath = Join-Path $distDir 'plwebp.exe'
  $exeText = [System.Text.Encoding]::GetEncoding(28591).GetString(
    [System.IO.File]::ReadAllBytes($exePath))
  foreach ($leakNeedle in @(($root + '\'), (($root -replace '\\', '/') + '/'))) {
    if ($exeText.IndexOf($leakNeedle, [System.StringComparison]::Ordinal) -ge 0) {
      Fail "builder path '$leakNeedle' is embedded in plwebp.exe (trim_paths.cmake not applied?)"
    }
  }
}

# Verify that the packaged executable reports the version from VERSION.
$versionOut = (& (Join-Path $distDir 'plwebp.exe') --version | Out-String).Trim()
if ($LASTEXITCODE -ne 0 -or -not $versionOut.StartsWith("plwebp $plwebpVersion ")) {
  Fail "binary version check failed: expected 'plwebp $plwebpVersion ...', got '$versionOut'"
}
if ($versionOut -notmatch "libwebp $([regex]::Escape($webpVersion))") {
  Fail "binary was not built against libwebp $webpVersion`: '$versionOut'"
}

Write-Host ''
Write-Host '  dist\ (plwebp)'
Get-ChildItem $distDir -File | Sort-Object Name | ForEach-Object {
  Write-Host ("    {0,-24} {1,12:N0} bytes" -f $_.Name, $_.Length)
}
Write-Host ("    licenses/                {0} files" -f (Get-ChildItem $licDir).Count)
Write-Host ("  version string: {0}" -f $versionOut)

# --- Optional tests ----------------------------------------------------------
if (-not $SkipTests) {
  $venvPy = Join-Path $root '.venv\Scripts\python.exe'
  if (Test-Path $venvPy) {
    Write-Step '5/5 Running tests'
    if (-not (Test-Path (Join-Path $root 'tests\data\photo_alpha_8.png')) -or
        -not (Test-Path (Join-Path $root 'tests\data\indexed_alpha_8.png'))) {
      Write-Host '  generating tests/data ...'
      & $venvPy (Join-Path $root 'tests\make_testdata.py')
      if ($LASTEXITCODE -ne 0) { Fail 'tests\make_testdata.py failed' }
    }
    & $venvPy (Join-Path $root 'tests\run_tests.py')
    if ($LASTEXITCODE -ne 0) { Fail 'tests failed' }
  } else {
    Write-Host '(.venv not found: skipping Python tests)'
    Write-Host '  To run tests: python -m venv .venv; .\.venv\Scripts\python.exe -m pip install -r tests\requirements.txt; .\build.ps1'
  }
}

Write-Host ''
Write-Host "Build complete. Binaries are in: $distDir" -ForegroundColor Green
