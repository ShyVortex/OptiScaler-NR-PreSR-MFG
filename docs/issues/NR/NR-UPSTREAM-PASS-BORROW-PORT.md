# Neural Rendering: pass borrowing (upstream port, step 5)

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.9-1-cachyos-eac`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 620.85.02 (checked 2026-12-18 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Upstream commits** (wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass):
  - `4016cd4b` (2026-11-17): the module, keys, menu and D3D12 wiring;
  - `d3299ce5`: retired snapshot buffers freed through a GPU lifetime tracker;
  - `b7297295`, `b2552f62`: hooks for upstream's own NR host (standalone `DriverQueryInterface`, native plans).
  The module is identical on `codex/release-v0.10.2` and `codex/release-v0.10.3`.
- **Branch**: `merge-upstream`, v0.10.16-pre1
- **Status**: ported. MSVC build passes (run 50267341095), and upstream's smoke test passes on a Windows runner
  (run 50268263338). Not yet checked in game.

## Goal
This is step 5 of the port of upstream's NR work up to v0.10.2. Earlier steps:
- Step 1 (small fixes): [PR #49](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/49).
- Step 2 (Re-apply): [PR #53](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/53).
- Step 3 (presets and calibrator): [PR #59](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/59).
- Step 4 (independent resolution per pass): [PR #61](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/61).

Pass 2 and later passes recompute network blocks that pass 1 already computed at the same size. With borrowing, a
later pass still runs the model but takes part of it from the frame's first evaluation:
- **Borrow pass 1's transformer**: the ViT blocks between the two repacks.
- **Borrow everything at 1/x size and below** (x = 2, 4, 8, 16 or 32): every block at that fraction of the frame size
  and smaller.

Upstream's figures (RTX 5090, 4K, Model A, median PSNR against two real passes; one pass alone is 32.1 dB):

| Choice | Pass 2 GPU cost (of a full pass) | Quality |
|---|---|---|
| Transformer | about 95% | 43.6 dB |
| 1/32 and below | 79% | 43.1 dB |
| 1/16 and below | 73% | 42.1 dB |
| 1/8 and below | 56% | 40.7 dB |
| 1/4 and below | about 25% | 40.7 dB |
| 1/2 and below | about 25% | 40.0 dB |

Upstream also notes that with the default pass profile (later passes at local tone 0) the deeper borrows repeat pass
1's lighting change and can score below one pass; the transformer and 1/32 borrows stay close to two real passes.

## Validity Assessment
- This is a feature port, not a defect fix. It adds no model weights and changes nothing in NGX feature creation.
- Audit of the fork's history and `docs/issues/NR/`: borrowing was never attempted before. Steps 2–4 deferred it, and
  presets left its keys out on purpose. Nothing here repeats a failed approach.
- **Nothing changes until a pass asks for it.** With every Borrow key at `auto`, `BeginFrame` is never called, and the
  wrappers pass every launch straight to the original function.

### How it works
The module wraps four NvAPI entry points the NR runtime launches its CUDA kernels through: `CreateCuFunction`,
`DestroyCuFunction`, `DestroyCuModule` and `LaunchCuKernelChain`.
- The first evaluation of a frame runs unchanged and is recorded as the template.
- After the producer kernel of a cut a later pass will borrow, the module copies the handoff tensor into its own
  snapshot buffer.
- A borrowing evaluation checks every launch against the template. It skips the cut's launches (returning `NVAPI_OK`
  without launching), and copies the snapshot into its own consumer input before the consumer launch.
- Anything unexpected **before** skipping starts leaves the evaluation unchanged. Anything unexpected **after**
  skipping started drops that evaluation's remaining launches and latches borrowing off until `Reset()`. A chained
  kernel must never wait on counters a skipped kernel would have published.

### Which runtimes it covers
Borrowing engages only on `nvngx_dlssnr.dll` builds whose kernel sequences upstream recorded and checked. They are
matched by exact SHA-256:

| Runtime | SHA-256 (start) | Variants |
|---|---|---|
| 310.8 | `e16bcf15…` | Model A, Default layout |
| 310.9.16 | `2bc19bc0…` | Models A and B, Default and Cinematic layouts |
| 310.9.16, fork alias | `cdfa6c1e…` | Same as `2bc19bc0…` (see "First result" below) |

Files found on the maintainer's machine on 2026-12-18:
- `OptiScaler/streamline/nvngx_dlssnr.dll` beside Metro 2033 Redux and Red Dead Redemption 2 (310.9.16, `2bc19bc0…`):
  **audited**.
- The game-root copies in Metro 2033 Redux and Red Dead Redemption 2 (310.9.16, `cdfa6c1e…`, a different build):
  **not audited**.
- `OptiScaler/streamline/nvngx_dlssnr.dll` beside RE Requiem (310.8, `e67dee20…`): **not audited**.

`DlssNr::CompatibilityRuntime::CandidatePaths` tries OptiScaler's own folder and the game folder before the Streamline
folders. So in Metro on Linux, OptiScaler's own NR loads the unaudited game-root copy, and the status reads
`Off: runtime not audited`. The in-game check below needs the audited file first.

### Fork interactions upstream does not have
1. **The Linux CuModule bridge (rule §4).** dxvk-nvapi has no CuModule functions, so on vkd3d-proton they come from
   `NvApiCuModuleBridge::TryResolveInterface`. That returns before upstream's wrap point. Without a change, borrowing
   would always read `Off: hook not installed` on Linux. The fork wraps the bridge's functions too (decided
   2026-12-18).
2. **The External FG branch.** The fork's `hkNvAPI_QueryInterface` returns early in External FG mode, but NR still runs
   there. Both branches wrap.
3. **One process-wide hook.** DLSS SR, DLSS-G and the game's own NR launch through the same functions. The wrappers
   pass a launch through unless the calling thread was armed by `BeginEvaluation` (thread-local `tArmed`).
   `CreateCuFunction` records the name and creating module of every function (one map insert); the runtime gate uses
   the creating module.
4. **Independent resolution (step 4).** Borrowing needs every pass at the same size. The fork's independent chain
   returns before the shared loop, and a nested stage runs a one-pass profile. `BorrowBlockedByPassResolution` names the
   rule for the run and the menu.

## What Was Ported
1. **Module** (`63d03fa0`):
   - `OptiScaler/dlssnr/NrPassBorrow.{h,cpp}`, `NrPassBorrowCopy.{h,hlsl}`, `NrPassBorrowTables.h` (generated) and
     `NrPassBorrowTest.h` (test seam), all in their final upstream form.
   - `tools/make_pass_borrow_tables.py`, kept for provenance; its traces are not in either repository.
   - Built without the precompiled header, as upstream does. UTF-8 BOM added and clang-format 23 applied (upstream
     uses 20), so a regenerated table header needs `clang-format -i`.
2. **NvAPI wiring** (`0f4940f9`): `hkNvAPI_QueryInterface` passes the four entry points to `NrPassBorrow::WrapInterface`
   at four points: the bridge's function and the driver's in both the normal and the External FG branch. Every other
   ID comes back unchanged and a missing function stays missing. The bridge's ID test, gates and the
   `LinuxCuModuleBridge` kill switch run first, unchanged. `Hook()` routes the module's log with the prefix
   `DLSS-NR pass borrow:`.
3. **Keys and profiles** (`fdc248c3`):
   - `[DlssNr] Pass{N}BorrowTransformer`, `Pass{N}BorrowBelow` and `Pass{N}BorrowLevel` (N = 2..30, level 2/4/8/16/32,
     default 32; other values use the nearest), documented in `OptiScaler.ini` after `Pass3Reapply`.
   - `Profiles::PassBorrow` / `BorrowChoice` as upstream: re-apply wins over both boxes, BorrowBelow wins over
     BorrowTransformer, and pass 1 never borrows. Also `PassBorrows` and `BorrowBlockedByPassResolution`.
4. **D3D12 run** (`3f01c7cc`), hunk by hunk:
   - One cut per model evaluation; re-applying passes are not counted, and the first evaluation is the template. A
     change of cuts resets the template (`State::borrowCuts`).
   - Armed only by the owner on the shared chain (`!passConfig`, no independent resolution).
   - `BeginEvaluation` / `EndEvaluation` around each model `Run`, and `EndFrame` after the loop.
   - A `Dropped` outcome keeps the previous pass's answer and resets every history next frame (`clampFailed`).
   - Retired snapshot buffers go to the fork's `GpuLifetime` and are freed once the GPU has finished (`d3299ce5`).
   - `PrepareRunModels` resets the template when a pass gets a new feature.
5. **Menu** (`94356408`): a "Pass borrowing" node for each later pass that runs a model, next to "Resolution and
   upscaling". It is disabled, with the reason, on native Vulkan and with independent resolution, and shows the
   module status, wrapped (rule §10).
6. **Presets** (`84341409`): the three keys are saved and loaded for passes 2..30. Older presets load with no pass
   borrowing.
7. **Smoke test on CI** (`b48b6dad`): upstream's `nr_pass_borrow_smoke.cpp` and its runner in `tests/`, plus
   `.github/workflows/nr_pass_borrow_smoke.yml` (windows-latest, checkout@v6, only `external/nvapi`).

### Status texts
The "Pass borrowing" node shows `NrPassBorrow::Status`. Common values:
- `Borrowing: <cuts> (<model>, <runtime>)`: borrowing is engaged.
- `Waiting for a borrowing frame`: no frame has asked to borrow yet.
- `Off: hook not installed`: the NR runtime's kernel functions never went through OptiScaler's NvAPI hook (for
  example, NR loaded before the hook was in place).
- `Off: runtime not audited` / `Off: checking runtime`: the NR runtime's hash is not on the list / is being hashed.
- `Off: pass sizes differ`, `Off: no snapshot of <cut>`, `Off: unrecognised NR kernel sequence`: this frame runs the
  whole model.
- `Off after failure: <reason>`: an evaluation was dropped mid-way. Borrowing stays off until the cuts change or a
  feature is recreated.

### Log lines
- `DLSS-NR pass borrowing: <status>`: logged whenever the status changes.
- `DLSS-NR pass borrow: ...`: the module's own messages (refusals, drops).
- `pass borrowing failed mid-evaluation; using the previous pass's answer`: a dropped evaluation, shown once.

