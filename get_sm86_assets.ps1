# Acquire only the NVIDIA-derived RTX 20/30 kernel packs needed to build the open-source
# external/dlssg_sm86 submodule. The proxy and backend DLLs are compiled from that submodule's
# source; this helper never extracts or stages the closed-source proxy or backend binaries.
param(
    [Parameter(Mandatory = $true)]
    [string]$Destination,
    [string]$Archive
)
$ErrorActionPreference = 'Stop'
$ProgressPreference = 'SilentlyContinue'

# Pinned 0.4.3-bugfix2 asset bundle. Its NVIDIA runtime/kernel payloads match the hashes verified by
# external/dlssg_sm86/scripts/build_release_windows.ps1 (ENABLE_KERNELS=1).
$ReleaseVersion = '0.4.3-bugfix2'
$ExpectedArchiveSha256 = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'
$ExpectedKernels = [ordered]@{
    'kernels/fg_kernels.dll' = '1b98a185873edefbfac0fbc2874b1da85289b84c963d340f87c7cc5e7eaff7b3'
    'sr/sr_kernels.dll'      = 'da77fb2ee39137145545511b68a179c85942b32615ddc615dcc4807a9c48801c'
    'rr/rr_kernels.dll'      = '66450c1e516c8341323adb95eb4b872b8165ee6bec0edc0c7919368c94d4cc7a'
    'xefg/xefg_kernels.dll'  = '00bf4d9a07ba9e855c9af2cdf76037c55ed14ab42a19e7f78917413ca846e73f'
}

if (Test-Path -LiteralPath $Destination) {
    if (Get-ChildItem -LiteralPath $Destination -Force | Select-Object -First 1) {
        throw 'SM86 kernel destination already exists and is not empty; choose a new directory.'
    }
} else {
    New-Item -ItemType Directory -Force -Path $Destination | Out-Null
}

$temporaryArchive = $false
if (-not $Archive) {
    $Archive = Join-Path ([IO.Path]::GetTempPath()) ([IO.Path]::GetRandomFileName() + '.zip')
    $temporaryArchive = $true
    Write-Host "Downloading pinned NVIDIA kernel asset bundle for dlssg_sm86 $ReleaseVersion..."
    Invoke-WebRequest -UseBasicParsing -OutFile $Archive `
        -Uri "https://github.com/sdli1995/dlssg_for_sm86/releases/download/$ReleaseVersion/dlssg-release-$ReleaseVersion-x64.zip"
}

try {
    $archiveHash = (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash.ToLowerInvariant()
    if ($archiveHash -ne $ExpectedArchiveSha256) {
        throw "SM86 kernel asset bundle SHA-256 mismatch: expected $ExpectedArchiveSha256, got $archiveHash"
    }
    Write-Host "SM86 kernel asset bundle verified: $archiveHash"

    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [IO.Compression.ZipFile]::OpenRead($Archive)
    try {
        foreach ($relative in $ExpectedKernels.Keys) {
            $suffix = 'dlssg_sm86/' + $relative
            $kernelEntries = @($zip.Entries | Where-Object {
                $normalized = $_.FullName.Replace('\', '/')
                $normalized -eq $suffix -or $normalized.EndsWith('/' + $suffix, [StringComparison]::Ordinal)
            })
            if ($kernelEntries.Count -ne 1) {
                throw "SM86 kernel asset bundle must contain exactly one $relative entry (found $($kernelEntries.Count))"
            }
            $target = Join-Path $Destination ($relative.Replace('/', '\'))
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($kernelEntries[0], $target, $false)
            $hash = (Get-FileHash -LiteralPath $target -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($hash -ne $ExpectedKernels[$relative]) {
                throw "$relative SHA-256 mismatch: expected $($ExpectedKernels[$relative]), got $hash"
            }
            Write-Host "  verified $relative ($hash)"
        }
    } finally {
        $zip.Dispose()
    }
    Write-Host "Verified and extracted $($ExpectedKernels.Count) NVIDIA-derived RTX 20/30 kernel packs; no closed-source mod binaries were extracted."
} finally {
    if ($temporaryArchive -and (Test-Path -LiteralPath $Archive)) {
        Remove-Item -LiteralPath $Archive -Force -ErrorAction SilentlyContinue
    }
}
