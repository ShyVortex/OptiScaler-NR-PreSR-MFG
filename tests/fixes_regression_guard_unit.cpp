#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/menu/MenuOverlayVkPolicy.h"

// Guards for the PROVED-WORKING fixes that ship in this PR (read-only source assertions).
// Build: g++ -std=c++20 -Wall -Wextra -o /tmp/fixes_regression_guard_unit tests/fixes_regression_guard_unit.cpp
//
// Only these invariants are asserted; everything else in the working tree is reverted to HEAD:
//   1. State.h: per-thread Vulkan overlay hook guard (static inline thread_local bool vulkanSkipHooks).
//   2. menu_overlay_vk.cpp: one recursive mutex, a remembered VkDevice, the owner-present timestamp, and
//      ShouldTakeOver(..., ownerStale) in CreateSwapchain.
//   3. MenuOverlayVkPolicy.h: constexpr bool ShouldTakeOver(..., bool ownerStale) plus its truth table.
//
// The Streamline _initMutex moved to its own PR and is not asserted here.
//
// Whitespace is normalised (runs of spaces/newlines collapse to one space) so the checks do not depend on
// formatting.

namespace fs = std::filesystem;

struct Source
{
    std::string raw;
    std::string norm;
};

static int g_checks = 0;
static int g_failures = 0;

static fs::path FindRepoRoot()
{
    fs::path here = fs::path(__FILE__);
    if (here.is_relative())
        here = fs::absolute(here);

    for (fs::path dir = here.parent_path(); !dir.empty(); dir = dir.parent_path())
    {
        if (fs::exists(dir / "OptiScaler" / "State.h"))
            return dir;
        if (dir == dir.parent_path())
            break;
    }

    return fs::current_path();
}

static std::string ReadAll(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return {};

    std::ostringstream stream;
    stream << file.rdbuf();
    return stream.str();
}

// Collapse every run of whitespace to a single space and trim the ends.
static std::string Normalize(const std::string& input)
{
    std::string out;
    out.reserve(input.size());
    bool pendingSpace = false;

    for (char c : input)
    {
        if (std::isspace(static_cast<unsigned char>(c)))
        {
            if (!out.empty())
                pendingSpace = true;
            continue;
        }

        if (pendingSpace)
        {
            out.push_back(' ');
            pendingSpace = false;
        }

        out.push_back(c);
    }

    return out;
}

static std::size_t LineOf(const std::string& raw, const std::string& token)
{
    const auto pos = raw.find(token);
    if (pos == std::string::npos)
        return 0;

    std::size_t line = 1;
    for (std::size_t i = 0; i < pos; ++i)
    {
        if (raw[i] == '\n')
            ++line;
    }
    return line;
}

static std::size_t CountOccurrences(const std::string& haystack, const std::string& needle)
{
    if (needle.empty())
        return 0;

    std::size_t count = 0;
    for (std::size_t pos = haystack.find(needle); pos != std::string::npos;
         pos = haystack.find(needle, pos + needle.size()))
    {
        ++count;
    }
    return count;
}

static void Pass(const char* name)
{
    ++g_checks;
    std::printf("PASS: %s\n", name);
}

static void Fail(const char* name, const char* rel, std::size_t line, const std::string& why)
{
    ++g_checks;
    ++g_failures;
    if (line != 0)
        std::printf("FAIL: %s [%s:%zu] %s\n", name, rel, line, why.c_str());
    else
        std::printf("FAIL: %s [%s] %s\n", name, rel, why.c_str());
}

static void CheckContains(const char* name, const Source& source, const char* rel, const std::string& needleNorm,
                          const char* anchorRaw = nullptr)
{
    if (source.norm.find(needleNorm) != std::string::npos)
    {
        Pass(name);
        return;
    }

    Fail(name, rel, anchorRaw != nullptr ? LineOf(source.raw, anchorRaw) : 0, "missing: " + needleNorm);
}

static void CheckAbsent(const char* name, const Source& source, const char* rel, const std::string& needleNorm,
                        const char* anchorRaw = nullptr)
{
    if (source.norm.find(needleNorm) == std::string::npos)
    {
        Pass(name);
        return;
    }

    Fail(name, rel, anchorRaw != nullptr ? LineOf(source.raw, anchorRaw) : 0, "should not be present: " + needleNorm);
}

