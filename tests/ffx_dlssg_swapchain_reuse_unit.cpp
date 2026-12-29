#include "../OptiScaler/hooks/FgWrappedSwapchainPolicy.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// FSR FG switched on or off in the game with OptiScaler's DLSS-G output: the wrapped swapchain inside the preserved
// DLSS-G swapchain must stay (docs/issues/FG/FG-AMPERE-INTERNAL-AUTO-CONFIG.md, section 9).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/ffx_dlssg_swapchain_reuse_unit tests/ffx_dlssg_swapchain_reuse_unit.cpp
//   /tmp/ffx_dlssg_swapchain_reuse_unit
//
// Validates:
// 1. Keep: only DLSS-G output with a preserved swapchain on the same window.
// 2. Keep: never for other outputs, without preservation, without an FG swapchain or on another window.
// 3. Every FSR FG input path releases through FGHooks::ReleaseWrappedSwapchain, none on its own.
// 4. ReleaseWrappedSwapchain decides through the policy before the first Release and still empties the count otherwise.
// 5. Destroying the game's swapchain context stops frame generation first when the swapchain stays.
// 6. DLSSG_Dx12 still reuses the kept swapchain through ResizeBuffers in both creation paths.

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

static size_t Count(const std::string& text, const std::string& what)
{
    size_t count = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++count;
    return count;
}

int main()
{
    using FgWrappedSwapchainPolicy::Keep;

    Check(Keep(true, true, true, true), "1. kept for a preserved DLSS-G swapchain on the same window");
    Check(!Keep(false, true, true, true) && !Keep(true, false, true, true) && !Keep(true, true, false, true) &&
              !Keep(true, true, true, false),
          "2. released in every other case");

    const auto ffx = Read("OptiScaler/inputs/FG/FfxApi_Dx12_FG.cpp");
    const auto fsr3 = Read("OptiScaler/inputs/FG/FSR3_Dx12_FG.cpp");
    Check(
        Count(ffx, "FGHooks::ReleaseWrappedSwapchain(") == 3 && Count(fsr3, "FGHooks::ReleaseWrappedSwapchain(") == 2 &&
            Count(ffx, "currentWrappedSwapchain->Release") == 0 && Count(fsr3, "currentWrappedSwapchain->Release") == 0,
        "3. all five FSR FG paths use the shared release");

    const auto hooks = Read("OptiScaler/hooks/FG_Hooks.cpp");
    const auto at = hooks.find("void FGHooks::ReleaseWrappedSwapchain(HWND hWnd)");
    const auto end = hooks.find("\n}", at);
    const auto body = at == std::string::npos ? std::string() : hooks.substr(at, end - at);
    const auto keep = body.find("if (KeepsWrappedSwapchain(hWnd))");
    const auto release = body.find("currentWrappedSwapchain->Release()");
    Check(keep != std::string::npos && release != std::string::npos && keep < release &&
              body.find("while (refCount > 0") != std::string::npos &&
              hooks.find("FgWrappedSwapchainPolicy::Keep(") != std::string::npos,
          "4. the policy decides before the first release");

    const auto destroy = ffx.find("Destroying Swapchain Context");
    const auto stop = ffx.find("currentFG->Deactivate()", destroy);
    const auto objects = ffx.find("currentFG->ReleaseSwapchain(", destroy);
    Check(destroy != std::string::npos && stop != std::string::npos && objects != std::string::npos && stop < objects,
          "5. frame generation stops before its objects are released");

    const auto dlssg = Read("OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp");
    Check(Count(dlssg, "State::Instance().currentFGSwapchain->ResizeBuffers(") == 2,
          "6. both creation paths reuse the kept swapchain");

    if (g_failures == 0)
        std::printf("ALL PASS (6 tests)\n");
    return g_failures == 0 ? 0 : 1;
}
