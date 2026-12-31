// Per-pass "Pass borrowing" menu node (upstream wilsjo2 4016cd4b, step 5 of the v0.10.2 port, Task 5).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -IOptiScaler/dlssnr -o /tmp/nr_pass_borrow_menu_unit
//   tests/nr_pass_borrow_menu_unit.cpp /tmp/nr_pass_borrow_menu_unit
//
// Validates:
// 1. The node exists, is balanced (TreeNode / TreePop) and is shown only for later passes that run a model.
// 2. It is disabled, with the reason, on native Vulkan and with independent resolution; the pass count matches the run.
// 3. The level combo shows the level the run uses: ChooseCut's Below2..Below32 map to "1/2".."1/32" and back.
// 4. The status line wraps (rule 10): never TextDisabled("%s", status) on one long line.
// 5. The node writes only this pass's three borrow keys.
// 6. The status says why nothing borrows: a pass beyond Passes, or a pass with no box ticked, never shows the stale
//    "Waiting for a borrowing frame" (Metro 2033 Redux on Linux, v0.10.16-pre1); otherwise the runtime status.
// 7. When the borrow controls are unavailable (native Vulkan / independent resolution), the status shows that reason
//    instead of a stale runtime status; the 4-argument overload stays compatible.

#include "NrPassBorrow.h"
#include "NrPassBorrowMenuText.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static int failures = 0;

#define CHECK(cond)                                                                                                    \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                \
            ++failures;                                                                                                \
        }                                                                                                              \
    } while (0)

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

static size_t Count(const std::string& text, const std::string& needle)
{
    size_t n = 0;
    for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + needle.size()))
        ++n;
    return n;
}

