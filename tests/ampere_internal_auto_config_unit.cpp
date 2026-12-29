#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/dlssg/AmpereInternalPolicy.h"

// Internal mode of the RTX 20/30 DLSS MFG unlocker sets up the FG pipeline by itself.
//
// 1. FGInput auto / nofg / upscaler: the upscaler.
// 2. A custom dlssg / fsrfg / fsrfg30 is used as saved.
// 3. The same values saved by the XeMFG menu (FGOutput=xefg) are not a custom choice; nvngxfg can't be used.
// 4. The legacy selection is hidden while Internal runs or is chosen, and back once the unlocker is off.
// 5. External=true is cleared when the unlocker is switched off or set to Internal, and only then.
// 6. A saved FGOutput=dlssg is reset only when RTX 20/30 is left without unlocker and without replacement.
// 7. "Use upscaler input" is offered only for a custom input that generates nothing.
// 8. The test's enums match OptiScaler/State.h, and the project lists the header.
// 9. dllmain.cpp sets the pipeline from the policy, volatile only, and before the active* mirrors and the quirks.
// 10. The menu hides the selection, takes back what the unlocker had set, keeps FG on/off for the session, and does not
//     switch a running Internal or External session to XeMFG.
//
// g++ -std=c++20 -Wall -Wextra tests/ampere_internal_auto_config_unit.cpp -o /tmp/ampere_internal_auto_config_unit

using namespace AmpereInternalPolicy;

enum class FGInput : uint32_t
{
    NoFG,
    Upscaler,
    DLSSG,
    NvngxFG,
    FSRFG,
    FSRFG30,
    XeFG,
    ForceXeLL,
};

enum class FGOutput : uint32_t
{
    NoFG,
    FSRFG,
    DLSSG,
    XeFG,
};

enum class FGNvngxReplacement : uint32_t
{
    None,
    Nukems,
    Arturs,
    FFX,
    Combo,
};

using In = std::optional<FGInput>;
using Out = std::optional<FGOutput>;
using Repl = std::optional<FGNvngxReplacement>;

static constexpr bool Is(In input, Out output, FGInput expected, InputSource source)
{
    const auto resolved = ResolveInput(input, output);
    return resolved.input == expected && resolved.source == source;
}

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(1);
    }
    std::stringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

static void Test1Automatic()
{
    for (Out output : { Out {}, Out { FGOutput::NoFG }, Out { FGOutput::DLSSG }, Out { FGOutput::XeFG } })
    {
        assert(Is(std::nullopt, output, FGInput::Upscaler, InputSource::Automatic));
        assert(Is(FGInput::NoFG, output, FGInput::Upscaler, InputSource::Automatic));
        assert(Is(FGInput::Upscaler, output, FGInput::Upscaler, InputSource::Automatic));
    }
    assert(Is(FGInput::ForceXeLL, std::nullopt, FGInput::Upscaler, InputSource::Automatic));
    std::printf("Test 1 PASS: auto / nofg / upscaler use the upscaler\n");
}

static void Test2Custom()
{
    for (FGInput input : { FGInput::DLSSG, FGInput::FSRFG, FGInput::FSRFG30 })
        for (Out output : { Out {}, Out { FGOutput::NoFG }, Out { FGOutput::DLSSG }, Out { FGOutput::FSRFG } })
            assert(Is(input, output, input, InputSource::Custom));
    std::printf("Test 2 PASS: a custom input is used as saved\n");
}

static void Test3NotCustom()
{
    for (FGInput input : { FGInput::DLSSG, FGInput::FSRFG, FGInput::FSRFG30 })
        assert(Is(input, FGOutput::XeFG, FGInput::Upscaler, InputSource::XeMfgLeftover));
    assert(Is(FGInput::NvngxFG, std::nullopt, FGInput::Upscaler, InputSource::NvngxIgnored));
    assert(Is(FGInput::NvngxFG, FGOutput::XeFG, FGInput::Upscaler, InputSource::NvngxIgnored));
    std::printf("Test 3 PASS: XeMFG leftovers and nvngxfg fall back to the upscaler\n");
}

