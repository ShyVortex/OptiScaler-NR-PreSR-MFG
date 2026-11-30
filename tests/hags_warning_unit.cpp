// HAGS warning for the DLSS FG / MFG unlocker (DLSS Unlocked #76): the rules in the production header
// OptiScaler/misc/HagsPolicy.h, and source checks that getGpuInfo reads the real state (through the D3DKMT
// trampoline, never the spoofed export), stays off on Linux, logs it, and that the MFG menu section shows it.
//
// Build and run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/hags_warning_unit tests/hags_warning_unit.cpp && /tmp/hags_warning_unit

#include "../OptiScaler/misc/HagsPolicy.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

using namespace HagsPolicy;

static int g_failures = 0;
static int g_checks = 0;

static void Check(bool condition, const std::string& name)
{
    g_checks++;
    if (!condition)
    {
        g_failures++;
        std::printf("FAIL: %s\n", name.c_str());
    }
}

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static std::string Slice(const std::string& text, const std::string& from, const std::string& to)
{
    const auto begin = text.find(from);
    if (begin == std::string::npos)
        return {};
    const auto end = text.find(to, begin + from.size());
    return text.substr(begin, end == std::string::npos ? std::string::npos : end - begin);
}

int main()
{
    // 1. Caps → state
    Check(FromCaps(false, true, true) == HagsState::Unknown, "failed query stays unknown");
    Check(FromCaps(true, true, true) == HagsState::On, "supported + enabled is on");
    Check(FromCaps(true, true, false) == HagsState::Off, "supported + disabled is off");
    Check(FromCaps(true, false, false) == HagsState::NotSupported, "unsupported is not supported");

    // 2. Warn only on Windows, only for a known off / unsupported state, only with an unlocker owner
    Check(ShouldWarn(false, HagsState::Off, true), "Windows + off + unlocker warns");
    Check(ShouldWarn(false, HagsState::NotSupported, true), "Windows + unsupported + unlocker warns");
    Check(!ShouldWarn(false, HagsState::On, true), "on never warns");
    Check(!ShouldWarn(false, HagsState::Unknown, true), "unknown never warns");
    Check(!ShouldWarn(true, HagsState::Off, true), "Linux never warns");
    Check(!ShouldWarn(false, HagsState::Off, false), "no unlocker, no warning");

    // 3. Text
    Check(std::strcmp(StateName(HagsState::Off), "off") == 0, "state name off");
    Check(std::strstr(WarningText(HagsState::Off), "Turn it on") != nullptr, "off text says how to fix it");
    Check(std::strstr(WarningText(HagsState::NotSupported), "Windows 10 2004") != nullptr,
          "unsupported text names the requirement");

    // 4. Wiring in getGpuInfo
    const auto dllmain = ReadFile("OptiScaler/dllmain.cpp");
    const auto probe = Slice(dllmain, "static HagsPolicy::HagsState ReadRealHagsState()", "DWORD WINAPI getGpuInfo");
    Check(!probe.empty(), "ReadRealHagsState exists before getGpuInfo");
    Check(probe.find("o_D3DKMTQueryAdapterInfo != nullptr") != std::string::npos &&
              probe.find("? o_D3DKMTQueryAdapterInfo") != std::string::npos,
          "the probe prefers the trampoline over the hooked export");
    Check(probe.find("KMTQAITYPE_WDDM_2_7_CAPS") != std::string::npos, "the probe reads the WDDM 2.7 caps");
    Check(probe.find("0x10DE") != std::string::npos, "the probe reads the NVIDIA adapter");
    Check(probe.find("closeAdapter(&close)") != std::string::npos, "every adapter handle is closed");

    const auto gpuInfo = Slice(dllmain, "DWORD WINAPI getGpuInfo", "DlssNr::DriverGate::Resolve");
    Check(gpuInfo.find("if (!state.isRunningOnLinux)\n            state.hagsState = ReadRealHagsState();") !=
              std::string::npos,
          "the state is read only on Windows");
    Check(gpuInfo.find("HagsPolicy::ShouldWarn(state.isRunningOnLinux, state.hagsState,") != std::string::npos &&
              gpuInfo.find("unlocker.owner != MfgUnlockerSelect::Owner::None") != std::string::npos,
          "the warning follows ShouldWarn with the unlocker owner");
    Check(gpuInfo.find("LOG_INFO(\"HAGS (hardware-accelerated GPU scheduling): {}\"") != std::string::npos,
          "the state is always logged");
    Check(gpuInfo.find("LOG_WARN(\"DLSS FG unlocker: {}\", HagsPolicy::WarningText(state.hagsState))") !=
              std::string::npos,
          "the warning is logged");

    // 5. Menu: amber line in the MFG section, from the startup state, before the restart note
    const auto menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    const auto section =
        Slice(menu, "CollapsingHeader(\"DLSS Multi-Frame Generation (MFG)\")", "if (mfgView.restartNeeded)");
    Check(section.find("if (state.hagsWarning)") != std::string::npos, "the menu warns from state.hagsWarning");
    Check(section.find("StatusTextWrapped(menuScale, \"%s\", HagsPolicy::WarningText(state.hagsState));") !=
              std::string::npos,
          "the menu text wraps at a bounded width (rule 10)");
    Check(section.find("TextWrapped(") == section.find("StatusTextWrapped(") + std::strlen("Status"),
          "no column-edge TextWrapped in the section");

    // 6. While the warning shows, the RTX 40 and RTX 20 / 30 sub-blocks are hidden (DLSS FG cannot run)
    Check(section.find("\"The unlocker settings are hidden until it is on.\"") != std::string::npos,
          "the menu says why the settings are hidden");
    Check(menu.find("if (!state.hagsWarning && (config->FGDLSSGAdaMfgUnlock.value_or_default() || "
                    "adaEnabledForSession))") != std::string::npos,
          "the RTX 40 sub-block is hidden while HAGS is off");
    Check(menu.find("if (ampereActive && !state.hagsWarning)") != std::string::npos,
          "the RTX 20 / 30 sub-block is hidden while HAGS is off");

    // 7. The spoof is untouched: SpoofHAGS still defaults to DLSS-G inputs only
    const auto config = ReadFile("OptiScaler/Config.cpp");
    Check(config.find("SpoofHAGS.set_volatile_value(FGInput.value_or_default() == FGInput::NvngxFG ||") !=
              std::string::npos,
          "SpoofHAGS default unchanged");

    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
