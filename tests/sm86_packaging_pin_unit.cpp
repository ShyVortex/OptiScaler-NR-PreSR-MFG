#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>

// The RTX 20/30 MFG unlocker (sdli1995 dlssg_for_sm86) is downloaded as its release zip in both release paths. They
// must pin the same release and SHA-256, keep the modular verification, and keep pruning sr/ and xefg/ (architecture
// rule 4). Since 0.4.3-bugfix the git tags keep the previous build's DLLs: the fixed DLLs are only in the release zip,
// so a git-tag fetch would ship stale binaries.
//
// Validates:
// 1. package_release.ps1 and package_release.yml pin the same release (currently 0.4.3-bugfix2) and the same SHA-256,
//    download the release zip, check the hash before extracting, and no longer fetch a git tag. A local copy must
//    state the pinned version.
// 2. No message in the release paths or the add-on names a different 0.4.N release than the pinned one.
// 3. The script still requires backend / kernels / runtime and prunes sr / xefg.
// 4. The mod's MIT licence (sdli1995 0.4.2+) ships beside its DLLs: the source LICENSE.md when present, otherwise the
//    vendored Licenses/dlssg_for_sm86_LICENSE.md (the git tag CI fetches has no LICENSE.md).
// 5. The SR/RR add-on (package_sm86_srrr_addon.ps1, sdli1995 0.4.3+) takes the same release and SHA-256 as the pin,
//    verifies the release zip before extracting it (pinned hash, plus the .sha256 when the release has one) and every
//    staged file against manifest.json when the zip has one, stages only sr/ + rr/ with the notices, needs the licence
//    switch, and the workflow builds it only on request with hashtable splatting.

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
        found.insert((*it)[1].str());
    return found;
}

