# Streamline: Two Threads Start the Hosted Interposer, Every Plugin Boots Twice, `sl.pcl.dll` Crashes

## 1. Overview & Environment

- **Report**: maintainer review of the overlay PR. The split-out change serialises OptiScaler's hosted Streamline
  boot; the maintainer asked for a log showing the double `slInit` / plugin startup and the game and settings that
  trigger it, plus an analysis of the deadlock risk in the review (`.agents/rules/optiscaler-architecture.md`
  section 4, `docs/issues/FG/FG-STREAMLINE-FAILED-SESSION-RELEASE.md`).
- **Test environment** (verified by command and from the logs quoted below):
  - CachyOS Linux, kernel `7.3.7-2-cachyos`; NVIDIA GeForce RTX 3060 (GA106, 12 GB), driver `620.85.02`
    (`nvidia-smi`: `NVIDIA-SMI 620.85.02`, `KMD Version: 620.85.02`, `CUDA UMD Version: 13.5`).
  - Heroic 2.22.4, Proton `wineland-11.0-20261202` (build at 2026-12-02 13:29:44+00:00, `steamrt4`).
  - DXVK `6f8902cf6def91294c304d9351b89029e6d55b2a dxvk (heads/salkim)`, vkd3d-proton
    `74994817cdec65c028319b2d9cd344ba8d2895e9 vkd3d-proton (remotes/origin/salkim)` (application version 3.2.0,
    `vkd3d-proton-salkim`), dxvk-nvapi `e18fba884ec0d0a261e4686c8c19b0a4337064bb (remotes/origin/salkim)`.
  - **Assetto Corsa** (`acs.exe`, Heroic sideload), D3D11 game through OptiScaler's `Dx11wDx12` bridge: the D3D11
    backbuffer on DXVK, the DLSS-G swapchain on vkd3d-proton. Streamline `v2.14.16.b742680bf` (built
    2026-09-30 11:45:07), host SDK `v2.11.1`.
