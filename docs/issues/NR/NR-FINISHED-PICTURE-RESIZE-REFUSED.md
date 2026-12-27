# Neural Rendering: Finished-Picture NR Refused the Swapchain Resize (Zenless Zone Zero Black Screen)

- **Issue**: [fork #73](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/issues/73)
- **Status**: fix implemented (`43f6a6ab`). Resizes confirmed in The Last of Us Part II; the reported DLSS-G case is
  **not yet confirmed** by the reporter

## 1. Overview & Environment

**Reporter's system** (from the issue):
- Windows 11 (10.0.29728), NVIDIA GeForce RTX 5060, driver 621.47, HAGS on.
- Zenless Zone Zero 3.4.0 (Unity, D3D12), Streamline 2.12.0, DLSS-G and DLSS-NR 310.9.16.
- OptiScaler v0.10.17; also reproduced on 0.9.97. `FrameGen.External=false`.

**Development system** (`uname -r`, `/etc/os-release`, `nvidia-smi`, 2026-12-23): SteamOS (Rolling), kernel
`7.3.9-1-cachyos-eac`, RTX 3080 Ti Laptop GPU 16 GB, driver 620.85.02.

## 2. Reported Symptoms

With `[DlssNr] Enabled=true`, `FinishedPicture=true` and `RunBeforeSR=false` saved at launch, and the game's DLSS-G on,
the screen goes black when loading ends and never recovers. Turning `FinishedPicture` on after loading works.

```text
DLSS-NR finished picture: Waiting for producer command-list reset and completion; use pre-SR if this persists.
DLSS-G interpolation state changed from disabled to enabled
Redirecting IDXGISwapChain::SetFullscreenState Fullscreen = 0
PFunResizeBuffersBefore failed <DXGI_ERROR_WAS_STILL_DRAWING, localized>
slHookGetBuffer: proxyBuffer is NULL!
```

## 3. Validity Assessment

A genuine OptiScaler defect. It was established from the code and the log lines quoted in the issue. It was not
reproduced locally, and the logs attached to the issue could not be downloaded (404).

OptiScaler did not log the refusal, so its part is inferred: its wrapper returns exactly this error, for the reason
its own "Waiting for producer" line gives just before.

## 4. Root Cause

1. `LateContext::Capture` records copies of depth and motion into the game's command list and tracks that list in
   `slot.producerLifetime`.
2. `producerLifetime.Idle()` is true only once the game has reset or destroyed the list and the GPU has finished it.
   Engines often leave their last lists un-reset until they need them again.
3. `State::WaitForFinishedPicture()` returned false while any slot was not idle.
4. `WrappedIDXGISwapChain4::ResizeBuffers` / `ResizeBuffers1` then returned `DXGI_ERROR_WAS_STILL_DRAWING`
   (`Dx11wDx12SC`: `DXGI_ERROR_DEVICE_REMOVED`), without a log line.
5. Streamline had already released its proxy buffers, so the swapchain had none left.

The check does not belong to a resize. The game's list writes only NR-owned textures; the presented picture is touched
only by NR's composition list, which has its own fence.

**Origin**: `9eb39f37` (fork only, first released in v0.9.33). It correctly protected slot textures against a replayed
game list, but also applied that condition to the resize wait. Upstream waits on the slot fence alone.

## 5. Solution

- `OptiScaler/dlssnr/DlssNr_ResizeWaitPolicy.h` (`DlssNr::ResizeWait::For`) decides per slot. Work was composed exactly
  when `done > ready`. Then the wait is for the slot fence to reach `done`; other slots are skipped.
- `WaitForFinishedPicture()` uses only that rule. The `pendingSubmissions` refusal is gone too: composition executes and
  signals while holding the state mutex, so only game lists can be pending once the resize holds it.
- Every refusal logs a `LOG_WARN` with its reason. What remains is a removed device, a composition unfinished after
  5 s, or a D3D11 bridge that does not drain.

**Must stay as it is**: `LateContext::Finished()` (slot reuse) and `ReadyToDestroy()` (teardown) still require a closed
producer. A replayed game list could otherwise overwrite textures that belong to another frame or are already freed.
Composition had the same requirement, which caused a separate defect:
[NR-FINISHED-PICTURE-FLICKER.md](NR-FINISHED-PICTURE-FLICKER.md).

## 6. Workaround for Older Versions

Use pre-SR NR (`FinishedPicture=false`, `RunBeforeSR=true`), or turn the finished picture on after loading. A later
resize, such as a resolution change, can still hit the bug with the second option.

## 7. Verification

- `tests/nr_finished_resize_unit.cpp`: 13/13 pass. Test 9 fails on the old wait.
- The other portable `nr_*_unit` tests pass.
- `tests/nr_cpu_submission_audit/StateSubmissionTests.cpp`: updated, **not run** (it needs MSVC).
- Maintainer run in The Last of Us Part II on Windows (2026-12-27, v0.10.17 and v0.10.18-pre1): neither log has a
  `ResizeBuffers` call, so the fix was **not exercised**.
- Maintainer run in the same game on v0.10.18-pre2 (2026-12-27), no frame generation: windowed, fullscreen and
  exclusive fullscreen, plus 1440p to 1080p and back. All 8 `ResizeBuffers` calls returned 0, none was refused, and NR
  came back at 1440p each time. In 4 of them NR was being applied right before the resize.
- Still pending: the reporter's original steps in Zenless Zone Zero. The RTX 20/30 unlocker blocks
  finished-picture NR (`NR-FINISHED-PICTURE-EXTERNAL-FG-GATE.md`), so the development system cannot reproduce the
  DLSS-G case.