int main()
{
    const auto src = ReadFile("OptiScaler/dlssnr/DlssNr_MenuControls.cpp");
    const auto run = ReadFile("OptiScaler/shaders/dlssnr/DlssNr_Dx12_Run.cpp");
    const auto begin = src.find("static void RenderPassBorrow(Config* config, unsigned int selectedPass)");
    const auto end = src.find("static void RenderPassResolution(Config* config, unsigned int selectedPass)");
    CHECK(begin != std::string::npos && end != std::string::npos && begin < end);
    if (begin == std::string::npos || end == std::string::npos || begin >= end)
    {
        std::puts("FAILED: RenderPassBorrow not found");
        return 1;
    }
    const auto node = src.substr(begin, end - begin);

    // 1
    {
        CHECK(Has(node, "if (!ImGui::TreeNode(\"Pass borrowing\"))\n        return;"));
        CHECK(Count(node, "ImGui::TreePop();") == 1);
        CHECK(Has(src, "if (!Profiles::PassReapplies(*config, selectedPass))\n    {\n        if (selectedPass > 0)\n"
                       "            RenderPassBorrow(config, selectedPass);\n        RenderPassResolution(config, "
                       "selectedPass);\n    }"));
        CHECK(Count(src, "RenderPassBorrow(config, selectedPass);") == 1);
        std::puts("Test 1 done");
    }
    // 2
    {
        CHECK(Has(node, "feature->Api() == API::Vulkan && !feature->IsWithDx12()"));
        CHECK(Has(node, "Profiles::BorrowBlockedByPassResolution(*config, runPasses)"));
        CHECK(Has(node, "Profiles::HasPassResolutionOverride(pass)"));
        CHECK(Has(node, "Unavailable on native Vulkan"));
        CHECK(Has(node, "Unavailable with independent resolution"));
        CHECK(Count(node, "ImGui::BeginDisabled(unavailable != nullptr") == 3);
        CHECK(Count(node, "ImGui::BeginDisabled(") == Count(node, "ImGui::EndDisabled();"));
        // The pass count is the run's: same clamp and limits.
        CHECK(Has(node, "config->DlssNrUnlockPasses.value_or_default() ? DlssNr::MaxPassCount"));
        CHECK(
            Has(run, "cfg.DlssNrUnlockPasses.value_or_default() ? DlssNr::MaxPassCount : DlssNr::DefaultMaxPassCount"));
        CHECK(Has(node, ": DlssNr::DefaultMaxPassCount);"));
        std::puts("Test 2 done");
    }
    // 3
    {
        CHECK(Has(node, "static const unsigned levels[] = { 2, 4, 8, 16, 32 };"));
        CHECK(Has(node, "static const char* levelNames[] = { \"1/2\", \"1/4\", \"1/8\", \"1/16\", \"1/32\" };"));
        CHECK(Has(node, "int index = 6 - int(NrPassBorrow::ChooseCut(false, true, pass.borrowLevel.value_or(32u)));"));
        CHECK(Has(node, "pass.borrowLevel = (uint32_t) levels[index];"));
        using NrPassBorrow::Cut;
        const unsigned levels[] = { 2, 4, 8, 16, 32 };
        const Cut cuts[] = { Cut::Below2, Cut::Below4, Cut::Below8, Cut::Below16, Cut::Below32 };
        for (int i = 0; i < 5; ++i)
        {
            const int index = 6 - int(cuts[i]);
            CHECK(index == i);                 // the cut for levels[i] selects levelNames[i]
            CHECK(levels[index] == levels[i]); // and selecting it writes that level back
        }
        CHECK(Has(node, "ImGui::BeginDisabled(unavailable != nullptr || !below);"));
        std::puts("Test 3 done");
    }
    // 4
    {
        CHECK(Has(node, "NrPassBorrow::Status(status, sizeof(status));"));
        CHECK(Has(node, "ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));\n"
                        "    ImGui::TextWrapped(\"%s\", text.c_str());\n    ImGui::PopStyleColor();"));
        CHECK(!Has(node, "TextDisabled(\"%s\", status)"));
        std::puts("Test 4 done");
    }
    // 5
    {
        size_t writes = 0;
        for (size_t at = node.find(" = "); at != std::string::npos; at = node.find(" = ", at + 3))
        {
            const auto line = node.substr(node.rfind('\n', at) + 1, at - node.rfind('\n', at) - 1);
            if (Has(line, "pass.") || Has(line, "config->"))
            {
                ++writes;
                CHECK(Has(line, "pass.borrowTransformer") || Has(line, "pass.borrowBelow") ||
                      Has(line, "pass.borrowLevel"));
            }
        }
        CHECK(writes == 3);
        std::puts("Test 5 done");
    }
    // 6
    {
        CHECK(Has(node, "NrPassBorrowMenu::StatusText(\n        selectedPass, runPasses, "
                        "pass.borrowTransformer.value_or(false) || pass.borrowBelow.value_or(false), status,\n"
                        "        unavailable);"));
        const char* waiting = "Waiting for a borrowing frame";
        // Pass 2 edited, Passes = 1 (the pre1 report): the pass does not run.
        const auto notRun = NrPassBorrowMenu::StatusText(1, 1, true, waiting);
        CHECK(notRun == "Pass 2 does not run: Passes is 1. Set Passes to 2 or more to borrow on this pass.");
        CHECK(NrPassBorrowMenu::StatusText(3, 2, false, waiting).rfind("Pass 4 does not run: Passes is 2.", 0) == 0);
        // Runs, but no box ticked.
        CHECK(NrPassBorrowMenu::StatusText(1, 2, false, waiting) == "Pass 2 borrows nothing: tick a box above.");
        // Runs and borrows: the runtime status, unchanged.
        CHECK(NrPassBorrowMenu::StatusText(1, 2, true, waiting) == waiting);
        CHECK(NrPassBorrowMenu::StatusText(2, 3, true, "Off: runtime not audited") == "Off: runtime not audited");
        CHECK(NrPassBorrowMenu::StatusText(1, 2, true, nullptr).empty());
        std::puts("Test 6 done");
    }
    // 7
    {
        const char* vulkan = "Unavailable on native Vulkan: borrowing intercepts the D3D12 NR runtime's kernel "
                             "launches.";
        const char* independent = "Unavailable with independent resolution: every pass must run the same model at "
                                  "the same size.";
        CHECK(NrPassBorrowMenu::StatusText(1, 2, true, "Borrowing: transformer (Model A, 310.9.16)", vulkan) == vulkan);
        CHECK(NrPassBorrowMenu::StatusText(1, 2, true, "Waiting for a borrowing frame", independent) == independent);
        // Unavailable wins even when the pass would not run or no box is ticked: the controls are disabled.
        CHECK(NrPassBorrowMenu::StatusText(3, 2, false, "Borrowing: transformer (Model A, 310.9.16)", vulkan) ==
              vulkan);
        // An empty reason keeps the old behaviour and default-arg calls remain source compatible.
        CHECK(NrPassBorrowMenu::StatusText(1, 2, true, "Borrowing: transformer (Model A, 310.9.16)", "") ==
              "Borrowing: transformer (Model A, 310.9.16)");
        CHECK(NrPassBorrowMenu::StatusText(1, 2, false, "Waiting for a borrowing frame", nullptr) ==
              "Pass 2 borrows nothing: tick a box above.");
        // The menu passes its computed unavailable reason to the call site (native Vulkan / independent resolution).
        const auto reason = node.find("const char* unavailable =");
        const auto call = node.find("NrPassBorrowMenu::StatusText(");
        CHECK(reason != std::string::npos && call != std::string::npos && reason < call);
        CHECK(Has(node.substr(call), "status,\n        unavailable);"));
        std::puts("Test 7 done");
    }

    if (failures)
    {
        std::printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    std::puts("ALL PASS (7 tests)");
    return 0;
}
