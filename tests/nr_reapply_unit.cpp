#include <dlssnr/PassProfiles.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

// NR "Re-apply previous change" (upstream wilsjo2 4016cd4b, ported in step 2 of the v0.10.2 port):
// a later pass skips the model and repeats the last model pass's change (docs/issues/NR/NR-UPSTREAM-REAPPLY-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -Itests/nr_reapply -IOptiScaler -Iexternal/nvngx_dlss_sdk
//       -o /tmp/nr_reapply_unit tests/nr_reapply_unit.cpp
//   /tmp/nr_reapply_unit
//
// Validates:
// 1. PassReapplies: never pass 1 (index 0) or past the 30th pass; only when Pass{N}Reapply is set true.
// 2. ReapplyGain: default 0.81, clamped to 0..2, a non-finite value gives 0.81.
// 3. ReapplyRun: counts consecutive re-applying passes and stops at the first model pass or at `end`.
// 4. Config wiring: ReapplyGain and Pass{N}Reapply are read and saved; Config.h defaults the gain to 0.81.
// 5. INI: ReapplyGain, Pass2Reapply and Pass3Reapply are documented with their defaults.
// 6. Shader: dlssnr_reapply.hlsl computes saturate(out_m + gGain * (out_m - in_m)) with alpha from out_m, and its
//    cbuffer (Mode, Gain, Width, Height) lines up with DlssNrConstants (Mode, WhitePoint, Width, Height).
//    DlssNrMode_Reapply is 131. The precompiled headers exist and are in the vcxproj.
// 7. Pipelines: DX12 DispatchPass picks the re-apply PSO for that mode and releases it; Vulkan Dispatch builds and
//    binds its own pipeline and destroys it; Vulkan has 48 constant slots per frame.
// 8. DX12 models: PrepareRunModels retires a re-applying pass's feature (from pass 2 on, never pass 1) and builds
//    none for it; TuningMatchesFeature skips it, so toggling re-apply never rebuilds the model passes.
// 9. DX12 Run: a re-applying pass counts as ready; a run of them is one DlssNrMode_Reapply dispatch reading the last
//    model pass's input and answer and writing the other ping-pong texture, with WhitePoint = run * gain; the
//    between-pass clamp runs only before a model pass and picks its cached slot by the answer texture; the log line
//    reports the re-applied count.
// 10. Vulkan: PrepareModels gives a re-applying pass a sentinel built profile (so toggling it goes through the
//     drained rebuild) and creates no feature for it; Evaluate dispatches a run once into the other ping-pong image,
//     clamps only before a model pass with the slot chosen by the answer image, and logs the re-applied count.
// 11. Menu: passes 2+ get a "Re-apply previous change" checkbox writing Pass{N}Reapply, a "Re-apply gain" slider
//     (0..2, Reset to 0.81) shown only while it is ticked, and the pass's model controls disabled while it re-applies.
//     Pass 1 has no checkbox. Pass borrowing (step 5) has its own node, never inside the re-apply block.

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

static void Test1_PassReapplies()
{
    using DlssNr::Profiles::PassReapplies;
    Config cfg;
    CHECK(!PassReapplies(cfg, 0) && !PassReapplies(cfg, 1));
    cfg.DlssNrPassOverrides[0].reapply.set(true); // Pass2Reapply
    CHECK(PassReapplies(cfg, 1));
    CHECK(!PassReapplies(cfg, 0)); // pass 1 always runs the model
    cfg.DlssNrPassOverrides[1].reapply.set(false);
    CHECK(!PassReapplies(cfg, 2));
    cfg.DlssNrPassOverrides[28].reapply.set(true); // Pass30Reapply
    CHECK(PassReapplies(cfg, 29));
    CHECK(!PassReapplies(cfg, 30) && !PassReapplies(cfg, 1000));
    std::printf("Test 1 done\n");
}

