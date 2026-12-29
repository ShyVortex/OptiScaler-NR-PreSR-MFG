# Neural Rendering: Finished-Picture NR Stopped at a Lower In-Game Resolution (The Last of Us Part II)

- **Found while testing**: [fork #73](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/issues/73)
  ([flicker document](NR-FINISHED-PICTURE-FLICKER.md), section 8)
- **Status**: implemented (`b952f26b`, `6006d5c4`, `02625611`), **confirmed in game** by the maintainer on 2026-12-28
  (v0.10.18-pre3, SDR)

## 1. Overview & Environment

**Test system** (maintainer, from the log of 2026-12-27, v0.10.18-pre2): Windows 11 (10.0.26300), NVIDIA GeForce RTX
3080 Ti Laptop GPU, driver 621.47, HAGS on. The Last of Us Part II, SDR, no frame generation. `[DlssNr] Enabled=true`,
`FinishedPicture=true`, `RunBeforeSR=false`.

**Development system** (`uname -r`, `/etc/os-release`, `nvidia-smi`, 2026-12-27): SteamOS (Rolling), kernel
`7.4.0-5-cachyos-eac`, same GPU, driver 620.85.02.

## 2. Reported Symptoms

NR "disables itself when going to a lower resolution (tried switching to 1080p from 1440p, and resulted in 'Waiting for
upscaler to run')".

## 3. Validity Assessment

- **The message is a defect.** The log shows DLSS running on every frame at 1080p.
- **The skip is a limit of the original feature** (`bc02e0d7`, also in upstream), not a regression.

## 4. Root Cause

The game keeps a 2560x1440 swapchain, lets DLSS output 1920x1080 and stretches that image itself. Finished-picture NR
used a capture only when the DLSS output and the presented picture had the same size. The skipped frames set no reason,
so the menu fell back to its default text.

The size check also kept NR away from second windows and from pictures that do not line up with the game's guides. It
could not simply be removed.

## 5. Solution

The rule is `OptiScaler/dlssnr/DlssNr_FinishedSize.h`:

| DLSS output against the picture | Result |
|---|---|
| Same size | As before |
| Same shape, another size | NR runs, under the conditions below |
| Another shape (letterboxed, cropped) | Skipped; the menu names both sizes |

A stretched picture is edited only when both conditions hold:

- No capture of the picture's own size was seen for 8 presents, so a small separately upscaled view never replaces the
  full picture.
- The present belongs to the main window, by the overlay menu's owner rule (`MenuWindowOwnerPolicy`).

How the edit is made depends on the route:

- **`RunBeforeSR=false`**: the model runs on the picture at its own size, with the game's smaller guides. Motion stays
  relative to the size the vectors were measured in (`DlssNrModelMotionScale`).
- **`RunBeforeSR=true`**: the saved edit has the DLSS output's size and the composition reads it pixel by pixel. It is
  first resized to the picture with the existing area-weighted mode (`DlssNrMode_Downsample`). HDR brightness matching
  (`HdrTransfer`) needs equal sizes, so the local method applies.

Other changes:

- The main status line shows the finished-picture status when an upscaler is running.
- Older captures of an unusable size are dropped. In the Streamline handoff they do not expire by frame and could have
  held all four slots.
- The model's history is reset when the source size changes.

## 6. Performance

With `RunBeforeSR=false` the model runs at the screen's size, so a lower in-game resolution does not make NR cheaper
(about 34 ms at 1440p on the test system). `WorkingScale` reduces that cost.

## 7. Limits

- Letterboxed and cropped pictures: the position of the image inside the screen is not known.
- Native Vulkan: only the message changed. NR still needs equal sizes there.

## 8. Verification

- `tests/nr_finished_size_unit.cpp`: 22/22 pass. All 44 portable `nr_*_unit` tests pass.
- `tests/nr_cpu_submission_audit/StateSubmissionTests.cpp`: fixture updated, **not run** (it needs MSVC).
- In game: The Last of Us Part II, Windows, 1440p screen, SDR, v0.10.18-pre3 (`43cfe455`), 2026-12-28. The maintainer
  reported that all four checks work. From the log:

| Check | Log |
|---|---|
| 1440p, `RunBeforeSR=false` | `2560x1440 from 2560x1440`, 1200 frames, about 21 FPS |
| 1080p, `RunBeforeSR=false` | `2560x1440 from 1920x1080`, NR on every present, about 23 FPS, model about 35 ms |
| 1080p, `RunBeforeSR=true` | `2560x1440 from 1920x1080`, NR on every present, about 40 FPS, model about 10 ms |
| 1920x1440 (another shape) | Skipped: "the upscaler outputs 1920x1440 but the finished picture is 2560x1440" |

  All three `ResizeBuffers` calls returned 0, and no "refusing" or "Waiting for producer" line appeared.
- Not tested in game: an HDR screen while scaled, frame generation, and native Vulkan.
