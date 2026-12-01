#include "../OptiScaler/dlssnr/DlssNr_MemoryRelease.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

// ShyVortex/OptiScaler-NR-PreSR-MFG#44: with NR turned off, OptiScaler's NR kept its NGX feature and textures, and
// DLSS-G stayed over Streamline's VRAM budget on an 8 GB card. NR's memory is now freed when NR has been off for a
// while and memory is tight.
//
// Validates:
// 1. NR on, or no NR owner: never due, and the off timer resets.
// 2. NR off for less than OffDelayMs: not due (quick hotkey toggling never frees).
// 3. NR off for OffDelayMs or longer: due, then at most once per PollMs.
// 4. Turning NR back on resets the off timer; a new off period waits the full delay again.
// 5. Decide: plenty of headroom and no DLSS-G refusal keeps the memory.
// 6. Decide: headroom below MinHeadroomBytes frees (LowHeadroom); exactly the minimum keeps.
// 7. Decide: a DLSS-G eWarnOutOfVRAM within the window frees, even with plenty of headroom; a stale one does not.
// 8. Decide: an unknown headroom reading never frees on its own; with a recent refusal it does.
// 9. Headroom(): usage at or over budget is 0; a zero budget is unknown.
// 10. NoteOutOfVram / SinceOutOfVram: never reported is empty; a report is measured from its time.
// 11. Both DLSS-G option paths note eWarnOutOfVRAM: OptiScaler's own (CommitDlssgDispatchOptions) and the game's
//     (hkslDLSSGSetOptions, both the pass-through and the copied-options call), and pass the result through.
// 12. The probe reads the adapter's local segment budget through the real dxgi export with spoofing skipped, caches
//     the adapter per LUID, never releases COM objects at shutdown, and returns empty when unknown.
// 13. NR model creation logs the video memory reading before and after, so NR's footprint is measured in game.
// 14. IFeature_Dx12::Evaluate checks the release right after the lazy NR creation and before the input hold, and only
//     when it did not just create the owner.
// 15. The release goes only through RetireNeuralRendering (the GPU-safe retire path), is driven by the tracker with
//     "NR off" = !OwnNrEnabled(), and keeps the memory when the rule says Keep.

using namespace DlssNr::MemoryRelease;

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s (run from the repository root)\n", path);
        std::exit(1);
    }
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

