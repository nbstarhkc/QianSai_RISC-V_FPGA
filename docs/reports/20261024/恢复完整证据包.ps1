$ErrorActionPreference = 'Stop'
$deliveryRoot = $PSScriptRoot
$volumeManifest = Get-Content -LiteralPath (Join-Path $deliveryRoot '证据包分卷清单.json') -Raw -Encoding UTF8 | ConvertFrom-Json
$archiveTarget = Join-Path $deliveryRoot $volumeManifest.archive
if (Test-Path -LiteralPath $archiveTarget) {
    $existingDigest = (Get-FileHash -LiteralPath $archiveTarget -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($existingDigest -eq $volumeManifest.sha256) {
        Write-Output "Archive already exists and SHA-256 matches: $archiveTarget"
        return
    }
    throw "Existing archive has a different SHA-256. Move it aside before restoring: $archiveTarget"
}
foreach ($volume in $volumeManifest.parts) {
    $volumePath = Join-Path $deliveryRoot $volume.name
    $volumeFile = Get-Item -LiteralPath $volumePath
    $volumeDigest = (Get-FileHash -LiteralPath $volumePath -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($volumeFile.Length -ne $volume.bytes -or $volumeDigest -ne $volume.sha256) {
        throw "Volume verification failed: $($volume.name)"
    }
}
$temporaryArchive = $archiveTarget + '.assembling'
$archiveStream = [System.IO.File]::Open($temporaryArchive, [System.IO.FileMode]::CreateNew, [System.IO.FileAccess]::Write)
try {
    foreach ($volume in $volumeManifest.parts) {
        $volumeStream = [System.IO.File]::OpenRead((Join-Path $deliveryRoot $volume.name))
        try { $volumeStream.CopyTo($archiveStream) } finally { $volumeStream.Dispose() }
    }
} finally { $archiveStream.Dispose() }
$mergedDigest = (Get-FileHash -LiteralPath $temporaryArchive -Algorithm SHA256).Hash.ToLowerInvariant()
if ((Get-Item -LiteralPath $temporaryArchive).Length -ne $volumeManifest.bytes -or $mergedDigest -ne $volumeManifest.sha256) {
    throw "Merged archive verification failed. Incomplete file retained: $temporaryArchive"
}
Move-Item -LiteralPath $temporaryArchive -Destination $archiveTarget
Write-Output "Restored and verified: $archiveTarget"
Write-Output "SHA-256: $mergedDigest"
