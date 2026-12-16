#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// D3D12 independent NR pass chain (upstream wilsjo2 b16dc70b, with the re-apply hunk of 4016cd4b and the calibrator
// guards of e468b65d; step 4 of the v0.10.2 port, docs/issues/NR/NR-UPSTREAM-PASS-RESOLUTION-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nr_independent_chain_unit tests/nr_independent_chain_unit.cpp
//   /tmp/nr_independent_chain_unit
//
// Source checks of the wiring (the GPU path needs a game):
// 1. State: passConfig / RunConfig(), one stage per pass, the re-apply record; the enlarger keeps the fork's
//    pendingSubmissions and gains upstream's backend.
// 2. DispatchConfigured: with a profile it never activates the owner, consumes menu controls or publishes status,
//    and it restores the previous profile.
// 3. Run: only the owner ticks the calibrator and takes the capture trigger, before reading RunConfig(); the chain
//    is independent only for the owner with an active per-pass override; then the owner runs at full size without
//    spatial packing, prepares codec surfaces only, reports evaluatedModel and returns before the shared chain.
// 4. RunIndependentPasses: a re-applying pass has no stage (it is retired) and a run of them is one
//    DlssNrMode_Reapply dispatch with run * gain; each model pass runs in its own stage on a one-pass profile
//    without composition; the clamp runs only before a model pass; a stage failure names its pass; only the owner
//    reports Composed() to the calibrator.
// 5. Models: the codec-only owner retires its own features before the re-apply loop; its colorCopy is the RGBA16F
//    proxy.
// 6. Resources: the surface cache is keyed by model, native and proxy format and never retries a model; releasing
//    the owner's resources retires its stages.
// 7. Status: the failure reason still wins (rule 6), then the stage status; retry reaches every stage.
// 8. Enlarge: the private upscaler comes from RunConfig(), and a backend change rebuilds the enlarger.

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

