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

## 8. Second Cause: The Load-Check Skip Covers Every Thread

### 8.1 Evidence (isolation run at 10:30, `[DLSSG] MfgUnlock=false`, otherwise the Internal-mode INI)

- **The mod is not the cause.** With the mod not loaded, Metro's DLSS SR does not fail: it is never created. No NGX create appears after the toggle, and `nvngx_dlss_310_9_16.log` was last written during the XeMFG run.
- **The common factor is OptiScaler's own Streamline start** (`FGOutput=dlssg`):
  - with the mod, the game's create fails with `0xbad0000b`;
  - without it, there is no create at all;
  - with XeMFG (no own Streamline), DLSS SR works.
- **The skip window.** `StreamlineProxy::LoadStreamline` and `InitWithD3D12` call `State::DisableChecks(owner)` (skip every load check) when FG Nvngx Replacement is `None`. That sets one flag for the whole process, and the own `slInit` takes about 6 s (10:30:43–10:30:49).
- **Game loads inside that window:**
  - Metro's own thread created its D3D11 device at 10:30:43.70: `Skip checks for: dxgi.dll`, `d3d11.dll`, `d3dcompiler_43.dll`, `hkD3D11CreateDevice Caller: metro.exe`;
  - the NGX probes for `Metro 2033 Redux\nvngx.dll` (10:30:43.89 and 10:30:45.64, then `_nvngx.dll`) are skipped too. Streamline's own NGX start only begins at 10:30:49.85 (`At least one plugin requires NGX`).
- **Why that matters.** Normally OptiScaler answers that probe with itself (`nvngx call: … returning this dll!`), and that is how it becomes the game's NGX for DLSS inputs. That line never appears. The game gets the real NGX, OptiScaler never sees the DLSS SR create, and `FGInput=upscaler` gets nothing ("Waiting for a compatible upscaler input").
- **Inference, not confirmed:** this may also be the cause of the known Metro behaviour where FG only starts after the DLSS setting is changed.
- **Audit.** The skip comes from upstream `36f66e41` (cdozdil, "Added FGInput -> DLSSG -> Nukem"); the `State.h` history shows only upstream refactors (`18dd2874`, `98987d88`). Nobody has tried a per-thread scope before. Rule §9 fixed the same kind of bug the same way (`State::vulkanCreatingSC`, now `thread_local`).

### 8.2 Change

- **New thread-scoped skip in `State.h`:**
  - `DisableChecksOnThisThread()` / `EnableChecksOnThisThread()` use a `thread_local` depth; calls nest and the depth never underflows;
  - `SkipDllChecks()` is true while the depth is above 0, and `SkipDllName()` is empty then, so the thread skips every dll. All three readers (`Ntdll_Hooks.h` twice, `Kernel_Hooks.cpp`) go through those two functions, so they need no change.
- **Callers:** `LoadStreamline` and `InitWithD3D12` use it for skip-all, decided once through `namedSkip`, with the matching Enable. `InitWithD3D11` has no skip.
- **What stays as it was:**
  - the named `"sl."` skip (FG Nvngx Replacement not `None`) stays process-wide;
  - the other `DisableChecks` callers keep the process-wide skip.
- **Risk:** if Streamline loads modules on a worker thread during `slInit`, those loads now go through OptiScaler's checks. The test run must show that the own session still starts (`NGX loaded`, DLSS-G swapchain created).
- Test: `tests/streamline_thread_skip_checks_unit.cpp`.

### 8.3 Test results (build 50608658562, `396e7ff3`, Metro 2033 Redux on Linux, 2026-12-20)

**10:45, `[DLSSG] MfgUnlock=false`, Internal-mode INI otherwise:**

- `nvngx call: … returning this dll!` is back: OptiScaler is the game's NGX again, and it catches the DLSS SR `CreateFeature`.
- `DLSSFeatureDx12::InitDLSS` still gets `BAD0000B` and falls back to FSR 2.1.2. Here the cause is a different, older behaviour: without the unlocker, Streamline refuses DLSS-G on Ampere, the own session fails, and `ShutdownD3D12` → `slShutdown` → `sl.common` "Shutting down NGX" (10:46:06) shuts down the process-wide NGX, the game's DLSS included. That is expected for this configuration and is not changed on this branch.

