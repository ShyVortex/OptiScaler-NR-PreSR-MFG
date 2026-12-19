# Frame Generation: Say Why XeMFG Is Off for the Session

## 1. Overview & Environment

- **Found by:** the maintainer while testing [PR #62](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/62) in Metro 2033 Redux on 2026-12-19. Forcing borderless did not work, so XeMFG could not be tested.
- **Environment** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`):
  - CachyOS, kernel `7.3.9-1-cachyos-eac`;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver `620.85.02`;
  - Metro 2033 Redux (D3D11 with D3D12 NGX, `Dx11wDx12` bridge), Steam / Proton.
- **INI at the time:**
  - `[XeMFG] UnlockMFG=true`, `Source=OptiScaler`, `ForceBorderless=true`;
  - also `[DLSSG] MfgUnlock=true` and `AmpereMfgMode=Internal`, left over from an earlier RTX 20/30 Internal-mode test.

## 2. Symptoms

- **Misleading log line.** The log said only `XeMfgLoader::TryApply XeMFG unlock: disabled in configuration`, although `UnlockMFG` was `true`.
- **Menu looked active.** The XeMFG menu section still showed XeMFG as enabled, with all its controls.
- **What actually happened:**
  - no XeFG ran, so Metro got a plain D3D11 swapchain (no `Dx11wDx12` bridge);
  - the "Force Borderless when using XeFG" quirk never applied, so the game stayed in exclusive fullscreen.

## 3. Validity Assessment

- **The exclusion works as designed.** `XeMfgLoader::EnabledForSession()` keeps XeMFG off whenever any of these is on, as rules §1 and §8 require (they always win over XeMFG):
  - External FG;
  - the RTX 40 DLSS MFG unlocker;
  - the RTX 20/30 DLSS MFG unlocker.
- **Separately, the leftover Internal-mode settings failed the startup check.** `FGOutput` was `XeFG` and `Enabled` was `auto`, so the check turned FG off for the session.
- **The defect was in reporting only:**
  - the log named the wrong cause;
  - the menu showed a reason only when XeMFG was switched **off** in the INI (`disableXeMfg = !xeUnlock && ...`). With both XeMFG and an unlocker on, nothing said that XeMFG was not running.
- **Audit:**
  - no earlier `docs/issues/` entry covers this message;
  - `038c9148` added the menu exclusion tests (`tests/xemfg_menu_exclusion_unit.cpp`);
  - nobody had tried to report the reason before.

## 4. Solution

This change only adds reporting. Which feature wins is unchanged, and `EnabledForSession()` is not touched.

- **`OptiScaler/framegen/xefg/XeMfgSessionPolicy.h`** (new, no Windows headers):
  - `OffReasonFor(xeUnlock, externalFg, adaUnlock, ampereUnlock)` returns one of: `None`, `NotEnabled`, `ExternalFg`, `Rtx40Unlocker`, `Rtx2030Unlocker`.
  - It returns `None` exactly when `EnabledForSession()` is true.
  - When several apply, it reports them in the order of the menu's existing help markers: External, then RTX 40, then RTX 20/30.
  - `IsBlocked`, `LogText` and `MenuText` give the texts.
- **`XeMfgLoader::SessionOffReason()`** feeds the policy from the config.
- **`TryApply`:**
  - a blocked reason is logged once at INFO, e.g. `XeMFG unlock: off this session, the RTX 20/30 DLSS MFG unlocker is on ([DLSSG] MfgUnlock)`;
  - `UnlockMFG` off keeps the old DEBUG line, `disabled in configuration`.
- **XeMFG menu section:** while XeMFG is switched on but blocked, it draws an amber line (`StatusTextWrapped`, rule §10). The line names the unlocker or External FG, and says to turn it off, save and restart. Only the drawing is new; the controls are unchanged.
- **Limit:** like the existing restart notes, the menu line follows the current settings. If the unlocker is turned off in the menu, the line goes away even though XeMFG stays off until the restart.

## 5. Verification

- **Unit test:** `tests/xemfg_session_off_reason_unit.cpp`, 57/57. It covers:
  - all 16 inputs against the `EnabledForSession()` expression;
  - the order in which reasons are reported;
  - the texts;
  - the source wiring in `TryApply` and the menu.
- **Related tests pass:** `xemfg_loader_unit`, `xemfg_menu_exclusion_unit`, `xemfg_sr_unit`, `xemfg_sr_parity_unit`, `xemfg_multiplier_and_burst_pacing_unit`, `xemfg_off_switch_unit`, `xemfg_ui_recomposition_unit`, `xemfg_dynamic_mfg_unit`, `menu_width_unit`.
- **In game, Metro 2033 Redux on Linux, build `998de41`** (Actions run 50510213638), confirmed by the maintainer on 2026-12-19:
  - **Run A** (`MfgUnlock=true`, `UnlockMFG=true`): the amber line was shown in the XeMFG section, and the log named the RTX 20/30 unlocker.
  - **Run B** (`MfgUnlock=false`): XeMFG ran and there was no amber line. The log has `DLSSG.MfgUnlock: false` and `XeMFG unlock: successfully unlocked multi-frame generation up to 6X (ceiling: 5)`.
