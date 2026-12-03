# Linux DLSS-G `0xBAD00002`: D3D12 CuModule Bridge for vkd3d-proton

## 1. Overview & Environment

- **Issues**:
  - [DLSS Unlocked #63](https://github.com/ShyVortex/DLSS-Unlocked/issues/63): Witcher 3 on Linux.
  - [DLSS Unlocked #67](https://github.com/ShyVortex/DLSS-Unlocked/issues/67): GTA V Enhanced and Cyberpunk 2077 on
    Linux.
  - In both, DLSS-G creation fails with the RTX 20/30 unlocker.
- **Fix**: [PR #45](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/45) by o-qn, merged in `952d4531`
  (0.9.98). It is adapted from [dniminenn/dlssg-open](https://github.com/dniminenn/dlssg-open) (MIT,
  `Licenses/dlssg-open_LICENSE.md`).
- **Maintainer test environment** (verified by command):
  - CachyOS, kernel 7.3.6-3-cachyos;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU, 16 GB, driver 580.196.07;
  - OptiScaler 0.9.98-pre3 (`c0f4f7e9`, the PR head plus a version bump);
  - sdli1995 0.4.2 in External FG mode, DLSS-G 310.9.16 (the mod's runtime).
- **Contributor test environment** (o-qn, from [PR #45](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/45)):
  - CachyOS, kernel 7.3.6-3-cachyos, Wayland;
  - desktop RTX 3080 Ti, 12 GB, driver 620.73.04;
  - `wineland-11.0-20261127-x86_64_v3` (Wineland / Salkim Proton, Wine 11) with stock `nvapi64.dll`.

## 2. Reported Symptoms

- DLSS-G feature 11 creation fails with `0xBAD00002`. vkd3d-proton logs `Failed to create cubin shader, vr -3`.
- With `AmpereMfgLogLevel=3`, every `kernel_create` record in sdli1995's `dlssg_sm86.log` reads
  `thunk cu_module ... routed false ... status -3`.
- What the player sees depends on the game:
  - **TLOU2 on 0.9.97:** a black screen. Streamline throws an exception and writes a minidump about every 2.5 s.
  - **Witcher 3 / GTA V:** FG never starts.
- Changing the Proton build doesn't help.

## 3. Validity Assessment & Root Cause

- **A real Linux gap, not a misconfiguration.** o-qn found the cause:
  - dxvk-nvapi (checked v0.9.3) doesn't implement the NVAPI D3D12 CUDA module functions:
    `NvAPI_D3D12_CreateCuModule`, `CreateCuFunction`, `LaunchCuKernelChain(Ex)`, `DestroyCuModule`,
    `DestroyCuFunction`.
  - So DLSS-G 310.9 falls back to `CreateCubinComputeShaderExV2`.
  - That path then fails in vkd3d-proton for the runtime's `sm_89` kernels.
- **An earlier theory is superseded.** The idea that this needs driver ≥ 595 or an upstream mod fix (the
  [DLSS Unlocked #67](https://github.com/ShyVortex/DLSS-Unlocked/issues/67) triage) no longer holds: TLOU2 fails the
  same way on driver 580.196.07 without the bridge.
- **vkd3d-proton has what's needed.** It exposes NVIDIA's CUDA binary import through `ID3D12DeviceExt`
  (`CreateCubinComputeShaderWithName`) and `ID3D12GraphicsCommandListExt(1)` (`LaunchCubinShader(Ex)`). The CuModule
  calls can be built on top of those.

## 4. Solution (`OptiScaler/nvapi/NvApiCuModuleBridge.{h,cpp}`, `NvApiCuModulePolicy.h`)

- **Entry point:**
  - `NvApiHooks::hkNvAPI_QueryInterface` calls `NvApiCuModuleBridge::TryResolveInterface`, in both External FG
    mode and normal mode.
  - It returns `nullptr` straight away for any interface ID other than the CuModule / Cubin IDs. The lookup then
    carries on as before, so the Reflex hooks (`SetSleepMode`, `Sleep`, markers) are untouched. The first PR
    revision resolved Reflex too early, which bypassed `ReflexHooks` on every platform.
- **CuModule bridge:**
  - **When it's provided:** only when all of these hold:
    - the GPU is NVIDIA;
    - OptiScaler runs on Linux or vkd3d-proton;
    - the real NVAPI returns no function for that ID (`ShouldProvideCuModuleBridge`).
  - A future dxvk-nvapi that implements CuModule, or the Windows driver, keeps its own function.
  - **How the calls map:**
    - `CreateCuModule` keeps the blob.
    - `CreateCuFunction` creates a vkd3d cubin shader for each kernel.
    - `LaunchCuKernelChain(Ex)` launches through `LaunchCubinShader(Ex)`.
    - Dynamic shared memory needs `ID3D12GraphicsCommandListExt1`.
- **Cubin wrapper:**
  - **When it's active:** only when all of these hold:
    - the GPU is NVIDIA;
    - OptiScaler runs on Linux or vkd3d-proton;
    - the real function exists;
    - the target SM is set (`ShouldWrapCubinShaders`).
  - **Which calls it wraps:** `CreateCubinComputeShaderWithName`, `CreateCubinComputeShaderEx`,
    `CreateCubinComputeShaderExV2` and `DestroyCubinComputeShader`.
- **Kernel retargeting:**
  - **Target SM:** Turing 75, Ampere 86, Ada / Blackwell 0 (off). `DXVK_NVAPI_CUBIN_RETARGET_SM` overrides it:
    `0` / `off` turns retargeting off, and 10..99 forces that SM.
  - **PTX fatbins** (magic `0xBA55ED50`): the `.target sm_89` text and the entry's architecture header are rewritten
    to the target SM, so the driver JIT-compiles the PTX for the real GPU.
  - **Raw ELF cubins above the target SM** are swapped for a matching `sm_NN` twin from `nvngx_dlssg.dll` /
    `nvngx_dlss.dll`. The `.nv.shared` size is copied over.
  - **Twin index:**
    - It is kept per `HMODULE`, so a DLL that loads later still gets indexed.
    - It is cleared only when the target SM changes.
  - **Cubins already at or below the target SM** return before any disk read and pass through untouched. That
    covers the SR / RR / NR cubins on the same GPU.
- **RSYNC log throttle (`Streamline_Hooks.cpp`):**
  - On Linux, Streamline logs `RSYNC: setDynamicMFGParams failed` / `setReflexTiming failed` every frame, from
    every worker thread.
  - OptiScaler now keeps the first 5 lines. After that the messages go only to the game's own callback.
- **Packaging:** `package_release.ps1` ships the dlssg-open licence (`$licMap`).
- **Switch (added after 0.9.98, section 9):** `[DLSSG] LinuxCuModuleBridge` (`auto` = on). `false` turns off the
  whole bridge. `DXVK_NVAPI_CUBIN_RETARGET_SM` still controls retargeting only.

## 5. Behaviour Change: DLSS SR on Linux

- Once the CuModule functions exist, NGX uses the CuModule kernel path for DLSS SR too, not only for DLSS-G.
- In Metro 2033 Redux about 8 PTX fatbin entries are retargeted to `sm_86`, and DLSS SR works as before.
- Every DLSS SR game on Linux with Turing or Ampere now runs its NGX kernels through the bridge.

## 6. Test Verification

- **Unit test:** `g++ -std=c++20 -IOptiScaler tests/nvapi_cumodule_bridge_unit.cpp -o /tmp/cumodule_test && /tmp/cumodule_test`
  passes. Run it from the repository root: case 8 reads the sources. Its cases:
  1. target SM resolution and environment overrides;
  2. platform and driver gating;
  3. PTX retarget from `sm_89` to `sm_86` (idempotent);
  4. ELF twin matching and `.nv.shared` propagation;
  5. interface ID tables;
  6. the `LinuxCuModuleBridge` switch defaults to on (section 9);
  7. the launch-failure log throttle (section 9);
  8. the switch's wiring (Config, INI, save) and its position in `TryResolveInterface` (section 9).

  CI passes.

### 6.1 In-game results

| Tester | Game | OptiScaler | Proton | Result |
|---|---|---|---|---|
| maintainer | Metro 2033 Redux | 0.9.98-pre3 | Proton-CachyOS 11.0 | ✅ Bridge active (sm_86). DLSS SR and the game's own NR work. Clean shutdown. |
| maintainer | TLOU2 (sdli1995 0.4.2 External) | 0.9.97 (no bridge) | Proton-CachyOS 11.0 | ❌ `0xBAD00002`, `routed:false status -3`, black screen |
| maintainer | TLOU2 | 0.9.98-pre3 | Proton-CachyOS 11.0-20261015 | ⚠️ DLSS-G created, 65/65 functions through the bridge, 0 failed launches, then a hang (section 7) |
| maintainer | TLOU2 | 0.9.98-pre3 | GE-Proton10-34 + `WINEDLLOVERRIDES="nvml=d"` | ✅ DLSS MFG 4X. 42 logged evaluates, `failed_launches_total 0`, no timeouts. |
| o-qn | Witcher 3 | `3044fed1` | Wineland / Salkim 11.0-20261127 | ✅ 22,239 evaluates over 5 feature instances, 1,091,083 chain launches, 0 create failures, 0 failed launches, clean exit |
| o-qn | Cyberpunk 2077 | PR #45 | Wineland / Salkim 11.0-20261127 | ✅ MFG 2X–6X |

o-qn's launch options: `WINEDLLOVERRIDES="dxgi=n,b" PROTON_ENABLE_NVAPI=1 PROTON_NVIDIA_NVCUDA=1 PROTON_ENABLE_WAYLAND=1`.

## 7. Proton Build Notes (not OptiScaler)

| Proton build | Driver | Result |
|---|---|---|
| Wineland / Salkim `wineland-11.0-20261127` | 620.73.04 | ✅ Witcher 3 and Cyberpunk. No hang across several DLSS-G re-creates. `nvml=d` not needed. |
| GE-Proton10-34 | 580.196.07 | ✅ TLOU2 with `WINEDLLOVERRIDES="nvml=d"`. Without it Wine's `nvml.dll` fails to start (`__wine_init_unix_call failed, status c0000135`) and the game hangs before any window. |
| Proton-CachyOS 11.0-20261015 | 580.196.07 | ❌ TLOU2 hangs right after DLSS-G recreates the swapchain (details below). |
| Proton-CachyOS 11.0, GE-Proton 11 | 620.73.04 | ❌ Cyberpunk crashes at startup (`0x80000003`) before DLSS-G is created (o-qn). |

**The Proton-CachyOS 11.0 hang in TLOU2:**
- **Sequence:** vkd3d-proton recreates the swapchain. Then `winevulkan`'s `signaller_worker wait timed out`, then
  `vkWaitSemaphores` returns `vr -4`. After that, either vkd3d-proton reports device lost (`0x887a0005`) or the game
  sits at 0 FPS.
- **Not caused by the bridge:**
  - At 2X it hung with zero DLSS-G evaluates, so no kernel launched by the bridge was involved.
  - A `winedbg bt all` showed every vkd3d thread waiting inside `winevulkan`, and the DLSS-G workers idle.
  - No thread was in OptiScaler code except the window thread, which was idle in `GetMessage`.
- **Same signature as the Metro F11 hang**
  ([FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md](FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md) section 4.2), which reproduces
  without OptiScaler.
- **Not every Wine 11 build:** Wineland 11.0-20261127 didn't hang for o-qn.
- **Advice for users:** try another Proton build (GE-Proton10 + `nvml=d`, or Wineland / Salkim 11) before
  reporting a DLSS-G hang on Linux.

## 8. Open Points

- **Switch and launch-failure logging:** done in 0.9.99-pre1 and confirmed in game (section 9).
- **Linux 2X fallback** (`AmpereMfgLinuxFsrFallback=auto`):
  - With `AmpereMfgMaxFrames` ≤ 1 it still switches to OptiScaler's XeFG instead of loading the unlocker.
  - The fallback predates the bridge and is unchanged.
  - Whether to keep it as the default now that DLSS-G runs on Linux is a separate decision.
- **Not merged:** o-qn's fork also has a Linux Reflex `SetSleepMode` cap in External mode and a Vulkan swapchain
  boost (`LinuxMfgSwapchainBoost`).
  - The Reflex cap conflicts with rule §8: Reflex limiting is off in External mode.
  - Either needs its own PR and review.

## 9. Follow-up: Bridge Switch and Launch-Failure Logging (after 0.9.98)

- **Why:**
  - Before this, a user whose game broke because of the bridge could only set `DXVK_NVAPI_CUBIN_RETARGET_SM=0`. That
    turns off retargeting, not the CuModule functions.
  - A failed kernel launch returned `NVAPI_ERROR` with no log line, so a black screen or missing FG left nothing in
    `OptiScaler.log`.
- **Switch:** `[DLSSG] LinuxCuModuleBridge` (`auto` / `true` = on, `false` = off; `NvApiCuModulePolicy::BridgeAllowedByConfig`).
  - With `false`, `TryResolveInterface` resolves neither the CuModule nor the Cubin wrapper IDs, so DLSS-G sees plain
    dxvk-nvapi, as on 0.9.97 (`0xBAD00002` on Linux). The log says so once:
    `NvApiCuModuleBridge: turned off by [DLSSG] LinuxCuModuleBridge=false`.
  - It is checked after the interface-ID test, so every other NVAPI interface is untouched, and it never widens the
    gates in section 4.
  - It is read when the game queries NVAPI and DLSS-G keeps the pointers, so a change needs a game restart. INI only:
    there is nothing to change live.
- **Launch-failure logging** (`LaunchCuKernelChain`):
  - A failed launch logs the kernel index, grid and block size, dynamic shared memory, the Ext / Ext1 path and the
    `HRESULT`, plus the running failure count.
  - Throttled (`ShouldLogLaunchFailure`): the first five failures, then only at 10, 100, 1000, …
  - The paths that returned `NVAPI_NO_IMPLEMENTATION` silently now log once: a command list without
    `ID3D12GraphicsCommandListExt(1)`, and a device without `VK_NVX_binary_import` in `CreateCuModule`.
- **Unit tests:** cases 6–8 (section 6).
- **In-game check (maintainer, TLOU2 on Linux, 0.9.99-pre1 `45c0a1a`, GE-Proton10-34 + `WINEDLLOVERRIDES="nvml=d"`,
  driver 580.196.07, RTX 3080 Ti Laptop):**

  | Run | Setting | Result |
  |---|---|---|
  | 1 | default (`auto`) | ❌ GPU fault about 0.8 s after DLSS-G was created: kernel Xid 69 (class error, Ampere compute class `c797`) then Xid 32, vkd3d-proton `VK_ERROR_DEVICE_LOST`. No "kernel launch failed" line: vkd3d-proton accepted every launch. |
  | 2 | default (`auto`), same build, Proton and launch options | ✅ Bridge line logged, DLSS-G created, 3,105 evaluates in about 75 s in `eOn`, no launch failures, no Xid. |
  | 3 | `LinuxCuModuleBridge=false` | ✅ "turned off" line logged once; `CreateFeature(11)` failed with `0xBAD00002`, black screen, as on 0.9.97. No Xid. |

  - Run 1 did not happen again. This PR does not change the launch success path, so the fault is intermittent and not
    caused by the switch or the logging. The same launch options (`VKD3D_CONFIG=descriptor_heap PROTON_VKD3D_HEAP=1`)
    were also on in the 0.9.98 run that worked. If it comes back: test 0.9.98 final in the same setup.
