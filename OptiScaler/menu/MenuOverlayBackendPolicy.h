#pragma once

// Decisions for sharing the one process-wide ImGui renderer backend between MenuOverlayDx and MenuOverlayVk.
// See docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md.

#include <string_view>

namespace MenuOverlayBackendPolicy
{
// On Proton/DXVK and vkd3d-proton the Vulkan overlay draws the menu through the present hook. The D3D overlay
// must not initialize a second renderer backend on the same ImGui context first (the Vulkan init would overwrite
// BackendRendererUserData and the next DX12 present would use Vulkan data with ImGui_ImplDX12_NewFrame).
inline constexpr bool UseVulkanOverlay(bool usesDxvk, bool menuOverlayIsVulkan) noexcept
{
    return usesDxvk || menuOverlayIsVulkan;
}

// Only the Vulkan backend may be passed to ImGui_ImplVulkan_Shutdown: the data behind BackendRendererUserData
// belongs to whichever backend (DX11/DX12/Vulkan) initialized it.
inline constexpr bool IsVulkanImGuiBackend(std::string_view backendName) noexcept
{
    return backendName == "imgui_impl_vulkan";
}
} // namespace MenuOverlayBackendPolicy