static void Test2_ReapplyGain()
{
    using DlssNr::Profiles::ReapplyGain;
    Config cfg;
    CHECK(ReapplyGain(cfg) == 0.81f);
    cfg.DlssNrReapplyGain.set(1.0f);
    CHECK(ReapplyGain(cfg) == 1.0f);
    cfg.DlssNrReapplyGain.set(-0.5f);
    CHECK(ReapplyGain(cfg) == 0.0f);
    cfg.DlssNrReapplyGain.set(3.0f);
    CHECK(ReapplyGain(cfg) == 2.0f);
    cfg.DlssNrReapplyGain.set(std::numeric_limits<float>::quiet_NaN());
    CHECK(ReapplyGain(cfg) == 0.81f);
    cfg.DlssNrReapplyGain.set(std::numeric_limits<float>::infinity());
    CHECK(ReapplyGain(cfg) == 0.81f);
    std::printf("Test 2 done\n");
}

static void Test3_ReapplyRun()
{
    using DlssNr::Profiles::ReapplyRun;
    Config cfg;
    // Passes: 1 model, 2 re-apply, 3 re-apply, 4 model, 5 re-apply.
    cfg.DlssNrPassOverrides[0].reapply.set(true);
    cfg.DlssNrPassOverrides[1].reapply.set(true);
    cfg.DlssNrPassOverrides[3].reapply.set(true);
    CHECK(ReapplyRun(cfg, 0, 5) == 0);
    CHECK(ReapplyRun(cfg, 1, 5) == 2);
    CHECK(ReapplyRun(cfg, 2, 5) == 1);
    CHECK(ReapplyRun(cfg, 3, 5) == 0);
    CHECK(ReapplyRun(cfg, 4, 5) == 1);
    CHECK(ReapplyRun(cfg, 1, 2) == 1); // stops at `end`
    CHECK(ReapplyRun(cfg, 4, 4) == 0);
    std::printf("Test 3 done\n");
}

static void Test4_ConfigWiring()
{
    const std::string header = ReadSource("OptiScaler/Config.h");
    const std::string config = ReadSource("OptiScaler/Config.cpp");
    CHECK(header.find("CustomOptional<bool, NoDefault> reapply;") != std::string::npos);
    CHECK(header.find("CustomOptional<float> DlssNrReapplyGain { 0.81f };") != std::string::npos);
    CHECK(config.find("DlssNrReapplyGain.set_from_config(readFloat(\"DlssNr\", \"ReapplyGain\"));") !=
          std::string::npos);
    CHECK(config.find("pass.reapply.set_from_config(readBool(\"DlssNr\", std::format(\"Pass{}Reapply\", i + 2)") !=
          std::string::npos);
    CHECK(config.find("ini.SetValue(\"DlssNr\", \"ReapplyGain\", "
                      "GetFloatValue(Instance()->DlssNrReapplyGain.value_for_config())") != std::string::npos);
    const size_t save = config.find("ini.SetValue(\"DlssNr\", std::format(\"Pass{}Reapply\", i + 2).c_str(),");
    CHECK(save != std::string::npos &&
          config.find("GetBoolValue(pass.reapply.value_for_config()).c_str());", save) != std::string::npos);
    std::printf("Test 4 done\n");
}

static void Test5_Ini()
{
    const std::string ini = ReadSource("OptiScaler.ini");
    CHECK(ini.find("\nPass2Reapply=auto\n") != std::string::npos);
    CHECK(ini.find("\nPass3Reapply=auto\n") != std::string::npos);
    CHECK(ini.find("; Default (auto) is 0.81\nReapplyGain=auto\n") != std::string::npos);
    CHECK(ini.find("out = saturate(out_m + r * ReapplyGain * (out_m - in_m))") != std::string::npos);
    std::printf("Test 5 done\n");
}

