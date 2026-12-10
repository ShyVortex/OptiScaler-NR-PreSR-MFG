#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/xefg/XeMfgOffPolicy.h"

// XeMFG "Off" position of the multiplier slider (Source=OptiScaler).
//
// 1. The slider starts at Off only when XeMFG owns FG on/off this session (Source=OptiScaler).
// 2. The slider shows Off while FGEnabled is false, the saved count otherwise (out-of-range counts show 3).
// 3. Off only turns FG off: the saved count, the ceiling patch and the frame count are left alone.
// 4. Leaving Off turns FG on and queues the chosen count; counts are clamped to 1..5.
// 5. Source=Game never reaches Off: 0 is clamped to 1 and FG stays on.
// 6. menu_common.cpp wires the policy: FGEnabled is set volatile (never saved), and the passthrough count 0 is never
//    requested from the slider.
//
// g++ -std=c++20 -Wall -Wextra tests/xemfg_off_switch_unit.cpp -o /tmp/xemfg_off_switch_unit

using namespace XeMfgOffPolicy;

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

static void Test1SliderMin()
{
    static_assert(SliderMin(true) == Off);
    static_assert(SliderMin(false) == MinFrames);
    std::printf("Test 1 PASS: slider starts at Off only with Source=OptiScaler\n");
}

static void Test2SliderValue()
{
    static_assert(SliderValue(true, false, 4) == Off);
    static_assert(SliderValue(true, true, 4) == 4);
    static_assert(SliderValue(false, false, 4) == 4); // Source=Game: FGEnabled is not XeMFG's switch
    static_assert(SliderValue(true, true, 0) == DefaultFrames);
    static_assert(SliderValue(true, true, 9) == DefaultFrames);
    std::printf("Test 2 PASS: slider value follows FGEnabled and the saved count\n");
}

static void Test3OffLeavesCountAlone()
{
    constexpr auto change = OnSliderChange(true, Off, 4);
    static_assert(!change.fgEnabled);
    static_assert(change.savedFrames == 4);
    static_assert(!change.requestCount);
    static_assert(!change.setCeiling);
    std::printf("Test 3 PASS: Off only turns FG off\n");
}

static void Test4LeavingOff()
{
    constexpr auto change = OnSliderChange(true, 2, 4);
    static_assert(change.fgEnabled);
    static_assert(change.savedFrames == 2);
    static_assert(change.requestCount);
    static_assert(change.setCeiling);
    static_assert(OnSliderChange(true, 7, 4).savedFrames == MaxFrames);
    std::printf("Test 4 PASS: leaving Off turns FG on and queues the count\n");
}

static void Test5SourceGame()
{
    constexpr auto change = OnSliderChange(false, Off, 4);
    static_assert(change.fgEnabled);
    static_assert(change.savedFrames == MinFrames);
    static_assert(change.requestCount);
    std::printf("Test 5 PASS: Source=Game never reaches Off\n");
}

static void Test6MenuWiring()
{
    const std::string menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    assert(menu.find("#include <framegen/xefg/XeMfgOffPolicy.h>") != std::string::npos);
    assert(menu.find("XeMfgOffPolicy::OnSliderChange(ownsOnOff") != std::string::npos);
    assert(menu.find("config->FGEnabled.set_volatile_value(change.fgEnabled)") != std::string::npos);
    assert(menu.find("config->FGEnabled = change.fgEnabled") == std::string::npos);
    assert(menu.find("if (change.requestCount && !dynamicOn && state.currentFG") != std::string::npos);
    assert(menu.find("const bool ownsOnOff = xeActive && XeMfgLoader::IsSourceOptiScaler();") != std::string::npos);
    std::printf("Test 6 PASS: menu wires the policy with a volatile FGEnabled\n");
}

int main()
{
    Test1SliderMin();
    Test2SliderValue();
    Test3OffLeavesCountAlone();
    Test4LeavingOff();
    Test5SourceGame();
    Test6MenuWiring();
    std::printf("All 6 tests PASS\n");
    return 0;
}
