# Frame Generation: XeLL Destroy Hook Re-Records Freed Context (First-Present Access Violation)

## 1. Overview & Environment

- **Reported by:** investigating AC Shadows staying on a black screen with repeated `Exception detected - thread 1120`
  minidumps when DLSSG Internal mode runs on Ampere.
- **Environment (verified by command before writing this document):**
  - CachyOS Linux, kernel `7.3.7-2-cachyos-eac`;
  - NVIDIA GeForce RTX 3060 (12 GB), driver `620.85.02`;
  - AC Shadows, launched through Heroic with wineland-proton (Wine 11);
  - OptiScaler v0.10.17-pre1 (`version.dll`) with the fork's Internal MFG integration;
  - `dlssg_sm86` `0.4.3-bugfix2` deployed at `OptiScaler/dlssg_sm86/dlssg_sm86.dll` in the game folder;
  - INI: `[DLSSG] MfgUnlock=true`, `AmpereMfgMode=Internal`, `AmpereMfgMaxFrames=2` (3X); `[FrameGen] Enabled=true`,
    `FGInput=Upscaler`, `FGOutput=DLSSG`.
- **Status:** fixed in `OptiScaler/hooks/Xell_Hooks.cpp` / `Xell_Hooks.h`; unit test extended; in-game verification
  recorded in section 6.

## 2. Symptoms

- The game never shows a rendered frame. `OptiScaler.log` logs `Present() is called on the thread 1120.` once, then
  every ~1.1 s:
  ```
  Exception detected - thread 1120 - creating mini-dump 'C:\ProgramData/NVIDIA/Streamline/ACShadows/.../sl-sha-b742680bf.dmp'
  ```
- The first minidump of the run (`.../1798083217000858/sl-sha-b742680bf.dmp`) is a `0xC0000005` access violation on
  thread 1120 at `OptiScaler/libxell.dll+0xca48` (`0x6fffe7acca48`), inside `xellGetSleepMode`.
- The call chain is `WrappedIDXGISwapChain4::LocalPresent` → `XellHooks::update()` (`version.dll+0x273c54`) →
  `o_xellGetSleepMode(gamesContext, &params)`.
- Registers in the first dump: `Rdi = 0x410e140` (context handle), `Rax = R8 = 0x60f84e0` (`[handle+0x8]`, object
  pointer), `Rcx = 0x0`. `libxell` checks the handle magic, loads `rcx = [object]` (vtable pointer, zero on the freed
  object), then faults at `mov rax, [rcx+0x20]`.
- Every later minidump is `0xE06D7363`, thrown by MSVCP140 `_Throw_c_error(3)` in Streamline 2.14
  `sl.dlss_g.dll!presentCommon` (`+0x468c6`, `_Mtx_lock` on `[ctx+0x4530]`). The first access violation left the
  present mutex locked on thread 1120, so being re-entered on the same thread makes every later Present throw and dump.
- The mod log (`OptiScaler/dlssg_sm86/dlssg_sm86/logs/dlssg_sm86.log`) shows a normal session, install and
  `hook_populate` (5→2 clamp); no DLSS-G feature is created before the crash.

## 3. Validity Assessment

A real OptiScaler defect, not user configuration, mod failure, or driver/Wine fault:

- The deployed `version.dll` matches the source. Disassembly of `XellHooks::hkxellDestroyContext` at
  `version.dll+0xe05d0` clears `gamesContext` (`0x1819f20c0`) at `+0xe05f6`, then stores the same argument back into
  `gamesContext` at `+0xe0620` via `shouldBlock(context)`, before calling the original `xellDestroyContext`.
- The mod is not involved in the XeLL path and had already loaded successfully.
- The thread-1120 mutex exception storm is secondary to the skipped unlock, not an independent Streamline bug.

## 4. Root Cause

`OptiScaler/hooks/Xell_Hooks.cpp`:

```cpp
bool XellHooks::shouldBlock(xell_context_handle_t context)
{
    if (context && ourContext != context && gamesContext != context)
        gamesContext = context;      // records every non-null context

    if (!blockExternal)
        return false;
    ...
}

xell_result_t XellHooks::hkxellDestroyContext(xell_context_handle_t context)
{
    if (gamesContext == context)
    {
        gamesContext = nullptr;      // cleared first ...
        gamesContextCanLimitFps = false;
        gamesContextSentTo = nullptr;
    }

    if (shouldBlock(context))        // ... then shouldBlock recorded it again
        return XELL_RESULT_SUCCESS;
    return o_xellDestroyContext(context);
}
```

