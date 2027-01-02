# Read-only check of the standard Windows release. No executable is launched.
param(
    [Parameter(Mandatory = $true)]
    [string]$ProgramDir
)

$ErrorActionPreference = 'Stop'
if (!(Test-Path -LiteralPath $ProgramDir -PathType Container)) {
    throw "Package directory not found: $ProgramDir"
}

$required = @(
    'backup-master.exe'
    'backup-master-gui.exe'
    'backup_core.dll'
    'libcrypto-3-x64.dll'
    'Qt6Core.dll'
    'Qt6Gui.dll'
    'Qt6Widgets.dll'
    'platforms\qwindows.dll'
)

$issues = foreach ($name in $required) {
    $path = Join-Path $ProgramDir $name
    if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
        "Missing file: $name"
    } elseif ((Get-Item -LiteralPath $path -Force).Length -eq 0) {
        "Empty file: $name"
    }
}
if ($issues) {
    throw ($issues -join [Environment]::NewLine)
}
Write-Host "[OK] All $($required.Count) key package files are present and non-empty."
