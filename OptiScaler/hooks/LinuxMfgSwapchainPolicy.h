#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string>

namespace LinuxMfgSwapchainPolicy
{

// [DLSSG] LinuxMfgSwapchainBoost: unset / auto stays off (opt-in) until frame-time data confirms a net gain
// across Proton builds. Only an explicit true (INI or live menu toggle) turns it on.
inline bool BoostAllowedByConfig(std::optional<bool> configured) { return configured.value_or(false); }

// Computes optimal Vulkan swapchain minImageCount for Linux/vkd3d-proton External MFG (2X-6X)
// based on the game's actual active generated frame count (DLSSG.MultiFrameCount):
//   - FG off (0) or 2X (1 gen frame): stock 3 images (no unnecessary over-allocation)
//   - 3X (2) -> 4, 4X (3) -> 5, 5X (4) -> 6, 6X (5) -> 7 (activeGeneratedFrames + 2, clamped to
//     surface capabilities and MenuOverlayVk's MaxImages = 8 ceiling).
// Optional env OPTISCALER_VK_IMAGE_COUNT: "0"/"off" disables override; "2".."8" forces count.
inline uint32_t ResolveImageCount(int activeGeneratedFrames, uint32_t currentMinImages, uint32_t surfaceMinImages,
                                  uint32_t surfaceMaxImages, const char* envOverride)
{
    const uint32_t floorImages = std::max(currentMinImages, surfaceMinImages);
    const uint32_t hardCeiling = (surfaceMaxImages > 0) ? std::min<uint32_t>(surfaceMaxImages, 8u) : 8u;
    const uint32_t autoCeiling = std::min<uint32_t>(hardCeiling, 7u);

    if (floorImages >= hardCeiling)
        return currentMinImages;

    if (envOverride != nullptr && envOverride[0] != '\0')
    {
        std::string s(envOverride);
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (s == "0" || s == "off" || s == "false" || s == "none")
            return currentMinImages;

        char* endPtr = nullptr;
        const long val = std::strtol(s.c_str(), &endPtr, 10);
        if (endPtr != s.c_str() && val >= 2 && val <= 8)
            return std::clamp(static_cast<uint32_t>(val), floorImages, hardCeiling);
    }

    if (activeGeneratedFrames <= 0)
        return currentMinImages;

    const int clampedGen = std::clamp(activeGeneratedFrames, 1, 5);
    const uint32_t desired = static_cast<uint32_t>(std::clamp(clampedGen + 2, 3, 7));
    return std::clamp(desired, floorImages, std::max(floorImages, autoCeiling));
}

// Decides whether a live Vulkan swapchain rebuild (via one-shot VK_ERROR_OUT_OF_DATE_KHR) is needed.
// Prevents rebuild loops whenever the swapchain already matches desiredImages or when the driver
// settled on a different image count for the exact same requested count (e.g. driver clamping/rounding).
inline bool ShouldTriggerLiveRebuild(uint32_t currentActualImages, uint32_t desiredImages, uint32_t lastRequestedImages,
                                     bool driverSettled)
{
    if (desiredImages == 0 || currentActualImages == 0)
        return false;
    if (desiredImages == currentActualImages)
        return false;
    if (driverSettled && desiredImages == lastRequestedImages)
        return false;
    return true;
}

} // namespace LinuxMfgSwapchainPolicy
