// Linux SetFlipConfig stub policy (ShyVortex/DLSS-Unlocked#77).
// Build and run from the repository root (the wiring checks read the real sources):
//   g++ -std=c++20 tests/linux_flipconfig_policy_unit.cpp -o /tmp/linux_flipconfig && /tmp/linux_flipconfig

#include "../OptiScaler/nvapi/LinuxFlipConfigPolicy.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>

using namespace LinuxFlipConfigPolicy;

namespace
{

std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void TestAutoDefault()
{
    // auto: no stub, so Streamline 2.14+ paces the generated frames itself (RTX 40 unlocker, RTX 20/30 mod at 3X+,
    // plain DLSS-G), in and outside External FG mode.
    assert(!StubWhenMissing(std::nullopt, false));
    // auto keeps the stub for the RTX 20/30 mod at native 2X, the case it was added for (3c6fe874).
    assert(StubWhenMissing(std::nullopt, true));
    std::puts("PASS 1: auto withholds the stub unless the RTX 20/30 mod runs native 2X");
}

void TestExplicit()
{
    assert(StubWhenMissing(true, false));
    assert(StubWhenMissing(true, true));
    assert(!StubWhenMissing(false, false));
    assert(!StubWhenMissing(false, true));
    std::puts("PASS 2: an explicit setting always wins");
}

void TestNative2X()
{
    assert(ModRunsNative2X(true, 1, false));
    assert(!ModRunsNative2X(false, 1, false)); // no RTX 20/30 mod
    assert(!ModRunsNative2X(true, 1, true));   // dynamic MFG goes past 2X
    assert(!ModRunsNative2X(true, 3, false));  // 4X: interpolates without the stub (o-qn, sdli1995 0.4.3)
    assert(!ModRunsNative2X(true, 5, false));
    assert(!ModRunsNative2X(true, 0, false)); // 0 = the runtime's default ceiling, above 2X
    std::puts("PASS 5: native 2X means the RTX 20/30 mod at AmpereMfgMaxFrames=1 without dynamic MFG");
}

void TestExternalMode()
{
    // External FG mode: auto keeps the stub the RTX 20/30 unlocker was given (3c6fe874); only false withholds it.
    assert(StubWhenMissingInExternalMode(std::nullopt));
    assert(StubWhenMissingInExternalMode(true));
    assert(!StubWhenMissingInExternalMode(false));
    std::puts("PASS 4: External FG mode keeps the stub unless it is explicitly turned off");
}

void TestId() { assert(kIdSetFlipConfig == 0xF3148C42u); }

void TestWiring()
{
    const std::string hooks = ReadSource("OptiScaler/nvapi/NvApiHooks.cpp");
    const std::string cfgH = ReadSource("OptiScaler/Config.h");
    const std::string cfgCpp = ReadSource("OptiScaler/Config.cpp");
    const std::string ini = ReadSource("OptiScaler.ini");
    assert(!hooks.empty() && !cfgH.empty() && !cfgCpp.empty() && !ini.empty());

    // The External branch decides only through StubWhenMissingInExternalMode, after the real function is returned;
    // the non-External Linux branch decides through StubWhenMissing.
    const size_t qi = hooks.find("void* __stdcall NvApiHooks::hkNvAPI_QueryInterface(");
    const size_t externalEnd = hooks.find("if (!o_NvAPI_QueryInterface)", qi);
    const size_t disableFm = hooks.find("FlipMetering is disabled", qi);
    const size_t policy = hooks.find("LinuxFlipConfigPolicy::StubWhenMissing(", qi);
    assert(qi != std::string::npos && externalEnd != std::string::npos && policy != std::string::npos);
    assert(policy > externalEnd && policy > disableFm);
    const std::string external = hooks.substr(qi, externalEnd - qi);
    const size_t extPolicy = external.find("LinuxFlipConfigPolicy::StubWhenMissingInExternalMode(");
    assert(extPolicy != std::string::npos);
    assert(external.find("LinuxFlipConfigPolicy::StubWhenMissing(") == std::string::npos);
    const size_t realReturn = external.find("return realFunc;");
    assert(realReturn != std::string::npos && realReturn < extPolicy);
    assert(external.find("External FG mode ([NvApi] LinuxFlipConfigStub=false)", extPolicy) != std::string::npos);
    assert(hooks.find("FGDLSSGAmpereMfgUnlock.value_or_default()", policy) != std::string::npos);

    // The test switches and the SetReflexSync stub are gone.
    assert(hooks.find("OPTISCALER_TEST_") == std::string::npos);
    assert(hooks.find("hkNvAPI_D3D_SetReflexSync") == std::string::npos);

    // Config: tri-state (auto = unset), loaded and saved under [NvApi], documented with auto as default.
    assert(cfgH.find("CustomOptional<bool, NoDefault> LinuxFlipConfigStub;") != std::string::npos);
    assert(cfgCpp.find("LinuxFlipConfigStub.set_from_config(readBool(\"NvApi\", \"LinuxFlipConfigStub\"))") !=
           std::string::npos);
    assert(cfgCpp.find("ini.SetValue(\"NvApi\", \"LinuxFlipConfigStub\",") != std::string::npos);
    const size_t nvapiSection = ini.find("[NvApi]");
    const size_t key = ini.find("LinuxFlipConfigStub=auto");
    assert(nvapiSection != std::string::npos && key != std::string::npos && key > nvapiSection);
    std::puts("PASS 3: config, INI and NvApiHooks wiring");
}

} // namespace

int main()
{
    TestAutoDefault();
    TestExplicit();
    TestExternalMode();
    TestNative2X();
    TestId();
    TestWiring();
    std::puts("All Linux SetFlipConfig policy tests passed.");
    return 0;
}
