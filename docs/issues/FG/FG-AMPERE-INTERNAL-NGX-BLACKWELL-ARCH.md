# Frame Generation: NGX Core Needs Blackwell Architecture for the Ampere Internal 310.9 DLSS-G Runtime

## 1. Overview & Environment

- **Reported by:** AC Shadows DLSSG Internal mode verification on Ampere after fixing the XeLL destroy-context crash
  (`docs/issues/FG/FG-XELL-DESTROY-CONTEXT-USE-AFTER-FREE.md`).
- **Environment (verified by command):**
  - CachyOS Linux, kernel `7.3.7-2-cachyos-eac`;
  - NVIDIA GeForce RTX 3060 (12 GB), driver `620.85.02`;
  - AC Shadows (`/home/nassar/Games/AC_Shadows`), Heroic sideload launcher, wineland-proton (Wine 11);
  - OptiScaler v0.10.17-pre1 (`version.dll`);
  - `dlssg_sm86` `0.4.3-bugfix2` (open-source reconstruction), `Is3101Runtime=false`, bundled 310.9.16 DLSS-G
    runtime at `OptiScaler/dlssg_sm86/dlssg_sm86/runtime/nvngx_dlssg.dll`;
  - INI: `[DLSSG] MfgUnlock=true`, `AmpereMfgMode=Internal`, `AmpereMfgMaxFrames=2`; `[FrameGen] Enabled=true`,
    `FGInput=Upscaler`, `FGOutput=DLSSG`.

## 2. Symptoms

With `_nvngx.dll` spoofed to Ada (`0x190`) on Ampere:

