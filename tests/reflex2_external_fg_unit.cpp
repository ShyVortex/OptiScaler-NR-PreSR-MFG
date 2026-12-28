#include "../OptiScaler/low_latency/Reflex2ExternalPolicy.h"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// Verifies PR #71 review guarantees for Reflex 2 Frame Warp:
// 1. Reflex2ExternalPolicy truth table (observe-only External FG gate & 1x HUD-less FG suppression gate).
// 2. Streamline_Hooks.cpp:
//    - hookInterposerLogOnly attaches only slInit (no tag/constants/evaluate/feature hooks before slInit).
//    - hkslInit_logOnly records pref.renderAPI read-only and gates observe-only hooks via ShouldObserveExternalApi.
//    - All 5 *_reflex2Only hooks check renderApi == eD3D12 and forward caller arguments unchanged to o_*_reflex2Only.
//    - unhookInterposerLogOnly detaches *_reflex2Only (never o_slSetTag / o_slSetConstants / o_slSetTagForFrame).
//    - hkslDLSSGSetOptions gates Reflex2ForceHudlessIn1x via CanSuppressFgFor1xHudless (never XeFG / External FG).
// 3. Reflex2Bridge.cpp:
//    - No NVSDK_NGX_D3D12_Init_Ext or hardcoded 231313132 app ID; waits for NVNGXProxy::IsDx12Inited().
//    - Bounded menu widths via MenuLayout::StatusWrapWidth / StatusWrapPosX; no ImGui::TextWrapped or
//      GetContentRegionAvail-based toggle/slider widths.
// 4. input_system_raw.cpp:
//    - hkRegisterRawInputDevices and EnsureReflex2LiveMouseTakeover gated on Reflex2Bridge::IsD3D12Ready().
//    - hkGetRawInputBuffer restores registration before returning on result == 0.
//
// Run from repository root:
//   g++ -std=c++20 -Wall -Wextra -Werror -o /tmp/reflex2_external_fg_unit tests/reflex2_external_fg_unit.cpp
//   /tmp/reflex2_external_fg_unit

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

