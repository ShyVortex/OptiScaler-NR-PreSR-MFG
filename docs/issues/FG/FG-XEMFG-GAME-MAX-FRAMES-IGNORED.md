# Frame Generation: XeMFG `Source=Game` Ignores `MaxInterpolatedFrames`

## 1. Overview & Environment

- **Found by:** the maintainer on 2026-12-20, while recording the FPS limiter runs (`docs/issues/FG/FG-FPS-LIMIT-METHOD-PER-CASE.md`, on `feat/fps-limit-methods`).
- **Environment** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`):
  - CachyOS (`ID=cachyos`; `NAME` reads `SteamOS (Rolling)`), kernel `7.3.9-1-cachyos-eac`;
  - NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver `620.85.02`, 16 GiB;
  - The Last of Us Part II (D3D12, Streamline DLSS-G), Steam / Proton;
  - OptiScaler build `dcd0838d` (`feat/fps-limit-methods`).
- **INI at the time:** `[XeMFG] UnlockMFG=true`, `Source=Game`, `MaxInterpolatedFrames=4`.

## 2. Symptoms

- The maintainer's report:

  > "max interpolated frames, I set it to 4, but in the game I could see the option for 5. So I don't think it does
  > anything currently."

- The game's frame generation list went up to 6X.
- The log shows the game asking for 6X and getting it: `XeFG_Dx12::SetInterpolatedFrameCount ... count: 5` at
  18:46:14. The pacing statistics of that session confirm 6X.

## 3. Validity Assessment

This is an OptiScaler bug, not a misconfiguration. `MaxInterpolatedFrames` is documented in `OptiScaler.ini` as the
maximum "allowed in XeFG and advertised to Streamline/in-game menus". With `Source=Game` it is neither.

- `Source=OptiScaler` is not affected. There OptiScaler picks the count itself: `FGXeFGInterpolationCount` is set from
  `MaxInterpolatedFrames` at startup (`dllmain.cpp`), or Dynamic MFG uses it as the ceiling.

## 4. Root Cause (call graph, checked on `main` `f0b08a92`)

### 4.1 The provider ceiling is 5, by design

- `XeMfgLoader::TryApply` always patches `libxess_fg.dll` with `kMaxSupportedFrames` (5) and stores it in
  `g_status.ConfiguredCeiling`. The INI value is not read there.
- This is deliberate (`ff631e1d`, `FG-XEMFG-STARTUP-CEILING-AND-BURST-PACING.md` §3.1):
  - the provider copies the `U4` value into the swapchain context (`+0x140`) in
    `xefgSwapChainD3D12InitFromSwapChainDesc`;
  - a later `xefgSwapChainSetNumInterpolatedFrames` above that value fails with `INVALID_ARGUMENT`;
  - a startup ceiling taken from the config permanently capped 4X–6X.
- **So the provider ceiling must stay 5.** The fix cannot be "patch with the INI value at startup".

### 4.2 Everything the game sees comes from the provider ceiling

`XeMfgLoader::EffectiveMax` returns `max(native, UnlockedMax())`, and `UnlockedMax()` is `ConfiguredCeiling` = 5. Every
value reported to the game goes through it:

| Place | What it reports |
|---|---|
| `Streamline_Hooks.cpp` `dummy_slDLSSGGetState` | `numFramesToGenerateMax` (struct v2+) |
| `hkslDLSSGGetState`, `FGInput::DLSSG` / no original branch | `numFramesToGenerateMax` (struct v2+) |
| `hkslDLSSGGetState`, after the original call (`FGInput::DLSSG` path) | `numFramesToGenerateMax` (struct v2+) |
| `hkslDLSSGGetState`, after the original call | `state.dlssgMfgMax` |
| `hkslDLSSGSetOptions` (Streamline 2.7.1+) | `state.dlssgMfgMax` |
| `NVNGX_Parameter.cpp` (`xeMfgActive` branch) | `DLSSG.MultiFrameCountMax` and `state.dlssgMfgMax` |

`state.dlssgMfgMax` is also the clamp of OptiScaler's own "Override DLSSG Ratio" (`hkslDLSSGSetOptions`), so that
override can reach 6X too.

### 4.3 Nothing caps the game's request

- With `Source=Game`, `dllmain.cpp` sets `FGInput=DLSSG`, `FGOutput=XeFG`.
- In `hkslDLSSGSetOptions` → `submitOptions`, the result is `eOk` without calling `o_slDLSSGSetOptions`, because
  `activeFgInput == FGInput::DLSSG`. **The game's options never reach Streamline in this mode**, so there is nothing to
  forward and nothing to clamp there.
- The XeFG branch then passes `newOptions.numFramesToGenerate` (0 for `eOff`) to
  `currentFG->SetInterpolatedFrameCount`. This is the **only** place a game's count reaches XeFG (checked: every
  `SetInterpolatedFrameCount` / `RequestInterpolatedFrameCount` caller).
- `XeFG_Dx12::SetInterpolatedFrameCount` clamps only to `max(_maxInterpolationCount, 5)` while XeMFG is on.
- The same branch sets `dlssgDetectedInterpolationCount`, `FGXeFGInterpolationCount` (volatile) and, after it,
  `ReflexHooks::setDlssgFrameCount(newOptions.numFramesToGenerate)`. A clamp has to feed all three, or Reflex and the menu
  would report a count XeFG does not run.
- The direct-NGX evaluate path (`NVNGX_DLSS_Dx12.cpp`, `ResolveDlssgEvaluationMaximum`) does not feed XeFG and only knows
  the RTX 40 unlocker. Only `DLSSG.MultiFrameCountMax` in `NVNGX_Parameter.cpp` matters for this issue.

### 4.4 The menu slider is the only thing that applies the INI value

- `menu_common.cpp`, "Max Interpolated Frames##xemfg": `XeMfgOffPolicy::OnSliderChange` returns `setCeiling` and
  `requestCount`, so a move calls `XeMfgLoader::SetMaxGeneratedFrames(n)` (rewrites `U3`/`U4`/`U5` and
  `ConfiguredCeiling`) and queues `RequestInterpolatedFrameCount(n)`.
- With `Source=Game` that has two more defects:
  - **It forces the count.** Moving the slider to 4 makes XeFG run 5X even when the game chose 2X. The game and Reflex
    still think 2X until the game's next options change.
  - **It can lock the provider.** Lowering `U4` means a swapchain created afterwards gets `+0x140 = n`, and raising the
    slider later on that swapchain is refused by the provider: the `ff631e1d` failure, reached through the menu.

### 4.5 Side finding: two different defaults

- `Config.h`: `XeMfgMaxFrames { 2 }`; `dllmain.cpp` uses `value_or(2)` for `Source=OptiScaler`.
- `OptiScaler.ini` ("Default (auto) is 3"), the menu (`value_or(XeMfgOffPolicy::DefaultFrames)` = 3) and `.agents/CONTEXT.md`
  say 3.
- With `MaxInterpolatedFrames=auto`, `Source=OptiScaler` starts at 3X while the menu shows 4X.
- **Decision (2026-12-21): 3 (4X) everywhere.** `Config.h` now defaults to 3 and `dllmain.cpp` reads
  `value_or_default()`. With `MaxInterpolatedFrames=auto`, `Source=OptiScaler` now starts at 4X, as the INI and the menu
  always said.

## 5. Audit of Earlier Attempts

- **Never patch the provider with the INI value at startup** (`ff631e1d`, §4.1).
- **Rule §8:**
  - `SetMaxGeneratedFrames` keeps rewriting `U3`/`U4`/`U5` live, and the slider stays live. Never make the ceiling
    session-immutable.
  - The menu never calls into the FG runtime directly: counts are queued (`RequestInterpolatedFrameCount`).
  - `SetInterpolatedFrameCount` never takes `fg->Mutex`.
  - With Dynamic MFG the slider writes no `FGXeFGInterpolationCount`.
- **Pattern to follow: the RTX 40 unlocker** (`framegen/dlssg/AdaMfgCeiling.h`, rule §4). The patch opens 5 frames; the
  value reported to the game is a separate ceiling. It is a ceiling, never a forced count.

## 6. Solution (approved 2026-12-21)

Split the two meanings of "ceiling".

1. **Provider ceiling: unchanged.** 5 at startup. `SetMaxGeneratedFrames` and its live rewrite stay for
   `Source=OptiScaler` and Dynamic MFG.
2. **Game-facing maximum (new).** For `Source=Game`, the maximum OptiScaler reports is
   `min(provider effective max, MaxInterpolatedFrames)`, read live from `XeMfgMaxFrames`.
   - One pure function, `XeMfgGameCeiling::GameFacingMax(providerEffectiveMax, configuredMax, sourceIsGame)`, in
     `OptiScaler/framegen/xefg/XeMfgGameCeiling.h`.
   - A failed or rolled-back patch still gives 1. `Source=OptiScaler` gets the provider value unchanged.
   - Used at every place in §4.2. `EffectiveMax` itself stays the provider value, so the `XeFG_Dx12` clamps and
     `CreateSwapchain` keep their behaviour.
3. **Request clamp.** In the XeFG branch of `hkslDLSSGSetOptions`, the count given to `SetInterpolatedFrameCount` is
   capped at the game-facing maximum, logged once per value change. `eOff` → 0 stays.
   `dlssgDetectedInterpolationCount`, `FGXeFGInterpolationCount` and `ReflexHooks::setDlssgFrameCount` use the clamped
   value. Nothing is forwarded to Streamline in this mode (§4.3), so nothing else changes.
4. **Menu.** With `Source=Game` the slider sets only the game-facing maximum (saved as now).
   - **No `SetMaxGeneratedFrames` call with `Source=Game`** (user decision, 2026-12-20). This removes the §4.4 lock.
   - A count is queued through `RequestInterpolatedFrameCount` only when the game's current count is above the new
     maximum, never to raise it.
   - The help text says it is the maximum offered to the game; the game may need its FG menu reopened to show the new
     list.
   - `Source=OptiScaler` keeps today's behaviour, Off included.

## 7. Verification

- **Task 2:** `OptiScaler/framegen/xefg/XeMfgGameCeiling.h` (`ConfiguredMax`, `GameFacingMax`, `ClampRequest`) and
  `tests/xemfg_game_max_frames_unit.cpp`, 7/7 PASS. Not wired yet. Existing XeMFG tests still pass (off switch, menu
  exclusion, SR, loader, Dynamic MFG, off reason, Streamline MFG).
- **Task 3:** `XeMfgLoader::GameFacingMax(native)` (= `EffectiveMax`, lowered with `Source=Game`, config read live)
  replaces `EffectiveMax` at the six places of §4.2. The test's wiring check (Test 8) passes, 8/8. The `MfgUnlock` lines
  are unchanged; `streamline_mfg_options`, `ada_mfg_streamline_caps`, `xefg_mfg_streamline`, `ngx_parameter_dlssg` and
  `streamline_dlssg_hook_ownership` still pass. `tests/xemfg_config` (MSVC only) was not run here.
- **Task 4:** the XeFG branch of `hkslDLSSGSetOptions` caps the game's count with `ClampRequest(requested,
  GameFacingMax(1))` while XeMFG runs, and logs `XeMFG: game asked for NX, capped at MX ...` once per change. The capped
  count feeds `SetInterpolatedFrameCount`, `dlssgDetectedInterpolationCount`, `FGXeFGInterpolationCount` and
  `ReflexHooks::setDlssgFrameCount` (`reflexFrameCount`); eOff still gives 0. Test 9 passes, 9/9.
  `tests/reflex_fg_count_flap_unit.cpp` Test 5 now checks the `reflexFrameCount` form (same intent: eOff gives 0). All 12
  tests that read `Streamline_Hooks.cpp` pass.
- **Task 5:** with `Source=Game` the slider saves `MaxInterpolatedFrames` and, through
  `XeMfgGameCeiling::CountToQueueOnNewMax`, queues a count only to bring a running count down. It no longer calls
  `SetMaxGeneratedFrames` or writes `FGXeFGInterpolationCount`. The `Source=OptiScaler` branch is unchanged. New line
  "Offered to the game: up to NX" and new help text. Tests 10–11 pass, 11/11. Two source-shape checks were updated with
  the same intent: `xefg_menu_multiplier_queue_unit` (5 queueing sites) and `xemfg_dynamic_mfg_unit` (indentation).
  All XeMFG / XeFG tests and every test reading `menu_common.cpp` or `Streamline_Hooks.cpp` pass. Not compiled with
  MSVC yet: the Task 6 build does that.
- **Task 6, test build:** `0.10.17-pre2` (`0702bc41`), Build (No Signing) run 50770364757: success (first MSVC compile).
- **Task 6, Linux (maintainer, 2026-12-21):** `Source=OptiScaler` regression run on the environment of §1: no
  regressions, behaves as before.
- **Task 6, Windows (maintainer, 2026-12-21):** `Source=Game` confirmed in game in The Last of Us Part II and Lost
  Soul Aside: the game's list stops at the configured maximum, and the slider works live. Both logs are from
  `v0.10.17-pre2 (0702bc4)`, all five patches applied, ceiling 5:
  - TLOU2: `MaxInterpolatedFrames: 3` at start. The game ran 3X, was turned off and on twice
    (`eOff` → count 0, `eOn` → 2); no count above the maximum.
  - Lost Soul Aside: `MaxInterpolatedFrames: 3` at start, a `ResizeBuffers` swapchain change, then counts 3, 2, 3, 1,
    2, 1, 2, 3 within a minute. Two of the count-1 sets come right before the game's own 1, which fits the slider
    bringing a running count down (`CountToQueueOnNewMax`).
  - Neither log has `cannot be greater than the maximum`, an XeFG `INVALID_ARGUMENT` or a `capped at` line: the game
    never asked above what it was offered. The only errors are Streamline's OTA manifest lines, as before.
