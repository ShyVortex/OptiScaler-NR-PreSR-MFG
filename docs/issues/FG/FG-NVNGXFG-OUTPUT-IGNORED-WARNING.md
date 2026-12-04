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

## In-Game Check (pending)
- Any game, INI with `FGInput=nvngxfg` and `FGOutput=dlssg`:
  - the log shows `FGInput=nvngxfg: FGOutput=DLSSG is ignored`;
  - the overlay shows the warning notification once the menu is up.
- With `FGOutput=auto`: no warning.
