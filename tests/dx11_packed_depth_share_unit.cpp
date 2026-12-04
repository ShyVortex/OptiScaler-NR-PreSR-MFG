#include "../OptiScaler/with_dx12/Dx11wDx12Policy.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// D3D11-on-D3D12 bridge: packed depth (R24G8 / R32G8X24) is converted to R32_FLOAT before sharing, since it cannot be
// NT-shared (upstream wilsjo2 4e14c4d9, SR-DX11WDX12-PACKED-DEPTH-NT-SHARE.md). Also the D3D11 shader destructors no
// longer release the borrowed cache keys (official OptiScaler 3a5c2073 / d7260db7).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/dx11_packed_depth_share_unit tests/dx11_packed_depth_share_unit.cpp
//   /tmp/dx11_packed_depth_share_unit
//
// Validates:
// 1. Policy: route per depth flag, format, source sharing and NT setting; reuse only while texture, handle, format,
//    handle type and source description all still fit.
// 2. CopyTextureFrom11To12: the packed branch comes first, is guarded against a missing shader, converts into the
//    resource's own texture (NT or legacy handle as configured) and no longer uses the shader's single buffer or
//    rebuilds the shader when the source changes.
// 3. DepthTransfer_Dx11: the NT flag is set only when asked; Dispatch restores the caller's compute shader, SRV and
// UAV.
// 4. Shader_Dx11 and RCAS_Dx11 destructors do not release the game's or the shader's resources a second time.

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

static std::string Slice(const std::string& text, size_t from, size_t to)
{
    if (from == std::string::npos || from >= text.size())
        return {};
    return text.substr(from, to == std::string::npos || to < from ? std::string::npos : to - from);
}

static void Test1_Policy()
{
    using namespace Dx11wDx12Policy;
    // depth, packed, legacyShared, ntShared, dontUseNt
    CHECK(ConvertPackedDepthBeforeSharing(true, true, false, false, false));   // the E_INVALIDARG case
    CHECK(ConvertPackedDepthBeforeSharing(true, true, false, false, true));    // the old legacy-handle path
    CHECK(ConvertPackedDepthBeforeSharing(true, true, false, true, true));     // NT-shared source, NT off
    CHECK(!ConvertPackedDepthBeforeSharing(true, true, false, true, false));   // NT-shared source opened as is
    CHECK(!ConvertPackedDepthBeforeSharing(true, true, true, false, false));   // legacy-shared source opened as is
    CHECK(!ConvertPackedDepthBeforeSharing(true, false, false, false, false)); // R32_TYPELESS depth etc.
    CHECK(!ConvertPackedDepthBeforeSharing(false, true, false, false, false)); // not a depth input

    // owned, handle, float, usesNt, wantNt, sameSource
    CHECK(ConvertedDepthReusable(true, true, true, true, true, true));
    CHECK(ConvertedDepthReusable(true, true, true, false, false, true));
    CHECK(!ConvertedDepthReusable(false, true, true, true, true, true));
    CHECK(!ConvertedDepthReusable(true, false, true, true, true, true));
    CHECK(!ConvertedDepthReusable(true, true, false, true, true, true));
    CHECK(!ConvertedDepthReusable(true, true, true, false, true, true));
    CHECK(!ConvertedDepthReusable(true, true, true, true, true, false));
    std::printf("Test 1 done\n");
}

static void Test2_Bridge()
{
    const std::string source = ReadSource("OptiScaler/with_dx12/dx11_with_dx12.cpp");
    const std::string header = ReadSource("OptiScaler/with_dx12/dx11_with_dx12.h");
    CHECK(!source.empty() && !header.empty());
    CHECK(source.find("#include \"Dx11wDx12Policy.h\"") != std::string::npos);

    const size_t start = source.find("bool Dx11WithDx12::CopyTextureFrom11To12(");
    const std::string body = Slice(source, start, source.find("\n}\n", start));
    CHECK(!body.empty());

    const size_t route = body.find("Dx11wDx12Policy::ConvertPackedDepthBeforeSharing(");
    const size_t branch = body.find("if (copyPackedDepth)");
    const size_t guard = body.find("if (DT == nullptr)", branch);
    const size_t reuse = body.find("Dx11wDx12Policy::ConvertedDepthReusable(", branch);
    const size_t create =
        body.find("DT->CreateBufferResource(Dx11Device, InResource, OutResource->SharedTexture, useNTHandle)", branch);
    const size_t dispatch =
        body.find("DT->Dispatch(Dx11Device, Dx11DeviceContext, originalTexture, OutResource->SharedTexture)", branch);
    const size_t ntBranch = body.find("else if (!sourceHasLegacyShared && !sourceHasNTShared && !InDontUseNTShared)");
    CHECK(route != std::string::npos && branch != std::string::npos && guard != std::string::npos);
    CHECK(reuse != std::string::npos && create != std::string::npos && dispatch != std::string::npos);
    CHECK(ntBranch != std::string::npos);
    CHECK(route < branch && branch < guard && guard < reuse && reuse < create && create < dispatch &&
          dispatch < ntBranch);

    const std::string packed = Slice(body, branch, ntBranch);
    CHECK(packed.find("const bool useNTHandle = !InDontUseNTShared;") != std::string::npos);
    CHECK(packed.find("OutResource->OwnsSharedTexture = true;") != std::string::npos);
    CHECK(packed.find("CreateSharedHandle(nullptr, DXGI_SHARED_RESOURCE_READ, nullptr,") != std::string::npos);
    CHECK(packed.find("GetSharedHandle(&OutResource->Dx11Handle)") != std::string::npos);

    // The shader's single buffer and the rebuild-on-change path are gone.
    CHECK(body.find("DT->Buffer()") == std::string::npos);
    CHECK(body.find("DT.reset()") == std::string::npos);
    CHECK(source.find("DepthTransferSourceDesc") == std::string::npos);
    CHECK(header.find("DepthTransferSourceDesc") == std::string::npos);
    std::printf("Test 2 done\n");
}

