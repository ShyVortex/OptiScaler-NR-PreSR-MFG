# OptiScaler's Streamline D3D12 session: release a failed one, never use one that is not ready

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**: adapted from upstream wilsjo2 `44b6e5e5` ("Keep games running when native DLSS-G is unavailable") and
  `8de756cf` ("Release failed Streamline sessions before retrying"), part of step 1 of the v0.10.2 port.
  Branch: `merge-upstream`.
- **Affects**: OptiScaler's DLSS-G output (`FGOutput::DLSSG`), which runs through OptiScaler's own Streamline
  (`StreamlineProxy`, loaded from OptiScaler's `streamline/` folder). It does not affect the game's own Streamline,
  the RTX 20/30 unlocker in External FG mode, or the RTX 40 unlocker.

## Reported Issue
Upstream had two problems with its Streamline session:
- a failed init ended the game with a `MessageBox` and `std::exit(1)`;
- a failed session was kept and retried without `slShutdown`.

## Issue Validity Assessment
- **The `MessageBox` / `std::exit(1)` path does not apply.** It came from upstream's merge of the official OptiScaler
  and was never in the fork. The fork has no `slIsFeatureSupported` check at init either, so no "native DLSS-G
  unavailable" latch was added.
- **A half-made session was kept (genuine).** `StreamlineProxy::InitWithD3D12` called `slInit`. When the device bind
  (`SetD3DDeviceAndBind`) or the Reflex options failed afterwards, it returned false and left the session
  initialized. The next try (from `hkD3D12CreateDevice` or from every DLSS-G swapchain creation) called `slInit` on
  an interposer that was already initialized.
- **Streamline was used uninitialized (genuine, found in the fork's own code).** Both
  `DLSSG_Dx12::CreateSwapchain` variants skipped init when `currentD3D12Device` was null. They then went on to call
  `UpgradeInterface`, `SetFeatureLoaded` and `DLSSGGetState` on an interposer `slInit` had never run on.
- **Shutdown could call a null export or a session we never made (genuine).** `DLSSG_Dx12::Shutdown` called
  `StreamlineProxy::Shutdown()()` at process exit unconditionally. That is a null call when `slShutdown` was never
  resolved, and a shutdown of a session that was never created.
- **`EvaluateState` was gated on `LoadStreamline()`**, which only says the DLL is loaded, not that the session works.

## Solution Applied
- `OptiScaler/proxies/StreamlineSessionPolicy.h`:
  - `ReleaseAfterInit(slInitSucceeded, sessionReady)`;
  - `MayShutdown(ownsSession, hasShutdownExport)`;
  - `SwapchainMayUseStreamline(sessionReady, hasDevice, initSucceeded)`.
- `StreamlineProxy` (`Streamline_Proxy.h`):
  - a failed `slInit` logs `Streamline D3D12 initialization failed: …` and returns without taking ownership;
  - a successful one sets `_ownsD3D12Session`;
  - a failed bind or Reflex options logs and releases the session through `ShutdownD3D12()`;
  - `ShutdownD3D12()` runs `slShutdown` only for an owned session with a resolved export, and clears the state;
  - the raw `Shutdown()` accessor is removed.
- `DLSSG_Dx12`:
  - both `CreateSwapchain` variants return false, with a log line, unless the session is ready or was just made
    with a device;
  - `Shutdown` uses `ShutdownD3D12()`;
  - `EvaluateState` returns unless `IsD3D12Inited()`.
- Unchanged:
  - the `CreateSLOnThe2ndDevice` quirk path;
  - the plugin paths and OTA flags of OptiScaler's own session;
  - all game-side Streamline hooks (rule §4: `hkdlssg_slOnPluginLoad`, External-mode log capture).

## Verification
- `tests/streamline_d3d12_session_unit.cpp`: 4/4 pass (policy; init order: fail → return, success → ownership,
  failed bind → release; DLSS-G decides before any Streamline call, shuts down through the owner, evaluates only a
  ready session; no exit path). Against the previous sources it fails 20 checks.
- Still passing: `streamline_dlssg_hook_ownership_unit`, `streamline_external_log_capture_unit`,
  `streamline_turing_spoof_unit`, `streamline_mfg_options_unit`, `ada_mfg_ceiling_unit`,
  `reflex_fg_count_flap_unit`, `nr_memory_release_unit`.
- clang-format 23.1.5 clean; UTF-8 BOM present on all touched C++ files.
- Not verifiable here: the MSVC build (CI).

## In-Game Check (session part verified; shutdown line not yet seen)
A D3D12 game with OptiScaler's DLSS-G output (`FGOutput=dlssg`, with or without Nukem's replacement):
- DLSS-G works as before;
- the game exits cleanly, and the log shows `Shutting down OptiScaler's Streamline D3D12 session`;
- if the session fails, the log names the failing step and the game keeps running without DLSS-G.

### Lost Soul Aside runs (Windows, 2026-12-04, v0.10.4-pre2 `904c6d4`)
- **Run with `FGInput=nvngxfg`:** not a check of this change. With `nvngxfg`, OptiScaler sets its own FG output to
  `NoFG` at startup (`dllmain.cpp`), so its Streamline session never starts.
  - The game's DLSS-G went `eOn`, but no feature 11 was created, and Nukem's DLL only logged its init.
  - That mode is upstream OptiScaler code, not touched by the port.
- **Two runs with `FGInput=dlssg`, `FGOutput=dlssg`, `FGNvngxReplacement=Nukems`:** the game crashed both times, at
  the same point.
  - The session part of this change worked:
    - `sl.interposer.dll` loaded from `OptiScaler/streamline`;
    - `SetD3DDeviceAndBind` reported `Active Streamline feature binding: true`;
    - OptiScaler's Streamline created its DLSS-G swapchain (2 buffers, 3 requested);
    - `DLSSG_Dx12::CreateSwapchain1` ran and FGHooks hooked it.
  - Then:
    - `hkFGRelease` preserved the FG swapchain from a release;
    - `libxess_fg.dll` queried the wrapped swapchain (OptiScaler preloads its cross-vendor copy outside External
      mode, so the game's XeSS-FG can use it, see FG-LSA-EXTERNAL-MFG-NO-FEATURE-CREATE.md);
    - `WrappedIDXGISwapChain4::ResizeBuffers1` (3 buffers) returned `887A0001` (`DXGI_ERROR_INVALID_CALL`);
    - the log ends there.
  - **Pre-existing:** v0.10.0 (`0ed52354`, `main`, the port's base) crashes the same way with the same INI. It
    shows the same binding, swapchain, preserved release and `887A0001` resize, then ends. So the crash is not caused
    by the port. This change's own part (session start, bind, swapchain creation) worked. Its shutdown line could not
    be seen, because the game crashed first.
  - The crash is tracked on its own in FG-LSA-DLSSG-OUTPUT-RESIZE-CRASH.md.
  - 2026-12-04: the maintainer accepted the session part as verified; rule §4 has the note. The shutdown line still
    needs a game that exits cleanly with `FGOutput=dlssg`.
