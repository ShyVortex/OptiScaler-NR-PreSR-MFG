#pragma once

// NvAPI_D3D12_SetFlipConfig on Linux / vkd3d-proton (ShyVortex/DLSS-Unlocked#77,
// docs/issues/FG/FG-LINUX-SL214-MFG-PACING.md).
//
// dxvk-nvapi has no SetFlipConfig. Streamline 2.14+ treats a working SetFlipConfig as driver flip metering and stops
// spacing the generated frames itself; nothing on Linux meters them, so 3X+ arrives in bursts. Without the function
// Streamline paces the frames on its own and DLSS-G stays on (verified in game: The Witcher 3, RTX 4070, 4X).
//
// OptiScaler's NVAPI_OK stub was added for the RTX 20/30 (dlssg_sm86) mod, whose 2X interpolation stayed disabled
// without it (3c6fe874), so `auto` keeps it only while that mod is the unlocker. External FG mode has its own branch
// (StubWhenMissingInExternalMode): there `auto` always keeps the stub, and only an explicit `false` drops it.

#include <cstdint>
#include <optional>

namespace LinuxFlipConfigPolicy
{

// NVAPI interface ID of NvAPI_D3D12_SetFlipConfig (nvapi_interface.h).
inline constexpr uint32_t kIdSetFlipConfig = 0xF3148C42u;

// Called only on Linux or vkd3d-proton, outside External FG mode, when the real NVAPI has no SetFlipConfig.
// `[NvApi] LinuxFlipConfigStub`: true = always hand out the stub, false = never, auto (unset) = only while the
// RTX 20/30 mod is the MFG unlocker.
inline bool StubWhenMissing(std::optional<bool> configured, bool rtx2030ModUnlocker)
{
    if (configured.has_value())
        return *configured;

    return rtx2030ModUnlocker;
}

// External FG mode (the RTX 20/30 unlocker or another external proxy owns DLSS-G), when the real NVAPI has no
// SetFlipConfig. `auto` and `true` keep the stub, as before; an explicit `false` withholds it, so Streamline 2.14+
// paces the generated frames itself. Whether the RTX 20/30 mod still needs the stub there is what `false` tests
// (PR ShyVortex/OptiScaler-NR-PreSR-MFG#54 review).
inline bool StubWhenMissingInExternalMode(std::optional<bool> configured) { return configured.value_or(true); }

} // namespace LinuxFlipConfigPolicy
