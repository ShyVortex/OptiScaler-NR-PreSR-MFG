# NR Keeps Its Video Memory When Turned Off: DLSS-G Out of VRAM on 8 GB (MWII)

## 1. Overview & Environment

- **Issue**: [fork #44](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/issues/44), "DLSS-G (RHI preSR MFG)
  fails to resume after checkpoint reload in MWII when NR was active; Streamline reports eWarnOutOfVRAM".
- **Reporter's environment** (from the issue and its log):
  - Windows 11, NVIDIA GeForce RTX 3070 8 GB, driver 621.40.
  - Call of Duty: Modern Warfare II (2022) single player (`sp22-cod.exe`), 2560×1440, DLSS Quality (1968×1104).
  - OptiScaler 0.9.97-final (`412077e8`) as `dxgi.dll`. DLSS-G is OptiScaler's own (`FGInput=Upscaler`,
    `FGOutput=DLSSG`), served by the RTX 20/30 unlocker in internal mode (`AmpereMfgMode=Internal`, router SM86).
  - NR on: preset 2 (lightweight model), working scale 0.75 (1476×828), DLSS-NR 310.9.16 through the direct
    compatibility runtime.
- **Analysis environment** (verified by command): CachyOS, kernel 7.3.6-3-cachyos, NVIDIA GeForce RTX 3080 Ti
  Laptop GPU 16 GB, driver 580.196.07.

## 2. Reported Symptoms

After dying and reloading a checkpoint, frame generation stops and never comes back. The overlay shows FG as
active but off, and toggling it does not help. The log repeats
`CommitDlssgDispatchOptions Couldn't set DLSSG options, error: eWarnOutOfVRAM` every frame.

| Session | Result |
|---|---|
| FG only, NR never on | FG recovers after a reload |
| FG + NR | FG fails |
| FG only, NR on earlier in the session | FG still fails |

The reporter suspected a leak of Streamline's tagged-buffer copies.

## 3. Validity Assessment

- **No Streamline leak.** The figures in the reporter's excerpt (116, 132, 149, 165 MB for
  `nv.sl.common.clone.tagVolatile.*`) are sl.common's running total. Later in the same log the total goes back
  down to 99 and 66 MB and up again: the copies are freed and reallocated.
- **No reload trigger.** The first `eWarnOutOfVRAM` is at 19:01:20, about 12 s after DLSS and NR start, before
  the first reload (19:02:43).
- **Out of video memory.** Total use climbs from 6.15 to 7.42 GB in 0.25 GB steps between 19:01:09 and 19:01:22
  (the game streaming textures), over a Streamline budget of about 7.13 GB. DLSS-G itself needs about 490 MB; NR
  takes about 11 ms of GPU time per frame on top.
- OptiScaler sends DLSS-G `eOn` every frame. `CommitDlssgDispatchOptions` treats `eWarnOutOfVRAM` as a failure
  and skips the dispatch, so FG stays off while use stays over the budget. The overlay toggle frees nothing.
- **Cases 1 and 2 are a memory limit** of an 8 GB card at 1440p with NR and DLSS-G together. Workaround posted
  in the issue: lower MWII's VRAM Scale Target or texture quality, or use NR or FG but not both.
- **Case 3 is an OptiScaler gap.** With NR turned off (`DlssNr::OwnNrEnabled()` false), OptiScaler only skipped
  the NR work. `IFeature_Dx12::NeuralRendering` (the NGX feature-18 model and its textures) stayed allocated until
  the upscaler feature was released, so DLSS-G could not get back under the budget.

## 4. Prior Work Checked

