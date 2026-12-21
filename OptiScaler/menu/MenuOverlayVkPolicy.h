#pragma once

// Pure decisions behind MenuOverlayVk, kept free of Vulkan and Windows headers so unit tests can include them.
// See docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md and FG-LINUX-VK-OVERLAY-PRESENT-QUEUE.md.

#include <cstdint>
#include <mutex>
#include <optional>
#include <unordered_map>

namespace MenuOverlayVkPolicy
{
// CreateVulkanObjects reads the swapchain images into a fixed array of this size.
constexpr uint32_t MaxImages = 8;

constexpr bool ImageCountSupported(uint32_t imageCount) { return imageCount > 0 && imageCount <= MaxImages; }

// The per-image frame and semaphore arrays were allocated once, for the first swapchain's image count. A later
// swapchain with more images must get larger arrays.
constexpr bool NeedsReallocation(uint32_t allocatedImages, uint32_t imageCount) { return imageCount > allocatedImages; }

// Draw only on the swapchain the overlay built its framebuffers for, with an image index it has a framebuffer for.
// With the Dx11wDx12 bridge on Linux there are swapchains on two devices (DXVK and vkd3d-proton); a present on another
// one must not use these framebuffers, this queue or this image index.
template <typename Handle>
constexpr bool ShouldDraw(Handle presentedSwapchain, Handle overlaySwapchain, uint32_t imageIndex, uint32_t imageCount)
{
    return overlaySwapchain != Handle {} && presentedSwapchain == overlaySwapchain && imageIndex < imageCount;
}

// With the Dx11wDx12 bridge there are swapchains on two devices (DXVK and vkd3d-proton). The overlay keeps
// one owner; a foreign (other-device) swapchain may take over if it is at least as large as the current one.
// A smaller foreign swapchain takes over too once the owner has not presented for a while: if the owner's
// swapchain or device goes away, the overlay would otherwise stay on a swapchain that never presents again and
// the menu would be gone for the rest of the session. The DX overlay releases its window the same way
// (MenuWindowOwnerPolicy, 1 s; docs/issues/FG/FG-MENU-SECONDARY-WINDOW-WNDPROC-RECURSION.md).
// Exception: DXVK's hidden real11 swapchain is 1x1 and recreated every present. During a loading stall the visible
// owner can look stale; letting that hidden 1x1 swapchain take over makes the menu/FPS overlay draw invisibly on
// it until the next visible swapchain creation. Never hand a larger owner to a 1x1 candidate.
constexpr bool ShouldTakeOver(bool hasObjects, bool sameDevice, uint64_t candidateArea, uint64_t overlayArea,
                              bool ownerStale = false)
{
    if (!hasObjects)
        return true;

    // DXVK's hidden real11 swapchain is 1x1 and recreated every present. Even on the same device it must never take
    // over a larger owner: the menu/FPS overlay would draw invisibly on it until the visible swapchain is recreated.
    if (candidateArea <= 1 && overlayArea > candidateArea)
        return false;

    if (sameDevice)
        return true;

    if (candidateArea >= overlayArea)
        return true;

    return ownerStale;
}

struct Extent
{
    uint32_t width = 0;
    uint32_t height = 0;
};

// Size the menu is rendered at: always the swapchain image size the framebuffers were created with, never the window
// size. After F11 / alt-tab the window changes size before DXVK / vkd3d-proton recreate the swapchain; rendering at
// the window size drew past the image (NVIDIA Xid 13 "CT HEIGHT Violation", device lost, frozen game).
constexpr Extent RenderExtent(Extent imageExtent) { return imageExtent; }

// Where the menu's command buffer is submitted (FG-LINUX-VK-OVERLAY-PRESENT-QUEUE.md). vkd3d-proton submits to each of
// its VkQueues from its own thread under its own lock, and during vkQueuePresentKHR it holds only the present queue's.
// Submitting to any other queue from the present hook races with vkd3d-proton (Xid 32, device lost).
enum class SubmitQueue
{
    Overlay, // the present queue is the overlay's own queue
    Present, // a different queue of the overlay's family: its command pools are compatible
    Skip,    // unknown or other family: do not draw on this present
};

template <typename Handle>
constexpr SubmitQueue SubmitQueueFor(Handle presentQueue, std::optional<uint32_t> presentFamily, Handle overlayQueue,
                                     uint32_t overlayFamily)
{
    if (presentQueue == Handle {})
        return SubmitQueue::Skip;

    if (presentQueue == overlayQueue)
        return SubmitQueue::Overlay;

    if (presentFamily.has_value() && *presentFamily == overlayFamily)
        return SubmitQueue::Present;

    return SubmitQueue::Skip;
}

// The menu's submit needs one stage mask per wait semaphore of the present; the array holds this many.
constexpr uint32_t MaxWaitSemaphores = 8;

constexpr bool WaitSemaphoreCountSupported(uint32_t count) { return count <= MaxWaitSemaphores; }

// VkQueue -> queue family, filled when a device is created (vkGetDeviceQueue for every queue it was created with).
template <typename Handle> class QueueFamilyTable
{
  public:
    void Record(Handle queue, uint32_t family)
    {
        if (queue == Handle {})
            return;

        std::lock_guard<std::mutex> lock(_mutex);
        _families[queue] = family;
    }

    std::optional<uint32_t> Find(Handle queue) const
    {
        std::lock_guard<std::mutex> lock(_mutex);
        auto it = _families.find(queue);
        if (it == _families.end())
            return std::nullopt;

        return it->second;
    }

  private:
    mutable std::mutex _mutex;
    std::unordered_map<Handle, uint32_t> _families;
};
} // namespace MenuOverlayVkPolicy
