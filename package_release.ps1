# Assemble a release zip.
#
# The build output directory is not the release: it also holds import libraries, export files, debug
# symbols, and whatever earlier experiments left behind. Shipping that folder wholesale is how a
# release ends up containing a DLL nobody meant to publish, so this copies an explicit list and
# refuses anything not on it.
#
# What is deliberately NOT here: nvngx_dlssnr.dll. That is NVIDIA's, it is not ours to redistribute,
# and the user supplies their own copy per game folder. Only the ~108 KB forwarder ships.

param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9._-]*$')]
    [string]$Version = "v0.10.19",
    [switch]$SkipBuild,
    [switch]$IncludeDlssFrameGeneration,
    [switch]$AcceptNvidiaLicenses,
    [switch]$IncludeAmpereMfg,
    [switch]$AcceptAmpereMfgLicenses,
    # RTX 20/30 MFG source: sdli1995 (default, pinned release zip) or OpenSource (opt-in build from the
    # external/dlssg_sm86 submodule). Kept opt-in until in-game parity testing against the released mod passes.
    [ValidateSet('sdli1995', 'OpenSource')]
    [string]$Sm86Source = 'sdli1995',
    [switch]$UpdateAmpereMfg,
    # Directory with the NVIDIA-derived RTX 20/30 kernel packs (kernels/, sr/, rr/, xefg/) for -Sm86Source OpenSource.
    # Defaults to $env:KERNELS_SOURCE, then external\dlssg_sm86\dlssg_sm86 (see get_sm86_assets.ps1).
    [string]$Sm86KernelsSource,
    [switch]$IncludeNVSmooth30,
    # NVSmooth30 source. Default: upstream's default branch. -NVSmooth30Ref picks a branch, tag, commit SHA or
    # pull/N/head (e.g. an unmerged upstream fix), fetched into a temp directory and built there.
    [ValidatePattern('^https://github\.com/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+(\.git)?$')]
    [string]$NVSmooth30Repository = 'https://github.com/ItsAdeline/NVSmooth30.git',
    [ValidatePattern('^$|^[A-Za-z0-9._/-]+$')]
    [string]$NVSmooth30Ref = '',
    [string]$HybridAssetsDirectory,
    [string]$StreamlineArchive
)

$ErrorActionPreference = "Stop"

# RTX 20/30 SM75/SM86 MFG staged by -IncludeAmpereMfg; package_release.yml pins the same release and hash.
# -Sm86Source sdli1995 (default until open-source parity tests pass) downloads this release zip and checks its
# SHA-256 before extraction. -Sm86Source OpenSource instead builds the pinned external/dlssg_sm86 submodule
# (see get_sm86_assets.ps1 for the NVIDIA-derived kernel packs).
$Sm86ModVersion = '0.4.3-bugfix2'
$Sm86ReleaseSha256 = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'

$root = Split-Path -Parent $PSCommandPath
$flavour = if ($IncludeDlssFrameGeneration) { '-with-dlss-fg' } else { '' }
if ($IncludeAmpereMfg) { $flavour += '-with-sm86-mfg' }
if ($IncludeNVSmooth30) { $flavour += '-with-nvsmooth30' }

$stage = "$root\release\$Version$flavour"
$zip = "$root\release\OptiScaler-NR-PreSR-MFG-$Version$flavour.zip"
if ((Test-Path -LiteralPath $stage) -or (Test-Path -LiteralPath $zip)) {
    throw 'Release output already exists. Choose a new -Version; existing packages are never deleted or overwritten.'
}
if ($IncludeDlssFrameGeneration -and -not $AcceptNvidiaLicenses) {
    throw 'Bundling NVIDIA binaries requires -AcceptNvidiaLicenses. Read docs/DLSS-FRAME-GENERATION.md first.'
}
if ($IncludeDlssFrameGeneration) {
    Write-Warning 'LOCAL USE ONLY: this DLL-containing package has not been cleared for redistribution. Publish the downloader-only variant instead; see docs/DLSS-FRAME-GENERATION.md.'
}
if ($IncludeAmpereMfg -and -not $AcceptAmpereMfgLicenses) {
    throw 'Bundling Ampere SM86 MFG binaries requires -AcceptAmpereMfgLicenses.'
}
if ($IncludeAmpereMfg) {
    if ($Sm86Source -eq 'OpenSource') {
        Write-Warning 'Ampere SM86 MFG proxy and backend will be built from the open-source external/dlssg_sm86 submodule.'
    } else {
        Write-Warning 'Ampere SM86 MFG proxy DLL will be bundled from the sdli1995 dlssg_for_sm86 release.'
    }
}

