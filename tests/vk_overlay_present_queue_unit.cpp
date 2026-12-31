#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "../OptiScaler/menu/MenuOverlayVkPolicy.h"

// Vulkan menu overlay: submit queue (FG-LINUX-VK-OVERLAY-PRESENT-QUEUE.md, ShyVortex/DLSS-Unlocked#77).
//
// The overlay always submitted on graphics family 0 / queue 0, whatever queue the present came in on. vkd3d-proton
// drives each VkQueue from its own thread and holds only the present queue's lock during vkQueuePresentKHR, so a submit
// to queue 0 raced with vkd3d-proton (Witcher 3 + DLSS-G: Xid 69 + Xid 32, device lost at startup).
//
// 1. SubmitQueueFor: same queue -> Overlay; same family -> Present; other or unknown family -> Skip; null -> Skip.
// 2. WaitSemaphoreCountSupported: 0..8.
// 3. QueueFamilyTable: record / find, unknown queue, null queue ignored, overwrite, concurrent use.
// 4. Production wiring: hkvkCreateDevice records the queues; QueuePresent submits only on the chosen queue and fills
//    a stage for every wait semaphore. Run from the repository root.

using namespace MenuOverlayVkPolicy;

using Q = uint64_t;

static int g_checks = 0;
#define CHECK(x)                                                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        assert(x);                                                                                                     \
        ++g_checks;                                                                                                    \
    } while (0)

static void TestSubmitQueueFor()
{
    const Q overlay = 0x100;
    const uint32_t family = 0;

    CHECK(SubmitQueueFor<Q>(overlay, std::nullopt, overlay, family) == SubmitQueue::Overlay);
    CHECK(SubmitQueueFor<Q>(overlay, 0u, overlay, family) == SubmitQueue::Overlay);
    CHECK(SubmitQueueFor<Q>(0x200, 0u, overlay, family) == SubmitQueue::Present);
    CHECK(SubmitQueueFor<Q>(0x200, 2u, overlay, family) == SubmitQueue::Skip);
    CHECK(SubmitQueueFor<Q>(0x200, std::nullopt, overlay, family) == SubmitQueue::Skip);
    CHECK(SubmitQueueFor<Q>(0, 0u, overlay, family) == SubmitQueue::Skip);
    // Never the overlay's queue for a present on another queue, whatever the family.
    for (uint32_t f = 0; f < 4; ++f)
        CHECK(SubmitQueueFor<Q>(0x300, f, overlay, family) != SubmitQueue::Overlay);
    std::puts("PASS 1: SubmitQueueFor");
}

static void TestWaitCount()
{
    CHECK(WaitSemaphoreCountSupported(0));
    CHECK(WaitSemaphoreCountSupported(1));
    CHECK(WaitSemaphoreCountSupported(MaxWaitSemaphores));
    CHECK(!WaitSemaphoreCountSupported(MaxWaitSemaphores + 1));
    std::puts("PASS 2: WaitSemaphoreCountSupported");
}

static void TestTable()
{
    QueueFamilyTable<Q> table;
    CHECK(!table.Find(0x10).has_value());
    table.Record(0x10, 0);
    table.Record(0x20, 2);
    table.Record(0, 5);
    CHECK(table.Find(0x10) == std::optional<uint32_t>(0u));
    CHECK(table.Find(0x20) == std::optional<uint32_t>(2u));
    CHECK(!table.Find(0).has_value());
    table.Record(0x20, 1);
    CHECK(table.Find(0x20) == std::optional<uint32_t>(1u));

    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back(
            [&table, t]
            {
                for (Q i = 1; i <= 1000; ++i)
                {
                    table.Record(i * 16 + t, static_cast<uint32_t>(t));
                    (void) table.Find(i * 16);
                }
            });
    for (auto& th : threads)
        th.join();
    for (int t = 0; t < 4; ++t)
        CHECK(table.Find(1000 * 16 + t) == std::optional<uint32_t>(static_cast<uint32_t>(t)));
    std::puts("PASS 3: QueueFamilyTable");
}

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s (run from the repository root)\n", path);
        std::exit(1);
    }

    std::stringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

