#pragma once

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

inline constexpr const char* kOutputIgnoredMessage =
    "FGInput=nvngxfg ignores FGOutput.\n"
    "The game's own DLSS-G runs, with FGNvngxReplacement in place of NVIDIA's.\n"
    "Set FGOutput=auto, or use FGInput=dlssg / upscaler for OptiScaler's FG output.";
} // namespace NvngxFgConfigPolicy
