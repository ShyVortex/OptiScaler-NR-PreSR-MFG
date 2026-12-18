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
    Check(!UseVulkanOverlay(false, false), "DX overlay stays active when Vulkan overlay is not owning the menu");
    Check(UseVulkanOverlay(true, false), "DXVK uses the Vulkan overlay");
    Check(UseVulkanOverlay(false, true), "Vulkan overlay ownership suppresses the DX overlay");
    Check(UseVulkanOverlay(true, true), "both conditions suppress the DX overlay");
    Check(IsVulkanImGuiBackend("imgui_impl_vulkan"), "Vulkan backend name is recognized");
    Check(!IsVulkanImGuiBackend("imgui_impl_dx12"), "DX12 backend is not mistaken for Vulkan");
    Check(!IsVulkanImGuiBackend("imgui_impl_dx11"), "DX11 backend is not mistaken for Vulkan");
    Check(!IsVulkanImGuiBackend(""), "empty backend name is not Vulkan");
#endif

    const fs::path root = FindRepoRoot();
    const std::string dxSrc = ReadSource(root / "OptiScaler" / "menu" / "menu_overlay_dx.cpp");
    const std::string vkSrc = ReadSource(root / "OptiScaler" / "menu" / "menu_overlay_vk.cpp");

    Check(!dxSrc.empty(), "read menu_overlay_dx.cpp");
    Check(!vkSrc.empty(), "read menu_overlay_vk.cpp");

    const std::string dxNorm = Normalize(dxSrc);
    Check(dxNorm.find("#include \"MenuOverlayBackendPolicy.h\"") != std::string::npos,
          "menu_overlay_dx.cpp includes MenuOverlayBackendPolicy.h");
    Check(dxNorm.find("MenuOverlayBackendPolicy::UseVulkanOverlay(") != std::string::npos &&
              dxNorm.find("IdentifyGpu::getPrimaryGpu().usesDxvk") != std::string::npos &&
              dxNorm.find("State::Instance().menuOverlayIsVulkan") != std::string::npos,
          "MenuOverlayDx::Present consults the Vulkan overlay ownership policy");

    const std::string dxPresent =
        Between(dxSrc, "void MenuOverlayDx::Present(", "void MenuOverlayDx::ApplyThemeStyle()");
    const auto dxGuard = dxPresent.find("MenuOverlayBackendPolicy::UseVulkanOverlay(");
    const auto dxClaim = dxPresent.find("if (!ClaimMenuWindow(hWnd))");
    const auto dxRender = dxPresent.find("RenderImGui_DX12(pSwapChain);");
    Check(dxGuard != std::string::npos && dxClaim != std::string::npos && dxRender != std::string::npos &&
              dxGuard < dxClaim && dxGuard < dxRender,
          "MenuOverlayDx::Present skips DX backend init/render when Vulkan owns the overlay");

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
    Check(vkCreate.find("else if (HasForeignImGuiBackend())") != std::string::npos,
          "CreateVulkanObjects logs a foreign backend only after an ImGui context exists");

    const std::string vkSwapchain = Between(vkSrc, "void MenuOverlayVk::CreateSwapchain(", "\n}\n");
    const auto swapGuard = vkSwapchain.find("if (HasForeignImGuiBackend())");
    const auto swapCreate =
        vkSwapchain.find("CreateVulkanObjects(device, pd, instance, hwnd, pCreateInfo, pSwapchain);");
    Check(swapGuard != std::string::npos && swapCreate != std::string::npos && swapGuard < swapCreate,
          "CreateSwapchain refuses to replace a non-Vulkan ImGui backend");
    Check(vkSwapchain.find("ImGui::GetIO()") == std::string::npos,
          "CreateSwapchain never calls GetIO before the overlay initializes its ImGui context");

    std::printf("menu_overlay_backend_unit: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
