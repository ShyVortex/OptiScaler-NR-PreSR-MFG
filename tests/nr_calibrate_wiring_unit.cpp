// NR slider calibrator (upstream wilsjo2 e468b65d): how the in-game host is wired into the fork's D3D12 NR path.
// The D3D12 frame capture itself is checked on Windows by tests/nr_calibrate/run.ps1 (MSVC + WARP).
//
// Build and run from the repository root:
//   g++ -std=c++20 -O2 -Wall -Wextra tests/nr_calibrate_wiring_unit.cpp -o /tmp/nr_calibrate_wiring_unit
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
int g_failed = 0;

void expect(bool yes, const char* why)
{
    if (!yes)
    {
        std::printf("FAIL %s\n", why);
        ++g_failed;
    }
}

std::string Read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

bool Has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

size_t At(const std::string& text, const char* what) { return text.find(what); }
} // namespace

int main()
{
    const auto run = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Run.cpp");
    const auto state = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_State.h");
    const auto calibrate = Read("OptiScaler/dlssnr/DlssNr_Calibrate.cpp");
    const auto capture = Read("OptiScaler/dlssnr/DlssNr_Capture.h");
    const auto readback = Read("OptiScaler/dlssnr/DlssNr_Readback.h");
    const auto project = Read("OptiScaler/OptiScaler.vcxproj");
    const auto filters = Read("OptiScaler/OptiScaler.vcxproj.filters");
    expect(!run.empty() && !calibrate.empty(), "run the test from the repository root");

    // 1. Run: the calibrator changes the settings before this frame reads them, and counts frames after the
    //    picture was written and captured. Only the owner ticks and reports: a nested independent stage
    //    (passConfig, step 4 of the v0.10.2 port) never does (upstream e468b65d's guards).
    {
        const auto runStart = At(run, "auto DlssNr_Dx12::State::Run(");
        const auto tick =
            run.find("if (!passConfig)\n        DlssNr::Calibrate::Tick(*Config::Instance(), captureFrames);");
        const auto lock = run.find("std::lock_guard<std::recursive_mutex> nrLock(mutex);", runStart);
        const auto cfg = run.find("const Config& cfg = RunConfig();", runStart);
        expect(runStart != std::string::npos && tick != std::string::npos && lock < tick && tick < cfg,
               "Tick runs under the NR lock, only for the owner, before cfg is read");
        const auto record = run.find("captureFrames.record(cmdList, device, nr.colorCopy", runStart);
        const auto composed = run.find("if (!passConfig)\n            DlssNr::Calibrate::Composed();", runStart);
        expect(composed != std::string::npos && record < composed, "Composed comes after the capture is recorded");
        const auto independentRecord = At(run, "captureFrames.record(cmd, encoded.device, nr.colorCopy");
        const auto independentComposed =
            At(run, "if (composed && !passConfig)\n            DlssNr::Calibrate::Composed();");
        expect(independentComposed != std::string::npos && independentRecord < independentComposed &&
                   independentComposed < runStart,
               "the independent chain reports its composed picture once, for the owner only");
        const auto count = [&](const char* what)
        {
            size_t calls = 0;
            for (auto at = run.find(what); at != std::string::npos; at = run.find(what, at + 1))
                ++calls;
            return calls;
        };
        expect(count("DlssNr::Calibrate::Tick") == 1 && count("DlssNr::Calibrate::Composed") == 2,
               "Tick is called once, Composed once per chain");
        expect(Has(state, "#include <dlssnr/DlssNr_Calibrate.h>"), "DlssNr_Dx12_State.h includes the calibrator");
    }

    // 2. Rule 6: OptiScaler's own NR is checked through OwnNrEnabled (it also yields to the game's own NR).
    expect(Has(calibrate, "#include \"DlssNr_OwnNr.h\"") && Has(calibrate, "if (!OwnNrEnabled())"),
           "the calibrator checks OwnNrEnabled");
    expect(!Has(calibrate, "DlssNrEnabled"), "the calibrator reads DlssNrEnabled directly");

    // 3. A re-applying pass runs no model: calibrating it is refused.
    expect(Has(calibrate, "Profiles::PassReapplies(config, request.pass)"), "a re-applying pass is refused");

    // 4. Session settings forced while calibrating are put back, and Cancel / a stop restores the settings in use.
    expect(Has(calibrate, "void RestoreSession(Config& config)") && Has(calibrate, "RestoreSession(config);"),
           "the session settings are restored");
    expect(Has(calibrate, "Presets::Apply(config, run.working);"), "a run without a result restores the settings");

    // 4b. Early stop: the run ends once NR's picture is as close to the goal as can be measured, and a start that
    //     matches already changes nothing (TLOU2 report, v0.10.11-pre1).
    expect(Has(calibrate, "options.enough = std::max(kEnoughLoss, run.floor);") &&
               Has(calibrate, "constexpr double kEnoughLoss = 1e-6;"),
           "the solver gets the early-stop level");
    expect(Has(calibrate, "if (run.solver.Matched() && run.solver.Trials() == 1)") && Has(calibrate, "already matches"),
           "a start that matches already ends at once");
    expect(Has(calibrate, "): nothing was changed.\""), "the already-matches report");

    // Long runs without a gain: a note, a warning in the log and "Stop and keep best", never an automatic stop.
    expect(Has(calibrate, "constexpr unsigned kStallWarn = 300;") && Has(calibrate, "since >= kStallWarn"),
           "the plateau note after 300 measurements without a gain");
    expect(Has(calibrate, "LOG_WARN(\"NR calibration: no gain of 0.1 dB") && Has(calibrate, "run.warned = true;"),
           "one log warning per plateau");
    expect(Has(calibrate, "LOG_INFO(\"NR calibration: measurement {}: likeness {}\""), "each gain is logged");
    expect(Has(calibrate, "measurement {} of at most {} (at most {} left)"), "the status shows the measurement count");
    expect(Has(calibrate, "Publish(true, Progress(), stalled);"), "the status carries the plateau flag");
    expect(Has(calibrate, "void Finish()") && Has(calibrate, "Finished(config, frames, true);") &&
               Has(calibrate, "Stopped by the user: the best values found so far were kept."),
           "Stop and keep best ends the run with the best values");
    expect(Has(calibrate, "finish = finishWanted;\n        finishWanted = false;"), "a stop request is consumed");
    expect(!Has(calibrate, "SinceGain() >= kStallWarn)\n        return"), "a plateau ends the run on its own");

    // 5. The capture hands a reader its pictures instead of writing files, and keeps its buffers for the next one.
    expect(Has(capture, "std::function<void(const DlssNr::ReadbackImage&)> reader_;") && Has(capture, "bool Rearm()") &&
               Has(capture, "bool spent_ = false;"),
           "capture reader hand-over");
    expect(Has(capture, "bool request(unsigned frames, std::function<void(const DlssNr::ReadbackImage&)> reader = {})"),
           "request takes an optional reader");
    expect(Has(capture, "wanted_ = 0; // (before the reader runs: it may ask for the next capture)"),
           "the reader can ask for the next capture");
    expect(Has(capture, "reader_ = {};\n        spent_ = false;"), "release forgets the reader");
    // The fork's own submission tracking stays.
    expect(Has(capture, "DlssNr::GpuSubmission BeginSubmission(") && Has(capture, "void QuarantineSubmission(") &&
               Has(capture, "void ResetRecording(") && Has(capture, "void FinishSubmitted()"),
           "the fork's submission tracking was dropped from the capture");
    expect(Has(readback, "template <class Use> bool Read(Use&& use) const"), "ReadbackImage::Read");

    // 6. Project entries.
    for (const char* file : { "dlssnr\\DlssNr_Calibrate.cpp", "dlssnr\\DlssNr_Calibrate.h" })
    {
        expect(Has(project, file), "the calibrator is missing from OptiScaler.vcxproj");
        expect(Has(filters, file), "the calibrator is missing from OptiScaler.vcxproj.filters");
    }

    if (g_failed)
    {
        std::printf("nr_calibrate_wiring_unit: %d check(s) failed\n", g_failed);
        return 1;
    }
    std::puts("nr_calibrate_wiring_unit: all checks passed");
    return 0;
}
