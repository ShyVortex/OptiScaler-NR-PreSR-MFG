// Linux SetFlipConfig stub policy (ShyVortex/DLSS-Unlocked#77).
// Build and run from the repository root:
//   g++ -std=c++20 tests/linux_flipconfig_policy_unit.cpp -o /tmp/linux_flipconfig && /tmp/linux_flipconfig

#include "../OptiScaler/nvapi/LinuxFlipConfigPolicy.h"

#include <cassert>
#include <cstdio>
#include <optional>
#include <string>

using namespace LinuxFlipConfigPolicy;

namespace
{

void TestAutoDefault()
{
    // auto: no stub, so Streamline 2.14+ paces the generated frames itself (RTX 40 unlocker, plain DLSS-G).
    assert(!StubWhenMissing(std::nullopt, false));
    // auto keeps the stub for the RTX 20/30 mod it was added for (3c6fe874).
    assert(StubWhenMissing(std::nullopt, true));
    std::puts("PASS 1: auto withholds the stub unless the RTX 20/30 mod is the unlocker");
}

void TestExplicit()
{
    assert(StubWhenMissing(true, false));
    assert(StubWhenMissing(true, true));
    assert(!StubWhenMissing(false, false));
    assert(!StubWhenMissing(false, true));
    std::puts("PASS 2: an explicit setting always wins");
}

void TestId() { assert(kIdSetFlipConfig == 0xF3148C42u); }

} // namespace

int main()
{
    TestAutoDefault();
    TestExplicit();
    TestId();
    std::puts("All Linux SetFlipConfig policy tests passed.");
    return 0;
}
