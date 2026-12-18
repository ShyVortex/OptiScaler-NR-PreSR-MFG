# Frame Generation: Assetto Corsa Boot Crash With OptiFG / Ampere MFG Internal Mode on Proton

## 1. Overview & Environment

- **Report**: Assetto Corsa (`acs.exe`, original launcher) fails to boot when paired with OptiScaler for OptiFG
  (`FGInput=upscaler`, `FGOutput=dlssg`) and the sdli1995 `dlssg_sm86` mod in Ampere MFG internal mode. The game
  exits before reaching the menu with a CSP crash report and a crash inside `version.dll`.
- **Test environment** (verified by command before writing this report):
  - CachyOS Linux rolling (`/etc/os-release`: `NAME="CachyOS Linux"`), kernel `7.3.7-2-cachyos-eac`.
  - NVIDIA GeForce RTX 3060 (GA106, 12 GB), driver `620.85.02` (`nvidia-smi`: `NVIDIA GeForce RTX 3060,
    620.85.02, 12288 MiB`).
  - Heroic 2.22.4 (Hajrudin), Proton `wineland-11.0-20261202`, Assetto Corsa sideload launch through Content
    Manager.
  - OptiScaler `origin/main` `358551267a202d0b60e20db8dd3c2119dd5484bd` (v0.10.15), `LogLevel 2` (Debug), D3D11
    game routed through the `Dx11wDx12` bridge (DXVK for DX11, vkd3d-proton for DX12/FG).
  - `[OptiScaler]` config: `[FrameGen] Enabled=true External=false FGInput=upscaler FGOutput=dlssg`;
    `[DLSSG] MfgUnlock=true MfgUnlocker=auto AmpereMfgMode=Internal AmpereMfgMaxFrames=4`;
    mod deployed at `OptiScaler/dlssg_sm86/dlssg_sm86.dll`.
- **Status**: fixed in source; unit tests pass. Live game verification is recorded in section 6.

## 2. Reported Symptoms

