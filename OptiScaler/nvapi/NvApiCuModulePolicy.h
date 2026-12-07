#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

namespace NvApiCuModulePolicy
{

// Official NVAPI interface IDs (from NVIDIA nvapi_interface.h).
inline constexpr uint32_t kIdCreateCuModule = 0xAD1A677Du;
inline constexpr uint32_t kIdCreateCuFunction = 0xE2436E22u;
inline constexpr uint32_t kIdLaunchCuKernelChain = 0x24973538u;
inline constexpr uint32_t kIdLaunchCuKernelChainEx = 0x846A9BF0u;
inline constexpr uint32_t kIdDestroyCuModule = 0x41C65285u;
inline constexpr uint32_t kIdDestroyCuFunction = 0xDF295EA6u;

inline constexpr uint32_t kIdCreateCubinComputeShaderWithName = 0x1DC7261Fu;
inline constexpr uint32_t kIdCreateCubinComputeShaderEx = 0x3151211Bu;
inline constexpr uint32_t kIdCreateCubinComputeShaderExV2 = 0x299F5FDCu;
inline constexpr uint32_t kIdDestroyCubinComputeShader = 0x7FB785BAu;

inline constexpr uint32_t kArchTuring = 0x00000160u;
inline constexpr uint32_t kArchAmpere = 0x00000170u;

inline bool IsCuModuleInterfaceId(uint32_t id)
{
    switch (id)
    {
    case kIdCreateCuModule:
    case kIdCreateCuFunction:
    case kIdLaunchCuKernelChain:
    case kIdLaunchCuKernelChainEx:
    case kIdDestroyCuModule:
    case kIdDestroyCuFunction:
        return true;
    default:
        return false;
    }
}

inline bool IsCubinShaderInterfaceId(uint32_t id)
{
    switch (id)
    {
    case kIdCreateCubinComputeShaderWithName:
    case kIdCreateCubinComputeShaderEx:
    case kIdCreateCubinComputeShaderExV2:
    case kIdDestroyCubinComputeShader:
        return true;
    default:
        return false;
    }
}

// Bridge activates only on Wine/Proton + vkd3d-proton with an NVIDIA GPU when
// the underlying NVAPI DLL (stock DXVK-NVAPI) does not implement the entry point.
inline bool ShouldProvideCuModuleBridge(bool onLinux, bool usesVkd3dProton, bool isNvidia, const void* realDriverFunc)
{
    if (!isNvidia || realDriverFunc != nullptr)
        return false;
    return onLinux || usesVkd3dProton;
}

// Cubin PTX/ELF retarget wrapper activates on Linux/vkd3d-proton when targeting a lower SM
// (Ampere SM86 / Turing SM75, or an explicit DXVK_NVAPI_CUBIN_RETARGET_SM override).
inline bool ShouldWrapCubinShaders(bool onLinux, bool usesVkd3dProton, bool isNvidia, int targetSm,
                                   const void* realDriverFunc)
{
    if (!isNvidia || realDriverFunc == nullptr || targetSm < 10 || targetSm > 99)
        return false;
    return onLinux || usesVkd3dProton;
}

// [DLSSG] LinuxCuModuleBridge: unset / auto keeps the bridge on; only an explicit false turns it off.
// When off, TryResolveInterface resolves neither the CuModule nor the Cubin wrapper IDs, so the game
// sees plain dxvk-nvapi (as before 0.9.98). It never widens the gates above.
inline bool BridgeAllowedByConfig(std::optional<bool> configured) { return configured.value_or(true); }

// Failed kernel launches repeat every frame. Log the first five, then only at counts 10, 100, 1000, ...
// (count is 1-based: the number of failures so far, including this one).
inline bool ShouldLogLaunchFailure(uint64_t count)
{
    if (count == 0)
        return false;
    if (count <= 5)
        return true;
    while (count % 10 == 0)
        count /= 10;
    return count == 1;
}

// Computes optimal Vulkan swapchain minImageCount for Linux/vkd3d-proton External MFG (2X-6X)
// based on the game's actual active generated frame count (DLSSG.MultiFrameCount):
//   - FG off (0) or 2X (1 gen frame): stock 3 images (no unnecessary over-allocation)
//   - 3X (2) -> 4, 4X (3) -> 5, 5X (4) -> 6, 6X (5) -> 7 (activeGeneratedFrames + 2, clamped to
//     surface capabilities and MenuOverlayVk's MaxImages = 8 ceiling).
// Optional env OPTISCALER_VK_IMAGE_COUNT: "0"/"off" disables override; "2".."8" forces count.
inline uint32_t ResolveLinuxMfgSwapchainImageCount(int activeGeneratedFrames, uint32_t currentMinImages,
                                                   uint32_t surfaceMinImages, uint32_t surfaceMaxImages,
                                                   const char* envOverride)
{
    const uint32_t floorImages = std::max(currentMinImages, surfaceMinImages);
    const uint32_t hardCeiling = (surfaceMaxImages > 0) ? std::min<uint32_t>(surfaceMaxImages, 8u) : 8u;
    const uint32_t autoCeiling = std::min<uint32_t>(hardCeiling, 7u);

    if (floorImages >= hardCeiling)
        return currentMinImages;

    if (envOverride != nullptr && envOverride[0] != '\0')
    {
        std::string s(envOverride);
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (s == "0" || s == "off" || s == "false" || s == "none")
            return currentMinImages;

        char* endPtr = nullptr;
        const long val = std::strtol(s.c_str(), &endPtr, 10);
        if (endPtr != s.c_str() && val >= 2 && val <= 8)
            return std::clamp(static_cast<uint32_t>(val), floorImages, hardCeiling);
    }

    if (activeGeneratedFrames <= 0)
        return currentMinImages;

    const int clampedGen = std::clamp(activeGeneratedFrames, 1, 5);
    const uint32_t desired = static_cast<uint32_t>(std::clamp(clampedGen + 2, 3, 7));
    return std::clamp(desired, floorImages, std::max(floorImages, autoCeiling));
}

// Decides whether a live Vulkan swapchain rebuild (via one-shot VK_ERROR_OUT_OF_DATE_KHR) is needed.
// Prevents rebuild loops whenever the swapchain already matches desiredImages or when the driver
// settled on a different image count for the exact same requested count (e.g. driver clamping/rounding).
inline bool ShouldTriggerLiveSwapchainRebuild(uint32_t currentActualImages, uint32_t desiredImages,
                                              uint32_t lastRequestedImages, bool driverSettled)
{
    if (desiredImages == 0 || currentActualImages == 0)
        return false;
    if (desiredImages == currentActualImages)
        return false;
    if (driverSettled && desiredImages == lastRequestedImages)
        return false;
    return true;
}

// Resolve target SM for PTX retargeting and ELF twin substitution:
//   - If DXVK_NVAPI_CUBIN_RETARGET_SM is set: "0" / "off" disables (returns 0); 10..99 overrides.
//   - Otherwise auto-detect from physical NVIDIA GPU architecture: Turing -> 75, Ampere -> 86, Ada/Blackwell -> 0.
inline int ResolveTargetSm(uint32_t physicalArchId, const char* envOverride)
{
    if (envOverride != nullptr && envOverride[0] != '\0')
    {
        std::string s(envOverride);
        std::transform(s.begin(), s.end(), s.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (s == "0" || s == "off" || s == "false" || s == "none")
            return 0;

        char* endPtr = nullptr;
        long val = std::strtol(s.c_str(), &endPtr, 10);
        if (endPtr != s.c_str() && val >= 10 && val <= 99)
            return static_cast<int>(val);
    }

    if ((physicalArchId & 0xFFF0u) == kArchTuring)
        return 75;
    if ((physicalArchId & 0xFFF0u) == kArchAmpere)
        return 86;

    return 0;
}

// ---- CUDA fatbin PTX retargeting (adapted from dlssg-open, MIT) ----
// NVIDIA DLSS-G 310.x runtimes carry CUDA fatbins (magic 0xBA55ED50) holding an sm_89 ELF
// plus an LZ4-compressed PTX entry declaring ".target sm_89". Rewriting the ".target sm_NN"
// literal and entry arch header to the physical SM lets the NVIDIA driver skip the incompatible
// ELF and JIT-compile the PTX cleanly on Ampere/Turing.
inline bool RetargetFatbin(const void* data, size_t size, int targetSm, std::vector<uint8_t>& outBuf,
                           uint32_t* outPatchedEntries = nullptr)
{
    if (outPatchedEntries)
        *outPatchedEntries = 0;

    if (targetSm < 10 || targetSm > 99 || data == nullptr || size < 16)
        return false;

    const auto* src = static_cast<const uint8_t*>(data);
    uint32_t magic = 0;
    uint16_t ver = 0;
    uint16_t hdr = 0;
    std::memcpy(&magic, src, 4);
    std::memcpy(&ver, src + 4, 2);
    std::memcpy(&hdr, src + 6, 2);

    if (magic != 0xBA55ED50u || ver != 1 || hdr != 16)
        return false;

    std::vector<uint8_t> buf(src, src + size);
    char want[16] {};
    std::snprintf(want, sizeof(want), ".target sm_%d", targetSm);
    const std::string wantStr(want);

    uint32_t patched = 0;
    size_t pos = hdr;
    while (pos + 64 <= buf.size())
    {
        uint16_t kind = 0;
        uint32_t hsz = 0;
        uint64_t padded = 0;
        uint32_t real = 0;
        uint32_t arch = 0;
        std::memcpy(&kind, &buf[pos], 2);
        std::memcpy(&hsz, &buf[pos + 4], 4);
        std::memcpy(&padded, &buf[pos + 8], 8);
        std::memcpy(&real, &buf[pos + 16], 4);
        std::memcpy(&arch, &buf[pos + 28], 4);

        if ((kind != 1 && kind != 2) || hsz < 64 || padded > buf.size() || pos + hsz + padded > buf.size())
            break;

        if (kind == 1 && arch > static_cast<uint32_t>(targetSm) && arch < 100)
        {
            auto begin = buf.begin() + static_cast<std::ptrdiff_t>(pos + hsz);
            auto span = std::min<uint64_t>(real, padded);
            auto end = begin + static_cast<std::ptrdiff_t>(span);
            const std::string needle = ".target sm_" + std::to_string(arch);
            auto it = std::search(begin, end, needle.begin(), needle.end());
            if (it != end && needle.size() == wantStr.size())
            {
                std::copy(wantStr.begin(), wantStr.end(), it);
                const uint32_t newArch = static_cast<uint32_t>(targetSm);
                std::memcpy(&buf[pos + 28], &newArch, 4);
                ++patched;
            }
        }

        pos += hsz + static_cast<size_t>(padded);
    }

    if (patched == 0)
        return false;

    if (outPatchedEntries)
        *outPatchedEntries = patched;
    outBuf = std::move(buf);
    return true;
}

// ---- Raw 64-bit CUDA ELF cubin twin substitution (adapted from dlssg-open, MIT) ----
struct ElfCubin
{
    std::vector<uint8_t> data;
    uint32_t sm = 0;
    std::string kernel;
    size_t textOff = 0;
    size_t textSize = 0;
    std::vector<uint8_t> c2;
    size_t c0Size = 0;
    int sharedShdr = -1;
    int rwPhdr = -1;
};

inline bool ParseElfCubin(const uint8_t* d, size_t n, ElfCubin& out)
{
    if (d == nullptr || n < 64 ||
        std::memcmp(d,
                    "\x7f"
                    "ELF",
                    4) != 0 ||
        d[4] != 2)
        return false;

    uint16_t machine = 0;
    std::memcpy(&machine, d + 18, 2);
    if (machine != 190) // EM_CUDA
        return false;

    uint32_t flags = 0;
    uint64_t phoff = 0;
    uint64_t shoff = 0;
    uint16_t phentsize = 0;
    uint16_t phnum = 0;
    uint16_t shentsize = 0;
    uint16_t shnum = 0;
    uint16_t shstrndx = 0;

    std::memcpy(&flags, d + 48, 4);
    std::memcpy(&phoff, d + 32, 8);
    std::memcpy(&shoff, d + 40, 8);
    std::memcpy(&phentsize, d + 54, 2);
    std::memcpy(&phnum, d + 56, 2);
    std::memcpy(&shentsize, d + 58, 2);
    std::memcpy(&shnum, d + 60, 2);
    std::memcpy(&shstrndx, d + 62, 2);

    if (shentsize < 64 || shstrndx >= shnum)
        return false;

    const uint64_t shEnd = shoff + static_cast<uint64_t>(shentsize) * shnum;
    const uint64_t phEnd = phoff + static_cast<uint64_t>(phentsize) * phnum;
    const uint64_t end = std::max(shEnd, phEnd);
    if (end > n)
        return false;

    auto readSh64 = [&](int idx, size_t field) -> uint64_t
    {
        uint64_t v = 0;
        std::memcpy(&v, d + shoff + static_cast<size_t>(idx) * shentsize + field, 8);
        return v;
    };
    auto readSh32 = [&](int idx, size_t field) -> uint32_t
    {
        uint32_t v = 0;
        std::memcpy(&v, d + shoff + static_cast<size_t>(idx) * shentsize + field, 4);
        return v;
    };

    const uint64_t strOff = readSh64(shstrndx, 24);
    const uint64_t strSize = readSh64(shstrndx, 32);
    if (strOff > n || strSize > n - strOff)
        return false;

    out = ElfCubin {};
    out.data.assign(d, d + static_cast<size_t>(end));
    out.sm = flags & 0xFFu;

    for (int i = 0; i < static_cast<int>(shnum); ++i)
    {
        const uint32_t nameIdx = readSh32(i, 0);
        if (nameIdx >= strSize)
            continue;

        const char* nameStart = reinterpret_cast<const char*>(d + strOff + nameIdx);
        const size_t maxLen = static_cast<size_t>(strSize - nameIdx);
        const void* nul = std::memchr(nameStart, '\0', maxLen);
        if (!nul)
            continue;

        std::string name(nameStart, static_cast<size_t>(static_cast<const char*>(nul) - nameStart));
        const uint64_t off = readSh64(i, 24);
        const uint64_t sz = readSh64(i, 32);

        if (name.rfind(".text.", 0) == 0 && out.kernel.empty())
        {
            out.kernel = name.substr(6);
            out.textOff = static_cast<size_t>(off);
            out.textSize = static_cast<size_t>(sz);
        }
        else if (name.rfind(".nv.constant2.", 0) == 0 && off <= n && sz <= n - off)
        {
            out.c2.assign(d + off, d + off + sz);
        }
        else if (name.rfind(".nv.constant0.", 0) == 0)
        {
            out.c0Size = static_cast<size_t>(sz);
        }
        else if (name.rfind(".nv.shared.", 0) == 0)
        {
            out.sharedShdr = i;
        }
    }

    for (int i = 0; i < static_cast<int>(phnum); ++i)
    {
        if (phentsize < 48)
            break;
        uint32_t type = 0;
        uint32_t pflags = 0;
        std::memcpy(&type, d + phoff + static_cast<size_t>(i) * phentsize, 4);
        std::memcpy(&pflags, d + phoff + static_cast<size_t>(i) * phentsize + 4, 4);
        if (type == 1 && (pflags & 2u) != 0 && (pflags & 1u) == 0)
            out.rwPhdr = i; // PT_LOAD, W, not X
    }

    return !out.kernel.empty() && out.textOff <= n && out.textSize <= n - out.textOff;
}

inline uint64_t GetElfSharedSize(const ElfCubin& c)
{
    if (c.sharedShdr < 0 || c.data.size() < 64)
        return 0;
    uint64_t shoff = 0;
    uint16_t shentsize = 0;
    std::memcpy(&shoff, c.data.data() + 40, 8);
    std::memcpy(&shentsize, c.data.data() + 58, 2);
    uint64_t v = 0;
    std::memcpy(&v, c.data.data() + shoff + static_cast<size_t>(c.sharedShdr) * shentsize + 32, 8);
    return v;
}

inline void SetElfSharedSize(ElfCubin& c, uint64_t v)
{
    if (c.sharedShdr < 0 || c.data.size() < 64)
        return;
    uint64_t shoff = 0;
    uint16_t shentsize = 0;
    std::memcpy(&shoff, c.data.data() + 40, 8);
    std::memcpy(&shentsize, c.data.data() + 58, 2);
    std::memcpy(c.data.data() + shoff + static_cast<size_t>(c.sharedShdr) * shentsize + 32, &v, 8);

    if (c.rwPhdr >= 0)
    {
        uint64_t phoff = 0;
        uint16_t phentsize = 0;
        std::memcpy(&phoff, c.data.data() + 32, 8);
        std::memcpy(&phentsize, c.data.data() + 54, 2);
        std::memcpy(c.data.data() + phoff + static_cast<size_t>(c.rwPhdr) * phentsize + 40, &v, 8);
    }
}

inline double ScoreElfCubinSimilarity(const ElfCubin& a, const ElfCubin& b)
{
    if (a.textSize != b.textSize || a.textSize == 0)
        return 0.0;
    const size_t chunks = a.textSize / 16;
    if (chunks == 0)
        return 0.0;
    size_t eq = 0;
    for (size_t i = 0; i < chunks; ++i)
    {
        if (std::memcmp(a.data.data() + a.textOff + i * 16, b.data.data() + b.textOff + i * 16, 16) == 0)
            ++eq;
    }
    return static_cast<double>(eq) / static_cast<double>(chunks);
}

inline size_t IndexCubinsFromBuffer(const uint8_t* file, size_t len, int targetSm, std::vector<ElfCubin>& out)
{
    if (file == nullptr || len < 64 || targetSm < 10 || targetSm > 99)
        return 0;

    size_t found = 0;
    for (size_t i = 0; i + 64 <= len; ++i)
    {
        if (file[i] != 0x7Fu || std::memcmp(file + i,
                                            "\x7f"
                                            "ELF",
                                            4) != 0)
            continue;
        ElfCubin c;
        if (ParseElfCubin(file + i, len - i, c) && static_cast<int>(c.sm) == targetSm)
        {
            out.push_back(std::move(c));
            ++found;
        }
    }
    return found;
}

inline bool SubstituteCubinTwin(const void* data, size_t size, int targetSm, const std::vector<ElfCubin>& twins,
                                std::vector<uint8_t>& outBuf, std::string* outKernelName = nullptr)
{
    if (targetSm < 10 || targetSm > 99 || data == nullptr || size < 64)
        return false;

    ElfCubin up;
    if (!ParseElfCubin(static_cast<const uint8_t*>(data), size, up))
        return false;

    if (static_cast<int>(up.sm) <= targetSm)
        return false;

    const ElfCubin* best = nullptr;
    double bestScore = -1.0;
    for (const auto& t : twins)
    {
        if (t.kernel != up.kernel)
            continue;
        const bool strict = (t.textSize == up.textSize && t.c2 == up.c2 && t.c0Size == up.c0Size);
        const double score = ScoreElfCubinSimilarity(up, t) + (strict ? 1.0 : 0.0);
        if (score > bestScore)
        {
            bestScore = score;
            best = &t;
        }
    }

    if (!best)
        return false;

    ElfCubin twin = *best;
    const uint64_t shared = GetElfSharedSize(up);
    if (shared != 0)
        SetElfSharedSize(twin, shared);

    if (outKernelName)
        *outKernelName = up.kernel;
    outBuf = std::move(twin.data);
    return true;
}

} // namespace NvApiCuModulePolicy
