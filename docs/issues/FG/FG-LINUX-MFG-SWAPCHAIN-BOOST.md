# Linux External MFG: Opt-In Vulkan Swapchain Image Count Boost

## 1. Overview & Environment

- **PR**: [PR #54](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/54)
- **Test environment** (o-qn):
  - CachyOS, kernel `7.3.8-1-cachyos`, Wayland (`umbriel`), 2560×1440 (`DP-2`);
  - AMD Ryzen 5 9600X, desktop NVIDIA GeForce RTX 3080 Ti (12 GB), driver `620.85.02`;
  - Benchmark captures: `wineland-11.0-20261202-x86_64_v3` (Wine 11, `vkd3d-proton-salkim`, native Wayland);
  - Live scaling (3X–6X) and clean shutdown also verified on Proton-GE (stock `vkd3d-proton`);
  - `sdli1995/dlssg_for_sm86` `0.4.3-bugfix2` in External FG mode, Streamline `2.14.1`, DLSS-G `310.9.16`;
  - Games: **Cyberpunk 2077** and **The Witcher 3: Wild Hunt** (Next-Gen DX12).

## 2. Background & Mechanism

On Linux (`vkd3d-proton`), Streamline `sl.dlss_g.dll` requests `BufferCount = 6` on the DXGI swapchain for 3X–6X
DLSS Multi-Frame Generation (`dxgi_vk_swap_chain_init: Creating swapchain (2560 x 1440), BufferCount = 6`), but
`vkd3d-proton` creates the underlying Vulkan swapchain with stock `minImageCount = 3`.

With `[DLSSG] LinuxMfgSwapchainBoost=true` (opt-in; `auto` defaults to `false`), OptiScaler:

1. Tracks the active `DLSSG.MultiFrameCount` (`1` = 2X .. `5` = 6X) in `OptiScaler/hooks/LinuxMfgSwapchainState.h`
   from `NVNGX_DLSS_Dx12.cpp`.
2. Computes the desired Vulkan `minImageCount` in `OptiScaler/hooks/LinuxMfgSwapchainPolicy.h`:
   - FG off (`0`) or 2X (`1`): `3` images (stock);
   - 3X (`2`) → `4`, 4X (`3`) → `5`, 5X (`4`) → `6`, 6X (`5`) → `7` (`activeGen + 2`, clamped to surface
     capabilities and `MenuOverlayVk::MaxImages = 8`).
   - Leaves `presentMode` untouched; `VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR` is strictly opt-in via
     `OPTISCALER_VK_FORCE_OPAQUE=1`.
3. Triggers a guarded, one-shot `VK_ERROR_OUT_OF_DATE_KHR` after presenting in `hkvkQueuePresentKHR` (30 stable
   frames before triggering, 120-frame cooldown after a rebuild, anti-loop check when drivers round the count) so
   `vkd3d-proton` recreates the swapchain live without restarting.

## 3. Before / After MangoHud CSV Comparison (4X MFG)

All captures were recorded in the same standing scene per game with MangoHud (`Shift_L+F2`, no FPS cap), and every
capture window was cross-checked against `OptiScaler.log` to confirm the active swapchain image count (`3` vs `5`
at `activeGen=3` / 4X MFG, `presentMode=2` / `MAILBOX`).

| Game & Mode | Swapchain Images | Frames (Duration) | Avg FPS | Median | p95 | p99 | Max | `< 2 ms` | `> 15 ms` | `> 20 ms` | Avg GPU Load | Avg GPU Power |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| **Cyberpunk 2077** 4X, V-Sync OFF — Boost OFF | 3 | 3,783 (32.0 s) | 118.2 | 4.87 ms | 21.09 ms | 26.12 ms | 27.93 ms | 2.51% | 25.03% | 10.79% | 84.0% | 267.0 W |
| **Cyberpunk 2077** 4X, V-Sync OFF — Boost ON | 5 | 3,931 (28.3 s) | **139.1 (+17.7%)** | 4.77 ms | 19.14 ms | **19.76 ms** | 21.61 ms | 13.97% | 25.01% | **0.41%** | **99.0%** | 296.7 W |
| **Witcher 3** 4X, V-Sync OFF — Boost OFF | 3 | 4,404 (32.3 s) | 136.3 | 4.95 ms | 15.89 ms | 16.27 ms | 20.83 ms | 4.25% | 21.75% | 0.02% | 83.3% | 252.2 W |
| **Witcher 3** 4X, V-Sync OFF — Boost ON | 5 | 4,059 (25.8 s) | **157.2 (+15.3%)** | 4.67 ms | 15.70 ms | 15.88 ms | 19.79 ms | 25.01% | 23.80% | **0.00%** | **97.0%** | 275.7 W |
| **Witcher 3** 4X, V-Sync ON — Boost OFF | 3 | 3,518 (23.0 s) | 153.0 | 6.55 ms | 6.76 ms | 7.01 ms | 8.30 ms | 0.00% | 0.00% | 0.00% | 97.0% | 275.1 W |
| **Witcher 3** 4X, V-Sync ON — Boost ON | 5 | 4,907 (32.0 s) | 153.2 | 6.53 ms | 6.78 ms | 7.15 ms | 8.03 ms | 0.00% | 0.00% | 0.00% | 97.0% | 276.6 W |

### What the Data Shows

1. **Clear throughput & GPU-utilization fix under V-Sync OFF:**
   - With `vkd3d-proton`'s stock 3-image swapchain at 4X MFG (V-Sync OFF), GPU utilization stalls at **83–84%** in
     both games while `vkAcquireNextImageKHR` waits on backbuffers.
   - Raising `minImageCount` to `5` lifts GPU utilization to **97–99%** (`+14–15` percentage points) and increases
     average FPS by **+17.7%** in Cyberpunk 2077 (`118.2 → 139.1 FPS`, p99 `26.12 → 19.76 ms`, `> 20 ms` frames
     `10.79% → 0.41%`) and **+15.3%** in The Witcher 3 (`136.3 → 157.2 FPS`).
2. **Even spacing vs. `NvAPI_D3D12_SetFlipConfig` stub:**
   - Even with 5 swapchain images, V-Sync OFF still exhibits the Streamline 2.14 4X unpaced cycle (`~25%` of frames
     `> 15 ms` and `14–25%` `< 2 ms` — e.g. `4.01, 4.93, 15.00, 0.98 ms` in Witcher 3; `3.00, 5.00, 18.51, 2.00 ms`
     in Cyberpunk), consistent with OptiScaler's fake `NvAPI_D3D12_SetFlipConfig` (`NVAPI_OK`) in External mode
     causing Streamline to assume driver-side flip metering.
   - Turning V-Sync ON in The Witcher 3 (`SyncInterval=1`) eliminates both `< 2 ms` and `> 15 ms` frames (`0.00%` /
     `0.00%`, median `6.53–6.55 ms`, p99 `7.01–7.15 ms`, `97%` GPU load), and Boost ON causes zero regression under
     V-Sync ON.
   - Follow-up comparison with `[NvApi] LinuxFlipConfigStub=false` in External mode is planned once supported
     upstream to measure whether Swapchain Boost and disabling the `SetFlipConfig` stub stack cleanly.

## 4. Swapchain-Recreation Risk & Why It Defaults to Off

Each multiplier change or live menu toggle forces `vkd3d-proton` to recreate its Vulkan swapchain via the synthetic
`VK_ERROR_OUT_OF_DATE_KHR`, which also rebuilds `MenuOverlayVk`. On some Proton / Wine builds, swapchain recreation
is a known hang trigger:

- `winevulkan` `signaller_worker` timeouts;
- Proton-CachyOS 11.0 swapchain teardown hangs;
- resize/F11 hangs documented in `docs/issues/FG/FG-LINUX-VK-OVERLAY-RESIZE-FREEZE.md`;
- repeated workspace-switch focus churn (`7 → 3 → 7` as Streamline pauses FG while unfocused).

Because of this risk — and because the pacing/stub interaction with `SetFlipConfig` is still being evaluated —
`[DLSSG] LinuxMfgSwapchainBoost` defaults to **off** (`auto` → `false`, opt-in via INI or the live overlay toggle).