- Assetto Corsa crashes during startup (before the main menu) with an unhandled exception in `version.dll`
  (OptiScaler's proxy). The latest CSP crash report (`dmp-6c18-48352-22.zip`) faults inside the proxy after the
  overlay is initialized.
- `OptiScaler.log` shows Streamline rejecting DLSS-G before the Ampere MFG mod loads, followed by a failed
  `Dx11wDx12` FG swapchain creation, the plain DX12 swapchain fallback, and a DX12/Vulkan ImGui backend conflict.

## 3. Evidence & Root Cause

### 3.1 `slInit` runs before `AmpereMfgLoader::TrySetup()`

The `getGpuInfo` worker calls `IdentifyGpu::updateD3d12Capabilities()` before `AmpereMfgLoader::TrySetup()`.
On Proton the capability probe creates a temporary D3D12 device. That enters `D3D12_Hooks::HookDevice`, which calls
`StreamlineProxy::LoadStreamline()` and `StreamlineProxy::InitWithD3D12()` because `activeFgOutput == DLSSG`.
The first `slInit` therefore runs while `nvngx_dlssg.dll` is still the stock game runtime, not the mod's runtime.

```
[21:15:39.671374] getGpuInfo DLSS FG unlocker: ...
[21:15:39.671406] getGpuInfo HAGS ...
[21:15:40.317741] StreamlineProxy::LoadStreamline Trying to load sl.interposer.dll ...
[21:15:45.171339] SL Log: ... getSystemCaps NVIDIA driver 999.99
[21:15:45.171362] SL Log: ... getSystemCaps Adapter 0 architecture 0x170 ...
[21:15:47.210783] SL Log: ... NGX_*_GetFeatureRequirements feature: 11 FeatureSupported == AdapterUnsupported
[21:15:47.210860] SL Log: ... Disabling DLSS-G since it is not supported on current hardware
[21:15:47.223901] SL Log: ... Ignoring plugin 'sl.dlss_g' since it is not supported on this platform
[21:15:47.225010] StreamlineProxy::ResolveActiveFeature Active Streamline function slDLSSGSetOptions unavailable: 31
[21:15:47.225123] StreamlineProxy::ShutdownD3D12 Shutting down OptiScaler's Streamline D3D12 session
[21:15:47.314059] AmpereMfgLoader::TrySetup AmpereMfgLoader: Located binary at ...\OptiScaler\dlssg_sm86\dlssg_sm86.dll
[21:15:47.315617] AmpereMfgLoader::TrySetup AmpereMfgLoader: SM86/SM75 MFG loaded successfully ...
[21:15:47.450969] SL Log: ... Streamline v2.14.16 ... (second slInit on thread 436)
[21:15:47.467066] SL Log: ... JSON exception ... key 'external' not found in plugin
[21:15:47.476605] SL Log: ... JSON exception ... key 'supportedAdapters' not found in plugin
[21:15:50.832705] StreamlineProxy::InitWithD3D12 Streamline D3D12 initialization failed: 24
[21:15:50.832751] DxgiFactoryHooks::CreateSwapChainForHwnd Dx11wDx12 FG swapchain creation failed: 80070057; creating plain DX12 swapchain
```

The mod must install its `LdrLoadDll` hook and own the first `nvngx_dlssg.dll` load before Streamline's first
`slInit` evaluates feature 11. `StreamlineProxy::InitWithD3D12()` / `InitWithD3D11()` did not ensure the mod was
loaded, and the only `TrySetup()` call sat after the capability probe in `getGpuInfo`.

### 3.2 Two ImGui renderer backends initialized on the same context

Because the FG swapchain failed, `DxgiFactoryHooks` created a plain DX12 swapchain inside `Dx11wDx12SC`. Its
`Present()` path calls `MenuOverlayDx::Present()` unconditionally when `!fgHookedPresenter`:

```cpp
// OptiScaler/with_dx12/dx11_with_dx12_sc.cpp
if (!fgHookedPresenter)
    MenuOverlayDx::Present(_fgSwapChain, SyncInterval, Flags, nullptr, _dx12CommandQueue, _handle, false);
```

This bypasses the existing `IdentifyGpu::getPrimaryGpu().usesDxvk` early return in
`WrappedIDXGISwapChain4::LocalPresent()`. Under Proton, `MenuOverlayVk` also owns the menu through the Vulkan
present hook, so both backends initialize ImGui's process-wide renderer slot, `io.BackendRendererUserData`:

```
[21:15:52.524172] ClaimMenuWindow Menu window owner 0 -> 20066 ...
[21:15:52.524182] MenuOverlayDx::Present
[21:15:52.524200] MenuOverlayDx::Present D3D12Device captured
[21:15:52.557...] CreateVulkanObjects ... ImGui_ImplVulkan_Init result: true
[21:15:52.735...] crash in version.dll on the next DX12 present
```

`ImGui_ImplVulkan_Init()` overwrites `io.BackendRendererUserData` with its Vulkan backend data. The next
`RenderImGui_DX12()` calls `ImGui_ImplDX12_NewFrame()` / `ImGui_ImplDX12_CreateDeviceObjects()` on that pointer and
faults. In addition, `MenuOverlayVk::CreateVulkanObjects()` and `CreateSwapchain()` called
`ImGui_ImplVulkan_Shutdown(false)` whenever `BackendRendererUserData != nullptr`, without checking that the active
backend was actually Vulkan (`io.BackendRendererName == "imgui_impl_vulkan"`).

### 3.3 Hidden 1x1 DXVK swapchain steals the Vulkan overlay during loading

Once the game booted, a separate Vulkan-overlay ownership defect still hid the menu and FPS overlay mid-boot.
During a loading stall the visible 1920x1080 owner went stale and DXVK's hidden 1x1 real11 swapchain took over:

```
[22:00:17.782198] MenuOverlayVk::CreateSwapchain Taking over the overlay with swapchain ... (1x1, owner stale: true)
```

The overlay then drew onto the hidden 1x1 swapchain, which DXVK recreates every present, while the visible swapchain
was never recreated to trigger a hand-back. Pressing Insert toggled the internal ImGui state but could not make the
invisible target visible. This is fixed in `MenuOverlayVkPolicy::ShouldTakeOver` and documented separately in
`docs/issues/FG/FG-VK-OVERLAY-HIDDEN-1X1-TAKEOVER.md`.

## 4. Validity Assessment

Genuine defects in `OptiScaler/proxies/Streamline_Proxy.h`, `OptiScaler/dllmain.cpp`,
`OptiScaler/menu/menu_overlay_dx.cpp`, and `OptiScaler/menu/menu_overlay_vk.cpp`, not misconfiguration. The config
in the log is valid, the mod DLL exists, and the failure is deterministic from the startup sequence. `OverlayMenu=false`
hides the crash but loses the menu/FPS overlay; it does not fix the Streamline ordering defect that prevents the
sideloaded runtime from serving OptiFG.

## 5. Fix

### 5.1 Load the Ampere MFG mod before Streamline evaluates DLSS-G

- `OptiScaler/proxies/Streamline_Proxy.h`: forward-declare `AmpereMfgLoader::TrySetup()` (avoids an include cycle)
  and call it in `InitWithD3D12()` and `InitWithD3D11()` right after the initialized check, before
  `LoadStreamline()`, when `State::Instance().ampereMfgInternalActive` is true.
- `OptiScaler/dllmain.cpp`: move the existing `AmpereMfgLoader::TrySetup()` call above
  `IdentifyGpu::updateD3d12Capabilities()` in `getGpuInfo()` so the worker's D3D12 capability probe can never trigger
  `slInit` first. `TrySetup()` is self-gating and serialized by a recursive mutex with `s_setupAttempted`, so the
  later worker call is an idempotent no-op.

### 5.2 Give the ImGui renderer backend a single owner

- `OptiScaler/menu/MenuOverlayBackendPolicy.h` (new pure policy header, registered in `OptiScaler.vcxproj` and
  `.filters`):

```cpp
inline constexpr bool UseVulkanOverlay(bool usesDxvk, bool menuOverlayIsVulkan) noexcept
{
    return usesDxvk || menuOverlayIsVulkan;
}

inline constexpr bool IsVulkanImGuiBackend(std::string_view backendName) noexcept
{
    return backendName == "imgui_impl_vulkan";
}
```

- `OptiScaler/menu/menu_overlay_dx.cpp`: `MenuOverlayDx::Present()` returns immediately when
  `MenuOverlayBackendPolicy::UseVulkanOverlay(IdentifyGpu::getPrimaryGpu().usesDxvk,
  State::Instance().menuOverlayIsVulkan)` is true, before `ClaimMenuWindow()` or any DX11/DX12 backend initialization.
  This mirrors the existing DXVK skip in `WrappedIDXGISwapChain4::LocalPresent()` and covers the `Dx11wDx12` fallback.
- `OptiScaler/menu/menu_overlay_vk.cpp`: `IsVulkanImGuiBackendActive()` requires an existing ImGui context plus both
  `BackendRendererUserData != nullptr` and `BackendRendererName == "imgui_impl_vulkan"`. Vulkan shutdown runs only for
  its own backend; if another renderer (DX11/DX12) is active, `CreateVulkanObjects()` and `CreateSwapchain()` log a
  warning and skip Vulkan initialization instead of overwriting or freeing foreign backend data.
- `OptiScaler/menu/MenuOverlayVkPolicy.h`: a foreign 1x1 hidden swapchain can never take over from a larger owner, even
  when the owner has not presented for a second; visible smaller swapchains retain the stale-owner release path.

## 6. Verification

- `tests/menu_overlay_backend_unit.cpp`: 25/25 checks pass (policy truth table, context-safe ImGui backend guards, DX
  skip ordering, Vulkan shutdown/init guards).
- `tests/ampere_mfg_streamline_load_order_unit.cpp`: 9/9 checks pass (forward declaration and ordering in both
  Streamline initializers and `getGpuInfo`).
- `tests/vk_overlay_owner_unit.cpp`: 11/11 checks pass (hidden 1x1 stale takeover refused; visible 720p stale takeover
  still allowed).
- `tests/fixes_regression_guard_unit.cpp`: 20/20 checks pass.
- Existing related suites (`menu_window_owner_unit`, `vk_overlay_resize_unit`, `vk_overlay_present_queue_unit`,
  `streamline_init_lock_unit`, `dx11_bridge_present_queue_unit`, `ampere_mfg_mode_config_unit`,
  `ampere_mfg_internal_control_unit`, `nvsmooth30_load_order_unit`) pass.
- MSBuild Release x64 succeeds (`msbuild_rc=0`); clang-format 23.1.5 `--dry-run --Werror` and UTF-8 BOM checks pass on
  all modified C++/project files.
- Live Assetto Corsa run through Heroic after deploying the rebuilt `version.dll`: game booted and stayed alive for
  several minutes with no new CSP crash report; `AmpereMfgLoader::TrySetup` ran before `LoadStreamline`; the Vulkan
  overlay stayed on the visible 1920x1080 swapchain, never took over the 1x1 hidden swapchain, and inserted menu
  open/close toggles worked. Streamline itself still logs a pre-existing `InitWithD3D12 ... failed: 24` (also present
  on v0.10.6 before these changes), so OptiFG did not activate in this run; this is independent of the boot/overlay
  crashes fixed here.

## 7. Files Changed

- `OptiScaler/menu/MenuOverlayBackendPolicy.h` (new)
- `OptiScaler/menu/MenuOverlayVkPolicy.h`
- `OptiScaler/menu/menu_overlay_dx.cpp`
- `OptiScaler/menu/menu_overlay_vk.cpp`
- `OptiScaler/proxies/Streamline_Proxy.h`
- `OptiScaler/dllmain.cpp`
- `OptiScaler/OptiScaler.vcxproj`
- `OptiScaler/OptiScaler.vcxproj.filters`
- `tests/menu_overlay_backend_unit.cpp` (new)
- `tests/ampere_mfg_streamline_load_order_unit.cpp` (new)
- `tests/vk_overlay_owner_unit.cpp`
- `tests/fixes_regression_guard_unit.cpp`
- `docs/issues/FG/FG-VK-OVERLAY-HIDDEN-1X1-TAKEOVER.md` (new)
- `docs/issues/FG/FG-VK-OVERLAY-TWO-DEVICE-DEVICE-LOST.md`
