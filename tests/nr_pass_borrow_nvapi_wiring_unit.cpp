// Pass borrowing's NvAPI wiring (upstream port step 5, Task 2).
//
// hkNvAPI_QueryInterface hands NrPassBorrow::WrapInterface the four CuModule entry points the NR runtime launches its
// kernels through, wherever they come from: the driver, or on Linux the fork's CuModule bridge (upstream never sees the
// bridge, so borrowing would be "hook not installed" there), in both the External FG branch and the normal one.
// Rule §4: the bridge's ID test, gates and kill switch stay first and unchanged; no other interface is touched.
//
// g++ -std=c++20 -Wall -Wextra -IOptiScaler/nvapi tests/nr_pass_borrow_nvapi_wiring_unit.cpp -o /tmp/nrpbw &&
// /tmp/nrpbw

#include "NvApiCuModulePolicy.h"

#include <cstdio>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

static int g_failures = 0;
#define CHECK(cond, msg)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                              \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static std::string ReadFile(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static size_t Count(const std::string& text, const std::string& what)
{
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++n;
    return n;
}

// The body of hkNvAPI_QueryInterface, split at the end of the External FG branch.
struct Hook
{
    std::string external, normal;
    bool ok = false;
};
static Hook ReadHook()
{
    Hook h;
    const auto src = ReadFile("OptiScaler/nvapi/NvApiHooks.cpp");
    const auto begin = src.find("void* __stdcall NvApiHooks::hkNvAPI_QueryInterface(unsigned int InterfaceId)");
    const auto end = src.find("void NvApiHooks::Hook(HMODULE nvapiModule)");
    if (begin == std::string::npos || end == std::string::npos || begin >= end)
        return h;
    const auto body = src.substr(begin, end - begin);
    const auto split = body.find("if (!o_NvAPI_QueryInterface)\n        if (Config::Instance()->UseFakenvapi");
    if (split == std::string::npos)
        return h;
    h.external = body.substr(0, split);
    h.normal = body.substr(split);
    h.ok = h.external.find("if (State::Instance().externalFrameGeneration)") != std::string::npos;
    return h;
}

// Test 1: the bridge's function is wrapped in both branches; no bare "return cuFunc;" is left.
static void TestBridgeWrapped(const Hook& h)
{
    std::printf("Test 1: the Linux CuModule bridge's functions are wrapped\n");
    const std::string wrapped = "return NrPassBorrow::WrapInterface(InterfaceId, cuFunc);";
    CHECK(Count(h.external, wrapped) == 1, "External FG branch wraps the bridge's function");
    CHECK(Count(h.normal, wrapped) == 1, "normal branch wraps the bridge's function");
    CHECK(Count(h.external + h.normal, "return cuFunc;") == 0, "no unwrapped bridge return is left");
}

// Test 2: the driver's own function is wrapped at the end of both branches (the Windows path).
static void TestDriverWrapped(const Hook& h)
{
    std::printf("Test 2: the driver's functions are wrapped\n");
    const std::regex externalTail(
        R"(return NrPassBorrow::WrapInterface\(InterfaceId,\s*o_NvAPI_QueryInterface \? o_NvAPI_QueryInterface\(InterfaceId\) : nullptr\);\s*\})");
    CHECK(std::regex_search(h.external, externalTail), "External FG branch wraps the real function it forwards");
    CHECK(h.normal.find("return NrPassBorrow::WrapInterface(InterfaceId, functionPointer);\n}") != std::string::npos,
          "normal branch wraps the function it returns last");
    CHECK(Count(h.external + h.normal, "NrPassBorrow::WrapInterface(") == 4, "exactly four wrap points");
}

// Test 3: rule §4 order: the bridge's ID test still runs before the wrap, and the Reflex / SetFlipConfig / DRS /
// GetArchInfo answers return before any wrap point, so no other interface can reach the module.
static void TestOrder(const Hook& h)
{
    std::printf("Test 3: wrap order leaves other interfaces alone\n");
    const auto bridge = h.normal.find("NvApiCuModuleBridge::TryResolveInterface(InterfaceId, o_NvAPI_QueryInterface)");
    const auto wrapBridge = h.normal.find("NrPassBorrow::WrapInterface(InterfaceId, cuFunc)");
    const auto reflex = h.normal.find("ReflexHooks::getHookedReflex(InterfaceId)");
    const auto arch = h.normal.find("return &hkNvAPI_GPU_GetArchInfo;");
    const auto drs = h.normal.find("return &hkNvAPI_DRS_GetSetting;");
    const auto flip = h.normal.find("return reinterpret_cast<void*>(&hkNvAPI_D3D12_SetFlipConfig);");
    const auto wrapLast = h.normal.find("NrPassBorrow::WrapInterface(InterfaceId, functionPointer)");
    CHECK(bridge != std::string::npos && wrapBridge != std::string::npos && bridge < wrapBridge,
          "the bridge resolves (its own ID test, gates, kill switch) before its result is wrapped");
    CHECK(flip != std::string::npos && flip < bridge, "SetFlipConfig answers before the bridge, as before");
    CHECK(reflex != std::string::npos && wrapBridge < reflex && reflex < wrapLast,
          "Reflex returns its own hooks before the last wrap point");
    CHECK(arch != std::string::npos && drs != std::string::npos && arch < wrapLast && drs < wrapLast,
          "GetArchInfo / DRS hooks return before the last wrap point");
    const auto extDrs = h.external.find("return &hkNvAPI_DRS_GetSetting;");
    const auto extFlip = h.external.find("return reinterpret_cast<void*>(&hkNvAPI_D3D12_SetFlipConfig);");
    const auto extWrap = h.external.find("NrPassBorrow::WrapInterface(");
    CHECK(extDrs < extWrap && extFlip < extWrap, "External FG: DRS and SetFlipConfig answer before any wrap");
}

