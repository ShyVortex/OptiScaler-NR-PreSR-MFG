#include <cstdint>
#include <cstdio>

#include "../OptiScaler/menu/MenuOverlayVkPolicy.h"

// Overlay Vulkan device ownership when two devices present swapchains (Proton + Dx11wDx12 bridge).
// Build: g++ -std=c++20 -Wall -Wextra -o /tmp/vk_overlay_owner_unit tests/vk_overlay_owner_unit.cpp
//
// With the Dx11wDx12 bridge there are two Vulkan devices: DXVK's hidden 1x1 "real11" swapchain (recreated every
// present) and vkd3d-proton's fg12 swapchain. The overlay owns one swapchain at a time; retargeting the single
// overlay to the other device's smaller (1x1) swapchain draws one extent's framebuffer into another image and
// triggers an NVIDIA Xid 13 WIDTH CT Violation -> VK_ERROR_DEVICE_LOST. ShouldTakeOver keeps the current owner
// unless the foreign device offers a swapchain at least as large, or the owner stopped presenting.
//
// 1. No objects yet -> take over.
// 2. Same device, smaller -> take over.
// 3. Foreign device, larger -> take over.
// 4. Foreign device, equal -> take over.
// 5. Foreign device, smaller, owner presenting -> ignore.
// 6. Foreign device, smaller visible swapchain, owner stale -> take over (owner release).
// 7. Foreign device, equal, owner stale -> take over.
// 8. Same device, smaller, owner stale -> take over.
// 9. No objects, stale flag unset -> take over.
// 10. Foreign hidden 1x1 swapchain, owner stale -> ignore (DXVK's hidden real11 swapchain is recreated every
//     present; letting it take over during a loading stall makes the menu/FPS overlay draw invisibly forever).

using namespace MenuOverlayVkPolicy;

static int g_checks = 0;
static int g_failures = 0;

static void Check(bool condition, const char* name)
{
    ++g_checks;
    if (condition)
    {
        std::printf("PASS: %s\n", name);
    }
    else
    {
        ++g_failures;
        std::printf("FAIL: %s\n", name);
    }
}

int main()
{
    constexpr std::uint64_t kFullHd = 1920ull * 1080ull;
    constexpr std::uint64_t k720p = 1280ull * 720ull;
    constexpr std::uint64_t kOnePixel = 1ull;

    Check(ShouldTakeOver(false, false, kOnePixel, kFullHd), "no objects -> take over");
    Check(ShouldTakeOver(true, true, kOnePixel, kFullHd), "same device smaller -> take over");
    Check(ShouldTakeOver(true, false, kFullHd, kOnePixel), "foreign larger -> take over");
    Check(ShouldTakeOver(true, false, kFullHd, kFullHd), "foreign equal -> take over");
    Check(!ShouldTakeOver(true, false, kOnePixel, kFullHd), "foreign smaller, owner presenting -> ignore");

    // Owner release: a foreign swapchain may take over once the owner has not presented for about a second.
    Check(ShouldTakeOver(true, false, k720p, kFullHd, true), "foreign smaller, owner stale -> take over");
    Check(ShouldTakeOver(true, false, kFullHd, kFullHd, true), "foreign equal, owner stale -> take over");
    Check(ShouldTakeOver(true, true, kOnePixel, kFullHd, true), "same device smaller, owner stale -> take over");
    Check(!ShouldTakeOver(true, false, kOnePixel, kFullHd, false), "foreign smaller, explicit not stale -> ignore");
    Check(ShouldTakeOver(false, false, kOnePixel, kFullHd, false), "no objects, not stale -> take over");
    Check(!ShouldTakeOver(true, false, kOnePixel, kFullHd, true), "foreign hidden 1x1, owner stale -> ignore");

    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