- NGX core logs:
  - `NGXSecureLoadFeature:1608 Selected feature module (best choice) is disqualified. Feature is not available.`
  - The game's Streamline 2.7.15 warns `dlss_gEntry.cpp:345[updateEmbeddedJSON] Disabling DLSS-G since it is not
    supported on current hardware`.
- OptiScaler's own Streamline 2.14.16 session logs:
  - `ngxResult not implemented` when querying DLSS-G feature requirements;
  - `dlss_gEntry.cpp:1485[slOnPluginStartup] NGX indicates DLSS-G is not available - DLSS-G cannot run`;
  - `StreamlineProxy::SetD3DDeviceAndBind Active Streamline feature binding: false`;
  - `StreamlineProxy::InitWithD3D12 Streamline D3D12 device bind or Reflex options failed: 31`;
  - `DLSSG_Dx12::CreateSwapchain Streamline D3D12 session is not available`.
- Three Streamline exceptions on thread 328 are written as minidumps while the failed session tears down; the game
  continues with a plain swapchain and falls back to FSR 2.1.2 (`DLSSFeatureDx12::InitDLSS _CreateFeature result:
  BAD0000B`). No DLSS-G frames are generated (`dlssg_sm86` mod log has no `evaluate_sample` entries for that run).

With the NGX core caller spoofed to Blackwell (`0x1B0`), the same mod/runtime installation works:

- Streamline `sl.dlss_g` loads and `dlss_gEntry` accepts the module;
- `DLSS-G interpolation state changed from disabled to enabled (mode=sl::DLSSGMode::eOn, numFramesToGenerate=2,
  SyncInterval=0)`;
- the mod log shows continuous `evaluate_sample` records with `status=1, mfc=2`, `mfi` alternating 1/2, and
  `cu_substituted=65`;
- no exceptions/minidumps after the XeLL fix.

## 3. Validity Assessment

A real configuration-dependent architecture-spoofing gap, not user error or a mod installation failure:

- The mod is installed and active (`dlssg_sm86.log`: `backend_loaded`, `install active`, `hooks_installed`,
  `backend_install status 0`, `hook_get_gpu_arch reported: 432`).
- The mod's own `hookedGetGpuArchitecture` / `hookedGetGpu` report `0x1B0` inside the runtime's virtual calls, but
  NGX core (system `_nvngx.dll`) qualifies the feature module **before** that via `NvAPI_GPU_GetArchInfo`.
  OptiScaler's `NvAPI_QueryInterface` hook owns the caller-scoped spoof for `_nvngx.dll`, and returned `0x190`.
- The 310.9.16 DLSS-G snippet is a Blackwell-generation NGX module; NGX core disqualifies it when the NGX core
  caller reports Ada. The legacy 310.1 runtime does not need this exception.
- Non-NGX callers are not the problem: `sl.common.dll`, `sl.interposer.dll` and `sl.dlss_g.dll` must keep Ada
  (`0x190`) so Streamline's own feature gates pass, and DLSS SR/RR callers (`nvngx_dlss.dll`, `nvngx_dlssd.dll`)
  must keep the physical architecture to avoid loading unsupported Ada/Blackwell kernels on Ampere.

## 4. Root Cause

`OptiScaler/nvapi/NvApiHooks.cpp`, `hkNvAPI_GPU_GetArchInfo` spoofed every FG caller — including the NGX core
caller `_nvngx.dll` — to Ada (`0x190`) whenever `FGDLSSGAmpereMfgUnlock` was set. For Ampere Internal MFG mode with
the bundled 310.9.16 DLSS-G runtime, NGX core's module qualification compares the adapter architecture it receives
while running in `_nvngx.dll` against the 310.9.16 feature module's Blackwell requirement and rejects every DLSS-G
module with "Selected feature module (best choice) is disqualified".

An earlier uncommitted experiment simply forced `_nvngx.dll` to `0x1B0` for all Ampere Internal mode sessions. That
made AC Shadows work, but it ignored the legacy 310.1 runtime distinction and had no policy tests or documentation.
Reverting it confirmed the functional requirement and reproduced the NGX disqualification.

## 5. Solution

Add `OptiScaler/nvapi/NgxArchSpoofPolicy.h`: (this policy was later generalized from Internal-only to Internal and
External FG in `docs/issues/FG/FG-AMPERE-EXTERNAL-NGX-BLACKWELL-ARCH.md`)

- `BlackwellForNgxCore(isNgxCoreCaller, ampereMfgInternalActive, is3101Runtime, realArch)` returns true only when:
  - caller is NGX core (`_nvngx.dll` / `nvngx.dll` / `_nvngx`), and
  - `State::Instance().ampereMfgInternalActive` is true, and
  - the loaded runtime is not the legacy 310.1 runtime (`!AmpereMfgLoader::GetStatus().Is3101Runtime`), and
  - `realArch == 0x170` (Ampere GA100).
- `SpoofTarget(blackwellForNgxCore)` returns `0x1B0` for that case and `0x190` otherwise.

`NvApiHooks::hkNvAPI_GPU_GetArchInfo` now decides the FG spoof target through this policy and probes
`AmpereMfgLoader::GetStatus()` only for NGX-core + Internal + Ampere calls. The log line names the target
(`Spoofed GPU arch to Blackwell (0x1B0) ...` or `... Ada (0x190) ...`).

Unit test: `tests/ngx_arch_spoof_policy_unit.cpp` covers the exact Internal 310.9 case, every negative condition
(non-NGX caller, Internal off, legacy 310.1, Turing/Ada/Blackwell/unknown arch), and source wiring in
`NvApiHooks.cpp`. `tests/nvapi_arch_caller_unit.cpp` keeps its Ada expectation for the normal path and points to the
new exception test. `tests/xell_game_context_limit_unit.cpp` remains green after the Task 1 fix.

## 6. Verification

- Unit tests:
  - `tests/ngx_arch_spoof_policy_unit.cpp` — 3/3 PASS;
  - `tests/nvapi_arch_caller_unit.cpp` — 4/4 PASS;
  - `tests/xell_game_context_limit_unit.cpp` — 6/6 PASS.
- Formatting/encoding: clang-format 23.1.3 `--dry-run --Werror` clean; UTF-8 BOM on all modified/new C++ files.
- Build/deploy: Release x64 `OptiScaler.sln` with MSVC 14.44 / Windows SDK 10.0.26100.0;
  `x64/Release/a/Optiscaler.dll` (`sha256 68eb2fa99b797e8604c5d587f76b894629ace5d12f5bfd002fe6af4ac0c17dad`) deployed to
  `/home/nassar/Games/AC_Shadows/version.dll` after Task 1's build.
- In-game (AC Shadows, Ampere RTX 3060, wineland-proton):
  - `OptiScaler.log` shows `Spoofed GPU arch to Ada (0x190)` for `sl.interposer.dll` / `sl.common.dll` and
    `Spoofed GPU arch to Blackwell (0x1B0) for FG caller '_nvngx.dll' (real: 170)`.
  - NGX feature 11 requirements report `minHW 0x190`; no `Selected feature module ... is disqualified`, no
    `NGX indicates DLSS-G is not available`, no `Streamline D3D12 session is not available`.
  - Streamline logs `DLSS-G interpolation state changed from disabled to enabled (mode=sl::DLSSGMode::eOn,
    numFramesToGenerate=2, SyncInterval=0)` (re-toggled as the game transitions through its menu/loading flow).
  - The mod log shows `evaluate_sample` with `status=1, mfc=2`, `mfi` alternating 1/2, `cu_substituted=65`,
    `cu_passthrough=0`.
  - 0 `Exception detected` lines in `OptiScaler.log`; 0 new minidumps in the Streamline dump directory.
  - The game remained running with the log updating past 1.5 minutes (no boot failure, no fallback to FSR).
