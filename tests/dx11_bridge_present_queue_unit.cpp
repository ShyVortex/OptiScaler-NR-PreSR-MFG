#include "../OptiScaler/with_dx12/Dx11wDx12Policy.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// D3D11-on-D3D12 bridge (Dx11wDx12SC / IFeature_Dx11wDx12), ported from upstream wilsjo2 44b6e5e5 (bridge part) and
// 13328dc8 (FG-DX11WDX12-PRESENT-QUEUE-DEVICE-REMOVED.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/dx11_bridge_present_queue_unit tests/dx11_bridge_present_queue_unit.cpp
//   /tmp/dx11_bridge_present_queue_unit
//
// Validates:
// 1. PresentQueue: the FG queue only for a real FG presenter with an FG feature; the bridge's queue otherwise.
// 2. FenceReportsDeviceRemoved: only UINT64_MAX.
// 3. Dx11wDx12SC::Present picks the queue once, before the interop wait, and uses it for the wait and for
//    finished-picture NR; no _fg->GetCommandQueue() dereference without a null check is left.
// 4. Both allocator waits (copy allocator, upscaler allocator) check device removal before reuse and after the wait.

static int g_failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL %s:%d %s\n", __FILE__, __LINE__, #cond);                                               \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Text between from and to; empty when either is missing, so a missing marker fails the checks instead of throwing.
static std::string Slice(const std::string& text, size_t from, size_t to)
{
    if (from == std::string::npos || from >= text.size())
        return {};
    return text.substr(from, to == std::string::npos || to < from ? std::string::npos : to - from);
}

static size_t Count(const std::string& text, const std::string& what)
{
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++n;
    return n;
}

struct Queue
{
    int id;
};

static void Test1_PresentQueue()
{
    Queue fg { 1 };
    Queue bridge { 2 };

    CHECK(Dx11wDx12Policy::PresentQueue(true, &fg, &bridge) == &fg);
    // Plain D3D12 swapchain (FG swapchain creation failed) or an FG feature that is not presenting.
    CHECK(Dx11wDx12Policy::PresentQueue(false, &fg, &bridge) == &bridge);
    // No FG feature at all: the old code returned DXGI_ERROR_DEVICE_REMOVED here on every Present.
    CHECK(Dx11wDx12Policy::PresentQueue(false, (Queue*) nullptr, &bridge) == &bridge);
    CHECK(Dx11wDx12Policy::PresentQueue(true, (Queue*) nullptr, &bridge) == &bridge);
    std::printf("Test 1 done\n");
}

static void Test2_DeviceRemoved()
{
    static_assert(Dx11wDx12Policy::FenceReportsDeviceRemoved(UINT64_MAX));
    CHECK(Dx11wDx12Policy::FenceReportsDeviceRemoved(UINT64_MAX));
    CHECK(!Dx11wDx12Policy::FenceReportsDeviceRemoved(0));
    CHECK(!Dx11wDx12Policy::FenceReportsDeviceRemoved(UINT64_MAX - 1));
    std::printf("Test 2 done\n");
}

static void Test3_PresentWiring()
{
    const std::string sc = ReadSource("OptiScaler/with_dx12/dx11_with_dx12_sc.cpp");
    const std::string header = ReadSource("OptiScaler/with_dx12/dx11_with_dx12_sc.h");
    CHECK(!sc.empty() && !header.empty());

    const size_t present = sc.find("HRESULT STDMETHODCALLTYPE Dx11wDx12SC::Present(");
    CHECK(present != std::string::npos);
    const size_t end = sc.find("auto result = _fgSwapChain->Present(SyncInterval, Flags);", present);
    CHECK(end != std::string::npos);
    const std::string body = Slice(sc, present, end);

    const size_t choose = body.find("Dx11wDx12Policy::PresentQueue(");
    const size_t wait = body.find("_WaitForInteropCopyOnPresentQueue(presentQueue)");
    const size_t nr = body.find("DlssNr::ApplyToFinishedPicture(_fgSwapChain, presentQueue);");
    CHECK(choose != std::string::npos && wait != std::string::npos && nr != std::string::npos);
    CHECK(choose < wait && wait < nr);
    CHECK(body.find("_fg != nullptr ? _fg->GetCommandQueue()") != std::string::npos);
    CHECK(Count(body, "_fg->GetCommandQueue()") == 1);

    // The overlay decision still uses the same presenter test.
    CHECK(body.find("if (!fgHookedPresenter)") != std::string::npos);

    CHECK(header.find("bool _WaitForInteropCopyOnPresentQueue(ID3D12CommandQueue* presentQueue);") !=
          std::string::npos);
    const size_t helper =
        sc.find("bool Dx11wDx12SC::_WaitForInteropCopyOnPresentQueue(ID3D12CommandQueue* presentQueue)");
    CHECK(helper != std::string::npos);
    const std::string helperBody = Slice(sc, helper, helper == std::string::npos ? helper : helper + 500);
    CHECK(helperBody.find("presentQueue->Wait(_copyFence, _lastInteropCopyFenceValue)") != std::string::npos);
    CHECK(helperBody.find("_fg") == std::string::npos);
    std::printf("Test 3 done\n");
}

static void Test4_AllocatorWaits()
{
    const std::string sc = ReadSource("OptiScaler/with_dx12/dx11_with_dx12_sc.cpp");
    const size_t copy = sc.find("bool Dx11wDx12SC::_WaitForCopyAllocator(UINT slot)");
    CHECK(copy != std::string::npos);
    const std::string copyBody = Slice(sc, copy, copy == std::string::npos ? copy : sc.find("\n}\n", copy));
    CHECK(Count(copyBody, "Dx11wDx12Policy::FenceReportsDeviceRemoved(") == 2);
    const size_t removedFirst = copyBody.find("FenceReportsDeviceRemoved(completedValue)");
    const size_t earlyReturn = copyBody.find("if (fenceValue == 0 || completedValue >= fenceValue)");
    CHECK(removedFirst != std::string::npos && earlyReturn != std::string::npos && removedFirst < earlyReturn);

    const std::string feature = ReadSource("OptiScaler/upscalers/IFeature_Dx11wDx12.cpp");
    CHECK(!feature.empty());
    CHECK(Count(feature, "Dx11wDx12Policy::FenceReportsDeviceRemoved(") == 2);
    const size_t removed = feature.find("device removed before reusing upscaler allocator");
    const size_t reset = feature.find("result = Dx12CommandAllocator[frame]->Reset();");
    CHECK(removed != std::string::npos && reset != std::string::npos && removed < reset);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_PresentQueue();
    Test2_DeviceRemoved();
    Test3_PresentWiring();
    Test4_AllocatorWaits();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
