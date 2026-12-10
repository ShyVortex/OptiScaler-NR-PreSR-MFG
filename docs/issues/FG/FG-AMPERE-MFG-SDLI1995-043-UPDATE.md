# Frame Generation: sdli1995 dlssg_for_sm86 v0.4.3 Integration (SR / RR Acceleration)

## 1. Overview & Environment
- **Trigger**: sdli1995 released `dlssg_for_sm86` 0.4.3 (tag `0.4.3`, `75f8cd65`, 2026-12-04; manifest `created_at`
  2026-12-03T18:28:29Z). The maintainer asked for every difference from 0.4.2 and whether all of them can be brought
  into the fork. The release headline is INT8 acceleration of DLSS Super Resolution and Ray Reconstruction on
  Turing and Ampere.
  - The release files were placed in `dlssg_for_sm86/sdli1995/`. All 31 files match the release `manifest.json`
    SHA-256 hashes.
  - The release asset `dlssg-release-0.4.3-x64.zip` (145,625,189 bytes, SHA-256 `abc7ea38…`) matches its `.sha256`.
- **Work branch**: `dlssg-sm86`, from `main` (`74fb24bd`), per the permanent-branch workflow (Case A: mod update).
- **Analysis environment**: CachyOS, kernel 7.3.7-2-cachyos, NVIDIA GeForce RTX 3080 Ti Laptop GPU (compute capability
  8.6), driver 580.196.07.
- **0.4.2 baseline**: tag `0.4.2` (`e2c2fafa`), see `FG-AMPERE-MFG-SDLI1995-042-UPDATE.md`.

## 2. What Changed in 0.4.3
From the tag diff, the release changelog (`README.en.md` "v0.4.3"), `docs/INSTALL.en.md`, the factory INI, the
binaries' strings and export tables:

| Component | Change |
|---|---|
| `version.dll` (proxy) | 815,240 → 877,296 bytes, same 19 exports. INI keys 62 → 71. New values / keys: `[DLSSG]` and `[XeSSFG]` `Mode` (Quality / Performance), `[SuperResolution] Mode` `Auto-INT8` / `Auto-PERF` / `M-PERF` / `L-PERF` and per-tier `Tier*` keys, `[RayReconstruction] Mode` (Off / Mixed / Performance), `[Debug] DebugHud` / `ToggleOfficialKey`. States `0.4.3` in its log metadata. |
| `dlssg_sm86/backend/sm86_backend.dll` | 2.33 → 2.78 MB. New exports `DlssgMod_ConfigureRr`, `InstallRr`, `ConfigureSrTiers`, `ConfigureDebugOverlay`, `InstallDebugOverlay`. |
| `dlssg_sm86/kernels/fg_kernels.dll` | 11.9 → 20.0 MB: new `dlssg_*_perf` 2:4-sparse INT8 kernels for `[DLSSG] Mode=Performance`. |
| `dlssg_sm86/runtime/nvngx_dlssg.dll` | Unchanged: 310.9.16.0, `cadee1aa…`. |
| `dlssg_sm86/sr/` (release asset only) | `nvngx_dlss.dll` unchanged (310.9.16.0, `858ccff9…`). `sr_kernels.dll` is now zlib-compressed and adds the `*_perf` sets. |
| `dlssg_sm86/rr/` (release asset only; back after its removal on 2026-10-09) | `nvngx_dlssd.dll` 310.9.0.0 (79.7 MB, preset F, `8be37e0d…`) and `rr_kernels.dll` (7.9 MB; the 492 loose kernel files of older builds in one pack). |
| `dlssg_sm86/xefg/xefg_kernels.dll` | Rebuilt (XeSS-FG Performance mode). Not used by OptiScaler. |
| Factory INI | Much shorter; adds `[DLSSG] Mode=Quality`, `[XeSSFG] Mode`, `[SuperResolution] Mode=Off`, `[RayReconstruction] Mode=Off`. |
| Fixes | Hook teardown after NGX capability probes unload DLSS modules. |
| `THIRD_PARTY_NOTICES.txt` | Adds the RR snippet and its INT8 kernels: derived from NVIDIA material, binary only, not under MIT. |

