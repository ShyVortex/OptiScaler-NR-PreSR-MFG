#include <cstdio>
#include <fstream>
#include <initializer_list>
#include <sstream>
#include <string>

// Per-pass "Resolution and upscaling" menu (upstream wilsjo2 b16dc70b; step 4 of the v0.10.2 port,
// docs/issues/NR/NR-UPSTREAM-PASS-RESOLUTION-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -o /tmp/nr_pass_resolution_menu_unit tests/nr_pass_resolution_menu_unit.cpp
//   /tmp/nr_pass_resolution_menu_unit
//
// Source checks (the menu needs ImGui and a game):
// 1. The Input section draws pass 1's resolution with the frame-wide controls (preview, status, outlines); a pass's
//    node draws only the layout.
// 2. Pending slider values are kept per drawn control (ImGui ID), so two drawn layouts never share an edit; a release
//    commits the slider's own value.
// 3. Pass 2+: "Independent resolution and upscaling" copies the inherited values into the pass's keys, and turning it
//    off clears them; edits go through a copy of the config and store only a changed result.
// 4. A re-applying pass shows no resolution node.
// 5. The private upscaler combo appears only for the two private-upscaler enlargements, uses the fork's names and
//    clamp, and sits inside the disabled block.
// 6. Rule 10: the inherit line wraps (no unbounded single line in the auto-resizing menu).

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

static std::string ReadSource(const std::string& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

static bool Has(const std::string& text, const std::string& needle) { return text.find(needle) != std::string::npos; }

// Each needle found after the previous one.
static bool InOrder(const std::string& text, std::initializer_list<const char*> needles, size_t from = 0)
{
    size_t at = from;
    for (const char* needle : needles)
    {
        at = text.find(needle, at);
        if (at == std::string::npos)
        {
            std::printf("  missing in order: %s\n", needle);
            return false;
        }
        at += 1;
    }
    return true;
}

static std::string Function(const std::string& text, const std::string& signature)
{
    const size_t start = text.find(signature);
    if (start == std::string::npos)
        return {};
    const size_t end = text.find("\n}\n", start);
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}

int main()
{
    const auto menu = ReadSource("OptiScaler/dlssnr/DlssNr_MenuControls.cpp");
    CHECK(!menu.empty());
    const auto spatial = Function(menu, "static void RenderSpatial(Config* config, bool presentationControls)");
    const auto resolution = Function(menu, "static void RenderResolution(Config* config, bool presentationControls)");
    const auto input = Function(menu, "void RenderInput(Config* config)");
    const auto pass = Function(menu, "static void RenderPassResolution(Config* config, unsigned int selectedPass)");
    const auto model = Function(menu, "void RenderModel(Config* config)");
    CHECK(!spatial.empty() && !resolution.empty() && !input.empty() && !pass.empty() && !model.empty());

    // 1
    {
        CHECK(Has(input, "RenderResolution(config, true);"));
        CHECK(Has(resolution, "RenderSpatial(config, presentationControls);"));
        CHECK(InOrder(spatial, { "if (presentationControls)", "ImGui::Checkbox(\"Preview\"" }));
        CHECK(InOrder(spatial, { "if (presentationControls)", "ReadStatus(" }));
        CHECK(InOrder(spatial, { "if (presentationControls)", "Show centre outline", "Show working region outline" }));
        CHECK(Has(pass, "RenderResolution(config, false);"));
        CHECK(Has(pass, "RenderResolution(&values, false);"));
        std::puts("Test 1 done");
    }
    // 2
    {
        CHECK(Has(resolution, "static std::unordered_map<ImGuiID, int> pendingScales;"));
        CHECK(Has(resolution, "ImGui::GetID(\"Model resolution\")"));
        CHECK(Has(resolution, "config->DlssNrWorkingScale = std::clamp(scalePercent, 25, 200) / 100.0f;"));
        CHECK(Has(resolution, "pendingScales.erase(scaleId);"));
        CHECK(!Has(menu, "static int pendingScale"));
        CHECK(Has(spatial, "static std::unordered_map<ImGuiID, SpatialEdit> edits;"));
        CHECK(!Has(spatial, "static Spatial::Settings pending;"));
        std::puts("Test 2 done");
    }
    // 3
    {
        CHECK(InOrder(pass, { "ImGui::Checkbox(\"Independent resolution and upscaling\", &independent)",
                              "Profiles::SetPassResolutionSettings(extra, Profiles::PassResolutionSettings(*config, "
                              "selectedPass));",
                              "Profiles::ClearPassResolutionSettings(extra);" }));
        CHECK(InOrder(pass, { "Config values = *config;", "Profiles::ApplyPassConfig(values, *config, selectedPass);",
                              "const auto after = Profiles::PassResolutionSettings(values, 0);",
                              "if (!(before == after))", "Profiles::SetPassResolutionSettings(extra, after);" }));
        CHECK(InOrder(pass, { "TreeNode(\"Resolution and upscaling\")", "ImGui::TreePop();" }));
        std::puts("Test 3 done");
    }
    // 4
    {
        CHECK(InOrder(model, { "if (!Profiles::PassReapplies(*config, selectedPass))",
                               "RenderPassResolution(config, selectedPass);", "ImGui::PopID();" }));
        std::puts("Test 4 done");
    }
    // 5
    {
        CHECK(InOrder(resolution, { "ImGui::BeginDisabled(!reduced);", "if (enlarge == 2 || enlarge == 4)",
                                    "GetPrivateUpscaler(Profiles::PassResolutionSettings(*config, 0).privateUpscaler)",
                                    "DLSS\\0FSR 2.2\\0FSR (FidelityFX)\\0XeSS\\0",
                                    "config->DlssNrPrivateUpscaler = backend;", "ImGui::EndDisabled();" }));
        CHECK(Has(resolution, "\"Matched residual + private upscaler\""));
        CHECK(Has(resolution, "\"Lighting + colour + private upscaler\""));
        std::puts("Test 5 done");
    }
    // 6
    {
        CHECK(InOrder(pass, { "ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));",
                              "ImGui::TextWrapped(\"Inherits pass 1:", "ImGui::PopStyleColor();" }));
        CHECK(!Has(pass, "ImGui::TextDisabled(\"Inherits pass 1"));
        std::puts("Test 6 done");
    }

    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("All 6 tests passed");
    return 0;
}
