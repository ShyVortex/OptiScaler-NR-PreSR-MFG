#pragma once

#include <cstdint>
#include <format>
#include <string>
#include <vector>

// FPS limiter diagnostics (docs/issues/FG/FG-FPS-LIMIT-METHOD-PER-CASE.md, Task 2). Log only: it changes no present,
// no Reflex call and no limiter. Off unless [Framerate] LimiterDiagnostics=true.
//
// Every present level OptiScaler can see records here, per calling thread. Every 5 s one line per (level, thread)
// gives the call count, rate and the gap between calls, so a run shows which thread presents the generated frames,
// at which level, and at what rate.
namespace PresentDiagnostics
{
enum class Site : uint8_t
{
    WrapperPresent,     // WrappedIDXGISwapChain4::Present (the game's present, above OptiScaler's real swapchain)
    WrapperPresent1,    // WrappedIDXGISwapChain4::Present1
    FgPresent,          // FGHooks::FGPresent (system Present detoured for XeFG / OptiFG)
    NativePresent,      // diagnostic detour of the swapchain Present below the wrapper (External FG mode only)
    NativePresent1,     // same, Present1
    VkQueuePresent,     // hkvkQueuePresentKHR (Vulkan games, and every D3D present on DXVK / vkd3d-proton)
    ReflexSleep,        // NvAPI_D3D_Sleep from the game
    ReflexSetSleepMode, // NvAPI_D3D_SetSleepMode from the game
    Count
};

inline const char* SiteName(Site site)
{
    switch (site)
    {
    case Site::WrapperPresent:
        return "wrapper Present";
    case Site::WrapperPresent1:
        return "wrapper Present1";
    case Site::FgPresent:
        return "FG hook Present";
    case Site::NativePresent:
        return "native Present";
    case Site::NativePresent1:
        return "native Present1";
    case Site::VkQueuePresent:
        return "vkQueuePresentKHR";
    case Site::ReflexSleep:
        return "Reflex Sleep";
    case Site::ReflexSetSleepMode:
        return "Reflex SetSleepMode";
    default:
        return "unknown";
    }
}

struct ThreadStats
{
    Site site = Site::Count;
    uint32_t threadId = 0;
    uint64_t calls = 0;
    uint64_t gaps = 0;
    int64_t lastNs = 0;
    int64_t gapSumNs = 0;
    int64_t gapMinNs = 0;
    int64_t gapMaxNs = 0;
};

// Not thread safe: the runtime side holds a mutex around it.
class Accumulator
{
  public:
    static constexpr int64_t WindowNs = 5'000'000'000LL;

    void Record(Site site, uint32_t threadId, int64_t nowNs)
    {
        if (_windowStartNs == 0)
            _windowStartNs = nowNs;

        ThreadStats* entry = nullptr;
        for (auto& stats : _stats)
        {
            if (stats.site == site && stats.threadId == threadId)
            {
                entry = &stats;
                break;
            }
        }

        if (entry == nullptr)
        {
            _stats.push_back({ site, threadId });
            entry = &_stats.back();
        }

        entry->calls++;

        // The gap to the previous call counts even across a window boundary; the first call ever has none.
        if (entry->lastNs != 0 && nowNs > entry->lastNs)
        {
            const int64_t gap = nowNs - entry->lastNs;
            entry->gapSumNs += gap;
            if (entry->gaps == 0 || gap < entry->gapMinNs)
                entry->gapMinNs = gap;
            if (gap > entry->gapMaxNs)
                entry->gapMaxNs = gap;
            entry->gaps++;
        }

        entry->lastNs = nowNs;
    }

    bool Due(int64_t nowNs) const { return _windowStartNs != 0 && nowNs - _windowStartNs >= WindowNs; }

    // One line per (level, thread) that was called in the window, in first-seen order. Resets the window; the last
    // call time of each entry is kept for the next gap.
    std::vector<std::string> TakeReport(int64_t nowNs)
    {
        std::vector<std::string> lines;
        const double seconds = _windowStartNs != 0 && nowNs > _windowStartNs ? (nowNs - _windowStartNs) / 1e9 : 0.0;

        for (auto& stats : _stats)
        {
            if (stats.calls == 0)
                continue;

            const double rate = seconds > 0.0 ? stats.calls / seconds : 0.0;
            const double avgMs = stats.gaps > 0 ? (stats.gapSumNs / static_cast<double>(stats.gaps)) / 1e6 : 0.0;

            lines.push_back(std::format("Present diag: {} tid {}: {} calls ({:.1f}/s), gap {:.2f} avg / {:.2f} min / "
                                        "{:.2f} max ms",
                                        SiteName(stats.site), stats.threadId, stats.calls, rate, avgMs,
                                        stats.gapMinNs / 1e6, stats.gapMaxNs / 1e6));

            stats.calls = 0;
            stats.gaps = 0;
            stats.gapSumNs = 0;
            stats.gapMinNs = 0;
            stats.gapMaxNs = 0;
        }

        _windowStartNs = nowNs;
        return lines;
    }

  private:
    std::vector<ThreadStats> _stats;
    int64_t _windowStartNs = 0;
};

// The game's Reflex sleep settings, logged when they change. Only the fields the limiter methods depend on.
struct SleepModeFields
{
    bool lowLatency = false;
    bool boost = false;
    uint32_t minimumIntervalUs = 0;

    bool operator==(const SleepModeFields&) const = default;
};

inline std::string DescribeSleepMode(const SleepModeFields& fields)
{
    return std::format("Present diag: game SetSleepMode lowLatency {}, boost {}, minimumIntervalUs {} ({:.1f} fps)",
                       fields.lowLatency, fields.boost, fields.minimumIntervalUs,
                       fields.minimumIntervalUs > 0 ? 1e6 / fields.minimumIntervalUs : 0.0);
}

// Runtime side (PresentDiagnostics.cpp). All of these return at once while the setting is off.
bool Enabled();
void Note(Site site);
void NoteSleepMode(const SleepModeFields& fields);

// Logs which module implements Present / Present1 of the swapchain under the wrapper (once per distinct pair), and in
// External FG mode detours them log-only when no FG hook owns them yet.
void InspectLowerSwapchain(void* realSwapchain);
} // namespace PresentDiagnostics
