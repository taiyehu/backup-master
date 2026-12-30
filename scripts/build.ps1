# Set VCPKG_ROOT and CMAKE_PREFIX_PATH before running this script.
param(
    [ValidateSet('windows-msvc-debug', 'windows-msvc-release',
                 'windows-msvc2022-debug', 'windows-msvc2022-release')]
    [string[]]$Preset,
    [ValidateSet('v142', 'v143')]
    [string]$Toolset,
    [switch]$RunTests
)

if (!$Preset) {
    $prefix = if ($Toolset -eq 'v143') { 'windows-msvc2022' } else { 'windows-msvc' }
    $Preset = @("$prefix-debug", "$prefix-release")
}
$ErrorActionPreference = 'Stop'
function Invoke-BackupStep([string]$Step, [string]$Program, [string[]]$Arguments) {
    Write-Host "[$Step] $Program $Arguments"
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "[$Step] $Program failed with exit code $LASTEXITCODE"
    }
}

Push-Location (Split-Path -Parent $PSScriptRoot)
try {
    $needed = foreach ($name in $Preset) {
        if ($name -like 'windows-msvc2022-*') { 'v143' } else { 'v142' }
    }
    foreach ($version in ($needed | Sort-Object -Unique)) {
        if ($Toolset -and $version -ne $Toolset) {
            throw "Preset and toolset do not match: $Preset / $Toolset"
        }
        & "$PSScriptRoot/preflight.ps1" -Toolset $version
    }
    foreach ($name in $Preset) {
        Invoke-BackupStep "$name configure" cmake @('--preset', $name)
        Invoke-BackupStep "$name build" cmake @('--build', '--preset', $name)
        if ($RunTests) {
            Invoke-BackupStep "$name test" ctest @('--preset', $name, '--output-on-failure', '--no-tests=error')
        }
    }
} finally {
    Pop-Location
}
