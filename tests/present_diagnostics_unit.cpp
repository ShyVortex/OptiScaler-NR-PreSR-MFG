#include "../OptiScaler/misc/PresentDiagnostics.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// FPS limiter diagnostics (FG-FPS-LIMIT-METHOD-PER-CASE.md, Task 2): log only, off by default.
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/present_diagnostics_unit tests/present_diagnostics_unit.cpp
//   /tmp/present_diagnostics_unit
//
// Validates:
// 1. Per (level, thread) counts and gaps; two threads at one level stay apart.
// 2. A report resets the window, keeps the last call time for the next gap, and skips idle entries.
// 3. A report is due after 5 s, not before.
// 4. Sleep-mode description and change detection.
// 5. Config: [Framerate] LimiterDiagnostics defaults to false and is read, saved and documented in the INI.
// 6. Every present level and both Reflex calls record; the wrapper inspects the swapchain under it.
// 7. External FG mode: the Reflex wrap is log only, off unless enabled, and comes before the CuModule / NR wrap.
// 8. The native Present detour is installed only in External FG mode.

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

using namespace PresentDiagnostics;

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

static std::string Between(const std::string& text, const std::string& from, const std::string& to)
{
    auto a = text.find(from);
    if (a == std::string::npos)
        return {};
    auto b = text.find(to, a + from.size());
    return b == std::string::npos ? std::string {} : text.substr(a, b - a);
}

static bool Contains(const std::string& text, const std::string& what) { return text.find(what) != std::string::npos; }

constexpr int64_t Ms = 1'000'000;

