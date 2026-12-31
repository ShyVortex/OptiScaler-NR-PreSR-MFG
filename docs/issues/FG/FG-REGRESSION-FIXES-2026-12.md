# Frame Generation / DLSS-G regression fixes (2026-12-22)

## Overview and environment

- **Date:** 2026-12-22.
- **Host environment (verified on this machine):**
  - OS: CachyOS Linux, kernel `7.3.7-2-cachyos-eac` (`uname -r`; `/etc/os-release`).
  - GPU: NVIDIA GeForce RTX 3060, driver `620.85.02` (`nvidia-smi`).
- **Scope:** regression audit of `dlssg-release-0.4.3-bugfix2-x64` since `051d4c8` and
  `OptiScaler-NR-PreSR-MFG` since `048647a`, followed by fixes and regression tests.
- **Verification environment:** Linux portable/unit tests, PowerShell 7 parser and YAML parsing;
  no live game or GPU frame-generation run was performed for this document.

## 1. `AmpereMfgSpoofArchValue=Auto` lost on reload

- **Symptom:** selecting **Auto (Turing -> Blackwell, Ampere -> Ada)** and restarting reverted the menu to
  **Default (Auto, key omitted)** and omitted `SpoofArchValue` from the companion INI.
- **Validity:** genuine bug. `Config::readString()` maps every `"auto"` value to `std::nullopt`, so the explicit
  Auto branch in `Config::Reload()` was unreachable even though `SaveIni()` writes `AmpereMfgSpoofArchValue=Auto`.
- **Solution:** read `[DLSSG] AmpereMfgSpoofArchValue` with the raw SimpleIni lookup (`ini.GetValue`, default
  `"default"`) before canonicalising `Auto`/`Ada`/`Blackwell`; update the source-wiring test to require the raw read
  and reject the old `readString` call.
- **Tests:** `tests/dlssg_sm86_open_source_unit.cpp`.

## 2. Both Linux CuModule bridges disabled with OptiScaler `LinuxCuModuleBridge=false`

- **Symptom:** with OptiScaler's own `[DLSSG] LinuxCuModuleBridge=false` and the open-source proxy companion INI
  defaulting to `LinuxCuModuleBridge=false`, neither CuModule bridge ran; Linux DLSS-G fails with `0xBAD00002`.
- **Validity:** genuine cross-repo configuration bug. The proxy bridge setting was independent of OptiScaler's
  bridge setting and made both false possible by default.
- **Solution:**
  - `AmpereMfgOpenSourceCuModuleBridge` now uses `SoftDefault` semantics and ships as `auto` in `OptiScaler.ini`:
    `auto` keeps the proxy bridge off while OptiScaler's bridge is on and turns it on when OptiScaler's bridge is
    explicitly off; explicit `true`/`false` still override (explicit false with OptiScaler's bridge off is an
    intentional no-bridge baseline).
  - Added the pure helper `AmpereMfgLoader::OpenSourceProxyCuModuleBridgeEnabled()` and used it in the companion INI
    writer and menu.
  - Updated `OptiScaler.ini`, `docs/issues/FG/FG-DLSSG-SM86-OPEN-SOURCE-RECONSTRUCTION.md` and comments.
- **Tests:** helper matrix in `tests/sdli1995_043_ini_unit.cpp`; source/INI wiring in
  `tests/dlssg_sm86_open_source_unit.cpp`; `tests/sm86_packaging_pin_unit.cpp` updated.

## 3. “Try proxy CuModule bridge” was a silent no-op on RTX 20 and Internal mode

- **Symptom:** the menu offered the proxy-bridge toggle even when the generated INI had
  `[Compatibility] SpoofArchToGame=0` (Turing or `AmpereMfgMode=Internal`), where the proxy does not install the
  NVAPI hook that owns its CuModule bridge.
- **Validity:** genuine wiring/UI bug. `FormatIniContent030` writes `SpoofArchToGame=0` for Turing/Internal, and
  `arch_spoof::installLocked()` only installs the NVAPI hook when spoofing is enabled; `resolveInterface()` has no
  other call site.