// Test 4: the module wraps exactly the four CuModule ids the bridge provides, and passes everything else through.
static void TestModuleIds()
{
    std::printf("Test 4: the module's ids are the bridge's CuModule ids\n");
    const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
    const std::regex ids(
        R"(kCreateFunction = 0x([0-9a-fA-F]+), kDestroyFunction = 0x([0-9a-fA-F]+), kDestroyModule = 0x([0-9a-fA-F]+),\s*kLaunch = 0x([0-9a-fA-F]+);)");
    std::smatch m;
    CHECK(std::regex_search(src, m, ids), "the module's id constants are found");
    if (m.size() == 5)
    {
        CHECK(std::stoul(m[1], nullptr, 16) == NvApiCuModulePolicy::kIdCreateCuFunction, "CreateCuFunction");
        CHECK(std::stoul(m[2], nullptr, 16) == NvApiCuModulePolicy::kIdDestroyCuFunction, "DestroyCuFunction");
        CHECK(std::stoul(m[3], nullptr, 16) == NvApiCuModulePolicy::kIdDestroyCuModule, "DestroyCuModule");
        CHECK(std::stoul(m[4], nullptr, 16) == NvApiCuModulePolicy::kIdLaunchCuKernelChain, "LaunchCuKernelChain");
    }
    const auto begin = src.find("void* WrapInterface(uint32_t id, void* original)");
    const auto end = src.find("unsigned TakeRetired(", begin);
    CHECK(begin != std::string::npos && end != std::string::npos, "WrapInterface found");
    if (begin != std::string::npos && end != std::string::npos)
    {
        const auto body = src.substr(begin, end - begin);
        CHECK(body.find("if (!original)\n        return original;") != std::string::npos,
              "a missing function stays missing (the kill switch and dxvk-nvapi's gaps are unchanged)");
        CHECK(body.find("default:\n        return original;") != std::string::npos,
              "any other id comes back unchanged");
        CHECK(Count(body, "case k") == 4, "four ids are wrapped");
    }
}

// Test 5: the module's log goes to OptiScaler's log.
static void TestLog()
{
    std::printf("Test 5: borrow log is routed\n");
    const auto src = ReadFile("OptiScaler/nvapi/NvApiHooks.cpp");
    const auto hook = src.find("void NvApiHooks::Hook(HMODULE nvapiModule)");
    const auto setLog = src.find("NrPassBorrow::SetLog(", hook);
    const auto detour = src.find("DetourAttach(&(PVOID&) o_NvAPI_QueryInterface", hook);
    CHECK(hook != std::string::npos && setLog != std::string::npos && setLog < detour,
          "SetLog is installed in Hook before the detour");
    CHECK(src.find("\"DLSS-NR pass borrow: {}\"") != std::string::npos, "log lines carry the borrow prefix");
}

// Test 6: Unhook clears the borrow log callback after the detour is detached/committed, so a detached runtime hash
// thread cannot call into OptiScaler's torn-down logger.
static void TestUnhookLog()
{
    std::printf("Test 6: Unhook drops the borrow log callback\n");
    const auto src = ReadFile("OptiScaler/nvapi/NvApiHooks.cpp");
    const auto begin = src.find("void NvApiHooks::Unhook()");
    const auto end = begin == std::string::npos ? std::string::npos : src.find("\n}\n", begin);
    CHECK(begin != std::string::npos && end != std::string::npos, "Unhook body found");
    if (begin == std::string::npos || end == std::string::npos)
        return;
    const auto body = src.substr(begin, end - begin);
    const auto detach = body.find("DetourDetach(&(PVOID&) o_NvAPI_QueryInterface, hkNvAPI_QueryInterface);");
    const auto commit = body.find("DetourTransactionCommit();");
    const auto clear = body.find("NrPassBorrow::SetLog(nullptr);");
    CHECK(detach != std::string::npos, "Unhook detaches NvAPI_QueryInterface");
    CHECK(commit != std::string::npos, "Unhook commits the detour transaction");
    CHECK(clear != std::string::npos, "Unhook clears NrPassBorrow's log callback");
    CHECK(detach < commit && commit < clear, "SetLog(nullptr) runs after detach/commit");
}

int main()
{
    const auto hook = ReadHook();
    CHECK(hook.ok, "hkNvAPI_QueryInterface found and split (run from the repository root)");
    if (!hook.ok)
    {
        std::printf("FAILED: hook not found\n");
        return 1;
    }
    TestBridgeWrapped(hook);
    TestDriverWrapped(hook);
    TestOrder(hook);
    TestModuleIds();
    TestLog();
    TestUnhookLog();
    if (g_failures)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("ALL PASS (6 tests)\n");
    return 0;
}
