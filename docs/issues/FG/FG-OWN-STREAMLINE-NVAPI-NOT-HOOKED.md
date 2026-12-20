# Frame Generation: OptiScaler's Own Streamline Session Runs With NVAPI Unhooked

## 1. Overview & Environment

- **Found by:** the maintainer while retesting [PR #62](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/62) (build `b6ded8a`) in Metro 2033 Redux on 2026-12-20.
- **Environment** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`):
  - CachyOS (rolling), kernel `7.3.9-1-cachyos-eac`;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU (16 GB), driver `620.85.02`;
  - Metro 2033 Redux (D3D11 with D3D12 NGX, `Dx11wDx12` bridge), Steam / Proton (DXVK, vkd3d-proton, dxvk-nvapi).
- **INI:**
  - `[DLSSG] MfgUnlock=true`, `MfgUnlocker=auto`, `AmpereMfgMode=Internal`, `LinuxCuModuleBridge` left at its default and then set to `true` (no difference);
  - `[FrameGen] Enabled=true`, `FGInput=upscaler`, `FGOutput=dlssg`, FG Nvngx Replacement `None (Real DLSSG)`;
  - `[XeMFG] UnlockMFG=false`;
  - RTX 20/30 mod: sdli1995 `dlssg_for_sm86` 0.4.3-bugfix2.

## 2. Symptoms

DLSS-G never starts. The game runs with a plain DX12 swapchain and no generated frames, also after the Metro DLSS-setting toggle that OptiScaler needs there.

From `OptiScaler.log`, in order:

- `sl.common` `getSystemCaps`: `Adapter 0 architecture 0x170` (the real Ampere value).
- `dlss_gEntry.cpp`: `Disabling DLSS-G since it is not supported on current hardware`, then `Ignoring plugin 'sl.dlss_g' since it is not supported on this platform`.
- `StreamlineProxy::ResolveActiveFeature`: `slDLSSGSetOptions` / `slDLSSGGetState` unavailable (31); `InitWithD3D12 … device bind or Reflex options failed: 31`.
- Later `slInit` retries: Streamline `writeMiniDump` exceptions and `Streamline D3D12 initialization failed: 24`.
- `DLSSG_Dx12::CreateSwapchain Streamline D3D12 session is not available`, then `Dx11wDx12 FG swapchain creation failed: 80070057; creating plain DX12 swapchain`. The same sequence repeats when the game recreates its swapchain.

From the mod's `dlssg_sm86.log`: `kernel_create … "thunk":"cu_module" … "status":-3, "routed":false`, the missing-CuModule symptom of [DLSS Unlocked #63](https://github.com/ShyVortex/DLSS-Unlocked/issues/63).

Missing from `OptiScaler.log`:

- any `Original arch` line, which `NvApiHooks::hkNvAPI_GPU_GetArchInfo` writes on every call;
- any CuModule bridge line;
- any `hklocal_dlssg_slOnPluginLoad` trace line.

## 3. Validity Assessment

- **A real OptiScaler bug, older than PR 62.**
  - The mod's own log has no session from 2026-12-17. So on the [PR #55](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/55) Metro runs, the mod never loaded in Internal mode, and those runs only showed a single `slInit`.
  - PR 62 loads the mod before the first `slInit`. That made the next blocker visible; it did not create it.
- **Not a configuration error.** The settings above are the documented Internal-mode combination, and the Ampere GPU is detected correctly (`getGpuInfo … arch=RTX 30 (Ampere)`).
- **Audit:**
  - no `docs/issues/` entry covers NVAPI not being hooked for OptiScaler's own session;
  - `git log -G 'NvApiHooks::Hook'` and `-G 'LoadNvApi\(\)'` show only upstream refactors (`f5788be1` "Fixes around loading of nvapi", `7a85a5ef`, `b5737b09`);
  - no earlier fix attempt.

## 4. Root Cause

1. **NVAPI is hooked only on two paths:**
   - when `nvapi64.dll` is loaded through `LoadLibraryCheckW` → `LibraryLoadHooks::LoadNvApi()`;
   - when it is already in memory at attach (`CheckWorkingMode`).
2. **GPU detection does not keep it loaded.** Since upstream `f5788be1`, `IdentifyGpu::queryNvapi` and DllMain's `isNvidiaViaNvapi` load nvapi from system32 with `NtdllProxy::LoadLibraryExW_Ldr` and free it again. No hooks are installed there.
3. **Metro never loads nvapi itself** (it is a D3D11 game). The first load that stays is inside OptiScaler's own `slInit`.
4. **That `slInit` runs with all load checks off.** `StreamlineProxy::InitWithD3D12` calls `State::DisableChecks(owner)` when FG Nvngx Replacement is `None`. The log shows `NtdllHooks::hkLdrLoadDll Skip checks for: nvapi64.dll`, and `sl.dlss_g.dll` gets the same skip.
5. **So `hkNvAPI_QueryInterface` is never installed for the session, and four things are lost with it:**
   - the caller-scoped Ada spoof in `hkNvAPI_GPU_GetArchInfo`, which Internal mode relies on. This is why it writes `SpoofArchToGame=0` to the mod (`7f1c15fc`: "OptiScaler's own caller-scoped GetArchInfo spoof owns the Streamline plugin gate"). `sl.common` reads `0x170`, and `sl.dlss_g` disables itself;
   - the Linux CuModule bridge (`NvApiCuModuleBridge::TryResolveInterface` runs inside `hkNvAPI_QueryInterface`), hence the mod's `cu_module -3`. That is why `LinuxCuModuleBridge=true` changed nothing;
   - the Reflex, DRS and NR pass-borrow wrappers for that session;
   - the local `sl.dlss_g` hook (`hookLocalDlssg`), skipped by the same `DisableChecks`.
6. **Which games are affected.** This hits any game that never loads nvapi through OptiScaler's load check before OptiScaler's own Streamline session starts. Games that load nvapi themselves get the hook through `LoadNvApi()` and are not affected. In [PR #62](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/62)'s Assetto Corsa runs, A7mdwassa's rebuilt mod has its own NVAPI hook, arch spoof and CuModule bridge, which would cover this gap. That is an inference, not confirmed.

## 5. Proposed Solution

- **The fix.** Before OptiScaler's own `slInit` (`StreamlineProxy::InitWithD3D12` and `InitWithD3D11`, inside `_initMutex`, before `DisableChecks`), attach NVAPI through the existing path when it is not hooked yet: `LibraryLoadHooks::LoadNvApi()`. That is the same call a game-initiated nvapi load gets.
- **The decision** lives in a header-only policy, `OptiScaler/proxies/StreamlineNvApiPolicy.h`: `ShouldAttachNvApi(vendorIsNvidia, alreadyHooked)`. NVIDIA only (other vendors keep the fakenvapi rules), and only while not hooked. `NvApiHooks::Hook` is already idempotent.
- **Logging.** One INFO line when the attach happens.
- **What it does not change:** no new spoof, and no change to the caller rules in `hkNvAPI_GPU_GetArchInfo`. It applies to every OptiScaler-owned Streamline session, because the bridge and the Reflex hooks are lost the same way with `FGOutput=dlssg` on any NVIDIA GPU.
- **Left open:** the `hookLocalDlssg` skip under `DisableChecks`. With NVAPI hooked, the `GetArchInfo` spoof should already satisfy the plugin gate. Change the `DisableChecks` scope only if the test shows that it does not.

## 6. Verification

- Unit test: `tests/streamline_nvapi_attach_unit.cpp` (Task 2).
- In game (Task 3): Metro 2033 Redux on Linux, Internal mode, with the DLSS toggle. Expected:
  - `Spoofed GPU arch to Ada (0x190) for FG caller 'sl.common.dll'`;
  - no "Disabling DLSS-G since it is not supported";
  - a CuModule bridge line;
  - generated frames.
- Regression: XeMFG `Source=Game` in a game that loads nvapi itself (unchanged path).

## 7. Test Results (0.10.17-pre1, `e7648924`, Metro 2033 Redux on Linux, 2026-12-20)

### 7.1 Internal mode: the fix works, DLSS-G still does not run

Run at 10:21, same INI as section 1, with the DLSS-setting toggle. What the fix changed:

- `AttachNvApiBeforeOwnStreamline … NVAPI was not hooked yet, attaching before slInit`, then `NvAPI_QueryInterface found, hooking!`.
- `Spoofed GPU arch to Ada (0x190)` for `sl.interposer.dll`, `sl.common.dll` and `_nvngx.dll`. `getSystemCaps` now reads `architecture 0x190`, and "Disabling DLSS-G since it is not supported" is gone.
- `NvApiCuModuleBridge: providing Linux/vkd3d-proton D3D12 CuModule bridge (target sm_86)`.
- The Streamline session starts (no bind error 31, no `failed: 24`), and `DLSSG_Dx12::CreateSwapchain` succeeds (`Max supported interpolations: 1`; Streamline warns `multi-frame support not found (0xbad00010)`).

The next blocker comes before frame generation:

- After the toggle, the game's DLSS Super Resolution create fails. The mod log shows `fg_gate_create_feature feature_id 1 status 0xbad0000b` ("unable to initialize feature") at 10:22:22 and 10:22:24, with caller `metro.exe`.
- OptiScaler gets no upscaler, so with `FGInput=upscaler` the DLSS-G feature stays inactive (`FG feature exists but is inactive/paused`), and the menu keeps showing "Waiting for a compatible upscaler input".

This SR failure is not caused by the fix:

| Run | NVAPI hooked | Feature 1 create |
|---|---|---|
| 09:31 (PR 62 build) | no | `0xbad0000b` |
| 09:39 (PR 62 build) | no | `0xbad0000b` |
| 10:21 (this fix) | yes | `0xbad0000b` |

DLSS SR creates normally without the mod loaded: `nvngx_dlss_310_9_16.log` from 2026-12-19 shows `EvaluateDltss`.

Open, two suspects:

1. The mod detours `_nvngx.dll`'s `NVSDK_NGX_D3D12_CreateFeature` and routes feature 1 to its own super resolution path ("1 -> super resolution"), with SR mode Off.
2. `nvngx_dlss.dll` / `nvngx_dlssd.dll` load inside OptiScaler's own Streamline start, while load checks are off.

The next run separates them: same INI with `[DLSSG] MfgUnlock=false` (mod not loaded, OptiScaler's own Streamline still started).

### 7.2 XeMFG regression check

Run at 10:28, `[XeMFG] UnlockMFG=true`, `Source=OptiScaler`. The maintainer confirmed that XeMFG works as before (unlock up to 6X, 3 pacing detours verified). OptiScaler's own Streamline is not started there, so the new attach does not run; NVAPI is hooked through the usual path.
