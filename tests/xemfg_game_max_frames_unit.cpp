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
    assert(Count(streamline, "XeMfgLoader::GameFacingMax(") == 5);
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
    std::printf("All 8 tests PASS\n");
    return 0;
}
