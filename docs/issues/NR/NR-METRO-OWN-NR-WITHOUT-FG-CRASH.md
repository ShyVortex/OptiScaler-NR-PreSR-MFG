# Metro 2033 Redux on Linux: OptiScaler's own NR crashes without FG unless the game's NR ran first (open)

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`), Proton-CachyOS
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Builds**: v0.10.4-pre1 (`fdb43b0`) and v0.9.85. Found while checking step 1 of the upstream v0.10.2 port in game.
- **Game**: Metro 2033 Redux. It runs DLSS through D3D12 NGX and presents through a D3D11 swapchain. On Linux, NR
  runs only through the direct runtime (`nvngx_dlssnr.dll`), because the Linux NGX answers feature 18 with
  `0xBAD0000C`.
- **Status**: open, deferred by the maintainer (2026-12-03). Not related to the upstream port.

## Reported Issue
With no frame generation, so no `Dx11wDx12` bridge swapchain:
1. Enabling OptiScaler's NR alone crashes the game in the first frame DLSS runs.
2. It works if the game's own NR was turned on and then off first.
3. "Apply NR to the finished picture", and also "Generate before upscale, apply after upscale", turn NR off: nothing
   runs.

With XeMFG (bridge swapchain), finished-picture NR works (FG-DX11WDX12-PRESENT-QUEUE-DEVICE-REMOVED.md).

## Findings
### Crash (findings 1 and 2)
- **Crash run** (game NR off, OptiScaler NR on, DLAA, deferred off): OptiScaler's NR creates its model through the
  direct runtime and skips the first frame (`pre-SR input dispatch failed in pipeline`). Then it logs
  `continuing with original color`, and the process dies in that frame. There are no shutdown lines and no Proton
  log or dump.
- **Working run** (game NR on, then off, then OptiScaler NR): the same lines, then NR runs normally.
- **Not the runtime load.** With `[DlssNr] Preload=true` the runtime loads at NGX init (61 ms), and the crash still
  happens at the same point.
- **Not the DLSS feature.** Both cases create it with identical settings.
- **Regression range.**
  - Good: OptiScaler's NR alone worked in Metro on Linux on 2026-10-31 (`6a7ad0ec`), when the game's NR option was
    still hidden.
  - Bad: v0.9.85 (2026-11-02) already crashes.
  - The window therefore covers the game-native NR unlock (`e655fe43`, `4b1eb4da`, `0575318b`, `5c4ccfd9`,
    `996ac78d`, `987204be`) and whatever else landed between 10-31 and 11-02. It is also possible that the 10-31 check
    used another placement or quality mode.
- **Leading lead:** what the game's NR create/release leaves behind that OptiScaler's own NR depends on. Candidates
  are the runtime's per-device state, the parameters it populates, and `GameNr` / `OwnNrEnabled` state.
- **Next step:** bisect the commits between `6a7ad0ec` and v0.9.85, or take a `winedbg` backtrace (rule §9).

### Finished picture and deferred mode do nothing without the bridge (finding 3)
- Both modes go through `DeferredSrContext::Before`. It needs a D3D12 direct queue on the NGX device: the given queue,
  or `State::currentCommandQueue`.
- `currentCommandQueue` is set only when a D3D12 swapchain is created (`DxgiFactory_Hooks.cpp`), including the
  bridge's. Without FG, Metro has only a D3D11 swapchain, so the path waits forever:
  `waiting for a same-device direct queue identity`.
- `docs/DEFERRED-NR-DLSS.md` lists "a known same-device direct queue" as a requirement. Only the short status line
  tells the user.
- **Possible fix:** learn the game's direct queue from its D3D12 submissions on the NGX device, and make the menu say
  plainly why the mode cannot run.

## Other notes from the runs
- With DLSS Quality selected, Metro sometimes created no DLSS feature after loading a save ("Waiting for the upscaler
  to run"). It created one after switching to DLAA. This is game behaviour.