### Not ported
- Upstream's "Later-pass shortcuts" menu group, which moves re-apply and borrowing under the pass slider. It waits for
  the menu redesign batch.
- The NVFP4 / INT8 models, the native NR host and its `includesNativePlan` path (stays `false`), and the model
  comparison hunks. These are part of the host-and-weights decision.
- Upstream's standalone `NrCapture` / `BorrowCheck` tools.

## Fork Invariants Left Unchanged (rule §6)
- The re-apply rules of step 2, the preset and calibrator rules of step 3 and the independent chain of step 4.
- The `altSurfaces` swap on format bouncing; the denoise-first `evaluatedModel` report.
- Rule §4: the CuModule bridge's gates, kill switch and ID test; `TryResolveInterface` still returns `nullptr` at once
  for any other ID.

## Test Verification
New tests (the g++ line for each is in its header):
- `tests/nr_pass_borrow_tables_unit.cpp` (6): allowlist, kernel lists, cut ranges and parameter offsets, cut nesting,
  `ChooseCut` levels read from the source, Cut numbering.
- `tests/nr_pass_borrow_nvapi_wiring_unit.cpp` (5): four wrap points, rule §4 order, module IDs equal the bridge's.
- `tests/nr_pass_borrow_profiles_unit.cpp` (6): keys, re-apply precedence, independent resolution, `ApplyPassConfig`,
  Config / INI wiring.
