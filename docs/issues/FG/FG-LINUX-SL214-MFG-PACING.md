# Linux / Proton: 3X+ DLSS MFG Unevenly Paced in Streamline 2.14 Games

Status: **under investigation**. Test switches are on branch `test/linux-sl214-pacing` (0.10.7-pre1). Nothing is
verified in game yet. Report: [DLSS Unlocked #77](https://github.com/ShyVortex/DLSS-Unlocked/issues/77).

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

## 4. Test Switches (0.10.7-pre1)

Both are environment variables, read in `NvApiHooks::hkNvAPI_QueryInterface`, rules in
`OptiScaler/nvapi/LinuxFgPacingTestPolicy.h`. They apply only outside External FG mode, on Linux or vkd3d-proton,
and only when the real NVAPI has no function. Unset, nothing changes.

| Variable | Effect | Question it answers |
|---|---|---|
| `OPTISCALER_TEST_NO_FLIPCONFIG_STUB=1` | No `SetFlipConfig` stub; the query returns null. `[NvApi] DisableFlipMetering=true` still hands out the stub. Logged once. | Does Streamline 2.14 fall back to its own pacing, or does it drop DLSS-G? |
| `OPTISCALER_TEST_REFLEXSYNC_STUB=1` | `NvAPI_D3D_SetReflexSync` answered by a stub returning `NVAPI_OK`. Each call's parameters are logged (first 5, then the 10th, 100th, ...). | Does the failing call itself change Streamline's behaviour? What multiplier, vblank and queue values does it send? |

The switches can be combined. The CuModule bridge's `TryResolveInterface` and the Reflex hook routing are not
touched (rules §4 and §8).

Expected log lines:
- A: `OPTISCALER_TEST_NO_FLIPCONFIG_STUB set; NvAPI_D3D12_SetFlipConfig stays unimplemented on Linux (no stub)`
- B: `OPTISCALER_TEST_REFLEXSYNC_STUB set; providing a logging NvAPI_D3D_SetReflexSync stub returning NVAPI_OK`,
  then `SetReflexSync stub call N: enable=… vblankIntervalUs=… fgMultiplier=…`

## 5. Requested From the Reporter

1. `OptiScaler.log` at `LogLevel=0` and Streamline's log (`SL_ENABLE_CONSOLE_LOGGING=1 SL_LOG_LEVEL=10`).
2. MangoHud frametime graph or log at 2X and 3X, per run: default, switch A, switch B.
3. Whether a base frame-rate cap (MangoHud `fps_limit`) helps 3X.

## 6. Next Steps

- If A restores Streamline's own pacing without losing DLSS-G: make withholding the stub the Linux default for
  Streamline 2.14+ outside External mode, after checking the Ampere / Turing External path that needed it.
- If neither helps: OptiScaler paces Streamline's generated frames itself on Linux (the RTX 40 unlocker is not in
  External mode, so the presents pass through OptiScaler's swapchain), using the values logged by B. That needs its
  own plan.

## 7. Test Verification

- `g++ -std=c++20 tests/linux_fg_pacing_test_policy_unit.cpp -o /tmp/fg_pacing_test && /tmp/fg_pacing_test` from the
  repository root: 7/7 PASS (switch parsing, both gates, log throttle, parameter decoding against Streamline's
  struct layout, interface IDs, wiring order in `NvApiHooks.cpp`).
- `tests/nvapi_cumodule_bridge_unit.cpp` and `tests/dlssg_preset_drs_unit.cpp` still pass.
- In game: pending.