static void Test6_Shader()
{
    const std::string hlsl = ReadSource("OptiScaler/shaders/dlssnr/precompile/dlssnr_reapply.hlsl");
    CHECK(hlsl.find("float3 result = answer.rgb + gGain * (answer.rgb - shown);") != std::string::npos);
    CHECK(hlsl.find("gTarget[id.xy] = float4(saturate(result), answer.a);") != std::string::npos);
    const size_t mode = hlsl.find("uint gMode;");
    const size_t gain = hlsl.find("float gGain;");
    const size_t width = hlsl.find("uint gWidth;");
    const size_t height = hlsl.find("uint gHeight;");
    CHECK(mode != std::string::npos && mode < gain && gain < width && width < height);

    const std::string common = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Common.h");
    CHECK(common.find("DlssNrMode_Reapply = 131") != std::string::npos);
    const size_t layout = common.find("struct alignas(256) DlssNrConstants");
    const size_t cMode = common.find("uint32_t Mode;", layout);
    const size_t cWhite = common.find("float WhitePoint;", layout);
    const size_t cWidth = common.find("uint32_t Width;", layout);
    const size_t cHeight = common.find("uint32_t Height;", layout);
    const size_t cNext = common.find("float TransferStrength;", layout);
    CHECK(layout != std::string::npos && layout < cMode && cMode < cWhite && cWhite < cWidth && cWidth < cHeight &&
          cHeight < cNext);

    CHECK(!ReadSource("OptiScaler/shaders/dlssnr/precompile/dlssnr_reapply_Shader.h").empty());
    CHECK(!ReadSource("OptiScaler/shaders/dlssnr/precompile/dlssnr_reapply_Shader_Vk.h").empty());
    const std::string project = ReadSource("OptiScaler/OptiScaler.vcxproj");
    const std::string filters = ReadSource("OptiScaler/OptiScaler.vcxproj.filters");
    for (const std::string& file : { std::string("dlssnr_reapply_Shader.h"), std::string("dlssnr_reapply.hlsl") })
    {
        CHECK(project.find("shaders\\dlssnr\\precompile\\" + file) != std::string::npos);
        CHECK(filters.find("shaders\\dlssnr\\precompile\\" + file) != std::string::npos);
    }
    std::printf("Test 6 done\n");
}

static void Test7_Pipelines()
{
    const std::string dx12 = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12.cpp");
    const std::string dx12h = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12.h");
    CHECK(dx12h.find("ID3D12PipelineState* _reapplyPipelineState = nullptr;") != std::string::npos);
    CHECK(dx12.find("#include \"precompile/dlssnr_reapply_Shader.h\"") != std::string::npos);
    const size_t pass = dx12.find("bool DlssNr_Dx12::DispatchPass(");
    const size_t select = dx12.find("if (InConstants.Mode == DlssNrMode_Reapply)", pass);
    const size_t create = dx12.find("CreateComputePipeline(_device, &_reapplyPipelineState, dlssnr_reapply_cso", pass);
    const size_t use = dx12.find("pipeline = _reapplyPipelineState;", pass);
    const size_t dispatch = dx12.find("return DispatchCompute(InCmdList, InConstants, pipeline,", pass);
    CHECK(pass != std::string::npos && pass < select && select < create && create < use && use < dispatch);
    CHECK(dx12.find("_reapplyPipelineState->Release();") != std::string::npos);

    const std::string vk = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Vk.cpp");
    const std::string vkh = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Vk.h");
    CHECK(vkh.find("static constexpr uint32_t kSlotsPerFrame = 48;") != std::string::npos);
    CHECK(vkh.find("VkPipeline _reapplyPipeline = VK_NULL_HANDLE;") != std::string::npos);
    CHECK(vk.find("#include \"precompile/dlssnr_reapply_Shader_Vk.h\"") != std::string::npos);
    const size_t vkDispatch = vk.find("bool DlssNr_Vk::Dispatch(");
    const size_t vkSelect = vk.find("if (InConstants.Mode == DlssNrMode_Reapply)", vkDispatch);
    const size_t vkCreate =
        vk.find("CreateComputePipeline(_device, _pipelineLayout, &_reapplyPipeline, code)", vkDispatch);
    const size_t vkBind =
        vk.find("vkCmdBindPipeline(InCmdList, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);", vkDispatch);
    CHECK(vkDispatch != std::string::npos && vkDispatch < vkSelect && vkSelect < vkCreate && vkCreate < vkBind);
    CHECK(vk.find("vkDestroyPipeline(_device, _reapplyPipeline, nullptr);") != std::string::npos);
    std::printf("Test 7 done\n");
}

