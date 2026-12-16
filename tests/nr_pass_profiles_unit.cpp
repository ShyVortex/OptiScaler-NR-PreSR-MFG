#include <dlssnr/PassProfiles.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>

// Independent resolution per NR pass (upstream wilsjo2 b16dc70b, step 4 of the v0.10.2 port):
// passes 2..30 can have their own model resolution, downsampler, enlargement, private upscaler and peripheral
// compression (docs/issues/NR/NR-UPSTREAM-PASS-RESOLUTION-PORT.md).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -Itests/nr_reapply -IOptiScaler -Iexternal/nvngx_dlss_sdk
//       -o /tmp/nr_pass_profiles_unit tests/nr_pass_profiles_unit.cpp
//   /tmp/nr_pass_profiles_unit
//
// Validates:
// 1. Without per-pass keys every pass resolves to pass 1's sizing and the independent chain is not wanted.
// 2. One key on a pass inherits the other fields from pass 1; an override on an inactive pass is ignored.
// 3. A re-applying pass's resolution keys never switch the independent chain on.
// 4. Clamps: scale 0.25..2 (non-finite gives 1), transfer up to 5, private upscaler 0..3, unknown downscaler.
// 5. SetPassResolutionSettings / ClearPassResolutionSettings round trip and leave model tuning alone.
// 6. ApplyPassConfig gives a one-pass configuration with that pass's model and sizing, all later-pass overrides
//    (re-apply included) cleared, and the source untouched.
// 7. Spatial fields inherit one by one.
// 8. Config wiring: Config.h declares the 13 fields; Config.cpp reads and saves every Pass{N} key; the INI
//    documents the Pass2 keys on auto.

using namespace DlssNr::Profiles;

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

static const char* kKeys[] = { "WorkingScale",       "ScalingDownscaler", "Transfer",       "PrivateUpscaler",
                               "SpatialCompression", "SpatialCenterX",    "SpatialCenterY", "SpatialWorkX",
                               "SpatialWorkY",       "SpatialOffsetX",    "SpatialOffsetY", "SpatialShiftX",
                               "SpatialShiftY" };

