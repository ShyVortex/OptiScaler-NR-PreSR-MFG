# Assemble the RTX 20/30 SR / RR add-on zip for sdli1995's dlssg_for_sm86.
#
# The mod's DLSS Super Resolution and Ray Reconstruction acceleration ([SuperResolution] / [RayReconstruction] Mode,
# OptiScaler's AmpereMfgSrMode / AmpereMfgRrMode) needs dlssg_sm86\sr\ and dlssg_sm86\rr\: NVIDIA's DLSS / DLSS-D
# snippets plus the mod's INT8 kernel packs, about 186 MB. They are only in the mod's release zip, not in its git tag,
# and the main -with-sm86-mfg package leaves sr\ out for size (architecture rule 4). This script builds them into a
# separate zip with the same OptiScaler\dlssg_sm86\ layout, to extract over an installed package.
#
# Every file is checked before it is staged. The release zip is checked against the SHA-256 pinned below for a known
# release, and against the release's .sha256 when it has one (both must agree). Bugfix releases (0.4.3-bugfix2) ship
# neither a .sha256 nor a manifest.json, so the pinned hash is their only check. When the zip has a manifest.json,
# each sr\ / rr\ file is also checked against its size and SHA-256 there. Nothing else from the release is staged
# (xefg\ never is).

param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')]
    [string]$Version = "v0.10.16-pre1",
    # Must stay the release package_release.ps1 pins (tests/sm86_packaging_pin_unit.cpp).
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9]+)?$')]
    [string]$ModVersion = '0.4.3-bugfix2',
    [switch]$AcceptAmpereMfgLicenses,
    # A local copy of dlssg-release-<ModVersion>-x64.zip. Its .sha256 must sit beside it unless the release is pinned
    # below. Default: download the zip (and the .sha256 when the release has one).
    [string]$SourceZip
)

# Release zip SHA-256 of releases without a .sha256 asset, from the release notes. Same value as
# $Sm86ReleaseSha256 in package_release.ps1 (tests/sm86_packaging_pin_unit.cpp).
$PinnedReleaseSha256 = @{
    '0.4.3-bugfix2' = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'
}

$ErrorActionPreference = "Stop"
# Windows PowerShell 5.1 slows a large Invoke-WebRequest download to a crawl while it draws progress.
$ProgressPreference = "SilentlyContinue"

if (-not $AcceptAmpereMfgLicenses) {
    throw 'The SR/RR add-on bundles NVIDIA DLSS snippets and NVIDIA-derived INT8 kernels: it requires -AcceptAmpereMfgLicenses.'
}

$root = Split-Path -Parent $PSCommandPath
$name = "OptiScaler-NR-PreSR-MFG-$Version-sm86-sr-rr-addon"
$stage = Join-Path $root "release/$name"
$zip = Join-Path $root "release/$name.zip"
if ((Test-Path -LiteralPath $stage) -or (Test-Path -LiteralPath $zip)) {
    throw 'Add-on output already exists. Choose a new -Version; existing packages are never deleted or overwritten.'
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) "sm86-srrr-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Force -Path $work | Out-Null

