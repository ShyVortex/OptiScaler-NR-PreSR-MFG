# Linux / Proton: No Vulkan Overlay Menu, Then a Black Screen and Xid 13 With Two Vulkan Devices

## 1. Overview & Environment

- **Report**: community report from the fork's contributor (`A7mdwassa`). On Proton / DXVK, the in-game menu and
  the FPS overlay never appeared when pressing Insert. After making the Vulkan hook guard per-thread, the menu
  appeared, but the game window closed and reopened onto a **black screen** with an NVIDIA Xid 13. Not tracked on
  GitHub; related upstream overlay work is [DLSS Unlocked #77](https://github.com/ShyVortex/DLSS-Unlocked/issues/77).
- **Test environment** (verified by command and from the logs quoted below):
  - CachyOS Linux, kernel `7.3.7-2-cachyos` (`/etc/os-release`: `ID=cachyos`, `ID_LIKE=arch`, `BUILD_ID=rolling`).
  - NVIDIA GeForce RTX 3060 (GA106, 12 GB), driver `620.85.02`
    (`nvidia-smi`: `NVIDIA-SMI 620.85.02`, `KMD Version: 620.85.02`, `CUDA UMD Version: 13.5`).
  - Heroic 2.22.4 (Hajrudin), Proton `wineland-11.0-20261202` (build at 2026-12-02 13:29:44+00:00,
    `steamrt4` runtime), 64-bit prefix, fsync + esync.
  - DXVK `6f8902cf6def91294c304d9351b89029e6d55b2a dxvk (heads/salkim)`; vkd3d-proton
    `74994817cdec65c028319b2d9cd344ba8d2895e9 vkd3d-proton (remotes/origin/salkim)`, application version `3.2.0`
    (`vkd3d-proton-salkim`); dxvk-nvapi `e18fba884ec0d0a261e4686c8c19b0a4337064bb (remotes/origin/salkim)`.
  - **Assetto Corsa** (`acs.exe`, Heroic sideload, Content Manager launcher), which runs through OptiScaler's
    `Dx11wDx12` bridge: the game itself is on DXVK and the frame generation swapchain on vkd3d-proton.
  - OptiScaler v0.10.6 (`b3c3bcad`) plus the changes in this document, `LogLevel 0` (Debug).
  - `[FrameGen] Enabled=true`, `FGInput=upscaler`, `FGOutput=dlssg`; `[DLSSG] AmpereMfgMode=Internal`
    (RTX 20/30 MFG unlocker inside OptiScaler).
- **Status**: fixed. The per-thread guard and the overlay lock were accepted by the maintainer; the owner release
  (section 5.3) was added at review time so ownership can move back when the owner stops presenting.

## 2. Reported Symptoms

Two symptoms, one per attempt:

1. **No menu, no FPS overlay.** Pressing Insert did nothing at all. The Vulkan overlay never initialised
   (`menuOverlayIsVulkan` stayed false, no `MenuOverlayVk::QueuePresent` lines in the log).
2. **Black screen after the first fix.** With the Vulkan hook guard made per-thread, the menu drew, but the game
   window closed and reopened (a fresh `MenuOverlayBase::Init`) and stayed black. The kernel log shows an Xid 13
   "WIDTH CT Violation" for `acs.exe` in the same second, i.e. `VK_ERROR_DEVICE_LOST`.

## 3. Evidence

### 3.1 The game thread's `VkDevice` was never captured

`VulkanSpoofing::hkvkCreateDevice` returns early while `State::vulkanSkipHooks` is set, and the guard used to be a
single process-wide flag. The `getGpuInfo` worker's D3D12 capability probe holds it (`ScopedSkipVulkanHooks`), so
when the game thread created its own `VkDevice` inside that window the call hit the same early return: no
`HookDevice`, therefore no `vkCreateSwapchainKHR` / `vkQueuePresentKHR` hooks, therefore no overlay at all.

The working log (per-thread guard) shows the skip and the capture coming from two different threads ~180 ms apart;
with a process-wide flag the second pair never arrives:

```
[19:04:08.420835] [I] VulkanSpoofing::hkvkCreateDevice Skipping because DXVK/VKD3D is creating a D3D device
[19:04:08.601696] [D] hkvkCreateDevice _PD captured: 15106BF8
[19:04:08.601736] [D] hkvkCreateDevice _device captured: 15318940
[19:04:08.602186] [D] HookDevice Hooking VkDevice
```

The same line appears again 11 ms later for the `Dx11wDx12` bridge's second device, which must also be skipped on
*its* thread only:

```
[19:04:08.612418] [I] VulkanSpoofing::hkvkCreateDevice Skipping because DXVK/VKD3D is creating a D3D device
```

### 3.2 Two Vulkan devices, two swapchains, one overlay

`Dx11wDx12` means DXVK presents the game's D3D11 backbuffer through a hidden 1x1 swapchain while vkd3d-proton owns
the real 1920x1080 one:

```
info:  Presenter: Actual swapchain properties:
info:    Format:          VK_FORMAT_R8G8B8A8_UNORM
info:    Present mode:    VK_PRESENT_MODE_IMMEDIATE_KHR (dynamic: yes)
info:    Buffer size:     1x1
info:    Image count:     3
```

```
6423.741:026c:02a4:info:vkd3d-proton-salkim:d3d12_command_queue_init: Ignoring priority 0x64.
6423.741:026c:02a4:info:vkd3d-proton-salkim:dxgi_vk_swap_chain_init: Creating swapchain (1920 x 1080), BufferCount = 5.
```

The overlay kept one `VkDevice`, one render pass, one set of framebuffers and one ImGui Vulkan backend, and it
re-targeted all of them to whichever device created a swapchain last. The two device handles are visible 12 ms
apart, and the rebuild that follows is unconditional:

```
[19:04:09.303807] [D] hkvkCreateSwapchainKHR _device captured: 15318940
[19:04:09.303812] [D] MenuOverlayVk::CreateSwapchain MenuOverlayBase::Handle() != _hwnd
[19:04:09.303817] [D] MenuOverlayVk::CreateSwapchain MenuOverlayBase::Init(400BA)
[19:04:09.315733] [D] hkvkCreateSwapchainKHR if (result == VK_SUCCESS && device != VK_NULL_HANDLE && ...
[19:04:09.315786] [D] hkvkCreateSwapchainKHR _device captured: 19531D0
[19:04:09.315800] [D] CreateVulkanObjects _vulkanObjectsCreated, releasing objects
```

DXVK recreates its hidden 1x1 swapchain on every present, so that rebuild was not a one-off: the overlay could
switch device, extent and ImGui backend while the other thread was drawing the menu.

### 3.3 Device lost and Xid 13

```
Dec 06 13:30:11 NASSAR kernel: NVRM: Xid (PCI:0000:01:00): 13, pid=158051, name=acs.exe, Graphics Exception on GPC 0: WIDTH CT Violation. Coordinates: (0x10, 0x0)
Dec 06 13:30:11 NASSAR kernel: NVRM: Xid (PCI:0000:01:00): 13, pid=158051, name=acs.exe, Graphics Exception: ESR 0x500420=0x80000010 0x500434=0x10 0x500438=0x1800 0x50043c=0x0
Dec 06 13:30:11 NASSAR kernel: NVRM: Xid (PCI:0000:01:00): 13, pid=158051, name=acs.exe, Graphics Exception on GPC 1: WIDTH CT Violation. Coordinates: (0x18, 0x0)
Dec 06 13:30:11 NASSAR kernel: NVRM: Xid (PCI:0000:01:00): 13, pid=158051, name=acs.exe, Graphics Exception on GPC 2: WIDTH CT Violation. Coordinates: (0x8, 0x0)
Dec 06 13:30:11 NASSAR kernel: NVRM: Xid (PCI:0000:01:00): 13, pid=158051, name=acs.exe, Graphics Exception: channel 0x00000020, Class 0000c797, Offset 00000000, Data 00000000
```

An identical Xid 13 hit `acs.exe` earlier the same day (`13:21:15`, `pid=154872`). "WIDTH CT Violation" means a
draw wrote past the right edge of its colour target: a 1920-pixel framebuffer was used with a render area (or into
an image) of another extent. Once the context is gone, `MenuOverlayVk::QueuePresent` reports the failed submit
through `LOG_ERROR("vkQueueSubmit error: {0:X}", qResult)`, i.e. `FFFFFFFC` (`VK_ERROR_DEVICE_LOST` = -4), and
`hkvkQueuePresentKHR` returns false. That exact pair was already
seen on this machine in the F11 resize case
(`docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md`, section 3.1); the crash-run `OptiScaler.log` for this
report was overwritten by the next game start, so the kernel log above is the surviving proof of the device loss.

## 4. Validity Assessment & Root Cause

Genuine code defects in `OptiScaler/State.h`, `OptiScaler/menu/menu_overlay_vk.cpp` and
`OptiScaler/menu/MenuOverlayVkPolicy.h`, not a configuration problem. `OverlayMenu=false` hides both of them: it
skips the overlay entirely.

1. **Process-wide hook guard.** `vulkanSkipHooks` guarded *this thread's* device creation but was shared by the
   whole process, so an unrelated thread's probe suppressed the game's own `VkDevice` capture. This is the same
   mistake that `vulkanCreatingSC` had (`docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md`); it is now
   `static inline thread_local`.
2. **Unlocked overlay state.** Only `DestroyVulkanObjects` took a lock. A swapchain rebuild on one thread could swap
   the framebuffers, render pass and extent while another thread was inside `ImGui_ImplVulkan_RenderDrawData`, and
   `ShouldDraw` cannot prevent that because both threads present their own swapchain. With the `Dx11wDx12` bridge
   both do, every frame.
3. **Ownership never released.** One overlay cannot serve two devices at once, so only the owner may draw on it.
   Taking over on size alone (`candidateArea >= overlayArea`) keeps the hidden 1x1 DXVK swapchain away from the
   overlay, but an owner whose swapchain or device goes away would then never present again: the menu would be gone
   for the rest of the session. The DX overlay releases its window on the same condition
   (`MenuWindowOwnerPolicy`, one second without a present,
   `docs/issues/FG/FG-MENU-SECONDARY-WINDOW-WNDPROC-RECURSION.md`).

## 5. Fix

All three changes are in this PR; the Streamline `_initMutex` that originally travelled with them was split into
its own PR (`docs/issues/FG/FG-STREAMLINE-DOUBLE-INIT-RACE.md`).

### 5.1 Per-thread hook guard

`OptiScaler/State.h`: `static inline thread_local bool vulkanSkipHooks = false;`. Every place that sets it creates
its devices on its own thread (the `IdentifyGpu` probe, `WithDx12`, `IFeature_VkwDx12`, antilag), and DXVK /
vkd3d-proton create the `VkDevice` on the calling thread.

### 5.2 One lock for the overlay

`OptiScaler/menu/menu_overlay_vk.cpp`: one `std::recursive_mutex _vkObjectsMutex` serialises `CreateSwapchain`,
`QueuePresent` and `DestroyVulkanObjects`. Recursive because `CreateSwapchain` reaches `DestroyVulkanObjects`
through `CreateVulkanObjects` on the same thread, and `DestroyVulkanObjects` is also called from shutdown.

### 5.3 Single owner with stale release

`OptiScaler/menu/MenuOverlayVkPolicy.h`:

```cpp
constexpr bool ShouldTakeOver(bool hasObjects, bool sameDevice, uint64_t candidateArea, uint64_t overlayArea,
                              bool ownerStale = false)
{
    if (!hasObjects || sameDevice)
        return true;

    if (candidateArea >= overlayArea)
        return true;

    // Never hand a larger owner to DXVK's hidden 1x1 real11 swapchain during a loading stall.
    if (candidateArea <= 1)
        return false;

    return ownerStale;
}
```

`menu_overlay_vk.cpp` keeps the owner's last menu draw in `_vkLastOwnerPresent` (set whenever the overlay draws on
`_vkSwapchain`, and on every new owner so a fresh owner is not immediately stale) and computes

