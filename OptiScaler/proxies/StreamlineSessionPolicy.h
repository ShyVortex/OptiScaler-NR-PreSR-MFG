#pragma once

// Ownership of OptiScaler's own D3D12 Streamline session (StreamlineProxy, loaded from OptiScaler's streamline/
// folder, separate from the game's Streamline). Adapted from upstream wilsjo2 44b6e5e5 / 8de756cf;
// FG-STREAMLINE-FAILED-SESSION-RELEASE.md.
namespace StreamlineSessionPolicy
{
// slInit succeeded but the device bind or the Reflex options did not: the session is released before anyone retries,
// so the next InitWithD3D12 calls slInit on a clean interposer.
constexpr bool ReleaseAfterInit(bool slInitSucceeded, bool sessionReady) { return slInitSucceeded && !sessionReady; }

// slShutdown runs only for a session this proxy created, and only when the export was resolved.
constexpr bool MayShutdown(bool ownsSession, bool hasShutdownExport) { return ownsSession && hasShutdownExport; }

// DLSSG_Dx12::CreateSwapchain may use Streamline only once the session is ready. Without a device it cannot be made
// ready, and must not go on to call Streamline functions on an uninitialized interposer.
constexpr bool SwapchainMayUseStreamline(bool sessionReady, bool hasDevice, bool initSucceeded)
{
    return sessionReady || (hasDevice && initSucceeded);
}
} // namespace StreamlineSessionPolicy
