# XeMFG Source=OptiScaler: Off Switch, Force UI Recomposition, Dynamic MFG

## 1. Overview & Environment

- **Request**: maintainer feature request (2026-12-10) for XeMFG with `[XeMFG] Source=OptiScaler`:
  1. an "Off" position in the multiplier, so frame generation can be stopped in game;
  2. a "Force UI Recomposition" toggle against UI flicker, behaving like DLSS-G preset B;
  3. Dynamic MFG: choose the generated-frame count to reach a target FPS.
- **Analysis environment** (verified by command): CachyOS, kernel 7.3.8-1-cachyos, NVIDIA GeForce RTX 3080 Ti
  Laptop GPU, driver 580.196.07; GCC 16.2.1, clang-format 23.1.5.
- **Branch**: `feat/xemfg-optiscaler-source-controls`, commits `6a3c362d` (Off), `5e8dee34` (UI recomposition),
  `fd79ff63` (Dynamic MFG), `a71ef121` (test build v0.10.9-pre4).
- **Status**: in-game check by the maintainer on v0.10.9-pre4 (section 7). Force UI Recomposition: partial
  (flicker reduced, not gone). Dynamic MFG: works in the one game tested. HUDFix "Extended" removed from the
  section after it crashed the game. Off: not reported on yet.

All three features apply only while XeMFG runs this session with `Source=OptiScaler` (`FGInput::Upscaler`). With
`Source=Game` the game owns the multiplier, its on/off switch and its hudless tags, and nothing changes there.

## 2. Reported Symptoms

1. The "Max Interpolated Frames" slider runs 1..5. The only way to stop frame generation was to disable XeMFG and
   restart the game.
2. UI elements flicker while XeMFG generates frames from the upscaler's inputs, and more at low base frame rates.
3. The multiplier is fixed. A scene that reaches the display rate at 2X still runs at the selected 4X, with the extra
   latency and artifacts of generated frames it does not need.

## 3. Validity Assessment

### 3.1 Off switch: valid gap

- The slider and `XeMfgMaxFrames` were clamped to 1..5 (`menu_common.cpp`, `Config.cpp`).
- XeFG has a count-0 "warm passthrough" (`961a19d3`, `XeFG_Dx12::SetInterpolatedFrameCount(0)`), but it was made for
  Streamline `eOff`. On Upscaler input, `XeFG_Dx12::EvaluateState` calls `Activate()` on an inactive XeFG every
  frame (`activeFgInput == FGInput::Upscaler && !IsPaused() && !IsActive()`), so it would undo itself. It is
  **not** used for Off.

### 3.2 UI flicker: valid, root cause found

- On Source=OptiScaler XeFG receives a hudless image only from HUDFix (`Upscaler_Inputs_Dx12::UpscaleEnd`). HUDFix
  is off by default, and its controls are hidden while XeMFG runs (FG-XEMFG-SR-FULLSCREEN-AND-MULTIPLIER.md).
- `[XeFG] UIComposition` is off by default, and `XeFG_Dx12::Dispatch` applies it only with a hudless image.
- So XeFG interpolates the HUD together with the scene. At a low base rate each generated frame spans more motion,
  so the HUD artifacts are larger.

**Limit.** XeSS-FG recomposes the UI only from a hudless image (`XEFG_SWAPCHAIN_UI_MODE_BACKBUFFER_HUDLESS`) or from
a UI texture plus alpha (`xefg_swapchain.h`). With the upscaler as the only input, HUDFix is the only source of
either. The toggle is therefore the closest XeFG gets to DLSS-G preset B, and it works only in games where HUDFix
finds a hudless candidate.

### 3.3 Dynamic MFG: valid feature, no prior attempt

- XeFG has no dynamic mode. On Source=OptiScaler, OptiScaler owns the count.
- No earlier attempt was found in `docs/issues/` or the git log.
- The DLSS-G dynamic mode (`FGDLSSGForceDMFG`, `FGDLSSGFramerateTargetDMFG`) is Streamline's own and does not reach
  XeFG.

## 4. Root Cause / Design Constraints Respected

- **Rule §8, menu never calls into XeFG** (FG-XEFG-MENU-MULTIPLIER-FREEZE.md). The menu only stores settings. Counts
  are applied on the game's present thread: queued through `RequestInterpolatedFrameCount`, or set by the
  controller in `XeFG_Dx12::Present`.
