#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/xefg/XeMfgGameCeiling.h"
#include "../OptiScaler/framegen/xefg/XeMfgOffPolicy.h"

// XeMFG Source=Game: MaxInterpolatedFrames is the most generated frames offered to the game
// (docs/issues/FG/FG-XEMFG-GAME-MAX-FRAMES-IGNORED.md).
//
// 1. Source=Game with MaxInterpolatedFrames 1..5 under a patched provider (5) reports that value.
// 2. A failed or rolled-back patch (EffectiveMax 1) still reports 1.
// 3. Before the patch, a native value below the user's maximum is never raised.
// 4. Source=OptiScaler gets the provider value unchanged.
// 5. Out-of-range MaxInterpolatedFrames gives the default (3 = 4X).
// 6. A request above the maximum is capped; at or below it is unchanged; 0 (eOff) stays 0.
// 7. One default everywhere: Config.h, dllmain.cpp, the menu policy and the INI say 3.
// 8. Wiring: every maximum reported to the game (Streamline GetState / SetOptions, NGX MultiFrameCountMax) goes through
//    XeMfgLoader::GameFacingMax; the RTX 40 lines are untouched.
// 9. Wiring: hkslDLSSGSetOptions caps the game's count with ClampRequest before XeFG, only while XeMFG runs, and the
//    capped count feeds SetInterpolatedFrameCount, dlssgDetectedInterpolationCount and Reflex. No Deactivate, no
//    fg->Mutex, eOff still gives 0.
// 10. Menu rule (Source=Game): a slider move queues a count only to bring a running count down to the new maximum.
// 11. Menu wiring: with Source=Game the slider saves MaxInterpolatedFrames, never calls SetMaxGeneratedFrames, never
//     writes FGXeFGInterpolationCount, and queues only through RequestInterpolatedFrameCount. Source=OptiScaler keeps
//     its branch (Dynamic MFG, ceiling rewrite, queued count). The menu shows the maximum offered to the game.
//
// g++ -std=c++20 -Wall -Wextra tests/xemfg_game_max_frames_unit.cpp -o /tmp/xemfg_game_max_frames_unit

using namespace XeMfgGameCeiling;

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

static void Test1ConfiguredUnderProvider()
{
    for (int configured = 1; configured <= 5; ++configured)
        assert(GameFacingMax(kProviderFrames, configured, true) == static_cast<unsigned int>(configured));
    static_assert(GameFacingMax(5, 4, true) == 4); // the report: 4 set, 5 offered
    std::printf("Test 1 PASS: Source=Game reports MaxInterpolatedFrames under the provider ceiling\n");
}

static void Test2FailedPatch()
{
    for (int configured = 1; configured <= 5; ++configured)
        assert(GameFacingMax(1, configured, true) == 1);
    static_assert(GameFacingMax(1, 3, false) == 1);
    std::printf("Test 2 PASS: a failed patch still reports 1\n");
}

static void Test3NativeNotRaised()
{
    static_assert(GameFacingMax(0, 4, true) == 0);
    static_assert(GameFacingMax(2, 4, true) == 2);
    std::printf("Test 3 PASS: the user's maximum only lowers the reported value\n");
}

static void Test4OptiScalerPassthrough()
{
    for (int configured = -1; configured <= 6; ++configured)
        assert(GameFacingMax(kProviderFrames, configured, false) == kProviderFrames);
    std::printf("Test 4 PASS: Source=OptiScaler gets the provider value\n");
}

static void Test5OutOfRange()
{
    static_assert(ConfiguredMax(0) == 3);
    static_assert(ConfiguredMax(-2) == 3);
    static_assert(ConfiguredMax(6) == 3);
    static_assert(GameFacingMax(5, 9, true) == 3);
    std::printf("Test 5 PASS: out-of-range values give the default\n");
}

static void Test6RequestClamp()
{
    static_assert(ClampRequest(5, 4) == 4);
    static_assert(ClampRequest(4, 4) == 4);
    static_assert(ClampRequest(2, 4) == 2);
    static_assert(ClampRequest(0, 4) == 0);
    static_assert(ClampRequest(3, 1) == 1);
    static_assert(ClampRequest(3, 0) == 1); // an unknown maximum never turns a request into eOff
    std::printf("Test 6 PASS: requests are capped, eOff is kept\n");
}

