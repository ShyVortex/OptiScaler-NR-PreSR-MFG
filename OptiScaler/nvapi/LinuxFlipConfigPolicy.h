#pragma once

// NvAPI_D3D12_SetFlipConfig on Linux / vkd3d-proton (ShyVortex/DLSS-Unlocked#77,
// docs/issues/FG/FG-LINUX-SL214-MFG-PACING.md).
//
// dxvk-nvapi has no SetFlipConfig. Streamline 2.14+ treats a working SetFlipConfig as driver flip metering and stops
// spacing the generated frames itself; nothing on Linux meters them, so 3X+ arrives in bursts. Without the function
// Streamline paces the frames on its own and DLSS-G stays on (verified in game: The Witcher 3, RTX 4070, 4X).
//
// OptiScaler's NVAPI_OK stub was added for the RTX 20/30 (dlssg_sm86) mod, whose native 2X interpolation stayed
// disabled without it (3c6fe874). At 4X / 5X that mod interpolates without it and paces evenly (sdli1995 0.4.3,
// External FG mode, PR ShyVortex/OptiScaler-NR-PreSR-MFG#54), so `auto` keeps the stub only for native 2X with the
// mod, the one case nobody has retested. Both branches of hkNvAPI_QueryInterface decide through StubWhenMissing.

#include <cstdint>
#include <optional>

namespace LinuxFlipConfigPolicy
{

// NVAPI interface ID of NvAPI_D3D12_SetFlipConfig (nvapi_interface.h).
inline constexpr uint32_t kIdSetFlipConfig = 0xF3148C42u;

// True while the RTX 20/30 mod is the unlocker at a fixed 2X (`AmpereMfgMaxFrames=1`, no dynamic MFG): the case the
// stub was added for (3c6fe874).
inline bool ModRunsNative2X(bool rtx2030ModUnlocker, int configuredMaxFrames, bool dynamicMfg)
{
    return rtx2030ModUnlocker && configuredMaxFrames == 1 && !dynamicMfg;
}

// Called only on Linux or vkd3d-proton, when the real NVAPI has no SetFlipConfig, in and outside External FG mode.
// `[NvApi] LinuxFlipConfigStub`: true = always hand out the stub, false = never, auto (unset) = only while the
// RTX 20/30 mod runs native 2X.
inline bool StubWhenMissing(std::optional<bool> configured, bool modRunsNative2X)
{
    return configured.value_or(modRunsNative2X);
}

// External FG mode (the RTX 20/30 unlocker or another external proxy owns DLSS-G), when the real NVAPI has no
// SetFlipConfig. `auto` and `true` keep the stub, as before; an explicit `false` withholds it, so Streamline 2.14+
// paces the generated frames itself. Whether the RTX 20/30 mod still needs the stub there is what `false` tests
// (PR ShyVortex/OptiScaler-NR-PreSR-MFG#54 review).
inline bool StubWhenMissingInExternalMode(std::optional<bool> configured) { return configured.value_or(true); }

} // namespace LinuxFlipConfigPolicy