```cpp
const bool ownerStale = _vkLastOwnerPresent.time_since_epoch().count() == 0 ||
                        (std::chrono::steady_clock::now() - _vkLastOwnerPresent) > std::chrono::milliseconds(1000);
```

A foreign swapchain then takes the overlay over when it is at least as large as the current one **or** when it is a
visible smaller swapchain and the owner has not presented for a second; a smaller foreign swapchain with a live owner,
and the hidden 1x1 swapchain even with a stale owner, are ignored. Both decisions are logged (`Taking over the overlay
with swapchain ... owner stale: ...` / `Ignoring swapchain ...`), so a report shows which branch ran. The 1x1 guard
was added after a loading stall let DXVK's hidden real11 swapchain steal the overlay and leave the menu/FPS overlay
invisible; see `docs/issues/FG/FG-VK-OVERLAY-HIDDEN-1X1-TAKEOVER.md`.

Limit: the stale check runs only when the other device creates a swapchain, because taking the overlay over needs that
swapchain's create info. If the other device's swapchain was refused once and is never recreated, the menu does not
move after the owner stops presenting; it moves at that device's next `vkCreateSwapchainKHR`. Unlike the DX overlay
(`MenuWindowOwnerPolicy`), there is no per-present release.

## 6. Tests

- `tests/vk_overlay_owner_unit.cpp` - truth table for `ShouldTakeOver`, including the stale cases
  (stale + visible smaller foreign -> take over, stale + hidden 1x1 -> ignore, not stale + smaller foreign -> ignore,
  not stale + equal foreign -> take over, same device -> take over): **11/11 checks passed**.