int main()
{
    const std::string script = ReadFile("package_release.ps1");
    const std::string workflow = ReadFile(".github/workflows/package_release.yml");
    const std::string addon = ReadFile("package_sm86_srrr_addon.ps1");
    // Test 1
    const auto scriptVersion = Matches(script, std::regex("\\$Sm86ModVersion = '([^']+)'"));
    const auto workflowVersion = Matches(workflow, std::regex("\\$sm86ModVersion = '([^']+)'"));
    const auto scriptHash = Matches(script, std::regex("\\$Sm86ReleaseSha256 = '([^']+)'"));
    const auto workflowHash = Matches(workflow, std::regex("\\$sm86ReleaseSha256 = '([^']+)'"));
    assert(scriptVersion.size() == 1 && workflowVersion.size() == 1);
    assert(scriptVersion == workflowVersion && "script and workflow must pin the same dlssg_for_sm86 release");
    assert(scriptHash.size() == 1 && scriptHash == workflowHash && "script and workflow must pin the same SHA-256");
    const std::string pinned = *scriptVersion.begin();
    assert(pinned == "0.4.3-bugfix2");
    assert(std::regex_match(*scriptHash.begin(), std::regex("[0-9a-f]{64}")));
    for (const auto* text : { &script, &workflow })
    {
        assert(text->find("origin tags/") == std::string::npos && "git tags keep stale DLLs since 0.4.3-bugfix");
        assert(text->find("releases/download/") != std::string::npos);
        assert(text->find("Get-FileHash") != std::string::npos);
        assert(text->find("release zip SHA-256 mismatch") != std::string::npos);
        assert(text->find("Get-FileHash") < text->find("& 7z x") && "the hash is checked before extraction");
    }
    assert(script.find("does not state version $Sm86ModVersion; use -UpdateAmpereMfg") != std::string::npos);
    std::printf("Test 1 PASS: both release paths pin dlssg_for_sm86 %s and its SHA-256\n", pinned.c_str());

    // Test 2
    const std::regex release("(0\\.4\\.[0-9]+(?:-[A-Za-z0-9]+)?)");
    for (const auto* text : { &script, &workflow, &addon })
        for (const auto& version : Matches(*text, release))
            assert(version == pinned && "a message names a different release than the pinned one");
    std::puts("Test 2 PASS: messages name the pinned release only");

    // Test 3
    assert(script.find("$components = @('backend', 'kernels', 'runtime')") != std::string::npos);
    assert(script.find("foreach ($ex in @('sr', 'xefg'))") != std::string::npos);
    for (const char* required : { "backend\\sm86_backend.dll", "kernels\\fg_kernels.dll", "runtime\\nvngx_dlssg.dll" })
    {
        assert(script.find(required) != std::string::npos);
        assert(workflow.find(required) != std::string::npos);
    }
    std::puts("Test 3 PASS: modular components required, sr/xefg pruned");

    // Test 4
    const std::string vendored = ReadFile("Licenses/dlssg_for_sm86_LICENSE.md");
    assert(vendored.find("MIT License") != std::string::npos);
    assert(vendored.find("Copyright (c) 2026 sdli1995") != std::string::npos);
    const size_t staged = script.find("$sm86DestDir\\LICENSE.md");
    const size_t source = script.find("$sm86Src\\LICENSE.md");
    const size_t fallback = script.find("$root\\Licenses\\dlssg_for_sm86_LICENSE.md");
    assert(staged != std::string::npos && "the mod's licence must be staged beside its DLLs");
    assert(source != std::string::npos && "the source folder's LICENSE.md must be preferred");
    assert(fallback != std::string::npos && "the vendored licence must be the fallback");
    assert(source < fallback && "the source LICENSE.md must be tried before the vendored copy");
    assert(script.find("throw \"Ampere/Turing SM86/SM75 licence not staged") != std::string::npos);
    std::puts("Test 4 PASS: the mod's MIT licence is staged (source first, vendored fallback)");

    // Test 5
    {
        std::smatch m;
        assert(std::regex_search(addon, m, std::regex("\\[string\\]\\$ModVersion = '([^']+)'")));
        assert(m[1].str() == pinned && "the add-on must take the pinned release");
        // A bugfix release has no .sha256 asset: the add-on must hold the same pinned zip hash.
        const auto addonHash = Matches(addon, std::regex("'" + pinned + "' = '([0-9a-f]{64})'"));
        assert(addonHash == scriptHash && "the add-on must pin the same release SHA-256");
        assert(addon.find("no pinned SHA-256 for") != std::string::npos && "an unverifiable zip must be refused");
        assert(addon.find("releases/download/$ModVersion") != std::string::npos);
        assert(addon.find("dlssg-release-$ModVersion-x64.zip") != std::string::npos);
        assert(addon.find("$assetName.sha256") != std::string::npos);
        assert(addon.find("Release zip SHA-256 mismatch") != std::string::npos);
        assert(addon.find("$manifest.bundle.version -ne $ModVersion") != std::string::npos);
        assert(addon.find("Get-FileHash") < addon.find("& 7z x") && "the zip is checked before extraction");
        assert(addon.find("does not match manifest.json") != std::string::npos);
        assert(addon.find("throw 'The SR/RR add-on bundles NVIDIA DLSS snippets") != std::string::npos);
        assert(addon.find("if (-not $AcceptAmpereMfgLicenses)") != std::string::npos);

        const size_t listStart = addon.find("$routeFiles = @(");
        const size_t listEnd = addon.find(")", listStart);
        assert(listStart != std::string::npos && listEnd != std::string::npos);
        const std::string list = addon.substr(listStart, listEnd - listStart);
        for (const char* file : { "dlssg_sm86/sr/nvngx_dlss.dll", "dlssg_sm86/sr/sr_kernels.dll",
                                  "dlssg_sm86/rr/nvngx_dlssd.dll", "dlssg_sm86/rr/rr_kernels.dll" })
            assert(list.find(file) != std::string::npos);
        assert(Matches(list, std::regex("'([^']+)'")).size() == 4 && "only the sr / rr files are staged");
        assert(list.find("xefg") == std::string::npos);
        assert(addon.find("Join-Path $stage 'OptiScaler/dlssg_sm86'") != std::string::npos);
        assert(addon.find("@('THIRD_PARTY_NOTICES.txt', 'LICENSE.md')") != std::string::npos);

        assert(workflow.find("build_sm86_srrr_addon:") != std::string::npos);
        assert(workflow.find("if: ${{ inputs.build_sm86_srrr_addon }}") != std::string::npos);
        assert(workflow.find("& .\\package_sm86_srrr_addon.ps1 @params") != std::string::npos);
        // The main package keeps sr/ out (Test 3); the add-on is its own zip.
        assert(script.find("package_sm86_srrr_addon") == std::string::npos);
    }
    std::puts("Test 5 PASS: the SR/RR add-on takes the pinned release, verified, sr/ + rr/ only");

    std::puts("All SM86 packaging pin tests passed (5/5).");
    return 0;
}
