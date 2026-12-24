#pragma once

#include <cstdint>

// NGX core (_nvngx.dll) architecture spoof for Ampere Internal/External DLSSG MFG
// (docs/issues/FG/FG-AMPERE-INTERNAL-NGX-BLACKWELL-ARCH.md,
// docs/issues/FG/FG-AMPERE-EXTERNAL-NGX-BLACKWELL-ARCH.md).
//
// The Ampere dlssg_sm86 310.9.16 DLSS-G runtime is a Blackwell-generation NGX feature module. When the Ampere
// unlocker runs it (Internal or External FG mode), NGX core must receive Blackwell (0x1B0) from
// NvAPI_GPU_GetArchInfo or it disqualifies the module ("Selected feature module (best choice) is disqualified.
// Feature is not available." / "NGX indicates DLSS-G is not available - DLSS-G cannot run").
//
// Only the NGX core caller gets this exception, and only on Ampere, with the unlocker runtime active and the 310.9
// runtime loaded. Streamline callers (sl.common / sl.interposer / sl.dlss_g) keep Ada (0x190), the legacy 310.1
// runtime keeps Ada, non-FG callers keep their physical architecture, and Turing/Ada/Blackwell are unchanged.
namespace NgxArchSpoofPolicy
{
inline constexpr uint32_t kAda = 0x00000190u;
inline constexpr uint32_t kBlackwell = 0x000001B0u;
inline constexpr uint32_t kAmpere = 0x00000170u;

inline constexpr bool BlackwellForNgxCore(bool isNgxCoreCaller, bool ampereMfgRuntimeActive, bool is3101Runtime,
                                          uint32_t realArch)
{
    return isNgxCoreCaller && ampereMfgRuntimeActive && !is3101Runtime && realArch == kAmpere;
}

inline constexpr uint32_t SpoofTarget(bool blackwellForNgxCore) { return blackwellForNgxCore ? kBlackwell : kAda; }
} // namespace NgxArchSpoofPolicy
