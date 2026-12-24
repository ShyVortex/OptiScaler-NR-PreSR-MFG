#include "../OptiScaler/nvapi/NgxArchSpoofPolicy.h"

#include <cassert>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// NGX core Blackwell architecture spoof policy for Ampere Internal/External DLSSG MFG
// (docs/issues/FG/FG-AMPERE-INTERNAL-NGX-BLACKWELL-ARCH.md,
// docs/issues/FG/FG-AMPERE-EXTERNAL-NGX-BLACKWELL-ARCH.md).
//
// 1. Only NGX core on Ampere with the unlocker runtime active (Internal or External FG) and the 310.9 runtime gets
//    Blackwell (0x1B0).
// 2. Every other FG caller/configuration keeps Ada (0x190).
// 3. NvApiHooks wires the decision through this policy (no hardcoded 0x1B0 experiment) in both non-External and
//    External FG branches.
// 4. AmpereMfgLoader disables the proxy's global arch spoof (SpoofArchToGame=0) in auto/default External mode so
//    OptiScaler's caller-scoped policy owns the architecture answers.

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

    // Test 1: the exact 310.9 NGX-core case (runtime active covers Internal and External FG).
    static_assert(BlackwellForNgxCore(true, true, false, kAmpere));
    static_assert(SpoofTarget(true) == kBlackwell);
    static_assert(kBlackwell == 0x1B0u);
    static_assert(kAda == 0x190u);
    static_assert(kAmpere == 0x170u);
    std::printf("  [PASS] Test 1: NGX core on Ampere with the 310.9 runtime active gets Blackwell 0x1B0.\n");

    // Test 2: every single condition must hold.
    static_assert(!BlackwellForNgxCore(false, true, false, kAmpere)); // sl.common / sl.dlss_g / version
    static_assert(!BlackwellForNgxCore(true, false, false, kAmpere)); // unlocker runtime not active
    static_assert(!BlackwellForNgxCore(true, true, true, kAmpere));   // legacy 310.1 runtime
    static_assert(!BlackwellForNgxCore(true, true, false, 0x160u));   // Turing
    static_assert(!BlackwellForNgxCore(true, true, false, 0x190u));   // Ada
    static_assert(!BlackwellForNgxCore(true, true, false, 0x1B0u));   // Blackwell
    static_assert(!BlackwellForNgxCore(true, true, false, 0u));       // unknown
    static_assert(SpoofTarget(false) == kAda);
    std::printf("  [PASS] Test 2: non-NGX callers, inactive runtime, 310.1, and other architectures keep Ada 0x190.\n");

    // Test 3: production wiring.
    {
        const std::string hooks = ReadSource("OptiScaler/nvapi/NvApiHooks.cpp");
        assert(hooks.find("#include \"NgxArchSpoofPolicy.h\"") != std::string::npos);
        assert(hooks.find("NgxArchSpoofPolicy::BlackwellForNgxCore(") != std::string::npos);
        assert(hooks.find("NgxArchSpoofPolicy::SpoofTarget(") != std::string::npos);
        assert(hooks.find("State::Instance().ampereMfgInternalActive || State::Instance().externalFrameGeneration") !=
               std::string::npos);
        assert(hooks.find("AmpereMfgLoader::GetStatus().Is3101Runtime") != std::string::npos);
        assert(hooks.find("EXPERIMENT") == std::string::npos);
        // The hardcoded Blackwell value must live in the policy header, not in the hook.
        assert(hooks.find("0x1B0") == std::string::npos);
        assert(hooks.find("0x1b0") == std::string::npos);

        // External FG mode's early branch must hand out our caller-scoped GetArchInfo hook, not bypass it.
        const size_t external = hooks.find("if (State::Instance().externalFrameGeneration)");
        assert(external != std::string::npos);
        const size_t externalEnd = hooks.find("if (!o_NvAPI_QueryInterface)", external);
        assert(externalEnd != std::string::npos);
        const std::string externalBody = hooks.substr(external, externalEnd - external);
        assert(externalBody.find("if (InterfaceId == GET_ID(NvAPI_GPU_GetArchInfo))") != std::string::npos);
        assert(externalBody.find("return &hkNvAPI_GPU_GetArchInfo;") != std::string::npos);

        const std::string loader = ReadSource("OptiScaler/framegen/dlssg/AmpereMfgLoader.cpp");
        assert(loader.find("State::Instance().ampereMfgInternalActive || State::Instance().externalFrameGeneration") !=
               std::string::npos);
        std::printf("  [PASS] Test 3: NvApiHooks External/Internal wiring and loader spoof ownership are present.\n");
    }

    std::printf("All NGX arch spoof policy tests passed.\n");
    return 0;
}