int main()
{
    std::printf("Test 1: counts and gaps per level and thread\n");
    {
        Accumulator acc;
        // Thread 10 presents every 8 ms, thread 20 every 33 ms, both at the native level.
        for (int i = 0; i < 4; ++i)
            acc.Record(Site::NativePresent, 10, 1000 * Ms + i * 8 * Ms);
        acc.Record(Site::NativePresent, 20, 1000 * Ms);
        acc.Record(Site::NativePresent, 20, 1033 * Ms);

        auto lines = acc.TakeReport(1040 * Ms);
        CHECK(lines.size() == 2);
        if (lines.size() == 2)
        {
            CHECK(Contains(lines[0], "native Present tid 10: 4 calls"));
            CHECK(Contains(lines[0], "gap 8.00 avg / 8.00 min / 8.00 max ms"));
            CHECK(Contains(lines[1], "native Present tid 20: 2 calls"));
            CHECK(Contains(lines[1], "gap 33.00 avg / 33.00 min / 33.00 max ms"));
        }
    }

    std::printf("Test 2: report resets, keeps the last call, skips idle entries\n");
    {
        Accumulator acc;
        acc.Record(Site::WrapperPresent, 1, 100 * Ms);
        acc.Record(Site::ReflexSleep, 1, 100 * Ms);
        acc.TakeReport(200 * Ms);

        acc.Record(Site::WrapperPresent, 1, 210 * Ms); // gap 110 ms across the boundary
        auto lines = acc.TakeReport(300 * Ms);
        CHECK(lines.size() == 1);
        if (lines.size() == 1)
        {
            CHECK(Contains(lines[0], "wrapper Present tid 1: 1 calls"));
            CHECK(Contains(lines[0], "gap 110.00 avg"));
        }

        CHECK(acc.TakeReport(400 * Ms).empty());
    }

    std::printf("Test 3: due after 5 s\n");
    {
        Accumulator acc;
        CHECK(!acc.Due(0));
        acc.Record(Site::VkQueuePresent, 7, 1000 * Ms);
        CHECK(!acc.Due(1000 * Ms + Accumulator::WindowNs - 1));
        CHECK(acc.Due(1000 * Ms + Accumulator::WindowNs));
        acc.TakeReport(1000 * Ms + Accumulator::WindowNs);
        CHECK(!acc.Due(1000 * Ms + Accumulator::WindowNs + 1));

        // The rate uses the real window length.
        Accumulator rate;
        for (int i = 0; i < 120; ++i)
            rate.Record(Site::FgPresent, 3, 1 + i * (Accumulator::WindowNs / 120));
        auto lines = rate.TakeReport(1 + Accumulator::WindowNs);
        CHECK(lines.size() == 1 && Contains(lines[0], "(24.0/s)"));
    }

    std::printf("Test 4: sleep-mode description and change detection\n");
    {
        SleepModeFields a { true, false, 8333 };
        SleepModeFields b { true, false, 8333 };
        SleepModeFields c { true, true, 8333 };
        CHECK(a == b);
        CHECK(!(a == c));
        CHECK(DescribeSleepMode(a) ==
              "Present diag: game SetSleepMode lowLatency true, boost false, minimumIntervalUs 8333 (120.0 fps)");
        CHECK(Contains(DescribeSleepMode({ false, false, 0 }), "minimumIntervalUs 0 (0.0 fps)"));
    }

    const std::string configH = ReadFile("OptiScaler/Config.h");
    const std::string configCpp = ReadFile("OptiScaler/Config.cpp");
    const std::string ini = ReadFile("OptiScaler.ini");
    const std::string wrapper = ReadFile("OptiScaler/wrapped/wrapped_swapchain.cpp");
    const std::string fgHooks = ReadFile("OptiScaler/hooks/FG_Hooks.cpp");
    const std::string vkHooks = ReadFile("OptiScaler/hooks/Vulkan_Hooks.cpp");
    const std::string reflex = ReadFile("OptiScaler/hooks/Reflex_Hooks.cpp");
    const std::string nvapi = ReadFile("OptiScaler/nvapi/NvApiHooks.cpp");
    const std::string runtime = ReadFile("OptiScaler/misc/PresentDiagnostics.cpp");

    std::printf("Test 5: config key\n");
    {
        CHECK(Contains(configH, "CustomOptional<bool> FramerateLimiterDiagnostics { false };"));
        CHECK(Contains(configCpp, "FramerateLimiterDiagnostics.set_from_config(readBool(\"Framerate\", "
                                  "\"LimiterDiagnostics\"));"));
        CHECK(Contains(configCpp, "ini.SetValue(\"Framerate\", \"LimiterDiagnostics\","));
        CHECK(Contains(Between(ini, "[Framerate]", "[XeSS]"), "LimiterDiagnostics=auto"));
        CHECK(Contains(runtime, "FramerateLimiterDiagnostics.value_or_default()"));
    }

    std::printf("Test 6: every level records\n");
    {
        CHECK(Contains(wrapper, "PresentDiagnostics::Note(PresentDiagnostics::Site::WrapperPresent);\n"
                                "        PresentDiagnostics::InspectLowerSwapchain(_real);"));
        CHECK(Contains(wrapper, "PresentDiagnostics::Note(PresentDiagnostics::Site::WrapperPresent1);\n"
                                "        PresentDiagnostics::InspectLowerSwapchain(_real1);"));
        CHECK(Contains(fgHooks, "PresentDiagnostics::Note(PresentDiagnostics::Site::FgPresent);"));

        // The Vulkan present records before the original call.
        auto vkNote = vkHooks.find("PresentDiagnostics::Note(PresentDiagnostics::Site::VkQueuePresent);");
        auto vkCall = vkHooks.find("auto result = o_QueuePresentKHR(queue, &localPresentInfo);");
        CHECK(vkNote != std::string::npos && vkCall != std::string::npos && vkNote < vkCall);

        // Reflex: the game's own interval is recorded before OptiScaler's is injected.
        auto setSleep = Between(reflex, "NvAPI_Status ReflexHooks::hkNvAPI_D3D_SetSleepMode(",
                                "NvAPI_Status ReflexHooks::hkNvAPI_D3D_Sleep(");
        auto noteSleep = setSleep.find("PresentDiagnostics::NoteSleepMode(");
        auto inject = setSleep.find("pSetSleepModeParams->minimumIntervalUs = _minimumIntervalUs;");
        CHECK(noteSleep != std::string::npos && inject != std::string::npos && noteSleep < inject);
        CHECK(Contains(reflex, "PresentDiagnostics::Note(PresentDiagnostics::Site::ReflexSleep);"));
    }

    std::printf("Test 7: External-mode Reflex wrap is log only\n");
    {
        auto setMode = Between(nvapi, "static NvAPI_Status __cdecl hkDiagSetSleepMode(",
                               "static NvAPI_Status __cdecl hkDiagSleep(");
        CHECK(!setMode.empty());
        CHECK(Contains(setMode, "return o_DiagSetSleepMode(pDev, pSetSleepModeParams);"));
        CHECK(!Contains(setMode, "->minimumIntervalUs ="));
        CHECK(!Contains(setMode, "->bLowLatencyMode ="));

        auto wrap = Between(nvapi, "static void* ExternalReflexDiagnostics(",
                            "void* __stdcall NvApiHooks::hkNvAPI_QueryInterface(");
        CHECK(Contains(wrap, "if (!PresentDiagnostics::Enabled() || NvApiHooks::o_NvAPI_QueryInterface == nullptr)\n"
                             "        return nullptr;"));
        CHECK(Contains(wrap, "GET_ID(NvAPI_D3D_SetSleepMode)"));
        CHECK(Contains(wrap, "GET_ID(NvAPI_D3D_Sleep)"));

        auto external =
            Between(nvapi, "if (State::Instance().externalFrameGeneration)\n    {", "if (!o_NvAPI_QueryInterface)");
        auto diag = external.find("ExternalReflexDiagnostics(InterfaceId)");
        auto cu = external.find("NvApiCuModuleBridge::TryResolveInterface(InterfaceId, o_NvAPI_QueryInterface)");
        CHECK(diag != std::string::npos && cu != std::string::npos && diag < cu);
    }

    std::printf("Test 8: native detour only in External FG mode\n");
    {
        auto inspect = Between(runtime, "void PresentDiagnostics::InspectLowerSwapchain(", "DetourTransactionCommit");
        auto gate = inspect.find("if (!State::Instance().externalFrameGeneration || o_NativePresent != nullptr)\n"
                                 "        return;");
        auto attach = inspect.find("DetourAttach(&(PVOID&) o_NativePresent, hkNativePresent);");
        CHECK(Contains(inspect, "if (!Enabled() || realSwapchain == nullptr)\n        return;"));
        CHECK(gate != std::string::npos && attach != std::string::npos && gate < attach);
    }

    if (g_failures == 0)
        std::printf("PASS: all present diagnostics tests passed\n");
    else
        std::printf("FAILED: %d check(s)\n", g_failures);

    return g_failures == 0 ? 0 : 1;
}
