# Frame Generation: Open-Source dlssg_sm86 Reconstruction Integration (Opt-In)

## 1. Overview & Environment

- **Reported request**: Replace the closed-source `sdli1995/dlssg_for_sm86` dependency of the
  RTX 20/30 (SM75/SM86) Multi-Frame Generation unlocker with the open-source reconstruction
  [`A7mdwassa/dlssg_sm86`](https://github.com/A7mdwassa/dlssg_sm86), add it to this repository as
  a git submodule, adapt OptiScaler integration/packaging/tests/docs, run a test build, commit,
  and open a detailed PR explaining why the open-source version is better.
- **Review requirements (addressed in commit `d29839e4` / `b3e0a87f`)**:
  1. Keep the sdli1995 release zip as the default packaging source and make the reconstruction
     opt-in (`-Sm86Source OpenSource` + matching `package_release.yml` input) until in-game parity
     testing passes.
  2. Give the reconstruction its own `ModVariant` and display/version identity; do not report it
     as `sdli1995 v0.4.3-bugfix2`. Gate 0.4.1/0.4.3/status behaviour explicitly on the variant.
  3. Document every deliberate behavioural difference from 0.4.3-bugfix2 and make them switchable
     where possible for one-to-one baseline comparison (notably the proxy CuModule bridge and
     `SpoofArchValue` default).
  4. Provide the opt-in package for the maintainer/testers' in-game runs (Windows TLOU2/LSA,
     Linux Metro/Cyberpunk/Witcher, Turing, Optimized/FG Kernel modes, SR/RR); native Windows
     `package_release.yml` packaging remains a CI test gate.
- **Second review requirements (addressed in this round)**:
  1. Make the reconstruction's own absent/invalid `SpoofArchValue` default `Auto` (Turing ->
     Blackwell, Ampere -> Ada), matching sdli1995 0.4.3-bugfix2; keep Blackwell explicit. If
     `AmpereMfgSpoofArchValue` is kept, emit it only for 0.4.3-family builds inside
     `WithSdli043Keys` (never from `FormatIniContent030` for every variant), and show the menu
     combo only when the loaded build can read the key.
  2. Under OptiScaler write `[DLSSG] LinuxCuModuleBridge=false` to the proxy INI so OptiScaler's
     verified `NvApiCuModuleBridge` handles Linux DLSS-G; keep the proxy bridge for standalone /
     factory INI. Any proxy-bridge opt-in under OptiScaler must be a separate key defaulting off.
  3. Address Turing without a `310.1/` folder: document as a differences-table that the
     reconstruction serves Turing from 310.9 and explain what Turing runs (an RTX 20 tester is
     still required before making the reconstruction the default).
  4. Replace borrowed detection markers with a dedicated reconstruction identity string
     (`dlssg_sm86-open-source`) emitted by the proxy.
- **Additional PR requirement**: The open-source submodule is compatible with OptiFG while the
  closed-source mod is not, and because it is open source anyone can contribute to stabilize and
  improve it.
- **Branch**: `feat/dlssg-sm86-open-source`, based on `origin/main` (merged with `c4f7847f` in
  this round; earlier integration was based on `35855126` / `9b8ddf13`).
- **Submodule**: `external/dlssg_sm86` -> `https://github.com/A7mdwassa/dlssg_sm86`.
  - `fbd107f` – `fix(proxy): default SpoofArchValue to Auto and add identity marker` (current pin).
  - `5074e27` – `feat(proxy): make Linux CuModule bridge switchable via INI`.
  - Parent `051d4c842bbe50b4217eea0aa7adaf2345e141bd` – `Complete SM86 FG backend, MFG unlock, and
    Blackwell arch default`.
- **Verification host**: CachyOS Linux, kernel `7.3.7-2-cachyos-eac`, NVIDIA GeForce RTX 3060,
  driver `620.85.02`, 12288 MiB VRAM, MSVC/Wine wrapper toolchain under `~/msvc/bin/x64`.
- **Related docs**: `FG-AMPERE-MFG-SDLI1995-040-INTEGRATION.md`,
  `FG-AMPERE-MFG-SDLI1995-041-UPDATE.md`, `FG-AMPERE-MFG-SDLI1995-042-UPDATE.md`,
  `FG-AMPERE-MFG-SDLI1995-043-UPDATE.md`.

## 2. Reported Symptoms / Integration Gaps

