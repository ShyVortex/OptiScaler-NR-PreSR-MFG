#include <dlssnr/PassProfiles.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

// NR "Re-apply previous change" (upstream wilsjo2 4016cd4b, ported in step 2 of the v0.10.2 port):
// a later pass skips the model and repeats the last model pass's change (docs/issues/NR/NR-UPSTREAM-REAPPLY-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -Itests/nr_reapply -IOptiScaler -Iexternal/nvngx_dlss_sdk
//       -o /tmp/nr_reapply_unit tests/nr_reapply_unit.cpp
//   /tmp/nr_reapply_unit
//
// Validates:
// 1. PassReapplies: never pass 1 (index 0) or past the 30th pass; only when Pass{N}Reapply is set true.
// 2. ReapplyGain: default 0.81, clamped to 0..2, a non-finite value gives 0.81.
// 3. ReapplyRun: counts consecutive re-applying passes and stops at the first model pass or at `end`.
// 4. Config wiring: ReapplyGain and Pass{N}Reapply are read and saved; Config.h defaults the gain to 0.81.
// 5. INI: ReapplyGain, Pass2Reapply and Pass3Reapply are documented with their defaults.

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

static void Test1_PassReapplies()
{
    using DlssNr::Profiles::PassReapplies;
    Config cfg;
    CHECK(!PassReapplies(cfg, 0) && !PassReapplies(cfg, 1));
    cfg.DlssNrPassOverrides[0].reapply.set(true); // Pass2Reapply
    CHECK(PassReapplies(cfg, 1));
    CHECK(!PassReapplies(cfg, 0)); // pass 1 always runs the model
    cfg.DlssNrPassOverrides[1].reapply.set(false);
    CHECK(!PassReapplies(cfg, 2));
    cfg.DlssNrPassOverrides[28].reapply.set(true); // Pass30Reapply
    CHECK(PassReapplies(cfg, 29));
    CHECK(!PassReapplies(cfg, 30) && !PassReapplies(cfg, 1000));
    std::printf("Test 1 done\n");
}

static void Test2_ReapplyGain()
{
    using DlssNr::Profiles::ReapplyGain;
    Config cfg;
    CHECK(ReapplyGain(cfg) == 0.81f);
    cfg.DlssNrReapplyGain.set(1.0f);
    CHECK(ReapplyGain(cfg) == 1.0f);
    cfg.DlssNrReapplyGain.set(-0.5f);
    CHECK(ReapplyGain(cfg) == 0.0f);
    cfg.DlssNrReapplyGain.set(3.0f);
    CHECK(ReapplyGain(cfg) == 2.0f);
    cfg.DlssNrReapplyGain.set(std::numeric_limits<float>::quiet_NaN());
    CHECK(ReapplyGain(cfg) == 0.81f);
    cfg.DlssNrReapplyGain.set(std::numeric_limits<float>::infinity());
    CHECK(ReapplyGain(cfg) == 0.81f);
    std::printf("Test 2 done\n");
}

static void Test3_ReapplyRun()
{
    using DlssNr::Profiles::ReapplyRun;
    Config cfg;
    // Passes: 1 model, 2 re-apply, 3 re-apply, 4 model, 5 re-apply.
    cfg.DlssNrPassOverrides[0].reapply.set(true);
    cfg.DlssNrPassOverrides[1].reapply.set(true);
    cfg.DlssNrPassOverrides[3].reapply.set(true);
    CHECK(ReapplyRun(cfg, 0, 5) == 0);
    CHECK(ReapplyRun(cfg, 1, 5) == 2);
    CHECK(ReapplyRun(cfg, 2, 5) == 1);
    CHECK(ReapplyRun(cfg, 3, 5) == 0);
    CHECK(ReapplyRun(cfg, 4, 5) == 1);
    CHECK(ReapplyRun(cfg, 1, 2) == 1); // stops at `end`
    CHECK(ReapplyRun(cfg, 4, 4) == 0);
    std::printf("Test 3 done\n");
}

static void Test4_ConfigWiring()
{
    const std::string header = ReadSource("OptiScaler/Config.h");
    const std::string config = ReadSource("OptiScaler/Config.cpp");
    CHECK(header.find("CustomOptional<bool, NoDefault> reapply;") != std::string::npos);
    CHECK(header.find("CustomOptional<float> DlssNrReapplyGain { 0.81f };") != std::string::npos);
    CHECK(config.find("DlssNrReapplyGain.set_from_config(readFloat(\"DlssNr\", \"ReapplyGain\"));") !=
          std::string::npos);
    CHECK(config.find("pass.reapply.set_from_config(readBool(\"DlssNr\", std::format(\"Pass{}Reapply\", i + 2)") !=
          std::string::npos);
    CHECK(config.find("ini.SetValue(\"DlssNr\", \"ReapplyGain\", "
                      "GetFloatValue(Instance()->DlssNrReapplyGain.value_for_config())") != std::string::npos);
    const size_t save = config.find("ini.SetValue(\"DlssNr\", std::format(\"Pass{}Reapply\", i + 2).c_str(),");
    CHECK(save != std::string::npos &&
          config.find("GetBoolValue(pass.reapply.value_for_config()).c_str());", save) != std::string::npos);
    std::printf("Test 4 done\n");
}

static void Test5_Ini()
{
    const std::string ini = ReadSource("OptiScaler.ini");
    CHECK(ini.find("\nPass2Reapply=auto\n") != std::string::npos);
    CHECK(ini.find("\nPass3Reapply=auto\n") != std::string::npos);
    CHECK(ini.find("; Default (auto) is 0.81\nReapplyGain=auto\n") != std::string::npos);
    CHECK(ini.find("out = saturate(out_m + r * ReapplyGain * (out_m - in_m))") != std::string::npos);
    std::printf("Test 5 done\n");
}

int main()
{
    Test1_PassReapplies();
    Test2_ReapplyGain();
    Test3_ReapplyRun();
    Test4_ConfigWiring();
    Test5_Ini();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("All 5 tests passed\n");
    return 0;
}
