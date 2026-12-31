// Pass borrowing in the D3D12 model chain (upstream wilsjo2 4016cd4b / d3299ce5, step 5 of the v0.10.2 port, Task 4).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nr_pass_borrow_run_wiring_unit tests/nr_pass_borrow_run_wiring_unit.cpp
//   /tmp/nr_pass_borrow_run_wiring_unit
//
// Validates (source checks; the module itself is covered by the Windows smoke test):
// 1. Borrowing is armed only by the owner on the shared chain: after the independent chain's return, never for a
//    nested stage (passConfig), never with independent resolution.
// 2. One cut per model evaluation, re-applying passes not counted, the first evaluation never borrows; a change of
//    cuts resets the recorded template.
// 3. Every evaluation is bracketed: BeginEvaluation before the model's Run, EndEvaluation right after it, also when the
//    evaluation fails; EndFrame after the loop whenever BeginFrame ran.
// 4. A Dropped outcome keeps the previous answer: clampFailed, effectivePasses = pass, break, before the answer is
// taken.
// 5. Retired snapshot buffers go through the GPU lifetime tracker, every frame (not only while borrowing).
// 6. A newly created or internally recreated feature resets every transient borrow state (Models.cpp); State keeps
//    the cuts per owner.
// 7. The re-apply dispatch and the fork's denoise-first report are unchanged.

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static size_t Find(const std::string& text, const std::string& needle, size_t from = 0)
{
    return text.find(needle, from);
}

static size_t Count(const std::string& text, const std::string& needle)
{
    size_t n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size()))
        ++n;
    return n;
}

static constexpr size_t npos = std::string::npos;

