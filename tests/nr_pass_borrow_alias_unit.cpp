// Pass-borrowing runtime aliases (fork, after the v0.10.16-pre1 Metro check).
//
// Run from the repository root:
//   g++ -std=c++20 -Wall -Wextra -IOptiScaler/dlssnr -o /tmp/nr_pass_borrow_alias_unit
//   tests/nr_pass_borrow_alias_unit.cpp && /tmp/nr_pass_borrow_alias_unit
//
// Validates:
// 1. Upstream's audited hashes still resolve to their own runtime, not as aliases.
// 2. Metro's game-folder 310.9.16 (cdfa6c1e...) resolves to 310.9.16 as an alias, with the audited build's name.
// 3. Only exact lower-case hashes match; unknown, upper-case, truncated and null give no runtime.
// 4. Every alias is a 64-character lower-case hash, names an audited runtime and never repeats an audited hash.
// 5. NrPassBorrow.cpp's runtime gate goes through Aliases::Find; the generated tables header is not edited.

#include "NrPassBorrowAliases.h"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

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

namespace Tb = NrPassBorrow::Tables;
namespace Al = NrPassBorrow::Aliases;

static std::string ReadFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    std::stringstream text;
    text << file.rdbuf();
    return text.str();
}

int main()
{
    const char* metro = "cdfa6c1ec784867182164c7836f324f087b5c9f374d0c9fe46f54999feabf3ed";
    // 1
    {
        for (const auto& audited : Tb::kAudited)
        {
            const auto m = Al::Find(audited.sha256);
            CHECK(m.runtime == audited.runtime && !m.alias && m.name && !std::strcmp(m.name, audited.name));
        }
        std::puts("Test 1 done");
    }
    // 2
    {
        const auto m = Al::Find(metro);
        CHECK(m.runtime == Tb::Runtime::R310_9_16);
        CHECK(m.alias);
        CHECK(m.name && !std::strcmp(m.name, "310.9.16"));
        std::puts("Test 2 done");
    }
    // 3
    {
        std::string upper(metro);
        for (auto& c : upper)
            c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        CHECK(Al::Find(upper.c_str()).runtime == Tb::Runtime::Unknown);
        CHECK(Al::Find(std::string(metro, 63).c_str()).runtime == Tb::Runtime::Unknown);
        // RE Requiem's 310.8 (e67dee20...) stays unaudited: only the full hash is known, and it is not listed.
        CHECK(Al::Find("e67dee20").runtime == Tb::Runtime::Unknown);
        CHECK(Al::Find("").runtime == Tb::Runtime::Unknown);
        CHECK(Al::Find(nullptr).runtime == Tb::Runtime::Unknown && !Al::Find(nullptr).name);
        std::puts("Test 3 done");
    }
    // 4
    {
        for (const auto& alias : Al::kAliases)
        {
            CHECK(std::strlen(alias.sha256) == 64);
            for (const char* c = alias.sha256; *c; ++c)
                CHECK((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f'));
            CHECK(alias.runtime != Tb::Runtime::Unknown);
            bool named = false;
            for (const auto& audited : Tb::kAudited)
            {
                CHECK(std::strcmp(alias.sha256, audited.sha256) != 0);
                named = named || (audited.runtime == alias.runtime && !std::strcmp(audited.name, alias.name));
            }
            CHECK(named);
        }
        std::puts("Test 4 done");
    }
    // 5
    {
        const auto src = ReadFile("OptiScaler/dlssnr/NrPassBorrow.cpp");
        const auto tables = ReadFile("OptiScaler/dlssnr/NrPassBorrowTables.h");
        CHECK(src.find("#include \"NrPassBorrowAliases.h\"") != std::string::npos);
        CHECK(src.find("Aliases::Find(hashed ? hex : nullptr)") != std::string::npos);
        CHECK(src.find("for (const auto& audited : Tb::kAudited)") == std::string::npos);
        CHECK(tables.find("Do not edit; rerun the generator.") != std::string::npos);
        CHECK(tables.find(metro) == std::string::npos);
        std::puts("Test 5 done");
    }

    if (failures)
    {
        std::printf("FAILED: %d check(s)\n", failures);
        return 1;
    }
    std::puts("ALL PASS (5 tests)");
    return 0;
}
