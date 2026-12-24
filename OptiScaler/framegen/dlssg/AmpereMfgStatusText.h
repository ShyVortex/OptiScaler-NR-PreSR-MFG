#pragma once

#include "AmpereMfgLoader.h"
#include "AmpereMfgSdli043.h"

#include <string>

// Plain-language status for the RTX 20/30 MFG unlocker section. Users read the old "Live: n/a" as the unlocker not
// running; live control is only the SilyNoMeta command API (see FG-AMPERE-MFG-SDLI1995-040-DETECTION-FIX.md), so
// the headline says whether the unlocker runs and the second line says where the multiplier is changed.
namespace AmpereMfgStatusText
{
enum class Headline
{
    Running,
    NotRunning,
    Starting
};

inline bool GameRuntimeRefused(const AmpereMfgLoader::Status& status);

inline Headline ResolveHeadline(const AmpereMfgLoader::Status& status)
{
    if (!status.ErrorMessage.empty() || GameRuntimeRefused(status))
        return Headline::NotRunning;
    return status.DllLoaded ? Headline::Running : Headline::Starting;
}

inline std::string ModName(const AmpereMfgLoader::Status& status)
{
    return status.ModName.empty() ? "sdli1995" : status.ModName;
}

inline std::string HeadlineText(const AmpereMfgLoader::Status& status)
{
    switch (ResolveHeadline(status))
    {
    case Headline::Running:
        return "RTX 20/30 frame generation unlock: running (" + ModName(status) + ")";
    case Headline::NotRunning:
        if (status.ErrorMessage.empty())
            return "RTX 20/30 frame generation unlock: not running for this game: it ships DLSS-G " +
                   status.GameDlssgVersion + " (older than 310.x), which " + ModName(status) + " does not take over.";
        return "RTX 20/30 frame generation unlock: not running: " + status.ErrorMessage;
    default:
        return "RTX 20/30 frame generation unlock: starting...";
    }
}

// ImGui may break a wrapped line after '.' or '-', which split "v0.4.3-bugfix2" in the running headline. When the
// headline does not fit the status width, the menu breaks it before the "(mod version)" part instead, so the version
// stays on one line. Other text is returned unchanged.
inline std::string BreakBeforeModName(const std::string& headline)
{
    const size_t pos = headline.rfind(" (");
    if (pos == std::string::npos || headline.empty() || headline.back() != ')')
        return headline;
    return headline.substr(0, pos) + "\n" + headline.substr(pos + 1);
}

inline const char* MultiplierText(const AmpereMfgLoader::Status& status)
{
    return status.LiveControlSupported
               ? "Multiplier: set in the game's menu or live from OptiScaler (Dynamic MFG available)."
               : "Multiplier: set in the game's graphics menu. Ceiling changes need Save Settings + restart.";
}

inline const char* LiveControlText(const AmpereMfgLoader::Status& status)
{
    if (status.LiveControlActive)
        return "active";
    return status.LiveControlSupported ? "ready" : "not supported by this mod";
}

// The mod needs an R580 driver (hard since sdli1995 0.4.1: below it frame generation is refused, no PTX fallback).
// Windows only: under Wine/Proton dxvk-nvapi reports Linux driver numbers; an unknown version (0) says nothing.
inline constexpr uint32_t MinimumDriver = 58000; // NVAPI encoding: 580.00

inline bool DriverBelowFloor(bool onWine, uint32_t driverVersion)
{
    return !onWine && driverVersion != 0 && driverVersion < MinimumDriver;
}

inline std::string DriverFloorText(uint32_t driverVersion)
{
    const uint32_t minor = driverVersion % 100;
    const std::string version = std::to_string(driverVersion / 100) + (minor < 10 ? ".0" : ".") + std::to_string(minor);
    return "NVIDIA driver " + version +
           " is too old: this unlocker needs driver 580 or newer and refuses frame generation below it.";
}

inline constexpr const char* HardwareBilinearLabel = "Hardware Bilinear (0.3.x / 0.4.0 only)##sm86";

// Numeric dotted comparison of versions the mod states ("0.4.1", "0.3.5-5"); a -suffix does not affect ordering.
// Returns <0, 0 or >0.
inline int CompareModVersion(const std::string& a, const std::string& b)
{
    size_t i = 0;
    size_t j = 0;
    while (true)
    {
        const auto part = [](const std::string& s, size_t& pos) -> long
        {
            if (pos >= s.size() || s[pos] == '-')
                return 0;
            long value = 0;
            while (pos < s.size() && s[pos] >= '0' && s[pos] <= '9')
                value = value * 10 + (s[pos++] - '0');
            if (pos < s.size() && s[pos] == '.')
                ++pos;
            return value;
        };
        const bool aDone = i >= a.size() || a[i] == '-';
        const bool bDone = j >= b.size() || b[j] == '-';
        if (aDone && bDone)
            return 0;
        const long x = part(a, i);
        const long y = part(b, j);
        if (x != y)
            return x < y ? -1 : 1;
    }
}

inline bool IsDlssgSm86OpenSource(const AmpereMfgLoader::Status& status)
{
    return status.Variant == AmpereMfgLoader::ModVariant::DlssgSm86OpenSource;
}

// sdli1995 and the open-source reconstruction share the 0.4.x ABI, but keep distinct ModVariants for identity and
// reports. Feature gates below explicitly accept both variants instead of treating the reconstruction as sdli1995.
inline bool IsSdli1995Family(const AmpereMfgLoader::Status& status)
{
    return AmpereMfgLoader::IsSdli1995Family(status.Variant);
}

// sdli1995 0.4.1 removed [Compatibility] HardwareBilinear (and runs [DLSSG] Preset=Auto as A). Only a build that
// states 0.4.1 or newer is known to ignore it; 0.4.0 and older state no version and still read it.
inline bool IsSdli1995AtLeast041(const AmpereMfgLoader::Status& status)
{
    return IsSdli1995Family(status) && !status.ModVersion.empty() && CompareModVersion(status.ModVersion, "0.4.1") >= 0;
}

// sdli1995 0.4.3 added [DLSSG] Mode, the SR / RR acceleration modes and [Debug] DebugHud / ToggleOfficialKey
// (AmpereMfgSdli043.h). Older builds reject the new values, so only a build that states 0.4.3+ is given them.
// The open-source reconstruction implements the same 0.4.3-compatible ABI and is gated on its own ModVariant.
inline bool IsSdli1995AtLeast043(const AmpereMfgLoader::Status& status)
{
    return IsSdli1995Family(status) && !status.ModVersion.empty() && CompareModVersion(status.ModVersion, "0.4.3") >= 0;
}

// Why the 0.4.3-only controls (FG kernel mode, debug HUD, toggle key) cannot be used, or nullptr when they can.
inline const char* Sdli043ControlsUnavailableReason(const AmpereMfgLoader::Status& status)
{
    if (!status.DllFound)
        return "The RTX 20/30 unlocker (dlssg_sm86) was not found.";
    if (!IsSdli1995AtLeast043(status))
        return "Needs a dlssg_sm86 0.4.3-compatible build (sdli1995 0.4.3+ or the open-source reconstruction).";
    return nullptr;
}

// Why the SR (rr = false) or RR (rr = true) acceleration control cannot be used, or nullptr when it can. The mod's
// own GPU check (RTX 20/30, driver 580+ for RR) runs in the game and is not known here.
inline const char* AccelerationUnavailableReason(const AmpereMfgLoader::Status& status, bool rr)
{
    if (const char* reason = Sdli043ControlsUnavailableReason(status))
        return reason;
    if (rr && !status.RrFilesFound)
        return "Needs the SR/RR add-on: OptiScaler\\dlssg_sm86\\dlssg_sm86\\rr\\ is missing.";
    if (!rr && !status.SrFilesFound)
        return "Needs the SR/RR add-on: OptiScaler\\dlssg_sm86\\dlssg_sm86\\sr\\ is missing.";
    return nullptr;
}

// True while the loaded mod will run its SR (rr = false) or RR (rr = true) route: it then pins its own preset (M / L
// for SR on the modes it accelerates, F for RR), so OptiScaler's DLSS / DLSS-D preset override has no effect there.
inline bool ModPinsDlssPreset(const AmpereMfgLoader::Status& status, const std::string& configuredMode, bool rr)
{
    if (!status.DllLoaded || AccelerationUnavailableReason(status, rr) != nullptr)
        return false;
    const std::string mode =
        rr ? AmpereMfgSdli043::NormalizeRrMode(configuredMode) : AmpereMfgSdli043::NormalizeSrMode(configuredMode);
    return mode != "Off";
}

// [DLSSG] Mode picks between the mod's accelerated FG kernels, so it only matters while [DLSSG] Optimized is 1-3.
// Optimized=0 is the mod's "stock" tier: NVIDIA's own kernels, none of the mod's (section 7.4 of the 0.4.3 doc).
inline bool FgKernelModeApplies(int optimized) { return AmpereMfgLoader::ValidOptimized(optimized) >= 1; }

// The number of a "-bugfixN" suffix ("0.4.3-bugfix2" -> 2, "0.4.3-bugfix" -> 1); 0 without one or for any other
// suffix ("0.3.5-5"). CompareModVersion ignores suffixes, so a fix shipped in a bugfix release is told apart here.
inline int ModBugfixNumber(const std::string& version)
{
    constexpr const char* tag = "-bugfix";
    const size_t pos = version.find(tag);
    if (pos == std::string::npos)
        return 0;
    size_t i = pos + std::char_traits<char>::length(tag);
    if (i == version.size())
        return 1;
    int number = 0;
    for (; i < version.size(); ++i)
    {
        if (version[i] < '0' || version[i] > '9' || number > 9999)
            return 0;
        number = number * 10 + (version[i] - '0');
    }
    return number;
}

// sdli1995 0.4.3-bugfix2 fixed the first-start stall below (verified in-game, TLOU2 on Windows, section 8 of the
// 0.4.3 doc). 0.4.3-bugfix is not known to have it and keeps the warning. The open-source reconstruction implements
// the fixed 0.4.3-bugfix2 backend/ABI and is gated explicitly on its own ModVariant/version.
inline bool FgKernelStallFixed(const AmpereMfgLoader::Status& status)
{
    if (!IsSdli1995Family(status) || status.ModVersion.empty())
        return false;
    const int order = CompareModVersion(status.ModVersion, "0.4.3");
    return order > 0 || (order == 0 && ModBugfixNumber(status.ModVersion) >= 2);
}

// sdli1995 0.4.3's Performance FG kernels fail one launch of the mod's accelerated
// Kernel_DownsampleRGBAndEstimateUIFused on the first DLSS-G feature of a game session: DLSS-G returns 0xBAD00002 and
// the game freezes or shows black for 20-35 s, then recovers. Reproduced with the mod alone, without OptiScaler
// (section 7.3), with Optimized 1 and 2; Optimized 0 never runs that kernel (section 7.4). OptiScaler can only warn.
// The version is the proxy's (dlssg_sm86.dll); the fix itself is in the mod's backend, which ships with it.
inline bool FgKernelModeStallsFirstStart(const AmpereMfgLoader::Status& status, const std::string& configuredMode,
                                         int optimized)
{
    return !FgKernelStallFixed(status) && FgKernelModeApplies(optimized) &&
           AmpereMfgSdli043::NormalizeFgKernelMode(configuredMode) == "Performance";
}

inline constexpr const char* FgKernelFirstStartStallText =
    "Performance: the first DLSS FG start of each game session can freeze the game or show black for 20-35 s, then "
    "it recovers. This is the mod's own behaviour (it also happens without OptiScaler), fixed in sdli1995 "
    "0.4.3-bugfix2. Quality does not do it; Optimized Kernels 0 does not either, but turns off all of the mod's "
    "acceleration.";

inline constexpr const char* FgKernelModeIgnoredText =
    "FG Kernel Mode has no effect with Optimized Kernels 0 (stock kernels). Your choice is kept.";

inline bool HardwareBilinearHonoured(const AmpereMfgLoader::Status& status) { return !IsSdli1995AtLeast041(status); }

// 0.4.1 removed [DLSSG] Preset=Auto and runs it as A; the stored value stays "Auto" for builds that still honour it.
inline bool PresetAutoRunsAsA(const AmpereMfgLoader::Status& status) { return IsSdli1995AtLeast041(status); }

// sdli1995 0.4.1+ forwards a pre-310 game runtime unchanged, so the game asks for DLSS-G and NVIDIA's runtime
// refuses RTX 20/30 (DLSS Unlocked #61, FG-REMNANT2-GENERATION-A-DLSSG.md).
inline bool GameRuntimeRefused(const AmpereMfgLoader::Status& status)
{
    return status.DllLoaded && status.GameDlssgGenerationA && IsSdli1995AtLeast041(status);
}

inline constexpr const char* GameRuntimeAlternativesText =
    "Update the game's nvngx_dlssg.dll to 310.x (for example with DLSS Swapper) and restart, or turn this unlock off "
    "and use XeMFG (Input Source: Game) or OptiFG.";

inline const char* PresetAutoLabel(const AmpereMfgLoader::Status& status)
{
    return PresetAutoRunsAsA(status) ? "Auto (runs as A in this build)" : "Auto (Game / Profile default)";
}

inline constexpr const char* HardwareBilinearIgnoredText =
    "dlssg_sm86 0.4.1 and newer no longer read this setting, so it is locked for this build.\n"
    "Your saved value is kept and applies again with builds that still read it.";

// Technical fields for bug reports, shown in the headline's help marker.
inline std::string DetailsText(const AmpereMfgLoader::Status& status, const std::string& router)
{
    return "Mod: " + ModName(status) + "\nDLL: " + (status.DllFound ? "found" : "missing") + "\nRouter: " + router +
           "\nINI: " + (status.IniWritten ? "written" : "not written") +
           "\nLoaded: " + (status.DllLoaded ? "yes" : "no") + "\nLive control: " + LiveControlText(status) +
           "\nGame DLSS-G: " +
           (status.GameDlssgPath.empty()      ? std::string("not seen yet")
            : status.GameDlssgVersion.empty() ? std::string("version unknown")
                                              : status.GameDlssgVersion);
}
} // namespace AmpereMfgStatusText
