#include "../OptiScaler/framegen/nvngx/NvngxFgConfigPolicy.h"

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// FGInput=nvngxfg ignores FGOutput: DllMain must warn before it forces the output to NoFG
// (FG-NVNGXFG-OUTPUT-IGNORED-WARNING.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nvngxfg_output_ignored_unit tests/nvngxfg_output_ignored_unit.cpp
//   /tmp/nvngxfg_output_ignored_unit
//
// Validates:
// 1. OutputIgnored only for nvngxfg with an FG output configured; never for other inputs or with no output.
// 2. The message names the ignored key and both ways out (FGOutput=auto, FGInput=dlssg / upscaler), and says the
//    game's own DLSS-G runs. Nukem's is not described as needing a particular input.
// 3. DllMain wiring: the policy is checked with the active input and output, logs a warning and queues a warning
//    notification, all before the line that forces the output to NoFG. The forcing line is unchanged.
// 4. The INI says FGOutput is ignored with nvngxfg and lists the Nukem's combinations.
// 5. NamesFgOutput: the three FG outputs in any case; never nofg, auto, empty, prefixes or longer words.
// 6. Config wiring: FGOutput is still unparsed with nvngxfg, but its text is kept in FGOutputIgnoredByNvngx (cleared
//    on every load, set only in the nvngxfg branch, only when it names an FG output). DllMain reads that field, not
//    the active output (which Config leaves at NoFG in that mode, so the first version never warned).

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

static void Test1_Policy()
{
    using NvngxFgConfigPolicy::OutputIgnored;
    CHECK(OutputIgnored(true, true));
    CHECK(!OutputIgnored(true, false));
    CHECK(!OutputIgnored(false, true));
    CHECK(!OutputIgnored(false, false));
    static_assert(OutputIgnored(true, true));
    std::printf("Test 1 done\n");
}

static void Test2_Message()
{
    const std::string message = NvngxFgConfigPolicy::kOutputIgnoredMessage;
    CHECK(message.find("FGInput=nvngxfg ignores FGOutput.") != std::string::npos);
    CHECK(message.find("FGOutput=auto") != std::string::npos);
    CHECK(message.find("FGInput=dlssg / upscaler") != std::string::npos);
    CHECK(message.find("game's own DLSS-G") != std::string::npos);
    CHECK(message.find("requires") == std::string::npos);
    std::printf("Test 2 done\n");
}

static void Test3_Wiring()
{
    const std::string source = ReadSource("OptiScaler/dllmain.cpp");
    CHECK(!source.empty());
    CHECK(source.find("#include <framegen/nvngx/NvngxFgConfigPolicy.h>") != std::string::npos);

    const size_t check = source.find("NvngxFgConfigPolicy::OutputIgnored(State::Instance().activeFgInput == "
                                     "FGInput::NvngxFG,");
    const size_t output = source.find("!Config::Instance()->FGOutputIgnoredByNvngx.empty()))", check);
    const size_t warn = source.find("LOG_WARN(\"FGInput=nvngxfg: FGOutput={} is ignored;", check);
    const size_t toast =
        source.find("ImGuiToastType::Warning, 20000, NvngxFgConfigPolicy::kOutputIgnoredMessage", check);
    const size_t force = source.find("if (State::Instance().activeFgInput == FGInput::NvngxFG)\n"
                                     "            State::Instance().activeFgOutput = FGOutput::NoFG;");
    CHECK(check != std::string::npos && output != std::string::npos && output < warn);
    CHECK(source.find("Config::Instance()->FGOutputIgnoredByNvngx);", warn) < toast);
    CHECK(warn != std::string::npos && toast != std::string::npos && force != std::string::npos);
    CHECK(check < warn && warn < toast && toast < force);

    // The values are read after the config resolution and the validity fix-ups that come before.
    const size_t resolve =
        source.find("State::Instance().activeFgOutput = Config::Instance()->FGOutput.value_or_default();");
    CHECK(resolve != std::string::npos && resolve < check);
    std::printf("Test 3 done\n");
}

static void Test4_Ini()
{
    const std::string ini = ReadSource("OptiScaler.ini");
    CHECK(ini.find("Replaces the game's own DLSS-G with FGNvngxReplacement; FGOutput is ignored (leave it at auto)") !=
          std::string::npos);
    CHECK(ini.find(
              "; Ignored with FGInput=nvngxfg: that mode uses the game's own DLSS-G (OptiScaler warns in the log and "
              "overlay)") != std::string::npos);
    CHECK(ini.find("; Nukems works the same ways: FGInput=nvngxfg with FGOutput=auto, or FGInput=dlssg / upscaler with "
                   "FGOutput=dlssg") != std::string::npos);
    std::printf("Test 4 done\n");
}

static void Test5_NamesFgOutput()
{
    using NvngxFgConfigPolicy::NamesFgOutput;
    CHECK(NamesFgOutput("fsrfg") && NamesFgOutput("xefg") && NamesFgOutput("dlssg"));
    CHECK(NamesFgOutput("XeFG") && NamesFgOutput("DLSSG") && NamesFgOutput("FsrFg"));
    CHECK(!NamesFgOutput("nofg") && !NamesFgOutput("auto") && !NamesFgOutput("") && !NamesFgOutput(nullptr));
    CHECK(!NamesFgOutput("xe") && !NamesFgOutput("dlssgx") && !NamesFgOutput("fsr fg"));
    static_assert(NamesFgOutput("XEFG"));
    std::printf("Test 5 done\n");
}

static void Test6_ConfigWiring()
{
    const std::string config = ReadSource("OptiScaler/Config.cpp");
    const std::string header = ReadSource("OptiScaler/Config.h");
    CHECK(header.find("std::string FGOutputIgnoredByNvngx;") != std::string::npos);
    CHECK(config.find("#include <framegen/nvngx/NvngxFgConfigPolicy.h>") != std::string::npos);

    const size_t clear = config.find("FGOutputIgnoredByNvngx.clear();");
    const size_t branch = config.find("FGInput.value_or_default() == FGInput::NvngxFG && FGOutputString.has_value())");
    const size_t names = config.find("if (NvngxFgConfigPolicy::NamesFgOutput(FGOutputString.value().c_str()))", branch);
    const size_t keep = config.find("FGOutputIgnoredByNvngx = FGOutputString.value();", branch);
    const size_t other = config.find("else if (FGOutputString.has_value())", branch);
    const size_t parse = config.find("FGOutput.set_from_config(FGOutput::DLSSG);", branch);
    CHECK(clear != std::string::npos && branch != std::string::npos && clear < branch);
    CHECK(names != std::string::npos && keep != std::string::npos && other != std::string::npos);
    CHECK(branch < names && names < keep && keep < other && other < parse);

    // Set nowhere else: only Config.cpp's nvngxfg branch writes it.
    CHECK(config.find("FGOutputIgnoredByNvngx =", keep + 1) == std::string::npos);
    std::printf("Test 6 done\n");
}

int main()
{
    Test1_Policy();
    Test2_Message();
    Test3_Wiring();
    Test4_Ini();
    Test5_NamesFgOutput();
    Test6_ConfigWiring();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 6 tests passed\n");
    return 0;
}
