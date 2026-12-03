#include "../OptiScaler/proxies/NgxDriverShutdown.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// The NVIDIA driver's NGX core exports NVSDK_NGX_*_Shutdown1 with a second argument: a pointer to a 32-bit word it
// writes during shutdown. OptiScaler called it with the device only, so the driver wrote through whatever the second
// argument register held (SR-NGX-SHUTDOWN1-OUTPUT-ARGUMENT.md, upstream wilsjo2 7cd3e6c4).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/ngx_shutdown1_signature_unit tests/ngx_shutdown1_signature_unit.cpp
//   /tmp/ngx_shutdown1_signature_unit
//
// Validates:
// 1. NgxDriverShutdown::Call hands the driver a valid, zeroed word and the device unchanged, and returns its result.
// 2. NVNGX_Proxy.h declares the driver form (device + unsigned int*) for D3D11, D3D12 and Vulkan and uses it for the
//    module members, the GetProcAddress casts and the accessors.
// 3. Every call into the driver's Shutdown1 (NVNGX_DLSS_Dx11/Dx12/Vk.cpp) goes through NgxDriverShutdown::Call.
// 4. The one-argument forms stay where the callee really takes one argument: the FG replacement DLLs
//    (PFN_D3D12_Shutdown1 / PFN_VULKAN_Shutdown1 in Nvngx_DllProxy) and the NR runtime's own export
//    (DlssNr_CompatibilityRuntime).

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

static size_t Count(const std::string& text, const std::string& what)
{
    size_t n = 0;
    for (size_t at = text.find(what); at != std::string::npos; at = text.find(what, at + what.size()))
        ++n;
    return n;
}

struct FakeDevice
{
    int id = 0;
};

static FakeDevice* g_seenDevice = nullptr;
static unsigned int* g_seenState = nullptr;
static unsigned int g_stateBefore = 0xFFFFFFFFu;

// Behaves like the driver: reads the device and stores a word through the second argument.
static int FakeDriverShutdown1(FakeDevice* device, unsigned int* outState)
{
    g_seenDevice = device;
    g_seenState = outState;
    if (outState != nullptr)
    {
        g_stateBefore = *outState;
        *outState = 0xDEADBEEFu;
    }
    return 7;
}

static void Test1_Call()
{
    FakeDevice device { 42 };
    const int result = NgxDriverShutdown::Call(&FakeDriverShutdown1, &device);
    CHECK(result == 7);
    CHECK(g_seenDevice == &device);
    CHECK(g_seenState != nullptr);
    CHECK(g_stateBefore == 0u);

    // A null device is passed through as is (ShutdownDx12 may stop without a requested device).
    NgxDriverShutdown::Call(&FakeDriverShutdown1, static_cast<FakeDevice*>(nullptr));
    CHECK(g_seenDevice == nullptr);
    CHECK(g_seenState != nullptr);
    std::printf("Test 1 done\n");
}

static void Test2_ProxyDeclarations()
{
    const std::string proxy = ReadSource("OptiScaler/proxies/NVNGX_Proxy.h");
    CHECK(!proxy.empty());
    CHECK(proxy.find("#include <proxies/NgxDriverShutdown.h>") != std::string::npos);

    const struct
    {
        const char* api;
        const char* device;
    } apis[] = { { "D3D11", "ID3D11Device* InDevice" },
                 { "D3D12", "ID3D12Device* InDevice" },
                 { "VULKAN", "VkDevice InDevice" } };

    for (const auto& a : apis)
    {
        const std::string api = a.api;
        const std::string driverType = "PFN_" + api + "_DriverShutdown1";
        CHECK(proxy.find("typedef NVSDK_NGX_Result (*" + driverType + ")(" + a.device +
                         ", unsigned int* OutShutdownState);") != std::string::npos);
        CHECK(proxy.find("    " + driverType + " " + api + "_Shutdown1 = nullptr;") != std::string::npos);
        CHECK(proxy.find("(" + driverType + ") KernelBaseProxy::GetProcAddress_()") != std::string::npos);
        CHECK(proxy.find("static " + driverType + " " + api + "_Shutdown1()") != std::string::npos);
        // The one-argument type is no longer used for the driver module.
        CHECK(proxy.find("    PFN_" + api + "_Shutdown1 " + api + "_Shutdown1 = nullptr;") == std::string::npos);
        CHECK(proxy.find("static PFN_" + api + "_Shutdown1 " + api + "_Shutdown1()") == std::string::npos);
    }
    std::printf("Test 2 done\n");
}

static void Test3_Callers()
{
    const std::string dx11 = ReadSource("OptiScaler/inputs/NVNGX_DLSS_Dx11.cpp");
    const std::string dx12 = ReadSource("OptiScaler/inputs/NVNGX_DLSS_Dx12.cpp");
    const std::string vk = ReadSource("OptiScaler/inputs/NVNGX_DLSS_Vk.cpp");
    CHECK(!dx11.empty() && !dx12.empty() && !vk.empty());

    CHECK(dx11.find("NgxDriverShutdown::Call(NVNGXProxy::D3D11_Shutdown1(), InDevice);") != std::string::npos);
    CHECK(vk.find("NgxDriverShutdown::Call(NVNGXProxy::VULKAN_Shutdown1(), InDevice);") != std::string::npos);
    CHECK(Count(dx12, "NgxDriverShutdown::Call(stopDevice, requestedDevice)") == 2);

    for (const std::string* source : { &dx11, &dx12, &vk })
    {
        CHECK(source->find("Shutdown1()(") == std::string::npos);
        CHECK(source->find("stopDevice(requestedDevice)") == std::string::npos);
    }

    // ShutdownDx12 still picks exactly one entry point.
    CHECK(dx12.find("if (requestedDevice && stopDevice)") != std::string::npos);
    CHECK(dx12.find("else if (stop)") != std::string::npos);
    std::printf("Test 3 done\n");
}

static void Test4_OneArgumentCalleesUnchanged()
{
    const std::string proxy = ReadSource("OptiScaler/proxies/NVNGX_Proxy.h");
    CHECK(proxy.find("typedef NVSDK_NGX_Result (*PFN_D3D12_Shutdown1)(ID3D12Device* InDevice);") != std::string::npos);
    CHECK(proxy.find("typedef NVSDK_NGX_Result (*PFN_VULKAN_Shutdown1)(VkDevice InDevice);") != std::string::npos);

    const std::string dllProxy = ReadSource("OptiScaler/framegen/nvngx/Nvngx_DllProxy.h");
    CHECK(dllProxy.find("PFN_D3D12_Shutdown1 _DLSSG_D3D12_Shutdown1") != std::string::npos);
    CHECK(dllProxy.find("PFN_VULKAN_Shutdown1 _DLSSG_VULKAN_Shutdown1") != std::string::npos);

    const std::string compat = ReadSource("OptiScaler/dlssnr/DlssNr_CompatibilityRuntime.cpp");
    CHECK(compat.find("using Shutdown = NVSDK_NGX_Result (*)(ID3D12Device*);") != std::string::npos);
    CHECK(compat.find("module->shutdown(device)") != std::string::npos);
    CHECK(compat.find("NgxDriverShutdown") == std::string::npos);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_Call();
    Test2_ProxyDeclarations();
    Test3_Callers();
    Test4_OneArgumentCalleesUnchanged();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