### 2.1 How the SR / RR routes work
- The mod hooks the NGX core (`_nvngx.dll` exports) and watches its library loads. When the core loads
  `nvngx_dlss.dll` (feature 1) or `nvngx_dlssd.dll` (feature 13), the mod substitutes its bundled snippet from
  `dlssg_sm86\sr\` / `dlssg_sm86\rr\`. The path is resolved from the proxy's own folder.
- It pins the preset (SR: M / L on the modes it accelerates; RR: F) and swaps the network kernels for INT8 ones.
- `Auto-PERF` / `Auto-INT8` leave DLAA, Quality, Balanced and Ultra Quality on the game's own model and accelerate
  Performance (M) and Ultra Performance (L).
- Gate, checked by the mod at the first snippet load through the CUDA driver API: compute capability 8.6 / 7.5, a name
  containing "RTX", CUDA 13 / R580 for RR. Anything else behaves as `Off`.
- `Mode=Off` (the factory value) is byte-for-byte a build without the route.
- **Refusal:** with an SR mode set and `dlssg_sm86\sr\` missing or wrong, 0.4.3 **refuses the `nvngx_dlss.dll` load**
  (`sr_runtime_unavailable`): the game gets no DLSS at all. With RR set and `rr\` missing, the game keeps its own RR.

## 3. Validity Assessment
- **Frame generation is a drop-in.** The runtime is unchanged. `DetectModVariant` / `ReadEmbeddedModVersion` read
  `sdli1995 v0.4.3` from the real binary; SM75 = yes (from the backend), 310.1 = no, DMFG = no, ASI = no.
  `IsSdli1995AtLeast041` holds, so the 0.4.1+ behaviour (Hardware Bilinear lock, "Auto runs as A", generation-A
  warning, R580 note) carries over.
  - The INI rules are as in 0.4.2: the old `[FrameGeneration] Optimized` / `[Compatibility] Preset` places only give a
    warning, and `[Runtime] CacheDirectory` is not read. `FormatIniContent030` keeps writing them for older builds.
- **Genuine gaps:**
  1. Both release paths fetched `tags/0.4.2`.
  2. The INI writer had no way to write `[DLSSG] Mode`, `[SuperResolution]`, `[RayReconstruction]` or `[Debug]`.
  3. The package never had `sr/` (pruned for size, rule §4) or `rr/`, and the git tag CI fetches has neither: they
     exist only in the release zip.
  4. Nothing told the user that the mod's pinned preset overrides OptiScaler's DLSS / DLSS-D preset override.
- **Reaches OptiScaler's own DLSS too.** OptiScaler's DLSS and DLSS-D backends go through `NVNGXProxy::InitNVNGX` →
  the real `_nvngx.dll`, so the mod's substitution applies to them as well as to the game's own DLSS.
  - OptiScaler's own NR (NGX feature 18) is not touched by either route.
- **Not known without a game:** whether `[DLSS] NVNGX_DLSS_Library` or the mod's substitution wins when both are set,
  and whether the mod's CUDA gate passes under Proton (it needs `nvcuda`; without it the routes stay off).

## 4. Decisions (maintainer, 2026-12-04)
1. `sr/` + `rr/` ship as a **separate add-on zip**. The main `-with-sm86-mfg` package is unchanged and keeps pruning
   `sr/` and `xefg/` (rule §4). The menu enables SR / RR only when the files are installed.
2. Both debug features are exposed in the menu: the HUD as a checkbox, and the INT8 / FP16 key as a picker that never
   offers OptiScaler's own hotkeys.

## 5. Solution Applied (`dlssg-sm86`)
- **`6dcf9174`**: both release paths pin `tags/0.4.3`. The licence comment in `package_release.ps1` no longer names
  a release.
- **`916daffd`**: config and INI writer.
  - `[DLSSG]` keys `AmpereMfgFgKernelMode`, `AmpereMfgSrMode`, `AmpereMfgRrMode`, `AmpereMfgDebugHud`,
    `AmpereMfgToggleOfficialKey` (`Config.h/.cpp`, `OptiScaler.ini`). Only canonical values are stored; `auto` or an
    unknown value keeps the default, because the mod turns a whole feature off on a value it does not know.
  - `framegen/dlssg/AmpereMfgSdli043.h` writes them. `[DLSSG] Mode` goes into the existing section (never a second
    header); the other sections are appended.
  - Only for a binary that states 0.4.3 or newer (`AmpereMfgStatusText::IsSdli1995AtLeast043`, version from the
    binary, never a literal).
  - **SR / RR modes are written only when `dlssg_sm86\sr|rr\` hold both the snippet and the kernel pack**
    (`FindRouteFiles`); otherwise they are written as `Off` and logged. This prevents the DLSS load refusal above.
- **`354758c0`**: `Status::SrFilesFound` / `RrFilesFound`, set wherever the mod is found. `AmpereMfgStatusText` gives
  the menu the reason a control is unavailable: no mod, a mod older than 0.4.3, or the add-on missing.
- **`5b756e5c`**: menu, in the RTX 20/30 block of "DLSS Multi-Frame Generation (MFG)":
  - "FG Kernel Mode", "DLSS SR Acceleration", "DLSS RR Acceleration", "Mod Debug HUD" and "INT8 / FP16 Key";
  - each control is disabled with its reason; a mode already set stays changeable so it can be turned off;
  - amber notes for missing add-on files, Linux (untested) and a key OptiScaler already uses, all through
    `StatusTextWrapped` (rule §10);
  - OptiScaler's DLSS / DLSS-D "Render Presets Override" shows an amber note while the mod's route will run
    (`ModPinsDlssPreset`).
- **`815660ea`**: `package_sm86_srrr_addon.ps1` and the Package Release input `build_sm86_srrr_addon`.
  - The script downloads the pinned release asset and checks it against its `.sha256`, the manifest's bundle version
    against the pin, and each staged file against its `manifest.json` size and SHA-256.
  - It stages only the four `sr/` / `rr/` files under `OptiScaler\dlssg_sm86\dlssg_sm86\`, with
    `THIRD_PARTY_NOTICES.txt`, `LICENSE.md` and `SR-RR-ADDON.txt` (install note and hashes).
  - It refuses to run without `-AcceptAmpereMfgLicenses`.

## 6. Verification
- `tests/sdli1995_043_ini_unit.cpp` (9/9 PASS):
  - canonical values and toggle-key syntax;
  - `[DLSSG] Mode` inside a real `FormatIniContent030` INI;
  - SR / RR forced Off without their files (real temporary folders);
  - `[Debug]` only when needed;
  - the 0.4.3 version gate;
  - menu availability reasons;
  - virtual-key mapping and OptiScaler hotkey conflicts;
  - preset-pin detection.

  The gate and status cases each failed before the code existed.
- `tests/sm86_packaging_pin_unit.cpp` (5/5 PASS): Test 1 failed against the 0.4.2 pin. Test 5 covers the add-on;
  a mismatched `ModVersion` and an extra `xefg` entry each fail it.
- The add-on script's assumptions were checked with Python against the real 0.4.3 asset: the `.sha256` format,
  `manifest.json` at the zip root, and all four files matching the manifest.
- The new menu block, extracted from `menu_common.cpp` and compiled against the bundled ImGui in a scratch harness,
  leaves the auto-resizing menu width unchanged at scale 1.0 and 0.5 in every state: no mod, files missing + Linux +
  conflicting key, all available.
- The Config.cpp load block, compiled with the real `CustomOptional`: `auto-perf` → `Auto-PERF`, an invalid RR value
  stays unset, `f9` → `F9`, unset saves `auto`.
- Related suites: 45/45 PASS. clang-format 23.1.5 clean; UTF-8 BOM on every modified C++ file.
- Not available on the analysis machine: MSVC (the Windows build is checked by CI) and PowerShell (the add-on script
  first runs in the Package Release workflow).

## 7. Open: In-Game Checks Before Merging to `main`
1. Windows, RTX 30 / 20, 0.4.3 package, everything at its default: FG unchanged from 0.4.2, and the menu shows
   `v0.4.3`.
2. `FG Kernel Mode = Performance`: the mod log `configuration` record shows it, and FG works.
3. With the add-on, `DLSS SR Acceleration = Auto-PERF`, with the game's DLSS on Performance: the mod log has
   `sr_install` / `sr_runtime_redirect`. Both the game's own DLSS and OptiScaler's DLSS upscaler work. The preset note
   shows under OptiScaler's preset override.
4. With the add-on, `DLSS RR Acceleration = Mixed` in a game with Ray Reconstruction (e.g. Cyberpunk 2077 path
   tracing): `rr_gate{allowed:true}`, and the image is correct.
5. SR mode set without the add-on: OptiScaler writes `Off` (log line "needs dlssg_sm86\sr\") and the game's DLSS still
   works.
6. "Mod Debug HUD" and the "INT8 / FP16 Key" together with OptiScaler's overlay: no clash.
7. Linux / Proton: whether the mod's CUDA gate passes at all (expected: SR / RR stay off, FG unaffected).
8. The Package Release workflow with `build_sm86_srrr_addon`: the add-on zip builds and extracts over the main package.

### 7.1 First in-game results (maintainer, Windows, RTX 3080 Ti Laptop, driver 621.47, v0.10.5-pre1, 2026-12-04)
Settings in both games: `FgKernelMode=Performance`, `SrMode=Auto-INT8`, `RrMode=Mixed`, `ToggleOfficialKey=F3`, with
the SR/RR add-on installed. DLSS FG works in both games.

- **Check 2 (FG kernel mode):** OptiScaler logged `0.4.3 keys: FG kernels: Performance, SR: Auto-INT8, RR: Mixed, ...
  (sr files: true, rr files: true)` and wrote `[DLSSG] Mode=Performance` into the existing `[DLSSG]` section. The mod
  read the file without a configuration warning for the new keys. FG ran in both games.
- **Check 3 (SR), partly:** Lost Soul Aside (OptiScaler's DLSS upscaler, `DLSSFeatureDx12::InitDLSS`): `sr_gate
  {allowed:true}`, `sr_runtime_redirect` (the game's UE plugin `nvngx_dlss.dll` replaced by the bundled 310.9.16),
  `sr_create`. The game ran DLSS **Balanced** (1506 for 2560 px), which `Auto-INT8` leaves native (`kernels:
  "native"`, `tier_native`), so no INT8 kernel ran there. This is the mod's documented behaviour, not a fault.
  TLOU2 ran DLSS **Performance** (1280x720 to 2560x1440), the tier `Auto-INT8` accelerates, but its mod log is at
  level 1 (errors only), so the INT8 route is not confirmed by the log yet.
- **Check 4 (RR), partly:** the RR route installs (`rr_gate{allowed:true}`, `rr_configure` preset F, mixed set), and
  `rr_exit` reports 0 creations: neither game uses Ray Reconstruction. Still needs a path-traced game.
- **Open from TLOU2:** the game started with FSR FG; the maintainer then switched to DLSS FG and saw a black screen
  for about 20 s. At that first DLSS-G feature create of the session (`20:09:11`, right after `ffxDestroyContext`),
  the mod logged one `launch_failed {optimized: "plain", source_rva: 0x693270, status: -1}`. OptiScaler logged
  `DLSSG evaluation rejected submitted interpolation count 3, result: BAD00002`, then Streamline logged "dlss_g
  command buffer - cannot close command list" / "Command list not closed" about 1,180 times. It ended when the
  maintainer switched back to FSR FG (`20:09:31`, feature 1 released). Switching to DLSS FG again (`20:09:37`,
  `HandleId 2`) worked, and FG then ran for 30 minutes with no error; the maintainer could not reproduce it that way.
  So it hit only the first DLSS-G create of the process. The mod builds its kernel variants on that first create
  (Lost Soul Aside: `variants_created: 41` on the first, `variants_rebound: 34` after), so a cold-start failure there
  fits, but the TLOU2 mod log was at level 1 and does not show it. Lost Soul Aside, with the same settings and three
  DLSS-G creates, never had it. Retest: fresh launches, FSR FG first and then DLSS FG, with `FG Kernel Mode`
  Performance and then Quality, with the mod log level raised; plus one launch straight into DLSS FG.
- **Side note:** OptiScaler's own DLSS file search now finds `dlssg_sm86\dlssg_sm86\sr\nvngx_dlss.dll` and
  `rr\nvngx_dlssd.dll`, so `UpdateInitPaths` passes `sr\` and `rr\` to NGX as feature paths, after the game's own
  paths, as it already did for `runtime\`. NGX reported "Module not found" there and loaded the game's snippet, which
  the mod then replaced. No effect seen.
- The mod's `foreign_fg_mod` record (OptiScaler's `dxgi.dll` seen as a second FG engine, "logged only") is not new:
  it is in this game's 0.4.1 logs too.

### 7.2 TLOU2 retest (maintainer, Windows, 2026-12-05)
The standalone `dlssg_for_sm86` install (`version.dll` in the game folder), loaded alongside OptiScaler's copy during the
2026-12-04 test, was removed first. Five fresh launches, DLSS on Performance (1280x720 to 2560x1440), mod log level 3:

| Run | FG start | FG Kernel Mode | SR | First DLSS-G create |
|---|---|---|---|---|
| 1 | DLSS FG | Quality (defaults, regression) | Off | clean |
| 2 | DLSS FG | Performance | Auto-INT8 | `launch_failed` + `BAD00002`, 2,395 "Command list not closed", one 35.4 s frame (09:30:02 to 09:30:37), recovered on its own |
| 3 | DLSS FG | Quality | Auto-INT8 | clean |
| 4 | FSR FG, then DLSS FG | Performance | Auto-INT8 | `launch_failed` + `BAD00002`, 1,535 "Command list not closed", black screen; a 20.0 s frame ended when the maintainer switched FG again. Later DLSS-G creates (variants rebound) clean |
| 5 | FSR FG, then DLSS FG | Quality | Auto-INT8 | clean, every switch |

- **The stall comes from `FG Kernel Mode = Performance`**, on the first DLSS-G feature create of each game session,
  and the start route doesn't matter. In run 2 it fell inside the loading phase, which the maintainer saw as "the game took
  slightly longer to launch". Every time it is the same record: `launch_failed {optimized: "plain", source_rva:
  0x693270, status: -1}`, the first DLSS-G evaluation rejected with `BAD00002`, and Streamline's command list left
  open until the stall ends. Later creates in the same session rebind the already-built variants and never fail.
  Quality never fails. Lost Soul Aside (Performance, three creates) did not show it.
- **Check 3 (SR) passes in TLOU2:** `sr_create {tier: performance, kernels: int8, set: int8_mvlo_hdr_res_hdr_sm_86}`.
  14 INT8 cubins were built (`sr_kernel_replacements`, preset M), and `sr_evaluate` reports the replaced launches
  climbing (`auxiliary_replaced` 10,812 after 90 s). This was under OptiScaler's DLSS upscaler. The maintainer saw no
  image problem.
- **Not yet known:** whether the Performance-kernel stall happens with the mod alone (no OptiScaler). That decides
  whether it goes to sdli1995 or needs an OptiScaler fix. Until then `Quality` stays the default; it is the mod's
  default too.

### 7.3 The Performance-kernel stall is the mod's own (maintainer, 2026-12-05)
The maintainer ran TLOU2 with the standalone mod only: `VERSION.dll` plus its `dlssg_sm86\` folder in the game
folder, OptiScaler's `dxgi.dll` renamed away (the mod log has no `foreign_fg_mod` record). The INI had `[DLSSG]
Mode=Performance`, `[SuperResolution] Mode=Auto-INT8` and `[Logging] Level=3`.

- Start in DLSS FG: `launch_failed {optimized: "plain", source_rva: 0x693270, status: -1}` at the first
  `feature_create` (10:04:44), the same as with OptiScaler.
- FSR FG, then DLSS FG: the same record at the first create (10:09:19); the second create (variants rebound) is clean.

So the stall comes from sdli1995 0.4.3's Performance FG kernels, not from OptiScaler. OptiScaler only warns:

- `AmpereMfgStatusText::FgKernelModeStallsFirstStart` / `FgKernelFirstStartStallText`;
- an amber note under "FG Kernel Mode" while Performance is chosen (`StatusTextWrapped`, rule 10);
- the `AmpereMfgFgKernelMode` INI comment;
- a `LOG_WARN` when Performance is written to `dlssg_sm86.ini`.

`Quality` stays the default. The details above (source RVA, status, first create only, recovers) are what an upstream
report to sdli1995 needs. Test 10 in `tests/sdli1995_043_ini_unit.cpp`.

### 7.4 The stall needs the mod's accelerated kernels: `Optimized` 1-3 (maintainer and a tester, 2026-12-05)
A tester found that the stall goes away with `AmpereMfgOptimized=0`. OptiScaler does not run FG kernels of its own:
`AmpereMfgOptimized` only writes the mod's `[DLSSG] Optimized`, next to `[DLSSG] Mode`. Both are the mod's settings.

The runs in 7.2 used `Optimized=2` (the mod's `fast` tier). The maintainer ran TLOU2 again with FG Kernel Mode
Performance, SR `Auto-INT8`, RR `Mixed`, mod log level 3:

| Optimized | FG start | First DLSS-G create |
|---|---|---|
| 0 | DLSS FG | clean: first evaluation 0.5 s after the create, no `launch_failed`, no `BAD00002` |
| 0 | FSR FG, then DLSS FG | clean, same timing |
| 1 | DLSS FG | stall, as in 7.2 (reported by the maintainer) |

What the mod log shows:

- With `Optimized=0` the mod's `configuration` record says `optimized_kernels: false`, `optimized_tier_name: "stock"`,
  `image_patches: false`, and there are no `optimized_create` records: NVIDIA's own FG kernels run.
- The kernel at source RVA `0x693270` is `Kernel_DownsampleRGBAndEstimateUIFused`. At `Optimized=0` it is created and
  launched as NVIDIA's original (`kernel_create` / `cu_chain_launch`, status 0). The failure in 7.2 / 7.3 is the
  mod's accelerated launch of it (`launch_failed {optimized: "plain"}`).
- Performance and Quality at `Optimized=2` (runs 2 and 3 of 7.2) created the same set of FG kernel entries, so the
  log does not show what Performance changes. It is only documented in the mod's INI comment ("INT8 2:4 sparse +
  zero-cand fast path") and belongs to the accelerated tiers.

So FG Kernel Mode has no effect at `Optimized=0`, and the stall needs Performance with `Optimized` 1-3. `Optimized=0`
avoids it, but turns off all of the mod's FG acceleration (the mod's README: stock 5.112 ms vs `Optimized=1` 4.106 ms
per generated frame at 4K 4X on an RTX 3080 Ti).

OptiScaler changes (fadf5610):

- "FG Kernel Mode" is greyed at `Optimized=0`, with the note "has no effect with Optimized Kernels 0". The stored value is
  kept and still written to `dlssg_sm86.ini`, so it applies again after a switch back to 1-3.
- The amber stall note, the `LOG_WARN` and the INI comment need Performance and `Optimized` 1-3
  (`AmpereMfgStatusText::FgKernelModeApplies`, `FgKernelModeStallsFirstStart(mode, optimized)`). The note names
  Quality, or `Optimized=0` at the cost of the acceleration, as ways to avoid it. At `Optimized=0` the loader logs at
  info level that the mod ignores the kernel mode.
- `AmpereMfgLoader::ValidOptimized` is shared by the INI writer and these checks, so an invalid tier counts as 1, as
  it is written.

For the upstream report to sdli1995: Performance + `Optimized` 1 or 2, first DLSS-G create of a session,
`Kernel_DownsampleRGBAndEstimateUIFused` (source RVA `0x693270`) accelerated launch returns -1, DLSS-G `0xBAD00002`,
20-35 s stall, recovers; Quality or `Optimized=0` never fail. Test 10 in `tests/sdli1995_043_ini_unit.cpp`.

## 8. Update to 0.4.3-bugfix2 (`dlssg-sm86`, 2026-12-10)

Checked on CachyOS (kernel 7.3.8-1-cachyos), NVIDIA GeForce RTX 3080 Ti Laptop GPU, driver 580.196.07. The files were
compared offline; no game was run for this section.

### 8.1 What the release changes

- The mod's git tags `0.4.3` → `0.4.3-bugfix` → `0.4.3-bugfix2` change only `README.md` / `README.en.md`. The DLLs in
  the repository are still the 0.4.3 builds. **The fixed binaries are only in the release zip**
  `dlssg-release-0.4.3-bugfix2-x64.zip` (SHA-256 `032735c063d372d52961ca4583d449fa2f800be74d5d6373da3ee9b574bc0860`,
  as in the release notes). The local copy in `dlssg_for_sm86/sdli1995/` is identical to the zip, file for file.
- The release has no `.sha256` asset, and the zip has no `manifest.json`.
- `version.dll` states `0.4.3-bugfix2`. `ParseModVersionToken` accepts the suffix and `CompareModVersion` ignores it, so
  every 0.4.1+ / 0.4.3+ gate (`IsSdli1995AtLeast041`, `IsSdli1995AtLeast043`) still holds. No runtime code changes.
- `dlssg_sm86.ini` is byte-identical to 0.4.3's: no new keys.
- The JIT cache now goes to `dlssg_sm86\jit\`, which the mod creates at run time.
- The black screen with `Engine=XeSS` under OptiScaler noted in the release (upstream issue 734) does not apply:
  `AmpereMfgLoader` writes `Engine=DLSS`, and packaging prunes `xefg\`.
- The backend has new strings: "DLSS-G Performance disabled before resource allocation; falling back to Quality buffers
  and kernels", `perf_not_ready`, `previous_init_failed`, and failure logs that name
  `Kernel_DownsampleRGBAndEstimateUIFused`, the kernel behind the stall in 7.3 / 7.4. The mod may now fall back to
  Quality instead of stalling.

### 8.2 Packaging changes

- `package_release.ps1` and `package_release.yml` no longer fetch `tags/0.4.3`. That would have shipped the 0.4.3
  DLLs. They download the release zip and check it against the SHA-256 pinned in both places before extracting it
  (`$Sm86ModVersion` / `$Sm86ReleaseSha256`). The script refuses a local copy whose `version.dll` does not state the
  pinned version (`-UpdateAmpereMfg` fetches it). Staging, `sr\` / `xefg\` pruning and the licence step are unchanged.
  Commit `fa5c20eb`.
- `package_sm86_srrr_addon.ps1` defaults to `0.4.3-bugfix2` and keeps a table of pinned release hashes (same value).
  The zip must match the pinned hash, and also the release's `.sha256` when there is one. A release with neither is
  refused. `sr\` / `rr\` files are checked against `manifest.json` only when the zip has one; otherwise the zip hash
  covers them. Commit `f35fdd2f`.
- `tests/sm86_packaging_pin_unit.cpp` (5/5) asserts the same version and hash in the script, the workflow and the
  add-on, the hash check before extraction, no `tags/` fetch, and the local-version guard.

### 8.3 The stall is fixed in bugfix2 (maintainer, TLOU2 on Windows, RTX 3080 Ti Laptop, driver 621.47, 2026-12-10)

FG Kernel Mode Performance with `Optimized=3`: no stall at the first DLSS-G start. In the mod log of that session
(pid 19076) the accelerated `Kernel_DownsampleRGBAndEstimateUIFused` (source RVA `0x693270`) is created at
18:36:23.407 and launched with `rewritten:true`, status 0, 165 ms later. There is no `launch_failed` in the whole
log, and no "falling back to Quality" record, so Performance really ran.

The game folder still had the 0.4.3 proxy as `dlssg_sm86.dll` (log `version: 0.4.3`, SHA-256 `db33d7c1…`), with
bugfix2's `version.dll` beside it unused, but the bugfix2 `backend\`, `kernels\` and `runtime\`. The fix is therefore
in the backend. OptiScaler reads the version from the proxy, so that mixed install still showed the warning. The
packaged layout ships both from the same release (bugfix2's `version.dll` staged as `dlssg_sm86.dll`).

OptiScaler change (Task 3):

- `AmpereMfgStatusText::ModBugfixNumber` reads the `-bugfixN` suffix (`-bugfix` = 1, other suffixes = 0).
  `FgKernelStallFixed` is true for sdli1995 0.4.3-bugfix2 and later, and for 0.4.4+. 0.4.3-bugfix is not known to
  carry the fix and keeps the warning.
- `FgKernelModeStallsFirstStart(status, mode, optimized)` now takes the status. The menu's amber note, the `LOG_WARN`
  and their tests all decide through it. The note and the INI comment say the stall is fixed in 0.4.3-bugfix2.
- Test 11 in `tests/sdli1995_043_ini_unit.cpp` (11/11).

### 8.4 Menu check (maintainer, TLOU2 on Windows, v0.10.10 build deaec6c, 2026-12-10)

With bugfix2's `version.dll` as `dlssg_sm86.dll`, the menu status reads `sdli1995 v0.4.3-bugfix2` and the amber note
under FG Kernel Mode (Performance, `Optimized=3`) is gone. With the 0.4.3 proxy still in place it showed `v0.4.3` and
kept the note, as intended.

### 8.5 Open

- Not yet run: the `Package Release` workflow and the add-on script with the new download path (no PowerShell here
  to check the script's syntax).
