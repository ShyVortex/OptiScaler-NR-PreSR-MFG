#pragma once

// Fork-owned runtime hashes that pass borrowing treats as an audited build (not generated: the generator owns
// NrPassBorrowTables.h). An alias names a build that upstream's traces did not record but that carries the same NR
// kernels as an audited one.
//
// The hash is a second gate. Borrowing still matches every launch of the template against the audited tables (kernel
// id and parameter size), checks the handoff size, layout and that the consumer reads the producer before it skips
// anything, and runs the model unchanged on any mismatch.
//
// cdfa6c1e...: the 310.9.16 nvngx_dlssnr.dll in the Metro 2033 Redux and Red Dead Redemption 2 game folders
// (276,162,560 bytes). It creates NR on Ampere (RTX 3080 Ti, Linux), where upstream's audited 310.9.16 (2bc19bc0...,
// recorded on an RTX 5090) fails its own CreateFeature(18) with 0xBAD00001. Same 295 NR kernel name strings as
// 2bc19bc0.... docs/issues/NR/NR-UPSTREAM-PASS-BORROW-PORT.md, "First result".

#include "NrPassBorrowTables.h"

#include <cstring>

namespace NrPassBorrow::Aliases
{

struct Alias
{
    const char* sha256; // lower-case hex
    Tables::Runtime runtime;
    const char* name; // the audited build's name, so statuses read the same
};
inline constexpr Alias kAliases[] = {
    { "cdfa6c1ec784867182164c7836f324f087b5c9f374d0c9fe46f54999feabf3ed", Tables::Runtime::R310_9_16, "310.9.16" },
};

struct Match
{
    Tables::Runtime runtime = Tables::Runtime::Unknown;
    const char* name = nullptr;
    bool alias = false;
};

// Upstream's audited hashes first, then the fork's aliases. Exact, lower-case comparison only.
inline Match Find(const char* hex)
{
    if (!hex)
        return {};
    for (const auto& audited : Tables::kAudited)
        if (!std::strcmp(hex, audited.sha256))
            return { audited.runtime, audited.name, false };
    for (const auto& alias : kAliases)
        if (!std::strcmp(hex, alias.sha256))
            return { alias.runtime, alias.name, true };
    return {};
}

} // namespace NrPassBorrow::Aliases
