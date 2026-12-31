#pragma once

#include <string>
#include <string_view>

// Architecture spoof policy for the RTX 20/30 (Ampere/Turing) dlssg_sm86 MFG unlocker
// (docs/issues/FG/FG-AMPERE-NGX-BLACKWELL-ARCH.md).
//
// Two scopes:
//  - Internal mode: OptiScaler owns the caller-scoped NvAPI_GPU_GetArchInfo spoof. FG callers get Ada (0x190),
//    except NGX core on Ampere when the unlocker runtime is actually loaded and is a 310.9 (not 310.1) runtime:
//    the 310.9.16 DLSS-G feature module is Blackwell-generation and NGX core disqualifies it when it sees Ada.
//  - External FG mode: the default sdli1995 package keeps its proxy-owned spoof unchanged (ShyVortex/OptiScaler-NR-
//    PreSR-MFG#64). Only when an eligible external variant is loaded and no explicit SpoofArchToGame setting was
//    chosen does OptiScaler disable the proxy hook via SpoofArchToGame=0 and answer NvAPI_GPU_GetArchInfo itself,
//    covering the same callers as the proxy (game executables, OTA Streamline plugin modules, sl.*, proxy modules)
//    while excluding non-FG modules. Turing reports Blackwell to FG callers including NGX core; Ampere reports Ada,
//    except NGX core on a loaded 310.9 runtime (Blackwell).
namespace NgxArchSpoofPolicy
{
inline constexpr uint32_t kTuring = 0x00000160u;
inline constexpr uint32_t kAmpere = 0x00000170u;
inline constexpr uint32_t kAda = 0x00000190u;
inline constexpr uint32_t kBlackwell = 0x000001B0u;

struct Inputs
{
    uint32_t realArch = 0;           // Physical GPU architecture (IdentifyGpu)
    bool mfgUnlockEnabled = false;   // [DLSSG] AmpereMfgUnlock / unified MfgUnlock reset
    bool internalMfgActive = false;  // State::ampereMfgInternalActive
    bool externalFgMode = false;     // State::externalFrameGeneration
    bool externalSpoofOwned = false; // OptiScaler owns External arch spoofing (runtime loaded, eligible variant, auto)
    bool runtimeLoaded = false;      // AmpereMfgLoader status reports DllFound && DllLoaded && !FsrFallbackActive
    bool is3101Runtime = false;      // AmpereMfgLoader status Is3101Runtime (legacy 310.1 runtime)
};

struct Decision
{
    bool active = false;   // this session is handled by the policy (spoof or restore non-FG callers)
    bool fgCaller = false; // classified as an FG/NGX-core caller (drives the non-FG physical-arch restore)
    bool spoof = false;    // write target into NV_GPU_ARCH_INFO
    uint32_t target = 0;   // architecture to report when spoof is true
};

inline std::string LowerLeaf(std::string_view caller)
{
    const size_t slash = caller.find_last_of("\\/");
    const std::string_view leaf = slash == std::string_view::npos ? caller : caller.substr(slash + 1);
    std::string out;
    out.reserve(leaf.size());
    for (char c : leaf)
    {
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
        out.push_back(c);
    }
    return out;
}

inline bool Contains(std::string_view haystack, std::string_view needle)
{
    return haystack.find(needle) != std::string_view::npos;
}

inline bool EndsWith(std::string_view value, std::string_view suffix)
{
    return value.size() >= suffix.size() && value.substr(value.size() - suffix.size()) == suffix;
}

// NGX core: _nvngx.dll, nvngx.dll or any module name containing _nvngx.
inline bool IsNgxCoreCaller(std::string_view caller)
{
    const std::string leaf = LowerLeaf(caller);
    return leaf == "_nvngx.dll" || leaf == "nvngx.dll" || Contains(leaf, "_nvngx");
}

// NGX OTA Streamline plugin model names such as 190_E658700.dll: digits '_' hex digits ".dll".
inline bool IsOtaNgxPluginName(std::string_view caller)
{
    const std::string leaf = LowerLeaf(caller);
    if (!EndsWith(leaf, ".dll") || leaf.size() <= 8)
        return false;
    const std::string_view stem(leaf.data(), leaf.size() - 4);
    const size_t underscore = stem.find('_');
    if (underscore == std::string_view::npos || underscore == 0 || underscore + 1 >= stem.size())
        return false;
    if (stem.find('_', underscore + 1) != std::string_view::npos)
        return false;
    for (size_t i = 0; i < underscore; ++i)
    {
        if (stem[i] < '0' || stem[i] > '9')
            return false;
    }
    for (size_t i = underscore + 1; i < stem.size(); ++i)
    {
        const char c = stem[i];
        const bool hex = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        if (!hex)
            return false;
    }
    return true;
}

// Modules that must always see the physical architecture (never the spoof): DLSS SR/RR/NR/DLSS-G feature modules
// (nvngx_*), NVAPI itself, the dlssg_sm86 backend and raw .bin payloads. NGX core (_nvngx.dll / nvngx.dll) is not
// an nvngx_* module and is handled separately.
inline bool IsNonFgModule(std::string_view caller)
{
    const std::string leaf = LowerLeaf(caller);
    if (IsNgxCoreCaller(leaf))
        return false;
    if (leaf.rfind("nvngx_", 0) == 0)
        return true;
    if (leaf.rfind("nvapi", 0) == 0)
        return true;
    if (leaf == "sm86_backend.dll")
        return true;
    return EndsWith(leaf, ".bin");
}

// Callers spoofed when OptiScaler replaces the external proxy's global spoof: everything the proxy rewrites except
// its exclusion list (game executables, OTA Streamline plugins, Streamline modules, dlssg/version/proxy modules) plus
// NGX core. Non-FG modules above are excluded (they keep or get the physical architecture).
inline bool IsProxyFgCaller(std::string_view caller)
{
    const std::string leaf = LowerLeaf(caller);
    if (IsNgxCoreCaller(leaf))
        return true;
    if (IsNonFgModule(leaf))
        return false;
    if (EndsWith(leaf, ".exe"))
        return true;
    if (IsOtaNgxPluginName(leaf))
        return true;
    if (Contains(leaf, "sl.common") || Contains(leaf, "sl.dlss_g") || Contains(leaf, "sl.interposer"))
        return true;
    if (leaf.rfind("sl.", 0) == 0)
        return true;
    return Contains(leaf, "dlssg") || Contains(leaf, "version");
}

// Internal mode keeps the pre-existing FG caller set: Streamline modules, dlssg/version/proxy modules and NGX core
// on non-Turing hardware (Turing NGX core stays physical, FG-FORZA-HORIZON-DIRECT-NGX-DLSSG-CRASH.md).
inline bool IsInternalFgCaller(std::string_view caller, uint32_t realArch)
{
    const std::string leaf = LowerLeaf(caller);
    if (IsNonFgModule(leaf))
        return false;
    if (EndsWith(leaf, ".exe"))
        return false;
    if (IsNgxCoreCaller(leaf))
        return realArch != kTuring;
    return Contains(leaf, "sl.common") || Contains(leaf, "sl.dlss_g") || Contains(leaf, "sl.interposer") ||
           Contains(leaf, "dlssg") || Contains(leaf, "version");
}

inline bool RuntimeLoaded(bool dllFound, bool dllLoaded, bool fsrFallbackActive)
{
    return dllFound && dllLoaded && !fsrFallbackActive;
}

// Explicit [DLSSG] AmpereMfgSpoofArchToGame value (1/true or 0/false): the user owns the proxy/arch behavior.
inline bool IsExplicitSpoofArchSetting(std::string_view value)
{
    std::string lower;
    for (char c : value)
    {
        if (c == ' ' || c == '\t')
            continue;
        lower.push_back(c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c);
    }
    return lower == "1" || lower == "true" || lower == "0" || lower == "false";
}

// OptiScaler takes over External arch spoofing only for an eligible variant (not the default sdli1995 package), only
// while the unlocker runtime is actually loaded, and only for auto/absent SpoofArchToGame. A missing DLL, sdli1995, or
// an explicit 1/0 setting leaves the proxy behavior untouched.
inline bool ExternalOwnsArchSpoof(bool variantEligible, bool runtimeLoaded, bool explicitSpoofSetting)
{
    return variantEligible && runtimeLoaded && !explicitSpoofSetting;
}

inline Decision Decide(std::string_view caller, const Inputs& in)
{
    Decision d;

    if (in.externalFgMode)
    {
        if (!in.externalSpoofOwned || !in.runtimeLoaded)
            return d; // unowned External session: leave the proxy / raw NVAPI answer untouched

        d.active = true;
        d.fgCaller = IsProxyFgCaller(caller);
        if (!in.mfgUnlockEnabled || !d.fgCaller)
            return d;

        if (in.realArch == kTuring)
        {
            d.spoof = true;
            d.target = kBlackwell;
            return d;
        }
        if (in.realArch == kAmpere)
        {
            d.spoof = true;
            const bool ngxCore = IsNgxCoreCaller(caller);
            d.target = (ngxCore && !in.is3101Runtime) ? kBlackwell : kAda;
            return d;
        }
        return d;
    }

    // Internal / non-External session: existing Ada spoof for FG callers; NGX core gets Blackwell on Ampere only
    // while the unlocker runs Internal mode with an actually loaded non-310.1 runtime.
    if (in.realArch == 0 || in.realArch >= kAda)
        return d;

    d.active = true;
    d.fgCaller = IsInternalFgCaller(caller, in.realArch);
    if (!in.mfgUnlockEnabled || !d.fgCaller)
        return d;

    d.spoof = true;
    const bool ngxCore = IsNgxCoreCaller(caller);
    if (ngxCore && in.realArch == kAmpere && in.internalMfgActive && in.runtimeLoaded && !in.is3101Runtime)
        d.target = kBlackwell;
    else
        d.target = kAda;
    return d;
}
} // namespace NgxArchSpoofPolicy
