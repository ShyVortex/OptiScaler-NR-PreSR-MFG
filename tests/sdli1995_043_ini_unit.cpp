// sdli1995 dlssg_for_sm86 0.4.3 INI keys (FG-AMPERE-MFG-SDLI1995-043-UPDATE.md).
// Build: g++ -std=c++20 -IOptiScaler tests/sdli1995_043_ini_unit.cpp -o sdli1995_043_ini_unit
//
// 1. Values are written only in the mod's canonical spelling; anything else falls back to the safe default.
// 2. ToggleOfficialKey accepts only the key syntax the mod reads; anything else is not written.
// 3. [DLSSG] Mode lands inside the existing [DLSSG] section of a real FormatIniContent030 INI, never a second header.
// 4. SR / RR modes are forced Off when their files are missing (0.4.3 refuses DLSS when sr\ is missing).
// 5. [Debug] is written only when the HUD or a key is set.
// 6. Only a binary that states 0.4.3 or newer gets the new keys.
// 7. The menu learns why a 0.4.3 control is unavailable: no mod, an older mod, or missing SR / RR files.
// 8. Toggle-key choices map to the right virtual keys and OptiScaler's own hotkeys are reported as taken.
// 9. OptiScaler's DLSS / DLSS-D preset override is reported as overridden only while the mod's route will run.
// 10. The first-start stall warning shows for Performance FG kernels with Optimized 1-3 only; at Optimized 0 the
//     menu greys FG Kernel Mode (the mod ignores it) and the stored value is still written.
// 11. sdli1995 0.4.3-bugfix2 fixed the stall: its version (and any later release) drops the warning; 0.4.3,
//     0.4.3-bugfix and other suffixes keep it.
#include "framegen/dlssg/AmpereMfgLoader.h"
#include "framegen/dlssg/AmpereMfgSdli043.h"
#include "framegen/dlssg/AmpereMfgStatusText.h"

#include <cassert>
#include <cstdio>
#include <fstream>

using namespace AmpereMfgSdli043;

// 12. SpoofArchValue is appended by a helper only inside WithSdli043Keys (0.4.3+ builds), never by FormatIniContent030;
//     LinuxCuModuleBridge is inserted into the existing [DLSSG] section for the open-source proxy only.
static size_t Count(const std::string& text, const std::string& needle)
{
    size_t n = 0;
    for (size_t pos = text.find(needle); pos != std::string::npos; pos = text.find(needle, pos + 1))
        ++n;
    return n;
}