static bool Has(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

static void TestWiring()
{
    const auto overlay = ReadFile("OptiScaler/menu/menu_overlay_vk.cpp");
    const auto hooks = ReadFile("OptiScaler/hooks/Vulkan_Hooks.cpp");

    CHECK(Has(hooks, "MenuOverlayVk::RecordDeviceQueues(*pDevice, &localCreteInfo);"));
    CHECK(Has(overlay, "_queueFamilies.Record(queue, info.queueFamilyIndex);"));
    // vkd3d-proton creates the DX12 FG device while ScopedSkipVulkanHooks is active; its queue families must
    // still be recorded or MenuOverlayVk::QueuePresent skips every DX12 swapchain present.
    const auto overlayGate =
        hooks.find("if (result == VK_SUCCESS && Config::Instance()->OverlayMenu.value_or_default())");
    const auto recordQueues = hooks.find("MenuOverlayVk::RecordDeviceQueues(*pDevice, &localCreteInfo);");
    const auto skipGuard = hooks.find("if (!State::Instance().vulkanSkipHooks)", overlayGate);
    CHECK(overlayGate != std::string::npos && recordQueues != std::string::npos && skipGuard != std::string::npos &&
          recordQueues < skipGuard);

    // Menu/FPS drawing delay on the D3D-swapchain + Vulkan-overlay path must only be armed on the Off -> On
    // transition. DLSSG_Dx12::Dispatch calls applyMenuDlssgInterlock every frame there; resetting the delay
    // every frame hides the FPS overlay forever. Native Vulkan DLSS-G keeps the upstream per-frame arming.
    // The D3D indicator must be persistent: hkvkQueuePresentKHR overwrites swapchainApi with Vulkan for
    // vkd3d-proton, which made the old swapchainApi test false on every game frame.
    const auto streamline = ReadFile("OptiScaler/hooks/Streamline_Hooks.cpp");
    const auto stateHeader = ReadFile("OptiScaler/State.h");
    const auto vulkanHooks = ReadFile("OptiScaler/hooks/Vulkan_Hooks.cpp");
    CHECK(Has(stateHeader, "bool d3dSwapchainPresented = false;"));
    CHECK(Has(vulkanHooks, "if (state.swapchainApi == DX11 || state.swapchainApi == DX12)"));
    CHECK(Has(vulkanHooks, "state.d3dSwapchainPresented = true;"));
    CHECK(Has(streamline, "state.d3dSwapchainPresented = true;"));
    CHECK(Has(streamline, "const bool d3dSwapchainVulkanOverlay = state.menuOverlayIsVulkan && "
                          "state.d3dSwapchainPresented;"));
    CHECK(Has(streamline, "(!d3dSwapchainVulkanOverlay || state.dlssgLastSetMode == sl::DLSSGMode::eOff)"));
    CHECK(!Has(streamline, "state.swapchainApi != API::Vulkan && state.menuOverlayIsVulkan"));
    auto armsDelay = [](bool d3dSwapchainVulkanOverlay, bool potentiallyActive, bool menuVisible, bool lastOff)
    { return potentiallyActive && !menuVisible && (!d3dSwapchainVulkanOverlay || lastOff); };
    CHECK(armsDelay(true, true, false, true));   // D3D + Vulkan overlay: Off -> On arms once
    CHECK(!armsDelay(true, true, false, false)); // D3D + Vulkan overlay: still On does not re-arm every frame
    CHECK(armsDelay(false, true, false, false)); // native Vulkan: keeps upstream per-frame arming
    CHECK(armsDelay(false, true, false, true));
    auto isD3dSwapchainVulkanOverlay = [](bool menuOverlayIsVulkan, bool d3dSwapchainPresented)
    { return menuOverlayIsVulkan && d3dSwapchainPresented; };
    // Even after hkvkQueuePresentKHR sets swapchainApi=Vulkan for vkd3d-proton, the persistent D3D flag keeps
    // the interlock in Off -> On mode.
    CHECK(isD3dSwapchainVulkanOverlay(true, true));
    CHECK(!isD3dSwapchainVulkanOverlay(true, false)); // native Vulkan
    CHECK(!isD3dSwapchainVulkanOverlay(false, true)); // DX fallback, no Vulkan overlay
    CHECK(Has(overlay, "MenuOverlayVkPolicy::SubmitQueueFor(queue, presentFamily, _ImVulkan_Info.Queue"));
    CHECK(Has(overlay, "if (submitChoice == MenuOverlayVkPolicy::SubmitQueue::Skip)"));
    CHECK(Has(overlay, "vkQueueSubmit(submitQueue, 1, &submit_info, fd->Fence)"));
    CHECK(!Has(overlay, "vkQueueSubmit(_ImVulkan_Info.Queue, 1, &submit_info, fd->Fence)"));
    CHECK(Has(overlay, "MenuOverlayVkPolicy::WaitSemaphoreCountSupported(pPresentInfo->waitSemaphoreCount)"));
    CHECK(Has(overlay, "waitStages[i] = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;"));
    CHECK(!Has(overlay, "waitStages[8] = { VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT }"));

    // The decision comes before any ImGui frame or command buffer work.
    const auto decide = overlay.find("MenuOverlayVkPolicy::SubmitQueueFor(");
    const auto newFrame = overlay.find("ImGui_ImplVulkan_NewFrame();");
    CHECK(decide != std::string::npos && newFrame != std::string::npos && decide < newFrame);
    std::puts("PASS 4: production wiring");
}

int main()
{
    TestSubmitQueueFor();
    TestWaitCount();
    TestTable();
    TestWiring();
    std::printf("All vk_overlay_present_queue tests passed (%d checks)\n", g_checks);
    return 0;
}
