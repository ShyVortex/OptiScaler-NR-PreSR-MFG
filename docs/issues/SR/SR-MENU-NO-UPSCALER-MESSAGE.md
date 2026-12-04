# Overlay message when no upscaler input is active

## Overview & Environment
- **Operating System**: CachyOS Linux (kernel `7.3.7-2-cachyos`)
- **Hardware**: NVIDIA GeForce RTX 3080 Ti Laptop GPU (Ampere)
- **Driver**: NVIDIA 580.196.07 (checked 2026-12-03 with `uname -r`, `/etc/os-release`, `nvidia-smi`)
- **Source**: upstream wilsjo2 `57eca4d7` ("Clarify the overlay when no upscaler input is active"), part of step 1 of
  the v0.10.2 port. Branch: `merge-upstream`.
- **Affects**: the overlay menu header while no upscaler feature is active (`MenuCommon::RenderMainMenuHeaderMessages`).

## Reported Issue
The old message read "Please select … as upscaler from game options and load a save game to enable Opti settings.
Upscalers don't always work in menus." It did not say that OptiScaler is only waiting for input, it implied that every
game offers the option, and it gave users nowhere to look next.

## Issue Validity Assessment
- A wording issue, not a defect. The fork had the old text.
- **Width risk (rule §10).** The message is drawn at 2.5× font inside the auto-resizing main menu, above the column
  table. Plain text there cannot ratchet the menu, but its widest line sets the menu's width while it shows.
- Upstream's lines are longer than the old ones. With `FSR or DLSS or XeSS` the widest becomes 60 characters instead
  of 55, so the menu would grow by about five large characters.

## Solution Applied
- Upstream's wording, broken over four lines:
  ```
  Waiting for a compatible upscaler input.
  If the game options offer it, select
  <FSR or DLSS or XeSS>, then load a save to activate it.
  Some games need an upscaler mod.
  ```
  The widest line is 53 characters with all three upscalers, 2 fewer than the old message.
- Upstream's link `Check game compatibility and setup` → `https://github.com/optiscaler/OptiScaler/wiki/Compatibility-List`
  (checked: HTTP 200). It is drawn at normal size after the large font is popped, on its own line.
- The `nvngx_dlss` / `nvngx.dll` status lines below are unchanged.

## Verification
- `tests/menu_no_upscaler_message_unit.cpp`: 3/3 pass. It checks:
  - the wording;
  - that the widest line for every upscaler list is no wider than the old message;
  - that the link sits after the font pop with no `SameLine`.
  - Against the previous source it fails 6 checks.
- Still passing: `menu_width_unit` (7/7).
- clang-format 23.1.5 reports no changes; the UTF-8 BOM is present on `menu_common.cpp` and the test.
- Not verifiable here: the MSVC build (CI).

## In-Game Check
- Open the overlay in a game before an upscaler is active (main menu or loading screen).
- The new four-line text shows, and the link opens the wiki page.
- The menu is no wider than before. The `MenuWidthProbe` report should not appear in the log.

- **Confirmed on Linux (2026-12-03)** by the maintainer, from a screenshot. Setup: Metro 2033 Redux, v0.10.4-pre1
  (`fdb43b0`), 2560x1440, game options menu before loading a save.
  - The four lines show, with the list `DLSS or XeSS`. The third line is the widest.
  - The link shows at normal size on its own line.
  - The message ends well inside the menu. The two-column table still sets the menu width.
