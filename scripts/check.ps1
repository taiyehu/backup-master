# Set VCPKG_ROOT and CMAKE_PREFIX_PATH before running this script.
param(
    [ValidateSet('windows-msvc-debug', 'windows-msvc-release',
                 'windows-msvc2022-debug', 'windows-msvc2022-release')]
    [string[]]$Preset,
    [ValidateSet('v142', 'v143')]
    [string]$Toolset
)

$ErrorActionPreference = 'Stop'
& "$PSScriptRoot/build.ps1" @PSBoundParameters -RunTests

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    Write-Host '[working tree] git diff --check'
    git diff --check
    if ($LASTEXITCODE -ne 0) { throw '[working tree] git diff --check failed' }

    Write-Host '[index] git diff --cached --check'
    git diff --cached --check
    if ($LASTEXITCODE -ne 0) { throw '[index] git diff --cached --check failed' }
} finally {
    Pop-Location
}