// Asserts firstNorm occurs before secondNorm inside [beginNorm, endNorm). An empty endNorm means end of file.
static void CheckOrder(const char* name, const Source& source, const char* rel, const std::string& beginNorm,
                       const std::string& endNorm, const std::string& firstNorm, const std::string& secondNorm,
                       const char* anchorRaw)
{
    const auto begin = source.norm.find(beginNorm);
    if (begin == std::string::npos)
    {
        Fail(name, rel, anchorRaw != nullptr ? LineOf(source.raw, anchorRaw) : 0, "begin anchor missing: " + beginNorm);
        return;
    }

    const auto end = endNorm.empty() ? source.norm.size() : source.norm.find(endNorm, begin + beginNorm.size());
    const auto window = source.norm.substr(begin, (end == std::string::npos ? source.norm.size() : end) - begin);

    const auto first = window.find(firstNorm);
    const auto second = window.find(secondNorm);
    const std::size_t line = anchorRaw != nullptr ? LineOf(source.raw, anchorRaw) : 0;

    if (first == std::string::npos)
    {
        Fail(name, rel, line, "missing first: " + firstNorm);
        return;
    }

    if (second == std::string::npos)
    {
        Fail(name, rel, line, "missing second: " + secondNorm);
        return;
    }

    if (first >= second)
    {
        Fail(name, rel, line, "wrong order: '" + firstNorm + "' must precede '" + secondNorm + "'");
        return;
    }

    Pass(name);
}

