# Frame Generation: Assetto Corsa OptiFG Stack Overflow and Overlay Visibility Fixes

## 1. Overview & Environment

Continuation of [FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md](FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md) after the boot crash
and overlay-conflict fixes. With those fixes the game booted, but OptiFG still did not activate:

- Streamline `slInit` returned error `24` (`ExceptionHandler`), with a minidump showing `STATUS_STACK_OVERFLOW`
  (`0xC00000FD`) on thread 432.
- CSP's `NVSDK_NGX_D3D11_Init_with_ProjectID` failed with a fatal exception before OptiScaler intercepted it.
- Once DLSS-G did start, the FPS/menu overlay disappeared while DLSS-G was active and the Linux RSYNC error spam
  bypassed its existing throttle.

Environment: CachyOS, NVIDIA RTX 3060 (Ampere GA106), Proton `wineland-11.0-20261202`, Assetto Corsa with CSP,
OptiScaler `version.dll` (D3D11 game through the `Dx11wDx12` bridge: DXVK for DX11, vkd3d-proton for DX12/FG),
`FGInput=upscaler`, `FGOutput=dlssg`, and sdli1995 `dlssg_sm86` in Ampere MFG internal mode.

## 2. Root Cause 1: Proxy `GetModuleHandleW` / OptiScaler `LoadLibraryW` Recursion

The Streamline minidump (`sl-sha-b742680bf.dmp`) recorded exception `0xC00000FD` at
`OptiScaler/dlssg_sm86/dlssg_sm86.dll+0x68D67` (`__chkstk`) with 96 repetitions of the same call chain:

1. Streamline calls `LoadLibraryExW("nvngx_dlssg.dll")`.
2. `dlssg_sm86.dll`'s LoadLibrary hook enters `prepareLoadRequest()`, which calls `GetModuleHandleW("nvngx_dlssg.dll")`
   to adopt an already-loaded runtime.
3. OptiScaler's `KernelHooks::hk_K32_GetModuleHandleW` handles `nvngx_dlssg.dll` specially. In Ampere internal mode
   (`activeFgNvngx == FGNvngxReplacement::None`) and with `NVNGX_DLSSG_Path` set, it lazily loads the runtime via
   `LoadLibraryW(NVNGX_DLSSG_Path)`.
4. That `LoadLibraryW` re-enters `dlssg_sm86.dll`'s hook, which calls `GetModuleHandleW("nvngx_dlssg.dll")` again.

Each iteration consumes ~9 KB of stack; after ~96 iterations `__chkstk` hits the guard page. The same recursion also
killed CSP's NGX initialization on the game's render thread, so OptiScaler never received the DLSS upscaler calls.

**Fix (dlssg_sm86 proxy, `src/proxy/loader.cpp`):** replace the `GetModuleHandleW` checks for `nvngx_dlssg.dll`,
`nvngx_dlss.dll` and `nvngx_dlssd.dll` with `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, ...)`.
`GetModuleHandleExW` is not hooked to lazily call `LoadLibraryW`; it is a pure lookup, so it breaks the cycle while
still allowing the proxy's `LoadLibraryW` hook to substitute its bundled runtime. This fix lives in the
[A7mdwassa/dlssg_sm86](https://github.com/A7mdwassa/dlssg_sm86) reconstruction fork (offered to sdli1995; not in the
released sdli1995 0.4.3-bugfix2 proxy).

**Fix (OptiScaler side, `OptiScaler/hooks/Kernel_Hooks.cpp`):** the released 0.4.3-bugfix2 mod still calls
`GetModuleHandleW` from its loader hook. Both `hk_K32_GetModuleHandleA` and `hk_K32_GetModuleHandleW` now guard the
lazy `LoadLibraryW(NVNGX_DLSSG_Path)` with a `thread_local` reentrancy guard (`s_nvngxDlssgLazyLoadActive`). A
reentrant `GetModuleHandleW` during that load returns the pure lookup result (`nullptr`) without calling
`LoadLibraryW` again, so the proxy's loader finishes its own request; normal non-reentrant lazy loads are unchanged.

