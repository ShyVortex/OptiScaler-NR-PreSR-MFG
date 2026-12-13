// "NR presets and calibration" menu section (upstream wilsjo2 e468b65d): source wiring and the menu width rules
// (rule 10).
//
// Build and run from the repository root:
//   g++ -std=c++20 -O2 -Wall -Wextra tests/nr_presets_menu_unit.cpp -o /tmp/nr_presets_menu_unit
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace
{
int g_failed = 0;

void expect(bool yes, const char* why)
{
    if (!yes)
    {
        std::printf("FAIL %s\n", why);
        ++g_failed;
    }
}

std::string Read(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

bool Has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

unsigned Count(const std::string& text, const char* what)
{
    unsigned count = 0;
    for (auto at = text.find(what); at != std::string::npos; at = text.find(what, at + 1))
        ++count;
    return count;
}
} // namespace

int main()
{
    const auto menu = Read("OptiScaler/dlssnr/DlssNr_Menu.cpp");
    const auto controls = Read("OptiScaler/dlssnr/DlssNr_MenuControls.cpp");
    const auto sections = Read("OptiScaler/dlssnr/DlssNr_MenuSections.h");
    const auto presets = Read("OptiScaler/dlssnr/DlssNr_MenuPresets.cpp");
    const auto project = Read("OptiScaler/OptiScaler.vcxproj");
    const auto filters = Read("OptiScaler/OptiScaler.vcxproj.filters");
    expect(!menu.empty() && !presets.empty(), "run the test from the repository root");

    // 1. The section is drawn inside the "DLSS Neural Rendering" header, after "Inspect NR".
    {
        const auto header = menu.find("ScopedCollapsingHeader(\"DLSS Neural Rendering\")");
        const auto inspect = menu.find("ImGui::CollapsingHeader(\"Inspect NR\")");
        const auto section = menu.find("ImGui::CollapsingHeader(\"NR presets and calibration\")");
        expect(header != std::string::npos && inspect != std::string::npos && section != std::string::npos &&
                   header < inspect && inspect < section,
               "the section follows Inspect NR inside the NR header");
        expect(Has(menu, "RenderPresets(config);"), "the section draws RenderPresets");
    }

    // 2. One edit pass for the Model section and the calibrator.
    expect(Has(sections, "inline unsigned& EditPass()") && Has(sections, "void RenderPresets(Config* config);"),
           "EditPass and RenderPresets are declared");
    expect(Has(controls, "unsigned& selectedPass = EditPass();") && !Has(controls, "static unsigned selectedPass"),
           "the Model section edits EditPass()");
    expect(Has(presets, "const unsigned pass = EditPass();") && Has(presets, "Calibrate::Start(goal, pass, skin);"),
           "the calibrator adjusts the edit pass");

    // 3. Nothing that changes the settings runs while the calibrator holds them.
    expect(Count(presets, "ImGui::BeginDisabled(selected.empty() || calibrating);") == 1 &&
               Has(presets, "ImGui::BeginDisabled(typed[0] == '\\0' || calibrating);") &&
               Has(presets, "ImGui::BeginDisabled(calibrating);"),
           "load, save, rename and the skin option are disabled while calibrating");
    expect(Has(presets, "Calibrate::Cancel();"), "a run can be cancelled");
    expect(Has(presets, "if (ImGui::Button(\"Stop and keep best\"))\n            Calibrate::Finish();"),
           "a run can be stopped with the best values");
    expect(Has(presets, "if (report.stalled)"), "the plateau note is drawn amber");
    expect(Has(presets, "ImGui::BeginDisabled(goal.empty() || !dx12);"), "Calibrate needs a goal and D3D12 NR");

    // 4. Rule 10: nothing placed after a line that may reach the column edge, no right alignment.
    expect(!Has(presets, "ImGui::SameLine();\n            ImGui::TextDisabled(\"NR must be running"),
           "the D3D12 hint follows the button on the same line");
    expect(!Has(presets, "GetContentRegionAvail"), "the section aligns to the column's right edge");
    expect(!Has(presets, "GetWindowWidth"), "the section sizes from the window width");

    // 5. Project entry.
    expect(Has(project, "dlssnr\\DlssNr_MenuPresets.cpp") && Has(filters, "dlssnr\\DlssNr_MenuPresets.cpp"),
           "DlssNr_MenuPresets.cpp is in the project");

    if (g_failed)
    {
        std::printf("nr_presets_menu_unit: %d check(s) failed\n", g_failed);
        return 1;
    }
    std::puts("nr_presets_menu_unit: all checks passed");
    return 0;
}