int main()
{
    const auto run = ReadFile("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Run.cpp");
    const auto models = ReadFile("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Models.cpp");
    const auto state = ReadFile("OptiScaler/shaders/dlssnr/DlssNr_Dx12_State.h");
    CHECK(!run.empty() && !models.empty() && !state.empty());

    const auto independentReturn =
        Find(run, "RunIndependentPasses(encoded, depth, motion, requestedPasses, timingQueue)");
    const auto armGate =
        Find(run, "if (!passConfig && !DlssNr::Profiles::BorrowBlockedByPassResolution(cfg, requestedPasses))");
    const auto beginFrame = Find(run, "NrPassBorrow::BeginFrame(cmdList, cuts, evaluations);");
    const auto loop =
        Find(run, "for (unsigned int pass = 0; pass < effectivePasses && result == NVSDK_NGX_Result_Success;)");
    const auto endFrame = Find(run, "NrPassBorrow::EndFrame();");
    const auto ngxEnd = Find(run, "ngxTime->End(cmdList);", loop);

    // 1
    {
        CHECK(independentReturn != npos && armGate != npos && independentReturn < armGate);
        CHECK(Count(run, "NrPassBorrow::BeginFrame(") == 1);
        CHECK(Find(run, "if (borrowing)\n        NrPassBorrow::BeginFrame(cmdList, cuts, evaluations);") != npos);
        CHECK(armGate < beginFrame && beginFrame < loop);
        std::puts("Test 1 done");
    }
    // 2
    {
        const auto block = run.substr(armGate, beginFrame - armGate);
        CHECK(Find(block, "for (unsigned int pass = 0; pass < effectivePasses; ++pass)") != npos);
        CHECK(Find(block, "if (DlssNr::Profiles::PassReapplies(cfg, pass))\n                continue;") != npos);
        CHECK(Find(block, "evaluations == 0 ? NrPassBorrow::Cut::None") != npos);
        CHECK(Find(block, "NrPassBorrow::ChooseCut(choice.transformer, choice.below, choice.level)") != npos);
        CHECK(Find(block, "cuts[evaluations++] = cut;") != npos);
        const auto compare = Find(block, "if (std::memcmp(borrowCuts, cuts, sizeof(cuts)) != 0)");
        const auto reset = Find(block, "NrPassBorrow::Reset();");
        CHECK(compare != npos && reset != npos && compare < reset);
        CHECK(Find(block, "static_assert(sizeof(cuts) == sizeof(borrowCuts));") != npos);
        std::puts("Test 2 done");
    }
    // 3
    {
        const auto body = run.substr(loop, endFrame - loop);
        const auto begin = Find(body, "NrPassBorrow::BeginEvaluation(evaluation);");
        const auto modelRun = Find(body, "nr.models[pass].Run(cmdList, device, modelFrame, PassSettings(cfg, pass),");
        const auto end = Find(
            body, "const auto outcome = borrowing ? NrPassBorrow::EndEvaluation() : NrPassBorrow::Outcome::Native;");
        const auto counted = Find(body, "++evaluation;");
        const auto failBreak =
            Find(body, "if (!evaluated || result != NVSDK_NGX_Result_Success)\n                break;");
        CHECK(begin != npos && modelRun != npos && end != npos && counted != npos && failBreak != npos);
        CHECK(begin < modelRun && modelRun < end && end < counted && counted < failBreak);
        CHECK(Find(body, "if (borrowing)\n                NrPassBorrow::BeginEvaluation(evaluation);") != npos);
        CHECK(Count(run, "NrPassBorrow::BeginEvaluation(") == 1 && Count(run, "NrPassBorrow::EndEvaluation()") == 1);
        // EndFrame follows the loop and precedes the timer end, under the same condition as BeginFrame.
        CHECK(endFrame != npos && ngxEnd != npos && loop < endFrame && endFrame < ngxEnd);
        CHECK(Find(run, "if (borrowing)\n    {\n        NrPassBorrow::EndFrame();") != npos);
        CHECK(Find(run, "LOG_INFO(\"DLSS-NR pass borrowing: {}\", lastBorrowStatus);") != npos);
        std::puts("Test 3 done");
    }
    // 4
    {
        const auto dropped = Find(run, "if (outcome == NrPassBorrow::Outcome::Dropped)");
        const auto taken = Find(run, "finalAnswer = passOutput;", dropped);
        CHECK(dropped != npos && taken != npos && dropped < taken);
        const auto branch = run.substr(dropped, taken - dropped);
        CHECK(Find(branch,
                   "ReportSkipOnce(\"pass borrowing failed mid-evaluation; using the previous pass's answer\");") !=
              npos);
        CHECK(Find(branch, "clampFailed = true;") != npos);
        CHECK(Find(branch, "effectivePasses = pass;") != npos);
        CHECK(Find(branch, "break;") != npos);
        // clampFailed resets every history next frame, as for a failed clamp.
        CHECK(Find(run, "nr.reset = clampFailed || finalAnswer == nullptr;") != npos);
        std::puts("Test 4 done");
    }
    // 5
    {
        const auto take = Find(run, "NrPassBorrow::TakeRetired(retired, 16)");
        CHECK(take != npos && endFrame < take && take < ngxEnd);
        CHECK(Find(run, "lifetime.Retire([object = retired[i]] { object->Release(); });") != npos);
        // Outside the `if (borrowing)` block: a frame that stops borrowing still hands its old buffers over.
        const auto borrowBlockEnd = Find(run, "LOG_INFO(\"DLSS-NR pass borrowing: {}\", lastBorrowStatus);");
        const auto closing = Find(run, "\n    }\n", borrowBlockEnd);
        CHECK(closing != npos && closing < take);
        std::puts("Test 5 done");
    }
    // 6
    {
        const auto had = Find(models, "const bool hadFeature = nr.models[pass].HasFeature();");
        const auto prepare = Find(models, "const auto prepared = nr.models[pass].Prepare(");
        // A feature created from scratch (hadFeature false) or retired/recreated inside Prepare while HasFeature
        // stayed true (success with ready false) must reset borrowing, including its template and latch.
        const auto has = Find(models, "const bool hasFeature = nr.models[pass].HasFeature();", prepare);
        const auto reset =
            Find(models, "if (hasFeature && (!hadFeature || !ready))\n            NrPassBorrow::Reset();", has);
        const auto ready = Find(models, "if (!ready)\n            return false;", reset);
        CHECK(had != npos && prepare != npos && has != npos && reset != npos && ready != npos);
        CHECK(had < prepare && prepare < has && has < reset && reset < ready);
        CHECK(Find(models, "if (!hadFeature && nr.models[pass].HasFeature())") == npos);
        CHECK(Find(models, "device/settings/extent change or a discarded creation") != npos);
        CHECK(Find(models, "#include <dlssnr/NrPassBorrow.h>") != npos);
        CHECK(Find(state, "uint8_t borrowCuts[DlssNr::MaxPassCount] {};") != npos);
        CHECK(Find(state, "std::string lastBorrowStatus;") != npos);
        std::puts("Test 6 done");
    }
    // 7
    {
        CHECK(Find(run, "reapply.Mode = DlssNrMode_Reapply;") != npos);
        CHECK(Find(run, "if (evaluatedModel && evaluated)\n                *evaluatedModel = true;") != npos);
        // The re-apply branch runs no model, so it is never bracketed as an evaluation.
        const auto reapplyBranch =
            Find(run, "if (const auto run = pass == 0 ? 0 : DlssNr::Profiles::ReapplyRun(cfg, pass, effectivePasses))");
        const auto elseBranch = Find(run, "MakeModelWritable(passOutput);", reapplyBranch);
        CHECK(reapplyBranch != npos && elseBranch != npos);
        CHECK(Find(run.substr(reapplyBranch, elseBranch - reapplyBranch), "NrPassBorrow::") == npos);
        std::puts("Test 7 done");
    }

    if (failures)
    {
        std::printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    std::puts("ALL PASS (7 tests)");
    return 0;
}
