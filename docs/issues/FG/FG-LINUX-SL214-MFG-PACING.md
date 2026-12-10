# Linux / Proton: 3X+ DLSS MFG Unevenly Paced in Streamline 2.14 Games

Status: **cause and fix confirmed in game (0.10.7-pre2 / 0.10.9-pre2); `auto` withholds the stub in External FG
mode too since 0.10.9-pre3 (not yet retested with the stock INI)**. Branch `fix/linux-vk-overlay-present-queue`.
Report: [DLSS Unlocked #77](https://github.com/ShyVortex/DLSS-Unlocked/issues/77).

## 1. Overview & Environment

**Reporter (iacob-mihail), from the issue:**

| Item | Value |
|---|---|
| OS | Arch Linux, kernel 7.3.5, KDE Plasma 6.8.3 (Wayland, VRR on) |
| GPU | RTX 4070 Laptop GPU (hybrid with AMD iGPU, `prime-run`) |
| Driver | NVIDIA 620.73.04 (open kernel modules) |
| Proton | GE-Proton11-12 (The Witcher 3), Proton Experimental 20261203b (Hellraiser: Revival) |
| OptiScaler | NR-v0.10.6 (`4a80837c`), dxgi proxy, `[DLSSG] MfgUnlock=true` (RTX 40 unlocker, not External FG mode) |

Launch options (Witcher 3): `DISABLE_VK_LAYER_VALVE_steam_overlay_1=1 WINEDLLOVERRIDES="dxgi=n,b"
PROTON_ENABLE_NVAPI=1 PROTON_NVIDIA_NVCUDA=1 PROTON_ENABLE_WAYLAND=1 prime-run %command% --launcher-skip -dx12`.

**Maintainer machine (where the analysis and test switches were written; queried with `uname -r`,
`/etc/os-release`, `nvidia-smi`):** CachyOS, kernel 7.3.7-2-cachyos, NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver
580.196.07. It has no RTX 40 card, so it cannot reproduce the RTX 40 unlocker case.

## 2. Reported Symptoms

| Game | Streamline `sl.dlss_g` | `nvngx_dlssg` | Result |
|---|---|---|---|
| The Witcher 3 (DX12) | 2.14.1 | 310.9.1 | 3X–6X uneven, feels worse than 2X; the frame counter shows the multiplier |
| Hellraiser: Revival | 2.9.0 | 310.9.16 | 3X smooth |

Witcher 3 log: `NvAPI_D3D_SetReflexSync` fails with -3 (`NVAPI_NO_IMPLEMENTATION`) at startup, then
`RSYNC: setDynamicMFGParams failed with status 1` every frame (OptiScaler keeps the first 5 lines, see
`FG-LINUX-DLSSG-CUMODULE-BRIDGE.md`), next to `SetFlipConfig unimplemented on Linux; providing stub returning
NVAPI_OK` and `flipMetering.cpp:173 Achieved 'good' FC feedback state`. Hellraiser has no RSYNC lines.

Already tried by the reporter: `DXVK_NVAPI_DRIVER_VERSION=57600` (no change); XeMFG with `FGInput=dlssg` (works,
smeary and laggy on that GPU).

## 3. Validity Assessment

Genuine, partly caused by OptiScaler.

- **Streamline 2.14 leaves pacing to the driver.** Streamline's open `sl.chi/generic.cpp` (`setReflexSync`,
  `setReflexSyncFG`) sends `NV_SET_REFLEX_SYNC_PARAMS`: enable / disable, `vblankIntervalUs`, `timeInQueueUs`,
  `timeInQueueUsTarget`, `fgMultiplier`, `dfgMaxMultiplier`, `dfgTargetFps`. On Windows the driver uses these with
  flip metering (`NvAPI_D3D12_SetFlipConfig`) to space generated frames. Streamline 2.9 has no RSYNC and paces
  itself.
- **Linux has neither.** dxvk-nvapi implements neither function. HansKristian-Work/vkd3d-proton#3292 (open): the
  shared `ID3DLowLatencyDevice` has nothing to build Reflex Sync on.
