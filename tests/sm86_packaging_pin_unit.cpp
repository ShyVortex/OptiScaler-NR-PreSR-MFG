#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

// The RTX 20/30 MFG unlocker has two packaging sources selected by -Sm86Source:
// - sdli1995 (default, until open-source parity testing passes): pinned sdli1995 release zip, SHA-256 checked.
// - OpenSource (opt-in): builds the pinned external/dlssg_sm86 submodule via its release builder (ENABLE_KERNELS=1),
//   with NVIDIA kernel packs isolated in get_sm86_assets.ps1.
//
// Validates:
// 1. The external/dlssg_sm86 submodule is declared with the expected URL and its MIT licence/builder are present.
// 2. package_release.ps1 defaults to sdli1995 (release zip pin, hash before extraction, UpdateAmpereMfg, 310.1), and
//    its OpenSource branch builds the submodule, keeps modular verification/pruning, and stages licence/notices/docs.
// 3. package_sm86_srrr_addon.ps1 supports both sources, defaulting to the pinned sdli1995 release zip (with
//    SourceZip/hash/manifest checks) and building the OpenSource route with pinned asset hashes.
// 4. get_sm86_assets.ps1 pins the NVIDIA kernel asset bundle and four kernel pack hashes, extracts only those kernel
//    packs, and never extracts the closed-source proxy/backend.
// 5. package_release.yml exposes sm86_source (default sdli1995) and runs the matching preparation step for each path.
// 6. All paths share the 0.4.3-bugfix2 identity/hash pins.

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s (run from the repository root)\n", path);
        std::exit(1);
    }
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static std::set<std::string> Matches(const std::string& text, const std::regex& pattern)
{
    std::set<std::string> found;
    for (std::sregex_iterator it(text.begin(), text.end(), pattern), end; it != end; ++it)
        found.insert(it->str(1));
    return found;
}

static bool Contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

