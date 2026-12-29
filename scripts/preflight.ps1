# Windows PowerShell 5.1 compatible. Report all missing prerequisites in one run.
param(
    [ValidateSet('v142', 'v143')]
    [string]$Toolset = 'v142'
)

$ErrorActionPreference = 'Stop'
$failures = @()

function Test-BackupPrerequisite([string]$Name, [scriptblock]$Probe) {
    try {
        $detail = & $Probe
        Write-Host "[OK] $Name - $detail"
    } catch {
        Write-Host "[FAIL] $Name - $($_.Exception.Message)"
        $script:failures += $Name
    }
}

foreach ($tool in 'cmake', 'ctest', 'git') {
    Test-BackupPrerequisite $tool {
        $exe = (Get-Command $tool -CommandType Application | Select-Object -First 1).Source
        $line = @(& $exe --version)[0]
        if ($LASTEXITCODE -ne 0 -or !$line) { throw "Cannot run $tool --version" }
        if ($tool -ne 'git' -and ($line -notmatch 'version (\d+\.\d+)' -or
            [version]$Matches[1] -lt [version]'3.24')) {
            throw "Need $tool >= 3.24, found $line"
        }
        $line
    }
}

$legacy = $Toolset -eq 'v142'
$vsName = if ($legacy) { 'VS 2019 16.11' } else { 'VS 2022' }
$range = if ($legacy) { '[16.11,17.0)' } else { '[17.0,18.0)' }
$tools = if ($legacy) { '14.29.*' } else { '14.[34]*' }
Test-BackupPrerequisite "$vsName / $Toolset x64" {
    $locator = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (!(Test-Path -LiteralPath $locator)) { throw "Install $vsName Build Tools" }
    $instances = & $locator -products '*' -version $range -property installationPath
    foreach ($vs in $instances) {
        $compiler = Get-ChildItem -Path "$vs\VC\Tools\MSVC\$tools\bin\Hostx64\x64\cl.exe" -ErrorAction SilentlyContinue |
            Sort-Object FullName -Descending | Select-Object -First 1
        if ($compiler) { return $compiler.FullName }
    }
    throw "Install $vsName Build Tools with MSVC $Toolset x64/x86 tools"
}

Test-BackupPrerequisite 'Windows SDK x64' {
    foreach ($key in 'HKLM:\SOFTWARE\Microsoft', 'HKLM:\SOFTWARE\WOW6432Node\Microsoft') {
        $kits = Get-ItemPropertyValue "$key\Windows Kits\Installed Roots" KitsRoot10 -ErrorAction SilentlyContinue
        if (!$kits) { continue }
        foreach ($dir in Get-ChildItem "$kits\Include" -Directory -ErrorAction SilentlyContinue) {
            $v = $dir.Name
            if ($v -match '^10\.0\.\d+\.\d+$' -and [version]$v -ge [version]'10.0.19041.0' -and
                (Test-Path "$($dir.FullName)\um\Windows.h") -and (Test-Path "$kits\Lib\$v\um\x64\kernel32.lib") -and
                (Test-Path "$kits\Lib\$v\ucrt\x64\ucrt.lib")) { return $v }
        }
    }
    throw 'Install Windows SDK 10.0.19041.0 or newer with x64 libraries'
}

Test-BackupPrerequisite 'vcpkg' {
    foreach ($file in 'vcpkg.exe', 'scripts\buildsystems\vcpkg.cmake') {
        if (!$env:VCPKG_ROOT -or !(Test-Path -LiteralPath "$env:VCPKG_ROOT\$file" -PathType Leaf)) {
            throw "Set VCPKG_ROOT to a bootstrapped vcpkg directory (missing $file)"
        }
    }
    $env:VCPKG_ROOT
}

Test-BackupPrerequisite 'Qt 6 Widgets' {
    foreach ($prefix in ($env:CMAKE_PREFIX_PATH -split ';')) {
        if (!$prefix) { continue }
        $qt = $prefix -replace '[/\\]lib[/\\]cmake[/\\]?$', ''
        $config = "$qt\mkspecs\qconfig.pri"
        if (!(Test-Path -LiteralPath $config)) { continue }
        $settings = Get-Content -LiteralPath $config -Raw
        if ($settings -match '(?m)^QT_ARCH\s*=\s*x86_64\b' -and
            $settings -match '(?m)^QT_MSVC_MAJOR_VERSION\s*=' -and
            $settings -match '(?m)^QT_VERSION\s*=\s*(6\.\d+\.\d+)' -and
            [version]$Matches[1] -ge [version]'6.5' -and
            (Test-Path -LiteralPath "$qt\lib\cmake\Qt6Widgets\Qt6WidgetsConfig.cmake") -and
            (Test-Path -LiteralPath "$qt\bin\windeployqt.exe")) { return "$($Matches[1]) $qt" }
    }
    throw 'Set CMAKE_PREFIX_PATH to Qt 6.5+ MSVC x64 with Widgets and windeployqt'
}

# Match the FS-02 test flags. Delete only the directory link we just created.
try {
    if (!('BackupLinkProbe' -as [type])) {
        Add-Type @'
using System.Runtime.InteropServices;
public static class BackupLinkProbe {
    [DllImport("kernel32.dll", CharSet=CharSet.Unicode, SetLastError=true)]
    [return: MarshalAs(UnmanagedType.U1)]
    public static extern bool CreateSymbolicLink(string link, string target, int flags);
}
'@
    }
    $link = Join-Path ([IO.Path]::GetTempPath()) ("bm-probe-" + [guid]::NewGuid())
    if (![BackupLinkProbe]::CreateSymbolicLink($link, '.', 3)) {
        throw "CreateSymbolicLinkW error $([Runtime.InteropServices.Marshal]::GetLastWin32Error())"
    }
    [IO.Directory]::Delete($link)
    Write-Host '[OK] FS-02 directory symlink'
} catch {
    Write-Warning "FS-02 directory symlink - $($_.Exception.Message). Verify with an account allowed to create symlinks."
}

if ($failures.Count) { throw "[preflight] Missing prerequisites - $($failures -join ', ')" }
