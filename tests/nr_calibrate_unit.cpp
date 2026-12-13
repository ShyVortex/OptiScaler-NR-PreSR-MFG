// NR slider calibrator: the shared parts (picture reader, comparison, solver) of upstream wilsjo2 e468b65d, built
// with g++ on any platform. Upstream's checks, taken unchanged from tests/nr_calibrate/CalibrateTests.cpp; the D3D12
// frame capture part of that file needs MSVC and WARP and runs through tests/nr_calibrate/run.ps1 on Windows.
//
// g++ -std=c++20 -O2 -Wall -Wextra -Itests/nr_calibrate_unit tests/nr_calibrate_unit.cpp -o /tmp/nr_calibrate_unit
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "../OptiScaler/dlssnr/NrCalibrate.h"

using namespace NrCalibrate;

namespace
{
void expect(bool yes, const std::string& why)
{
    if (!yes)
        throw std::runtime_error(why);
}
bool about(double a, double b, double tolerance) { return std::fabs(a - b) <= tolerance; }

// IEEE half of a float (round to nearest even; the test values are all exact halves, infinities or not-a-number).
uint16_t Half(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const uint32_t exponent = (bits >> 23) & 0xFFu, mantissa = bits & 0x7FFFFFu;
    if (exponent == 0xFF)
        return uint16_t(sign | 0x7C00u | (mantissa ? 0x200u : 0u));
    const int e = int(exponent) - 127 + 15;
    if (e >= 31)
        return uint16_t(sign | 0x7C00u);
    if (e <= 0)
    {
        if (e < -10)
            return uint16_t(sign);
        const uint32_t m = (mantissa | 0x800000u) >> (1 - e);
        return uint16_t(sign | ((m + 0x1000u) >> 13));
    }
    uint32_t half = sign | uint32_t(e) << 10 | mantissa >> 13;
    const uint32_t rest = mantissa & 0x1FFFu;
    if (rest > 0x1000u || (rest == 0x1000u && (half & 1u)))
        ++half;
    return uint16_t(half);
}

// ---- Pictures -------------------------------------------------------------------------------------------------
void PictureChecks()
{
    Picture a;
    a.width = 2;
    a.height = 1;
    a.values = { 0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.6f };
    Picture sum;
    expect(sum.Empty() && sum.Add(a) && sum.values == a.values && sum.width == 2, "adding to an empty picture");
    expect(sum.Add(a), "adding a picture of the same size");
    sum.Scale(0.5f);
    expect(Difference(sum, a) < 1e-14, "the mean of two equal pictures is that picture");
    Picture other = a;
    other.width = 1;
    other.height = 2;
    expect(!sum.Add(other) && Difference(a, other) < 0, "pictures of different sizes were combined");
    expect(Difference(Picture {}, Picture {}) < 0, "empty pictures were compared");
    Picture shifted = a;
    for (auto& value : shifted.values)
        value += 0.1f;
    expect(about(Difference(a, shifted), 0.01, 1e-7), "difference of a constant offset");
    expect(about(Decibels(0.01), 20.0, 1e-9) && about(Decibels(0.0), 120.0, 1e-9), "decibel scale");
    std::puts("PASS pictures: add, average, difference, sizes that do not match, decibels");
}

// ---- Reader ---------------------------------------------------------------------------------------------------
void ReaderChecks()
{
    const float infinity = std::numeric_limits<float>::infinity(), nan = std::numeric_limits<float>::quiet_NaN();
    // scRGB values and what PQ makes of them (reference figures of the standard: 100 nits 0.5081, 1000 nits 0.7518).
    const float light[8] { 1.25f, 12.5f, 0.0f, -1.0f, nan, infinity, 125.0f, 250.0f };
    const double encoded[8] { 0.5081, 0.7518, 0.0, 0.0, 0.0, 1.0, 1.0, 1.0 };
    // 4 x 2 pixels, rows padded with garbage that must not be read.
    const unsigned width = 4, height = 2, pitch16 = 40, pitch32 = 80;
    std::vector<uint16_t> halves(pitch16 / 2 * height, 0x7C00);
    std::vector<float> floats(pitch32 / 4 * height, infinity);
    for (unsigned y = 0; y < height; ++y)
        for (unsigned x = 0; x < width; ++x)
            for (unsigned c = 0; c < 4; ++c)
            {
                const float value = c == 3 ? 1.0f : light[y * 4 + x];
                halves[y * (pitch16 / 2) + x * 4 + c] = Half(value);
                floats[y * (pitch32 / 4) + x * 4 + c] = value;
            }
    Reader reader;
    Picture p16, p32;
    expect(reader.Read(p16, DXGI_FORMAT_R16G16B16A16_FLOAT, halves.data(), width, height, pitch16), "16-bit float");
    expect(reader.Read(p32, DXGI_FORMAT_R32G32B32A32_FLOAT, floats.data(), width, height, pitch32), "32-bit float");
    expect(p16.width == 4 && p16.height == 2 && p16.values.size() == 24, "size of a small picture");
    for (unsigned i = 0; i < 8; ++i)
        for (unsigned c = 0; c < 3; ++c)
        {
            expect(about(p16.values[i * 3 + c], encoded[i], 0.0005),
                   "PQ value of a 16-bit float pixel " + std::to_string(i));
            expect(about(p32.values[i * 3 + c], p16.values[i * 3 + c], 1e-6), "32-bit and 16-bit floats disagree");
        }

    // R11G11B10: 1.0 (exponent 15), 0.5 (exponent 14), infinity and a not-a-number.
    const uint32_t packed[4] { 0x3C0u | 0x3C0u << 11 | 0x1E0u << 22, 0x380u | 0x380u << 11 | 0x1C0u << 22,
                               0x7C0u | 0x7C0u << 11 | 0x3E0u << 22, 0x7C1u | 0x7C1u << 11 | 0x3E1u << 22 };
    const float same[16] { 1, 1, 1, 1, 0.5f, 0.5f, 0.5f, 1, infinity, infinity, infinity, 1, nan, nan, nan, 1 };
    Picture p11, expected;
    expect(reader.Read(p11, DXGI_FORMAT_R11G11B10_FLOAT, packed, 4, 1, 16), "R11G11B10");
    expect(reader.Read(expected, DXGI_FORMAT_R32G32B32A32_FLOAT, same, 4, 1, 64), "32-bit float row");
    expect(Difference(p11, expected) < 1e-12, "R11G11B10 values");

    // Integer formats are taken as they are; BGRA has red and blue the other way round.
    const uint32_t ten = 1023u | 512u << 10 | 0u << 20 | 3u << 30;
    Picture p10;
    expect(reader.Read(p10, DXGI_FORMAT_R10G10B10A2_UNORM, &ten, 1, 1, 4), "R10G10B10A2");
    expect(about(p10.values[0], 1.0, 1e-6) && about(p10.values[1], 512.0 / 1023.0, 1e-6) && p10.values[2] == 0,
           "10-bit values");
    const uint8_t bytes[4] { 255, 128, 0, 7 };
    Picture rgba, bgra;
    expect(reader.Read(rgba, DXGI_FORMAT_R8G8B8A8_UNORM, bytes, 1, 1, 4) &&
               reader.Read(bgra, DXGI_FORMAT_B8G8R8A8_UNORM, bytes, 1, 1, 4),
           "8-bit formats");
    expect(rgba.values[0] == 1.0f && about(rgba.values[1], 128.0 / 255.0, 1e-6) && rgba.values[2] == 0, "RGBA order");
    expect(bgra.values[0] == 0 && bgra.values[2] == 1.0f, "BGRA order");
    expect(!reader.Read(rgba, DXGI_FORMAT_R8_UNORM, bytes, 1, 1, 4) && !Reader::Readable(DXGI_FORMAT_R8_UNORM),
           "an unknown format was read");
    expect(!reader.Read(rgba, DXGI_FORMAT_R8G8B8A8_UNORM, nullptr, 1, 1, 4), "a missing buffer was read");

    // A large picture is thinned to about 600,000 pixels: every second pixel of 1601 x 901.
    {
        const unsigned w = 1601, h = 901, pitch = w * 4 + 12;
        std::vector<uint8_t> big(size_t(pitch) * h, 99);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x)
            {
                uint8_t* p = &big[size_t(y) * pitch + x * 4];
                p[0] = uint8_t(x % 251);
                p[1] = uint8_t(y % 241);
                p[2] = uint8_t((x + y) % 239);
            }
        Picture thin;
        expect(reader.Read(thin, DXGI_FORMAT_R8G8B8A8_UNORM, big.data(), w, h, pitch), "large picture");
        expect(thin.width == 801 && thin.height == 451 && thin.values.size() == size_t(801) * 451 * 3, "thinned size");
        for (const auto [x, y] :
             { std::pair { 0u, 0u }, std::pair { 1u, 1u }, std::pair { 800u, 450u }, std::pair { 333u, 207u } })
        {
            const float* p = &thin.values[(size_t(y) * thin.width + x) * 3];
            expect(about(p[0], (x * 2 % 251) / 255.0, 1e-6) && about(p[1], (y * 2 % 241) / 255.0, 1e-6) &&
                       about(p[2], ((x + y) * 2 % 239) / 255.0, 1e-6),
                   "a thinned picture took the wrong pixels");
        }
    }

