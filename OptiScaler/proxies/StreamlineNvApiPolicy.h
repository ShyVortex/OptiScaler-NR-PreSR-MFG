#pragma once

// NVAPI must be hooked before OptiScaler's own Streamline session runs slInit
// (docs/issues/FG/FG-OWN-STREAMLINE-NVAPI-NOT-HOOKED.md).
//
// OptiScaler hooks nvapi64.dll only when it is loaded through LoadLibraryCheckW or is already in memory at attach.
// GPU detection loads and frees it without hooks, and the own slInit runs with load checks off, so a game that never
// loads nvapi itself (Metro 2033 Redux) gets a session without hkNvAPI_QueryInterface: no caller-scoped Ada spoof for
// the RTX 20/30 unlocker in Internal mode, no Linux CuModule bridge, no Reflex hooks.
namespace StreamlineNvApiPolicy
{
// Attach through LibraryLoadHooks::LoadNvApi() (the path a game-initiated load takes) only on an NVIDIA GPU, where
// the real nvapi64.dll exists, and only while NVAPI is not hooked yet. Other vendors keep the fakenvapi rules.
constexpr bool ShouldAttachNvApi(bool vendorIsNvidia, bool alreadyHooked) { return vendorIsNvidia && !alreadyHooked; }
} // namespace StreamlineNvApiPolicy