- **Settings of the crashing run** (from the log's own config dump, `OptiScaler.log` at `05:40:00`):
  - `[FrameGen] External=false`, `Enabled=true`, `FGInput=upscaler`, `FGOutput=dlssg`.
  - `[DLSSG] MfgUnlock=true`, `MfgUnlocker=auto`, `AmpereMfgMode=Internal`, `AmpereMfgMaxFrames=4`,
    `AmpereMfgLogLevel=1` (the RTX 20/30 `dlssg_sm86` unlocker serving DLSS-G from inside OptiScaler).
  - `DllMain AmpereMfg internal mode active` (the mod routes the game's DLSS-G), `LogLevel 1`.
- **Status**: fix proposed in its own PR, awaiting review. No in-game report after the fix yet; the deadlock
  question raised in review is answered in section 5.

## 2. Reported Symptoms

The game starts, Streamline loads, and the process dies inside Streamline before the first generated frame. Wine
reports a security-check fast fail:

```
9054:01b0:err:seh:NtRaiseException Unhandled exception code c0000409 flags 1 addr 0x6fffe86ca71f
```

`c0000409` is `STATUS_STACK_BUFFER_OVERRUN` (`__report_gsfailure` / `__fastfail`), and the address is inside
`sl.pcl.dll` (loaded at `0x6FFFE8690000` in that run, offset `0x3A71F`). The exception is raised once, from a
Streamline worker thread, not from the game's own code.

The same run logs Streamline's own warning that API calls arrived before `slInit()` had finished, which is the
symptom that points at the real cause:

```
sl.cpp:226[operator ()] Seems like some DX/VK APIs were invoked before slInit()!!! This may result in incorrect behaviour.
```

## 3. Evidence

### 3.1 Two `slInit` callers, 3 ms apart

`StreamlineProxy::LoadStreamline` logs its path, and it ran twice, from two threads, while the D3D11 -> D3D12
interop device was being created:

```
[05:40:08.529715] [I] WithDx12::GetD3D12DeviceFromD3D11 D3D12 interop device created on D3D11 adapter: NVIDIA GeForce RTX 3060 (Low Hash Rate)
[05:40:08.538381] [I] StreamlineProxy::LoadStreamline Trying to load sl.interposer.dll from dll path: X:\Games\Assetto Corsa\OptiScaler\streamline\sl.interposer.dll
[05:40:08.541164] [I] StreamlineProxy::LoadStreamline Trying to load sl.interposer.dll from dll path: X:\Games\Assetto Corsa\OptiScaler\streamline\sl.interposer.dll
[05:40:08.734733] [I] StreamlineProxy::HookStreamline Result: true
[05:40:08.734837] [I] StreamlineProxy::HookStreamline Result: true
```

Both calls reach `HookStreamline`: the empty separator line it prints appears twice as well, and the two
`Result: true` lines are 104 us apart. The two known callers of `StreamlineProxy::InitWithD3D12` are
`D3D12Hooks::HookDevice` (`OptiScaler/hooks/D3D12_Hooks.cpp`, from the game's `D3D12CreateDevice`) and
`DLSSG_Dx12::CreateSwapchain` / `CreateSwapchain1` / the device-change path
(`OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp`): the device arrives on the thread that created it, the swapchain on
the game's present thread.

`InitWithD3D12` checks `_isD3D12Inited` and then spends ~200 ms in `LoadStreamline` + `slInit`. Two callers that
both pass the check before either of them sets the flag both call `slInit`.

### 3.2 Streamline starts its plugins twice

`slInit` is not re-entrant, and the interposer's plugin manager is not either. Both calls ran it, and each start
printed the host SDK line from its own thread (Streamline's clock plus wall clock):

```
[05:40:10.706392] [I] SL Log: [05-40-10][streamline][info][tid:400][2s:042ms:836us]pluginManager.cpp:430[setHostSDKVersion] Streamline v2.14.16.b742680bf - built on Wed Sep 30 11:45:07 2026 - host SDK v2.11.1
[05:40:10.706557] [W] SL Log: [05-40-10][streamline][warn][tid:400][2s:043ms:018us]ota.cpp:743[readServerManifest] Failed to open manifest file at: C:\ProgramData\NVIDIA/NGX/models/nvngx_config.txt
[05:40:10.745886] [W] SL Log: [05-40-10][streamline][warn][tid:432][2s:082ms:297us]sl.cpp:226[operator ()] Seems like some DX/VK APIs were invoked before slInit()!!! This may result in incorrect behaviour.
[05:40:10.745996] [I] SL Log: [05-40-10][streamline][info][tid:432][2s:082ms:427us]pluginManager.cpp:430[setHostSDKVersion] Streamline v2.14.16.b742680bf - built on Wed Sep 30 11:45:07 2026 - host SDK v2.11.1
```

`setHostSDKVersion` is printed once per `slInit`, by `pluginManager.cpp:430`, and this run printed it twice,
40 ms apart, from **`tid:400` and `tid:432`**. Thread 432's calls into the interposer arrived while thread 400's
`slInit` was still starting the plugins, hence `sl.cpp:226`, and thread 432 then started the plugins a second time
on top of them.

### 3.3 The crash

```
9054:01b0:err:seh:NtRaiseException Unhandled exception code c0000409 flags 1 addr 0x6fffe86ca71f
```

One `NtRaiseException` in the whole run: the second plugin startup ends inside `sl.pcl.dll`, in a
`__security_check_cookie` / `__fastfail` path. `sl.pcl.dll` is the PCL plugin `kFeaturePCL` asks for, one of the
three features this proxy requests (`sl::kFeatureDLSS_G`, `sl::kFeatureReflex`, `sl::kFeaturePCL`).

## 4. Validity Assessment & Root Cause

A genuine race in `OptiScaler/proxies/Streamline_Proxy.h`, not a configuration problem: `FGInput=upscaler` +
`FGOutput=dlssg` on a `Dx11wDx12` bridge is the supported way to get DLSS-G in a D3D11 game, and the double start
happens inside OptiScaler's own proxy.

- `InitWithD3D12`, `InitWithD3D11` and `ShutdownD3D12` mutate the same session state (`_isD3D12Inited`,
  `_ownsD3D12Session`, `_isD3D12Requested`, `_dll`, the resolved exports) with no lock.
- The check-then-init pattern is not atomic, so the second caller overlaps the first.
- `slInit` and the plugin manager behind it are not re-entrant: plugin state is a process-wide `static`, and two
  concurrent starts corrupt it (the plugin manager, the PCL plugin's globals, and the OTA manifest read above).
  Streamline itself detects the overlap (`sl.cpp:226`) and then continues into a corrupted start.

This is the same class of fault that `StreamlineSessionPolicy` already guards on the shutdown side
(`docs/issues/FG/FG-STREAMLINE-FAILED-SESSION-RELEASE.md`): the session is owned by the proxy, so its state must
be changed by one thread at a time.

## 5. Deadlock-Risk Analysis (review question)

The maintainer's concern: `slInit` loads the plugins while holding the new lock, so a second thread waiting on that
lock *while it holds the loader lock* would deadlock. That inverted order does not exist for the current callers:

- **Lock order is `_initMutex -> (loader lock)`.** `InitWithD3D12` and `LoadStreamline` take `_initMutex` as their
  first statement; `LoadStreamline` then calls `NtdllProxy::LoadLibraryExW_Ldr`, which enters the loader lock. The
  lock is never held in the other order.
- **A waiter holds nothing.** The two callers (`DLSSG_Dx12`'s constructor and `D3D12_Hooks.cpp`) call
  `LoadStreamline()` before `InitWithD3D12`, outside the lock. A thread blocked on `_initMutex` can therefore be
  waiting at the top of `LoadStreamline` **or** at the top of `InitWithD3D12`; in both cases it is waiting *before*
  it enters `LoadLibraryExW_Ldr`, so it does not hold the loader lock. The loader lock is held only inside
  `LoadLibrary...` and released when that call returns, so a waiter cannot hold the loader lock while blocking on
  `_initMutex`: there is no `_initMutex -> loader lock` versus `loader lock -> _initMutex` cycle.
- **No caller runs under the loader lock.** Both known call sites are device/swapchain work:
  `D3D12Hooks::HookDevice` from the game's `D3D12CreateDevice` hook, and `DLSSG_Dx12::CreateSwapchain` /
  `CreateSwapchain1` (and the device-change path in `DLSSG_Dx12.h`) from the present/swapchain path. Neither is
  reached from `DllMain`, a loader notification, or a Streamline/NVNGX plugin callback, so no thread can hold the
  loader lock and then ask for `_initMutex`.
- **`std::recursive_mutex`, not `std::mutex`.** `InitWithD3D12` reaches `ShutdownD3D12()` on the same thread when
  `StreamlineSessionPolicy::ReleaseAfterInit` reports a half-made session (and a later attempt re-enters
  `InitWithD3D12`); `InitWithD3D12` and `InitWithD3D11` also call `LoadStreamline()` on the same thread. A plain
  mutex would self-deadlock there.

If a future caller ever invokes `LoadStreamline` or `InitWithD3D12` while the loader lock is held (for example from
`DllMain` or from a `LdrRegisterDllNotification` callback), this needs revisiting: the lock would have to be taken
before the loader lock is entered or the load moved out of the critical section. That is not the case today.

## 6. Fix

`OptiScaler/proxies/Streamline_Proxy.h`:

```cpp
inline static std::recursive_mutex _initMutex {};
```

locked as the first statement of `LoadStreamline`, `InitWithD3D11`, `InitWithD3D12` and `ShutdownD3D12`
(`std::lock_guard<std::recursive_mutex> initLock(_initMutex);`). Locking `LoadStreamline` closes the earlier race
window: `DLSSG_Dx12`'s constructor and `D3D12_Hooks.cpp` call `LoadStreamline()` before `InitWithD3D12`, outside
that lock, so without it two threads could interleave `DisableChecks`/`EnableChecks` and `_dll = LoadLibraryExW_Ldr(...)`
(one re-enabling checks while the other loads, and a second null load overwriting `_dll`). The second caller now
waits for the first start to finish and then sees `_isD3D12Inited == true`, so `slInit` runs once. `ShutdownD3D12`
takes the same lock so a shutdown cannot overlap a start either.

Scope: this PR is only that lock (plus this document). The overlay changes it originally travelled with are in their
own PR (`docs/issues/FG/FG-VK-OVERLAY-TWO-DEVICE-DEVICE-LOST.md`); no `AmpereMfgLoader::TrySetup` or RSYNC change
is included.

## 7. Tests

- `tests/streamline_init_lock_unit.cpp` (standalone source assertions, g++ `-std=c++20 -Wall -Wextra`): checks that
  `_initMutex` is declared as `std::recursive_mutex`, and that
  `std::lock_guard<std::recursive_mutex> ...(_initMutex)` is the first statement of `LoadStreamline`,
  `InitWithD3D12`, `InitWithD3D11` and `ShutdownD3D12`. Passes.
- `OptiScaler/proxies/Streamline_Proxy.h`: UTF-8 BOM preserved, `clang-format --dry-run --Werror` clean.
- In game: still to be confirmed by the maintainer. The expected log after the fix is a single
  `StreamlineProxy::LoadStreamline Trying to load sl.interposer.dll` and a single
  `pluginManager.cpp:430[setHostSDKVersion]` line per session.

## 8. References

- `.agents/rules/optiscaler-architecture.md`, section 4 - OptiScaler's own Streamline D3D12 session, its ownership
  and the single shutdown path.
- `docs/issues/FG/FG-STREAMLINE-FAILED-SESSION-RELEASE.md` - `StreamlineSessionPolicy`: only an owned session may
  be shut down, and a failed start releases it.
- `docs/issues/FG/FG-STREAMLINE-DISABLE-OTA.md` - the `[NvApi] DisableOTA` preferences this `slInit` path sets.
- `docs/issues/FG/FG-VK-OVERLAY-TWO-DEVICE-DEVICE-LOST.md` - the overlay fixes this lock was split away from.
- `docs/issues/FG/FG-LINUX-DLSSG-CUMODULE-BRIDGE.md` - the Linux DLSS-G path this hosted session is used for.
