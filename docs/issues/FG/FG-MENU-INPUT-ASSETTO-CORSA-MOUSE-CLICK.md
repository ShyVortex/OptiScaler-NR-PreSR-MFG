# Overlay Menu: Mouse Hover Works but Clicks Do Not Register (Assetto Corsa / CSP)

## 1. Overview & Environment

- **Report**: With OptiScaler's overlay menu open in Assetto Corsa, hovering a toggle highlights it, but clicking
  does nothing. Reported on the Heroic sideload install (`acs.exe`, OptiScaler `version.dll`) and also observed on
  Windows; the reporter also saw the game's cursor plus the ImGui software cursor while the menu was open.
- **Verified test environment** (checked before writing this report):
  - CachyOS Linux rolling (`/etc/os-release`: `NAME="CachyOS Linux"`), kernel `7.3.7-2-cachyos-eac`.
  - NVIDIA GeForce RTX 3060 (12 GB), driver `620.85.02` (`nvidia-smi`), Intel Core i5-12400F.
  - Heroic Games Launcher `2.22.4-2`, Proton `Proton-Wineland Latest`, Assetto Corsa launched through the
    `Dx11wDx12` bridge (DXVK for D3D11, vkd3d-proton for D3D12/DLSS-G, OptiFG with Ampere MFG internal mode).
  - The same click path applies to Windows, but the local reproduction and log capture were on this Linux/Proton setup.
