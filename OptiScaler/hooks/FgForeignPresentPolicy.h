#pragma once

// FGHooks hooks the present of the FG swapchain's class through its vtable, so every swapchain of that class reaches
// FGHooks::FGPresent, not only the registered one (State::currentFGSwapchain). With XeFG the typical case is a game
// that creates a new swapchain without releasing the old one (FGHooks::CreateSwapChain logs it): the old XeFG
// swapchain keeps presenting through the same hook. Its presents must not drive OptiScaler's FG work: they counted as
// FG frames, dispatched XeFG a second time, ran the FPS limiter sleep again and took the V-Sync override.
// Upstream wilsjo2 f590c707; FG-XEFG-FOREIGN-SWAPCHAIN-PRESENT.md.
//
// XeFG's own internal presents are caught earlier by _skipPresent / _skipPresent1 and never reach this check.
namespace FgForeignPresentPolicy
{
constexpr bool PassThrough(bool shuttingDown, bool xefgOutput, const void* presentingSwapchain,
                           const void* registeredSwapchain)
{
    return shuttingDown || (xefgOutput && presentingSwapchain != registeredSwapchain);
}
} // namespace FgForeignPresentPolicy
