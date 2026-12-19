# Assemble the RTX 20/30 SR / RR add-on zip for the open-source dlssg_sm86 reconstruction
# (external/dlssg_sm86 submodule, ABI/version identity 0.4.3-bugfix2).
#
# The mod's DLSS Super Resolution and Ray Reconstruction acceleration ([SuperResolution] / [RayReconstruction] Mode,
# OptiScaler's AmpereMfgSrMode / AmpereMfgRrMode) needs dlssg_sm86\sr\ and dlssg_sm86\rr\: NVIDIA's DLSS / DLSS-D
# snippets plus the mod's INT8 kernel packs, about 186 MB. The executable code is built from the submodule via its
# release builder (ENABLE_KERNELS=1); the NVIDIA runtime snippets and NVIDIA-derived kernel packs are hash-pinned
# binary assets not tracked in either source repository (see get_sm86_assets.ps1 for the kernel packs). The main
# -with-sm86-mfg package leaves sr\ out for size (architecture rule 4). This script builds them into a separate zip
# with the same OptiScaler\dlssg_sm86\ layout, to extract over an installed package. Nothing else from the release
# tree is staged (xefg\ never is).

param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')]
    [string]$Version = "v0.10.15",
    # Must stay the release package_release.ps1 targets (tests/sm86_packaging_pin_unit.cpp).
    [ValidatePattern('^[0-9]+\.[0-9]+\.[0-9]+(-[A-Za-z0-9]+)?$')]
    [string]$ModVersion = '0.4.3-bugfix2',
    [switch]$AcceptAmpereMfgLicenses,
    # Directory with the NVIDIA-derived RTX 20/30 kernel packs (kernels/, sr/, rr/, xefg/).
    # Defaults to $env:KERNELS_SOURCE, then external\dlssg_sm86\dlssg_sm86 (see get_sm86_assets.ps1).
    [string]$Sm86KernelsSource
)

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

# Hash-pinned NVIDIA runtime snippets and kernel packs (identical to the pins in
# external/dlssg_sm86/scripts/build_release_windows.ps1 with ENABLE_KERNELS=1).
$ExpectedRouteAssets = [ordered]@{
    'dlssg_sm86/sr/nvngx_dlss.dll'   = '858ccff96360c3098db9264cd6f13d04a027e09b6ce7ad5bbc297570e824b4f2'
    'dlssg_sm86/sr/sr_kernels.dll'   = 'da77fb2ee39137145545511b68a179c85942b32615ddc615dcc4807a9c48801c'
    'dlssg_sm86/rr/nvngx_dlssd.dll'  = '8be37e0da7a04852a84e45315f7d231ca59a3c3c71f6b4ea9680e883966b3cbf'
    'dlssg_sm86/rr/rr_kernels.dll'   = '66450c1e516c8341323adb95eb4b872b8165ee6bec0edc0c7919368c94d4cc7a'
}

$sm86Submodule = "$root\external\dlssg_sm86"
$sm86Builder = "$sm86Submodule\scripts\build_release_windows.ps1"
if (-not (Test-Path -LiteralPath "$sm86Submodule\CMakeLists.txt") -or -not (Test-Path -LiteralPath $sm86Builder)) {
    throw "Open-source dlssg_sm86 submodule is missing at $sm86Submodule. Run: git submodule update --init --recursive"
}
$sm86Kernels = $Sm86KernelsSource
if (-not $sm86Kernels -and $env:KERNELS_SOURCE) { $sm86Kernels = $env:KERNELS_SOURCE }
if (-not $sm86Kernels) { $sm86Kernels = "external\dlssg_sm86\dlssg_sm86" }
if (-not [IO.Path]::IsPathRooted($sm86Kernels)) { $sm86Kernels = Join-Path $root $sm86Kernels }
$sm86Kernels = [IO.Path]::GetFullPath($sm86Kernels)
foreach ($kernelFile in @('kernels\fg_kernels.dll', 'sr\sr_kernels.dll', 'rr\rr_kernels.dll', 'xefg\xefg_kernels.dll')) {
    $kernelPath = Join-Path $sm86Kernels $kernelFile
    if (-not (Test-Path -LiteralPath $kernelPath)) {
        throw "RTX 20/30 kernel pack missing at $kernelPath. Run .\get_sm86_assets.ps1 -Destination '$sm86Kernels' or pass -Sm86KernelsSource."
    }
}

