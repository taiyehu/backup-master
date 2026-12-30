param([string]$Source = 'build/v142/windows-msvc-release/Release')
$ErrorActionPreference = 'Stop'
$sourceDir = (Resolve-Path $Source).Path
$root = New-Item -ItemType Directory -Path "build/package-$([guid]::NewGuid())"
$app = New-Item -ItemType Directory -Path "$root/BackupMaster"
foreach ($file in 'backup-master.exe','backup-master-gui.exe','backup_core.dll','libcrypto-3-x64.dll') {
    Copy-Item -LiteralPath "$sourceDir/$file" -Destination $app
}
$qt = Join-Path $env:CMAKE_PREFIX_PATH 'bin/windeployqt.exe'
& $qt --release --no-translations --no-compiler-runtime "$app/backup-master-gui.exe"
if ($LASTEXITCODE) { throw 'Qt deployment failed' }
$inputDir = New-Item -ItemType Directory -Path "$root/input"
[IO.File]::WriteAllBytes("$inputDir/data.bin", (New-Object byte[] (32MB)))
function Invoke-PackageCheck([string]$Program, [string]$CommandLine) {
    $info = New-Object Diagnostics.ProcessStartInfo
    $info.WorkingDirectory = $root.FullName
    $info.FileName = "$app/$Program.exe"
    $info.Arguments = $CommandLine
    $info.UseShellExecute = $false
    $info.CreateNoWindow = $true
    $info.EnvironmentVariables['PATH'] = "$env:SystemRoot\System32;$env:SystemRoot"
    $info.EnvironmentVariables['LOCALAPPDATA'] = $root.FullName
    foreach ($key in 'QT_PLUGIN_PATH','QT_QPA_PLATFORM_PLUGIN_PATH','OPENSSL_MODULES') {
        $info.EnvironmentVariables.Remove($key)
    }
    $process = [Diagnostics.Process]::Start($info)
    try {
        $peak = 0
        while (!$process.WaitForExit(5)) {
            $process.Refresh()
            $peak = [Math]::Max([long]$peak, $process.PeakWorkingSet64)
        }
        if ($process.ExitCode) { throw "$CommandLine failed: $($process.ExitCode)" }
        Write-Output "$CommandLine peakBytes=$peak"
    } finally { $process.Dispose() }
}
Invoke-PackageCheck backup-master-gui '--smoke-test'
Invoke-PackageCheck backup-master 'version'
Invoke-PackageCheck backup-master 'backup --source input --archive data.bkm --compress rle'
Invoke-PackageCheck backup-master 'verify --archive data.bkm'
Invoke-PackageCheck backup-master 'restore --archive data.bkm --dest restored'
if ((Get-FileHash "$inputDir/data.bin").Hash -ne (Get-FileHash "$root/restored/input/data.bin").Hash) {
    throw 'Restored data differs'
}
Compress-Archive -LiteralPath $app.FullName -DestinationPath "$root/BackupMaster.zip"
Write-Output "SHA256 OK $root/BackupMaster.zip"
