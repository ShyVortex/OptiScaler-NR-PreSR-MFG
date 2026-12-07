#pragma once
#include <Config.h>
#include "DlssNr_ModelParameters.h"
#include <algorithm>
#include <cmath>

namespace DlssNr::Profiles
{
inline ModelSettings PassSettings(const Config& cfg, unsigned int pass)
{
    ModelSettings result { cfg.DlssNrPreset.value_or_default(),
                           cfg.DlssNrStyle.value_or_default(),
                           cfg.DlssNrIntensity.value_or_default(),
                           cfg.DlssNrLocalStructure.value_or_default(),
                           pass == 0 ? cfg.DlssNrLocalTone.value_or_default() : 0.0f,
                           cfg.DlssNrSkinStructure.value_or_default(),
                           cfg.DlssNrAutoMask.value_or_default() };
    if (pass > 0 && pass <= std::size(cfg.DlssNrPassOverrides))
    {
        const auto& extra = cfg.DlssNrPassOverrides[pass - 1];
        result.preset = extra.preset.value_or(result.preset);
        result.style = extra.style.value_or(result.style);
        result.intensity = extra.intensity.value_or(result.intensity);
        result.localStructure = extra.structure.value_or(result.localStructure);
        result.localTone = extra.tone.value_or(result.localTone);
        result.skinStructure = extra.skin.value_or(result.skinStructure);
        result.autoMask = extra.autoMask.value_or(result.autoMask);
    }
    result.preset = std::min(result.preset, 3u);
    result.style = std::min(result.style, 2u);
    const auto bounded = [](float value, float fallback, float minimum)
    { return std::isfinite(value) ? std::clamp(value, minimum, 2.0f) : fallback; };
    result.intensity = bounded(result.intensity, 1.0f, 0.0f);
    result.localStructure = bounded(result.localStructure, 1.0f, 0.0f);
    result.localTone = bounded(result.localTone, pass == 0 ? 1.0f : 0.0f, 0.0f);
    result.skinStructure = bounded(result.skinStructure, -1.0f, -1.0f);
    return result;
}

// A re-applying pass skips the model and repeats the last model pass's change; pass 1 always runs it.
inline bool PassReapplies(const Config& cfg, unsigned int pass)
{
    return pass > 0 && pass <= std::size(cfg.DlssNrPassOverrides) &&
           cfg.DlssNrPassOverrides[pass - 1].reapply.value_or(false);
}

inline float ReapplyGain(const Config& cfg)
{
    const float gain = cfg.DlssNrReapplyGain.value_or_default();
    return std::isfinite(gain) ? std::clamp(gain, 0.0f, 2.0f) : 0.81f;
}

// Consecutive re-applying passes from `pass` (inclusive) up to `end` (exclusive).
inline unsigned int ReapplyRun(const Config& cfg, unsigned int pass, unsigned int end)
{
    unsigned int run = 0;
    while (pass + run < end && PassReapplies(cfg, pass + run))
        ++run;
    return run;
}
} // namespace DlssNr::Profiles
