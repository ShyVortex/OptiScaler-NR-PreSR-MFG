# Neural Rendering: independent resolution per pass (upstream port, step 4)

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.8-1-cachyos-eac`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 620.85.02 (checked 2026-12-14 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Upstream commit**: `b16dc70b` (wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass, 2026-11-06), plus these hunks:
  - the independent-chain re-apply hunks of `4016cd4b`;
  - the calibrator guards of `e468b65d`;
  - the preset keys of `e468b65d`.
- **Branch**: `merge-upstream`, v0.10.12-pre1
- **Status**: ported; MSVC build passes (runs 49247186551 and 49248674363). The D3D12 chain is confirmed in game on
  pre1, on Linux (Metro 2033 Redux, through the D3D12 bridge) and on Windows (The Last of Us Part II). Native Vulkan is
  covered by unit tests only.

## Goal
This is step 4 of the port of upstream's NR work up to v0.10.2. Earlier steps:
- Step 1 (small fixes) merged through [PR #49](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/49).
- Step 2 (Re-apply) merged through [PR #53](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/53).
- Step 3 (presets and calibrator) merged through
  [PR #59](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/59).

Until now every NR pass ran at the same model resolution, with the same enlargement and peripheral compression. With
this step, pass 2 and later passes can have their own:
- model resolution;
- downscaler;
- enlargement;
- private upscaler;
- peripheral-compression layout.

A pass with its own size is an **independent pass**:
- Each pass reconstructs the full input size before the next pass reads it.
- The owner encodes the frame once. It clamps between passes and resolves once with all composition controls.

Example: pass 1 at 50% with matched residual enlargement, then pass 2 at 100%.

## Validity Assessment
- This is a feature port, not a defect fix. It adds no model weights and makes no change to how NGX features are
  created.
- Nothing changes unless a later pass sets one of the new keys:
  - With all keys absent (`auto`), every pass inherits pass 1.
  - `HasPassResolutionOverrides` is then false, and the D3D12 and Vulkan chains run exactly as before.
- A re-applying pass (step 2) runs no model, so it has no size of its own. Its resolution keys are ignored, and they
  never make the chain independent.

## What Was Ported
1. **Keys and profile helpers** (`c4f6666d`):
   - Keys: `[DlssNr] Pass{N}WorkingScale`, `ScalingDownscaler`, `Transfer`, `PrivateUpscaler`, `SpatialCompression`
     and `Spatial{CenterX,CenterY,WorkX,WorkY,OffsetX,OffsetY,ShiftX,ShiftY}`, for N = 2..30. They are documented in
     OptiScaler.ini after `ReapplyGain`.
   - `DlssNr::Profiles` (`PassProfiles.h`): `ResolutionSettings`, `HasPassResolutionOverride(s)`,
     `PassResolutionSettings`, `Set/ClearPassResolutionSettings` and `ApplyPassConfig`.
2. **Raw-residual shader** (`78c7db94`):
   - `dlssnr_raw_residual` (`DlssNrMode_RawResidual = 130`, next to `DlssNrMode_Reapply = 131`) gives a stage its
     matched-residual reconstruction without the public codec's final composition.
   - Upstream's `.cso` / `.spv` were rebuilt with the bundled `dxc.exe` under Wine and came out byte-identical.
3. **D3D12 chain** (`5cf9efa5`):
   - `DlssNr_Dx12::DispatchConfigured(..., profile)` runs a nested `DlssNr_Dx12` stage on a one-pass profile.
     `passConfig` / `RunConfig()` replace the global config inside a stage.
   - The owner runs "codec only" at full size without spatial packing: it encodes the RGBA16F proxy and the native
     copy.
   - `RunIndependentPasses` runs the stages, clamps between them, applies halo suppression and resolves once.
4. **Vulkan chain** (`04a48104`):
   - `ModelVk::Impl::IndependentPass` holds the stage's own shader, model, output image, settings and resolution.
   - `PrepareIndependent` drains the device (`vkDeviceWaitIdle`) before it rebuilds the chain.
   - `EvaluateIndependent` runs the stages and resolves once.
   - DLSS enlargement below full scale needs D3D12, so it is refused with the pass named.
5. **Menu** (`098c9bcb`): the Model section has a "Resolution and upscaling" node for the selected pass.
   - Pass 1 edits the global settings, which later passes inherit.
   - Pass 2+ has the checkbox "Independent resolution and upscaling":
     - On, it copies the inherited values into the pass's own keys.
     - Off, it clears them and shows what the pass inherits.
   - The upscaler enlargements are renamed "Matched residual + private upscaler" and "Lighting + colour + private
     upscaler". With either one selected, a "Private upscaler" combo appears.
6. **Presets** (`abc47b69`): saved NR presets hold the 13 per-pass resolution keys. A preset saved before this step
   has none of them, so it loads with every pass on pass 1's sizing.

### Pass chain rules (D3D12 and Vulkan)
- **Re-applying passes:**
  - A re-applying pass has no stage.
  - A run of `r` re-applying passes is one `DlssNrMode_Reapply` dispatch with gain `r × ReapplyGain`. It reads the
    last model stage's input and answer.
  - The clamp before a model pass uses the last model stage's proxy.
  - A model pass is not clamped when a re-apply follows it.
- **When the chain is rebuilt:**
  - Toggling re-apply on a pass, or changing a pass's resolution or model settings, rebuilds the chain.
  - Moving the gain does not.
- **NGX features:** stages never share one. If NGX hands one stage another stage's feature, the stage fails with
  "the NVIDIA NGX driver reused a feature for independent NR passes".
- **Calibrator:** only the owner runs it (`Tick` / `Composed` under `!passConfig`). Stages never take the capture
  trigger or publish status.

### Status texts
- D3D12:
  - `Pass N: <reason>` when a stage fails;
  - "Independent pass reconstruction could not complete" when the chain does not finish.
- Vulkan:
  - `Pass N: DLSS enlargement requires the DX12 processing path.`;
  - `Pass N: re-apply failed`;
  - `Pass N: proxy clamp failed`;
  - "Could not allocate Vulkan pass N." and the composition / halo dispatch failures.

### Log lines
- D3D12: `DLSS-NR independent passes: configured N, R re-applied (gain G)`.
- Vulkan: the independent chain adds no log line. Its failures show in the NR status (above).

### Adapted to the fork
- **D3D12:**
  - The `altSurfaces` cache (FF7 Rebirth, rule §6) is keyed by model, native **and proxy** format. A format change
    still never retries a model.
  - The status shows `hasReason` first, then the stage status, then the enlargement status.
  - `evaluatedModel` is reported for denoise-first.
  - Stages register in `nrOwners` and retire through `RetireNeuralRendering` / `CollectRetiredNrOwners`.
- **Vulkan:** the fork's shared-chain re-apply (one dispatch per run, clamp slot chosen by the answer image, sentinel
  built profile) is kept. The descriptor ring stays at 48 slots per frame (rule §6).
- **Menu:**
  - A re-applying pass shows no resolution node.
  - The "Inherits pass 1" line wraps, so it cannot widen the auto-resizing menu (rule §10).
  - The private-upscaler combo uses the fork's names and clamp. Pass 1 shares the `PrivateUpscaler` key with the
    "Private NR upscaler" combo.

### Not ported
- Pass borrowing (`Pass{N}Borrow*`): ported in step 5 (`NR-UPSTREAM-PASS-BORROW-PORT.md`), which also makes
  presets save the Borrow keys. The NVFP4 models: a later step.
- Upstream's standalone `NrCapture` tool and its PowerShell smoke tests: the fork does not carry `standalone/`.

## Fork Invariants Left Unchanged (rule §6)
- Pre-SR default, skip reporting, buffer fallbacks and the contextual post-SR driver error.
- The `altSurfaces` swap on format bouncing. `ReleaseSurfacesIfFormatChanged` never calls `RetryAfterFailure`.
- Halo suppression, stale-history rejection and MatchGuides on D3D12.
- The re-apply rules of step 2, and the preset and calibrator rules of step 3 (owner only).
- The Windows `FAIL_OutOfDate` refusal and the game-native NR unlock.

## Test Verification
New tests (the g++ line for each is in its header):
- `tests/nr_pass_profiles_unit.cpp` (8 tests): keys, inheritance, re-applying passes, `ApplyPassConfig`.
- `tests/nr_raw_residual_unit.cpp` (5 tests): shader mode, bindings and pipelines.
- `tests/nr_independent_chain_unit.cpp` (8 tests): D3D12 wiring.
- `tests/nr_independent_chain_vk_unit.cpp` (8 tests): Vulkan wiring, drained rebuild, re-apply runs, 48 slots.
- `tests/nr_pass_resolution_menu_unit.cpp` (6 tests): menu.

Extended tests:
- `tests/nr_presets_unit.cpp`: the per-pass keys are captured and read back, and unset keys stay out.
- `tests/nr_format_bouncing_unit.cpp`: test 7 covers the proxy format key.
- `tests/nr_calibrate_wiring_unit.cpp`: the calibrator runs for the owner only.
- `tests/nr_halo_dx12_unit.cpp`: test 6 is scoped to `Run()`.

All 35 `tests/nr_*_unit.cpp` pass.

## In-Game Check (D3D12 confirmed on v0.10.12-pre1, 2026-12-16)
The maintainer ran the checks below in Metro 2033 Redux (CachyOS) and The Last of Us Part II (Windows) and reported
that everything works. Both logs show the chain:
- `DLSS-NR independent passes: configured 3, 0 re-applied (gain 0.810)`, then `DLSS-NR independent pass 2 start!` and
  `independent pass 3 start!`, with each stage creating its own model at its own size (for example 853x480 and
  1706x960 in Metro);
- `... configured 3, 1 re-applied` once pass 3 re-applies;
- `Pass N: waiting for model initialization` only while a stage's model is being created;
- no NR error in either log.

Neither game ran NR on native Vulkan (Metro on Linux uses the D3D12 bridge), so check 5 is still open.

Checklist:
1. **No regression with all keys at `auto`:** NR looks and costs the same as on v0.10.11. The log has no
   `independent passes` line.
2. **Independent pass on D3D12:**
   - Setup: two passes, pass 1 at 50% with "Matched residual", pass 2 with "Independent resolution and upscaling" at
     100%.
   - Expected: NR runs, the status names no pass, and turning the checkbox off goes back to the shared chain without
     a hitch.
3. **Re-apply inside the chain:** a third pass with "Re-apply previous change". On D3D12 the log line counts 1
   re-applied pass.
4. **Private upscaler on a pass** (D3D12): "Matched residual + private upscaler" on pass 2, with DLSS and then FSR 2.2.
5. **Vulkan** (a native Vulkan game, Linux):
   - Steps 2 and 3 work.
   - "+ private upscaler" below 100% on a pass shows `Pass N: DLSS enlargement requires the DX12 processing path.`
6. **Presets:** save a preset with an independent pass, change the pass, then load the preset. The pass's sizing comes
   back.
7. **Menu width (rule §10):** the menu does not widen when the node is open, at 1080p.
