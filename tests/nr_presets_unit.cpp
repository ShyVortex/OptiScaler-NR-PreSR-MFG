// NR presets (upstream wilsjo2 e468b65d, adapted to the fork's settings): the real dlssnr/DlssNr_Presets.cpp,
// built with g++ against stand-ins for pch.h, Config.h and Util.h (tests/nr_presets/).
//
// Build from the repository root, then run it there (it reads OptiScaler/Config.h and the preset source):
//   g++ -std=c++20 -O2 -Wall -Wextra -Itests/nr_presets -Iexternal/simpleini
//       tests/nr_presets_unit.cpp OptiScaler/dlssnr/DlssNr_Presets.cpp -o /tmp/nr_presets_unit
// (external/simpleini is a submodule: git submodule update --init external/simpleini.)
#include "Config.h"
#include "Util.h"
#include "../OptiScaler/dlssnr/DlssNr_Presets.h"

#include <algorithm>
#include <cstdio>
#include <format>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace
{
std::filesystem::path g_root;
int g_failed = 0;

void expect(bool yes, const std::string& why)
{
    if (!yes)
    {
        std::printf("FAIL %s\n", why.c_str());
        ++g_failed;
    }
}

std::string ReadText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

void SetSample(Config& c)
{
    c.DlssNrRunBeforeSr = false;
    c.DlssNrDenoiseFirstStep = 3;
    c.DlssNrPreset = 2u;
    c.DlssNrIntensity = 0.65f;
    c.DlssNrLocalTone = 0.1f;
    c.DlssNrPasses = 3u;
    c.DlssNrReapplyGain = 0.5f;
    c.DlssNrScalingDownscaler = Scaler::Kaiser3;
    c.DlssNrColourStrength = 1.75f;
    c.DlssNrExposureTrimAnchors = std::string("0.1:1.2;0.9:0.8");
    c.DlssNrPassOverrides[0].reapply = true;
    c.DlssNrPassOverrides[1].intensity = 0.3f;
    c.DlssNrPassOverrides[28].preset = 1u;        // Pass30Preset
    c.DlssNrPassOverrides[1].workingScale = 0.5f; // Pass3 at its own size
    c.DlssNrPassOverrides[1].scalingDownscaler = Scaler::FSR1;
    c.DlssNrPassOverrides[1].transfer = 2u;
    c.DlssNrPassOverrides[1].privateUpscaler = 3;
    c.DlssNrPassOverrides[1].spatialShiftY = -1.5f;
    c.DlssNrPassOverrides[2].borrowBelow = true; // Pass4 borrows 1/8 and below
    c.DlssNrPassOverrides[2].borrowLevel = 8u;
}
} // namespace

std::filesystem::path Util::DllPath() { return g_root / "OptiScaler.dll"; }