    // A game's picture before tone mapping: the first picture sets the exposure, later ones keep it.
    {
        Reader scene;
        scene.sceneLight = true;
        std::vector<float> grey(8 * 8 * 4, 4.0f), brighter(8 * 8 * 4, 8.0f);
        grey[0] = -50.0f; // negative: counts as black in the mean
        Picture first, second, again;
        expect(scene.Read(first, DXGI_FORMAT_R32G32B32A32_FLOAT, grey.data(), 8, 8, 128), "scene light");
        const double mean = 4.0 * 191.0 / 192.0, scale = 0.18 / mean;
        const auto curve = [&](double value)
        {
            const double x = value * scale;
            return std::pow(x / (1 + x), 1 / 2.2);
        };
        expect(first.values[0] == 0 && about(first.values[5], curve(4.0), 1e-5), "exposure from the first picture");
        expect(scene.Read(second, DXGI_FORMAT_R32G32B32A32_FLOAT, brighter.data(), 8, 8, 128), "second picture");
        expect(about(second.values[5], curve(8.0), 1e-5), "a later picture did not keep the first one's exposure");
        scene.Reset();
        expect(scene.Read(again, DXGI_FORMAT_R32G32B32A32_FLOAT, brighter.data(), 8, 8, 128), "after a reset");
        expect(about(again.values[5], std::pow(0.18 / 1.18, 1 / 2.2), 1e-5), "a reset did not set a new exposure");
        // The 16-bit path goes through a table: it must agree with the direct one.
        std::vector<uint16_t> half(8 * 8 * 4, Half(8.0f));
        Picture table;
        expect(scene.Read(table, DXGI_FORMAT_R16G16B16A16_FLOAT, half.data(), 8, 8, 64), "scene light, 16-bit");
        expect(Difference(table, again) < 1e-12, "the 16-bit table disagrees");
    }
    std::puts("PASS reader: every format, row padding, PQ reference values, thinning, scene exposure, bad input");
}

