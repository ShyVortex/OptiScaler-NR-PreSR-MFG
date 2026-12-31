# Frame Generation: Ampere NGX Core Needs Blackwell Architecture for the 310.9 DLSS-G Runtime

## 1. Overview & Environment

- **Reported by:** AC Shadows DLSSG Internal and External FG verification on Ampere, and the
  [PR #64](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/64) review of the first arch-spoof commits.
- **Host environment (verified by `uname -r`, `/etc/os-release`, `nvidia-smi`):**
  - CachyOS Linux, kernel `7.3.7-2-cachyos-eac`;
  - NVIDIA GeForce RTX 3060 (12 GB), driver `620.85.02`.
- **In-game verification environment (from the PR #64 verification runs):**
  - AC Shadows (`/home/nassar/Games/AC_Shadows`), Heroic sideload launcher, wineland-proton (Wine 11);
  - OptiScaler v0.10.17-pre1 (`version.dll`);
  - `dlssg_sm86` `0.4.3-bugfix2` (open-source reconstruction on the PR #64 branch),
    `Is3101Runtime=false`, bundled 310.9.16 DLSS-G runtime at
    `OptiScaler/dlssg_sm86/dlssg_sm86/runtime/nvngx_dlssg.dll`;
  - Internal run INI: `[DLSSG] MfgUnlock=true`, `AmpereMfgMode=Internal`, `AmpereMfgMaxFrames=2`;
    `[FrameGen] Enabled=true`, `FGInput=Upscaler`, `FGOutput=DLSSG`;
  - External run INI: `[FrameGen] External=true`, `[DLSSG] MfgUnlock=true`, `AmpereMfgMode=External`,
    `AmpereMfgMaxFrames=5`; the game's DLSS Frame Generation enabled in-game.

## 2. Symptoms

With `_nvngx.dll` receiving Ada (`0x190`) on Ampere while the 310.9.16 DLSS-G runtime ran:

- Internal mode:
  - NGX core logs `NGXSecureLoadFeature:1608 Selected feature module (best choice) is disqualified. Feature is not
    available.`;
  - the game's Streamline 2.7.15 warns `dlss_gEntry.cpp:345[updateEmbeddedJSON] Disabling DLSS-G since it is not
    supported on current hardware`;
  - OptiScaler's own Streamline 2.14.16 session logs `ngxResult not implemented` for the DLSS-G feature requirements,
    `dlss_gEntry.cpp:1485[slOnPluginStartup] NGX indicates DLSS-G is not available - DLSS-G cannot run`,
    `StreamlineProxy::InitWithD3D12 Streamline D3D12 device bind or Reflex options failed: 31`,
    `DLSSG_Dx12::CreateSwapchain Streamline D3D12 session is not available`;
  - Streamline writes minidumps while the failed session tears down, and the game falls back to FSR (`BAD0000B`), with
    no DLSS-G frames (`dlssg_sm86` log has no `evaluate_sample` entries).
- External FG mode:
  - `DX12 error: 0x80004004` (`E_ABORT`); NGX core logs
    `NGXValidateSnippetMetaData:1499 [feature=32765] error: snippet is using newer GPU arch 1B0 > 190` and
    `Selected feature module (best choice) is disqualified`;
  - `NVSDK_NGX_D3D12_CreateFeature Native CreateFeature failed: 0xBAD0000B`, `sl.dlss_g.dll` throws an access
    violation (`0xC0000005` at `sl.dlss_g.dll+0x3dbcb`), and the game aborts.

When NGX core receives Blackwell (`0x1B0`) for the NGX core caller:

- Streamline `sl.dlss_g` loads and accepts the 310.9.16 module;
- `DLSS-G interpolation state changed from disabled to enabled (mode=sl::DLSSGMode::eOn, numFramesToGenerate=2,
  SyncInterval=0)`;
- the mod log shows continuous `evaluate_sample` records with `status=1, mfc=2`, `mfi` alternating 1/2, and
  `cu_substituted=65`; no exceptions or new minidumps.

## 3. Validity Assessment

A real architecture-spoofing gap, not a user configuration or mod installation error:

- The 310.9.16 DLSS-G runtime module declares Blackwell-generation NGX metadata; NGX core disqualifies it when the NGX
  core caller reads Ada from `NvAPI_GPU_GetArchInfo`.
- The legacy 310.1 runtime does not need the Blackwell answer; Ampere FG callers such as `sl.common`, `sl.interposer`
  and `sl.dlss_g` must keep Ada (`0x190`), and non-FG callers (`nvngx_dlss.dll`, `nvngx_dlssd.dll`,
  `nvngx_dlssnr.dll`, `nvngx_dlssg.dll`, NVAPI, the backend) must keep the physical architecture so DLSS SR/RR never
  loads Ada/Blackwell-only cubins on SM75/SM86 hardware.
- The first PR #64 commit (`c3169c30`) misdiagnosed the source of the `0x190` answer and changed External mode for the
  default sdli1995 package too. The review asked for the real source and noted that the new caller matching missed OTA
  Streamline plugins (`190_E658700.dll`) and game executables, and that Turing and a missing mod DLL were affected.

## 4. Root-Cause Investigation (Corrected)

### 4.1 What the open-source proxy actually spoofs

At `fbd107f` / `2764a7b` (`external/dlssg_sm86`, the open-source reconstruction used on the PR #64 branch, not present
on `origin/main` at this branch's base):

- `src/common/spoof_policy.h`, `isExcludedModule` excludes `_nvngx.dll`, `nvngx_*`, `nvapi*`, `sm86_backend.dll`,
  `\driverstore\filerepository\`, NGX model-store files except `models\sl_*` (so OTA Streamline plugins such as
  `190_E658700.dll` and game `.exe` files **are** rewritten), and `.bin` payloads.
- `applySpoofForCaller` returns `false` for excluded modules and leaves the real architecture on `_nvngx.dll`.
  **The proxy was therefore not what reported `0x190` to NGX core** in that installation. The earlier claim that the
  proxy's global spoof gave Ada to `_nvngx.dll` was wrong.

### 4.2 The backend hook was active and already reports Blackwell

- `src/backend/runtimes/310_9_x/backend.cpp`, `hookedGetGpuArchitecture` (`NVSDK_NGX_GetGPUArchitecture`) and
  `hookedGetGpu` return `dlssg::sm::kArchBlackwell` (`0x1B0`) unconditionally; the mod log confirmed it was active
  (`hook_get_gpu_arch reported: 432`).
- That hook answers the DLSSG runtime's internal architecture gate, not NGX core's `NvAPI_GPU_GetArchInfo` call during
  feature-module qualification. It was not the source of the 0x190 answer either.

### 4.3 Actual sources of the 0x190 answer

1. **OptiScaler's own `hkNvAPI_GPU_GetArchInfo`** (`OptiScaler/nvapi/NvApiHooks.cpp`): it spoofed every FG caller,
   including `_nvngx.dll`, to Ada (`0x190`) whenever `FGDLSSGAmpereMfgUnlock` was set. In External FG mode
   `hkNvAPI_QueryInterface` forwarded `NvAPI_GPU_GetArchInfo` raw, so this was the Internal-mode answer (and the
   reason the PR #64 commit added a Blackwell exception).
2. **Caller misattribution under stacked NVAPI detours:** when OptiScaler's `hkNvAPI_QueryInterface` sits beneath
   another NVAPI hook (for example the proxy's Detours hook on `nvapi_QueryInterface`), `_ReturnAddress()` in
   `hkNvAPI_GPU_GetArchInfo` can resolve to the hooking module (`version.dll` / `dlssg_sm86.dll`). That leaf matches
   the `version` / `dlssg` FG caller strings, so OptiScaler spoofs the struct to Ada and returns it; a proxy layer
   above then treats the already-Ada value as the "real" architecture for its excluded `_nvngx.dll` path and passes
   the Ada answer through.
3. **fakenvapi:** `OptiScaler/nvapi/fakenvapi/nvapi_calls.cpp`, `NvAPI_GPU_GetArchInfo` unconditionally fills
   `NV_GPU_ARCHITECTURE_AD100` / `NV_GPU_ARCH_IMPLEMENTATION_AD102` (`0x190`), regardless of the physical GPU. The old
   `< NV_GPU_ARCHITECTURE_AD100` guard in `hkNvAPI_GPU_GetArchInfo` also skipped the Blackwell rewrite when the
   underlying provider already returned Ada; the reworked hook now writes the policy target even over an existing Ada
   answer and restores the physical architecture for non-FG callers.
4. **dxvk-nvapi:** `DXVK_NVAPI_GPU_ARCH` can override the reported architecture, and `GetArchitectureId()` returns
   AD100 (`0x190`) for device IDs at or above `0x2600` in its arch table. On Linux/Proton this can supply the Ada answer
   beneath OptiScaler's hook as well.

## 5. Solution

### 5.1 Pure policy (`OptiScaler/nvapi/NgxArchSpoofPolicy.h`)

- Constants: Turing `0x160`, Ampere `0x170`, Ada `0x190`, Blackwell `0x1B0`.
- `IsNgxCoreCaller` matches `_nvngx.dll`, `nvngx.dll` and any leaf containing `_nvngx`.
- `IsOtaNgxPluginName` matches the NGX OTA model plugin naming pattern `digits_hex.dll` such as `190_E658700.dll`.
- `IsNonFgModule` excludes `nvngx_*` (DLSS SR/RR/NR/DLSS-G feature modules), `nvapi*`, `sm86_backend.dll` and `.bin`.
- `IsProxyFgCaller` covers what the proxy spoofs: game executables (`.exe`), OTA plugins, `sl.common`, `sl.dlss_g`,
  `sl.interposer` and other `sl.*` modules, `dlssg`/`version` proxy modules, and NGX core. Non-FG modules are excluded.
- `IsInternalFgCaller` preserves the legacy Internal-mode set (Streamline/dlssg/version; `.exe` stays non-FG; NGX core
  on Turing stays physical to keep direct DLSS SR from loading Ada cubins,
  `docs/issues/FG/FG-FORZA-HORIZON-DIRECT-NGX-DLSSG-CRASH.md`).
- `RuntimeLoaded(dllFound, dllLoaded, fsrFallbackActive)` requires the unlocker status to report an actually loaded DLL;
  config flags alone never establish it. Missing DLL / FSR fallback = not loaded.
- `ExternalOwnsArchSpoof(variantEligible, runtimeLoaded, explicitSpoofSetting)` requires an eligible variant, a loaded
  runtime, and an auto/absent `AmpereMfgSpoofArchToGame` (explicit `1`/`true` or `0`/`false` stays with the user).
- `Decide(caller, Inputs)` returns the active/fgCaller/spoof/target truth table.

### 5.2 Internal mode (Ampere 310.9 NGX-core Blackwell exception)

- `NgxArchSpoofPolicy::Decide` reports Blackwell (`0x1B0`) to NGX core on Ampere only when `ampereMfgInternalActive` is
  true, `AmpereMfgLoader::GetStatus()` reports `DllFound && DllLoaded && !FsrFallbackActive`, and `!Is3101Runtime`.
- Legacy 310.1, a missing mod DLL, non-Internal sessions, and every non-NGX FG caller keep Ada (`0x190`); non-FG
  callers keep the physical architecture. Missing DLL therefore never gets a Blackwell spoof.
- `NvApiHooks::hkNvAPI_GPU_GetArchInfo` decides through `NgxArchSpoofPolicy::Decide` and logs
  `Spoofed GPU arch to Blackwell (0x1B0) ...` / `... Ada (0x190) ...`.

### 5.3 External mode spoof ownership rework

- **Choice for the default sdli1995 package:** this branch is based on `origin/main`, which has no
  `ModVariant::DlssgSm86OpenSource` (that variant exists only on the PR #64 branch). We therefore took the second
  review option: **the default sdli1995 package keeps exactly its pre-change External behavior** — proxy arch spoof
  on, `SpoofArchToGame` omitted for `auto`, and no OptiScaler `NvAPI_GPU_GetArchInfo` interception in the External
  `hkNvAPI_QueryInterface` branch. When the open-source variant reaches `main`, it can be added to
  `AmpereMfgLoader::ExternalSpoofVariantEligible` alongside the non-sdli1995 fork.
- On this branch the non-sdli1995 fork (`ModVariant::SilyNoMeta`) is the eligible variant. OptiScaler takes External
  ownership only when `OptiScalerOwnsExternalArchSpoof` is true: variant eligible **and** runtime actually loaded
  (`DllFound && DllLoaded && !FsrFallbackActive`) **and** `AmpereMfgSpoofArchToGame` is auto/absent. A missing DLL or
  explicit `1`/`true`/`0`/`false` leaves the proxy path enabled and writes the setting unchanged.
- Only when ownership is true does:
  - `AmpereMfgLoader::GenerateIniContent` pass `optiScalerOwnsArchSpoof = true` to `FormatIniContent030` (writing
    `SpoofArchToGame=0` for auto; explicit values still win);
  - `hkNvAPI_QueryInterface`'s External branch resolve `o_NvAPI_GPU_GetArchInfo` and return
    `&hkNvAPI_GPU_GetArchInfo`. Existing External branches (DRS `GetSetting`, `SetFlipConfig` stub policy, CuModule
    bridge, NR pass-borrow) are untouched.
- In an owned External session the policy matches the proxy's Auto behavior for all covered callers: Turing reports
  Blackwell (`0x1B0`) to FG callers **including NGX core** (using the proxy-equivalent caller set; Turing NGX core is
  not skipped by the Internal `allowNvngxSpoof` rule); Ampere reports Ada (`0x190`) except NGX core on a loaded 310.9
  runtime, which gets Blackwell (`0x1B0`). Non-FG modules get the physical architecture restored. Game `.exe` and OTA
  `190_E658700.dll` callers are matched, fixing the gaps in the removed PR #64 commit.

### 5.4 Tests and other touched files

- New `tests/ngx_arch_spoof_policy_unit.cpp` (policy truth table + INI ownership + production wiring).
- Updated `tests/nvapi_arch_caller_unit.cpp` (Turing NGX core physical expectation corrected; references the new
  exception test), `tests/ampere_mfg_mode_config_unit.cpp` (ownership flag naming and sdli1995 External parity).
- Added `OptiScaler/nvapi/NgxArchSpoofPolicy.h` to `OptiScaler/OptiScaler.vcxproj` / `.filters`.

## 6. Verification

- Unit tests (g++ `-std=c++20`):
  - `tests/ngx_arch_spoof_policy_unit.cpp` — 10/10 PASS;
  - `tests/nvapi_arch_caller_unit.cpp` — 4/4 PASS;
  - `tests/ampere_mfg_mode_config_unit.cpp` — PASS;
  - `tests/dlssg_sm86_v030_ini_unit.cpp`, `tests/dlssg_sm86_ini_smoke.cpp`, `tests/sdli1995_043_ini_unit.cpp`,
    `tests/ampere_mfg_status_text_unit.cpp`, `tests/mfg_unlocker_select_unit.cpp`, `tests/mfg_section_policy_unit.cpp`,
    `tests/turing_dual_runtime_unit.cpp`, `tests/linux_flipconfig_policy_unit.cpp`,
    `tests/nvapi_cumodule_bridge_unit.cpp`, `tests/kernel_hooks_nvngx_dlssg_unit.cpp`,
    `tests/nvapi_header_order_unit.cpp`, `tests/mfg_parameter_sanitization_unit.cpp`,
    `tests/nr_pass_borrow_nvapi_wiring_unit.cpp` — PASS.
- Formatting/encoding: clang-format 23.1.3 `--dry-run --Werror` clean; UTF-8 BOM on all modified/new C++ files;
  `git diff --check origin/main` clean.
- In-game verification record from the PR #64 branch runs (AC Shadows, RTX 3060, wineland-proton):
  - Internal (`AmpereMfgMode=Internal`, 310.9.16 runtime): `OptiScaler.log` showed
    `Spoofed GPU arch to Blackwell (0x1B0) for FG caller '_nvngx.dll' (real: 170)` and Ada for
    `sl.interposer.dll` / `sl.common.dll`; NGX feature 11 requirements `minHW 0x190`; no
    `Selected feature module ... is disqualified`, no `NGX indicates DLSS-G is not available`, no
    `Streamline D3D12 session is not available`; Streamline logged
    `DLSS-G interpolation state changed from disabled to enabled (mode=sl::DLSSGMode::eOn, numFramesToGenerate=2,
    SyncInterval=0)`; the mod log showed continuous `evaluate_sample` (`status=1, mfc=2`, `mfi` alternating 1/2,
    `cu_substituted=65`, `cu_passthrough=0`); 0 `Exception detected` lines, 0 new minidumps, game running past
    1.5 minutes.
  - External (`External=true`, open-source reconstruction variant on the PR #64 branch): with the hook answering
    `_nvngx.dll` Blackwell, `CreateFeature` succeeded (`NVSDK_NGX_D3D12_CreateFeature Native CreateFeature success,
    HandleId: 1`), `evaluate_sample` ran with `status=1, mfc=1, mfi=1, max=5, cu_substituted=65`, 0 exceptions and the
    game ran past 3 minutes.
  - **Correction to the old record:** those runs did not prove that the proxy spoofed `_nvngx.dll`. At
    `fbd107f`/`2764a7b` `isExcludedModule` excludes `_nvngx.dll`, so the `0x190` it previously received came from
    OptiScaler's own `hkNvAPI_GPU_GetArchInfo` (or an underlying fakenvapi/dxvk-nvapi answer), not the proxy.
  - This branch's SilyNoMeta External ownership path and the missing-DLL/OTA/Turing permutations are covered by unit
    tests only at this time; no in-game test has been run for them yet.