The open-source reconstruction is an ABI-compatible rebuild of v0.4.3-bugfix2, but not a drop-in
binary replacement until the following were addressed:

1. **Version detection returned empty on the reconstruction binary.** `DetectModVariant` recognized
   it as `ModVariant::Sdli1995` (modular layout/markers), but `ReadEmbeddedModVersion` returned
   `""`: the closed binary stores `version\00.4.3-bugfix2\0`, while the open-source build stores
   `"version"` and `"0.4.3-bugfix2"` as separate string-table entries. Without the version, the
   0.4.3 INI key writer and stall-fix checks misclassified it as an old unversioned build.
2. **SM75 detection missed the reconstruction backend.** Its backend lacks the old
   `cubin_sm75` / `ptx_sm75` / `executed_on_sm75_hardware` strings and exports
   `DlssgMod_TuringHost` instead; `HasSm75KernelFamily` returned false.
3. **Identity collision (review finding).** Detecting the reconstruction as `sdli1995` made logs,
   the menu, bug reports and variant gates treat it as sdli1995's binary (`sdli1995 v0.4.3-bugfix2`).
4. **Premature default replacement (review finding).** Replacing the sdli1995 release zip by
   default removed the baseline before in-game parity testing.
5. **Undocumented deliberate differences (review finding).** The reconstruction adds/fixes
   behaviour compared with the shipped 0.4.3-bugfix2 binary; some differences were not switchable
   (notably the proxy's own CuModule bridge potentially overlapping OptiScaler's
   `NvApiCuModuleBridge`, and the `SpoofArchValue=blackwell` default).
6. **Architecture spoof default diverged from sdli1995 (second review finding).** The open-source
   source (`spoof_policy.h`, early/late parsers) and factory INIs defaulted an absent
   `SpoofArchValue` to Blackwell, while sdli1995 0.4.3-bugfix2 defaults to `Auto` (Turing ->
   Blackwell, Ampere -> Ada). On Ampere this changed the architecture reported to DLSS-G /
   Streamline and could change MFG pacing with untouched settings.
7. **Proxy bridge enabled under OptiScaler (second review finding).** `WithSdli043Keys` wired
   OptiScaler's `[DLSSG] LinuxCuModuleBridge` value (default on) into the proxy's own
   `LinuxCuModuleBridge` key, activating two CuModule/Cubin bridges where OptiScaler's verified
   `NvApiCuModuleBridge` should be the path.
8. **`SpoofArchValue` emission and menu visibility were too broad (second review finding).**
   `FormatIniContent030` passed `AmpereMfgSpoofArchValue` for every variant (including pre-0.4.3
   builds and SilyNoMeta), and the **Arch Spoof Value** combo was shown unconditionally even when
   the loaded build could not read the key.
9. **No `310.1/` runtime and explicit-only detection markers (second review finding).**
   `-Sm86Source OpenSource` stages only the 310.9 proxy/backend/runtime; the Turing path was not
   documented. Detection matched borrowed strings (`DXVK_NVAPI_CUBIN_RETARGET_SM`,
   `backend_cannot_serve_runtime`, `sm75family`) that a future sdli1995 build could also contain.

## 3. Validity Assessment

Genuine integration/process gaps verified from source, binaries, and builds:

- Probe before the version fix: open-source `dlssg_sm86.dll` ->
  `variant=Sdli1995 name=sdli1995 version="" HasSm75KernelFamily=0`; closed `version.dll` ->
  `name=sdli1995 v0.4.3-bugfix2`, `HasSm75KernelFamily=1`.
- After detection/gating fixes: open-source proxy -> `variant=DlssgSm86OpenSource
  name=dlssg_sm86-open-source v0.4.3-bugfix2 version=0.4.3-bugfix2`, 0.4.3 gates true, stall-fix
  true, HardwareBilinear lock true; closed `version.dll` remains `variant=Sdli1995
  name=sdli1995 v0.4.3-bugfix2`.
- Second review confirmed in source: `Policy`/`Peek`, the loader fallbacks and both factory INIs
  used `Blackwell`/`blackwell`; `WithSdli043Keys` passed OptiScaler's `FGDLSSGLinuxCuModuleBridge`
  (default true); `FormatIniContent030` accepted and wrote `SpoofArchValue` for every variant and
  the menu combo was not gated; the submodule has only `src/backend/runtimes/310_9_x` (no 310.1
  builder/runtime) while its 310.9 backend carries SM75 routing (`DlssgMod_TuringHost`,
  `target_sm75`, SM75 kernel selection) and the pinned `fg_kernels.dll` is the same hash as
  sdli1995's release pack; detection relied on borrowed strings.
