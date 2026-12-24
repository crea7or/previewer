<# Copies files
   to a folder #>
param([string]$Path = "$env:TEMP\x", [switch]$Force)

function Copy-Things {
    foreach ($item in Get-ChildItem -Path $Path -Recurse) {
        if ($item.Length -gt 1024 -and $Force -ne $true) {
            Write-Host "Large: $($item.Name) it's `"big`""  # note
        }
    }
}
$text = @"
it's $Path
"@
[System.IO.File]::WriteAllText('it''s.txt', $text)
