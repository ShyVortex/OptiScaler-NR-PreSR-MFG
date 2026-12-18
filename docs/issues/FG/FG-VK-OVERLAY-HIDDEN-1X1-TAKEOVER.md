# Linux / Proton Vulkan Overlay: Hidden 1x1 DXVK Swapchain Steals Ownership During a Loading Stall

## 1. Overview & Environment

- **Report**: Assetto Corsa (`acs.exe`) booted through OptiScaler's `Dx11wDx12` bridge on Proton, but the OptiScaler
  menu and FPS overlay disappeared mid-boot. Pressing the menu shortcut still logged menu open/close transitions,
  but neither the menu nor the FPS overlay reappeared.
- **Test environment** (verified by command on 2026-12-18):
  - CachyOS Linux rolling, kernel `7.3.7-2-cachyos-eac`.
  - NVIDIA GeForce RTX 3060 (GA106, 12 GB), driver `620.85.02`.
  - Heroic 2.22.4, Proton `wineland-11.0-20261202`; Assetto Corsa D3D11 on DXVK with the `Dx11wDx12` bridge.
  - OptiScaler `origin/main` `35855126` (v0.10.15) with the fixes in
    `docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md`; `ShowFps=true`, `LogLevel=1`.
- **Status**: fixed.

## 2. Evidence & Root Cause

With the `Dx11wDx12` bridge there are two Vulkan devices/swapchains:

- DXVK's hidden `real11` swapchain is **1x1** and is recreated every present.
- vkd3d-proton's `fg12` swapchain is the visible **1920x1080** game swapchain.

`MenuOverlayVk::CreateSwapchain` chose the visible 1920x1080 swapchain as overlay owner at startup. During a loading
stall the visible owner stopped presenting for more than one second. The hidden DXVK swapchain was then recreated, and
`MenuOverlayVkPolicy::ShouldTakeOver` allowed it to take over because the owner looked stale:

```
[22:00:17.782198] MenuOverlayVk::CreateSwapchain Taking over the overlay with swapchain ... on device ... (1x1, owner stale: true)
[22:00:17.782207] CreateVulkanObjects _vulkanObjectsCreated, releasing objects
[22:00:17.798151] CreateVulkanObjects ImGui_ImplVulkan_Init result: true
```

The same sequence reproduced at `22:10:23.436616` in a second launch:

```
[22:10:23.436616] MenuOverlayVk::CreateSwapchain Taking over the overlay with swapchain ... on device ... (1x1, owner stale: true)
```

After that takeover the overlay drew only onto the hidden 1x1 swapchain. Because DXVK recreates that swapchain every
present, each same-device creation also rebuilt the whole ImGui Vulkan backend (`CreateVulkanObjects
_vulkanObjectsCreated` hundreds of times per second). The visible 1920x1080 swapchain was not recreated, so the overlay
never moved back. Pressing Insert toggled the ImGui menu state in
`MenuCommon` (`menu visibility changed ...`) but rendered into the invisible 1x1 target, so the menu and FPS overlay
never appeared. The game and OptiScaler themselves remained alive and kept presenting frames; no CSP crash dump was
created.

## 3. Fix

`OptiScaler/menu/MenuOverlayVkPolicy.h`: a hidden 1x1 candidate must never take over from a larger owner, even when
the owner is stale:

```cpp
if (!hasObjects || sameDevice)
    return true;

if (candidateArea >= overlayArea)
    return true;

if (candidateArea <= 1)
    return false;

return ownerStale;
```

A smaller *visible* foreign swapchain (for example a resized 1280x720 window) still takes over after the owner goes
stale, preserving the owner-release behavior from
`docs/issues/FG/FG-VK-OVERLAY-TWO-DEVICE-DEVICE-LOST.md`. No-object startup may still initialize on the first swapchain
it sees; the visible 1920x1080 swapchain then immediately takes over because it is larger.

## 4. Verification

- `tests/vk_overlay_owner_unit.cpp`: 11/11 checks pass, including the new
  `foreign hidden 1x1, owner stale -> ignore` case; stale visible smaller (720p) still takes over.
- `tests/fixes_regression_guard_unit.cpp`: 20/20 checks pass with the same 1x1 truth-table case.
- Live run after rebuild: `Taking over the overlay` logged only once, at `22:15:45.736956`, onto the visible 1920x1080
  swapchain (`device 1957340`, `owner stale: false`). No stale takeover to a 1x1 swapchain occurred over several
  minutes of boot and gameplay; the ImGui Vulkan backend initialized only three times at startup and was not rebuilt
  per present. `MenuOverlayVk::QueuePresent rendering menu` continued every frame, and pressing Insert at
  `22:17:08` / `22:17:11` opened and closed the visible menu normally.
