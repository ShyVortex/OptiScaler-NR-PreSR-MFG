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
// 1. PassThrough: shutdown always; with XeFG output any swapchain other than the registered one; never the registered
//    swapchain; never for other FG outputs.
// 2. FGPresent decides through the policy before any FG work: before fgLastFrame++, the FG mutex, fg->Present(),
//    the V-Sync override and the FPS limiter sleep; the pass-through presents with the caller's interval and flags.
// 3. _lastPresentFlags is only recorded for presents that reach the FG path.
// 4. XeFG's internal presents are still skipped earlier, in hkFGPresent / hkFGPresent1 (_skipPresent flags).
// 5. SameObject compares COM identity: another interface pointer of the registered swapchain is the registered
//    swapchain (Lost Soul Aside, where a pointer comparison passed every present through); another object is not;
//    a failed identity query never matches; no swapchain registered never matches; a found alias is cached.
// 6. FGPresent resolves the identity only with XeFG output and outside shutdown, through IUnknown, and logs a new
//    alias once with both pointers.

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

    CHECK(!PassThrough(false, true, true));
    CHECK(PassThrough(false, true, false));
    CHECK(!PassThrough(false, false, false));
    CHECK(!PassThrough(false, false, true));
    CHECK(PassThrough(true, false, true));
    CHECK(PassThrough(true, true, true));
    static_assert(PassThrough(false, true, false));
    std::printf("Test 1 done\n");
}

// Fake COM objects: an object with two interface pointers sharing one identity, and another object.
struct FakeObject
{
    int identity = 0;
    int secondInterface = 0;
};

static void Test5_Identity()
{
    using FgForeignPresentPolicy::AliasCache;
    using FgForeignPresentPolicy::SameObject;

    FakeObject registered;
    FakeObject old;
    int queries = 0;
    bool failQueries = false;
    auto query = [&](const void* p) -> const void*
    {
        ++queries;
        if (failQueries)
            return nullptr;
        if (p == &registered.identity || p == &registered.secondInterface)
            return &registered.identity;
        if (p == &old.identity || p == &old.secondInterface)
            return &old.identity;
        return nullptr;
    };

    AliasCache cache;
    bool newAlias = true;

    // Same pointer: no query.
    CHECK(SameObject(&registered.identity, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias && queries == 0);

    // The registered swapchain through another interface pointer (the Lost Soul Aside case).
    CHECK(SameObject(&registered.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(newAlias && queries == 2);

    // Cached: no further queries, not reported again.
    CHECK(SameObject(&registered.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias && queries == 2);

    // Another object, through either of its pointers.
    CHECK(!SameObject(&old.identity, &registered.identity, cache, query, &newAlias));
    CHECK(!SameObject(&old.secondInterface, &registered.identity, cache, query, &newAlias));
    CHECK(!newAlias);

    // A newly registered swapchain does not inherit the old alias.
    FakeObject next;
    queries = 0;
    CHECK(!SameObject(&registered.secondInterface, &next.identity, cache, query));
    CHECK(queries == 2);

    // Nothing registered, or a failed query: never the registered swapchain.
    CHECK(!SameObject(&old.identity, nullptr, cache, query));
    AliasCache fresh;
    failQueries = true;
    CHECK(!SameObject(&registered.secondInterface, &registered.identity, fresh, query));
    std::printf("Test 5 done\n");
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
    const size_t check =
        body.find("FgForeignPresentPolicy::PassThrough(state.isShuttingDown, xefgOutput, registeredSwapchain))");
    CHECK(check != std::string::npos);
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

    // 6
    const size_t xefg = body.find("const bool xefgOutput = state.activeFgOutput == FGOutput::XeFG;");
    const size_t gate = body.find("if (xefgOutput && !state.isShuttingDown)");
    const size_t same =
        body.find("FgForeignPresentPolicy::SameObject(\n            This, state.currentFGSwapchain, aliasCache,");
    const size_t qi = body.find("QueryInterface(IID_PPV_ARGS(&identity))");
    const size_t release = body.find("identity->Release();");
    const size_t log = body.find("if (newAlias)\n            LOG_INFO(");
    CHECK(xefg != std::string::npos && gate != std::string::npos && same != std::string::npos);
    CHECK(qi != std::string::npos && release != std::string::npos && log != std::string::npos);
    CHECK(xefg < gate && gate < same && same < qi && qi < release && release < log && log < check);
    CHECK(body.find("IUnknown* identity = nullptr;") != std::string::npos);
    std::printf("Test 6 done\n");
}

int main()
{
    Test1_Policy();
    Test2to4_Wiring();
    Test5_Identity();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 6 tests passed\n");
    return 0;
}
