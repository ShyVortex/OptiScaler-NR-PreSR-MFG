#include "../OptiScaler/framegen/dlssg/AmpereMfgLoader.h"
#include "../OptiScaler/nvapi/NgxArchSpoofPolicy.h"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

// NGX/Ampere arch spoof policy (docs/issues/FG/FG-AMPERE-NGX-BLACKWELL-ARCH.md):
// 1. Internal Ampere NGX core gets Blackwell only with Internal active, runtime actually loaded and 310.9 (not 310.1).
// 2. Missing DLL / 310.1 / non-NGX callers keep Ada for FG callers; non-FG modules keep the physical architecture.
// 3. External ownership is never taken for the default sdli1995 package, a missing DLL or an explicit SpoofArch 1/0.
// 4. External ownership covers the proxy's callers (game .exe, OTA 190_E658700.dll, sl.*, dlssg/version) and Turing
//    reports Blackwell to FG callers including NGX core; non-FG modules are excluded.
// 5. Production wiring uses the policy and keeps sdli1995 External on the proxy's path.

using namespace NgxArchSpoofPolicy;

static std::string ReadSource(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(1);
    }
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

static Inputs Internal(uint32_t realArch = kAmpere)
{
    Inputs in;
    in.realArch = realArch;
    in.mfgUnlockEnabled = true;
    in.internalMfgActive = true;
    in.runtimeLoaded = true;
    return in;
}

static Inputs External(uint32_t realArch = kAmpere)
{
    Inputs in;
    in.realArch = realArch;
    in.mfgUnlockEnabled = true;
    in.externalFgMode = true;
    in.externalSpoofOwned = true;
    in.runtimeLoaded = true;
    return in;
}

