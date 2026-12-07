#include "../OptiScaler/nvapi/NvApiCuModulePolicy.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace NvApiCuModulePolicy;

namespace
{

// Run from the repository root (as CI does): the wiring checks read the real sources.
std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Build a valid NVIDIA CUDA fatbin (magic 0xBA55ED50, ver=1, hdr=16) containing one ELF entry
// and one PTX entry declaring ".target sm_<ptxArch>".
std::vector<uint8_t> BuildSyntheticFatbin(uint32_t elfArch, uint32_t ptxArch)
{
    std::vector<uint8_t> out;

    // Outer 16-byte fatbin header
    out.resize(16, 0);
    const uint32_t magic = 0xBA55ED50u;
    const uint16_t ver = 1;
    const uint16_t hdrSize = 16;
    std::memcpy(&out[0], &magic, 4);
    std::memcpy(&out[4], &ver, 2);
    std::memcpy(&out[6], &hdrSize, 2);

    auto appendEntry = [&](uint16_t kind, uint32_t arch, const std::vector<uint8_t>& payload)
    {
        const size_t base = out.size();
        const uint32_t hsz = 64;
        const uint64_t padded = (payload.size() + 7u) & ~uint64_t(7u);
        const uint32_t real = static_cast<uint32_t>(payload.size());
        out.resize(base + hsz + static_cast<size_t>(padded), 0);
        std::memcpy(&out[base + 0], &kind, 2);
        std::memcpy(&out[base + 4], &hsz, 4);
        std::memcpy(&out[base + 8], &padded, 8);
        std::memcpy(&out[base + 16], &real, 4);
        std::memcpy(&out[base + 28], &arch, 4);
        std::memcpy(&out[base + hsz], payload.data(), payload.size());
    };

    // Entry 1: ELF (kind=2)
    appendEntry(2, elfArch, { 0x7f, 'E', 'L', 'F', 2, 1, 1, 0 });

    // Entry 2: PTX (kind=1)
    const std::string ptxText = ".version 8.5\n.target sm_" + std::to_string(ptxArch) + "\n.address_size 64\n";
    appendEntry(1, ptxArch, std::vector<uint8_t>(ptxText.begin(), ptxText.end()));

    const uint64_t bodySize = out.size() - 16;
    std::memcpy(&out[8], &bodySize, 8);
    return out;
}

// Build a minimal valid 64-bit CUDA ELF cubin (EM_CUDA=190) with:
//   - 1 RW PT_LOAD program header (p_memsz = sharedBytes)
//   - .shstrtab, .text.<kernel>, .nv.constant2.<kernel>, .nv.constant0.<kernel>, .nv.shared.<kernel>
std::vector<uint8_t> BuildSyntheticCudaElf(uint32_t sm, const std::string& kernel, const std::vector<uint8_t>& textCode,
                                           const std::vector<uint8_t>& c2Data, uint64_t c0Size, uint64_t sharedBytes)
{
    const std::string sText = ".text." + kernel;
    const std::string sC2 = ".nv.constant2." + kernel;
    const std::string sC0 = ".nv.constant0." + kernel;
    const std::string sShared = ".nv.shared." + kernel;
    const std::string sShstr = ".shstrtab";

    std::string strtab(1, '\0');
    auto addStr = [&](const std::string& s) -> uint32_t
    {
        const uint32_t idx = static_cast<uint32_t>(strtab.size());
        strtab += s;
        strtab.push_back('\0');
        return idx;
    };

    const uint32_t nText = addStr(sText);
    const uint32_t nC2 = addStr(sC2);
    const uint32_t nC0 = addStr(sC0);
    const uint32_t nShared = addStr(sShared);
    const uint32_t nShstr = addStr(sShstr);

    const uint64_t phoff = 64;
    const uint16_t phentsize = 56;
    const uint16_t phnum = 1;

    const uint64_t textOff = phoff + phentsize * phnum;
    const uint64_t c2Off = textOff + textCode.size();
    const uint64_t strOff = c2Off + c2Data.size();
    const uint64_t shoff = strOff + strtab.size();
    const uint16_t shentsize = 64;
    const uint16_t shnum = 6; // null + 5 sections
    const uint16_t shstrndx = 5;

    std::vector<uint8_t> elf(static_cast<size_t>(shoff + shentsize * shnum), 0);

    // ELF64 header
    elf[0] = 0x7f;
    elf[1] = 'E';
    elf[2] = 'L';
    elf[3] = 'F';
    elf[4] = 2; // ELFCLASS64
    elf[5] = 1; // ELFDATA2LSB
    const uint16_t machine = 190;
    const uint32_t flags = sm & 0xFFu;
    std::memcpy(&elf[18], &machine, 2);
    std::memcpy(&elf[32], &phoff, 8);
    std::memcpy(&elf[40], &shoff, 8);
    std::memcpy(&elf[48], &flags, 4);
    std::memcpy(&elf[54], &phentsize, 2);
    std::memcpy(&elf[56], &phnum, 2);
    std::memcpy(&elf[58], &shentsize, 2);
    std::memcpy(&elf[60], &shnum, 2);
    std::memcpy(&elf[62], &shstrndx, 2);

    // Program header 0: PT_LOAD (1), PF_R|PF_W (6, writable and not executable)
    const uint32_t pType = 1;
    const uint32_t pFlags = 6;
    std::memcpy(&elf[phoff + 0], &pType, 4);
    std::memcpy(&elf[phoff + 4], &pFlags, 4);
    std::memcpy(&elf[phoff + 40], &sharedBytes, 8);

    // Section payloads
    if (!textCode.empty())
        std::memcpy(&elf[textOff], textCode.data(), textCode.size());
    if (!c2Data.empty())
        std::memcpy(&elf[c2Off], c2Data.data(), c2Data.size());
    std::memcpy(&elf[strOff], strtab.data(), strtab.size());

    auto writeSh = [&](int idx, uint32_t nameIdx, uint64_t off, uint64_t sz)
    {
        const size_t base = static_cast<size_t>(shoff) + static_cast<size_t>(idx) * shentsize;
        std::memcpy(&elf[base + 0], &nameIdx, 4);
        std::memcpy(&elf[base + 24], &off, 8);
        std::memcpy(&elf[base + 32], &sz, 8);
    };

    writeSh(1, nText, textOff, textCode.size());
    writeSh(2, nC2, c2Off, c2Data.size());
    writeSh(3, nC0, 0, c0Size);
    writeSh(4, nShared, 0, sharedBytes);
    writeSh(5, nShstr, strOff, strtab.size());

    return elf;
}

} // namespace

