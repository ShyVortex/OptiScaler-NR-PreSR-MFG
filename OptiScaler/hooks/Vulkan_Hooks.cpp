#include "pch.h"

#include "Vulkan_Hooks.h"

#include <Util.h>
#include <Config.h>
#include <SysUtils.h>

#include <menu/menu_overlay_vk.h>
#include <proxies/KernelBase_Proxy.h>
#include <upscaler_time/UpscalerTime_Vk.h>

#include <misc/FrameLimit.h>
#include "Reflex_Hooks.h"

#include <spoofing/Vulkan_Spoofing.h>

#include <vulkan/vulkan.hpp>

#include <dlssnr/DlssNr_VkExtensions.h>
#include <dlssnr/DlssNrFinished_Vk.h>

#include <detours/detours.h>
#include <misc/IdentifyGpu.h>
#include <hooks/LinuxMfgSwapchainPolicy.h>
#include <hooks/LinuxMfgSwapchainState.h>

#include <cctype>
#include <unordered_map>

#include "Hook_Utils.h"

// for menu rendering
static VkDevice _device = VK_NULL_HANDLE;
static VkInstance _instance = VK_NULL_HANDLE;
static VkPhysicalDevice _PD = VK_NULL_HANDLE;
static HWND _hwnd = nullptr;

static std::mutex _vkPresentMutex;
static std::mutex _vkDeviceMapMutex;
static std::unordered_map<VkDevice, VkPhysicalDevice> _devicePhysicalDevices;

struct LinuxMfgSwapchainState
{
    bool initialized = false;
    VkDevice swapchainDevice = VK_NULL_HANDLE;
    VkSwapchainKHR trackedSwapchain = VK_NULL_HANDLE;
    uint32_t gameRequestedMinImages = 0;
    uint32_t surfaceMinImages = 0;
    uint32_t surfaceMaxImages = 0;
    uint32_t lastRequestedMinImages = 0;
    uint32_t actualImages = 0;
    bool driverSettled = false;
    uint32_t pendingDesiredImages = 0;
    uint32_t pendingStableFrames = 0;
    bool rebuildSignaled = false;
    uint32_t cooldownFrames = 0;
};

static std::mutex _linuxMfgSwapchainMutex;
static LinuxMfgSwapchainState _linuxMfgSwapchainState {};

struct LinuxMfgSwapchainEnv
{
    std::string imageCountOverride;
    bool hasImageCountOverride = false;
    bool envDisabled = false;
    bool forceOpaqueAlpha = false;
};

static const LinuxMfgSwapchainEnv& GetLinuxMfgSwapchainEnv()
{
    static const LinuxMfgSwapchainEnv env = []()
    {
        LinuxMfgSwapchainEnv out {};
        char buf[32] {};
        const DWORD len = GetEnvironmentVariableA("OPTISCALER_VK_IMAGE_COUNT", buf, sizeof(buf));
        if (len > 0 && len < sizeof(buf))
        {
            out.imageCountOverride = std::string(buf, len);
            out.hasImageCountOverride = true;
            std::string lower = out.imageCountOverride;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            out.envDisabled = (lower == "0" || lower == "off" || lower == "false" || lower == "none");
        }

        char opaqueBuf[16] {};
        const DWORD opaqueLen = GetEnvironmentVariableA("OPTISCALER_VK_FORCE_OPAQUE", opaqueBuf, sizeof(opaqueBuf));
        if (opaqueLen > 0 && opaqueLen < sizeof(opaqueBuf))
        {
            std::string lower(opaqueBuf, opaqueLen);
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            out.forceOpaqueAlpha = (lower == "1" || lower == "true" || lower == "on" || lower == "yes");
        }
        return out;
    }();
    return env;
}

static uint32_t ComputeDesiredLinuxSwapchainImages(uint32_t gameRequestedMinImages, uint32_t surfaceMinImages,
                                                   uint32_t surfaceMaxImages, bool& outWantBoost, int& outActiveGen)
{
    const auto& env = GetLinuxMfgSwapchainEnv();
    const bool boostEnabled = LinuxMfgSwapchainPolicy::BoostAllowedByConfig(
        Config::Instance()->FGDLSSGLinuxSwapchainBoost.value_for_config());
    outWantBoost = !env.envDisabled && (boostEnabled || env.hasImageCountOverride);
    outActiveGen = LinuxMfgSwapchainState::GetActiveDlssgGeneratedFrames();

    if (!outWantBoost)
        return gameRequestedMinImages;

    const char* envVal = env.hasImageCountOverride ? env.imageCountOverride.c_str() : nullptr;
    return LinuxMfgSwapchainPolicy::ResolveImageCount(outActiveGen, gameRequestedMinImages, surfaceMinImages,
                                                      surfaceMaxImages, envVal);
}

