#include "../OptiScaler/hooks/FgForeignPresentPolicy.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// FGHooks hooks the FG swapchain class's present through its vtable, so an old XeFG swapchain the game did not
// release reaches FGHooks::FGPresent too. Its presents must pass through untouched (upstream wilsjo2 f590c707,
// FG-XEFG-FOREIGN-SWAPCHAIN-PRESENT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/xefg_foreign_present_unit tests/xefg_foreign_present_unit.cpp
//   /tmp/xefg_foreign_present_unit
//
// Validates:
// 1. PassThrough: shutdown always; with XeFG output any swapchain other than the registered one (also when none is
//    registered); never the registered swapchain; never for other FG outputs.
// 2. FGPresent decides through the policy before any FG work: before fgLastFrame++, the FG mutex, fg->Present(),
//    the V-Sync override and the FPS limiter sleep; the pass-through presents with the caller's interval and flags.
// 3. _lastPresentFlags is only recorded for presents that reach the FG path.
// 4. XeFG's internal presents are still skipped earlier, in hkFGPresent / hkFGPresent1 (_skipPresent flags).

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string Slice(const std::string& text, size_t from, size_t to)
{
    if (from == std::string::npos || from >= text.size())
        return {};
    return text.substr(from, to == std::string::npos || to < from ? std::string::npos : to - from);
}

static void Test1_Policy()
{
    using FgForeignPresentPolicy::PassThrough;
    int registered = 0;
    int old = 0;

    CHECK(!PassThrough(false, true, &registered, &registered));
    CHECK(PassThrough(false, true, &old, &registered));
    CHECK(PassThrough(false, true, &old, nullptr));
    CHECK(!PassThrough(false, false, &old, &registered));
    CHECK(!PassThrough(false, false, &old, nullptr));
    CHECK(PassThrough(true, false, &registered, &registered));
    CHECK(PassThrough(true, true, &registered, &registered));
    static_assert(!PassThrough(false, true, nullptr, nullptr));
    std::printf("Test 1 done\n");
}

static void Test2to4_Wiring()
{
    const std::string source = ReadSource("OptiScaler/hooks/FG_Hooks.cpp");
    CHECK(!source.empty());
    CHECK(source.find("#include <hooks/FgForeignPresentPolicy.h>") != std::string::npos);

    const size_t start = source.find("HRESULT FGHooks::FGPresent(IDXGISwapChain* This");
    const size_t end = source.find("ULONG FGHooks::hkFGRelease(", start);
    const std::string body = Slice(source, start, end);
    CHECK(!body.empty());

    // 2
    const size_t check = body.find("FgForeignPresentPolicy::PassThrough(state.isShuttingDown, state.activeFgOutput == "
                                   "FGOutput::XeFG, This,");
    CHECK(check != std::string::npos);
    CHECK(body.find("state.currentFGSwapchain))", check) != std::string::npos);
    CHECK(body.find("return o_FGSCPresent(This, SyncInterval, Flags);", check) != std::string::npos);
    CHECK(body.find("return o_FGSCPresent1((IDXGISwapChain1*) This, SyncInterval, Flags, pPresentParameters);",
                    check) != std::string::npos);
    for (const char* later : { "state.fgLastFrame++;", "fg->Mutex.lock(2);", "fgDispatched = fg->Present();",
                               "config->ForceVsync.has_value()", "FrameLimit::sleep(" })
    {
        const size_t at = body.find(later);
        CHECK(at != std::string::npos);
        CHECK(check < at);
    }
    // The old shutdown-only test is gone (now part of the policy).
    CHECK(body.find("if (state.isShuttingDown)\n") == std::string::npos);
    std::printf("Test 2 done\n");

    // 3
    const size_t flags = body.find("_lastPresentFlags = Flags;");
    CHECK(flags != std::string::npos && check < flags);
    std::printf("Test 3 done\n");

    // 4
    const size_t hk = source.find("HRESULT FGHooks::hkFGPresent(IDXGISwapChain* This");
    const size_t hk1 = source.find("HRESULT FGHooks::hkFGPresent1(IDXGISwapChain1* This");
    CHECK(hk != std::string::npos && hk1 != std::string::npos);
    CHECK(Slice(source, hk, hk1).find("if (_skipPresent)") != std::string::npos);
    CHECK(Slice(source, hk1, start).find("if (_skipPresent1)") != std::string::npos);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_Policy();
    Test2to4_Wiring();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
