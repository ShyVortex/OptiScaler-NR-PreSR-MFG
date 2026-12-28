# Frame Generation: Internal Mode of the RTX 20/30 MFG Unlocker Sets Itself Up

## 1. Overview & Environment

- **Requested by:** the maintainer, 2026-12-28.
- **Build:** 0.10.19-pre1, branch `feat/ampere-internal-auto-config`.
- **Development system** (checked with `/etc/os-release`, `uname -r`, `nvidia-smi`): SteamOS (Rolling) with `ID=cachyos`,
  kernel `7.4.0-5-cachyos-eac`, NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver `620.85.02`.
- **Status:** unit tests pass. **Not yet tested in a game.**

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
  `0xbad0000b` in Metro 2033 Redux (`FG-OWN-STREAMLINE-NVAPI-NOT-HOOKED.md`, section 8.3). Windows is untested.
- With the Linux 2X fallback, Internal is not used and the mod is not loaded, as before.

## 6. Verification

- Unit test: `tests/ampere_internal_auto_config_unit.cpp` (10 tests). `tests/xefg_menu_multiplier_queue_unit.cpp` now expects
  four queue sites, because the duplicated XeMFG menu setup is one function.
- In game (pending, Windows): Internal from a clean INI; Internal to External, to XeMFG and to off, with the INI checked after
  each; a custom `FGInput`; XeMFG on its own as a regression check.
