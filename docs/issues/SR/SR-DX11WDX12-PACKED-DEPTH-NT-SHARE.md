# D3D11-on-D3D12 bridge: packed depth is converted before sharing; D3D11 shaders no longer over-release

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**:
  - upstream wilsjo2 `4e14c4d9` ("Convert packed D3D11 depth before NT sharing", from
    [upstream #62](https://github.com/wilsjo2/OptiScaler-DLSSNR-PreSR-Multipass/issues/62));
  - official OptiScaler `3a5c2073` and `d7260db7` (destructor fixes; upstream has them, the fork did not).
  - Part of step 1 of the v0.10.2 port. Branch: `merge-upstream`.
- **Affects**: D3D11 games running a D3D12 upscaler or D3D12 NR through the `Dx11wDx12` bridge
  (`Dx11WithDx12::CopyTextureFrom11To12`), and every D3D11 compute shader OptiScaler owns (`Shader_Dx11` subclasses,
  `RCAS_Dx11`).

## Reported Issue
- Upstream: in a D3D11 game whose depth buffer is `R24G8_TYPELESS`, the depth copy to D3D12 failed with
  `E_INVALIDARG`, so the D3D12 upscaler had no depth.
- Found in the fork during the port: the D3D11 shader destructors released resources they never held a reference to.

## Issue Validity Assessment
- **Packed depth with NT sharing (genuine, the fork had the same code).** With NT sharing on (the default), the
  bridge created a shared copy of the depth in the source format with `SHARED | SHARED_NTHANDLE`. Packed depth/stencil
  formats cannot be NT-shared that way, so `CreateTexture2D` failed. Only the NT-off path
  (`InDontUseNTShared`) converted packed depth to `R32_FLOAT` with the depth-transfer shader.
- **The old conversion path had problems of its own:**
  - it used the shader's single buffer (`DT->Buffer()`), which belonged to the shader, not to the cached resource;
  - it rebuilt the whole shader (`DT.reset()`) whenever the source description changed, for example on a resolution
    change;
  - it unbound the game's compute shader resources (slot 0 SRV and UAV set to null) after the conversion.
- **Over-release in the D3D11 shader destructors (genuine, fork only).** `InitializeSRV` / `InitializeUAV` store the
  last resource as a cache key without `AddRef`. Even so:
  - `Shader_Dx11::~Shader_Dx11` released `_currentInResource` (the game's depth texture) and `_currentOutResource`
    (for the depth-transfer shader, the same object as `_buffer`, which was already released one line earlier);
  - `RCAS_Dx11::~RCAS_Dx11` released `_currentMotionVectors` and `_currentDepth`, the game's textures.
  - The destructors skip this at process exit (`isShuttingDown`), but not when a shader is destroyed mid-session. In
    the bridge that happened on every packed-depth source change (`DT.reset()`) and on device change (`Init`). A game
    resource released one time too many can be freed while the game still uses it.
  - Official OptiScaler removed these releases in `3a5c2073` and `d7260db7`, and upstream wilsjo2 carries the same
    fix. The fork never received those commits.
- **Not reproduced on this machine.** The `Dx11wDx12` bridge is used on Windows; no affected game was run here.

## Solution Applied
- `Dx11wDx12Policy.h` (the bridge policy header from FG-DX11WDX12-PRESENT-QUEUE-DEVICE-REMOVED.md):
  - `ConvertPackedDepthBeforeSharing(depth, packedFormat, sourceLegacyShared, sourceNtShared, dontUseNtShared)`:
    convert a packed depth source unless the game already shares it in a way the bridge can open as it is.
  - `ConvertedDepthReusable(...)`: reuse the converted texture only while the texture, handle, `R32_FLOAT` format,
    handle type and source description all still fit.
- `Dx11WithDx12::CopyTextureFrom11To12` (upstream hunks, applied as they were):
  - the packed-depth branch comes first;
  - it creates an owned `R32_FLOAT` texture per cached resource through `DT->CreateBufferResource(..., OutResource->SharedTexture, useNTHandle)`;
  - it shares that texture with an NT handle (`CreateSharedHandle`, read access) or a legacy handle when NT sharing
    is off, and runs the depth-transfer shader into it every frame;
  - the old NT-off depth branch, `DepthTransferSourceDesc` and `D3D11DescEquals` are removed.
  - Fork addition: the branch fails with a log line if the depth-transfer shader was never created.
- `DepthTransfer_Dx11`:
  - `CreateBufferResource` writes into the caller's texture and adds `SHARED_NTHANDLE` on request;
  - `Dispatch` saves the caller's compute shader (with class instances), slot 0 SRV and slot 0 UAV, and restores them
    afterwards.
- `Shader_Dx11::~Shader_Dx11` and `RCAS_Dx11::~RCAS_Dx11` no longer release the cache keys (official OptiScaler's
  wording kept).
- The touched upstream files (`DT_Dx11.*`, `dx11_with_dx12.*`, `Shader_Dx11.cpp`, `RCAS_Dx11.cpp`) never had a UTF-8
  BOM and keep their encoding.

## Verification
- `tests/dx11_packed_depth_share_unit.cpp`: 4/4 pass. It checks:
  - the route table and the reuse rule;
  - the branch order, the guard, the owned texture, both handle types, and that no shader-buffer or rebuild path is
    left;
  - the NT flag and the restore of the compute state;
  - the destructors.
  - Against the previous sources it fails 28 checks.
- Still passing: `dx11_bridge_present_queue_unit`, `fg_gputime_source_unit`, `xefg_depth_resample_unit`.
- `nr_dx11_finished_bridge_smoke` needs Windows headers and was not run (it covers the finished-picture bridge, not
  this path).
- clang-format 23.1.5 reports no changes on the touched files.
- Not verifiable here: the MSVC build (CI).

## In-Game Check (pending)
- A D3D11 game with an `R24G8` depth buffer, using a D3D12 upscaler through the bridge (`Dx11Upscaler` set to a D3D12
  backend), with NT sharing on (the default). Metro 2033 Redux is a candidate.
  - Expected: no `CreateTexture2D error` / `E_INVALIDARG` in the log for the depth input, and correct
    depth-dependent output.
- The same game with `DontUseNTShared=true`: same result.
- Change the resolution in game a few times: no crash. Before this change, each change rebuilt the depth-transfer
  shader and released the game's depth one extra time.
