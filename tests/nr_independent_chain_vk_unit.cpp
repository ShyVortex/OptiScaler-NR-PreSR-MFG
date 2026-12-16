#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>

// Vulkan independent NR pass chain (upstream wilsjo2 b16dc70b, with the independent-chain re-apply hunks of
// 4016cd4b; step 4 of the v0.10.2 port, docs/issues/NR/NR-UPSTREAM-PASS-RESOLUTION-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nr_independent_chain_vk_unit tests/nr_independent_chain_vk_unit.cpp
//   /tmp/nr_independent_chain_vk_unit
//
// Source checks of the wiring (the GPU path needs a game):
// 1. Impl: one stage per pass (shader, model, output, settings, resolution); the stage model is declared after its
//    shader, so it is destroyed first; Evaluate takes an optional pass profile.
// 2. Evaluate: the chain is independent only for the owner with an active per-pass override; a stage never publishes
//    status, and the owner publishes the chain status; a stage refuses DLSS enlargement silently.
// 3. Switching chains: PrepareIndependent drains the device before it releases anything, and leaving the chain drains
//    and releases the stages before the shared models are prepared; Shutdown releases the stages too.
// 4. PrepareIndependent: a re-applying pass has no stage (only an output image), toggling it rebuilds the chain,
//    moving the gain never does; DLSS enlargement below full scale is refused with the pass named.
// 5. EvaluateIndependent: a run of re-applying passes is one DlssNrMode_Reapply dispatch with run * gain into the
//    run's last output; the clamp before a model pass uses the last network stage's proxy; a model pass is not
//    clamped when a re-apply follows; the packed-input view uses the last network stage.
// 6. Stages never share an NGX feature.
// 7. Shared chain: the fork's re-apply (one dispatch per run, clamp slot by answer, sentinel built profile) is kept,
//    and the shared descriptor ring stays at 48 slots per frame (rule 6).
// 8. A stage's matched residual reconstruction uses DlssNrMode_RawResidual.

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

