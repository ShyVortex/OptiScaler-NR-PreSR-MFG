#include <cassert>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

#include <hooks/LinuxMfgSwapchainPolicy.h>
#include <hooks/LinuxMfgSwapchainState.h>

static std::string ReadSource(const char* relativePath)
{
    for (const char* prefix : { "", "../", "../../" })
    {
        std::ifstream f(std::string(prefix) + relativePath, std::ios::binary);
        if (f.is_open())
        {
            std::ostringstream ss;
            ss << f.rdbuf();
            return ss.str();
        }
    }
    return {};
}

int main()
{
    using namespace LinuxMfgSwapchainPolicy;

    std::printf("=== Running Linux External MFG Swapchain Boost Unit Tests ===\n");

    // 1. [DLSSG] LinuxMfgSwapchainBoost defaults to off (opt-in)
    {
        assert(!BoostAllowedByConfig(std::nullopt));
        assert(!BoostAllowedByConfig(false));
        assert(BoostAllowedByConfig(true));
        std::printf("  [PASS] Case 1: LinuxMfgSwapchainBoost switch defaults to off (opt-in)\n");
    }

    // 2. Vulkan swapchain minImageCount scaling (follows active MFG multiplier)
    {
        // Standard Wayland NVIDIA surface: min=2, max=8, vkd3d requests 3
        assert(ResolveImageCount(0, 3, 2, 8, nullptr) == 3); // FG off -> stock 3 (no wasted VRAM)
        assert(ResolveImageCount(1, 3, 2, 8, nullptr) == 3); // 2X -> 3 (stock already enough)
        assert(ResolveImageCount(1, 2, 2, 8, nullptr) == 3); // 2X with 2-img request -> 3
        assert(ResolveImageCount(2, 3, 2, 8, nullptr) == 4); // 3X -> 4
        assert(ResolveImageCount(3, 3, 2, 8, nullptr) == 5); // 4X -> 5
        assert(ResolveImageCount(4, 3, 2, 8, nullptr) == 6); // 5X -> 6
        assert(ResolveImageCount(5, 3, 2, 8, nullptr) == 7); // 6X -> 7

        // Surface maxImageCount = 0 means unlimited -> cap safely at 7 (<= MenuOverlayVk MaxImages=8)
        assert(ResolveImageCount(5, 3, 2, 0, nullptr) == 7);

        // Surface with tighter maxImageCount clamps cleanly
        assert(ResolveImageCount(5, 3, 2, 5, nullptr) == 5);

        // Explicit OPTISCALER_VK_IMAGE_COUNT overrides
        assert(ResolveImageCount(3, 3, 2, 8, "0") == 3);
        assert(ResolveImageCount(3, 3, 2, 8, "off") == 3);
        assert(ResolveImageCount(0, 3, 2, 8, "6") == 6);
        assert(ResolveImageCount(3, 3, 2, 8, "9") == 5); // out of range -> active multiplier

        std::printf("  [PASS] Case 2: swapchain minImageCount scaling (active multiplier)\n");
    }

    // 3. Live swapchain rebuild anti-loop policy
    {
        // Mismatch triggers rebuild when not already settled at desired count
        assert(ShouldTriggerLiveRebuild(3, 5, 3, true));
        assert(ShouldTriggerLiveRebuild(5, 3, 5, true));
        // Already at desired count -> no rebuild
        assert(!ShouldTriggerLiveRebuild(5, 5, 5, true));
        // Driver clamped/rounded to 6 when we already requested 5 -> settled, never loop!
        assert(!ShouldTriggerLiveRebuild(6, 5, 5, true));
        // Uninitialized -> no rebuild
        assert(!ShouldTriggerLiveRebuild(0, 5, 0, false));
        assert(!ShouldTriggerLiveRebuild(3, 0, 3, true));

        std::printf("  [PASS] Case 3: live swapchain rebuild anti-loop policy\n");
    }

    // 4. Dedicated state module round-trip
    {
        LinuxMfgSwapchainState::NoteActiveDlssgGeneratedFrames(-2);
        assert(LinuxMfgSwapchainState::GetActiveDlssgGeneratedFrames() == 0);
        LinuxMfgSwapchainState::NoteActiveDlssgGeneratedFrames(3);
        assert(LinuxMfgSwapchainState::GetActiveDlssgGeneratedFrames() == 3);
        LinuxMfgSwapchainState::NoteActiveDlssgGeneratedFrames(0);
        assert(LinuxMfgSwapchainState::GetActiveDlssgGeneratedFrames() == 0);

        uint32_t imgs = 99;
        bool boosted = true;
        LinuxMfgSwapchainState::NoteSwapchainImages(5, true);
        LinuxMfgSwapchainState::GetSwapchainStatus(imgs, boosted);
        assert(imgs == 5 && boosted);

        LinuxMfgSwapchainState::NoteSwapchainImages(0, false);
        LinuxMfgSwapchainState::GetSwapchainStatus(imgs, boosted);
        assert(imgs == 0 && !boosted);

        std::printf("  [PASS] Case 4: LinuxMfgSwapchainState round-trip\n");
    }

    // 5. Config, Vulkan_Hooks, NGX, menu wiring & isolation from NvApiCuModuleBridge
    {
        const std::string vkHooks = ReadSource("OptiScaler/hooks/Vulkan_Hooks.cpp");
        const std::string configH = ReadSource("OptiScaler/Config.h");
        const std::string configCpp = ReadSource("OptiScaler/Config.cpp");
        const std::string ini = ReadSource("OptiScaler.ini");
        const std::string dlssDx12 = ReadSource("OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp");
        const std::string menuCommon = ReadSource("OptiScaler/menu/menu_common.cpp");
        const std::string cuBridge = ReadSource("OptiScaler/nvapi/NvApiCuModuleBridge.cpp");
        const std::string cuPolicy = ReadSource("OptiScaler/nvapi/NvApiCuModulePolicy.h");
        assert(!vkHooks.empty() && !configH.empty() && !configCpp.empty() && !ini.empty());
        assert(!dlssDx12.empty() && !menuCommon.empty() && !cuBridge.empty() && !cuPolicy.empty());

        // [DLSSG] LinuxMfgSwapchainBoost config wiring (default off)
        assert(configH.find("CustomOptional<bool> FGDLSSGLinuxSwapchainBoost { false };") != std::string::npos);
        assert(configCpp.find("FGDLSSGLinuxSwapchainBoost.set_from_config(readBool(\"DLSSG\", "
                              "\"LinuxMfgSwapchainBoost\"));") != std::string::npos);
        assert(configCpp.find("ini.SetValue(\"DLSSG\", \"LinuxMfgSwapchainBoost\",") != std::string::npos);
        assert(ini.find("\nLinuxMfgSwapchainBoost=auto") != std::string::npos);

        // Vulkan_Hooks wiring: policy, state, vkDestroyDevice cleanup, opt-in opaque alpha, live rebuild
        assert(vkHooks.find("LinuxMfgSwapchainPolicy::BoostAllowedByConfig(") != std::string::npos);
        assert(vkHooks.find("LinuxMfgSwapchainPolicy::ResolveImageCount(") != std::string::npos);
        assert(vkHooks.find("LinuxMfgSwapchainPolicy::ShouldTriggerLiveRebuild(") != std::string::npos);
        assert(vkHooks.find("hkvkDestroyDevice(") != std::string::npos);
        assert(vkHooks.find("_devicePhysicalDevices.erase(device);") != std::string::npos);
        assert(vkHooks.find("GetLinuxMfgSwapchainEnv().forceOpaqueAlpha") != std::string::npos);
        assert(vkHooks.find("result = VK_ERROR_OUT_OF_DATE_KHR;") != std::string::npos);

        // NGX & menu wiring use LinuxMfgSwapchainState, not NvApiCuModuleBridge
        assert(dlssDx12.find("LinuxMfgSwapchainState::NoteActiveDlssgGeneratedFrames(") != std::string::npos);
        assert(menuCommon.find("LinuxMfgSwapchainState::GetSwapchainStatus(") != std::string::npos);
        assert(cuBridge.find("Swapchain") == std::string::npos);
        assert(cuPolicy.find("Swapchain") == std::string::npos);

        std::printf("  [PASS] Case 5: config (default off), Vulkan_Hooks, NGX, menu & CuModule isolation\n");
    }

    std::printf("=== All Linux External MFG Swapchain Boost Unit Tests PASSED! ===\n");
    return 0;
}
