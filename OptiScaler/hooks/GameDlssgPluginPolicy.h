#pragma once

// Who answers the game's slDLSSGGetState / slDLSSGSetOptions calls.
//
// With DLSS-G as OptiScaler's FG input or output, hkslInit removes the DLSS-G feature from the game's Streamline.
// Streamline still loads sl.dlss_g once, asks it for slOnPluginLoad and slIsSupported, then drops it with FreeLibrary
// ("Ignoring plugin 'sl.dlss_g'"). OptiScaler's slGetPluginFunction hook stores the plugin's functions during those
// queries, so the stored pointers are not null and must still never be called: the plugin is unloaded, or was never
// started. The Last of Us Part II calls slDLSSGGetState right after slSetD3DDevice and crashed at every launch with the
// RTX 20/30 unlocker in Internal mode (FG-AMPERE-INTERNAL-AUTO-CONFIG.md section 7).
//
// XeMFG with Source=OptiScaler owns the generated frames in the same way. With the game's sl.dlss_g left in place, the
// game's per-frame "DLSS-G off" call switched XeFG to passthrough (present status -14, no generated frames), and
// turning DLSS FG on in the game put two frame generators on one swapchain and crashed (same doc, section 8).
//
// `ownsOutput` below is OwnsOutput(). Kept free of Windows and Streamline headers so the unit test can run it.
namespace GameDlssgPluginPolicy
{
// OptiScaler generates the frames itself: its own DLSS-G output, or XeMFG. XeMFG needs D3D, so it never owns a Vulkan
// game's output. Outside hkslInit, `xeMfgMayOwn` also needs the latch: XeMFG switched on in the menu during a session
// must not cut off a plugin the game's Streamline still runs.
constexpr bool OwnsOutput(bool outputIsDlssg, bool outputIsXeFG, bool xeMfgSession, bool xeMfgMayOwn)
{
    return outputIsDlssg || (outputIsXeFG && xeMfgSession && xeMfgMayOwn);
}

// True when hkslInit removes DLSS-G from the game's Streamline.
constexpr bool RemovedFromGame(bool inputIsDlssg, bool ownsOutput) { return inputIsDlssg || ownsOutput; }

// True when the stored plugin functions may be called. removedAtInit is latched by hkslInit: the menu can change the
// active FG input and output later, which does not bring the plugin back.
constexpr bool MayCallPlugin(bool hasFunction, bool removedAtInit, bool inputIsDlssg, bool ownsOutput)
{
    return hasFunction && !removedAtInit && !RemovedFromGame(inputIsDlssg, ownsOutput);
}

// True when OptiScaler generates the frames without the game's DLSS-G as input: what the game asks for must not change
// OptiScaler's frame count, mode or reported maximum, and the game is told DLSS-G is not supported.
constexpr bool GameHasNoSay(bool inputIsDlssg, bool ownsOutput) { return !inputIsDlssg && ownsOutput; }
} // namespace GameDlssgPluginPolicy
