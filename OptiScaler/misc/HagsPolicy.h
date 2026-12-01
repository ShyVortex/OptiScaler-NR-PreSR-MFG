#pragma once

// Windows Hardware-Accelerated GPU Scheduling (HAGS) and the DLSS FG / MFG unlocker (DLSS Unlocked #76).
//
// DLSS Frame Generation needs HAGS. With it off, a game can hide DLSS FG or crash when it is turned on, and
// OptiScaler's SpoofHAGS only changes what the game reads: it cannot turn HAGS on for the real DLSS-G runtime the
// unlockers use. So OptiScaler reads the real state at startup (getGpuInfo, through the D3DKMT trampoline so the
// spoof never hides it) and warns. Pure rules here; no Windows types.

#include <cstdint>

namespace HagsPolicy
{

enum class HagsState : uint32_t
{
    Unknown = 0,  // not read, no NVIDIA adapter, or the query failed
    On = 1,       // supported and enabled
    Off = 2,      // supported, turned off in Windows
    NotSupported, // the driver or Windows version does not offer it
};

// From KMTQAITYPE_WDDM_2_7_CAPS of the NVIDIA adapter. A failed query stays Unknown.
inline HagsState FromCaps(bool queried, bool hwSchSupported, bool hwSchEnabled)
{
    if (!queried)
        return HagsState::Unknown;

    if (hwSchEnabled)
        return HagsState::On;

    return hwSchSupported ? HagsState::Off : HagsState::NotSupported;
}

// Warn only on Windows (Wine has no HAGS and DLSS-G on Linux does not use it), only when the state is known to be
// off or unsupported, and only while a DLSS FG / MFG unlocker owns DLSS-G this session.
inline bool ShouldWarn(bool isRunningOnLinux, HagsState state, bool unlockerActive)
{
    if (isRunningOnLinux || !unlockerActive)
        return false;

    return state == HagsState::Off || state == HagsState::NotSupported;
}

inline const char* StateName(HagsState state)
{
    switch (state)
    {
    case HagsState::On:
        return "on";
    case HagsState::Off:
        return "off";
    case HagsState::NotSupported:
        return "not supported";
    default:
        return "unknown";
    }
}

// Shown in the log and in the "DLSS Multi-Frame Generation (MFG)" menu section.
inline const char* WarningText(HagsState state)
{
    if (state == HagsState::NotSupported)
        return "Hardware-accelerated GPU scheduling is not available on this system. DLSS Frame Generation needs "
               "it: the game may hide DLSS FG or crash when it is turned on. It needs Windows 10 2004 or newer and "
               "a current NVIDIA driver.";

    return "Hardware-accelerated GPU scheduling is off. DLSS Frame Generation needs it: the game may hide DLSS FG "
           "or crash when it is turned on. Turn it on in Windows Settings > System > Display > Graphics, then "
           "restart Windows.";
}

} // namespace HagsPolicy
