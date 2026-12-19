#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/xefg/XeMfgSessionPolicy.h"

// Why XeMFG is off this session (log line and menu line).
//
// 1. OffReasonFor is None exactly when the XeMfgLoader::EnabledForSession() expression is true (all 16 inputs).
// 2. Precedence: NotEnabled, then External FG, then RTX 40, then RTX 20/30 (matches the menu help markers).
// 3. IsBlocked is true only for the three reasons that keep a switched-on XeMFG off.
// 4. Every reason has a log text; blocked reasons have a non-empty menu text that names the setting to change, the
//    others have none. "disabled in configuration" is kept only for NotEnabled.
// 5. Source wiring (XeMfgLoader.cpp, menu_common.cpp) is asserted once Task 2 is in.
//
// g++ -std=c++20 -Wall -Wextra tests/xemfg_session_off_reason_unit.cpp -o /tmp/xemfg_session_off_reason_unit

using namespace XeMfgSessionPolicy;

static int g_checks = 0;
static int g_failed = 0;

static void Check(bool condition, const char* what)
{
    ++g_checks;
    if (!condition)
    {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

static bool Contains(const char* text, const char* needle) { return std::strstr(text, needle) != nullptr; }

// Copy of XeMfgLoader::EnabledForSession()'s expression.
static bool EnabledForSessionExpr(bool xe, bool ext, bool ada, bool amp) { return xe && !ext && !ada && !amp; }

static void TestMatchesSessionGate()
{
    for (int bits = 0; bits < 16; ++bits)
    {
        const bool xe = bits & 1, ext = bits & 2, ada = bits & 4, amp = bits & 8;
        Check((OffReasonFor(xe, ext, ada, amp) == OffReason::None) == EnabledForSessionExpr(xe, ext, ada, amp),
              "OffReasonFor is None exactly when EnabledForSession is true");
    }
}

static void TestPrecedence()
{
    Check(OffReasonFor(false, true, true, true) == OffReason::NotEnabled, "UnlockMFG off wins");
    Check(OffReasonFor(true, true, true, true) == OffReason::ExternalFg, "External FG before the unlockers");
    Check(OffReasonFor(true, false, true, true) == OffReason::Rtx40Unlocker, "RTX 40 before RTX 20/30");
    Check(OffReasonFor(true, false, false, true) == OffReason::Rtx2030Unlocker, "RTX 20/30 unlocker");
    Check(OffReasonFor(true, false, false, false) == OffReason::None, "XeMFG runs");
}

static void TestBlocked()
{
    Check(!IsBlocked(OffReason::None), "None is not blocked");
    Check(!IsBlocked(OffReason::NotEnabled), "NotEnabled is not blocked");
    Check(IsBlocked(OffReason::ExternalFg), "External FG blocks");
    Check(IsBlocked(OffReason::Rtx40Unlocker), "RTX 40 blocks");
    Check(IsBlocked(OffReason::Rtx2030Unlocker), "RTX 20/30 blocks");
}

static void TestTexts()
{
    const OffReason all[] = { OffReason::None, OffReason::NotEnabled, OffReason::ExternalFg, OffReason::Rtx40Unlocker,
                              OffReason::Rtx2030Unlocker };
    for (OffReason reason : all)
    {
        Check(LogText(reason) != nullptr && LogText(reason)[0] != '\0', "every reason has a log text");
        Check(IsBlocked(reason) == (MenuText(reason)[0] != '\0'), "menu text exactly for blocked reasons");
        Check(Contains(LogText(reason), "disabled in configuration") == (reason == OffReason::NotEnabled),
              "\"disabled in configuration\" only when UnlockMFG is off");
    }

    Check(Contains(LogText(OffReason::ExternalFg), "[FrameGen] External"), "External log names the key");
    Check(Contains(LogText(OffReason::Rtx40Unlocker), "[DLSSG] MfgUnlock"), "RTX 40 log names the key");
    Check(Contains(LogText(OffReason::Rtx2030Unlocker), "[DLSSG] MfgUnlock"), "RTX 20/30 log names the key");
    Check(Contains(MenuText(OffReason::Rtx2030Unlocker), "RTX 20/30"), "RTX 20/30 menu text names the unlocker");
    Check(Contains(MenuText(OffReason::Rtx40Unlocker), "RTX 40"), "RTX 40 menu text names the unlocker");
    Check(Contains(MenuText(OffReason::Rtx2030Unlocker), "restart"), "menu text says a restart is needed");
}

int main()
{
    TestMatchesSessionGate();
    TestPrecedence();
    TestBlocked();
    TestTexts();

    if (g_failed != 0)
    {
        std::printf("xemfg_session_off_reason_unit: %d/%d checks failed\n", g_failed, g_checks);
        return EXIT_FAILURE;
    }

    std::printf("xemfg_session_off_reason_unit: %d/%d checks passed\n", g_checks, g_checks);
    return EXIT_SUCCESS;
}