int main()
{
    const fs::path root = FindRepoRoot();

    Source state = { ReadAll(root / "OptiScaler" / "State.h"), {} };
    Source menuVk = { ReadAll(root / "OptiScaler" / "menu" / "menu_overlay_vk.cpp"), {} };
    Source vkPolicy = { ReadAll(root / "OptiScaler" / "menu" / "MenuOverlayVkPolicy.h"), {} };

    struct Loaded
    {
        Source* source;
        const char* rel;
    };
    const Loaded loaded[] = {
        { &state, "OptiScaler/State.h" },
        { &menuVk, "OptiScaler/menu/menu_overlay_vk.cpp" },
        { &vkPolicy, "OptiScaler/menu/MenuOverlayVkPolicy.h" },
    };

    for (const auto& entry : loaded)
    {
        entry.source->norm = Normalize(entry.source->raw);
        if (entry.source->raw.empty())
            Fail("source file readable", entry.rel, 0, "could not read file from repository root");
    }

    // 1. State.h: per-thread Vulkan overlay hook guard.
    CheckContains("State.h: vulkanSkipHooks is static inline thread_local", state, "OptiScaler/State.h",
                  "static inline thread_local bool vulkanSkipHooks = false;", "vulkanSkipHooks");

    // 2. menu_overlay_vk.cpp: one lock, remembered device, takeover policy applied in CreateSwapchain.
    CheckContains("menu_overlay_vk.cpp: one recursive mutex guards Vulkan overlay state", menuVk,
                  "OptiScaler/menu/menu_overlay_vk.cpp", "static std::recursive_mutex _vkObjectsMutex {}",
                  "_vkObjectsMutex");
    {
        const auto count = CountOccurrences(menuVk.norm, "std::recursive_mutex _vkObjectsMutex");
        if (count == 1)
            Pass("menu_overlay_vk.cpp: exactly one _vkObjectsMutex declaration");
        else
            Fail("menu_overlay_vk.cpp: exactly one _vkObjectsMutex declaration", "OptiScaler/menu/menu_overlay_vk.cpp",
                 LineOf(menuVk.raw, "_vkObjectsMutex"), "found " + std::to_string(count));
    }
    CheckAbsent("menu_overlay_vk.cpp: old _vkCleanMutex removed", menuVk, "OptiScaler/menu/menu_overlay_vk.cpp",
                "_vkCleanMutex");
    CheckAbsent("menu_overlay_vk.cpp: old _vkPresentMutex removed", menuVk, "OptiScaler/menu/menu_overlay_vk.cpp",
                "_vkPresentMutex");
    CheckContains("menu_overlay_vk.cpp: overlay remembers its VkDevice", menuVk, "OptiScaler/menu/menu_overlay_vk.cpp",
                  "static VkDevice _vkDevice = VK_NULL_HANDLE", "_vkDevice");
    CheckContains("menu_overlay_vk.cpp: owner-present timestamp is tracked", menuVk,
                  "OptiScaler/menu/menu_overlay_vk.cpp",
                  "static std::chrono::steady_clock::time_point _vkLastOwnerPresent", "_vkLastOwnerPresent");
    CheckOrder("menu_overlay_vk.cpp: CreateSwapchain applies ShouldTakeOver with ownerStale", menuVk,
               "OptiScaler/menu/menu_overlay_vk.cpp", "void MenuOverlayVk::CreateSwapchain(VkDevice device", "",
               "void MenuOverlayVk::CreateSwapchain(VkDevice device", "MenuOverlayVkPolicy::ShouldTakeOver(",
               "MenuOverlayVk::CreateSwapchain");
    CheckOrder("menu_overlay_vk.cpp: ShouldTakeOver is passed ownerStale", menuVk,
               "OptiScaler/menu/menu_overlay_vk.cpp", "void MenuOverlayVk::CreateSwapchain(VkDevice device", "",
               "MenuOverlayVkPolicy::ShouldTakeOver(", "ownerStale))", "MenuOverlayVk::CreateSwapchain");

    // 3. MenuOverlayVkPolicy.h: signature and truth table.
    CheckContains("MenuOverlayVkPolicy.h: ShouldTakeOver signature takes ownerStale", vkPolicy,
                  "OptiScaler/menu/MenuOverlayVkPolicy.h",
                  "constexpr bool ShouldTakeOver(bool hasObjects, bool sameDevice, uint64_t candidateArea, "
                  "uint64_t overlayArea, bool ownerStale = false)",
                  "ShouldTakeOver");

    {
        CheckContains("MenuOverlayVkPolicy.h: no objects takes over", vkPolicy, "OptiScaler/menu/MenuOverlayVkPolicy.h",
                      "if (!hasObjects) return true;", "ShouldTakeOver");
        CheckOrder("MenuOverlayVkPolicy.h: hidden 1x1 guard precedes sameDevice takeover", vkPolicy,
                   "OptiScaler/menu/MenuOverlayVkPolicy.h", "constexpr bool ShouldTakeOver(", "}",
                   "if (candidateArea <= 1 && overlayArea > candidateArea) return false;",
                   "if (sameDevice) return true;", "ShouldTakeOver");

        struct Case
        {
            bool hasObjects;
            bool sameDevice;
            std::uint64_t candidate;
            std::uint64_t overlay;
            bool ownerStale;
            bool expected;
            const char* name;
        };

        constexpr std::uint64_t fullHd = 1920ull * 1080ull;
        constexpr std::uint64_t hd720 = 1280ull * 720ull;
        constexpr std::uint64_t onePixel = 1ull;

        const Case cases[] = {
            { false, false, onePixel, fullHd, false, true, "truth table: no objects -> take over" },
            { true, true, onePixel, fullHd, false, false,
              "truth table: same device hidden 1x1 vs larger owner -> ignore" },
            { true, true, hd720, fullHd, false, true, "truth table: same device visible smaller -> take over" },
            { true, false, fullHd, onePixel, false, true, "truth table: foreign larger -> take over" },
            { true, false, fullHd, fullHd, false, true, "truth table: foreign equal -> take over" },
            { true, false, onePixel, fullHd, false, false, "truth table: foreign smaller, owner presenting -> ignore" },
            { true, false, hd720, fullHd, true, true,
              "truth table: foreign smaller visible, owner stale -> take over" },
            { true, false, onePixel, fullHd, true, false, "truth table: foreign hidden 1x1, owner stale -> ignore" },
            { true, true, onePixel, fullHd, true, false, "truth table: same device hidden 1x1, owner stale -> ignore" },
            { true, false, fullHd, fullHd, true, true, "truth table: foreign equal, owner stale -> take over" },
            { true, true, hd720, fullHd, true, true,
              "truth table: same device visible smaller, owner stale -> take over" },
        };

        for (const auto& testCase : cases)
        {
            const bool actual = MenuOverlayVkPolicy::ShouldTakeOver(
                testCase.hasObjects, testCase.sameDevice, testCase.candidate, testCase.overlay, testCase.ownerStale);
            if (actual == testCase.expected)
                Pass(testCase.name);
            else
                Fail(testCase.name, "OptiScaler/menu/MenuOverlayVkPolicy.h", 0, "unexpected ShouldTakeOver result");
        }
    }

    std::printf("%d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
