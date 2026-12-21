#pragma once

// XeMFG with Source=Game: the most generated frames offered to the game ([XeMFG] MaxInterpolatedFrames).
//
// The provider patch always opens kProviderFrames (XeMfgLoader::TryApply, ff631e1d): libxess_fg copies that ceiling
// into each swapchain context at init and refuses any later count above it. So the user's maximum is not a provider
// ceiling. It only lowers what OptiScaler reports to the game (Streamline state, NGX parameters) and caps the count the
// game asks for before it reaches XeFG. It is a maximum, never a forced count, as for the RTX 40 unlocker
// (AdaMfgCeiling.h). With Source=OptiScaler OptiScaler picks the count itself, so the provider value passes through.
// See docs/issues/FG/FG-XEMFG-GAME-MAX-FRAMES-IGNORED.md. Pure: no Config or State dependencies.

#include <algorithm>
#include <cstdint>

namespace XeMfgGameCeiling
{

inline constexpr unsigned int kProviderFrames = 5; // 6X
inline constexpr int kDefaultFrames = 3;           // 4X, the documented MaxInterpolatedFrames default

// MaxInterpolatedFrames: 1 = 2X ... 5 = 6X. Out-of-range values give the default, as Config load does.
constexpr unsigned int ConfiguredMax(int configured)
{
    if (configured < 1 || configured > static_cast<int>(kProviderFrames))
        return static_cast<unsigned int>(kDefaultFrames);
    return static_cast<unsigned int>(configured);
}

// What the game is told. `providerEffectiveMax` is XeMfgLoader::EffectiveMax(...): 1 after a failed or rolled-back
// patch, the native value before the patch, the provider ceiling after it. The user's maximum only ever lowers it.
constexpr unsigned int GameFacingMax(unsigned int providerEffectiveMax, int configured, bool sourceIsGame)
{
    if (!sourceIsGame)
        return providerEffectiveMax;
    return std::min(providerEffectiveMax, ConfiguredMax(configured));
}

// The count passed to XeFG for a game request. 0 (DLSS-G eOff) stays 0; a request at or below the maximum is unchanged.
constexpr uint32_t ClampRequest(uint32_t requested, unsigned int gameFacingMax)
{
    if (requested == 0)
        return 0;
    return std::min(requested, static_cast<uint32_t>(std::max(1u, gameFacingMax)));
}

// Menu slider with Source=Game: it only sets the maximum. It never calls XeMfgLoader::SetMaxGeneratedFrames (a lowered
// provider ceiling makes later swapchains refuse a higher count) and never raises the running count: the game picks it.
// Returns the count to queue to bring a running count down to the new maximum, or 0 for nothing to queue.
constexpr uint32_t CountToQueueOnNewMax(int runningCount, unsigned int gameFacingMax)
{
    if (gameFacingMax < 1 || runningCount <= static_cast<int>(gameFacingMax))
        return 0;
    return gameFacingMax;
}

} // namespace XeMfgGameCeiling
