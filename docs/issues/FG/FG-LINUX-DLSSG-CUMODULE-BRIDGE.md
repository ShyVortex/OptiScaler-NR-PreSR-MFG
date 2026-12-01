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
- **No INI setting.** The only switch is the environment variable above.

## 5. Behaviour Change: DLSS SR on Linux

- Once the CuModule functions exist, NGX uses the CuModule kernel path for DLSS SR too, not only for DLSS-G.
- In Metro 2033 Redux about 8 PTX fatbin entries are retargeted to `sm_86`, and DLSS SR works as before.
- Every DLSS SR game on Linux with Turing or Ampere now runs its NGX kernels through the bridge.

## 6. Test Verification

- **Unit test:** `g++ -std=c++20 -IOptiScaler tests/nvapi_cumodule_bridge_unit.cpp -o /tmp/cumodule_test && /tmp/cumodule_test`
  passes. Its five cases:
  1. target SM resolution and environment overrides;
  2. platform and driver gating;
  3. PTX retarget from `sm_89` to `sm_86` (idempotent);
  4. ELF twin matching and `.nv.shared` propagation;
  5. interface ID tables.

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

- **No INI kill switch.** If the bridge itself breaks a game, the only workaround is
  `DXVK_NVAPI_CUBIN_RETARGET_SM=0`, and that turns off retargeting only, not the CuModule functions. o-qn may send
  a switch and launch-failure logging in a later PR.
- **Linux 2X fallback** (`AmpereMfgLinuxFsrFallback=auto`):
  - With `AmpereMfgMaxFrames` ≤ 1 it still switches to OptiScaler's XeFG instead of loading the unlocker.
  - The fallback predates the bridge and is unchanged.
  - Whether to keep it as the default now that DLSS-G runs on Linux is a separate decision.
- **Not merged:** o-qn's fork also has a Linux Reflex `SetSleepMode` cap in External mode and a Vulkan swapchain
  boost (`LinuxMfgSwapchainBoost`).
  - The Reflex cap conflicts with rule §8: Reflex limiting is off in External mode.
  - Either needs its own PR and review.
