#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#if __has_include("../OptiScaler/menu/MenuOverlayBackendPolicy.h")
#include "../OptiScaler/menu/MenuOverlayBackendPolicy.h"
#define HAS_OVERLAY_BACKEND_POLICY 1
#else
#define HAS_OVERLAY_BACKEND_POLICY 0
#endif

// Regression checks for sharing the single process-wide ImGui renderer backend between MenuOverlayDx and
// MenuOverlayVk on Proton/vkd3d-proton (docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md).
//
// Build: g++ -std=c++20 -Wall -Wextra -o /tmp/menu_overlay_backend_unit tests/menu_overlay_backend_unit.cpp
//        /tmp/menu_overlay_backend_unit

namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failures = 0;

static void Check(bool condition, const char* name)
{
    ++g_checks;
    if (condition)
        std::printf("PASS: %s\n", name);
    else
    {
        ++g_failures;
        std::printf("FAIL: %s\n", name);
    }
}

static fs::path FindRepoRoot()
{
    fs::path here = fs::path(__FILE__);
    if (here.is_relative())
        here = fs::absolute(here);

    for (fs::path dir = here.parent_path(); !dir.empty(); dir = dir.parent_path())
    {
        if (fs::exists(dir / "OptiScaler" / "menu" / "menu_overlay_dx.cpp"))
            return dir;
        if (dir == dir.parent_path())
            break;
    }
    return fs::current_path();
}

static std::string ReadSource(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream stream;
    stream << in.rdbuf();
    return stream.str();
}

