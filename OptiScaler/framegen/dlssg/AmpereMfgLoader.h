#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace AmpereMfgLoader
{
enum class ModVariant : uint32_t
{
    Unknown = 0,
    Sdli1995 = 1,
    SilyNoMeta = 2,
    // Open-source reconstruction (A7mdwassa/dlssg_sm86): v0.4.3-bugfix2-compatible ABI, distinct identity so logs,
    // the menu and bug reports show which binary ran.
    DlssgSm86OpenSource = 3
};

inline constexpr bool IsSdli1995Family(ModVariant variant) noexcept
{
    return variant == ModVariant::Sdli1995 || variant == ModVariant::DlssgSm86OpenSource;
}

struct Status
{
    bool Enabled = false;           // Config says to use it
    bool DllFound = false;          // dlssg_sm86.dll found in OptiScaler/dlssg_sm86/
    bool IniWritten = false;        // dlssg_sm86.ini generated and written
    bool DllLoaded = false;         // LoadLibrary succeeded
    bool FsrFallbackActive = false; // 2X FG on Linux: internal FSR FG active
    bool HasSm75Support =
        false; // Loaded runtime binary contains dedicated SM75 kernel family (310.1 or unified 310.9 0.3.1+)
    bool Is3101Runtime =
        false; // True if 310.1 runtime (max ceiling 3 / 4X), false if 310.9 runtime (max ceiling 5 / 6X)
    bool SmoothMotionActive = false; // True if NVIDIA Smooth Motion DRS setting was applied/active
    bool HasDynamicMfgSupport =
        false; // Loaded runtime binary contains Dynamic Multi-Frame Generation support (SilyNoMeta fork)
    ModVariant Variant = ModVariant::Unknown; // Detected mod variant (Unknown, Sdli1995, SilyNoMeta, open-source)
    std::string ModName;                      // Human-readable mod name/version (e.g. "SilyNoMeta", "sdli1995")
    std::string ModVersion;      // Version the mod binary states about itself (e.g. "0.4.1"); empty when it states none
    bool AsiInitInvoked = false; // True if InitializeASI / DLSSG_UniversalProxy export was invoked
    bool LiveControlSupported = false; // True if DLSSG_RequestControl / DLSSG_SetDisplayTarget exports are available
    bool LiveControlActive = false;    // True if a live control command has been dispatched to the running module
    std::wstring LoadedDllPath;        // Absolute path of loaded DLL
    std::string ErrorMessage;          // Human-readable error if anything failed
    std::wstring GameDlssgPath;        // nvngx_dlssg.dll NGX loads for the game; empty until NGX init
    std::string GameDlssgVersion;      // Its file version (e.g. "3.7.10"); empty when unread
    bool GameDlssgGenerationA = false; // Pre-310 runtime, which sdli1995 0.4.1+ does not take over
    bool SrFilesFound = false;         // dlssg_sm86\sr\ snippet + kernel pack beside the mod (sdli1995 0.4.3 SR route)
    bool RrFilesFound = false;         // dlssg_sm86\rr\ snippet + kernel pack beside the mod (sdli1995 0.4.3 RR route)
};

#pragma pack(push, 1)
/// Struct passed to DLSSG_RequestControl (version 1, size 0x14 / 20 bytes)
struct DLSSG_ControlRequest
{
    uint32_t version = 1;    // ABI version (1)
    uint32_t mode = 0;       // 0 = FollowGame, 1 = Dynamic, 2 = Fixed Multiplier, 3 = Adaptive Vulkan
    uint32_t multiplier = 0; // 2..6 (used when mode == 2)
    uint32_t targetFPS = 0;  // Target FPS (0 = unconstrained/auto, 10..1000)
    uint32_t flags = 0;      // Reserved / flags
};
#pragma pack(pop)

using PFN_DLSSG_RequestControl = bool (*)(const DLSSG_ControlRequest* req);
using PFN_DLSSG_SetDisplayTarget = bool (*)(uint32_t targetFps);
using PFN_DLSSG_RequestUI = bool (*)(uint32_t mode);

Status LastStatus();
inline Status GetStatus() { return LastStatus(); }

/// Probes candidate paths for a dlssg_sm86 binary without loading it or writing files.
/// Populates status with candidate path, mod variant, SM75 support, 310.1 status, etc.
Status ProbeCandidate(bool forceRefresh = false);

/// Called after DLL initialization, once GPU/environment information is available.
void TrySetup();

/// Regenerates and writes companion dlssg_sm86.ini (e.g. after in-game settings toggle).
bool WriteCompanionIni();

/// Records the nvngx_dlssg.dll NGX will load from the feature path list and warns once when the loaded mod does
/// not take it over (pre-310 runtime with sdli1995 0.4.1+, DLSS Unlocked #61).
void NoteGameDlssgRuntime(const std::vector<std::wstring>& searchPaths);

/// Dispatches live programmatic control to the running SilyNoMeta module without restarting.
/// mode: 0 = FollowGame, 1 = Dynamic MFG, 2 = Fixed Multiplier
/// targetFps: 0 = unconstrained/auto, 10..1000
/// multiplier: 2..6 (when mode == 2)
bool ApplyLiveControl(uint32_t mode, uint32_t targetFps, uint32_t multiplier);

/// Dynamically updates the display target FPS in the running SilyNoMeta module.
bool ApplyDisplayTargetLive(uint32_t targetFps);

/// Dynamically updates UI recomposition mode in the running SilyNoMeta module (0 = FollowGame, 1 = Auto, 2 = Force).
bool ApplyUIModeLive(uint32_t uiMode);

/// Checks if an architecture ID represents Turing (SM75).
inline bool IsTuringArch(uint32_t archId) { return (archId == 0x00000160) || ((archId & 0xFFF0) == 0x0160); }

/// Checks if an architecture ID represents Ampere (SM86).
inline bool IsAmpereArch(uint32_t archId) { return (archId == 0x00000170) || ((archId & 0xFFF0) == 0x0170); }

/// Resolves the companion INI MaxGeneratedFrames setting.
/// MaxFrames is clamped to [1, maxCeiling] (preserving 1 for 2X FG, up to maxCeiling).
/// On Linux, NvApiHooks keeps the NvAPI_D3D12_SetFlipConfig stub for native 2X
/// (LinuxFlipConfigPolicy::ModRunsNative2X), so both Windows and Linux support single-frame 2X FG (MaxGeneratedFrames =
/// 1) without artificial elevation.
inline int ResolveMaxGeneratedFrames(int configuredMaxFrames, bool /*onLinux*/ = false, int maxCeiling = 3)
{
    if (configuredMaxFrames <= 0 || configuredMaxFrames > maxCeiling)
        configuredMaxFrames = maxCeiling;

    return configuredMaxFrames;
}

/// Returns true if Linux FG should fall back to OptiScaler's internal FG pipeline (DLSSG input -> FSRFG/XeFG output)
/// instead of sideloading dlssg_sm86.
/// Mode: "auto" (default, falls back when configuredMaxFrames <= 1 and dynamicMfg is off), "true"/"on"/"1" (force
/// fallback), "false"/"off"/"0" (force external dlssg_sm86).
inline bool ShouldFallbackToFsrFg(int configuredMaxFrames, bool onLinux, bool mfgUnlockEnabled,
                                  const std::string& fallbackSetting = "auto", bool dynamicMfg = false)
{
    if (!onLinux || !mfgUnlockEnabled)
        return false;

    if (fallbackSetting == "true" || fallbackSetting == "1" || fallbackSetting == "on" || fallbackSetting == "True")
        return true;

    if (fallbackSetting == "false" || fallbackSetting == "0" || fallbackSetting == "off" || fallbackSetting == "False")
        return false;

    // In auto mode, if Dynamic MFG is active, do not fall back to single-frame 2X internal FG
    if (dynamicMfg)
        return false;

    // "auto": fall back to internal FG on Linux when configured for single-frame (2X FG)
    return (configuredMaxFrames <= 1);
}

/// Default pipeline of the Linux fallback ([DLSSG] AmpereMfgLinuxFallbackType unset or auto). XeFG since 0.9.94:
/// libxess_fg.dll / libxell.dll ship in OptiScaler\ and are preloaded outside External mode, and its vkd3d-proton
/// pacing and Wine swapchain-init problems are fixed. FSR FG stays selectable (it also handles R16G16B16A16 HDR).
inline constexpr const char* kDefaultLinuxFallbackType = "xefg";

/// Resolves the fallback pipeline type string ("fsrfg" or "xefg"). auto, empty or unknown text: the default.
inline std::string ResolveFallbackFgType(const std::string& fallbackType = kDefaultLinuxFallbackType)
{
    std::string lower = fallbackType;
    for (auto& c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (lower == "xefg" || lower == "fsrfg")
        return lower;
    return kDefaultLinuxFallbackType;
}

constexpr uint32_t DRS_OVERRIDE_DLSSG_MULTI_FRAME_COUNT_ID = 0x104D6667;
constexpr uint32_t DRS_OVERRIDE_MAX_DLSSG_DYNAMIC_MULTI_FRAME_COUNT_ID = 0x10562D0F;

/// Evaluates whether a DRS query matches a DLSSG multi-frame setting and resolves
/// the overridden value when running on Linux with Ampere MFG unlock enabled.
inline bool TryResolveDrsMultiFrameSetting(uint32_t settingId, int configuredMaxFrames, bool onLinux,
                                           bool mfgUnlockEnabled, uint32_t& outValue, int maxCeiling = 3,
                                           int explicitOverrideCount = 0, bool dynamicMfg = false)
{
    if (!onLinux || !mfgUnlockEnabled)
        return false;

    // Static multi-frame multiplier override:
    // 0x104D6667 forcibly overrides Streamline's frame generation multiplier.
    // We only override it when:
    // 1. An explicit user override is configured (FGDLSSGOverrideInterpolationCount > 0), OR
    // 2. The user configured single-frame generation (configuredMaxFrames == 1) WITHOUT Dynamic MFG,
    //    where the Linux 2X elevation workaround in dlssg_sm86.ini requires setting DRS to 1 to force single-frame 2X
    //    FG.
    // When Dynamic MFG is active, we do not force static 1 because dynamic pacing controls the multiplier.
    // If configuredMaxFrames > 1 (e.g. 3 or 5) and no explicit override is set, we do NOT intercept 0x104D6667,
    // allowing the game's in-engine FG setting (e.g. Cyberpunk 2077 2X FG) to control the multiplier without
    // causing extreme swapchain pacing judder and micro-stutter.
    if (settingId == DRS_OVERRIDE_DLSSG_MULTI_FRAME_COUNT_ID)
    {
        if (explicitOverrideCount > 0)
        {
            int clamped = explicitOverrideCount > maxCeiling ? maxCeiling : explicitOverrideCount;
            outValue = static_cast<uint32_t>(clamped);
            return true;
        }
        if (configuredMaxFrames == 1 && !dynamicMfg)
        {
            outValue = 1;
            return true;
        }
        return false;
    }

    // Dynamic multi-frame ceiling override:
    // 0x10562D0F sets the maximum generated frame ceiling that Streamline can dynamically select.
    // When Dynamic MFG is enabled, always advertise maxCeiling (e.g. 5 on 310.9) so Streamline exposes Dynamic MFG
    // even if configuredMaxFrames is 1 (which would otherwise cause Streamline to hide DMFG from graphics settings).
    // When Dynamic MFG is not enabled, do not override when configured for single-frame (<= 1), because Streamline
    // requires dynamic max > 1.
    if (settingId == DRS_OVERRIDE_MAX_DLSSG_DYNAMIC_MULTI_FRAME_COUNT_ID)
    {
        if (dynamicMfg)
        {
            outValue = static_cast<uint32_t>(maxCeiling);
            return true;
        }

        if (configuredMaxFrames <= 1)
            return false;

        int clamped = configuredMaxFrames;
        if (clamped <= 0 || clamped > maxCeiling)
            clamped = maxCeiling;
        outValue = static_cast<uint32_t>(clamped);
        return true;
    }

    return false;
}

/// Formats dlssg_sm86.ini content with Native 0.2.4 specification and strict clamping.
inline std::string FormatIniContent(int maxFrames, const std::string& kernelImg, int hwBilinear = 0,
                                    const std::string& router = "SM86", int logLevel = 1)
{
    // Native 0.2.4 strictly requires: MaxGeneratedFrames must be 1, 2 or 3
    if (maxFrames <= 0 || maxFrames > 3)
        maxFrames = 3;

    std::string validKernel = kernelImg;
    if (validKernel != "PTX" && validKernel != "Cubin")
        validKernel = "Auto";

    std::string validRouter = router;
    if (validRouter != "SM75" && validRouter != "SM86" && validRouter != "Auto")
        validRouter = "SM86";

    int validHwBilinear = (hwBilinear == 1) ? 1 : 0;
    int validLogLevel = (logLevel >= 0 && logLevel <= 3) ? logLevel : 1;

    std::ostringstream ss;
    ss << "; Native 0.2.4. Restart the game after changing this file.\n";
    ss << "[Compatibility]\n";
    ss << "Router=" << validRouter << "\n";
    ss << "KernelImage=" << validKernel << "\n";
    ss << "HardwareBilinear=" << validHwBilinear << "\n\n";
    ss << "[FrameGeneration]\n";
    ss << "MaxGeneratedFrames=" << maxFrames << "\n\n";
    ss << "[Logging]\n";
    ss << "Level=" << validLogLevel << "\n";

    return ss.str();
}

/// The [DLSSG] Optimized tier written to dlssg_sm86.ini: 0..3, anything else is written as 1 (the mod's default).
inline int ValidOptimized(int optimized) { return (optimized >= 0 && optimized <= 3) ? optimized : 1; }

/// Formats dlssg_sm86.ini content with 0.3.x specification ([General], [FrameGeneration] Optimized 0-3,
/// MaxGeneratedFrames up to 5, [Compatibility] Preset, SpoofArchToGame, DynamicMFG/DynamicTargetFPS).
/// When OptiScaler owns the architecture spoof (Internal or External FG mode with the unlocker) or on Turing hardware
/// (realArch == 0x160), auto/absent SpoofArchToGame resolves to 0 so the proxy's global NVAPI hook does not conflict
/// with OptiScaler's caller-scoped GetArchInfo spoof. Explicit 1/0 is still written as-is (escape hatch).
inline std::string FormatIniContent030(int maxFrames, int optimized = 1, const std::string& preset = "Auto",
                                       const std::string& kernelImg = "Auto", int hwBilinear = 0,
                                       const std::string& router = "Auto", int logLevel = 1,
                                       const std::string& spoofArch = "Auto", bool dynamicMfg = false,
                                       float dynamicTargetFps = 0.0f, bool hasDynamicMfgSupport = false,
                                       bool optiScalerOwnsArchSpoof = false, uint32_t realArch = 0)
{
    // Clamping of MaxGeneratedFrames for 0.3.x: 1 to 5 (5 = 6X)
    if (maxFrames <= 0 || maxFrames > 5)
        maxFrames = 5;

    std::string validKernel = kernelImg;
    if (validKernel != "PTX" && validKernel != "Cubin")
        validKernel = "Auto";

    std::string validRouter = router;
    if (validRouter != "SM75" && validRouter != "SM86" && validRouter != "Auto")
        validRouter = "Auto";

    std::string validPreset = preset;
    if (validPreset != "A" && validPreset != "B" && validPreset != "C" && validPreset != "a" && validPreset != "b" &&
        validPreset != "c")
        validPreset = "Auto";
    else if (validPreset == "a")
        validPreset = "A";
    else if (validPreset == "b")
        validPreset = "B";
    else if (validPreset == "c")
        validPreset = "C";

    int validOptimized = ValidOptimized(optimized);
    int validHwBilinear = (hwBilinear == 1) ? 1 : 0;
    int validLogLevel = (logLevel >= 0 && logLevel <= 3) ? logLevel : 1;

    std::ostringstream ss;
    ss << "; DLSSG SM86 configuration. Restart the game after changing this file.\n";
    ss << "[General]\n";
    ss << "Enabled=1\n\n";
    ss << "[FrameGeneration]\n";
    ss << "Optimized=" << validOptimized << "\n";
    ss << "MaxGeneratedFrames=" << maxFrames << "\n";
    ss << "Engine=DLSS\n";
    if (dynamicMfg)
    {
        ss << "DynamicMFG=1\n";
        int targetInt = (dynamicTargetFps > 0.0f) ? static_cast<int>(dynamicTargetFps + 0.5f) : 0;
        ss << "DynamicTargetFPS=" << targetInt << "\n";
    }
    else if (hasDynamicMfgSupport)
    {
        ss << "DynamicMFG=0\n";
        ss << "DynamicTargetFPS=0\n";
    }
    ss << "\n";
    ss << "[DLSSG]\n";
    ss << "Optimized=" << validOptimized << "\n";
    ss << "Preset=" << validPreset << "\n\n";
    ss << "[Compatibility]\n";
    ss << "Preset=" << validPreset << "\n";
    ss << "Router=" << validRouter << "\n";
    ss << "KernelImage=" << validKernel << "\n";
    ss << "HardwareBilinear=" << validHwBilinear << "\n";
    const bool isTuring = IsTuringArch(realArch);
    if (spoofArch == "1" || spoofArch == "true")
        ss << "SpoofArchToGame=1\n";
    else if (spoofArch == "0" || spoofArch == "false")
        ss << "SpoofArchToGame=0\n";
    else if (optiScalerOwnsArchSpoof || isTuring)
        ss << "SpoofArchToGame=0\n";
    ss << "\n";
    ss << "[Logging]\n";
    ss << "Level=" << validLogLevel << "\n";
    ss << "Directory=dlssg_sm86\\logs\n\n";
    ss << "[Runtime]\n";
    ss << "Mode=Bundled\n";
    ss << "CacheDirectory=\n";

    return ss.str();
}

/// Adds [Compatibility] SpoofArchValue to an INI made by FormatIniContent030. Only called for 0.4.3-family builds
/// (WithSdli043Keys); empty/default leaves the mod's own Auto default untouched. Canonical: Auto / Ada / Blackwell.
inline std::string AppendSpoofArchValueKey(const std::string& ini, const std::string& value)
{
    std::string lower = value;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string canonical;
    if (lower == "auto")
        canonical = "Auto";
    else if (lower == "ada" || lower == "0x190")
        canonical = "Ada";
    else if (lower == "blackwell" || lower == "0x1b0")
        canonical = "Blackwell";
    if (canonical.empty())
        return ini;

    const std::string line = "SpoofArchValue=" + canonical + "\n";
    const std::string header = "[Compatibility]\n";
    std::string out = ini;
    if (const auto pos = out.find(header); pos != std::string::npos)
        out.insert(pos + header.size(), line);
    else
        out += "\n" + header + line;
    return out;
}

/// Adds the open-source reconstruction's [DLSSG] LinuxCuModuleBridge switch to an INI made by FormatIniContent030.
/// Goes inside the existing [DLSSG] section (a second header is never written); the key is only emitted for the
/// open-source ModVariant, never for the closed-source sdli1995 build.
inline std::string AppendLinuxCuModuleBridgeKey(const std::string& ini, bool enabled)
{
    const std::string line = std::string("LinuxCuModuleBridge=") + (enabled ? "true" : "false") + "\n";
    const std::string header = "[DLSSG]\n";
    std::string out = ini;
    if (const auto pos = out.find(header); pos != std::string::npos)
        out.insert(pos + header.size(), line);
    else
        out += "\n" + header + line;
    return out;
}

/// Effective value of the open-source proxy's own Linux CuModule bridge under OptiScaler.
/// An explicit AmpereMfgOpenSourceCuModuleBridge value wins; unset ("auto") keeps the proxy bridge off while
/// OptiScaler's own bridge is on, and turns it on when OptiScaler's bridge is explicitly off so Linux DLSS-G never
/// ends up with no bridge at all.
inline bool OpenSourceProxyCuModuleBridgeEnabled(bool explicitValue, bool hasExplicitValue,
                                                 bool optiScalerBridgeEnabled) noexcept
{
    return hasExplicitValue ? explicitValue : !optiScalerBridgeEnabled;
}

/// Whether the proxy's NVAPI QueryInterface hook (which owns both architecture spoofing and the CuModule bridge) is
/// installed for the given generated INI. Mirrors FormatIniContent030's SpoofArchToGame selection.
inline bool OpenSourceProxyBridgeHookSupported(const std::string& spoofArch, bool optiScalerOwnsArchSpoof,
                                               uint32_t realArch) noexcept
{
    std::string lower = spoofArch;
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower == "1" || lower == "true")
        return true;
    if (lower == "0" || lower == "false")
        return false;
    return !(optiScalerOwnsArchSpoof || IsTuringArch(realArch));
}

/// Resolves the SilyNoMeta DLSSG_RequestControl mode and multiplier based on configured options:
/// - Dynamic MFG active: mode 1 (Dynamic), multiplier 0
/// - Explicit user override active (FGDLSSGOverrideInterpolationCount > 0): mode 2 (Fixed Multiplier), multiplier =
/// override + 1
/// - Default / Unset override: mode 0 (FollowGame / Driver mode), multiplier 0 (game in-engine menu controls
/// multiplier)
inline void ResolveControlModeAndMultiplier(bool dynamicMfg, int explicitOverrideFrames, int maxCeiling,
                                            uint32_t& outMode, uint32_t& outMultiplier)
{
    if (dynamicMfg)
    {
        outMode = 1;
        outMultiplier = 0;
    }
    else if (explicitOverrideFrames > 0)
    {
        outMode = 2;
        int clamped = (explicitOverrideFrames > maxCeiling) ? maxCeiling : explicitOverrideFrames;
        outMultiplier = static_cast<uint32_t>(clamped + 1);
    }
    else
    {
        outMode = 0;
        outMultiplier = 0;
    }
}

/// Resolves the SilyNoMeta DLSSG_RequestControl mode and multiplier for the internal FG route:
/// - Dynamic MFG explicitly requested: mode 1 (Dynamic), multiplier 0 (target FPS is conveyed separately)
/// - Default: mode 0 (FollowGame / Driver mode), multiplier 0; OptiScaler owns the multiplier via
///   slDLSSGSetOptions / InterpolationCount; a fixed multiplier (mode 2) would fight it
inline void ResolveControlModeAndMultiplierInternal(bool dynamicMfg, uint32_t& outMode, uint32_t& outMultiplier)
{
    if (dynamicMfg)
    {
        outMode = 1;
        outMultiplier = 0;
    }
    else
    {
        outMode = 0;
        outMultiplier = 0;
    }
}

/// Merges or appends the [DLSSG-SM86-75-COMPANION] section into existing ReShade.ini text content,
/// or creates a new ReShade.ini string if existingContent is empty.
/// All other sections and keys in ReShade.ini are preserved verbatim.
inline std::string MergeReshadeCompanionContent(const std::string& existingContent, bool dynamicMfg,
                                                float dynamicTargetFps, int fixedMultiplier = 0,
                                                int uiRecomposition = 1)
{
    // In ReShade.ini companion:
    // Multiplier: 0 = FollowGame, 2..6 = Fixed multiplier
    int multiplier = (!dynamicMfg && fixedMultiplier >= 2 && fixedMultiplier <= 6) ? fixedMultiplier : 0;
    int dynamicVal = dynamicMfg ? 1 : 0;
    int targetFpsInt = (dynamicTargetFps > 0.0f) ? static_cast<int>(dynamicTargetFps + 0.5f) : 0;
    int validUi = (uiRecomposition >= 0 && uiRecomposition <= 2) ? uiRecomposition : 1;

    std::ostringstream newSection;
    newSection << "[DLSSG-SM86-75-COMPANION]\n";
    newSection << "VulkanFamily=0\n";
    newSection << "Multiplier=" << multiplier << "\n";
    newSection << "Dynamic=" << dynamicVal << "\n";
    newSection << "TargetFPS=" << targetFpsInt << "\n";
    newSection << "DLSSRenderScale=0\n";
    newSection << "UIRecomposition=" << validUi << "\n";

    if (existingContent.empty())
    {
        std::ostringstream out;
        out << "; Merge this section; preserve the rest of your ReShade.ini.\n";
        out << "; Do not add this companion to ADDON.LoadFromDllMain.\n";
        out << newSection.str();
        return out.str();
    }

    std::istringstream inStream(existingContent);
    std::ostringstream outStream;
    std::string line;
    bool inCompanionSection = false;
    bool sectionWritten = false;

    while (std::getline(inStream, line))
    {
        // Strip trailing carriage return if CRLF
        std::string trimmed = line;
        if (!trimmed.empty() && trimmed.back() == '\r')
            trimmed.pop_back();

        // Check for section header
        if (!trimmed.empty() && trimmed.front() == '[')
        {
            if (trimmed == "[DLSSG-SM86-75-COMPANION]")
            {
                inCompanionSection = true;
                if (!sectionWritten)
                {
                    outStream << newSection.str();
                    sectionWritten = true;
                }
                continue;
            }
            else
            {
                inCompanionSection = false;
            }
        }

        if (inCompanionSection)
        {
            // Skip old keys inside [DLSSG-SM86-75-COMPANION]
            continue;
        }

        outStream << line << "\n";
    }

    if (!sectionWritten)
    {
        if (!existingContent.empty() && existingContent.back() != '\n')
            outStream << "\n";
        outStream << "\n" << newSection.str();
    }

    return outStream.str();
}

/// Scans one binary for SM75 kernel-family markers: 1 = found, 0 = none, -1 = states it has no SM75 family.
inline int ScanSm75Markers(const std::filesystem::path& dllPath)
{
    std::ifstream file(dllPath, std::ios::binary);
    if (!file.is_open())
        return 0;

    constexpr size_t bufferSize = 65536;
    std::string buffer(bufferSize, '\0');
    const std::string needleSm75Slots = "DLSSG_SM75_SLOTS";
    const std::string needleSm75Family = "sm75_family";
    const std::string needleCubinSm75 = "cubin_sm75";
    const std::string needleSm75Hw = "executed_on_sm75_hardware";
    const std::string needle3109NoSm75 = "The 310.9 backend has no SM75";
    // Modular backends export DlssgMod_TuringHost for Turing-host routing; the open-source reconstruction
    // (external/dlssg_sm86) no longer embeds the old cubin_sm75/ptx_sm75 strings in its backend.
    const std::string needleTuringHost = "DlssgMod_TuringHost";

    auto makeUtf16Le = [](std::string_view ascii) -> std::string
    {
        std::string out;
        out.reserve(ascii.size() * 2);
        for (char c : ascii)
        {
            out.push_back(c);
            out.push_back('\0');
        }
        return out;
    };
    const std::string needleSm75Bridge16 = makeUtf16Le("SM75/SM86");

    bool foundSm75 = false;
    std::string overlap;
    while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
    {
        size_t bytesRead = file.gcount();
        std::string chunk = overlap + std::string(buffer.data(), bytesRead);
        if (chunk.find(needle3109NoSm75) != std::string::npos)
            return -1;
        if (!foundSm75 &&
            (chunk.find(needleSm75Slots) != std::string::npos || chunk.find(needleSm75Family) != std::string::npos ||
             chunk.find(needleCubinSm75) != std::string::npos || chunk.find(needleSm75Hw) != std::string::npos ||
             chunk.find(needleSm75Bridge16) != std::string::npos || chunk.find(needleTuringHost) != std::string::npos))
        {
            foundSm75 = true;
        }
        constexpr size_t maxNeedle = 64;
        if (chunk.size() >= maxNeedle)
            overlap = chunk.substr(chunk.size() - maxNeedle + 1);
        else
            overlap = chunk;
    }

    return foundSm75 ? 1 : 0;
}

/// Detects if a dlssg_sm86 install has the SM75 kernel family (310.1 build, 0.3.1+ unified 310.9 build, or the
/// 0.4.x modular backend).
inline bool HasSm75KernelFamily(const std::filesystem::path& dllPath)
{
    if (dllPath.empty())
        return false;

    if (dllPath.wstring().find(L"310.1") != std::wstring::npos)
        return true;

    const int proxy = ScanSm75Markers(dllPath);
    if (proxy != 0)
        return proxy > 0;

    // 0.4.1 removed [Compatibility] SM75Family and with it the proxy's marker; the SM75 kernels live in the modular
    // backend beside the proxy.
    std::error_code ec;
    const auto dir = dllPath.parent_path();
    for (const auto& backend :
         { dir / L"dlssg_sm86" / L"backend" / L"sm86_backend.dll", dir / L"backend" / L"sm86_backend.dll" })
    {
        if (std::filesystem::exists(backend, ec))
            return ScanSm75Markers(backend) > 0;
    }
    return false;
}

/// Detects if a dlssg_sm86 binary represents the 310.1 runtime (4X / MaxGeneratedFrames=3 ceiling)
/// rather than the 310.9+ runtime (6X / MaxGeneratedFrames=5 ceiling).
inline bool Is3101Runtime(const std::filesystem::path& dllPath)
{
    if (dllPath.empty())
        return false;

    if (dllPath.wstring().find(L"310.1") != std::wstring::npos)
        return true;

    std::ifstream file(dllPath, std::ios::binary);
    if (!file.is_open())
        return false;

    constexpr size_t bufferSize = 65536;
    std::string buffer(bufferSize, '\0');
    const std::string needle3101 = "dlssg-310.1";
    const std::string needle3109 = "dlssg-310.9";

    std::string overlap;
    while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
    {
        size_t bytesRead = file.gcount();
        std::string chunk = overlap + std::string(buffer.data(), bytesRead);
        if (chunk.find(needle3109) != std::string::npos)
            return false;
        if (chunk.find(needle3101) != std::string::npos)
            return true;
        constexpr size_t maxNeedle = 32;
        if (chunk.size() >= maxNeedle)
            overlap = chunk.substr(chunk.size() - maxNeedle + 1);
        else
            overlap = chunk;
    }

    return false;
}

/// Detects if a dlssg_sm86 binary contains Dynamic Multi-Frame Generation support (e.g. SilyNoMeta fork).
inline bool HasDynamicMfgSupport(const std::filesystem::path& dllPath)
{
    if (dllPath.empty())
        return false;

    auto makeUtf16Le = [](std::string_view ascii) -> std::string
    {
        std::string out;
        out.reserve(ascii.size() * 2);
        for (char c : ascii)
        {
            out.push_back(c);
            out.push_back('\0');
        }
        return out;
    };

    const std::string needleDynamicMfg = "DynamicMFG";
    const std::string needleDynamicMfg16 = makeUtf16Le(needleDynamicMfg);
    const std::string needleDynamicTarget = "DynamicTargetFPS";
    const std::string needleDynamicTarget16 = makeUtf16Le(needleDynamicTarget);
    const std::string needleActivateMfg = "ActivateDynamicMFG";
    const std::string needleActivateMfg16 = makeUtf16Le(needleActivateMfg);
    const std::string needleSilyNoMeta = "SilyNoMeta";
    const std::string needleSilyNoMeta16 = makeUtf16Le(needleSilyNoMeta);

    // SilyNoMeta v0.3.5-2 Universal Proxy export and string needles
    const std::string needleRequestControl = "DLSSG_RequestControl";
    const std::string needleUniversalProxy = "DLSSG_UniversalProxy";
    const std::string needleSetDisplayTarget = "DLSSG_SetDisplayTarget";
    const std::string needleGetControlStatus = "DLSSG_GetControlStatus";
    const std::string needleGetProxyRole = "DLSSG_GetProxyRole";
    const std::string needleRuntimeAnchor = "DLSSG_RuntimeAnchor";
    const std::string needleControlEngine = "Control engine";
    const std::string needleControlEngine16 = makeUtf16Le(needleControlEngine);
    const std::string needleCompanion16 = makeUtf16Le("DLSSG-SM86-75-COMPANION");
    const std::string needleSm8675_16 = makeUtf16Le("DLSSG-SM86-75");

    std::ifstream file(dllPath, std::ios::binary);
    if (file.is_open())
    {
        constexpr size_t bufferSize = 65536;
        std::string buffer(bufferSize, '\0');

        std::string overlap;
        while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
        {
            size_t bytesRead = file.gcount();
            std::string chunk = overlap + std::string(buffer.data(), bytesRead);
            if (chunk.find(needleDynamicMfg) != std::string::npos ||
                chunk.find(needleDynamicMfg16) != std::string::npos ||
                chunk.find(needleDynamicTarget) != std::string::npos ||
                chunk.find(needleDynamicTarget16) != std::string::npos ||
                chunk.find(needleActivateMfg) != std::string::npos ||
                chunk.find(needleActivateMfg16) != std::string::npos ||
                chunk.find(needleSilyNoMeta) != std::string::npos ||
                chunk.find(needleSilyNoMeta16) != std::string::npos ||
                chunk.find(needleRequestControl) != std::string::npos ||
                chunk.find(needleUniversalProxy) != std::string::npos ||
                chunk.find(needleSetDisplayTarget) != std::string::npos ||
                chunk.find(needleGetControlStatus) != std::string::npos ||
                chunk.find(needleGetProxyRole) != std::string::npos ||
                chunk.find(needleRuntimeAnchor) != std::string::npos ||
                chunk.find(needleControlEngine) != std::string::npos ||
                chunk.find(needleControlEngine16) != std::string::npos ||
                chunk.find(needleCompanion16) != std::string::npos || chunk.find(needleSm8675_16) != std::string::npos)
            {
                return true;
            }
            constexpr size_t maxNeedle = 64;
            if (chunk.size() >= maxNeedle)
                overlap = chunk.substr(chunk.size() - maxNeedle + 1);
            else
                overlap = chunk;
        }
    }

    return false;
}

/// Detects which mod variant/fork a dlssg_sm86 binary represents (sdli1995 vs SilyNoMeta).
/// Reads the version a mod binary states about itself; empty when it states none. Never a guess.
/// - sdli1995 (0.4.1+): the log-session metadata field "version" (stored as `version\0` + `0.4.1`).
/// - SilyNoMeta: the text after "Control engine v", ASCII or UTF-16LE.
inline std::string ParseModVersionToken(const std::string& data, size_t pos, size_t stride)
{
    // Accepts N.N[.N[.N]] with an optional -suffix, e.g. 0.4.1 or 0.3.5-5.
    std::string token;
    for (size_t i = pos; i < data.size() && token.size() < 24; i += stride)
    {
        if (stride == 2 && (i + 1 >= data.size() || data[i + 1] != '\0'))
            break;
        const char c = data[i];
        if (std::isalnum(static_cast<unsigned char>(c)) || c == '.' || c == '-')
            token.push_back(c);
        else
            break;
    }

    const size_t dash = token.find('-');
    const std::string core = token.substr(0, dash);
    const std::string suffix = dash == std::string::npos ? std::string() : token.substr(dash + 1);

    size_t parts = 0;
    for (size_t start = 0; start <= core.size(); ++parts)
    {
        const size_t dot = std::min(core.find('.', start), core.size());
        if (dot == start || !std::all_of(core.begin() + start, core.begin() + dot, ::isdigit))
            return {};
        start = dot + 1;
    }
    if (parts < 2 || parts > 4)
        return {};
    if (dash != std::string::npos &&
        (suffix.empty() || !std::all_of(suffix.begin(), suffix.end(),
                                        [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; })))
        return {};
    return token;
}

inline std::string ReadEmbeddedModVersion(const std::filesystem::path& dllPath, ModVariant variant)
{
    struct Needle
    {
        std::string text;
        size_t stride;
        bool skipNulls;
    };
    std::vector<Needle> needles;
    if (IsSdli1995Family(variant))
        needles.push_back({ std::string("version\0", 8), 1, true });
    else if (variant == ModVariant::SilyNoMeta)
    {
        std::string wide;
        for (char c : std::string("Control engine v"))
        {
            wide.push_back(c);
            wide.push_back('\0');
        }
        needles.push_back({ "Control engine v", 1, false });
        needles.push_back({ wide, 2, false });
    }
    else
        return {};

    std::ifstream file(dllPath, std::ios::binary);
    if (!file.is_open())
        return {};

    constexpr size_t bufferSize = 65536;
    constexpr size_t overlapSize = 128;
    std::string buffer(bufferSize, '\0');
    std::string overlap;
    while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
    {
        const std::string chunk = overlap + std::string(buffer.data(), static_cast<size_t>(file.gcount()));
        for (const auto& needle : needles)
        {
            for (size_t at = chunk.find(needle.text); at != std::string::npos; at = chunk.find(needle.text, at + 1))
            {
                size_t pos = at + needle.text.size();
                while (needle.skipNulls && pos < chunk.size() && chunk[pos] == '\0' &&
                       pos - at < needle.text.size() + 8)
                    ++pos;
                const auto version = ParseModVersionToken(chunk, pos, needle.stride);
                if (!version.empty())
                    return version;
            }
        }
        overlap = chunk.size() > overlapSize ? chunk.substr(chunk.size() - overlapSize) : chunk;
    }

    if (IsSdli1995Family(variant))
    {
        // The open-source reconstruction (A7mdwassa/dlssg_sm86) keeps the release version literal ("0.4.3-bugfix2")
        // as a separate string-table entry instead of storing it right after "version\0". Accept only a standalone,
        // NUL-terminated version token in the neighbourhood of the log-session "version\0" field, preferring the
        // closest one. Runtime versions (e.g. 310.9.16.0) live farther away; arbitrary strings are never parsed.
        file.clear();
        file.seekg(0, std::ios::beg);
        const std::string data((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
        const std::string needle("version\0", 8);
        constexpr size_t kWindow = 1024;
        std::string best;
        size_t bestDistance = kWindow + 1;
        for (size_t at = data.find(needle); at != std::string::npos; at = data.find(needle, at + 1))
        {
            const size_t lo = at > kWindow ? at - kWindow : 0;
            const size_t hi = std::min(data.size(), at + needle.size() + kWindow);
            for (size_t start = lo; start < hi; ++start)
            {
                if (start > 0 && data[start - 1] != '\0')
                    continue;
                const auto token = ParseModVersionToken(data, start, 1);
                if (token.empty())
                    continue;
                const size_t end = start + token.size();
                if (end >= data.size() || data[end] != '\0')
                    continue;
                const size_t distance = start < at ? at - start : start - at;
                if (distance < bestDistance)
                {
                    best = token;
                    bestDistance = distance;
                }
            }
        }
        if (!best.empty())
            return best;
    }

    return {};
}

inline std::string ModDisplayName(ModVariant variant, const std::string& version)
{
    const char* family = variant == ModVariant::Sdli1995              ? "sdli1995"
                         : variant == ModVariant::SilyNoMeta          ? "SilyNoMeta"
                         : variant == ModVariant::DlssgSm86OpenSource ? "dlssg_sm86-open-source"
                                                                      : "Unknown";
    return version.empty() || variant == ModVariant::Unknown ? std::string(family)
                                                             : std::string(family) + " v" + version;
}

inline ModVariant DetectModVariant(const std::filesystem::path& dllPath, std::string* outModName = nullptr,
                                   std::string* outVersion = nullptr)
{
    std::error_code ec;
    if (dllPath.empty() || !std::filesystem::exists(dllPath, ec))
    {
        if (outModName)
            *outModName = "Unknown";
        if (outVersion)
            outVersion->clear();
        return ModVariant::Unknown;
    }

    auto makeUtf16Le = [](std::string_view ascii) -> std::string
    {
        std::string out;
        out.reserve(ascii.size() * 2);
        for (char c : ascii)
        {
            out.push_back(c);
            out.push_back('\0');
        }
        return out;
    };

    // First check for sdli1995 v0.4.0 modular layout beside the DLL
    auto parentDir = dllPath.parent_path();
    bool hasModular040 = (std::filesystem::exists(parentDir / L"dlssg_sm86" / L"backend" / L"sm86_backend.dll", ec) ||
                          std::filesystem::exists(parentDir / L"backend" / L"sm86_backend.dll", ec));

    const std::string needleSdli040_1 = "Auto was removed in 0.4.0";
    const std::string needleSdli040_2 = "sm86_backend.dll is next to the proxy";
    const std::string needleSdli040_3 = "DlssgMod_GetInfo";

    // Any versioned SilyNoMeta control engine ("Control engine v0.3.5-5", "v0.3.6", ...).
    const std::string needleEngineVersioned = "Control engine v";
    const std::string needleEngineVersioned16 = makeUtf16Le(needleEngineVersioned);
    const std::string needleControlEngine = "Control engine";
    const std::string needleControlEngine16 = makeUtf16Le(needleControlEngine);

    const std::string needleDynamicMfg = "DynamicMFG";
    const std::string needleDynamicMfg16 = makeUtf16Le(needleDynamicMfg);
    const std::string needleDynamicTarget = "DynamicTargetFPS";
    const std::string needleDynamicTarget16 = makeUtf16Le(needleDynamicTarget);
    const std::string needleSilyNoMeta = "SilyNoMeta";
    const std::string needleSilyNoMeta16 = makeUtf16Le(needleSilyNoMeta);

    const std::string needleUniversalProxy = "DLSSG_UniversalProxy";
    const std::string needleRequestControl = "DLSSG_RequestControl";
    const std::string needleGetControlStatus = "DLSSG_GetControlStatus";
    const std::string needleGetProxyRole = "DLSSG_GetProxyRole";
    const std::string needleRuntimeAnchor = "DLSSG_RuntimeAnchor";

    const std::string needleSdliProxyName = "DlssgProxy_Name";
    const std::string needleSdliProxyRole = "DlssgProxy_Role";
    const std::string needleSdliNoSm75 = "The 310.9 backend has no SM75";
    const std::string needleSm75Slots = "DLSSG_SM75_SLOTS";

    // Dedicated identity string emitted only by the open-source reconstruction proxy (log_session implementation
    // field, A7mdwassa/dlssg_sm86). It cannot be borrowed by a future sdli1995 build adding its own Linux bridge.
    const std::string needleOpenSourceIdentity = "dlssg_sm86-open-source";

    bool isOpenSource = false;
    {
        std::ifstream markerFile(dllPath, std::ios::binary);
        if (markerFile.is_open())
        {
            constexpr size_t markerBufferSize = 65536;
            std::string markerBuffer(markerBufferSize, '\0');
            std::string markerOverlap;
            while (markerFile.read(markerBuffer.data(), markerBufferSize) || markerFile.gcount() > 0)
            {
                const std::string chunk =
                    markerOverlap + std::string(markerBuffer.data(), static_cast<size_t>(markerFile.gcount()));
                if (chunk.find(needleOpenSourceIdentity) != std::string::npos)
                {
                    isOpenSource = true;
                    break;
                }
                constexpr size_t maxMarker = 64;
                markerOverlap = chunk.size() >= maxMarker ? chunk.substr(chunk.size() - maxMarker + 1) : chunk;
            }
        }
    }

    bool isSily = false;
    bool isSdli = false;
    bool isSdli040 = hasModular040;

    std::ifstream file(dllPath, std::ios::binary);
    if (file.is_open())
    {
        constexpr size_t bufferSize = 65536;
        std::string buffer(bufferSize, '\0');

        std::string overlap;
        while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
        {
            size_t bytesRead = file.gcount();
            std::string chunk = overlap + std::string(buffer.data(), bytesRead);

            if (chunk.find(needleSdli040_1) != std::string::npos || chunk.find(needleSdli040_2) != std::string::npos ||
                chunk.find(needleSdli040_3) != std::string::npos)
            {
                isSdli = true;
                isSdli040 = true;
                break;
            }

            if (chunk.find(needleEngineVersioned) != std::string::npos ||
                chunk.find(needleEngineVersioned16) != std::string::npos)
            {
                isSily = true;
                break;
            }
            else if (!isSily && (chunk.find(needleControlEngine) != std::string::npos ||
                                 chunk.find(needleControlEngine16) != std::string::npos ||
                                 chunk.find(needleUniversalProxy) != std::string::npos ||
                                 chunk.find(needleRequestControl) != std::string::npos ||
                                 chunk.find(needleGetControlStatus) != std::string::npos ||
                                 chunk.find(needleGetProxyRole) != std::string::npos ||
                                 chunk.find(needleRuntimeAnchor) != std::string::npos ||
                                 chunk.find(needleDynamicMfg) != std::string::npos ||
                                 chunk.find(needleDynamicMfg16) != std::string::npos ||
                                 chunk.find(needleDynamicTarget) != std::string::npos ||
                                 chunk.find(needleDynamicTarget16) != std::string::npos ||
                                 chunk.find(needleSilyNoMeta) != std::string::npos ||
                                 chunk.find(needleSilyNoMeta16) != std::string::npos))
            {
                isSily = true;
            }

            if (!isSily && (chunk.find(needleSm75Slots) != std::string::npos ||
                            chunk.find(needleSdliNoSm75) != std::string::npos ||
                            chunk.find(needleSdliProxyName) != std::string::npos ||
                            chunk.find(needleSdliProxyRole) != std::string::npos))
            {
                isSdli = true;
            }

            constexpr size_t maxNeedle = 64;
            if (chunk.size() >= maxNeedle)
                overlap = chunk.substr(chunk.size() - maxNeedle + 1);
            else
                overlap = chunk;
        }
    }

    // The name carries a version only when the binary states one; otherwise just the family.
    const auto setName = [&](ModVariant variant)
    {
        const auto version = ReadEmbeddedModVersion(dllPath, variant);
        if (outModName)
            *outModName = ModDisplayName(variant, version);
        if (outVersion)
            *outVersion = version;
        return variant;
    };

    if (isOpenSource && (isSdli040 || isSdli || hasModular040))
        return setName(ModVariant::DlssgSm86OpenSource);

    if (isSdli040)
        return setName(ModVariant::Sdli1995);

    if (isSily)
        return setName(ModVariant::SilyNoMeta);

    const std::string pathStr = dllPath.string();
    if (isSdli || pathStr.find("sdli1995") != std::string::npos)
        return setName(ModVariant::Sdli1995);

    if (pathStr.find("SilyNoMeta") != std::string::npos)
        return setName(ModVariant::SilyNoMeta);

    if (outModName)
        *outModName = "Unknown";
    if (outVersion)
        outVersion->clear();
    return ModVariant::Unknown;
}

/// Detects if a dlssg_sm86 binary contains the InitializeASI or DLSSG_UniversalProxy export symbol (e.g. SilyNoMeta
/// builds).
inline bool HasAsiInitExport(const std::filesystem::path& dllPath)
{
    if (dllPath.empty())
        return false;

    std::ifstream file(dllPath, std::ios::binary);
    if (!file.is_open())
        return false;

    constexpr size_t bufferSize = 65536;
    std::string buffer(bufferSize, '\0');
    const std::string needleAsi = "InitializeASI";
    const std::string needleUniversalProxy = "DLSSG_UniversalProxy";

    std::string overlap;
    while (file.read(buffer.data(), bufferSize) || file.gcount() > 0)
    {
        size_t bytesRead = file.gcount();
        std::string chunk = overlap + std::string(buffer.data(), bytesRead);
        if (chunk.find(needleAsi) != std::string::npos || chunk.find(needleUniversalProxy) != std::string::npos)
        {
            return true;
        }
        constexpr size_t maxNeedle = 32;
        if (chunk.size() >= maxNeedle)
            overlap = chunk.substr(chunk.size() - maxNeedle + 1);
        else
            overlap = chunk;
    }

    return false;
}

/// Resolves router string ("Auto", "SM75" or "SM86") based on architecture ID, GPU name, configured preference,
/// and whether the selected runtime binary supports dedicated SM75 kernels.
/// is3101Runtime: the 310.1 runtime. On 310.9 (0.4.x ships only 310.9) a Turing Auto stays Auto and the mod picks
/// the SM75 family itself from the physical GPU (architecture rule 4).
inline std::string ResolveRouter(uint32_t archId, const std::string& gpuName = "",
                                 const std::string& configuredRouter = "Auto", bool hasSm75Support = true,
                                 bool is3101Runtime = false)
{
    if (configuredRouter == "SM75" || configuredRouter == "sm75")
    {
        // Coerce to Auto if loaded runtime has no SM75 kernel family (e.g. 310.9) to prevent runtime abort
        return hasSm75Support ? "SM75" : "Auto";
    }
    if (configuredRouter == "SM86" || configuredRouter == "sm86")
        return "SM86";

    // Auto router resolution:
    // If running on Turing, only select SM75 if the runtime actually supports it (310.1).
    // On 310.9, use "Auto" which is safe and prevents the abort message:
    // "The 310.9 backend has no SM75 kernel family; use Router=Auto or SM86"
    const char* turingAuto = hasSm75Support && is3101Runtime ? "SM75" : "Auto";
    if (IsTuringArch(archId))
        return turingAuto;
    if (IsAmpereArch(archId))
        return "SM86";

    // Fallback: name matching
    if (!gpuName.empty())
    {
        if (gpuName.find("RTX 20") != std::string::npos || gpuName.find("GTX 16") != std::string::npos ||
            gpuName.find("TITAN RTX") != std::string::npos || gpuName.find("Turing") != std::string::npos ||
            gpuName.find("TU10") != std::string::npos || gpuName.find("TU11") != std::string::npos)
            return turingAuto;

        if (gpuName.find("RTX 30") != std::string::npos || gpuName.find("Ampere") != std::string::npos ||
            gpuName.find("GA10") != std::string::npos || gpuName.find("RTX A") != std::string::npos)
            return "SM86";
    }

    return "SM86";
}

/// Resolves router string for current hardware.
std::string ResolveRouter();

/// Generates dlssg_sm86.ini content from OptiScaler config values.
std::string GenerateIniContent();
std::string GenerateIniContent(bool hasSm75Support);
std::string GenerateIniContent(bool hasSm75Support, bool is3101Runtime);

/// Resolves optimal kernel image format for current hardware/environment when Auto is requested.
std::string ResolveAutoKernelImage();

inline std::string ResolveAutoKernelImage(uint32_t archId, const std::string& name, bool onLinux)
{
    return onLinux || IsTuringArch(archId) || name.find("RTX 20") != std::string::npos ||
                   name.find("GTX 16") != std::string::npos || name.find("TITAN RTX") != std::string::npos ||
                   name.find("Turing") != std::string::npos || name.find("TU10") != std::string::npos ||
                   name.find("TU11") != std::string::npos || name.find("3080 Ti") != std::string::npos ||
                   name.find("3080Ti") != std::string::npos || name.find("Laptop") != std::string::npos ||
                   name.find("Mobile") != std::string::npos
               ? "PTX"
               : "Auto";
}
} // namespace AmpereMfgLoader