if (-not $SkipBuild) {
    $msb = (Get-Command MSBuild.exe -ErrorAction SilentlyContinue).Source
    if (-not $msb) {
        $msb = @(
            "C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe",
            "C:\Program Files\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\MSBuild.exe",
            "C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe",
            "C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe"
        ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
    }
    if (-not $msb) {
        $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
        if (Test-Path -LiteralPath $vswhere) {
            $msb = & $vswhere -latest -products '*' -requires Microsoft.Component.MSBuild -find 'MSBuild/Current/Bin/MSBuild.exe'
        }
    }
    if (-not $msb) {
        throw 'MSBuild.exe was not found. Install Visual Studio C++ build tools or use -SkipBuild with a verified existing build.'
    }

    $forwarderProj = "$root\OptiScaler\dlssnr\forwarder\dlssnr_forwarder.vcxproj"
    if (Test-Path -LiteralPath $forwarderProj) {
        $out = & $msb $forwarderProj /p:Configuration=Release /p:Platform=x64 /v:minimal /m 2>&1
        $err = $out | Select-String "error "
        if ($err) { Write-Host "FAILED: $forwarderProj"; $err | Select-Object -First 6; exit 1 }
    }

    $out = & $msb (Join-Path $root 'OptiScaler.sln') /p:Configuration=Release /p:Platform=x64 /p:PostBuildEventUseInBuild=false /v:minimal /m 2>&1
    $err = $out | Select-String "error "
    if ($err) { Write-Host "FAILED: OptiScaler.sln"; $err | Select-Object -First 6; exit 1 }
    Write-Host "built"
}

$src = "$root\x64\Release\a"

$forwarder = "$root\OptiScaler\dlssnr\forwarder\x64\Release\a\nvngx.dll_dlssnr.dll"

if (-not (Test-Path $forwarder)) {
    $forwarder = "$root\x64\Release\a\nvngx.dll_dlssnr.dll"
    if (Test-Path $forwarder) {
        Write-Host "forwarder: using the shared build output ($forwarder)"
    }
}

if (Test-Path $forwarder) {
    $exports = @("dlssnr_call_create", "dlssnr_call_evaluate_v2", "dlssnr_call_set_extras",
                 "dlssnr_vk_probe", "dlssnr_vk_init", "dlssnr_vk_create", "dlssnr_vk_evaluate_v2", "dlssnr_vk_release")
    $bytes = [System.Text.Encoding]::ASCII.GetString([System.IO.File]::ReadAllBytes($forwarder))
    $missing = @($exports | Where-Object { $bytes.IndexOf($_) -lt 0 })

    if ($missing.Count -gt 0) {
        Write-Host "STALE forwarder: missing $($missing -join ', ')"
        exit 1
    }
}

New-Item -ItemType Directory -Force -Path $stage | Out-Null

$buildFiles = @(
    "OptiScaler.dll",
    "!! EXTRACT ALL FILES TO GAME FOLDER !!"
)

$sourceFiles = @(
    "OptiScaler.ini",
    "setup_windows.bat",
    "setup_linux.sh",
    "README.md",
    "INSTALL-DLSSNR.md",
    "LICENSE",
    "Features.md",
    "Config.md",
    "Spoofing.md",
    "CONTRIBUTING.md"
)

foreach ($optionalDoc in @("get_streamline.ps1", "images/gh-sponsor-red.png", "images/bmac.png",
                          "OptiScaler/dlssnr/README.md", "tests/nr_private_upscaler_smoke.md")) {
    if (Test-Path -LiteralPath "$root\$optionalDoc") {
        $sourceFiles += $optionalDoc
    }
}

foreach ($f in $buildFiles) {
    $source = "$src\$f"
    if (-not (Test-Path -LiteralPath $source)) {
        # Fall back to root or buildFolder if post-build layout differs
        $sourceAlt = "$root\x64\Release\$f"
        if (Test-Path -LiteralPath $sourceAlt) {
            $source = $sourceAlt
        } elseif ($f -eq "!! EXTRACT ALL FILES TO GAME FOLDER !!") {
            [IO.File]::WriteAllText((Join-Path $stage $f), '')
            continue
        } else {
            throw "Required build output is missing: $source"
        }
    }
    Copy-Item -LiteralPath $source -Destination "$stage\$f" -Force
}

foreach ($f in $sourceFiles) {
    $source = "$root\$f"
    if (Test-Path -LiteralPath $source) {
        $dest = "$stage\$f"
        New-Item -ItemType Directory -Path (Split-Path -Parent $dest) -Force | Out-Null
        Copy-Item -LiteralPath $source -Destination $dest -Force
    }
}

foreach ($d in @("Licenses", "OptiScaler")) {
    $source = "$src\$d"
    if (Test-Path -LiteralPath $source -PathType Container) {
        Copy-Item -LiteralPath $source -Destination "$stage\$d" -Recurse -Force
    }
}

# Ensure core external libraries are staged even if post-build copy didn't run
New-Item -ItemType Directory -Force -Path "$stage\OptiScaler" | Out-Null
New-Item -ItemType Directory -Force -Path "$stage\Licenses" | Out-Null

foreach ($name in @('libxess.dll', 'libxess_dx11.dll', 'libxell.dll', 'libxess_fg.dll')) {
    $extPath = "$root\external\xess\bin\$name"
    $sdkPath = "$root\XeMFG\SDK\bin\$name"
    if (-not (Test-Path -LiteralPath $extPath) -and (Test-Path -LiteralPath $sdkPath)) {
        $extPath = $sdkPath
    }
    if (-not (Test-Path -LiteralPath $extPath)) {
        $remoteUrl = "https://raw.githubusercontent.com/intel/xess/main/bin/$name"
        Write-Host "Downloading $name from $remoteUrl..."
        $targetDir = "$root\external\xess\bin"
        if (-not (Test-Path -LiteralPath $targetDir)) {
            New-Item -ItemType Directory -Force -Path $targetDir | Out-Null
        }
        try {
            Invoke-WebRequest -Uri $remoteUrl -OutFile "$targetDir\$name" -UseBasicParsing
            if (Test-Path -LiteralPath "$targetDir\$name") {
                $extPath = "$targetDir\$name"
                Write-Host "Successfully downloaded $name."
            }
        } catch {
            Write-Warning "Failed to download $name from remote: $_"
        }
    }
    if ((Test-Path -LiteralPath $extPath) -and -not (Test-Path -LiteralPath "$stage\OptiScaler\$name")) {
        Copy-Item -LiteralPath $extPath -Destination "$stage\OptiScaler\$name" -Force
    }
}
$vkSdkPath = "$root\external\FidelityFX-SDK\PrebuiltSignedDLL\amd_fidelityfx_vk.dll"
if ((Test-Path -LiteralPath $vkSdkPath) -and -not (Test-Path -LiteralPath "$stage\OptiScaler\amd_fidelityfx_vk.dll")) {
    Copy-Item -LiteralPath $vkSdkPath -Destination "$stage\OptiScaler\amd_fidelityfx_vk.dll" -Force
}
foreach ($name in @('amd_fidelityfx_loader_dx12.dll', 'amd_fidelityfx_upscaler_dx12.dll', 'amd_fidelityfx_framegeneration_dx12.dll')) {
    $ffxPath = "$root\external\FidelityFX-SDK-v2\Kits\FidelityFX\signedbin\$name"
    if ((Test-Path -LiteralPath $ffxPath) -and -not (Test-Path -LiteralPath "$stage\OptiScaler\$name")) {
        Copy-Item -LiteralPath $ffxPath -Destination "$stage\OptiScaler\$name" -Force
    }
}
$d3d12CorePath = "$root\external\directx_agility_sdk\lib\D3D12Core.dll"
if (Test-Path -LiteralPath $d3d12CorePath) {
    New-Item -ItemType Directory -Force -Path "$stage\OptiScaler\D3D12_OptiScaler" | Out-Null
    Copy-Item -LiteralPath $d3d12CorePath -Destination "$stage\OptiScaler\D3D12_OptiScaler\D3D12Core.dll" -Force
}

# Licenses
$licMap = @{
    'external/xess/LICENSE.txt' = 'Licenses/XeSS_LICENSE.txt'
    'external/FidelityFX-SDK/docs/license.md' = 'Licenses/FidelityFX_v1_LICENSE.md'
    'external/FidelityFX-SDK-v2/docs/license.md' = 'Licenses/FidelityFX_v2_LICENSE.md'
    'external/directx_agility_sdk/LICENSE.txt' = 'Licenses/DirectX_LICENSE.txt'
    'Licenses/RenoDX_ATTRIBUTION.txt' = 'Licenses/RenoDX_ATTRIBUTION.txt'
    'Licenses/dlssg-open_LICENSE.md' = 'Licenses/dlssg-open_LICENSE.md'
}
foreach ($entry in $licMap.GetEnumerator()) {
    $srcPath = Join-Path $root $entry.Key
    $dstPath = Join-Path $stage $entry.Value
    if (Test-Path -LiteralPath $srcPath) {
        New-Item -ItemType Directory -Path (Split-Path -Parent $dstPath) -Force | Out-Null
        Copy-Item -LiteralPath $srcPath -Destination $dstPath -Force
    }
}

if (Test-Path $forwarder) {
    Copy-Item $forwarder "$stage\nvngx.dll_dlssnr.dll" -Force
}
if (Test-Path -LiteralPath "$root\docs") {
    Copy-Item -LiteralPath "$root\docs" -Destination "$stage\docs" -Recurse -Force
}
if (Test-Path -LiteralPath "$root\redist\streamline\manifest.json") {
    New-Item -ItemType Directory -Path "$stage\redist\streamline" -Force | Out-Null
    Copy-Item -LiteralPath "$root\redist\streamline\manifest.json" -Destination "$stage\redist\streamline\manifest.json"
}

if (Test-Path -LiteralPath "$stage\OptiScaler\streamline") {
    throw 'REFUSING: the build output contains an unmanaged Streamline stack. Move it aside and use -IncludeDlssFrameGeneration.'
}
if ($IncludeDlssFrameGeneration -and (Test-Path -LiteralPath "$root\get_streamline.ps1")) {
    & "$root\get_streamline.ps1" -Destination "$stage\OptiScaler\streamline" `
        -ArchivePath $StreamlineArchive -AcceptNvidiaLicenses
}

# Logging on, in the release only.
$iniPath = "$stage\OptiScaler.ini"
$ini = Get-Content $iniPath -Raw
$ini = $ini -replace '(?m)^LogToFile=auto', 'LogToFile=true'
$ini = $ini -replace '(?m)^LogLevel=auto', 'LogLevel=2'

Set-Content $iniPath $ini -Encoding utf8 -NoNewline

$check = Select-String -Path $iniPath -Pattern '^LogToFile=|^LogLevel=' | ForEach-Object { $_.Line }
Write-Host "log settings: $($check -join ', ')"

$targetProcess = Select-String -Path $iniPath -Pattern '^TargetProcessName=' | Select-Object -First 1
if ($targetProcess.Line -ne 'TargetProcessName=auto') {
    throw "REFUSING: portable package has a game-specific process filter: $($targetProcess.Line)"
}
Write-Host "process filter: portable (TargetProcessName=auto)"

Get-ChildItem $stage -Recurse -Include *.exp, *.lib, *.pdb, *.ilk, *latewarp* | Remove-Item -Force

$on = Select-String -Path "$stage\OptiScaler.ini" -Pattern '^Enabled=true'
if ($on) {
    Write-Host "REFUSING: the packaged ini has features switched on:"
    $on | ForEach-Object { "  line $($_.LineNumber): $($_.Line)" }
    exit 1
}
Write-Host "ini verified: nothing switched on by default"

foreach ($key in @('FinishedPicture', 'DeferredDLSS', 'ResidualFG', 'ResidualFGApproxCamera', 'UnlockPasses', 'AmpereMfgUnlock', 'AdaMfgUnlock', 'MfgUnlock')) {
    if ($ini -match "(?mi)^$key=true\s*$") {
        throw "REFUSING: experimental option $key is enabled in the portable package"
    }
}

if (Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object { $_.Name -ieq 'nvngx_dlssnr.dll' }) {
    throw 'REFUSING: proprietary nvngx_dlssnr.dll is present in the staging directory'
}
if (-not $IncludeDlssFrameGeneration) {
    $nvidiaRuntime = Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {
        $_.Name -match '^(nvngx_dlss.*|sl\..*)\.dll$'
    }
    if ($nvidiaRuntime) { throw 'REFUSING: NVIDIA runtime DLLs found in the public downloader-only package' }
}

$crossGenHash = 'E67DEE209320CDAFE0E93E45675D7AA34323A53ACC57A72B2E40A181581C989A'
if (Test-Path -LiteralPath "$stage\INSTALL-DLSSNR.md") {
    if ((Get-Content -LiteralPath "$stage\INSTALL-DLSSNR.md" -Raw).IndexOf($crossGenHash, [StringComparison]::OrdinalIgnoreCase) -lt 0) {
        throw "REFUSING: cross-generation runtime hash is missing from INSTALL-DLSSNR.md"
    }
    Write-Host "cross-generation guidance: present and hash-pinned"
}

if ($HybridAssetsDirectory) {
    $manifest = Get-Content -LiteralPath (Join-Path $HybridAssetsDirectory 'asset-manifest.json') -Raw | ConvertFrom-Json
    foreach ($item in $manifest.files) {
        $assetRoot = [IO.Path]::GetFullPath((Join-Path $HybridAssetsDirectory 'OptiScaler/nvfp4/hybrid'))
        $source = [IO.Path]::GetFullPath((Join-Path $assetRoot $item.path))
        if (-not $source.StartsWith($assetRoot + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) { throw 'Invalid hybrid asset path' }
        if ((Get-FileHash -LiteralPath $source -Algorithm SHA256).Hash -ne $item.sha256) { throw "Hybrid asset hash mismatch: $source" }
        $target = Join-Path "$stage/OptiScaler/nvfp4/hybrid" $item.path
        New-Item -ItemType Directory -Force -Path (Split-Path -Parent $target) | Out-Null
        Copy-Item -LiteralPath $source -Destination $target
    }
}

if ($IncludeAmpereMfg) {
    $sm86Work = $null
    try {
    if ($Sm86Source -eq 'OpenSource') {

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

        # The reconstruction ships the 310.9 runtime/backend only (no 310.1): its fg_kernels.dll contains SM75/SM86
        # kernels and its backend selects the SM75 route on Turing via Router=Auto. sdli1995's optional 310.1 folder
        # remains in the default branch.
        $sm86Work = Join-Path ([IO.Path]::GetTempPath()) ("dlssg-sm86-" + [Guid]::NewGuid().ToString('N'))
        $sm86Release = Join-Path $sm86Work 'release'
        New-Item -ItemType Directory -Force -Path $sm86Work | Out-Null
        try {
            Write-Host "Building open-source RTX 20/30 (SM75/SM86) proxy and backend from external/dlssg_sm86..."
            $previousEnable = $env:ENABLE_KERNELS
            $previousKernels = $env:KERNELS_SOURCE
            try {
                $env:ENABLE_KERNELS = '1'
                $env:KERNELS_SOURCE = $sm86Kernels
                $LASTEXITCODE = 0
                & $sm86Builder -ReleaseDir $sm86Release
                if ($LASTEXITCODE -ne 0) { throw "Open-source dlssg_sm86 release build failed with exit code $LASTEXITCODE" }
            } finally {
                $env:ENABLE_KERNELS = $previousEnable
                $env:KERNELS_SOURCE = $previousKernels
            }

            $sm86Dll = "$sm86Release\dlssg_sm86.dll"
            $sm86RuntimeDir = "$sm86Release\dlssg_sm86"
            if (-not (Test-Path -LiteralPath $sm86Dll)) {
                throw "Open-source dlssg_sm86 release build did not produce $sm86Dll"
            }
            # Verify the staged proxy really is the reconstruction build and states the expected ABI/version identity.
            $sm86DllText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($sm86Dll))
            if (-not $sm86DllText.Contains($Sm86ModVersion)) {
                throw "Built dlssg_sm86.dll at $sm86Dll does not state version $Sm86ModVersion"
            }
            if (-not $sm86DllText.Contains('SpoofArchValue')) {
                throw "Built dlssg_sm86.dll at $sm86Dll does not look like the open-source reconstruction (missing SpoofArchValue)"
            }
            if (-not $sm86DllText.Contains('dlssg_sm86-open-source')) {
                throw "Built dlssg_sm86.dll at $sm86Dll does not carry the reconstruction identity (missing dlssg_sm86-open-source)"
            }
            if (-not (Test-Path -LiteralPath $sm86RuntimeDir)) {
                throw "Open-source dlssg_sm86 release build did not stage modular files at $sm86RuntimeDir"
            }

            $sm86DestDir = "$stage\OptiScaler\dlssg_sm86"
            New-Item -ItemType Directory -Force -Path $sm86DestDir | Out-Null
            Copy-Item -LiteralPath $sm86Dll -Destination "$sm86DestDir\dlssg_sm86.dll"
            $sm86Ini = "$sm86Submodule\config\dlssg_sm86.ini"
            if (-not (Test-Path -LiteralPath $sm86Ini)) { $sm86Ini = "$sm86Submodule\dlssg_sm86.ini" }
            if (Test-Path -LiteralPath $sm86Ini) {
                Copy-Item -LiteralPath $sm86Ini -Destination "$sm86DestDir\dlssg_sm86.ini"
            }

            # Modular dlssg_sm86 layout (backend, kernels, runtime required; sr and xefg excluded)
            $targetModularDir = "$sm86DestDir\dlssg_sm86"
            New-Item -ItemType Directory -Force -Path $targetModularDir | Out-Null
            $components = @('backend', 'kernels', 'runtime')
            foreach ($comp in $components) {
                $srcComp = Join-Path $sm86RuntimeDir $comp
                $destComp = Join-Path $targetModularDir $comp
                if (Test-Path -LiteralPath $srcComp) {
                    if (Test-Path -LiteralPath $destComp) { Remove-Item -LiteralPath $destComp -Recurse -Force }
                    Copy-Item -LiteralPath $srcComp -Destination $targetModularDir -Recurse -Force
                }
            }
            foreach ($ex in @('sr', 'xefg')) {
                $exDir = Join-Path $targetModularDir $ex
                if (Test-Path -LiteralPath $exDir) {
                    Remove-Item -LiteralPath $exDir -Recurse -Force
                }
            }

            $notices = "$sm86Submodule\THIRD_PARTY_NOTICES.txt"
            if (Test-Path -LiteralPath $notices) {
                Copy-Item -LiteralPath $notices -Destination "$sm86DestDir\THIRD_PARTY_NOTICES.txt"
            }
            # The open-source reconstruction is MIT-licensed; its LICENSE.md ships beside its DLLs, with the
            # vendored copy as a fallback.
            $sm86License = "$sm86Submodule\LICENSE.md"
            if (-not (Test-Path -LiteralPath $sm86License)) {
                $sm86License = "$root\Licenses\dlssg_for_sm86_LICENSE.md"
            }
            if (-not (Test-Path -LiteralPath $sm86License)) {
                throw "Ampere/Turing SM86/SM75 licence not staged: no LICENSE.md in $sm86Submodule and no vendored copy"
            }
            Copy-Item -LiteralPath $sm86License -Destination "$sm86DestDir\LICENSE.md"
            $readme = "$sm86Submodule\README.md"
            if (Test-Path -LiteralPath $readme) {
                Copy-Item -LiteralPath $readme -Destination "$sm86DestDir\README.md"
            }
            $docs = "$sm86Submodule\docs"
            if (Test-Path -LiteralPath $docs) {
                Copy-Item -LiteralPath $docs -Destination "$sm86DestDir\docs" -Recurse -Force
            }

            # Strict modular verification: backend, FG kernel pack and runtime are required.
            $requiredModularFiles = @(
                "$targetModularDir\backend\sm86_backend.dll",
                "$targetModularDir\kernels\fg_kernels.dll",
                "$targetModularDir\runtime\nvngx_dlssg.dll"
            )
            foreach ($req in $requiredModularFiles) {
                if (-not (Test-Path -LiteralPath $req)) {
                    throw "Ampere/Turing SM86/SM75 modular binary not found: $req"
                }
            }
            foreach ($ex in @('sr', 'xefg')) {
                if (Test-Path -LiteralPath "$targetModularDir\$ex") {
                    throw "Ampere/Turing SM86/SM75 excluded component '$ex' unexpectedly present in staging: $targetModularDir\$ex"
                }
            }

            Write-Host "RTX 20/30 (SM75/SM86) MFG: built from open-source external/dlssg_sm86; staged dlssg_sm86.dll, dlssg_sm86.ini, modular folder (backend, kernels, runtime; sr/xefg excluded), documentation, licence, and notices"
        } finally {
            Remove-Item -LiteralPath $sm86Work -Recurse -Force -ErrorAction SilentlyContinue
            $sm86Work = $null
        }
    } else {

        $sm86Src = "$root\dlssg_for_sm86"
        $sm86Dll = "$sm86Src\version.dll"
        if (-not (Test-Path -LiteralPath $sm86Dll) -and (Test-Path -LiteralPath "$sm86Src\sdli1995\version.dll")) {
            $sm86Src = "$sm86Src\sdli1995"
            $sm86Dll = "$sm86Src\version.dll"
        }
        if ($UpdateAmpereMfg -or (-not (Test-Path -LiteralPath $sm86Dll))) {
            Write-Host "Acquiring verified SM75/SM86 $Sm86ModVersion runtime from the sdli1995 release zip..."
            $sm86Work = Join-Path ([IO.Path]::GetTempPath()) ("dlssg-sm86-" + [Guid]::NewGuid().ToString('N'))
            New-Item -ItemType Directory -Force -Path $sm86Work | Out-Null
            $sm86Zip = Join-Path $sm86Work "dlssg-release-$Sm86ModVersion-x64.zip"
            $previousProgress = $ProgressPreference
            # Windows PowerShell 5.1 slows a large Invoke-WebRequest download to a crawl while it draws progress.
            $ProgressPreference = 'SilentlyContinue'
            try {
                Invoke-WebRequest -UseBasicParsing -OutFile $sm86Zip `
                    -Uri "https://github.com/sdli1995/dlssg_for_sm86/releases/download/$Sm86ModVersion/dlssg-release-$Sm86ModVersion-x64.zip"
            } finally {
                $ProgressPreference = $previousProgress
            }
            $sm86ZipHash = (Get-FileHash -LiteralPath $sm86Zip -Algorithm SHA256).Hash.ToLowerInvariant()
            if ($sm86ZipHash -ne $Sm86ReleaseSha256) {
                throw "SM75/SM86 $Sm86ModVersion release zip SHA-256 mismatch: expected $Sm86ReleaseSha256, got $sm86ZipHash"
            }
            Write-Host "SM75/SM86 release zip verified: $sm86ZipHash"
            $sm86Src = Join-Path $sm86Work 'extract'
            & 7z x "-o$sm86Src" -y $sm86Zip | Out-Null
            if ($LASTEXITCODE -ne 0) { throw "7z extraction of the SM75/SM86 release failed with exit code $LASTEXITCODE" }
            $sm86Dll = "$sm86Src\version.dll"
            if (-not (Test-Path -LiteralPath $sm86Dll)) {
                throw "Ampere/Turing SM86/SM75 binary not found in the release zip at $sm86Dll"
            }
            $extractedDllText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($sm86Dll))
            if (-not $extractedDllText.Contains($Sm86ModVersion)) {
                throw "Ampere/Turing SM86/SM75 binary in the release zip does not state version $Sm86ModVersion"
            }
            if ($UpdateAmpereMfg) {
                # Persist the verified pinned sdli1995 files so the next run without -UpdateAmpereMfg uses them.
                # Replace only top-level entries present in the extracted release; sibling variants such as
                # dlssg_for_sm86\sdli1995\ and unrelated entries in dlssg_for_sm86 must be preserved.
                $localSm86 = "$root\dlssg_for_sm86"
                New-Item -ItemType Directory -Force -Path $localSm86 | Out-Null
                $extractedSm86 = $sm86Src
                foreach ($item in Get-ChildItem -LiteralPath $extractedSm86 -Force) {
                    $target = Join-Path $localSm86 $item.Name
                    if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }
                    Copy-Item -LiteralPath $item.FullName -Destination $localSm86 -Recurse -Force
                }
                $sm86Src = $localSm86
                $sm86Dll = "$sm86Src\version.dll"
            }
        }
        if (-not (Test-Path -LiteralPath $sm86Dll)) {
            throw "Ampere/Turing SM86/SM75 binary not found at $sm86Dll"
        }
        # A local copy is not hash-checked: at least make sure it is the pinned release, not a leftover older build.
        $sm86DllText = [Text.Encoding]::ASCII.GetString([IO.File]::ReadAllBytes($sm86Dll))
        if (-not $sm86DllText.Contains($Sm86ModVersion)) {
            throw "Ampere/Turing SM86/SM75 binary at $sm86Dll does not state version $Sm86ModVersion; use -UpdateAmpereMfg to fetch the pinned release"
        }
        $sm86DestDir = "$stage\OptiScaler\dlssg_sm86"
        New-Item -ItemType Directory -Force -Path $sm86DestDir | Out-Null
        Copy-Item -LiteralPath $sm86Dll -Destination "$sm86DestDir\dlssg_sm86.dll"
        $sm86Ini = "$sm86Src\dlssg_sm86.ini"
        if (Test-Path -LiteralPath $sm86Ini) {
            Copy-Item -LiteralPath $sm86Ini -Destination "$sm86DestDir\dlssg_sm86.ini"
        }

        # Modular dlssg_sm86 layout (backend, kernels, runtime required; sr and xefg excluded)
        $sm86RuntimeDir = "$sm86Src\dlssg_sm86"
        $targetModularDir = "$sm86DestDir\dlssg_sm86"
        if (Test-Path -LiteralPath $sm86RuntimeDir) {
            New-Item -ItemType Directory -Force -Path $targetModularDir | Out-Null
            $components = @('backend', 'kernels', 'runtime')
            foreach ($comp in $components) {
                $srcComp = Join-Path $sm86RuntimeDir $comp
                $destComp = Join-Path $targetModularDir $comp
                if (Test-Path -LiteralPath $srcComp) {
                    if (Test-Path -LiteralPath $destComp) { Remove-Item -LiteralPath $destComp -Recurse -Force }
                    Copy-Item -LiteralPath $srcComp -Destination $targetModularDir -Recurse -Force
                }
            }
            foreach ($ex in @('sr', 'xefg')) {
                $exDir = Join-Path $targetModularDir $ex
                if (Test-Path -LiteralPath $exDir) {
                    Remove-Item -LiteralPath $exDir -Recurse -Force
                }
            }
        }

        $sm863101Dll = "$sm86Src\310.1\version.dll"
        if (Test-Path -LiteralPath $sm863101Dll) {
            $sm863101DestDir = "$sm86DestDir\310.1"
            New-Item -ItemType Directory -Force -Path $sm863101DestDir | Out-Null
            Copy-Item -LiteralPath $sm863101Dll -Destination "$sm863101DestDir\dlssg_sm86.dll"
        }
        $notices = "$sm86Src\THIRD_PARTY_NOTICES.txt"
        if (Test-Path -LiteralPath $notices) {
            Copy-Item -LiteralPath $notices -Destination "$sm86DestDir\THIRD_PARTY_NOTICES.txt"
        }
        # The mod is MIT-licensed and its notice must ship with its DLLs. Only the release zip has LICENSE.md;
        # the git tag fetched above does not, so the vendored copy is the fallback.
        $sm86License = "$sm86Src\LICENSE.md"
        if (-not (Test-Path -LiteralPath $sm86License)) {
            $sm86License = "$root\Licenses\dlssg_for_sm86_LICENSE.md"
        }
        if (-not (Test-Path -LiteralPath $sm86License)) {
            throw "Ampere/Turing SM86/SM75 licence not staged: no LICENSE.md in $sm86Src and no vendored copy"
        }
        Copy-Item -LiteralPath $sm86License -Destination "$sm86DestDir\LICENSE.md"
        $readme = "$sm86Src\README.en.md"
        if (Test-Path -LiteralPath $readme) {
            Copy-Item -LiteralPath $readme -Destination "$sm86DestDir\README.en.md"
        }
        $manualEn = "$sm86Src\MANUAL.en.html"
        if (Test-Path -LiteralPath $manualEn) {
            Copy-Item -LiteralPath $manualEn -Destination "$sm86DestDir\MANUAL.en.html"
        }
        $manifest = "$sm86Src\manifest.json"
        if (Test-Path -LiteralPath $manifest) {
            Copy-Item -LiteralPath $manifest -Destination "$sm86DestDir\manifest.json"
        }
        $validation = "$sm86Src\validation.json"
        if (Test-Path -LiteralPath $validation) {
            Copy-Item -LiteralPath $validation -Destination "$sm86DestDir\validation.json"
        }
        $docs = "$sm86Src\docs"
        if (Test-Path -LiteralPath $docs) {
            Copy-Item -LiteralPath $docs -Destination "$sm86DestDir\docs" -Recurse -Force
        }

        # Strict 0.4.x modular verification
        $requiredModularFiles = @(
            "$targetModularDir\backend\sm86_backend.dll",
            "$targetModularDir\kernels\fg_kernels.dll",
            "$targetModularDir\runtime\nvngx_dlssg.dll"
        )
        foreach ($req in $requiredModularFiles) {
            if (-not (Test-Path -LiteralPath $req)) {
                throw "Ampere/Turing SM86/SM75 0.4.x required modular binary not found: $req"
            }
        }
        foreach ($ex in @('sr', 'xefg')) {
            if (Test-Path -LiteralPath "$targetModularDir\$ex") {
                throw "Ampere/Turing SM86/SM75 excluded component '$ex' unexpectedly present in staging: $targetModularDir\$ex"
            }
        }

        Write-Host "RTX 20/30 (SM75/SM86) MFG: dlssg_sm86.dll, dlssg_sm86.ini, modular dlssg_sm86 folder (backend, kernels, runtime; sr/xefg excluded), 310.1 runtime (if present), documentation, and notices staged"
    }
    } finally {
        if ($sm86Work) {
            Remove-Item -LiteralPath $sm86Work -Recurse -Force -ErrorAction SilentlyContinue
            $sm86Work = $null
        }
    }
}

