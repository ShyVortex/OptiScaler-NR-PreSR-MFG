# Neural Rendering: Finished-Picture NR Flickered Because It Ran on Only Some Frames (The Last of Us Part II)

- **Found while testing**: [fork #73](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/issues/73)
  ([resize document](NR-FINISHED-PICTURE-RESIZE-REFUSED.md)); a separate defect from the same commit.
- **Status**: fixed (`a8a9216c`), confirmed in game by the maintainer on v0.10.18-pre2 (2026-12-27)

## 1. Overview & Environment

**Test system** (maintainer, from the logs of 2026-12-27): Windows 11 (10.0.26300), NVIDIA GeForce RTX 3080 Ti Laptop
GPU, driver 621.47, HAGS on. The Last of Us Part II, DLSS 1512x848 to 2560x1440, SDR swapchain, no frame generation,
RTX 20/30 unlocker off. `[DlssNr] Enabled=true`, `FinishedPicture=true`, `RunBeforeSR=false`, one pass.

**Development system** (`uname -r`, `/etc/os-release`, `nvidia-smi`, 2026-12-27): SteamOS (Rolling), kernel
`7.4.0-5-cachyos-eac`, same GPU, driver 620.85.02.

## 2. Reported Symptoms

"The screen was constantly flickering", with the status "Waiting for producer command-list reset and completion; use
pre-SR if this persists". Same result on v0.10.17 and on v0.10.18-pre1, which has the resize fix.

| Measured in the log | v0.10.17 | v0.10.18-pre1 |
|---|---|---|
| Presents needed for the first 300 NR pictures | 992 | 989 |
| Status changes per second | 22.2 | 22.6 |
| Producer and composition on the same queue | yes | yes |

NR was applied to about 30 % of the frames. The unedited frames between them were the flicker.

## 3. Validity Assessment

A genuine OptiScaler defect. The configuration is supported, and the finished-picture gate for external frame
generation was not active.

## 4. Root Cause

`ApplyFinishedColor` skipped a captured slot unless `LateContext::Finished(slot)` was true. That needs two things:

- the game has reset or destroyed the command list that holds the captures;
- the GPU has finished every execution of that list.

At present time the current frame's list rarely meets either. The game rotates about 300 command lists and records DLSS
into the same one again 2 to 13 or more frames later. A capture older than one frame is dropped, so only lists that
happened to be reset quickly were used.

**Origin**: `9eb39f37` (fork only, first released in v0.9.33), the same commit as the resize defect. It guards against
the game executing the list again while NR reads the captured textures. Upstream relies on submission order instead.

## 5. Solution

- `DlssNr::ComposeInputReady` (`OptiScaler/dlssnr/DlssNr_FinishedReady.h`), used through `LateContext::ComposeReady`,
  accepts a slot when either:
  - the producer is closed and complete, as before; or
  - every execution so far went to the composing queue, with none pending or failed, and the slot's own last composition
    has finished.
- On one queue the captured writes run before the composition, and a later replay runs after it.
- `GpuLifetime::OnlySubmittedTo(queue)` answers the queue question under the tracker lock.
- The held picture ("Hold frame") uses the same rule.

**Must stay as it is**: slot reuse (`Acquire`) and teardown (`ReadyToDestroy`) need the closed producer, and a list that
ran on another queue keeps the strict rule and the "Waiting for producer" status.

**Accepted gap**: if a game replays the list on a *different* queue after NR submitted its composition, the inputs can
change while they are read. That can spoil one picture. It cannot touch freed memory, because slots are not reused or
released until the producer closes. Upstream has the same gap.

## 6. Performance

NR now runs on every frame. At the settings above it took about 34 ms, and the game ran at about 22 FPS instead of the
40 FPS measured with the defect. That is the real cost of the option, not a regression.

## 7. Verification

- `tests/nr_finished_compose_unit.cpp`: 8/8 pass. All 43 portable `nr_*_unit` tests pass.
- `tests/nr_cpu_submission_audit/StateSubmissionTests.cpp`: updated, **not run** (it needs MSVC).
- In game (The Last of Us Part II, Windows, v0.10.18-pre2): no flicker. The first 300 NR pictures took 300 presents,
  against 992 and 989 before. The status "Waiting for producer command-list reset" no longer appears in the log.
- If single frames miss NR in another game, look for "Waiting for the previous picture to finish.": it means all four
  slots were busy.

## 8. Known Limit: Lower In-Game Resolution

In the same run NR stopped when the game was set to 1080p on a 1440p screen. This is a separate, older limit.

- The game keeps its swapchain at 2560x1440, lets DLSS output 1920x1080, and stretches the picture itself.
- `ApplyFinishedColor` uses a captured frame only when the DLSS output and the presented picture have the same size. The
  check is from the original feature (`bc02e0d7`), so the skipped frames are not caused by either fix.
- The menu then says "Waiting for the upscaler to run.", which is wrong: the upscaler runs.
- Fixed in v0.10.18-pre3 and confirmed in game: [NR-FINISHED-PICTURE-LOWER-RESOLUTION.md](NR-FINISHED-PICTURE-LOWER-RESOLUTION.md).
- Workaround up to v0.10.18-pre2: turn off "Apply NR to the finished picture" at that resolution.