- **OptiScaler's stub claims flip metering works.** On Linux, `hkNvAPI_D3D12_SetFlipConfig` (`3c6fe874`) returns
  `NVAPI_OK` and does nothing. Streamline reports a good feedback state, so it presents the generated frames
  without spacing them. 2X has one generated frame per real frame, so it suffers least.
- **Removing the stub is not obviously safe.** It was added because DLSS-G interpolation was disabled without it,
  and in jp7677/dxvk-nvapi#406 the same game, without OptiScaler, unloads DLSS-G after the RSYNC failure.

Prior work audit: no earlier document or commit addresses FG pacing on Linux. The only related change is the RSYNC
log throttle. o-qn's unmerged External-mode Reflex cap and Vulkan swapchain boost touch nearby code and are
reviewed separately.

## 4. Test Switches (0.10.7-pre1, removed in pre2)

Two opt-in environment variables, only on Linux / vkd3d-proton outside External FG mode, when the real NVAPI had no
function. Both were removed once the runs below settled the question (`6f10bfcc`).

| Variable | Effect |
|---|---|
| `OPTISCALER_TEST_NO_FLIPCONFIG_STUB=1` (run A) | No `SetFlipConfig` stub; the query returned null. |
| `OPTISCALER_TEST_REFLEXSYNC_STUB=1` (run B) | `NvAPI_D3D_SetReflexSync` answered with a logging `NVAPI_OK` stub. |

## 5. Results (reporter, 2026-12-06)

The Witcher 3, 4X (`numFramesToGenerate=3`), RT off, no frame limit, same spot, MangoHud 30 s per run, test build as
`dxgi.dll`, clean 0.10.6 INI, `LogLevel=0`. Frametime figures recomputed from the attached MangoHud CSVs; they match
the reporter's.

| Run | Avg fps | Median | 99th percentile | Frames < 2 ms | Frames > 15 ms |
|---|---|---|---|---|---|
| Default (stub) | 130 | 5.51 ms | 21.92 ms | 27 % | 25 % |
| **A (no stub)** | 125 | 7.86 ms | **12.16 ms** | **0 %** | **0 %** |
| B (ReflexSync stub) | 146 | 5.95 ms | 19.41 ms | 31 % | 12 % |
| dashdogy MFG-Unlocker 1.7.3 (`winmm.dll`, DLSS 5 on), for comparison | 113 | 8.86 ms | 13.00 ms | 0 % | 0 % |

- **Run A:** smooth, on par with MFG-Unlocker. DLSS-G stays on and interpolates. Streamline still logs `Driver
  reports SetFlipConfig V2 support`, but it never reaches the 'good' FC feedback state and makes no SetFlipConfig
  calls: it paces the frames itself.
- **Run B:** the RSYNC errors are gone, but pacing stays bad. Streamline called `SetReflexSync` 9 times in the session,
  always with empty values (`vblankIntervalUs=0 timeInQueueUs=0 fgMultiplier=1`, once `disable=1`, once
  `fgMultiplier=0`). The Reflex Sync route carries no pacing data here, so it is not a fix.
- Default and B look like the base frame rate despite the counter: a quarter to a third of the frames arrive under
  2 ms apart.
- Also in runs A and B: `Failed to hook NvAPI_QueryInterface: 10DD` at startup. It is a race with the Agility SDK hook
  on another thread; the retry 120 ms later succeeds. Unrelated to the switches.

**Separate problem (not this fix):** with the overlay menu on, the game hung about 7 s after launch, before the main
menu, on the test build and on 0.10.6. The last OptiScaler line was `MenuOverlayVk::QueuePresent rendering menu`,
next to Streamline's `flushAll` / `RSYNC: Flush`. `[Menu] OverlayMenu=false` avoids it, so the Vulkan overlay is
involved (unlike `FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md` section 4.2, which reproduced without it). A hung-run log and a
`winedbg` backtrace were requested; it gets its own document.

## 6. Solution (0.10.7-pre2)

- **`[NvApi] LinuxFlipConfigStub`** (`auto` / `true` / `false`), rules in `OptiScaler/nvapi/LinuxFlipConfigPolicy.h`
  (`StubWhenMissing`), used in the non-External branch of `NvApiHooks::hkNvAPI_QueryInterface`. On Linux or
  vkd3d-proton, when the real NVAPI has no `SetFlipConfig`:
  - `auto` (default): the stub only while the RTX 20/30 mod is the unlocker (`FGDLSSGAmpereMfgUnlock`, Internal
    mode). That mod is what the stub was added for in `3c6fe874`. Otherwise the query returns null, logged once.
  - `true`: always the stub (0.10.6 behaviour). `false`: never.