// ---- Solver ---------------------------------------------------------------------------------------------------
// A made-up renderer with the properties of the real one that matter to the search: Intensity stops having an effect
// above 1, the model sliders change nothing while Detail strength is 0, and the five values have one right answer.
// The skin / environment sliders scale the edit by how much a pixel counts as skin, and Highlight guard limits how
// far a pixel may brighten.
Point Five(float intensity, float structure, float tone, float detail, float colour)
{
    return { intensity, structure, tone, detail, colour, 1, 1, 1, 1, 8 };
}
struct Model
{
    unsigned width = 24, height = 24;
    std::vector<float> base, skin, p[5];
    explicit Model(unsigned seed)
    {
        std::mt19937 random(seed);
        std::uniform_real_distribution<float> level(0.2f, 0.8f), pattern(-1.0f, 1.0f);
        const size_t count = size_t(width) * height * 3;
        base.resize(count);
        skin.resize(count);
        for (auto& value : base)
            value = level(random);
        for (auto& value : skin)
            value = std::clamp(pattern(random) * 1.5f, 0.0f, 1.0f); // half the picture is no skin at all
        for (auto& values : p)
        {
            values.resize(count);
            for (auto& value : values)
                value = pattern(random);
        }
    }
    Picture Render(const Point& v) const
    {
        const float i = std::min(v[Intensity], 1.0f), s = v[Structure], t = v[Tone];
        Picture out;
        out.width = width;
        out.height = height;
        out.values.resize(base.size());
        for (size_t n = 0; n < base.size(); ++n)
        {
            const float detail = v[EnvironmentDetail] + (v[SkinDetail] - v[EnvironmentDetail]) * skin[n];
            const float colour = v[EnvironmentColour] + (v[SkinColour] - v[EnvironmentColour]) * skin[n];
            const float edited =
                base[n] +
                detail * v[Detail] * 0.1f *
                    (i * (s * p[0][n] + 0.3f * s * s * p[1][n]) + t * p[2][n] + 0.2f * t * t * p[3][n]) +
                colour * v[Colour] * 0.05f * i * p[4][n];
            out.values[n] = std::min(edited, base[n] * v[Guard]);
        }
        return out;
    }
};

