#pragma once

// Temporary diagnostic switches for Streamline 2.14+ DLSS-G pacing on Linux / Proton
// (ShyVortex/DLSS-Unlocked#77). Streamline 2.14 hands frame-generation pacing to the driver through
// NvAPI_D3D_SetReflexSync and flip metering (NvAPI_D3D12_SetFlipConfig); dxvk-nvapi implements neither.
// Both switches are opt-in environment variables and change nothing when unset.

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace LinuxFgPacingTestPolicy
{

// NVAPI interface IDs (nvapi_interface.h).
inline constexpr uint32_t kIdSetReflexSync = 0xB9F6FAFFu;
inline constexpr uint32_t kIdSetFlipConfig = 0xF3148C42u;

// Do not hand out OptiScaler's SetFlipConfig stub on Linux (test build A).
inline constexpr const char* kEnvNoFlipConfigStub = "OPTISCALER_TEST_NO_FLIPCONFIG_STUB";
// Answer NvAPI_D3D_SetReflexSync with a logging NVAPI_OK stub on Linux (test build B).
inline constexpr const char* kEnvReflexSyncStub = "OPTISCALER_TEST_REFLEXSYNC_STUB";

// "1", "true", "on", "yes" (any case) turn a switch on; anything else, or unset, leaves it off.
inline bool EnvSwitchOn(const char* value)
{
    if (value == nullptr)
        return false;

    std::string v;
    for (const char* p = value; *p != '\0'; ++p)
    {
        if (!std::isspace(static_cast<unsigned char>(*p)))
            v.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
    }

    return v == "1" || v == "true" || v == "on" || v == "yes";
}

// Build A: the Linux SetFlipConfig stub is withheld only when the switch is on, OptiScaler runs on Linux or
// vkd3d-proton, and the real NVAPI has no function (a real implementation is always returned anyway).
inline bool ShouldWithholdFlipConfigStub(bool switchOn, bool linuxOrVkd3d, bool realFunctionPresent)
{
    return switchOn && linuxOrVkd3d && !realFunctionPresent;
}

// Build B: the SetReflexSync stub is provided only when the switch is on, outside External FG mode, on Linux or
// vkd3d-proton, and when the real NVAPI has no function.
inline bool ShouldProvideReflexSyncStub(bool switchOn, bool externalFrameGeneration, bool linuxOrVkd3d,
                                        bool realFunctionPresent)
{
    return switchOn && !externalFrameGeneration && linuxOrVkd3d && !realFunctionPresent;
}

// Log the first 5 calls, then the 10th, 100th, 1000th, ...
inline bool ShouldLogCall(uint64_t count)
{
    if (count == 0)
        return false;
    if (count <= 5)
        return true;
    while (count % 10 == 0)
        count /= 10;
    return count == 1;
}

// NV_SET_REFLEX_SYNC_PARAMS_V1 as Streamline 2.14 sends it (Streamline's nvapi.h; the copy bundled with
// OptiScaler predates dfgMaxMultiplier / dfgTargetFps and keeps them in rsvd).
struct ReflexSyncParamsV1
{
    uint32_t version;
    uint32_t flags; // bit 0 bEnable, bit 1 bDisable
    uint32_t vblankIntervalUs;
    int32_t timeInQueueUs;
    uint32_t timeInQueueUsTarget;
    uint8_t fgMultiplier;
    uint8_t dfgMaxMultiplier;
    uint8_t rsvd1[2];
    uint32_t dfgTargetFps;
    uint8_t rsvd[20];
};
static_assert(sizeof(ReflexSyncParamsV1) == 48, "NV_SET_REFLEX_SYNC_PARAMS_V1 is 48 bytes");

inline constexpr uint32_t kReflexSyncParamsVer1 = static_cast<uint32_t>(sizeof(ReflexSyncParamsV1)) | (1u << 16);

// One log line for a SetReflexSync call. Never reads past the struct size the caller states in `version`.
inline std::string DescribeReflexSync(const void* params)
{
    if (params == nullptr)
        return "params=null";

    uint32_t version = 0;
    std::memcpy(&version, params, sizeof(version));
    if (version != kReflexSyncParamsVer1)
    {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "unknown version 0x%08X", version);
        return buf;
    }

    ReflexSyncParamsV1 p {};
    std::memcpy(&p, params, sizeof(p));

    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "enable=%u disable=%u vblankIntervalUs=%u timeInQueueUs=%d timeInQueueUsTarget=%u "
                  "fgMultiplier=%u dfgMaxMultiplier=%u dfgTargetFps=%u",
                  p.flags & 1u, (p.flags >> 1) & 1u, p.vblankIntervalUs, p.timeInQueueUs, p.timeInQueueUsTarget,
                  static_cast<unsigned>(p.fgMultiplier), static_cast<unsigned>(p.dfgMaxMultiplier), p.dfgTargetFps);
    return buf;
}

} // namespace LinuxFgPacingTestPolicy
