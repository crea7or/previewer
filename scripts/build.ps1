# Builds the release version, runs the tests and copies the result to dist\.
# Usage: scripts\build.ps1 [-Preset debug|release|analyze|fuzz] [-NoInstall] [-Package] [-BuildDir path]
# -Package also makes a zip file of dist\. The build folder is build\, or the one in the
# environment variable PREVIEWER_BUILD_DIR. scripts\fuzz.ps1 builds and runs the fuzzers.
param(
    [ValidateSet('debug', 'release', 'analyze', 'fuzz')] [string]$Preset = 'release',
    [switch]$NoInstall,
    [switch]$Package,
    [string]$BuildDir = $env:PREVIEWER_BUILD_DIR
)
$ErrorActionPreference = 'Stop'
if ($Package -and ($NoInstall -or $Preset -ne 'release')) { throw '-Package needs an installed release build.' }
$root = Split-Path $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build' }
$tree = "`"$(Join-Path $BuildDir $Preset)`""
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw 'Visual Studio with the C++ tools was not found.' }

$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$target = if ($Preset -eq 'fuzz') { ' --target fuzzers' } else { '' }
$steps = @("cmake --preset $Preset -B $tree", "cmake --build $tree$target")
if ($Preset -in 'debug', 'release') { $steps += "ctest --test-dir $tree --output-on-failure --parallel 4" }
if ($Preset -eq 'release' -and -not $NoInstall) { $steps += "cmake --install $tree" }

Push-Location $root
try {
    cmd /c "`"$vcvars`" >nul 2>&1 && $($steps -join ' && ')"
    if ($LASTEXITCODE -ne 0) { throw "Build failed with exit code $LASTEXITCODE." }
    if ($Package) {
        $zip = Join-Path $BuildDir 'previewer-x64.zip'
        Compress-Archive -Path 'dist\*' -DestinationPath $zip -Force
        "Package: $zip"
    }
} finally {
    Pop-Location
}