int main()
{
    g_root = std::filesystem::temp_directory_path() / std::format("nr_presets_unit_{}", std::rand());
    std::filesystem::remove_all(g_root);
    std::filesystem::create_directories(g_root);
    using namespace DlssNr::Presets;

    // 1. Nothing set: nothing captured.
    {
        Config c;
        expect(Capture(c).empty(), "a default Config captured settings");
    }

    // 2. Every value type as text, and back.
    {
        Config c;
        SetSample(c);
        const auto values = Capture(c);
        const auto at = [&](const char* key)
        {
            const auto found = values.find(key);
            return found == values.end() ? std::string("(absent)") : found->second;
        };
        expect(values.size() == 20, std::format("captured {} values, expected 20", values.size()));
        expect(at("RunBeforeSR") == "false", "bool as text");
        expect(at("DenoiseFirstStep") == "3", "int as text");
        expect(at("Preset") == "2", "uint as text");
        expect(at("Intensity") == "0.65", "float as text (shortest form)");
        expect(at("ScalingDownscaler") == "6", "Scaler as its number");
        expect(at("ExposureTrimAnchors") == "0.1:1.2;0.9:0.8", "string as text");
        expect(at("Pass2Reapply") == "true", "Pass2Reapply");
        expect(at("Pass3Intensity") == "0.3", "Pass3Intensity");
        expect(at("Pass30Preset") == "1", "Pass30Preset: the model is saved for every pass (rule 6)");
        expect(at("Pass3WorkingScale") == "0.5", "Pass3WorkingScale");
        expect(at("Pass3ScalingDownscaler") == "0", "Pass3ScalingDownscaler as its number");
        expect(at("Pass3Transfer") == "2", "Pass3Transfer");
        expect(at("Pass3PrivateUpscaler") == "3", "Pass3PrivateUpscaler");
        expect(at("Pass3SpatialShiftY") == "-1.5", "Pass3SpatialShiftY");
        expect(at("Pass3SpatialCompression") == "(absent)", "an unset per-pass key was captured");
        expect(at("Pass4BorrowBelow") == "true", "Pass4BorrowBelow");
        expect(at("Pass4BorrowLevel") == "8", "Pass4BorrowLevel");
        expect(at("Pass4BorrowTransformer") == "(absent)", "an unset borrow key was captured");

        Config d;
        d.DlssNrSkinDetail = 0.2f; // set before, absent from the preset: goes back to unset
        Apply(d, values);
        expect(Capture(d) == values, "Apply then Capture does not give the same values");
        expect(!d.DlssNrSkinDetail.has_value(), "an option absent from the preset stayed set");
        expect(d.DlssNrScalingDownscaler == std::optional(Scaler::Kaiser3), "Scaler read back");
        expect(d.DlssNrPassOverrides[28].preset == std::optional(1u), "Pass30Preset read back");
        expect(d.DlssNrPassOverrides[1].scalingDownscaler == std::optional(Scaler::FSR1),
               "Pass3ScalingDownscaler read back");
        expect(d.DlssNrPassOverrides[1].workingScale == std::optional(0.5f), "Pass3WorkingScale read back");
        expect(d.DlssNrPassOverrides[2].borrowBelow == std::optional(true), "Pass4BorrowBelow read back");
        expect(d.DlssNrPassOverrides[2].borrowLevel == std::optional(8u), "Pass4BorrowLevel read back");
        expect(!d.DlssNrPassOverrides[2].borrowTransformer.has_value(), "an absent borrow key was set");
    }

    // 3. Values that cannot be read leave the option unset.
    {
        Config c;
        c.DlssNrIntensity = 0.5f;
        c.DlssNrPasses = 2u;
        c.DlssNrScalingDownscaler = Scaler::FSR1;
        c.DlssNrHdrTransfer = true;
        Apply(c, { { "Intensity", "abc" },
                   { "Passes", "-1" },
                   { "ScalingDownscaler", "99" },
                   { "HdrTransfer", "maybe" },
                   { "ColourStrength", "nan" },
                   { "WhitePointTrim", "1.5x" } });
        expect(!c.DlssNrIntensity.has_value() && !c.DlssNrPasses.has_value() &&
                   !c.DlssNrScalingDownscaler.has_value() && !c.DlssNrHdrTransfer.has_value() &&
                   !c.DlssNrColourStrength.has_value() && !c.DlssNrWhitePointTrim.has_value(),
               "a value that cannot be read was applied");
    }

    // 4. What a preset holds, read from the source: session settings and stay out; per-pass resolution and borrowing
    // are in.
    {
        const auto source = ReadText("OptiScaler/dlssnr/DlssNr_Presets.cpp");
        expect(!source.empty(), "run the test from the repository root");
        for (const char* session :
             { "\"Enabled\"", "\"ToggleKey\"", "\"ApplyModel\"", "\"HoldFrame\"", "\"Compare", "\"DebugView\"",
               "\"ShowSkinMask\"", "\"UnlockGameNR\"", "\"Preload\"", "\"SpatialShow" })
            expect(source.find(session) == std::string::npos,
                   std::string("a preset holds the session option ") + session);
        // Pass borrowing (step 5) is saved, every key of it.
        for (const char* key : { "BorrowTransformer", "BorrowBelow", "BorrowLevel" })
            expect(source.find(std::format("key(\"{}\")", key)) != std::string::npos,
                   std::string("the borrow key is not saved: ") + key);
        expect(source.find("if (i < 2)") == std::string::npos, "Pass{N}Preset is limited to passes 2 and 3");
        // Per-pass resolution (step 4) is saved, every key of it.
        for (const char* key : { "WorkingScale", "ScalingDownscaler", "Transfer", "PrivateUpscaler",
                                 "SpatialCompression", "SpatialCenterX", "SpatialCenterY", "SpatialWorkX",
                                 "SpatialWorkY", "SpatialOffsetX", "SpatialOffsetY", "SpatialShiftX", "SpatialShiftY" })
            expect(source.find(std::format("key(\"{}\")", key)) != std::string::npos,
                   std::string("the per-pass key is not saved: ") + key);
    }

    // 5. Every field of the stand-in Config is declared the same way in OptiScaler/Config.h.
    {
        const auto real = ReadText("OptiScaler/Config.h");
        std::ifstream stub("tests/nr_presets/Config.h");
        std::string line;
        unsigned checked = 0;
        while (std::getline(stub, line))
        {
            const auto first = line.find_first_not_of(' ');
            if (first == std::string::npos || line.compare(first, 15, "CustomOptional<") != 0)
                continue;
            expect(real.find(line.substr(first)) != std::string::npos, "Config.h changed: " + line.substr(first));
            ++checked;
        }
        expect(checked >= 65, std::format("only {} stand-in declarations checked", checked));
    }

    // 6. Names.
    {
        expect(!NameError("").empty() && !NameError("   ").empty(), "an empty name was accepted");
        expect(!NameError(std::string(65, 'a')).empty() && NameError(std::string(64, 'a')).empty(), "64 characters");
        for (const char* bad : { "a/b", "a\\b", "a:b", "a*b", "a?b", "a\"b", "a<b", "a>b", "a|b", "a\tb" })
            expect(!NameError(bad).empty(), std::string("a name with a forbidden character: ") + bad);
        expect(!NameError("con").empty() && !NameError("LPT1").empty(), "a reserved Windows name was accepted");
        expect(NameError("Sharp night").empty(), "an ordinary name was refused");
        expect(Cleaned("  Sharp night. ") == "Sharp night", "spaces and trailing dots are trimmed");
    }

    // 7. Files: save, list, read, load, rename, delete.
    {
        Config c;
        SetSample(c);
        expect(Save("Sharp night", c).empty(), "save");
        expect(Save("alpha", c).empty(), "save a second");
        expect(std::filesystem::is_regular_file(g_root / "nr-presets" / "Sharp night.ini"),
               "the file is not in the nr-presets folder beside the DLL");
        expect((List() == std::vector<std::string> { "alpha", "Sharp night" }), "List: alphabetical, ignoring case");
        expect(Exists("Sharp night") && Exists(" Sharp night ") && !Exists("nope"), "Exists");

        Config empty;
        expect(Save("Empty", empty).empty(), "save a preset with nothing set");
        Values values;
        expect(Read("Empty", values).empty() && values.size() == 1 && values.count("PresetVersion"),
               "an empty preset keeps its section and version");

        Config d;
        expect(Load("Sharp night", d).empty(), "load");
        expect(Capture(d) == Capture(c), "a loaded preset differs from the saved settings");
        expect(!Load("nope", d).empty(), "loading a missing preset succeeded");

        expect(!Rename("Sharp night", "alpha").empty(), "rename over another preset was allowed");
        expect(Rename("Sharp night", "Bright day").empty() && Exists("Bright day") && !Exists("Sharp night"), "rename");
        expect(!Rename("Bright day", "a/b").empty(), "rename to a bad name was allowed");

        std::ofstream(g_root / "nr-presets" / "broken.ini") << "[Other]\nKey=1\n";
        expect(!Read("broken", values).empty(), "a file without the DlssNr section was read as a preset");

        expect(Delete("alpha").empty() && !Exists("alpha"), "delete");
        expect(!Delete("alpha").empty(), "deleting a missing preset succeeded");
    }

    std::filesystem::remove_all(g_root);
    if (g_failed)
    {
        std::printf("nr_presets_unit: %d check(s) failed\n", g_failed);
        return 1;
    }
    std::puts("nr_presets_unit: all checks passed");
    return 0;
}