**10:49, `[DLSSG] MfgUnlock=true`, Internal mode:**

- NVAPI attach, Ada spoof (`getSystemCaps … architecture 0x190`), CuModule bridge, `NGX loaded`, DLSS-G swapchain: all as in section 7.1. The dark picture / blur and "Waiting for a compatible upscaler input" are gone.
- From 10:50:13 OptiScaler activates DLSS-G and dispatches every frame (`DLSSG_Dx12::Dispatch Result: Ok`, about 1600 times). The earlier `FG feature exists but is inactive/paused` lines all come before that.
- Frames are still not generated, because the NGX core refuses both features:
  - DLSS SR: `InitDLSS _CreateFeature result: BAD0000B`, FSR 2.1.2 fallback; mod log `fg_gate_create_feature feature_id 1 status 0xbad0000b`;
  - DLSS-G: `[sl.dlss_g] NGX create feature failed 0xbad0000b`, 324 times; mod log `feature_id 11 status 0xbad0000b`.
- The NGX diagnostics show two NGX sessions starting at the same time on `_nvngx.dll`: the game's (thread 360, through OptiScaler, 10:49:46–10:49:50) and OptiScaler's own Streamline (thread 416). Both see `GPU architecture : 0x190`.

**Run C (10:56), same build and INI, `[DLSSG] AmpereMfgMode=External`:**

- OptiScaler's own Streamline does not start; the mod is loaded. One NGX session; the core sees the real `0x170` (no spoof line).
- DLSS SR: `InitDLSS _CreateFeature result: NVSDK_NGX_Result_Success`; mod log `feature_id 1 status 0x1 succeeded true` (twice).
- The mod's older Metro sessions (0.4.1, October–December) also show no feature 1 failure.

**Conclusion:**

| Run | Own Streamline session | Arch the core sees | Feature 1 |
|---|---|---|---|
| 09:31 / 09:39 (NVAPI unhooked) | yes | `0x170` | `0xbad0000b` |
| 10:21 / 10:49 (this branch) | yes | `0x190` | `0xbad0000b` |
| Run C (External) | no | `0x170` | success |

- Both changes on this branch work as intended: NVAPI is hooked before the own `slInit` (section 5), and OptiScaler becomes the game's NGX again (section 8.2).
- The remaining blocker is separate and predates this branch: with the mod loaded and OptiScaler's own Streamline NGX session in the same process, the NGX core refuses feature 1 and feature 11 with `0xbad0000b`. The spoof is not required for it (09:31 failed at `0x170`). Earlier runs never got this far because NVAPI was unhooked.
- Internal mode (`AmpereMfgMode=Internal`, from [PR #62](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/62)'s author) is experimental and has no confirmed in-game run on Linux.
- Next: an Internal-mode run on Windows (The Last of Us Part II) tells whether the conflict is Linux-only. It gets its own issue document and plan; a first candidate is serialising the two NGX inits.

## 9. Windows Regression Check (build 50608658562, `396e7ff3`, Lost Soul Aside, 2026-12-20)

- XeMFG `Source=Game`, 3X and 4X: works as before. That path never starts OptiScaler's own Streamline session (`FGOutput=xefg`), so none of this branch's code runs there.
- Found in the same run, not caused by this branch: an OptiScaler FPS cap of 120 at 4X gives about 108 FPS, while RTSS holds 120. The XeFG pacing stats show a base cycle of 36–38 ms, which is the pure render time (10.5–14 ms) plus three 8.33 ms spacing waits on the game's thread. This is the limit documented in `FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md`: even spacing under a cap needs the pure render time ≤ 1 / limit. The November runs met it (about 8 ms); this scene does not. It is left for a separate investigation.