static void Test8_Dx12Models()
{
    const std::string models = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Models.cpp");
    const size_t retire = models.find("for (unsigned int pass = 1; pass < DlssNr::MaxPassCount; ++pass)");
    const size_t keep =
        models.find("if (pass < requestedPasses && !DlssNr::Profiles::PassReapplies(cfg, pass))", retire);
    const size_t retry = models.find("nr.models[pass].RetryAfterFailure();", keep);
    const size_t build = models.find("for (unsigned int pass = 0; pass < buildPasses; ++pass)", retry);
    const size_t skip = models.find("if (DlssNr::Profiles::PassReapplies(cfg, pass))\n            continue;", build);
    const size_t prepare = models.find("nr.models[pass].Prepare(", build);
    CHECK(retire != std::string::npos && retire < keep && keep < retry && retry < build);
    CHECK(skip != std::string::npos && build < skip && skip < prepare);
    const size_t tuning = models.find("TuningMatchesFeature(const Config& cfg");
    CHECK(models.find("if (!nr.models[pass].HasFeature() || DlssNr::Profiles::PassReapplies(cfg, pass))", tuning) !=
          std::string::npos);
    std::printf("Test 8 done\n");
}

static void Test9_Dx12Run()
{
    const std::string run = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Run.cpp");
    const size_t count = run.find("const bool reapply = DlssNr::Profiles::PassReapplies(cfg, pass);");
    const size_t ready = run.find("if (!reapply && !nr.models[pass].Ready(frame.SubmissionEpoch))", count);
    CHECK(count != std::string::npos && ready != std::string::npos);
    CHECK(run.find("({} re-applied, gain {:.3f})") != std::string::npos);
    CHECK(ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12_State.h").find("unsigned int loggedReapplied = 0;") !=
          std::string::npos);

    const size_t loop = run.find("for (unsigned int pass = 0; pass < effectivePasses && result == "
                                 "NVSDK_NGX_Result_Success;)");
    const size_t first = run.find("pass == 0 ? 0 : DlssNr::Profiles::ReapplyRun(cfg, pass, effectivePasses)", loop);
    const size_t target = run.find("auto* reapplied = finalAnswer == nr.output ? nr.passScratch : nr.output;", first);
    const size_t gain = run.find("reapply.WhitePoint = float(run) * DlssNr::Profiles::ReapplyGain(cfg);", target);
    const size_t dispatch = run.find(
        "shader.DispatchPass(cmdList, reapply, passInput, finalAnswer, nullptr, nullptr, nullptr, reapplied,", gain);
    const size_t advance = run.find("pass += run;", dispatch);
    const size_t model = run.find("nr.models[pass].Run(cmdList, device, modelFrame, PassSettings(cfg, pass),", advance);
    const size_t clampGate =
        run.find("if (pass < effectivePasses && !DlssNr::Profiles::PassReapplies(cfg, pass))", model);
    const size_t slot = run.find("&clampSlots[finalAnswer == nr.output ? 0 : 1]", clampGate);
    const size_t next = run.find("passOutput = finalAnswer == nr.output ? nr.passScratch : nr.output;", slot);
    CHECK(loop != std::string::npos && loop < first && first < target && target < gain && gain < dispatch);
    CHECK(dispatch < advance && advance < model && model < clampGate && clampGate < slot && slot < next);
    CHECK(next != std::string::npos);
    CHECK(run.find("&clampSlots[pass % 2]") == std::string::npos);
    std::printf("Test 9 done\n");
}

