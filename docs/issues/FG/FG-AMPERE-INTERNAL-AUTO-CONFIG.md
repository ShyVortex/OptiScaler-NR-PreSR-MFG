# Frame Generation: Internal Mode of the RTX 20/30 MFG Unlocker Sets Itself Up

## 1. Overview & Environment

- **Requested by:** the maintainer, 2026-12-28.
- **Builds:** 0.10.19-pre1 to 0.10.19-pre4, branch `feat/ampere-internal-auto-config`.
- **Development system** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`): SteamOS (Rolling) with `ID=cachyos`,
  kernel `7.4.0-5-cachyos-eac`, NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver `620.85.02`.
- **Status:** confirmed by the maintainer in The Last of Us Part II on Windows, 0.10.19-pre2 to pre4: Internal mode with the
  `upscaler` and `fsrfg` inputs, FSR FG switched on during the game, External mode, and both XeMFG sources.

## 2. Reported Issue

Selecting `[DLSSG] AmpereMfgMode=Internal` was not enough. The user also had to set `FGOutput=dlssg`, FG enabled and an FG
input by hand. XeMFG does this by itself. Switching from Internal to External, XeMFG or off should set the values up again.

## 3. Validity Assessment

Valid: a missing feature and two defects.

1. **Internal only checked its settings.** With one missing, startup turned FG off for the session and `AmpereMfgLoader`
   did not load the mod.
2. **External mode left `[FrameGen] External=true` in the INI.** Internal corrected it on every start, and XeMFG stayed
   locked until External was unticked by hand.
3. **The XeMFG menu switch changed the running session** (`state.activeFgInput` / `activeFgOutput`), also when that session
   ran DLSS-G output or External FG. Fixing point 2 makes this easier to reach.

Audit: Internal came with `7f1c15fc`. No earlier attempt at automatic setup in `docs/issues/` or the git history.

## 4. Solution

The rules are in `OptiScaler/framegen/dlssg/AmpereInternalPolicy.h`.

- **Startup (`dllmain.cpp`):** FG on, `FGOutput=dlssg`, no Nvngx replacement, External off, `ForceXeLL` off. All are volatile
  values: they last for the session and are never saved.
- **FG input:**

| Saved `FGInput` | Used |
|---|---|
| `auto`, `nofg` | upscaler |
| `dlssg`, `fsrfg`, `fsrfg30` | the saved value |
| the same with `FGOutput=xefg` | upscaler (the XeMFG menu saves `dlssg` + `xefg`) |
| `nvngxfg` | upscaler, with a log warning (it excludes DLSS-G output) |

- **No automatic fallback for a custom input without frames.** The input is fixed at startup, menus and loading screens
  generate no frames either, and an NGX failure looks the same. The menu shows a note and a button instead.
- **Menu:** the FG Input / Output / Nvngx selection is hidden while Internal runs or is chosen. A status line replaces it.
- **Leaving:** `External` is cleared when the unlocker is switched off or set to Internal. A value set by hand before
  enabling the unlocker can't be told apart and is cleared too. A saved `FGOutput=dlssg` without a replacement is reset
  when RTX 20/30 is left without an unlocker, because it can't run there.
- **FG on/off** lasts for the session in Internal mode.
- **XeMFG:** `XeMfgLoader::EnabledForSession()` stays false for a session that started with External FG or Internal mode, and
  the menu then only stores the XeMFG settings.

## 5. Known Limits

- This sets the mode up; it does not change whether DLSS-G runs. On Linux, NGX refused DLSS SR and DLSS-G with
  `0xbad0000b` in Metro 2033 Redux (`FG-OWN-STREAMLINE-NVAPI-NOT-HOOKED.md`, section 8.3). On Windows it runs in The Last
  of Us Part II.
- With the Linux 2X fallback, Internal is not used and the mod is not loaded, as before.

## 6. Verification

- Unit test: `tests/ampere_internal_auto_config_unit.cpp` (10 tests). `tests/xefg_menu_multiplier_queue_unit.cpp` now expects
  four queue sites, because the duplicated XeMFG menu setup is one function.
- In game: see the status in section 1. The planned checks were Internal from a clean INI; Internal to External, to XeMFG and to off, with the INI checked after
  each; a custom `FGInput`; XeMFG on its own as a regression check.

## 7. Launch Crash in The Last of Us Part II (0.10.19-pre1)

**Reported:** the maintainer, 2026-12-29, Windows, RTX 3080 Ti Laptop GPU, driver 621.47. After choosing Internal in the menu
and restarting, the game crashed at launch, 3 of 3 times.

**Validity:** an OptiScaler defect. It is older than this feature: any setup with `FGOutput=dlssg` and an input other than
`dlssg` has it. Internal mode's automatic setup made that combination the default one. The mod, the INI and the NGX error
`0xbad0000b` play no part: OptiScaler's own Streamline session had started and reported up to 5 generated frames.

**Cause:**

1. With `FGOutput=dlssg`, `hkslInit` removes DLSS-G from the features the game's Streamline loads.
2. Streamline still loads `sl.dlss_g.dll`, asks it for `slOnPluginLoad` and `slIsSupported`, logs `Ignoring plugin
   'sl.dlss_g'` and calls `FreeLibrary` (seen in the disassembly of `sl.interposer.dll`).
3. On the second query, `hkdlssg_slGetPluginFunction` stored the plugin's `slDLSSGGetState` and `slDLSSGSetOptions`.
4. The game calls `slDLSSGGetState` right after `slSetD3DDevice` (seen in the disassembly of `tlou-ii.exe`).
   `hkslDLSSGGetState` answered by itself only for `FGInput=dlssg` or a null pointer, so it called into the dropped plugin.

All three logs end at that point. There was no crash dump, so the faulting address itself was not seen.

**Solution** (`OptiScaler/hooks/GameDlssgPluginPolicy.h`):

- `hkslInit` latches that it removed the feature. The stored plugin functions are then never called, whatever the FG input is
  and whatever the menu changes later. OptiScaler answers `slDLSSGGetState` itself.
- With OptiScaler's own DLSS-G output and another input, `slDLSSGSetOptions` returns OK and changes nothing. It used to reset
  the Reflex frame count and mode that OptiScaler's own output sets.
- XeMFG (`FGInput=dlssg`) and External mode behave as before.

**Test:** `tests/streamline_game_dlssg_removed_unit.cpp` (9 tests).

## 8. The Game's DLSS-G Beside XeMFG `Source=OptiScaler`

**Reported** (maintainer, 2026-12-29, The Last of Us Part II, Windows, 0.10.19-pre2):

- XeMFG with `Source=OptiScaler` generated nothing and showed present status -14.
- DLSS FG stayed selectable in the game with nothing behind it, and the game crashed when it was selected.

**Validity:** an OptiScaler defect, older than this feature. Section 7 covered only DLSS-G as OptiScaler's FG input or output.
With `Source=OptiScaler` (`FGInput=upscaler`, `FGOutput=xefg`) the game's `sl.dlss_g` stayed loaded beside XeFG.

**Cause:**

1. **-14:** the game sends `slDLSSGSetOptions(eOff)` every frame. The first one called `SetInterpolatedFrameCount(0)`, which
   puts XeFG into passthrough. `XeFG_Dx12::EvaluateState` then switched XeFG on again, but in passthrough no resources are
   tagged, so XeFG answered `ERROR_INCORRECT_INPUT_RESOURCES` (80 warnings, 9529 passthrough presents in the log).
2. **Crash:** the game started with its DLSS FG on (it asked for 4 back buffers with flags `0x842`). The game's DLSS-G and
   XeFG then both took part in creating one swapchain. The log ends inside that call. There was no crash dump.
3. **Selectable:** with XeMFG or an unlocker on, `slIsFeatureSupported` and `slIsFeatureLoaded` always answered yes for DLSS-G.

**Solution** (`GameDlssgPluginPolicy::OwnsOutput`, used by the rules of section 7):

- XeMFG counts as the owner of the generated frames, as OptiScaler's own DLSS-G output does. With `Source=OptiScaler`,
  `hkslInit` removes DLSS-G from the game's Streamline and `slDLSSGSetOptions` changes nothing.
- Where the game's DLSS-G has no say (this case, and Internal mode with an input other than `dlssg`), the game is told that
  DLSS-G is not supported and not loaded, and is offered no multi-frame count.
- XeMFG switched on in the menu during a session takes over only after a restart if the game's plugin is still loaded.
- Unchanged: XeMFG `Source=Game`, External mode, `FGInput=nvngxfg`, XeFG without XeMFG, Vulkan games, Streamline 1.

**Open:** whether the game greys DLSS FG out needs the in-game check. No log covers a session without any FG solution: these
hooks are not installed there, and the game gets Streamline's own answer.

**Test:** `tests/streamline_game_dlssg_removed_unit.cpp` (tests 10 to 16).

## 9. FSR FG Switched On in the Game With `FGInput=fsrfg`

**Reported** (maintainer, 2026-12-29, The Last of Us Part II, Windows, 0.10.19-pre2): in Internal mode with `FGInput=fsrfg`,
the game crashed when its FSR FG was switched on. It worked when FSR FG was already on at launch.

**Validity:** an OptiScaler defect. It affects FSR FG inputs with DLSS-G output, not only Internal mode.

**Cause** (from the crash log):

1. The game releases its swapchain. `FGHooks::hkFGRelease` keeps OptiScaler's DLSS-G swapchain for reuse
   (`PreserveSwapChain`, on by default).
2. The game asks FSR FG for a new swapchain on the same window. OptiScaler's FSR FG input then released the wrapped
   swapchain inside the kept one. That cleared `State::currentFGSwapchain`, so the kept swapchain was not reused.
3. Streamline still held it ("Host did not release swap-chain which is currently being used"), and DXGI refused a second
   one on the window: `0x80070005`, access denied.

With FSR FG on at launch there is no older swapchain, so nothing goes wrong.

**Solution** (`OptiScaler/hooks/FgWrappedSwapchainPolicy.h`, `FGHooks::ReleaseWrappedSwapchain`):

- With DLSS-G output and a kept swapchain on the same window, the wrapped swapchain is not released. `DLSSG_Dx12` then
  reuses the kept one through `ResizeBuffers`. The game asked for the same size, format, buffer count and flags (`0x802`).
- The same release code stood in five places, and all now use this function: both FSR 3.1 creation calls, the FSR 3.1
  destroy call (FSR FG switched off) and both older FSR 3 creation calls.
- On the destroy call, frame generation is stopped first when the swapchain stays. Before, releasing the swapchain did that.
- Unchanged: XeFG and FSR FG outputs, and `PreserveSwapChain=false`.

**Second crash** (maintainer, 0.10.19-pre3, same steps): the kept swapchain was reused (`ResizeBuffers` succeeded), but the
device was lost on the next present with `0x887A002B` (`DXGI_ERROR_ACCESS_DENIED`).

- Streamline creates the real swapchain on its own queue, and `State::currentCommandQueue` held that queue.
- The game's creation call then wrote the game's queue there. With a reused swapchain nothing is created inside, so the
  value stayed wrong.
- `hkD3D11On12CreateDevice` gives RTSS (the FPS overlay) the tracked queue. RTSS then drew into the back buffer from a queue
  the swapchain does not belong to. The log line is `Replaced RTSS CommandQueue with correct one`; no run without a reuse
  has it.

`FGHooks::TrackSwapchainQueue` now remembers the queue when a swapchain is created and puts it back after a reuse, with
DLSS-G output only.

**Confirmed** (0.10.19-pre4, with RTSS running): the log has `Reused swapchain: tracked queue`, no RTSS queue replacement
and no device loss. Frame generation stopped and started again later in the same run.

**Open:** the FSR FG swapchain context being destroyed during the game. The game kept its context in that run, so this path
has unit tests only.

**Test:** `tests/ffx_dlssg_swapchain_reuse_unit.cpp`.

## 10. External Mode Offers Fewer Frames Than the Unlocker

**Reported** (maintainer, 2026-12-29, The Last of Us Part II, Windows, 0.10.19-pre2): in External mode the game offered at
most 3 generated frames (4X), although the unlocker was set to 5 (6X). Internal mode offered 5.

**Validity:** not an OptiScaler defect. The game's own Streamline plugin sets the limit, and its log says so:
`Multi-frame supported, max generated frames 3 (SL Plugin supports 3, NGX feature supports 5)`. The game ships `sl.dlss_g`
2.7.2. Internal mode uses OptiScaler's Streamline 2.14.16, which supports 5. v0.10.17 and v0.10.18 have the same limit
(checked by the maintainer).

**Change:** the menu now says so. `OptiScaler/hooks/GameDlssgFrameLimit.h` reads that log line through the existing log
capture, and a note appears under "Max Multiplier Ceiling" in External mode when the game's plugin is the lower of the two.
OptiScaler does not replace or patch the game's plugin in External mode. Plugins that do not log this line, and
Streamline 1, give no note.

**Test:** `tests/game_dlssg_frame_limit_unit.cpp`.
