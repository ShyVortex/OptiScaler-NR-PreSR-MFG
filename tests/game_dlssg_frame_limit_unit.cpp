#include "../OptiScaler/hooks/GameDlssgFrameLimit.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// External mode: the menu names the game's own DLSS-G frame limit when it is below the unlocker's
// (docs/issues/FG/FG-AMPERE-INTERNAL-AUTO-CONFIG.md, section 10).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/game_dlssg_frame_limit_unit tests/game_dlssg_frame_limit_unit.cpp
//   /tmp/game_dlssg_frame_limit_unit
//
// Validates:
// 1. The Last of Us Part II's line gives plugin 3 and runtime 5.
// 2. Other messages, missing numbers and zeros are not taken and leave the stored limit alone.
// 3. The note shows only in External mode, with the unlocker, and when the plugin is the lower one.
// 4. The note names multipliers, not frame counts.
// 5. The game's log callback only reads the message; OptiScaler's own Streamline does not feed the limit.
// 6. The menu draws the note through StatusTextWrapped, before the External FG early return.

static int g_failures = 0;

static void Check(bool ok, const char* name)
{
    std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
    if (!ok)
        ++g_failures;
}

static std::string Read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

int main()
{
    using namespace GameDlssgFrameLimit;

    const char* line =
        "[10-23-04][streamline][info][tid:14944][29s:248ms:071us]dlss_gEntry.cpp:2328[slOnPluginStartup] "
        "Multi-frame supported, max generated frames 3 (SL Plugin supports 3, NGX feature supports 5)\n";
    NoteMessage(line);
    Check(Current().plugin == 3 && Current().ngx == 5, "1. the game's line is read");

    Limit untouched { 7, 7 };
    const bool refused = !Parse(nullptr, untouched) && !Parse("Multi-frame supported", untouched) &&
                         !Parse("(SL Plugin supports x, NGX feature supports 5)", untouched) &&
                         !Parse("(SL Plugin supports 0, NGX feature supports 5)", untouched);
    NoteMessage("RSYNC: something else");
    Check(refused && untouched.plugin == 7 && Current().plugin == 3, "2. other messages change nothing");

    Check(GameHoldsBack(true, true, { 3, 5 }) && !GameHoldsBack(false, true, { 3, 5 }) &&
              !GameHoldsBack(true, false, { 3, 5 }) && !GameHoldsBack(true, true, { 5, 5 }) &&
              !GameHoldsBack(true, true, { 5, 3 }) && !GameHoldsBack(true, true, {}),
          "3. only when the game's plugin holds the unlocker back");

    const auto note = NoteText({ 3, 5 });
    Check(note.find("stops at 4X") != std::string::npos && note.find("allows 6X") != std::string::npos,
          "4. the note names multipliers");

    const auto hooks = Read("OptiScaler/hooks/Streamline_Hooks.cpp");
    const auto callback = hooks.find("void StreamlineHooks::streamlineLogCallback(sl::LogType type");
    const auto noted = hooks.find("GameDlssgFrameLimit::NoteMessage(msg)");
    Check(callback != std::string::npos && noted != std::string::npos && noted > callback &&
              hooks.find("GameDlssgFrameLimit::NoteMessage(", noted + 1) == std::string::npos &&
              Read("OptiScaler/proxies/Streamline_Proxy.h").find("GameDlssgFrameLimit") == std::string::npos,
          "5. only the game's Streamline feeds the limit");

    const auto menu = Read("OptiScaler/menu/menu_common.cpp");
    const auto drawn = menu.find("GameDlssgFrameLimit::NoteText(");
    Check(drawn != std::string::npos && menu.rfind("StatusTextWrapped(", drawn) > drawn - 60 &&
              menu.find("Max Multiplier Ceiling##sm86") < drawn &&
              menu.find("if (state.externalFrameGeneration || ampereFallbackToFsrFg", drawn) != std::string::npos,
          "6. the menu draws the note, wrapped");

    if (g_failures == 0)
        std::printf("ALL PASS (6 tests)\n");
    return g_failures == 0 ? 0 : 1;
}
