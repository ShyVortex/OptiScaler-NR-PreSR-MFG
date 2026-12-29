#pragma once

// A game's FSR FG calls create and destroy the swapchain themselves, so OptiScaler releases its wrapped swapchain first
// to free the window. With DLSS-G output that wrapped swapchain sits inside Streamline's DLSS-G swapchain, which
// FGHooks::hkFGRelease keeps for reuse (FGPreserveSwapChain). Releasing it there cleared State::currentFGSwapchain and
// left Streamline with a destroyed swapchain on the window: the next creation failed with E_ACCESSDENIED
// (docs/issues/FG/FG-AMPERE-INTERNAL-AUTO-CONFIG.md, section 9).
namespace FgWrappedSwapchainPolicy
{
// True when the wrapped swapchain must stay: DLSSG_Dx12::CreateSwapchain / CreateSwapchain1 then reuse the kept
// swapchain through ResizeBuffers. XeFG and FSR FG destroy their own swapchain context and are unchanged.
constexpr bool Keep(bool outputIsDlssg, bool preserveSwapchain, bool fgSwapchainExists, bool sameWindow)
{
    return outputIsDlssg && preserveSwapchain && fgSwapchainExists && sameWindow;
}
} // namespace FgWrappedSwapchainPolicy