$work = Join-Path ([System.IO.Path]::GetTempPath()) "sm86-srrr-$([guid]::NewGuid().ToString('N'))"
New-Item -ItemType Directory -Force -Path $work | Out-Null

try {
    $releaseDir = Join-Path $work 'release'
    Write-Host "Building open-source dlssg_sm86 SR/RR route assets from external/dlssg_sm86..."
    $previousEnable = $env:ENABLE_KERNELS
    $previousKernels = $env:KERNELS_SOURCE
    try {
        $env:ENABLE_KERNELS = '1'
        $env:KERNELS_SOURCE = $sm86Kernels
        $LASTEXITCODE = 0
        & $sm86Builder -ReleaseDir $releaseDir
        if ($LASTEXITCODE -ne 0) { throw "Open-source dlssg_sm86 release build failed with exit code $LASTEXITCODE" }
    } finally {
        $env:ENABLE_KERNELS = $previousEnable
        $env:KERNELS_SOURCE = $previousKernels
    }

    $builtProxy = Join-Path $releaseDir 'dlssg_sm86.dll'
    if (-not (Test-Path -LiteralPath $builtProxy)) { throw "Open-source dlssg_sm86 release build did not produce $builtProxy" }
    $proxyText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($builtProxy))
    if (-not $proxyText.Contains($ModVersion)) { throw "Built dlssg_sm86.dll does not state version $ModVersion" }
    if (-not $proxyText.Contains('SpoofArchValue')) {
        throw "Built dlssg_sm86.dll does not look like the open-source reconstruction (missing SpoofArchValue)"
    }

    $modDest = Join-Path $stage 'OptiScaler/dlssg_sm86'
    $lines = @()
    foreach ($rel in $ExpectedRouteAssets.Keys) {
        $src = Join-Path $releaseDir $rel
        if (-not (Test-Path -LiteralPath $src)) { throw "Open-source dlssg_sm86 release tree lacks $rel" }
        $size = (Get-Item -LiteralPath $src).Length
        $hash = (Get-FileHash -LiteralPath $src -Algorithm SHA256).Hash.ToLowerInvariant()
        if ($hash -ne $ExpectedRouteAssets[$rel]) {
            throw "$rel SHA-256 mismatch: expected $($ExpectedRouteAssets[$rel]), got $hash"
        }
        $dest = Join-Path $modDest $rel
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $dest) | Out-Null
        Copy-Item -LiteralPath $src -Destination $dest
        $lines += "$hash  $size  $rel"
    }

    # The notices and MIT licence ship beside the mod's DLLs.
    foreach ($notice in @('THIRD_PARTY_NOTICES.txt', 'LICENSE.md')) {
        $src = Join-Path $sm86Submodule $notice
        if (-not (Test-Path -LiteralPath $src)) { throw "Open-source dlssg_sm86 submodule lacks $notice" }
        Copy-Item -LiteralPath $src -Destination (Join-Path $modDest $notice)
    }

    $readme = @(
        "RTX 20 / RTX 30 SR / RR add-on for the open-source dlssg_sm86 reconstruction $ModVersion (OptiScaler $Version)",
        '',
        'Extract this zip into the game folder that holds OptiScaler, keeping the folders. It adds',
        'OptiScaler\dlssg_sm86\dlssg_sm86\sr\ and rr\ beside the RTX 20/30 MFG unlocker of the matching',
        "-with-sm86-mfg package (dlssg_sm86 $ModVersion, built from external/dlssg_sm86). Then pick DLSS SR / RR Acceleration in the",
        "OptiScaler menu's DLSS Multi-Frame Generation section, Save Settings and restart the game.",
        '',
        'Windows only for now. RTX 20 / RTX 30 only; Ray Reconstruction needs NVIDIA driver 580 or newer.',
        'The DLSS snippets are NVIDIA files; the INT8 kernel packs are derived from NVIDIA material, binary only and',
        'not under the MIT licence (THIRD_PARTY_NOTICES.txt).',
        '',
        'SHA-256, size, file (built from the open-source external/dlssg_sm86 submodule):'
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
    Write-Host "RTX 20/30 SR/RR add-on (open-source dlssg_sm86 $ModVersion): $zip"
} finally {
    Remove-Item -LiteralPath $work -Recurse -Force -ErrorAction SilentlyContinue
}