- `tests/nr_pass_borrow_run_wiring_unit.cpp` (7): owner-only arming, evaluation bracketing, Dropped handling, retired
  buffers, template reset on a new feature.
- `tests/nr_pass_borrow_menu_unit.cpp` (5): node placement, disabled reasons, level mapping, wrapped status.
- `tests/nr_pass_borrow_smoke.cpp` (upstream, MSVC + WARP on CI): wrappers, every variant and cut, refusals and drops,
  the real D3D12 handoff copy with the debug layer, `TakeRetired`.

Extended tests:
- `tests/nr_presets_unit.cpp`: 20 captured values (was 18); the borrow keys are read back.
- `tests/nr_reapply_unit.cpp` test 11: no borrow control inside the re-apply block (it used to assert that borrowing
  was absent).

All 40 `tests/nr_*_unit.cpp` pass, and the NvAPI tests (`nvapi_cumodule_bridge_unit`, `nvapi_header_order_unit`,
`nvapi_arch_caller_unit`, `linux_flipconfig_policy_unit`, `dlssg_preset_drs_unit`) still pass.

## In-Game Check (Linux and Windows done)
Setup: two NR passes on a D3D12 game, and an audited runtime that can create NR on the GPU (see the first result
below: on Ampere the audited 310.9.16 build cannot). Check the hash of the file named in the log.

1. **No regression with all Borrow keys at `auto`:** NR looks and costs the same as on v0.10.15. No
   `DLSS-NR pass borrowing` line in the log.
2. **Borrowing engages:** tick "Borrow everything at 1/x size and below" at 1/8 on pass 2.
   - Expected: the status reads `Borrowing: ... (A, 310.9.16)` (or B), the log has the same line, and the NR GPU time
     drops.
   - Then 1/32 and the transformer box.