Regression tests: `tests/kernel_hooks_lazy_load_unit.cpp` checks the guard in both hooks and models the reentrant
path; `tests/native/proxy_logic_test.cpp` in the mod's tree (`proxy_windows_loadlibrary_hook_does_not_reenter_getmodulehandlew`)
covers the proxy-side `GetModuleHandleExW` lookup. The live run in section 6 used the rebuilt fork proxy
(`dlssg_sm86.dll` with the `GetModuleHandleExW` change) with the genuine `sm86_backend.dll`; the OptiScaler-side
guard additionally covers the released sdli1995 0.4.3-bugfix2 binary.

## 3. Root Cause 2: vkd3d-proton Device Queue Families Not Recorded

After the recursion fix, Streamline `slInit` succeeded and the SM86 backend installed with feature 11
(`DLSS-G interpolation state changed from disabled to enabled, numFramesToGenerate=3`). The Vulkan overlay, however,
still skipped drawing on the visible DX12 swapchain:

```
Menu overlay: present queue 194DD78 (family unknown), overlay queue 194DD38 (family 0) -> skip (menu not drawn)
```

`WithDx12::GetD3D12DeviceFromD3D11()` creates the D3D12 interop device while `ScopedSkipVulkanHooks` is active.
`hkvkCreateDevice()` only called `MenuOverlayVk::RecordDeviceQueues()` inside its `if (!vulkanSkipHooks)` block, so
vkd3d-proton's VkDevice (and all its queues, including the swapchain present queue) was absent from the queue-family
table. `MenuOverlayVkPolicy::SubmitQueueFor()` therefore returned `Skip` for every present on the DX12 swapchain.

**Fix (`OptiScaler/hooks/Vulkan_Hooks.cpp`):** call `MenuOverlayVk::RecordDeviceQueues(*pDevice, &localCreteInfo)`
for every successful device creation when the overlay is enabled, before the `!vulkanSkipHooks` guard. The guard still
suppresses spoofing and device capture for D3D-created Vulkan devices, but queue-family recording now covers both
DXVK's device and vkd3d-proton's device. The log then reports:

```
MenuOverlayVk::RecordDeviceQueues Device 194DCF0 queue 194DD78: family 0, index 4
Menu overlay: present queue 194DD78 (family 0), overlay queue 194DD38 (family 0) -> present queue
```

Regression test: extended `tests/vk_overlay_present_queue_unit.cpp` to assert queue recording occurs outside the
`vulkanSkipHooks` guard.

## 4. Root Cause 3: FPS Overlay Hidden While DLSS-G Is Active

`DLSSG_Dx12::Dispatch()` calls `StreamlineHooks::applyMenuDlssgInterlock(options, true)` every frame. That function
unconditionally reset `State::Instance().delayMenuRenderBy = 10` whenever DLSS-G was potentially active and the menu was
not visible. `MenuOverlayVk::QueuePresent()` decrements this counter per present and skips drawing until it reaches 0;
because the counter was reset every frame, the FPS overlay was never drawn while DLSS-G was running. The menu could
still be opened (and intentionally turns DLSS-G off while visible), but the FPS/generated-frame readout was hidden.

**Fix (`OptiScaler/hooks/Streamline_Hooks.cpp`):** only arm the delay on the Off -> On transition
(`state.dlssgLastSetMode == sl::DLSSGMode::eOff`) for the D3D-swapchain + Vulkan-overlay case
(`state.swapchainApi != API::Vulkan && state.menuOverlayIsVulkan`), where the proxy's own `DLSSG_Dx12::Dispatch`
re-arms it every frame. Native Vulkan DLSS-G keeps the upstream per-frame arming behavior. On the D3D path the
counter then reaches 0 after the initial present burst and the overlay remains visible while DLSS-G is active. On
menu close the interlock re-enables DLSS-G and re-arms the delay once, restoring the overlay after a few presented
frames. Regression assertion added to `tests/vk_overlay_present_queue_unit.cpp`.

