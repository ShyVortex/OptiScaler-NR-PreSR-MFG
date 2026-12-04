# `[NvApi] DisableOTA`: keep the game's Streamline on its own plugins

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**: upstream wilsjo2 `ec200669` and `a8a7a950`, which take the `DisableOTA` option from the official
  optiscaler/OptiScaler. Part of step 1 of the v0.10.2 port. Branch: `merge-upstream`.
- **Affects**: games with their own Streamline, when OptiScaler hooks it with the full `slInit` hook (not External FG
  mode). The option is off by default.

## Reported Issue
The NVIDIA driver downloads newer copies of the Streamline plugins and NGX snippets on its own, into
`ProgramData\NVIDIA\NGX\models`. When a game sets `eAllowOTA` and `eLoadDownloadedPlugins`, Streamline can load both
the game's copy of a plugin and NVIDIA's copy, then unload one of them. If OptiScaler has already hooked the unloaded
one, the unhook fails (`Failed to unhook DLSS: 1E7`). Upstream reports a start-up crash in Cyberpunk 2077 2.5, about
one launch in three (optiscaler/OptiScaler issue 1180).

## Issue Validity Assessment
- **Genuine, and the fork has the same path.** `StreamlineHooks::hkslInit` passed the game's OTA flags through
  unchanged. OptiScaler hooks `sl.dlss.dll` from the OTA folder too (`LibraryLoad_Hooks.cpp`, the
  `\versions\` + `\sl_dlss_0` match), so both copies can end up hooked.
- **Not reproduced here.** No affected game was tested on this machine. The option is opt-in, so the default
  behaviour does not change.
- **OptiScaler's own Streamline session** (`StreamlineProxy::InitWithD3D12`) already clears both flags. It is not
  touched.
- **SL1 has no OTA preference flags** (`external/streamline1/sl1_consts.h`), so `hkslInit_sl1` has nothing to clear.
- **External FG mode** must not get it: there OptiScaler installs only the log-only `slInit` hooks, which may change
  nothing but Streamline's log fields (architecture rule §4).

## Effect on the MFG unlockers
- `eAllowOTA` covers "OTA updates for SL and NGX" (`sl_core_types.h`). With the option on, the game's DLSS-G is
  expected to run from the game's own `nvngx_dlssg.dll` instead of NVIDIA's `.bin` copy.
- **RTX 40 unlocker**: `MfgUnlock::TryApply` then patches the game's `nvngx_dlssg.dll`. Its OTA handover (a new
  module replaces the patch target, `b474456c` / `2faca8c0`) simply never triggers. If the game ships an older DLSS-G
  that the patch does not recognise, the patch fails cleanly and the game stays at 2X. The INI comment says so.
- **RTX 20/30 unlocker**: no effect. It runs in External FG mode, where the full hook is not installed.
- **NGX OTA routing** (`State::NGX_OTA_Dlss` / `NGX_OTA_Dlssd`): unchanged. Those fields simply stay empty when no
  `.bin` is loaded.

## Solution Applied
- `OptiScaler/hooks/StreamlineOtaPrefs.h`: `ApplyDisableOta(prefs, disableOta, allowOta, loadDownloadedPlugins)`
  clears the two flags only when the option is on. It is a template, so the unit test can run it without Streamline
  headers.
- `StreamlineHooks::hkslInit` applies it to its local copy of the preferences, before both `o_slInit` calls, and logs
  `DisableOTA: Streamline loads only the game's own plugins (no downloaded copies)`. The dead, commented-out OTA block
  at the end of the function was removed.
- It is not applied in `hkslInit_sl1`, `hkslInit_logOnly` or `hkslInit_sl1_logOnly`.
- `Config.h` / `Config.cpp`: `DisableOTA` (default `false`), read from and saved to `[NvApi] DisableOTA`.
- `OptiScaler.ini`: `DisableOTA=auto`, with the crash, the RTX 40 note and the External FG note.
- The header is registered in `OptiScaler.vcxproj` and `.filters`.

## Verification
- `tests/streamline_disable_ota_unit.cpp`: 4/4 pass.
  - The flags are cleared only when the option is on, and nothing else is cleared.
  - It is applied before both `o_slInit` calls and has a single call site (none in the log-only or SL1 hooks).
  - The Config load and save lines and the INI key are present.
  - The bit values match `sl_core_types.h`.
  - Against the previous sources it fails 10 checks.
- Still passing:
  - `streamline_external_log_capture_unit`
  - `streamline_dlssg_hook_ownership_unit`
  - `streamline_d3d12_session_unit`
  - `streamline_turing_spoof_unit`
  - `streamline_mfg_options_unit`
- clang-format 23.1.5 reports no changes, and the UTF-8 BOM is present on every touched C++ file.
- Not verifiable here: the MSVC build (CI).

## In-Game Check
- In a Streamline game, with OptiScaler not in External FG mode, set `[NvApi] DisableOTA=true`.
- With `LogLevel=0`, the log should show the `DisableOTA:` line, and Streamline should load its plugins from the game
  folder only, with no `ProgramData\NVIDIA\NGX\models` paths.
- With `DisableOTA=auto`, behaviour should be the same as before.
- Cyberpunk 2077 is the reported case.

- **Confirmed on Windows (2026-12-04)** by the maintainer, from two `LogLevel=0` logs. Setup: Lost Soul Aside
  (Streamline 2.7.32), Windows 11, driver 621.47, RTX 3080 Ti Laptop, v0.10.4-pre1 (`fdb43b0`), XeMFG
  `Source=Game`, `MfgUnlock=false` (not External FG mode).
  - `DisableOTA=true`:
    - the log shows `hkslInit DisableOTA: Streamline loads only the game's own plugins`;
    - Streamline logs `eLoadDownloadedPlugins flag not passed to preferences, OTA'd plugins will not be loaded` and
      skips `Requesting optional updates`;
    - it loads `sl.common`, `sl.pcl` and `sl.reflex` 2.7.32 from the game folder.
  - `DisableOTA=auto`:
    - Streamline requests updates and searches for OTA plugins;
    - it loads `sl.common`, `sl.pcl` and `sl.reflex` 2.14.16 from `C:\ProgramData\NVIDIA\NGX\models\sl_*_0\...`.
  - Both runs lost XeMFG, for an unrelated reason: the Task 3 foreign-present check
    (FG-XEFG-FOREIGN-SWAPCHAIN-PRESENT.md, "Regression in Lost Soul Aside").
