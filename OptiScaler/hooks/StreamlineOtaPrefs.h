#pragma once

// [NvApi] DisableOTA (default off). NVIDIA's driver keeps newer copies of the Streamline plugins it downloads by
// itself (ProgramData\NVIDIA\NGX\models). With eAllowOTA / eLoadDownloadedPlugins Streamline loads both the game's
// and NVIDIA's copy of a plugin and unloads one of them under OptiScaler's hooks; the unhook that follows fails
// ("Failed to unhook DLSS: 1E7") and the game can crash at start (Cyberpunk 2077 2.5, about one launch in three).
// Upstream wilsjo2 ec200669 / a8a7a950 (from optiscaler/OptiScaler DisableOTA); FG-STREAMLINE-DISABLE-OTA.md.
//
// Applied only in the full slInit hook. The External-FG log-only hooks never call it: there OptiScaler changes only
// Streamline's log fields (architecture rule 4). Kept free of Streamline headers so the unit test can run it.
namespace StreamlineOtaPrefs
{
template <typename Prefs, typename Flag>
inline void ApplyDisableOta(Prefs& prefs, bool disableOta, Flag allowOta, Flag loadDownloadedPlugins)
{
    if (disableOta)
        prefs.flags &= ~(allowOta | loadDownloadedPlugins);
}
} // namespace StreamlineOtaPrefs
