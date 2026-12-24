# Frame Generation: External FG + DLSS FG Crashes on Ampere (NGX Snippet Arch 1B0 > 190)

## 1. Overview & Environment

- **Reported by:** user running AC Shadows with External FG + DLSS FG on Ampere: the game crashed with
  `DX12 error: 0x80004004`.
- **Environment (verified by command):**
  - CachyOS Linux, kernel `7.3.7-2-cachyos-eac`;
  - NVIDIA GeForce RTX 3060 (12 GB), driver `620.85.02`;
  - AC Shadows (`/home/nassar/Games/AC_Shadows`), Heroic sideload launcher, wineland-proton (Wine 11);
  - OptiScaler v0.10.17-pre1 (`version.dll`), `dlssg_sm86` `0.4.3-bugfix2` open-source reconstruction with bundled
    310.9.16 DLSS-G runtime;
  - INI: `[FrameGen] External=true`, `[DLSSG] MfgUnlock=true`, `AmpereMfgMode=External`, `AmpereMfgMaxFrames=5`;
    the game's DLSS Frame Generation is enabled in-game.

## 2. Symptoms

The game crashed on enabling/toggling DLSS with the dialog `DX12 error: 0x80004004` (`E_ABORT`). `OptiScaler.log`
(the 14:29 run) shows:

- `AmpereMfgLoader::TrySetup` loads the open-source mod (`Variant: 3`, `Is3101Runtime: false`) and its runtime
  redirect rewrites `NVStreamline\production\nvngx_dlssg.dll` (310.2.1) to the bundled 310.9.16 runtime; the backend
  installs (`install active`, `hook_get_gpu_arch reported: 432`).
- `NGXValidateSnippetMetaData:1499 [feature=32765] error: snippet is using newer GPU arch 1B0 > 190`, followed by
  `NGXSecureLoadFeature:1608 Selected feature module (best choice) is disqualified. Feature is not available.`
- At 14:30:12:
  - `NVSDK_NGX_D3D12_CreateFeature Passthrough to native NGX CreateFeature for feature 11`
  - `NVSDK_NGX_D3D12_CreateFeature Native CreateFeature failed: 0xBAD0000B`
  - Streamline `createNGXFeature ... failed 0xbad0000b`
  - `Exception detected - thread 956 - creating mini-dump .../1798115412665365/sl-sha-c9e525a8.dmp`