- The open-source project's `THIRD_PARTY_NOTICES.txt` confirms NVIDIA runtime DLLs and kernel packs
  are binary third-party payloads, not source files; packaging must keep them hash-pinned.
- Maintainer review confirmed the direction is wanted but requires opt-in, distinct identity,
  documented/switchable differences, untouched-setting parity with sdli1995, and in-game testing
  before it becomes the default.

## 4. Solution Applied

### 4.1 Submodule: Auto spoof default, switchable CuModule bridge and dedicated identity

- Added `external/dlssg_sm86` pointing at `https://github.com/A7mdwassa/dlssg_sm86`.
- Submodule commit `5074e27` wires the existing `BridgeAllowedByConfig` policy to
  `[DLSSG] LinuxCuModuleBridge` (`auto`/`true` default, `false`/`0` disables the proxy's CuModule
  bridge and Cubin retarget wrapper). `nvapi_bridge::setBridgeEnabled` is called after settings
  parsing; factory `config/dlssg_sm86.ini` and `dlssg_sm86.ini` stay identical and document the key.
- Submodule commit `fbd107f` returns the absent/invalid `SpoofArchValue` default to `Auto` in
  `Policy`/`Peek`, the early peek and late parser, and removes `SpoofArchValue=blackwell` from
  both factory INIs (explicit `Ada`/`Blackwell` remain available). It also emits the dedicated
  proxy identity string in the `log_session` record as `"implementation":"dlssg_sm86-open-source"`,
  which is compiled into the proxy binary for OptiScaler detection.
- Submodule portable tests and Windows MSVC/Wine tests pass after `fbd107f` (counts in section 5).

### 4.2 Distinct identity and explicit gates

- `ModVariant::DlssgSm86OpenSource = 3`; `ModDisplayName` -> `dlssg_sm86-open-source v0.4.3-bugfix2`.
  Detection requires both the sdli1995 modular/strings identity and the dedicated reconstruction
  identity string `dlssg_sm86-open-source` emitted only by the reconstruction proxy. Borrowed
  markers (`DXVK_NVAPI_CUBIN_RETARGET_SM`, `backend_cannot_serve_runtime`, `sm75family`) are no
  longer used for detection, so a future sdli1995 build that mentions them stays `Sdli1995`.
- `IsSdli1995Family` explicitly includes `Sdli1995` and `DlssgSm86OpenSource`; 0.4.1/0.4.3 feature
  gates (`IsSdli1995AtLeast041/043`, `FgKernelStallFixed`, HardwareBilinear lock, Preset Auto label,
  game-runtime refusal) are gated on it rather than on `Variant == Sdli1995`; SilyNoMeta/Unknown
  remain excluded.
- `ReadEmbeddedModVersion` supports the detached open-source version literal for the new variant;
  the old sdli1995 path is unchanged. Logs/menu/details print `Mod: dlssg_sm86-open-source v...`.
- Tests: `tests/dynamic_mfg_detection_unit.cpp`, `tests/sdli1995_043_ini_unit.cpp` (13/13),
  `tests/ampere_mfg_status_text_unit.cpp` (15/15), and new
  `tests/dlssg_sm86_open_source_unit.cpp` cover detection, identity, gates, INI keys, auto bridge fallback,
  disabled-hook reasons and opt-in wiring.

### 4.3 Opt-in packaging and CI

- **`package_release.ps1`**: new `-Sm86Source sdli1995|OpenSource` (default `sdli1995`).
  - Default `sdli1995`: restored original pinned release zip download/verification (SHA-256
    `032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860`), `-UpdateAmpereMfg`, local
    `dlssg_for_sm86` copy, optional `310.1`, licence/notices/docs staging, modular checks/pruning.
  - `OpenSource`: validates `external/dlssg_sm86` and kernel source (`-Sm86KernelsSource` /
    `$env:KERNELS_SOURCE` / default `external\dlssg_sm86\dlssg_sm86`), invokes the submodule
    release builder with `ENABLE_KERNELS=1`, stages the built proxy/backend/kernel/runtime layout,
    keeps `sr/`/`xefg/` pruned, stages MIT licence/notices/README/docs/factory INI, verifies the
    proxy states `0.4.3-bugfix2`, `SpoofArchValue` and the dedicated `dlssg_sm86-open-source`
    identity marker. The OpenSource path stages no `310.1/` folder; see the Turing row in 4.5.
