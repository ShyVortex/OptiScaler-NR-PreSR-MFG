# Neural Rendering: saved NR presets and the slider calibrator (upstream port, step 3)

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.8-1-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-13 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Upstream commit**: `e468b65d` (wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, 2026-11-20, on
  `codex/release-v0.10.2`), plus the comment wording of `b2552f62`.
- **Branch**: `merge-upstream`, v0.10.11-pre1 (port), v0.10.11-pre2 (early stop, section "Calibration Never Ended"),
  v0.10.11-pre3 (progress, plateau note and "Stop and keep best", section "Long Calibrations")
- **Status**: ported; MSVC build passes; presets and calibrator confirmed in game on pre1 (The Last of Us Part II,
  Windows); early-stop fix confirmed on pre2; progress, plateau note and "Stop and keep best" confirmed on pre3.

## Goal
Step 3 of the port of upstream's NR work up to v0.10.2. Step 1 (small fixes) merged through
[PR #49](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/49), step 2 (Re-apply,
`NR-UPSTREAM-REAPPLY-PORT.md`) through [PR #53](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/53).

Upstream's commit adds two features:

- **Saved presets.** It saves the NR settings under a name, one file each in `nr-presets\<name>.ini` beside
  OptiScaler, with the key names of OptiScaler.ini's `[DlssNr]` section. A preset can be loaded, overwritten,
  renamed and deleted.
  - A preset holds where NR runs, the passes and their models, resolution, composition, halo suppression, white
    point and exposure.
  - It never holds what belongs to the session: Enable, the toggle key, Apply model, Hold frame, Compare and its
    options, the debug view and the preview overlays.
- **Slider calibrator (D3D12 only).** It makes the pass chosen under "Edit pass" look like a saved preset:
  1. It holds the frame and renders the preset to match on it, all of the preset's passes.
  2. It reads NR's picture back and goes back to the settings in use.
  3. It tries values of that pass's Intensity, Local structure and Local tone, and of the Detail and Colour
     strength, until NR's picture is as close to the preset's as it gets.
  4. It leaves the best values in the sliders.

  "Enable skin settings optimisation" also tries the four skin / environment sliders and Highlight guard.
  Cancel, or a stop, puts the settings back.

## Validity Assessment
- A feature port, not a defect. It adds no model weights and no NGX change.
- All 60 top-level settings in upstream's preset list exist in the fork, with the same types.
- **Not ported:**
  - The standalone Display Filter half of the commit (`standalone/NrCapture`). The fork does not have that program.
  - `256b5551`'s calibrator change, which reads skin, environment and highlight guard from the frame's skin mask. It
    belongs to upstream's menu redesign, the last step.

## What Was Ported

| Part | Files | Notes |
|---|---|---|
| Solver | `dlssnr/NrCalibrate.h` | Upstream's picture reader, difference and solver. No D3D12 code. |
| Presets | `dlssnr/DlssNr_Presets.h/.cpp` | The fork's key list (below). |
| Capture | `dlssnr/DlssNr_Capture.h`, `DlssNr_Readback.h` | The capture can hand its pictures to a reader instead of writing files, and keeps its buffers between captures (`Rearm`). `ReadbackImage::Read` maps the copied rows. |
| Host | `dlssnr/DlssNr_Calibrate.h/.cpp`, `shaders/dlssnr/DlssNr_Dx12_Run.cpp`, `_State.h` | `Calibrate::Tick` runs under the NR lock, before the frame reads the settings. `Calibrate::Composed` runs after the picture is captured. |
| Menu | `dlssnr/DlssNr_MenuPresets.cpp`, `DlssNr_Menu.cpp`, `DlssNr_MenuSections.h`, `DlssNr_MenuControls.cpp` | The "NR presets and calibration" section, after "Inspect NR". "Edit pass" is one value (`EditPass()`), shared by the Model section and the calibrator. |

### Adapted to the fork
- **Per-pass keys.** Per pass, the fork has only the model, look and re-apply settings: `Pass{N}Preset`, `Style`,
  `Intensity`, `LocalStructure`, `LocalTone`, `SkinStructure`, `AutoMask` and `Reapply`.
  - Upstream's per-pass resolution keys come with `b16dc70b` (step 4).
  - Its borrow keys are not ported. Both are left out of the list.
- **`Pass{N}Preset` is saved for every pass.** The fork offers the model choice on every pass (rule §6). Upstream
  saves it for passes 2 and 3 only.
- **Fork-only settings left out.** `UnlockGameNR` and `Preload` are session behaviour, not the look. Upstream also
  leaves out `TagScale` and the obsolete keys that the fork deletes on save.
- **The DX12 hooks run in every `Run`.** The fork has no independent-pass instances (`passConfig`), so the hooks
  are not gated. The deferred-SR codec (`DlssNr_Dx12_DeferredSr.cpp`) never calls `Run`.
- **NR on/off is checked through `DlssNr::OwnNrEnabled()`** (rule §6), never `DlssNrEnabled` directly. The
  calibrator refuses to start, or stops, while the game runs its own NR.
- **The fork's submission tracking stays in the capture:** `BeginSubmission`, `QuarantineSubmission`,
  `ResetRecording` and `FinishSubmitted`.
- **Menu width (rule §10).** The "NR must be running with Direct3D 12." hint goes on its own line, not after the
  Calibrate button.
- **File name.** The new menu file keeps upstream's name, `DlssNr_MenuPresets.cpp`. It is unrelated to the fork's
  `DlssNr_MenuPresets.h`, which holds the NR model preset labels; a comment says so.

### Log lines
- `NR calibration: Calibrated pass N to "<preset>" with M measurements: likeness X dB before, Y dB after ...`,
  followed by every slider's old and new value.
- `NR calibration: Calibration cancelled: the settings are as they were.`
- `NR calibration: Calibration stopped: <why> The settings are as they were.`
- From pre3: `NR calibration: measurement M: likeness X dB` at each gain of 0.1 dB or more, and one
  `[W] NR calibration: no gain of 0.1 dB in the last N measurements ...` per plateau of 300 measurements.

## Calibration Never Ended When the Pass Already Matched the Preset (v0.10.11-pre2)

### Reported symptom
The maintainer tested in The Last of Us Part II on Windows, v0.10.11-pre1, with the edit pass's settings already
equal to the chosen preset. Their words: "starting calibration on that preset may lead to an infinite cycle of no
improvements."
- In `OptiScaler_infinite-calibration.log`, the run lasted from 10:26:13 until Cancel at 10:30:35. It did 58 model
  rebuilds and gave no result.
- A normal run on the same day (`OptiScaler.log`) ended after 889 measurements, going from 20.10 dB to 43.87 dB.

### Validity and cause
This is a genuine defect, and upstream has it too: `256b5551` only changes how the pictures settle.
- The solver is bounded (2500 measurements, 120 sets of model values) but had no stop for "as close as it can
  get".
- From a perfect start nothing beats the first loss. The solver still scanned every slider's whole range twice and
  then refined.
- Every model-slider trial rebuilds the NR model and waits 10 frames. The run therefore takes many minutes, with a
  status line that never improves.

### Fix
- **Solver** (`NrCalibrate::Solver::Options::enough`): a loss at or below this level ends the run, also right
  after the first measurement. `Solver::Matched()` says that is why the run ended. The default is 0, which means
  never, so upstream's behaviour and checks are unchanged.
- **Level:** the calibrator sets it to `max(1e-6, floor)`. 1e-6 is a likeness of 60 dB. `floor` is the
  difference between two pictures of the preset to match, so the solver never chases noise it cannot measure.
- **Matching start:** a run that ends on its first measurement reports `Pass N already matches "<preset>"
  (likeness X dB): nothing was changed.` and restores the settings exactly as they were. It does not write the
  rounded start values.
- **Early stop later in a run:** the result line ends with "Stopped early: NR's picture is as close to the preset's
  as can be measured."
- **New log line:** `NR calibration: pass N with the current values: likeness X dB (two pictures of the preset to
  match: Y; enough at Z)`. It shows how close the first measurement was.
- **Remaining risk:** the solver rounds the start to two decimals. If the sliders hold more decimals, the first
  measurement can miss the 60 dB level, and the run then goes on as a normal run. That new log line shows when this
  happens.

### Tests
- `tests/nr_calibrate_unit.cpp`, `EnoughChecks`:
  - without the level, a perfect start still searches more than 100 times, as the report saw;
  - with it, a perfect start, or a start within the noise, ends after one measurement with its values kept;
  - a reachable goal with a 40 dB level stops after 139 measurements instead of 669;
  - an unreachable goal is never reported as matched.

  The test does not compile against the old solver.
- `tests/nr_calibrate_wiring_unit.cpp` checks the calibrator side.

### In-game check (confirmed on pre2)
1. Load a preset, then calibrate pass 1 to that same preset.
   - Expected: within seconds, `Pass 1 already matches "<name>" ... nothing was changed.`
   - Expected: no slider moves.
2. Calibrate to a different preset.
   - Expected: a normal result, as on pre1.

## Long Calibrations: Progress, a Plateau Note and "Stop and Keep Best" (v0.10.11-pre3)

### Request
The user asked for an early stop with a warning when "after too many consecutive attempts no further improvement is
seen in terms of dB likeliness".

Real numbers from their pre2 log (The Last of Us Part II, Windows): 671 measurements took 2 min 58 s (about 0.27 s
each) for 22.32 → 55.33 dB. At that pace the 2500-measurement cap is about 11 minutes.

### Why there is no automatic stop
The solver gains most of its likeness after long plateaus. Probes on the unit-test model (seeds 7, 11, 23, 99, the
starts of `SolverChecks`):
- Successful runs have stretches of 150–343 measurements without a 0.1 dB gain, and still improve afterwards.
- Stopping after 100 measurements without a gain ends at 33–41 dB, where the full runs reach 59–72 dB.
- Stopping after 150–250 still loses a lot (from the defaults: 43.1 dB instead of 59.4 dB; with the skin
  settings: 33.7 dB instead of 54.5 dB).
- Only about 350 kept the full results, and at that patience it saves little time.

So the user chose (2026-12-13) to be told, and to decide, instead.

### What changed
- **Status**: `Calibrating pass N: measurement M of at most 2500 (at most ~X min left), likeness ... (started at
  ...)`.
  - The time is an upper bound, from the run's own average pace.
  - Before, the status showed "model settings tried", which stops at 120 while the measurements go on.
- **Plateau note**: after 300 measurements without a 0.1 dB gain, the status adds an amber note suggesting "Stop and
  keep best", and the log gets one `LOG_WARN` per plateau.
- **"Stop and keep best"** (beside "Cancel calibration"): ends the run with the best values found so far and the
  usual result line, plus "Stopped by the user: the best values found so far were kept." Before the first slider
  measurement it acts as Cancel.
- **Log of each gain**: `NR calibration: measurement M: likeness X dB`, so later logs show the real plateaus.
- **Solver** (`NrCalibrate.h`):
  - `SinceGain()`, `Improved()` and `Budget()` are new. The gain threshold is `Options::gainDb`, 0.1 dB.
  - Small rises add up: a gain is counted against the best likeness at the last gain.
  - The counters never change the search.

### Tests
- `tests/nr_calibrate_unit.cpp` `GainChecks`:
  - the first measurement counts as a gain;
  - a rise under 0.1 dB does not, but rises adding up to 0.1 dB do;
  - a plateau is counted, and the solver never stops on it;
  - the threshold leaves the search unchanged.
- `tests/nr_calibrate_wiring_unit.cpp`: the 300-measurement note, one warning per plateau, the gain log, the status
  text, `Finish` keeping the best values, and no automatic stop.
- `tests/nr_presets_menu_unit.cpp`: the button and the amber note.

### In-game check (confirmed on pre3, 2026-12-13)
Log of the pre3 check (The Last of Us Part II, Windows):
- A matching start ended at once (120 dB). A close goal stopped early after 18 measurements (26.32 → 62.84 dB).
- A far goal reached 53.07 dB at measurement 90 and gained nothing after it. The plateau warning came at
  measurement 390, and "Stop and keep best" ended the run at 569 with 53.07 dB kept. That is about 1 min 40 s from
  the last gain to the warning.

1. Calibrate to a preset the current settings are far from.
   - Expected: the status counts measurements, with a time left that shrinks.
2. Wait for a plateau, or click "Stop and keep best" at any point.
   - Expected: the result line ends with "Stopped by the user", and the sliders keep the best values.
   - Expected: the log has `measurement M: likeness` lines (and a `[W] ... no gain` line if a plateau was reached).

## Fork Invariants Left Unchanged (rule §6)
- The `altSurfaces` format-bouncing cache, the contextual post-SR driver error, `TuningMatchesFeature`.
- Halo suppression / `passClamp`, MatchGuides / RenderMotionScale.
- Re-apply passes. The calibrator refuses a pass that re-applies, since it runs no model.
- The Windows `FAIL_OutOfDate` gate, game-native NR, and the memory release while NR is off.

## Test Verification
All of these g++ tests build and run from the repository root:

| Test | What it checks | Result |
|---|---|---|
| `tests/nr_calibrate_unit.cpp` | Upstream's picture, reader and solver checks, unchanged. Uses a small DXGI format stub (`tests/nr_calibrate_unit/`). | Passes. |
| `tests/nr_presets_unit.cpp` | Builds the real `DlssNr_Presets.cpp` against stand-ins whose declarations are copied from `Config.h` (`tests/nr_presets/`); it fails when they drift. Checks the text round trip of every type, unreadable values, the key list (session keys and unported keys absent, `Pass30Preset` present), the name rules, and save / list / read / load / rename / delete in a temp folder. Needs the `external/simpleini` submodule. | Passes. Fails 4 checks with upstream's passes-2-and-3 preset save put back. |
| `tests/nr_calibrate_wiring_unit.cpp` | Where Tick and Composed run, `OwnNrEnabled`, the re-apply refusal, the settings restore, the capture hand-over next to the fork's submission tracking, the project entries. | Passes. Fails 12 checks on the sources before the host. |
| `tests/nr_presets_menu_unit.cpp` | The section's place, the shared edit pass, controls disabled while calibrating, rule §10. | Passes. |

Also:
- Upstream's D3D12 frame capture test (`tests/nr_calibrate/`, MSVC + WARP) was added to
  `tests/run_nr_prerelease.ps1`. It needs Windows and was **not** run here.
- These still pass: `menu_width_unit`, `nr_model_preset_menu_unit`, `nr_model_preset_unit`, `nr_ini_keys_unit`,
  `nr_halo_dx12_unit`, `nr_motion_scale_unit`, `nr_finished_picture_gate_unit`, `nr_driver_gate_unit`,
  `nr_game_native_unit`, `nr_format_bouncing_unit`, `nr_memory_release_unit`, `nr_reapply_unit`.

## In-Game Check (presets and calibrator confirmed on pre1; early stop on pre2; progress and stop on pre3)
Any DX12 game with OptiScaler's NR. The steps are under DLSS Neural Rendering → "NR presets and calibration".

1. **Save a preset.** Type a name and click "Save as new preset".
   - Expected: a file `nr-presets\<name>.ini` beside OptiScaler.
   - Expected: the file has no `Enabled`, `HoldFrame` or `Compare` key.
2. **Load it back.** Change a slider (e.g. Intensity), then click Load.
   - Expected: the slider goes back to the saved value.
   - Expected: NR stays on, and Hold frame is unchanged.
3. **Rename and delete.** Rename the preset, then delete it.
   - Expected: the list follows, and a rename onto an existing name is refused.
4. **Calibrate.** Save two presets that differ in Intensity / Local structure. Load the first. Pick the second
   under "Preset to match", with Edit pass = pass 1, and click Calibrate.
   - Expected: about a minute of changing pictures.
   - Expected: then the log line `NR calibration: Calibrated pass 1 to "<name>" ... likeness X dB before, Y dB
     after`, with Y higher than X.
   - Expected: the sliders keep the new values, and Hold frame is back as it was.
5. **Cancel.** Start a calibration again and click "Cancel calibration".
   - Expected: `Calibration cancelled: the settings are as they were.`, and the sliders as they were before.
6. **Optional, skin.** The same as step 4 with "Enable skin settings optimisation" ticked.
   - Expected: "Separate skin / environment controls" is switched on and the skin sliders move.