static std::string ReadSource(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

// Each needle found after the previous one.
static bool InOrder(const std::string& text, std::initializer_list<const char*> needles, size_t from = 0)
{
    size_t at = from;
    for (const char* needle : needles)
    {
        at = text.find(needle, at);
        if (at == std::string::npos)
        {
            std::printf("  missing in order: %s\n", needle);
            return false;
        }
        at += 1;
    }
    return true;
}

static std::string Function(const std::string& text, const std::string& signature)
{
    const size_t start = text.find(signature);
    if (start == std::string::npos)
        return {};
    const size_t end = text.find("\n}\n", start);
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

static const std::string kDir = "OptiScaler/shaders/dlssnr/";

int main()
{
    const auto state = ReadSource(kDir + "DlssNr_Dx12_State.h");
    const auto dx12 = ReadSource(kDir + "DlssNr_Dx12.cpp");
    const auto dx12h = ReadSource(kDir + "DlssNr_Dx12.h");
    const auto run = ReadSource(kDir + "DlssNr_Dx12_Run.cpp");
    const auto models = ReadSource(kDir + "DlssNr_Dx12_Models.cpp");
    const auto resources = ReadSource(kDir + "DlssNr_Dx12_Resources.cpp");
    const auto modelState = ReadSource(kDir + "DlssNr_Dx12_ModelState.h");
    const auto status = ReadSource(kDir + "DlssNr_Dx12_Status.cpp");
    const auto enlarge = ReadSource(kDir + "DlssNr_Dx12_Enlarge.cpp");
    const auto encode = ReadSource(kDir + "DlssNr_Dx12_Encode.cpp");

    // 1
    {
        CHECK(Has(state, "const Config* passConfig = nullptr;"));
        CHECK(Has(state, "const Config& RunConfig() const { return passConfig ? *passConfig : *Config::Instance(); }"));
        CHECK(Has(state, "std::array<std::unique_ptr<DlssNr_Dx12>, DlssNr::MaxPassCount> independentPasses;"));
        CHECK(Has(state, "std::vector<bool> independentReapply;"));
        CHECK(InOrder(state, { "unsigned pendingSubmissions = 0;",
                               "DlssNr::PrivateUpscaler backend = DlssNr::PrivateUpscaler::DLSS;", "~Enlarger()" }));
        CHECK(Has(state, "bool codecOnly = false);"));
        std::puts("Test 1 done");
    }
    // 2
    {
        CHECK(Has(dx12h, "bool DispatchConfigured(ID3D12GraphicsCommandList* cmd,"));
        const auto dispatch = Function(dx12, "bool DlssNr_Dx12::Dispatch(");
        CHECK(Has(dispatch, "return DispatchConfigured(cmd, colour, depth, motion, output, frame, queue, nullptr);"));
        const auto configured = Function(dx12, "bool DlssNr_Dx12::DispatchConfigured(");
        CHECK(InOrder(configured,
                      { "std::lock_guard ownersLock(nrOwnersMutex);", "if (!profile)\n        ActivateNrOwner(this);",
                        "_state->passConfig = profile;", "if (!profile)\n        _state->ConsumeControls();",
                        "s.passConfig = previous;", "if (publish)", "profile == nullptr };",
                        "_state->Run(cmd, output, depth, motion, output, info, queue);" }));
        std::puts("Test 2 done");
    }
    // 3
    {
        const auto body = Function(run, "auto DlssNr_Dx12::State::Run(");
        CHECK(InOrder(body, { "if (!passConfig)\n        DlssNr::Calibrate::Tick(*Config::Instance(), captureFrames);",
                              "const Config& cfg = RunConfig();" }));
        CHECK(!Has(body, "const Config& cfg = *Config::Instance();"));
        CHECK(Has(body, "if (!passConfig) // the owner takes the trigger file"));
        CHECK(InOrder(body, { "const bool independent = !passConfig && "
                              "DlssNr::Profiles::HasPassResolutionOverrides(cfg, requestedPasses);",
                              "if (!independent && independentActive)\n        ReleaseIndependentPasses();",
                              "float workScale = independent ? 1.0f : cfg.DlssNrWorkingScale.value_or_default();",
                              "if (independent)\n        spatialSettings.enabled = false;",
                              "requestedPasses, spatial, independent))", "if (independent)\n    {",
                              "RunIndependentPasses(encoded, depth, motion, requestedPasses, timingQueue);",
                              "if (evaluatedModel && composed)\n            *evaluatedModel = true;",
                              "++nr.successfulDispatches;", "return;\n    }",
                              "ReadableGuide(device, cmdList, depth, &nr.depthClone);" }));
        CHECK(Has(body, "if (passConfig && resolveParams.Transfer == 1 && !superDownOk && workScale < 1.0f)\n"
                        "            resolveParams.Mode = DlssNrMode_RawResidual;"));
        CHECK(Has(body, "if (!passConfig)\n            DlssNr::Calibrate::Composed();"));
        CHECK(Has(encode, "const auto& cfg = RunConfig();"));
        CHECK(!Has(encode, "*Config::Instance()"));
        std::puts("Test 3 done");
    }
    // 4
    {
        const auto body = Function(run, "bool DlssNr_Dx12::State::RunIndependentPasses(");
        CHECK(!body.empty());
        CHECK(InOrder(body, { "reapplies.push_back(DlssNr::Profiles::PassReapplies(cfg, pass));",
                              "if (reapplies.back())\n            continue;", "reapplies != independentReapply;",
                              "if (pass >= passes || independentReapply[pass])\n"
                              "            DlssNr_Dx12::Retire(std::move(independentPasses[pass]));" }));
        CHECK(InOrder(body, { "if (const auto run = pass == 0 ? 0 : DlssNr::Profiles::ReapplyRun(cfg, pass, passes))",
                              "auto* reapplied = answer == nr.output ? nr.passScratch : nr.output;",
                              "reapply.Mode = DlssNrMode_Reapply;",
                              "reapply.WhitePoint = float(run) * DlssNr::Profiles::ReapplyGain(cfg);",
                              "shader.DispatchPass(cmd, reapply, source, answer,", "pass += run;" }));
        CHECK(InOrder(body,
                      { "DlssNr::Profiles::ApplyPassConfig(profile, cfg, pass);", "profile.DlssNrReversibleMode = 2u;",
                        "profile.DlssNrHoldFrame = false;", "profile.DlssNrHaloSuppression = 0.0f;",
                        "->DispatchConfigured(cmd, source, depth, motion, target, frame, queue,",
                        "independentStatus = \"Pass \" + std::to_string(pass + 1) + \": \" + reason;" }));
        CHECK(Has(body, "if (pass < passes && !DlssNr::Profiles::PassReapplies(cfg, pass))"));
        CHECK(InOrder(body, { "captureFrames.record(cmd, encoded.device, nr.colorCopy,",
                              "if (composed && !passConfig)\n            DlssNr::Calibrate::Composed();" }));
        const auto release = Function(run, "void DlssNr_Dx12::State::ReleaseIndependentPasses()");
        CHECK(Has(release, "DlssNr_Dx12::Retire(std::move(pass));"));
        CHECK(Has(release, "independentReapply.clear();"));
        std::puts("Test 4 done");
    }
    // 5
    {
        CHECK(Has(models, "const auto& cfg = RunConfig();"));
        CHECK(Has(models,
                  "const auto modelFormat = spatial || codecOnly ? DXGI_FORMAT_R16G16B16A16_FLOAT : desc.Format;"));
        CHECK(Has(models,
                  "ReleaseSurfacesIfFormatChanged(modelFormat, desc.Format, codecOnly ? modelFormat : desc.Format);"));
        CHECK(
            Has(models, "nr.colorCopy = CreateScratch(device, codecOnly ? modelFormat : desc.Format, width, height);"));
        CHECK(InOrder(models, { "if (codecOnly)\n    {", "model.RetryAfterFailure();", "return !nr.passScratchFailed;",
                                "for (unsigned int pass = 1; pass < DlssNr::MaxPassCount; ++pass)",
                                "if (pass < requestedPasses && !DlssNr::Profiles::PassReapplies(cfg, pass))" }));
        std::puts("Test 5 done");
    }
    // 6
    {
        const auto swap = Function(resources, "auto DlssNr_Dx12::State::ReleaseSurfacesIfFormatChanged(");
        CHECK(Has(swap, "const auto currentProxyFormat = nr.colorCopy ? nr.colorCopy->GetDesc().Format"));
        CHECK(Has(swap, "nr.altSurfaces.proxyFormat == proxyFormat"));
        CHECK(!Has(swap, "RetryAfterFailure"));
        CHECK(!Has(swap, "modelRunning ="));
        CHECK(Has(modelState, "DXGI_FORMAT proxyFormat = DXGI_FORMAT_UNKNOWN;"));
        const auto releaseAll = Function(resources, "auto DlssNr_Dx12::State::ReleaseResources()");
        CHECK(Has(releaseAll, "ReleaseIndependentPasses();"));
        std::puts("Test 6 done");
    }
    // 7
    {
        CHECK(InOrder(status, { "const bool hasReason = (nr.reason != nullptr && nr.reason[0] != '\\0');",
                                "enlargementStatus.empty() && independentStatus.empty()",
                                "hasReason                    ? std::string(nr.reason)",
                                "!independentStatus.empty() ? independentStatus" }));
        const auto retry = Function(status, "auto DlssNr_Dx12::State::RetryAfterFailure()");
        CHECK(InOrder(retry, { "deferredSr.ReleaseResources();", "denoiseFirst.ReleaseResources();",
                               "for (auto& pass : independentPasses)", "pass->_state->RetryAfterFailure();" }));
        std::puts("Test 7 done");
    }
    // 8
    {
        CHECK(Has(enlarge, "DlssNr::GetPrivateUpscaler(RunConfig().DlssNrPrivateUpscaler.value_or_default())"));
        CHECK(Has(enlarge, "enlarger->backend != backend"));
        CHECK(Has(enlarge, "std::make_unique<DlssNr::PrivateUpscalerDx12>(backend)"));
        CHECK(Has(enlarge, "if (RunConfig().DlssNrHoldFrame.value_or_default())"));
        std::puts("Test 8 done");
    }

    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("All 8 tests passed");
    return 0;
}