- **`package_sm86_srrr_addon.ps1`**: new `-Sm86Source` (default `sdli1995`); restores the pinned
  sdli1995 release zip/SourceZip/hash/manifest path for default, and keeps the OpenSource
  submodule-builder path with pinned route-asset hashes for opt-in.
- **`get_sm86_assets.ps1`**: used only by the OpenSource path; verifies the pinned asset bundle
  SHA-256 and extracts only the four NVIDIA kernel packs (`kernels/fg_kernels.dll`,
  `sr/sr_kernels.dll`, `rr/rr_kernels.dll`, `xefg/xefg_kernels.dll`), never the closed-source
  proxy/backend binaries.
- **`.github/workflows/package_release.yml`**: new `sm86_source` choice input
  (`sdli1995` default or `OpenSource`); the sdli1995 prep/download step runs for default, and the
  kernel-asset + submodule build path runs only for `OpenSource`. Both packaging steps pass
  `Sm86Source`, and `Sm86KernelsSource` only for `OpenSource`; `actions/checkout@v6` keeps
  `submodules: 'true'`.
- `tests/sm86_packaging_pin_unit.cpp` validates both paths, the default, pins, helper isolation,
  workflow inputs and shared version/hash identity.

### 4.4 INI switches and untouched-setting parity

- **`[Compatibility] SpoofArchValue`** (0.4.3-family builds only):
  - With the key absent or invalid, the reconstruction and sdli1995 both default to `Auto`
    (Turing -> Blackwell, Ampere -> Ada); factory INIs omit the key. Explicit `Ada`/`Blackwell`
    remain available for comparison.
  - New OptiScaler config `[DLSSG] AmpereMfgSpoofArchValue` (`default` = omit key, `auto`, `ada`,
    `blackwell`), parsed/saved in `Config.cpp`, documented in `OptiScaler.ini`. The helper
    `AppendSpoofArchValueKey` is called only inside `AmpereMfgLoader::WithSdli043Keys` (after the
    `IsSdli1995AtLeast043(status)` and non-empty `LoadedDllPath` guard); `FormatIniContent030`
    never emits `SpoofArchValue`, so 0.3.x, older 0.4.x and SilyNoMeta INIs are unchanged.
  - The **Arch Spoof Value** menu combo is drawn only when `canReadSdli043` is true:
    `IsSdli1995AtLeast043(status) && status.DllFound`.
- **`[DLSSG] LinuxCuModuleBridge`** (open-source variant only):
  - `WithSdli043Keys` appends `LinuxCuModuleBridge=true|false` inside the existing `[DLSSG]`
    section only for `ModVariant::DlssgSm86OpenSource`. Under OptiScaler `AmpereMfgOpenSourceCuModuleBridge`
    is `auto` by default: the helper `OpenSourceProxyCuModuleBridgeEnabled()` keeps the proxy bridge off
    while OptiScaler's own `LinuxCuModuleBridge` is on, and turns it on when OptiScaler's bridge is
    explicitly off so Linux DLSS-G always has one bridge. Explicit `true`/`false` in
    `AmpereMfgOpenSourceCuModuleBridge` (SoftDefault, parsed/saved, documented in `OptiScaler.ini`, exposed
    as **Try proxy CuModule bridge** only on Linux (`isRunningOnLinux`) for the loaded open-source 0.4.3+ build) wins;
    the toggle is disabled with an explanation when `SpoofArchToGame=0` prevents the proxy NVAPI hook (RTX 20 or
    Internal mode), and is hidden on Windows where the proxy bridge never runs. OptiScaler's own `[DLSSG] LinuxCuModuleBridge` is consulted only for this auto fallback.
  - Standalone / factory use keeps the proxy bridge on (`[DLSSG] LinuxCuModuleBridge=auto` in
    the factory INI). `false` disables both the proxy CuModule functions and its Cubin retarget
    wrapper; `DXVK_NVAPI_CUBIN_RETARGET_SM=0` disables only the Cubin wrapper. The proxy applies the
    setting early in `DllMain` (before the NVAPI hook can resolve bridge interfaces) and again in the
    authoritative full INI parse; the factory INI under `Engine=XeSS` logs no cross-engine warning for
    `LinuxCuModuleBridge=auto`, and the image embeds an adjacent `version\0` + `0.4.3-bugfix2\0` marker
    for OptiScaler version detection (dlssg-release commit `2764a7b`).

