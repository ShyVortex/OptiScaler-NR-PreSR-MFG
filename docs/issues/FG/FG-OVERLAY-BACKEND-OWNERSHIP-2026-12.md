# Vulkan/DX overlay backend ownership, fallback and deferred DX presents (2026-12)

## Overview and environment

- **Date:** 2026-12-31 (fixes split out of [PR #64](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/64), originally
  recorded in the combined 2026-12-22 regression audit).
- **Host environment (verified on this machine):**
  - OS: CachyOS Linux, kernel `7.3.7-2-cachyos-eac` (`uname -r`; `/etc/os-release`).
  - GPU: NVIDIA GeForce RTX 3060, driver `620.85.02` (`nvidia-smi`).
- **Scope:** overlay-only changes from the 2026-12-22 regression audit (sections 4 and 5 of the combined audit doc):
  the Streamline menu-delay interlock on D3D12/vkd3d-proton and the Vulkan/DX overlay backend ownership and fallback
  fixes. The DLSS-G SM86/packaging/NR/NVSmooth fixes from that audit are not part of this document or PR.
- **Verification environment:** Linux portable/unit tests (g++ `-std=c++20`); no live game or GPU frame-generation
  run was performed for this document.

## 1. Streamline menu delay regression on D3D12/VKD3D-Proton native DLSS-G

- **Symptom:** with the Vulkan overlay active on a D3D12/vkd3d-proton game using native Streamline DLSS-G, the
  menu/FPS overlay was hidden while DLSS-G was active.
- **Validity:** genuine bug. `hkvkQueuePresentKHR` sets `State::swapchainApi = Vulkan` whenever
  `!usesDxvk` (true for vkd3d-proton D3D12) and the next wrapped DXGI present resets it to DX12; an intervening
  per-frame `hkslDLSSGSetOptions()` saw `swapchainApi == Vulkan`, so the new `d3dSwapchainVulkanOverlay` guard was
  false and re-armed `delayMenuRenderBy = 10` every frame; `MenuOverlayVk::QueuePresent()` decrements it once per
  present and skips drawing until zero.
- **Solution:** added persistent `State::d3dSwapchainPresented` (set by the D3D `wrapped_swapchain`/`api`/`swapchainApi`
  paths, `Vulkan_Hooks` before it overwrites `swapchainApi=Vulkan`, and `applyMenuDlssgInterlock()`);
  `applyMenuDlssgInterlock()` now uses `menuOverlayIsVulkan && d3dSwapchainPresented` instead of the transient
  `swapchainApi`, so D3D+Vulkan-overlay arms `delayMenuRenderBy=10` only on Off→On while native Vulkan keeps
  per-frame arming. Updated regression tests model the persistent flag and assert the transient expression is gone.
- **Tests:** `tests/vk_overlay_present_queue_unit.cpp` (48 checks).

## 2. Vulkan/DX overlay backend ownership and fallback

- **Symptom/risks:**
  - Surface recreation calls `MenuOverlayVk::DestroyVulkanObjects(false)`, which cleared
    `menuOverlayIsVulkan` without shutting down the active Vulkan ImGui backend; a DXGI present in the gap could
    initialise/render DX on Vulkan `BackendRendererUserData`.
  - `MenuOverlayDx::Present` suppressed DX unconditionally whenever `usesDxvk` was true, even when the Vulkan
    overlay never initialised, removing the fallback path on Proton.
  - `menuOverlayIsVulkan` could stay true after Vulkan teardown without a new Win32 surface, suppressing DX
    presents permanently.
  - `MenuOverlayVkPolicy::ShouldTakeOver()` applied the 1x1 hidden-swapchain guard after `sameDevice`, so a 1x1
    swapchain on the same device could still take over a larger owner.
- **Validity:** code-path hazards confirmed by static trace (GPU-only live reproduction not possible on this host).
- **Solution:** `MenuOverlayVk::DestroyVulkanObjects()` now takes the overlay lock, waits for the overlay device to go
  idle (`vkDeviceWaitIdle`) before `ImGui_ImplVulkan_Shutdown(false)` destroys the backend's device objects, shuts down
  the active Vulkan ImGui backend if it owns it, and only then clears `menuOverlayIsVulkan`, `_vulkanObjectsCreated`
  and device state. The window-handle-change path in `CreateSwapchain()` performs the same idle wait before its
  `ImGui_ImplVulkan_Shutdown(false)`.
  `CreateVulkanObjects()` uses an `InitFailureGuard` to set `menuOverlayVulkanFailed` on failure and clear it on
  success, with no double shutdown. `hkvkDestroySwapchainKHR`/`hkvkDestroyDevice` hooks call owner-matched
  `OnSwapchainDestroyed()`/`OnDeviceDestroyed()` to clear stale ownership when the overlay swapchain/device disappears.
  `MenuOverlayDx::Present`/`RenderImGui_DX11`/`DX12` guard on ImGui `BackendRendererName` ownership (foreign backend
  skip; DX12 cleanup only shuts down a DX12-owned backend). The unconditional `useDxvk` block was replaced by
  `ShouldDeferToVulkanOverlay()`: active Vulkan ownership suppresses DX, failed Vulkan init falls back immediately, and
  DXVK defers DX for a bounded 120 presents (~2s) before allowing DX fallback; an already-active DX backend is never
  deferred again (prevents fallback flicker). `ShouldTakeOver()` applies the hidden 1x1 candidate guard before the
  same-device shortcut (1x1 vs 1x1 still takes over). `QueueFamilyTable` recording remains for vkd3d-proton's
  skip-hook device because its queues own the visible DX12 present.
- **Tests:** `tests/menu_overlay_backend_unit.cpp` (59/59), `tests/vk_overlay_owner_unit.cpp` (14/14),
  `tests/vk_overlay_present_queue_unit.cpp` (48 checks), `tests/vk_overlay_resize_unit.cpp`,
  `tests/fixes_regression_guard_unit.cpp` (23/23).