try {
    $assetName = "dlssg-release-$ModVersion-x64.zip"
    if ($SourceZip) {
        $releaseZip = (Resolve-Path -LiteralPath $SourceZip).Path
        $shaFile = "$releaseZip.sha256"
    } else {
        $base = "https://github.com/sdli1995/dlssg_for_sm86/releases/download/$ModVersion"
        $releaseZip = Join-Path $work $assetName
        $shaFile = "$releaseZip.sha256"
        Write-Host "Downloading sdli1995 dlssg_for_sm86 $ModVersion release asset..."
        Invoke-WebRequest -Uri "$base/$assetName" -OutFile $releaseZip -UseBasicParsing
        try {
            Invoke-WebRequest -Uri "$base/$assetName.sha256" -OutFile $shaFile -UseBasicParsing
        } catch {
            # Bugfix releases have no .sha256 asset; the pinned hash below must then cover the zip.
            Write-Host "No $assetName.sha256 in the release."
        }
    }

    $expectedHashes = @()
    if ($PinnedReleaseSha256.ContainsKey($ModVersion)) { $expectedHashes += $PinnedReleaseSha256[$ModVersion] }
    if (Test-Path -LiteralPath $shaFile) {
        # The .sha256 holds the digest first, then optionally the file name.
        $expectedHashes += ((Get-Content -LiteralPath $shaFile -Raw).Trim() -split '\s+')[0].ToLowerInvariant()
    }
    if ($expectedHashes.Count -eq 0) {
        throw "Missing $($shaFile) and no pinned SHA-256 for $($ModVersion): the release zip cannot be verified"
    }
    $actualZipHash = (Get-FileHash -LiteralPath $releaseZip -Algorithm SHA256).Hash.ToLowerInvariant()
    foreach ($expectedZipHash in $expectedHashes) {
        if ($expectedZipHash -notmatch '^[0-9a-f]{64}$' -or $actualZipHash -ne $expectedZipHash) {
            throw "Release zip SHA-256 mismatch: expected $expectedZipHash, got $actualZipHash"
        }
    }
    Write-Host "Release zip verified: $actualZipHash"

    $extract = Join-Path $work 'extract'
    & 7z x "-o$extract" -y $releaseZip | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "7z extraction failed with exit code $LASTEXITCODE" }

    # The zip may or may not wrap everything in one top folder; version.dll marks the release root.
    $proxyFile = Get-ChildItem -LiteralPath $extract -Recurse -Filter 'version.dll' |
        Sort-Object { $_.FullName.Length } | Select-Object -First 1
    if (-not $proxyFile) { throw 'version.dll not found in the release zip' }
    $releaseRoot = $proxyFile.DirectoryName
    $manifest = $null
    $manifestPath = Join-Path $releaseRoot 'manifest.json'
    if (Test-Path -LiteralPath $manifestPath) {
        $manifest = Get-Content -LiteralPath $manifestPath -Raw | ConvertFrom-Json
        if ($manifest.bundle.version -ne $ModVersion) {
            throw "Release manifest says $($manifest.bundle.version), expected $ModVersion"
        }
    } else {
        Write-Host 'The release zip has no manifest.json; its files are covered by the zip SHA-256 only.'
    }

    $routeFiles = @(
        'dlssg_sm86/sr/nvngx_dlss.dll',
        'dlssg_sm86/sr/sr_kernels.dll',
        'dlssg_sm86/rr/nvngx_dlssd.dll',
        'dlssg_sm86/rr/rr_kernels.dll'
    )
    $modDest = Join-Path $stage 'OptiScaler/dlssg_sm86'
    $lines = @()
    foreach ($rel in $routeFiles) {
        $src = Join-Path $releaseRoot $rel
        if (-not (Test-Path -LiteralPath $src)) { throw "Release zip lacks $rel" }
        $size = (Get-Item -LiteralPath $src).Length
        $hash = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($manifest) {
            $entry = $manifest.files | Where-Object { $_.path -eq $rel }
            if (-not $entry) { throw "manifest.json has no entry for $rel" }
            if ($size -ne [int64]$entry.size -or $hash -ne $entry.sha256.ToLowerInvariant()) {
                throw "$rel does not match manifest.json (size $size / $($entry.size), sha256 $hash / $($entry.sha256))"
            }
        }
        $dest = Join-Path $modDest $rel
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
        Copy-Item -LiteralPath $src -Destination $dest
        $lines += "$hash  $size  $rel"
    }

    # The notices name the NVIDIA snippets and say the INT8 kernels are binary-only and not MIT; both must ship.
    foreach ($notice in @('THIRD_PARTY_NOTICES.txt', 'LICENSE.md')) {
        $src = Join-Path $releaseRoot $notice
        if (-not (Test-Path -LiteralPath $src)) { throw "Release zip lacks $notice" }
        Copy-Item -LiteralPath $src -Destination (Join-Path $modDest $notice)
    }

    $readme = @(
        "RTX 20 / RTX 30 SR / RR add-on for sdli1995 dlssg_for_sm86 $ModVersion (OptiScaler $Version)",
        '',
        'Extract this zip into the game folder that holds OptiScaler, keeping the folders. It adds',
        'OptiScaler\dlssg_sm86\dlssg_sm86\sr\ and rr\ beside the RTX 20/30 MFG unlocker of the matching',
        "-with-sm86-mfg package (sdli1995 $ModVersion). Then pick DLSS SR / RR Acceleration in the",
        "OptiScaler menu's DLSS Multi-Frame Generation section, Save Settings and restart the game.",
        '',
        'Windows only for now. RTX 20 / RTX 30 only; Ray Reconstruction needs NVIDIA driver 580 or newer.',
        'The DLSS snippets are NVIDIA files; the INT8 kernel packs are derived from NVIDIA material, binary only and',
        'not under the MIT licence (THIRD_PARTY_NOTICES.txt).',
        '',
        "SHA-256, size, file (release zip SHA-256 $actualZipHash):"
    ) + $lines
    Set-Content -LiteralPath (Join-Path $modDest 'SR-RR-ADDON.txt') -Value $readme -Encoding UTF8

    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $zip) | Out-Null
    Push-Location $stage
    try {
        & 7z a -tzip -mx=9 -mcu=on $zip . | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "7z failed with exit code $LASTEXITCODE" }
    } finally {
        Pop-Location
    }
    Write-Host "RTX 20/30 SR/RR add-on (sdli1995 $ModVersion): $zip"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
