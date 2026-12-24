# Frame Generation / DLSS-G regression fixes (2026-12-22)

## Overview and environment

- **Date:** 2026-12-22.
- **Host environment (verified on this machine):**
  - OS: CachyOS Linux, kernel `7.3.7-2-cachyos-eac` (`uname -r`; `/etc/os-release`).
  - GPU: NVIDIA GeForce RTX 3060, driver `620.85.02` (`nvidia-smi`).
- **Scope:** regression audit of `dlssg-release-0.4.3-bugfix2-x64` since `051d4c8` and
  `OptiScaler-NR-PreSR-MFG` since `048647a`, followed by fixes and regression tests.
- **Verification environment:** Linux portable/unit tests, PowerShell 7 parser and YAML parsing;
  no live game or GPU frame-generation run was performed for this document.

## 1. `AmpereMfgSpoofArchValue=Auto` lost on reload

- **Symptom:** selecting **Auto (Turing -> Blackwell, Ampere -> Ada)** and restarting reverted the menu to
  **Default (Auto, key omitted)** and omitted `SpoofArchValue` from the companion INI.
- **Validity:** genuine bug. `Config::readString()` maps every `"auto"` value to `std::nullopt`, so the explicit
  Auto branch in `Config::Reload()` was unreachable even though `SaveIni()` writes `AmpereMfgSpoofArchValue=Auto`.
- **Solution:** read `[DLSSG] AmpereMfgSpoofArchValue` with the raw SimpleIni lookup (`ini.GetValue`, default
  `"default"`) before canonicalising `Auto`/`Ada`/`Blackwell`; update the source-wiring test to require the raw read
  and reject the old `readString` call.
- **Tests:** `tests/dlssg_sm86_open_source_unit.cpp`.

## 2. Both Linux CuModule bridges disabled with OptiScaler `LinuxCuModuleBridge=false`

- **Symptom:** with OptiScaler's own `[DLSSG] LinuxCuModuleBridge=false` and the open-source proxy companion INI
  defaulting to `LinuxCuModuleBridge=false`, neither CuModule bridge ran; Linux DLSS-G fails with `0xBAD00002`.
- **Validity:** genuine cross-repo configuration bug. The proxy bridge setting was independent of OptiScaler's
  bridge setting and made both false possible by default.
- **Solution:**
  - `AmpereMfgOpenSourceCuModuleBridge` now uses `SoftDefault` semantics and ships as `auto` in `OptiScaler.ini`:
    `auto` keeps the proxy bridge off while OptiScaler's bridge is on and turns it on when OptiScaler's bridge is
    explicitly off; explicit `true`/`false` still override (explicit false with OptiScaler's bridge off is an
    intentional no-bridge baseline).
  - Added the pure helper `AmpereMfgLoader::OpenSourceProxyCuModuleBridgeEnabled()` and used it in the companion INI
    writer and menu.
  - Updated `OptiScaler.ini`, `docs/issues/FG/FG-DLSSG-SM86-OPEN-SOURCE-RECONSTRUCTION.md` and comments.
- **Tests:** helper matrix in `tests/sdli1995_043_ini_unit.cpp`; source/INI wiring in
  `tests/dlssg_sm86_open_source_unit.cpp`; `tests/sm86_packaging_pin_unit.cpp` updated.

## 3. “Try proxy CuModule bridge” was a silent no-op on RTX 20 and Internal mode

- **Symptom:** the menu offered the proxy-bridge toggle even when the generated INI had
  `[Compatibility] SpoofArchToGame=0` (Turing or `AmpereMfgMode=Internal`), where the proxy does not install the
  NVAPI hook that owns its CuModule bridge.
- **Validity:** genuine wiring/UI bug. `FormatIniContent030` writes `SpoofArchToGame=0` for Turing/Internal, and
  `arch_spoof::installLocked()` only installs the NVAPI hook when spoofing is enabled; `resolveInterface()` has no
  other call site.
- **Solution:** added `AmpereMfgLoader::OpenSourceProxyBridgeHookSupported()` mirroring the INI decision (explicit
  `1`/`true` enables; `0`/`false` disables; otherwise unavailable on Turing/internal). The menu now disables the
  checkbox when the proxy hook cannot exist and explains how to enable it; the configured value is preserved. The
  checkbox is only drawn when `State::Instance().isRunningOnLinux` is true, because the proxy CuModule bridge never
  runs on Windows.
- **Tests:** helper cases in `tests/sdli1995_043_ini_unit.cpp`; menu/helper wiring in
  `tests/dlssg_sm86_open_source_unit.cpp`.

## 4. Streamline menu delay regression on D3D12/VKD3D-Proton native DLSS-G

- **Symptom:** with the Vulkan overlay active on a D3D12/vkd3d-proton game using native Streamline DLSS-G, the
  menu/FPS overlay was hidden while DLSS-G was active.
- **Validity:** genuine bug. `hkvkQueuePresentKHR` sets `State::swapchainApi = Vulkan` whenever
  `!usesDxvk` (true for vkd3d-proton D3D12) and the next wrapped DXGI present resets it to DX12; an intervening
  per-frame `hkslDLSSGSetOptions()` saw `swapchainApi == Vulkan`, so the new `d3dSwapchainVulkanOverlay` guard was
  false and re-armed `delayMenuRenderBy = 10` every frame; `MenuOverlayVk::QueuePresent()` decrements it once per
  present and skips drawing until zero.