int main()
{
    using Reflex2ExternalPolicy::CanSuppressFgFor1xHudless;
    using Reflex2ExternalPolicy::ShouldObserveExternalApi;

    // 1. Policy truth table
    static_assert(ShouldObserveExternalApi(true, true, true));
    static_assert(!ShouldObserveExternalApi(false, true, true)); // D3D11 / Vulkan
    static_assert(!ShouldObserveExternalApi(true, false, true)); // DLL missing
    static_assert(!ShouldObserveExternalApi(true, true, false)); // Frame Warp off
    static_assert(!ShouldObserveExternalApi(false, false, false));

    static_assert(CanSuppressFgFor1xHudless(false, false, false)); // native DLSS-G / internal DLSS-G
    static_assert(!CanSuppressFgFor1xHudless(true, false, false)); // External FG
    static_assert(!CanSuppressFgFor1xHudless(false, true, false)); // XeFG / FSR FG output
    static_assert(!CanSuppressFgFor1xHudless(false, false, true)); // OptiScaler intercepts DLSS-G input

    Check(ShouldObserveExternalApi(true, true, true), "External observe gate allows D3D12 + DLL + enabled");
    Check(!ShouldObserveExternalApi(false, true, true), "External observe gate blocks D3D11/Vulkan");
    Check(!ShouldObserveExternalApi(true, false, true), "External observe gate blocks missing DLL");
    Check(!ShouldObserveExternalApi(true, true, false), "External observe gate blocks Frame Warp off");
    Check(CanSuppressFgFor1xHudless(false, false, false), "Suppress FG gate allows native/internal DLSS-G");
    Check(!CanSuppressFgFor1xHudless(true, false, false), "Suppress FG gate blocks External FG");
    Check(!CanSuppressFgFor1xHudless(false, true, false), "Suppress FG gate blocks XeFG/FSR FG output");
    Check(!CanSuppressFgFor1xHudless(false, false, true), "Suppress FG gate blocks OptiScaler DLSS-G input intercept");

    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    const std::string slHooks = ReadSource(root / "OptiScaler" / "hooks" / "Streamline_Hooks.cpp");
    const std::string bridge = ReadSource(root / "OptiScaler" / "low_latency" / "Reflex2Bridge.cpp");
    const std::string rawIn = ReadSource(root / "OptiScaler" / "menu" / "input" / "input_system_raw.cpp");
    const std::string ngxDx12 = ReadSource(root / "OptiScaler" / "inputs" / "NVNGX_DLSS_Dx12.cpp");
    const std::string pkgPs1 = ReadSource(root / "package_release.ps1");
    Check(!slHooks.empty() && !bridge.empty() && !rawIn.empty() && !ngxDx12.empty() && !pkgPs1.empty(),
          "source files loaded");

    // 2. Streamline_Hooks.cpp checks
    const std::string hookLogOnly = FunctionBody(slHooks, "void StreamlineHooks::hookInterposerLogOnly(");
    Check(!hookLogOnly.empty(), "hookInterposerLogOnly found");
    Check(hookLogOnly.find("hkslSetTag") == std::string::npos &&
              hookLogOnly.find("hkslSetConstants") == std::string::npos &&
              hookLogOnly.find("hkslEvaluateFeature") == std::string::npos &&
              hookLogOnly.find("hkslGetFeatureFunction") == std::string::npos,
          "hookInterposerLogOnly attaches only slInit (no extra hooks before slInit)");

    const std::string initLogOnly = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslInit_logOnly(");
    Check(!initLogOnly.empty(), "hkslInit_logOnly found");
    Check(initLogOnly.find("renderApi = pref.renderAPI;") != std::string::npos,
          "hkslInit_logOnly records pref.renderAPI read-only");
    Check(initLogOnly.find("Reflex2ExternalPolicy::ShouldObserveExternalApi(") != std::string::npos &&
              initLogOnly.find("renderApi == sl::RenderAPI::eD3D12") != std::string::npos &&
              initLogOnly.find("attachExternalReflex2ObserveHooks();") != std::string::npos,
          "hkslInit_logOnly attaches observe-only hooks only via ShouldObserveExternalApi for D3D12");

    const std::string setTagR2 = FunctionBody(slHooks, "sl::Result hkslSetTag_reflex2Only(");
    const std::string setTagFrameR2 = FunctionBody(slHooks, "sl::Result hkslSetTagForFrame_reflex2Only(");
    const std::string setConstR2 = FunctionBody(slHooks, "sl::Result hkslSetConstants_reflex2Only(");
    const std::string evalR2 = FunctionBody(slHooks, "sl::Result hkslEvaluateFeature_reflex2Only(");
    const std::string getFnR2 = FunctionBody(slHooks, "sl::Result hkslGetFeatureFunction_reflex2Only(");

    Check(!setTagR2.empty() && setTagR2.find("sl::RenderAPI::eD3D12") != std::string::npos &&
              setTagR2.find("return o_slSetTag_reflex2Only(viewport, tags, numTags, cmdBuffer);") != std::string::npos,
          "hkslSetTag_reflex2Only checks D3D12 and forwards args unchanged");
    Check(!setTagFrameR2.empty() && setTagFrameR2.find("sl::RenderAPI::eD3D12") != std::string::npos &&
              setTagFrameR2.find("return o_slSetTagForFrame_reflex2Only(frame, viewport, resources, numResources, "
                                 "cmdBuffer);") != std::string::npos,
          "hkslSetTagForFrame_reflex2Only checks D3D12 and forwards args unchanged");
    Check(!setConstR2.empty() && setConstR2.find("sl::RenderAPI::eD3D12") != std::string::npos &&
              setConstR2.find("return o_slSetConstants_reflex2Only(values, frame, viewport);") != std::string::npos,
          "hkslSetConstants_reflex2Only checks D3D12 and forwards args unchanged");
    Check(!evalR2.empty() && evalR2.find("sl::RenderAPI::eD3D12") != std::string::npos &&
              evalR2.find("return o_slEvaluateFeature_reflex2Only(feature, frame, inputs, numInputs, cmdBuffer);") !=
                  std::string::npos,
          "hkslEvaluateFeature_reflex2Only checks D3D12 and forwards args unchanged");
    Check(!getFnR2.empty() && getFnR2.find("sl::RenderAPI::eD3D12") != std::string::npos &&
              getFnR2.find("o_slGetFeatureFunction_reflex2Only(feature, functionName, function);") != std::string::npos,
          "hkslGetFeatureFunction_reflex2Only checks D3D12 and forwards args unchanged");

    const std::string unhookLogOnly = FunctionBody(slHooks, "void StreamlineHooks::unhookInterposerLogOnly(");
    Check(!unhookLogOnly.empty() && unhookLogOnly.find("o_slSetTag_reflex2Only") != std::string::npos &&
              unhookLogOnly.find("DetourDetach(&(PVOID&) o_slSetTag,") == std::string::npos &&
              unhookLogOnly.find("DetourDetach(&(PVOID&) o_slSetConstants,") == std::string::npos &&
              unhookLogOnly.find("DetourDetach(&(PVOID&) o_slSetTagForFrame,") == std::string::npos,
          "unhookInterposerLogOnly detaches only *_reflex2Only hooks");

    const std::string dlssgOpts = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslDLSSGSetOptions(");
    Check(!dlssgOpts.empty() && dlssgOpts.find("o_slDLSSGSetOptions != nullptr") != std::string::npos &&
              dlssgOpts.find("Reflex2ExternalPolicy::CanSuppressFgFor1xHudless(") != std::string::npos &&
              dlssgOpts.find("FGOutput::XeFG") != std::string::npos &&
              dlssgOpts.find("FGOutput::FSRFG") != std::string::npos &&
              dlssgOpts.find("FGInput::DLSSG") != std::string::npos,
          "hkslDLSSGSetOptions gates ForceHudlessIn1x for native/internal DLSS-G only");

    // 3. Reflex2Bridge.cpp checks
    Check(bridge.find("NVSDK_NGX_D3D12_Init_Ext") == std::string::npos && bridge.find("231313132") == std::string::npos,
          "Reflex2Bridge does not call NVSDK_NGX_D3D12_Init_Ext or hardcode 231313132");
    Check(bridge.find("NVNGXProxy::IsDx12Inited()") != std::string::npos &&
              bridge.find("Waiting for NGX D3D12 session") != std::string::npos,
          "Reflex2Bridge waits for OptiScaler NGX D3D12 session");

    const std::string renderMenu = FunctionBody(bridge, "void RenderMenu(");
    Check(!renderMenu.empty() && renderMenu.find("ImGui::TextWrapped(") == std::string::npos &&
              renderMenu.find("GetContentRegionAvail") == std::string::npos &&
              renderMenu.find("MenuLayout::StatusWrapWidth(menuScale)") != std::string::npos,
          "Reflex2Bridge RenderMenu uses bounded MenuLayout widths (no TextWrapped/GetContentRegionAvail sizing)");
    Check(renderMenu.find("Reflex2ExternalPolicy::CanSuppressFgFor1xHudless(") != std::string::npos &&
              renderMenu.find("OptiInput::RestoreReflex2OriginalMouseRegistration()") != std::string::npos &&
              renderMenu.find("ImGui::SameLine();\n            if (ImGui::SmallButton(\"Retry\"))") ==
                  std::string::npos,
          "Reflex2Bridge RenderMenu gates ForceHudlessIn1x, restores mouse on toggle-off, and wraps Retry cleanly");

    const std::string shutdownFn = FunctionBody(bridge, "void Shutdown()");
    Check(!shutdownFn.empty() &&
              shutdownFn.find("OptiInput::RestoreReflex2OriginalMouseRegistration()") != std::string::npos,
          "Reflex2Bridge Shutdown restores original raw mouse registration");

    // 4. input_system_raw.cpp checks
    const std::string regRaw = FunctionBody(rawIn, "BOOL WINAPI hkRegisterRawInputDevices(");
    const std::string getBuf = FunctionBody(rawIn, "UINT WINAPI hkGetRawInputBuffer(");
    const std::string ensureTakeover = FunctionBody(rawIn, "void EnsureReflex2LiveMouseTakeover(");
    Check(!regRaw.empty() && regRaw.find("Reflex2Bridge::IsD3D12Ready()") != std::string::npos,
          "hkRegisterRawInputDevices gated on Reflex2Bridge::IsD3D12Ready()");
    Check(!ensureTakeover.empty() && ensureTakeover.find("Reflex2Bridge::IsD3D12Ready()") != std::string::npos,
          "EnsureReflex2LiveMouseTakeover gated on Reflex2Bridge::IsD3D12Ready()");
    const auto restorePos = getBuf.find("RestoreReflex2OriginalMouseRegistration()");
    const auto zeroReturnPos = getBuf.find("if (result == 0)");
    Check(!getBuf.empty() && restorePos != std::string::npos && zeroReturnPos != std::string::npos &&
              restorePos < zeroReturnPos,
          "hkGetRawInputBuffer restores original mouse registration before result == 0 return");

    // 5. PR #71 round-2 review checks (NGX shutdown, leaked singleton, tag init guard, MIT license)
    const std::string shutdownDx12 = FunctionBody(ngxDx12, "static NVSDK_NGX_Result ShutdownDx12(");
    const auto r2GuardPos = shutdownDx12.find("Reflex2Bridge::ScopedNgxShutdown");
    const auto nvStopPos = shutdownDx12.find("NVNGXProxy::D3D12_Shutdown()");
    const auto setInitedFalsePos = shutdownDx12.find("NVNGXProxy::SetDx12Inited(false)");
    Check(!shutdownDx12.empty() && r2GuardPos != std::string::npos && nvStopPos != std::string::npos &&
              setInitedFalsePos != std::string::npos && r2GuardPos < nvStopPos && r2GuardPos < setInitedFalsePos,
          "ShutdownDx12 tears down Reflex 2 via ScopedNgxShutdown before stopping NGX");

    Check(bridge.find("new reflex2::FrameWarpEngine()") != std::string::npos &&
              bridge.find("reflex2::FrameWarpEngine g_engine;") == std::string::npos,
          "Reflex2Bridge uses a deliberately leaked heap FrameWarpEngine singleton");

    const std::string beginNgxShutdown = FunctionBody(bridge, "void BeginNgxShutdown()");
    const std::string onBeforePresent = FunctionBody(bridge, "void OnBeforePresent(");
    const std::string onStreamlineTags = FunctionBody(bridge, "void OnStreamlineTags(");
    Check(!beginNgxShutdown.empty() && beginNgxShutdown.find("g_ngxShuttingDown") != std::string::npos &&
              beginNgxShutdown.find("Shutdown();") != std::string::npos &&
              onBeforePresent.find("g_ngxShuttingDown") != std::string::npos,
          "Reflex2Bridge gates OnBeforePresent with g_ngxShuttingDown during NGX shutdown");
    Check(!onStreamlineTags.empty() && onStreamlineTags.find("g_engineInitialized.load") != std::string::npos,
          "Reflex2Bridge OnStreamlineTags gates on lock-free g_engineInitialized");

    Check(pkgPs1.find("'external/optiscaler-reflex2/LICENSE' = 'Licenses/optiscaler-reflex2_LICENSE.txt'") !=
              std::string::npos,
          "package_release.ps1 bundles optiscaler-reflex2 MIT LICENSE");

    // 6. PR #71 round-3 review checks (markers, non-External hook attachment, D3D11/VK guards,
    //    lock-free init, stats outside if(warped), restart/no-depth/no-marker/calibrating menu strings)
    const std::string hkslInitFn = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslInit(");
    const std::string hookInterposer = FunctionBody(slHooks, "void StreamlineHooks::hookInterposer(");
    const std::string getFeatureFn = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslGetFeatureFunction(");
    const std::string wrapMarker = FunctionBody(slHooks, "void wrapReflex2MarkerFunction(");
    const std::string reflexGetPlugin = FunctionBody(slHooks, "void* StreamlineHooks::hkreflex_slGetPluginFunction(");
    const std::string pclGetPlugin = FunctionBody(slHooks, "void* StreamlineHooks::hkpcl_slGetPluginFunction(");
    const std::string unhookInterposer = FunctionBody(slHooks, "void StreamlineHooks::unhookInterposer()");
    const std::string setConstants = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslSetConstants(");

    Check(!hkslInitFn.empty() &&
              hkslInitFn.find("isD3D12Compat = renderApi != sl::RenderAPI::eD3D11 && renderApi != "
                              "sl::RenderAPI::eVulkan;") != std::string::npos &&
              hkslInitFn.find("Reflex2Bridge::SetStreamlineContext(") != std::string::npos &&
              hkslInitFn.find("isD3D12Compat && g_reflex2NonExternalHooksAttached.load(std::memory_order_acquire)") !=
                  std::string::npos,
          "hkslInit gates hooksAttached on isD3D12Compat");
    Check(!hookInterposer.empty() && hookInterposer.find("reflex2RuntimePresent") != std::string::npos &&
              hookInterposer.find("attachTagHooks") != std::string::npos &&
              hookInterposer.find("attachGetFeatureFn") != std::string::npos &&
              hookInterposer.find("attachTagHooks && attachGetFeatureFn &&") != std::string::npos &&
              hookInterposer.find("g_slGetFeatureFunctionAttached.store(") != std::string::npos &&
              hookInterposer.find("Reflex2Bridge::SetStreamlineContext(true, reflex2Attached)") != std::string::npos &&
              hookInterposer.find("attachFeatureMeta || reflex2RuntimePresent") != std::string::npos,
          "hookInterposer gates reflex2Attached on attachTagHooks && attachGetFeatureFn and tracks "
          "o_slGetFeatureFunction attach");
    Check(!getFeatureFn.empty() &&
              getFeatureFn.find("if (hijackDlssg && !State::Instance().externalFrameGeneration") != std::string::npos &&
              getFeatureFn.find("if (hijackDlssg && feature == sl::kFeatureDLSS_G") != std::string::npos,
          "hkslGetFeatureFunction gates both DLSS-G hijack blocks on hijackDlssg");
    Check(!wrapMarker.empty() && wrapMarker.find("Reflex2FrameWarp.value_or_default()") == std::string::npos &&
              wrapMarker.find("StreamlineHooks::hkslPCLSetMarker") != std::string::npos &&
              wrapMarker.find("StreamlineHooks::hkslReflexSetMarker") != std::string::npos,
          "wrapReflex2MarkerFunction attaches on runtime availability and guards against double-wrap");
    Check(!reflexGetPlugin.empty() && reflexGetPlugin.find("o_slReflexSetMarker") != std::string::npos &&
              reflexGetPlugin.find("&hkslReflexSetMarker") != std::string::npos && !pclGetPlugin.empty() &&
              pclGetPlugin.find("Reflex2Bridge::IsRuntimeAvailable()") != std::string::npos,
          "hkreflex_slGetPluginFunction separates o_slReflexSetMarker and both plugin hooks check runtime");
    const std::string hkslReflexSetMarkerFn = FunctionBody(slHooks, "sl::Result StreamlineHooks::hkslReflexSetMarker(");
    const std::string hkReflex2PclCommon = FunctionBody(slHooks, "sl::Result hkReflex2_slPCLSetMarkerCommon(");
    const std::string hkReflex2ReflexCommon = FunctionBody(slHooks, "sl::Result hkReflex2_slReflexSetMarkerCommon(");

    const auto unhookCommitFailPos = unhookInterposer.find("if (detourResult != NO_ERROR)");
    const auto unhookElsePos = unhookInterposer.find("else", unhookCommitFailPos);
    const std::string unhookElseBody = (unhookCommitFailPos != std::string::npos && unhookElsePos != std::string::npos)
                                           ? unhookInterposer.substr(unhookElsePos)
                                           : std::string {};
    const auto unhookGetFnResetPos =
        unhookInterposer.find("g_slGetFeatureFunctionAttached.store(false, std::memory_order_release)");

    Check(!unhookElseBody.empty() && unhookGetFnResetPos != std::string::npos && unhookGetFnResetPos > unhookElsePos &&
              unhookElseBody.find("g_slSetTagAttached.store(false, std::memory_order_release)") != std::string::npos &&
              unhookElseBody.find("g_slSetTagForFrameAttached.store(false, std::memory_order_release)") !=
                  std::string::npos &&
              unhookElseBody.find("g_slSetConstantsAttached.store(false, std::memory_order_release)") !=
                  std::string::npos &&
              unhookElseBody.find("g_oReflex2_slPCLSetMarker.store(nullptr, std::memory_order_release)") !=
                  std::string::npos &&
              unhookElseBody.find("g_oReflex2_slReflexSetMarker.store(nullptr, std::memory_order_release)") !=
                  std::string::npos,
          "unhookInterposer resets attachment flags and marker atomics inside else (NO_ERROR) branch only");
    Check(!unhookInterposer.empty() &&
              unhookInterposer.find("if (o_slSetTag && g_slSetTagAttached.load(std::memory_order_acquire))") !=
                  std::string::npos &&
              unhookInterposer.find(
                  "if (o_slSetTagForFrame && g_slSetTagForFrameAttached.load(std::memory_order_acquire))") !=
                  std::string::npos &&
              unhookInterposer.find(
                  "if (o_slSetConstants && g_slSetConstantsAttached.load(std::memory_order_acquire))") !=
                  std::string::npos &&
              unhookInterposer.find("o_slGetFeatureFunction && "
                                    "g_slGetFeatureFunctionAttached.load(std::memory_order_acquire)") !=
                  std::string::npos &&
              unhookInterposer.find("DetourDetach(&(PVOID&) o_slGetFeatureFunction, hkslGetFeatureFunction)") !=
                  std::string::npos &&
              unhookInterposer.find("Reflex2Bridge::SetStreamlineContext(false, false)") != std::string::npos,
          "unhookInterposer guards tag/constants/getFeatureFunction detaches on attachment flags and resets state");
    Check(!unhookLogOnly.empty() &&
              unhookLogOnly.find("g_oReflex2_slPCLSetMarker.store(nullptr, std::memory_order_release)") !=
                  std::string::npos &&
              unhookLogOnly.find("g_oReflex2_slReflexSetMarker.store(nullptr, std::memory_order_release)") !=
                  std::string::npos,
          "unhookInterposerLogOnly clears Reflex2 marker atomics on commit");
    Check(slHooks.find("std::atomic<PFnSlPCLSetMarkerReflex2> g_oReflex2_slPCLSetMarker") != std::string::npos &&
              slHooks.find("std::atomic<PFnSlPCLSetMarkerReflex2> g_oReflex2_slReflexSetMarker") != std::string::npos &&
              !hkReflex2PclCommon.empty() &&
              hkReflex2PclCommon.find("g_oReflex2_slPCLSetMarker.load(std::memory_order_acquire)") !=
                  std::string::npos &&
              !hkReflex2ReflexCommon.empty() &&
              hkReflex2ReflexCommon.find("g_oReflex2_slReflexSetMarker.load(std::memory_order_acquire)") !=
                  std::string::npos &&
              wrapMarker.find("g_oReflex2_slPCLSetMarker.compare_exchange_strong(") != std::string::npos &&
              wrapMarker.find("g_oReflex2_slReflexSetMarker.compare_exchange_strong(") != std::string::npos &&
              wrapMarker.find("expected == target") != std::string::npos &&
              wrapMarker.find("ignoring different slPCLSetMarker target") != std::string::npos &&
              wrapMarker.find("ignoring different slReflexSetMarker target") != std::string::npos,
          "Reflex2 marker pointers are atomic, use CAS without overwriting conflicts, and log once");
    Check(!hkslReflexSetMarkerFn.empty() &&
              hkslReflexSetMarkerFn.find(
                  "return o_slReflexSetMarker ? o_slReflexSetMarker(marker, *newFramePointer) : sl::Result::eOk;") !=
                  std::string::npos,
          "hkslReflexSetMarker null-checks o_slReflexSetMarker in FixSlSimulationMarkers path");
    Check(!hookInterposer.empty() &&
              hookInterposer.find("attachedSetTag = DetourAttach(&(PVOID&) o_slSetTag, hkslSetTag) == NO_ERROR;") !=
                  std::string::npos &&
              hookInterposer.find("DetourAttach(&(PVOID&) o_slSetTagForFrame, hkslSetTagForFrame) == NO_ERROR;") !=
                  std::string::npos &&
              hookInterposer.find(
                  "attachedSetConstants = DetourAttach(&(PVOID&) o_slSetConstants, hkslSetConstants) == NO_ERROR;") !=
                  std::string::npos &&
              hookInterposer.find("g_slSetTagAttached.store(false, std::memory_order_release)") != std::string::npos &&
              hookInterposer.find("g_slSetTagForFrameAttached.store(false, std::memory_order_release)") !=
                  std::string::npos &&
              hookInterposer.find("g_slSetConstantsAttached.store(false, std::memory_order_release)") !=
                  std::string::npos &&
              hookInterposer.find("g_slSetTagAttached.store(attachedSetTag, std::memory_order_release)") !=
                  std::string::npos &&
              hookInterposer.find(
                  "g_slSetTagForFrameAttached.store(attachedSetTagForFrame, std::memory_order_release)") !=
                  std::string::npos &&
              hookInterposer.find("g_slSetConstantsAttached.store(attachedSetConstants, std::memory_order_release)") !=
                  std::string::npos &&
              hookInterposer.find("(attachedSetTag || attachedSetTagForFrame) && attachedSetConstants &&") !=
                  std::string::npos &&
              hookInterposer.find("attachedGetFeatureFn;") != std::string::npos &&
              hookInterposer.find("o_slSetTag != nullptr || o_slSetTagForFrame != nullptr") == std::string::npos &&
              hookInterposer.find("o_slSetConstants != nullptr && o_slGetFeatureFunction != nullptr") ==
                  std::string::npos,
          "hookInterposer tracks tag/constants attach flags and computes reflex2Attached from attach booleans");
    Check(!setConstants.empty() &&
              setConstants.find("State::Instance().activeFgInput == FGInput::NvngxFG ||") != std::string::npos &&
              setConstants.find("renderApi != sl::RenderAPI::eD3D11 && renderApi != sl::RenderAPI::eVulkan") !=
                  std::string::npos,
          "hkslSetConstants gates slFGInputs and Reflex2Bridge against non-D3D12 / non-FG calls");

    Check(bridge.find("g_engineInitialized") != std::string::npos &&
              FunctionBody(bridge, "bool IsD3D12Ready()").find("g_engineInitialized.load") != std::string::npos,
          "Reflex2Bridge IsD3D12Ready uses lock-free g_engineInitialized atomic");
    Check(onBeforePresent.find("!g_slHooksAttached.load") != std::string::npos &&
              onBeforePresent.find("if (warped && !g_loggedFirstWarp)") != std::string::npos &&
              onBeforePresent.find("Reflex2 stats: warped={}, skipped={} (dis={}, marker={}, depth={}, calib={}") !=
                  std::string::npos,
          "OnBeforePresent bails without hooks and logs periodic stats outside if(warped) with all buckets");
    Check(renderMenu.find("Restart the game to finish enabling Frame Warp.") != std::string::npos &&
              renderMenu.find("Streamline D3D12 not detected in this game.") != std::string::npos &&
              renderMenu.find("Camera received, but this game provides no Streamline depth buffer") !=
                  std::string::npos &&
              renderMenu.find("Waiting for Streamline present markers (ePresentStart).") != std::string::npos &&
              renderMenu.find("Calibrating mouse sensitivity (move the mouse horizontally and vertically).") !=
                  std::string::npos &&
              renderMenu.find("Note: Only '1x HUD-less (Suppress FG)' is unavailable in External FG mode.") !=
                  std::string::npos,
          "RenderMenu exposes restart, non-Streamline, no-depth, no-marker, calibrating, and External-note strings");

    if (g_failures == 0)
        std::puts("All Reflex 2 External FG / review unit tests passed.");
    else
        std::printf("%d check(s) failed.\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