- **Rule §8, live multiplier changes never call `Deactivate()`.** Dynamic MFG changes the count through
  `SetInterpolatedFrameCount`, like a queued menu count. The XeMFG ceiling patch (`SetMaxGeneratedFrames`) stays at
  the slider's value and is not rewritten on every change.
- **Pure render time** (FG-XEMFG-RESONANT-LOCK-AND-TIMING-DECOUPLING.md, FG-XEMFG-2X-RENDER-TIME-NOT-MEASURED.md).
  Dynamic MFG reads `XeFGPacing::RenderTimeMs()`, which already excludes the pacing waits. It never feeds anything
  back into the pacing engine.
- **The FPS-cap line in `XeFG_Dx12::Present` is unchanged** (FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md). The tests
  `fps_limit_external_mode_unit` and `fps_limit_resync_unit` check it.

## 5. Solution

### 5.1 Off position (`XeMfgOffPolicy.h`)

- The slider runs `Off, 1 .. 5` when XeMFG owns on/off (XeMFG active this session and Source=OptiScaler).
- Off sets `FGEnabled` as a volatile value. That is the live on/off path of upscaler-fed FG: `EvaluateState`
  deactivates XeFG and resets the hudless capture (`clearCapturedHudlesses`, `Hudfix_Dx12::ResetCounters`). The
  FPS limiter counts 1X while FG is inactive (`FrameLimitPolicy::OutputMultiplier`).
- Off is never saved: `MaxInterpolatedFrames` keeps the last count, and the next start runs with it.
- Off leaves the saved count, the ceiling patch and the frame count untouched. Leaving Off sets `FGEnabled` back on
  and queues the count.
- The status line reads "In-Game Multiplier: Off (turned off below)".

### 5.2 Force UI Recomposition (`XeMfgUiPolicy.h`, `[XeMFG] ForceUIRecomposition`, default off)

- When the toggle is on and nothing blocks it, `XeMfgLoader::SyncUiRecomposition` forces two volatile values:
  `FGHUDFix = true` and `FGXeFGUIComposition = true`. XeFG's UI mode is left at AUTO (zero-initialised), which
  becomes BACKBUFFER_HUDLESS once a hudless image arrives.
- Unchecking restores the user's own `[OptiFG] HUDFix` and `[XeFG] UIComposition` from `value_for_config()`. Neither
  is ever saved over.
- The sync runs at the top of `XeFG_Dx12::EvaluateState` on the game thread, where the swapchain interop is known.
  It acts only when the wanted state changes. On a change it sets `clearCapturedHudlesses` and `fgChanged`, like the
  OptiFG HUDFix checkbox; the `fgChanged` branch of the same call deactivates and pauses for 10 frames.
- It is blocked by `[OptiFG] DisableHUDFix` and the game quirk `DisableHudfix`, which `CheckQuirks` applies after
  the XeMFG auto-config, so known HUDFix crash games stay protected.
- It is also blocked on the D3D11 bridge (`swapchainInteropApi != None`). HUDFix never runs there, and a forced
  `FGHUDFix` would turn off XeFG's backbuffer / subrect tagging (`XeFG_Dx12.cpp`, `if (!FGHUDFix)`), for example in
  Metro 2033 Redux.
- Without a hudless image, XeFG keeps dispatching at Present without composition. Frame generation never stops
  because HUDFix found nothing.
- The menu shows "Hudless: captured (UI recomposed)" or "Hudless: not found yet (UI not recomposed)", plus the
  HUDFix Limit and the hudless candidate window ("Res").
- HUDFix "Extended" is **not** offered here and is forced off (volatile) while recomposition is forced; unchecking
  restores the user's own `[OptiFG] HUDFixExtended`. In the pre4 test it crashed the game and nearly took the whole
  system down with it (section 7).

### 5.3 Dynamic MFG (`XeMfgDynamicPolicy.h`, `[XeMFG] DynamicMFG`, `DynamicTargetFps`)

- **Target**: `DynamicTargetFps`, or the refresh rate of the game window's monitor when it is 0
  (`Util::GetActiveRefreshRate`, re-read every 5 s; 60 if unknown). An OptiScaler FPS limit lowers the target to the
  limit.
