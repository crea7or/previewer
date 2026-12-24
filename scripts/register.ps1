# Turns the previewer on, or off with -Remove, for the current user. No administrator rights.
param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$dll = Join-Path (Split-Path $PSScriptRoot) 'dist\previewer.dll'
if (-not (Test-Path $dll)) { throw "$dll is missing. Run scripts\build.ps1 first." }

$arguments = @('/s')
if ($Remove) { $arguments += '/u' }
$arguments += "`"$dll`""
$process = Start-Process "$env:SystemRoot\System32\regsvr32.exe" -ArgumentList $arguments -Wait -PassThru
if ($process.ExitCode -ne 0) { throw "regsvr32 failed with exit code $($process.ExitCode)." }
if ($Remove) { 'Previewer is off.' } else { 'Previewer is on. Select a file in Explorer and press Alt+P.' }