PFN_vkCreateDevice o_vkCreateDevice = nullptr;
PFN_vkDestroyDevice o_vkDestroyDevice = nullptr;
PFN_vkCreateInstance o_vkCreateInstance = nullptr;
PFN_vkCreateWin32SurfaceKHR o_vkCreateWin32SurfaceKHR = nullptr;
PFN_vkQueuePresentKHR o_QueuePresentKHR = nullptr;
PFN_vkCreateSwapchainKHR o_CreateSwapchainKHR = nullptr;
static PFN_vkGetInstanceProcAddr o_vkGetInstanceProcAddr = nullptr;
static PFN_vkGetDeviceProcAddr o_vkGetDeviceProcAddr = nullptr;

// Those aren't hooked, just grabbed for use
static PFN_vkGetPhysicalDeviceFeatures2 o_vkGetPhysicalDeviceFeatures2 = nullptr;
PFN_vkCreateSemaphore VulkanHooks::o_vkCreateSemaphore = nullptr;
PFN_vkSignalSemaphore VulkanHooks::o_vkSignalSemaphore = nullptr;
PFN_vkAntiLagUpdateAMD VulkanHooks::o_vkAntiLagUpdateAMD = nullptr;

// Forward declaration
static void hkvkDestroyDevice(VkDevice device, const VkAllocationCallbacks* pAllocator);
static VkResult hkvkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* pPresentInfo);
static VkResult hkvkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
                                       const VkAllocationCallbacks* pAllocator, VkSwapchainKHR* pSwapchain);

static void HookDevice(VkDevice InDevice)
{
    if (o_CreateSwapchainKHR != nullptr || State::Instance().vulkanSkipHooks)
        return;

    LOG_FUNC();

    o_QueuePresentKHR = (PFN_vkQueuePresentKHR) (vkGetDeviceProcAddr(InDevice, "vkQueuePresentKHR"));
    o_CreateSwapchainKHR = (PFN_vkCreateSwapchainKHR) (vkGetDeviceProcAddr(InDevice, "vkCreateSwapchainKHR"));

    if (o_CreateSwapchainKHR)
    {
        LOG_DEBUG("Hooking VkDevice");

        // Hook
        DetourTransactionBegin();
        DetourUpdateThread(GetCurrentThread());

        if (o_QueuePresentKHR != nullptr)
            DetourAttach(&(PVOID&) o_QueuePresentKHR, hkvkQueuePresentKHR);

        if (o_CreateSwapchainKHR != nullptr)
            DetourAttach(&(PVOID&) o_CreateSwapchainKHR, hkvkCreateSwapchainKHR);

        auto detourResult = DetourTransactionCommit();
        if (detourResult != NO_ERROR)
        {
            LOG_ERROR("Failed to hook VkDevice, error code: {:X}", detourResult);
            o_QueuePresentKHR = nullptr;
            o_CreateSwapchainKHR = nullptr;
        }
    }
}

VALIDATE_HOOK(hkvkCreateWin32SurfaceKHR, PFN_vkCreateWin32SurfaceKHR)
static VkResult hkvkCreateWin32SurfaceKHR(VkInstance instance, const VkWin32SurfaceCreateInfoKHR* pCreateInfo,
                                          const VkAllocationCallbacks* pAllocator, VkSurfaceKHR* pSurface)
{
    LOG_FUNC();

    auto result = o_vkCreateWin32SurfaceKHR(instance, pCreateInfo, pAllocator, pSurface);

    auto procHwnd = Util::GetProcessWindow();
    LOG_DEBUG("procHwnd: {0:X}, swapchain hwnd: {1:X}", (UINT64) procHwnd, (UINT64) pCreateInfo->hwnd);

    if (result == VK_SUCCESS && !State::Instance().vulkanSkipHooks)
    {
        MenuOverlayVk::DestroyVulkanObjects(false);

        _instance = instance;
        State::Instance().VulkanInstance = instance;
        LOG_DEBUG("_instance captured: {0:X}", (UINT64) _instance);
        _hwnd = pCreateInfo->hwnd;
        LOG_DEBUG("_hwnd captured: {0:X}", (UINT64) _hwnd);
    }

    LOG_FUNC_RESULT(result);

    return result;
}

VALIDATE_HOOK(hkvkCreateInstance, PFN_vkCreateInstance)
static VkResult hkvkCreateInstance(const VkInstanceCreateInfo* pCreateInfo, const VkAllocationCallbacks* pAllocator,
                                   VkInstance* pInstance)
{
    LOG_FUNC();

    VkInstanceCreateInfo localCreateInfo {};
    memcpy(&localCreateInfo, pCreateInfo, sizeof(VkInstanceCreateInfo));

    VulkanSpoofing::hkvkCreateInstance(&localCreateInfo, pAllocator, pInstance);

    VkResult result;
    {
        ScopedSkipSpoofingGlobal skipSpoofingGlobal {};
        result = o_vkCreateInstance(&localCreateInfo, pAllocator, pInstance);
    }

    if (result == VK_SUCCESS)
    {
        State::Instance().VulkanInstance = *pInstance;
        LOG_DEBUG("State::Instance().VulkanInstance captured: {0:X}", (UINT64) State::Instance().VulkanInstance);

#ifdef VULKAN_DEBUG_LAYER
        auto address = vkGetInstanceProcAddr(State::Instance().VulkanInstance, "vkCreateDebugUtilsMessengerEXT");
        auto vkCreateDebugUtilsMessengerEXT = (PFN_vkCreateDebugUtilsMessengerEXT) address;
        VkDebugUtilsMessengerEXT debugMessenger;
        vkCreateDebugUtilsMessengerEXT(State::Instance().VulkanInstance, &VulkanSpoofing::debugCreateInfo, nullptr,
                                       &debugMessenger);
#endif
    }

    // Disabled to prevent unnecessary object release
    // if (result == VK_SUCCESS && !State::Instance().vulkanSkipHooks)
    //{
    //     MenuOverlayVk::DestroyVulkanObjects(false);
    // }

    LOG_FUNC_RESULT(result);

    return result;
}

