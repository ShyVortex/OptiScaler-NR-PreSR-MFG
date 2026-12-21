#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

// Regression checks for Ampere MFG internal mode loading the sideloaded mod before Streamline's first slInit
// (docs/issues/FG/FG-ASSETTO-CORSA-OPTIFG-BOOT-CRASH.md).
//
// Build: g++ -std=c++20 -Wall -Wextra -o /tmp/ampere_mfg_streamline_load_order_unit
// tests/ampere_mfg_streamline_load_order_unit.cpp
//        /tmp/ampere_mfg_streamline_load_order_unit

namespace fs = std::filesystem;

static int g_checks = 0;
static int g_failures = 0;

static void Check(bool condition, const char* name)
{
    ++g_checks;
    if (condition)
        std::printf("PASS: %s\n", name);
    else
    {
        ++g_failures;
        std::printf("FAIL: %s\n", name);
    }
}

static fs::path FindRepoRoot()
{
    fs::path here = fs::path(__FILE__);
    if (here.is_relative())
        here = fs::absolute(here);

    for (fs::path dir = here.parent_path(); !dir.empty(); dir = dir.parent_path())
    {
        if (fs::exists(dir / "OptiScaler" / "proxies" / "Streamline_Proxy.h"))
            return dir;
        if (dir == dir.parent_path())
            break;
    }
    return fs::current_path();
}

static std::string ReadSource(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream stream;
    stream << in.rdbuf();
    return stream.str();
}

static std::string Between(const std::string& text, const std::string& from, const std::string& to)
{
    const auto start = text.find(from);
    if (start == std::string::npos)
        return {};
    const auto end = text.find(to, start + from.size());
    if (end == std::string::npos)
        return {};
    return text.substr(start, end - start);
}

static bool Ordered(const std::string& text, const std::string& first, const std::string& second)
{
    const auto firstPos = text.find(first);
    const auto secondPos = text.find(second);
    return firstPos != std::string::npos && secondPos != std::string::npos && firstPos < secondPos;
}

int main()
{
    const fs::path root = FindRepoRoot();
    const std::string proxy = ReadSource(root / "OptiScaler" / "proxies" / "Streamline_Proxy.h");
    const std::string dllmain = ReadSource(root / "OptiScaler" / "dllmain.cpp");

    Check(!proxy.empty(), "read Streamline_Proxy.h");
    Check(!dllmain.empty(), "read dllmain.cpp");

    Check(proxy.find("namespace AmpereMfgLoader") != std::string::npos &&
              proxy.find("void TrySetup();") != std::string::npos,
          "Streamline_Proxy.h forward-declares AmpereMfgLoader::TrySetup");

    const std::string initD3D12 =
        Between(proxy, "static bool InitWithD3D12(ID3D12Device* device)", "static bool InitWithD3D11");
    Check(!initD3D12.empty(), "extract InitWithD3D12");
    Check(Ordered(initD3D12, "if (State::Instance().ampereMfgInternalActive)", "AmpereMfgLoader::TrySetup();") &&
              Ordered(initD3D12, "AmpereMfgLoader::TrySetup();", "if (!StreamlineProxy::LoadStreamline())"),
          "InitWithD3D12 loads the Ampere MFG mod synchronously before LoadStreamline");

    const std::string initD3D11 =
        Between(proxy, "static bool InitWithD3D11(ID3D11Device* device)", "inline static std::recursive_mutex");
    Check(!initD3D11.empty(), "extract InitWithD3D11");
    Check(Ordered(initD3D11, "if (State::Instance().ampereMfgInternalActive)", "AmpereMfgLoader::TrySetup();") &&
              Ordered(initD3D11, "AmpereMfgLoader::TrySetup();", "if (!StreamlineProxy::LoadStreamline())"),
          "InitWithD3D11 loads the Ampere MFG mod synchronously before LoadStreamline");

    const std::string gpuInfo =
        Between(dllmain, "DWORD WINAPI getGpuInfo(LPVOID hModuleVoid)", "BOOL APIENTRY DllMain");
    Check(!gpuInfo.empty(), "extract getGpuInfo");
    Check(Ordered(gpuInfo, "AmpereMfgLoader::TrySetup();", "IdentifyGpu::updateD3d12Capabilities();"),
          "getGpuInfo loads the Ampere MFG mod before the D3D12 capability probe");

    const std::string loaderCpp = ReadSource(root / "OptiScaler" / "framegen" / "dlssg" / "AmpereMfgLoader.cpp");
    Check(!loaderCpp.empty(), "read AmpereMfgLoader.cpp");
    const auto latchPos = loaderCpp.find("s_setupAttempted = true;");
    const auto guardPos = loaderCpp.find("if (!isAmpere && !isTuring)");
    const auto guardEnd = guardPos == std::string::npos ? std::string::npos : loaderCpp.find('\n', guardPos);
    const auto latchCount = [&]
    {
        size_t count = 0;
        for (auto pos = loaderCpp.find("s_setupAttempted = true;"); pos != std::string::npos;
             pos = loaderCpp.find("s_setupAttempted = true;", pos + 1))
            ++count;
        return count;
    }();
    Check(guardPos != std::string::npos && guardEnd != std::string::npos && latchPos != std::string::npos &&
              latchCount == 1 && latchPos > guardEnd,
          "TrySetup latches only after the NVIDIA Turing/Ampere GPU guards so early GPU-info failures can retry");

    std::printf("ampere_mfg_streamline_load_order_unit: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