int main()
{
    // Test 1
    assert(NormalizeFgKernelMode("performance") == "Performance");
    assert(NormalizeFgKernelMode("auto") == "Quality");
    assert(NormalizeFgKernelMode("") == "Quality");
    assert(NormalizeSrMode("auto-perf") == "Auto-PERF");
    assert(NormalizeSrMode("m-int8") == "M-INT8");
    assert(NormalizeSrMode("L-FP16") == "L-FP16");
    assert(NormalizeSrMode("On") == "Off");
    assert(NormalizeSrMode("auto") == "Off");
    assert(NormalizeRrMode("mixed") == "Mixed");
    assert(NormalizeRrMode("PERFORMANCE") == "Performance");
    assert(NormalizeRrMode("Quality") == "Off");
    std::puts("Test 1 PASS: canonical values, unknown text falls back to the default");

    // Test 2
    assert(NormalizeToggleKey("f9") == "F9");
    assert(NormalizeToggleKey("F24") == "F24");
    assert(NormalizeToggleKey("F25").empty());
    assert(NormalizeToggleKey("F0").empty());
    assert(NormalizeToggleKey("F01").empty());
    assert(NormalizeToggleKey("pagedown") == "PageDown");
    assert(NormalizeToggleKey("scrolllock") == "ScrollLock");
    assert(NormalizeToggleKey("k") == "K");
    assert(NormalizeToggleKey("7") == "7");
    assert(NormalizeToggleKey("120") == "120");
    assert(NormalizeToggleKey("0x78") == "120");
    assert(NormalizeToggleKey("0x100").empty());
    assert(NormalizeToggleKey("0") == "0");
    assert(NormalizeToggleKey("00").empty());
    assert(NormalizeToggleKey("0x0").empty());
    assert(NormalizeToggleKey("Ctrl+F9").empty());
    assert(NormalizeToggleKey("").empty());
    std::puts("Test 2 PASS: toggle key syntax matches the mod's");

    // Test 3
    const std::string base = AmpereMfgLoader::FormatIniContent030(3, 1, "A");
    assert(Count(base, "[DLSSG]\n") == 1);
    Options options;
    options.FgKernelMode = "performance";
    const std::string ini = AppendSections(base, options);
    assert(Count(ini, "[DLSSG]\n") == 1);
    assert(ini.find("[DLSSG]\nMode=Performance\nOptimized=1\nPreset=A\n") != std::string::npos);
    assert(ini.find("[SuperResolution]\nMode=Off\n") != std::string::npos);
    assert(ini.find("[RayReconstruction]\nMode=Off\n") != std::string::npos);
    assert(ini.find("[Debug]") == std::string::npos);
    assert(ini.rfind(base.substr(base.find("[Logging]")), std::string::npos) != std::string::npos);
    std::puts("Test 3 PASS: [DLSSG] Mode joins the existing section, SR / RR appended");

    // Test 4
    Options wanted;
    wanted.SrMode = "Auto-PERF";
    wanted.RrMode = "Mixed";
    auto none = Effective(wanted, RouteFiles {});
    assert(none.SrMode == "Off" && none.RrMode == "Off");
    auto srOnly = Effective(wanted, RouteFiles { true, false });
    assert(srOnly.SrMode == "Auto-PERF" && srOnly.RrMode == "Off");
    auto both = Effective(wanted, RouteFiles { true, true });
    assert(both.SrMode == "Auto-PERF" && both.RrMode == "Mixed");

    const auto root = std::filesystem::temp_directory_path() / "sdli1995_043_ini_unit";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "dlssg_sm86" / "sr");
    std::filesystem::create_directories(root / "dlssg_sm86" / "rr");
    std::ofstream(root / "dlssg_sm86" / "sr" / "nvngx_dlss.dll") << "x";
    assert(!FindRouteFiles(root).Sr && "a snippet without its kernel pack is not enough");
    std::ofstream(root / "dlssg_sm86" / "sr" / "sr_kernels.dll") << "x";
    std::ofstream(root / "dlssg_sm86" / "rr" / "rr_kernels.dll") << "x";
    auto files = FindRouteFiles(root);
    assert(files.Sr && !files.Rr);
    std::ofstream(root / "dlssg_sm86" / "rr" / "nvngx_dlssd.dll") << "x";
    files = FindRouteFiles(root);
    assert(files.Sr && files.Rr);
    std::filesystem::remove_all(root);
    assert(!FindRouteFiles(root).Sr && !FindRouteFiles(root).Rr);
    std::puts("Test 4 PASS: SR / RR forced Off without their snippet and kernel pack");

    // Test 5
    Options hud;
    hud.DebugHud = true;
    assert(AppendSections(base, hud).find("[Debug]\nDebugHud=1\n") != std::string::npos);
    Options key;
    key.ToggleOfficialKey = "f9";
    const std::string keyIni = AppendSections(base, key);
    assert(keyIni.find("[Debug]\nToggleOfficialKey=F9\n") != std::string::npos);
    assert(keyIni.find("DebugHud") == std::string::npos);
    Options badKey;
    badKey.ToggleOfficialKey = "Ctrl+F9";
    assert(AppendSections(base, badKey).find("[Debug]") == std::string::npos);
    std::puts("Test 5 PASS: [Debug] only with the HUD or a valid key");

    // Test 6
    AmpereMfgLoader::Status status;
    status.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
    status.ModVersion = "0.4.2";
    assert(!AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.ModVersion = "0.4.3";
    assert(AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.ModVersion = "0.5.0";
    assert(AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.ModVersion.clear();
    assert(!AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.Variant = AmpereMfgLoader::ModVariant::SilyNoMeta;
    status.ModVersion = "0.4.3";
    assert(!AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.Variant = AmpereMfgLoader::ModVariant::DlssgSm86OpenSource;
    status.ModVersion = "0.4.2";
    assert(!AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.ModVersion = "0.4.3-bugfix2";
    assert(AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    status.ModVersion.clear();
    assert(!AmpereMfgStatusText::IsSdli1995AtLeast043(status));
    std::puts("Test 6 PASS: sdli1995 and open-source 0.4.3+ (distinct ModVariants) get the new keys");

    // Test 7
    {
        using namespace AmpereMfgStatusText;
        AmpereMfgLoader::Status s;
        assert(Sdli043ControlsUnavailableReason(s) != nullptr);
        assert(AccelerationUnavailableReason(s, false) != nullptr);
        s.DllFound = true;
        s.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        s.ModVersion = "0.4.2";
        const char* older = Sdli043ControlsUnavailableReason(s);
        assert(older != nullptr && std::string(older).find("0.4.3") != std::string::npos);
        assert(AccelerationUnavailableReason(s, true) == older);
        s.ModVersion = "0.4.3";
        assert(Sdli043ControlsUnavailableReason(s) == nullptr);
        const char* noSr = AccelerationUnavailableReason(s, false);
        const char* noRr = AccelerationUnavailableReason(s, true);
        assert(noSr != nullptr && std::string(noSr).find("\\sr\\") != std::string::npos);
        assert(noRr != nullptr && std::string(noRr).find("\\rr\\") != std::string::npos);
        s.SrFilesFound = true;
        assert(AccelerationUnavailableReason(s, false) == nullptr);
        assert(AccelerationUnavailableReason(s, true) == noRr);
        s.RrFilesFound = true;
        assert(AccelerationUnavailableReason(s, true) == nullptr);
    }
    std::puts("Test 7 PASS: the menu gets the reason a 0.4.3 control is unavailable");

    // Test 8
    assert(ToggleKeyVk("F1") == 0x70);
    assert(ToggleKeyVk("f12") == 0x7B);
    assert(ToggleKeyVk("F24") == 0x87);
    assert(ToggleKeyVk("Insert") == 0x2D);
    assert(ToggleKeyVk("PageUp") == 0x21);
    assert(ToggleKeyVk("PageDown") == 0x22);
    assert(ToggleKeyVk("End") == 0x23);
    assert(ToggleKeyVk("Pause") == 0x13);
    assert(ToggleKeyVk("ScrollLock") == 0x91);
    assert(ToggleKeyVk("k") == 'K');
    assert(ToggleKeyVk("7") == '7');
    assert(ToggleKeyVk("0x78") == 0x78);
    assert(ToggleKeyVk("") == 0);
    assert(ToggleKeyVk("Ctrl+F9") == 0);
    for (const auto& choice : ToggleKeyChoices)
        assert(ToggleKeyVk(choice.Name) == choice.Vk && NormalizeToggleKey(choice.Name) == choice.Name);
    const int optiKeys[] = { 0x2D, 0x21, 0x22, 0x23, -1 }; // Insert, PageUp, PageDown, End, unbound NR key
    assert(ToggleKeyTaken("Insert", optiKeys));
    assert(ToggleKeyTaken("0x22", optiKeys));
    assert(!ToggleKeyTaken("F9", optiKeys));
    assert(!ToggleKeyTaken("", optiKeys));
    std::puts("Test 8 PASS: toggle keys map to virtual keys, OptiScaler hotkeys are taken");

    // Test 9
    {
        using namespace AmpereMfgStatusText;
        AmpereMfgLoader::Status s;
        s.DllFound = true;
        s.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        s.ModVersion = "0.4.3";
        s.SrFilesFound = true;
        s.RrFilesFound = true;
        assert(!ModPinsDlssPreset(s, "Auto-PERF", false) && "not loaded: nothing runs");
        s.DllLoaded = true;
        assert(ModPinsDlssPreset(s, "Auto-PERF", false));
        assert(!ModPinsDlssPreset(s, "Off", false));
        assert(!ModPinsDlssPreset(s, "bogus", false));
        assert(ModPinsDlssPreset(s, "Mixed", true));
        assert(!ModPinsDlssPreset(s, "Off", true));
        s.RrFilesFound = false;
        assert(!ModPinsDlssPreset(s, "Mixed", true));
        s.ModVersion = "0.4.2";
        assert(!ModPinsDlssPreset(s, "Auto-PERF", false));
    }
    std::puts("Test 9 PASS: the DLSS preset override is reported as overridden only while the route runs");

    {
        using namespace AmpereMfgStatusText;
        AmpereMfgLoader::Status s043;
        s043.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        s043.ModVersion = "0.4.3";
        const auto FgKernelModeStallsFirstStart = [&](const std::string& mode, int optimized)
        { return AmpereMfgStatusText::FgKernelModeStallsFirstStart(s043, mode, optimized); };
        assert(FgKernelModeStallsFirstStart("Performance", 1) && "the stall was seen with Optimized 1");
        assert(FgKernelModeStallsFirstStart("performance", 2) && "and with Optimized 2");
        assert(FgKernelModeStallsFirstStart("Performance", 3));
        assert(!FgKernelModeStallsFirstStart("Performance", 0) && "Optimized 0 never runs the mod's FG kernels");
        assert(FgKernelModeStallsFirstStart("Performance", 7) && "an invalid tier is written as 1");
        assert(FgKernelModeStallsFirstStart("Performance", -1));
        assert(!FgKernelModeStallsFirstStart("Quality", 2));
        assert(!FgKernelModeStallsFirstStart("", 2) && "unset runs Quality");
        assert(!FgKernelModeStallsFirstStart("auto", 2));
        assert(!FgKernelModeStallsFirstStart("bogus", 2) && "unknown values are written as Quality");

        assert(!FgKernelModeApplies(0) && "stock kernels: the menu greys FG Kernel Mode");
        assert(FgKernelModeApplies(1) && FgKernelModeApplies(2) && FgKernelModeApplies(3));
        assert(FgKernelModeApplies(42) && "the same tier the INI writer uses");
        assert(AmpereMfgLoader::ValidOptimized(42) == 1 && AmpereMfgLoader::ValidOptimized(0) == 0);

        const std::string stall = FgKernelFirstStartStallText;
        assert(stall.find("20-35 s") != std::string::npos);
        assert(stall.find("Optimized Kernels 0") != std::string::npos);
        assert(std::string(FgKernelModeIgnoredText).find("Optimized Kernels 0") != std::string::npos);

        // The value the menu greys out is still written, so the choice survives a later switch back to 1-3.
        const std::string ini = AmpereMfgLoader::FormatIniContent030(3, 0);
        Options o;
        o.FgKernelMode = "Performance";
        assert(Count(AppendSections(ini, o), "Mode=Performance") == 1);
    }
    std::puts("Test 10 PASS: the stall warning needs Performance and Optimized 1-3; Optimized 0 greys the mode");

    // Test 11
    {
        using namespace AmpereMfgStatusText;
        assert(ModBugfixNumber("0.4.3") == 0);
        assert(ModBugfixNumber("0.4.3-bugfix") == 1);
        assert(ModBugfixNumber("0.4.3-bugfix2") == 2);
        assert(ModBugfixNumber("0.4.3-bugfix12") == 12);
        assert(ModBugfixNumber("0.3.5-5") == 0 && "other suffixes are not bugfix releases");
        assert(ModBugfixNumber("0.4.3-bugfix2x") == 0);

        AmpereMfgLoader::Status st;
        st.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        const auto stalls = [&](const char* version)
        {
            st.ModVersion = version;
            return FgKernelModeStallsFirstStart(st, "Performance", 2);
        };
        assert(stalls("0.4.3") && "the stall was reproduced on 0.4.3");
        assert(stalls("0.4.3-bugfix") && "not known to carry the fix");
        assert(!stalls("0.4.3-bugfix2") && "fixed, verified in TLOU2");
        assert(!stalls("0.4.3-bugfix3"));
        assert(!stalls("0.4.4") && !stalls("0.5.0"));
        assert(stalls("0.4.3-rc1"));
        assert(stalls("") && "an unknown version keeps the warning");
        st.Variant = AmpereMfgLoader::ModVariant::SilyNoMeta;
        assert(stalls("0.4.3-bugfix2") && "only sdli1995 states a version");

        st.Variant = AmpereMfgLoader::ModVariant::Sdli1995;
        st.ModVersion = "0.4.3-bugfix2";
        assert(!FgKernelModeStallsFirstStart(st, "Quality", 2));
        assert(!FgKernelModeStallsFirstStart(st, "Performance", 0));
        assert(IsSdli1995AtLeast043(st) && "bugfix2 still gets every 0.4.3 key");
        assert(std::string(FgKernelFirstStartStallText).find("0.4.3-bugfix2") != std::string::npos);

        st.Variant = AmpereMfgLoader::ModVariant::DlssgSm86OpenSource;
        st.ModVersion = "0.4.3-bugfix2";
        assert(IsSdli1995Family(st) && IsDlssgSm86OpenSource(st));
        assert(IsSdli1995AtLeast041(st) && IsSdli1995AtLeast043(st));
        assert(FgKernelStallFixed(st) && "open-source reconstruction is bugfix2-compatible");
        assert(!FgKernelModeStallsFirstStart(st, "Performance", 2));
        assert(!HardwareBilinearHonoured(st) && PresetAutoRunsAsA(st));
        assert(IsDlssgSm86OpenSource(st));
        AmpereMfgLoader::Status unknown;
        assert(!IsSdli1995Family(unknown));
        unknown.Variant = AmpereMfgLoader::ModVariant::SilyNoMeta;
        assert(!IsSdli1995Family(unknown));
    }
    std::puts("Test 11 PASS: 0.4.3-bugfix2 and later drop the stall warning; open-source has its own explicit gates");

    // Test 12: INI keys used for one-to-one baseline comparison
    {
        const std::string baseIni = AmpereMfgLoader::FormatIniContent030(3, 1, "A");
        assert(baseIni.find("SpoofArchValue=") == std::string::npos);
        const std::string adaIni = AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "Ada");
        assert(adaIni.find("[Compatibility]\nSpoofArchValue=Ada\n") != std::string::npos);
        assert(Count(adaIni, "[Compatibility]\n") == 1);
        const std::string blackwellIni = AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "0x1b0");
        assert(blackwellIni.find("SpoofArchValue=Blackwell\n") != std::string::npos);
        const std::string adaHexIni = AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "0x190");
        assert(adaHexIni.find("SpoofArchValue=Ada\n") != std::string::npos);
        const std::string autoIni = AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "auto");
        assert(autoIni.find("SpoofArchValue=Auto\n") != std::string::npos);
        assert(AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "").find("SpoofArchValue=") == std::string::npos);
        assert(AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "default").find("SpoofArchValue=") ==
               std::string::npos);
        assert(AmpereMfgLoader::AppendSpoofArchValueKey(baseIni, "bogus").find("SpoofArchValue=") == std::string::npos);

        const std::string withBridgeOff = AmpereMfgLoader::AppendLinuxCuModuleBridgeKey(baseIni, false);
        assert(withBridgeOff.find("[DLSSG]\nLinuxCuModuleBridge=false\n") != std::string::npos);
        assert(Count(withBridgeOff, "[DLSSG]\n") == 1);
        const std::string withBridgeOn = AmpereMfgLoader::AppendLinuxCuModuleBridgeKey(baseIni, true);
        assert(withBridgeOn.find("[DLSSG]\nLinuxCuModuleBridge=true\n") != std::string::npos);
    }
    std::puts(
        "Test 12 PASS: SpoofArchValue/LinuxCuModuleBridge helpers append canonical keys to the existing sections");

    // Test 13: open-source proxy bridge auto fallback and NVAPI hook availability mirror the generated INI
    {
        using AmpereMfgLoader::OpenSourceProxyBridgeHookSupported;
        using AmpereMfgLoader::OpenSourceProxyCuModuleBridgeEnabled;

        assert(!OpenSourceProxyCuModuleBridgeEnabled(false, false, true) &&
               "auto/OptiScaler bridge on keeps proxy bridge off");
        assert(OpenSourceProxyCuModuleBridgeEnabled(false, false, false) &&
               "auto with OptiScaler bridge off enables proxy bridge");
        assert(!OpenSourceProxyCuModuleBridgeEnabled(false, true, false) &&
               "explicit false keeps proxy bridge off even when OptiScaler bridge is off");
        assert(OpenSourceProxyCuModuleBridgeEnabled(true, true, true) && "explicit true enables proxy bridge");

        assert(OpenSourceProxyBridgeHookSupported("auto", false, 0x1b0));
        assert(!OpenSourceProxyBridgeHookSupported("auto", false, 0x160) &&
               "Turing writes SpoofArchToGame=0, so the proxy NVAPI hook is not installed");
        assert(!OpenSourceProxyBridgeHookSupported("auto", true, 0x1b0) && "Internal mode writes SpoofArchToGame=0");
        assert(OpenSourceProxyBridgeHookSupported("1", true, 0x160));
        assert(OpenSourceProxyBridgeHookSupported("true", false, 0x160));
        assert(!OpenSourceProxyBridgeHookSupported("0", false, 0x1b0));
        assert(!OpenSourceProxyBridgeHookSupported("false", false, 0x1b0));
    }
    std::puts("Test 13 PASS: open-source proxy bridge auto fallback and hook availability match the INI");

    std::puts("All sdli1995 0.4.3 INI tests passed (13/13).");
    return 0;
}
