# D3D11-on-D3D12 bridge: present queue and device removal

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**: upstream wilsjo2 `44b6e5e5` (bridge part only) and `13328dc8`, part of step 1 of the v0.10.2 port.
  Branch: `merge-upstream`.
- **Affects**: D3D11 games whose swapchain OptiScaler bridges to D3D12 (`Dx11wDx12SC`, `IFeature_Dx11wDx12`), used
  for frame generation, finished-picture NR and D3D12 upscalers in D3D11 games (Metro 2033 Redux among them).

## Reported Issue
1. `Dx11wDx12SC::Present` waited for the interop copy, and ran finished-picture NR, on the FG feature's queue
   (`_fg->GetCommandQueue()`) whatever swapchain was presenting.
2. The bridge reused command allocators after the D3D12 device was removed.

## Issue Validity Assessment
Both are genuine in the fork's code.

1. The bridge's D3D12 swapchain is not always an FG swapchain. When `FGHooks::CreateSwapChain` fails, the factory
   hooks (`DxgiFactory_Hooks.cpp`, `DxgiFactory_WrappedCalls.cpp`) create a plain D3D12 swapchain on the bridge's own
   queue and register it with `FGHooks::SetDx12InteropPresentSC`.
   - With no FG feature (`currentFG == nullptr`), `_WaitForInteropCopyOnPresentQueue` returned `false`, so every
     `Present` returned `DXGI_ERROR_DEVICE_REMOVED` to the game. The NR call after it would have dereferenced null.
   - With an FG feature that is not the presenter, NR's finished-picture work went to a queue the present does not
     wait on, so the edit could race the present.
2. `ID3D12Fence::GetCompletedValue()` returns `UINT64_MAX` after device removal, which passes every "has the GPU
   finished" test. The fork then called `Reset()` on the allocator, which fails with an error that does not say why.
   This is milder than upstream's case (the fork never waited on a dead fence), but the reuse is still wrong and the
   log did not name the cause.

Not ported: the rest of `44b6e5e5` (Streamline / native DLSS-G) is task 4 of the plan. Its `MessageBox` +
`std::exit(1)` removal does not apply: the fork never had that code.

## Solution Applied
- `OptiScaler/with_dx12/Dx11wDx12Policy.h`:
  - `PresentQueue(fgHookedPresenter, fgQueue, bridgeQueue)`: the FG queue only for a real FG presenter with an FG
    feature, the bridge's queue otherwise.
  - `FenceReportsDeviceRemoved(completed)`: `completed == UINT64_MAX`.
- `Dx11wDx12SC::Present` (`dx11_with_dx12_sc.cpp`): decides the presenter first, picks the queue once, then runs the
  interop wait and `DlssNr::ApplyToFinishedPicture` on it. The overlay decision (`fgHookedPresenter`) is unchanged.
- `_WaitForInteropCopyOnPresentQueue(presentQueue)`: waits on the queue it is given; it no longer reads `_fg`.
- `_WaitForCopyAllocator` and `IFeature_Dx11wDx12::ProcessDx11Textures`: check device removal before reusing an
  allocator and again after the wait, and log "D3D12 device removed …".
- Unchanged: the rule §8 GPU-time source choice, the finished-picture NR gate (rule §6), the interop copy itself.

## Verification
- `tests/dx11_bridge_present_queue_unit.cpp`: 4/4 pass (queue choice; device-removed value; `Present` picks the
  queue before the wait and NR, with one null-checked `_fg->GetCommandQueue()`; both allocator waits check removal
  before reuse). Against the previous sources it fails 10 checks.
- Still passing: `fg_gputime_source_unit`, `nr_finished_picture_gate_unit`, `vulkan_creating_sc_thread_unit`,
  `xefg_depth_resample_unit`.
- clang-format 23.1.5 clean; UTF-8 BOM present on all touched C++ files.
- Not verifiable here: the MSVC build (CI).

## In-Game Check
A D3D11 game on the bridge (Metro 2033 Redux):
- with OptiScaler FG on, and with FG off or failing to create its swapchain;
- with "Apply NR to the finished picture" on in both cases.
Expected: the game keeps presenting, and the NR edit shows without flicker or tearing.

- **FG on: confirmed on Linux (2026-12-03)** by the maintainer. Setup: Metro 2033 Redux, v0.10.4-pre1 (`fdb43b0`),
  XeMFG `Source=OptiScaler` at 4X, OptiScaler's own NR with "Apply NR to the finished picture".
  - Four `Dx11wDx12SC` swapchains were created, one per game swapchain recreation.
  - The log shows no `DEVICE_REMOVED` and no `hidden real DX11 Present failed`.
  - NR ran (`changes saved for the finished picture`), and the maintainer saw it work in game.
  - In this case the present queue is the FG queue, as before the change.
- **FG off: pending.** This is the case the change actually affects. In Metro it needs the bridge swapchain without an
  active FG feature, for example after XeFG fails to create its swapchain.
- **Seen in the same run, not caused by this change:**
  - Four `LocalPresent 3 87A0001` lines at quit. This is `DXGI_STATUS_OCCLUDED`, a success status.
  - XeFG's `ERROR_POINTER_STILL_IN_USE` on swapchain destroy, already listed in FG-DX11WDX12-NATIVE-DX12-GPUTIME-CRASH.md §8.
  - At quit, `NR shutdown deferred: owners or GPU recordings remain`: the retired NR owner still waited on GPU recordings
    after 1 s, so NGX was kept alive. This is the safety fallback, and the game closed cleanly.
    - The likely cause is a finished-picture recording left incomplete once the window was occluded.
    - Follow-up: a `LogLevel=0` quit to see which recording stays busy.
