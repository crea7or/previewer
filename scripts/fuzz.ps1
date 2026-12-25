# Builds the fuzzers with AddressSanitizer and runs them side by side, starting from the files in this repository.
# Usage: scripts\fuzz.ps1 [-Seconds 60] [-Only markdown|diagram|svg|image] [-BuildDir path]
# Inputs that reach new code are kept in the build folder, fuzz\corpus, and used the next time.
# An input that fails is kept in fuzz\found. If it could damage memory, do not publish it: see AGENTS.md.
param(
    [ValidateRange(1, 86400)] [int]$Seconds = 60,
    [ValidateSet('markdown', 'diagram', 'svg', 'image')] [string[]]$Only = @('markdown', 'diagram', 'svg', 'image'),
    [string]$BuildDir = $env:PREVIEWER_BUILD_DIR
)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if (-not $BuildDir) { $BuildDir = Join-Path $root 'build' }
& (Join-Path $PSScriptRoot 'build.ps1') -Preset fuzz -BuildDir $BuildDir

$fuzz = Join-Path $BuildDir 'fuzz'
$samples = Join-Path $root 'samples'
$diagrams = Join-Path $root 'tests\diagrams'
$seeds = @{
    markdown = @("$samples\*.md", "$root\*.md", "$diagrams\*.md")
    diagram  = @("$samples\*.puml", "$samples\*.mmd", "$diagrams\*.puml", "$diagrams\*.mmd")
    svg      = @("$samples\*.svg")
    image    = @("$samples\*.dds", "$samples\*.tga", "$samples\*.psd", "$samples\*.qoi", "$root\docs\*.png")
}
$found = New-Item -ItemType Directory -Force (Join-Path $fuzz 'found')
$runs = foreach ($name in $Only) {
    $corpus = New-Item -ItemType Directory -Force (Join-Path $fuzz "corpus\$name")
    Copy-Item $seeds[$name] $corpus
    $log = Join-Path $fuzz "fuzz_$name.log"
    $arguments = "-max_total_time=$Seconds -timeout=20 -rss_limit_mb=3000 -print_final_stats=1 " +
        "`"-artifact_prefix=$found\$name-`" `"$corpus`""
    $process = Start-Process (Join-Path $fuzz "fuzz_$name.exe") $arguments -NoNewWindow -PassThru `
        -RedirectStandardError $log -RedirectStandardOutput "$log.out"
    $null = $process.Handle  # keeps the exit code
    @{ Name = $name; Process = $process; Log = $log }
}
$failed = $false
foreach ($run in $runs) {
    $run.Process.WaitForExit()
    $count = (Select-String -Path $run.Log -Pattern 'number_of_executed_units:\s*(\d+)' | Select-Object -Last 1).Matches
    $inputs = if ($count) { $count[0].Groups[1].Value } else { 'unknown' }
    if ($run.Process.ExitCode -eq 0) {
        "$($run.Name): $inputs inputs, nothing found"
    } else {
        $failed = $true
        "$($run.Name): FAILED after $inputs inputs, see $($run.Log)"
    }
}
if ($failed) { throw "A fuzzer found a problem. The input is in $found." }
