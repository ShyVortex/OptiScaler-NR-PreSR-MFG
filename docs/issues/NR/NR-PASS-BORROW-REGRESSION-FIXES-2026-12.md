# DLSS-NR pass borrowing regression fixes (2026-12-22)

## Overview and environment

- **Date:** 2026-12-22.
- **Host environment (verified on this machine):**
  - OS: CachyOS Linux, kernel `7.3.7-2-cachyos-eac` (`uname -r`; `/etc/os-release`).
  - GPU: NVIDIA GeForce RTX 3060, driver `620.85.02` (`nvidia-smi`).
- **Scope:** concrete regressions found while reviewing the DLSS-NR pass-borrowing port (`048647a..4979cc45`):
  Reset/lifecycle, disabled-menu status, 30-pass evaluation cap, log callback teardown, negative INI level wrap,
  and generator `--check` formatting.
- **Verification environment:** Linux portable unit tests and Python generator `--self-test`; no live NR/GPU or
  Windows WARP smoke run was performed for this document.

## 1. Incomplete/missed pass-borrow Reset

- **Symptom:** `Reset()` left transient plan/evaluation fields behind, and `DlssNr_Dx12_Models.cpp` only reset when
  `HasFeature()` transitioned false→true. `Proxy::Context::Prepare()` can retire and recreate a feature while
  `HasFeature()` stayed true (device/settings/extent change or discarded pending creation), leaving made-up state
  and a latched "Off after failure" status across a new feature.
- **Validity:** genuine state-lifecycle bug; normal clean frames were unaffected, but recreated features or changed
  plans could keep stale status/cut data.
- **Solution:** `NrPassBorrow::Reset()` clears all transient fields (active/list/evaluations/next, cuts/source/
  snapshots, template frame, matches/skipping/borrowed/index/cut/spec, bytes/arena, candidates, pendingCheck,
  current/before/skippedCounters, latched/latchReason/frameReason/borrowedMask, status) while keeping GPU objects and
  retired buffers. `DlssNr_Dx12_Models.cpp` resets when a feature is newly created **or** when `Prepare()` returns
  success without ready after an internal retire/recreate (`hasFeature && (!hadFeature || !ready)`).
- **Tests:** `tests/nr_pass_borrow_run_wiring_unit.cpp`, `tests/nr_pass_borrow_tables_unit.cpp` source/regression
  checks updated (7 and 9 checks).

## 2. Stale menu status when borrowing is unavailable

- **Symptom:** when the borrow node was disabled for native Vulkan or independent resolution, the status line could
  still show "Waiting for a borrowing frame" or an old "Borrowing: ..." message.
- **Validity:** genuine UI bug; `NrPassBorrow::Status()` reports the last armed frame, not why controls are disabled.
- **Solution:** `NrPassBorrowMenu::StatusText()` now accepts an optional `unavailable` reason (default `nullptr`
  keeps the four-argument API compatible) and returns it before the stale runtime status;
  `DlssNr_MenuControls.cpp` passes the computed `unavailable` string.
- **Tests:** `tests/nr_pass_borrow_menu_unit.cpp` (7 checks).

## 3. Evaluation cap below the fork's pass limit

- **Symptom:** `kMaxEvaluations = 16` while the fork supports `MaxPassCount = 30`; passes 17–30 with borrowing
  ticked always refused with "Off: too many passes" even though the menu allowed them.
- **Validity:** genuine capacity mismatch.
- **Solution:** raised `kMaxEvaluations` to 32 with `static_assert`s tying it to the 30-pass fork limit and the
  `uint8_t` evaluation index/cut bitmask bounds.
- **Tests:** `tests/nr_pass_borrow_tables_unit.cpp` / wiring source checks updated.

## 4. Detached runtime-hash thread could log after logger teardown

- **Symptom:** `NvApiHooks::Unhook()` detached `nvapi_QueryInterface` but left `NrPassBorrow::SetLog` pointing at a
  lambda that calls `LOG_*`; a detached `HashRuntime` thread finishing during shutdown could use a torn-down logger.
- **Validity:** genuine shutdown race (static review; not reproduced live).
- **Solution:** `NvApiHooks::Unhook()` calls `NrPassBorrow::SetLog(nullptr)` after the detour transaction is
  detached/committed.
- **Tests:** `tests/nr_pass_borrow_nvapi_wiring_unit.cpp` (6 checks).

## 5. Generator `--check` output/formatting mismatch

- **Symptom:** `make_pass_borrow_tables.py --check` compared an unformatted single-line emission against the
  clang-formatted committed `NrPassBorrowTables.h` (and the smoke script runs `--check` when traces exist), so
  regeneration on a machine with traces produced a false mismatch and reformatted the whole header.
- **Validity:** genuine tooling bug; traces/runtime DLLs are absent on this host, so the full trace path was
  verified indirectly.
- **Solution:** generator emits UTF-8 BOM, aligned cut trailing comments, and wrapped long variant initializers like
  clang-format; `--check` normalises CRLF/trailing whitespace before comparison; added `--self-test` with synthetic
  minimal variants that validates BOM, 120-column wrapping, aligned comments and unsupported-cut output (stdlib only).
  Verified synthetic emission reproduces the committed header byte-for-byte when variants are reconstructed from it.
- **Tests:** Python `make_pass_borrow_tables.py --self-test`; `tests/nr_pass_borrow_tables_unit.cpp` (9 checks).

## 6. Negative `PassNBorrowLevel` wrapped to huge unsigned

- **Symptom:** `Config::readUInt()` used `std::stoi` and converted negative values to `uint32_t`
  (`-1` -> `4294967295`), which selected 1/32 and was saved back as a huge number; `PassBorrow` returned the raw
  wrapped value.
- **Validity:** genuine validation bug.
- **Solution:** `Config::readUInt()` now rejects leading `-`/`+`, parses with `std::stoul` and checks
  `<= uint32_t::max()`; `NrPassBorrow::NormalizeBorrowLevel()` / `ChooseCut()` and `PassProfiles::PassBorrow()`
  clamp values above 32 to the default 32.
- **Tests:** `tests/nr_pass_borrow_profiles_unit.cpp` (7 checks) covers wrapped negatives, 33, 1000 and
  `UINT_MAX`.

## Verification summary

- All five affected `tests/nr_pass_borrow_*_unit.cpp` tests (menu, nvapi wiring, profiles, run wiring, tables) and
  the related NR tests (`nr_pass_borrow_alias_unit`, `nr_presets_unit`, `nr_calibrate_unit`,
  `nr_calibrate_wiring_unit`, `nr_reapply_unit`, `nr_pass_profiles_unit`, `nr_independent_chain_unit`,
  `nr_finished_picture_gate_unit`, `nr_halo_dx12_unit`) compile and pass on Linux.
- Python generator `--self-test` passes.
- `clang-format --dry-run --Werror` and UTF-8 BOM checks pass on modified C++ files; `git diff --check` clean.
- **Not live-verified:** Windows-only `nr_pass_borrow_smoke.cpp`/D3D12 WARP handoff copy, actual trace-backed
  regeneration, and in-game DLSS-NR pass borrowing remain unverified on this host (no Windows toolchain/traces/GPU
  game run for this document).
