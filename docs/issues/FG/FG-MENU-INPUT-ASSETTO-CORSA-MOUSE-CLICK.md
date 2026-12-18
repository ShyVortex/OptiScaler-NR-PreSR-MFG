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

1. **Merging edge-polling with message state**: `PollInputFallbackLocked` polled `GetAsyncKeyState` for all five mouse
   buttons and all 256 virtual keys every frame even when the input HWND was subclassed and receiving Win32 messages.
   `PollMouseButtonLocked` treats `wasDown == true && down == false` as a release and clears the state, so a message
   down could be erased before ImGui saw it. Absolute cursor position polling is safe and still needed for hover.
2. **Hiding synthetic-input virtual keys**: blocking `VK_LBUTTON..VK_XBUTTON2` and `VK_INSERT` in
   `GetAsyncKeyState` / `GetKeyState` / `GetKeyboardState` prevents AC/CSP's custom input path from generating the
   legacy messages that feed the menu. The generated Win32 messages are still consumed from the queue before
   `DispatchMessage`, so the game WndProc does not receive them while the overlay is open.
3. **Prior regression source in reference base**: earlier forks sampled `RealGetAsyncKeyStateSafe` again at the ImGui
   handoff, which can overwrite accumulated raw/message button state. This build already hands off
   `_state.MouseButtons[n].Down`; the regression test locks that in.

## 4. Applied Solution

Files changed:

- `OptiScaler/menu/input/input_system.cpp`
  - `PollInputFallbackLocked`: button and virtual-key `GetAsyncKeyState` polling now runs only inside
    `if (!_state.WndProcSubclassed)`. Cursor-position polling stays outside and runs for every window. This also
    removes the 256-key polling loop on the normal subclassed Win32 path (more efficient while fixing the clobber).
  - `ShouldBlockVirtualKey`: returns `false` early for mouse virtual keys and `VK_INSERT` before taking
    `_state.Mutex` (slightly more efficient than taking the lock first), leaving other keyboard blocking intact.
- `OptiScaler/menu/input/input_system_messages.cpp`
  - `hkGetKeyboardState`: keeps `VK_INSERT` and mouse virtual keys visible while zeroing other keyboard state; removed
    the second block that zeroed `VK_LBUTTON..VK_XBUTTON2`.
  - Added debug logs for overlay mouse down/up and Insert down/up messages, matching the reference commit.
- `tests/menu_input_assetto_unit.cpp`: source + model assertions covering the polling gate, cursor poll preservation,
  virtual-key visibility, ImGui handoff, `IsKeyReleased`, and the old-vs-fixed polling clobber replay.

Trade-off: while the overlay is visible, a game that directly polls `GetAsyncKeyState` / `GetKeyState` /
`GetKeyboardState` can still see mouse buttons and `VK_INSERT` (required for AC/CSP to synthesize messages). The
generated Win32 mouse/Insert messages remain consumed from the queue before the game WndProc, and all other keys stay
hidden. No other input paths (raw input, DirectInput, XInput, GameInput) were changed.

## 5. Verification

- Build:
  `source ~/msvc/bin/x64/msvcenv.sh && msbuild OptiScaler.sln /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0.26100.0 /v:minimal`
  → exit code `0`, no compile errors.
- Unit test:
  `g++ -std=c++20 -Wall -Wextra -o /tmp/menu_input_assetto_unit tests/menu_input_assetto_unit.cpp && /tmp/menu_input_assetto_unit`
  → all checks passed.
- Regression suites: `tests/wndproc_lost_chain_unit.cpp`, `tests/menu_window_owner_unit.cpp`,
  `tests/fixes_regression_guard_unit.cpp` passed (see PR checks).
- In-game: built `OptiScaler.dll` deployed as `/home/nassar/Games/Assetto Corsa/version.dll`; the reporter manually
  tested opening the menu and clicking toggles in Assetto Corsa and confirmed it works. Log shows paired
  `overlay mouse message down button:0 ... blocked:1` / `up ... blockedDown:1` messages while the menu is visible.