struct Outcome
{
    Point best {};
    double first = 0, loss = 0;
    unsigned trials = 0;
};

template <class Measure> Outcome Solve(const Point& start, const Solver::Options& options, Measure&& measure)
{
    Solver solver;
    solver.Start(start, options);
    double lowest = std::numeric_limits<double>::max();
    unsigned count = 0;
    while (!solver.Done())
    {
        expect(++count <= options.budget, "the solver ran past its budget");
        const Point trial = solver.Trial();
        for (unsigned i = 0; i < Count; ++i)
        {
            expect(trial[i] >= options.low[i] - 1e-6f && trial[i] <= options.high[i] + 1e-6f,
                   "a trial value left its range");
            expect(about(trial[i] * 100.0, std::round(trial[i] * 100.0), 1e-3),
                   "a trial value has more than two decimals");
        }
        if (count == 1)
            for (unsigned i = 0; i < Count; ++i)
                expect(about(trial[i], std::clamp(start[i], options.low[i], options.high[i]), 0.005),
                       "the first trial is not the start");
        const double loss = measure(trial);
        lowest = std::min(lowest, loss);
        solver.Report(loss);
    }
    expect(solver.Trials() == count, "trial count");
    expect(solver.BestLoss() == lowest, "the best loss is not the lowest one reported");
    expect(measure(solver.Best()) == lowest, "the best values are not the ones that gave the lowest loss");
    return { solver.Best(), solver.FirstLoss(), solver.BestLoss(), count };
}