VALIDATE_HOOK(hkvkCreateDevice, PFN_vkCreateDevice)
static VkResult hkvkCreateDevice(VkPhysicalDevice physicalDevice, const VkDeviceCreateInfo* pCreateInfo,
                                 const VkAllocationCallbacks* pAllocator, VkDevice* pDevice)
{
    LOG_FUNC();

    VkDeviceCreateInfo localCreteInfo {};
    memcpy(&localCreteInfo, pCreateInfo, sizeof(VkDeviceCreateInfo));

    // Check support for AntiLag before spoof
    VkPhysicalDeviceFeatures2 features2 = {};
    features2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;

    VkPhysicalDeviceAntiLagFeaturesAMD antiLagFeatures = {};
    antiLagFeatures.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ANTI_LAG_FEATURES_AMD;

    features2.pNext = &antiLagFeatures;

    if (o_vkGetPhysicalDeviceFeatures2)
    {
        o_vkGetPhysicalDeviceFeatures2(physicalDevice, &features2);
        State::Instance().vkAntiLagSupported = antiLagFeatures.antiLag != 0;
    }

    VulkanSpoofing::hkvkCreateDevice(physicalDevice, &localCreteInfo, pAllocator, pDevice);

    // Neural Rendering on Vulkan without a D3D12 bridge, or the reason it cannot be.
    //
    // The model needs two NVIDIA vendor extensions to load its kernels, a game never asks for them,
    // and a device's extension list cannot be changed after creation. This is the only moment it can
    // be arranged. Reported either way: if the answer is no, the log says so here rather than leaving
    // a create failure three layers down to be explained.
    //
    // Only appended when the feature is switched on, and only what the physical device already
    // offers -- asking for an extension a driver does not have makes vkCreateDevice fail and the game
    // not start.
    DlssNr::VkExt::Merged nrExtensions;

    if (Config::Instance()->DlssNrEnabled.value_or_default())
    {
        // Never through a captured VkInstance: this device may come from an instance OptiScaler never saw, and the
        // last one it saw may be destroyed already (DLSS Unlocked #73).
        const auto supported = DlssNr::VkExt::SupportedDeviceExtensions(
            VulkanSpoofing::RealEnumerateDeviceExtensionProperties(), physicalDevice);

        nrExtensions.names.assign(localCreteInfo.ppEnabledExtensionNames,
                                  localCreteInfo.ppEnabledExtensionNames + localCreteInfo.enabledExtensionCount);

        std::string present, added, missing;

        for (const char* want : DlssNr::VkExt::kDevice)
        {
            const bool already = DlssNr::VkExt::ListHas(localCreteInfo.ppEnabledExtensionNames,
                                                        localCreteInfo.enabledExtensionCount, want);

            if (already)
                present += std::string(present.empty() ? "" : ", ") + want;
            else if (!DlssNr::VkExt::Contains(supported, want))
                missing += std::string(missing.empty() ? "" : ", ") + want;
            else
            {
                nrExtensions.names.push_back(want);
                added += std::string(added.empty() ? "" : ", ") + want;
            }
        }

        LOG_INFO("DLSS-NR Vulkan: device offers {} extensions. game already enabled: [{}]. added here: "
                 "[{}]. NOT AVAILABLE: [{}]",
                 supported.size(), present.empty() ? "none" : present, added.empty() ? "none" : added,
                 missing.empty() ? "none" : missing);

        if (!missing.empty())
            LOG_WARN("DLSS-NR Vulkan: the native path is not possible on this device -- the model's kernels "
                     "cannot be loaded without the extensions listed as NOT AVAILABLE");

        if (!added.empty())
        {
            localCreteInfo.ppEnabledExtensionNames = nrExtensions.names.data();
            localCreteInfo.enabledExtensionCount = (uint32_t) nrExtensions.names.size();
        }
    }

    auto result = o_vkCreateDevice(physicalDevice, &localCreteInfo, pAllocator, pDevice);

    if (result == VK_SUCCESS && pDevice != nullptr && *pDevice != VK_NULL_HANDLE && physicalDevice != VK_NULL_HANDLE)
    {
        std::scoped_lock lock(_vkDeviceMapMutex);
        _devicePhysicalDevices[*pDevice] = physicalDevice;
    }

    if (Config::Instance()->DlssNrEnabled.value_or_default())
        LOG_INFO("DLSS-NR Vulkan: vkCreateDevice returned {} with {} extensions requested", (int) result,
                 localCreteInfo.enabledExtensionCount);

    if (result == VK_SUCCESS && Config::Instance()->OverlayMenu.value_or_default())
    {
        if (!State::Instance().vulkanSkipHooks)
        {
            // Disabled to prevent unnecessary object release
            // MenuOverlayVk::DestroyVulkanObjects(false);

            _PD = physicalDevice;
            LOG_DEBUG("_PD captured: {0:X}", (UINT64) _PD);
            _device = *pDevice;
            LOG_DEBUG("_device captured: {0:X}", (UINT64) _device);
            HookDevice(_device);
        }

        ScopedSkipSpoofingGlobal skipSpoofingGlobal {};

        VkPhysicalDeviceIDProperties idProps {};
        idProps.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES;

        VkPhysicalDeviceProperties2 props2 {};
        props2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
        props2.pNext = &idProps;

        vkGetPhysicalDeviceProperties2(physicalDevice, &props2);

        if (idProps.deviceLUIDValid == VK_TRUE)
        {
            auto primaryGpu = IdentifyGpu::getPrimaryGpu();
            auto luid = (PLUID) idProps.deviceLUID;
            if (!IsEqualLUID(*luid, primaryGpu.luid))
                LOG_WARN("VkDevice created with non-primary GPU");
        }
    }

    if (State::Instance().vkAntiLagSupported)
    {
        if (result == VK_SUCCESS && o_vkGetDeviceProcAddr)
        {
            VulkanHooks::o_vkAntiLagUpdateAMD =
                (PFN_vkAntiLagUpdateAMD) o_vkGetDeviceProcAddr(*pDevice, "vkAntiLagUpdateAMD");
        }
        else
        {
            State::Instance().vkAntiLagSupported = false;
            LOG_WARN("Vulkan AntiLag can't be enabled");
        }
    }

#ifdef USE_QUEUE_SUBMIT_2_KHR
    if (result == VK_SUCCESS)
        hkvkGetDeviceProcAddr(*pDevice, "vkQueueSubmit2KHR");
#endif

    LOG_FUNC_RESULT(result);

    return result;
}