if ($IncludeNVSmooth30) {
    $cmake = (Get-Command cmake.exe -ErrorAction SilentlyContinue).Source
    $nvSmoothSource = 'local'

    if ($NVSmooth30Ref) {
        # A requested ref is built in its own temp directory; the local nvsmooth30\ checkout is never used or touched.
        $nvSmoothSrc = Join-Path ([IO.Path]::GetTempPath()) ("nvsmooth30-" + [Guid]::NewGuid().ToString('N'))
        New-Item -ItemType Directory -Force -Path $nvSmoothSrc | Out-Null
        Write-Host "NVSmooth30: fetching $NVSmooth30Ref from $NVSmooth30Repository..."
        git -C $nvSmoothSrc init --quiet
        if ($LASTEXITCODE -ne 0) { throw 'Cannot initialise the NVSmooth30 checkout' }
        git -C $nvSmoothSrc remote add origin $NVSmooth30Repository
        if ($LASTEXITCODE -ne 0) { throw 'Cannot add the NVSmooth30 remote' }
        git -C $nvSmoothSrc fetch --depth 1 origin $NVSmooth30Ref
        if ($LASTEXITCODE -ne 0) { throw "Cannot fetch NVSmooth30 ref $NVSmooth30Ref" }
        git -C $nvSmoothSrc checkout --quiet --detach FETCH_HEAD
        if ($LASTEXITCODE -ne 0) { throw "Cannot check out NVSmooth30 ref $NVSmooth30Ref" }
        $nvSmoothCommit = (git -C $nvSmoothSrc rev-parse HEAD).Trim()
        $nvSmoothSource = "$NVSmooth30Repository@$nvSmoothCommit (ref $NVSmooth30Ref)"
        if (-not $cmake) { throw 'CMake is required to build NVSmooth30 from a ref' }
        Write-Host "Building nvsmooth30 $nvSmoothCommit with CMake..."
        & $cmake -S $nvSmoothSrc -B "$nvSmoothSrc\build" -A x64
        if ($LASTEXITCODE -ne 0) { throw 'CMake configuration for nvsmooth30 failed' }
        & $cmake --build "$nvSmoothSrc\build" --config Release
        if ($LASTEXITCODE -ne 0) { throw 'CMake build for nvsmooth30 failed' }
        $nvSmoothDll = "$nvSmoothSrc\build\Release\version.dll"
    }
    else {
        $nvSmoothSrc = "$root\nvsmooth30"
        $nvSmoothDll = "$nvSmoothSrc\bin\version.dll"
        if (-not (Test-Path -LiteralPath $nvSmoothDll) -and (Test-Path -LiteralPath "$nvSmoothSrc\build\Release\version.dll")) {
            $nvSmoothDll = "$nvSmoothSrc\build\Release\version.dll"
        }
        if (-not (Test-Path -LiteralPath $nvSmoothDll)) {
            if (-not (Test-Path -LiteralPath "$nvSmoothSrc\CMakeLists.txt")) {
                Write-Host "nvsmooth30 not found; cloning from $NVSmooth30Repository..."
                git clone --depth 1 $NVSmooth30Repository $nvSmoothSrc
                if ($LASTEXITCODE -ne 0) { throw 'Cannot clone NVSmooth30 repository' }
                $nvSmoothCommit = (git -C $nvSmoothSrc rev-parse HEAD).Trim()
                $nvSmoothSource = "$NVSmooth30Repository@$nvSmoothCommit (default branch)"
            }
            if ($cmake -and (Test-Path -LiteralPath "$nvSmoothSrc\CMakeLists.txt")) {
                Write-Host "Building nvsmooth30 from source with CMake..."
                & $cmake -S $nvSmoothSrc -B "$nvSmoothSrc\build" -A x64
                if ($LASTEXITCODE -ne 0) { throw 'CMake configuration for nvsmooth30 failed' }
                & $cmake --build "$nvSmoothSrc\build" --config Release
                if ($LASTEXITCODE -ne 0) { throw 'CMake build for nvsmooth30 failed' }
                if (Test-Path -LiteralPath "$nvSmoothSrc\build\Release\version.dll") {
                    $nvSmoothDll = "$nvSmoothSrc\build\Release\version.dll"
                }
            }
        }
        if ($nvSmoothSource -eq 'local' -and (Test-Path -LiteralPath "$nvSmoothSrc\.git")) {
            $nvSmoothCommit = (git -C $nvSmoothSrc rev-parse HEAD).Trim()
            if ($LASTEXITCODE -eq 0 -and $nvSmoothCommit) { $nvSmoothSource = "local checkout @$nvSmoothCommit" }
        }
    }
    if (-not (Test-Path -LiteralPath $nvSmoothDll)) {
        throw "NVSmooth30 binary not found at $nvSmoothDll"
    }
    $optiScalerDir = "$stage\OptiScaler"
    New-Item -ItemType Directory -Force -Path $optiScalerDir | Out-Null
    Copy-Item -LiteralPath $nvSmoothDll -Destination "$optiScalerDir\nvsmooth30.dll"

    $licenseDir = "$optiScalerDir\licenses"
    New-Item -ItemType Directory -Force -Path $licenseDir | Out-Null
    $nvSmoothLicense = "$nvSmoothSrc\LICENSE"
    if (Test-Path -LiteralPath $nvSmoothLicense) {
        Copy-Item -LiteralPath $nvSmoothLicense -Destination "$licenseDir\LICENSE.nvsmooth30.txt"
    }
    Set-Content -LiteralPath "$licenseDir\SOURCE.nvsmooth30.txt" -Value "NVSmooth30 source: $nvSmoothSource" -Encoding ascii
    Write-Host "NVSmooth30 source: $nvSmoothSource"
    Write-Host "NVSmooth30: staged to OptiScaler\nvsmooth30.dll"
}

