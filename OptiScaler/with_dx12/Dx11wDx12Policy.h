#pragma once

#include <cstdint>

// Decisions of the D3D11-on-D3D12 swapchain bridge (Dx11wDx12SC) and its upscaler feature (IFeature_Dx11wDx12),
// ported from upstream wilsjo2 44b6e5e5 (bridge part) and 13328dc8. FG-DX11WDX12-PRESENT-QUEUE-DEVICE-REMOVED.md.
namespace Dx11wDx12Policy
{
// The queue that presents the bridge's D3D12 swapchain. Only a real FG swapchain hooked by FGHooks presents on the FG
// feature's queue. The plain D3D12 swapchain (FG swapchain creation failed, FGHooks::IsDx12InteropPresentSC) and a
// bridge without an FG feature present on the bridge's own queue. The interop-copy wait and finished-picture NR must
// run on this queue, never on the FG queue by default: with no FG feature that made every Present fail with
// DXGI_ERROR_DEVICE_REMOVED, and with an idle one NR ran on a queue the present does not wait for.
template <typename Queue> Queue* PresentQueue(bool fgHookedPresenter, Queue* fgQueue, Queue* bridgeQueue)
{
    return fgHookedPresenter && fgQueue != nullptr ? fgQueue : bridgeQueue;
}

// ID3D12Fence::GetCompletedValue returns UINT64_MAX once the device is removed. That value satisfies every "has the
// GPU finished" test, so it must be checked first: an allocator is never reused after device removal.
constexpr bool FenceReportsDeviceRemoved(uint64_t completedValue) { return completedValue == UINT64_MAX; }
} // namespace Dx11wDx12Policy
