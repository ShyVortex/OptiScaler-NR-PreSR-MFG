#pragma once

// Why XeMFG is not running this session. Kept free of Windows headers so unit tests can include it directly.
//
// XeMfgLoader::EnabledForSession() turns XeMFG off whenever External FG, the RTX 40 unlocker or the RTX 20/30 unlocker
// is on (rule §1 / §8: those always win over XeMFG). This header only names that reason for the log and the menu; it
// never decides which feature runs. See docs/issues/FG/FG-XEMFG-OFF-REASON-REPORTING.md.

namespace XeMfgSessionPolicy
{
enum class OffReason
{
    None,           // XeMFG runs this session
    NotEnabled,     // [XeMFG] UnlockMFG is off
    ExternalFg,     // [FrameGen] External is on
    Rtx40Unlocker,  // the RTX 40 DLSS MFG unlocker is on
    Rtx2030Unlocker // the RTX 20/30 DLSS MFG unlocker is on
};

// Same inputs as XeMfgLoader::EnabledForSession(); None exactly when that returns true. The order matches the help
// markers of the XeMFG menu section: External, then RTX 40, then RTX 20/30.
constexpr OffReason OffReasonFor(bool xeUnlock, bool externalFg, bool adaUnlock, bool ampereUnlock)
{
    if (!xeUnlock)
        return OffReason::NotEnabled;
    if (externalFg)
        return OffReason::ExternalFg;
    if (adaUnlock)
        return OffReason::Rtx40Unlocker;
    if (ampereUnlock)
        return OffReason::Rtx2030Unlocker;
    return OffReason::None;
}

// XeMFG is switched on in the settings but something else keeps it off.
constexpr bool IsBlocked(OffReason reason)
{
    return reason == OffReason::ExternalFg || reason == OffReason::Rtx40Unlocker ||
           reason == OffReason::Rtx2030Unlocker;
}

constexpr const char* LogText(OffReason reason)
{
    switch (reason)
    {
    case OffReason::None:
        return "XeMFG unlock: enabled for this session";
    case OffReason::NotEnabled:
        return "XeMFG unlock: disabled in configuration";
    case OffReason::ExternalFg:
        return "XeMFG unlock: off this session, External FG is on ([FrameGen] External)";
    case OffReason::Rtx40Unlocker:
        return "XeMFG unlock: off this session, the RTX 40 DLSS MFG unlocker is on ([DLSSG] MfgUnlock)";
    case OffReason::Rtx2030Unlocker:
        return "XeMFG unlock: off this session, the RTX 20/30 DLSS MFG unlocker is on ([DLSSG] MfgUnlock)";
    }
    return "XeMFG unlock: disabled in configuration";
}

// Amber line in the XeMFG menu section; only for blocked reasons.
constexpr const char* MenuText(OffReason reason)
{
    switch (reason)
    {
    case OffReason::ExternalFg:
        return "XeMFG is off this session: External frame generation is selected. Turn External off, Save Settings "
               "and restart.";
    case OffReason::Rtx40Unlocker:
        return "XeMFG is off this session: the RTX 40 DLSS MFG unlocker is active. Turn it off in the DLSS "
               "Multi-Frame Generation (MFG) section, Save Settings and restart.";
    case OffReason::Rtx2030Unlocker:
        return "XeMFG is off this session: the RTX 20/30 DLSS MFG unlocker is active. Turn it off in the DLSS "
               "Multi-Frame Generation (MFG) section, Save Settings and restart.";
    default:
        return "";
    }
}
} // namespace XeMfgSessionPolicy