static void Test4Visibility()
{
    static_assert(HideLegacySelection(true, true, true));    // running
    static_assert(HideLegacySelection(false, true, true));   // chosen, before the restart
    static_assert(HideLegacySelection(true, true, false));   // running, External chosen next
    static_assert(!HideLegacySelection(true, false, true));  // unlocker off: choose the next setup
    static_assert(!HideLegacySelection(false, false, true)); // mode saved, unlocker off
    static_assert(!HideLegacySelection(false, false, false));
    static_assert(!HideLegacySelection(false, true, false)); // External: its own early return
    std::printf("Test 4 PASS: legacy selection hidden only for Internal\n");
}

static void Test5External()
{
    static_assert(ClearsExternal(true, true, true));    // External -> Internal
    static_assert(ClearsExternal(true, false, false));  // External -> off / XeMFG
    static_assert(ClearsExternal(true, false, true));   // Internal -> off, stale value from an older INI
    static_assert(!ClearsExternal(true, true, false));  // Internal -> External
    static_assert(!ClearsExternal(false, true, true));  // unlocker just enabled: startup corrects it
    static_assert(!ClearsExternal(false, false, true)); // no unlocker: the user's own External stays
    static_assert(!ClearsExternal(false, false, false));
    std::printf("Test 5 PASS: External is cleared only on leaving External mode or the unlocker\n");
}

static void Test6DlssgOutput()
{
    const Out dlssg = FGOutput::DLSSG;
    assert(ClearsDlssgOutput(true, false, true, dlssg, Repl {}));
    assert(ClearsDlssgOutput(true, false, true, dlssg, Repl { FGNvngxReplacement::None }));
    assert(!ClearsDlssgOutput(true, false, true, dlssg, Repl { FGNvngxReplacement::Nukems }));
    assert(!ClearsDlssgOutput(true, false, true, Out { FGOutput::XeFG }, Repl {}));
    assert(!ClearsDlssgOutput(true, false, true, Out {}, Repl {}));
    assert(!ClearsDlssgOutput(true, true, true, dlssg, Repl {}));
    assert(!ClearsDlssgOutput(true, false, false, dlssg, Repl {}));
    assert(!ClearsDlssgOutput(false, false, true, dlssg, Repl {}));
    std::printf("Test 6 PASS: only a dead FGOutput=dlssg is reset\n");
}

static void Test7Offer()
{
    static_assert(OffersUpscalerInput(InputSource::Custom, 0));
    static_assert(!OffersUpscalerInput(InputSource::Custom, 1));
    static_assert(!OffersUpscalerInput(InputSource::Automatic, 0));
    static_assert(!OffersUpscalerInput(InputSource::XeMfgLeftover, 0));
    static_assert(!OffersUpscalerInput(InputSource::NvngxIgnored, 0));
    std::printf("Test 7 PASS: the upscaler is offered only for an idle custom input\n");
}

static void Test8Sources()
{
    const std::string state = ReadFile("OptiScaler/State.h");
    for (const char* name : { "enum class FGInput", "    Upscaler,", "    NvngxFG,", "    FSRFG30,", "    ForceXeLL,",
                              "enum class FGOutput", "enum class FGNvngxReplacement" })
        assert(state.find(name) != std::string::npos);

    for (const char* project : { "OptiScaler/OptiScaler.vcxproj", "OptiScaler/OptiScaler.vcxproj.filters" })
        assert(ReadFile(project).find("framegen\\dlssg\\AmpereInternalPolicy.h") != std::string::npos);
    std::printf("Test 8 PASS: enum names and project entries\n");
}

