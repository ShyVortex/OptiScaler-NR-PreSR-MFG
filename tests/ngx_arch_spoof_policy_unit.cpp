#include "../OptiScaler/nvapi/NgxArchSpoofPolicy.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// NGX core Blackwell architecture spoof policy for Ampere Internal DLSSG MFG
// (docs/issues/FG/FG-AMPERE-INTERNAL-NGX-BLACKWELL-ARCH.md).
//
// 1. Only NGX core on Ampere with Internal MFG active and the 310.9 runtime gets Blackwell (0x1B0).
// 2. Every other FG caller/configuration keeps Ada (0x190).
// 3. NvApiHooks wires the decision through this policy (no hardcoded 0x1B0 experiment).

using namespace NgxArchSpoofPolicy;

static std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(1);
    }
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

int main()
{
    std::printf("NGX arch spoof policy tests\n");

    // Test 1: the exact Internal 310.9 NGX-core case.
    static_assert(BlackwellForNgxCore(true, true, false, kAmpere));
    static_assert(SpoofTarget(true) == kBlackwell);
    static_assert(kBlackwell == 0x1B0u);
    static_assert(kAda == 0x190u);
    static_assert(kAmpere == 0x170u);
    std::printf("  [PASS] Test 1: NGX core on Ampere Internal 310.9 gets Blackwell 0x1B0.\n");

    // Test 2: every single condition must hold.
    static_assert(!BlackwellForNgxCore(false, true, false, kAmpere)); // sl.common / sl.dlss_g / version
    static_assert(!BlackwellForNgxCore(true, false, false, kAmpere)); // not Internal mode
    static_assert(!BlackwellForNgxCore(true, true, true, kAmpere));   // legacy 310.1 runtime
    static_assert(!BlackwellForNgxCore(true, true, false, 0x160u));   // Turing
    static_assert(!BlackwellForNgxCore(true, true, false, 0x190u));   // Ada
    static_assert(!BlackwellForNgxCore(true, true, false, 0x1B0u));   // Blackwell
    static_assert(!BlackwellForNgxCore(true, true, false, 0u));       // unknown
    static_assert(SpoofTarget(false) == kAda);
    std::printf("  [PASS] Test 2: non-NGX callers, non-Internal, 310.1, and other architectures keep Ada 0x190.\n");

    // Test 3: production wiring.
    {
        const std::string hooks = ReadSource("OptiScaler/nvapi/NvApiHooks.cpp");
        assert(hooks.find("#include \"NgxArchSpoofPolicy.h\"") != std::string::npos);
        assert(hooks.find("NgxArchSpoofPolicy::BlackwellForNgxCore(") != std::string::npos);
        assert(hooks.find("NgxArchSpoofPolicy::SpoofTarget(") != std::string::npos);
        assert(hooks.find("State::Instance().ampereMfgInternalActive") != std::string::npos);
        assert(hooks.find("AmpereMfgLoader::GetStatus().Is3101Runtime") != std::string::npos);
        assert(hooks.find("EXPERIMENT") == std::string::npos);
        // The hardcoded Blackwell value must live in the policy header, not in the hook.
        assert(hooks.find("0x1B0") == std::string::npos);
        assert(hooks.find("0x1b0") == std::string::npos);
        std::printf("  [PASS] Test 3: NvApiHooks uses NgxArchSpoofPolicy for the NGX-core exception.\n");
    }

    std::printf("All NGX arch spoof policy tests passed.\n");
    return 0;
}