static bool Has(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

static constexpr uint64_t GiB = 1ull << 30;
static constexpr uint64_t MiB = 1ull << 20;

int main()
{
    // 1
    {
        Tracker t;
        assert(!t.Due(false, true, 0));
        assert(!t.Due(true, false, 10000));
        assert(t.OffForMs(10000) == 0);
    }
    // 2, 3
    {
        Tracker t;
        assert(!t.Due(true, true, 1000)); // off starts at 1000
        assert(!t.Due(true, true, 1000 + OffDelayMs - 1));
        assert(t.Due(true, true, 1000 + OffDelayMs));
        assert(!t.Due(true, true, 1000 + OffDelayMs + PollMs - 1));
        assert(t.Due(true, true, 1000 + OffDelayMs + PollMs));
        assert(t.OffForMs(1000 + OffDelayMs + PollMs) == OffDelayMs + PollMs);
    }
    // 4
    {
        Tracker t;
        assert(!t.Due(true, true, 0));
        assert(!t.Due(true, true, 2500));
        assert(!t.Due(false, true, 2600)); // back on before the delay
        assert(!t.Due(true, true, 2700));  // new off period starts here
        assert(!t.Due(true, true, 2700 + OffDelayMs - 1));
        assert(t.Due(true, true, 2700 + OffDelayMs));
    }
    // 5
    static_assert(Decide(4 * GiB, std::nullopt) == Reason::Keep);
    // 6
    static_assert(Decide(512 * MiB, std::nullopt) == Reason::LowHeadroom);
    static_assert(Decide(MinHeadroomBytes - 1, std::nullopt) == Reason::LowHeadroom);
    static_assert(Decide(MinHeadroomBytes, std::nullopt) == Reason::Keep);
    // 7
    static_assert(Decide(4 * GiB, 0) == Reason::DlssgOutOfVram);
    static_assert(Decide(4 * GiB, OutOfVramWindowMs) == Reason::DlssgOutOfVram);
    static_assert(Decide(4 * GiB, OutOfVramWindowMs + 1) == Reason::Keep);
    // 8
    static_assert(Decide(std::nullopt, std::nullopt) == Reason::Keep);
    static_assert(Decide(std::nullopt, 500) == Reason::DlssgOutOfVram);
    // 9: the #44 numbers, 7.13 GB budget with 7.42 GB in use, and with 6.15 GB in use
    static_assert(Headroom(7133 * MiB, 7598 * MiB) == 0);
    static_assert(Headroom(7133 * MiB, 7133 * MiB) == 0);
    static_assert(Headroom(7133 * MiB, 6298 * MiB) == 835 * MiB);
    static_assert(!Headroom(0, 100).has_value());
    static_assert(Decide(Headroom(7133 * MiB, 6298 * MiB), std::nullopt) == Reason::LowHeadroom);
    // 10
    {
        lastOutOfVramMs.store(0);
        assert(!SinceOutOfVram(5000).has_value());
        NoteOutOfVram(5000);
        assert(SinceOutOfVram(5000) == 0u);
        assert(SinceOutOfVram(5000 + OutOfVramWindowMs) == OutOfVramWindowMs);
        assert(!SinceOutOfVram(4000).has_value());
        NoteOutOfVram(0); // a tick count of 0 still counts as reported
        assert(SinceOutOfVram(10).has_value());
    }
    assert(Describe(Reason::LowHeadroom)[0] != '\0' && Describe(Reason::DlssgOutOfVram)[0] != '\0');

    // 11
    {
        const auto dlssg = ReadFile("OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp");
        const auto commit = dlssg.substr(dlssg.find("static bool CommitDlssgDispatchOptions"));
        assert(commit.find("eWarnOutOfVRAM") < commit.find("return false;"));
        assert(Has(commit, "DlssNr::MemoryRelease::NoteOutOfVram(DlssNr::VideoMemory::NowMs())"));

        const auto sl = ReadFile("OptiScaler/hooks/Streamline_Hooks.cpp");
        assert(Has(sl, "static sl::Result NoteDlssgOptionsResult(sl::Result result)"));
        assert(Has(sl, "NoteDlssgOptionsResult(o_slDLSSGSetOptions(viewport, options))"));
        assert(Has(sl, "NoteDlssgOptionsResult(o_slDLSSGSetOptions(viewport, newOptions))"));
        const auto note = sl.substr(sl.find("static sl::Result NoteDlssgOptionsResult"));
        assert(note.find("return result;") < note.find("sl::Result StreamlineHooks::hkslDLSSGSetOptions"));
    }
    // 12
    {
        const auto probe = ReadFile("OptiScaler/dlssnr/DlssNr_VideoMemory.cpp");
        assert(Has(probe, "ScopedSkipSpoofingThread"));
        assert(Has(probe, "DxgiProxy::CreateDxgiFactory_()"));
        assert(Has(probe, "EnumAdapterByLuid"));
        assert(Has(probe, "QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL"));
        assert(Has(probe, "MemoryRelease::Headroom(reading->budgetBytes, reading->usageBytes)"));
        assert(Has(probe, "isShuttingDown"));
        assert(Has(probe, "AdapterCache* cache = new AdapterCache;"));
    }
    // 13
    {
        const auto proxy = ReadFile("OptiScaler/dlssnr/DlssNr_Proxy.cpp");
        const auto before = proxy.find("VideoMemory::LogReading(device, \"before the NR model is created\")");
        const auto create = proxy.find("LOG_INFO(\"DLSS-NR: feature created at");
        const auto after = proxy.find("VideoMemory::LogReading(device, \"after the NR model is created\")");
        assert(before != std::string::npos && create != std::string::npos && after != std::string::npos);
        assert(before < create && create < after);
    }

    // 14
    {
        const auto feature = ReadFile("OptiScaler/upscalers/IFeature_Dx12.cpp");
        const auto evaluate = feature.substr(feature.find("bool IFeature_Dx12::Evaluate("));
        const auto create = evaluate.find("NeuralRendering = std::make_unique<DlssNr_Dx12>");
        const auto release = evaluate.find("ReleaseIdleNeuralRendering();");
        const auto hold = evaluate.find("NeuralRendering->BeginInputHold(");
        assert(create != std::string::npos && release != std::string::npos && hold != std::string::npos);
        assert(create < release && release < hold);
        assert(evaluate.substr(create, release - create).find("else") != std::string::npos);
    }
    // 15
    {
        const auto feature = ReadFile("OptiScaler/upscalers/IFeature_Dx12.cpp");
        const auto body = feature.substr(feature.find("void IFeature_Dx12::ReleaseIdleNeuralRendering()"));
        assert(Has(body, "_nrMemoryRelease.Due(!DlssNr::OwnNrEnabled(), NeuralRendering != nullptr, now)"));
        assert(Has(body, "MemoryRelease::Decide(headroom, MemoryRelease::SinceOutOfVram(now))"));
        const auto keep = body.find("if (reason == MemoryRelease::Reason::Keep)");
        const auto retire = body.find("RetireNeuralRendering();");
        assert(keep != std::string::npos && retire != std::string::npos && keep < retire);
        assert(body.find("NeuralRendering.reset(") == std::string::npos);
        assert(body.find("NeuralRendering.release(") == std::string::npos);

        const auto header = ReadFile("OptiScaler/upscalers/IFeature_Dx12.h");
        assert(Has(header, "DlssNr::MemoryRelease::Tracker _nrMemoryRelease"));
    }

    std::puts("nr_memory_release_unit: 15/15 PASS");
    return 0;
}
