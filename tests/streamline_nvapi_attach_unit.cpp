#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/proxies/StreamlineNvApiPolicy.h"

// NVAPI is hooked before OptiScaler's own Streamline session runs slInit
// (docs/issues/FG/FG-OWN-STREAMLINE-NVAPI-NOT-HOOKED.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/streamline_nvapi_attach_unit tests/streamline_nvapi_attach_unit.cpp
//   /tmp/streamline_nvapi_attach_unit
//
// Validates:
// 1. ShouldAttachNvApi: NVIDIA and not yet hooked only.
// 2. InitWithD3D12 and InitWithD3D11 call AttachNvApiBeforeOwnStreamline after the init lock and before
//    LoadStreamline, DisableChecks (D3D12 only) and slInit.
// 3. AttachNvApiBeforeOwnStreamline decides through the policy, checks NvApiHooks::o_NvAPI_QueryInterface and
//    attaches through LoadNvApi() (no second hook path).

static int g_failures = 0;

static void Check(bool condition, const std::string& label)
{
    std::printf("%s: %s\n", condition ? "PASS" : "FAIL", label.c_str());
    if (!condition)
        ++g_failures;
}

static std::string ReadSource(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Body of the first function whose signature contains `signature`, from its opening brace to the matching close.
static std::string FunctionBody(const std::string& source, const std::string& signature)
{
    const auto start = source.find(signature);
    if (start == std::string::npos)
        return {};
    const auto open = source.find('{', start);
    if (open == std::string::npos)
        return {};
    int depth = 0;
    for (size_t i = open; i < source.size(); ++i)
    {
        if (source[i] == '{')
            ++depth;
        else if (source[i] == '}' && --depth == 0)
            return source.substr(open, i - open + 1);
    }
    return {};
}

static void CheckInitOrder(const std::string& proxy, const char* name, bool expectsDisableChecks)
{
    const std::string body = FunctionBody(proxy, std::string("static bool ") + name + "(");
    const std::string label = name;
    Check(!body.empty(), label + " found");

    const auto lock = body.find("std::lock_guard<std::recursive_mutex> initLock(_initMutex)");
    const auto attach = body.find("LibraryLoadHooks::AttachNvApiBeforeOwnStreamline();");
    const auto load = body.find("StreamlineProxy::LoadStreamline()");
    const auto disable = body.find("State::DisableChecks(");
    const auto init = body.find("StreamlineProxy::Init()(");

    Check(attach != std::string::npos, label + " attaches NVAPI");
    Check((disable != std::string::npos) == expectsDisableChecks, label + " DisableChecks presence as expected");
    Check(lock != std::string::npos && lock < attach, label + " attaches inside the init lock");
    Check(load != std::string::npos && attach < load, label + " attaches before LoadStreamline");
    // InitWithD3D11 runs slInit with checks on; InitWithD3D12 turns them off.
    if (disable != std::string::npos)
        Check(attach < disable, label + " attaches before DisableChecks");
    Check(init != std::string::npos && attach < init, label + " attaches before slInit");
}

int main()
{
    using StreamlineNvApiPolicy::ShouldAttachNvApi;

    // 1. Policy
    static_assert(ShouldAttachNvApi(true, false));
    static_assert(!ShouldAttachNvApi(true, true));
    static_assert(!ShouldAttachNvApi(false, false));
    static_assert(!ShouldAttachNvApi(false, true));
    Check(ShouldAttachNvApi(true, false), "NVIDIA, not hooked: attach");
    Check(!ShouldAttachNvApi(true, true), "NVIDIA, already hooked: leave it");
    Check(!ShouldAttachNvApi(false, false), "other vendor: fakenvapi rules stay, no attach");
    Check(!ShouldAttachNvApi(false, true), "other vendor, hooked: no attach");

    const auto root = std::filesystem::path(__FILE__).parent_path().parent_path();
    const std::string proxy = ReadSource(root / "OptiScaler" / "proxies" / "Streamline_Proxy.h");
    const std::string loadCpp = ReadSource(root / "OptiScaler" / "hooks" / "LibraryLoad_Hooks.cpp");
    const std::string loadH = ReadSource(root / "OptiScaler" / "hooks" / "LibraryLoad_Hooks.h");
    Check(!proxy.empty() && !loadCpp.empty() && !loadH.empty(), "sources read");

    // 2. Call order in both init functions
    Check(proxy.find("#include <hooks/LibraryLoad_Hooks.h>") != std::string::npos,
          "Streamline_Proxy.h includes LibraryLoad_Hooks.h");
    CheckInitOrder(proxy, "InitWithD3D12", true);
    CheckInitOrder(proxy, "InitWithD3D11", false);

    // 3. The helper
    Check(loadH.find("static void AttachNvApiBeforeOwnStreamline();") != std::string::npos, "helper declared");
    const std::string helper = FunctionBody(loadCpp, "void LibraryLoadHooks::AttachNvApiBeforeOwnStreamline()");
    Check(!helper.empty(), "helper defined");
    Check(helper.find("StreamlineNvApiPolicy::ShouldAttachNvApi(") != std::string::npos, "helper uses the policy");
    Check(helper.find("NvApiHooks::o_NvAPI_QueryInterface != nullptr") != std::string::npos,
          "helper reads the hook state");
    Check(helper.find("VendorId::Nvidia") != std::string::npos, "helper checks the vendor");
    Check(helper.find("LoadNvApi();") != std::string::npos, "helper attaches through LoadNvApi()");
    Check(helper.find("NvApiHooks::Hook(") == std::string::npos, "helper adds no second hook path");

    if (g_failures == 0)
        std::puts("All Streamline NVAPI attach tests passed.");
    else
        std::printf("%d check(s) failed.\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
