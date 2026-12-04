# Lost Soul Aside crashes with OptiScaler's DLSS-G output after a failed `ResizeBuffers1`

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`) for the analysis. The game ran on Windows.
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 on Linux (checked 2026-12-04 with `uname -r`, `/etc/os-release`, `nvidia-smi`);
  621.47 on Windows, where the game ran.
- **Game**: Lost Soul Aside (D3D12, Streamline DLSS-G, ships its own XeSS-FG).
- **Builds**: v0.10.4-pre2 (`904c6d4`, two runs) and v0.10.0 (`0ed52354`, `main`, one run). Same crash on all three.
- **Status**: open, not investigated. Not part of the v0.10.2 upstream port and not caused by it.

## Reported Issue
The maintainer tested OptiScaler's own DLSS-G output in Lost Soul Aside, while checking the Streamline session change
(FG-STREAMLINE-FAILED-SESSION-RELEASE.md). The INI was:
```
FGInput=dlssg
FGOutput=dlssg
FGNvngxReplacement=Nukems
```
The game crashed each time, at the same point.

## What the Logs Show
The order is the same in all three logs:
1. `sl.interposer.dll` loads from `OptiScaler/streamline`. `SetD3DDeviceAndBind` reports
   `Active Streamline feature binding: true`.
2. OptiScaler's Streamline creates its DLSS-G swapchain (3 buffers requested, 2 made).
   `DLSSG_Dx12::CreateSwapchain1` runs and FGHooks hooks it.
3. `hkFGRelease` keeps the FG swapchain alive through a release.
4. `libxess_fg.dll` queries the wrapped swapchain. Outside External mode OptiScaler preloads its cross-vendor copy,
   so the game's XeSS-FG can load it (FG-LSA-EXTERNAL-MFG-NO-FEATURE-CREATE.md).
5. `WrappedIDXGISwapChain4::ResizeBuffers1` with 3 buffers returns `887A0001` (`DXGI_ERROR_INVALID_CALL`).
6. The log ends. The game is gone.

## Issue Validity Assessment
- **The crash is real**, and it happens with OptiScaler, in a supported mode (`FGOutput=dlssg`).
- **It is pre-existing.** v0.10.0, the base of the port, crashes the same way with the same INI. The Streamline
  session change is not the cause: its own part (session start, bind, swapchain creation) worked.
- **It may not be specific to Nukem's.** All runs used Nukem's. A run with `FGNvngxReplacement=none` was not made.
- **Not checked yet:**
  - who calls `ResizeBuffers1` (the game, Streamline or XeSS-FG), and why with 3 buffers on a 2-buffer swapchain;
  - whether the crash follows the failed resize or comes from the game's XeSS-FG holding the swapchain;
  - whether blocking the game's XeSS-FG changes it. Today that block only runs in External FG mode
    (rule §4, `GameXeFGBlockPolicy.h`).

## Possible Next Steps
- One run with `FGNvngxReplacement=none`, to see whether Nukem's matters.
- One run at `LogLevel=0`, to see the caller of `ResizeBuffers1` and the last calls before the crash.
- Keep the game's XeSS-FG off (in-game setting) and check whether the resize still fails.
- Workarounds today: XeMFG `Source=Game`, or the RTX 20/30 unlocker in External FG mode. Both work in this game.