static std::string Normalize(const std::string& input)
{
    std::string out;
    out.reserve(input.size());
    bool pendingSpace = false;
    for (char c : input)
    {
        if (std::isspace(static_cast<unsigned char>(c)))
        {
            if (!out.empty())
                pendingSpace = true;
            continue;
        }
        if (pendingSpace)
        {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(c);
    }
    return out;
}

static std::string Between(const std::string& text, const std::string& from, const std::string& to)
{
    const auto start = text.find(from);
    if (start == std::string::npos)
        return {};
    const auto end = text.find(to, start + from.size());
    if (end == std::string::npos)
        return {};
    return text.substr(start, end - start);
}

int main()
{
    Check(HAS_OVERLAY_BACKEND_POLICY, "MenuOverlayBackendPolicy.h exists");

#if HAS_OVERLAY_BACKEND_POLICY
    using namespace MenuOverlayBackendPolicy;
    Check(ShouldDeferToVulkanOverlay(true, false, false, 0),
          "DXVK defers DX while the Vulkan overlay may still initialize");
    Check(ShouldDeferToVulkanOverlay(true, false, false, VulkanOverlayFallbackPresents - 1),
          "DXVK still defers just before the bounded fallback");
    Check(!ShouldDeferToVulkanOverlay(true, false, false, VulkanOverlayFallbackPresents),
          "DXVK bounded deferral ends so DX can fall back when Vulkan never initializes");
    Check(ShouldDeferToVulkanOverlay(true, true, false, VulkanOverlayFallbackPresents),
          "active Vulkan overlay suppresses DX beyond the deferral bound");
    Check(!ShouldDeferToVulkanOverlay(true, false, true, 0), "failed Vulkan overlay allows immediate DX fallback");
    Check(!ShouldDeferToVulkanOverlay(false, false, false, 0), "DX overlay stays active off DXVK when Vulkan is idle");
    Check(ShouldDeferToVulkanOverlay(false, true, false, 0), "active Vulkan overlay suppresses DX even off DXVK");
    Check(ShouldDeferToVulkanOverlay(false, true, true, VulkanOverlayFallbackPresents),
          "active Vulkan ownership takes precedence over a stale failure flag");
    Check(!ShouldDeferToVulkanOverlay(true, false, false, 0, VulkanOverlayFallbackPresents, true),
          "an already active DX backend never defers again after the fallback timeout");

    Check(IsVulkanImGuiBackend("imgui_impl_vulkan"), "Vulkan backend name is recognized");
    Check(!IsVulkanImGuiBackend("imgui_impl_dx12"), "DX12 backend is not mistaken for Vulkan");
    Check(!IsVulkanImGuiBackend("imgui_impl_dx11"), "DX11 backend is not mistaken for Vulkan");
    Check(!IsVulkanImGuiBackend(""), "empty backend name is not Vulkan");
    Check(IsDx11ImGuiBackend("imgui_impl_dx11"), "DX11 backend name is recognized");
    Check(IsDx12ImGuiBackend("imgui_impl_dx12"), "DX12 backend name is recognized");
    Check(IsDxImGuiBackend("imgui_impl_dx11") && IsDxImGuiBackend("imgui_impl_dx12"),
          "both DX backend names count as DX");
    Check(!IsDxImGuiBackend("imgui_impl_vulkan"), "Vulkan is not a DX backend");
    Check(!IsForeignDxImGuiBackend(false, ""), "no BackendRendererUserData or name is never foreign");
    Check(IsForeignDxImGuiBackend(false, "imgui_impl_vulkan"),
          "Vulkan backend name without data is still foreign after partial teardown");
    Check(IsForeignDxImGuiBackend(true, "imgui_impl_vulkan"), "active Vulkan backend is foreign to the DX overlay");
    Check(IsForeignDxImGuiBackend(true, "imgui_impl_unknown"), "unknown active backend is foreign to the DX overlay");
    Check(IsForeignDxImGuiBackend(true, ""), "unnamed active backend is foreign to the DX overlay");
    Check(!IsForeignDxImGuiBackend(true, "imgui_impl_dx12"), "active DX12 backend is not foreign to the DX overlay");
    Check(!IsForeignDxImGuiBackend(true, "imgui_impl_dx11"), "active DX11 backend is not foreign to the DX overlay");
    Check(!IsForeignDx11ImGuiBackend(true, "imgui_impl_dx11"), "DX11 accepts its own backend");
    Check(IsForeignDx11ImGuiBackend(true, "imgui_impl_dx12"), "DX11 rejects a DX12 backend");
    Check(IsForeignDx11ImGuiBackend(true, "imgui_impl_vulkan"), "DX11 rejects a Vulkan backend");
    Check(!IsForeignDx12ImGuiBackend(true, "imgui_impl_dx12"), "DX12 accepts its own backend");
    Check(IsForeignDx12ImGuiBackend(true, "imgui_impl_dx11"), "DX12 rejects a DX11 backend");
    Check(IsForeignDx12ImGuiBackend(true, "imgui_impl_vulkan"), "DX12 rejects a Vulkan backend");
#endif

    const fs::path root = FindRepoRoot();
    const std::string dxSrc = ReadSource(root / "OptiScaler" / "menu" / "menu_overlay_dx.cpp");
    const std::string vkSrc = ReadSource(root / "OptiScaler" / "menu" / "menu_overlay_vk.cpp");

    Check(!dxSrc.empty(), "read menu_overlay_dx.cpp");
    Check(!vkSrc.empty(), "read menu_overlay_vk.cpp");

    const std::string dxNorm = Normalize(dxSrc);
    Check(dxNorm.find("#include \"MenuOverlayBackendPolicy.h\"") != std::string::npos,
          "menu_overlay_dx.cpp includes MenuOverlayBackendPolicy.h");
    Check(dxNorm.find("MenuOverlayBackendPolicy::ShouldDeferToVulkanOverlay(") != std::string::npos &&
              dxNorm.find("IdentifyGpu::getPrimaryGpu().usesDxvk") != std::string::npos &&
              dxNorm.find("state.menuOverlayIsVulkan") != std::string::npos &&
              dxNorm.find("state.menuOverlayVulkanFailed") != std::string::npos,
          "MenuOverlayDx::Present consults the Vulkan overlay deferral/fallback policy");

    const std::string dxPresent =
        Between(dxSrc, "void MenuOverlayDx::Present(", "void MenuOverlayDx::ApplyThemeStyle()");
    const auto dxForeign = dxPresent.find("HasForeignImGuiBackendForDx()");
    const auto dxPolicy = dxPresent.find("MenuOverlayBackendPolicy::ShouldDeferToVulkanOverlay(");
    const auto dxClaim = dxPresent.find("if (!ClaimMenuWindow(hWnd))");
    const auto dxRender = dxPresent.find("RenderImGui_DX12(pSwapChain);");
    Check(dxForeign != std::string::npos && dxClaim != std::string::npos && dxRender != std::string::npos &&
              dxForeign < dxClaim && dxForeign < dxRender,
          "MenuOverlayDx::Present skips DX backend init/render on an active foreign/Vulkan ImGui backend");
    Check(dxPolicy != std::string::npos && dxClaim != std::string::npos && dxPolicy < dxClaim,
          "MenuOverlayDx::Present applies the bounded Vulkan deferral before claiming/capturing DX");
    Check(dxPresent.find("const bool dxBackendActive = IsDxImGuiBackendActive();") != std::string::npos &&
              dxPresent.find("dxBackendActive))") != std::string::npos,
          "MenuOverlayDx::Present passes active-DX ownership to the deferral policy so fallback does not flicker");
    Check(dxNorm.find("MenuOverlayBackendPolicy::IsForeignDxImGuiBackend(") != std::string::npos &&
              dxNorm.find("MenuOverlayBackendPolicy::IsForeignDx11ImGuiBackend(") != std::string::npos &&
              dxNorm.find("MenuOverlayBackendPolicy::IsForeignDx12ImGuiBackend(") != std::string::npos,
          "MenuOverlayDx checks ImGui backend ownership by BackendRendererName");
    Check(dxNorm.find("IsDx12ImGuiBackendActive()") != std::string::npos,
          "DX12 cleanup only shuts down a DX12-owned ImGui backend");

    const std::string dx11Render = Between(dxSrc, "static void RenderImGui_DX11(", "static void RenderImGui_DX12(");
    const auto dx11Foreign = dx11Render.find("HasForeignImGuiBackendForDx11()");
    const auto dx11NewFrame = dx11Render.find("ImGui_ImplDX11_NewFrame();");
    Check(dx11Foreign != std::string::npos && dx11NewFrame != std::string::npos && dx11Foreign < dx11NewFrame,
          "RenderImGui_DX11 skips before using a Vulkan/foreign ImGui backend");

    const std::string dx12Render =
        Between(dxSrc, "static void RenderImGui_DX12(", "ID3D12GraphicsCommandList* MenuOverlayDx::MenuCommandList()");
    const auto dx12Foreign = dx12Render.find("HasForeignImGuiBackendForDx12()");
    const auto dx12NewFrame = dx12Render.find("ImGui_ImplDX12_NewFrame();");
    Check(dx12Foreign != std::string::npos && dx12NewFrame != std::string::npos && dx12Foreign < dx12NewFrame,
          "RenderImGui_DX12 skips before using a Vulkan/foreign ImGui backend");

    const std::string vkNorm = Normalize(vkSrc);
    Check(vkNorm.find("#include \"MenuOverlayBackendPolicy.h\"") != std::string::npos,
          "menu_overlay_vk.cpp includes MenuOverlayBackendPolicy.h");
    Check(vkNorm.find("MenuOverlayBackendPolicy::IsVulkanImGuiBackend(io.BackendRendererName)") != std::string::npos,
          "Vulkan overlay recognizes its own ImGui backend by name");
    Check(vkNorm.find("if (IsVulkanImGuiBackendActive()) ImGui_ImplVulkan_Shutdown(false);") != std::string::npos,
          "Vulkan overlay only shuts down a Vulkan-owned ImGui backend");
    Check(vkNorm.find("if (ImGui::GetIO().BackendRendererUserData != nullptr) ImGui_ImplVulkan_Shutdown(false);") ==
              std::string::npos,
          "Vulkan overlay never shuts down another renderer backend");

    const std::string vkActive =
        Between(vkSrc, "static bool IsVulkanImGuiBackendActive()", "static bool HasForeignImGuiBackend()");
    Check(!vkActive.empty() && vkActive.find("ImGui::GetCurrentContext() == nullptr") != std::string::npos &&
              vkActive.find("ImGui::GetIO()") != std::string::npos &&
              vkActive.find("GetCurrentContext") < vkActive.find("GetIO()"),
          "IsVulkanImGuiBackendActive checks for an ImGui context before GetIO");

    const std::string vkForeign =
        Between(vkSrc, "static bool HasForeignImGuiBackend()", "static const char* ActiveImGuiBackendName()");
    Check(!vkForeign.empty() && vkForeign.find("ImGui::GetCurrentContext() == nullptr") != std::string::npos &&
              vkForeign.find("ImGui::GetIO()") != std::string::npos &&
              vkForeign.find("GetCurrentContext") < vkForeign.find("GetIO()"),
          "HasForeignImGuiBackend checks for an ImGui context before GetIO");

    const std::string vkBackendName =
        Between(vkSrc, "static const char* ActiveImGuiBackendName()", "// One lock for all Vulkan overlay state");
    Check(!vkBackendName.empty() && vkBackendName.find("ImGui::GetCurrentContext() == nullptr") != std::string::npos &&
              vkBackendName.find("ImGui::GetIO()") != std::string::npos &&
              vkBackendName.find("GetCurrentContext") < vkBackendName.find("GetIO()"),
          "ActiveImGuiBackendName checks for an ImGui context before GetIO");

    const std::string vkCreate =
        Between(vkSrc, "static void CreateVulkanObjects(", "void MenuOverlayVk::DestroyVulkanObjects");
    const auto vkGuard = vkCreate.find("if (HasForeignImGuiBackend())");
    const auto vkInit = vkCreate.find("ImGui_ImplVulkan_Init(&_ImVulkan_Info)");
    Check(vkGuard != std::string::npos && vkInit != std::string::npos && vkGuard < vkInit,
          "CreateVulkanObjects refuses to replace a non-Vulkan ImGui backend");
    Check(vkCreate.find("ImGui_ImplVulkan_Shutdown") == std::string::npos,
          "CreateVulkanObjects does not double-shutdown the Vulkan ImGui backend");
    Check(vkCreate.find("InitFailureGuard") != std::string::npos &&
              vkCreate.find("State::Instance().menuOverlayVulkanFailed = true;") != std::string::npos &&
              vkCreate.find("State::Instance().menuOverlayVulkanFailed = false;") != std::string::npos,
          "CreateVulkanObjects sets and clears the Vulkan failure flag");

    const std::string vkDestroy =
        Between(vkSrc, "void MenuOverlayVk::DestroyVulkanObjects(", "namespace MenuOverlayVk\n{");
    const auto destroyLock = vkDestroy.find("std::lock_guard<std::recursive_mutex> lock(_vkObjectsMutex);");
    const auto destroyWait = vkDestroy.find("if (_ImVulkan_Info.Device != VK_NULL_HANDLE)");
    const auto destroyIdle = vkDestroy.find("vkDeviceWaitIdle(_ImVulkan_Info.Device);");
    const auto destroyShutdownGuard = vkDestroy.find("if (IsVulkanImGuiBackendActive())");
    const auto destroyShutdown = vkDestroy.find("ImGui_ImplVulkan_Shutdown(false);");
    const auto destroyClearFlag = vkDestroy.find("State::Instance().menuOverlayIsVulkan = false;");
    Check(destroyLock != std::string::npos && destroyWait != std::string::npos && destroyIdle != std::string::npos &&
              destroyShutdownGuard != std::string::npos && destroyShutdown != std::string::npos &&
              destroyClearFlag != std::string::npos && destroyLock < destroyWait && destroyWait < destroyIdle &&
              destroyIdle < destroyShutdownGuard && destroyShutdownGuard < destroyShutdown &&
              destroyShutdown < destroyClearFlag,
          "DestroyVulkanObjects waits for the device idle under the overlay lock before shutting down the Vulkan "
          "ImGui backend and clearing menuOverlayIsVulkan");
    Check(vkDestroy.find("_vulkanObjectsCreated = false;") != std::string::npos,
          "DestroyVulkanObjects clears stale _vulkanObjectsCreated state");

    const std::string vkSwapchain = Between(vkSrc, "void MenuOverlayVk::CreateSwapchain(", "\n}\n");
    const auto swapGuard = vkSwapchain.find("if (HasForeignImGuiBackend())");
    const auto swapCreate =
        vkSwapchain.find("CreateVulkanObjects(device, pd, instance, hwnd, pCreateInfo, pSwapchain);");
    Check(swapGuard != std::string::npos && swapCreate != std::string::npos && swapGuard < swapCreate,
          "CreateSwapchain refuses to replace a non-Vulkan ImGui backend");
    Check(vkSwapchain.find("State::Instance().menuOverlayVulkanFailed = true;") != std::string::npos,
          "CreateSwapchain marks Vulkan unavailable when a foreign backend owns ImGui");
    const auto swapIdle = vkSwapchain.find("vkDeviceWaitIdle(_ImVulkan_Info.Device);");
    const auto swapShutdown = vkSwapchain.find("ImGui_ImplVulkan_Shutdown(false);");
    Check(swapIdle != std::string::npos && swapShutdown != std::string::npos && swapIdle < swapShutdown,
          "CreateSwapchain waits for the device idle before shutting down the Vulkan ImGui backend on handle change");
    Check(vkSwapchain.find("ImGui::GetIO()") == std::string::npos,
          "CreateSwapchain never calls GetIO before the overlay initializes its ImGui context");

    const std::string vkDestroyHooks =
        Between(vkSrc, "void OnSwapchainDestroyed(VkDevice device", "} // namespace MenuOverlayVk");
    Check(!vkDestroyHooks.empty() && vkDestroyHooks.find("swapchain != _vkSwapchain") != std::string::npos &&
              vkDestroyHooks.find("device != _vkDevice") != std::string::npos &&
              vkDestroyHooks.find("DestroyVulkanObjects(false);") != std::string::npos,
          "destroy hooks release the overlay and clear the stale Vulkan flag on owner teardown");

    std::printf("menu_overlay_backend_unit: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
