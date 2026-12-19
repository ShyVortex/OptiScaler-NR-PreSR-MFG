#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

// The RTX 20/30 MFG unlocker is the open-source reconstruction (A7mdwassa/dlssg_sm86) pinned as the
// external/dlssg_sm86 submodule. Release packaging builds its proxy and backend from that source instead of
// downloading the closed-source release binaries. NVIDIA's runtime DLLs and binary kernel packs are not part of
// either source tree; get_sm86_assets.ps1 extracts only the pinned kernel packs, and both packaging scripts invoke
// the submodule's release builder.
//
// Validates:
// 1. The external/dlssg_sm86 submodule is declared with the expected URL and its MIT licence/builder are present.
// 2. package_release.ps1 builds from the submodule with ENABLE_KERNELS=1, never downloads the closed-source release,
//    keeps modular verification and sr/ + xefg/ pruning, and stages licence/notices/README/docs from the submodule.
// 3. package_sm86_srrr_addon.ps1 builds through the submodule builder, verifies the four SR/RR asset hashes, stages
//    only sr/ + rr/ with notices/licence, and requires the licence switch.
// 4. get_sm86_assets.ps1 pins the NVIDIA kernel asset bundle and the four kernel pack hashes, extracts only those
//    kernel packs, and never extracts the closed-source proxy/backend.
// 5. package_release.yml uses checkout@v6 with submodules, prepares the kernel assets, passes Sm86KernelsSource to
//    both packaging paths with hashtable splatting, and no longer references the closed-source download flow.
// 6. All three scripts target the same 0.4.3-bugfix2 identity.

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
    assert(Contains(submoduleIni, "SpoofArchValue=blackwell"));
    std::puts("Test 1 PASS: open-source external/dlssg_sm86 submodule and inputs present");

    // Test 2: main package builds from the submodule, never downloads the closed-source release
    assert(Contains(packageScript, "$sm86Submodule = \"$root\\external\\dlssg_sm86\""));
    assert(Contains(packageScript, "\\scripts\\build_release_windows.ps1"));
    assert(Contains(packageScript, "& $sm86Builder -ReleaseDir $sm86Release"));
    assert(Contains(packageScript, "$env:ENABLE_KERNELS = '1'"));
    assert(Contains(packageScript, "$env:KERNELS_SOURCE = $sm86Kernels"));
    assert(Contains(packageScript, "[string]$Sm86KernelsSource"));
    assert(Contains(packageScript, "SpoofArchValue"));
    for (const char* forbidden : { "releases/download/", "dlssg-release-", "sdli1995/dlssg_for_sm86", "sdli1995",
                                   "UpdateAmpereMfg", "Sm86ReleaseSha256" })
        assert(!Contains(packageScript, forbidden) &&
               "package_release.ps1 must not use the closed-source release flow");
    const auto packageVersion = Matches(packageScript, std::regex("\\$Sm86ModVersion = '([^']+)'"));
    assert(packageVersion.size() == 1 && *packageVersion.begin() == pinned);

    const size_t licenseStaged = packageScript.find("$sm86DestDir\\LICENSE.md");
    const size_t licenseSource = packageScript.find("$sm86Submodule\\LICENSE.md");
    const size_t licenseFallback = packageScript.find("$root\\Licenses\\dlssg_for_sm86_LICENSE.md");
    assert(licenseStaged != std::string::npos && "the reconstruction licence must be staged beside its DLLs");
    assert(licenseSource != std::string::npos && "the submodule LICENSE.md must be preferred");
    assert(licenseFallback != std::string::npos && "the vendored licence must be the fallback");
    assert(licenseSource < licenseFallback && "the submodule LICENSE.md must be tried before the vendored copy");
    assert(Contains(packageScript, "throw \"Ampere/Turing SM86/SM75 licence not staged"));
    assert(Contains(packageScript, "THIRD_PARTY_NOTICES.txt"));
    assert(Contains(packageScript, "$sm86Submodule\\README.md"));
    assert(Contains(packageScript, "$sm86Submodule\\docs"));
    assert(Contains(packageScript, "$sm86Submodule\\config\\dlssg_sm86.ini"));
    assert(Contains(packageScript, "$components = @('backend', 'kernels', 'runtime')"));
    assert(Contains(packageScript, "foreach ($ex in @('sr', 'xefg'))"));
    for (const char* required : { "backend\\sm86_backend.dll", "kernels\\fg_kernels.dll", "runtime\\nvngx_dlssg.dll" })
        assert(Contains(packageScript, required));
    assert(packageScript.find("package_sm86_srrr_addon") == std::string::npos);
    std::puts("Test 2 PASS: package_release.ps1 builds the open-source submodule and keeps modular pruning");

    // Test 3: add-on builds through the submodule builder and stages only verified sr/ + rr/ assets
    assert(Contains(addon, "$sm86Submodule\\scripts\\build_release_windows.ps1"));
    assert(Contains(addon, "& $sm86Builder -ReleaseDir $releaseDir"));
    assert(Contains(addon, "$env:ENABLE_KERNELS = '1'"));
    assert(Contains(addon, "$env:KERNELS_SOURCE = $sm86Kernels"));
    assert(Contains(addon, "[string]$Sm86KernelsSource"));
    for (const char* forbidden :
         { "releases/download/", "dlssg-release-", "manifest.json", "sdli1995", "$PinnedReleaseSha256" })
        assert(!Contains(addon, forbidden) &&
               "package_sm86_srrr_addon.ps1 must not download the closed-source release");
    const auto addonVersion = Matches(addon, std::regex("\\$ModVersion = '([^']+)'"));
    assert(addonVersion.size() == 1 && *addonVersion.begin() == pinned);
    const std::set<std::string> expectedRouteHashes = { dlssHash, srHash, dlssdHash, rrHash };
    assert(Matches(addon, std::regex("'([0-9a-f]{64})'")) == expectedRouteHashes);
    const std::set<std::string> expectedRouteKeys = {
        "dlssg_sm86/sr/nvngx_dlss.dll",
        "dlssg_sm86/sr/sr_kernels.dll",
        "dlssg_sm86/rr/nvngx_dlssd.dll",
        "dlssg_sm86/rr/rr_kernels.dll",
    };
    assert(Matches(addon, std::regex("'(dlssg_sm86/[^']+)'\\s*=\\s*'[0-9a-f]{64}'")) == expectedRouteKeys);
    assert(Contains(addon, "Join-Path $stage 'OptiScaler/dlssg_sm86'"));
    assert(Contains(addon, "foreach ($notice in @('THIRD_PARTY_NOTICES.txt', 'LICENSE.md'))"));
    assert(Contains(addon, "$src = Join-Path $sm86Submodule $notice"));
    assert(Contains(addon, "if (-not $AcceptAmpereMfgLicenses)"));
    assert(Contains(addon, "throw 'The SR/RR add-on bundles NVIDIA DLSS snippets"));
    assert(Contains(addon, "open-source dlssg_sm86 reconstruction"));
    assert(Contains(addon, "SR-RR-ADDON.txt"));
    assert(addon.find("Get-FileHash") < addon.find("Copy-Item -LiteralPath $src -Destination $dest") &&
           "route asset hashes are checked before staging");
    std::puts("Test 3 PASS: the SR/RR add-on builds the open-source submodule, verified sr/ + rr/ only");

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

    // Test 5: workflow integration
    assert(Contains(workflow, "actions/checkout@v6"));
    assert(Contains(workflow, "submodules: 'true'"));
    assert(Contains(workflow, "get_sm86_assets.ps1"));
    assert(Contains(workflow, "external\\dlssg_sm86\\scripts\\build_release_windows.ps1"));
    assert(Contains(workflow, "inputs.include_ampere_mfg || inputs.build_sm86_srrr_addon"));
    assert(Contains(workflow, "$params[\"Sm86KernelsSource\"] = \"external\\dlssg_sm86\\dlssg_sm86\""));
    assert(Contains(workflow, "Sm86KernelsSource = \"external\\dlssg_sm86\\dlssg_sm86\""));
    for (const char* forbidden : { "dlssg_for_sm86", "sdli1995", "dlssg-release-" })
        assert(!Contains(workflow, forbidden) && "the packaging workflow must not reference the closed-source flow");
    assert(Contains(workflow, "build_sm86_srrr_addon:"));
    assert(Contains(workflow, "if: ${{ inputs.build_sm86_srrr_addon }}"));
    assert(Contains(workflow, "& .\\package_sm86_srrr_addon.ps1 @params"));
    std::puts("Test 5 PASS: workflow prepares submodule kernel assets and drives both packaging paths");

    // Test 6: shared version identity across scripts and workflow
    const std::regex release("(0\\.4\\.[0-9]+(?:-[A-Za-z0-9]+)?)");
    for (const auto* text : { &packageScript, &addon, &assets, &workflow })
        for (const auto& version : Matches(*text, release))
            assert(version == pinned && "a message names a different release than the pinned one");
    std::puts("Test 6 PASS: packaging scripts share the 0.4.3-bugfix2 identity");

    std::puts("All SM86 packaging pin tests passed (6/6).");
    return 0;
}
