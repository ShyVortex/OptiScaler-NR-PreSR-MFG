// Finished-picture NR and an in-game resolution below the screen's: which sizes match, and what the menu says.
// Build and run from the repo root: g++ -std=c++20 tests/nr_finished_size_unit.cpp && ./a.out
#include "../OptiScaler/dlssnr/DlssNr_FinishedSize.h"
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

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

    SkipNotice notice;
    bool early = false;
    for (unsigned i = 0; i < 100; ++i) // edited picture, then a second window
    {
        early |= notice.Skipped();
        notice.Applied();
    }
    Check(!early, "8. a second window between edited pictures reports nothing");
    unsigned presents = 1;
    while (!notice.Skipped() && presents < 100)
        ++presents;
    Check(presents == SkipNotice::kPresents && notice.Skipped(),
          "9. a lasting mismatch is reported and stays reported");

    const auto dx12 = Read("OptiScaler/shaders/dlssnr/DlssNr_Dx12_FinishedCompose.cpp");
    const auto vk = Read("OptiScaler/dlssnr/DlssNrFinished_Vk.cpp");
    Check(Has(dx12, "FinishedSize::Classify") && Has(dx12, "FinishedSize::SkippedMessage") &&
              Has(dx12, "sizeNotice.Applied()") && !Has(dx12, "slot.frame.OutputWidth == desc.Width"),
          "10. DX12 and the D3D11 bridge decide and report through the rule");
    Check(Has(vk, "FinishedSize::Classify") && Has(vk, "FinishedSize::SkippedMessage") &&
              Has(vk, "sizeNotice.Applied()"),
          "11. Vulkan decides and reports through the rule");

    const auto menu = Read("OptiScaler/dlssnr/DlssNr_Menu.cpp");
    const auto real = menu.find("else if (finishedPicture && feature && feature->FrameCount() > 0)");
    const auto waiting = menu.find("Waiting for the upscaler to run.");
    Check(real != std::string::npos && waiting != std::string::npos && real < waiting,
          "12. the menu blames the upscaler only when none has run");

    std::printf(failures ? "%d FAILED\n" : "ALL PASS\n", failures);
    return failures != 0;
}
