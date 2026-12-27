# Frame Generation: NVIDIA Reflex 2 Frame Warp Integration

## 1. Overview & Environment

This feature integrates NVIDIA Reflex 2 Frame Warp (`nvngx_latewarp.dll`, NGX feature 15) into OptiScaler for D3D12 Streamline games through the MIT-licensed submodule `external/optiscaler-reflex2` (`o-qn/optiscaler-reflex2` `v0.3.1`). No NVIDIA runtime binaries or proprietary NGX headers are included. Users supply their own `nvngx_latewarp.dll` next to the game executable or OptiScaler DLL.

Test environment:

- CachyOS Linux, kernel `7.3.9-2-cachyos`
- Proton `wineland-11.0-20261217` (`vkd3d-proton`)
- NVIDIA GeForce RTX 3080 Ti (12 GB), driver `620.85.02`
- Cyberpunk 2077 at 2560x1440 (`nvngx_latewarp.dll` version `310.7.0`)
- Windows MSVC CI builds pass on both repositories; native Windows runtime verification is still pending.

## 2. External FG Mode Exception

In External FG mode (RTX 20/30 and RTX 40 unlockers), OptiScaler normally hooks only `slInit` to redirect Streamline logs. Because Frame Warp needs Streamline camera constants, depth/HUD-less tags, and simulation/present markers, this PR uses a narrow observe-only exception gated by `Reflex2ExternalPolicy::ShouldObserveExternalApi`:

- `hookInterposerLogOnly` still attaches only `slInit`.
- `hkslInit_logOnly` records `pref.renderAPI` read-only without changing `pref`.
- Dedicated observe-only hooks (`hkslSetTag_reflex2Only`, `hkslSetTagForFrame_reflex2Only`, `hkslSetConstants_reflex2Only`, `hkslEvaluateFeature_reflex2Only`, `hkslGetFeatureFunction_reflex2Only`) attach after `slInit` returns `eOk` only when `renderApi == sl::RenderAPI::eD3D12`, `nvngx_latewarp.dll` is present, and `[Reflex2] FrameWarp=true` at startup.
- Each hook calls `Reflex2Bridge` read-only and forwards all caller arguments unchanged to its own `o_*_reflex2Only` trampoline. None of the full `hkslSetTag`, `hkslSetConstants`, `hkslEvaluateFeature`, or `hkslDLSSGSetOptions` hooks are used in External mode.
- With Frame Warp off, `nvngx_latewarp.dll` missing, or D3D11/Vulkan, External mode remains strictly `slInit`-only.
- `"1x HUD-less (Suppress FG)"` is disabled in the menu in External FG mode and with XeFG output (`Reflex2ExternalPolicy::CanSuppressFgFor1xHudless`), because OptiScaler does not rewrite DLSS-G options there and must not alter XeFG's frame count behind its state tracking.

## 3. NGX Session, Resource Lifetime, and Raw Input

- **NGX session:** `Reflex2Bridge` never calls `NVSDK_NGX_D3D12_Init_Ext` itself. It waits for OptiScaler's own NGX D3D12 session (`NVNGXProxy::IsDx12Inited()`), showing `Waiting for NGX D3D12 session...` in the menu until ready. The earlier fallback app ID `231313132` came from community NGX loader samples and has been removed to avoid dual-session conflicts (such as `0xbad0000b` on features 1 and 11 with the RTX 20/30 unlocker).
- **Resource lifetime:** In `external/optiscaler-reflex2`, `FrameWarpEngine` calls `AddRef()` on `taggedDepth_` and `taggedHudless_` when storing them and retires replaced/cleared references only after the GPU fence completes (and forces release on shutdown).
- **Marker deduplication:** `CameraTracker::recordSimulationStart` and `FrameWarpEngine::onPresentStart` ignore duplicate calls for the same `frameId`, preventing double-counting when markers arrive through both the feature wrapper and `hkslPCLSetMarker`.
- **Raw mouse takeover:** `hkRegisterRawInputDevices` and `EnsureReflex2LiveMouseTakeover` redirect mouse input only when `Reflex2FrameWarp=true`, `Reflex2Bridge::IsD3D12Ready()`, and the game is not using buffered input (`GetRawInputBuffer`). Turning Frame Warp off via the menu, hotkey, or `OnBeforePresent` calls `OptiInput::RestoreReflex2OriginalMouseRegistration()`. `hkGetRawInputBuffer` records buffered input and restores the original registration before returning on `result == 0`.
- **Menu width:** Status lines use `MenuLayout::StatusWrapPosX` and toggles/sliders use fixed `menuScale`-scaled widths (`MenuLayout::StatusWrapWidth`) so the auto-resizing overlay can shrink properly.