3. **Unaudited runtime:** with the game-root copy back, the status reads `Off: runtime not audited` and NR still runs.
4. **Re-apply and independent resolution:** a re-applying pass has no "Pass borrowing" node; with independent
   resolution on any pass, the node is disabled with its reason.
5. **Presets:** save a preset with borrowing, change it, then load the preset.
6. **No side effects:** DLSS SR and DLSS-G (if the game has them) behave as on v0.10.15.
7. **Windows** (The Last of Us Part II): steps 1 and 2 with the runtime the game loads.

### First result: Metro 2033 Redux on Linux, v0.10.16-pre1 (2026-12-19)
Environment: CachyOS, kernel 7.3.9-1-cachyos-eac, NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere), driver 620.85.02.

1. **With the game-root runtime (`cdfa6c1e…`):** the menu showed "Waiting for a borrowing frame..." and never changed.
   - The log has `NrPassBorrow: runtime not audited for pass borrowing, SHA-256 cdfa6c1e…` (from `CreateCuFunction`).
   - It has no `DLSS-NR pass borrowing:` line, so the run never armed borrowing. NR ran 2 passes for only 6 s
     (`model passes: configured 2` at 16:08:19, back to 1 at 16:08:25), and no Borrow key was saved. Borrowing was set on
     pass 2 while Passes was 1.
   - Menu defect: the status kept the initial runtime text, which reads as if borrowing were about to start. Fixed:
     the node now says `Pass N does not run: Passes is M. ...` or `Pass N borrows nothing: tick a box above.`
     (`NrPassBorrowMenuText.h`, `tests/nr_pass_borrow_menu_unit.cpp` test 6).
2. **With the audited runtime (`2bc19bc0…`, copied from `OptiScaler/streamline/` into the game folder):** NR is never
   created. The runtime's own `CreateFeature(18)` returns `0xBAD00001` on every try (the driver path first returns
   `0xBAD0000B`). The game-root build creates NR on the same machine. Upstream recorded `2bc19bc0…` on an RTX 5090
   (`standalone/NrCapture/MODEL-B-ANALYSIS.md`, the RTX Encore download). That build does not create NR on Ampere here,
   so it cannot be used to test borrowing on RTX 30.
   - Both builds have the same 295 NR kernel name strings (`cc_vit`, `_16h_`, ... `_1h_32`).
   - At run time the template is matched launch by launch (kernel id and parameter size) against upstream's tables. The
     hash is a second gate on top of that.
   - Restore the game-root `nvngx_dlssnr.dll` after this test: the game's own NR loads it too.
3. **Follow-up (Task 10, the user's choice):** `cdfa6c1e…` is accepted as a 310.9.16 alias
   (`NrPassBorrowAliases.h`, fork-owned; the generated `NrPassBorrowTables.h` is untouched). Every launch is still
   matched against the audited tables before anything is skipped, so a build whose kernels differ runs unchanged. The log
   reads `runtime 310.9.16 build cdfa6c1e… accepted for pass borrowing (...)`. Test: `tests/nr_pass_borrow_alias_unit.cpp`.
   The in-game check above now runs with the game-root runtime; the `2bc19bc0…` copy is not needed.

### Second result: Metro 2033 Redux on Linux, 3aedb856 (2026-12-19): borrowing works
Same environment as above, game-folder runtime `cdfa6c1e…` restored.
- Log: `runtime 310.9.16 build cdfa6c1e… accepted for pass borrowing (...)`, then with 2 passes
  `DLSS-NR pass borrowing: Borrowing: transformer (Model B, 310.9.16)`, `1/32 and below`, `1/16 and below`,
  `1/8 and below`, `1/4 and below`, `1/2 and below`. No `Off after failure` and no dropped evaluation.
- The maintainer saw a real performance gain, and the menu status fix (Task 9) in game.
- Open: Model A, and the other in-game steps (presets, independent resolution, re-apply).

### Third result: The Last of Us Part II on Windows, 3aedb856 (2026-12-19): borrowing works
NVIDIA GeForce RTX 3080 Ti Laptop GPU, Windows 11 (from the game's `OptiScaler.log`).
- The game ships the same 310.9.16 build as Metro (`cdfa6c1e…`, 276,162,560 bytes), and it was accepted as the alias.
- With 2 passes: `Borrowing: transformer (Model B, 310.9.16)`, then `1/32`, `1/16`, `1/8`, `1/4` and `1/2 and below`. No
  `Off after failure` and no dropped evaluation. Confirmed by the maintainer.

