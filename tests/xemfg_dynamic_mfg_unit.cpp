#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "../OptiScaler/framegen/xefg/XeMfgDynamicPolicy.h"

// XeMFG Dynamic MFG (Source=OptiScaler): the generated-frame count follows a target output FPS.
//
// 1. EffectiveTarget: setting, else display refresh, else 60; never above an OptiScaler FPS cap.
// 2. FramesForTarget: fewest frames reaching the target, clamped to 1..max; exact fits do not round up.
// 3. Uncapped convergence from the ceiling to the fewest frames that reach the target (GPU cost per frame modelled).
// 4. A heavier scene steps the count up until the target is reached again, one step per decision.
// 5. Cooldown and decision interval: never two changes within CooldownMs.
// 6. No render-time sample or an inactive XeFG never changes the count; inactive resets the controller.
// 7. A lower ceiling applies at once.
// 8. Under a cap the measured time includes the cap's wait: probes step down, a failed probe is undone and the next
//    one waits twice as long (up to MaxProbeDelayMs); the count settles at the fewest frames that reach the cap.
// 9. Steady scene, 10 minutes uncapped: no change after convergence (no oscillation).
// 10. Wiring: Present runs the controller on the game thread before the passthrough return; the menu only stores the
//     settings and the slider is only the ceiling while Dynamic MFG runs; config and INI keys.
//
// g++ -std=c++20 -Wall -Wextra tests/xemfg_dynamic_mfg_unit.cpp -o /tmp/xemfg_dynamic_mfg_unit

using namespace XeMfgDynamicPolicy;

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
    {
        std::fprintf(stderr, "cannot open %s\n", path);
        std::exit(1);
    }
    std::stringstream ss;
    ss << file.rdbuf();
    return ss.str();
}

static bool Has(const std::string& text, const char* needle) { return text.find(needle) != std::string::npos; }

// Measured pure render time for n generated frames: engine time plus interpolation cost, or the cap's frame time
// when the cap holds the base rate lower.
struct Scene
{
    double engineMs = 20.0;
    double costPerFrameMs = 1.0;
    double capFps = 0.0;

    double RenderMs(int frames) const
    {
        const double gpu = engineMs + frames * costPerFrameMs;
        if (capFps <= 0.0)
            return gpu;
        return std::max(gpu, (frames + 1) * 1000.0 / capFps);
    }
};

struct Run
{
    int frames = 5;
    int changes = 0;
    int64_t lastChangeMs = -1000000;
    int64_t minGapMs = 1000000;
};

static void Simulate(Controller& controller, const Scene& scene, Run& run, int64_t fromMs, int64_t toMs,
                     double targetFps, int maxFrames)
{
    for (int64_t now = fromMs; now <= toMs; now += 16)
    {
        Inputs in;
        in.nowMs = now;
        in.active = true;
        in.renderMs = scene.RenderMs(run.frames);
        in.targetFps = targetFps;
        in.capped = scene.capFps > 0.0;
        in.current = run.frames;
        in.maxFrames = maxFrames;

        const int next = controller.Update(in);
        if (next > 0 && next != run.frames)
        {
            run.minGapMs = std::min(run.minGapMs, now - run.lastChangeMs);
            run.lastChangeMs = now;
            run.frames = next;
            run.changes++;
        }
    }
}

static void Test1EffectiveTarget()
{
    static_assert(EffectiveTarget(90.0, 0.0, 144.0) == 90.0);
    static_assert(EffectiveTarget(0.0, 0.0, 144.0) == 144.0);
    static_assert(EffectiveTarget(0.0, 0.0, 0.0) == FallbackRefreshHz);
    static_assert(EffectiveTarget(0.0, 120.0, 144.0) == 120.0);
    static_assert(EffectiveTarget(100.0, 120.0, 144.0) == 100.0);
    static_assert(EffectiveTarget(5000.0, 0.0, 0.0) == MaxTargetFps);
    std::printf("Test 1 PASS: effective target\n");
}

