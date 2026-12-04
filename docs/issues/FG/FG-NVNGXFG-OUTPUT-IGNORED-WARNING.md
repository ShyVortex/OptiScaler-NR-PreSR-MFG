# FGInput=nvngxfg silently ignored FGOutput

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-04 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Found in**: Lost Soul Aside on Windows (driver 621.47, same GPU), v0.10.4-pre2 (`904c6d4`), while testing the
  Streamline session change (FG-STREAMLINE-FAILED-SESSION-RELEASE.md). Branch: `merge-upstream`.
- **Affects**: hand-edited INIs with `FGInput=nvngxfg` and an `FGOutput`. The overlay menu already hides the output
  for "DLSSG via Nvngx".

## Reported Issue
The maintainer's INI had:
```
FGInput=nvngxfg
FGOutput=dlssg
FGNvngxReplacement=Nukems
```
The intent was OptiScaler's own DLSS-G output with Nukem's behind it. OptiScaler ran a different mode without
saying so. The log only showed `FGHooks::CreateSwapChainForHwnd Can't init FG Feature or invalid FGOutput setting!`.

The maintainer asked for a warning that Nukem's requires `FGInput=dlssg`.

## Issue Validity Assessment
- **The ignored output is genuine.**
  - With `FGInput=nvngxfg`, `DllMain` sets the active FG output to `NoFG` (`dllmain.cpp`, "Ensure valid FG
    configuration").
  - In that mode the game's own DLSS-G runs. NGX feature 11 goes to the `FGNvngxReplacement` provider
    (`NVSDK_NGX_D3D12_CreateFeature` → `Nvngx_FG::D3D12_CreateFeature`).
  - OptiScaler's own FG output, and with it its own Streamline session, never starts.
  - The menu does the same when "DLSSG via Nvngx" is picked (`config->FGOutput = FGOutput::NoFG`), but it also
    replaces the output combo there, so the user sees it. A hand-edited INI got no hint.
- **"Nukem's requires `FGInput=dlssg`" is not right.** Nukem's is a valid replacement in three setups:
  - `FGInput=nvngxfg` (`FGOutput` ignored): the game's DLSS-G feature 11 is replaced;
  - `FGInput=upscaler` + `FGOutput=dlssg`: the INI's own example, for games with upscaling only;
  - `FGInput=dlssg` + `FGOutput=dlssg`: OptiScaler's DLSS-G output fed by the game's DLSS-G inputs.
  So the warning covers the combination that is really dropped, not Nukem's itself.
- **The `nvngxfg` run failed for another reason too.** The game's DLSS-G went `eOn`, but its Streamline never created
  feature 11, so Nukem's had nothing to replace. A config warning does not change that. It is recorded in
  FG-STREAMLINE-FAILED-SESSION-RELEASE.md.

## Solution Applied
- `OptiScaler/framegen/nvngx/NvngxFgConfigPolicy.h`:
  - `OutputIgnored(inputIsNvngx, configuredOutputIsFg)`;
  - `kOutputIgnoredMessage`: "FGInput=nvngxfg ignores FGOutput. The game's own DLSS-G runs, with
    FGNvngxReplacement in place of NVIDIA's. Set FGOutput=auto, or use FGInput=dlssg / upscaler for OptiScaler's FG
    output."
- `DllMain`, right before the line that forces the output to `NoFG`:
  - logs a warning that names the ignored output;
  - queues a 20 s warning notification for the overlay.
  The forcing itself is unchanged.
- `OptiScaler.ini`:
  - `FGInput` `nvngxfg`: it replaces the game's own DLSS-G and ignores `FGOutput`;
  - `FGOutput`: ignored with `nvngxfg`;
  - `FGNvngxReplacement`: the Nukem's combinations.
- The header is registered in `OptiScaler.vcxproj` and `.filters`.
- Not changed: the menu (it already hides the output for `nvngxfg`), External FG mode and XeMFG (they set the input
  themselves, never to `nvngxfg`).

## Verification
- `tests/nvngxfg_output_ignored_unit.cpp`: 4/4 pass. It checks:
  - the policy cases;
  - the message wording;
  - that the check, warning and notification come before the forcing line and after the config resolution;
  - the INI lines.
  - Against the previous sources it fails 7 checks.
- Still passing: `ada_mfg_ceiling_unit`, `dlssg_preset_drs_unit`, `linux_fallback_xefg_default_unit`,
  `mfg_unlocker_select_unit` (they read `dllmain.cpp` or the INI).
- clang-format 23.1.5 clean; UTF-8 BOM present on the touched C++ files and project files.
- Not verifiable here: the MSVC build (CI).

## The First Version Never Warned (v0.10.4-pre3)
- **Reported:** the maintainer ran pre3 with `FGInput=nvngxfg` and `FGOutput=dlssg`, then `FGOutput=xefg`. The log
  showed `FGInput: nvngxfg` and `FGOutput: xefg`, but no warning, and the overlay showed none either.
- **Cause:** `Config.cpp` reads `FGOutput` only when `FGInput` is not nvngxfg. In that mode `FGOutput` stays unset
  (NoFG), so DllMain's `activeFgOutput != NoFG` was always false. The unit test checked the order of the DllMain code,
  not where the value came from.
- **Fix:**
  - `NvngxFgConfigPolicy::NamesFgOutput(text)`: true for `fsrfg`, `xefg` and `dlssg`, case ignored (the values Config
    maps to an FG output).
  - `Config.h`: `std::string FGOutputIgnoredByNvngx`. It is never saved.
  - `Config.cpp` clears it on every load. With nvngxfg, it keeps the INI text when that names an FG output. `FGOutput`
    itself is still not parsed in that mode, and parsing for the other inputs is unchanged.
  - DllMain warns when `!FGOutputIgnoredByNvngx.empty()` and logs that text.
  - The `FGOutput` INI comment now says the warning shows in the log and the overlay.
- **Test:** `tests/nvngxfg_output_ignored_unit.cpp` now has 6 tests: `NamesFgOutput` cases and the Config wiring
  (cleared before the branch, kept only in the nvngxfg branch, only for an FG output, written nowhere else). Against the
  pre3 sources it fails 8 checks. `ada_mfg_ceiling_unit`, `dlssg_preset_drs_unit`, `linux_fallback_xefg_default_unit`
  and `mfg_unlocker_select_unit` still pass. clang-format clean, BOMs kept.

## The Toast Expired Before the Menu Existed (v0.10.4-pre4)
- **Reported:** on pre4 (`c8a52f2`), Lost Soul Aside with `FGInput=nvngxfg` and `FGOutput=xefg`. The log warning is
  there (`DllMain FGInput=nvngxfg: FGOutput=xefg is ignored; …`, 10:51:44.9), so the Config fix works. The overlay
  toast never showed.
- **Cause:** ImGuiNotify starts a toast's dismiss clock when the toast is constructed (`creationTime = now()`).
  DllMain built it at 10:51:44.9. The overlay drew its first frame at 10:52:32.7 (`MenuOverlayDx::Present`), 48 s
  later, so the 20 s toast had already faded out. Any toast raised from DllMain had the same problem.
- **Fix:**
  - `OptiScaler/menu/StartupToastQueue.h`: `StartupToasts::Queue`, a thread-safe list of actions that build and
    insert a toast. `Flush` runs them once, in order, outside the lock; an atomic flag keeps the per-frame call cheap.
    The vendored ImGuiNotify is not changed (`creationTime` is private there).
  - DllMain pushes the nvngxfg toast to `StartupToasts::Instance()` instead of calling `ImGui::InsertNotification`.
  - `MenuCommon::RenderNotifications` flushes the queue right before `ImGui::RenderNotifications`. It runs on every
    overlay frame, with the menu open or closed, so the toast is built, and its 20 s start, on the first one.
  - The header is registered in `OptiScaler.vcxproj` and `.filters`.
- **Test:** `tests/startup_toast_queue_unit.cpp`, 5 tests: push order and single run, the toast built at flush time,
  pushes from another thread during flushes (none lost or run twice), DllMain wiring, menu wiring. Against the pre4
  sources it fails 7 checks. Every other test that reads `dllmain.cpp` or `menu_common.cpp` still passes.
  clang-format clean, BOMs present.

## pre5 Crashed on the Overlay's Third Frame (Fixed in pre6)
- **Reported:** pre5 (`9baa26f`), same INI: the game crashed right after launch, three runs in a row. Every log ends
  inside `RenderImGui_DX12` on `LocalPresent 2`.
- **Cause (the pre5 fix itself):** `BeginMenuFrameIfNeeded` calls `ImGui::NewFrame()` only when something must be
  drawn, and pending notifications are one of the reasons (`ImGui::notifications.size() > 0`). pre5 flushed the queue
  inside `RenderNotifications`, after that decision. On the frame the toast was inserted, `ImGui::RenderNotifications`
  opened the toast window with no ImGui frame started. Release ImGui has no assert there; its state was corrupted and
  the next frame crashed. pre4 did not crash only because its toast had already expired, so nothing was drawn.
- **Fix:** the flush moved to `UpdateVersionAndStartupNotifications`, where the update toast is already inserted.
  `RenderMenu` runs it before `BeginMenuFrameIfNeeded`, so a pending toast now starts the frame like any other.
  `RenderNotifications` no longer touches the queue.
- **Test:** `tests/startup_toast_queue_unit.cpp` test 5 now checks: the flush is in
  `UpdateVersionAndStartupNotifications`; `RenderMenu` calls that before `BeginMenuFrameIfNeeded`, and that before
  `RenderNotifications`; the frame decision checks pending notifications; nothing in `RenderNotifications` touches the
  queue. Against the pre5 sources it fails 2 checks.

## In-Game Check (pending, pre6)
- Any game, INI with `FGInput=nvngxfg` and `FGOutput=xefg` (or `dlssg`):
  - the log shows `FGInput=nvngxfg: FGOutput=xefg is ignored` (seen on pre4);
  - the overlay shows the warning toast for about 20 s from its first frame, however late that frame comes.
- With `FGOutput=auto` or `nofg`: no warning.