static void Test9Startup()
{
    const std::string dllmain = ReadFile("OptiScaler/dllmain.cpp");
    const auto begin = dllmain.find("if (ampereMfgInternalRequested && !State::Instance().externalFrameGeneration)");
    const auto end = dllmain.find("if (State::Instance().externalFrameGeneration)", begin);
    assert(begin != std::string::npos && end != std::string::npos);
    const std::string block = dllmain.substr(begin, end - begin);

    for (const char* line :
         { "cfg->FGInput.value_for_config(), cfg->FGOutput.value_for_config()",
           "cfg->FGEnabled.set_volatile_value(true)", "cfg->FGInput.set_volatile_value(resolved.input)",
           "cfg->FGOutput.set_volatile_value(FGOutput::DLSSG)",
           "cfg->FGNvngxReplacement.set_volatile_value(FGNvngxReplacement::None)",
           "ampereMfgInternalInput = resolved.source", "ampereMfgInternalActive = true" })
        assert(block.find(line) != std::string::npos);
    // A plain assignment would end up in the user's INI.
    for (const char* saved : { "cfg->FGEnabled =", "cfg->FGInput =", "cfg->FGOutput =", "cfg->FGNvngxReplacement =" })
        assert(block.find(saved) == std::string::npos);

    assert(dllmain.find("internal mode requires") == std::string::npos);
    assert(begin < dllmain.find("State::Instance().activeFgInput = Config::Instance()->FGInput.value_or_default()"));
    assert(begin < dllmain.find("CheckQuirks(possibleNvidia)"));
    std::printf("Test 9 PASS: startup sets the pipeline for the session only\n");
}

static void Test10Menu()
{
    const std::string menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    const auto has = [&](const char* text) { return menu.find(text) != std::string::npos; };

    // Hidden selection: replaced by the status, and none of the block's own resets may touch the config.
    const auto hide = menu.find("const bool hideFgSelection = AmpereInternalPolicy::HideLegacySelection(");
    assert(hide != std::string::npos && hide < menu.find("/// FG INPUTS"));
    assert(has("if (hideFgSelection)"));
    assert(has("RenderAmpereInternalStatus(ctx);"));
    for (const char* reset : { "if (!hideFgSelection && !config->FGInput.has_value())",
                               "if (!hideFgSelection && !config->FGOutput.has_value())",
                               "if (!hideFgSelection && !config->FGNvngxReplacement.has_value())",
                               "if (!hideFgSelection && config->FGInput != FGInput::NoFG",
                               "if (!hideFgSelection && config->FGOutput != FGOutput::NoFG",
                               "if (!hideFgSelection && config->FGInput == FGInput::NvngxFG)" })
        assert(has(reset));

    // Leaving the unlocker.
    assert(has("AmpereInternalPolicy::ClearsExternal(hadAmpere, flags.turingAmpere, internalMode)"));
    assert(has("AmpereInternalPolicy::ClearsDlssgOutput("));
    assert(has("config->FGInput = config->FGInput.value_for_config();"));
    assert(has("config->ExternalFrameGeneration = ampereModeIdx == 0;"));

    // Session-only on/off, from the menu and the hotkey.
    assert(has("config.FGEnabled.set_volatile_value(enabled)"));
    assert(has("SetFgEnabled(*config, state, fgActive);"));
    assert(has("SetFgEnabled(*config, state, !config->FGEnabled.value_or_default());"));

    // XeMFG chosen during an Internal / External session: stored, not started.
    const auto store = menu.find("config->FGOutput = FGOutput::XeFG;");
    const auto guard = menu.find("if (!xeLiveSwitch)");
    const auto live = menu.find("state.activeFgOutput = FGOutput::XeFG;");
    assert(store < guard && guard < live && live != std::string::npos);
    assert(menu.find("state.activeFgOutput = FGOutput::XeFG;", live + 1) == std::string::npos);

    const std::string loader = ReadFile("OptiScaler/framegen/xefg/XeMfgLoader.cpp");
    assert(loader.find("|| State::Instance().externalFrameGeneration;") != std::string::npos);
    assert(loader.find("|| State::Instance().ampereMfgInternalActive;") != std::string::npos);
    std::printf("Test 10 PASS: menu wiring\n");
}

int main()
{
    Test1Automatic();
    Test2Custom();
    Test3NotCustom();
    Test4Visibility();
    Test5External();
    Test6DlssgOutput();
    Test7Offer();
    Test8Sources();
    Test9Startup();
    Test10Menu();
    std::printf("All 10 tests PASS\n");
    return 0;
}