int main()
{
    std::printf("=== Running NVAPI Linux CuModule Bridge Unit Tests ===\n");

    // 1. Target SM auto-detection & environment overrides
    {
        assert(ResolveTargetSm(0x170, nullptr) == 86);
        assert(ResolveTargetSm(0x160, nullptr) == 75);
        assert(ResolveTargetSm(0x190, nullptr) == 0);
        assert(ResolveTargetSm(0x1B0, nullptr) == 0);
        assert(ResolveTargetSm(0x170, "0") == 0);
        assert(ResolveTargetSm(0x170, "off") == 0);
        assert(ResolveTargetSm(0x190, "86") == 86);
        assert(ResolveTargetSm(0x170, "75") == 75);
        std::printf("  [PASS] Case 1: Target SM resolution (auto arch + DXVK_NVAPI_CUBIN_RETARGET_SM overrides)\n");
    }

    // 2. Platform & fallback gating (never intercepts Windows or already-implemented dxvk-nvapi)
    {
        int dummy = 0;
        assert(!ShouldProvideCuModuleBridge(false, false, true, nullptr)); // Windows -> off
        assert(!ShouldProvideCuModuleBridge(true, true, false, nullptr));  // Non-Nvidia -> off
        assert(!ShouldProvideCuModuleBridge(true, true, true, &dummy));    // Already implemented -> off
        assert(ShouldProvideCuModuleBridge(true, false, true, nullptr));   // Linux + missing -> on
        assert(ShouldProvideCuModuleBridge(false, true, true, nullptr));   // vkd3d-proton + missing -> on

        assert(!ShouldWrapCubinShaders(false, false, true, 86, &dummy)); // Windows -> off
        assert(!ShouldWrapCubinShaders(true, true, true, 0, &dummy));    // Ada/Blackwell (sm=0) -> off
        assert(!ShouldWrapCubinShaders(true, true, true, 86, nullptr));  // Missing driver func -> off
        assert(ShouldWrapCubinShaders(true, true, true, 86, &dummy));    // Linux Ampere -> on
        std::printf("  [PASS] Case 2: Platform and driver-fallback gating\n");
    }

    // 3. Fatbin PTX retargeting (sm_89 -> sm_86; sm_86 untouched)
    {
        auto fb89 = BuildSyntheticFatbin(89, 89);
        std::vector<uint8_t> retargeted;
        uint32_t patched = 0;
        assert(RetargetFatbin(fb89.data(), fb89.size(), 86, retargeted, &patched));
        assert(patched == 1);
        assert(retargeted.size() == fb89.size());

        // Verify ".target sm_86" is present and ".target sm_89" is gone
        const std::string asStr(reinterpret_cast<const char*>(retargeted.data()), retargeted.size());
        assert(asStr.find(".target sm_86") != std::string::npos);
        assert(asStr.find(".target sm_89") == std::string::npos);

        // Retargeting an already sm_86 fatbin must be a no-op
        std::vector<uint8_t> noop;
        uint32_t patched2 = 99;
        assert(!RetargetFatbin(retargeted.data(), retargeted.size(), 86, noop, &patched2));
        assert(patched2 == 0);
        std::printf("  [PASS] Case 3: Fatbin PTX retargeting (sm_89 -> sm_86, idempotent)\n");
    }

    // 4. Raw CUDA ELF cubin twin indexing, matching, and .nv.shared propagation
    {
        std::vector<uint8_t> codeA(64, 0x11);
        std::vector<uint8_t> codeB(64, 0x22);
        std::vector<uint8_t> c2Match = { 1, 2, 3, 4 };
        std::vector<uint8_t> c2Other = { 9, 9, 9, 9 };

        auto twinWrong = BuildSyntheticCudaElf(86, "Kernel_BlendCandidatesFused", codeB, c2Other, 0x100, 0x1000);
        auto twinRight = BuildSyntheticCudaElf(86, "Kernel_BlendCandidatesFused", codeA, c2Match, 0x100, 0x1000);
        auto uploaded89 = BuildSyntheticCudaElf(89, "Kernel_BlendCandidatesFused", codeA, c2Match, 0x100, 0x4800);

        // Concatenate twins with padding to simulate scanning a DLL binary
        std::vector<uint8_t> fakeDll(128, 0xCC);
        fakeDll.insert(fakeDll.end(), twinWrong.begin(), twinWrong.end());
        fakeDll.insert(fakeDll.end(), 32, 0x00);
        fakeDll.insert(fakeDll.end(), twinRight.begin(), twinRight.end());

        std::vector<ElfCubin> twins;
        const size_t indexed = IndexCubinsFromBuffer(fakeDll.data(), fakeDll.size(), 86, twins);
        assert(indexed == 2);

        std::vector<uint8_t> substituted;
        std::string kname;
        assert(SubstituteCubinTwin(uploaded89.data(), uploaded89.size(), 86, twins, substituted, &kname));
        assert(kname == "Kernel_BlendCandidatesFused");

        ElfCubin parsedOut;
        assert(ParseElfCubin(substituted.data(), substituted.size(), parsedOut));
        assert(parsedOut.sm == 86);
        assert(parsedOut.c2 == c2Match);
        // Shared memory size 0x4800 from uploaded sm_89 must be copied onto both section header and RW PT_LOAD p_memsz
        assert(GetElfSharedSize(parsedOut) == 0x4800);
        uint64_t phMemsz = 0;
        std::memcpy(&phMemsz, parsedOut.data.data() + 64 + 40, 8);
        assert(phMemsz == 0x4800);

        // Uploading an sm_86 cubin when targetSm == 86 must be a no-op
        std::vector<uint8_t> noop;
        assert(!SubstituteCubinTwin(twinRight.data(), twinRight.size(), 86, twins, noop));
        std::printf("  [PASS] Case 4: CUDA ELF twin matching and .nv.shared propagation\n");
    }

    // 5. Interface ID classification
    {
        assert(IsCuModuleInterfaceId(kIdCreateCuModule));
        assert(IsCuModuleInterfaceId(kIdCreateCuFunction));
        assert(IsCuModuleInterfaceId(kIdLaunchCuKernelChain));
        assert(IsCuModuleInterfaceId(kIdLaunchCuKernelChainEx));
        assert(IsCuModuleInterfaceId(kIdDestroyCuModule));
        assert(IsCuModuleInterfaceId(kIdDestroyCuFunction));
        assert(!IsCuModuleInterfaceId(kIdCreateCubinComputeShaderExV2));

        assert(IsCubinShaderInterfaceId(kIdCreateCubinComputeShaderWithName));
        assert(IsCubinShaderInterfaceId(kIdCreateCubinComputeShaderEx));
        assert(IsCubinShaderInterfaceId(kIdCreateCubinComputeShaderExV2));
        assert(IsCubinShaderInterfaceId(kIdDestroyCubinComputeShader));
        assert(!IsCubinShaderInterfaceId(kIdCreateCuModule));
        std::printf("  [PASS] Case 5: NVAPI CuModule & Cubin interface ID tables\n");
    }

    // 6. [DLSSG] LinuxCuModuleBridge switch: unset (auto) and true keep the bridge, only false turns it off
    {
        assert(BridgeAllowedByConfig(std::nullopt));
        assert(BridgeAllowedByConfig(true));
        assert(!BridgeAllowedByConfig(false));
        std::printf("  [PASS] Case 6: LinuxCuModuleBridge switch defaults to on\n");
    }

    // 7. Launch-failure log throttle: first five, then 10, 100, 1000, ...
    {
        assert(!ShouldLogLaunchFailure(0));
        for (uint64_t n = 1; n <= 5; ++n)
            assert(ShouldLogLaunchFailure(n));
        for (uint64_t n : { 6ull, 7ull, 9ull, 11ull, 20ull, 50ull, 99ull, 101ull, 110ull, 200ull, 999ull, 1001ull })
            assert(!ShouldLogLaunchFailure(n));
        for (uint64_t n : { 10ull, 100ull, 1000ull, 10000ull, 1000000ull })
            assert(ShouldLogLaunchFailure(n));

        uint64_t logged = 0;
        for (uint64_t n = 1; n <= 100000; ++n)
            logged += ShouldLogLaunchFailure(n) ? 1 : 0;
        assert(logged == 5 + 5); // 1..5, then 10, 100, 1000, 10000, 100000
        std::printf("  [PASS] Case 7: launch-failure log throttle\n");
    }

    // 8. [DLSSG] LinuxCuModuleBridge wiring: default on, loaded, saved, documented, and checked in
    //    TryResolveInterface after the interface-ID test and before both the CuModule and Cubin branches.
    {
        const std::string configH = ReadSource("OptiScaler/Config.h");
        const std::string configCpp = ReadSource("OptiScaler/Config.cpp");
        const std::string ini = ReadSource("OptiScaler.ini");
        const std::string bridge = ReadSource("OptiScaler/nvapi/NvApiCuModuleBridge.cpp");
        assert(!configH.empty() && !configCpp.empty() && !ini.empty() && !bridge.empty());

        assert(configH.find("CustomOptional<bool> FGDLSSGLinuxCuModuleBridge { true };") != std::string::npos);
        assert(configCpp.find("FGDLSSGLinuxCuModuleBridge.set_from_config(readBool(\"DLSSG\", "
                              "\"LinuxCuModuleBridge\"));") != std::string::npos);
        assert(configCpp.find("ini.SetValue(\"DLSSG\", \"LinuxCuModuleBridge\",") != std::string::npos);
        assert(ini.find("\nLinuxCuModuleBridge=auto") != std::string::npos);

        const size_t resolve = bridge.find("void* TryResolveInterface(");
        const size_t idCheck = bridge.find("if (!isCuModule && !isCubin)", resolve);
        const size_t gate = bridge.find("BridgeAllowedByConfig(", resolve);
        const size_t cuBranch = bridge.find("if (isCuModule)", resolve);
        const size_t cubinBranch = bridge.find("if (isCubin)", resolve);
        assert(resolve != std::string::npos && idCheck != std::string::npos && gate != std::string::npos);
        assert(idCheck < gate && gate < cuBranch && gate < cubinBranch);

        // Every failed launch path goes through the throttled logger.
        assert(bridge.find("ShouldLogLaunchFailure(count)") != std::string::npos);
        size_t calls = 0;
        for (size_t pos = bridge.find("LogLaunchFailure(\""); pos != std::string::npos;
             pos = bridge.find("LogLaunchFailure(\"", pos + 1))
            ++calls;
        assert(calls == 3);
        std::printf("  [PASS] Case 8: LinuxCuModuleBridge wiring and launch-failure logging\n");
    }

    // 9. Linux External MFG Vulkan swapchain minImageCount scaling (follows active multiplier)
    {
        // Standard Wayland NVIDIA surface: min=2, max=8, vkd3d requests 3
        assert(ResolveLinuxMfgSwapchainImageCount(0, 3, 2, 8, nullptr) == 3); // FG off -> stock 3 (no wasted VRAM)
        assert(ResolveLinuxMfgSwapchainImageCount(1, 3, 2, 8, nullptr) == 3); // 2X -> 3 (stock already enough)
        assert(ResolveLinuxMfgSwapchainImageCount(1, 2, 2, 8, nullptr) == 3); // 2X with 2-img request -> 3
        assert(ResolveLinuxMfgSwapchainImageCount(2, 3, 2, 8, nullptr) == 4); // 3X -> 4
        assert(ResolveLinuxMfgSwapchainImageCount(3, 3, 2, 8, nullptr) == 5); // 4X -> 5
        assert(ResolveLinuxMfgSwapchainImageCount(4, 3, 2, 8, nullptr) == 6); // 5X -> 6
        assert(ResolveLinuxMfgSwapchainImageCount(5, 3, 2, 8, nullptr) == 7); // 6X -> 7

        // Surface maxImageCount = 0 means unlimited -> cap safely at 7 (<= MenuOverlayVk MaxImages=8)
        assert(ResolveLinuxMfgSwapchainImageCount(5, 3, 2, 0, nullptr) == 7);

        // Surface with tighter maxImageCount clamps cleanly
        assert(ResolveLinuxMfgSwapchainImageCount(5, 3, 2, 5, nullptr) == 5);

        // Explicit OPTISCALER_VK_IMAGE_COUNT overrides
        assert(ResolveLinuxMfgSwapchainImageCount(3, 3, 2, 8, "0") == 3);
        assert(ResolveLinuxMfgSwapchainImageCount(3, 3, 2, 8, "off") == 3);
        assert(ResolveLinuxMfgSwapchainImageCount(0, 3, 2, 8, "6") == 6);
        assert(ResolveLinuxMfgSwapchainImageCount(3, 3, 2, 8, "9") == 5); // out of range -> active multiplier

        std::printf("  [PASS] Case 9: Linux External MFG swapchain minImageCount scaling (active multiplier)\n");
    }

    // 10. Live swapchain rebuild anti-loop policy + Vulkan_Hooks device cleanup / default alpha / config wiring
    {
        // Mismatch triggers rebuild when not already settled at desired count
        assert(ShouldTriggerLiveSwapchainRebuild(3, 5, 3, true));
        assert(ShouldTriggerLiveSwapchainRebuild(5, 3, 5, true));
        // Already at desired count -> no rebuild
        assert(!ShouldTriggerLiveSwapchainRebuild(5, 5, 5, true));
        // Driver clamped/rounded to 6 when we already requested 5 -> settled, never loop!
        assert(!ShouldTriggerLiveSwapchainRebuild(6, 5, 5, true));
        // Uninitialized -> no rebuild
        assert(!ShouldTriggerLiveSwapchainRebuild(0, 5, 0, false));
        assert(!ShouldTriggerLiveSwapchainRebuild(3, 0, 3, true));

        const std::string vkHooks = ReadSource("OptiScaler/hooks/Vulkan_Hooks.cpp");
        const std::string configH = ReadSource("OptiScaler/Config.h");
        const std::string configCpp = ReadSource("OptiScaler/Config.cpp");
        const std::string ini = ReadSource("OptiScaler.ini");
        assert(!vkHooks.empty() && !configH.empty() && !configCpp.empty() && !ini.empty());

        // [DLSSG] LinuxMfgSwapchainBoost config wiring
        assert(configH.find("CustomOptional<bool> FGDLSSGLinuxSwapchainBoost { true };") != std::string::npos);
        assert(configCpp.find("FGDLSSGLinuxSwapchainBoost.set_from_config(readBool(\"DLSSG\", "
                              "\"LinuxMfgSwapchainBoost\"));") != std::string::npos);
        assert(configCpp.find("ini.SetValue(\"DLSSG\", \"LinuxMfgSwapchainBoost\",") != std::string::npos);
        assert(ini.find("\nLinuxMfgSwapchainBoost=auto") != std::string::npos);

        // vkDestroyDevice drops entries from _devicePhysicalDevices
        assert(vkHooks.find("hkvkDestroyDevice(") != std::string::npos);
        assert(vkHooks.find("_devicePhysicalDevices.erase(device);") != std::string::npos);
        // compositeAlpha opaque forcing is opt-in (OPTISCALER_VK_FORCE_OPAQUE), not default
        assert(vkHooks.find("GetLinuxMfgSwapchainEnv().forceOpaqueAlpha") != std::string::npos);
        // Live swapchain rebuild via one-shot VK_ERROR_OUT_OF_DATE_KHR in hkvkQueuePresentKHR
        assert(vkHooks.find("ShouldTriggerLiveSwapchainRebuild(") != std::string::npos);
        assert(vkHooks.find("result = VK_ERROR_OUT_OF_DATE_KHR;") != std::string::npos);
        std::printf("  [PASS] Case 10: live swapchain rebuild policy, vkDestroyDevice cleanup, opt-in opaque alpha\n");
    }

    std::printf("=== All NVAPI Linux CuModule Bridge Unit Tests PASSED! ===\n");
    return 0;
}
