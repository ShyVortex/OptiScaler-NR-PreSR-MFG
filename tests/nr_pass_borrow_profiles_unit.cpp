#include <dlssnr/NrPassBorrow.h>
#include <dlssnr/PassProfiles.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

// Pass-borrowing keys and profile helpers (upstream wilsjo2 4016cd4b, step 5 of the v0.10.2 port, Task 3).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -Itests/nr_reapply -IOptiScaler -Iexternal/nvngx_dlss_sdk
//       -o /tmp/nr_pass_borrow_profiles_unit tests/nr_pass_borrow_profiles_unit.cpp
//   /tmp/nr_pass_borrow_profiles_unit
//
// Validates:
// 1. Without keys no pass borrows; the default level is 32.
// 2. A later pass reads its own tick-boxes and level; pass 1 and out-of-range passes never borrow.
// 3. Re-apply wins over both borrow tick-boxes (upstream order).
// 4. Independent resolution blocks borrowing for the frame; a re-applying pass's resolution keys do not.
// 5. ApplyPassConfig (an independent stage) carries no borrow fields.
// 6. Config wiring: Config.h declares the fields; Config.cpp reads and saves every Pass{N} key; the INI documents
//    the Pass2 keys on auto and the audited runtimes.
// 7. Config::readUInt rejects leading signs/overflow; defensive PassBorrow/ChooseCut clamping still maps a wrapped
//    negative/huge level to the default 32 and never indexes outside the level table.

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

int main()
{
    // 1
    {
        Config cfg;
        for (unsigned pass = 0; pass < 30; ++pass)
        {
            CHECK(!PassBorrows(cfg, pass));
            const auto choice = PassBorrow(cfg, pass);
            CHECK(!choice.transformer && !choice.below && choice.level == 32u);
        }
        std::puts("Test 1 done");
    }
    // 2
    {
        Config cfg;
        cfg.DlssNrPassOverrides[0].borrowTransformer = true; // pass 2
        cfg.DlssNrPassOverrides[2].borrowBelow = true;       // pass 4
        cfg.DlssNrPassOverrides[2].borrowLevel = 8u;
        const auto second = PassBorrow(cfg, 1);
        CHECK(second.transformer && !second.below && second.level == 32u);
        const auto fourth = PassBorrow(cfg, 3);
        CHECK(!fourth.transformer && fourth.below && fourth.level == 8u);
        CHECK(PassBorrows(cfg, 1) && !PassBorrows(cfg, 2) && PassBorrows(cfg, 3));
        CHECK(!PassBorrows(cfg, 0));  // pass 1 is the template, it never borrows
        CHECK(!PassBorrows(cfg, 30)); // past Pass30
        CHECK(!PassBorrows(cfg, 1000));
        std::puts("Test 2 done");
    }
    // 3
    {
        Config cfg;
        cfg.DlssNrPassOverrides[0].borrowTransformer = true;
        cfg.DlssNrPassOverrides[0].borrowBelow = true;
        cfg.DlssNrPassOverrides[0].borrowLevel = 4u;
        cfg.DlssNrPassOverrides[0].reapply = true;
        CHECK(!PassBorrows(cfg, 1));
        const auto choice = PassBorrow(cfg, 1);
        CHECK(!choice.transformer && !choice.below && choice.level == 32u);
        std::puts("Test 3 done");
    }
    // 4
    {
        Config cfg;
        cfg.DlssNrPassOverrides[0].borrowBelow = true;
        CHECK(!BorrowBlockedByPassResolution(cfg, 2));
        cfg.DlssNrPassOverrides[0].workingScale = 1.0f; // pass 2 gets its own size
        CHECK(BorrowBlockedByPassResolution(cfg, 2));
        CHECK(!BorrowBlockedByPassResolution(cfg, 1)); // pass 2 inactive

        Config reapplying;
        reapplying.DlssNrPassOverrides[1].reapply = true;
        reapplying.DlssNrPassOverrides[1].workingScale = 0.5f; // ignored: pass 3 runs no model
        CHECK(!BorrowBlockedByPassResolution(reapplying, 3));
        std::puts("Test 4 done");
    }
    // 5
    {
        Config cfg;
        cfg.DlssNrPasses = 3u;
        cfg.DlssNrPassOverrides[0].borrowTransformer = true;
        cfg.DlssNrPassOverrides[1].borrowBelow = true;
        cfg.DlssNrPassOverrides[1].borrowLevel = 2u;
        Config stage = cfg;
        ApplyPassConfig(stage, cfg, 1);
        for (unsigned pass = 0; pass < 30; ++pass)
            CHECK(!PassBorrows(stage, pass));
        CHECK(PassBorrows(cfg, 1) && PassBorrows(cfg, 2)); // the source is untouched
        std::puts("Test 5 done");
    }
    // 6
    {
        const auto header = ReadFile("OptiScaler/Config.h");
        const auto source = ReadFile("OptiScaler/Config.cpp");
        const auto ini = ReadFile("OptiScaler.ini");
        CHECK(Has(header, "CustomOptional<bool, NoDefault> borrowTransformer, borrowBelow;"));
        CHECK(Has(header, "CustomOptional<uint32_t, NoDefault> borrowLevel;"));
        for (const char* key : { "BorrowTransformer", "BorrowBelow", "BorrowLevel" })
        {
            const std::string formatted = std::string("std::format(\"Pass{}") + key + "\", i + 2)";
            size_t count = 0;
            for (size_t at = source.find(formatted); at != std::string::npos;
                 at = source.find(formatted, at + formatted.size()))
                ++count;
            CHECK(count == 2); // read once, saved once
            CHECK(Has(ini, std::string("\nPass2") + key + "=auto"));
        }
        CHECK(Has(source, "pass.borrowLevel.set_from_config(readUInt("));
        CHECK(Has(source, "GetIntValue(pass.borrowLevel.value_for_config())"));
        CHECK(Has(source, "s.empty() || s[0] == '-' || s[0] == '+'"));
        CHECK(Has(source, "result <= std::numeric_limits<uint32_t>::max()"));
        CHECK(Has(ini, "310.8 or 310.9.16, matched by its exact file hash"));
        CHECK(Has(ini, "BorrowBelow wins over BorrowTransformer, and Reapply wins over both."));
        CHECK(Has(ini, "; Default (auto) is false, false, 32"));
        std::puts("Test 6 done");
    }
    // 7
    {
        using NrPassBorrow::Cut;
        Config cfg;
        cfg.DlssNrPassOverrides[0].borrowBelow = true;
        cfg.DlssNrPassOverrides[0].borrowLevel = static_cast<uint32_t>(-1);
        const auto choice = PassBorrow(cfg, 1);
        CHECK(choice.below && !choice.transformer);
        // A negative INI level wraps to a huge unsigned; PassBorrow clamps it to the default 32.
        CHECK(choice.level == 32u);
        CHECK(NrPassBorrow::NormalizeBorrowLevel(choice.level) == 32u);
        const uint32_t wrapped[] {
            static_cast<uint32_t>(-1), static_cast<uint32_t>(-2), static_cast<uint32_t>(-32), 33u, 1000u, 0xffffffffu
        };
        for (const auto level : wrapped)
            CHECK(NrPassBorrow::NormalizeBorrowLevel(level) == 32u);
        const unsigned levels[] { 2, 4, 8, 16, 32 };
        for (const auto level : levels)
            CHECK(NrPassBorrow::NormalizeBorrowLevel(level) == level);
        std::puts("Test 7 done");
    }

    if (failures)
    {
        std::printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    std::puts("ALL PASS (7 tests)");
    return 0;
}