void SolverChecks()
{
    const Model model(7);
    const Point target = Five(0.8f, 1.2f, 0.6f, 1.3f, 1.5f);
    const Picture goal = model.Render(target);
    const auto measure = [&](const Point& values) { return Difference(model.Render(values), goal); };
    const Solver::Options options;
    struct Start
    {
        const char* name;
        Point values;
    };
    const Start starts[] { { "defaults", Five(1, 1, 1, 1, 1) },
                           { "low model values", Five(0.5f, 0.5f, 0.5f, 0.5f, 2) },
                           { "Detail strength 0", Five(1, 1, 1, 0, 1) },
                           { "everything 0", Five(0, 0, 0, 0, 0) },
                           { "everything at its top", Five(2, 2, 2, 2, 4) },
                           { "out of range", Five(-3, 9, 0.333f, 5, -1) } };
    for (const auto& start : starts)
    {
        const auto out = Solve(start.values, options, measure);
        std::printf("  from %-22s %5.1f dB -> %5.1f dB in %4u measurements: %.2f %.2f %.2f %.2f %.2f\n", start.name,
                    Decibels(out.first), Decibels(out.loss), out.trials, out.best[0], out.best[1], out.best[2],
                    out.best[3], out.best[4]);
        expect(out.loss <= out.first, std::string("worse than the start, from ") + start.name);
        // (Several sliders can stand in for one another, so the values need not be the goal's own; the picture must
        // be.)
        expect(Decibels(out.loss) >= 50.0, std::string("the goal's picture was not approached, from ") + start.name);
    }

    // Already there: nothing better exists, the start is kept.
    {
        const auto out = Solve(target, options, measure);
        expect(out.loss == 0 && out.first == 0 && out.best == target, "a perfect start was not kept");
    }
    // A goal this model cannot reach: never worse than the start, and it ends.
    {
        const Model stranger(99);
        const Picture unlike = stranger.Render(Five(1, 1, 1, 1, 1));
        const auto out =
            Solve(Five(1, 1, 1, 1, 1), options, [&](const Point& v) { return Difference(model.Render(v), unlike); });
        expect(out.loss <= out.first, "an unreachable goal made it worse");
    }
    // A picture that does not answer the sliders at all: it ends, with the start.
    {
        const Point start = Five(0.7f, 0.7f, 0.7f, 0.7f, 0.7f);
        const auto out = Solve(start, options, [](const Point&) { return 0.25; });
        expect(out.best == start && out.trials < options.budget, "a flat response did not end at the start");
    }
    // A small budget is kept to, and the result is still the best measured.
    {
        Solver::Options few;
        few.budget = 40;
        const auto out = Solve(Five(1, 1, 1, 1, 1), few, measure);
        expect(out.trials == 40, "a small budget was not used up exactly");
    }
    // A slider whose range is one value stays there.
    {
        Solver::Options fixed;
        fixed.low[Intensity] = fixed.high[Intensity] = 1.0f;
        fixed.low[Colour] = fixed.high[Colour] = 1.0f;
        const auto out = Solve(Five(0.3f, 1, 1, 1, 3), fixed, measure);
        expect(out.best[Intensity] == 1.0f && out.best[Colour] == 1.0f && out.loss <= out.first,
               "a fixed slider moved");
    }
    // Skin settings optimisation. Without it the five extra sliders are never touched; with it a goal that uses
    // them is matched better than without.
    {
        const Point skinTarget { 0.8f, 1.2f, 0.6f, 1.3f, 1.5f, 0.6f, 0.8f, 0.9f, 0.5f, 1.15f };
        const Picture skinGoal = model.Render(skinTarget);
        const auto skinMeasure = [&](const Point& values) { return Difference(model.Render(values), skinGoal); };
        const Point starts5[] { { 1, 1, 1, 1, 1, 1, 1, 1, 1, 2 },
                                { 0.5f, 0.5f, 0.5f, 0.5f, 2, 0.3f, 1, 0.2f, 0.4f, 6 } };
        for (const auto& start : starts5)
        {
            Solver solver;
            solver.Start(start, options);
            while (!solver.Done())
            {
                for (unsigned i = BasicCount; i < Count; ++i)
                    expect(solver.Trial()[i] == start[i], "a skin slider was tried without skin settings optimisation");
                solver.Report(skinMeasure(solver.Trial()));
            }
            Solver::Options with;
            with.skin = true;
            const auto out = Solve(start, with, skinMeasure);
            std::printf("  skin settings: %5.1f dB -> %5.1f dB without, %5.1f dB with (%u measurements): skin "
                        "%.2f/%.2f environment "
                        "%.2f/%.2f guard %.2f\n",
                        Decibels(out.first), Decibels(solver.BestLoss()), Decibels(out.loss), out.trials,
                        out.best[SkinDetail], out.best[SkinColour], out.best[EnvironmentDetail],
                        out.best[EnvironmentColour], out.best[Guard]);
            expect(out.loss < solver.BestLoss(),
                   "skin settings optimisation did not get closer than the five sliders alone");
            expect(Decibels(out.loss) >= Decibels(solver.BestLoss()) + 6.0,
                   "skin settings optimisation gained less than 6 dB");
        }
    }
    // The plain search leaves alone the sliders outside its mask.
    {
        Search search;
        Search::Options only;
        only.mask = 1u << Detail | 1u << Colour;
        const Point start = Five(0.4f, 0.6f, 0.8f, 0.2f, 3.0f);
        search.Start(start, only);
        unsigned count = 0;
        while (!search.Done())
        {
            expect(++count <= only.budget, "the search ran past its budget");
            const Point trial = search.Trial();
            expect(trial[Intensity] == start[Intensity] && trial[Structure] == start[Structure] &&
                       trial[Tone] == start[Tone],
                   "the search moved a slider outside its mask");
            search.Report(measure(trial));
        }
        expect(search.BestLoss() <= search.FirstLoss(), "the search made it worse");
    }
    std::puts("PASS solver: a goal it can reach, from six starts (Detail 0 and out-of-range among them), perfect "
              "start, unreachable "
              "goal, flat response, small budget, fixed sliders, skin settings, masked search");
}

