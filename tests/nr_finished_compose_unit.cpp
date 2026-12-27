// Finished-picture NR composes every frame when the game's list and the composition share a queue, even while the
// game keeps that list un-reset. Waiting for the reset left NR on about 30 % of the frames (The Last of Us Part II,
// maintainer logs of 2026-12-27), which showed as constant flicker.
// Build and run from the repo root: g++ -std=c++20 tests/nr_finished_compose_unit.cpp && ./a.out
#include "../OptiScaler/dlssnr/DlssNr_FinishedReady.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

#ifndef SOURCE_DIR
#define SOURCE_DIR "."
#endif

using DlssNr::ComposeInputReady;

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

static bool Has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

static std::string Between(const std::string& text, const char* from, const char* to)
{
    const auto start = text.find(from);
    if (start == std::string::npos)
        return {};
    const auto end = text.find(to, start);
    return end == std::string::npos ? std::string() : text.substr(start, end - start);
}

int main()
{
    std::printf("NR finished-picture composition unit tests\n");

    Check(ComposeInputReady(false, true, true), "1. open list, same queue: compose");
    Check(!ComposeInputReady(false, false, true), "2. open list, other queue: skip");
    Check(!ComposeInputReady(false, true, false), "3. slot's own composition still running: skip");
    Check(ComposeInputReady(true, false, true), "4. closed and completed list: compose from any queue");

    const auto compose = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_FinishedCompose.cpp");
    Check(Has(compose, "late.ComposeReady(slot, realQueue)") && Has(compose, "late.ComposeReady(held, realQueue)") &&
              !Has(compose, "late.Finished("),
          "5. live and held composition both use the queue-order rule");
    Check(Has(compose, "FinishedInputReady("), "6. the producer fence check is kept");

    const auto late = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Late.cpp");
    const auto acquire = Between(late, "LateContext::Acquire(", "LateContext::Arm(");
    Check(Has(acquire, "!slot.pending && Finished(slot)") && !Has(acquire, "ComposeReady"),
          "7. slot reuse still needs the closed producer");

    const auto lifetime = Read("OptiScaler/dlssnr/DlssNr_GpuLifetime.cpp");
    const auto query = Between(lifetime, "bool GpuLifetime::OnlySubmittedTo(", "bool GpuLifetime::Idle()");
    Check(Has(query, "!use->pendingSubmissions") && Has(query, "!use->signalFailed") &&
              Has(query, "!use->completions.empty()") && Has(query, "timeline->queue.Get() == queue") &&
              Has(query, "UINT64_MAX"),
          "8. pending, failed, unsubmitted, foreign-queue and removed-device work is not ordered");

    std::printf("%s\n", failures ? "FAILED" : "ALL PASS");
    return failures ? 1 : 0;
}