## 4. Test Results (Linux / Cyberpunk 2077)

MangoHud 1x frametime overhead (~112 FPS scene, 10.0 GB VRAM):

| Run | Config | Avg FPS | 1% Low | 0.1% Low | Median FT | p99 FT | Skips |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | Reflex 2 OFF, 1x | 112.4 | 75.9 | 40.1 | 8.77 ms | 13.12 ms | n/a |
| 2 | Reflex 2 ON, 1x (`gunMask=true`, `hudless=false`) | 111.4 | 76.9 | 56.0 | 8.77 ms | 12.93 ms | 0 |
| 3 | Reflex 2 ON, heavier 1x scene (~77 FPS) | 77.5 | 61.9 | 52.6 | 12.88 ms | 16.12 ms | 0 |

Longer session switching between 1x and 3x DLSS-G (~7.5 minutes, 34,591 warped frames):

- `nvngx_latewarp.dll` detected at startup, `CreateFeature(15)` succeeded on the shared NGX D3D12 context, and shutdown completed with `Delayed destroy resource list count 0` and zero Reflex 2 or NGX errors.
- Transitions between 1x and 3x kept `hudless` and `gunMask` disabled during 3x and restored them in 1x.
- Internal GPU-fence Turn-to-GPU estimate: 3.1 to 5.3 ms warped vs. 10.5 to 32.7 ms native at `delay=0 ms`, rising to 15.6 to 25.3 ms at `delay=10 to 16 ms`, and saturating near the native ceiling (23.8 to 29.9 ms vs. 24.0 to 30.7 ms) at `delay=30 ms`.

External FG review-fix verification run (build `060c613`, Cyberpunk 2077, ~3.5 minutes, 13,135 warped frames across 1x, 2x, and 3x DLSS-G):

- `hookInterposerLogOnly` attached only `slInit`; `hkslInit_logOnly` observed `renderAPI=1` (`eD3D12`), detected `nvngx_latewarp.dll`, and attached the observe-only `*_reflex2Only` hooks.
- Reused OptiScaler's existing NGX D3D12 context (`CreateFeature(15)` returned `0x00000001`).
- Live raw mouse takeover started only after `FrameWarpEngine` initialized; toggling Frame Warp off cleanly restored the original raw mouse registration (`mouseEvents` climbed from 0 to 5,436), and toggling back on re-engaged live takeover cleanly (`arrivedEvents` reached 47,801).
- Shutdown completed with `Delayed destroy resource list count 0` and zero Reflex 2, NGX, or vkd3d errors.

## 5. Known Limits & Windows Testing Checklist

- Tested only on Linux and only in Cyberpunk 2077. Other D3D12 Streamline titles may use different depth or HUD-less tag lifecycles.
- HUD-less separation is 1x-only; during active DLSS-G the HUD warps with the image, and edge blur / overscan soften exposed edges.
- Enabling 1x HUD-less with FG suppression near the VRAM limit (~11.9 GB on a 12 GB GPU) leaves Streamline's FG allocations resident, which can push VRAM to 12.0 GB and trigger paging spikes.
- Windows testing needed:
  - Verify real system latency in the NVIDIA App overlay (Linux has no equivalent overlay).
  - Verify native Windows raw mouse takeover and specifically check how `DefWindowProc` handles the synthetic `HRAWINPUT` passed by `Reflex2LiveMouseWndProc`.
  - Verify clean mouse behavior when toggling Frame Warp off/on and in a game that calls `GetRawInputBuffer`.
  - Test at least one or two additional D3D12 Streamline titles and an RTX 20/30/40 External FG regression run (pacing and artifacts with Frame Warp off and on).

## 6. Verification

- Submodule (`o-qn/optiscaler-reflex2`): `test_math`, `test_camera_tracker` (including duplicate `recordSimulationStart` test), `test_raw_input`, and `test_fg_cadence` all pass with `-std=c++20 -Wall -Wextra -Werror`.
- OptiScaler: `tests/reflex2_external_fg_unit.cpp`, `tests/menu_width_unit.cpp`, and `tests/streamline_nvapi_attach_unit.cpp` verify the policy truth table, External-mode observe-only/D3D12/startup gating, XeFG guard, NGX session reuse, bounded menu widths, and raw mouse gating/restore wiring.
