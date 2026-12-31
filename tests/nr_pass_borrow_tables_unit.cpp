// Platform-neutral checks for the pass-borrowing module (upstream wilsjo2 4016cd4b / b2552f62).
// NrPassBorrow.cpp needs Windows, D3D12, NvAPI and Detours; its full smoke test runs on a Windows runner
// (.github/workflows/nr_pass_borrow_smoke.yml). Here:
//   - NrPassBorrowTables.h is compiled and its invariants checked (the module trusts them blindly);
//   - ChooseCut's level thresholds are read from NrPassBorrow.cpp and evaluated for every level;
//   - NrPassBorrow.h compiles without Windows headers (it is included by OptiScaler code outside the module).
//
// g++ -std=c++20 -Wall -Wextra -IOptiScaler/dlssnr tests/nr_pass_borrow_tables_unit.cpp -o /tmp/nrpb && /tmp/nrpb

#include "NrPassBorrow.h"
#include "NrPassBorrowTables.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace Tb = NrPassBorrow::Tables;

static int g_failures = 0;
#define CHECK(cond, msg)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            std::printf("  FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                              \
            ++g_failures;                                                                                              \
        }                                                                                                              \
    } while (0)

static std::string ReadFile(const char* path)
{
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Test 1: the runtime allowlist is two exact SHA-256 hashes, lower-case hex, one per runtime.
static void TestAllowlist()
{
    std::printf("Test 1: audited runtime allowlist\n");
    CHECK(std::size(Tb::kAudited) == 2, "two audited runtimes");
    std::set<std::string> hashes;
    std::set<int> runtimes;
    for (const auto& a : Tb::kAudited)
    {
        const std::string h = a.sha256;
        CHECK(h.size() == 64, "a hash is 64 hex digits");
        bool hex = true;
        for (char c : h)
            hex = hex && (std::isdigit(static_cast<unsigned char>(c)) || (c >= 'a' && c <= 'f'));
        CHECK(hex, "a hash is lower-case hex (the module compares strings)");
        hashes.insert(h);
        runtimes.insert(static_cast<int>(a.runtime));
        CHECK(a.runtime != Tb::Runtime::Unknown, "an audited entry names a runtime");
    }
    CHECK(hashes.size() == 2 && runtimes.size() == 2, "hashes and runtimes are distinct");
    CHECK(std::strcmp(Tb::kAudited[0].name, "310.8") == 0, "first entry is 310.8");
    CHECK(std::strcmp(Tb::kAudited[1].name, "310.9.16") == 0, "second entry is 310.9.16");
}

// Test 2: every variant's kernel list is complete and starts its counters with cc_cb_clear.
static void TestVariantKernels()
{
    std::printf("Test 2: variant kernel lists\n");
    CHECK(std::size(Tb::kVariants) == 5, "five audited variants (A 310.8; A/B x Default/Cinematic 310.9.16)");
    for (const auto& v : Tb::kVariants)
    {
        CHECK(v.kernels && v.count > 0, "a variant lists kernels");
        CHECK(v.clear < v.count, "the clear index is inside the list");
        CHECK(std::strcmp(v.kernels[v.clear].name, "cc_cb_clear") == 0, "the clear index names cc_cb_clear");
        for (unsigned k = 0; k < v.count; ++k)
            CHECK(v.kernels[k].name && v.kernels[k].name[0] && v.kernels[k].paramSize > 0,
                  "a kernel has a name and a size");
        if (v.runtime == Tb::Runtime::R310_8)
            CHECK(std::strcmp(v.model, "A") == 0, "310.8 has only Model A");
    }
}

// Test 3: every cut is in range, skips neither the clear nor the consumer, and reads offsets inside the parameters.
static void TestCutRanges()
{
    std::printf("Test 3: cut ranges and parameter offsets\n");
    for (const auto& v : Tb::kVariants)
    {
        CHECK(v.cuts && v.cutCount > 0 && v.cutCount <= 6, "one to six cuts");
        for (unsigned i = 0; i < v.cutCount; ++i)
        {
            const auto& c = v.cuts[i];
            CHECK(c.cut >= static_cast<uint8_t>(NrPassBorrow::Cut::Transformer) &&
                      c.cut <= static_cast<uint8_t>(NrPassBorrow::Cut::Below2),
                  "a cut is Transformer..Below2");
            CHECK(c.first <= c.last, "first <= last");
            CHECK(c.last + 1u < v.count, "the consumer (last + 1) exists");
            CHECK(c.first > v.clear, "the counter clear is never skipped");
            CHECK(c.dims < v.count, "the dims launch exists");
            CHECK(c.output + 8u <= v.kernels[c.last].paramSize,
                  "the producer's output pointer is inside its parameters");
            CHECK(c.checkRows + 4u <= v.kernels[c.last].paramSize && c.checkCols + 4u <= v.kernels[c.last].paramSize,
                  "the producer's extent check is inside its parameters");
            CHECK(c.rows + 4u <= v.kernels[c.dims].paramSize && c.cols + 4u <= v.kernels[c.dims].paramSize,
                  "the dims offsets are inside the dims launch's parameters");
            CHECK(v.kernels[c.last + 1].paramSize >= 8, "the consumer has a p0 pointer");
            CHECK(c.scale > 0, "a handoff has bytes");
        }
    }
}

// Test 4: cuts are ordered shallowest to deepest and each deeper range contains every shallower one (the module's
// header promises it, and a borrowing evaluation relies on it when it picks the deepest cut it can use).
static void TestCutNesting()
{
    std::printf("Test 4: cuts nest\n");
    for (const auto& v : Tb::kVariants)
    {
        for (unsigned i = 1; i < v.cutCount; ++i)
        {
            const auto& a = v.cuts[i - 1];
            const auto& b = v.cuts[i];
            CHECK(a.cut < b.cut, "cuts are listed shallowest first, each once");
            CHECK(b.first <= a.first && b.last >= a.last, "a deeper cut's skipped range contains the shallower one");
        }
    }
}

// Test 5: ChooseCut, read from the real source: BorrowBelow wins, the level clamps to the nearest of 2/4/8/16/32.
static void TestChooseCut()
{
    std::printf("Test 5: ChooseCut thresholds (from NrPassBorrow.cpp)\n");
    const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
    CHECK(!src.empty(), "NrPassBorrow.cpp is readable (run from the repository root)");
    const auto begin = src.find("Cut ChooseCut(bool borrowTransformer, bool borrowBelow, unsigned level)");
    const auto end = src.find("const char* CutName(Cut cut)");
    CHECK(begin != std::string::npos && end != std::string::npos && begin < end, "ChooseCut found");
    if (begin == std::string::npos || end == std::string::npos || begin >= end)
        return;
    const auto body = src.substr(begin, end - begin);
    CHECK(body.find("if (!borrowBelow)") != std::string::npos &&
              body.find("return borrowTransformer ? Cut::Transformer : Cut::None;") != std::string::npos,
          "without BorrowBelow, BorrowTransformer picks Transformer, else None");

    const std::regex step(R"(if \(level < (\d+)\)\s*return Cut::(Below\d+);)");
    std::vector<std::pair<unsigned, std::string>> steps;
    for (std::sregex_iterator it(body.begin(), body.end(), step), e; it != e; ++it)
        steps.emplace_back(std::stoul((*it)[1]), (*it)[2]);
    const std::regex last(R"(return Cut::(Below\d+);\s*\}\s*$)");
    std::smatch tail;
    const bool hasTail = std::regex_search(body, tail, last);
    CHECK(steps.size() == 4 && hasTail, "four thresholds and a final cut");
    if (steps.size() != 4 || !hasTail)
        return;

    auto choose = [&](unsigned level)
    {
        for (const auto& [limit, cut] : steps)
            if (level < limit)
                return cut;
        return std::string(tail[1]);
    };
    // A negative INI level wraps to a huge unsigned; ChooseCut clamps past-32 values to the default 1/32 via
    // NormalizeBorrowLevel in the header.
    CHECK(body.find("level = NormalizeBorrowLevel(level);") != std::string::npos,
          "ChooseCut clamps levels above 32 (including wrapped negatives) to 32");
    const auto header = ReadFile("OptiScaler/dlssnr/NrPassBorrow.h");
    CHECK(header.find("inline unsigned NormalizeBorrowLevel(unsigned level) { return level > 32 ? 32u : level; }") !=
              std::string::npos,
          "NormalizeBorrowLevel maps wrapped negatives/out-of-range levels to 32");
    const std::pair<unsigned, const char*> expected[] = {
        { 0, "Below2" },   { 2, "Below2" },   { 3, "Below4" },     { 4, "Below4" },
        { 5, "Below4" },   { 6, "Below8" },   { 8, "Below8" },     { 11, "Below8" },
        { 12, "Below16" }, { 16, "Below16" }, { 23, "Below16" },   { 24, "Below32" },
        { 32, "Below32" }, { 33, "Below32" }, { 1000, "Below32" }, { 0xffffffffu, "Below32" },
    };
    for (const auto& [level, cut] : expected)
        CHECK(choose(level) == cut, "level maps to the nearest of 2/4/8/16/32");
}

// Test 6: the enum the call sites use matches the tables' cut numbering and the header's names.
static void TestEnum()
{
    std::printf("Test 6: Cut numbering\n");
    CHECK(static_cast<int>(NrPassBorrow::Cut::None) == 0 && static_cast<int>(NrPassBorrow::Cut::Transformer) == 1 &&
              static_cast<int>(NrPassBorrow::Cut::Below32) == 2 && static_cast<int>(NrPassBorrow::Cut::Below2) == 6,
          "Cut values 0..6 in shallow-to-deep order");
    const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
    for (const char* name : { "\"none\"", "\"transformer\"", "\"1/32 and below\"", "\"1/2 and below\"" })
        CHECK(src.find(name) != std::string::npos, "CutName has the menu's names");
}

// Test 7: Reset() clears every transient field (not just the template/latch/status), while keeping GPU state.
static void TestResetCompleteness()
{
    std::printf("Test 7: Reset clears transient state\n");
    const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
    const auto begin = src.find("void Reset()");
    const auto end = src.find("void Status(char* buf, size_t size)", begin);
    CHECK(begin != std::string::npos && end != std::string::npos && begin < end, "Reset found");
    if (begin == std::string::npos || end == std::string::npos || begin >= end)
        return;
    const auto body = src.substr(begin, end - begin);
    const char* cleared[] = {
        "active = false",
        "includesNativePlan = false",
        "list = nullptr",
        "evaluations = 0",
        "next = 0",
        "std::fill(std::begin(s.cuts)",
        "std::fill(std::begin(s.source)",
        "std::fill(std::begin(s.snapshots)",
        "templateValid = false",
        "templateFrame = 0",
        "templ.Clear()",
        "variant = -1",
        "inEvaluation = false",
        "matches = true",
        "skipping = false",
        "borrowed = false",
        "index = 0",
        "mode = Mode::Off",
        "cut = Cut::None",
        "spec = nullptr",
        "bytes = 0",
        "arena = 0",
        "arenaEnd = 0",
        "candidates = 0",
        "pendingCheck = 0",
        "current.Clear()",
        "before.clear()",
        "skippedCounters.clear()",
        "latched = false",
        "latchReason.clear()",
        "frameReason.clear()",
        "borrowedMask = 0",
        "status = \"Waiting for a borrowing frame\"",
        "snapshot.valid = false",
    };
    for (const char* field : cleared)
        CHECK(body.find(field) != std::string::npos, field);
}

// Test 8: the evaluation plan supports every fork pass (MaxPassCount = 30); bitmasks stay within uint8_t.
static void TestEvaluationCap()
{
    std::printf("Test 8: evaluation cap covers 30 passes\n");
    const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
    const std::regex cap(R"(kMaxEvaluations = (\d+))");
    std::smatch m;
    CHECK(std::regex_search(src, m, cap), "kMaxEvaluations constant found");
    if (m.size() > 1)
    {
        const auto value = std::stoul(m[1]);
        CHECK(value >= 30 && value <= 256, "kMaxEvaluations is at least 30 and fits an evaluation index");
    }
    CHECK(src.find("static_assert(kMaxEvaluations >= 30") != std::string::npos,
          "evaluation cap is tied to the 30-pass fork limit");
    CHECK(src.find("Cut cuts[kMaxEvaluations]") != std::string::npos &&
              src.find("uint8_t source[kMaxEvaluations]") != std::string::npos &&
              src.find("uint8_t snapshots[kMaxEvaluations]") != std::string::npos,
          "all per-evaluation arrays use kMaxEvaluations");
    CHECK(src.find("if (evaluations > kMaxEvaluations)") != std::string::npos,
          "BeginFrame refuses only plans past the raised cap");
    CHECK(src.find("static_assert(kCuts <= 8") != std::string::npos,
          "cut snapshots remain one uint8_t bitmask over the six cuts");
}

// Test 9: the generator emits BOM + clang-format-compatible text and --check normalizes only line endings/whitespace.
static void TestGeneratorFormatting()
{
    std::printf("Test 9: table generator formatting\n");
    const auto script = ReadFile("OptiScaler/dlssnr/tools/make_pass_borrow_tables.py");
    CHECK(script.find("def normalize(text):") != std::string::npos &&
              script.find("if normalize(current) != normalize(text):") != std::string::npos,
          "--check compares normalized text");
    CHECK(script.find("def wrap_initializer(") != std::string::npos &&
              script.find("code.ljust(width)") != std::string::npos,
          "emit formats long variant rows and aligns cut comments");
    CHECK(script.find("return \"\\ufeff\" + \"\\n\".join(out)") != std::string::npos,
          "emit writes the repository UTF-8 BOM");
    const auto header = ReadFile("OptiScaler/dlssnr/NrPassBorrowTables.h");
    CHECK(header.size() >= 3 && header[0] == static_cast<char>(0xEF) && header[1] == static_cast<char>(0xBB) &&
              header[2] == static_cast<char>(0xBF),
          "generated header carries a UTF-8 BOM");
}

int main()
{
    TestAllowlist();
    TestVariantKernels();
    TestCutRanges();
    TestCutNesting();
    TestChooseCut();
    TestEnum();
    TestResetCompleteness();
    TestEvaluationCap();
    TestGeneratorFormatting();
    if (g_failures)
    {
        std::printf("FAILED: %d check(s)\n", g_failures);
        return 1;
    }
    std::printf("ALL PASS (9 tests)\n");
    return 0;
}
