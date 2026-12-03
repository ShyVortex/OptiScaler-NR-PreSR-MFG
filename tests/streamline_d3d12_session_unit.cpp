#include "../OptiScaler/proxies/StreamlineSessionPolicy.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// OptiScaler's own D3D12 Streamline session (StreamlineProxy), adapted from upstream wilsjo2 44b6e5e5 / 8de756cf
// (FG-STREAMLINE-FAILED-SESSION-RELEASE.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/streamline_d3d12_session_unit tests/streamline_d3d12_session_unit.cpp
//   /tmp/streamline_d3d12_session_unit
//
// Validates:
// 1. Policy: a half-made session is released; slShutdown only for an owned session with a resolved export;
//    CreateSwapchain uses Streamline only when the session is ready or was just made with a device.
// 2. InitWithD3D12: a failed slInit returns at once and owns nothing; a successful one takes ownership; a failed bind
//    or Reflex options releases the session through ShutdownD3D12. The raw Shutdown() accessor is gone.
// 3. DLSSG_Dx12: both CreateSwapchain variants decide through the policy before any Streamline call; Shutdown uses
//    ShutdownD3D12; EvaluateState is gated on IsD3D12Inited.
// 4. No upstream MessageBox / std::exit path exists in the proxy (the fork never had it).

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

static size_t Count(const std::string& text, const std::string& what)
{
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++n;
    return n;
}

static void Test1_Policy()
{
    using namespace StreamlineSessionPolicy;
    CHECK(ReleaseAfterInit(true, false));
    CHECK(!ReleaseAfterInit(true, true));
    CHECK(!ReleaseAfterInit(false, false));

    CHECK(MayShutdown(true, true));
    CHECK(!MayShutdown(false, true));
    CHECK(!MayShutdown(true, false));

    CHECK(SwapchainMayUseStreamline(true, false, false));
    CHECK(SwapchainMayUseStreamline(false, true, true));
    CHECK(!SwapchainMayUseStreamline(false, true, false));
    // The old code went on to call Streamline here.
    CHECK(!SwapchainMayUseStreamline(false, false, false));
    std::printf("Test 1 done\n");
}

static void Test2_Proxy()
{
    const std::string proxy = ReadSource("OptiScaler/proxies/Streamline_Proxy.h");
    CHECK(!proxy.empty());
    CHECK(proxy.find("#include <proxies/StreamlineSessionPolicy.h>") != std::string::npos);
    CHECK(proxy.find("static PFN_slShutdown Shutdown()") == std::string::npos);
    CHECK(proxy.find("inline static bool _ownsD3D12Session = false;") != std::string::npos);

    const size_t init = proxy.find("static bool InitWithD3D12(ID3D12Device* device)");
    const size_t initEnd = proxy.find("static void ShutdownD3D12()", init);
    const std::string body = Slice(proxy, init, initEnd);
    CHECK(!body.empty());

    const size_t call = body.find("auto initResult = StreamlineProxy::Init()(pref, sl::kSDKVersion);");
    const size_t failed = body.find("if (initResult != sl::Result::eOk)");
    const size_t owns = body.find("_ownsD3D12Session = true;");
    const size_t bind = body.find("SetD3DDeviceAndBind(device)");
    const size_t release = body.find("StreamlineSessionPolicy::ReleaseAfterInit(true, _isD3D12Inited)");
    CHECK(call != std::string::npos && failed != std::string::npos && owns != std::string::npos);
    CHECK(bind != std::string::npos && release != std::string::npos);
    CHECK(call < failed && failed < owns && owns < bind && bind < release);
    CHECK(Slice(body, failed, owns).find("return false;") != std::string::npos);
    CHECK(Slice(body, release, std::string::npos).find("ShutdownD3D12();") != std::string::npos);

    const std::string shutdown = Slice(proxy, initEnd, proxy.find("static bool InitWithD3D11(", initEnd));
    const size_t gate =
        shutdown.find("StreamlineSessionPolicy::MayShutdown(_ownsD3D12Session, _slShutdown != nullptr)");
    const size_t sl = shutdown.find("_slShutdown();");
    CHECK(gate != std::string::npos && sl != std::string::npos && gate < sl);
    CHECK(shutdown.find("_ownsD3D12Session = false;") != std::string::npos);
    CHECK(shutdown.find("_isD3D12Inited = false;") != std::string::npos);
    std::printf("Test 2 done\n");
}

static void Test3_Dlssg()
{
    const std::string dlssg = ReadSource("OptiScaler/framegen/dlssg/DLSSG_Dx12.cpp");
    CHECK(!dlssg.empty());
    CHECK(dlssg.find("StreamlineProxy::Shutdown()") == std::string::npos);
    CHECK(Count(dlssg, "StreamlineSessionPolicy::SwapchainMayUseStreamline(") == 2);

    for (const char* name : { "bool DLSSG_Dx12::CreateSwapchain(", "bool DLSSG_Dx12::CreateSwapchain1(" })
    {
        const size_t start = dlssg.find(name);
        const std::string body = Slice(dlssg, start, dlssg.find("\n}\n", start));
        CHECK(!body.empty());
        const size_t decide = body.find("StreamlineSessionPolicy::SwapchainMayUseStreamline(");
        const size_t first = body.find("StreamlineProxy::UpgradeInterface()");
        CHECK(decide != std::string::npos && first != std::string::npos && decide < first);
        CHECK(body.find("if (State::Instance().currentD3D12Device != nullptr &&") == std::string::npos);
    }

    const size_t shutdown = dlssg.find("bool DLSSG_Dx12::Shutdown()");
    CHECK(Slice(dlssg, shutdown, dlssg.find("\n}\n", shutdown)).find("StreamlineProxy::ShutdownD3D12();") !=
          std::string::npos);

    const size_t evaluate = dlssg.find("void DLSSG_Dx12::EvaluateState(");
    const std::string evaluateHead = Slice(dlssg, evaluate, evaluate == std::string::npos ? evaluate : evaluate + 600);
    CHECK(evaluateHead.find("if (!StreamlineProxy::IsD3D12Inited() || state.currentFGSwapchain == nullptr)") !=
          std::string::npos);
    CHECK(evaluateHead.find("!StreamlineProxy::LoadStreamline()") == std::string::npos);
    std::printf("Test 3 done\n");
}

static void Test4_NoExit()
{
    const std::string proxy = ReadSource("OptiScaler/proxies/Streamline_Proxy.h");
    CHECK(proxy.find("std::exit") == std::string::npos);
    CHECK(proxy.find("MessageBox") == std::string::npos);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_Policy();
    Test2_Proxy();
    Test3_Dlssg();
    Test4_NoExit();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