int main()
{
    std::printf("NGX arch spoof policy tests\n");

    // Test 1: constants.
    static_assert(kTuring == 0x160u);
    static_assert(kAmpere == 0x170u);
    static_assert(kAda == 0x190u);
    static_assert(kBlackwell == 0x1B0u);
    std::printf(
        "  [PASS] Test 1: architecture constants are Turing 0x160, Ampere 0x170, Ada 0x190, Blackwell 0x1B0.\n");

    // Test 2: caller classification.
    {
        assert(IsNgxCoreCaller("_nvngx.dll"));
        assert(IsNgxCoreCaller("NVNGX.DLL"));
        assert(IsNgxCoreCaller("C:\\Windows\\System32\\_nvngx.dll"));
        assert(IsNgxCoreCaller("my_nvngx_helper.dll"));
        assert(!IsNgxCoreCaller("nvngx_dlss.dll"));
        assert(!IsNgxCoreCaller("sl.dlss_g.dll"));

        for (const char* name :
             { "190_E658700.dll", "190_e658700.DLL", "C:\\ProgramData\\NVIDIA\\NGX\\190_E658700.dll" })
            assert(IsOtaNgxPluginName(name));
        for (const char* name : { "190_E65870G.dll", "190_E658700.bin", "foo_bar.dll", "190_.dll", "_E658700.dll" })
            assert(!IsOtaNgxPluginName(name));

        for (const char* name : { "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssg.dll", "nvngx_dlssnr.dll",
                                  "nvapi64.dll", "nvapi.dll", "sm86_backend.dll", "C:\\x\\payload.bin" })
            assert(IsNonFgModule(name));
        for (const char* name : { "_nvngx.dll", "nvngx.dll", "game.exe", "sl.dlss_g.dll", "190_E658700.dll" })
            assert(!IsNonFgModule(name));

        assert(IsProxyFgCaller("Resonance.exe"));
        assert(IsProxyFgCaller("C:\\Games\\AC Shadows\\ACShadows.exe"));
        assert(IsProxyFgCaller("190_E658700.dll"));
        assert(IsProxyFgCaller("sl.common.dll"));
        assert(IsProxyFgCaller("sl.dlss_g.dll"));
        assert(IsProxyFgCaller("sl.interposer.dll"));
        assert(IsProxyFgCaller("dlssg_sm86.dll"));
        assert(IsProxyFgCaller("version.dll"));
        assert(IsProxyFgCaller("_nvngx.dll"));
        assert(!IsProxyFgCaller("nvngx_dlss.dll"));
        assert(!IsProxyFgCaller("nvngx_dlssd.dll"));
        assert(!IsProxyFgCaller("nvngx_dlssnr.dll"));
        assert(!IsProxyFgCaller("nvngx_dlssg.dll"));
        assert(!IsProxyFgCaller("nvapi64.dll"));
        assert(!IsProxyFgCaller("sm86_backend.dll"));
        assert(!IsProxyFgCaller("model.bin"));
        std::printf("  [PASS] Test 2: NGX core, OTA plugin, proxy FG callers and non-FG exclusions classified.\n");
    }

    // Test 3: Internal Ampere 310.9 loaded.
    {
        const Inputs in = Internal();
        auto d = Decide("_nvngx.dll", in);
        assert(d.active && d.fgCaller && d.spoof && d.target == kBlackwell);
        for (const char* caller :
             { "sl.dlss_g.dll", "sl.common.dll", "sl.interposer.dll", "version.dll", "dlssg_sm86.dll" })
        {
            d = Decide(caller, in);
            assert(d.active && d.fgCaller && d.spoof && d.target == kAda);
        }
        for (const char* caller :
             { "tlou-ii.exe", "190_E658700.dll", "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssnr.dll",
               "nvngx_dlssg.dll", "nvapi64.dll", "sm86_backend.dll", "model.bin" })
        {
            d = Decide(caller, in);
            assert(d.active && !d.fgCaller && !d.spoof);
        }
        std::printf("  [PASS] Test 3: Internal Ampere 310.9 gives NGX core Blackwell, other FG callers Ada, non-FG "
                    "physical.\n");
    }

    // Test 4: Internal negative conditions.
    {
        Inputs missing = Internal();
        missing.runtimeLoaded = false;
        auto d = Decide("_nvngx.dll", missing);
        assert(d.active && d.fgCaller && d.spoof && d.target == kAda); // no Blackwell without a loaded DLL

        Inputs legacy = Internal();
        legacy.is3101Runtime = true;
        d = Decide("_nvngx.dll", legacy);
        assert(d.spoof && d.target == kAda);

        Inputs notInternal = Internal();
        notInternal.internalMfgActive = false;
        d = Decide("_nvngx.dll", notInternal);
        assert(d.spoof && d.target == kAda);

        Inputs unlockOff = Internal();
        unlockOff.mfgUnlockEnabled = false;
        d = Decide("_nvngx.dll", unlockOff);
        assert(d.active && d.fgCaller && !d.spoof);

        Inputs turing = Internal(kTuring);
        d = Decide("_nvngx.dll", turing);
        assert(d.active && !d.fgCaller && !d.spoof); // Turing NGX core keeps physical arch in Internal mode
        d = Decide("sl.dlss_g.dll", turing);
        assert(d.active && d.fgCaller && d.spoof && d.target == kAda);

        for (uint32_t arch : { kAda, kBlackwell, 0u })
        {
            Inputs other = Internal(arch);
            d = Decide("_nvngx.dll", other);
            assert(!d.active && !d.spoof);
        }
        std::printf("  [PASS] Test 4: Internal missing DLL, 310.1, non-Internal, unlock off, Turing NGX and other "
                    "arches stay Ada/physical.\n");
    }

    // Test 5: External ownership decision.
    {
        assert(!ExternalOwnsArchSpoof(false, true, false)); // sdli1995/unknown not eligible
        assert(ExternalOwnsArchSpoof(true, true, false));
        assert(!ExternalOwnsArchSpoof(true, false, false)); // missing DLL
        assert(!ExternalOwnsArchSpoof(true, true, true));   // explicit 1/0 escape hatch

        assert(IsExplicitSpoofArchSetting("1"));
        assert(IsExplicitSpoofArchSetting("true"));
        assert(IsExplicitSpoofArchSetting(" TRUE "));
        assert(IsExplicitSpoofArchSetting("0"));
        assert(IsExplicitSpoofArchSetting("false"));
        assert(!IsExplicitSpoofArchSetting("auto"));
        assert(!IsExplicitSpoofArchSetting(""));
        assert(!IsExplicitSpoofArchSetting("banana"));

        AmpereMfgLoader::Status sdli;
        sdli.DllFound = sdli.DllLoaded = true;
        sdli.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sdli, "auto"));

        AmpereMfgLoader::Status sily;
        sily.DllFound = sily.DllLoaded = true;
        sily.Variant = AmpereMfgLoader::ModVariant::SilyNoMeta;
        assert(AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "auto"));
        assert(AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, ""));
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "1"));
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "true"));
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "0"));
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "false"));

        sily.DllLoaded = false;
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "auto"));

        sily.DllLoaded = true;
        sily.FsrFallbackActive = true;
        assert(!AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(sily, "auto"));
        std::printf("  [PASS] Test 5: External ownership excludes sdli1995, missing DLL/fallback and explicit 1/0.\n");
    }

    // Test 6: External owned Ampere.
    {
        const Inputs in = External();
        auto d = Decide("_nvngx.dll", in);
        assert(d.active && d.fgCaller && d.spoof && d.target == kBlackwell);

        Inputs legacy = in;
        legacy.is3101Runtime = true;
        d = Decide("_nvngx.dll", legacy);
        assert(d.spoof && d.target == kAda);

        for (const char* caller : { "Resonance.exe", "190_E658700.dll", "sl.common.dll", "sl.dlss_g.dll",
                                    "sl.interposer.dll", "version.dll", "dlssg_sm86.dll" })
        {
            d = Decide(caller, in);
            assert(d.active && d.fgCaller && d.spoof && d.target == kAda);
        }
        for (const char* caller : { "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssnr.dll", "nvngx_dlssg.dll",
                                    "nvapi64.dll", "sm86_backend.dll", "payload.bin" })
        {
            d = Decide(caller, in);
            assert(d.active && !d.fgCaller && !d.spoof);
        }
        std::printf("  [PASS] Test 6: External owned Ampere gives NGX core Blackwell, proxy callers Ada, non-FG "
                    "physical.\n");
    }

    // Test 7: External owned Turing matches proxy Auto (Blackwell for FG callers including NGX core).
    {
        for (bool is3101 : { false, true })
        {
            Inputs in = External(kTuring);
            in.is3101Runtime = is3101;
            for (const char* caller : { "_nvngx.dll", "sl.dlss_g.dll", "sl.common.dll", "sl.interposer.dll",
                                        "Resonance.exe", "190_E658700.dll", "version.dll", "dlssg_sm86.dll" })
            {
                const auto d = Decide(caller, in);
                assert(d.active && d.fgCaller && d.spoof && d.target == kBlackwell);
            }
            for (const char* caller : { "nvngx_dlss.dll", "nvngx_dlssd.dll", "nvngx_dlssnr.dll", "nvapi64.dll",
                                        "sm86_backend.dll", "model.bin" })
            {
                const auto d = Decide(caller, in);
                assert(d.active && !d.fgCaller && !d.spoof);
            }
        }
        std::printf("  [PASS] Test 7: External owned Turing reports Blackwell to FG callers including NGX core.\n");
    }

    // Test 8: External unowned / missing runtime leaves the proxy path untouched; other arches are not spoofed.
    {
        Inputs unowned = External();
        unowned.externalSpoofOwned = false;
        auto d = Decide("_nvngx.dll", unowned);
        assert(!d.active && !d.spoof);
        d = Decide("sl.dlss_g.dll", unowned);
        assert(!d.active && !d.spoof);

        Inputs missing = External();
        missing.runtimeLoaded = false;
        d = Decide("_nvngx.dll", missing);
        assert(!d.active && !d.spoof);

        Inputs ada = External(kAda);
        d = Decide("_nvngx.dll", ada);
        assert(d.active && d.fgCaller && !d.spoof);
        Inputs blackwell = External(kBlackwell);
        d = Decide("sl.dlss_g.dll", blackwell);
        assert(d.active && d.fgCaller && !d.spoof);
        std::printf("  [PASS] Test 8: unowned/missing-runtime External and non-Turing/Ampere hardware are not "
                    "spoofed.\n");
    }

    // Test 9: INI writer ownership and Turing rules.
    {
        const auto makeIni = [](const char* spoof, bool owns, uint32_t arch)
        {
            return AmpereMfgLoader::FormatIniContent030(5, 1, "Auto", "Auto", 0, "Auto", 1, spoof, false, 0.0f, false,
                                                        owns, arch);
        };
        // sdli1995 External (not owned) + auto + Ampere: proxy spoof stays on, key omitted (pre-change behavior).
        assert(makeIni("Auto", false, kAmpere).find("SpoofArchToGame") == std::string::npos);
        // Owned External/Internal + auto: proxy hook disabled.
        assert(makeIni("Auto", true, kAmpere).find("SpoofArchToGame=0\n") != std::string::npos);
        // Explicit escape hatches are always preserved.
        assert(makeIni("1", true, kAmpere).find("SpoofArchToGame=1\n") != std::string::npos);
        assert(makeIni("0", true, kAmpere).find("SpoofArchToGame=0\n") != std::string::npos);
        // Turing keeps SpoofArchToGame=0 regardless (existing safety).
        assert(makeIni("Auto", false, kTuring).find("SpoofArchToGame=0\n") != std::string::npos);
        std::printf("  [PASS] Test 9: INI ownership keeps sdli1995 External auto omitted and respects 1/0 and "
                    "Turing.\n");
    }

    // Test 10: production wiring.
    {
        const std::string hooks = ReadSource("OptiScaler/nvapi/NvApiHooks.cpp");
        assert(hooks.find("#include \"NgxArchSpoofPolicy.h\"") != std::string::npos);
        assert(hooks.find("NgxArchSpoofPolicy::Decide(") != std::string::npos);
        assert(hooks.find("AmpereMfgLoader::OptiScalerOwnsExternalArchSpoof(") != std::string::npos);
        assert(hooks.find("AmpereMfgLoader::GetStatus()") != std::string::npos);
        assert(hooks.find("EXPERIMENT") == std::string::npos);
        // The hardcoded Blackwell value must live in the policy header, not in the hook.
        assert(hooks.find("0x1B0") == std::string::npos);
        assert(hooks.find("0x1b0") == std::string::npos);

        // External branch hands out our hook only behind the ownership check (sdli1995 keeps raw NVAPI).
        const size_t external = hooks.find("if (State::Instance().externalFrameGeneration)");
        assert(external != std::string::npos);
        const size_t externalEnd = hooks.find("if (!o_NvAPI_QueryInterface)", external);
        assert(externalEnd != std::string::npos);
        const std::string externalBody = hooks.substr(external, externalEnd - external);
        const size_t archCondition = externalBody.find("InterfaceId == GET_ID(NvAPI_GPU_GetArchInfo)");
        const size_t ownership = externalBody.find("OptiScalerOwnsExternalArchSpoof(");
        const size_t archReturn = externalBody.find("return &hkNvAPI_GPU_GetArchInfo;");
        assert(archCondition != std::string::npos && ownership != std::string::npos && archReturn != std::string::npos);
        assert(archCondition < ownership && ownership < archReturn);
        // Existing External branches remain present.
        assert(externalBody.find("GET_ID(NvAPI_DRS_GetSetting)") != std::string::npos);
        assert(externalBody.find("GET_ID(NvAPI_D3D12_SetFlipConfig)") != std::string::npos);
        assert(externalBody.find("NrPassBorrow::WrapInterface(") != std::string::npos);

        const std::string loaderH = ReadSource("OptiScaler/framegen/dlssg/AmpereMfgLoader.h");
        const std::string loaderCpp = ReadSource("OptiScaler/framegen/dlssg/AmpereMfgLoader.cpp");
        assert(loaderH.find("return variant == ModVariant::SilyNoMeta;") != std::string::npos);
        assert(loaderH.find("NgxArchSpoofPolicy::ExternalOwnsArchSpoof(") != std::string::npos);
        assert(loaderH.find("NgxArchSpoofPolicy::IsExplicitSpoofArchSetting(") != std::string::npos);
        assert(loaderCpp.find("OptiScalerOwnsExternalArchSpoof(GetStatus(), spoofArch)") != std::string::npos);
        assert(loaderCpp.find("optiScalerOwnsArchSpoof") != std::string::npos);
        std::printf("  [PASS] Test 10: NvApiHooks and AmpereMfgLoader wire the policy; sdli1995 External is "
                    "unchanged.\n");
    }

    std::printf("All NGX arch spoof policy tests passed.\n");
    return 0;
}
