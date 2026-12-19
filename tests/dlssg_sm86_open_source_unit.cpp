#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// Source wiring checks for the open-source dlssg_sm86 identity and switchable differences
// (docs/issues/FG/FG-DLSSG-SM86-OPEN-SOURCE-RECONSTRUCTION.md).
//
// Validates:
// 1. Open-source reconstruction has its own ModVariant/display name and detection markers.
// 2. 0.4.3-compatible gates include the open-source variant explicitly.
// 3. AmpereMfgSpoofArchValue config/menu writes [Compatibility] SpoofArchValue when selected (omitted by default).
// 4. LinuxCuModuleBridge is written to the companion INI only for the open-source variant.
// 5. The OpenSource packaging path is opt-in (sdli1995 remains the default).

namespace fs = std::filesystem;

static std::string ReadFile(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static bool Contains(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

int main()
{
    const auto root = fs::weakly_canonical(fs::path(__FILE__)).parent_path().parent_path();
    const std::string loaderH = ReadFile(root / "OptiScaler" / "framegen" / "dlssg" / "AmpereMfgLoader.h");
    const std::string loaderCpp = ReadFile(root / "OptiScaler" / "framegen" / "dlssg" / "AmpereMfgLoader.cpp");
    const std::string statusH = ReadFile(root / "OptiScaler" / "framegen" / "dlssg" / "AmpereMfgStatusText.h");
    const std::string configH = ReadFile(root / "OptiScaler" / "Config.h");
    const std::string configCpp = ReadFile(root / "OptiScaler" / "Config.cpp");
    const std::string ini = ReadFile(root / "OptiScaler.ini");
    const std::string menu = ReadFile(root / "OptiScaler" / "menu" / "menu_common.cpp");
    const std::string releaseScript = ReadFile(root / "package_release.ps1");
    const std::string workflow = ReadFile(root / ".github" / "workflows" / "package_release.yml");

    assert(!loaderH.empty() && !loaderCpp.empty() && !statusH.empty() && !configH.empty() && !configCpp.empty() &&
           !ini.empty() && !menu.empty() && !releaseScript.empty() && !workflow.empty());

    // 1. Identity and detection
    assert(Contains(loaderH, "DlssgSm86OpenSource = 3"));
    assert(Contains(loaderH, "dlssg_sm86-open-source"));
    assert(Contains(loaderH, "DXVK_NVAPI_CUBIN_RETARGET_SM"));
    assert(Contains(loaderH, "backend_cannot_serve_runtime"));
    assert(Contains(loaderH, "isOpenSource && (isSdli040 || isSdli || hasModular040)"));
    assert(Contains(loaderH, "AppendLinuxCuModuleBridgeKey"));
    assert(Contains(loaderH, "SpoofArchValue=Auto"));
    assert(Contains(loaderH, "SpoofArchValue=Ada"));
    assert(Contains(loaderH, "SpoofArchValue=Blackwell"));

    // 2. Explicit gates for the open-source variant
    assert(Contains(statusH, "IsSdli1995Family(status)"));
    assert(Contains(statusH, "IsDlssgSm86OpenSource"));
    assert(Contains(statusH, "DlssgSm86OpenSource"));
    assert(Contains(statusH, "open-source reconstruction"));

    // 3. SpoofArchValue config/menu wiring (omitted by default)
    assert(Contains(configH, "FGDLSSGAmpereMfgSpoofArchValue"));
    assert(Contains(configCpp, "readString(\"DLSSG\", \"AmpereMfgSpoofArchValue\")"));
    assert(Contains(configCpp, "ini.SetValue(\"DLSSG\", \"AmpereMfgSpoofArchValue\""));
    assert(Contains(configCpp, "value_for_config_or(\"default\")"));
    assert(Contains(ini, "AmpereMfgSpoofArchValue=default"));
    assert(Contains(menu, "Arch Spoof Value##sm86"));
    assert(Contains(loaderCpp, "cfg->FGDLSSGAmpereMfgSpoofArchValue.value_or(\"\")"));

    // 4. Open-source-only LinuxCuModuleBridge companion key
    assert(Contains(loaderCpp, "status.Variant == ModVariant::DlssgSm86OpenSource"));
    assert(
        Contains(loaderCpp, "AppendLinuxCuModuleBridgeKey(out, cfg->FGDLSSGLinuxCuModuleBridge.value_or_default())"));

    // 5. Opt-in packaging default remains sdli1995
    assert(Contains(releaseScript, "$Sm86Source = 'sdli1995'"));
    assert(Contains(releaseScript, "if ($Sm86Source -eq 'OpenSource')"));
    assert(Contains(workflow, "default: 'sdli1995'"));
    assert(Contains(workflow, "- OpenSource"));

    std::puts("dlssg_sm86_open_source_unit: all checks passed");
    return 0;
}
