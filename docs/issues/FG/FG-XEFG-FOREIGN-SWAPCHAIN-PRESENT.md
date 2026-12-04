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
- ~~The identity test is safe.~~ **Wrong, see "Regression in Lost Soul Aside" below.** The pointer comparison
  assumed that only the registered pointer can reach the hook. The detour patches the present function itself, so any
  interface pointer of the same object whose vtable leads there reaches it too. The D3D11 bridge presents
  `_fgSwapChain`, the registered pointer, which is why Metro passed.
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

## Regression in Lost Soul Aside (2026-12-04)
- **Run:** Windows 11, driver 621.47, the same RTX 3080 Ti Laptop. v0.10.4-pre1 (`fdb43b0`), Lost Soul Aside
  (UE 4.27, Streamline 2.7.32), XeMFG `Source=Game`, `MfgUnlock=false`, `LogLevel=0`. Two runs (`DisableOTA=true` and
  `auto`), same result.
- **Symptom:** XeMFG generated no frames.
- **Log:**
  - one XeFG swapchain is created and hooked (`XeFG_Dx12::CreateSwapchain1`, `HookFGSwapchain`);
  - nothing clears `currentFGSwapchain`;
  - from the first present on, every game present logs `Present of a swapchain other than the registered XeFG one;
    passing it through`;
  - `IFGFeature::StartNewFrame` then warns `Frame count jumped too much` on every frame.
- **Cause:** the game presents the registered XeFG swapchain through a pointer that differs from the stored one.
  `currentFGSwapchain` is the `IDXGISwapChain1` from `xefgSwapChainD3D12GetSwapChainPtr`; the game and Streamline's
  swapchain proxy present through the interface they queried.

### Fix
- `FgForeignPresentPolicy::SameObject(presenting, registered, cache, queryIdentity)` compares COM identity: two
  pointers are the same swapchain when `QueryInterface(IID_IUnknown)` gives the same pointer (the COM identity rule).
  - Equal pointers match without a query.
  - A failed query never matches, and nothing registered never matches.
  - The last alias found is cached for the registered pointer, so the query runs once. A newly registered swapchain
    does not inherit it.
- `PassThrough(shuttingDown, xefgOutput, registeredSwapchain)` takes the result.
- `FGHooks::FGPresent` resolves the identity only with XeFG output and outside shutdown.
  - It logs `Registered XeFG swapchain presents through another interface pointer: <this> (registered <ptr>)` once
    at info level.
  - The pass-through debug line now carries both pointers.
- The `Release` after the identity query goes through `hkFGRelease`. It is balanced, and the query's extra reference
  keeps the count above the teardown threshold there.
- `tests/xefg_foreign_present_unit.cpp`: 6/6. Added the identity cases (alias, other object, failed query, cache,
  new registration) and the wiring order. Against the previous `FG_Hooks.cpp` it fails 13 checks.
- Still passing: `fg_gputime_source_unit`, `vsync_external_mode_unit`, `fps_limit_external_mode_unit`.
- Environment for this section checked 2026-12-04 (`uname -r` `7.3.7-2-cachyos`, CachyOS, `nvidia-smi`: RTX 3080 Ti
  Laptop, 580.196.07). The Windows details come from the game's log.

### In-game check
- Lost Soul Aside, XeMFG `Source=Game`, Windows:
  - FG generates frames again;
  - the log shows the alias line once;
  - no pass-through lines while only one swapchain exists.
  - **Confirmed (2026-12-04)** by the maintainer, v0.10.4-pre2 (`904c6d4`), `LogLevel=0`:
    - `Registered XeFG swapchain presents through another interface pointer: 1CEF6458A70 (registered 1CE5FAA8B50)`
      once;
    - no pass-through line;
    - pacing reports at 4X, and 2X when the multiplier was lowered.
- Metro 2033 Redux, XeMFG, Linux: unchanged (the bridge presents the registered pointer, so no alias line).
  - **Confirmed (2026-12-04)** by the maintainer, v0.10.4-pre2 (`904c6d4`), XeMFG `Source=OptiScaler`.
  - Pacing reports went 4X → 5X → 6X as the multiplier was changed live; no alias line, as expected.
  - A first run showed `0X` throughout, because the game created no DLSS feature after loading the save, so the
    upscaler input never ran. It worked once DLSS was active. That is game behaviour, not this check.
