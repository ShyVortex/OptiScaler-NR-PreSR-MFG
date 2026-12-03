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

// Packed depth/stencil (R24G8_TYPELESS, R32G8X24_TYPELESS) cannot be NT-shared: a shared copy in that format failed
// with E_INVALIDARG. The bridge converts it to an R32_FLOAT texture with the depth-transfer shader and shares that,
// with an NT handle unless NT sharing is off (upstream wilsjo2 4e14c4d9, SR-DX11WDX12-PACKED-DEPTH-NT-SHARE.md).
// A source the game already shares through a legacy handle, or through an NT handle while NT sharing is allowed, is
// opened as it is.
constexpr bool ConvertPackedDepthBeforeSharing(bool depth, bool packedFormat, bool sourceLegacyShared,
                                               bool sourceNtShared, bool dontUseNtShared)
{
    return depth && packedFormat && !sourceLegacyShared && (!sourceNtShared || dontUseNtShared);
}

// The converted texture is reused only while it still fits: same source description, same handle type, and a handle
// that exists. Anything else creates it again.
constexpr bool ConvertedDepthReusable(bool hasOwnedTexture, bool hasHandle, bool isFloatFormat, bool usesNtHandle,
                                      bool wantNtHandle, bool sameSourceDesc)
{
    return hasOwnedTexture && hasHandle && isFloatFormat && usesNtHandle == wantNtHandle && sameSourceDesc;
}
} // namespace Dx11wDx12Policy
