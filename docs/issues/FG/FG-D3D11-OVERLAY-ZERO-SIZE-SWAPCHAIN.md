# Overlay: D3D11 0x0 overlay swapchain wrapped by hkD3D11CreateDeviceAndSwapChain

## 1. Overview & Environment

- **Operating System**: Windows 11 (26H2, 10.0.26300.9974)
- **Target Game**: *Marvel Rivals* (build 4190311, UE 5.3.2, D3D12, 2560x1440 borderless)
- **GPU Hardware**: NVIDIA GeForce RTX 3090, driver 621.24
- **Target Runtime**: `dxgi.dll` (OptiScaler-NR v0.10.11, a4e0b154)
- **Overlays present**: Steam overlay, NVIDIA App overlay, Overwolf (all running; crash does not happen without OptiScaler)
- **Reported Symptom**: With the OptiScaler overlay menu enabled (the default for the dxgi proxy), the game dies ~22 s after launch, every time, with or without DLSS frame generation enabled in game.

## 2. Symptom & Log Trace

DLSS super resolution creates successfully first (`1280x720 -> 2560x1440`), then the
process dies at this exact log sequence:

```text
hkD3D11CreateDeviceAndSwapChain Overriding D3D_FEATURE_LEVEL, Game requested D3D_FEATURE_LEVEL_11_0, we need D3D_FEATURE_LEVEL_11_1!
DxgiFactoryHooks::CreateSwapChain Overlay call! Width: 0, Height: 0, Format: 28, Count: 1, Windowed: 1
WrappedIDXGISwapChain4 2 created
CreateRenderTargetDx12 done!
```

What happens next depends on config, but the trigger point is identical:

- DLSS-G on: Streamline present-thread exception, then UE assert
  `D3D12Viewport.cpp:713` `80004004` on viewport resize.
- DLSS-G off: UE `GPU Crash dump Triggered`.
- `DxgiFactoryWrapping=true`: present returns `887A0005`,
  `DXGI_ERROR_DEVICE_HUNG`.

## 3. Root Cause Analysis

### 3.1 The factory hooks already classify this correctly

`DxgiFactoryHooks::CreateSwapChain` (and siblings) copy the descriptor,
call `ResolveWindowSizedSwapchain` on the copy, and only then apply the
`< 100` overlay heuristic to the resolved size (see
`FG-XEMFG-SR-SWAPCHAIN-ZERO-SIZE.md` for why resolve must come first).
A 0x0 size-to-window game swapchain resolves to the client size and is
wrapped normally; a dummy overlay swapchain that stays below 100 is
passed through unwrapped. That is exactly what the log above shows the
factory hook doing.

### 3.2 The D3D11 hook has a narrower, resolve-free guard

`hkD3D11CreateDeviceAndSwapChain` in `OptiScaler/hooks/D3D11_Hooks.cpp`
has its own overlay pass-through, but it only triggers for an exact 2x2
descriptor:

```cpp
if (pSwapChainDesc != nullptr && pSwapChainDesc->BufferDesc.Height == 2 && pSwapChainDesc->BufferDesc.Width == 2)
```

The overlay surface in this game is created through
`D3D11CreateDeviceAndSwapChain` with a 0x0 descriptor. It misses the 2x2
guard, misses any window-size resolution, and falls through to the
unconditional wrapping below it:

- the overlay swapchain is wrapped in `WrappedIDXGISwapChain4`,
- `State::currentRealSwapchain` / `currentSwapchain` are overwritten with
  the overlay swapchain (game swapchain #1 is displaced by overlay #2),
- `screenWidth`/`screenHeight` are set from the raw 0x0 descriptor,
- a DX12 render target is created for the D3D11 overlay buffers.

The game's D3D12 presentation path is then driven through a wrapped
0x0 D3D11 overlay swapchain and the device hangs.

## 4. Fix

Mirror the factory-hook contract in the D3D11 hook:

1. Copy `*pSwapChainDesc` into a local `resolvedDesc` (caller descriptor
   is never mutated).
2. Call `ResolveWindowSizedSwapchain(resolvedDesc)` before the heuristic.
3. Apply the existing `< 100` overlay test to the resolved copy and reuse
   the existing `Overlay call!` pass-through body unchanged
   (`_skipDx11Create` + `skipParentWrapping`, real call, return).

This keeps legit 0x0 size-to-window D3D11 game swapchains wrapping
normally (they resolve to the client size, per
`FG-XEMFG-SR-SWAPCHAIN-ZERO-SIZE.md`) while dummy overlay swapchains
that cannot resolve to >= 100px are passed through.

## 5. Verification Matrix

| Configuration | Result |
| :--- | :--- |
| Vanilla (no dxgi.dll), overlays running, DLSS SR on | PASS (stable) |
| OverlayMenu=auto (default), DLSS SR on, game DLSS-G off | FAIL ~22 s, GPU crash dump |
| OverlayMenu=auto (default), DLSS SR on, game DLSS-G on | FAIL ~20 s, Streamline exception + UE viewport assert 80004004 |
| OverlayMenu=auto + DxgiFactoryWrapping=true | FAIL, DXGI_ERROR_DEVICE_HUNG at same log point |
| OverlayMenu=false, DLSS SR on, game DLSS-G off | PASS (stable) |
| OverlayMenu=false, DLSS SR on, game DLSS-G on | PASS (DLSS-G feature created, no crash) |
| Patched build (3f1cb9a), OverlayMenu=auto, DLSS SR on, game DLSS-G on | PASS (two consecutive sessions past the ~22 s crash point; DLSS-G feature created in both; zero exceptions in OptiScaler.log; no new crash dump) |

Patched-build verification (2026-12-15, same environment): compiled via
`.github/workflows/just_build.yml` `workflow_dispatch` on the fix branch
(Build step success; the run's later SignPath step fails on forks without
a signing token, after the unsigned artifact is uploaded). The unsigned
`OptiScaler.dll` artifact (ProductVersion `0.10.11-final (3f1cb9a)`) was
installed as `dxgi.dll` with all other settings at their original values
(`OverlayMenu=auto`, `DxgiFactoryWrapping=auto`, `AmpereMfgMode=External`,
game DLSS SR + DLSS-G on). Both sessions passed the previous deterministic
crash point with the 0x0 overlay call now passing through, and
`dlssg_for_sm86` logged DLSS-G feature creation (`dlssg_creates=1`) in
each. Scope note: lobby sessions; a full match-length soak is still
worthwhile, and the SmoothMotion configuration is not covered here (it
is mutually exclusive with the Ampere unlock in this configuration, and
its dummy-swapchain handling lives at the factory layer). The helper
`ResolveWindowSizedSwapchain` is already covered by
`tests/dxgi_swapchain_sizing_unit.cpp`; no new unit test is added here
because the defect is in this hook's gating, which only an in-game run
exercises end to end.