## 5. Root Cause 4: Linux RSYNC Error Spam on the Proxy Log Callback

The existing suppression in `StreamlineHooks::streamlineLogCallback` caps `RSYNC: setDynamicMFGParams failed` and
`setReflexTiming failed` to five lines on Linux, but `StreamlineProxy::InitWithD3D12` passes its own
`StreamlineProxy::slLogCallback` in `sl::Preferences`, bypassing that throttle. In a DLSS-G 4X session this wrote
~150 MB of repeated errors in 15 minutes. **Fix (`OptiScaler/proxies/Streamline_Proxy.h`):** add the same Linux-only
five-line cap to `StreamlineProxy::slLogCallback`.

## 6. Verification

- Mod tree (`A7mdwassa/dlssg_sm86`, not this repository): `tests/native/proxy_logic_test.cpp` Windows MSVC/Wine
  suite reported `105 passed, 0 failed` including the `GetModuleHandleExW` recursion regression.
- `tests/kernel_hooks_lazy_load_unit.cpp`: passes (guard present in both A/W hooks; reentrant model calls lazy
  `LoadLibraryW` once and returns null on the inner lookup; plain lazy load and failure path preserved).
- `tests/vk_overlay_present_queue_unit.cpp`: passes (35 checks including scoped interlock condition and native
  Vulkan old-arming truth table).
- `tests/vk_overlay_owner_unit.cpp`: 11/11; `tests/fixes_regression_guard_unit.cpp`: 20/20;
  `tests/menu_overlay_backend_unit.cpp`: 25/25; `tests/ampere_mfg_streamline_load_order_unit.cpp`: 9/9;
  `tests/vk_overlay_resize_unit.cpp`: pass; `tests/streamline_dlssg_hook_ownership_unit.cpp`: 4/4.
- MSBuild Release x64 succeeds; clang-format 23.1.5 `--dry-run --Werror` and UTF-8 BOM checks pass on modified
  C++/header/test files.
- Live Assetto Corsa run after deploying the rebuilt `version.dll` (`adf8b0c9...`) and rebuilt `dlssg_sm86.dll`
  (`f57b89cb...`, the fork proxy with the `GetModuleHandleExW` fix) with the genuine `sm86_backend.dll`:
  - CSP's NGX init routes through `VERSION.dll` (`NVSDK_NGX_D3D11_Init_ProjectID calling NVNGXProxy::D3D11_Init_ProjectID
    result: 1`); no fatal NGX failure.
  - Streamline initializes plugins and features; `fg_gate_create_feature` feature 11 succeeds
    (`status:"0x1", succeeded:true`, `width:1920,height:1080,multi_frame_count_max:4`); `fg_gate_summary` shows
    `create_failures:0`.
  - `DLSS-G interpolation state changed from disabled to enabled (mode=eOn, numFramesToGenerate=3)`.
  - `DLSSG_Dx12::Dispatch Result: Ok` and `cu_chain_launch` statuses `0`; the FPS overlay shows `(DLSSG x4)` with
    generated FPS roughly 4x base (e.g. `145.0/36.3` in the pause scene).
  - Insert opens the OptiScaler menu (which deliberately sets DLSS-G `eOff` while visible); closing it re-enables
    DLSS-G and the `(DLSSG x4)` overlay returns.
  - `setDynamicMFGParams` log lines stay at 5 for the whole run; log size stays small instead of growing by ~150 MB.

## 7. Files Changed

- `OptiScaler/hooks/Vulkan_Hooks.cpp`
- `OptiScaler/hooks/Streamline_Hooks.cpp`
- `OptiScaler/proxies/Streamline_Proxy.h`
- `tests/vk_overlay_present_queue_unit.cpp`
- `docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-PROXY-RECURSION.md` (new)
- dlssg_sm86 repo: `src/proxy/loader.cpp`, `tests/native/proxy_logic_test.cpp`, `docs/reconstructed/EVIDENCE.md`
