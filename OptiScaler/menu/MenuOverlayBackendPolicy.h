#pragma once

// Decisions for sharing the one process-wide ImGui renderer backend between MenuOverlayDx and MenuOverlayVk.
// See docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md.

#include <cstdint>
#include <string_view>

namespace MenuOverlayBackendPolicy
{
// Number of DX presents to defer to the preferred Vulkan overlay on Proton/DXVK before allowing DX fallback when
// the Vulkan overlay never initializes. About two seconds at 60 fps.
inline constexpr uint32_t VulkanOverlayFallbackPresents = 120;

// Whether the DX overlay must stay out of the way for the Vulkan overlay. The Vulkan overlay owns the process-wide
// ImGui renderer backend while menuOverlayIsVulkan is true. On Proton/DXVK (usesDxvk) DX stays dormant for a bounded
// number of presents so the Vulkan overlay can initialize, unless its init already failed. Once the DX backend is
// active it must never defer again (that would starve it after the fallback timeout).
inline constexpr bool ShouldDeferToVulkanOverlay(bool usesDxvk, bool menuOverlayIsVulkan, bool vulkanOverlayFailed,
                                                 uint32_t deferredPresents,
                                                 uint32_t fallbackAfterPresents = VulkanOverlayFallbackPresents,
                                                 bool dxBackendActive = false) noexcept
{
    if (dxBackendActive)
        return false;

    if (menuOverlayIsVulkan)
        return true;

    if (!usesDxvk || vulkanOverlayFailed)
        return false;

    return deferredPresents < fallbackAfterPresents;
}

// The backend name is set by ImGui's renderer implementation. Only the owner may pass BackendRendererUserData to
// its own NewFrame/Render/Shutdown functions.
inline constexpr bool IsVulkanImGuiBackend(std::string_view backendName) noexcept
{
    return backendName == "imgui_impl_vulkan";
}

inline constexpr bool IsDx11ImGuiBackend(std::string_view backendName) noexcept
{
    return backendName == "imgui_impl_dx11";
}

inline constexpr bool IsDx12ImGuiBackend(std::string_view backendName) noexcept
{
    return backendName == "imgui_impl_dx12";
}

inline constexpr bool IsDxImGuiBackend(std::string_view backendName) noexcept
{
    return IsDx11ImGuiBackend(backendName) || IsDx12ImGuiBackend(backendName);
}

// True when BackendRendererUserData or BackendRendererName is owned by a backend the DX overlay must not touch
// (e.g. Vulkan or unknown), even if the other marker was already cleared during a partial teardown.
inline constexpr bool IsForeignDxImGuiBackend(bool hasBackendUserData, std::string_view backendName) noexcept
{
    if (IsDxImGuiBackend(backendName))
        return false;

    return hasBackendUserData || !backendName.empty();
}

inline constexpr bool IsForeignDx11ImGuiBackend(bool hasBackendUserData, std::string_view backendName) noexcept
{
    if (IsDx11ImGuiBackend(backendName))
        return false;

    return hasBackendUserData || !backendName.empty();
}

inline constexpr bool IsForeignDx12ImGuiBackend(bool hasBackendUserData, std::string_view backendName) noexcept
{
    if (IsDx12ImGuiBackend(backendName))
        return false;

    return hasBackendUserData || !backendName.empty();
}
} // namespace MenuOverlayBackendPolicy