$checksumLines = Get-ChildItem -LiteralPath $stage -Recurse -File |
    Where-Object { $_.Name -ne 'SHA256SUMS.txt' } |
    Sort-Object FullName |
    ForEach-Object {
        $stageClean = $stage.TrimEnd('\', '/')
        $relative = if ($_.FullName.StartsWith($stageClean, [System.StringComparison]::OrdinalIgnoreCase)) {
            $_.FullName.Substring($stageClean.Length).TrimStart('\', '/').Replace('\', '/')
        } else {
            $_.Name
        }
        "{0} *{1}" -f (Get-FileHash -Algorithm SHA256 -LiteralPath $_.FullName).Hash, $relative
    }
[IO.File]::WriteAllLines("$stage\SHA256SUMS.txt", $checksumLines, [Text.UTF8Encoding]::new($false))
Write-Host "checksums: $($checksumLines.Count) files"

Push-Location $stage
& 7z a -tzip -mx=9 -mcu=on $zip . | Out-Null
if ($LASTEXITCODE -ne 0) { throw "7z failed with exit code $LASTEXITCODE" }
Pop-Location

Write-Host ""
Write-Host "staged at $stage"
Get-ChildItem $stage | ForEach-Object { "  {0,-42} {1,10:N0}" -f $_.Name, $_.Length }
Write-Host ""
Write-Host ("zip: {0}  ({1:N1} MB)" -f $zip, ((Get-Item $zip).Length / 1MB))