static void Test7OneDefault()
{
    static_assert(kDefaultFrames == XeMfgOffPolicy::DefaultFrames);

    const std::string config = ReadFile("OptiScaler/Config.h");
    assert(config.find("CustomOptional<int> XeMfgMaxFrames { 3 };") != std::string::npos);

    const std::string dllmain = ReadFile("OptiScaler/dllmain.cpp");
    assert(dllmain.find("XeMfgMaxFrames.value_or(2)") == std::string::npos);
    assert(dllmain.find("std::clamp(cfg->XeMfgMaxFrames.value_or_default(), 1, 5)") != std::string::npos);

    const std::string ini = ReadFile("OptiScaler.ini");
    assert(ini.find("; 1 to 5 - Default (auto) is 3 (4X Multi-Frame Generation)") != std::string::npos);
    std::printf("Test 7 PASS: MaxInterpolatedFrames defaults to 3 everywhere\n");
}

static size_t Count(const std::string& text, const std::string& needle)
{
    size_t count = 0;
    for (size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + needle.size()))
        ++count;
    return count;
}

static void Test8ReportingWiring()
{
    const std::string loader = ReadFile("OptiScaler/framegen/xefg/XeMfgLoader.cpp");
    assert(loader.find("unsigned int GameFacingMax(unsigned int nativeMaximum)") != std::string::npos);
    assert(loader.find("const unsigned int providerMax = EffectiveMax(nativeMaximum);") != std::string::npos);
    assert(loader.find("XeMfgGameCeiling::GameFacingMax(providerMax, config->XeMfgMaxFrames.value_or_default(),") !=
           std::string::npos);
    assert(loader.find("!IsSourceOptiScaler());") != std::string::npos);

    const std::string streamline = ReadFile("OptiScaler/hooks/Streamline_Hooks.cpp");
    assert(streamline.find("XeMfgLoader::EffectiveMax") == std::string::npos);
    assert(Count(streamline, "XeMfgLoader::GameFacingMax(") == 6); // 5 reports + the request clamp
    assert(streamline.find("? XeMfgLoader::GameFacingMax(1)") != std::string::npos);
    assert(streamline.find("state.numFramesToGenerateMax = XeMfgLoader::GameFacingMax(1);") != std::string::npos);
    assert(
        streamline.find("static_cast<int>(XeMfgLoader::GameFacingMax(std::max(0, state.dlssgMfgMax.value_or(0))));") !=
        std::string::npos);
    assert(streamline.find("optiState.dlssgMfgMax = static_cast<int>(XeMfgLoader::GameFacingMax(optiState.dlssgMfgMax."
                           "value_or(0)));") != std::string::npos);
    // RTX 40 unlocker reporting stays on its own ceiling (rule 1).
    assert(Count(streamline, "MfgUnlock::EffectiveMax(") >= 3);

    const std::string ngx = ReadFile("OptiScaler/NVNGX_Parameter.cpp");
    assert(ngx.find("XeMfgLoader::EffectiveMax") == std::string::npos);
    assert(ngx.find("countMax = static_cast<int>(XeMfgLoader::GameFacingMax(1));") != std::string::npos);
    std::printf("Test 8 PASS: every game-facing maximum goes through GameFacingMax\n");
}

static std::string Between(const std::string& text, const std::string& from, const std::string& to)
{
    const size_t start = text.find(from);
    assert(start != std::string::npos);
    const size_t end = text.find(to, start);
    assert(end != std::string::npos);
    return text.substr(start, end - start);
}