- Unchanged: `[NvApi] DisableFlipMetering=true` (still hands out the stub first), Windows, and a real driver
  function, which is always returned.
- Read when the game queries NVAPI, so a change needs a game restart. No menu control.

### 6.1 External FG mode (0.10.9-pre2: switch, 0.10.9-pre3: default)

- The External FG branch of `hkNvAPI_QueryInterface` handed out the stub whenever the real function was missing, so
  the key had no effect for the RTX 20/30 unlocker in External mode. pre2 made an explicit `false` apply there.
- o-qn tested it ([PR #54](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/54), 2026-12-07): RTX 3080 Ti,
  driver 620.85.02, CachyOS, wineland-11.0-20261202 / vkd3d-proton-salkim, sdli1995 0.4.3-bugfix2, Streamline 2.14.1,
  no FPS cap. DLSS-G 4X and 5X still interpolate without the stub. Cyberpunk 2077, 4X, V-Sync off:

  | Config | Avg fps | Median | p99 | Frames < 2 ms | Frames > 15 ms | GPU load |
  |---|---|---|---|---|---|---|
  | Stub (0.10.6) | 118.2 | 4.87 ms | 26.12 ms | 2.5 % | 25.0 % | 84 % |
  | `LinuxFlipConfigStub=false` | 132.3 | 7.55 ms | **8.96 ms** | **0 %** | **0 %** | 99 % |

  Their swapchain image-count boost (PR 54) made no difference once the stub was off (132.5 fps, p99 8.87 ms); it had
  only offset the starvation the bursts caused, and they closed the PR.
- pre3: one rule for both branches (`LinuxFlipConfigStubWanted` in `NvApiHooks.cpp`, `StubWhenMissing` +
  `ModRunsNative2X` in the policy). `auto` keeps the stub only while the RTX 20/30 mod runs a fixed 2X
  (`AmpereMfgMaxFrames=1`, no dynamic MFG): 3c6fe874 added it for that case, and nobody has retested it. On Linux that
  case normally takes the 2X fallback pipeline instead (`ShouldFallbackToFsrFg`), so it only matters with the fallback
  off. `true` / `false` are absolute in both branches.

## 7. Open Checks

- Done (2026-12-06): pre2 at `auto` in The Witcher 3 4X paces like run A; Hellraiser (Streamline 2.9) at 3X and The
  Witcher 3 at 2X without the stub keep DLSS-G on with no bursts (section 5 numbers come from the reporter's CSVs).
- Done (2026-12-08): 0.10.9-pre2 in The Witcher 3 4X (issue reporter, RTX 40 unlocker): 117.8 fps, median 8.45 ms,
  p99 11.95 ms, 0.1 % under 2 ms, 0.3 % over 15 ms (recomputed from the CSV).
- Done (2026-12-07): RTX 20/30 unlocker, External mode, 4X / 5X without the stub (section 6.1).
- Open: 0.10.9-pre3 with the stock INI on the RTX 20/30 unlocker (should match the `false` run), and native 2X with
  that mod and the fallback off, without the stub (`LinuxFlipConfigStub=false`). If 2X interpolates, `auto` can drop
  the stub entirely.

## 8. Test Verification

- `g++ -std=c++20 tests/linux_flipconfig_policy_unit.cpp -o /tmp/linux_flipconfig && /tmp/linux_flipconfig` from
  the repository root: 4/4 PASS (auto default, explicit values, native 2X, config / INI / hook wiring).
- `tests/nvapi_cumodule_bridge_unit.cpp`, `tests/dlssg_preset_drs_unit.cpp`, `tests/dlssg_sm86_ini_smoke.cpp` and
  `tests/streamline_disable_ota_unit.cpp` still pass.
- In game: run A confirmed the cause (section 5); the pre2 default was confirmed by the reporter; External mode
  with `false` by o-qn (section 6.1). The pre3 External default is not yet retested.
