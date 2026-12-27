// A swapchain resize waits only for NR's own finished-picture composition, never for the game to reset its command
// list (fork issue 73: Zenless Zone Zero went black when DLSS-G resized the swapchain).
// Build and run from the repo root: g++ -std=c++20 tests/nr_finished_resize_unit.cpp && ./a.out
#include "../OptiScaler/dlssnr/DlssNr_ResizeWaitPolicy.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#ifndef SOURCE_DIR
#define SOURCE_DIR "."
#endif

using namespace DlssNr::ResizeWait;

static int failures = 0;

static void Check(bool ok, const char* name)
{
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", name);
    failures += ok ? 0 : 1;
}

static std::string Read(const char* path)
{
    std::ifstream file(std::string(SOURCE_DIR) + "/" + path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// The brace-balanced body of the function whose definition starts with `signature`.
static std::string Body(const std::string& text, const std::string& signature)
{
    const auto start = text.find(signature);
    if (start == std::string::npos)
        return {};
    const auto open = text.find('{', start);
    int depth = 0;
    for (auto at = open; at < text.size(); ++at)
    {
        depth += text[at] == '{' ? 1 : text[at] == '}' ? -1 : 0;
        if (depth == 0)
            return text.substr(open, at - open + 1);
    }
    return {};
}

static bool Has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

int main()
{
    std::printf("NR finished-picture resize unit tests\n");

    Check(For(0, 0, 0) == Action::None, "1. unused slot: nothing to wait for");
    Check(For(5, 5, 4) == Action::None, "2. captured, producer still running: nothing to wait for");
    Check(For(5, 4, 4) == Action::None, "3. discarded capture: nothing to wait for");
    Check(For(5, 5, UINT64_MAX) == Action::None, "4. not composed: the fence is not consulted");
    Check(For(5, 6, 5) == Action::WaitForFence, "5. composition still running: wait");
    Check(For(5, 6, 6) == Action::None, "6. composition finished: proceed");
    Check(For(5, 9, 8) == Action::WaitForFence, "7. held picture composed again: wait for the last one");
    Check(For(5, 6, UINT64_MAX) == Action::DeviceRemoved, "8. device removed: never counts as finished");

    const auto queue = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_FinishedQueue.cpp");
    const auto wait = Body(queue, "auto DlssNr_Dx12::State::WaitForFinishedPicture() -> bool");
    Check(Has(wait, "ResizeWait::For(") && !Has(wait, "producerLifetime") && !Has(wait, "late.Finished(") &&
              !Has(wait, "pendingSubmissions"),
          "9. the wait does not depend on the game's recordings");
    Check(Has(wait, "late.Cancel()") && Has(wait, "late.dx11.Drain()"), "10. the wait still cancels and drains D3D11");

    const auto late = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Late.cpp");
    const auto finished = Body(late, "auto DlssNr_Dx12::State::LateContext::Finished(Slot& slot) -> bool");
    Check(Has(finished, "slot.producerLifetime.Idle()"), "11. slot reuse and composition still need it closed");

    const auto owner = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12.cpp");
    Check(Has(Body(owner, "bool DlssNr_Dx12::ReadyToDestroy()"), "slot.producerLifetime.Idle()") &&
              Has(Body(owner, "DlssNr_Dx12::~DlssNr_Dx12()"), "!finished || !ReadyToDestroy()"),
          "12. teardown still needs it closed");

    // Composition must execute and signal under the state mutex, or the wait could miss it.
    const auto apply = Body(owner, "void DlssNr_Dx12::ApplyFinished(");
    const auto apply11 = Body(queue, "auto DlssNr_Dx12::State::ApplyToFinishedPictureDx11(");
    Check(Has(apply, "lock(_state->mutex)") && Has(apply11, "lock(mutex)"),
          "13. both composition entry points hold the state mutex");

    std::printf("%s\n", failures ? "FAILED" : "ALL PASS");
    return failures ? 1 : 0;
}
