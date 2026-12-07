#pragma once

#include <atomic>
#include <cstdint>

namespace LinuxMfgSwapchainState
{

inline std::atomic<int> g_activeDlssgGeneratedFrames { 0 };
inline std::atomic<uint32_t> g_swapchainImageCount { 0 };
inline std::atomic<bool> g_swapchainBoosted { false };

// Active DLSS-G generated frame count (1 = 2X .. 5 = 6X, 0 = FG inactive) reported from NGX evaluate/release.
inline void NoteActiveDlssgGeneratedFrames(int generatedFrames)
{
    g_activeDlssgGeneratedFrames.store(generatedFrames > 0 ? generatedFrames : 0, std::memory_order_relaxed);
}

inline int GetActiveDlssgGeneratedFrames() { return g_activeDlssgGeneratedFrames.load(std::memory_order_relaxed); }

// Linux External MFG Vulkan swapchain image count telemetry (updated by Vulkan_Hooks).
inline void NoteSwapchainImages(uint32_t imageCount, bool boosted)
{
    g_swapchainImageCount.store(imageCount, std::memory_order_relaxed);
    g_swapchainBoosted.store(boosted, std::memory_order_relaxed);
}

inline void GetSwapchainStatus(uint32_t& outImageCount, bool& outBoosted)
{
    outImageCount = g_swapchainImageCount.load(std::memory_order_relaxed);
    outBoosted = g_swapchainBoosted.load(std::memory_order_relaxed);
}

} // namespace LinuxMfgSwapchainState
