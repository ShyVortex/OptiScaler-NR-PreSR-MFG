#include "pch.h"
#include "DlssNr_Calibrate.h"

#include "DlssNr_Capture.h"
#include "DlssNr_OwnNr.h"
#include "DlssNr_Placement.h"
#include "DlssNr_Presets.h"
#include "NrCalibrate.h"
#include "PassProfiles.h"

#include <Config.h>

#include <chrono>
#include <format>
#include <mutex>
#include <optional>

namespace DlssNr::Calibrate
{
namespace
{
// Between the menu and the NR thread.
std::mutex shared;
struct Request
{
    std::string goal;
    unsigned pass = 0;
    bool skin = false;
};
std::optional<Request> wanted;
bool cancelWanted = false, finishWanted = false;
Report published;

void Publish(bool active, std::string text, bool stalled = false)
{
    std::lock_guard lock(shared);
    published = { active, std::move(text), stalled };
}

// A model slider restarts temporal history. Let it settle before measuring the new settings.
constexpr unsigned kSettleModel = 10, kSettleBlend = 2;
// NR frames without a picture before the run gives up.
constexpr unsigned kPatience = 900;
// The smallest difference the calibrator asks for: a likeness of 60 dB.
constexpr double kEnoughLoss = 1e-6;
// Measurements without a 0.1 dB gain before the status suggests "Stop and keep best". Never an automatic stop:
// searches gain 10-30 dB after plateaus of 150-350 measurements
// (docs/issues/NR/NR-UPSTREAM-PRESETS-CALIBRATOR-PORT.md).
constexpr unsigned kStallWarn = 300;

// The NR thread's own state.
struct Run
{
    enum class Phase
    {
        Idle,
        Goal,
        Working
    };
    Phase phase = Phase::Idle;
    std::string goalName;
    unsigned pass = 0;
    bool skin = false, separate = false; // separate: "Separate skin / environment controls" was on at the start
    Presets::Values working;             // the settings in use when the run began
    // Session choices forced while calibrating, and what they were.
    bool hold = false, apply = true, skinMask = false;
    uint32_t compare = 0, debugView = 0;
    NrCalibrate::Reader reader;
    NrCalibrate::Picture goalPicture, sum, arrived;
    bool hasArrived = false, unreadable = false;
    NrCalibrate::Solver solver;
    NrCalibrate::Point start {}, applied {};
    double floor = -1; // difference of two frames of the preset to match
    unsigned settle = 0, measure = 0, measured = 0, quiet = 0;
    bool waiting = false;
    bool warned = false;                         // the current plateau was logged
    std::chrono::steady_clock::time_point began; // the first slider measurement was asked for
};
Run run;

void SetValues(Config& config, unsigned pass, const NrCalibrate::Point& values)
{
    if (pass == 0)
    {
        config.DlssNrIntensity = values[NrCalibrate::Intensity];
        config.DlssNrLocalStructure = values[NrCalibrate::Structure];
        config.DlssNrLocalTone = values[NrCalibrate::Tone];
    }
    else
    {
        auto& extra = config.DlssNrPassOverrides[pass - 1];
        extra.intensity = values[NrCalibrate::Intensity];
        extra.structure = values[NrCalibrate::Structure];
        extra.tone = values[NrCalibrate::Tone];
    }
    config.DlssNrTransferStrength = values[NrCalibrate::Detail];
    config.DlssNrColourStrength = values[NrCalibrate::Colour];
    if (run.skin)
    {
        config.DlssNrSkinProtection = true;
        config.DlssNrSkinDetail = values[NrCalibrate::SkinDetail];
        config.DlssNrSkinColour = values[NrCalibrate::SkinColour];
        config.DlssNrEnvironmentDetail = values[NrCalibrate::EnvironmentDetail];
        config.DlssNrEnvironmentColour = values[NrCalibrate::EnvironmentColour];
        config.DlssNrMaxRatio = values[NrCalibrate::Guard];
    }
}

// The same frame and a plain NR picture for both sides.
void ForceSession(Config& config)
{
    config.DlssNrHoldFrame = true;
    config.DlssNrApplyModel = true;
    config.DlssNrCompare = 0u;
    config.DlssNrDebugView = 0u;
    config.DlssNrShowSkinMask = false;
}

void RestoreSession(Config& config)
{
    config.DlssNrHoldFrame = run.hold;
    config.DlssNrApplyModel = run.apply;
    config.DlssNrCompare = run.compare;
    config.DlssNrDebugView = run.debugView;
    config.DlssNrShowSkinMask = run.skinMask;
}

void Measure(unsigned frames, bool modelChanged)
{
    run.settle = modelChanged ? kSettleModel : kSettleBlend;
    run.measure = frames;
    run.measured = 0;
    run.quiet = 0;
    run.sum = {};
    run.waiting = false;
    run.hasArrived = false;
}

void ApplyTrial(Config& config)
{
    const auto& next = run.solver.Trial();
    const bool modelChanged = next[NrCalibrate::Intensity] != run.applied[NrCalibrate::Intensity] ||
                              next[NrCalibrate::Structure] != run.applied[NrCalibrate::Structure] ||
                              next[NrCalibrate::Tone] != run.applied[NrCalibrate::Tone] ||
                              // (At Detail strength 0 the composition leaves the picture alone.)
                              next[NrCalibrate::Detail] == 0 || run.applied[NrCalibrate::Detail] == 0;
    SetValues(config, run.pass, next);
    run.applied = next;
    Measure(1, modelChanged);
}

// Ends the run. `best`: the slider values found; without them the settings go back to what they were at the start.
void End(Config& config, capture::FrameCapture& frames, const std::string& text, const NrCalibrate::Point* best)
{
    if (best)
        SetValues(config, run.pass, *best);
    else
        Presets::Apply(config, run.working);
    RestoreSession(config);
    run.phase = Run::Phase::Idle;
    run.goalPicture = {};
    run.sum = {};
    run.arrived = {};
    if (!frames.isActive())
        frames.release(); // the readback buffers it kept between pictures
    LOG_INFO("NR calibration: {}", text);
    Publish(false, text);
}

void Begin(Config& config, const Request& request)
{
    const auto refuse = [&](const std::string& why) { Publish(false, "Calibration did not start: " + why); };
    if (!OwnNrEnabled())
        return refuse("OptiScaler's Neural Rendering is switched off, or the game runs its own NR.");
    const unsigned passes = std::max(config.DlssNrPasses.value_or_default(), 1u);
    if (request.pass >= passes || request.pass > std::size(config.DlssNrPassOverrides))
        return refuse(
            std::format("pass {} is not active. Choose an active pass under \"Edit pass\".", request.pass + 1));
    if (Profiles::PassReapplies(config, request.pass))
        return refuse(std::format("pass {} re-applies the previous change and runs no model.", request.pass + 1));
    Presets::Values goal;
    if (const auto problem = Presets::Read(request.goal, goal); !problem.empty())
        return refuse(problem);

    run = {};
    run.goalName = request.goal;
    run.pass = request.pass;
    run.skin = request.skin;
    run.separate = config.DlssNrSkinProtection.value_or_default();
    run.working = Presets::Capture(config);
    run.hold = config.DlssNrHoldFrame.value_or_default();
    run.apply = config.DlssNrApplyModel.value_or_default();
    run.compare = config.DlssNrCompare.value_or_default();
    run.debugView = config.DlssNrDebugView.value_or_default();
    run.skinMask = config.DlssNrShowSkinMask.value_or_default();
    const auto model = Profiles::PassSettings(config, request.pass);
    // (With the separate skin / environment controls off the four sliders have no effect: the picture is the one
    // they give at 1.)
    run.start = { model.intensity,
                  model.localStructure,
                  model.localTone,
                  config.DlssNrTransferStrength.value_or_default(),
                  config.DlssNrColourStrength.value_or_default(),
                  run.separate ? config.DlssNrSkinDetail.value_or_default() : 1.0f,
                  run.separate ? config.DlssNrSkinColour.value_or_default() : 1.0f,
                  run.separate ? config.DlssNrEnvironmentDetail.value_or_default() : 1.0f,
                  run.separate ? config.DlssNrEnvironmentColour.value_or_default() : 1.0f,
                  config.DlssNrMaxRatio.value_or_default() };
    run.applied = run.start;
    // A picture NR hands on before the game's tone mapping has no known scale; a finished picture has.
    run.reader.sceneLight = !config.DlssNrFinishedPicture.value_or_default();

    ForceSession(config);
    Presets::Apply(config, goal);
    run.phase = Run::Phase::Goal;
    Measure(2, true);
    Publish(true, std::format("Calibrating: rendering the preset to match \"{}\" on the held frame...", run.goalName));
}

std::string Likeness(double difference) { return std::format("{:.2f} dB", NrCalibrate::Decibels(difference)); }

void Finished(Config& config, capture::FrameCapture& frames, bool byUser);

// The status while slider values are measured: how far the run is, an upper bound of the time left from this run's
// own pace, and a note once the likeness stopped rising.
std::string Progress()
{
    const unsigned done = run.solver.Trials(), budget = run.solver.Budget();
    const double spent = std::chrono::duration<double>(std::chrono::steady_clock::now() - run.began).count();
    const double left = done ? spent / done * (budget > done ? budget - done : 0) : 0;
    const std::string time =
        left < 60 ? std::string("under a minute") : std::format("~{} min", unsigned((left + 59) / 60));
    auto text = std::format("Calibrating pass {}: measurement {} of at most {} (at most {} left), likeness {} "
                            "(started at {}).",
                            run.pass + 1, done, budget, time, Likeness(run.solver.BestLoss()),
                            Likeness(run.solver.FirstLoss()));
    if (const unsigned since = run.solver.SinceGain(); since >= kStallWarn)
        text += std::format(" No gain of 0.1 dB in the last {} measurements: \"Stop and keep best\" keeps the best "
                            "values found so far (the search can still improve after a long plateau).",
                            since);
    return text;
}

// A picture arrived and enough frames were measured: the goal is done, or a set of values was judged.
void Measured(Config& config, capture::FrameCapture& frames)
{
    run.sum.Scale(1.0f / float(run.measured));
    if (run.phase == Run::Phase::Goal)
    {
        run.goalPicture = std::move(run.sum);
        Presets::Apply(config, run.working);
        NrCalibrate::Solver::Options options; // the sliders' own ranges
        options.skin = run.skin;
        // Stop once NR's picture is as close to the goal as two of the goal's own pictures are to each other (never
        // asking for more than 60 dB): without it a start that matches already searched every range to the end.
        options.enough = std::max(kEnoughLoss, run.floor);
        run.solver.Start(run.start, options);
        run.phase = Run::Phase::Working;
        // Allow the working preset's history to settle again after measuring the goal.
        SetValues(config, run.pass, run.solver.Trial());
        run.applied = run.solver.Trial();
        Measure(1, true);
        run.began = std::chrono::steady_clock::now();
        Publish(true, "Calibrating: measuring the current slider values...");
        return;
    }
    const double loss = NrCalibrate::Difference(run.goalPicture, run.sum);
    if (loss < 0)
        return End(config, frames,
                   "Calibration stopped: NR's picture has another size with the preset to match than with the current "
                   "settings (do both run NR at the same place and size?). The settings are as they were.",
                   nullptr);
    run.solver.Report(loss);
    if (run.solver.Trials() == 1)
        LOG_INFO("NR calibration: pass {} with the current values: likeness {} (two pictures of the preset to match: "
                 "{}; enough at {})",
                 run.pass + 1, Likeness(loss), Likeness(run.floor), Likeness(std::max(kEnoughLoss, run.floor)));
    if (run.solver.Improved() && run.solver.Trials() > 1)
    {
        LOG_INFO("NR calibration: measurement {}: likeness {}", run.solver.Trials(), Likeness(run.solver.BestLoss()));
        run.warned = false;
    }
    const unsigned since = run.solver.SinceGain();
    const bool stalled = since >= kStallWarn;
    if (stalled && !run.warned && !run.solver.Done())
    {
        run.warned = true;
        LOG_WARN("NR calibration: no gain of 0.1 dB in the last {} measurements (likeness {}, measurement {} of at "
                 "most {}); \"Stop and keep best\" keeps the best values found so far",
                 since, Likeness(run.solver.BestLoss()), run.solver.Trials(), run.solver.Budget());
    }
    if (!run.solver.Done())
    {
        ApplyTrial(config);
        Publish(true, Progress(), stalled);
        return;
    }
    if (run.solver.Matched() && run.solver.Trials() == 1)
        return End(config, frames,
                   std::format("Pass {} already matches \"{}\" (likeness {}): nothing was changed.", run.pass + 1,
                               run.goalName, Likeness(run.solver.FirstLoss())),
                   nullptr);
    Finished(config, frames, false);
}

// Ends a run with the best values found. `byUser`: "Stop and keep best" ended it before the search did.
void Finished(Config& config, capture::FrameCapture& frames, bool byUser)
{
    const auto& best = run.solver.Best();
    auto text = std::format("Calibrated pass {} to \"{}\" with {} measurements: likeness {} before, {} after",
                            run.pass + 1, run.goalName, run.solver.Trials(), Likeness(run.solver.FirstLoss()),
                            Likeness(run.solver.BestLoss()));
    if (run.floor >= 0)
        text += std::format(" (two frames of the preset to match: {})", Likeness(run.floor));
    text += ".";
    if (byUser)
        text += " Stopped by the user: the best values found so far were kept.";
    else if (run.solver.Matched())
        text += " Stopped early: NR's picture is as close to the preset's as can be measured.";
    const unsigned count = run.solver.Sliders();
    for (unsigned i = 0; i < count; ++i)
        text += std::format(" {} {:.2f} -> {:.2f}{}", NrCalibrate::Names[i], run.start[i], best[i],
                            i + 1 < count ? "," : ".");
    if (run.skin && !run.separate)
        text += " \"Separate skin / environment controls\" was switched on.";
    End(config, frames, text, &best);
}
} // namespace

void Start(const std::string& goalPreset, unsigned pass, bool skin)
{
    std::lock_guard lock(shared);
    wanted = Request { goalPreset, pass, skin };
    cancelWanted = false;
    finishWanted = false;
    published = { true, "Calibrating: waiting for the next NR frame..." };
}

void Cancel()
{
    std::lock_guard lock(shared);
    cancelWanted = true;
    wanted.reset();
}

void Finish()
{
    std::lock_guard lock(shared);
    finishWanted = true;
}

Report Read()
{
    std::lock_guard lock(shared);
    return published;
}

void Composed()
{
    if (run.phase != Run::Phase::Idle && run.settle)
        --run.settle;
}

void Tick(Config& config, capture::FrameCapture& frames)
{
    std::optional<Request> request;
    bool cancel = false, finish = false;
    {
        std::lock_guard lock(shared);
        request = std::move(wanted);
        wanted.reset();
        cancel = cancelWanted;
        cancelWanted = false;
        finish = finishWanted;
        finishWanted = false;
    }
    const bool idle = run.phase == Run::Phase::Idle;
    if (cancel)
    {
        if (idle)
            Publish(false, "Calibration cancelled: nothing was changed.");
        else
            End(config, frames, "Calibration cancelled: the settings are as they were.", nullptr);
        return;
    }
    if (finish && !idle)
    {
        if (run.phase == Run::Phase::Working && run.solver.Trials() > 0)
            Finished(config, frames, true);
        else
            End(config, frames, "Calibration stopped before the first measurement: the settings are as they were.",
                nullptr);
        return;
    }
    if (request && idle)
        Begin(config, *request);
    if (run.phase == Run::Phase::Idle)
        return;
    const auto stop = [&](const std::string& why)
    { End(config, frames, "Calibration stopped: " + why + " The settings are as they were.", nullptr); };
    if (!OwnNrEnabled())
        return stop("OptiScaler's Neural Rendering was switched off, or the game started its own NR.");
    if (++run.quiet > kPatience)
        return stop("NR's picture could not be read (NR is not running, or this placement has no readable picture).");
    if (run.waiting)
    {
        if (!run.hasArrived)
            return;
        run.waiting = run.hasArrived = false;
        run.quiet = 0;
        if (run.unreadable)
            return stop("NR's picture has a format the calibrator cannot read.");
        if (run.phase == Run::Phase::Goal && run.measured == 1)
            run.floor = NrCalibrate::Difference(run.sum, run.arrived);
        if (!run.sum.Add(run.arrived))
            return stop("NR's picture changed size.");
        ++run.measured;
        if (--run.measure == 0)
            return Measured(config, frames);
    }
    if (run.settle)
        return;
    // Ask for this frame's picture; the capture hands it over once the GPU has finished the copy.
    const bool asked =
        frames.request(1,
                       [](const ReadbackImage& image)
                       {
                           bool read = false;
                           const bool mapped = image.Read(
                               [&](const void* data, const D3D12_SUBRESOURCE_FOOTPRINT& footprint)
                               {
                                   read = run.reader.Read(run.arrived, footprint.Format, data, footprint.Width,
                                                          footprint.Height, footprint.RowPitch);
                               });
                           run.unreadable = !mapped || !read;
                           run.hasArrived = true;
                       });
    if (asked)
        run.waiting = true;
}
} // namespace DlssNr::Calibrate
