#pragma once

#include "SysUtils.h"
#include <vulkan/vulkan.hpp>

namespace MenuOverlayVk
{
void CreateSwapchain(VkDevice device, VkPhysicalDevice pd, VkInstance instance, HWND hwnd,
                     const VkSwapchainCreateInfoKHR* pCreateInfo, const VkAllocationCallbacks* pAllocator,
                     VkSwapchainKHR* pSwapchain);
bool QueuePresent(VkQueue queue, VkPresentInfoKHR* pPresentInfo);
// Remember the family of every queue the device was created with (FG-LINUX-VK-OVERLAY-PRESENT-QUEUE.md).
void RecordDeviceQueues(VkDevice device, const VkDeviceCreateInfo* pCreateInfo);
void DestroyVulkanObjects(bool shutdown);
} // namespace MenuOverlayVk
