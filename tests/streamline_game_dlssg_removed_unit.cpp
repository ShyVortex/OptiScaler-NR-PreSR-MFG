// The game's slDLSSGGetState / slDLSSGSetOptions must never reach a sl.dlss_g that Streamline dropped.
//
// hkslInit removes DLSS-G from the game's Streamline when DLSS-G is OptiScaler's FG input or output. Streamline still
// loads the plugin, queries it (which stores its functions in OptiScaler) and unloads it. With FGOutput=dlssg and
// another input the stored slDLSSGGetState was called: The Last of Us Part II crashed at every launch with the RTX
// 20/30 unlocker in Internal mode (docs/issues/FG/FG-AMPERE-INTERNAL-AUTO-CONFIG.md section 7).
//
// XeMFG with Source=OptiScaler left the game's DLSS-G in place: its "off" calls put XeFG into passthrough (-14), and
// DLSS FG switched on in the game crashed (section 8).
//
// Build and run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -IOptiScaler -o /tmp/streamline_game_dlssg_removed_unit \
//     tests/streamline_game_dlssg_removed_unit.cpp && /tmp/streamline_game_dlssg_removed_unit

#include <hooks/GameDlssgPluginPolicy.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

using namespace GameDlssgPluginPolicy;

static int g_failures = 0;

static void Check(bool condition, const char* name)
{
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", name);
    if (!condition)
        g_failures++;
}

static std::string Read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    std::string out;
    for (const char c : text.str()) // whitespace-free, so formatting cannot change the result
        if (c != ' ' && c != '\n' && c != '\r' && c != '\t')
            out += c;
    return out;
}

static std::string Between(const std::string& text, const std::string& from, const std::string& to)
{
    const auto start = text.find(from);
    if (start == std::string::npos)
        return {};
    const auto end = text.find(to, start + from.size());
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

static bool Has(const std::string& text, const char* part) { return text.find(part) != std::string::npos; }

static size_t Count(const std::string& text, const std::string& part)
{
    size_t count = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size()))
        count++;
    return count;
}

int main()
{
    // Internal mode: FGInput=upscaler, FGOutput=dlssg, stored function not null. This call crashed the game.
    Check(!MayCallPlugin(true, true, false, true), "Test 1: Internal mode never calls the dropped plugin");
    Check(!MayCallPlugin(true, false, false, true) && !MayCallPlugin(true, false, true, false) &&
              !MayCallPlugin(true, false, true, true),
          "Test 2: DLSS-G as input or output is enough, also without the latch");
    Check(!MayCallPlugin(true, true, false, false),
          "Test 3: a later menu change of input / output does not bring the plugin back");
    Check(MayCallPlugin(true, false, false, false) && !MayCallPlugin(false, false, false, false),
          "Test 4: a kept plugin is still called, a missing function never");
    Check(GameHasNoSay(false, true) && !GameHasNoSay(true, true) && !GameHasNoSay(true, false) &&
              !GameHasNoSay(false, false),
          "Test 5: the game's options are ignored only for OptiScaler's own output without DLSS-G input");

    const auto sl = Read("OptiScaler/hooks/Streamline_Hooks.cpp");
    const auto init = Between(sl, "sl::ResultStreamlineHooks::hkslInit(", "sl::ResultStreamlineHooks::");
    const auto erase = init.find("std::erase(localFeaturesToLoad,sl::kFeatureDLSS_G)");
    const auto latch = init.find("g_gameDlssgRemoved.store(true");
    const auto call = init.find("returno_slInit(");
    Check(Has(init, "if(GameDlssgPluginPolicy::RemovedFromGame(") && erase != std::string::npos && erase < latch &&
              latch < call,
          "Test 6: hkslInit removes the feature through the rule and latches it before slInit");

    const auto options = Between(sl, "sl::ResultStreamlineHooks::hkslDLSSGSetOptions(", "sl::ResultStreamlineHooks::");
    const auto noSay = options.find("if(GameDlssgHasNoSay())");
    Check(noSay != std::string::npos && noSay < options.find("o_slDLSSGSetOptions") &&
              noSay < options.find("setDlssgFrameCount"),
          "Test 7: ignored options return before any plugin call or Reflex frame count change");
    Check(Count(options, "o_slDLSSGSetOptions(viewport") == 2 &&
              Count(options, "!MayCallGameDlssg(o_slDLSSGSetOptions!=nullptr)") == 2,
          "Test 8: both plugin calls in SetOptions are guarded");

    const auto getState = Between(sl, "sl::ResultStreamlineHooks::hkslDLSSGGetState(", "boolStreamlineHooks::");
    const auto guard = getState.find("if(!MayCallGameDlssg(o_slDLSSGGetState!=nullptr))");
    Check(guard != std::string::npos && guard < getState.find("o_slDLSSGGetState(viewport") &&
              Has(getState, "if(!gameHasNoSay){State::Instance().dlssgGameDMFGSupported"),
          "Test 9: GetState answers itself first, and keeps its answer out of the menu's limits");

    // XeMFG Source=OptiScaler: FGInput=upscaler, FGOutput=xefg.
    const bool xeOwns = OwnsOutput(false, true, true, true);
    Check(xeOwns && RemovedFromGame(false, xeOwns) && GameHasNoSay(false, xeOwns) &&
              !MayCallPlugin(true, true, false, xeOwns),
          "Test 10: XeMFG Source=OptiScaler removes the game's DLSS-G and ignores its options");
    Check(RemovedFromGame(true, xeOwns) && !GameHasNoSay(true, xeOwns),
          "Test 11: XeMFG Source=Game still follows the game's options");
    Check(!OwnsOutput(false, true, false, true) && !OwnsOutput(false, false, true, true),
          "Test 12: plain XeFG output and an idle XeMFG switch change nothing");

    // Not latched: Vulkan at slInit, or XeMFG switched on in the menu while the game's plugin runs.
    const bool xeLate = OwnsOutput(false, true, true, false);
    Check(!xeLate && !RemovedFromGame(false, xeLate) && !GameHasNoSay(false, xeLate) &&
              MayCallPlugin(true, false, false, xeLate) && OwnsOutput(true, false, false, false),
          "Test 13: XeMFG never cuts off a plugin that was kept; DLSS-G output does not need the latch");
    Check(Has(init, "OwnsFgOutput(renderApi!=sl::RenderAPI::eVulkan)") &&
              init.find("renderApi=localPref.renderAPI") < init.find("OwnsFgOutput("),
          "Test 14: hkslInit reads the render API first and leaves Vulkan games alone");

    const auto supported =
        Between(sl, "sl::ResultStreamlineHooks::hkslIsFeatureSupported(", "sl::ResultStreamlineHooks::");
    const auto loaded = Between(sl, "sl::ResultStreamlineHooks::hkslIsFeatureLoaded(", "sl::ResultStreamlineHooks::");
    const auto refuse = supported.find("returnsl::Result::eErrorFeatureNotSupported;");
    Check(refuse != std::string::npos && supported.find("if(GameDlssgHasNoSay())") < refuse &&
              refuse < supported.find("returnsl::Result::eOk;") && Has(loaded, "loaded=!GameDlssgHasNoSay();"),
          "Test 15: the game is told DLSS-G is not supported only when it has no say");
    Check(Has(getState, "maximum=!gameHasNoSay&&") && Has(getState, "dynamicSupported=!gameHasNoSay&&"),
          "Test 16: without a say the game is offered neither MFG nor dynamic MFG");

    std::printf("%s\n", g_failures == 0 ? "All tests passed" : "FAILED");
    return g_failures == 0 ? 0 : 1;
}
