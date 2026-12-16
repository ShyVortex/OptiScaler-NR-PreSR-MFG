#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// NR raw-residual shader (upstream wilsjo2 b16dc70b, step 4 of the v0.10.2 port): a nested independent pass at a
// reduced pre-SR size rebuilds its encoded answer at full size without composing the scene
// (docs/issues/NR/NR-UPSTREAM-PASS-RESOLUTION-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nr_raw_residual_unit tests/nr_raw_residual_unit.cpp
//   /tmp/nr_raw_residual_unit
//
// Validates:
// 1. DlssNrMode_RawResidual is 130, next to DlssNrMode_Reapply 131.
// 2. dlssnr_raw_residual.hlsl: cbuffer (Mode, WhitePoint, Width, Height); its Vulkan bindings (constants, source,
//    model, original, target, sampler) exist in the shared layout of dlssnr.hlsl; and it writes max(0,
//    saturate(original) + (model - source)) with the original's alpha.
// 3. The precompiled headers hold exactly the bytes of the .cso / .spv blobs, under the names the pipelines use.
// 4. All six files are in the vcxproj and its filters.
// 5. DX12 DispatchPass picks its own PSO for the mode and releases it; Vulkan Dispatch builds, binds and destroys
//    its own pipeline. The main blob stays untouched, and Vulkan keeps 48 constant slots per frame.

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

static const std::string kDir = "OptiScaler/shaders/dlssnr/precompile/";

// Bytes listed in a create_header.py header ("0x12, 0x34, ...").
static size_t HeaderBytes(const std::string& header)
{
    size_t count = 0;
    for (size_t at = header.find("0x"); at != std::string::npos; at = header.find("0x", at + 2))
        ++count;
    return count;
}

int main()
{
    // 1
    {
        const auto common = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Common.h");
        CHECK(Has(common, "DlssNrMode_RawResidual = 130,"));
        CHECK(Has(common, "DlssNrMode_Reapply = 131"));
        std::puts("Test 1 done");
    }
    // 2
    {
        const auto hlsl = ReadSource(kDir + "dlssnr_raw_residual.hlsl");
        const auto shared = ReadSource(kDir + "dlssnr.hlsl"); // the descriptor layout all NR shaders share
        CHECK(Has(hlsl, "uint gMode;\n    float gWhitePoint;\n    uint gWidth;\n    uint gHeight;"));
        for (const char* binding : { "[[vk::binding(0, 0)]]", "[[vk::binding(1, 0)]]", "[[vk::binding(2, 0)]]",
                                     "[[vk::binding(3, 0)]]", "[[vk::binding(5, 0)]]", "[[vk::binding(7, 0)]]" })
        {
            CHECK(Has(hlsl, binding));
            CHECK(Has(shared, binding));
        }
        CHECK(Has(hlsl,
                  "float3 edit = gModel.SampleLevel(gLinear, uv, 0).rgb - gSource.SampleLevel(gLinear, uv, 0).rgb;"));
        CHECK(Has(hlsl, "gTarget[id.xy] = float4(max(0.0, saturate(original.rgb) + edit), original.a);"));
        std::puts("Test 2 done");
    }
    // 3
    {
        const auto cso = ReadSource(kDir + "dlssnr_raw_residual_Shader.cso");
        const auto spv = ReadSource(kDir + "dlssnr_raw_residual_Shader_Vk.spv");
        const auto csoHeader = ReadSource(kDir + "dlssnr_raw_residual_Shader.h");
        const auto spvHeader = ReadSource(kDir + "dlssnr_raw_residual_Shader_Vk.h");
        CHECK(!cso.empty() && cso.compare(0, 4, "DXBC") == 0);
        CHECK(spv.size() > 4 && (unsigned char) spv[0] == 0x03 && (unsigned char) spv[1] == 0x02 &&
              (unsigned char) spv[2] == 0x23 && (unsigned char) spv[3] == 0x07);
        CHECK(Has(csoHeader, "dlssnr_raw_residual_cso[]"));
        CHECK(Has(spvHeader, "dlssnr_raw_residual_spv[]"));
        CHECK(HeaderBytes(csoHeader) == cso.size());
        CHECK(HeaderBytes(spvHeader) == spv.size());
        std::puts("Test 3 done");
    }
    // 4
    {
        const auto project = ReadSource("OptiScaler/OptiScaler.vcxproj");
        const auto filters = ReadSource("OptiScaler/OptiScaler.vcxproj.filters");
        for (const char* file :
             { "dlssnr_raw_residual_Shader.h", "dlssnr_raw_residual_Shader_Vk.h", "dlssnr_raw_residual.hlsl",
               "dlssnr_raw_residual_Shader.cso", "dlssnr_raw_residual_Shader_Vk.spv", "build_raw_residual.bat" })
        {
            CHECK(Has(project, std::string("shaders\\dlssnr\\precompile\\") + file));
            CHECK(Has(filters, std::string("shaders\\dlssnr\\precompile\\") + file));
        }
        std::puts("Test 4 done");
    }
    // 5
    {
        const auto dx12 = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12.cpp");
        const auto dx12h = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Dx12.h");
        CHECK(Has(dx12h, "ID3D12PipelineState* _rawResidualPipelineState = nullptr;"));
        CHECK(Has(dx12, "#include \"precompile/dlssnr_raw_residual_Shader.h\""));
        const size_t pass = dx12.find("bool DlssNr_Dx12::DispatchPass(");
        const size_t select = dx12.find("else if (InConstants.Mode == DlssNrMode_RawResidual)", pass);
        const size_t create = dx12.find("CreateComputePipeline(_device, &_rawResidualPipelineState", pass);
        const size_t use = dx12.find("pipeline = _rawResidualPipelineState;", pass);
        const size_t dispatch = dx12.find("return DispatchCompute(InCmdList, InConstants, pipeline,", pass);
        CHECK(pass != std::string::npos && pass < select && select < create && create < use && use < dispatch);
        CHECK(Has(dx12, "_rawResidualPipelineState->Release();"));

        const auto vk = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Vk.cpp");
        const auto vkh = ReadSource("OptiScaler/shaders/dlssnr/DlssNr_Vk.h");
        CHECK(Has(vkh, "static constexpr uint32_t kSlotsPerFrame = 48;"));
        CHECK(Has(vkh, "VkPipeline _rawResidualPipeline = VK_NULL_HANDLE;"));
        CHECK(Has(vk, "#include \"precompile/dlssnr_raw_residual_Shader_Vk.h\""));
        const size_t vkDispatch = vk.find("bool DlssNr_Vk::Dispatch(");
        const size_t vkSelect = vk.find("else if (InConstants.Mode == DlssNrMode_RawResidual)", vkDispatch);
        const size_t vkCreate =
            vk.find("CreateComputePipeline(_device, _pipelineLayout, &_rawResidualPipeline, code)", vkDispatch);
        const size_t vkBind =
            vk.find("vkCmdBindPipeline(InCmdList, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);", vkDispatch);
        CHECK(vkDispatch != std::string::npos && vkDispatch < vkSelect && vkSelect < vkCreate && vkCreate < vkBind);
        CHECK(Has(vk, "vkDestroyPipeline(_device, _rawResidualPipeline, nullptr);"));
        std::puts("Test 5 done");
    }

    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("All 5 tests passed");
    return 0;
}