1. The game (AC Shadows) creates a XeLL context and calls its XeLL hooks, so `gamesContext` records the handle.
2. When the game destroys that context, `hkxellDestroyContext` clears `gamesContext`, then immediately calls
   `shouldBlock(context)`, whose side effect stores the same handle back.
3. The original `xellDestroyContext` destroys/frees the object and handle; `gamesContext` now dangles.
4. On the next Present, `XellHooks::update()` calls `o_xellGetSleepMode(gamesContext, &currentParams)` with the freed
   handle. Its object vtable is zero, causing the access violation at `[vtable+0x20]`. The exception propagates out of
   Streamline's `presentCommon` before it unlocks its mutex; every subsequent Present throws and dumps.

## 5. Solution

- Make `XellHooks::shouldBlock()` side-effect free: it only decides whether a call is blocked.
- Add `XellHooks::trackGameContext(context)` and call it at the start of the live context hooks
  (`hkxellSetSleepMode`, `hkxellGetSleepMode`, `hkxellSleep`, `hkxellAddMarkerData`). It records a non-null context
  that is not OptiScaler's own (`context != ourContext`).
- Keep `hkxellDestroyContext` clearing `gamesContext` / `gamesContextCanLimitFps` / `gamesContextSentTo` when the
  handle matches, without any recording call.
- Extend `tests/xell_game_context_limit_unit.cpp` with Test 6:
  - source assertions that `shouldBlock` contains no `gamesContext` assignment and `hkxellDestroyContext` does not
    call `trackGameContext`, while all four live hooks call `trackGameContext(context)` before `shouldBlock(context)`;
  - a session-model check that a destroyed context stays cleared and a later new context can be tracked again.

## 6. Verification

- Unit tests:
  - `tests/xell_game_context_limit_unit.cpp` — 6/6 PASS (Test 6 covers the destroy/re-record regression).
  - `tests/fps_limit_resync_unit.cpp` — 7/7 PASS (FPS-limit XeLL integration unchanged).
- Formatting/encoding: clang-format 23.1.3 `--dry-run --Werror` clean, UTF-8 BOM present on modified C++ files.
- Build: Release x64 `OptiScaler.sln` with MSVC 14.44 / Windows SDK 10.0.26100.0; `Optiscaler.dll`
  (`sha256 28ccf55f1dee0e991a028fae559e2051876f526509c7ca9eabf014a8622bbbb0`) deployed as
  `version.dll` in the game folder.
- In-game (AC Shadows, Internal DLSSG, Ampere RTX 3060, wineland-proton): launched through the Heroic sideload URL.
  - `OptiScaler.log` has 0 `Exception detected` lines (previously one every ~1.1 s after the first Present).
  - No new minidumps in the Streamline dump folder after launch.
  - The first Present no longer faults in `libxell.dll`; Streamline logs
    `DLSS-G interpolation state changed from disabled to enabled (mode=sl::DLSSGMode::eOn, numFramesToGenerate=2, SyncInterval=0)`
    (two generated frames, 3X).
  - The mod log shows continuous `evaluate_sample` entries with `status=1, mfc=2`, `mfi` alternating 1 and 2, and
    `cu_substituted=65`, confirming DLSS-G simulation executed on the mod.
  - The game remained running past one minute with the log still updating (no black-screen boot failure).
- Regression run on Windows (Lost Soul Aside, maintainer, build of `fed63378`): no crash or XeLL error with XeMFG off
  or on (`Source=Game`, 4X); FPS limits of 45 and 120 held, and the 120 limit was sent again after an FG restart. The
  log does not show whether the game destroyed a XeLL context, so the crash fix itself is confirmed on Linux only.

## 7. Cross-Reference

- [FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md](FG-FPS-LIMIT-XEMFG-PACING-AND-SYNC.md), section 4.7: the game's own XeLL
  context as the FPS limiter, and when `gamesContextCanLimitFps` is cleared.
