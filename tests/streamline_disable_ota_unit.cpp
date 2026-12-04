#include "../OptiScaler/hooks/StreamlineOtaPrefs.h"

#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// [NvApi] DisableOTA: stop the game's Streamline loading NVIDIA's downloaded plugin copies (upstream wilsjo2
// ec200669 / a8a7a950, FG-STREAMLINE-DISABLE-OTA.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/streamline_disable_ota_unit tests/streamline_disable_ota_unit.cpp
//   /tmp/streamline_disable_ota_unit
//
// Validates:
// 1. ApplyDisableOta clears eAllowOTA and eLoadDownloadedPlugins only when the switch is set, and nothing else
//    (mock with the same bit values and enum-class operators as sl_core_types.h).
// 2. hkslInit applies it on its local copy before both o_slInit calls; the log-only hooks (External FG mode, rule 4)
//    and the SL1 hook (no OTA flags in SL1) never call it.
// 3. Config declares, loads and saves [NvApi] DisableOTA (default false); OptiScaler.ini documents it as auto.
// 4. The flag values still match the Streamline header.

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

namespace mock
{
enum class PreferenceFlags : uint64_t
{
    eDisableCLStateTracking = 1 << 0,
    eAllowOTA = 1 << 3,
    eLoadDownloadedPlugins = 1 << 6,
};
constexpr PreferenceFlags operator|(PreferenceFlags a, PreferenceFlags b)
{
    return PreferenceFlags(uint64_t(a) | uint64_t(b));
}
constexpr PreferenceFlags operator&(PreferenceFlags a, PreferenceFlags b)
{
    return PreferenceFlags(uint64_t(a) & uint64_t(b));
}
constexpr PreferenceFlags operator~(PreferenceFlags a) { return PreferenceFlags(~uint64_t(a)); }
inline PreferenceFlags& operator&=(PreferenceFlags& a, PreferenceFlags b) { return a = a & b; }

struct Preferences
{
    PreferenceFlags flags =
        PreferenceFlags::eDisableCLStateTracking | PreferenceFlags::eAllowOTA | PreferenceFlags::eLoadDownloadedPlugins;
};
} // namespace mock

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

static void Test1_Apply()
{
    using mock::PreferenceFlags;
    mock::Preferences off;
    StreamlineOtaPrefs::ApplyDisableOta(off, false, PreferenceFlags::eAllowOTA,
                                        PreferenceFlags::eLoadDownloadedPlugins);
    CHECK(uint64_t(off.flags) == (1u << 0 | 1u << 3 | 1u << 6));

    mock::Preferences on;
    StreamlineOtaPrefs::ApplyDisableOta(on, true, PreferenceFlags::eAllowOTA, PreferenceFlags::eLoadDownloadedPlugins);
    CHECK(uint64_t(on.flags) == (1u << 0));

    mock::Preferences none;
    none.flags = PreferenceFlags::eDisableCLStateTracking;
    StreamlineOtaPrefs::ApplyDisableOta(none, true, PreferenceFlags::eAllowOTA,
                                        PreferenceFlags::eLoadDownloadedPlugins);
    CHECK(uint64_t(none.flags) == (1u << 0));
    std::printf("Test 1 done\n");
}

static void Test2_Hooks()
{
    const std::string source = ReadSource("OptiScaler/hooks/Streamline_Hooks.cpp");
    CHECK(!source.empty());
    CHECK(source.find("#include \"StreamlineOtaPrefs.h\"") != std::string::npos);

    const size_t start = source.find("sl::Result StreamlineHooks::hkslInit(const sl::Preferences& pref");
    const size_t end = source.find("\n}\n", start);
    const std::string body = Slice(source, start, end);
    CHECK(!body.empty());

    const size_t copy = body.find("sl::Preferences localPref = pref;");
    const size_t apply = body.find("StreamlineOtaPrefs::ApplyDisableOta(localPref, "
                                   "Config::Instance()->DisableOTA.value_or_default(),");
    CHECK(copy != std::string::npos && apply != std::string::npos && copy < apply);
    CHECK(body.find("sl::PreferenceFlags::eAllowOTA, sl::PreferenceFlags::eLoadDownloadedPlugins);", apply) !=
          std::string::npos);

    size_t calls = 0;
    for (size_t at = body.find("o_slInit(localPref"); at != std::string::npos;
         at = body.find("o_slInit(localPref", at + 1))
    {
        ++calls;
        CHECK(apply < at);
    }
    CHECK(calls >= 2);
    // The game's original preferences never reach slInit.
    CHECK(body.find("o_slInit(pref") == std::string::npos);

    // Exactly one call site in the file: never in the log-only or SL1 hooks.
    size_t uses = 0;
    for (size_t at = source.find("ApplyDisableOta("); at != std::string::npos;
         at = source.find("ApplyDisableOta(", at + 1))
        ++uses;
    CHECK(uses == 1);
    for (const char* other : { "bool StreamlineHooks::hkslInit_sl1(", "StreamlineHooks::hkslInit_logOnly(",
                               "bool StreamlineHooks::hkslInit_sl1_logOnly(" })
    {
        const size_t at = source.find(other);
        CHECK(at != std::string::npos);
        CHECK(Slice(source, at, source.find("\n}\n", at)).find("DisableOTA") == std::string::npos);
    }
    std::printf("Test 2 done\n");
}

static void Test3_Config()
{
    const std::string header = ReadSource("OptiScaler/Config.h");
    const std::string config = ReadSource("OptiScaler/Config.cpp");
    const std::string ini = ReadSource("OptiScaler.ini");
    CHECK(header.find("CustomOptional<bool> DisableOTA { false };") != std::string::npos);
    CHECK(config.find("DisableOTA.set_from_config(readBool(\"NvApi\", \"DisableOTA\"));") != std::string::npos);
    CHECK(config.find("ini.SetValue(\"NvApi\", \"DisableOTA\",") != std::string::npos);

    const size_t section = ini.find("\n[NvApi]");
    const size_t next = ini.find("\n[", section + 1);
    const size_t key = ini.find("\nDisableOTA=auto", section);
    CHECK(section != std::string::npos && key != std::string::npos && key < next);
    std::printf("Test 3 done\n");
}

static void Test4_HeaderValues()
{
    const std::string sl = ReadSource("external/streamline/sl_core_types.h");
    CHECK(sl.find("eAllowOTA = 1 << 3,") != std::string::npos);
    CHECK(sl.find("eLoadDownloadedPlugins = 1 << 6,") != std::string::npos);
    std::printf("Test 4 done\n");
}

int main()
{
    Test1_Apply();
    Test2_Hooks();
    Test3_Config();
    Test4_HeaderValues();

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 4 tests passed\n");
    return 0;
}
