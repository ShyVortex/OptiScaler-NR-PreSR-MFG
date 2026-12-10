#pragma once

// Dynamic MFG for XeMFG with Source=OptiScaler: picks the generated-frame count that reaches a target output FPS.
// Kept free of Windows headers so unit tests can include it directly.
//
// Input is XeFGPacing::RenderTimeMs(): the base frame time with XeFG's and OptiScaler's pacing waits removed
// (XeFGPacingPolicy::PureRenderNs). It includes the GPU cost of the generated frames, so the count it gives already
// accounts for the lower base rate more frames cost.
//
// Rules:
// - The fewest frames n in [1, max] with (n + 1) * baseFps >= target. Never Off (0): with no generated frame there is
//   no render-time sample, and Off is the user's own choice (XeMfgOffPolicy.h).
// - Hysteresis: step up when the output is under target by more than HysteresisFraction, step down only when the
//   smaller count still clears target by that margin. One step per decision.
// - Cooldown after every change, so the 15-sample pacing median holds samples of the new count.
// - Under an OptiScaler FPS cap the measured time includes the cap's own wait, so headroom for fewer frames cannot be
//   measured. There a step down is a probe: kept if the output still reaches target, else undone, and the next probe
//   waits twice as long (up to MaxProbeDelayMs).
// - A lower ceiling (the multiplier slider) applies at once.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace XeMfgDynamicPolicy
{
constexpr int MinFrames = 1;
constexpr int MaxFrames = 5;
constexpr double HysteresisFraction = 0.05;
constexpr int64_t DecisionIntervalMs = 500;
constexpr int64_t CooldownMs = 1000;
constexpr int64_t FirstProbeDelayMs = 5000;
constexpr int64_t MaxProbeDelayMs = 60000;
constexpr double FallbackRefreshHz = 60.0;
constexpr double MaxTargetFps = 1000.0;

// Target output FPS: the setting, else the display refresh rate; never above an OptiScaler FPS cap.
constexpr double EffectiveTarget(double settingFps, double capFps, double refreshHz)
{
    double target = settingFps > 0.0 ? settingFps : (refreshHz > 1.0 ? refreshHz : FallbackRefreshHz);
    if (capFps > 0.0 && capFps < target)
        target = capFps;
    return std::min(target, MaxTargetFps);
}

// Fewest frames reaching target at this base frame time (no hysteresis).
inline int FramesForTarget(double targetFps, double renderMs, int maxFrames)
{
    maxFrames = std::clamp(maxFrames, MinFrames, MaxFrames);
    if (!(targetFps > 0.0) || !(renderMs > 0.0))
        return maxFrames;

    const double needed = std::ceil(targetFps * renderMs / 1000.0 - 1e-9) - 1.0;
    return std::clamp(static_cast<int>(needed), MinFrames, maxFrames);
}

inline double OutputFps(int frames, double renderMs) { return renderMs > 0.0 ? (frames + 1) * 1000.0 / renderMs : 0.0; }

struct Inputs
{
    int64_t nowMs = 0;
    bool active = false;   // XeFG generating (not off, paused or in passthrough)
    double renderMs = 0.0; // XeFGPacing::RenderTimeMs(), 0 = no sample yet
    double targetFps = 0.0;
    bool capped = false; // an OptiScaler FPS cap is in effect
    int current = 0;     // frames XeFG generates now
    int maxFrames = 3;   // ceiling from the multiplier slider
};

class Controller
{
  public:
    // Returns the count to apply, or 0 to keep the current one.
    int Update(const Inputs& in)
    {
        const int maxFrames = std::clamp(in.maxFrames, MinFrames, MaxFrames);

        if (!in.active || in.current <= 0)
        {
            Reset();
            return 0;
        }

        if (in.current > maxFrames)
            return Changed(in.nowMs, maxFrames, false);

        if (_started == 0)
        {
            _started = in.nowMs;
            _lastDecision = in.nowMs;
            _lastChange = in.nowMs;
            _stableSince = in.nowMs;
            return 0;
        }

        if (in.nowMs - _lastChange < CooldownMs || in.nowMs - _lastDecision < DecisionIntervalMs)
            return 0;
        _lastDecision = in.nowMs;

        if (!(in.renderMs > 0.0) || !(in.targetFps > 0.0))
            return 0;

        const double output = OutputFps(in.current, in.renderMs);
        const double low = in.targetFps * (1.0 - HysteresisFraction);
        const double high = in.targetFps * (1.0 + HysteresisFraction);

        // A probe settles at its first decision after the cooldown.
        if (_probing)
        {
            _probing = false;
            if (output < low && in.current < maxFrames)
            {
                _probeDelayMs = std::min(_probeDelayMs * 2, MaxProbeDelayMs);
                return Changed(in.nowMs, in.current + 1, false);
            }
            _probeDelayMs = FirstProbeDelayMs;
        }

        if (output < low && in.current < maxFrames)
            return Changed(in.nowMs, in.current + 1, false);

        if (in.current > MinFrames && OutputFps(in.current - 1, in.renderMs) >= high)
            return Changed(in.nowMs, in.current - 1, false);

        if (in.capped && in.current > MinFrames && output >= low && in.nowMs - _stableSince >= _probeDelayMs)
            return Changed(in.nowMs, in.current - 1, true);

        return 0;
    }

    void Reset()
    {
        _started = 0;
        _lastDecision = 0;
        _lastChange = 0;
        _stableSince = 0;
        _probing = false;
        _probeDelayMs = FirstProbeDelayMs;
    }

    bool Probing() const { return _probing; }
    int64_t ProbeDelayMs() const { return _probeDelayMs; }

  private:
    int Changed(int64_t nowMs, int frames, bool probe)
    {
        _lastChange = nowMs;
        _lastDecision = nowMs;
        _stableSince = nowMs;
        _probing = probe;
        if (_started == 0)
            _started = nowMs;
        return std::clamp(frames, MinFrames, MaxFrames);
    }

    int64_t _started = 0;
    int64_t _lastDecision = 0;
    int64_t _lastChange = 0;
    int64_t _stableSince = 0;
    bool _probing = false;
    int64_t _probeDelayMs = FirstProbeDelayMs;
};
} // namespace XeMfgDynamicPolicy
