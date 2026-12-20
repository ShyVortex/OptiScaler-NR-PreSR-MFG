# FPS Limit: One Method per Case (Reflex for DLSS-G, Present-Side for XeMFG, MangoHud-Style on Linux)

## 1. Overview & Environment

- **Raised by:** the maintainer on 2026-12-20, after the Windows regression check of
  [PR #68](https://github.com/ShyVortex/OptiScaler-NR-PreSR-MFG/pull/68).
- **Windows test machine** (from the Lost Soul Aside log of that run):
  - Windows 11 (10.0.26300), NVIDIA driver 621.47, HAGS on;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere), with an Intel iGPU (`8086:46A6`) beside it;
  - Lost Soul Aside, XeMFG `Source=Game`, 3X / 4X, OptiScaler 0.10.17-pre1 (`396e7ff`);
  - RTSS 7.3.7 installed (global profile: `SyncLimiter=0`, `ReflexSleep=0`, so the default async limiter).
- **Linux test machine** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`):
  - CachyOS (`ID=cachyos`; `NAME` in `os-release` reads "SteamOS"), kernel `7.3.9-1-cachyos-eac`;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU (16 GB), driver `620.85.02`;
  - MangoHud 0.8.4 (plus lib32), MangoJuice 1.0.0; the user config has `fps_limit_method=late`;
  - Metro 2033 Redux through Proton (DXVK, vkd3d-proton, dxvk-nvapi).

## 2. Reported Issue

> "About the FPS cap in general: could we use the RTSS method instead? That would make it work even when using the
> RTX 20/30 MFG unlocker in External mode, directly within OptiScaler"
>
> "For linux we could use the Mangohud (Mangojuice) method of capping framerate instead."

The background observations, from the same day:

1. **XeMFG, Windows.** An OptiScaler cap of 120 at 4X gives about 108 FPS in Lost Soul Aside, with Display VBlank Sync
   off or on. RTSS at 120 holds 120.
2. **External mode.** OptiScaler applies no FPS limit at all there. The menu shows "None (External FG mode)" and points
   to RTSS or the game's own limit (`e717c0d0`).

## 3. Validity Assessment

Both points are real limits of the current design, not misconfiguration.

- **The 108 FPS cap** is the documented limit of the cap-aware pacing step (`FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md`,
  rule §8: "Even spacing needs the pure render time ≤ 1 / limit"). The XeFG pacing stats of the run show a base cycle
  (`med`) of 36–38 ms. That is the pure render time (10.5–14 ms) plus three 8.33 ms spacing waits on the game's thread,
  so the XeLL limiter never sleeps. The November runs met the condition (pure render about 8 ms) and held 120. The
  pacing and limiter code has not changed since then (`git diff 96f0a974 origin/main`), so this is not a regression.
- **External mode** has no limiter by design:
  - upstream `a60f3c93` makes `hkNvAPI_QueryInterface` forward Reflex unchanged there ("Native Reflex … belong[s] to
    the external FG owner"), and returns early from `ReflexHooks::update` / `setFPSLimit`;
  - the fork's `e717c0d0` then turned off the fallback sleep there, because it slept once per base frame, with the
    interval multiplied, on the path the game's DLSS-G presents through, and fought DLSS-G's pacing.

## 4. Audit (prior attempts)

- **A present-side limiter has never been tried in OptiScaler.** The only present-side sleep is `FrameLimit::sleep`, a
  fallback that runs once per *base* frame in the wrapper's `Present` / `Present1`, in `FGHooks::FGPresent`, and in
  `hkvkQueuePresentKHR`. An RTSS-style limiter differs: it waits per *output* present, after frame generation.
- **Failed approaches that must not come back:**
  - flooring the XeFG step with the provider median (resonant lock, `FG-XEMFG-RESONANT-LOCK-AND-TIMING-DECOUPLING.md`);
  - capping the burst step in `TsDetour` (`workflow-planning.md` §1 example);
  - two limiters at once: the November 112 FPS bug (driver Reflex plus XeLL, `FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md`
    §4.2.1).
- **RTSS on DLSS-G.** The RTSS 7.3.7 readme says DLSS Frame Generation "is generally not compatible with any third
  party framerate limiters". For DLSS-G RTSS offers an "NVIDIA Reflex mode", which "completely disables its own precise
  framepacing implementation and uses NVIDIA's own framerate limiter instead".
- **MangoHud.** MangoHud 0.8.4 limits in `vkQueuePresentKHR`, with `fps_limit_method=early` (wait before the present) or
  `late` (wait after it). Under Proton every D3D present, generated frames included, reaches `vkQueuePresentKHR`.
  OptiScaler already hooks it (`hkvkQueuePresentKHR`).
- **Linux DLSS-G pacing.** Streamline paces DLSS-G itself on Linux (`FG-LINUX-SL214-MFG-PACING.md`, rule §4), so a
  present-side wait there can fight it, as on Windows.

## 5. Proposed Solution

One method per case, each matching the tool that already works there:

| Case | Method | Matches |
|---|---|---|
| DLSS-G (External mode or OptiScaler's own), Windows | add only `minimumIntervalUs` to the game's own `NvAPI_D3D_SetSleepMode` calls | RTSS "NVIDIA Reflex mode" |
| XeMFG / XeFG, Windows | wait per output present in the real swapchain's `Present`, after frame generation | RTSS default async limiter |
| XeMFG, Linux | per-present wait in `hkvkQueuePresentKHR`, early or late | MangoHud `fps_limit_method` |
| DLSS-G, Linux | Reflex through dxvk-nvapi (`VK_NV_low_latency2`) first; MangoHud-style wait as the fallback | — |

Constraints:

- **Only one limiter acts at a time.** While the present-side method runs, the XeFG cap step is 0 and nothing is sent to
  XeLL or the driver. The XeFG pacing engine itself stays on (rule §8).
- **In External mode, OptiScaler touches only `minimumIntervalUs`** in the game's own calls. Every other Reflex field,
  and every other NVAPI interface, stays as `a60f3c93` forwards it.
- **The present-side wait must not count as engine render time** in `XeFGPacing`. If it did, the step would follow
  OptiScaler's own wait, which is the resonant-lock failure.
- **Opt-in first.** A "Limiter method" setting (Auto / Reflex / Present). Auto keeps today's behaviour until each method
  is confirmed in game.
- **Open questions for the diagnostic run (section 6, Task 2):**
  - which thread presents the generated frames in External mode and in XeMFG, and whether the real `Present` is
    reachable below Streamline's own hook;
  - whether a Reflex `minimumIntervalUs` with DLSS-G caps the output rate or the base rate;
  - whether dxvk-nvapi honours `minimumIntervalUs` with DLSS-G on Linux.

## 6. Plan

`.opencode/plans/db5d8c0a-9ff0-46ca-b4d7-fa4768f1e014/implementation_plan_fps_limit_methods.md`, one task per commit, each
with its own in-game check against RTSS or MangoHud in the same scene.

## 7. Verification

Pending.
