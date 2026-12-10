# Linux / Proton: Vulkan Overlay Submits on a Queue It Does Not Own (GPU Fault at Startup)

Status: **fix confirmed in game by two testers (2026-12-08), branch `fix/linux-vk-overlay-present-queue`
(0.10.7-pre3 / 0.10.9-pre2)**. The queue race stays the most likely cause; the fault has not come back since.
Report: [DLSS Unlocked #77](https://github.com/ShyVortex/DLSS-Unlocked/issues/77) (found while testing the pacing fix,
see `FG-LINUX-SL214-MFG-PACING.md`).

## 1. Overview & Environment

**Reporter (iacob-mihail), from the issue:**

| Item | Value |
|---|---|
| OS | Arch Linux, kernel 7.3.5, KDE Plasma 6.8.3 (Wayland) |
| GPU | RTX 4070 Laptop GPU (hybrid with AMD Radeon 780M iGPU, `prime-run`) |
| Driver | NVIDIA 620.73.04 (open kernel modules) |
| Proton | GE-Proton11-12 |
| Game | The Witcher 3 (DX12 on vkd3d-proton), Streamline 2.14.1, DLSS-G |
| OptiScaler | 0.10.6 and 0.10.7-pre1 (`9964bd38`), dxgi proxy, `[DLSSG] MfgUnlock=true` (RTX 40 unlocker) |

**Maintainer machine (queried with `uname -r`, `/etc/os-release`, `nvidia-smi`):** CachyOS, kernel 7.3.7-2-cachyos,
NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver 580.196.07. The fault has not been reproduced there.

## 2. Reported Symptoms

- With `[Menu] OverlayMenu=auto` The Witcher 3 stops at startup (intro / menus, DLSS-G still `eOff`). Seen on 0.10.6 and
  0.10.7-pre1. `OverlayMenu=false` avoids it.
- Run of 2026-12-06 (pre1, `LogLevel=0`):
  - kernel: `NVRM: Xid 69 ... Class Error: channel 0x4, Class 0000c997, Offset 00001b0c, Data 90100369, ErrorCode 0000000c`
    and `Xid 32 ... channel 0x4 intr0 00040000` at 13:32:27.
  - OptiScaler: the overlay's last `vkQueueSubmit` (13:32:27.4446) returns only at 13:32:28.341 with
    `VK_ERROR_DEVICE_LOST` (`FFFFFFFC`); the next swapchain recreation logs `vkDeviceWaitIdle error: FFFFFFFC`.
  - About 40 s later the game exits into its crash reporter.
- `winedbg bt all` while stuck: the game's main thread waits in `d3d12core` (vkd3d-proton) under `nvapi64`
  (dxvk-nvapi), called from OptiScaler's Reflex hook (`dxgi+0x1a78b1`) under `sl.reflex`. That wait follows the device
  loss; it does not cause it.
- Hellraiser: Revival starts fine with the overlay on; its log shows `MenuOverlayDx`, not `MenuOverlayVk`.

## 3. Issue Validity Assessment

- Not the resize fault of `FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md`: the window stays 1920×1200, and the render area
  already uses the stored swapchain image size. That fix (rule §9) is in this build.
- The overlay is the only OptiScaler component the toggle changes, and the device loss surfaces on its submit.
- Xid 32 is an invalid or corrupted push buffer stream, which fits two threads writing the same queue at once.

## 4. Root Cause (hypothesis)

`MenuOverlayVk::CreateVulkanObjects` takes the first graphics queue family and always uses queue index 0 of it
(`vkGetDeviceQueue(device, family, 0)`). `QueuePresent` submits the menu's command buffer there, whatever queue the
present came in on.

- On Proton the device is vkd3d-proton's. vkd3d-proton maps D3D12 command queues onto several VkQueues and submits to
  each from its own submission thread, under its own per-queue lock.
- While it calls `vkQueuePresentKHR` it holds the lock of the **present** queue only. A submit from the present hook to
  queue 0, when that is a different queue, runs concurrently with vkd3d-proton's own submits to queue 0. Vulkan requires
  external synchronisation of a `VkQueue`; breaking it can corrupt the driver's push buffer.
- Streamline's DLSS-G creates extra D3D12 queues, which makes it likelier that the swapchain queue is not VkQueue 0.
  Metro 2033 Redux (no DLSS-G) never showed this.

Secondary defect: `waitStages` only sets entry 0. A present with more than one wait semaphore passed a zero stage mask
for the others.

Not proven yet: pre3 logs the present queue against the overlay's queue so the next capture can confirm it.

## 5. Solution (0.10.7-pre3)

- `hkvkCreateDevice` records, after a successful create, the `VkQueue` handle and family of every queue the device was
  created with (`flags == 0` only, through `vkGetDeviceQueue`).
- `MenuOverlayVkPolicy::SubmitQueueFor` decides where the menu is submitted:
  - present queue is the overlay's queue → that queue (unchanged behaviour);
  - present queue's family is known and equals the overlay's family → the present queue (the command pools are
    compatible and vkd3d-proton holds its lock during the present);
  - otherwise → the menu is not drawn on that present. Another queue is never touched.
- Every wait semaphore gets a stage mask; more than 8 skips the draw.
- The present queue, its family and the overlay queue are logged once per pair.
- With the one-owner rule from `FG-VK-OVERLAY-TWO-DEVICE-DEVICE-LOST.md`
  ([PR #52](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/52)), `QueuePresent` records the owner's
  present time before the queue checks: a present skipped for an unknown queue family still counts as the owner being
  alive, so a smaller swapchain on the other device does not take the overlay over.
- Unchanged: the one-off font upload submit in `CreateVulkanObjects` (swapchain creation hook) and the DX overlay.

## 6. Test Verification

- Unit: `tests/vk_overlay_present_queue_unit.cpp`.
- In game (The Witcher 3, DX12, Streamline 2.14.1, `OverlayMenu=auto`, `LogLevel=0`):
  - Issue reporter, 0.10.9-pre2 (`5891bba`): RTX 4070 Laptop, driver 620.85.02, GE-Proton11-12, RTX 40 unlocker.
    Two launches, no hang, empty Xid log, menu opens normally, clean shutdown in both logs.
    Log: `Menu overlay: present queue 283D308 (family 0), overlay queue 283D2C8 (family 0) -> present queue`.
  - o-qn, 0.10.7-pre3 ([PR #54](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/54) thread): RTX 3080 Ti,
    driver 620.85.02, CachyOS, wineland-11.0-20261202, RTX 20/30 unlocker in External FG mode. Clean start, menu,
    exit; log: `Menu overlay: present queue 11C28198 (family 0), overlay queue 11C28158 (family 0) -> present queue`.
  - Both chose the "present queue" route: vkd3d-proton created more than one queue in family 0, so the overlay now
    submits on a queue it does not share with vkd3d-proton's submission thread.
