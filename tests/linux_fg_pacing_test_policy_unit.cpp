// Linux Streamline 2.14 DLSS-G pacing test switches (ShyVortex/DLSS-Unlocked#77).
// Build and run from the repository root:
//   g++ -std=c++20 tests/linux_fg_pacing_test_policy_unit.cpp -o /tmp/fg_pacing_test && /tmp/fg_pacing_test

#include "../OptiScaler/nvapi/LinuxFgPacingTestPolicy.h"

#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

using namespace LinuxFgPacingTestPolicy;

namespace
{

void TestEnvSwitch()
{
    assert(!EnvSwitchOn(nullptr));
    assert(!EnvSwitchOn(""));
    assert(!EnvSwitchOn("0"));
    assert(!EnvSwitchOn("false"));
    assert(!EnvSwitchOn("2"));
    assert(EnvSwitchOn("1"));
    assert(EnvSwitchOn("TRUE"));
    assert(EnvSwitchOn(" on "));
    assert(EnvSwitchOn("Yes"));
    std::puts("PASS 1: environment switch parsing");
}

void TestFlipConfigGate()
{
    // Only switch on + Linux/vkd3d + no real function withholds the stub.
    assert(ShouldWithholdFlipConfigStub(true, true, false));
    assert(!ShouldWithholdFlipConfigStub(false, true, false)); // default: stub stays
    assert(!ShouldWithholdFlipConfigStub(true, false, false)); // Windows: never touched
    assert(!ShouldWithholdFlipConfigStub(true, true, true));   // real driver function wins
    std::puts("PASS 2: SetFlipConfig stub gate");
}

void TestReflexSyncGate()
{
    assert(ShouldProvideReflexSyncStub(true, false, true, false));
    assert(!ShouldProvideReflexSyncStub(false, false, true, false)); // default: unchanged
    assert(!ShouldProvideReflexSyncStub(true, true, true, false));   // External FG mode untouched
    assert(!ShouldProvideReflexSyncStub(true, false, false, false)); // Windows: never touched
    assert(!ShouldProvideReflexSyncStub(true, false, true, true));   // real function wins
    std::puts("PASS 3: SetReflexSync stub gate");
}

void TestLogThrottle()
{
    assert(!ShouldLogCall(0));
    for (uint64_t i = 1; i <= 5; ++i)
        assert(ShouldLogCall(i));
    assert(!ShouldLogCall(6));
    assert(ShouldLogCall(10));
    assert(!ShouldLogCall(11));
    assert(!ShouldLogCall(20));
    assert(ShouldLogCall(100));
    assert(ShouldLogCall(1000));
    assert(!ShouldLogCall(1001));
    std::puts("PASS 4: log throttle");
}

void TestDescribe()
{
    assert(DescribeReflexSync(nullptr) == "params=null");

    ReflexSyncParamsV1 p {};
    p.version = kReflexSyncParamsVer1;
    p.flags = 1u;
    p.vblankIntervalUs = 6944;
    p.timeInQueueUs = -120;
    p.timeInQueueUsTarget = 500;
    p.fgMultiplier = 4;
    p.dfgMaxMultiplier = 0;
    p.dfgTargetFps = 0;
    const std::string s = DescribeReflexSync(&p);
    assert(s.find("enable=1 disable=0") != std::string::npos);
    assert(s.find("vblankIntervalUs=6944") != std::string::npos);
    assert(s.find("timeInQueueUs=-120") != std::string::npos);
    assert(s.find("fgMultiplier=4") != std::string::npos);

    // Field offsets match Streamline's layout.
    assert(offsetof(ReflexSyncParamsV1, fgMultiplier) == 20);
    assert(offsetof(ReflexSyncParamsV1, dfgMaxMultiplier) == 21);
    assert(offsetof(ReflexSyncParamsV1, dfgTargetFps) == 24);
    assert(kReflexSyncParamsVer1 == 0x00010030u);

    uint32_t unknown = 0x00020030u;
    assert(DescribeReflexSync(&unknown).find("unknown version") != std::string::npos);
    std::puts("PASS 5: SetReflexSync parameter decoding");
}

void TestIds()
{
    assert(kIdSetReflexSync == 0xB9F6FAFFu);
    assert(kIdSetFlipConfig == 0xF3148C42u);
    std::puts("PASS 6: interface IDs");
}

// Run from the repository root: reads the real source.
std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void TestWiring()
{
    const std::string src = ReadSource("OptiScaler/nvapi/NvApiHooks.cpp");
    assert(!src.empty());

    const size_t qi = src.find("void* __stdcall NvApiHooks::hkNvAPI_QueryInterface(");
    const size_t externalEnd = src.find("if (!o_NvAPI_QueryInterface)", qi);
    const size_t linuxStub = src.find("NvAPI_D3D12_SetFlipConfig unimplemented on Linux", qi);
    const size_t withhold = src.find("ShouldWithholdFlipConfigStub(", qi);
    const size_t reflexSync = src.find("ShouldProvideReflexSyncStub(", qi);
    const size_t cuBridge = src.find("NvApiCuModuleBridge::TryResolveInterface", externalEnd);
    assert(qi != std::string::npos && externalEnd != std::string::npos);
    assert(linuxStub != std::string::npos && withhold != std::string::npos && reflexSync != std::string::npos);

    // Both switches live only in the non-External path, and before the CuModule bridge (which must keep
    // resolving only its own IDs, rule 4).
    assert(withhold > externalEnd && withhold < linuxStub);
    assert(reflexSync > linuxStub && reflexSync < cuBridge);
    assert(src.substr(qi, externalEnd - qi).find("LinuxFgPacingTestPolicy") == std::string::npos);

    // The switches are read from the environment only.
    assert(src.find("TestSwitchOn(LinuxFgPacingTestPolicy::kEnvNoFlipConfigStub)") != std::string::npos);
    assert(src.find("TestSwitchOn(LinuxFgPacingTestPolicy::kEnvReflexSyncStub)") != std::string::npos);
    std::puts("PASS 7: NvApiHooks wiring");
}

} // namespace

int main()
{
    TestEnvSwitch();
    TestFlipConfigGate();
    TestReflexSyncGate();
    TestLogThrottle();
    TestDescribe();
    TestIds();
    TestWiring();
    std::puts("All Linux FG pacing test policy tests passed.");
    return 0;
}