- **Choice**: the fewest frames `n` in `[1, MaxInterpolatedFrames]` with `(n + 1) * 1000 / renderMs` at or above
  the target. Dynamic MFG never picks Off: with no generated frame there is no render-time sample, and Off is the
  user's choice.
- **Stepping**:
  - one step per decision, at most one decision every 0.5 s;
  - a 1 s cooldown after every change, so the 15-sample pacing median holds samples of the new count;
  - step up when the output is more than 5 % under the target;
  - step down only when `n - 1` would still clear the target by 5 % at the *current*, higher render time. This is
    conservative: fewer frames also cost less GPU time.
- **Under an FPS limit**: the measured time includes the limit's own wait, so the headroom for fewer frames cannot
  be measured. A step down is then a probe. It is kept when the output still reaches the target. Otherwise it is
  undone, and the next probe waits twice as long (5 s, then up to 60 s).
- **Ceiling**: while Dynamic MFG runs, the multiplier slider is only the ceiling. A lower ceiling applies at once.
  The slider then no longer writes `FGXeFGInterpolationCount`: `Dispatch` would apply the ceiling for a frame.
  Turning Dynamic MFG off queues the slider's fixed count.
- **Interaction**: Off from the slider wins over Dynamic MFG. Each change is logged as
  `XeMFG Dynamic MFG: a -> b generated frames (render … ms, output … -> target … fps[, probe])`.

## 6. Test Verification

New tests (g++ 16.2.1, `-std=c++20 -Wall -Wextra`):

| Test | Result |
|---|---|
| `tests/xemfg_off_switch_unit.cpp` | 6/6 PASS |
| `tests/xemfg_ui_recomposition_unit.cpp` | 7/7 PASS |
| `tests/xemfg_dynamic_mfg_unit.cpp` | 10/10 PASS (controller simulated against a GPU model, capped and uncapped) |

Changed test:
- `tests/xefg_menu_multiplier_queue_unit.cpp` counts four menu sites that queue a count (was three). The new site is
  Dynamic MFG off. It still asserts that the menu makes no direct `SetInterpolatedFrameCount` call.

Regression sweep, 44 tests, all PASS:
- every `xemfg_*`, `xefg_*`, `fps_limit_*`, `frame_limit_*`, `vsync_*`, `reflex_*`, `xell_*`, `mfg_*` and `menu_*`
  test, plus `optifg_xefg_*`, `nvsmooth30_fsr_*`, `streamline_mfg_*` and `turing_menu_*`;
- three of them need extra include paths: `menu_header_width_unit` and `menu_viewport_unit` (bundled ImGui and
  FreeType) and `mfg_parameter_sanitization_unit` (NGX headers).

`clang-format 23 --dry-run --Werror` and the UTF-8 BOM check are clean on every changed C++ file.

**Not verified**: MSVC build (CI `Build (No Signing)` on the branch) and in-game behaviour. To check in game:
1. **Off**: the slider at Off stops FG (FPS falls to base, no debug markers); moving it back resumes at that count
   without a restart.
2. **Force UI Recomposition**: the menu shows "Hudless: captured"; UI flicker is gone or reduced at a low base rate.
   Note the game and the HUDFix Limit used.
3. **Dynamic MFG**: the log shows `XeMFG Dynamic MFG:` lines; the multiplier settles and stays put in a steady
   scene. Check uncapped and with an OptiScaler FPS limit.

## 7. In-Game Results (maintainer, v0.10.9-pre4, 2026-12-10)

- **Force UI Recomposition**: HUDFix Limit 1 to 3 reduces UI flicker slightly; it does not remove it. Accepted as
  a first step; improvements wait for user feedback.
- **HUDFix "Extended"** (offered in pre4 under this section): crashed the game, and nearly the whole system.
  Removed from the section and forced off while recomposition is forced.
- **Dynamic MFG**: works in the one game tested.
- **Off**: not reported on.

### 7.1 Unrelated issues found during the test (not caused by these features; open)

These were seen with Source=OptiScaler only. With Source=Game the earlier fixes hold
(FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md, FG-RTSS-XEFG-PACING-PROTECTION.md).

1. **Display VBlank Sync (Extra Pacing)** loses a few FPS for no clear reason.
2. **OptiScaler's own FPS limit** paces badly and the game stutters. The same limit set in RTSS does not stutter.

Both need a separate investigation; nothing was changed for them here.
