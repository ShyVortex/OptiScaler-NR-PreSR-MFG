#pragma once

// Status line of the per-pass "Pass borrowing" menu node (fork, after the v0.10.16-pre1 Metro check).
//
// NrPassBorrow::Status() reports the last frame borrowing ran. When the edited pass does not run, or borrows nothing,
// no frame arms borrowing and that text stays at its initial "Waiting for a borrowing frame", which reads as if
// borrowing were about to start. Say why instead. Pure: no ImGui, no config, so the unit test can call it.

#include <string>

namespace NrPassBorrowMenu
{

// selectedPass is 0-based (pass 1 = 0); runPasses is the pass count the run uses; choiceSet means one of this pass's
// borrow boxes is ticked; runtimeStatus is NrPassBorrow::Status(). unavailable, when non-null and non-empty, is the
// reason the borrow controls are disabled (native Vulkan or independent resolution), which overrides runtimeStatus
// so the line never shows a stale "Waiting"/"Borrowing" state. The four-argument form keeps existing callers working.
inline std::string StatusText(unsigned selectedPass, unsigned runPasses, bool choiceSet, const char* runtimeStatus,
                              const char* unavailable = nullptr)
{
    if (unavailable && *unavailable)
        return unavailable;
    const auto pass = std::to_string(selectedPass + 1);
    if (selectedPass >= runPasses)
        return "Pass " + pass + " does not run: Passes is " + std::to_string(runPasses) + ". Set Passes to " + pass +
               " or more to borrow on this pass.";
    if (!choiceSet)
        return "Pass " + pass + " borrows nothing: tick a box above.";
    return runtimeStatus ? std::string(runtimeStatus) : std::string();
}

} // namespace NrPassBorrowMenu
