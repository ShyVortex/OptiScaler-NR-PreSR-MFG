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
// Kept free of Windows and Streamline headers so the unit test can run it.
namespace GameDlssgPluginPolicy
{
// True when hkslInit removes DLSS-G from the game's Streamline.
constexpr bool RemovedFromGame(bool inputIsDlssg, bool outputIsDlssg) { return inputIsDlssg || outputIsDlssg; }

// True when the stored plugin functions may be called. removedAtInit is latched by hkslInit: the menu can change the
// active FG input and output later, which does not bring the plugin back.
constexpr bool MayCallPlugin(bool hasFunction, bool removedAtInit, bool inputIsDlssg, bool outputIsDlssg)
{
    return hasFunction && !removedAtInit && !RemovedFromGame(inputIsDlssg, outputIsDlssg);
}

// True when OptiScaler runs its own DLSS-G without the game's as input: what the game asks for must not change
// OptiScaler's frame count, mode or reported maximum.
constexpr bool GameHasNoSay(bool inputIsDlssg, bool outputIsDlssg) { return !inputIsDlssg && outputIsDlssg; }
} // namespace GameDlssgPluginPolicy