// ---- Early stop (fork) ----------------------------------------------------------------------------------------
// A start that matches the goal already, or a search that reaches it, ends once the loss is at Options::enough
// (TLOU2 report: calibrating to a preset equal to the settings in use ran for minutes without a result).
void EnoughChecks()
{
    const Model model(7);
    const Point target = Five(0.8f, 1.2f, 0.6f, 1.3f, 1.5f);
    const Picture goal = model.Render(target);
    const auto measure = [&](const Point& values) { return Difference(model.Render(values), goal); };

    // Without the option a perfect start still searches every range (what the report saw).
    {
        const auto out = Solve(target, Solver::Options {}, measure);
        expect(out.trials > 100, "without enough, a perfect start was expected to keep searching");
    }
    // With it: one measurement, start kept, Matched.
    {
        Solver::Options options;
        options.enough = 1e-6;
        Solver solver;
        solver.Start(target, options);
        solver.Report(measure(solver.Trial()));
        expect(solver.Done() && solver.Matched() && solver.Trials() == 1, "a perfect start did not end at once");
        expect(solver.Best() == target && solver.BestLoss() == 0, "a perfect start did not keep its values");
    }
    // A start within the noise of the goal (here a loss of 1e-7) also ends at once.
    {
        Solver::Options options;
        options.enough = 1e-6;
        Solver solver;
        solver.Start(Five(1, 1, 1, 1, 1), options);
        solver.Report(1e-7);
        expect(solver.Done() && solver.Matched() && solver.Trials() == 1, "a start within the noise did not end");
    }
    // A reachable goal from elsewhere stops early, at or below the level, and sooner than a full search.
    {
        const auto full = Solve(Five(1, 1, 1, 1, 1), Solver::Options {}, measure);
        Solver::Options options;
        options.enough = 1e-4; // 40 dB
        const auto early = Solve(Five(1, 1, 1, 1, 1), options, measure);
        expect(early.loss <= options.enough && early.trials < full.trials, "a reachable goal did not stop early");
        std::printf("  early stop at 40 dB: %u measurements instead of %u (%.1f dB)\n", early.trials, full.trials,
                    Decibels(early.loss));
    }
    // A goal it cannot reach is not cut short: Matched stays false.
    {
        Solver::Options options;
        options.enough = 1e-6;
        Solver solver;
        solver.Start(Five(1, 1, 1, 1, 1), options);
        while (!solver.Done())
            solver.Report(0.25);
        expect(!solver.Matched(), "a flat, distant response was reported as matched");
    }
    std::puts("PASS early stop: perfect start ends after one measurement, noise-level start, reachable goal stops "
              "early, unreachable goal unchanged");
}

// ---- Gain counters (fork) ------------------------------------------------------------------------------------
// The calibrator tells the user when the likeness has not risen by 0.1 dB for a long while, and logs each gain.
// It never stops on its own: real searches gain 10-30 dB after plateaus of 150-350 measurements.
void GainChecks()
{
    Solver::Options options;
    Solver solver;
    solver.Start(Five(1, 1, 1, 1, 1), options);
    expect(solver.Budget() == 2500, "the measurement budget is not 2500");
    solver.Report(1e-2); // 20 dB: the first measurement is a gain
    expect(solver.Improved() && solver.SinceGain() == 0, "the first measurement did not count as a gain");
    solver.Report(0.98e-2); // +0.09 dB: a better loss, but no gain
    expect(!solver.Improved() && solver.SinceGain() == 1, "a rise under 0.1 dB counted as a gain");
    solver.Report(0.97e-2); // +0.13 dB from the last gain: counts, though each step alone was under 0.1 dB
    expect(solver.Improved() && solver.SinceGain() == 0, "rises adding up to 0.1 dB were not a gain");
    expect(solver.BestLoss() == 0.97e-2, "the best loss was not kept");
    for (int i = 0; i < 300; ++i)
        solver.Report(0.5); // worse every time
    expect(!solver.Improved() && solver.SinceGain() == 300, "measurements without a gain were not counted");
    expect(!solver.Done(), "the solver stopped on a plateau of its own");
    solver.Report(1e-3); // 30 dB
    expect(solver.Improved() && solver.SinceGain() == 0, "a gain after a plateau reset nothing");

    // The counters never change the search.
    const Model model(7);
    const Picture goal = model.Render(Five(0.8f, 1.2f, 0.6f, 1.3f, 1.5f));
    const auto measure = [&](const Point& values) { return Difference(model.Render(values), goal); };
    Solver::Options coarse;
    coarse.gainDb = 5;
    const auto a = Solve(Five(1, 1, 1, 1, 1), Solver::Options {}, measure);
    const auto b = Solve(Five(1, 1, 1, 1, 1), coarse, measure);
    expect(a.trials == b.trials && a.best == b.best && a.loss == b.loss, "the gain threshold changed the search");
    std::puts("PASS gain counters: first measurement, 0.1 dB threshold, plateau count, no stop of their own");
}
} // namespace

int main()
{
    try
    {
        PictureChecks();
        ReaderChecks();
        SolverChecks();
        EnoughChecks();
        GainChecks();
    }
    catch (const std::exception& error)
    {
        std::printf("FAIL %s\n", error.what());
        return 1;
    }
    std::puts("nr_calibrate_unit: all checks passed");
    return 0;
}