static void Test10_Vulkan()
{
    const std::string model = ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk_Model.cpp");
    const size_t sentinel =
        model.find("return Profiles::PassReapplies(cfg, pass) ? ModelSettings { .intensity = -1.0f }");
    const size_t compare = model.find("profileChanged |= state.builtSettings[pass] != builtProfile(pass);", sentinel);
    const size_t store = model.find("state.builtSettings[pass] = builtProfile(pass);", compare);
    const size_t create = model.find("if (state.models[pass].feature || Profiles::PassReapplies(cfg, pass))", store);
    CHECK(sentinel != std::string::npos && sentinel < compare && compare < store && store < create);
    CHECK(model.find("state.builtSettings[pass] = Profiles::PassSettings(cfg, pass);") == std::string::npos);

    const std::string vk = ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk.cpp");
    const size_t loop = vk.find("for (unsigned int pass = 0; pass < passes;)");
    const size_t run = vk.find("pass == 0 ? 0 : Profiles::ReapplyRun(cfg, pass, passes)", loop);
    const size_t target = vk.find("ImageVk* target = answer == &state.output ? &state.scratch : &state.output;", run);
    const size_t gain = vk.find("reapply.WhitePoint = float(run) * Profiles::ReapplyGain(cfg);", target);
    const size_t advance = vk.find("pass += run;", gain);
    const size_t evaluate = vk.find("evaluated = EvaluateModel(cmdBuffer, pass,", advance);
    const size_t gate = vk.find("if (pass < passes && !Profiles::PassReapplies(cfg, pass))", evaluate);
    const size_t slot = vk.find("&clampSlots[answer == &state.output ? 0 : 1]", gate);
    CHECK(loop != std::string::npos && loop < run && run < target && target < gain && gain < advance);
    CHECK(advance < evaluate && evaluate < gate && gate < slot && slot != std::string::npos);
    CHECK(vk.find("&clampSlots[pass % 2]") == std::string::npos);
    CHECK(vk.find("LOG_INFO(\"DLSS-NR Vulkan model passes: configured {}, {} re-applied (gain {:.3f})\"") !=
          std::string::npos);
    CHECK(ReadSource("OptiScaler/dlssnr/DlssNrFeature_Vk_Internal.h").find("unsigned int loggedReapplied = 0;") !=
          std::string::npos);
    std::printf("Test 10 done\n");
}

static void Test11_Menu()
{
    const std::string menu = ReadSource("OptiScaler/dlssnr/DlssNr_MenuControls.cpp");
    const size_t first = menu.find("if (selectedPass == 0)");
    const size_t other = menu.find("auto& pass = config->DlssNrPassOverrides[selectedPass - 1];", first);
    const size_t box = menu.find("if (ImGui::Checkbox(\"Re-apply previous change\", &reapply))", other);
    const size_t write = menu.find("pass.reapply = reapply;", box);
    const size_t shown = menu.find("if (reapply)", write);
    const size_t slider =
        menu.find("Slider(\"Re-apply gain\", config->DlssNrReapplyGain, 0.0f, 2.0f, \"%.2f\", 0.81f);", shown);
    const size_t disable = menu.find("ImGui::BeginDisabled(reapply);", slider);
    const size_t combo = menu.find("NrModelCombo(&pass.preset, true);", disable);
    const size_t tuning =
        menu.find("tuning(pass.intensity, pass.structure, pass.tone, pass.skin, pass.autoMask);", combo);
    const size_t enable = menu.find("ImGui::EndDisabled();", tuning);
    CHECK(first != std::string::npos && first < other && other < box && box < write && write < shown);
    CHECK(shown < slider && slider < disable && disable < combo && combo < tuning && tuning < enable);
    CHECK(enable != std::string::npos);
    CHECK(menu.find("Re-apply previous change") > other); // never in the pass 1 branch
    // Pass borrowing (step 5) has its own node, never inside the re-apply block.
    CHECK(menu.substr(box, enable - box).find("Borrow") == std::string::npos);
    CHECK(menu.find("static void RenderPassBorrow(") != std::string::npos);
    std::printf("Test 11 done\n");
}

int main()
{
    Test1_PassReapplies();
    Test2_ReapplyGain();
    Test3_ReapplyRun();
    Test4_ConfigWiring();
    Test5_Ini();
    Test6_Shader();
    Test7_Pipelines();
    Test8_Dx12Models();
    Test9_Dx12Run();
    Test10_Vulkan();
    Test11_Menu();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("All 11 tests passed\n");
    return 0;
}