- [DLSS Unlocked #66](https://github.com/ShyVortex/DLSS-Unlocked/issues/66)
  (`FG-PRAGMATA-DLSSG-OUT-OF-VRAM-ZERO-FRAMES.md`): turning the game's DLSS-G `eOn` + 0 frames into `eOff` failed
  (Streamline rejects 0 frames even for `eOff`). This fix does not touch DLSS-G options at all; it frees
  OptiScaler's own NR memory.
- `git log` shows no earlier attempt to release NR when it is turned off.
- Rule §6 NR invariants: the release reuses `RetireNeuralRendering` (no new teardown), the `altSurfaces` cache
  (FF7 Rebirth) leaves with the retired owner and nothing changes while NR is on, and the game's own NR
  (`GameNr`) is not touched.

## 5. Solution

OptiScaler's own NR frees its video memory automatically, with no new setting, when all of these hold
(`OptiScaler/dlssnr/DlssNr_MemoryRelease.h`):

1. NR is off and its owner exists.
2. It has been off for at least 3 s (`OffDelayMs`), so a quick hotkey A/B toggle never frees.
3. Memory is tight, either:
   - less than 1 GiB (`MinHeadroomBytes`) is left under the DXGI budget, or
   - DLSS-G returned `eWarnOutOfVRAM` in the last 10 s (`OutOfVramWindowMs`), from OptiScaler's own DLSS-G
     (`CommitDlssgDispatchOptions`) or the game's (`hkslDLSSGSetOptions`).
4. An unknown budget reading never frees on its own. The check runs at most once a second (`PollMs`).

Pieces:

- **Video memory reading** (`OptiScaler/dlssnr/DlssNr_VideoMemory.h/.cpp`): `QueryVideoMemoryInfo` on the local
  segment of the NR device's adapter, the same numbers Streamline compares. It uses the real dxgi export with
  adapter spoofing skipped (as `IdentifyGpu` does). Spoofing only rewrites adapter descriptions, never this query.
  The adapter is cached per LUID and never released at shutdown (loader lock).
- **Release** (`IFeature_Dx12::ReleaseIdleNeuralRendering`): called in `Evaluate` right after the lazy NR creation
  and before the input hold. It retires the owner through `RetireNeuralRendering`, which keeps it until its GPU
  recordings finish (`CollectRetiredNrOwners`). `Retire` clears NR's menu status, the same as a session where NR
  was never on. Turning NR back on recreates the owner on the next evaluation; the model creation took about
  1.4 s in the reporter's log.
- **Diagnostics**: `DLSS-NR video memory (before/after the NR model is created)` around model creation, and
  `DLSS-NR: freeing NR's video memory after … s off: <reason> (… MB used of a … MB budget)` on release.

Cards with room to spare keep NR's memory, so re-enabling stays instant there.

Scope: DX12 (`IFeature_Dx12`). Vulkan NR (`IFeature_Vk`, `IFeature_VkwDx12`) is unchanged.

What this does not fix: NR and DLSS-G running together on a card without memory for both. That remains the
workaround in section 3.

## 6. Verification

- `tests/nr_memory_release_unit.cpp` (15/15): the decision rule and timer, the headroom math with the reporter's
  numbers, the out-of-VRAM signal, and the wiring (both DLSS-G option paths, the DXGI probe, the model-creation
  logs, the release order in `Evaluate`, retire-only release).
- `tests/mfg_callers` (49/49, built with g++ from the extracted production functions): `eWarnOutOfVRAM` is noted
  and the accepted DLSS-G state is kept. `tests/mfg_options` gets a stub for the new helper.
- Unchanged and passing: `nr_game_native_unit`, `nr_format_bouncing_unit`, `nr_finished_picture_gate_unit`,
  `nr_epoch_external_fg_unit`, `nr_driver_gate_unit`, and the Streamline / DLSS-G source tests.
- **Keep path, in game** (maintainer, Lost Soul Aside on Windows, 16 GB card, 0.9.98-pre1 `62bbc54`): NR works as
  before. The model was created once at 1506×847 through the direct compatibility runtime: 8653 → 8985 MB used
  of a 15405 MB budget, so **NR's model took about 330 MB** and left about 6.4 GB of headroom. No "freeing" line
  and no new errors.
- **Free path, in game** (reporter, MWII on the RTX 3070 8 GB, preview build 0.9.98-pre1, 2026-12-01): NR's
  memory **is freed** when NR is turned off. FG still did not come back, even with NR off for more than 10 s, in
  game or in the pause menu.
  - Likely cause: MWII streams textures up to its own VRAM target and fills the freed space again (about 330 MB), so
    use stays over Streamline's budget. This is the exception noted above, not a failure of the release.
  - Lowering MWII's VRAM allocation from 90% to 85% fixed it: FG and NR both stay on after a death and checkpoint
    reload.
  - No log came with this result. The `freeing NR's video memory` line and its used/budget numbers were asked for
    in the issue.
- **Conclusion:** the release works as designed and stays in, because it helps games that do not refill freed memory.
  For MWII on 8 GB, the setting to use with NR and DLSS-G together is a VRAM allocation of 85% or lower.