int main()
{
    // 1
    {
        Config cfg;
        cfg.DlssNrWorkingScale = 0.5f;
        cfg.DlssNrTransfer = 3u;
        CHECK(!HasPassResolutionOverrides(cfg, 30));
        const auto first = PassResolutionSettings(cfg, 0);
        CHECK(first.workingScale == 0.5f && first.transfer == 3u);
        for (unsigned pass = 1; pass < 30; ++pass)
            CHECK(PassResolutionSettings(cfg, pass) == first);
        std::puts("Test 1 done");
    }
    // 2
    {
        Config cfg;
        cfg.DlssNrWorkingScale = 0.5f;
        cfg.DlssNrPrivateUpscaler = 2;
        cfg.DlssNrPassOverrides[1].workingScale = 1.25f; // pass 3
        CHECK(HasPassResolutionOverride(cfg.DlssNrPassOverrides[1]));
        CHECK(!HasPassResolutionOverrides(cfg, 2)); // pass 3 inactive
        CHECK(HasPassResolutionOverrides(cfg, 3));
        const auto third = PassResolutionSettings(cfg, 2);
        CHECK(third.workingScale == 1.25f && third.privateUpscaler == 2 && third.transfer == 1u);
        CHECK(PassResolutionSettings(cfg, 1).workingScale == 0.5f);
        std::puts("Test 2 done");
    }
    // 3
    {
        Config cfg;
        cfg.DlssNrPassOverrides[0].workingScale = 1.5f;
        cfg.DlssNrPassOverrides[0].reapply = true;
        CHECK(!HasPassResolutionOverrides(cfg, 2));
        cfg.DlssNrPassOverrides[0].reapply = false;
        CHECK(HasPassResolutionOverrides(cfg, 2));
        std::puts("Test 3 done");
    }
    // 4
    {
        Config cfg;
        auto& extra = cfg.DlssNrPassOverrides[0];
        extra.workingScale = std::numeric_limits<float>::quiet_NaN();
        CHECK(PassResolutionSettings(cfg, 1).workingScale == 1.0f);
        extra.workingScale = 5.0f;
        CHECK(PassResolutionSettings(cfg, 1).workingScale == 2.0f);
        extra.workingScale = 0.1f;
        CHECK(PassResolutionSettings(cfg, 1).workingScale == 0.25f);
        extra.transfer = 9u;
        CHECK(PassResolutionSettings(cfg, 1).transfer == 5u);
        extra.privateUpscaler = 7;
        CHECK(PassResolutionSettings(cfg, 1).privateUpscaler == 0);
        extra.privateUpscaler = -1;
        CHECK(PassResolutionSettings(cfg, 1).privateUpscaler == 0);
        extra.privateUpscaler = 3;
        CHECK(PassResolutionSettings(cfg, 1).privateUpscaler == 3);
        extra.scalingDownscaler = Scaler::Count;
        CHECK(PassResolutionSettings(cfg, 1).scalingDownscaler == Scaler::Lanczos3);
        extra.scalingDownscaler = Scaler::Kaiser2;
        CHECK(PassResolutionSettings(cfg, 1).scalingDownscaler == Scaler::Kaiser2);
        std::puts("Test 4 done");
    }
    // 5
    {
        Config cfg;
        auto& extra = cfg.DlssNrPassOverrides[0];
        extra.intensity = 1.5f;
        auto value = PassResolutionSettings(cfg, 1);
        value.workingScale = 0.75f;
        value.spatial.enabled = true;
        value.spatial.centerX = 60.0f;
        SetPassResolutionSettings(extra, value);
        CHECK(HasPassResolutionOverride(extra));
        CHECK(PassResolutionSettings(cfg, 1) == value);
        ClearPassResolutionSettings(extra);
        CHECK(!HasPassResolutionOverride(extra));
        CHECK(PassResolutionSettings(cfg, 1) == PassResolutionSettings(cfg, 0));
        CHECK(extra.intensity.has_value() && extra.intensity.value_or(0.0f) == 1.5f);
        std::puts("Test 5 done");
    }
    // 6
    {
        Config cfg;
        cfg.DlssNrPasses = 3u;
        cfg.DlssNrIntensity = 0.8f;
        cfg.DlssNrPassOverrides[0].intensity = 1.4f;
        cfg.DlssNrPassOverrides[0].style = 2u;
        cfg.DlssNrPassOverrides[0].workingScale = 1.5f;
        cfg.DlssNrPassOverrides[0].spatialCompression = true;
        cfg.DlssNrPassOverrides[1].reapply = true;
        Config dest;
        ApplyPassConfig(dest, cfg, 1);
        CHECK(dest.DlssNrPasses.value_or_default() == 1u);
        CHECK(dest.DlssNrIntensity.value_or_default() == 1.4f);
        CHECK(dest.DlssNrStyle.value_or_default() == 2u);
        CHECK(dest.DlssNrLocalTone.value_or_default() == 0.0f); // later passes default Local tone to 0
        CHECK(dest.DlssNrWorkingScale.value_or_default() == 1.5f);
        CHECK(dest.DlssNrSpatialCompression.value_or_default());
        for (const auto& extra : dest.DlssNrPassOverrides)
            CHECK(!extra.reapply.has_value() && !HasPassResolutionOverride(extra) && !extra.intensity.has_value());
        CHECK(cfg.DlssNrPasses.value_or_default() == 3u);
        CHECK(cfg.DlssNrWorkingScale.value_or_default() == 1.0f);
        CHECK(cfg.DlssNrPassOverrides[1].reapply.value_or(false));
        Config first;
        ApplyPassConfig(first, cfg, 0);
        CHECK(first.DlssNrIntensity.value_or_default() == 0.8f && first.DlssNrWorkingScale.value_or_default() == 1.0f);
        std::puts("Test 6 done");
    }
    // 7
    {
        Config cfg;
        cfg.DlssNrSpatialCompression = true;
        cfg.DlssNrSpatialCenterX = 70.0f;
        cfg.DlssNrSpatialWorkY = 85.0f;
        cfg.DlssNrPassOverrides[0].spatialCenterY = 50.0f;
        const auto second = PassResolutionSettings(cfg, 1).spatial;
        CHECK(second.enabled && second.centerX == 70.0f && second.centerY == 50.0f && second.workY == 85.0f);
        std::puts("Test 7 done");
    }
    // 8
    {
        const auto header = ReadFile("OptiScaler/Config.h");
        const auto source = ReadFile("OptiScaler/Config.cpp");
        const auto ini = ReadFile("OptiScaler.ini");
        CHECK(Has(header, "CustomOptional<float, NoDefault> workingScale;"));
        CHECK(Has(header, "CustomOptional<Scaler, NoDefault> scalingDownscaler;"));
        CHECK(Has(header, "CustomOptional<int, NoDefault> privateUpscaler;"));
        CHECK(Has(header, "spatialOffsetX, spatialOffsetY, spatialShiftX, spatialShiftY;"));
        for (const char* key : kKeys)
        {
            const std::string formatted = std::string("std::format(\"Pass{}") + key + "\", i + 2)";
            size_t count = 0;
            for (size_t at = source.find(formatted); at != std::string::npos; at = source.find(formatted, at + 1))
                ++count;
            CHECK(count == 2); // read and save
            CHECK(Has(ini, std::string("\nPass2") + key + "=auto"));
        }
        CHECK(Has(source, "readEnum<Scaler>(\"DlssNr\", std::format(\"Pass{}ScalingDownscaler\""));
        std::puts("Test 8 done");
    }

    if (failures)
    {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::puts("All 8 tests passed");
    return 0;
}