- **Solution:** added persistent `State::d3dSwapchainPresented` (set by D3D `wrapped_swapchain`/`api`/`swapchainApi` paths and `hkvkQueuePresentKHR` before it overwrites `swapchainApi=Vulkan`); `applyMenuDlssgInterlock()` now uses `menuOverlayIsVulkan && d3dSwapchainPresented` instead of the transient `swapchainApi`, so D3D+Vulkan-overlay arms `delayMenuRenderBy=10` only on Off→On while native Vulkan keeps per-frame arming. Updated regression tests model the persistent flag and assert the transient expression is gone.
- **Tests:** `tests/vk_overlay_present_queue_unit.cpp` (48 checks).

## 5. Vulkan/DX overlay backend ownership and fallback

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
- **Solution:** `MenuOverlayVk::DestroyVulkanObjects()` now takes the overlay lock, shuts down the active Vulkan
  ImGui backend if it owns it, and only then clears `menuOverlayIsVulkan`, `_vulkanObjectsCreated` and device state;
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
- **Tests:** `tests/menu_overlay_backend_unit.cpp` (58/58), `tests/vk_overlay_owner_unit.cpp` (14/14),
  `tests/vk_overlay_present_queue_unit.cpp` (48 checks), `tests/vk_overlay_resize_unit.cpp`,
  `tests/fixes_regression_guard_unit.cpp` (23/23).

## 6. `nvsmooth30_packaging_source_unit` regression

- **Symptom:** Test 6 (“no commit SHA is pinned”) failed on HEAD because the new 64-hex SHA-256 pins contain a
  40-hex substring matched by `[0-9a-f]{40}`.
- **Validity:** genuine test regression; test passes unchanged against `048647a`.
- **Solution:** strip 64-hex SHA-256 values before searching for hard-coded 40-hex commit SHAs in the script and
  workflow.

## 7. sdli1995 packaging temp cleanup and `-UpdateAmpereMfg` persistence

- **Symptom:** every sdli1995 download/extract left `%TEMP%\dlssg-sm86-<guid>` behind (zip + extracted ~145 MB), and
  `-UpdateAmpereMfg` did not update the local `dlssg_for_sm86` copy, so the next run without the flag failed again.
- **Validity:** genuine packaging bug.
- **Solution:** wrapped the `-IncludeAmpereMfg` block in `try/finally` with cleanup of `$sm86Work`; after
  verifying the extracted `version.dll` states the pinned version, `-UpdateAmpereMfg` replaces the local
  `dlssg_for_sm86` directory with the verified release and stages from it. Added source assertions to
  `tests/sm86_packaging_pin_unit.cpp`.

## 8. `AmpereMfgLoader::TrySetup()` early latch

- **Symptom:** `s_setupAttempted = true` was set before GPU vendor/architecture guards; an early probe with
  incomplete/re-entrant GPU info permanently blocked the later worker retry and reported a false “requires an
  NVIDIA GPU” error.
- **Solution:** latch only after the GPU guards pass, before locating/loading the DLL. Residual loader-lock risk of
  calling `TrySetup()` synchronously from `Streamline_Proxy::InitWithD3D12/11` remains documented for live
  Proton testing.

## 9. Open-source menu help labels

- **Symptom:** separator help, preset/kernel/SR/RR help and the locked HardwareBilinear tooltip still called the
  open-source reconstruction “sdli1995”.
- **Solution:** variant-aware separator help (`dlssg_sm86-open-source` when that variant is loaded) and neutral
  “0.4.1 and newer” / “0.4.3+” wording for shared controls, including
  `AmpereMfgStatusText::HardwareBilinearIgnoredText`.

## 10. Submodule proxy regressions (dlssg-release)

Fixed in `dlssg-release` commit `2764a7b` and recorded in the OptiScaler submodule pointer:

- Early `[DLSSG] LinuxCuModuleBridge` application in proxy `DllMain` via the shared pure parser before the NVAPI
  hook can resolve bridge interfaces (plus diagnostic text mentioning `1`/`0`).
- `[DLSSG] LinuxCuModuleBridge -> "Auto"` factory mapping in `ini_engines.h`, eliminating the spurious
  `configuration_warning` under `Engine=XeSS`.
- Adjacent `version\0` + `0.4.3-bugfix2\0` binary marker so OptiScaler's `ReadEmbeddedModVersion()` no longer
  depends on linker string-layout proximity.

## Verification summary

- **dlssg-release:** `cmake --build build -j`; `ctest --test-dir build --output-on-failure` (native 105 passed +
  Python 34 tests); Windows MSVC/Wine PE suite `108 passed, 0 failed`; fidelity `29/29`.
- **OptiScaler:** all affected portable unit tests and the portable sweep are run after integration; see the final
  verification output in the task summary. PowerShell scripts/YAML parsed; UTF-8 BOM and clang-format checks run on
  modified C++ files.
- **Not live-verified:** Proton/Wine swapchain/DXGI-Vulkan interop, in-game menu overlay timing, DLSS-G live
  evaluation, and packaging download/extract against GitHub.
