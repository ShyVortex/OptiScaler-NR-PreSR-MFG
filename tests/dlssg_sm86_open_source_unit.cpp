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
// 1. Open-source reconstruction has its own ModVariant/display name and dedicated identity marker.
// 2. 0.4.3-compatible gates include the open-source variant explicitly.
// 3. AmpereMfgSpoofArchValue is written only inside WithSdli043Keys for 0.4.3+ builds and its menu combo is gated.
// 4. LinuxCuModuleBridge is written inside [DLSSG] for the open-source variant; explicit true/false wins and
//    auto keeps the proxy bridge off while OptiScaler's bridge is on, on when OptiScaler's bridge is off.
// 5. Turing is served from 310.9 without a 310.1 folder; the difference is documented.
// 6. The OpenSource packaging path is opt-in (sdli1995 remains the default).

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
    const std::string issueDoc =
        ReadFile(root / "docs" / "issues" / "FG" / "FG-DLSSG-SM86-OPEN-SOURCE-RECONSTRUCTION.md");

    assert(!loaderH.empty() && !loaderCpp.empty() && !statusH.empty() && !configH.empty() && !configCpp.empty() &&
           !ini.empty() && !menu.empty() && !releaseScript.empty() && !workflow.empty() && !issueDoc.empty());

    // 1. Identity and dedicated reconstruction marker only (no borrowed markers)
    assert(Contains(loaderH, "DlssgSm86OpenSource = 3"));
    assert(Contains(loaderH, "needleOpenSourceIdentity = \"dlssg_sm86-open-source\""));
    assert(!Contains(loaderH, "DXVK_NVAPI_CUBIN_RETARGET_SM"));
    assert(!Contains(loaderH, "backend_cannot_serve_runtime"));
    assert(!Contains(loaderH, "sm75family"));
    assert(Contains(loaderH, "isOpenSource && (isSdli040 || isSdli || hasModular040)"));
    assert(Contains(loaderH, "AppendLinuxCuModuleBridgeKey"));
    assert(Contains(loaderH, "canonical = \"Auto\""));
    assert(Contains(loaderH, "canonical = \"Ada\""));
    assert(Contains(loaderH, "canonical = \"Blackwell\""));

    // 2. Explicit gates for the open-source variant
    assert(Contains(statusH, "IsSdli1995Family(status)"));
    assert(Contains(statusH, "IsDlssgSm86OpenSource"));
    assert(Contains(statusH, "DlssgSm86OpenSource"));
    assert(Contains(statusH, "open-source reconstruction"));

    // 3. SpoofArchValue config/menu wiring: omitted by default, emitted only inside WithSdli043Keys, combo gated to a
    //    loaded 0.4.3+ build that can read the key. Auto must be read raw because readString() treats "auto" as absent.
    assert(Contains(configH, "FGDLSSGAmpereMfgSpoofArchValue"));
    assert(Contains(configCpp, "ini.GetValue(\"DLSSG\", \"AmpereMfgSpoofArchValue\", \"default\")"));
    assert(!Contains(configCpp, "readString(\"DLSSG\", \"AmpereMfgSpoofArchValue\")"));
    assert(Contains(configCpp, "ini.SetValue(\"DLSSG\", \"AmpereMfgSpoofArchValue\""));
    assert(Contains(configCpp, "value_for_config_or(\"default\")"));
    assert(Contains(ini, "AmpereMfgSpoofArchValue=default"));
    const auto formatStart = loaderH.find("inline std::string FormatIniContent030(");
    const auto formatEnd = loaderH.find("/// Adds [Compatibility] SpoofArchValue");
    assert(formatStart != std::string::npos && formatEnd != std::string::npos && formatStart < formatEnd);
    assert(loaderH.substr(formatStart, formatEnd - formatStart).find("SpoofArchValue") == std::string::npos);
    const auto withKeysStart = loaderCpp.find("static std::string WithSdli043Keys");
    const auto withKeysEnd =
        loaderCpp.find("std::string GenerateIniContent(bool hasSm75Support, bool is3101Runtime)", withKeysStart);
    assert(withKeysStart != std::string::npos && withKeysEnd != std::string::npos && withKeysStart < withKeysEnd);
    const std::string withSdli043 = loaderCpp.substr(withKeysStart, withKeysEnd - withKeysStart);
    assert(Contains(withSdli043, "IsSdli1995AtLeast043(status)"));
    assert(Contains(withSdli043, "AppendSpoofArchValueKey(out, cfg->FGDLSSGAmpereMfgSpoofArchValue.value_or(\"\"))"));
    assert(Contains(
        menu, "const bool canReadSdli043 = AmpereMfgStatusText::IsSdli1995AtLeast043(status) && status.DllFound;"));
    const auto canReadPos = menu.find("const bool canReadSdli043");
    const auto comboPos = menu.find("Arch Spoof Value##sm86");
    assert(canReadPos != std::string::npos && comboPos != std::string::npos && canReadPos < comboPos);
    const auto gatePos = menu.find("if (canReadSdli043)", canReadPos);
    assert(gatePos != std::string::npos && gatePos < comboPos);

    // 4. Open-source-only LinuxCuModuleBridge companion key: explicit true/false wins; auto keeps it off while
    //    OptiScaler's bridge is on and turns it on when OptiScaler's bridge is explicitly off. OptiScaler's own
    //    [DLSSG] LinuxCuModuleBridge is not reused as a direct value, only consulted for the auto fallback.
    assert(Contains(loaderCpp, "status.Variant == ModVariant::DlssgSm86OpenSource"));
    assert(Contains(withSdli043, "OpenSourceProxyCuModuleBridgeEnabled("));
    assert(Contains(withSdli043, "cfg->FGDLSSGAmpereMfgOpenSourceCuModuleBridge.has_value()"));
    assert(Contains(withSdli043, "cfg->FGDLSSGLinuxCuModuleBridge.value_or_default()"));
    assert(Contains(withSdli043, "AppendLinuxCuModuleBridgeKey(out, proxyBridge)"));
    assert(Contains(configH, "CustomOptional<bool, SoftDefault> FGDLSSGAmpereMfgOpenSourceCuModuleBridge { false };"));
    assert(Contains(configCpp, "readBool(\"DLSSG\", \"AmpereMfgOpenSourceCuModuleBridge\")"));
    assert(Contains(configCpp, "ini.SetValue(\"DLSSG\", \"AmpereMfgOpenSourceCuModuleBridge\""));
    assert(Contains(ini, "AmpereMfgOpenSourceCuModuleBridge=auto"));
    assert(Contains(menu, "Try proxy CuModule bridge##sm86"));
    assert(Contains(menu, "OpenSourceProxyBridgeHookSupported("));
    assert(Contains(menu, "ImGui::BeginDisabled(!hookSupported);"));
    assert(Contains(menu, "status.Variant == AmpereMfgLoader::ModVariant::DlssgSm86OpenSource && canReadSdli043 &&"));
    assert(Contains(menu, "State::Instance().isRunningOnLinux)"));
    assert(Contains(menu, "dlssg_sm86-open-source"));
    assert(!Contains(menu, "sdli1995 Ampere/Turing unlock"));
    assert(!Contains(statusH, "sdli1995 0.4.1 and newer"));

    // 5. Turing/310.1 difference documented and OpenSource packaging stays opt-in.
    assert(Contains(issueDoc, "Turing (RTX 20 / SM75) and 310.1"));
    assert(Contains(releaseScript, "310.9 runtime/backend only (no 310.1)"));
    assert(Contains(releaseScript, "dlssg_sm86-open-source"));
    assert(Contains(releaseScript, "$Sm86Source = 'sdli1995'"));
    assert(Contains(releaseScript, "if ($Sm86Source -eq 'OpenSource')"));
    assert(Contains(workflow, "default: 'sdli1995'"));
    assert(Contains(workflow, "- OpenSource"));

    std::puts("dlssg_sm86_open_source_unit: all checks passed");
    return 0;
}
