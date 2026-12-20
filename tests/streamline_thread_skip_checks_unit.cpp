#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// OptiScaler's own Streamline skips load checks only on its own thread
// (docs/issues/FG/FG-OWN-STREAMLINE-NVAPI-NOT-HOOKED.md section 8).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/thread_skip tests/streamline_thread_skip_checks_unit.cpp
//   /tmp/thread_skip
//
// Validates:
// 1. State.h has a thread_local skip depth, DisableChecksOnThisThread / EnableChecksOnThisThread (no underflow),
//    SkipDllChecks() honours it and SkipDllName() is empty while it is active.
// 2. LoadStreamline and InitWithD3D12 use the thread-scoped skip for skip-all and keep the named "sl." skip global,
//    each with its matching Enable; no process-wide skip-all is left in Streamline_Proxy.h.
// 3. The thread-scoped skip is used only by Streamline_Proxy.h.

static int g_failures = 0;

static void Check(bool condition, const std::string& label)
{
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", label.c_str());
    if (!condition)
        ++g_failures;
}

static std::string ReadSource(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static std::string FunctionBody(const std::string& source, const std::string& signature)
{
    const auto start = source.find(signature);
    if (start == std::string::npos)
        return {};
    const auto open = source.find('{', start);
    if (open == std::string::npos)
        return {};
    int depth = 0;
    for (size_t i = open; i < source.size(); ++i)
    {
        if (source[i] == '{')
            ++depth;
        else if (source[i] == '}' && --depth == 0)
            return source.substr(open, i - open + 1);
    }
    return {};
}

static size_t Count(const std::string& text, const std::string& needle)
{
    size_t n = 0;
    for (auto pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + needle.size()))
        ++n;
    return n;
}

static void CheckSkipSite(const std::string& proxy, const char* name)
{
    const std::string body = FunctionBody(proxy, std::string("static bool ") + name + "(");
    const std::string label = name;
    Check(!body.empty(), label + " found");

    const auto named = body.find("State::DisableChecks(owner, \"sl.\");");
    const auto threadOn = body.find("State::DisableChecksOnThisThread();");
    const auto threadOff = body.find("State::EnableChecksOnThisThread();");
    const auto namedOff = body.find("State::EnableChecks(owner);");

    Check(body.find("const bool namedSkip =") != std::string::npos, label + " decides the skip kind once");
    Check(named != std::string::npos, label + " keeps the named \"sl.\" skip");
    Check(threadOn != std::string::npos, label + " uses the thread-scoped skip-all");
    Check(body.find("State::DisableChecks(owner);") == std::string::npos, label + " has no process-wide skip-all");
    Check(threadOff != std::string::npos && threadOn < threadOff, label + " re-enables the thread skip after it");
    Check(namedOff != std::string::npos && named < namedOff, label + " re-enables the named skip after it");
    Check(Count(body, "if (namedSkip)") == 2, label + " pairs Disable and Enable through namedSkip");
}

int main()
{
    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    const std::string state = ReadSource(root / "OptiScaler" / "State.h");
    const std::string proxy = ReadSource(root / "OptiScaler" / "proxies" / "Streamline_Proxy.h");
    Check(!state.empty() && !proxy.empty(), "sources read");

    // 1. State.h
    Check(state.find("static inline thread_local int _threadSkipDepth = 0;") != std::string::npos,
          "thread_local skip depth");
    Check(state.find("static void DisableChecksOnThisThread() { ++_threadSkipDepth; }") != std::string::npos,
          "DisableChecksOnThisThread increments the depth");
    const std::string enable = FunctionBody(state, "static void EnableChecksOnThisThread()");
    Check(enable.find("if (_threadSkipDepth > 0)") != std::string::npos &&
              enable.find("--_threadSkipDepth;") != std::string::npos,
          "EnableChecksOnThisThread never underflows");
    Check(state.find("static bool SkipDllChecks() { return _skipChecks || _threadSkipDepth > 0; }") !=
              std::string::npos,
          "SkipDllChecks honours the thread skip");
    const std::string name = FunctionBody(state, "static std::string SkipDllName()");
    const auto threadCheck = name.find("if (_threadSkipDepth > 0)");
    const auto ownerCheck = name.find("_skipOwner == 0");
    Check(threadCheck != std::string::npos && ownerCheck != std::string::npos && threadCheck < ownerCheck,
          "SkipDllName is empty (skip all) on a skipping thread, before the owner lookup");
    Check(state.find("static void DisableChecks(UINT owner, std::string dllName = \"\")") != std::string::npos,
          "process-wide DisableChecks kept for the other callers");

    // 2. Streamline_Proxy.h
    CheckSkipSite(proxy, "LoadStreamline");
    CheckSkipSite(proxy, "InitWithD3D12");
    Check(Count(proxy, "State::DisableChecksOnThisThread();") == 2, "two thread-scoped skips in Streamline_Proxy.h");
    Check(Count(proxy, "State::EnableChecksOnThisThread();") == 2, "two matching thread-scoped enables");

    // 3. Only Streamline_Proxy.h uses it
    int users = 0;
    bool foreign = false;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "OptiScaler"))
    {
        if (!entry.is_regular_file())
            continue;
        const auto ext = entry.path().extension().string();
        if (ext != ".h" && ext != ".cpp")
            continue;
        if (entry.path().filename() == "State.h")
            continue;
        if (ReadSource(entry.path()).find("ChecksOnThisThread") != std::string::npos)
        {
            ++users;
            if (entry.path().filename() != "Streamline_Proxy.h")
                foreign = true;
        }
    }
    Check(users == 1 && !foreign, "the thread-scoped skip is used only by Streamline_Proxy.h");

    if (g_failures == 0)
        std::puts("All Streamline thread-scoped skip tests passed.");
    else
        std::printf("%d check(s) failed.\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
