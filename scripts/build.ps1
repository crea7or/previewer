# Builds the release version, runs the tests and copies the DLL to dist\.
# Usage: scripts\build.ps1 [-Preset debug|release|analyze] [-NoInstall]
param(
    [ValidateSet('debug', 'release', 'analyze')] [string]$Preset = 'release',
    [switch]$NoInstall
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools was not found.' }

$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$steps = @("cmake --preset $Preset", "cmake --build --preset $Preset")
if ($Preset -ne 'analyze') { $steps += "ctest --preset $Preset" }
if ($Preset -eq 'release' -and -not $NoInstall) { $steps += "cmake --install R:/previewer-build/$Preset" }

Push-Location $root
try {
    cmd /c "`"$vcvars`" >nul 2>&1 && $($steps -join ' && ')"
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE." }
} finally {
    Pop-Location
}