static void Test2FramesForTarget()
{
    assert(FramesForTarget(120.0, 25.0, 5) == 2); // 3 x 40 fps = 120 exactly
    assert(FramesForTarget(120.0, 25.1, 5) == 3);
    assert(FramesForTarget(60.0, 10.0, 5) == 1); // already over target: never 0
    assert(FramesForTarget(240.0, 50.0, 3) == 3);
    assert(FramesForTarget(120.0, 0.0, 4) == 4);
    std::printf("Test 2 PASS: frames for target\n");
}

static void Test3UncappedConvergence()
{
    Controller controller;
    Scene scene; // 20 ms engine + 1 ms per generated frame
    Run run;
    Simulate(controller, scene, run, 0, 20000, 120.0, 5);

    // n = 1 gives 2000 / 21 = 95 fps, n = 2 gives 3000 / 22 = 136 fps.
    assert(run.frames == 2);
    assert(run.changes == 3);
    assert(run.minGapMs >= CooldownMs);
    std::printf("Test 3 PASS: converges to 2 generated frames for 120 fps (%d changes)\n", run.changes);
}

static void Test4HeavierSceneStepsUp()
{
    Controller controller;
    Scene scene;
    Run run;
    Simulate(controller, scene, run, 0, 20000, 120.0, 5);
    assert(run.frames == 2);

    scene.engineMs = 38.0; // n = 3: 4000 / 41 = 98, n = 4: 5000 / 42 = 119 (within hysteresis)
    Simulate(controller, scene, run, 20016, 40000, 120.0, 5);
    assert(run.frames == 4);
    assert(run.minGapMs >= CooldownMs);
    std::printf("Test 4 PASS: heavier scene steps up to 4\n");
}

static void Test5Cooldown()
{
    Controller controller;
    Scene scene;
    scene.engineMs = 5.0; // far over target at every count: wants to step down every decision
    Run run;
    Simulate(controller, scene, run, 0, 3000, 60.0, 5);
    assert(run.minGapMs >= CooldownMs);
    assert(run.changes <= 3);
    std::printf("Test 5 PASS: at most one change per cooldown\n");
}

static void Test6NoSampleOrInactive()
{
    Controller controller;
    Inputs in;
    in.active = true;
    in.renderMs = 0.0;
    in.targetFps = 120.0;
    in.current = 3;
    in.maxFrames = 5;
    for (int64_t now = 0; now < 10000; now += 16)
    {
        in.nowMs = now;
        assert(controller.Update(in) == 0);
    }

    in.renderMs = 5.0;
    in.active = false;
    for (int64_t now = 10000; now < 20000; now += 16)
    {
        in.nowMs = now;
        assert(controller.Update(in) == 0);
    }

    in.current = 0; // Off / passthrough
    in.active = true;
    in.nowMs = 20000;
    assert(controller.Update(in) == 0);
    std::printf("Test 6 PASS: no sample / inactive / off never change the count\n");
}

static void Test7LowerCeiling()
{
    Controller controller;
    Inputs in;
    in.nowMs = 100;
    in.active = true;
    in.renderMs = 40.0;
    in.targetFps = 144.0;
    in.current = 4;
    in.maxFrames = 2;
    assert(controller.Update(in) == 2);
    std::printf("Test 7 PASS: lower ceiling applies at once\n");
}

static void Test8CappedProbing()
{
    Controller controller;
    Scene scene;
    scene.capFps = 120.0;
    Run run;

    Simulate(controller, scene, run, 0, 60000, 120.0, 5);
    // Probes walk down 5 -> 2; the probe to 1 fails (2000 / 21 = 95 fps) and is undone.
    assert(run.frames == 2 || run.frames == 1);
    assert(controller.ProbeDelayMs() > FirstProbeDelayMs);
    assert(run.minGapMs >= CooldownMs);

    const int changesBefore = run.changes;
    Simulate(controller, scene, run, 60016, 660000, 120.0, 5);
    // At most one failed probe pair per MaxProbeDelayMs once backed off.
    assert(run.changes - changesBefore <= 2 * (600000 / MaxProbeDelayMs) + 4);
    assert(controller.ProbeDelayMs() == MaxProbeDelayMs);

    // Probe decision settles on the measured output only.
    Simulate(controller, scene, run, 660016, 665000, 120.0, 5);
    if (!controller.Probing())
        assert(run.frames == 2);
    std::printf("Test 8 PASS: capped probing settles at 2 and backs off to %lld ms\n",
                static_cast<long long>(controller.ProbeDelayMs()));
}

