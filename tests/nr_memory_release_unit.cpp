#include "../OptiScaler/dlssnr/DlssNr_MemoryRelease.h"

#include <cassert>
#include <cstdio>

// ShyVortex/OptiScaler-NR-PreSR-MFG#44: with NR turned off, OptiScaler's NR kept its NGX feature and textures, and
// DLSS-G stayed over Streamline's VRAM budget on an 8 GB card. NR's memory is now freed when NR has been off for a
// while and memory is tight.
//
// Validates:
// 1. NR on, or no NR owner: never due, and the off timer resets.
// 2. NR off for less than OffDelayMs: not due (quick hotkey toggling never frees).
// 3. NR off for OffDelayMs or longer: due, then at most once per PollMs.
// 4. Turning NR back on resets the off timer; a new off period waits the full delay again.
// 5. Decide: plenty of headroom and no DLSS-G refusal keeps the memory.
// 6. Decide: headroom below MinHeadroomBytes frees (LowHeadroom); exactly the minimum keeps.
// 7. Decide: a DLSS-G eWarnOutOfVRAM within the window frees, even with plenty of headroom; a stale one does not.
// 8. Decide: an unknown headroom reading never frees on its own; with a recent refusal it does.
// 9. Headroom(): usage at or over budget is 0; a zero budget is unknown.
// 10. NoteOutOfVram / SinceOutOfVram: never reported is empty; a report is measured from its time.

using namespace DlssNr::MemoryRelease;

static constexpr uint64_t GiB = 1ull << 30;
static constexpr uint64_t MiB = 1ull << 20;

int main()
{
    // 1
    {
        Tracker t;
        assert(!t.Due(false, true, 0));
        assert(!t.Due(true, false, 10000));
        assert(t.OffForMs(10000) == 0);
    }
    // 2, 3
    {
        Tracker t;
        assert(!t.Due(true, true, 1000)); // off starts at 1000
        assert(!t.Due(true, true, 1000 + OffDelayMs - 1));
        assert(t.Due(true, true, 1000 + OffDelayMs));
        assert(!t.Due(true, true, 1000 + OffDelayMs + PollMs - 1));
        assert(t.Due(true, true, 1000 + OffDelayMs + PollMs));
        assert(t.OffForMs(1000 + OffDelayMs + PollMs) == OffDelayMs + PollMs);
    }
    // 4
    {
        Tracker t;
        assert(!t.Due(true, true, 0));
        assert(!t.Due(true, true, 2500));
        assert(!t.Due(false, true, 2600)); // back on before the delay
        assert(!t.Due(true, true, 2700));  // new off period starts here
        assert(!t.Due(true, true, 2700 + OffDelayMs - 1));
        assert(t.Due(true, true, 2700 + OffDelayMs));
    }
    // 5
    static_assert(Decide(4 * GiB, std::nullopt) == Reason::Keep);
    // 6
    static_assert(Decide(512 * MiB, std::nullopt) == Reason::LowHeadroom);
    static_assert(Decide(MinHeadroomBytes - 1, std::nullopt) == Reason::LowHeadroom);
    static_assert(Decide(MinHeadroomBytes, std::nullopt) == Reason::Keep);
    // 7
    static_assert(Decide(4 * GiB, 0) == Reason::DlssgOutOfVram);
    static_assert(Decide(4 * GiB, OutOfVramWindowMs) == Reason::DlssgOutOfVram);
    static_assert(Decide(4 * GiB, OutOfVramWindowMs + 1) == Reason::Keep);
    // 8
    static_assert(Decide(std::nullopt, std::nullopt) == Reason::Keep);
    static_assert(Decide(std::nullopt, 500) == Reason::DlssgOutOfVram);
    // 9: the #44 numbers, 7.13 GB budget with 7.42 GB in use, and with 6.15 GB in use
    static_assert(Headroom(7133 * MiB, 7598 * MiB) == 0);
    static_assert(Headroom(7133 * MiB, 7133 * MiB) == 0);
    static_assert(Headroom(7133 * MiB, 6298 * MiB) == 835 * MiB);
    static_assert(!Headroom(0, 100).has_value());
    static_assert(Decide(Headroom(7133 * MiB, 6298 * MiB), std::nullopt) == Reason::LowHeadroom);
    // 10
    {
        lastOutOfVramMs.store(0);
        assert(!SinceOutOfVram(5000).has_value());
        NoteOutOfVram(5000);
        assert(SinceOutOfVram(5000) == 0u);
        assert(SinceOutOfVram(5000 + OutOfVramWindowMs) == OutOfVramWindowMs);
        assert(!SinceOutOfVram(4000).has_value());
        NoteOutOfVram(0); // a tick count of 0 still counts as reported
        assert(SinceOutOfVram(10).has_value());
    }
    assert(Describe(Reason::LowHeadroom)[0] != '\0' && Describe(Reason::DlssgOutOfVram)[0] != '\0');

    std::puts("nr_memory_release_unit: 10/10 PASS");
    return 0;
}
