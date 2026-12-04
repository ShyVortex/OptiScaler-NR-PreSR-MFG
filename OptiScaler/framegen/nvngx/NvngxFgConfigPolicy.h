#pragma once

#include <cstddef>

// FGInput=nvngxfg replaces the game's own DLSS-G at the NGX level (feature 11 goes to the FGNvngxReplacement
// provider: Nukem's, Enabler, FFX or Combo). OptiScaler's own FG output is not used in that mode: DllMain sets the
// active FG output to NoFG. The menu already hides the output for "DLSSG via Nvngx", but a hand-edited INI that also
// sets FGOutput (for example FGOutput=dlssg with Nukem's) lost the output without a word.
// FG-NVNGXFG-OUTPUT-IGNORED-WARNING.md.
namespace NvngxFgConfigPolicy
{
// inputIsNvngx: the FG input in effect is nvngxfg. configuredOutputIsFg: the configured FG output is an FG output
// (anything but NoFG / unset).
constexpr bool OutputIgnored(bool inputIsNvngx, bool configuredOutputIsFg)
{
    return inputIsNvngx && configuredOutputIsFg;
}

// Config does not parse FGOutput while FGInput is nvngxfg, so it keeps the raw INI text and asks this whether it
// names an FG output (the values Config would map to FSRFG / XeFG / DLSSG; case is ignored, as in Config).
constexpr bool NamesFgOutput(const char* text)
{
    if (text == nullptr)
        return false;

    constexpr const char* names[] = { "fsrfg", "xefg", "dlssg" };
    for (const char* name : names)
    {
        size_t i = 0;
        while (name[i] != '\0' && text[i] != '\0' &&
               (text[i] == name[i] || (text[i] >= 'A' && text[i] <= 'Z' && text[i] - 'A' + 'a' == name[i])))
            ++i;

        if (name[i] == '\0' && text[i] == '\0')
            return true;
    }

    return false;
}

inline constexpr const char* kOutputIgnoredMessage =
    "FGInput=nvngxfg ignores FGOutput.\n"
    "The game's own DLSS-G runs, with FGNvngxReplacement in place of NVIDIA's.\n"
    "Set FGOutput=auto, or use FGInput=dlssg / upscaler for OptiScaler's FG output.";
} // namespace NvngxFgConfigPolicy
