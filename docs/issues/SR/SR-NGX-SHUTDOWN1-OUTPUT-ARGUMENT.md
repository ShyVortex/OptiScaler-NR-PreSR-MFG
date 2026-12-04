# NGX `Shutdown1`: the driver export takes an output pointer

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Driver binary checked**: `/usr/lib/nvidia/wine/_nvngx.dll` (the NGX core Proton games load)
- **Source**: upstream wilsjo2 `7cd3e6c4` ("Pass shutdown output storage to the NVIDIA NGX driver"), part of
  step 1 of the v0.10.2 port. Branch: `merge-upstream`.

## Reported Issue
Upstream found that the NVIDIA driver's `NVSDK_NGX_{D3D11,D3D12,VULKAN}_Shutdown1` exports take a second argument,
a pointer that the driver writes during shutdown. The public NGX SDK's `Shutdown1(device)` wrapper supplies it.
OptiScaler loads the driver core directly (`NVNGXProxy`, `_nvngx.dll` / `nvngx.dll`) and called the export with the
device only.

## Issue Validity Assessment
Genuine defect, confirmed on the driver binary before any change:

- `NVSDK_NGX_D3D12_Shutdown` (RVA `0x5c180`) passes `&local` (a zeroed stack word, `movl $0x0, 0x30(%rsp)`,
  `leaq 0x30(%rsp), %r9`) as the 4th argument of the internal shutdown routine (`0x180039330`).
- `NVSDK_NGX_D3D12_Shutdown1` (RVA `0x5c1f0`) keeps its own second argument (`movq %rdx, %rsi`) and passes it in the
  same slot (`movq %rsi, %r9`). `D3D11_Shutdown1` (`0x59880`) and `VULKAN_Shutdown1` (`0xc790`) do the same.
- The internal routine copies that argument to `r14` and stores through it: `movl %eax, (%r14)`.

With one argument, `rdx` holds whatever the caller left there, and the driver writes 4 bytes to that address at
shutdown. Depending on the value this does nothing visible, corrupts memory, or crashes on exit.

Not affected (checked, left unchanged):
- The NR runtime's own export (`nvngx_dlssnr.dll` 310.8.0 and 310.9.16, used by `DlssNr::CompatibilityRuntime`):
  its `Shutdown1` overwrites `rdx` in its first instructions and never reads a second argument.
- The DLSS-G replacement DLLs behind `Nvngx_DllProxy` (Nukem's, Arturs'): SDK-style one-argument exports.

## Solution Applied
- `OptiScaler/proxies/NgxDriverShutdown.h`: `NgxDriverShutdown::Call(shutdown1, device)` passes a local zeroed
  `unsigned int` as the second argument.
- `OptiScaler/proxies/NVNGX_Proxy.h`: new `PFN_{D3D11,D3D12,VULKAN}_DriverShutdown1` typedefs (device +
  `unsigned int*`) for the driver module's members, `GetProcAddress` casts and accessors. The one-argument
  `PFN_*_Shutdown1` typedefs stay for the FG replacement DLLs.
- `NVNGX_DLSS_Dx11.cpp`, `NVNGX_DLSS_Dx12.cpp` (`ShutdownDx12`, both device paths), `NVNGX_DLSS_Vk.cpp`: call the
  driver through `NgxDriverShutdown::Call`. `ShutdownDx12` still chooses exactly one entry point.
- The game-facing exports `NVSDK_NGX_*_Shutdown1(device)` keep the public SDK signature.

## Verification
- `tests/ngx_shutdown1_signature_unit.cpp`: 4/4 pass (the helper supplies a valid zeroed word; the proxy declares
  and uses the driver form for all three APIs; every driver call goes through the helper; the one-argument
  callees are unchanged). Against the previous sources it fails 25 checks.
- Still passing: `nr_driver_gate_unit`, `nr_game_native_unit`, `nr_memory_release_unit`,
  `nr_streamline_scaling_ratio_unit`, `dlssg_evaluate_feature_unit`, `dlssg_runtime_generation_unit`,
  `ada_mfg_ceiling_unit`, `reflex_fg_count_flap_unit`, `nvapi_cumodule_bridge_unit`.
- clang-format 23.1.5 clean; UTF-8 BOM present on all touched C++ files.
- Not verifiable here: the MSVC build (CI) and the Windows driver's export (upstream reports the same form there).

## In-Game Check
Start and quit a DLSS game with OptiScaler on Windows and on Linux, once with NR on. Expected: clean exit, the log
shows `NGX D3D12 shutdown: NR drained; stopping the NVIDIA runtime` and no crash on exit.

- **Linux: confirmed (2026-12-03)** by the maintainer. Setup: Metro 2033 Redux, v0.10.4-pre1 (`fdb43b0`), DLSS 310.9.16
  SR, the game's own NR through the direct runtime, quit with NR on.
  - The log shows the full sequence: `retiring NR GPU owners` → `NR compatibility: Shutdown1 result=0x00000001` →
    `NR drained; stopping the NVIDIA runtime` → `NGX D3D12 shutdown complete`.
  - The game exited cleanly.
- **Windows: pending.** Lost Soul Aside (2026-12-03, v0.10.4-pre1, driver 621.47, RTX 3080 Ti Laptop) ran without
  issues: OptiScaler's DLSS SR, External FG with the RTX 20/30 unlocker. It does not count as the check: the game never
  calls NGX shutdown at exit (the log ends after the DLSS feature release and `NVFree`), so the changed call never ran.
  A Windows game that logs `NGX D3D12 shutdown complete` is still needed.