static void Test9RequestClampWiring()
{
    const std::string streamline = ReadFile("OptiScaler/hooks/Streamline_Hooks.cpp");
    const std::string branch =
        Between(streamline, "uint32_t reflexFrameCount = ", "state.dlssgLastSetMode = newOptions.mode;");

    assert(branch.find("newOptions.mode == sl::DLSSGMode::eOff ? 0 : newOptions.numFramesToGenerate") !=
           std::string::npos);
    const size_t gate = branch.find("if (XeMfgLoader::EnabledForSession())");
    const size_t clamp = branch.find("targetCount = XeMfgGameCeiling::ClampRequest(requestedCount, gameMax);");
    const size_t set = branch.find("state.currentFG->SetInterpolatedFrameCount(targetCount)");
    assert(gate != std::string::npos && clamp != std::string::npos && set != std::string::npos);
    assert(gate < clamp && clamp < set);
    assert(branch.find("const unsigned int gameMax = XeMfgLoader::GameFacingMax(1);") != std::string::npos);
    assert(branch.find("reflexFrameCount = targetCount;") != std::string::npos);
    assert(branch.find("state.dlssgDetectedInterpolationCount = static_cast<int>(targetCount);") != std::string::npos);
    assert(branch.find("Deactivate(") == std::string::npos);
    assert(branch.find("Mutex") == std::string::npos);

    assert(streamline.find("ReflexHooks::setDlssgFrameCount(reflexFrameCount);") != std::string::npos);
    assert(streamline.find("ReflexHooks::setDlssgFrameCount(newOptions.mode == sl::DLSSGMode::eOff ? 0") ==
           std::string::npos);
    std::printf("Test 9 PASS: the game's request is capped before XeFG and Reflex\n");
}

static void Test10MenuLowerCount()
{
    static_assert(CountToQueueOnNewMax(5, 3) == 3); // running 6X, maximum 4X: bring it down
    static_assert(CountToQueueOnNewMax(3, 3) == 0); // already at the maximum
    static_assert(CountToQueueOnNewMax(2, 4) == 0); // raising the maximum never raises the count
    static_assert(CountToQueueOnNewMax(0, 2) == 0); // FG off in the game stays off
    static_assert(CountToQueueOnNewMax(-1, 2) == 0);
    static_assert(CountToQueueOnNewMax(4, 0) == 0); // unknown maximum: nothing to queue
    std::printf("Test 10 PASS: the slider only brings a running count down\n");
}

static void Test11MenuWiring()
{
    const std::string menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    const std::string slider =
        Between(menu, "if (ImGui::SliderInt(\"Max Interpolated Frames##xemfg\"", "ShowHelpMarker(\"Most interpolated");

    const size_t save = slider.find("config->XeMfgMaxFrames = change.savedFrames;");
    const size_t game = slider.find("if (gameOwnsCount)");
    const size_t other = slider.find("else", game);
    assert(save != std::string::npos && game != std::string::npos && other != std::string::npos);
    assert(save < game && game < other);

    const std::string gameBranch = slider.substr(game, other - game);
    assert(gameBranch.find("XeMfgGameCeiling::CountToQueueOnNewMax(") != std::string::npos);
    assert(gameBranch.find("state.currentFG->RequestInterpolatedFrameCount(lowerCount);") != std::string::npos);
    assert(gameBranch.find("SetMaxGeneratedFrames") == std::string::npos);
    assert(gameBranch.find("FGXeFGInterpolationCount") == std::string::npos);
    assert(gameBranch.find("SetInterpolatedFrameCount") == std::string::npos);

    const std::string optiBranch = slider.substr(other);
    assert(optiBranch.find("XeMfgLoader::SetMaxGeneratedFrames(static_cast<uint32_t>(change.savedFrames));") !=
           std::string::npos);
    assert(optiBranch.find("if (!dynamicOn)") != std::string::npos);

    assert(menu.find("const bool gameOwnsCount = !XeMfgLoader::IsSourceOptiScaler();") != std::string::npos);
    assert(menu.find("\"Offered to the game: up to %uX\", XeMfgLoader::GameFacingMax(1) + 1") != std::string::npos);
    std::printf("Test 11 PASS: the Source=Game slider only sets the maximum\n");
}

int main()
{
    Test1ConfiguredUnderProvider();
    Test2FailedPatch();
    Test3NativeNotRaised();
    Test4OptiScalerPassthrough();
    Test5OutOfRange();
    Test6RequestClamp();
    Test7OneDefault();
    Test8ReportingWiring();
    Test9RequestClampWiring();
    Test10MenuLowerCount();
    Test11MenuWiring();
    std::printf("All 11 tests PASS\n");
    return 0;
}
