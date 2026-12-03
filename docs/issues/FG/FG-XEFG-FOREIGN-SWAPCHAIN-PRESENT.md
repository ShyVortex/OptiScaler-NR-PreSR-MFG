# XeFG: presents of a swapchain other than the registered one go through the FG path

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**: upstream wilsjo2 `f590c707` ("Keep foreign swapchains out of the active XeFG present path"), part of
  step 1 of the v0.10.2 port. Branch: `merge-upstream`.
- **Affects**: OptiScaler's XeFG output, which includes XeMFG with either `Source`.

## Reported Issue
`FGHooks::FGPresent` ran its full FG path for every swapchain that reached the hook, including XeFG swapchains other
than the registered one (`State::currentFGSwapchain`).

## Issue Validity Assessment
Genuine in the fork.

- `FGHooks::HookFGSwapchain` patches the present entries of the FG swapchain's **vtable**, so every swapchain of that
  class reaches `FGPresent`.
- The realistic case is the one `FGHooks::CreateSwapChain` already logs: "game is creating new swapchain, without
  releasing old one". The old XeFG swapchain (`oldSwapChain`) shares the hooked vtable and can keep presenting.
- For such a present the fork:
  - incremented `fgLastFrame` and the FG frame time;
  - took `fg->Mutex`;
  - applied finished-picture NR to it and called `fg->Present()` (a second XeFG dispatch in the frame);
  - applied the V-Sync override;
  - ran `FrameLimit::sleep` a second time.
  That works against the XeMFG pacing and the FPS limiter of rule §8.
- The identity test is safe. `currentFGSwapchain` is the object `SetFGSwapchain` hooks, and `hkFGRelease` already
  compares identities the same way. Only the subobject that carries the hooked vtable can reach the hook. The
  D3D11 bridge presents `_fgSwapChain`, the registered pointer.
- XeFG's own internal presents are caught earlier by `_skipPresent` / `_skipPresent1` in `hkFGPresent` /
  `hkFGPresent1`, so they never reach the check.

## Solution Applied
- `OptiScaler/hooks/FgForeignPresentPolicy.h`: `PassThrough(shuttingDown, xefgOutput, presenting, registered)`
  is true at shutdown, or with XeFG output and a presenting swapchain other than the registered one (also when none
  is registered).
- `FGHooks::FGPresent`: the shutdown pass-through now uses the policy. A foreign present goes straight to
  `o_FGSCPresent` / `o_FGSCPresent1` with the caller's interval and flags, with a debug log line.
  `_lastPresentFlags` is recorded only for presents that reach the FG path.
- Unchanged: other FG outputs (FSR-FG, DLSS-G, OptiFG via Nvngx), External FG mode (no OptiScaler FG output there),
  the `_skipPresent` handling.

## Verification
- `tests/xefg_foreign_present_unit.cpp`: 4/4 pass (policy cases; the check comes before every piece of FG work;
  flags recorded after it; the internal-present skips are still there). Against the previous source it fails 12
  checks.
- Still passing: the rule §8 suite (`xefg_*`, `xemfg_*`, `fps_limit_*`, `reflex_fg_count_flap_unit`,
  `xell_game_context_limit_unit`), `frame_limit_multiplier_unit`, `vsync_external_mode_unit`,
  `fg_gputime_source_unit`, `optifg_xefg_frametime_pacing_unit`, `game_xefg_block_unit`,
  `xefg_external_preload_unit`.
- clang-format 23.1.5 clean; UTF-8 BOM present on all touched C++ files.
- Not verifiable here: the MSVC build (CI).

## In-Game Check
XeMFG with `Source=Game` in a game that recreates its swapchain (resolution change, fullscreen toggle). Expected:
the multiplier, pacing and FPS cap behave as before the change. With `LogLevel=0`, the pass-through line appears
only while an old swapchain still presents.

- **Confirmed on Linux (2026-12-03)** by the maintainer. Setup: Metro 2033 Redux, v0.10.4-pre1 (`fdb43b0`), XeMFG
  `Source=OptiScaler`, D3D11 game through the `Dx11wDx12` bridge.
  - The game recreated its swapchain three times. Each old XeFG context was destroyed before the new swapchain came up.
  - Pacing returned to 4X each time (`XeFGPacing::ReportStats`, 0 refused).
  - The log was at `LogLevel=2`, which hides the pass-through line (debug level). No old swapchain was seen presenting.
