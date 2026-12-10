#pragma once

// "Off" position of the XeMFG multiplier slider with Source=OptiScaler. Kept free of Windows headers so unit tests can
// include it directly.
//
// Off turns OptiScaler's FG off through FGEnabled, the live on/off path of upscaler-fed FG: EvaluateState then
// deactivates XeFG and resets the hudless capture. The count-0 "warm passthrough" of XeFG_Dx12 is not used here: it
// was made for Streamline eOff, and on Upscaler input EvaluateState re-activates an inactive XeFG every frame.
// Off lasts for the session only: the saved MaxInterpolatedFrames keeps the last count (1..5).

#include <algorithm>

namespace XeMfgOffPolicy
{
constexpr int Off = 0;
constexpr int MinFrames = 1;
constexpr int MaxFrames = 5;
constexpr int DefaultFrames = 3;

constexpr int ClampFrames(int frames) { return (frames < MinFrames || frames > MaxFrames) ? DefaultFrames : frames; }

// `ownsOnOff` is true only while XeMFG runs this session with Source=OptiScaler: with Source=Game the game's own
// setting turns FG on and off, and before a restart FGEnabled is not XeMFG's yet.
constexpr int SliderMin(bool ownsOnOff) { return ownsOnOff ? Off : MinFrames; }

// Slider position for the current state.
constexpr int SliderValue(bool ownsOnOff, bool fgEnabled, int savedFrames)
{
    if (ownsOnOff && !fgEnabled)
        return Off;

    return ClampFrames(savedFrames);
}

struct Change
{
    bool fgEnabled = true;     // volatile FGEnabled (never saved)
    int savedFrames = 3;       // XeMfgMaxFrames / FGXeFGInterpolationCount (1..5)
    bool requestCount = false; // queue RequestInterpolatedFrameCount(savedFrames) on the live FG feature
    bool setCeiling = false;   // XeMfgLoader::SetMaxGeneratedFrames(savedFrames)
};

// What a slider move does. Off never touches the saved count, the ceiling patch or the frame count: it only turns FG
// off. Leaving Off turns FG on and queues the count, so XeFG resumes at the chosen multiplier.
constexpr Change OnSliderChange(bool ownsOnOff, int newValue, int savedFrames)
{
    Change change;

    if (ownsOnOff && newValue <= Off)
    {
        change.fgEnabled = false;
        change.savedFrames = ClampFrames(savedFrames);
        return change;
    }

    change.fgEnabled = true;
    change.savedFrames = std::clamp(newValue, MinFrames, MaxFrames);
    change.requestCount = true;
    change.setCeiling = true;
    return change;
}
} // namespace XeMfgOffPolicy
