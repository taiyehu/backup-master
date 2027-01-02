# Optional round-trip check for a release with standalone verification enabled.
param(
    [Parameter(Mandatory = $true)]
    [string]$ProgramDir
)

$ErrorActionPreference = 'Stop'
$cli = Join-Path $ProgramDir 'backup-master.exe'
if (!(Test-Path -LiteralPath $cli -PathType Leaf)) {
    throw "Cannot find backup-master.exe in $ProgramDir"
}

function Invoke-BackupCheck([string]$Command, [string[]]$Arguments) {
    & $cli $Command @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "$Command failed with exit code $LASTEXITCODE"
    }
}

$temp = Get-Item -LiteralPath ([IO.Path]::GetTempPath())
$name = 'backup-master-check-' + [guid]::NewGuid().ToString('N')
$root = New-Item -ItemType Directory -Path (Join-Path $temp.FullName $name)
try {
    $source = Join-Path $root.FullName 'sample data'
    $archive = Join-Path $root.FullName 'sample.bkm'
    $dest = Join-Path $root.FullName 'restored'
    $null = New-Item -ItemType Directory -Path (Join-Path $source 'empty')
    $file = Join-Path $source 'sample.bin'
    [IO.File]::WriteAllBytes($file, [byte[]]((0..255) * 16))
    $expected = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash

    Invoke-BackupCheck 'backup' @('--source', $source, '--archive', $archive, '--compress', 'lz77')
    Invoke-BackupCheck 'verify' @('--archive', $archive)
    Invoke-BackupCheck 'restore' @('--archive', $archive, '--dest', $dest, '--metadata', 'none')

    $restored = Join-Path $dest 'sample data'
    $empty = Join-Path $restored 'empty'
    if (!(Test-Path -LiteralPath $empty -PathType Container) -or (Get-ChildItem -LiteralPath $empty -Force)) {
        throw 'Empty directory was not preserved'
    }
    $actual = (Get-FileHash -LiteralPath (Join-Path $restored 'sample.bin') -Algorithm SHA256).Hash
    if ($actual -ne $expected) { throw 'Restored file SHA-256 mismatch' }
} finally {
    if ($root.FullName -ne (Join-Path $temp.FullName $name)) {
        throw "Unexpected test directory: $($root.FullName)"
    }
    Remove-Item -LiteralPath $root.FullName -Recurse -Force
}
Write-Host '[OK] LZ77 backup, verify, restore, SHA-256 and empty directory'
