# Frame Generation: Open-Source dlssg_sm86 Reconstruction Submodule Integration

## 1. Overview & Environment

- **Reported request**: Replace the closed-source `sdli1995/dlssg_for_sm86` dependency of the
  RTX 20/30 (SM75/SM86) Multi-Frame Generation unlocker with the open-source reconstruction
  [`A7mdwassa/dlssg_sm86`](https://github.com/A7mdwassa/dlssg_sm86), add it to this repository as
  a git submodule pinned to its HEAD `051d4c842bbe50b4217eea0aa7adaf2345e141bd`, adapt OptiScaler
  integration, packaging, CI, tests, and documentation, run a test build, commit, and open a
  detailed PR explaining why the open-source version is better.
- **Additional PR requirements**: The open-source submodule is compatible with OptiFG while the
  closed-source mod is not, and because it is open source anyone can contribute to stabilize and
  improve it.
- **Branch**: `feat/dlssg-sm86-open-source`, based on `origin/main` (`35855126`).
- **Submodule**: `external/dlssg_sm86` -> `https://github.com/A7mdwassa/dlssg_sm86`, pinned at
  `051d4c842bbe50b4217eea0aa7adaf2345e141bd` ("Complete SM86 FG backend, MFG unlock, and Blackwell
  arch default").
- **Verification host** (queried before authoring this document): CachyOS Linux, kernel
  `7.3.7-2-cachyos-eac`, NVIDIA GeForce RTX 3060, driver `620.85.02`, 12288 MiB VRAM, MSVC/Wine
  wrapper toolchain under `~/msvc/bin/x64`.
- **Related existing docs**:
  `FG-AMPERE-MFG-SDLI1995-040-INTEGRATION.md`, `FG-AMPERE-MFG-SDLI1995-041-UPDATE.md`,
  `FG-AMPERE-MFG-SDLI1995-042-UPDATE.md`, `FG-AMPERE-MFG-SDLI1995-043-UPDATE.md`.

## 2. Reported Symptoms / Integration Gaps

The closed-source release worked as a prebuilt binary drop-in, but replacing it with the
open-source reconstruction was not drop-in until several integration points were adapted:

1. **Version detection returned empty on the reconstruction binary.**
   `AmpereMfgLoader::DetectModVariant` recognized the reconstruction as `ModVariant::Sdli1995`
   (modular layout and markers), but `AmpereMfgLoader::ReadEmbeddedModVersion` returned `""`.
   The closed-source proxy stores the log-session metadata as the adjacent byte sequence
   `version\00.4.3-bugfix2\0`, while the open-source build stores `"version"` and the version
   literal `"0.4.3-bugfix2"` as separate string-table entries. Without the version,
   `IsSdli1995AtLeast041`, `IsSdli1995AtLeast043`, the 0.4.3 INI key writer (`WithSdli043Keys`),
   and the performance-kernel stall-fix check misclassify the reconstruction as an old unversioned
   build.
2. **SM75 kernel-family detection missed the reconstruction backend.**
   `AmpereMfgLoader::HasSm75KernelFamily` returned `false` for the reconstructed backend because it
   no longer embeds the closed-source `cubin_sm75` / `ptx_sm75` / `executed_on_sm75_hardware`
   marker strings; it exports and uses `DlssgMod_TuringHost` with SM75 routing instead. Turing
   capability status would be reported incorrectly.
3. **Packaging and CI still depended on the closed-source release zip.**
   `package_release.ps1` downloaded `dlssg-release-0.4.3-bugfix2-x64.zip` when local binaries were
   absent and staged the closed-source `version.dll` / `sm86_backend.dll`.
   `package_sm86_srrr_addon.ps1` extracted SR/RR files from the closed-source zip, and
   `package_release.yml` downloaded the same zip. The open-source source repository intentionally
   does not track NVIDIA runtime DLLs or binary kernel packs (NVIDIA third-party terms), so the
   packaging had to build the submodule source while keeping only hash-pinned NVIDIA binary inputs.
4. **Tests and docs still described the closed-source zip as the sole source.**
   `tests/sm86_packaging_pin_unit.cpp` enforced the closed-source zip download/extraction flow;
   README and user docs still described the RTX 20/30 unlocker as `sdli1995` v0.4.0 binaries.

## 3. Validity Assessment

**Genuine integration gaps, verified from source, binaries, and build output:**

- A standalone probe built with the current `AmpereMfgLoader.h` against the open-source
  `dlssg_sm86.dll` produced `variant=Sdli1995 name=sdli1995 version="" HasSm75KernelFamily=0`,
  while the same probe against the closed-source `version.dll` produced
  `name=sdli1995 v0.4.3-bugfix2`, `HasSm75KernelFamily=1`. After the fix, the fresh open-source
  build reports `name=sdli1995 v0.4.3-bugfix2`, `version=0.4.3-bugfix2`, `HasSm75KernelFamily=1`.
- The open-source build still emits the `0.4.3-bugfix2` version string and `SpoofArchValue` marker;
  its proxy/backend are built from `external/dlssg_sm86` by the pinned release script.
- The open-source project's `THIRD_PARTY_NOTICES.txt` confirms NVIDIA runtime DLLs and kernel packs
  are binary third-party payloads, not source files, so packaging must continue to fetch them as
  hash-verified inputs. That is separate from replacing the closed-source executable code.
- No user misconfiguration was involved; these were genuine integration and packaging defects in
  this repository after switching the source project.

## 4. Solution Applied

### 4.1 Submodule

- Added `external/dlssg_sm86` to `.gitmodules` pointing at
  `https://github.com/A7mdwassa/dlssg_sm86` and pinned to
  `051d4c842bbe50b4217eea0aa7adaf2345e141bd`.

### 4.2 Loader compatibility (`OptiScaler/framegen/dlssg/AmpereMfgLoader.h`)

- `ReadEmbeddedModVersion` keeps the existing adjacent `version\0<token>` parser first. For
  `ModVariant::Sdli1995` binaries without an adjacent token, it now reads the whole DLL and accepts
  only a standalone, NUL-terminated version token within the neighbourhood of a log-session
  `version\0` field, preferring the closest one. Runtime versions (e.g. `310.9.16.0`) are farther
  away and are not selected; arbitrary strings are never parsed. No version literal is hardcoded.
- `ScanSm75Markers` / `HasSm75KernelFamily` now recognizes `DlssgMod_TuringHost`, exported by the
  modular backend, as an SM75/Turing host-support marker in addition to the legacy markers.
- No changes were made to `FormatIniContent030`; its existing keys are accepted by the open-source
  reconstruction (including `SpoofArchToGame`, `[DLSSG]`/`[SuperResolution]`/`[RayReconstruction]`
  Mode keys, and `[Debug]`).

### 4.3 Packaging, kernel-asset isolation, and CI

- **`get_sm86_assets.ps1`** (new): Downloads (or accepts a local archive of) the pinned
  `dlssg-release-0.4.3-bugfix2-x64.zip` asset bundle, verifies its SHA-256
  `032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860`, and extracts only the four
  NVIDIA-derived kernel packs (`kernels/fg_kernels.dll`, `sr/sr_kernels.dll`, `rr/rr_kernels.dll`,
  `xefg/xefg_kernels.dll`), verifying each against its pinned SHA-256. It never extracts or stages
  the closed-source `version.dll` / `sm86_backend.dll`.
- **`package_release.ps1`**: With `-IncludeAmpereMfg`, validates the `external/dlssg_sm86` submodule
  and kernel directory (new `-Sm86KernelsSource`, also honors `$env:KERNELS_SOURCE`, default
  `external\dlssg_sm86\dlssg_sm86`), then runs the submodule's
  `scripts\build_release_windows.ps1` with `ENABLE_KERNELS=1` and `KERNELS_SOURCE` set. It stages
  the newly built `dlssg_sm86.dll`, backend, `fg_kernels.dll`, and runtime, keeps `sr/` and `xefg/`
  pruned from the main package, stages the submodule's MIT `LICENSE.md`, `THIRD_PARTY_NOTICES.txt`,
  `README.md`, `docs/`, and factory `config/dlssg_sm86.ini`, verifies the built proxy states
  0.4.3-bugfix2 and the open-source `SpoofArchValue` marker, and asserts the required modular files.
  The closed-source zip download/copy path and obsolete `-UpdateAmpereMfg` switch are removed.
- **`package_sm86_srrr_addon.ps1`**: Breaks the closed-source zip download dependency. It builds
  through the same submodule release builder into a temp tree, verifies the four SR/RR route assets
  against their pinned SHA-256 values (`nvngx_dlss.dll`, `sr_kernels.dll`, `nvngx_dlssd.dll`,
  `rr_kernels.dll`), stages only `sr/` + `rr/` (plus notices/MIT license/readme) into
  `OptiScaler/dlssg_sm86`, and retains the `-AcceptAmpereMfgLicenses` gate.
- **`.github/workflows/package_release.yml`**: The former closed-source download step is replaced by
  "Prepare RTX 20/30 (SM75/SM86) kernel assets", which checks the submodule, logs its commit, runs
  `get_sm86_assets.ps1`, and verifies all four kernel packs. It runs when either the main MFG package
  or the SR/RR add-on is requested; both packaging invocations pass `Sm86KernelsSource` and keep the
  `actions/checkout@v6` + `submodules: 'true'` checkout.

### 4.4 Tests, documentation, and rationale

- Added synthetic regression coverage for the detached open-source version layout in
  `tests/dynamic_mfg_detection_unit.cpp` (including a nearer standalone runtime version that must
  not win) and for the `DlssgMod_TuringHost` SM75 marker in `tests/turing_dual_runtime_unit.cpp`.
- Rewrote `tests/sm86_packaging_pin_unit.cpp` to validate the submodule URL/inputs, the submodule
  builder invocation in both scripts, kernel-helper isolation and pinned hashes, modular pruning,
  licence/notices staging, workflow wiring, and shared 0.4.3-bugfix2 identity.
- Updated `README.md`, `docs/RTX40-MFG.md`, and `docs/DLSS-FRAME-GENERATION.md` to describe the
  open-source submodule build. README also records why the open-source version is better: the
  reconstruction supports OptiFG where the closed-source mod does not, and its open-source
  codebase lets anyone contribute fixes to stabilize and improve the RTX 20/30 unlocker.
- `.agents/` architecture/context files were intentionally left untouched pending explicit
  user confirmation after real gameplay verification (workflow-planning rule §8).

## 5. Verification

- **Open-source submodule portable tests** (from `external/dlssg_sm86`):
  - `cmake -S . -B build && cmake --build build -j && ctest --test-dir build --output-on-failure`:
    2/2 test suites passed; `sm86_tests` reported `102 passed, 0 failed`.
  - `python3 -m unittest discover -s tests/python -p 'test_*.py'`: `Ran 34 tests`, exit 0.
- **Open-source release tree build** (Linux `msvc-wine`):
  - `ENABLE_KERNELS=1 KERNELS_SOURCE=/tmp/opencode/release-kernels/dlssg_sm86 BUILD_CACHE=/tmp/opencode/nvngx-cache-test bash external/dlssg_sm86/scripts/build_release_linux.sh /tmp/opencode/sm86-open-release`:
    exit 0; built `sm86_backend.dll` and all six proxies from the submodule source, staged the
    pinned NVIDIA runtime DLLs and kernel packs.
  - Fresh output hashes: `dlssg_sm86.dll` `ff4ba00e6dc0ded887c135299cdd5324b8cfabda7acc7e2ba410c1f788171bbd`,
    `sm86_backend.dll` `53a15a2983ef4734ab6970b0e7e927e30d7d85c1fefbc60743f5033100d8a2c5`;
    runtime identities matched pins (`cadee1aa…` DLSS-G, `858ccff9…` DLSS, `8be37e0d…` DLSS-D).
- **Loader probe against the freshly built open-source binaries**:
  - `variant=1 (Sdli1995) name=sdli1995 v0.4.3-bugfix2 version=0.4.3-bugfix2`,
    `HasSm75KernelFamily=1`, `Is3101Runtime=0`, `HasDynamicMfgSupport=0`, `HasAsiInitExport=0`.
- **OptiScaler Release x64 build** (MSBuild via `~/msvc/bin/x64` / Wine):
  - `msbuild OptiScaler.sln /p:Configuration=Release /p:Platform=x64 /p:WindowsTargetPlatformVersion=10.0.26100.0 /v:minimal`:
    exit 0, output `x64/Release/a/Optiscaler.dll` (plus forwarder).
- **Standalone unit tests** (g++ `-std=c++20 -IOptiScaler`): 23/23 selected MFG/SM86 tests passed,
  including `dynamic_mfg_detection_unit`, `turing_dual_runtime_unit`, `sm86_packaging_pin_unit`
  (6/6), `sdli1995_043_ini_unit` (11/11), `dlssg_sm86_ini_smoke`, `dlssg_sm86_v030_ini_unit`
  (16/16), `ampere_mfg_status_text_unit` (14/14), and the Turing/spoof/DMFG/ownership suites.
- **Formatting/BOM**:
  - `clang-format --dry-run --Werror OptiScaler/framegen/dlssg/AmpereMfgLoader.h tests/dynamic_mfg_detection_unit.cpp tests/turing_dual_runtime_unit.cpp tests/sm86_packaging_pin_unit.cpp`
    passed with local clang-format 23.1.5 (CI pins 23.1.3).
  - UTF-8 BOM verified on all four modified C++ files.

## 6. Limitations / Not Yet Verified

- Native Windows execution of `package_release.ps1`, `package_sm86_srrr_addon.ps1`, and
  `get_sm86_assets.ps1` was not run on this Linux host (no `pwsh`); their structure and cross-file
  contracts are covered by `tests/sm86_packaging_pin_unit.cpp`, and the underlying
  `build_release_windows.ps1` flow is mirrored by the verified Linux release builder. CI
  `package_release.yml` will exercise the native Windows scripts when run.
- NVIDIA runtime DLLs and binary kernel packs remain pinned third-party binary inputs; the
  open-source reconstruction itself does not redistribute them.
- No live gameplay verification was performed in this task. Compatibility with OptiFG and the
  stabilization/improvement rationale come from the open-source reconstruction's documented live
  validation and the user's stated requirement; gameplay verification remains for a real game run.