### 4.5 Deliberate differences from the shipped sdli1995 0.4.3-bugfix2 binary

| Area | sdli1995 0.4.3-bugfix2 | Reconstructed proxy/backend (`fbd107f`) | Switch / baseline |
|---|---|---|---|
| `nvapi_QueryInterface` interception | Export-table redirect via a 14-byte trampoline in executable padding; fails when dxvk-nvapi has no padding | Detours hook on the resolved export function; corrected `NvAPI_GPU_GetArchInfo` interface ID `0xD8265D24` | Not independently switchable (bugfix). `SpoofArchToGame=0` disables the NVAPI hook/arch spoof and (with it) the proxy bridge; baseline is the default sdli1995 package. |
| vkd3d-proton CuModule bridge | No proxy CuModule bridge (DLSS-G hits `0xBAD00002` with stock dxvk-nvapi unless OptiScaler's bridge is active) | Proxy provides CuModule functions and Cubin retarget wrapper (`src/proxy/loader/nvapi_cu_bridge*`) | Standalone/factory INI keeps the proxy bridge on (`LinuxCuModuleBridge=auto`); under OptiScaler `AmpereMfgOpenSourceCuModuleBridge=auto` writes `LinuxCuModuleBridge=false` while OptiScaler's bridge is on and `true` when OptiScaler's `LinuxCuModuleBridge` is explicitly `false` (one bridge always remains). Explicit `true`/`false` in `AmpereMfgOpenSourceCuModuleBridge` overrides; the menu toggle is disabled when `SpoofArchToGame=0` prevents the proxy NVAPI hook. `DXVK_NVAPI_CUBIN_RETARGET_SM=0` disables only the Cubin wrapper. |
| Missing `SpoofArchValue` default | Parser supports the key; absent/invalid = `Auto` (Turing -> Blackwell, Ampere -> Ada); factory INI omits it | Same: absent/invalid = `Auto`; factory INI omits `SpoofArchValue`; explicit `Ada`/`Blackwell` remain available | No longer a difference. OptiScaler `AmpereMfgSpoofArchValue` is optional: unset omits the key, `auto`/`ada`/`blackwell` writes the canonical value only for 0.4.3-family builds inside `WithSdli043Keys`; the menu combo appears only when the loaded build can read it. |
| Turing (RTX 20 / SM75) and 310.1 | Ships an optional `310.1/` proxy/runtime next to 310.9; OptiScaler prioritizes it on Turing for native SM75 kernels and its 4X ceiling. | OpenSource packaging stages the 310.9 proxy/backend and pinned 310.9.16 runtime only (no `310.1/`). `HasSm75KernelFamily` detects the backend's `DlssgMod_TuringHost` / SM75 routing, `Is3101Runtime` is false, and `ResolveRouter` keeps `Router=Auto` on 310.9. The 310.9 backend then picks the SM75 family for the physical Turing GPU and runs the SM75 kernels from `kernels/fg_kernels.dll` (same hash-pinned NVIDIA pack); ceiling is 310.9's 6X (`MaxGeneratedFrames` up to 5), not 310.1's 4X. | Not independently switchable; an RTX 20 parity run is required before flipping the default. Under OptiScaler Turing writes `SpoofArchToGame=0` by default; standalone `SpoofArchValue=Auto` reports Blackwell on Turing. |
| Proxy `LoadLibrary` existing-module lookup | Calls `GetModuleHandleW`, recursing through OptiScaler's lazy-load `GetModuleHandleW` hook on Assetto Corsa | Uses pure `GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, ...)` | Not switchable (bugfix; stack overflow otherwise); OptiScaler also has its own `thread_local` lazy-load guard on PR 62. |
| Loader-lock file I/O | Shipped binary | CRT narrow filesystem calls replaced with explicit Win32 UTF-8/W paths for hashing/logging to avoid pre-boot loader-lock abort | Behaviour-preserving robustness fix; not switchable. |
| Identity (`ModVariant`/display/detection) | `sdli1995 v0.4.3-bugfix2` | `dlssg_sm86-open-source v0.4.3-bugfix2`; proxy `log_session` emits `"implementation":"dlssg_sm86-open-source"`, and OptiScaler detection matches only that dedicated identity string plus the sdli layout. | OptiScaler reporting only; no binary behaviour change. Borrowed markers no longer classify a build as open-source. |

## 5. Verification

- Submodule portable tests after `fbd107f` and follow-up `2764a7b`: `ctest` 2/2
  (`sm86_tests` 105 passed, Python 34 tests); Windows MSVC/Wine suite `108 passed, 0 failed`.
- Submodule release tree (`ENABLE_KERNELS=1 KERNELS_SOURCE=... external/dlssg_sm86/scripts/build_release_linux.sh
  /tmp/opencode/sm86-open-release-final`): built proxy/backend and staged pinned NVIDIA
  runtimes/kernels; `SpoofArchValue` and the dedicated `dlssg_sm86-open-source` identity string
  are present in the proxy; both factory INIs omit `SpoofArchValue` and keep
  `LinuxCuModuleBridge=auto`.
- Probe on the fresh open-source build: `variant=3 name=dlssg_sm86-open-source v0.4.3-bugfix2
  version=0.4.3-bugfix2 sm75=1 is3101=0 gate043=1 isFamily=1 isOpenSource=1`, Turing
  `ResolveRouter(0x160, RTX 2070, Auto, sm75=1, is3101=0) = Auto`; closed `version.dll` stays
  `variant=1 name=sdli1995 v0.4.3-bugfix2`.
- Unit tests (after final edits): `sm86_packaging_pin_unit` (6/6), `dynamic_mfg_detection_unit`
  (including the negative borrowed-marker case), `sdli1995_043_ini_unit` (13/13),
  `ampere_mfg_status_text_unit` (15/15), `dlssg_sm86_open_source_unit`,
  `dlssg_sm86_ini_smoke`, `dlssg_sm86_v030_ini_unit`, `ampere_mfg_mode_config_unit`,
  `ampere_mfg_internal_control_unit`, `ampere_mfg_asi_init_unit`, `turing_dual_runtime_unit`,
  `mfg_parameter_sanitization_unit` (with the NGX SDK include), `kernel_hooks_nvngx_dlssg_unit`,
  `linux_flipconfig_policy_unit`, `mfg_unlocker_select_unit`, `mfg_section_policy_unit` and
  `nvapi_cumodule_bridge_unit` all pass.
- OptiScaler Release x64 MSBuild (`~/msvc/bin/x64/msbuild OptiScaler.sln
  /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0.26100.0
  /v:minimal`): exit 0; clang-format 23.1.5 `--dry-run --Werror` and UTF-8 BOM checks pass on all
  modified C++ files.
- Portable tests (`105` native + `34` Python) and Windows MSVC/Wine tests (`108 passed, 0 failed`) pass
  after `2764a7b`; the Windows release artifacts were not rebuilt during this follow-up.
- PowerShell validation (PowerShell 7.7.1): `[System.Management.Automation.Language.Parser]::ParseFile`
  passes for `package_release.ps1`, `package_sm86_srrr_addon.ps1`, and `get_sm86_assets.ps1`.
  Running `get_sm86_assets.ps1 -Destination ... -Archive dlssg-release-0.4.3-bugfix2-x64.zip`
  verified archive SHA-256 and extracted only `kernels/fg_kernels.dll`, `sr/sr_kernels.dll`,
  `rr/rr_kernels.dll`, `xefg/xefg_kernels.dll` with matching pinned hashes (no closed-source
  proxy/backend extracted). Native Windows execution of `package_release.ps1` remains the
  `package_release.yml` CI gate.

## 6. Limitations / Follow-Up

- The open-source reconstruction remains opt-in until in-game parity runs pass: Windows TLOU2 /
  Lost Soul Aside (External 2X-4X), Linux Metro 2033 Redux (Internal), Linux Cyberpunk 2077 /
  Witcher 3 (External 3X+, o-qn), at least one Turing RTX 20 card, Optimized 0-3, FG Kernel Mode
  Performance (bugfix2 stall fix), and SR/RR add-on. Maintainer/o-qn will run these; flipping the
  default is a separate PR.
- Native Windows execution of the packaging scripts/workflow was not run on this Linux host; the
  workflow exposes `sm86_source` for a native `package_release.yml` test build and is the next CI
  gate for testers.
- NVIDIA runtime DLLs and binary kernel packs remain pinned third-party binary inputs.
- No live gameplay verification was performed in this task; compatibility with OptiFG and the
  open-source contribution rationale come from the reconstruction's documented validation and the
  user's requirement.