- The minidump is a `0xC0000005` access violation at `NVStreamline\production\sl.dlss_g.dll+0x3dbcb` on thread 956.
- The game's own Streamline 2.7.15 had loaded `sl.dlss_g` and `sl.common` normally (`getSystemCaps Adapter 0
  architecture 0x190`).

## 3. Validity Assessment

A genuine OptiScaler External FG architecture-spoofing defect, not a user configuration or mod install error:

- The mod is installed and active correctly (`backend_loaded`, `runtime_redirect`, `install active`,
  `hooks_installed`).
- In External FG mode `State::Instance().externalFrameGeneration` is true, so `NvApiHooks::hkNvAPI_QueryInterface`
  returned raw NVAPI function pointers for architecture queries; OptiScaler's caller-scoped
  `hkNvAPI_GPU_GetArchInfo` was never handed out.
- Meanwhile the open-source mod's proxy `arch_spoof` (enabled because External mode's generated
  `dlssg_sm86.ini` omits `SpoofArchToGame`, defaulting to enabled) reported Ada `0x190` to `_nvngx.dll`.
- The bundled 310.9.16 DLSS-G NGX module declares Blackwell (`0x1B0`) metadata; NGX core rejects it whenever the
  adapter architecture it receives is `0x190`. The game then fails feature-11 creation and aborts with
  `DX12 error: 0x80004004`.
- Task 3's Blackwell exception in `NgxArchSpoofPolicy` was gated on `ampereMfgInternalActive`, which is false in
  External mode, and its hook was unreachable in the External `hkNvAPI_QueryInterface` branch.

## 4. Root Cause

1. `OptiScaler/nvapi/NvApiHooks.cpp`, External `hkNvAPI_QueryInterface` early branch forwarded all ids except DRS,
   SetFlipConfig, CuModule and NR pass-borrow directly to the original `nvapi_QueryInterface`. Therefore the caller
   scoped `hkNvAPI_GPU_GetArchInfo` spoof was never used with `[FrameGen] External=true`.
2. `OptiScaler/framegen/dlssg/AmpereMfgLoader.cpp` passed only `State::Instance().ampereMfgInternalActive` to
   `FormatIniContent030`, so External mode left `SpoofArchToGame` absent. The mod's proxy global arch spoof then gave
   Ada `0x190` to every non-excluded caller including the NGX core, disqualifying the 310.9.16 Blackwell DLSS-G module.
3. `NgxArchSpoofPolicy::BlackwellForNgxCore` only considered `ampereMfgInternalActive`, so it could not report
   Blackwell to `_nvngx.dll` for External FG mode either.

## 5. Solution

- External `hkNvAPI_QueryInterface` now intercepts `NvAPI_GPU_GetArchInfo` and returns `hkNvAPI_GPU_GetArchInfo`
  (resolving the original function pointer once), so OptiScaler's caller-scoped spoof works in External mode too.
- Generalized `NgxArchSpoofPolicy::BlackwellForNgxCore` to `ampereMfgRuntimeActive`
  (`ampereMfgInternalActive || externalFrameGeneration`): NGX core on Ampere with the unlocker runtime active and a
  non-310.1 runtime receives Blackwell `0x1B0`; Streamline callers (`sl.common`, `sl.interposer`, `sl.dlss_g`, etc.)
  keep Ada `0x190`; non-FG callers keep the physical architecture.
- `hkNvAPI_GPU_GetArchInfo` now decides the spoofed target from the real physical architecture (`realArch`) instead of
  the possibly already-modified `pGpuArchInfo->architecture`, so our caller-scoped target wins even if an underlying
  proxy spoof (explicit `SpoofArchToGame=1` escape hatch) rewrote the struct.
- `AmpereMfgLoader::GenerateIniContent` passes
  `State::Instance().ampereMfgInternalActive || State::Instance().externalFrameGeneration` as the spoof-ownership flag
  to `FormatIniContent030` (renamed `optiScalerOwnsArchSpoof`), which writes `SpoofArchToGame=0` for auto/absent in
  External mode as it already did for Internal and Turing. Explicit `AmpereMfgSpoofArchToGame=1` remains an escape
  hatch. The open-source proxy-bridge menu capability check uses the same combined flag and its help text was updated.
- Tests updated: `tests/ngx_arch_spoof_policy_unit.cpp` (runtime-active cases, External `hkNvAPI_QueryInterface`
  GetArchInfo wiring, loader spoof-ownership wiring) and `tests/ampere_mfg_mode_config_unit.cpp` comment.

## 6. Verification

- Unit tests:
  - `tests/ngx_arch_spoof_policy_unit.cpp` — PASS;
  - `tests/nvapi_arch_caller_unit.cpp` — 4/4 PASS;
  - `tests/ampere_mfg_mode_config_unit.cpp` — PASS;
  - `tests/xell_game_context_limit_unit.cpp` — 6/6 PASS;
  - `tests/dlssg_sm86_v030_ini_unit.cpp` — PASS.
- Formatting/encoding: clang-format 23.1.3 `--dry-run --Werror` clean; UTF-8 BOM on all modified C++ files.
- Build/deploy: Release x64 `OptiScaler.sln` with MSVC 14.44 / Windows SDK 10.0.26100.0;
  `x64/Release/a/Optiscaler.dll` (`sha256 ff154abb1d154fe8ab2ddaf4e1e5c923a9c3b0c5a94bb5e9606db699d30230a6`) deployed to
  `/home/nassar/Games/AC_Shadows/version.dll`.
- In-game (AC Shadows, External=true, AmpereMfgMode=External, MfgUnlock=true, RTX 3060, wineland-proton):
  - Generated `dlssg_sm86.ini` now has `SpoofArchToGame=0`; mod log shows `spoof_arch_to_game:false` and
    `arch_spoof_disabled`.
  - `OptiScaler.log` shows `Spoofed GPU arch to Ada (0x190)` for `sl.interposer.dll` / `sl.common.dll` and
    `Spoofed GPU arch to Blackwell (0x1B0) for FG caller '_nvngx.dll' (real: 170)`.
  - No `snippet is using newer GPU arch 1B0 > 190`, no `Selected feature module ... is disqualified`, no
    `Native CreateFeature failed: 0xBAD0000B`.
  - `DLSSFeatureDx12::InitDLSS _CreateFeature result: NVSDK_NGX_Result_Success` and
    `NVSDK_NGX_D3D12_CreateFeature Native CreateFeature success, HandleId: 1`.
  - The mod log shows continuous `evaluate_sample` records with `status=1, mfc=1, mfi=1, max=5, cu_substituted=65`.
  - 0 `Exception detected` lines in `OptiScaler.log`; 0 new minidumps in the Streamline dump directory; the game
    remained running with the log updating past 3 minutes.
