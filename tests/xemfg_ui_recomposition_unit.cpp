#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/xefg/XeMfgUiPolicy.h"

// XeMFG "Force UI Recomposition" with Source=OptiScaler.
//
// 1. Block reasons: Source=Game / XeMFG off first, then HUDFix disabled for the game, then the D3D11 bridge.
// 2. Forcing needs the setting and no block.
// 3. Sync acts only on a change (Force once, Restore once), never every frame.
// 4. Hudless status: Off, Searching (forced, nothing captured), Captured.
// 5. Loader wiring: forced values are volatile, the restore takes the user's own value, a change resets the hudless
//    capture like the OptiFG HUDFix checkbox, HUDFix "Extended" is kept off while forced (it crashed in testing), and
//    the block uses the real interop and HUDFix-disable state.
// 6. XeFG_Dx12::EvaluateState runs the sync before the fgChanged branch; the menu only stores the setting.
// 7. Config load/save and the INI entry use [XeMFG] ForceUIRecomposition.
//
// g++ -std=c++20 -Wall -Wextra tests/xemfg_ui_recomposition_unit.cpp -o /tmp/xemfg_ui_recomposition_unit

using namespace XeMfgUiPolicy;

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

static bool Has(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

static void Test1BlockReasons()
{
    static_assert(BlockReason(true, false, false) == Block::None);
    static_assert(BlockReason(false, true, true) == Block::NotOptiScalerSource);
    static_assert(BlockReason(true, true, true) == Block::HudfixDisabled);
    static_assert(BlockReason(true, false, true) == Block::SwapchainInterop);
    std::printf("Test 1 PASS: block reasons and their order\n");
}

static void Test2ShouldForce()
{
    static_assert(ShouldForce(true, Block::None));
    static_assert(!ShouldForce(false, Block::None));
    static_assert(!ShouldForce(true, Block::NotOptiScalerSource));
    static_assert(!ShouldForce(true, Block::HudfixDisabled));
    static_assert(!ShouldForce(true, Block::SwapchainInterop));
    std::printf("Test 2 PASS: forcing needs the setting and no block\n");
}

static void Test3SyncOnChangeOnly()
{
    static_assert(Sync(true, false) == Action::Force);
    static_assert(Sync(false, true) == Action::Restore);
    static_assert(Sync(true, true) == Action::None);
    static_assert(Sync(false, false) == Action::None);

    // Frame sequence: off, on (x3), blocked by the D3D11 bridge, on again.
    bool forced = false;
    int changes = 0;
    const bool wanted[] = { false, true, true, true, false, true };
    for (bool want : wanted)
    {
        const Action action = Sync(want, forced);
        if (action != Action::None)
        {
            changes++;
            forced = action == Action::Force;
        }
    }
    assert(changes == 3);
    assert(forced);
    std::printf("Test 3 PASS: sync acts only on a change\n");
}

static void Test4Status()
{
    static_assert(Status(false, true) == HudlessStatus::Off);
    static_assert(Status(true, false) == HudlessStatus::Searching);
    static_assert(Status(true, true) == HudlessStatus::Captured);
    std::printf("Test 4 PASS: hudless status\n");
}

static void Test5LoaderWiring()
{
    const std::string loader = ReadFile("OptiScaler/framegen/xefg/XeMfgLoader.cpp");
    assert(Has(loader, "config->FGHUDFix.set_volatile_value(true);"));
    assert(Has(loader, "config->FGXeFGUIComposition.set_volatile_value(true);"));
    assert(Has(loader, "config->FGHUDFix.set_volatile_value(config->FGHUDFix.value_for_config().value_or(false));"));
    assert(Has(loader, "config->FGXeFGUIComposition.value_for_config().value_or(false)"));
    assert(!Has(loader, "config->FGHUDFix = "));
    assert(!Has(loader, "config->FGXeFGUIComposition = "));
    assert(Has(loader, "config->FGHUDFixExtended.set_volatile_value(false);"));
    assert(Has(loader, "config->FGHUDFixExtended.value_for_config().value_or(false)"));
    assert(Has(loader, "state.clearCapturedHudlesses = true;"));
    assert(Has(loader, "config->FGDisableHUDFix.value_or_default()"));
    assert(Has(loader, "state.swapchainInteropApi != SwapchainInteropApi::None"));
    assert(Has(loader, "SrEnabledForSession() && !state.externalFrameGeneration"));
    std::printf("Test 5 PASS: loader forces volatile values and restores the user's own\n");
}

static void Test6CallSites()
{
    const std::string xefg = ReadFile("OptiScaler/framegen/xefg/XeFG_Dx12.cpp");
    const auto sync = xefg.find("XeMfgLoader::SyncUiRecomposition();");
    const auto evaluate = xefg.find("void XeFG_Dx12::EvaluateState(");
    const auto changed = xefg.find("else if (state.fgChanged)", evaluate);
    assert(sync != std::string::npos && evaluate != std::string::npos && changed != std::string::npos);
    assert(evaluate < sync && sync < changed);

    const std::string menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    assert(Has(menu, "config->XeMfgForceUiRecomposition = forceUi;"));
    assert(!Has(menu, "XeMfgLoader::SyncUiRecomposition()"));
    assert(!Has(menu, "Extended##xemfg_hudfix"));
    std::printf("Test 6 PASS: game thread applies, menu only stores\n");
}

static void Test7ConfigAndIni()
{
    const std::string config = ReadFile("OptiScaler/Config.cpp");
    assert(Has(config, "XeMfgForceUiRecomposition.set_from_config(readBool(\"XeMFG\", \"ForceUIRecomposition\"));"));
    assert(Has(config, "ini.SetValue(\"XeMFG\", \"ForceUIRecomposition\","));
    const std::string header = ReadFile("OptiScaler/Config.h");
    assert(Has(header, "CustomOptional<bool> XeMfgForceUiRecomposition { false };"));
    const std::string ini = ReadFile("OptiScaler.ini");
    assert(Has(ini, "ForceUIRecomposition=auto"));
    std::printf("Test 7 PASS: config and INI\n");
}

int main()
{
    Test1BlockReasons();
    Test2ShouldForce();
    Test3SyncOnChangeOnly();
    Test4Status();
    Test5LoaderWiring();
    Test6CallSites();
    Test7ConfigAndIni();
    std::printf("All 7 tests PASS\n");
    return 0;
}
