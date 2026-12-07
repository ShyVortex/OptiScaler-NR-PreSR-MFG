# Neural Rendering: "Re-apply previous change" for later passes (upstream port, step 2)

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-06 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Upstream commit**: `4016cd4b` (wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, 2026-11-17, on
  `codex/release-v0.10.2`); `fbe0009f` (v0.10.2) only batches the barriers around the dispatch.
- **Branch**: `merge-upstream`, v0.10.9-pre1
- **Status**: ported; unit tests pass; verified in game on DX12 (The Last of Us Part II, Windows, v0.10.9-pre1).

## Goal
Step 2 of the port of upstream's NR work up to v0.10.2 (step 1, the small fixes, merged through
[PR #49](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/49)).

With two or more NR passes, each later pass runs the whole model again. Upstream's re-apply lets a later pass skip
the model and repeat the change of the last pass that ran it. A run of `r` re-applying passes is one dispatch:

```
out = saturate(out_m + r * ReapplyGain * (out_m - in_m))      alpha from out_m
```

`in_m` and `out_m` are the last model pass's input and answer. Because each channel's change keeps its sign, one
dispatch equals `r` single re-applies.

Upstream's measurements (Model A, 4K, median PSNR against two real passes; higher is closer):

| Second pass | PSNR | GPU cost of pass 2 |
|---|---|---|
| none (one pass) | 32.1 dB | 0 |
| re-apply, gain 1 | 39.2 dB | about 4% of a model pass |
| re-apply, gain 0.81 (default) | 41.5 dB | about 4% of a model pass |

These are upstream's numbers. They were not re-measured here.

## Validity Assessment
- A feature port, not a defect. Re-apply uses no model weights and creates no NGX feature, so it carries none of
  the weight and licensing questions of upstream's custom host.
- Upstream's commit also brings NVFP4 models, pass borrowing (`NrPassBorrow`, which intercepts the NR runtime's
  CUDA kernel launches) and changes to the independent per-pass resolution chain (`b16dc70b`). The fork has none of
  these, and they are **not** part of this port. Only the shared-chain re-apply hunks are taken.
- The fork's `DlssNrConstants` begins with `Mode, WhitePoint, Width, Height`, which is the shader's cbuffer
  (`gMode, gGain, gWidth, gHeight`). `WhitePoint` carries the run's total gain.

## What Was Ported

| Part | Files | Notes |
|---|---|---|
| Config | `Config.h/.cpp`, `OptiScaler.ini` | `Pass2Reapply`..`Pass30Reapply` (default false), `ReapplyGain` (default 0.81). |
| Helpers | `dlssnr/PassProfiles.h` | `PassReapplies` (never pass 1), `ReapplyGain` (clamped 0..2, non-finite gives 0.81), `ReapplyRun`. |
| Shader | `shaders/dlssnr/precompile/dlssnr_reapply*` | Upstream's source and blobs. Rebuilt with the bundled dxc 1.9 under Wine: the DXIL, the SPIR-V and both headers are byte-identical. |
| Mode | `DlssNr_Common.h` | `DlssNrMode_Reapply = 131`. |
| DX12 | `DlssNr_Dx12.cpp/.h`, `_Models.cpp`, `_Run.cpp`, `_State.h` | Own PSO, built on first use. No feature for a re-applying pass. One dispatch per run into the other ping-pong texture. |
| Vulkan | `DlssNr_Vk.cpp/.h`, `DlssNrFeature_Vk*.cpp/.h` | Own pipeline. 48 constant slots per frame (was 16). Toggling re-apply goes through the existing drained rebuild. |
| Menu | `dlssnr/DlssNr_MenuControls.cpp` | Per-pass editor, passes 2+: "Re-apply previous change", "Re-apply gain" (while ticked); that pass's model controls are greyed. |

### Pass chain rules (DX12 and Vulkan)
- A re-applying pass counts as ready: it needs no feature.
- On DX12 its feature, if it had one, is retired from pass 2 on (`RetryAfterFailure`, GPU-safe).
  `TuningMatchesFeature` skips it, so ticking re-apply rebuilds no model pass.
- The between-pass clamp runs only before a model pass. After a model pass that is followed by a re-apply, the
  input and answer stay as they were, because the re-apply reads them.
- The clamp's cached descriptor slot is chosen by the answer texture, not by pass parity. Re-applied passes break
  the old alternation.

### Log lines
- DX12: `DLSS-NR model passes: configured N, effective M (R re-applied, gain G)`.
- Vulkan: `DLSS-NR Vulkan model passes: configured N, R re-applied (gain G)`.
- A failed dispatch logs once: `DLSS-NR did not run: the re-apply dispatch failed; using the last model answer`
  (DX12) or `DLSS-NR Vulkan: the re-apply dispatch failed; using the last model answer`.

## Fork Invariants Left Unchanged (rule §6)
- `altSurfaces` format-bouncing cache and `ReleaseSurfacesIfFormatChanged`.
- The contextual post-SR driver error and the "Switch to Pre-SR" button.
- Halo suppression's reuse of `passClamp` after the chain, MatchGuides / RenderMotionScale.
- The Windows `FAIL_OutOfDate` gate, game-native NR, and the memory release when NR is off.

## Test Verification
- `tests/nr_reapply_unit.cpp` (11 tests; g++ line in its header, stub Config in `tests/nr_reapply/`):
  1. `PassReapplies`.
  2. `ReapplyGain` clamping.
  3. `ReapplyRun`.
  4. Config read/save wiring.
  5. INI entries.
  6. Shader formula and cbuffer layout.
  7. DX12 / Vulkan pipelines.
  8. DX12 model preparation.
  9. DX12 pass loop.
  10. Vulkan chain.
  11. Menu.

  Each task's checks were run against the sources before it and failed.
- Still passing: `nr_ini_keys_unit`, `nr_halo_dx12_unit`, `nr_motion_scale_unit`, `nr_finished_picture_gate_unit`,
  `nr_driver_gate_unit`, `nr_game_native_unit`, `nr_model_preset_menu_unit`, `menu_width_unit`.

## In-Game Check
The Last of Us Part II on Windows (maintainer's machine), v0.10.9-pre1 (`50dd6aa`), DX12, Pre-SR at 1512x848 to
2560x1440, direct compatibility runtime.

1. Model passes = 2, pass 2 set to "Re-apply previous change": **confirmed**.
   - The log switched from `configured 2, effective 2 (0 re-applied, gain 0.810)` to `(1 re-applied, gain 0.810)`,
     three times in the session.
   - Ticking it created no NGX feature (no `feature created` line), as intended.
   - Performance rose clearly and the picture looked close to one model pass (maintainer's report).
2. "Re-apply gain" between 0 and 2: not reported separately; the session stayed at the default 0.81.
3. Unticking it: **confirmed**. Each time the log has `DLSS-NR: feature created at 1512x848` (pass 2's model built
   again), then `0 re-applied`.
   - In that same frame the log has `PrepareDlssNrInput DLSS-NR pre-SR input dispatch failed in pipeline` once or
     twice, and OptiScaler falls back to the original colour for that frame. It follows every NR model creation in
     this session, including the first one at startup and the switch from 1 to 2 passes, so it is not caused by
     re-apply.
4. Vulkan: not tested (no native Vulkan game at hand). Covered by the unit tests only.