static void Test3_DepthTransfer()
{
    const std::string dt = ReadSource("OptiScaler/shaders/depth_transfer/DT_Dx11.cpp");
    const std::string dth = ReadSource("OptiScaler/shaders/depth_transfer/DT_Dx11.h");
    CHECK(!dt.empty() && !dth.empty());
    CHECK(dth.find("ID3D11Texture2D*& OutResource,") != std::string::npos);
    CHECK(dth.find("bool UseNTHandle);") != std::string::npos);
    CHECK(dt.find("if (UseNTHandle)\n") != std::string::npos);
    CHECK(dt.find("desc.MiscFlags |= D3D11_RESOURCE_MISC_SHARED_NTHANDLE;") != std::string::npos);

    const size_t start = dt.find("bool DepthTransfer_Dx11::Dispatch(");
    const std::string body = Slice(dt, start, dt.find("\n}\n", start));
    const size_t save = body.find("InContext->CSGetShader(previousShader.GetAddressOf()");
    const size_t saveSrv = body.find("InContext->CSGetShaderResources(0, 1, previousSRV.GetAddressOf());");
    const size_t saveUav = body.find("InContext->CSGetUnorderedAccessViews(0, 1, previousUAV.GetAddressOf());");
    const size_t set = body.find("InContext->CSSetShader(_computeShader, nullptr, 0);");
    const size_t run = body.find("InContext->Dispatch(dispatchWidth, dispatchHeight, 1);");
    const size_t restore =
        body.find("InContext->CSSetShader(previousShader.Get(), previousClasses, previousClassCount);");
    CHECK(save != std::string::npos && saveSrv != std::string::npos && saveUav != std::string::npos);
    CHECK(set != std::string::npos && run != std::string::npos && restore != std::string::npos);
    CHECK(save < set && saveSrv < set && saveUav < set && set < run && run < restore);
    CHECK(body.find("CSSetShaderResources(0, 1, previousSRV.GetAddressOf());", run) != std::string::npos);
    CHECK(body.find("CSSetUnorderedAccessViews(0, 1, previousUAV.GetAddressOf(), nullptr);", run) != std::string::npos);
    CHECK(body.find("SAFE_RELEASE(previousClasses[i]);", restore) != std::string::npos);
    CHECK(body.find("nullSRV") == std::string::npos && body.find("nullUAV") == std::string::npos);
    std::printf("Test 3 done\n");
}

static void Test4_Destructors()
{
    const std::string shader = ReadSource("OptiScaler/shaders/Shader_Dx11.cpp");
    const std::string rcas = ReadSource("OptiScaler/shaders/rcas/RCAS_Dx11.cpp");
    CHECK(!shader.empty() && !rcas.empty());
    CHECK(shader.find("SAFE_RELEASE(_currentInResource)") == std::string::npos);
    CHECK(shader.find("SAFE_RELEASE(_currentOutResource)") == std::string::npos);
    CHECK(shader.find("SAFE_RELEASE(_buffer);") != std::string::npos);
    CHECK(shader.find("SAFE_RELEASE(_uavOutput);") != std::string::npos);
    CHECK(rcas.find("SAFE_RELEASE(_currentMotionVectors)") == std::string::npos);
    CHECK(rcas.find("SAFE_RELEASE(_currentDepth)") == std::string::npos);
    CHECK(rcas.find("SAFE_RELEASE(_srvDepth);") != std::string::npos);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_Policy();
    Test2_Bridge();
    Test3_DepthTransfer();
    Test4_Destructors();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
