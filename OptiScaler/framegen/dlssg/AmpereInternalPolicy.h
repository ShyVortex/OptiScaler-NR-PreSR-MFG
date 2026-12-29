#pragma once

// Internal mode of the RTX 20/30 DLSS MFG unlocker ([DLSSG] AmpereMfgMode=Internal) sets up OptiScaler's FG pipeline by
// itself. These are its rules, shared by startup (dllmain.cpp) and the menu. Kept free of Windows, Config and State
// headers so unit tests can include it directly; the FG enums are template parameters for the same reason.
//
// Startup sets the pipeline as volatile values: they apply to this session and are never saved, so leaving Internal
// brings the user's own FG settings back.

#include <optional>

namespace AmpereInternalPolicy
{
enum class InputSource
{
    Automatic,     // nothing usable saved: upscaler
    Custom,        // the user's own FGInput
    XeMfgLeftover, // saved by the XeMFG menu, not chosen for Internal: upscaler
    NvngxIgnored   // nvngxfg excludes DLSS-G output: upscaler, with a log warning
};

template <class Input> struct ResolvedInput
{
    Input input;
    InputSource source;
};

// `savedInput` / `savedOutput` are the INI values (value_for_config), never the session's volatile ones.
template <class Input, class Output>
constexpr ResolvedInput<Input> ResolveInput(std::optional<Input> savedInput, std::optional<Output> savedOutput)
{
    if (!savedInput.has_value())
        return { Input::Upscaler, InputSource::Automatic };

    switch (*savedInput)
    {
    case Input::NvngxFG:
        return { Input::Upscaler, InputSource::NvngxIgnored };

    case Input::DLSSG:
    case Input::FSRFG:
    case Input::FSRFG30:
        // The XeMFG menu saves FGInput=dlssg with FGOutput=xefg.
        if (savedOutput.has_value() && *savedOutput == Output::XeFG)
            return { Input::Upscaler, InputSource::XeMfgLeftover };
        return { *savedInput, InputSource::Custom };

    default:
        return { Input::Upscaler, InputSource::Automatic };
    }
}

// The legacy FG Input / Output / Nvngx selection does nothing while Internal runs or is chosen for the next start. It
// comes back once the unlocker is switched off in the settings, so the next setup can be chosen before the restart.
constexpr bool HideLegacySelection(bool sessionInternal, bool configuredUnlocker, bool configuredInternal)
{
    return configuredUnlocker && (sessionInternal || configuredInternal);
}

// External mode saves [FrameGen] External=true. Clear it when the unlocker is switched off or set to Internal:
// otherwise Internal corrects it on every start and XeMFG stays locked. A value the user had set before enabling the
// unlocker can't be told apart and is cleared too.
constexpr bool ClearsExternal(bool hadUnlocker, bool hasUnlocker, bool nowInternal)
{
    return hadUnlocker && (!hasUnlocker || nowInternal);
}

// Older Internal setups needed FGOutput=dlssg in the INI. Without the unlocker, RTX 20/30 can't run real DLSS-G, so
// that value is reset when no DLSS MFG unlocker is left. A replacement (Nukem's, Enabler, FFX) keeps working.
template <class Output, class Replacement>
constexpr bool ClearsDlssgOutput(bool hadUnlocker, bool anyUnlockerLeft, bool turingOrAmpere,
                                 std::optional<Output> savedOutput, std::optional<Replacement> savedReplacement)
{
    return hadUnlocker && !anyUnlockerLeft && turingOrAmpere && savedOutput.has_value() &&
           *savedOutput == Output::DLSSG && savedReplacement.value_or(Replacement::None) == Replacement::None;
}

// A custom input is never replaced automatically (menus, loading screens and FG off in the game also generate no
// frames): the menu offers the upscaler input instead.
constexpr bool OffersUpscalerInput(InputSource source, int generatedFrames)
{
    return source == InputSource::Custom && generatedFrames <= 0;
}
} // namespace AmpereInternalPolicy
