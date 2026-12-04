#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// Overlay message when no upscaler input is active (upstream wilsjo2 57eca4d7, SR-MENU-NO-UPSCALER-MESSAGE.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/menu_no_upscaler_message_unit tests/menu_no_upscaler_message_unit.cpp
//   /tmp/menu_no_upscaler_message_unit
//
// Validates:
// 1. The new wording is drawn under "No active upscaler message"; the old one is gone.
// 2. Width (architecture rule 10): the text is drawn at 2.5x inside the auto-resizing menu, so its widest line with
//    the longest upscaler list ("FSR or DLSS or XeSS") is no wider than the old message's widest line.
// 3. The compatibility link is drawn after the large font is popped, on its own line (no SameLine before it).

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

static std::string Slice(const std::string& text, size_t from, size_t to)
{
    if (from == std::string::npos || from >= text.size())
        return {};
    return text.substr(from, to == std::string::npos || to < from ? std::string::npos : to - from);
}

static size_t WidestLine(std::string format, const std::string& upscalers)
{
    const size_t at = format.find("%s");
    if (at != std::string::npos)
        format.replace(at, 2, upscalers);

    size_t widest = 0;
    size_t start = 0;
    while (start <= format.size())
    {
        const size_t end = format.find('\n', start);
        const size_t len = (end == std::string::npos ? format.size() : end) - start;
        widest = std::max(widest, len);
        if (end == std::string::npos)
            break;
        start = end + 1;
    }
    return widest;
}

static const char* kOld = "Please select %s as upscaler from game\noptions and load a save game "
                          "to enable Opti settings.\nUpscalers don't always work in menus.";
static const char* kNew = "Waiting for a compatible upscaler input.\n"
                          "If the game options offer it, select\n"
                          "%s, then load a save to activate it.\n"
                          "Some games need an upscaler mod.";

static void Test1_Wording(const std::string& block)
{
    CHECK(!block.empty());
    CHECK(block.find("\"Waiting for a compatible upscaler input.\\n\"") != std::string::npos);
    CHECK(block.find("\"If the game options offer it, select\\n\"") != std::string::npos);
    CHECK(block.find("\"%s, then load a save to activate it.\\n\"") != std::string::npos);
    CHECK(block.find("\"Some games need an upscaler mod.\",") != std::string::npos);
    CHECK(block.find("Please select %s as upscaler") == std::string::npos);
    std::printf("Test 1 done\n");
}

static void Test2_Width()
{
    for (const char* list : { "FSR", "FSR or DLSS", "FSR or DLSS or XeSS" })
        CHECK(WidestLine(kNew, list) <= WidestLine(kOld, "FSR or DLSS or XeSS"));
    std::printf("Test 2 done\n");
}

static void Test3_Link(const std::string& block)
{
    const size_t pop = block.find("ImGui::PopFontSize();");
    const size_t link = block.find("ImGui::TextLinkOpenURL(\"Check game compatibility and setup\",");
    const size_t url = block.find("\"https://github.com/optiscaler/OptiScaler/wiki/Compatibility-List\");", link);
    CHECK(pop != std::string::npos && link != std::string::npos && url != std::string::npos && pop < link);
    const std::string beforeLink = Slice(block, pop, link);
    CHECK(beforeLink.find("SameLine") == std::string::npos);
    std::printf("Test 3 done\n");
}

int main()
{
    const std::string source = ReadSource("OptiScaler/menu/menu_common.cpp");
    const size_t start = source.find("// No active upscaler message");
    const std::string block = Slice(source, start, source.find("if (primaryGpu.dlssCapable)", start));

    Test1_Wording(block);
    Test2_Width();
    Test3_Link(block);

    if (g_failures != 0)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }

    std::printf("All 3 tests passed\n");
    return 0;
}