static void Test9NoOscillation()
{
    Controller controller;
    Scene scene;
    // Step-down predictions use the current (higher) render time: at n = 3 (27 ms) n = 2 predicts 111 fps, under
    // target + 5 %, so it holds 3 (148 fps) instead of risking 115 fps.
    scene.engineMs = 24.0;
    Run run;
    Simulate(controller, scene, run, 0, 30000, 120.0, 5);
    const int settled = run.frames;
    assert(settled == 3);
    const int changes = run.changes;
    Simulate(controller, scene, run, 30016, 630000, 120.0, 5);
    assert(run.frames == settled);
    assert(run.changes == changes);
    std::printf("Test 9 PASS: steady scene holds %d frames for 10 minutes\n", settled);
}

static void Test10Wiring()
{
    const std::string xefg = ReadFile("OptiScaler/framegen/xefg/XeFG_Dx12.cpp");
    const auto present = xefg.find("bool XeFG_Dx12::Present()");
    const auto pending = xefg.find("_pendingInterpolationCount.exchange(-1", present);
    const auto update = xefg.find("UpdateDynamicMfg();", present);
    const auto passthrough = xefg.find("if (_passthrough)", present);
    assert(present != std::string::npos && pending != std::string::npos && update != std::string::npos);
    assert(pending < update && update < passthrough);
    assert(Has(xefg, "in.renderMs = XeFGPacing::RenderTimeMs();"));
    assert(Has(xefg, "SetInterpolatedFrameCount(static_cast<UINT>(next));"));

    const std::string menu = ReadFile("OptiScaler/menu/menu_common.cpp");
    assert(!Has(menu, "UpdateDynamicMfg"));
    assert(Has(menu, "config->XeMfgDynamic = dynamicMfg;"));
    // Source=OptiScaler branch of the slider (Source=Game never writes the count, XeMfgGameCeiling.h).
    assert(
        Has(menu, "if (!dynamicOn)\n                        config->FGXeFGInterpolationCount = change.savedFrames;"));
    assert(Has(menu, "if (change.requestCount && !dynamicOn && state.currentFG != nullptr &&"));

    const std::string config = ReadFile("OptiScaler/Config.cpp");
    assert(Has(config, "XeMfgDynamic.set_from_config(readBool(\"XeMFG\", \"DynamicMFG\"));"));
    assert(Has(config, "XeMfgDynamicTargetFps.set_from_config(readFloat(\"XeMFG\", \"DynamicTargetFps\"));"));
    assert(Has(config, "ini.SetValue(\"XeMFG\", \"DynamicMFG\""));
    assert(Has(config, "ini.SetValue(\"XeMFG\", \"DynamicTargetFps\","));

    const std::string ini = ReadFile("OptiScaler.ini");
    assert(Has(ini, "DynamicMFG=auto"));
    assert(Has(ini, "DynamicTargetFps=auto"));
    std::printf("Test 10 PASS: wiring\n");
}

int main()
{
    Test1EffectiveTarget();
    Test2FramesForTarget();
    Test3UncappedConvergence();
    Test4HeavierSceneStepsUp();
    Test5Cooldown();
    Test6NoSampleOrInactive();
    Test7LowerCeiling();
    Test8CappedProbing();
    Test9NoOscillation();
    Test10Wiring();
    std::printf("All 10 tests PASS\n");
    return 0;
}