VALIDATE_HOOK(hkvkDestroyDevice, PFN_vkDestroyDevice)
static void hkvkDestroyDevice(VkDevice device, const VkAllocationCallbacks* pAllocator)
{
    if (device != VK_NULL_HANDLE)
    {
        {
            std::scoped_lock lock(_vkDeviceMapMutex);
            _devicePhysicalDevices.erase(device);
        }
        {
            std::scoped_lock lock(_linuxMfgSwapchainMutex);
            if (_linuxMfgSwapchainState.swapchainDevice == device)
            {
                _linuxMfgSwapchainState = {};
                LinuxMfgSwapchainState::NoteSwapchainImages(0, false);
            }
        }
    }

    if (o_vkDestroyDevice != nullptr)
        o_vkDestroyDevice(device, pAllocator);
}

VALIDATE_HOOK(hkvkQueuePresentKHR, PFN_vkQueuePresentKHR)
static VkResult hkvkQueuePresentKHR(VkQueue queue, const VkPresentInfoKHR* pPresentInfo)
{
    LOG_FUNC();

    // get upscaler time
    UpscalerTimeVk::ReadUpscalingTime(_device);

    // ??? TODO: if we are hooking dxvk's vulkan calls then this present call could be either coming from dxvk or from a
    // native vk game
    if (!IdentifyGpu::getPrimaryGpu().usesDxvk)
        State::Instance().swapchainApi = Vulkan;

    // Tick feature to let it know if it's frozen
    if (auto currentFeature = State::Instance().currentFeature; currentFeature != nullptr)
        currentFeature->TickFrozenCheck();

    VkPresentInfoKHR localPresentInfo {};
    memcpy(&localPresentInfo, pPresentInfo, sizeof(VkPresentInfoKHR));

    DlssNr::FinishedVkPresent(queue, &localPresentInfo);

    // render menu if needed
    if (!MenuOverlayVk::QueuePresent(queue, &localPresentInfo))
    {
        LOG_ERROR("QueuePresent: false!");
        return VK_ERROR_OUT_OF_DATE_KHR;
    }

    // A D3D game on DXVK / vkd3d-proton already ran update from its DXGI present, with the real FG state.
    const auto scApi = State::Instance().swapchainApi;
    if (FpsLimitSync::VulkanPresentDrivesReflex(IdentifyGpu::getPrimaryGpu().usesDxvk, scApi == DX11 || scApi == DX12))
        ReflexHooks::update(false, true);

    // original call
    ScopedVulkanCreatingSC scopedVulkanCreatingSC {};
    auto result = o_QueuePresentKHR(queue, &localPresentInfo);

    // Live, multiplier-aware Linux External MFG swapchain rebuild: when the active DLSS-G
    // multiplier changes (or the user toggles Swapchain Boost live), signal one-shot
    // VK_ERROR_OUT_OF_DATE_KHR after presenting so vkd3d-proton recreates its internal swapchain
    // with the right minImageCount without restarting the game.
    if (State::Instance().isRunningOnLinux && State::Instance().externalFrameGeneration &&
        (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR))
    {
        bool triggerRebuild = false;
        uint32_t fromImages = 0;
        uint32_t toImages = 0;
        int activeGen = 0;
        {
            std::scoped_lock lock(_linuxMfgSwapchainMutex);
            auto& st = _linuxMfgSwapchainState;
            const bool isTrackedSwapchain = st.initialized && pPresentInfo != nullptr &&
                                            pPresentInfo->swapchainCount > 0 && pPresentInfo->pSwapchains != nullptr &&
                                            pPresentInfo->pSwapchains[0] == st.trackedSwapchain;
            if (isTrackedSwapchain)
            {
                if (st.cooldownFrames > 0)
                    --st.cooldownFrames;

                bool wantBoost = false;
                const uint32_t desired = ComputeDesiredLinuxSwapchainImages(
                    st.gameRequestedMinImages, st.surfaceMinImages, st.surfaceMaxImages, wantBoost, activeGen);

                if (LinuxMfgSwapchainPolicy::ShouldTriggerLiveRebuild(st.actualImages, desired,
                                                                      st.lastRequestedMinImages, st.driverSettled))
                {
                    if (desired != st.pendingDesiredImages)
                    {
                        st.pendingDesiredImages = desired;
                        st.pendingStableFrames = 1;
                        st.rebuildSignaled = false;
                    }
                    else
                    {
                        ++st.pendingStableFrames;
                    }

                    if (!st.rebuildSignaled && st.cooldownFrames == 0 && st.pendingStableFrames >= 30)
                    {
                        st.rebuildSignaled = true;
                        st.cooldownFrames = 120;
                        fromImages = st.actualImages;
                        toImages = desired;
                        triggerRebuild = true;
                    }
                }
                else
                {
                    st.pendingDesiredImages = 0;
                    st.pendingStableFrames = 0;
                }
            }
        }

        if (triggerRebuild)
        {
            LOG_INFO("hkvkQueuePresentKHR: triggering live Linux MFG swapchain rebuild ({} -> {} imgs, activeGen={})",
                     fromImages, toImages, activeGen);
            result = VK_ERROR_OUT_OF_DATE_KHR;
        }
    }

    // Unsure about Vulkan Reflex fps limit and if that could be causing an issue here
    if (!State::Instance().reflexLimitsFps &&
        FrameLimitPolicy::AppliesInMode(State::Instance().externalFrameGeneration))
        FrameLimit::sleep(1);

    LOG_FUNC_RESULT(result);
    return result;
}

