# Set VCPKG_ROOT and CMAKE_PREFIX_PATH before running this script.
param(
    [ValidateSet('windows-msvc-debug', 'windows-msvc-release',
                 'windows-msvc2022-debug', 'windows-msvc2022-release')]
    [string[]]$Preset,
    [ValidateSet('v142', 'v143')]
    [string]$Toolset
)

if (!$Preset) {
    $prefix = if ($Toolset -eq 'v143') { 'windows-msvc2022' } else { 'windows-msvc' }
    $Preset = @("$prefix-debug", "$prefix-release")
}
$ErrorActionPreference = 'Stop'
function Invoke-BackupCheck([string]$Step, [string]$Program, [string[]]$Arguments) {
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
        Invoke-BackupCheck "$name configure" cmake @('--preset', $name)
        Invoke-BackupCheck "$name build" cmake @('--build', '--preset', $name)
        Invoke-BackupCheck "$name test" ctest @('--preset', $name, '--output-on-failure', '--no-tests=error')
    }
    Invoke-BackupCheck 'working tree' git @('diff', '--check')
    Invoke-BackupCheck 'index' git @('diff', '--cached', '--check')
} finally {
    Pop-Location
}
