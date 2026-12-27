// Finished-picture NR and an in-game resolution below the screen's: which sizes match, and what the menu says.
// Build and run from the repo root: g++ -std=c++20 tests/nr_finished_size_unit.cpp && ./a.out
#include "../OptiScaler/dlssnr/DlssNr_FinishedSize.h"
#include "../OptiScaler/shaders/dlssnr/DlssNr_Common.h"
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifndef SOURCE_DIR
#define SOURCE_DIR "."
#endif

using namespace DlssNr::FinishedSize;

static int failures = 0;

static void Check(bool ok, const char* name)
{
    std::printf("  [%s] %s\n", ok ? "PASS" : "FAIL", name);
    failures += ok ? 0 : 1;
}

static std::string Read(const char* path)
{
    std::ifstream file(std::string(SOURCE_DIR) + "/" + path);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

// One row of dlssnr.hlsl's mode 2 (DlssNrMode_Downsample).
static std::vector<float> Resample(const std::vector<float>& source, int width)
{
    std::vector<float> out(width);
    for (int x = 0; x < width; ++x)
    {
        const float x0 = (float) x * source.size() / width, x1 = (float) (x + 1) * source.size() / width;
        float sum = 0;
        for (int i = (int) std::floor(x0); i <= (int) std::ceil(x1) - 1; ++i)
            sum += source[std::clamp(i, 0, (int) source.size() - 1)] *
                   std::max(std::min(x1, i + 1.0f) - std::max(x0, (float) i), 0.0f);
        out[x] = sum / (x1 - x0);
    }
    return out;
}

static bool Has(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

int main()
{
    std::printf("NR finished-picture size unit tests\n");

    Check(Classify({ 2560, 1440 }, { 2560, 1440 }) == Match::Same, "1. equal sizes");
    Check(Classify({ 1920, 1080 }, { 2560, 1440 }) == Match::Scaled, "2. 1080p on a 1440p picture is scaled");
    Check(Classify({ 3840, 2160 }, { 2560, 1440 }) == Match::Scaled, "3. a larger output of the same shape is scaled");
    Check(Classify({ 1366, 768 }, { 1920, 1080 }) == Match::Scaled, "4. whole-pixel rounding keeps the shape");
    Check(Classify({ 1920, 1080 }, { 1920, 1200 }) == Match::Different &&
              Classify({ 2560, 1080 }, { 2560, 1440 }) == Match::Different &&
              Classify({ 1280, 960 }, { 1920, 1080 }) == Match::Different,
          "5. another shape is not scaled");
    Check(Classify({ 0, 1080 }, { 2560, 1440 }) == Match::Different &&
              Classify({ 1920, 1080 }, { 0, 0 }) == Match::Different,
          "6. an unknown size never matches");

    const auto message = SkippedMessage({ 1920, 1080 }, { 2560, 1440 });
    Check(Has(message, "1920x1080") && Has(message, "2560x1440"), "7. the message names both sizes");

    // One present as ApplyFinishedColor sees it: does it use the stretched capture?
    MismatchStreak streak;
    const auto present = [&](bool sameSize, bool scaled, bool mainWindow)
    {
        if (sameSize)
            streak.Same();
        const bool lasting = !sameSize && scaled && mainWindow && streak.Mismatch();
        return Usable(Match::Scaled, lasting, mainWindow);
    };
    bool early = false;
    for (int i = 0; i < 100; ++i)
    {
        early |= present(true, true, true); // the full picture and a small view of it
        early |= present(false, true, true);
    }
    Check(!early, "8. a small view never stands in for the full picture");
    unsigned presents = 1;
    while (!present(false, true, true) && presents < 100)
        ++presents;
    Check(presents <= MismatchStreak::kPresents && present(false, true, true),
          "9. a lasting lower resolution is edited, and stays edited");
    Check(!present(false, true, false) && present(false, true, true),
          "10. a second window is refused and does not disturb the main one");
    Check(Usable(Match::Same, false, false) && !Usable(Match::Different, true, true),
          "11. equal sizes always work, another shape never does");

    // The model sees the picture's size; vectors stay relative to the size they were measured in.
    DlssNrMotionScaleInput in;
    in.workW = in.frameW = 2560, in.workH = in.frameH = 1440;
    in.renderW = 1136, in.renderH = 640;
    in.outputW = 1920, in.outputH = 1080;
    const auto scale = [&](bool lowRes, bool matched)
    {
        in.lowResVectors = lowRes;
        in.matchedGuides = matched;
        in.guideW = lowRes ? 1136 : 1920;
        in.guideH = lowRes ? 640 : 1080;
        return DlssNrModelMotionScale(in);
    };
    const auto near = [](float a, float b) { return std::abs(a - b) < 1e-5f; };
    Check(near(scale(true, false).x, 1.0f) && near(scale(false, false).y, 1.0f),
          "12. the game's own guides keep the game's motion scale");
    Check(near(scale(true, true).x, 2560.0f / 1136) && near(scale(false, true).x, 2560.0f / 1920),
          "13. guides resampled to the picture scale motion by picture / measured size");

    // The saved pre-SR edit: a carrier around 0.5, resized by the shader's area-weighted mode.
    const std::vector<float> edit { 0.5f, 0.5f, 0.5f, 0.9f, 0.1f, 0.5f, 0.5f, 0.5f, 0.5f };
    const auto fitted = Resample(edit, 12); // 3:4, as 1080p to 1440p
    float low = 1, high = 0, before = 0, after = 0;
    for (auto v : edit)
        before += (v - 0.5f) / 9;
    for (auto v : fitted)
        low = std::min(low, v), high = std::max(high, v), after += (v - 0.5f) / 12;
    Check(fitted[0] == 0.5f && fitted[3] == 0.5f && fitted[11] == 0.5f, "14. no edit stays exactly no edit");
    Check(near(before, after) && low >= 0.1f - 1e-5f && high <= 0.9f + 1e-5f,
          "15. edits keep their total and never exceed their range");
    // Source pixels 3 and 4 cover [4, 6.67) of the 12; pixel 5 is 1/3 of the first and 2/3 of the second.
    Check(near(fitted[4], 0.9f) && near(fitted[5], 0.9f / 3 + 0.1f * 2 / 3) && near(fitted[6], 0.1f * 2 / 3 + 0.5f / 3),
          "16. edits land at the same place in the picture");
    const auto shader = Read("OptiScaler/shaders/dlssnr/precompile/dlssnr.hlsl");
    Check(Has(shader, "const float x0 = ((float) id.x * (float) srcW) / (float) gWidth;") &&
              Has(shader, "gTarget[id.xy] = float4(acc / area,"),
          "17. the shader mode is the one modelled above");

    const auto dx12 = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_FinishedCompose.cpp");
    const auto fit = dx12.find("DlssNrMode_Downsample");
    const auto apply = dx12.find("scaled ? slot.residualFit.Get() : slot.residual.Get()");
    Check(fit != std::string::npos && apply != std::string::npos && fit < apply &&
              Has(dx12, "(pq || scrgb) && !scaled;"),
          "18. a stretched picture gets the resized edit, without the brightness fit");
    const auto vk = Read("OptiScaler/dlssnr/DlssNrFinished_Vk.cpp");
    Check(Has(dx12, "FinishedSize::Classify") && Has(dx12, "FinishedSize::Usable") &&
              Has(dx12, "FinishedSize::SkippedMessage") && Has(dx12, "sizeMismatch.Same()") &&
              !Has(dx12, "slot.frame.OutputWidth == desc.Width"),
          "19. DX12 and the D3D11 bridge decide and report through the rule");
    Check(Has(vk, "#include \"DlssNr_FinishedSize.h\"") && Has(vk, "FinishedSize::Classify") &&
              Has(vk, "FinishedSize::SkippedMessage") && Has(vk, "sizeMismatch.Same()"),
          "20. Vulkan decides and reports through the rule");

    const auto menu = Read("OptiScaler/dlssnr/DlssNr_Menu.cpp");
    const auto real = menu.find("else if (finishedPicture && feature && feature->FrameCount() > 0)");
    const auto waiting = menu.find("Waiting for the upscaler to run.");
    Check(real != std::string::npos && waiting != std::string::npos && real < waiting,
          "21. the menu blames the upscaler only when none has run");

    const auto owner = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12.cpp");
    size_t claims = 0;
    for (auto at = owner.find("ClaimMainWindow(swapchain)"); at != std::string::npos;
         at = owner.find("ClaimMainWindow(swapchain)", at + 1))
        ++claims;
    Check(claims == 3 && Has(owner, "MenuWindowOwnerPolicy::Decide("),
          "22. all three present routes ask whether this is the main window");

    std::printf(failures ? "%d FAILED\n" : "ALL PASS\n", failures);
    return failures != 0;
}