- `tests/fixes_regression_guard_unit.cpp` - read-only source assertions: `vulkanSkipHooks` is
  `static inline thread_local`, exactly one `_vkObjectsMutex`, `_vkDevice` and `_vkLastOwnerPresent` are tracked,
  `CreateSwapchain` calls `ShouldTakeOver` with `ownerStale`, plus the `MenuOverlayVkPolicy.h` truth table:
  **20/20 checks passed**.
- Verified in game: the menu and FPS overlay appear on Assetto Corsa through the `Dx11wDx12` bridge, and no Xid 13
  follows a swapchain rebuild on the other device.

## 7. References

- `.agents/rules/optiscaler-architecture.md`, section 9 (Linux / Proton Vulkan overlay and swapchain wrapping).
- `docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md` - the same overlay, the `vulkanCreatingSC` per-thread
  lesson, the `vkQueueSubmit error: FFFFFFFC` / Xid 13 pattern, and the `winevulkan` hang that is not OptiScaler.
- `docs/issues/FG/FG-MENU-SECONDARY-WINDOW-WNDPROC-RECURSION.md` - `MenuWindowOwnerPolicy`, the one-second owner
  release this fix mirrors.
- `docs/issues/FG/FG-STREAMLINE-DOUBLE-INIT-RACE.md` - the Streamline `_initMutex`, split into its own PR.
- [DLSS Unlocked #77](https://github.com/ShyVortex/DLSS-Unlocked/issues/77) - the maintainer's related overlay
  fix (`fix/linux-vk-overlay-present-queue`: present on vkd3d-proton's own queue).