- **Reference implementation**: [swimreapers/OptiScaler_DLSSNR@06f26f4c](https://github.com/swimreapers/OptiScaler_DLSSNR/commit/06f26f4c8f46b4d8c15ec6847a9e174f259f780c)
  ("Add files via upload"), which users reported fixing the issue on other OptiScaler builds. The semantic changes
  were ported to this branch; this build already had the reference patch's final `FeedImGui` button handoff and
  `IsKeyReleased` implementation.

## 2. Reported Symptoms and Log Evidence

- Hover highlighting works because OptiInput polls the absolute cursor position (`RealGetCursorPosSafe` /
  `ApplyExternalVirtualMouseLocked`) and publishes it through `FeedImGui`.
- The overlay opened and closed with Insert in the captured session.
- `OptiInput.log`-style health snapshots during menu-open frames show the input window is subclassed (`subclassed:yes`,
  `input:0x20066`), focused, and receiving mouse messages through the queue hook (`recvQueue:yes`, `recvWnd:no`).
- Instrumentation showed the exact failure sequence on a menu click:
  1. `WM_LBUTTONDOWN` reached `HandleWindowMessage` and `SetMouseDown(0, ..., blocked=1)` set
     `MouseButtons[0].Down = true`.
  2. Before the next `FeedImGui`, `PollInputFallbackLocked` ran. Its `PollMouseButtonLocked(VK_LBUTTON, 0, ...)`
     called `RealGetAsyncKeyStateSafe(VK_LBUTTON)`, which returned `0` (observed even while the physical/virtual
     button was still held in Wine), while `wasDown` was `true`.
  3. `SetMouseUpStateOnly(0, ...)` cleared `Down` again, so `FeedImGui` saw `Down == false` and never called
     `io.AddMouseButtonEvent(0, true)`.
- A second issue affects games like Assetto Corsa/CSP whose custom input pump derives legacy mouse-button and Insert
  messages by polling `GetAsyncKeyState` / `GetKeyState` / `GetKeyboardState`: while the menu was visible,
  `ShouldBlockVirtualKey` and `hkGetKeyboardState` returned zero for mouse virtual keys and `VK_INSERT`, so those
  synthetic messages were never produced for OptiInput to consume.

## 3. Issue Validity Assessment

Genuine OptiInput defect, not a game or user configuration error:

1. **Merging edge-polling with message state**: `PollInputFallbackLocked` keeps polling `GetAsyncKeyState` for all
   five mouse buttons and all 256 virtual keys on every frame because some games deliver input only through polling
   (DirectInput / engine polling, parent-window pumps, raw-input readers). The bug was in `PollMouseButtonLocked`
   itself: it treated `wasDown == true && down == false` as a release and called `SetMouseUpStateOnly`, clearing a
   press that had just come from a `WM_*BUTTONDOWN` message before `FeedImGui` could deliver it to ImGui. The fix
   must protect that pending message down without removing the polling fallback.
2. **Hiding synthetic-input virtual keys**: blocking `VK_LBUTTON..VK_XBUTTON2` and `VK_INSERT` in
   `GetAsyncKeyState` / `GetKeyState` / `GetKeyboardState` prevents AC/CSP's custom input path from generating the
   legacy messages that feed the menu. That visibility exception is only needed for Assetto Corsa (`acs.exe`) and
   must not apply globally, or every game that polls input would see clicks/keys used in the overlay. The menu key
   must follow `[Menu] ShortcutKey` (plus its Ctrl/Alt requirements), not a hard-coded `VK_INSERT`.
3. **Prior regression source in reference base**: earlier forks sampled `RealGetAsyncKeyStateSafe` again at the ImGui
   handoff, which can overwrite accumulated raw/message button state. This build already hands off
   `_state.MouseButtons[n].Down`; the regression test locks that in.

## 4. Applied Solution

Files changed:

- `OptiScaler/menu/input/input_system_internal.h`
  - `ButtonState::MessageDownUnconsumed` marks a window/queue mouse-down that ImGui has not consumed yet.
- `OptiScaler/menu/input/input_system.cpp`
  - `PollInputFallbackLocked` keeps polling buttons and virtual keys for subclassed and unsubclassed windows.
  - `PollMouseButtonLocked`: when a polled async-key "up" arrives while the menu is visible and the button is down
    with `MessageDownUnconsumed`, it returns without calling `SetMouseUpStateOnly`. Once `FeedImGui` has handed the
    down to ImGui, the flag clears and later polling releases work normally.
  - `IsAssettoCorsaPolledMenuKeyLocked`: returns true only for the `acs.exe` quirk
    (`GameQuirk::AssettoCorsaPolledMenuInput`) and only for `Config::ShortcutKey.value_or_default()` (plus Ctrl/Alt
    keys when `ShortcutKeyRequireCtrl` / `ShortcutKeyRequireAlt` is set).
  - `ShouldBlockVirtualKey`: mouse virtual keys and the configured menu key are only left visible for that quirk;
    all other games keep the original mouse/keyboard blocking behavior.
  - `FeedImGui`: clears `MessageDownUnconsumed` after handing button state to ImGui, on menu-invisible frames and on
    unfocused frames.
- `OptiScaler/menu/input/input_system_messages.cpp`
  - `HandleWindowMessage`: marks `MessageDownUnconsumed` on mouse-down messages; `SetMouseUp` and
    `ResetButtonBlockedStateLocked` clear it (also on menu hide/focus loss).
  - `hkGetKeyboardState`: quirk-gated preservation of mouse virtual keys and the configured menu key/modifiers;
    non-quirk games still have mouse keys zeroed when `shouldBlockMouse` is true and all other keys zeroed normally.
  - Removed the four redundant `overlay mouse message ...` / `overlay Insert ...` `LOG_DEBUG` lines; the existing
    `OPTIINPUT_LOG_VERBOSE` diagnostics remain.
- `OptiScaler/misc/Quirks.h` / `OptiScaler/dllmain.cpp`
  - Added `GameQuirk::AssettoCorsaPolledMenuInput` and `QUIRK_ENTRY("acs.exe", ...)`; `printQuirks` reports it.
- `tests/menu_input_assetto_unit.cpp`: rewritten assertions/model covering fallback polling preservation, the
  message-down/polled-up guard, FeedImGui handoff and clearing, quirk gating, configured shortcut + modifiers,
  removal of redundant debug logs, and normal blocking for non-ACS games.

Trade-off: only `acs.exe` keeps mouse virtual keys and its configured menu shortcut modifiers visible while the
overlay is open; all other games block them as before. The generated Win32 mouse/menu-key messages are still
consumed from the queue before the game WndProc, and other keys stay hidden. No other input paths (raw input,
DirectInput, XInput, GameInput) were changed.

## 5. Verification

- Build:
  `source ~/msvc/bin/x64/msvcenv.sh && msbuild OptiScaler.sln /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0.26100.0 /v:minimal`
  → exit code `0`, no compile errors.
- Unit test:
  `g++ -std=c++20 -Wall -Wextra -o /tmp/menu_input_assetto_unit tests/menu_input_assetto_unit.cpp && /tmp/menu_input_assetto_unit`
  → all checks passed (including fallback polling preservation, pending message-down guard, quirk gating, and
  configured shortcut key).
- Regression suites: `tests/wndproc_lost_chain_unit.cpp`, `tests/menu_window_owner_unit.cpp`,
  `tests/fixes_regression_guard_unit.cpp` passed.
- In-game: built `OptiScaler.dll` deployed as `/home/nassar/Games/Assetto Corsa/version.dll`; the reporter manually
  tested opening the menu and clicking toggles in Assetto Corsa and confirmed it works on the earlier branch revision.
  This revision keeps the same click path without the global polling gate/key exposure; re-check in Assetto Corsa on
  Windows and Linux after the review changes is recommended (not performed on this Linux build host).