VALIDATE_HOOK(hkvkCreateSwapchainKHR, PFN_vkCreateSwapchainKHR)
static VkResult hkvkCreateSwapchainKHR(VkDevice device, const VkSwapchainCreateInfoKHR* pCreateInfo,
                                       const VkAllocationCallbacks* pAllocator, VkSwapchainKHR* pSwapchain)
{
    LOG_FUNC();

    VkSwapchainCreateInfoKHR nrCreateInfo = *pCreateInfo;
    const bool prepareNr = Config::Instance()->DlssNrEnabled.value_or_default();
    const bool linuxMfgSwapchainTune = State::Instance().isRunningOnLinux && State::Instance().externalFrameGeneration;
    bool modifiedCreateInfo = false;
    bool boostActive = false;

    VkPhysicalDevice swapchainPd = _PD;
    {
        std::scoped_lock lock(_vkDeviceMapMutex);
        if (auto it = _devicePhysicalDevices.find(device); it != _devicePhysicalDevices.end())
            swapchainPd = it->second;
    }

    VkSurfaceCapabilitiesKHR capabilities {};
    bool haveCapabilities = false;
    VkResult capResult = VK_ERROR_UNKNOWN;
    if ((prepareNr || linuxMfgSwapchainTune) && swapchainPd != VK_NULL_HANDLE)
    {
        capResult = vkGetPhysicalDeviceSurfaceCapabilitiesKHR(swapchainPd, pCreateInfo->surface, &capabilities);
        haveCapabilities = (capResult == VK_SUCCESS);
    }

    if (prepareNr)
    {
        if (haveCapabilities)
            nrCreateInfo.imageUsage |=
                capabilities.supportedUsageFlags & (VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
        modifiedCreateInfo = true;
    }

    uint32_t gameRequestedMinImages = nrCreateInfo.minImageCount;
    bool wantBoost = false;
    int activeGen = 0;
    if (linuxMfgSwapchainTune && !haveCapabilities)
    {
        LOG_WARN("hkvkCreateSwapchainKHR: Linux MFG swapchain capabilities unavailable (pd=0x{:X}, res={}, "
                 "minImageCount={})",
                 reinterpret_cast<uintptr_t>(swapchainPd), static_cast<int>(capResult), nrCreateInfo.minImageCount);
    }
    else if (linuxMfgSwapchainTune && haveCapabilities)
    {
        const uint32_t oldMinImages = nrCreateInfo.minImageCount;
        const uint32_t newMinImages = ComputeDesiredLinuxSwapchainImages(
            oldMinImages, capabilities.minImageCount, capabilities.maxImageCount, wantBoost, activeGen);

        if (wantBoost && newMinImages != oldMinImages)
        {
            nrCreateInfo.minImageCount = newMinImages;
            modifiedCreateInfo = true;
            boostActive = (newMinImages > oldMinImages);
        }

        // Leave compositeAlpha untouched by default; only force OPAQUE when explicitly requested via env.
        if (wantBoost && GetLinuxMfgSwapchainEnv().forceOpaqueAlpha &&
            (capabilities.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0 &&
            nrCreateInfo.compositeAlpha != VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
        {
            nrCreateInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
            modifiedCreateInfo = true;
        }

        LOG_INFO("hkvkCreateSwapchainKHR: Linux MFG swapchain boost={} minImageCount {} -> {} "
                 "(surface {}-{}, activeGen={}), compositeAlpha=0x{:X}, presentMode={}",
                 wantBoost, oldMinImages, nrCreateInfo.minImageCount, capabilities.minImageCount,
                 capabilities.maxImageCount, activeGen, static_cast<uint32_t>(nrCreateInfo.compositeAlpha),
                 static_cast<int>(nrCreateInfo.presentMode));
    }

    if (modifiedCreateInfo)
        pCreateInfo = &nrCreateInfo;

    ScopedVulkanCreatingSC scopedVulkanCreatingSC {};
    VkResult result = VK_SUCCESS;
    {
        ScopedSkipSpoofingGlobal skipSpoofingGlobal {};
        result = o_CreateSwapchainKHR(device, pCreateInfo, pAllocator, pSwapchain);
    }

    const bool isGameSizedSwapchain =
        (pCreateInfo != nullptr && pCreateInfo->imageExtent.width >= 100 && pCreateInfo->imageExtent.height >= 100);
    if (result == VK_SUCCESS && linuxMfgSwapchainTune && isGameSizedSwapchain)
    {
        uint32_t actualImages = pCreateInfo->minImageCount;
        if (device != VK_NULL_HANDLE && pSwapchain != nullptr && *pSwapchain != VK_NULL_HANDLE)
        {
            uint32_t queriedCount = 0;
            if (vkGetSwapchainImagesKHR(device, *pSwapchain, &queriedCount, nullptr) == VK_SUCCESS && queriedCount > 0)
                actualImages = queriedCount;
        }

        if (haveCapabilities && pSwapchain != nullptr && *pSwapchain != VK_NULL_HANDLE)
        {
            std::scoped_lock lock(_linuxMfgSwapchainMutex);
            auto& st = _linuxMfgSwapchainState;
            st.initialized = true;
            st.swapchainDevice = device;
            st.trackedSwapchain = *pSwapchain;
            st.gameRequestedMinImages = gameRequestedMinImages;
            st.surfaceMinImages = capabilities.minImageCount;
            st.surfaceMaxImages = capabilities.maxImageCount;
            st.lastRequestedMinImages = pCreateInfo->minImageCount;
            st.actualImages = actualImages;
            st.driverSettled = true;
            st.rebuildSignaled = false;
            st.pendingDesiredImages = 0;
            st.pendingStableFrames = 0;
        }

        LinuxMfgSwapchainState::NoteSwapchainImages(
            actualImages, boostActive || (wantBoost && actualImages > gameRequestedMinImages));
    }

    if (result == VK_SUCCESS && device != VK_NULL_HANDLE && pCreateInfo != nullptr && *pSwapchain != VK_NULL_HANDLE &&
        !State::Instance().vulkanSkipHooks)
    {
        if (prepareNr)
            DlssNr::FinishedVkSwapchain(device, *pSwapchain, *pCreateInfo);
        State::Instance().screenWidth = static_cast<float>(pCreateInfo->imageExtent.width);
        State::Instance().screenHeight = static_cast<float>(pCreateInfo->imageExtent.height);

        // The same question the DXGI side asks: what does one unit of this buffer mean?
        //
        // EXTENDED_SRGB_LINEAR is scRGB, 1.0 = 80 nits. HDR10_ST2084 is PQ, 1.0 = 10000 nits. Both
        // are absolute, so in either the white point is arithmetic rather than a reading -- which
        // matters most for the games that supply no exposure texture, since nothing else answers for
        // them. Logged, not yet used.
        {
            static VkColorSpaceKHR lastSpace = (VkColorSpaceKHR) -1;

            if (pCreateInfo->imageColorSpace != lastSpace)
            {
                lastSpace = pCreateInfo->imageColorSpace;

                const char* name = "other";
                const char* meaning = "relative -- no scale to be had";

                switch (pCreateInfo->imageColorSpace)
                {
                case VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT:
                    name = "scRGB (extended sRGB, linear)";
                    meaning = "absolute: 1.0 = 80 nits, so 203-nit paper white = 2.5375";
                    break;
                case VK_COLOR_SPACE_HDR10_ST2084_EXT:
                    name = "PQ / ST.2084 (HDR10)";
                    meaning = "absolute: 1.0 = 10000 nits, so 203-nit paper white = 0.0203";
                    break;
                case VK_COLOR_SPACE_SRGB_NONLINEAR_KHR:
                    name = "sRGB (SDR)";
                    break;
                case VK_COLOR_SPACE_HDR10_HLG_EXT:
                    name = "HLG";
                    break;
                default:
                    break;
                }

                LOG_INFO("DLSS-NR: swapchain colour space {} -- {} ({}), format {}", (int) pCreateInfo->imageColorSpace,
                         name, meaning, (int) pCreateInfo->imageFormat);
            }
        }

        LOG_DEBUG("if (result == VK_SUCCESS && device != VK_NULL_HANDLE && pCreateInfo != nullptr && pSwapchain != "
                  "VK_NULL_HANDLE)");

        _device = device;
        LOG_DEBUG("_device captured: {0:X}", (UINT64) _device);

        MenuOverlayVk::CreateSwapchain(device, _PD, _instance, _hwnd, pCreateInfo, pAllocator, pSwapchain);
    }

    LOG_FUNC_RESULT(result);
    return result;
}

VALIDATE_HOOK(hkvkGetInstanceProcAddr, PFN_vkGetInstanceProcAddr)
PFN_vkVoidFunction hkvkGetInstanceProcAddr(VkInstance instance, const char* pName)
{
    auto orgFunc = o_vkGetInstanceProcAddr(instance, pName);

    if (orgFunc == VK_NULL_HANDLE)
        return VK_NULL_HANDLE;

    auto procName = std::string(pName);

    if (procName == std::string("vkCreateInstance"))
    {
        if (o_vkCreateInstance == nullptr)
            o_vkCreateInstance = (PFN_vkCreateInstance) orgFunc;

        LOG_DEBUG("vkCreateInstance");
        return (PFN_vkVoidFunction) hkvkCreateInstance;
    }
    else if (procName == std::string("vkCreateDevice"))
    {
        if (o_vkCreateDevice == nullptr)
            o_vkCreateDevice = (PFN_vkCreateDevice) orgFunc;

        LOG_DEBUG("vkCreateDevice");
        return (PFN_vkVoidFunction) hkvkCreateDevice;
    }
    else if (procName == std::string("vkDestroyDevice"))
    {
        if (o_vkDestroyDevice == nullptr)
            o_vkDestroyDevice = (PFN_vkDestroyDevice) orgFunc;

        LOG_DEBUG("vkDestroyDevice");
        return (PFN_vkVoidFunction) hkvkDestroyDevice;
    }

    auto result = VulkanSpoofing::hkvkGetInstanceProcAddr(orgFunc, pName);
    if (result != VK_NULL_HANDLE)
        return result;

    return orgFunc;
}

VALIDATE_HOOK(hkvkGetDeviceProcAddr, PFN_vkGetDeviceProcAddr)
PFN_vkVoidFunction hkvkGetDeviceProcAddr(VkDevice device, const char* pName)
{
    auto orgFunc = o_vkGetDeviceProcAddr(device, pName);

    if (orgFunc == VK_NULL_HANDLE)
        return VK_NULL_HANDLE;

    auto procName = std::string(pName);

    if (procName == std::string("vkCreateInstance"))
    {
        if (o_vkCreateInstance == nullptr)
            o_vkCreateInstance = (PFN_vkCreateInstance) orgFunc;

        LOG_DEBUG("vkCreateInstance");
        return (PFN_vkVoidFunction) hkvkCreateInstance;
    }
    else if (procName == std::string("vkCreateDevice"))
    {
        if (o_vkCreateDevice == nullptr)
            o_vkCreateDevice = (PFN_vkCreateDevice) orgFunc;

        LOG_DEBUG("vkCreateDevice");
        return (PFN_vkVoidFunction) hkvkCreateDevice;
    }
    else if (procName == std::string("vkDestroyDevice"))
    {
        if (o_vkDestroyDevice == nullptr)
            o_vkDestroyDevice = (PFN_vkDestroyDevice) orgFunc;

        LOG_DEBUG("vkDestroyDevice");
        return (PFN_vkVoidFunction) hkvkDestroyDevice;
    }

    auto result = VulkanSpoofing::hkvkGetDeviceProcAddr(orgFunc, pName);
    if (result != VK_NULL_HANDLE)
        return result;

    return orgFunc;
}

void VulkanHooks::Hook(HMODULE vulkan1)
{
    if (vulkanModule == nullptr)
        vulkanModule = vulkan1;

    VulkanSpoofing::HookForVulkanSpoofing(vulkan1);
    VulkanSpoofing::HookForVulkanExtensionSpoofing(vulkan1);
    VulkanSpoofing::HookForVulkanVRAMSpoofing(vulkan1);

    if (o_vkCreateDevice != nullptr)
        return;

    FARPROC address = nullptr;

    o_vkCreateDevice = (PFN_vkCreateDevice) KernelBaseProxy::GetProcAddress_()(vulkan1, "vkCreateDevice");
    o_vkDestroyDevice = (PFN_vkDestroyDevice) KernelBaseProxy::GetProcAddress_()(vulkan1, "vkDestroyDevice");
    o_vkCreateInstance = (PFN_vkCreateInstance) KernelBaseProxy::GetProcAddress_()(vulkan1, "vkCreateInstance");

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkGetInstanceProcAddr");
    o_vkGetInstanceProcAddr = (PFN_vkGetInstanceProcAddr) address;

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkGetDeviceProcAddr");
    o_vkGetDeviceProcAddr = (PFN_vkGetDeviceProcAddr) address;

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkCreateWin32SurfaceKHR");
    o_vkCreateWin32SurfaceKHR = (PFN_vkCreateWin32SurfaceKHR) address;

    // address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkCmdPipelineBarrier");
    // o_vkCmdPipelineBarrier = (PFN_vkCmdPipelineBarrier) address;

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkGetPhysicalDeviceFeatures2");
    o_vkGetPhysicalDeviceFeatures2 = (PFN_vkGetPhysicalDeviceFeatures2) address;

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkCreateSemaphore");
    o_vkCreateSemaphore = (PFN_vkCreateSemaphore) address;

    address = KernelBaseProxy::GetProcAddress_()(vulkan1, "vkSignalSemaphore");
    o_vkSignalSemaphore = (PFN_vkSignalSemaphore) address;

    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());

    if (o_vkCreateDevice != nullptr)
        DetourAttach(&(PVOID&) o_vkCreateDevice, hkvkCreateDevice);

    if (o_vkDestroyDevice != nullptr)
        DetourAttach(&(PVOID&) o_vkDestroyDevice, hkvkDestroyDevice);

    if (o_vkGetInstanceProcAddr != nullptr)
        DetourAttach(&(PVOID&) o_vkGetInstanceProcAddr, hkvkGetInstanceProcAddr);

    if (o_vkGetDeviceProcAddr != nullptr)
        DetourAttach(&(PVOID&) o_vkGetDeviceProcAddr, hkvkGetDeviceProcAddr);

    if (o_vkCreateInstance != nullptr)
        DetourAttach(&(PVOID&) o_vkCreateInstance, hkvkCreateInstance);

    if (o_vkCreateWin32SurfaceKHR != nullptr)
        DetourAttach(&(PVOID&) o_vkCreateWin32SurfaceKHR, hkvkCreateWin32SurfaceKHR);

    // if (o_vkCmdPipelineBarrier != nullptr)
    //     DetourAttach(&(PVOID&) o_vkCmdPipelineBarrier, hkvkCmdPipelineBarrier);

    auto detourResult = DetourTransactionCommit();
    if (detourResult != NO_ERROR)
    {
        LOG_ERROR("Failed to hook Vulkan, error code: {:X}", detourResult);
        o_vkCreateDevice = nullptr;
        o_vkDestroyDevice = nullptr;
        o_vkCreateInstance = nullptr;
        o_vkGetInstanceProcAddr = nullptr;
        o_vkGetDeviceProcAddr = nullptr;
        o_vkCreateWin32SurfaceKHR = nullptr;
        // o_vkCmdPipelineBarrier = nullptr;
    }
}

void VulkanHooks::Unhook()
{
    DetourTransactionBegin();
    DetourUpdateThread(GetCurrentThread());

    if (o_QueuePresentKHR != nullptr)
        DetourDetach(&(PVOID&) o_QueuePresentKHR, hkvkQueuePresentKHR);

    if (o_CreateSwapchainKHR != nullptr)
        DetourDetach(&(PVOID&) o_CreateSwapchainKHR, hkvkCreateSwapchainKHR);

    if (o_vkCreateDevice != nullptr)
        DetourDetach(&(PVOID&) o_vkCreateDevice, hkvkCreateDevice);

    if (o_vkDestroyDevice != nullptr)
        DetourDetach(&(PVOID&) o_vkDestroyDevice, hkvkDestroyDevice);

    if (o_vkCreateInstance != nullptr)
        DetourDetach(&(PVOID&) o_vkCreateInstance, hkvkCreateInstance);

    if (o_vkCreateWin32SurfaceKHR != nullptr)
        DetourDetach(&(PVOID&) o_vkCreateWin32SurfaceKHR, hkvkCreateWin32SurfaceKHR);

    // if (o_vkCmdPipelineBarrier != nullptr)
    //     DetourDetach(&(PVOID&) o_vkCmdPipelineBarrier, hkvkCmdPipelineBarrier);

    auto detourResult = DetourTransactionCommit();
    if (detourResult != NO_ERROR)
    {
        LOG_ERROR("Failed to unhook Vulkan, error code: {:X}", detourResult);
    }
    else
    {
        o_QueuePresentKHR = nullptr;
        o_CreateSwapchainKHR = nullptr;
        o_vkCreateDevice = nullptr;
        o_vkDestroyDevice = nullptr;
        o_vkCreateInstance = nullptr;
        o_vkGetInstanceProcAddr = nullptr;
        o_vkGetDeviceProcAddr = nullptr;
        o_vkCreateWin32SurfaceKHR = nullptr;
        // o_vkCmdPipelineBarrier = nullptr;
    }
}