int main()
{
    const auto internal = ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk_Internal.h");
    const auto feature = ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk.cpp");
    const auto model = ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk_Model.cpp");
    const auto shaderH = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Vk.h");
    CHECK(!internal.empty() && !feature.empty() && !model.empty() && !shaderH.empty());

    const auto evaluate = Function(feature, "bool ModelVk::Impl::Evaluate(");
    const auto prepare = Function(feature, "bool ModelVk::Impl::PrepareIndependent(");
    const auto chain = Function(feature, "bool ModelVk::Impl::EvaluateIndependent(");
    const auto release = Function(feature, "void ModelVk::Impl::ReleaseIndependent()");
    const auto shutdown = Function(model, "void ModelVk::Impl::Shutdown()");
    const auto prepareModels = Function(model, "bool ModelVk::Impl::PrepareModels(");
    CHECK(!evaluate.empty() && !prepare.empty() && !chain.empty() && !release.empty() && !shutdown.empty() &&
          !prepareModels.empty());

    // 1
    {
        CHECK(InOrder(internal,
                      { "struct IndependentPass", "std::unique_ptr<DlssNr_Vk> shader;", "std::unique_ptr<Impl> model;",
                        "ImageVk output;", "ModelSettings settings;", "Profiles::ResolutionSettings resolution;",
                        "std::vector<IndependentPass> independentPasses;" }));
        CHECK(Has(internal, "StatusSnapshot independentStatus;"));
        CHECK(Has(internal, "const Config* passConfig = nullptr);"));
        CHECK(Has(internal, "bool PrepareIndependent("));
        CHECK(Has(internal, "bool EvaluateIndependent("));
        CHECK(Has(internal, "void ReleaseIndependent();"));
        std::puts("Test 1 done");
    }
    // 2
    {
        CHECK(Has(evaluate, "const auto& cfg = passConfig ? *passConfig : *Config::Instance();"));
        CHECK(Has(evaluate,
                  "const bool independent = !passConfig && Profiles::HasPassResolutionOverrides(cfg, passes);"));
        CHECK(Has(evaluate, "report { this, !passConfig, independent };"));
        CHECK(InOrder(evaluate, { "if (!enabled)", "return;", "if (independent)",
                                  "PublishStatus(owner, Backend::Vulkan, owner->independentStatus);" }));
        CHECK(InOrder(evaluate, { "if (!independent && DlssNrUsesDlssEnlargement(", "if (!passConfig)",
                                  "DLSS enlargement requires the DX12 processing path." }));
        CHECK(InOrder(evaluate, { "if (independent)", "return EvaluateIndependent(" }));
        std::puts("Test 2 done");
    }
    // 3
    {
        CHECK(InOrder(prepare, { "if (!changed)", "return true;", "vkDeviceWaitIdle(state.device) != VK_SUCCESS",
                                 "ReleaseIndependent();", "ReleaseModels();" }));
        CHECK(InOrder(evaluate,
                      { "PrepareIndependent(width, height, passes, frame, cfg)", "if (!independentPasses.empty())",
                        "vkDeviceWaitIdle(device) != VK_SUCCESS", "ReleaseIndependent();",
                        "PrepareModels(cmdBuffer, frame, width, height, workWidth, workHeight, workScale, passes, "
                        "spatial, cfg)" }));
        CHECK(InOrder(shutdown, { "vkDeviceWaitIdle(state.device);", "ReleaseIndependent();", "ReleaseModels();" }));
        CHECK(InOrder(release, { "pass.output.Destroy(state.device);", "independentPasses.clear();" }));
        std::puts("Test 3 done");
    }
    // 4
    {
        CHECK(InOrder(prepare, { "if (Profiles::PassReapplies(cfg, i))",
                                 "changed = changed || independentPasses[i].model != nullptr;", "continue;" }));
        CHECK(Has(prepare, "!independentPasses[i].model || independentPasses[i].resolution != resolution"));
        CHECK(!Has(prepare, "ReapplyGain"));
        CHECK(InOrder(prepare, { "const bool reapply = Profiles::PassReapplies(cfg, i);", "if (!reapply)",
                                 "pass.model = std::make_unique<Impl>(*pass.shader);",
                                 "(!reapply && !pass.shader->IsInit())", "pass.output.Ensure(" }));
        CHECK(Has(prepare, "Pass {}: DLSS enlargement requires the DX12 processing path."));
        std::puts("Test 4 done");
    }
    // 5
    {
        CHECK(InOrder(chain, { "Profiles::ReapplyRun(cfg, i, (unsigned int) independentPasses.size())",
                               "auto& target = independentPasses[i + run - 1].output;", "i += run - 1;",
                               "reapply.Mode = DlssNrMode_Reapply;",
                               "reapply.WhitePoint = float(run) * Profiles::ReapplyGain(cfg);",
                               "independentPasses[lastNetwork].model->state.proxy", "continue;", "lastNetwork = i;",
                               "shown = input;", "Profiles::ApplyPassConfig(passConfig, cfg, i);" }));
        CHECK(Has(chain, "if (i + 1 < independentPasses.size() && !Profiles::PassReapplies(cfg, i + 1))"));
        CHECK(Has(chain, "auto& last = independentPasses[lastNetwork].model->state;"));
        CHECK(!Has(chain, "independentPasses.back().model"));
        CHECK(InOrder(chain, { "passConfig.DlssNrReversibleMode = 2u;", "passConfig.DlssNrHaloSuppression = 0.0f;",
                               "passConfig.DlssNrHoldFrame = false;", "&passConfig);" }));
        // Every reset of the stages skips re-applying passes, which have no model.
        CHECK(InOrder(chain, { "for (auto& pass : owner.independentPasses)", "if (pass.model)" }));
        std::puts("Test 5 done");
    }
    // 6
    {
        CHECK(InOrder(chain, { "if (!independentPasses[earlier].model)", "continue;",
                               "feature == other || feature->Id == other->Id", "feature = nullptr;",
                               "reused a feature for independent NR passes" }));
        std::puts("Test 6 done");
    }
    // 7
    {
        CHECK(Has(evaluate, "Profiles::ReapplyRun(cfg, pass, passes)"));
        CHECK(Has(evaluate, "&clampSlots[answer == &state.output ? 0 : 1]"));
        CHECK(!Has(evaluate, "&clampSlots[pass % 2]"));
        CHECK(InOrder(prepareModels, { "const auto builtProfile", "ModelSettings { .intensity = -1.0f }" }));
        CHECK(Has(shaderH, "static constexpr uint32_t kSlotsPerFrame = 48;"));
        std::puts("Test 7 done");
    }
    // 8
    {
        CHECK(InOrder(evaluate, { "if (passConfig && resolve.Transfer == 1 && workScale < 1.0f)",
                                  "resolve.Mode = DlssNrMode_RawResidual;" }));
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