- **Solution:** added `AmpereMfgLoader::OpenSourceProxyBridgeHookSupported()` mirroring the INI decision (explicit
  `1`/`true` enables; `0`/`false` disables; otherwise unavailable on Turing/internal). The menu now disables the
  checkbox when the proxy hook cannot exist and explains how to enable it; the configured value is preserved. The
  checkbox is only drawn when `State::Instance().isRunningOnLinux` is true, because the proxy CuModule bridge never
  runs on Windows.
- **Tests:** helper cases in `tests/sdli1995_043_ini_unit.cpp`; menu/helper wiring in
  `tests/dlssg_sm86_open_source_unit.cpp`.

## 4. sdli1995 packaging temp cleanup and `-UpdateAmpereMfg` persistence

- **Symptom:** every sdli1995 download/extract left `%TEMP%\dlssg-sm86-<guid>` behind (zip + extracted ~145 MB), and
  `-UpdateAmpereMfg` did not update the local `dlssg_for_sm86` copy, so the next run without the flag failed again.
  The initial fix replaced the whole `dlssg_for_sm86` directory, which also deleted sibling variant directories
  such as `dlssg_for_sm86\sdli1995\` and unrelated files.
- **Validity:** genuine packaging bug.
- **Solution:** wrapped the `-IncludeAmpereMfg` block in `try/finally` with cleanup of `$sm86Work`; after
  verifying the extracted `version.dll` states the pinned version, `-UpdateAmpereMfg` now replaces only the
  sdli1995 files: each top-level item in the extracted release removes only the matching destination item in
  `dlssg_for_sm86` and is copied over, preserving sibling variant directories and unrelated entries. Staging then
  uses the updated local directory. Updated the source assertions in `tests/sm86_packaging_pin_unit.cpp` to pin
  this top-level replacement behaviour and reject recursive removal of the whole folder.

## 5. `AmpereMfgLoader::TrySetup()` early latch

- **Symptom:** `s_setupAttempted = true` was set before GPU vendor/architecture guards; an early probe with
  incomplete/re-entrant GPU info permanently blocked the later worker retry and reported a false “requires an
  NVIDIA GPU” error.
- **Solution:** latch only after the GPU guards pass, before locating/loading the DLL. Residual loader-lock risk of
  calling `TrySetup()` synchronously from `Streamline_Proxy::InitWithD3D12/11` remains documented for live
  Proton testing.

## 6. Open-source menu help labels

- **Symptom:** separator help, preset/kernel/SR/RR help and the locked HardwareBilinear tooltip still called the
  open-source reconstruction “sdli1995”.
- **Solution:** variant-aware separator help (`dlssg_sm86-open-source` when that variant is loaded) and neutral
  “0.4.1 and newer” / “0.4.3+” wording for shared controls, including
  `AmpereMfgStatusText::HardwareBilinearIgnoredText`.

## 7. Submodule proxy regressions (dlssg-release)

Fixed in `dlssg-release` commit `2764a7b` and recorded in the OptiScaler submodule pointer:

- Early `[DLSSG] LinuxCuModuleBridge` application in proxy `DllMain` via the shared pure parser before the NVAPI
  hook can resolve bridge interfaces (plus diagnostic text mentioning `1`/`0`).
- `[DLSSG] LinuxCuModuleBridge -> "Auto"` factory mapping in `ini_engines.h`, eliminating the spurious
  `configuration_warning` under `Engine=XeSS`.
- Adjacent `version\0` + `0.4.3-bugfix2\0` binary marker so OptiScaler's `ReadEmbeddedModVersion()` no longer
  depends on linker string-layout proximity.

## Verification summary

- **dlssg-release:** `cmake --build build -j`; `ctest --test-dir build --output-on-failure` (native 105 passed +
  Python 34 tests); Windows MSVC/Wine PE suite `108 passed, 0 failed`; fidelity `29/29`.
- **OptiScaler:** all affected portable unit tests and the portable sweep are run after integration; see the final
  verification output in the task summary. PowerShell scripts/YAML parsed; UTF-8 BOM and clang-format checks run on
  modified C++ files.
- **Not live-verified:** Proton/Wine swapchain/DXGI interop, DLSS-G live evaluation, and packaging
  download/extract against GitHub.
