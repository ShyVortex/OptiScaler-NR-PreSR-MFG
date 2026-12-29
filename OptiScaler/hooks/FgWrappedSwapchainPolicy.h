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

// Streamline creates the real swapchain on its own queue, and State::currentCommandQueue holds that queue afterwards.
// When the kept swapchain is reused, the game's creation call has just written the game's queue there and no inner
// creation follows. OptiScaler then gave RTSS the game's queue, RTSS drew into the back buffer from it, and the device
// was lost (0x887A002B, DXGI_ERROR_ACCESS_DENIED; same doc, section 9).
enum class QueueAction
{
    None,
    Remember, // a new swapchain: the tracked queue is the one it was created on
    Restore   // the kept swapchain: put its queue back
};

constexpr QueueAction AfterCreate(bool outputIsDlssg, bool reusedKeptSwapchain, bool hasRememberedQueue)
{
    if (!outputIsDlssg)
        return QueueAction::None;

    if (!reusedKeptSwapchain)
        return QueueAction::Remember;

    return hasRememberedQueue ? QueueAction::Restore : QueueAction::None;
}
} // namespace FgWrappedSwapchainPolicy
