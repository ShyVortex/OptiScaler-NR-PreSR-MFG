# OptiScaler-NR-PreSR-MFG — Integration Context

## Project Overview
OptiScaler is a Windows x64 DLL proxy (dxgi.dll / d3d12.dll / version.dll etc.) that intercepts graphics calls to provide upscaling (DLSS, FSR, XeSS) and frame generation (DLSSG, FSR-FG, XeFG, OptiFG) support to games. It ships as a Visual Studio 2022 (v143) C++20 solution.

## Key Architecture for Ampere MFG Unlocker Integration

### Unified DLSS MFG Unlocker Switch (0.9.94)
- One switch picks the unlocker for the GPU: `[DLSSG] MfgUnlock` + `MfgUnlocker` (`auto` / `ada` / `turing-ampere`). Legacy `AdaMfgUnlock` / `AmpereMfgUnlock` are still read while `MfgUnlock=auto` and saved as `auto`.
- Resolved at the first config load in `DllMain` (External FG is decided there, before IdentifyGpu) from PCI ids: `misc/EarlyGpuArch` (D3DKMT, then the `Enum\PCI` registry, which Wine fills in). Pure rules: `framegen/dlssg/MfgUnlockerSelect.h`. The result writes the existing `FGDLSSGAdaMfgUnlock` / `FGDLSSGAmpereMfgUnlock` flags, so every downstream gate is unchanged.
- Menu: one `"DLSS Multi-Frame Generation (MFG)"` collapsing header (`menu/MfgSectionPolicy.h`) with an "Unlocker" combo and an RTX 40 or RTX 20/30 sub-block. Locked without an NVIDIA GPU, on RTX 50 and on older cards.
- RTX 40 options: `AdaMfgMaxFrames` (ceiling, only via `MfgUnlock::EffectiveMax`, `AdaMfgCeiling.h`) and `AdaMfgPreset` (DRS answer for `0x10E41DF1` in `hkNvAPI_DRS_GetSetting`, `DlssgPresetPolicy.h`). Both latched per session. No RTX 40 in-game report yet; the preset route is unconfirmed.
- RTX 20/30 verified unchanged in-game on Windows and Linux. Rule §4 has the invariants; doc `docs/issues/FG/FG-UNIFIED-DLSSG-SECTION-ADA-PARITY.md`.
- HAGS off on Windows with an unlocker: log + amber menu warning, and the unlocker sub-blocks are hidden. The real state is read through the D3DKMT trampoline, never the spoofed export (`misc/HagsPolicy.h`; rule §4; doc `docs/issues/FG/FG-DLSSG-HAGS-OFF-WARNING.md`, [DLSS Unlocked #76](https://github.com/ShyVortex/DLSS-Unlocked/issues/76)).
- sdli1995 0.4.3 (v0.10.5): FG kernel mode, DLSS SR / RR acceleration (INT8 kernels) and debug HUD / INT8-FP16 key, written to `dlssg_sm86.ini` only for 0.4.3+ (`framegen/dlssg/AmpereMfgSdli043.h`). SR / RR only when `dlssg_sm86\sr\` / `rr\` exist (0.4.3 refuses DLSS otherwise); those files ship as a separate add-on zip (`package_sm86_srrr_addon.ps1`). FG Kernel Mode Performance with Optimized 1–3 stalls the first DLSS-G start 20–35 s (mod bug, warned only); at Optimized 0 (stock kernels) the mode is ignored and greyed in the menu. 0.4.3-bugfix2 fixes the stall (no warning there); packaging pins its release zip by SHA-256, because the mod's git tags keep stale DLLs. Rule §4; doc `docs/issues/FG/FG-AMPERE-MFG-SDLI1995-043-UPDATE.md`.

### RTX 20/30 Unlocker, Internal Mode (0.10.19, verified in-game on Windows, TLOU2)
- `[DLSSG] AmpereMfgMode=Internal` sets up OptiScaler's own DLSS-G output by itself (`framegen/dlssg/AmpereInternalPolicy.h`). `FGInput=auto` means upscaler; `dlssg` / `fsrfg` / `fsrfg30` are respected. The menu hides the FG selection, and leaving the mode clears what it set.
- When OptiScaler generates the frames (DLSS-G output, or XeMFG `Source=OptiScaler`), the game's own `sl.dlss_g` is removed and never called (`hooks/GameDlssgPluginPolicy.h`).
- FSR FG can be switched on during the game: the kept DLSS-G swapchain is reused with its own command queue (`hooks/FgWrappedSwapchainPolicy.h`).
- External mode can offer fewer frames than Internal, because the game's old `sl.dlss_g` limits it; the menu names the limit. Rule §4; doc `docs/issues/FG/FG-AMPERE-INTERNAL-AUTO-CONFIG.md`.

### Existing Ada MFG Unlocker Pattern
The Ada (RTX 40) MFG unlocker is the reference pattern. It lives in:
- **Config**: `Config.h` L807-808 (`FGDLSSGAdaMfgUnlock`, `FGDLSSGAdaBlackwellKernels`)
- **Config parse**: `Config.cpp` L72-73 reads `[DLSSG]` / `AdaMfgUnlock` and `AdaBlackwellKernels`
- **Config save**: `Config.cpp` L978-979
- **INI**: `OptiScaler.ini` L280-286 under `[DLSSG]`
- **Logic**: `framegen/dlssg/MfgUnlock.h/cpp` — patches nvngx_dlssg.dll in-memory
- **Menu**: `menu/menu_common.cpp`, RTX 40 sub-block of the "DLSS Multi-Frame Generation (MFG)" section (Blackwell kernels, ceiling, preset, status)
- **Hooks**: `hooks/LibraryLoad_Hooks.cpp` L122 and `hooks/Streamline_Hooks.cpp` L1152,1220 — calls `TryApply()`
- **Consumers**: `hooks/Streamline_Hooks.cpp` and `framegen/dlssg/DLSSG_Dx12.cpp` use `UnlockedMax()` and `Pending()`

### dlssg_for_sm86 Mod Analysis
The mod by sdli1995 is a **standalone DLL proxy** (`version.dll` + `dlssg_sm86.ini`) for Ampere (SM86, RTX 30 series) that:
1. Embeds an entire DLSSG 310.1 runtime with SM86 backend and models
2. Intercepts DLSSG requests, redirects them to the embedded implementation
3. Supports Multi-Frame Generation up to 4X (MaxGeneratedFrames=3 → 4X)
4. Is a ~10MB binary with bundled runtime — NOT a simple memory patch like the Ada unlocker

### Critical Difference: Ada vs Ampere Approach
- **Ada unlocker**: Pure memory patching of the loaded `nvngx_dlssg.dll` (rewrites byte patterns, retargets kernels). Zero external files. ~400 lines of C++.
- **Ampere mod**: Ships its own complete DLSSG runtime with SM86 CUDA kernels. A 10MB standalone DLL that acts as a proxy. Sideloaded via `LoadLibraryW` from `OptiScaler/dlssg_sm86/dlssg_sm86.dll`.

### Ampere SM86 Integration Architecture
1. **Config Layer**:
   - `Config.h`: `FGDLSSGAmpereMfgUnlock` (bool), `FGDLSSGAmpereMfgMaxFrames` (int 0–3), `FGDLSSGAmpereMfgKernelImage` (string Auto/PTX/Cubin).
   - `Config.cpp`: Loads under `[DLSSG]` with bounds check `[0, 3]`; saves values back to `OptiScaler.ini`.
   - `OptiScaler.ini`: Documented entries under `[DLSSG]`.
2. **AmpereMfgLoader Module** (`framegen/dlssg/AmpereMfgLoader.h/cpp`):
   - `Status` tracks `Enabled`, `DllFound`, `IniWritten`, `DllLoaded`, and `ErrorMessage`.
   - `GenerateIniContent()` creates dynamic `dlssg_sm86.ini` matching upstream format.
   - `TrySetup()` guards against non-Ampere GPUs (`NV_GPU_ARCHITECTURE_GA100` / `0x170`), Ada mutual exclusion, locates DLL in `dlssg_sm86/`, writes INI beside DLL, and calls `LoadLibrary`.
3. **Menu UI** (`menu/menu_common.cpp`):
   - RTX 20 / 30 sub-block of the `"DLSS Multi-Frame Generation (MFG)"` section; the shared switch and "Unlocker" combo replace the old separate checkboxes.
   - Live status display (`DLL: found | INI: written | Loaded: yes/no` or red error).
   - `MaxGeneratedFrames##sm86` slider (0–3 with descriptive labels).
   - `KernelImage##sm86` combo dropdown (`Auto`, `PTX`, `Cubin`).
   - Positioned before `if (state.externalFrameGeneration)` early return so controls remain visible in External FG mode.
4. **Startup & Runtime Wiring** (`dllmain.cpp`, `MfgUnlock.cpp`):
   - `dllmain.cpp` invokes `AmpereMfgLoader::TrySetup()` during startup.
   - Automatically switches OptiScaler to External FG mode (`state.externalFrameGeneration = true` with volatile overrides) so game controls the multiplier and OptiScaler DLSSG hooks do not interfere.
   - `MfgUnlock.cpp` guards both `TryApply()` and `Pending()` against `FGDLSSGAmpereMfgUnlock`.
5. **Build & Packaging** (`OptiScaler.vcxproj`, `OptiScaler.vcxproj.filters`, `package_release.ps1`):
   - Added `AmpereMfgLoader.h` and `AmpereMfgLoader.cpp` to VS project and filters.
   - `package_release.ps1` supports `-IncludeAmpereMfg` and `-AcceptAmpereMfgLicenses`, bundles `dlssg_sm86.dll` and notices into `OptiScaler/dlssg_sm86/`, and prevents packaging if `AmpereMfgUnlock=true`.

### GPU Architecture IDs (from nvapi)
- `NV_GPU_ARCHITECTURE_TU100` — Turing (RTX 20)
- Ampere (RTX 30) — `NV_GPU_ARCHITECTURE_GA100` (0x170)
- `NV_GPU_ARCHITECTURE_AD100` — Ada (RTX 40)
- Blackwell (RTX 50) — 0x1B0

### State & Config Pattern
- `CustomOptional<T>` for config values with `set_from_config()`, `value_or_default()`, `value_for_config()`, `set_volatile_value()`
- `State::Instance()` singleton for runtime state
- Menu UI in `menu/menu_common.cpp` using ImGui
- External FG mode (`externalFrameGeneration`) disables OptiScaler's own FG but allows external unlockers

## File Locations Summary
| Purpose | File |
|---------|------|
| Config declaration | `OptiScaler/Config.h` |
| Config load/save | `OptiScaler/Config.cpp` |
| Runtime state | `OptiScaler/State.h` |
| Ada MFG unlock logic | `OptiScaler/framegen/dlssg/MfgUnlock.h/cpp` |
| Ampere MFG loader | `OptiScaler/framegen/dlssg/AmpereMfgLoader.h/cpp` |
| DLSSG frame gen | `OptiScaler/framegen/dlssg/DLSSG_Dx12.h/cpp` |
| Overlay menu | `OptiScaler/menu/menu_common.cpp` |
| Library load hooks | `OptiScaler/hooks/LibraryLoad_Hooks.cpp` |
| Streamline hooks | `OptiScaler/hooks/Streamline_Hooks.cpp` |
| DLL entry point | `OptiScaler/dllmain.cpp` |
| INI config | `OptiScaler.ini` |
| VS project | `OptiScaler/OptiScaler.vcxproj` |
| VS project filters | `OptiScaler/OptiScaler.vcxproj.filters` |
| GPU identification | `OptiScaler/misc/IdentifyGpu.h/cpp` |
| Package release | `package_release.ps1` |
| Ampere mod upstream | `dlssg_for_sm86/` |

## Upstream Fork & Merge Strategy
- **Upstream Repository**: `https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass.git` (remote: `upstream`)
- **Divergence Context**:
  - After initially accepting PR #23 containing the SM75/SM86 MFG unlocker, upstream author `wilsjo2` excluded both the SM75-SM86 mod component and the Ada (RTX 40) MFG unlocker in later commits/branches (around v0.8.0–v0.8.3) due to NVIDIA DMCA concerns.
  - This repository (`ShyVortex/OptiScaler-NR-PreSR-MFG`, renamed from `ShyVortex/OptiScaler-DLSSNR-PreSR-Multipass`; older docs use the old name) explicitly maintains and supports both MFG unlockers: the Turing (SM75) and Ampere (SM86) MFG unlocker with the Linux 2X FG fallback pipeline (XeFG by default since 0.9.94-pre2, FSR FG selectable), and the Ada (RTX 40) MFG unlocker (always compiled via `OptiScalerRtx40Mfg=true`).

### Permanent Multi-Branch Architecture
To safely manage upstream merges and mod evolution, three permanent branches are established:
1. **`merge-upstream` (Permanent Upstream Ingestion Branch)**:
   - Used to fetch and merge incoming commits/tags from `upstream` (`wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass`).
   - Acts as the initial integration buffer where merge conflicts are resolved and verified, ensuring both SM75–SM86 files and Ada MFG unlocker files, configs, and Linux fallbacks are preserved.
2. **`dlssg-sm86` (Permanent Mod Tracking & Inspection Branch)**:
   - Used to inspect newer releases/commits of `sdli1995/dlssg_for_sm86`.
   - Used to diff proxy binaries, analyze configuration/INI adjustments, and update OptiScaler's `AmpereMfgLoader` / packaging integration.
3. **`main` (Production Branch)**:
   - Verified, deployable production branch where CI builds and release packaging take place.

### Standard Integration Workflow
1. **Step 1: Ingest Upstream into `merge-upstream`**:
   - Check out `merge-upstream` and merge the desired commit/tag from `upstream`.
   - Resolve any conflicts while strictly keeping all SM75–SM86 headers, source files, UI elements, and configs.
   - Verify code compiles and unit tests pass (`g++ -std=c++20 tests/dlssg_sm86_ini_smoke.cpp`).
2. **Step 2: Sync with `dlssg-sm86` and Promote to `main`**:
   - Merge `merge-upstream` into `dlssg-sm86`.
   - **Case A (Mod Updates Available)**: If a new `dlssg_for_sm86` release exists, inspect differences in `dlssg-sm86`, apply necessary updates to OptiScaler's loader/hooks, verify with tests, and merge `dlssg-sm86` into `main`.
   - **Case B (No Mod Updates)**: If no mod updates are required, directly merge `merge-upstream` into `main`.

## Implementation Planning & Issue Triage Standards
Every implementation plan created for the project must document:
1. **Reported Issue**: The verbatim report and symptoms reported by the user or identified in the field.
2. **Issue Validity Assessment**: Verification confirming that the reported behavior is a genuine issue in OptiScaler / mod integration logic rather than user misconfiguration or unsupported settings.
3. **Solution Applied / Proposed**: The precise architectural/code solution implemented to resolve the defect cleanly.
4. **Issue Documentation in `docs/issues/`**: All investigated or resolved defects must be documented in `docs/issues/` categorized into domain subfolders:
   - `docs/issues/SR/` — Super Resolution (DLSS, FSR, XeSS)
   - `docs/issues/FG/` — Frame Generation (DLSS-G, FSR-FG, XeFG, Smooth Motion, external proxies)
   - `docs/issues/RR/` — Ray Reconstruction (DLSS-D)
   - `docs/issues/NR/` — Neural Rendering (DLSS-NR)
   - **Mandatory Hardware & OS Accuracy Verification**: When writing the Overview & Environment section of any report, the agent MUST ALWAYS actively query and verify real system and hardware details via terminal commands (`uname -r`, `/etc/os-release`, `nvidia-smi`) before authoring the document. Never guess, estimate, or reuse stale/placeholder environmental metadata.

## Intel Xe Multi-Frame Generation (XeMFG) Unified Architecture

### Unified XeMFG Pipeline (`[XeMFG]`)
- **Target**: Unified pipeline supporting both Streamline / native DLSS Frame Generation titles and games with DLSS Super Resolution lacking native DLSS-FG (e.g. *Helldivers 2*).
- **Provider**: Intel XeSS-FG (`libxess_fg.dll` / `igxess_fg.dll`).
- **Core Loader**: `OptiScaler/framegen/xefg/XeMfgLoader.h/cpp` applying 5 transactional binary patches (`U1`–`U5`) to unlock up to 6X Multi-Frame Generation across all GPU vendors.
- **Dynamic In-Memory Ceiling Adaptation**: `XeMfgLoader::SetMaxGeneratedFrames` rewrites `U3`, `U4`, and `U5` byte targets live with `VirtualProtect` and `FlushInstructionCache`. Only the `Source=OptiScaler` slider calls it; `XeFG_Dx12` never does (rule §8).
- **Input Source Selection (`Source`)**:
  - `Source = Game` (Default): Hooks into Streamline and NGX Feature 11, routing `FGInput::DLSSG` to `FGOutput::XeFG` and unlocking in-game multiplier options (2X–6X).
  - `Source = OptiScaler`: For games with DLSS Super Resolution lacking native DLSS-FG. Automatically configures `FGInput::Upscaler`, hooks Reflex low-latency contexts, and injects XeFG using depth, motion vectors, and color buffers from the upscaler pass.
- **Configuration Backend**:
  - `[XeMFG]` section in `OptiScaler.ini` and `Config.cpp`: `UnlockMFG`, `Source`, `MaxInterpolatedFrames` (1..5, default 3), `ExtraPacing`, and `ForceBorderless`.
  - 100% backward-compatible migration: legacy `[XeMFG-SR] Enable=true` or `[XeMFG] EnableSR=true` maps to `UnlockMFG=true` with `Source=OptiScaler`, and legacy `GeneratedFrames` migrates to `MaxInterpolatedFrames`.
- **In-Game Menu Overlay UI (`menu_common.cpp`)**:
  - Unified collapsing header `Intel Xe Multi-Frame Generation (XeMFG)` featuring enable checkbox, `Input Source` combo selector, dynamic telemetry badges (`DLL: found | Patches: 5/5 | Pacing: active`), present status, live in-game multiplier, dynamic `Max Interpolated Frames` slider, debug markers, only interpolated frames, extra pacing, and elevated `Force Borderless Window (restart)` checkbox.
  - Completely hides redundant "Frame Generation (XeFG)" and "Frame Generation (OptiFG)" sections when XeMFG is active, eliminating unnecessary warning notices and cognitive clutter.
- **Mandatory Native Presentation Pacing Engine (`XeFGPacing.h`)**:
  - Unconditionally detours presentation and scheduler thunks (`0x25C0`, `0x3100`, `0x3430`) whenever XeMFG is active.
  - `SchedForwarder` wrapping `g_schedNative` with QPC timing to track both intermediate and native Frame $\text{count}$ waits into `g_burstBlockQpc`.
  - `NoteFrame` calculates pure engine render time (`pureNs = totalDeltaNs - blockNs`) before median filtering, isolating unblocked engine render time (~16–17 ms) and eliminating the 51.4 ms cycle lock (`Set FT: 50`).
  - `TsDetour` (RVA `0x3430`) sets deadline for Frame 1 to `nowNs` (zero wait) on fresh bursts, as the previous Base Frame already occupied the display during CPU submission and GPU interpolation.
  - Base frames present immediately with **0 wait** via `NoteBasePresent()`, spaced by 1 step from Frame $\text{count}$ and sleep accumulated into `g_burstBlockQpc`, ensuring Frame $\text{count}$ is never overwritten in 0.3 ms.
  - Anti-clump protection floor ($\ge 1.5$ ms) eliminates sub-millisecond dumps.
- **Reflex Hook SwapChain Gating & LowLatencyCtx Null Guards**:
  - In `Reflex_Hooks.cpp`, `IsXeFGActive()` verifies active XeFG presentation; inactive calls fall through smoothly to native driver Reflex.
  - `LowLatencyCtx::get()` in `low_latency.h` is self-initializing and thread-safe via `std::scoped_lock`. Dispatch functions in `nvapi_calls.cpp` null-guard `LowLatencyCtx::get()`.
- **DXGI 1.2+ Window-Sized SwapChain Resolution (`DxgiSwapchainSizing.h`)**:
  - Queries `GetClientRect` when `Width == 0 && Height == 0` on a local descriptor copy *before* overlay checks, preserving caller `pDesc` and allowing normal FG wrapping for *Helldivers 2*.
- **SwapChain Init Parameters & Non-Intel Hardware Validation Safety (`XeFG_Dx12.cpp`)**:
  - `params.maxInterpolatedFrames = 1` passed to `D3D12InitFromSwapChainDesc` to pass validation gate (`0x1801ffb44`) on non-Intel GPUs.
  - Multiplier ceiling uncap to 5 maintained in memory; `SetInterpolatedFrameCount(targetCount)` dynamically binds the target multiplier on frame 1 without manual interaction.
- **Quirks & Borderless Toggle**:
  - `QUIRK_ENTRY("helldivers2.exe", GameQuirk::ForceBorderlessWhenUsingXeFG)` in `Quirks.h` and elevated `ForceBorderless` checkbox in GUI and INI ensure flip-model borderless swapchains without globally forcing borderless.
- **Unit Tests**: Validated by `tests/xemfg_loader_unit.cpp` (12/12 PASS), `tests/xemfg_menu_exclusion_unit.cpp` (5/5 PASS), `tests/xefg_diagnostic_ring_unit.cpp` (6/6 PASS), `tests/xefg_main_pacing_alignment_unit.cpp` (6/6 PASS), `tests/xefg_pacing_engine_unit.cpp` (7/7 PASS), `tests/xemfg_multiplier_and_burst_pacing_unit.cpp` (17/17 PASS), `tests/xefg_2x_render_time_unit.cpp` (8/8 PASS; 2X measures its last frame without pacing it, DLSS Unlocked #64), and `tests/xefg_cap_step_unit.cpp` (8/8 PASS; under an OptiScaler FPS cap generated frames are spaced by the cap interval; FPS limit re-sync, single-backend and External-mode tests are listed in rule §8).
- **Source=Game honours MaxInterpolatedFrames (v0.10.17-pre2, verified in-game on Windows, TLOU2 and Lost Soul Aside)**: the provider ceiling stays 5, but the game is offered only `XeMfgLoader::GameFacingMax` (= `MaxInterpolatedFrames`, default 3 / 4X) and its requested count is capped at use in `hkslDLSSGSetOptions`. With Source=Game the slider sets only that maximum and never rewrites the ceiling. Rule §8; doc `docs/issues/FG/FG-XEMFG-GAME-MAX-FRAMES-IGNORED.md`.
- **Source=OptiScaler controls (v0.10.9-pre4, verified in-game by the maintainer)**: the multiplier slider has a session-only "Off" (volatile `FGEnabled`). `ForceUIRecomposition` forces HUDFix + XeFG UI composition (volatile, Extended kept off) and reduces UI flicker only partly. `DynamicMFG` / `DynamicTargetFps` pick the frame count from the pure render time, on the present thread. Open: Extra Pacing and OptiScaler's FPS limit misbehave with Source=OptiScaler only. Rule §8; doc `docs/issues/FG/FG-XEMFG-OPTISCALER-SOURCE-CONTROLS.md`.
- **Why XeMFG is off (verified in-game, Metro 2033 Redux on Linux)**: with `UnlockMFG` on but External FG or a DLSS MFG unlocker active, the log names the blocker once and the XeMFG section shows an amber line (`XeMfgSessionPolicy.h`). Reporting only; the exclusion is unchanged. Rule §8; doc `docs/issues/FG/FG-XEMFG-OFF-REASON-REPORTING.md`.

## Overlay Menu Window Owner
- The DX overlay menu stays on the first window that presents (`MenuWindowOwnerPolicy`, `ClaimMenuWindow`); a second window's presents are skipped unless the owner is gone or silent for 1 s. OptiInput keeps a table of lost WndProc chains and never re-subclasses them. Rule §11; doc `docs/issues/FG/FG-MENU-SECONDARY-WINDOW-WNDPROC-RECURSION.md` (MSFS 2024 pop-out crash, DLSS Unlocked #72).

## Game-Native NR Unlock
- A game's own NR (NGX feature 18) is unlocked on unsupported GPUs and created through `DlssNr::CompatibilityRuntime` (`DlssNr_GameNr.h`, `DlssNr_GameNrRuntime.cpp`). Confirmed on Linux (Metro 2033 Redux, direct NGX) and on Windows (Where Winds Meet, Streamline `sl.dlss_nr`, RTX 3060). For Streamline, OptiScaler lets the module publish `DLSSNRComputeScalingRatioCallback` into the NGX parameter blocks, because the driver skips that for a disqualified module. Rule §6; docs `docs/issues/NR/NR-GAME-NATIVE-NR-UNLOCK.md`, `NR-STREAMLINE-GAME-NR-SCALING-RATIO.md`.
- OptiScaler's own NR frees its video memory once it has been off for 3 s while memory is tight (under 1 GiB of headroom, or a recent DLSS-G `eWarnOutOfVRAM`), so DLSS-G can fit again. It is DX12 only and adds no setting (`DlssNr_MemoryRelease.h`). Rule §6; doc `docs/issues/NR/NR-FREE-MEMORY-WHEN-OFF.md`.
- Finished-picture NR (DX12) runs on every frame and no longer refuses a swapchain resize (v0.10.18-pre2, TLOU2 on Windows). Only slot reuse and teardown wait for the game to close its command list. Since v0.10.18-pre3 it also runs when the game stretches a smaller DLSS output of the same shape to the screen; other shapes are skipped with the reason in the menu (`DlssNr_FinishedSize.h`). Open: the reported DLSS-G black screen (fork issue 73). Rule §6; docs `docs/issues/NR/NR-FINISHED-PICTURE-RESIZE-REFUSED.md`, `NR-FINISHED-PICTURE-FLICKER.md`, `NR-FINISHED-PICTURE-LOWER-RESOLUTION.md`.

## Linux / Proton Notes
- On Proton, D3D games present through DXVK / vkd3d-proton, so the Vulkan hooks and `MenuOverlayVk` also run for D3D games, on those layers' own threads. Window resizes reach the window before the Vulkan swapchains are recreated.
- The Vulkan overlay renders at its stored swapchain image size and only on its own swapchain. `State::vulkanCreatingSC` is per thread. Rule §9 has the details and the `winedbg` method for Windows-side backtraces under Proton.
- DLSS-G on Linux needs the D3D12 CuModule bridge (`nvapi/NvApiCuModuleBridge`, 0.9.98). dxvk-nvapi lacks the CUDA module calls, and without them creation fails with `0xBAD00002`. The bridge builds them on vkd3d-proton and retargets kernels to sm_75 / sm_86. DLSS SR on Linux now takes that path too. Known-good: GE-Proton10 + `nvml=d`, Wineland 11. Proton-CachyOS 11.0 hangs in `winevulkan`. `[DLSSG] LinuxCuModuleBridge=false` turns the bridge off (0.9.99); failed kernel launches are logged, throttled. Rule §4; doc `docs/issues/FG/FG-LINUX-DLSSG-CUMODULE-BRIDGE.md`.
- Streamline 2.14+ paces DLSS MFG itself only when `NvAPI_D3D12_SetFlipConfig` is missing. OptiScaler's `NVAPI_OK` stub is handed out only for native 2X with the RTX 20/30 mod (`[NvApi] LinuxFlipConfigStub`, 0.10.9); otherwise 3X+ came in bursts. Rule §4; doc `docs/issues/FG/FG-LINUX-SL214-MFG-PACING.md`.
- The Vulkan overlay submits on vkd3d-proton's present queue, never on queue 0 (Xid 32 / device lost at startup otherwise). Rule §9; doc `docs/issues/FG/FG-LINUX-VK-OVERLAY-PRESENT-QUEUE.md`.
- Quick F11 presses can still hang Metro 2033 Redux on Linux, but it reproduces without OptiScaler (Wine 11 `winevulkan`; `docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md` section 4.2).
