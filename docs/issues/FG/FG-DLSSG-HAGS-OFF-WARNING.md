# DLSS FG Unlocker With HAGS Off: Crash With No Hint (RE Requiem)

## 1. Overview & Environment

- **Issue**: [DLSS Unlocked #76](https://github.com/ShyVortex/DLSS-Unlocked/issues/76), Resident Evil Requiem
  crashes when DLSS frame generation is turned on with the RTX 20/30 unlocker.
- **Reporter's environment** (from the issue): Windows 10, NVIDIA GeForce RTX 3080, OptiScaler 0.9.97 from the
  installer, RTX 20/30 unlocker in External FG mode.
- **Analysis environment** (verified by command): CachyOS, kernel 7.3.6-3-cachyos, NVIDIA GeForce RTX 3080 Ti
  Laptop GPU 16 GB, driver 580.196.07.

## 2. Reported Symptoms

- Without External FG only the game's FSR FG is offered. That is expected: the RTX 20/30 unlocker runs in External
  FG mode.
- With External FG, DLSS FG / MFG appear in the game, but the game crashes when they are turned on.
- No logs were attached.

## 3. Validity Assessment

- **Not an OptiScaler defect.** The reporter found the cause: Windows hardware-accelerated GPU scheduling (HAGS) was
  off. With HAGS on, DLSS MFG appears in External mode and runs without crashing. The maintainer had finished RE
  Requiem with the same unlocker on a system with HAGS on.
- DLSS Frame Generation requires HAGS ([DLSS-FRAME-GENERATION.md](../../DLSS-FRAME-GENERATION.md)).
- **Gap:** OptiScaler never told the user. `[Spoofing] SpoofHAGS` (on by default only when OptiScaler owns DLSS-G,
  `Config.cpp`) makes the game read HAGS as on, through the D3DKMT WDDM 2.7 / 2.9 caps and the `HwSchMode` registry
  value. It cannot turn HAGS on for the real DLSS-G runtime, which both unlockers use (External and Internal mode).
  A warning is the right fix, not more spoofing.

## 4. Prior Work Checked

- `docs/issues/`: HAGS appears only as an environment note
  ([FG-LSA-EXTERNAL-MFG-NO-FEATURE-CREATE.md](FG-LSA-EXTERNAL-MFG-NO-FEATURE-CREATE.md)).
- `git log -G'HAGS|HwSchMode'`: only upstream's spoofing commits (`c17d8935`, `1ea0b303`, `06b33da2`). No earlier
  detection or warning.

## 5. Solution

- **Real state** (`ReadRealHagsState`, `dllmain.cpp`, called from `getGpuInfo` on Windows only): enumerate the
  D3DKMT adapters, take the first NVIDIA one (`KMTQAITYPE_PHYSICALADAPTERDEVICEIDS`, vendor `0x10DE`) and query
  `KMTQAITYPE_WDDM_2_7_CAPS`. The query goes through the `o_D3DKMTQueryAdapterInfo` trampoline, because
  `hookGdi32` detours the export in place and `SpoofHAGS` rewrites those caps. When the hook is not attached, the
  export is the real function.
- **Rules** (`OptiScaler/misc/HagsPolicy.h`):
  - `FromCaps`: failed query → Unknown; enabled → On; supported but off → Off; otherwise NotSupported.
  - `ShouldWarn`: Windows only (Wine has no HAGS and DLSS-G on Linux does not use it), only Off or NotSupported,
    only while an unlocker owner is set (`State::mfgUnlocker.owner`). Unknown never warns.
- **Log**: `HAGS (hardware-accelerated GPU scheduling): on|off|not supported|unknown` after the
  `DLSS FG unlocker:` line, and `DLSS FG unlocker: <warning>` when it applies.
- **Menu**: an amber line in the "DLSS Multi-Frame Generation (MFG)" section, wrapped at a bounded width
  (`StatusTextWrapped`, rule §10):
  - Off: "Hardware-accelerated GPU scheduling is off. DLSS Frame Generation needs it: the game may hide DLSS FG or
    crash when it is turned on. Turn it on in Windows Settings > System > Display > Graphics, then restart Windows."
  - NotSupported: the same, with "It needs Windows 10 2004 or newer and a current NVIDIA driver."
  - Below it: "The unlocker settings are hidden until it is on." While the warning shows, the RTX 40 and RTX 20 / 30
    sub-blocks are not drawn: DLSS FG cannot run, so their settings would do nothing. The switch and the "Unlocker"
    combo stay, and the stored settings are kept. Hiding only skips drawing: every write in those blocks runs only
    when the user changes a control.

Not changed: `SpoofHAGS`, the unlocker choice, External / Internal mode. No setting is added.

## 6. Verification

- `tests/hags_warning_unit.cpp` (29/29): the caps → state rules, the warning gate (Linux, Unknown, no unlocker),
  the texts, the probe using the trampoline and the NVIDIA adapter's WDDM 2.7 caps, every adapter handle closed,
  the Windows-only read, the log lines, the menu line and its bounded wrap, the hidden sub-blocks, and
  `SpoofHAGS`'s default unchanged.
- Unchanged and passing: `mfg_unlocker_select_unit` (71 checks), `mfg_section_policy_unit` (54 checks),
  `menu_width_unit` (7/7), `turing_menu_recognition_unit`.
- **In game, HAGS off** (maintainer, Windows, RTX 20/30 unlocker in External mode, 0.9.98-pre2 `6b6f3c33`): the amber
  warning shows in the MFG section. The sub-blocks below it were still drawn; they are hidden since this change.
- **Fix confirmed in game** (maintainer, Windows, 0.9.98-pre2 `1c055ef2`): with HAGS off the section shows only the
  switch, the "Unlocker" combo and the warning.
- Not separately reported: Linux (`unknown`, no warning by design).