int main()
{
    const std::string packageScript = ReadFile("package_release.ps1");
    const std::string addon = ReadFile("package_sm86_srrr_addon.ps1");
    const std::string assets = ReadFile("get_sm86_assets.ps1");
    const std::string workflow = ReadFile(".github/workflows/package_release.yml");
    const std::string gitmodules = ReadFile(".gitmodules");
    const std::string submoduleLicense = ReadFile("external/dlssg_sm86/LICENSE.md");
    const std::string submoduleBuilder = ReadFile("external/dlssg_sm86/scripts/build_release_windows.ps1");
    const std::string submoduleIni = ReadFile("external/dlssg_sm86/config/dlssg_sm86.ini");
    const std::string submoduleSpoofPolicy = ReadFile("external/dlssg_sm86/src/common/spoof_policy.h");
    const std::string submoduleLog = ReadFile("external/dlssg_sm86/src/proxy/loader/log.cpp");

    const std::string pinned = "0.4.3-bugfix2";
    const std::string archiveHash = "032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860";
    const std::string fgHash = "1b98a185873edefbfac0fbc2874b1da85289b84c963d340f87c7cc5e7eaff7b3";
    const std::string srHash = "da77fb2ee39137145545511b68a179c85942b32615ddc615dcc4807a9c48801c";
    const std::string rrHash = "66450c1e516c8341323adb95eb4b872b8165ee6bec0edc0c7919368c94d4cc7a";
    const std::string xefgHash = "00bf4d9a07ba9e855c9af2cdf76037c55ed14ab42a19e7f78917413ca846e73f";
    const std::string dlssHash = "858ccff96360c3098db9264cd6f13d04a027e09b6ce7ad5bbc297570e824b4f2";
    const std::string dlssdHash = "8be37e0da7a04852a84e45315f7d231ca59a3c3c71f6b4ea9680e883966b3cbf";

    // Test 1: submodule declaration and source inputs
    assert(Contains(gitmodules, "[submodule \"external/dlssg_sm86\"]"));
    assert(Contains(gitmodules, "\tpath = external/dlssg_sm86"));
    assert(Contains(gitmodules, "\turl = https://github.com/A7mdwassa/dlssg_sm86"));
    assert(Contains(submoduleLicense, "MIT License"));
    assert(Contains(submoduleBuilder, "ENABLE_KERNELS"));
    assert(Contains(submoduleBuilder, "KERNELS_SOURCE"));
    assert(Contains(submoduleSpoofPolicy, "ArchSpoofValue value = ArchSpoofValue::Auto;"));
    assert(!Contains(submoduleIni, "SpoofArchValue=blackwell"));
    assert(Contains(submoduleLog, "dlssg_sm86-open-source"));
    std::puts(
        "Test 1 PASS: open-source external/dlssg_sm86 submodule (Auto default, dedicated identity) and inputs present");

    // Test 2: package_release.ps1 keeps sdli1995 default and adds opt-in OpenSource branch
    assert(Contains(packageScript, "[ValidateSet('sdli1995', 'OpenSource')]"));
    assert(Contains(packageScript, "$Sm86Source = 'sdli1995'"));
    assert(Contains(packageScript, "$Sm86ModVersion = '0.4.3-bugfix2'"));
    assert(Contains(packageScript,
                    "$Sm86ReleaseSha256 = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'"));
    assert(Contains(packageScript, "releases/download/$Sm86ModVersion/dlssg-release-$Sm86ModVersion-x64.zip"));
    assert(Contains(packageScript, "release zip SHA-256 mismatch"));
    assert(Contains(packageScript, "does not state version $Sm86ModVersion; use -UpdateAmpereMfg"));
    assert(Contains(packageScript, "[switch]$UpdateAmpereMfg"));
    assert(Contains(packageScript, "$sm863101Dll = \"$sm86Src\\310.1\\version.dll\""));
    assert(Contains(packageScript, "if ($UpdateAmpereMfg) {"));
    assert(Contains(packageScript, "foreach ($item in Get-ChildItem -LiteralPath $extractedSm86 -Force)"));
    assert(Contains(packageScript, "$target = Join-Path $localSm86 $item.Name"));
    assert(Contains(packageScript,
                    "if (Test-Path -LiteralPath $target) { Remove-Item -LiteralPath $target -Recurse -Force }"));
    assert(Contains(packageScript, "Copy-Item -LiteralPath $item.FullName -Destination $localSm86 -Recurse -Force"));
    assert(!Contains(packageScript, "Remove-Item -LiteralPath $localSm86 -Recurse -Force"));
    assert(Contains(packageScript, "if ($sm86Work) {"));
    assert(packageScript.find("Get-FileHash") < packageScript.find("& 7z x") &&
           "the sdli1995 release zip hash is checked before extraction");

    assert(Contains(packageScript, "if ($Sm86Source -eq 'OpenSource')"));
    assert(Contains(packageScript, "$sm86Submodule = \"$root\\external\\dlssg_sm86\""));
    assert(Contains(packageScript, "\\scripts\\build_release_windows.ps1"));
    assert(Contains(packageScript, "& $sm86Builder -ReleaseDir $sm86Release"));
    assert(Contains(packageScript, "$env:ENABLE_KERNELS = '1'"));
    assert(Contains(packageScript, "$env:KERNELS_SOURCE = $sm86Kernels"));
    assert(Contains(packageScript, "[string]$Sm86KernelsSource"));
    assert(Contains(packageScript, "SpoofArchValue"));
    assert(Contains(packageScript, "dlssg_sm86-open-source"));
    assert(Contains(packageScript, "components = @('backend', 'kernels', 'runtime')"));
    assert(Contains(packageScript, "foreach ($ex in @('sr', 'xefg'))"));
    assert(Contains(packageScript, "310.9 runtime/backend only (no 310.1)"));
    for (const char* required : { "backend\\sm86_backend.dll", "kernels\\fg_kernels.dll", "runtime\\nvngx_dlssg.dll" })
        assert(Contains(packageScript, required));
    const size_t licenseStaged = packageScript.find("$sm86DestDir\\LICENSE.md");
    const size_t licenseSource = packageScript.find("$sm86Submodule\\LICENSE.md");
    const size_t licenseFallback = packageScript.find("$root\\Licenses\\dlssg_for_sm86_LICENSE.md");
    assert(licenseStaged != std::string::npos && licenseSource != std::string::npos &&
           licenseFallback != std::string::npos && licenseSource < licenseFallback);
    assert(Contains(packageScript, "THIRD_PARTY_NOTICES.txt"));
    assert(Contains(packageScript, "$sm86Submodule\\README.md"));
    assert(Contains(packageScript, "$sm86Submodule\\docs"));
    assert(Contains(packageScript, "$sm86Submodule\\config\\dlssg_sm86.ini"));
    std::puts("Test 2 PASS: package_release.ps1 defaults to sdli1995 and keeps the opt-in OpenSource build path");

    // Test 3: add-on supports both sources
    assert(Contains(addon, "[ValidateSet('sdli1995', 'OpenSource')]"));
    assert(Contains(addon, "$Sm86Source = 'sdli1995'"));
    assert(Contains(addon, "$ModVersion = '0.4.3-bugfix2'"));
    assert(Contains(addon, "$PinnedReleaseSha256 = @{"));
    assert(Contains(addon, "'0.4.3-bugfix2' = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'"));
    assert(Contains(addon, "releases/download/$ModVersion"));
    assert(Contains(addon, "dlssg-release-$ModVersion-x64.zip"));
    assert(Contains(addon, "$assetName.sha256"));
    assert(Contains(addon, "[string]$SourceZip"));
    assert(Contains(addon, "Release zip SHA-256 mismatch"));
    assert(Contains(addon, "$manifest.bundle.version -ne $ModVersion"));
    assert(Contains(addon, "does not match manifest.json"));
    assert(addon.find("Get-FileHash") < addon.find("& 7z x") && "the sdli1995 add-on zip is checked before extraction");

    assert(Contains(addon, "if ($Sm86Source -eq 'OpenSource')"));
    assert(Contains(addon, "$sm86Submodule\\scripts\\build_release_windows.ps1"));
    assert(Contains(addon, "& $sm86Builder -ReleaseDir $releaseDir"));
    assert(Contains(addon, "$env:ENABLE_KERNELS = '1'"));
    assert(Contains(addon, "$env:KERNELS_SOURCE = $sm86Kernels"));
    assert(Contains(addon, "[string]$Sm86KernelsSource"));
    const std::set<std::string> expectedRouteHashes = { dlssHash, srHash, dlssdHash, rrHash };
    const std::set<std::string> expectedAddonHashes = { archiveHash, dlssHash, srHash, dlssdHash, rrHash };
    assert(Matches(addon, std::regex("'([0-9a-f]{64})'")) == expectedAddonHashes);
    const std::set<std::string> expectedRouteKeys = {
        "dlssg_sm86/sr/nvngx_dlss.dll",
        "dlssg_sm86/sr/sr_kernels.dll",
        "dlssg_sm86/rr/nvngx_dlssd.dll",
        "dlssg_sm86/rr/rr_kernels.dll",
    };
    assert(Matches(addon, std::regex("'(dlssg_sm86/[^']+)'\\s*=\\s*'[0-9a-f]{64}'")) == expectedRouteKeys);
    assert(Contains(addon, "Join-Path $stage 'OptiScaler/dlssg_sm86'"));
    assert(Contains(addon, "foreach ($notice in @('THIRD_PARTY_NOTICES.txt', 'LICENSE.md'))"));
    assert(Contains(addon, "if (-not $AcceptAmpereMfgLicenses)"));
    assert(Contains(addon, "throw 'The SR/RR add-on bundles NVIDIA DLSS snippets"));
    assert(Contains(addon, "SR-RR-ADDON.txt"));
    assert(Contains(addon, "open-source dlssg_sm86 reconstruction"));
    assert(Contains(addon, "sdli1995 dlssg_for_sm86 $ModVersion"));
    std::puts("Test 3 PASS: the SR/RR add-on supports sdli1995 default and OpenSource opt-in");

    // Test 4: kernel asset helper isolates and hash-pins the NVIDIA kernel packs
    const auto assetVersion = Matches(assets, std::regex("\\$ReleaseVersion = '([^']+)'"));
    assert(assetVersion.size() == 1 && *assetVersion.begin() == pinned);
    assert(Contains(assets,
                    "$ExpectedArchiveSha256 = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'"));
    const std::set<std::string> expectedKernelHashes = { archiveHash, fgHash, srHash, rrHash, xefgHash };
    assert(Matches(assets, std::regex("'([0-9a-f]{64})'")) == expectedKernelHashes);
    for (const char* key :
         { "'kernels/fg_kernels.dll'", "'sr/sr_kernels.dll'", "'rr/rr_kernels.dll'", "'xefg/xefg_kernels.dll'" })
        assert(Contains(assets, key));
    assert(Contains(assets, "System.IO.Compression.FileSystem"));
    assert(Contains(assets, "dlssg_sm86/' + $relative"));
    assert(Contains(assets, "ExtractToFile"));
    assert(Contains(assets, "Get-FileHash"));
    assert(assets.find("Get-FileHash") < assets.find("ExtractToFile") && "archive hash is checked before extraction");
    assert(assets.find("version.dll") == std::string::npos && assets.find("sm86_backend.dll") == std::string::npos &&
           "the asset helper must never extract closed-source proxy or backend binaries");
    assert(Contains(assets, "releases/download/$ReleaseVersion/dlssg-release-$ReleaseVersion-x64.zip"));
    std::puts("Test 4 PASS: get_sm86_assets.ps1 extracts only pinned NVIDIA kernel packs");

    // Test 5: workflow integration for both sources
    assert(Contains(workflow, "actions/checkout@v6"));
    assert(Contains(workflow, "submodules: 'true'"));
    assert(Contains(workflow, "sm86_source:"));
    assert(Contains(workflow, "default: 'sdli1995'"));
    assert(Contains(workflow, "- sdli1995"));
    assert(Contains(workflow, "- OpenSource"));
    assert(Contains(workflow, "inputs.include_ampere_mfg && inputs.sm86_source == 'sdli1995'"));
    assert(Contains(
        workflow, "inputs.sm86_source == 'OpenSource' && (inputs.include_ampere_mfg || inputs.build_sm86_srrr_addon)"));
    assert(Contains(workflow, "releases/download/$sm86ModVersion/dlssg-release-$sm86ModVersion-x64.zip"));
    assert(Contains(workflow, "$sm86ModVersion = '0.4.3-bugfix2'"));
    assert(
        Contains(workflow, "$sm86ReleaseSha256 = '032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860'"));
    assert(Contains(workflow, "get_sm86_assets.ps1"));
    assert(Contains(workflow, "$params[\"Sm86Source\"] = $env:SM86_SOURCE"));
    assert(Contains(workflow, "Sm86Source = $env:SM86_SOURCE"));
    assert(Contains(workflow, "$params[\"Sm86KernelsSource\"] = \"external\\dlssg_sm86\\dlssg_sm86\""));
    assert(Contains(workflow, "SM86_SOURCE: ${{ inputs.sm86_source }}"));
    assert(Contains(workflow, "build_sm86_srrr_addon:"));
    assert(Contains(workflow, "if: ${{ inputs.build_sm86_srrr_addon }}"));
    assert(Contains(workflow, "& .\\package_sm86_srrr_addon.ps1 @params"));
    std::puts("Test 5 PASS: workflow exposes sm86_source default sdli1995 and prepares each source correctly");

    // Test 6: shared version and hash identity across scripts and workflow
    const auto packageVersion = Matches(packageScript, std::regex("\\$Sm86ModVersion = '([^']+)'"));
    assert(packageVersion.size() == 1 && *packageVersion.begin() == pinned);
    assert(Matches(packageScript, std::regex("\\$Sm86ReleaseSha256 = '([0-9a-f]{64})'")) ==
           std::set<std::string> { archiveHash });
    const auto addonVersion = Matches(addon, std::regex("\\$ModVersion = '([^']+)'"));
    assert(addonVersion.size() == 1 && *addonVersion.begin() == pinned);
    const auto workflowVersion = Matches(workflow, std::regex("\\$sm86ModVersion = '([^']+)'"));
    assert(workflowVersion.size() == 1 && *workflowVersion.begin() == pinned);
    assert(Matches(workflow, std::regex("\\$sm86ReleaseSha256 = '([0-9a-f]{64})'")) ==
           std::set<std::string> { archiveHash });
    const std::regex release("(0\\.4\\.[0-9]+(?:-[A-Za-z0-9]+)?)");
    for (const auto* text : { &packageScript, &addon, &assets, &workflow })
        for (const auto& version : Matches(*text, release))
            assert(version == pinned && "a message names a different release than the pinned one");
    std::puts("Test 6 PASS: packaging scripts and workflow share the 0.4.3-bugfix2 identity and hash pins");

    std::puts("All SM86 packaging pin tests passed (6/6).");
    return 0;
}
